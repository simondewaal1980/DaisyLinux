#include "library/catalog.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

namespace daisy {

static QString sqlError(const QSqlQuery &q)
{
    return q.lastError().text().isEmpty() ? QStringLiteral("onbekende SQL-fout") : q.lastError().text();
}

Catalog::Catalog(const QString &connectionName)
    : connName_(connectionName.isEmpty()
                    ? QStringLiteral("daisy-catalog-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces))
                    : connectionName)
{
}

Catalog::~Catalog()
{
    close();
}

void Catalog::close()
{
    const QString name = connName_;
    {
        QSqlDatabase db = QSqlDatabase::database(name, false);
        if (db.isValid()) {
            if (db.isOpen())
                db.close();
        }
    }
    if (QSqlDatabase::contains(name))
        QSqlDatabase::removeDatabase(name);
    path_.clear();
}

bool Catalog::isOpen() const
{
    if (!QSqlDatabase::contains(connName_))
        return false;
    return QSqlDatabase::database(connName_, false).isOpen();
}

bool Catalog::execSimple(const QString &sql, QString *error) const
{
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    if (!q.exec(sql)) {
        if (error)
            *error = sqlError(q);
        return false;
    }
    return true;
}

int Catalog::schemaVersion() const
{
    if (!isOpen())
        return -1;
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    if (!q.exec(QStringLiteral("PRAGMA user_version")) || !q.next())
        return -1;
    return q.value(0).toInt();
}

bool Catalog::open(const QString &databasePath, QString *error)
{
    close();

    if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
        if (error)
            *error = QStringLiteral("Het Qt SQL-stuurprogramma QSQLITE is niet beschikbaar.");
        return false;
    }
    const QFileInfo fi(databasePath);
    if (!QDir().mkpath(fi.absolutePath())) {
        if (error)
            *error = QStringLiteral("kan catalogusmap niet aanmaken: %1").arg(fi.absolutePath());
        return false;
    }
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName_);
        db.setDatabaseName(databasePath);
        if (!db.open()) {
            if (error)
                *error = QStringLiteral("kan catalogusdatabase niet openen: %1").arg(db.lastError().text());
            db = QSqlDatabase();
            QSqlDatabase::removeDatabase(connName_);
            return false;
        }
    }
    path_ = databasePath;
    if (!execSimple(QStringLiteral("PRAGMA foreign_keys = ON"), error)) {
        close();
        return false;
    }
    if (!migrate(error)) {
        close();
        return false;
    }
    return true;
}

bool Catalog::migrate(QString *error)
{
    QSqlDatabase db = QSqlDatabase::database(connName_, false);
    const int current = schemaVersion();
    if (current > kSchemaVersion) {
        if (error)
            *error = QStringLiteral("De catalogus heeft een nieuwere schemaversie (%1) dan deze applicatie ondersteunt (%2).")
                         .arg(current).arg(kSchemaVersion);
        return false;
    }
    if (current == kSchemaVersion)
        return true;

    int version = current;
    if (version == 0) {
        if (!db.transaction()) {
            if (error)
                *error = db.lastError().text();
            return false;
        }
        const QStringList statements = {
            QStringLiteral("CREATE TABLE books ("
                           "id TEXT PRIMARY KEY,"
                           "content_hash TEXT NOT NULL UNIQUE,"
                           "title TEXT NOT NULL,"
                           "authors TEXT NOT NULL DEFAULT '[]',"
                           "language TEXT,"
                           "publisher TEXT,"
                           "narrator TEXT,"
                           "date TEXT,"
                           "duration_seconds REAL NOT NULL DEFAULT 0,"
                           "dtb_type TEXT NOT NULL,"
                           "library_path TEXT NOT NULL,"
                           "ncc_rel_path TEXT,"
                           "import_date TEXT,"
                           "cover_path TEXT,"
                           "set_info TEXT,"
                           "volume_label TEXT"
                           ")"),
            QStringLiteral("CREATE TABLE progress ("
                           "book_id TEXT PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE,"
                           "phrase_index INTEGER NOT NULL DEFAULT 0,"
                           "clip_index INTEGER NOT NULL DEFAULT 0,"
                           "offset_seconds REAL NOT NULL DEFAULT 0,"
                           "updated_at TEXT"
                           ")"),
            QStringLiteral("CREATE TABLE bookmarks ("
                           "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                           "book_id TEXT NOT NULL REFERENCES books(id) ON DELETE CASCADE,"
                           "label TEXT NOT NULL,"
                           "phrase_index INTEGER NOT NULL DEFAULT 0,"
                           "clip_index INTEGER NOT NULL DEFAULT 0,"
                           "offset_seconds REAL NOT NULL DEFAULT 0,"
                           "created_at TEXT"
                           ")"),
            QStringLiteral("PRAGMA user_version = 1"),
        };
        for (const QString &sql : statements) {
            if (!execSimple(sql, error)) {
                db.rollback();
                return false;
            }
        }
        if (!db.commit()) {
            if (error)
                *error = db.lastError().text();
            db.rollback();
            return false;
        }
        version = 1;
    }

    if (version == 1) {
        if (!db.transaction()) {
            if (error)
                *error = db.lastError().text();
            return false;
        }
        const QStringList statements = {
            QStringLiteral("ALTER TABLE books ADD COLUMN cover_source TEXT"),
            QStringLiteral("ALTER TABLE books ADD COLUMN original_cover_path TEXT"),
            QStringLiteral("ALTER TABLE books ADD COLUMN is_partial INTEGER NOT NULL DEFAULT 0"),
            QStringLiteral("ALTER TABLE books ADD COLUMN warnings TEXT NOT NULL DEFAULT '[]'"),
            QStringLiteral("ALTER TABLE books ADD COLUMN extra_metadata TEXT NOT NULL DEFAULT '{}'"),
            QStringLiteral("CREATE INDEX idx_books_title ON books(title)"),
            QStringLiteral("CREATE INDEX idx_bookmarks_book ON bookmarks(book_id)"),
            QStringLiteral("PRAGMA user_version = 2"),
        };
        for (const QString &sql : statements) {
            if (!execSimple(sql, error)) {
                db.rollback();
                return false;
            }
        }
        if (!db.commit()) {
            if (error)
                *error = db.lastError().text();
            db.rollback();
            return false;
        }
        version = 2;
    }

    // v3: distinguish manual bookmarks from automatic playback bookmarks.
    if (version == 2) {
        if (!db.transaction()) {
            if (error)
                *error = db.lastError().text();
            return false;
        }
        const QStringList statements = {
            QStringLiteral("ALTER TABLE bookmarks ADD COLUMN kind TEXT NOT NULL DEFAULT 'manual'"),
            QStringLiteral("CREATE INDEX IF NOT EXISTS idx_bookmarks_book_kind ON bookmarks(book_id, kind)"),
            QStringLiteral("PRAGMA user_version = 3"),
        };
        for (const QString &sql : statements) {
            if (!execSimple(sql, error)) {
                db.rollback();
                return false;
            }
        }
        if (!db.commit()) {
            if (error)
                *error = db.lastError().text();
            db.rollback();
            return false;
        }
        version = 3;
    }
    return version == kSchemaVersion;
}

static QString authorsToJson(const QStringList &authors)
{
    QJsonArray arr;
    for (const QString &a : authors)
        arr.append(a);
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

static QStringList authorsFromJson(const QString &json)
{
    QStringList out;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (doc.isArray()) {
        for (const QJsonValue &v : doc.array()) {
            if (v.isString())
                out << v.toString();
        }
    }
    return out;
}

bool Catalog::upsertBook(const Book &book, QString *error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("catalogus is niet geopend");
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(connName_, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO books (id, content_hash, title, authors, language, publisher, narrator, date, "
        "duration_seconds, dtb_type, library_path, ncc_rel_path, import_date, cover_path, set_info, "
        "volume_label, cover_source, original_cover_path, is_partial, warnings, extra_metadata) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(id) DO UPDATE SET "
        "content_hash=excluded.content_hash, title=excluded.title, authors=excluded.authors, "
        "language=excluded.language, publisher=excluded.publisher, narrator=excluded.narrator, "
        "date=excluded.date, duration_seconds=excluded.duration_seconds, dtb_type=excluded.dtb_type, "
        "library_path=excluded.library_path, ncc_rel_path=excluded.ncc_rel_path, "
        "import_date=excluded.import_date, cover_path=excluded.cover_path, set_info=excluded.set_info, "
        "volume_label=excluded.volume_label, cover_source=excluded.cover_source, "
        "original_cover_path=excluded.original_cover_path, is_partial=excluded.is_partial, "
        "warnings=excluded.warnings, extra_metadata=excluded.extra_metadata"));
    QJsonObject extra;
    for (auto it = book.extraMetadata.constBegin(); it != book.extraMetadata.constEnd(); ++it)
        extra.insert(it.key(), it.value());
    q.addBindValue(book.id);
    q.addBindValue(book.contentHash);
    q.addBindValue(book.title);
    q.addBindValue(authorsToJson(book.authors));
    q.addBindValue(book.language);
    q.addBindValue(book.publisher);
    q.addBindValue(book.narrator);
    q.addBindValue(book.date);
    q.addBindValue(book.durationSeconds);
    q.addBindValue(dtbTypeToString(book.type));
    q.addBindValue(book.libraryPath);
    q.addBindValue(book.nccRelPath);
    q.addBindValue(book.importDate.toString(Qt::ISODate));
    q.addBindValue(book.coverPath);
    q.addBindValue(book.setInfo);
    q.addBindValue(book.volumeLabel);
    q.addBindValue(book.coverSource);
    q.addBindValue(book.originalCoverPath);
    q.addBindValue(book.isPartial ? 1 : 0);
    q.addBindValue(authorsToJson(book.warnings));
    q.addBindValue(QString::fromUtf8(QJsonDocument(extra).toJson(QJsonDocument::Compact)));
    if (!q.exec()) {
        if (error)
            *error = sqlError(q);
        return false;
    }
    return true;
}

bool Catalog::removeBook(const QString &bookId, QString *error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("catalogus is niet geopend");
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(connName_, false);
    if (!db.transaction()) {
        if (error)
            *error = db.lastError().text();
        return false;
    }
    QSqlQuery q(db);
    bool ok = true;
    for (const QString &sql : {QStringLiteral("DELETE FROM bookmarks WHERE book_id = ?"),
                               QStringLiteral("DELETE FROM progress WHERE book_id = ?"),
                               QStringLiteral("DELETE FROM books WHERE id = ?")}) {
        q.prepare(sql);
        q.addBindValue(bookId);
        if (!q.exec()) {
            if (error)
                *error = sqlError(q);
            ok = false;
            break;
        }
    }
    if (!ok) {
        db.rollback();
        return false;
    }
    if (!db.commit()) {
        if (error)
            *error = db.lastError().text();
        db.rollback();
        return false;
    }
    return true;
}

bool Catalog::bookExistsByHash(const QString &contentHash, QString *existingId) const
{
    if (!isOpen())
        return false;
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    q.prepare(QStringLiteral("SELECT id FROM books WHERE content_hash = ?"));
    q.addBindValue(contentHash);
    if (q.exec() && q.next()) {
        if (existingId)
            *existingId = q.value(0).toString();
        return true;
    }
    return false;
}

Book Catalog::bookFromQuery(const QSqlQuery &q) const
{
    Book b;
    b.id = q.value(QStringLiteral("id")).toString();
    b.contentHash = q.value(QStringLiteral("content_hash")).toString();
    b.title = q.value(QStringLiteral("title")).toString();
    b.authors = authorsFromJson(q.value(QStringLiteral("authors")).toString());
    b.language = q.value(QStringLiteral("language")).toString();
    b.publisher = q.value(QStringLiteral("publisher")).toString();
    b.narrator = q.value(QStringLiteral("narrator")).toString();
    b.date = q.value(QStringLiteral("date")).toString();
    b.durationSeconds = q.value(QStringLiteral("duration_seconds")).toDouble();
    b.type = dtbTypeFromString(q.value(QStringLiteral("dtb_type")).toString());
    b.libraryPath = q.value(QStringLiteral("library_path")).toString();
    b.nccRelPath = q.value(QStringLiteral("ncc_rel_path")).toString();
    b.importDate = QDateTime::fromString(q.value(QStringLiteral("import_date")).toString(), Qt::ISODate);
    b.coverPath = q.value(QStringLiteral("cover_path")).toString();
    b.setInfo = q.value(QStringLiteral("set_info")).toString();
    b.volumeLabel = q.value(QStringLiteral("volume_label")).toString();
    b.coverSource = q.value(QStringLiteral("cover_source")).toString();
    b.originalCoverPath = q.value(QStringLiteral("original_cover_path")).toString();
    b.isPartial = q.value(QStringLiteral("is_partial")).toInt() != 0;
    b.warnings = authorsFromJson(q.value(QStringLiteral("warnings")).toString());
    const QString extraJson = q.value(QStringLiteral("extra_metadata")).toString();
    const QJsonDocument extraDoc = QJsonDocument::fromJson(extraJson.toUtf8());
    if (extraDoc.isObject()) {
        const QJsonObject obj = extraDoc.object();
        for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
            b.extraMetadata.insert(it.key(), it.value().toString());
    }
    return b;
}

std::optional<Book> Catalog::bookById(const QString &bookId) const
{
    if (!isOpen())
        return std::nullopt;
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    q.prepare(QStringLiteral("SELECT * FROM books WHERE id = ?"));
    q.addBindValue(bookId);
    if (!q.exec() || !q.next())
        return std::nullopt;
    return bookFromQuery(q);
}

QVector<Book> Catalog::allBooks() const
{
    QVector<Book> out;
    if (!isOpen())
        return out;
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    if (!q.exec(QStringLiteral("SELECT * FROM books ORDER BY title COLLATE NOCASE, id")))
        return out;
    while (q.next())
        out.append(bookFromQuery(q));
    return out;
}

bool Catalog::saveCoverInfo(const QString &bookId, const QString &coverPath,
                            const QString &coverSource, const QString &originalCoverPath,
                            QString *error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("catalogus is niet geopend");
        return false;
    }
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    q.prepare(QStringLiteral(
        "UPDATE books SET cover_path = ?, cover_source = ?, original_cover_path = ? WHERE id = ?"));
    q.addBindValue(coverPath);
    q.addBindValue(coverSource);
    q.addBindValue(originalCoverPath);
    q.addBindValue(bookId);
    if (!q.exec()) {
        if (error)
            *error = sqlError(q);
        return false;
    }
    if (q.numRowsAffected() == 0) {
        if (error)
            *error = QStringLiteral("boek niet gevonden in catalogus");
        return false;
    }
    return true;
}

bool Catalog::saveProgress(const QString &bookId, const PlaybackPosition &position, QString *error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("catalogus is niet geopend");
        return false;
    }
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    q.prepare(QStringLiteral(
        "INSERT INTO progress (book_id, phrase_index, clip_index, offset_seconds, updated_at) "
        "VALUES (?, ?, ?, ?, ?) "
        "ON CONFLICT(book_id) DO UPDATE SET phrase_index=excluded.phrase_index, "
        "clip_index=excluded.clip_index, offset_seconds=excluded.offset_seconds, "
        "updated_at=excluded.updated_at"));
    q.addBindValue(bookId);
    q.addBindValue(position.phraseIndex);
    q.addBindValue(position.clipIndex);
    q.addBindValue(position.offsetSeconds);
    q.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    if (!q.exec()) {
        if (error)
            *error = sqlError(q);
        return false;
    }
    return true;
}

std::optional<PlaybackPosition> Catalog::loadProgress(const QString &bookId) const
{
    if (!isOpen())
        return std::nullopt;
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    q.prepare(QStringLiteral(
        "SELECT phrase_index, clip_index, offset_seconds FROM progress WHERE book_id = ?"));
    q.addBindValue(bookId);
    if (!q.exec() || !q.next())
        return std::nullopt;
    PlaybackPosition p;
    p.phraseIndex = q.value(0).toInt();
    p.clipIndex = q.value(1).toInt();
    p.offsetSeconds = q.value(2).toDouble();
    return p;
}

qint64 Catalog::addBookmark(const Bookmark &bookmark, QString *error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("catalogus is niet geopend");
        return -1;
    }
    QSqlDatabase db = QSqlDatabase::database(connName_, false);
    if (!db.transaction()) {
        if (error)
            *error = db.lastError().text();
        return -1;
    }
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO bookmarks (book_id, kind, label, phrase_index, clip_index, offset_seconds, created_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(bookmark.bookId);
    q.addBindValue(bookmarkKindToString(bookmark.kind));
    q.addBindValue(bookmark.label);
    q.addBindValue(bookmark.position.phraseIndex);
    q.addBindValue(bookmark.position.clipIndex);
    q.addBindValue(bookmark.position.offsetSeconds);
    q.addBindValue((bookmark.created.isValid() ? bookmark.created : QDateTime::currentDateTimeUtc())
                       .toString(Qt::ISODate));
    if (!q.exec()) {
        if (error)
            *error = sqlError(q);
        db.rollback();
        return -1;
    }
    const qint64 id = q.lastInsertId().toLongLong();
    if (bookmark.kind == BookmarkKind::Automatic) {
        // Keep only the most recent automatic bookmarks per book; manual ones stay untouched.
        QSqlQuery prune(db);
        prune.prepare(QStringLiteral(
            "DELETE FROM bookmarks WHERE book_id = ? AND kind = 'automatic' AND id NOT IN ("
            "SELECT id FROM bookmarks WHERE book_id = ? AND kind = 'automatic' "
            "ORDER BY created_at DESC, id DESC LIMIT ?)"));
        prune.addBindValue(bookmark.bookId);
        prune.addBindValue(bookmark.bookId);
        prune.addBindValue(kMaxAutomaticBookmarksPerBook);
        if (!prune.exec()) {
            if (error)
                *error = sqlError(prune);
            db.rollback();
            return -1;
        }
    }
    if (!db.commit()) {
        if (error)
            *error = db.lastError().text();
        db.rollback();
        return -1;
    }
    return id;
}

bool Catalog::removeBookmark(qint64 id, QString *error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("catalogus is niet geopend");
        return false;
    }
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    q.prepare(QStringLiteral("DELETE FROM bookmarks WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec()) {
        if (error)
            *error = sqlError(q);
        return false;
    }
    return true;
}

bool Catalog::renameBookmark(qint64 id, const QString &label, QString *error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("catalogus is niet geopend");
        return false;
    }
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    q.prepare(QStringLiteral("UPDATE bookmarks SET label = ? WHERE id = ?"));
    q.addBindValue(label);
    q.addBindValue(id);
    if (!q.exec()) {
        if (error)
            *error = sqlError(q);
        return false;
    }
    return true;
}

QVector<Bookmark> Catalog::bookmarks(const QString &bookId) const
{
    QVector<Bookmark> out;
    if (!isOpen())
        return out;
    QSqlQuery q(QSqlDatabase::database(connName_, false));
    q.prepare(QStringLiteral(
        "SELECT id, book_id, kind, label, phrase_index, clip_index, offset_seconds, created_at "
        "FROM bookmarks WHERE book_id = ? ORDER BY phrase_index, clip_index, offset_seconds, id"));
    q.addBindValue(bookId);
    if (!q.exec())
        return out;
    while (q.next()) {
        Bookmark b;
        b.id = q.value(0).toLongLong();
        b.bookId = q.value(1).toString();
        b.kind = bookmarkKindFromString(q.value(2).toString());
        b.label = q.value(3).toString();
        b.position.phraseIndex = q.value(4).toInt();
        b.position.clipIndex = q.value(5).toInt();
        b.position.offsetSeconds = q.value(6).toDouble();
        b.created = QDateTime::fromString(q.value(7).toString(), Qt::ISODate);
        out.append(b);
    }
    return out;
}

} // namespace daisy
