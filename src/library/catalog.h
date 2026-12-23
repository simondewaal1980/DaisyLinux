#pragma once

#include "core/models.h"

#include <QString>
#include <QVector>
#include <optional>

class QSqlQuery;

namespace daisy {

/// SQLite library catalog with versioned schema migrations.
class Catalog {
public:
    explicit Catalog(const QString &connectionName = QString());
    ~Catalog();

    bool open(const QString &databasePath, QString *error = nullptr);
    void close();
    bool isOpen() const;
    QString databasePath() const { return path_; }
    int schemaVersion() const;
    static constexpr int kSchemaVersion = 3;
    static constexpr int kMaxAutomaticBookmarksPerBook = 5;

    bool upsertBook(const Book &book, QString *error = nullptr);
    bool removeBook(const QString &bookId, QString *error = nullptr);
    bool bookExistsByHash(const QString &contentHash, QString *existingId = nullptr) const;
    std::optional<Book> bookById(const QString &bookId) const;
    QVector<Book> allBooks() const;

    bool saveCoverInfo(const QString &bookId, const QString &coverPath,
                       const QString &coverSource, const QString &originalCoverPath,
                       QString *error = nullptr);

    bool saveProgress(const QString &bookId, const PlaybackPosition &position,
                      QString *error = nullptr);
    std::optional<PlaybackPosition> loadProgress(const QString &bookId) const;

    qint64 addBookmark(const Bookmark &bookmark, QString *error = nullptr);
    bool removeBookmark(qint64 id, QString *error = nullptr);
    bool renameBookmark(qint64 id, const QString &label, QString *error = nullptr);
    QVector<Bookmark> bookmarks(const QString &bookId) const;

private:
    bool migrate(QString *error);
    bool execSimple(const QString &sql, QString *error) const;
    Book bookFromQuery(const QSqlQuery &query) const;

    QString connName_;
    QString path_;
};

} // namespace daisy
