#include "daisy/importer.h"

#include "daisy/package_resolver.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QUuid>

namespace daisy {

static QString makeStagingDir(const QString &stagingParent, QString *error)
{
    if (!QDir().mkpath(stagingParent)) {
        if (error)
            *error = QStringLiteral("kan stagingmap niet aanmaken: %1").arg(stagingParent);
        return QString();
    }
    const QString dir = QDir(stagingParent).absoluteFilePath(
        QStringLiteral("import-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
    if (!QDir().mkpath(dir)) {
        if (error)
            *error = QStringLiteral("kan tijdelijke stagingmap niet aanmaken");
        return QString();
    }
    return dir;
}

static StagingResult failStaging(StagingResult res, const QString &stagingParent)
{
    if (!res.stagingDir.isEmpty())
        PackageStager::removeStaging(res.stagingDir, stagingParent);
    res.ok = false;
    res.stagingDir.clear();
    return res;
}

StagingResult PackageStager::stageZip(const QString &zipPath, const QString &stagingParent,
                                      const ArchiveLimits &limits)
{
    StagingResult res;
    res.fromZip = true;
    res.sourcePath = zipPath;

    const QFileInfo fi(zipPath);
    if (!fi.exists() || !fi.isFile()) {
        res.error = QStringLiteral("ZIP-bestand niet gevonden: %1").arg(zipPath);
        return res;
    }
    QFile probe(zipPath);
    if (probe.open(QIODevice::ReadOnly)) {
        const QByteArray header = probe.read(4);
        if (!isZipData(header)) {
            res.error = QStringLiteral("Het bestand is geen geldig ZIP-archief.");
            return res;
        }
    }

    QString err;
    res.stagingDir = makeStagingDir(stagingParent, &err);
    if (res.stagingDir.isEmpty()) {
        res.error = err;
        return res;
    }
    const ExtractResult er = ArchiveExtractor::extractZip(zipPath, res.stagingDir, limits);
    if (!er.ok) {
        res.error = QStringLiteral("Archief geweigerd: %1").arg(er.error);
        return failStaging(res, stagingParent);
    }
    res.analysis = analyzePackageDirectory(res.stagingDir);
    if (!res.analysis.ok) {
        res.error = res.analysis.error;
        return failStaging(res, stagingParent);
    }
    res.ok = true;
    return res;
}

StagingResult PackageStager::stageDirectory(const QString &sourceDir, const QString &stagingParent,
                                            const ArchiveLimits &limits)
{
    StagingResult res;
    res.fromZip = false;
    res.sourcePath = sourceDir;
    if (!QFileInfo(sourceDir).isDir()) {
        res.error = QStringLiteral("map niet gevonden: %1").arg(sourceDir);
        return res;
    }

    QString err;
    res.stagingDir = makeStagingDir(stagingParent, &err);
    if (res.stagingDir.isEmpty()) {
        res.error = err;
        return res;
    }

    QDir srcRoot(sourceDir);
    const QString destCanonical = QFileInfo(res.stagingDir).canonicalFilePath();
    QSet<QString> createdDirs;
    QDirIterator it(sourceDir, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    int entries = 0;
    qint64 total = 0;
    while (it.hasNext()) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        const QString rel = srcRoot.relativeFilePath(fi.absoluteFilePath());
        if (fi.isSymLink()) {
            res.error = QStringLiteral("symbolische koppeling in bronmap geweigerd: %1").arg(rel);
            return failStaging(res, stagingParent);
        }
        if (fi.isDir())
            continue;
        if (!fi.isFile()) {
            res.error = QStringLiteral("niet-regulier bestand in bronmap geweigerd: %1").arg(rel);
            return failStaging(res, stagingParent);
        }
        ++entries;
        if (entries > limits.maxEntries) {
            res.error = QStringLiteral("te veel bestanden in bronmap (limiet %1)").arg(limits.maxEntries);
            return failStaging(res, stagingParent);
        }
        if (fi.size() > limits.maxEntryBytes || total + fi.size() > limits.maxTotalBytes) {
            res.error = QStringLiteral("bronmap overschrijdt uitpaklimiet");
            return failStaging(res, stagingParent);
        }
        const QString destPath = QDir::cleanPath(QDir(res.stagingDir).absoluteFilePath(rel));
        if (!destPath.startsWith(destCanonical + QLatin1Char('/'))) {
            res.error = QStringLiteral("onveilig pad in bronmap: %1").arg(rel);
            return failStaging(res, stagingParent);
        }
        const int slash = destPath.lastIndexOf(QLatin1Char('/'));
        const QString parentDir = slash > 0 ? destPath.left(slash) : res.stagingDir;
        if (!createdDirs.contains(parentDir)) {
            if (!QDir().mkpath(parentDir)) {
                res.error = QStringLiteral("kan map niet aanmaken in staging");
                return failStaging(res, stagingParent);
            }
            createdDirs.insert(parentDir);
        }
        if (!QFile::copy(fi.absoluteFilePath(), destPath)) {
            res.error = QStringLiteral("kan bestand niet kopiëren: %1").arg(rel);
            return failStaging(res, stagingParent);
        }
        total += fi.size();
    }
    res.analysis = analyzePackageDirectory(res.stagingDir);
    if (!res.analysis.ok) {
        res.error = res.analysis.error;
        return failStaging(res, stagingParent);
    }
    res.ok = true;
    return res;
}

StagingResult PackageStager::stagePath(const QString &path, const QString &stagingParent,
                                       const ArchiveLimits &limits)
{
    const QFileInfo fi(path);
    if (fi.isDir())
        return stageDirectory(path, stagingParent, limits);
    if (fi.isFile())
        return stageZip(path, stagingParent, limits);
    StagingResult res;
    res.error = QStringLiteral("pad niet gevonden: %1").arg(path);
    return res;
}

bool PackageStager::removeStaging(const QString &stagingDir, const QString &stagingParent)
{
    if (stagingDir.isEmpty() || stagingParent.isEmpty())
        return false;
    const QString parentCanonical = QFileInfo(QDir(stagingParent).absolutePath()).canonicalFilePath();
    const QString dirClean = QDir::cleanPath(QDir(stagingDir).absolutePath());
    const QString parentClean = QDir::cleanPath(QDir(stagingParent).absolutePath());
    if (parentCanonical.isEmpty() || !dirClean.startsWith(parentClean + QLatin1Char('/')))
        return false;
    return QDir(dirClean).removeRecursively();
}

} // namespace daisy
