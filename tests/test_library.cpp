#include "test_support.h"

#include <QtTest/QtTest>

#include "daisy/book_loader.h"
#include "library/catalog.h"
#include "library/cover_manager.h"
#include "library/import_service.h"
#include "library/settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cmath>

using namespace daisy;
using namespace daisy::test;

class TestLibrary : public QObject {
    Q_OBJECT
private slots:
    void catalogCrudProgressAndBookmarks();
    void catalogLimitsAutomaticBookmarks();
    void catalogMigratesV1Database();
    void catalogMigratesV2Database();
    void settingsPersistenceAndTheme();
    void coverDetectionPriorities();
    void importServiceAtomicAndDedupe();
    void importServiceMultiBookAndInvalid();
    void importServiceDirectoryAndRemove();
    void importServiceCodecDiagnostics();
};

static Book sampleBook(const QString &id = QStringLiteral("book1"), const QString &hash = QStringLiteral("hash1"))
{
    Book b;
    b.id = id;
    b.contentHash = hash;
    b.title = QStringLiteral("Titel één");
    b.authors = {QStringLiteral("Auteur A"), QStringLiteral("Auteur B")};
    b.language = QStringLiteral("nl");
    b.publisher = QStringLiteral("Uitgever");
    b.narrator = QStringLiteral("Stem");
    b.date = QStringLiteral("2026");
    b.durationSeconds = 123.5;
    b.type = DtbType::AudioFullText;
    b.libraryPath = QStringLiteral("/tmp/libraries/") + id;
    b.nccRelPath = QStringLiteral("ncc.html");
    b.importDate = QDateTime::fromString(QStringLiteral("2026-12-23T10:00:00Z"), Qt::ISODate);
    b.coverPath = QStringLiteral("/tmp/covers/") + id + QStringLiteral(".png");
    b.coverSource = QStringLiteral("package");
    b.originalCoverPath = QStringLiteral("/tmp/covers/") + id + QStringLiteral(".original.png");
    b.setInfo = QStringLiteral("1 van 2");
    b.volumeLabel = QStringLiteral("1 van 2");
    b.isPartial = true;
    b.warnings = {QStringLiteral("waarschuwing 1"), QStringLiteral("waarschuwing 2")};
    b.extraMetadata.insert(QStringLiteral("ncc:generator"), QStringLiteral("test"));
    return b;
}

void TestLibrary::catalogCrudProgressAndBookmarks()
{
    QTemporaryDir tmp;
    const QString dbPath = tmp.filePath(QStringLiteral("nested/data/catalog.sqlite"));
    QString err;
    Catalog cat(QStringLiteral("test-cat-crud"));
    QVERIFY2(cat.open(dbPath, &err), qPrintable(err));
    QVERIFY(cat.isOpen());
    QCOMPARE(cat.schemaVersion(), Catalog::kSchemaVersion);
    QVERIFY(QFileInfo::exists(dbPath));

    Book b = sampleBook();
    QVERIFY2(cat.upsertBook(b, &err), qPrintable(err));
    QString existingId;
    QVERIFY(cat.bookExistsByHash(QStringLiteral("hash1"), &existingId));
    QCOMPARE(existingId, QStringLiteral("book1"));
    QVERIFY(!cat.bookExistsByHash(QStringLiteral("other")));
    auto loaded = cat.bookById(QStringLiteral("book1"));
    QVERIFY(loaded.has_value());
    QCOMPARE(loaded->title, b.title);
    QCOMPARE(loaded->authors, b.authors);
    QCOMPARE(loaded->language, b.language);
    QCOMPARE(loaded->durationSeconds, b.durationSeconds);
    QCOMPARE(loaded->type, b.type);
    QCOMPARE(loaded->libraryPath, b.libraryPath);
    QCOMPARE(loaded->coverSource, b.coverSource);
    QCOMPARE(loaded->originalCoverPath, b.originalCoverPath);
    QCOMPARE(loaded->isPartial, true);
    QCOMPARE(loaded->warnings, b.warnings);
    QCOMPARE(loaded->extraMetadata.value(QStringLiteral("ncc:generator")), QStringLiteral("test"));
    QVERIFY(!cat.bookById(QStringLiteral("missing")).has_value());

    // Upsert updates fields and cover info.
    b.title = QStringLiteral("Nieuwe titel");
    b.coverPath = QStringLiteral("/tmp/newcover.png");
    b.coverSource = QStringLiteral("user");
    QVERIFY(cat.upsertBook(b, &err));
    QVERIFY(cat.saveCoverInfo(b.id, QStringLiteral("/tmp/other.png"), QStringLiteral("google"),
                              QStringLiteral("/tmp/orig.png"), &err));
    loaded = cat.bookById(QStringLiteral("book1"));
    QVERIFY(loaded.has_value());
    QCOMPARE(loaded->title, QStringLiteral("Nieuwe titel"));
    QCOMPARE(loaded->coverPath, QStringLiteral("/tmp/other.png"));
    QCOMPARE(loaded->coverSource, QStringLiteral("google"));
    QCOMPARE(loaded->originalCoverPath, QStringLiteral("/tmp/orig.png"));
    QVERIFY(!cat.saveCoverInfo(QStringLiteral("nope"), QStringLiteral("a"), QStringLiteral("b"),
                               QStringLiteral("c"), &err));

    Book b2 = sampleBook(QStringLiteral("book2"), QStringLiteral("hash2"));
    b2.title = QStringLiteral("Aaa tweede");
    QVERIFY(cat.upsertBook(b2));
    QCOMPARE(cat.allBooks().size(), 2);
    QCOMPARE(cat.allBooks().at(0).title, QStringLiteral("Aaa tweede"));

    PlaybackPosition pos{3, 1, 1.25};
    QVERIFY(cat.saveProgress(b.id, pos, &err));
    auto loadedPos = cat.loadProgress(b.id);
    QVERIFY(loadedPos.has_value());
    QCOMPARE(loadedPos->phraseIndex, 3);
    QCOMPARE(loadedPos->clipIndex, 1);
    QVERIFY(std::abs(loadedPos->offsetSeconds - 1.25) < 1e-6);
    QVERIFY(!cat.loadProgress(QStringLiteral("missing")).has_value());
    // Update progress.
    pos = PlaybackPosition{4, 0, 0.5};
    QVERIFY(cat.saveProgress(b.id, pos));
    QCOMPARE(cat.loadProgress(b.id)->phraseIndex, 4);

    QCOMPARE(bookmarkKindToString(BookmarkKind::Manual), QStringLiteral("manual"));
    QCOMPARE(bookmarkKindToString(BookmarkKind::Automatic), QStringLiteral("automatic"));
    QCOMPARE(bookmarkKindFromString(QStringLiteral("automatic")), BookmarkKind::Automatic);
    QCOMPARE(bookmarkKindFromString(QStringLiteral("manual")), BookmarkKind::Manual);
    QCOMPARE(bookmarkKindFromString(QStringLiteral("iets anders")), BookmarkKind::Manual);

    Bookmark bm;
    bm.bookId = b.id;
    bm.kind = BookmarkKind::Manual;
    bm.label = QStringLiteral("Mijn bladwijzer");
    bm.position = PlaybackPosition{2, 0, 0.25};
    const qint64 bmId = cat.addBookmark(bm, &err);
    QVERIFY2(bmId > 0, qPrintable(err));
    QVERIFY(!cat.bookmarks(b.id).at(0).isAutomatic());
    Bookmark bm2 = bm;
    bm2.label = QStringLiteral("Tweede");
    bm2.position = PlaybackPosition{1, 0, 0.1};
    const qint64 bm2Id = cat.addBookmark(bm2);
    QVERIFY(bm2Id > 0);
    Bookmark autoBm;
    autoBm.bookId = b.id;
    autoBm.kind = BookmarkKind::Automatic;
    autoBm.label = QStringLiteral("Afspelen — Passage 1 — 0:00");
    autoBm.position = PlaybackPosition{0, 0, 0.0};
    const qint64 autoId = cat.addBookmark(autoBm, &err);
    QVERIFY2(autoId > 0, qPrintable(err));
    const auto marks = cat.bookmarks(b.id);
    QCOMPARE(marks.size(), 3);
    QCOMPARE(marks.at(0).id, autoId);
    QCOMPARE(marks.at(0).kind, BookmarkKind::Automatic);
    QVERIFY(marks.at(0).isAutomatic());
    QCOMPARE(marks.at(1).position.phraseIndex, 1); // ordered by position
    QCOMPARE(marks.at(1).kind, BookmarkKind::Manual);
    QCOMPARE(marks.at(2).label, QStringLiteral("Mijn bladwijzer"));
    QCOMPARE(marks.at(2).kind, BookmarkKind::Manual);
    QVERIFY(cat.renameBookmark(bmId, QStringLiteral("Hernoemd"), &err));
    QVERIFY(cat.removeBookmark(bm2Id, &err));
    QCOMPARE(cat.bookmarks(b.id).size(), 2);
    QVERIFY(cat.removeBookmark(999999, &err)); // deleting a missing bookmark is a harmless no-op
    cat.close();
    QVERIFY(!cat.isOpen());

    // Reopen persists everything including bookmark kinds; deleting a book cascades progress/bookmarks.
    Catalog cat2(QStringLiteral("test-cat-crud-2"));
    QVERIFY2(cat2.open(dbPath, &err), qPrintable(err));
    QVERIFY(cat2.bookById(b.id).has_value());
    const auto persisted = cat2.bookmarks(b.id);
    QCOMPARE(persisted.size(), 2);
    QCOMPARE(persisted.at(0).kind, BookmarkKind::Automatic);
    QVERIFY(persisted.at(1).kind == BookmarkKind::Manual);
    QCOMPARE(persisted.at(1).label, QStringLiteral("Hernoemd"));
    QVERIFY(cat2.loadProgress(b.id).has_value());
    QVERIFY(cat2.removeBook(b.id, &err));
    QVERIFY(!cat2.bookById(b.id).has_value());
    QVERIFY(cat2.bookmarks(b.id).isEmpty());
    QVERIFY(!cat2.loadProgress(b.id).has_value());
    QCOMPARE(cat2.allBooks().size(), 1);
}

void TestLibrary::catalogLimitsAutomaticBookmarks()
{
    QTemporaryDir tmp;
    const QString dbPath = tmp.filePath(QStringLiteral("cat.sqlite"));
    Catalog cat(QStringLiteral("test-cat-auto-limit"));
    QString err;
    QVERIFY2(cat.open(dbPath, &err), qPrintable(err));
    const Book b = sampleBook(QStringLiteral("limit1"), QStringLiteral("limit-hash"));
    QVERIFY2(cat.upsertBook(b, &err), qPrintable(err));

    Bookmark manual;
    manual.bookId = b.id;
    manual.kind = BookmarkKind::Manual;
    manual.label = QStringLiteral("Vast");
    manual.position = PlaybackPosition{0, 0, 0.0};
    manual.created = QDateTime::fromString(QStringLiteral("2026-01-01T00:00:00Z"), Qt::ISODate);
    QVERIFY(cat.addBookmark(manual, &err) > 0);

    for (int i = 0; i < 7; ++i) {
        Bookmark autoBm;
        autoBm.bookId = b.id;
        autoBm.kind = BookmarkKind::Automatic;
        autoBm.label = QStringLiteral("Auto %1").arg(i);
        autoBm.position = PlaybackPosition{i + 1, 0, 0.0};
        autoBm.created = manual.created.addSecs(i + 1);
        QVERIFY2(cat.addBookmark(autoBm, &err) > 0, qPrintable(err));
    }

    const auto marks = cat.bookmarks(b.id);
    int automatic = 0;
    QStringList autoLabels;
    bool hasManual = false;
    for (const Bookmark &bm : marks) {
        if (bm.isAutomatic()) {
            ++automatic;
            autoLabels << bm.label;
        } else if (bm.kind == BookmarkKind::Manual && bm.label == QLatin1String("Vast")) {
            hasManual = true;
        }
    }
    QCOMPARE(automatic, Catalog::kMaxAutomaticBookmarksPerBook);
    QVERIFY(hasManual);
    for (int i = 2; i < 7; ++i)
        QVERIFY2(autoLabels.contains(QStringLiteral("Auto %1").arg(i)), qPrintable(autoLabels.join(QLatin1String(", "))));
    QVERIFY(!autoLabels.contains(QStringLiteral("Auto 0")));
    QVERIFY(!autoLabels.contains(QStringLiteral("Auto 1")));
}

void TestLibrary::catalogMigratesV1Database()
{
    QTemporaryDir tmp;
    const QString dbPath = tmp.filePath(QStringLiteral("v1.sqlite"));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("raw-v1"));
        db.setDatabaseName(dbPath);
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE books (id TEXT PRIMARY KEY, content_hash TEXT NOT NULL UNIQUE,"
            " title TEXT NOT NULL, authors TEXT NOT NULL DEFAULT '[]', language TEXT,"
            " publisher TEXT, narrator TEXT, date TEXT, duration_seconds REAL NOT NULL DEFAULT 0,"
            " dtb_type TEXT NOT NULL, library_path TEXT NOT NULL, ncc_rel_path TEXT,"
            " import_date TEXT, cover_path TEXT, set_info TEXT, volume_label TEXT)")));
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE progress (book_id TEXT PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE,"
            " phrase_index INTEGER NOT NULL DEFAULT 0, clip_index INTEGER NOT NULL DEFAULT 0,"
            " offset_seconds REAL NOT NULL DEFAULT 0, updated_at TEXT)")));
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE bookmarks (id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " book_id TEXT NOT NULL REFERENCES books(id) ON DELETE CASCADE, label TEXT NOT NULL,"
            " phrase_index INTEGER NOT NULL DEFAULT 0, clip_index INTEGER NOT NULL DEFAULT 0,"
            " offset_seconds REAL NOT NULL DEFAULT 0, created_at TEXT)")));
        QVERIFY(q.exec(QStringLiteral(
            "INSERT INTO books (id, content_hash, title, authors, duration_seconds, dtb_type, library_path)"
            " VALUES ('old1', 'oldhash', 'Oud boek', '[\"Oude Auteur\"]', 42.0, 'audioOnly', '/tmp/old1')")));
        QVERIFY(q.exec(QStringLiteral(
            "INSERT INTO progress (book_id, phrase_index, clip_index, offset_seconds)"
            " VALUES ('old1', 7, 1, 2.5)")));
        QVERIFY(q.exec(QStringLiteral(
            "INSERT INTO bookmarks (book_id, label, phrase_index) VALUES ('old1', 'Oud merkteken', 3)")));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 1")));
        db.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("raw-v1"));

    QString err;
    Catalog cat(QStringLiteral("test-cat-migrate"));
    QVERIFY2(cat.open(dbPath, &err), qPrintable(err));
    QCOMPARE(cat.schemaVersion(), 3);
    auto b = cat.bookById(QStringLiteral("old1"));
    QVERIFY(b.has_value());
    QCOMPARE(b->title, QStringLiteral("Oud boek"));
    QCOMPARE(b->authors, QStringList({QStringLiteral("Oude Auteur")}));
    QCOMPARE(b->type, DtbType::AudioOnly);
    QVERIFY(!b->isPartial);
    QVERIFY(b->warnings.isEmpty());
    QVERIFY(b->coverSource.isEmpty());
    QVERIFY(b->originalCoverPath.isEmpty());
    QVERIFY(b->extraMetadata.isEmpty());
    auto p = cat.loadProgress(QStringLiteral("old1"));
    QVERIFY(p.has_value());
    QCOMPARE(p->phraseIndex, 7);
    const auto migratedMarks = cat.bookmarks(QStringLiteral("old1"));
    QCOMPARE(migratedMarks.size(), 1);
    QCOMPARE(migratedMarks.at(0).kind, BookmarkKind::Manual);
    QCOMPARE(migratedMarks.at(0).label, QStringLiteral("Oud merkteken"));
    // New columns are usable after migration.
    QVERIFY(cat.saveCoverInfo(QStringLiteral("old1"), QStringLiteral("c.png"),
                              QStringLiteral("user"), QStringLiteral("o.png"), &err));
    QCOMPARE(cat.bookById(QStringLiteral("old1"))->coverSource, QStringLiteral("user"));
    Book nb = sampleBook(QStringLiteral("new1"), QStringLiteral("newhash"));
    QVERIFY(cat.upsertBook(nb, &err));
    cat.close();

    // A database from a newer schema version is refused with a clear message.
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("raw-newer"));
        db.setDatabaseName(dbPath);
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 99")));
        db.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("raw-newer"));
    Catalog catNewer(QStringLiteral("test-cat-newer"));
    QVERIFY(!catNewer.open(dbPath, &err));
    QVERIFY(err.contains(QStringLiteral("nieuwere"), Qt::CaseInsensitive));
}

void TestLibrary::catalogMigratesV2Database()
{
    QTemporaryDir tmp;
    const QString dbPath = tmp.filePath(QStringLiteral("v2.sqlite"));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("raw-v2"));
        db.setDatabaseName(dbPath);
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE books (id TEXT PRIMARY KEY, content_hash TEXT NOT NULL UNIQUE,"
            " title TEXT NOT NULL, authors TEXT NOT NULL DEFAULT '[]', language TEXT,"
            " publisher TEXT, narrator TEXT, date TEXT, duration_seconds REAL NOT NULL DEFAULT 0,"
            " dtb_type TEXT NOT NULL, library_path TEXT NOT NULL, ncc_rel_path TEXT,"
            " import_date TEXT, cover_path TEXT, set_info TEXT, volume_label TEXT,"
            " cover_source TEXT, original_cover_path TEXT,"
            " is_partial INTEGER NOT NULL DEFAULT 0, warnings TEXT NOT NULL DEFAULT '[]',"
            " extra_metadata TEXT NOT NULL DEFAULT '{}')")));
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE progress (book_id TEXT PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE,"
            " phrase_index INTEGER NOT NULL DEFAULT 0, clip_index INTEGER NOT NULL DEFAULT 0,"
            " offset_seconds REAL NOT NULL DEFAULT 0, updated_at TEXT)")));
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE bookmarks (id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " book_id TEXT NOT NULL REFERENCES books(id) ON DELETE CASCADE, label TEXT NOT NULL,"
            " phrase_index INTEGER NOT NULL DEFAULT 0, clip_index INTEGER NOT NULL DEFAULT 0,"
            " offset_seconds REAL NOT NULL DEFAULT 0, created_at TEXT)")));
        QVERIFY(q.exec(QStringLiteral("CREATE INDEX idx_books_title ON books(title)")));
        QVERIFY(q.exec(QStringLiteral("CREATE INDEX idx_bookmarks_book ON bookmarks(book_id)")));
        QVERIFY(q.exec(QStringLiteral(
            "INSERT INTO books (id, content_hash, title, authors, duration_seconds, dtb_type, library_path)"
            " VALUES ('v2book', 'v2hash', 'Versie 2 boek', '[]', 12.0, 'audioOnly', '/tmp/v2book')")));
        QVERIFY(q.exec(QStringLiteral(
            "INSERT INTO bookmarks (book_id, label, phrase_index) VALUES ('v2book', 'Bestaand', 2)")));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 2")));
        db.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("raw-v2"));

    QString err;
    Catalog cat(QStringLiteral("test-cat-migrate-v2"));
    QVERIFY2(cat.open(dbPath, &err), qPrintable(err));
    QCOMPARE(cat.schemaVersion(), Catalog::kSchemaVersion);
    QCOMPARE(cat.schemaVersion(), 3);
    const auto marks = cat.bookmarks(QStringLiteral("v2book"));
    QCOMPARE(marks.size(), 1);
    QCOMPARE(marks.at(0).kind, BookmarkKind::Manual);

    Bookmark autoMark;
    autoMark.bookId = QStringLiteral("v2book");
    autoMark.kind = BookmarkKind::Automatic;
    autoMark.label = QStringLiteral("Slaaptimer — Passage 3 — 0:10");
    autoMark.position = PlaybackPosition{2, 0, 10.0};
    QVERIFY(cat.addBookmark(autoMark, &err) > 0);
    QCOMPARE(cat.bookmarks(QStringLiteral("v2book")).size(), 2);
    QCOMPARE(cat.bookmarks(QStringLiteral("v2book")).at(1).kind, BookmarkKind::Automatic);
    cat.close();
}

void TestLibrary::settingsPersistenceAndTheme()
{
    QTemporaryDir tmp;
    const QString ini = tmp.filePath(QStringLiteral("settings.ini"));
    ReaderTheme theme;
    theme.fontSize = 26;
    theme.lineHeight = 1.8;
    theme.letterSpacing = 1.5;
    theme.columnWidth = 640;
    theme.textColor = QStringLiteral("#222222");
    theme.backgroundColor = QStringLiteral("#ffffff");
    theme.highContrast = false;
    {
        Settings s(ini);
        s.setReaderTheme(theme);
        s.setVolume(0.65);
        s.setMuted(true);
        s.setJumpSeconds(300);
        s.setLibraryViewMode(QStringLiteral("list"));
        s.setLibrarySort(QStringLiteral("author"));
        s.setLastBookId(QStringLiteral("book-xyz"));
        s.setFollowText(false);
        s.setCoverSearchNoticeAcknowledged(true);
        s.setAppTheme(AppTheme::Dark);
        s.sync();
    }
    {
        Settings s(ini);
        QCOMPARE(s.readerTheme(), theme);
        QCOMPARE(s.appTheme(), AppTheme::Dark);
        QCOMPARE(appThemeToString(AppTheme::Dark), QStringLiteral("dark"));
        QCOMPARE(appThemeFromString(QStringLiteral("light")), AppTheme::Light);
        QCOMPARE(appThemeFromString(QStringLiteral("onbekend")), AppTheme::System);
        QCOMPARE(s.volume(), 0.65);
        QCOMPARE(s.muted(), true);
        QCOMPARE(s.jumpSeconds(), 300);
        QCOMPARE(s.libraryViewMode(), QStringLiteral("list"));
        QCOMPARE(s.librarySort(), QStringLiteral("author"));
        QCOMPARE(s.lastBookId(), QStringLiteral("book-xyz"));
        QCOMPARE(s.followText(), false);
        QCOMPARE(s.coverSearchNoticeAcknowledged(), true);
        QVERIFY(s.readerTheme().effectiveTextColor() == QStringLiteral("#222222"));
        const QString css = readerThemeCss(s.readerTheme());
        QVERIFY(css.contains(QStringLiteral("font-size: 26pt")));
        QVERIFY(css.contains(QStringLiteral("line-height: 180%")));
        QVERIFY(css.contains(QStringLiteral("#222222")));
    }
    {
        // Clamping and high contrast overrides.
        Settings s(ini);
        ReaderTheme t;
        t.fontSize = 500;
        t.lineHeight = 9.0;
        t.letterSpacing = 100;
        t.columnWidth = 99999;
        t.textColor = QStringLiteral("not-a-color");
        t.backgroundColor = QStringLiteral("#badbad");
        t.highContrast = true;
        s.setReaderTheme(t);
        s.setJumpSeconds(5);
        QCOMPARE(s.jumpSeconds(), 30);
        s.setJumpSeconds(999);
        QCOMPARE(s.jumpSeconds(), 300);
        const ReaderTheme r = s.readerTheme();
        QCOMPARE(r.fontSize, 48);
        QCOMPARE(r.lineHeight, 3.0);
        QCOMPARE(r.letterSpacing, 6.0);
        QCOMPARE(r.columnWidth, 2000);
        QVERIFY(r.highContrast);
        QCOMPARE(r.effectiveTextColor(), QStringLiteral("#ffffff"));
        QCOMPARE(r.effectiveBackgroundColor(), QStringLiteral("#000000"));
        QCOMPARE(r.effectiveLinkColor(), QStringLiteral("#ffff00"));
        const QString css = readerThemeCss(r);
        QVERIFY(css.contains(QStringLiteral("#ffffff")));
        QVERIFY(css.contains(QStringLiteral("#000000")));
        QVERIFY(css.contains(QStringLiteral("#ffff00")));
        QVERIFY(!s.appDataDir().isEmpty());
        QVERIFY(!s.cacheDir().isEmpty());
        s.setAppTheme(AppTheme::Light);
        QCOMPARE(s.appTheme(), AppTheme::Light);
        s.setAppTheme(AppTheme::System);
        QCOMPARE(s.appTheme(), AppTheme::System);
    }
}

void TestLibrary::coverDetectionPriorities()
{
    QTemporaryDir tmp;
    {
        SyntheticBookOptions opts;
        opts.type = DtbType::AudioFullText;
        opts.packageCover = true;
        opts.titleDocumentCover = true;
        const QString root = tmp.filePath(QStringLiteral("book-both"));
        writeSyntheticBook(root, opts);
        LoadedBook loaded = loadBookPackage(root);
        QVERIFY(loaded.valid);
        CoverManager cm(tmp.filePath(QStringLiteral("appdata")));
        const auto pkg = cm.detectPackageCover(loaded);
        QVERIFY(pkg.has_value());
        QCOMPARE(pkg->source, QStringLiteral("package"));
        QVERIFY(pkg->detail.contains(QStringLiteral("cover.png")));
        QImage img;
        QVERIFY(CoverManager::validateImageBytes(pkg->data, &img));
        const auto title = cm.detectTitleDocumentCover(loaded);
        QVERIFY(title.has_value());
        QCOMPARE(title->source, QStringLiteral("title"));
        QVERIFY(title->detail.contains(QStringLiteral("title.xhtml")));
        const auto overall = cm.detectCover(loaded);
        QVERIFY(overall.has_value());
        QCOMPARE(overall->source, QStringLiteral("package"));
    }
    {
        SyntheticBookOptions opts;
        opts.type = DtbType::AudioFullText;
        opts.packageCover = false;
        opts.titleDocumentCover = true;
        const QString root = tmp.filePath(QStringLiteral("book-title"));
        writeSyntheticBook(root, opts);
        LoadedBook loaded = loadBookPackage(root);
        QVERIFY(loaded.valid);
        CoverManager cm(tmp.filePath(QStringLiteral("appdata")));
        QVERIFY(!cm.detectPackageCover(loaded).has_value());
        const auto overall = cm.detectCover(loaded);
        QVERIFY(overall.has_value());
        QCOMPARE(overall->source, QStringLiteral("title"));
        QImage img;
        QVERIFY(CoverManager::validateImageBytes(overall->data, &img));
    }
    {
        // Cover image referenced from ncc.html when no title XHTML exists.
        SyntheticBookOptions opts;
        opts.type = DtbType::AudioOnly;
        const QString root = tmp.filePath(QStringLiteral("book-ncc-cover"));
        writeSyntheticBook(root, opts);
        writeFile(root + QStringLiteral("/images/ncc_omslag.png"), makePngBytes(100, 120, 5));
        QFile f(root + QStringLiteral("/ncc.html"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QByteArray ncc = f.readAll();
        f.close();
        ncc.replace("</body>", "<p><img src=\"images/ncc_omslag.png\" alt=\"Omslag\"/></p></body>");
        writeFile(root + QStringLiteral("/ncc.html"), ncc);
        LoadedBook loaded = loadBookPackage(root);
        QVERIFY(loaded.valid);
        CoverManager cm(tmp.filePath(QStringLiteral("appdata")));
        const auto overall = cm.detectCover(loaded);
        QVERIFY(overall.has_value());
        QCOMPARE(overall->source, QStringLiteral("title"));
        QVERIFY(overall->detail.contains(QStringLiteral("ncc.html")));
    }
    {
        // No cover anywhere -> fallback generated card; apply and validate.
        SyntheticBookOptions opts;
        opts.type = DtbType::AudioOnly;
        const QString root = tmp.filePath(QStringLiteral("book-plain"));
        writeSyntheticBook(root, opts);
        LoadedBook loaded = loadBookPackage(root);
        QVERIFY(loaded.valid);
        CoverManager cm(tmp.filePath(QStringLiteral("appdata")));
        QVERIFY(!cm.detectCover(loaded).has_value());
        QString saved, err;
        loaded.book.id = QStringLiteral("plain1");
        QVERIFY2(cm.applyGeneratedCover(loaded.book, &saved, &err), qPrintable(err));
        QVERIFY(QFileInfo::exists(saved));
        QImage img;
        QVERIFY2(CoverManager::loadValidatedImage(saved, &img, &err), qPrintable(err));
        QCOMPARE(img.size(), QSize(600, 600));
    }
    {
        // Embedded ID3 APIC cover in an audio file (requires ffmpeg to synthesise).
        const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        if (!ffmpeg.isEmpty()) {
            SyntheticBookOptions opts;
            opts.type = DtbType::AudioOnly;
            const QString root = tmp.filePath(QStringLiteral("book-audio-cover"));
            writeSyntheticBook(root, opts);
            const QString wav = root + QStringLiteral("/audio/wav1.wav");
            const QString cover = tmp.filePath(QStringLiteral("id3cover.png"));
            const QString mp3 = tmp.filePath(QStringLiteral("embedded.mp3"));
            writeFile(cover, makePngBytes(96, 96, 9));
            QProcess p;
            p.start(ffmpeg, {QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                             QStringLiteral("-y"), QStringLiteral("-i"), wav, QStringLiteral("-i"), cover,
                             QStringLiteral("-map"), QStringLiteral("0:a"), QStringLiteral("-map"), QStringLiteral("1:v"),
                             QStringLiteral("-c:a"), QStringLiteral("libmp3lame"), QStringLiteral("-b:a"), QStringLiteral("64k"),
                             QStringLiteral("-c:v"), QStringLiteral("png"), QStringLiteral("-disposition:v"),
                             QStringLiteral("attached_pic"), QStringLiteral("-id3v2_version"), QStringLiteral("3"), mp3});
            const bool ok = p.waitForFinished(30000) && p.exitStatus() == QProcess::NormalExit &&
                            p.exitCode() == 0 && QFileInfo(mp3).size() > 100;
            if (ok) {
                QVERIFY(QFile::remove(wav));
                QVERIFY(QFile::copy(mp3, wav));
                LoadedBook loaded = loadBookPackage(root);
                QVERIFY(loaded.valid);
                CoverManager cm(tmp.filePath(QStringLiteral("appdata")));
                const auto embedded = cm.detectEmbeddedAudioCover(loaded);
                QVERIFY2(embedded.has_value(), "ID3 APIC cover should be detected");
                QCOMPARE(embedded->source, QStringLiteral("audio"));
                QImage img;
                QVERIFY(CoverManager::validateImageBytes(embedded->data, &img));
                QCOMPARE(img.size(), QSize(96, 96));
            } else {
                qWarning("ffmpeg could not create an ID3 APIC fixture; embedded cover test skipped");
            }
        }
    }
}

void TestLibrary::importServiceAtomicAndDedupe()
{
    QTemporaryDir tmp;
    const QString appData = tmp.filePath(QStringLiteral("appdata"));
    const QString booksDir = tmp.filePath(QStringLiteral("library/books"));
    const QString stagingDir = tmp.filePath(QStringLiteral("cache/staging"));
    Catalog catalog(QStringLiteral("test-import-1"));
    QString err;
    QVERIFY2(catalog.open(appData + QStringLiteral("/catalog.sqlite"), &err), qPrintable(err));
    CoverManager covers(appData);
    ImportService svc(&catalog, &covers, booksDir, stagingDir);

    SyntheticBookOptions opts;
    opts.type = DtbType::AudioFullText;
    opts.title = QStringLiteral("Importboek Eén");
    opts.packageCover = true;
    const QString src = tmp.filePath(QStringLiteral("src/import1"));
    writeSyntheticBook(src, opts);
    const QString zip1 = tmp.filePath(QStringLiteral("import1.zip"));
    QVERIFY(writeZip(zip1, collectZipEntries(src, QStringLiteral("ImportboekEén"))));

    ImportResult r = svc.importPath(zip1);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(!r.duplicate);
    QCOMPARE(r.importedBookIds.size(), 1);
    QVERIFY(!r.bookId.isEmpty());
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
    auto b = catalog.bookById(r.bookId);
    QVERIFY(b.has_value());
    QCOMPARE(b->title, QStringLiteral("Importboek Eén"));
    QCOMPARE(b->type, DtbType::AudioFullText);
    QVERIFY(b->libraryPath.startsWith(booksDir));
    QVERIFY(QFileInfo::exists(b->libraryPath + QStringLiteral("/ncc.html")));
    QVERIFY(QFileInfo::exists(b->libraryPath + QStringLiteral("/.daisy/diagnostics.json")));
    QVERIFY(QFileInfo::exists(b->coverPath));
    QVERIFY(QFileInfo::exists(b->originalCoverPath));
    QCOMPARE(b->coverSource, QStringLiteral("package"));
    QImage coverImg;
    QVERIFY(CoverManager::loadValidatedImage(b->coverPath, &coverImg, &err));
    QCOMPARE(coverImg.size(), QSize(600, 600));

    // Idempotent duplicate import does not duplicate the catalog entry.
    r = svc.importPath(zip1);
    QVERIFY(r.ok);
    QVERIFY(r.duplicate);
    QCOMPARE(catalog.allBooks().size(), 1);
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    // Same title, different content: must not lose the valid other book.
    SyntheticBookOptions opts2 = opts;
    opts2.type = DtbType::AudioOnly;
    opts2.packageCover = false;
    const QString src2 = tmp.filePath(QStringLiteral("src/import2"));
    writeSyntheticBook(src2, opts2);
    const QString zip2 = tmp.filePath(QStringLiteral("import2.zip"));
    QVERIFY(writeZip(zip2, collectZipEntries(src2)));
    r = svc.importPath(zip2);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(!r.duplicate);
    QCOMPARE(catalog.allBooks().size(), 2);
    auto b2 = catalog.bookById(r.bookId);
    QVERIFY(b2.has_value());
    QCOMPARE(b2->title, QStringLiteral("Importboek Eén"));
    QCOMPARE(b2->type, DtbType::AudioOnly);
    QCOMPARE(b2->coverSource, QStringLiteral("generated"));
    QVERIFY(b2->originalCoverPath.isEmpty());
    QVERIFY(QFileInfo::exists(b2->coverPath));
    QVERIFY(b2->id != b->id);
}

void TestLibrary::importServiceMultiBookAndInvalid()
{
    QTemporaryDir tmp;
    const QString appData = tmp.filePath(QStringLiteral("appdata"));
    const QString booksDir = tmp.filePath(QStringLiteral("library/books"));
    const QString stagingDir = tmp.filePath(QStringLiteral("cache/staging"));
    Catalog catalog(QStringLiteral("test-import-2"));
    QString err;
    QVERIFY2(catalog.open(appData + QStringLiteral("/catalog.sqlite"), &err), qPrintable(err));
    CoverManager covers(appData);
    ImportService svc(&catalog, &covers, booksDir, stagingDir);

    SyntheticBookOptions oa;
    oa.title = QStringLiteral("Multi Een");
    oa.type = DtbType::AudioFullText;
    SyntheticBookOptions ob;
    ob.title = QStringLiteral("Multi Twee");
    ob.type = DtbType::AudioOnly;
    const QString dirA = tmp.filePath(QStringLiteral("src/a"));
    const QString dirB = tmp.filePath(QStringLiteral("src/b"));
    writeSyntheticBook(dirA, oa);
    writeSyntheticBook(dirB, ob);
    const QString multiZip = tmp.filePath(QStringLiteral("multi.zip"));
    QVector<ZipSpec> entries = collectZipEntries(dirA, QStringLiteral("A"));
    entries += collectZipEntries(dirB, QStringLiteral("B"));
    QVERIFY(writeZip(multiZip, entries));

    // Without a chooser the service reports that a choice is required.
    ImportResult noChoice = svc.importPath(multiZip);
    QVERIFY(!noChoice.ok);
    QVERIFY(noChoice.needsChoice);
    QCOMPARE(noChoice.candidateTitles.size(), 2);
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    // Choosing the second book only imports that book.
    QStringList seenTitles;
    ImportResult chosen = svc.importPath(multiZip, [&](const QStringList &titles) {
        seenTitles = titles;
        return QList<int>{1};
    });
    QCOMPARE(seenTitles.size(), 2);
    QVERIFY2(chosen.ok, qPrintable(chosen.error));
    QCOMPARE(chosen.importedBookIds.size(), 1);
    QCOMPARE(catalog.allBooks().size(), 1);
    QCOMPARE(catalog.allBooks().at(0).title, QStringLiteral("Multi Twee"));
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    // Cancelling the choice leaves the catalog untouched and cleans staging.
    ImportResult cancelled = svc.importPath(multiZip, [](const QStringList &) { return QList<int>{}; });
    QVERIFY(!cancelled.ok);
    QVERIFY(cancelled.cancelled);
    QCOMPARE(catalog.allBooks().size(), 1);
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    // Invalid / non-DAISY archives get a understandable error and do not touch the catalog.
    const QString epubZip = tmp.filePath(QStringLiteral("book.epub"));
    QVERIFY(writeZip(epubZip, {
        {QStringLiteral("mimetype"), QByteArray("application/epub+zip")},
        {QStringLiteral("META-INF/container.xml"), QByteArray("<container/>")},
    }));
    ImportResult epub = svc.importPath(epubZip);
    QVERIFY(!epub.ok);
    QVERIFY(epub.error.contains(QStringLiteral("EPUB"), Qt::CaseInsensitive));
    QCOMPARE(catalog.allBooks().size(), 1);
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    // A ZIP with an NCC that is not DAISY 2.02 (unknown type) is rejected atomically.
    const QString badNccZip = tmp.filePath(QStringLiteral("badncc.zip"));
    QVERIFY(writeZip(badNccZip, {
        {QStringLiteral("ncc.html"), QByteArray("<html><head><meta name=\"dc:title\" content=\"Geen DAISY\"></head><body></body></html>")},
    }));
    ImportResult bad = svc.importPath(badNccZip);
    QVERIFY(!bad.ok);
    QVERIFY(!bad.error.isEmpty());
    QCOMPARE(catalog.allBooks().size(), 1);
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
    QVERIFY(QDir(booksDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 1);
}

void TestLibrary::importServiceDirectoryAndRemove()
{
    QTemporaryDir tmp;
    const QString appData = tmp.filePath(QStringLiteral("appdata"));
    const QString booksDir = tmp.filePath(QStringLiteral("library/books"));
    const QString stagingDir = tmp.filePath(QStringLiteral("cache/staging"));
    Catalog catalog(QStringLiteral("test-import-3"));
    QString err;
    QVERIFY2(catalog.open(appData + QStringLiteral("/catalog.sqlite"), &err), qPrintable(err));
    CoverManager covers(appData);
    ImportService svc(&catalog, &covers, booksDir, stagingDir);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Mapboek");
    opts.type = DtbType::AudioPartText;
    const QString sourceDir = tmp.filePath(QStringLiteral("mounted/book"));
    writeSyntheticBook(sourceDir, opts);
    ImportResult r = svc.importPath(sourceDir);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(!r.duplicate);
    auto b = catalog.bookById(r.bookId);
    QVERIFY(b.has_value());
    QCOMPARE(b->title, QStringLiteral("Mapboek"));
    QVERIFY(QFileInfo::exists(sourceDir + QStringLiteral("/ncc.html"))); // source untouched
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    // Add progress/bookmark and remove; files, covers and rows disappear.
    QVERIFY(catalog.saveProgress(b->id, PlaybackPosition{1, 0, 0.2}));
    Bookmark bm;
    bm.bookId = b->id;
    bm.label = QStringLiteral("Merk");
    QVERIFY(catalog.addBookmark(bm) > 0);
    const QString bookDir = b->libraryPath;
    const QString coverPath = b->coverPath;
    const Book toRemove = *b;
    ImportResult removed = svc.removeBook(toRemove);
    QVERIFY2(removed.ok, qPrintable(removed.error));
    QVERIFY(!QFileInfo::exists(bookDir));
    QVERIFY(!QFileInfo::exists(coverPath));
    QVERIFY(!catalog.bookById(toRemove.id).has_value());
    QVERIFY(catalog.bookmarks(toRemove.id).isEmpty());

    // Refuses to delete paths outside the managed library directory.
    QTemporaryDir other;
    writeFile(other.filePath(QStringLiteral("keep.txt")), "keep");
    Book outside = sampleBook(QStringLiteral("outside"), QStringLiteral("outsidehash"));
    outside.libraryPath = other.path();
    QVERIFY(catalog.upsertBook(outside));
    ImportResult refused = svc.removeBook(outside);
    QVERIFY(!refused.ok);
    QVERIFY(refused.error.contains(QStringLiteral("buiten")));
    QVERIFY(QFileInfo::exists(other.filePath(QStringLiteral("keep.txt"))));
    QVERIFY(catalog.bookById(QStringLiteral("outside")).has_value());

    // Stale staging directories from a crashed import are cleaned up.
    QDir().mkpath(stagingDir + QStringLiteral("/import-stale"));
    writeFile(stagingDir + QStringLiteral("/import-stale/partial"), "x");
    QCOMPARE(svc.cleanupOldStaging(), 1);
    QVERIFY(!QDir(stagingDir + QStringLiteral("/import-stale")).exists());
}


void TestLibrary::importServiceCodecDiagnostics()
{
    QTemporaryDir tmp;
    const QString appData = tmp.filePath(QStringLiteral("appdata"));
    const QString booksDir = tmp.filePath(QStringLiteral("library/books"));
    const QString stagingDir = tmp.filePath(QStringLiteral("cache/staging"));
    Catalog catalog(QStringLiteral("test-import-codec"));
    QString err;
    QVERIFY2(catalog.open(appData + QStringLiteral("/catalog.sqlite"), &err), qPrintable(err));
    CoverManager covers(appData);
    ImportService svc(&catalog, &covers, booksDir, stagingDir);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Sigtuna boek");
    opts.type = DtbType::AudioOnly;
    const QString src = tmp.filePath(QStringLiteral("src/book"));
    writeSyntheticBook(src, opts);
    // Replace one audio file with a legacy Sigtuna-ADPCM2-looking file.
    writeFile(src + QStringLiteral("/audio/wav1.wav"),
              QByteArray("RIFF1234WAVEfmt Sigtuna ADPCM2 data", 36));
    const QString zip = tmp.filePath(QStringLiteral("sigtuna.zip"));
    QVERIFY(writeZip(zip, collectZipEntries(src)));
    const ImportResult r = svc.importPath(zip);
    QVERIFY2(r.ok, qPrintable(r.error));
    const auto book = catalog.bookById(r.bookId);
    QVERIFY(book.has_value());
    bool hasWarning = false;
    for (const QString &w : book->warnings) {
        if (w.contains(QStringLiteral("Sigtuna")) || w.contains(QStringLiteral("unsupported-codec")))
            hasWarning = true;
    }
    QVERIFY2(hasWarning, qPrintable(book->warnings.join(" | ")));
    QString diagnosticsText;
    QFile f(book->libraryPath + QStringLiteral("/.daisy/diagnostics.json"));
    QVERIFY(f.open(QIODevice::ReadOnly));
    diagnosticsText = QString::fromUtf8(f.readAll());
    QVERIFY(diagnosticsText.contains(QStringLiteral("unsupported-codec")));
    QVERIFY(diagnosticsText.contains(QStringLiteral("Sigtuna")) ||
            diagnosticsText.contains(QStringLiteral("ADPCM2")));
}

QTEST_MAIN(TestLibrary)
#include "test_library.moc"
