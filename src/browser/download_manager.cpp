#include "browser/download_manager.h"

#include "daisy/archive.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUuid>

namespace daisy {

DownloadManager::DownloadManager(ImportService *importService, CoverManager *covers,
                                 const QString &stagingDir, const QString &downloadsDir,
                                 QObject *parent)
    : QObject(parent)
    , importService_(importService)
    , covers_(covers)
    , stagingDir_(QDir::cleanPath(stagingDir))
    , downloadsDir_(QDir::cleanPath(downloadsDir))
    , nam_(new QNetworkAccessManager(this))
{
    QDir().mkpath(stagingDir_);
    QDir().mkpath(downloadsDir_);
    // Clean up staging directories left behind by an earlier crashed session.
    const QString container = QDir(stagingDir_).absoluteFilePath(QStringLiteral("downloads"));
    QDir containerDir(container);
    if (containerDir.exists()) {
        const QStringList stale = containerDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
        for (const QString &entry : stale) {
            const QString abs = containerDir.absoluteFilePath(entry);
            if (QFileInfo(abs).isSymLink()) {
                QFile::remove(abs);
                continue;
            }
            if (QDir::cleanPath(abs).startsWith(QDir::cleanPath(stagingDir_) + QLatin1Char('/')))
                QDir(abs).removeRecursively();
        }
    }
}

DownloadManager::~DownloadManager()
{
    for (auto it = replies_.begin(); it != replies_.end(); ++it) {
        if (it.value()) {
            it.value()->disconnect(this);
            it.value()->abort();
            it.value()->deleteLater();
        }
    }
    replies_.clear();
    for (auto it = files_.begin(); it != files_.end(); ++it) {
        if (it.value()) {
            it.value()->close();
            delete it.value();
        }
    }
    files_.clear();
    for (auto it = jobs_.begin(); it != jobs_.end(); ++it) {
        if (!it.value().stagingDir.isEmpty())
            removeJobDirSafe(it.value().stagingDir);
    }
}

void DownloadManager::setImportChooser(Chooser chooser)
{
    chooser_ = std::move(chooser);
}

QString DownloadManager::sanitizeFileName(const QString &suggested)
{
    QString s = suggested;
    // Never trust path components from HTTP headers or browser suggestions.
    s.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const int slash = s.lastIndexOf(QLatin1Char('/'));
    if (slash >= 0)
        s = s.mid(slash + 1);
    s = s.trimmed();
    QString clean;
    for (const QChar c : s) {
        const ushort u = c.unicode();
        if (u < 0x20 || u == 0x7F)
            continue;
        if (c == QLatin1Char('<') || c == QLatin1Char('>') || c == QLatin1Char(':') ||
            c == QLatin1Char('"') || c == QLatin1Char('|') || c == QLatin1Char('?') ||
            c == QLatin1Char('*'))
            clean.append(QLatin1Char('_'));
        else
            clean.append(c);
    }
    while (clean.startsWith(QLatin1Char('.')))
        clean.remove(0, 1);
    while (clean.endsWith(QLatin1Char('.')) || clean.endsWith(QLatin1Char(' ')))
        clean.chop(1);
    if (clean.size() > 120) {
        const QString suffix = QFileInfo(clean).suffix();
        if (!suffix.isEmpty() && suffix.size() < 15)
            clean = clean.left(120 - suffix.size() - 1) + QLatin1Char('.') + suffix;
        else
            clean = clean.left(120);
    }
    if (clean.isEmpty() || clean == QLatin1String(".") || clean == QLatin1String(".."))
        clean = QStringLiteral("download");
    // Reject names with path separators that might have survived (defensive).
    clean.replace(QLatin1Char('/'), QLatin1Char('_'));
    clean.replace(QLatin1Char('\\'), QLatin1Char('_'));
    return clean;
}

qint64 DownloadManager::maxDownloadBytes(DownloadPurpose purpose)
{
    if (purpose == DownloadPurpose::Cover)
        return 25LL * 1024 * 1024;
    return 3LL * 1024 * 1024 * 1024;
}

bool DownloadManager::removeJobDirSafe(const QString &dir) const
{
    if (dir.isEmpty())
        return false;
    const QString stagingClean = QDir::cleanPath(QDir(stagingDir_).absolutePath());
    const QString dirClean = QDir::cleanPath(QDir(dir).absolutePath());
    if (!dirClean.startsWith(stagingClean + QLatin1Char('/')))
        return false;
    const bool ok = QDir(dirClean).removeRecursively();
    // Remove the shared "downloads" container once it is empty.
    QDir().rmdir(QDir(stagingDir_).absoluteFilePath(QStringLiteral("downloads")));
    return ok;
}

QString DownloadManager::registerStagingDownload(const QString &suggestedName,
                                                 DownloadPurpose purpose, const QUrl &sourceUrl)
{
    DownloadJob job;
    job.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job.purpose = purpose;
    job.sourceUrl = sourceUrl;
    job.suggestedName = suggestedName;
    job.safeName = sanitizeFileName(suggestedName);
    job.stagingDir = QDir(stagingDir_).absoluteFilePath(
        QStringLiteral("downloads/") + job.id);
    job.stagingPath = QDir(job.stagingDir).absoluteFilePath(job.safeName);
    QDir().mkpath(job.stagingDir);
    job.state = DownloadState::Active;
    jobs_.insert(job.id, job);
    emit jobChanged(job.id);
    return job.id;
}

void DownloadManager::updateProgress(const QString &jobId, qint64 received, qint64 total)
{
    auto it = jobs_.find(jobId);
    if (it == jobs_.end() || it->state != DownloadState::Active)
        return;
    it->receivedBytes = qMax<qint64>(0, received);
    it->totalBytes = total;
    if (it->receivedBytes > maxDownloadBytes(it->purpose)) {
        const QString msg = QStringLiteral("Download is te groot (limiet %1 MB).")
                                .arg(maxDownloadBytes(it->purpose) / (1024 * 1024));
        const DownloadPurpose purpose = it->purpose;
        const QString stagingDir = it->stagingDir;
        it->state = DownloadState::Failed;
        it->error = msg;
        it->message = msg;
        if (QNetworkReply *reply = replies_.take(jobId)) {
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
        }
        if (QFile *f = files_.take(jobId)) {
            f->close();
            delete f;
        }
        removeJobDirSafe(stagingDir);
        // State is already Failed, so a synchronous cancel callback cannot
        // re-enter finishDownload() and emit duplicate completion signals.
        emit cancelRequested(jobId);
        emit jobChanged(jobId);
        emit completed(jobId);
        if (purpose == DownloadPurpose::Book)
            emit bookImportFinished(jobId, false, msg, QString());
        return;
    }
    emit jobChanged(jobId);
}

QString DownloadManager::startDownload(const QUrl &url, const QString &suggestedName,
                                       DownloadPurpose purpose)
{
    if (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https"))
        return QString();
    const QString id = registerStagingDownload(suggestedName, purpose, url);
    auto it = jobs_.find(id);
    if (it == jobs_.end())
        return QString();
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("DaisyLinux/0.1"));
    QNetworkReply *reply = nam_->get(req);
    if (!reply) {
        failJob(id, QStringLiteral("netwerkverzoek kon niet worden gestart"));
        return id;
    }
    QFile *file = new QFile(it->stagingPath);
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        delete file;
        reply->abort();
        reply->deleteLater();
        failJob(id, QStringLiteral("kan stagingbestand niet aanmaken"));
        return id;
    }
    replies_.insert(id, reply);
    files_.insert(id, file);
    connect(reply, &QNetworkReply::readyRead, this, [this, id, reply, file]() {
        auto jt = jobs_.find(id);
        if (jt == jobs_.end() || jt->state != DownloadState::Active)
            return;
        const QByteArray chunk = reply->readAll();
        if (file->write(chunk) != chunk.size()) {
            // Detach first so abort() cannot synchronously run the finished
            // handler while we still own the staging file cleanup in failJob().
            replies_.remove(id);
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
            failJob(id, QStringLiteral("schrijffout tijdens download"));
        }
    });
    connect(reply, &QNetworkReply::downloadProgress, this,
            [this, id](qint64 received, qint64 total) { updateProgress(id, received, total); });
    connect(reply, &QNetworkReply::finished, this, [this, id, reply]() {
        QFile *f = files_.take(id);
        if (f) {
            f->close();
            delete f;
        }
        replies_.remove(id);
        auto jt = jobs_.find(id);
        const bool stillActive = (jt != jobs_.end() && jt->state == DownloadState::Active);
        const bool ok = (reply->error() == QNetworkReply::NoError);
        const QString err = reply->errorString();
        reply->deleteLater();
        if (stillActive) {
            if (ok)
                finishDownload(id, true);
            else
                finishDownload(id, false, err);
        }
    });
    return id;
}

void DownloadManager::failJob(const QString &jobId, const QString &message, bool keepFile)
{
    auto it = jobs_.find(jobId);
    if (it == jobs_.end())
        return;
    if (it->state != DownloadState::Active)
        return;
    const DownloadPurpose purpose = it->purpose;
    const QString stagingDir = it->stagingDir;
    if (QNetworkReply *reply = replies_.take(jobId)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    if (QFile *f = files_.take(jobId)) {
        f->close();
        delete f;
    }
    it->state = DownloadState::Failed;
    it->error = message;
    it->message = message;
    if (keepFile) {
        QString msg;
        if (keepAsRegularFile(*it, &msg))
            it->message = msg;
    }
    const QString finalMessage = it->message;
    removeJobDirSafe(stagingDir);
    emit jobChanged(jobId);
    emit completed(jobId);
    if (purpose == DownloadPurpose::Book)
        emit bookImportFinished(jobId, false, finalMessage, QString());
}

bool DownloadManager::keepAsRegularFile(DownloadJob &job, QString *message)
{
    if (!QFileInfo::exists(job.stagingPath))
        return false;
    if (!QDir().mkpath(downloadsDir_))
        return false;
    QString name = sanitizeFileName(job.safeName);
    QString dest = QDir(downloadsDir_).absoluteFilePath(name);
    if (QFileInfo::exists(dest)) {
        const QFileInfo fi(name);
        const QString base = fi.completeBaseName();
        const QString ext = fi.suffix().isEmpty() ? QString() : QLatin1Char('.') + fi.suffix();
        dest = QDir(downloadsDir_).absoluteFilePath(
            QStringLiteral("%1-%2%3").arg(base, job.id.left(8), ext));
    }
    if (!QFile::rename(job.stagingPath, dest)) {
        if (!QFile::copy(job.stagingPath, dest))
            return false;
        QFile::remove(job.stagingPath);
    }
    job.savedPath = dest;
    if (message) {
        *message = QStringLiteral("Geen bruikbaar DAISY 2.02-bestand. Het bestand is als gewoon bestand bewaard: %1")
                       .arg(dest);
    }
    return true;
}

void DownloadManager::cancelDownload(const QString &jobId)
{
    auto it = jobs_.find(jobId);
    if (it == jobs_.end() || it->state != DownloadState::Active)
        return;
    const QString stagingDir = it->stagingDir;
    // Mark cancelled before signalling so synchronous WebEngine/network cancel
    // callbacks cannot re-enter finishDownload() and emit duplicate events.
    it->state = DownloadState::Cancelled;
    it->message = QStringLiteral("Download geannuleerd.");
    if (QNetworkReply *reply = replies_.take(jobId)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    if (QFile *f = files_.take(jobId)) {
        f->close();
        delete f;
    }
    emit cancelRequested(jobId);
    removeJobDirSafe(stagingDir);
    emit jobChanged(jobId);
    emit completed(jobId);
}

void DownloadManager::finishDownload(const QString &jobId, bool success, const QString &error)
{
    auto it = jobs_.find(jobId);
    if (it == jobs_.end())
        return;
    if (it->state != DownloadState::Active)
        return;
    if (QFile *f = files_.take(jobId)) {
        f->close();
        delete f;
    }
    if (QNetworkReply *reply = replies_.take(jobId)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    if (!success) {
        const DownloadPurpose purpose = it->purpose;
        const QString stagingDir = it->stagingDir;
        it->state = DownloadState::Failed;
        it->error = error.isEmpty() ? QStringLiteral("download mislukt") : error;
        it->message = it->error;
        const QString finalMessage = it->message;
        removeJobDirSafe(stagingDir);
        emit jobChanged(jobId);
        emit completed(jobId);
        if (purpose == DownloadPurpose::Book)
            emit bookImportFinished(jobId, false, finalMessage, QString());
        return;
    }

    const QFileInfo fi(it->stagingPath);
    if (!fi.exists() || fi.size() <= 0) {
        const DownloadPurpose purpose = it->purpose;
        const QString stagingDir = it->stagingDir;
        it->state = DownloadState::Failed;
        it->error = QStringLiteral("download leverde geen bruikbaar bestand op");
        it->message = it->error;
        const QString finalMessage = it->message;
        removeJobDirSafe(stagingDir);
        emit jobChanged(jobId);
        emit completed(jobId);
        if (purpose == DownloadPurpose::Book)
            emit bookImportFinished(jobId, false, finalMessage, QString());
        return;
    }
    if (it->receivedBytes == 0)
        it->receivedBytes = fi.size();
    if (it->totalBytes < 0)
        it->totalBytes = fi.size();

    if (it->purpose == DownloadPurpose::Cover) {
        const QString stagingDir = it->stagingDir;
        const QString stagingPath = it->stagingPath;
        QImage img;
        QString err;
        if (!covers_ || !CoverManager::loadValidatedImage(stagingPath, &img, &err)) {
            it->state = DownloadState::Failed;
            it->error = QStringLiteral("Geen geldige afbeelding (alleen JPEG, PNG of WebP): %1").arg(err);
            it->message = it->error;
            removeJobDirSafe(stagingDir);
            emit jobChanged(jobId);
            emit completed(jobId);
            return;
        }
        it->state = DownloadState::Completed;
        it->message = QStringLiteral("Afbeelding gedownload; klaar om als omslag te gebruiken.");
        emit jobChanged(jobId);
        emit coverReady(jobId, stagingPath);
        emit completed(jobId);
        return;
    }

    // Purpose Book: determine the real file type from content, not the extension.
    QByteArray header;
    {
        QFile f(it->stagingPath);
        if (f.open(QIODevice::ReadOnly))
            header = f.read(4);
    }
    if (!isZipData(header)) {
        QString msg;
        it->state = DownloadState::Failed;
        it->error = QStringLiteral("Geen bruikbaar DAISY 2.02-bestand.");
        if (keepAsRegularFile(*it, &msg)) {
            it->message = msg;
        } else {
            it->message = it->error;
        }
        const QString finalMessage = it->message;
        const QString stagingDir = it->stagingDir;
        removeJobDirSafe(stagingDir);
        emit jobChanged(jobId);
        emit completed(jobId);
        emit bookImportFinished(jobId, false, finalMessage, QString());
        return;
    }

    if (!importService_) {
        const QString stagingDir = it->stagingDir;
        it->state = DownloadState::Failed;
        it->error = QStringLiteral("importservice is niet beschikbaar");
        it->message = it->error;
        const QString finalMessage = it->message;
        removeJobDirSafe(stagingDir);
        emit jobChanged(jobId);
        emit completed(jobId);
        emit bookImportFinished(jobId, false, finalMessage, QString());
        return;
    }

    const QString importStagingPath = it->stagingPath;
    const ImportResult res = importService_->importPath(importStagingPath, chooser_);
    // The importer can run a nested event loop (multi-book chooser) and emit
    // signals; re-find the job instead of keeping a potentially invalid iterator.
    it = jobs_.find(jobId);
    if (it == jobs_.end())
        return;
    if (res.ok) {
        const QString stagingDir = it->stagingDir;
        const QString finalMessage = res.message.isEmpty() ? QStringLiteral("Boek geïmporteerd.") : res.message;
        it->state = DownloadState::Completed;
        it->bookId = res.bookId;
        it->message = finalMessage;
        removeJobDirSafe(stagingDir);
        emit jobChanged(jobId);
        emit completed(jobId);
        emit bookImportFinished(jobId, true, finalMessage, res.bookId);
        return;
    }
    // Valid ZIP but not a usable DAISY 2.02 package (e.g. EPUB, DAISY 3, multiple
    // books without choice, corrupt archive): keep it as an ordinary file.
    it->state = DownloadState::Failed;
    it->error = res.error.isEmpty() ? QStringLiteral("Geen bruikbaar DAISY 2.02-bestand.") : res.error;
    QString msg;
    if (keepAsRegularFile(*it, &msg)) {
        it->message = QStringLiteral("Geen bruikbaar DAISY 2.02-bestand: %1 Het bestand is bewaard: %2")
                          .arg(it->error, it->savedPath);
    } else {
        it->message = QStringLiteral("Geen bruikbaar DAISY 2.02-bestand: %1").arg(it->error);
    }
    const QString finalMessage = it->message;
    const QString stagingDir = it->stagingDir;
    removeJobDirSafe(stagingDir);
    emit jobChanged(jobId);
    emit completed(jobId);
    emit bookImportFinished(jobId, false, finalMessage, QString());
}

void DownloadManager::cleanupJobFiles(const QString &jobId)
{
    auto it = jobs_.find(jobId);
    if (it == jobs_.end())
        return;
    if (it->state == DownloadState::Active)
        cancelDownload(jobId);
    it = jobs_.find(jobId);
    if (it == jobs_.end())
        return;
    removeJobDirSafe(it->stagingDir);
    if (!it->savedPath.isEmpty() && QFileInfo::exists(it->savedPath)) {
        // Only remove explicitly cleaned cover staging files, never kept ordinary files.
        if (it->purpose == DownloadPurpose::Cover)
            QFile::remove(it->savedPath);
    }
}

std::optional<DownloadJob> DownloadManager::job(const QString &jobId) const
{
    const auto it = jobs_.constFind(jobId);
    if (it == jobs_.constEnd())
        return std::nullopt;
    return it.value();
}

QVector<DownloadJob> DownloadManager::jobs() const
{
    QVector<DownloadJob> out;
    for (const DownloadJob &j : jobs_)
        out.append(j);
    std::sort(out.begin(), out.end(), [](const DownloadJob &a, const DownloadJob &b) {
        return a.id < b.id;
    });
    return out;
}

} // namespace daisy
