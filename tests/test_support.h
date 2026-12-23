#pragma once

#include "core/models.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace daisy {
namespace test {

struct SyntheticBookOptions {
    DtbType type = DtbType::AudioFullText;
    QString title = QStringLiteral("Synthetisch DAISY-boek");
    QString author = QStringLiteral("Testauteur");
    QString publisher = QStringLiteral("Uitgeverij Test");
    QString narrator = QStringLiteral("Teststem");
    QString language = QStringLiteral("nl");
    bool useMasterSmil = false;
    bool includeUnreferencedSmil = false;
    bool missingClipEnd = false;
    bool invalidClipTime = false;
    bool legacyAliases = false;
    bool writeAudioFiles = true;
    bool missingAudioFile = false;
    bool multipleClips = true;
    bool trickyHrefs = false;
    bool iso88591Ncc = false;
    bool windows1252Ncc = false;
    bool packageCover = false;
    bool titleDocumentCover = false;
    bool scriptHazards = true;
    bool includeNccParagraphs = true;
};

/// Write a complete synthetic DAISY 2.02 package to rootDir.
void writeSyntheticBook(const QString &rootDir, const SyntheticBookOptions &options = {});

QByteArray makePngBytes(int width = 64, int height = 48, int hue = 0);
QByteArray makeJpegBytes(int width = 64, int height = 48);
QByteArray makePcmWav(double seconds = 0.6, double frequency = 440.0, int sampleRate = 44100,
                      int channels = 1);
void writeFile(const QString &path, const QByteArray &data);

struct ZipSpec {
    QString path;
    QByteArray data;
    bool symlink = false;
    bool hardlink = false;
    QString linkTarget;
    bool directory = false;
    bool storeOnly = false;
};

/// Write a ZIP archive using libarchive (supports malicious paths/duplicates for tests).
bool writeZip(const QString &zipPath, const QVector<ZipSpec> &entries, QString *error = nullptr,
              bool compress = true);

/// Add every regular file under dir to entries with paths relative to dir.
QVector<ZipSpec> collectZipEntries(const QString &dir, const QString &prefix = QString());

} // namespace test
} // namespace daisy
