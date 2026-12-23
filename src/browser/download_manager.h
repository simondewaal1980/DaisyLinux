#pragma once

#include "library/import_service.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVector>
#include <functional>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;
class QFile;

namespace daisy {

enum class DownloadPurpose {
    Book,
    Cover,
};

enum class DownloadState {
    Active,
    Completed,
    Cancelled,
    Failed,
};

struct DownloadJob {
    QString id;
    DownloadPurpose purpose = DownloadPurpose::Book;
    QUrl sourceUrl;
    QString suggestedName;
    QString safeName;
    QString stagingDir;
    QString stagingPath;
    QString savedPath;       ///< Kept regular file when it was not a usable DAISY package
    qint64 receivedBytes = 0;
    qint64 totalBytes = -1;
    DownloadState state = DownloadState::Active;
    QString error;
    QString message;
    QString bookId;
};

/// Download handling independent of WebEngine (testable against a local HTTP server).
/// The browser UI either requests downloads through startDownload() or lets
/// QWebEngineDownloadRequest write into a job reserved with registerStagingDownload().
class DownloadManager : public QObject {
    Q_OBJECT
public:
    using Chooser = std::function<QList<int>(const QStringList &titles)>;

    DownloadManager(ImportService *importService, CoverManager *covers, const QString &stagingDir,
                    const QString &downloadsDir, QObject *parent = nullptr);
    ~DownloadManager() override;

    void setImportChooser(Chooser chooser);

    /// Reserve a staging destination for an external (WebEngine) download.
    /// Returns the job ID; the file path is job(id).stagingPath.
    QString registerStagingDownload(const QString &suggestedName, DownloadPurpose purpose,
                                    const QUrl &sourceUrl = QUrl());

    /// Download a URL via QNetworkAccessManager into staging (used by tests and
    /// non-WebEngine fallback). Returns the job ID.
    QString startDownload(const QUrl &url, const QString &suggestedName, DownloadPurpose purpose);

    void updateProgress(const QString &jobId, qint64 received, qint64 total);
    void cancelDownload(const QString &jobId);
    void finishDownload(const QString &jobId, bool success, const QString &error = QString());
    void cleanupJobFiles(const QString &jobId);

    std::optional<DownloadJob> job(const QString &jobId) const;
    QVector<DownloadJob> jobs() const;

    static QString sanitizeFileName(const QString &suggested);
    static qint64 maxDownloadBytes(DownloadPurpose purpose);

signals:
    void jobChanged(const QString &jobId);
    void completed(const QString &jobId);
    void coverReady(const QString &jobId, const QString &filePath);
    void bookImportFinished(const QString &jobId, bool ok, const QString &message,
                            const QString &bookId);
    void cancelRequested(const QString &jobId);

private:
    bool keepAsRegularFile(DownloadJob &job, QString *message);
    bool removeJobDirSafe(const QString &dir) const;
    void failJob(const QString &jobId, const QString &message, bool keepFile = false);

    ImportService *importService_ = nullptr;
    CoverManager *covers_ = nullptr;
    QString stagingDir_;
    QString downloadsDir_;
    Chooser chooser_;
    QHash<QString, DownloadJob> jobs_;
    QHash<QString, QNetworkReply *> replies_;
    QHash<QString, QFile *> files_;
    QNetworkAccessManager *nam_ = nullptr;
};

} // namespace daisy
