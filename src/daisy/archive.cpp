#include "daisy/archive.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <archive.h>
#include <archive_entry.h>

namespace daisy {

bool isZipData(const QByteArray &headerOrFullData)
{
    if (headerOrFullData.size() < 4)
        return false;
    const unsigned char *d = reinterpret_cast<const unsigned char *>(headerOrFullData.constData());
    // Local file header, empty archive EOCD, or spanned marker.
    if (d[0] == 'P' && d[1] == 'K') {
        if ((d[2] == 3 && d[3] == 4) || (d[2] == 5 && d[3] == 6) ||
            (d[2] == 7 && d[3] == 8))
            return true;
    }
    return false;
}

static QString normalizeEntryPath(const QString &raw, bool *ok, QString *error)
{
    *ok = false;
    if (raw.isEmpty()) {
        *error = QStringLiteral("leeg pad in archief");
        return QString();
    }
    for (const QChar c : raw) {
        if (c.unicode() == 0 || (c.unicode() < 0x20 && c != QLatin1Char('\n') && c != QLatin1Char('\r'))) {
            *error = QStringLiteral("ongeldig teken in archiefpad");
            return QString();
        }
    }
    QString p = raw;
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (p.startsWith(QLatin1Char('/'))) {
        *error = QStringLiteral("absoluut pad in archief geweigerd: %1").arg(raw);
        return QString();
    }
    if (p.size() >= 2 && p.at(1) == QLatin1Char(':') && p.at(0).isLetter()) {
        *error = QStringLiteral("schijfpad in archief geweigerd: %1").arg(raw);
        return QString();
    }
    const bool isDir = p.endsWith(QLatin1Char('/'));
    const QStringList parts = p.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QStringList out;
    for (const QString &part : parts) {
        if (part == QLatin1String("."))
            continue;
        if (part == QLatin1String("..")) {
            *error = QStringLiteral("padverwijzing '..' in archief geweigerd: %1").arg(raw);
            return QString();
        }
        out << part;
    }
    if (out.isEmpty()) {
        *error = QStringLiteral("leeg genormaliseerd pad in archief: %1").arg(raw);
        return QString();
    }
    QString result = out.join(QLatin1Char('/'));
    if (isDir)
        result += QLatin1Char('/');
    *ok = true;
    return result;
}

ExtractResult ArchiveExtractor::extractZip(const QString &zipPath, const QString &destDir,
                                           const ArchiveLimits &limits)
{
    ExtractResult result;
    if (!QFileInfo::exists(zipPath)) {
        result.error = QStringLiteral("ZIP-bestand niet gevonden: %1").arg(zipPath);
        return result;
    }

    QDir dest(destDir);
    if (!dest.exists() && !QDir().mkpath(destDir)) {
        result.error = QStringLiteral("kan stagingmap niet aanmaken");
        return result;
    }
    const QString destCanonical = QFileInfo(destDir).canonicalFilePath();
    if (destCanonical.isEmpty()) {
        result.error = QStringLiteral("stagingmap is ongeldig");
        return result;
    }

    archive *ar = archive_read_new();
    if (!ar) {
        result.error = QStringLiteral("libarchive kon niet worden geïnitialiseerd");
        return result;
    }
    archive_read_support_format_zip(ar);
    archive_read_support_filter_none(ar);

    if (archive_read_open_filename(ar, QFile::encodeName(zipPath).constData(), 64 * 1024) != ARCHIVE_OK) {
        result.error = QStringLiteral("ZIP-bestand kan niet worden geopend: %1")
                           .arg(QString::fromLocal8Bit(archive_error_string(ar)));
        archive_read_free(ar);
        return result;
    }

    QSet<QString> seenPaths; // lower-case normalized paths
    QSet<QString> createdDirs;
    QByteArray buffer;
    buffer.resize(64 * 1024);
    int entryCount = 0;
    qint64 totalBytes = 0;
    bool failed = false;

    auto fail = [&](const QString &msg) {
        if (!failed) {
            result.error = msg;
            failed = true;
        }
    };

    while (!failed) {
        archive_entry *entry = nullptr;
        const int r = archive_read_next_header(ar, &entry);
        if (r == ARCHIVE_EOF)
            break;
        if (r != ARCHIVE_OK) {
            fail(QStringLiteral("archief kon niet worden gelezen: %1")
                     .arg(QString::fromLocal8Bit(archive_error_string(ar))));
            break;
        }
        ++entryCount;
        if (entryCount > limits.maxEntries) {
            fail(QStringLiteral("te veel entries in archief (limiet %1)").arg(limits.maxEntries));
            break;
        }

        const char *rawName = archive_entry_pathname_utf8(entry);
        if (!rawName)
            rawName = archive_entry_pathname(entry);
        if (!rawName) {
            fail(QStringLiteral("entry zonder pad in archief"));
            break;
        }

        bool pathOk = false;
        QString pathError;
        const QString normalized = normalizeEntryPath(QString::fromUtf8(rawName), &pathOk, &pathError);
        if (!pathOk) {
            fail(pathError);
            break;
        }

        // Symlinks, hardlinks and special files are never allowed.
        if (archive_entry_symlink(entry) != nullptr || archive_entry_hardlink(entry) != nullptr) {
            fail(QStringLiteral("symlink of hardlink in archief geweigerd: %1").arg(normalized));
            break;
        }
        const mode_t ft = archive_entry_filetype(entry);
        const bool isDir = (ft == AE_IFDIR) || (ft == 0 && normalized.endsWith(QLatin1Char('/')));
        if (!isDir && ft != AE_IFREG && ft != 0) {
            fail(QStringLiteral("niet-regulier bestandstype in archief geweigerd: %1").arg(normalized));
            break;
        }

        const QString dedupePath = normalized.endsWith(QLatin1Char('/')) ? normalized.left(normalized.size() - 1)
                                                                         : normalized;
        const QString key = dedupePath.toLower();
        if (seenPaths.contains(key)) {
            fail(QStringLiteral("dubbele entry in archief geweigerd: %1").arg(normalized));
            break;
        }
        seenPaths.insert(key);

        const QString absolute = dest.absoluteFilePath(dedupePath);
        // Ensure the destination path stays inside the staging directory.
        const QString cleanAbs = QDir::cleanPath(absolute);
        if (!cleanAbs.startsWith(destCanonical + QLatin1Char('/')) && cleanAbs != destCanonical) {
            fail(QStringLiteral("pad buiten stagingmap geweigerd: %1").arg(normalized));
            break;
        }

        if (isDir) {
            if (!createdDirs.contains(cleanAbs)) {
                if (!QDir().mkpath(cleanAbs)) {
                    fail(QStringLiteral("map kon niet worden aangemaakt: %1").arg(dedupePath));
                    break;
                }
                createdDirs.insert(cleanAbs);
            }
            continue;
        }

        const la_int64_t declared = archive_entry_size(entry);
        if (declared < 0) {
            fail(QStringLiteral("onbekende bestandsgrootte in archief: %1").arg(normalized));
            break;
        }
        if (declared > limits.maxEntryBytes) {
            fail(QStringLiteral("bestand te groot in archief: %1").arg(normalized));
            break;
        }
        if (totalBytes + declared > limits.maxTotalBytes) {
            fail(QStringLiteral("totale uitpaklimiet overschreden (limiet %1 bytes)").arg(limits.maxTotalBytes));
            break;
        }

        const int slash = cleanAbs.lastIndexOf(QLatin1Char('/'));
        const QString parentDir = slash > 0 ? cleanAbs.left(slash) : destDir;
        if (!createdDirs.contains(parentDir)) {
            if (!QDir().mkpath(parentDir)) {
                fail(QStringLiteral("map kon niet worden aangemaakt: %1").arg(parentDir));
                break;
            }
            createdDirs.insert(parentDir);
        }

        QFile out(cleanAbs);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            fail(QStringLiteral("kan bestand niet schrijven: %1").arg(dedupePath));
            break;
        }

        qint64 entryBytes = 0;
        bool entryWriteError = false;
        while (true) {
            const la_ssize_t n = archive_read_data(ar, buffer.data(), buffer.size());
            if (n == 0)
                break;
            if (n < 0) {
                fail(QStringLiteral("fout bij uitpakken van %1: %2")
                         .arg(dedupePath, QString::fromLocal8Bit(archive_error_string(ar))));
                entryWriteError = true;
                break;
            }
            entryBytes += n;
            if (entryBytes > limits.maxEntryBytes || totalBytes + entryBytes > limits.maxTotalBytes) {
                fail(QStringLiteral("uitpaklimiet overschreden tijdens %1").arg(dedupePath));
                entryWriteError = true;
                break;
            }
            if (out.write(buffer.constData(), n) != n) {
                fail(QStringLiteral("schrijffout bij uitpakken van %1").arg(dedupePath));
                entryWriteError = true;
                break;
            }
        }
        out.close();
        if (entryWriteError) {
            out.remove();
            break;
        }
        if (entryBytes != declared) {
            // Allow trailing content differences only if declared size was trustworthy;
            // libarchive normally reports exact sizes for ZIP.
            if (entryBytes > declared) {
                fail(QStringLiteral("bestandsgrootte wijkt af in archief: %1").arg(normalized));
                out.remove();
                break;
            }
        }
        totalBytes += entryBytes;

        // Compression-ratio guard: compare the uncompressed entry size with the
        // compressed bytes consumed from the archive. For ZIP, filter_bytes includes
        // headers; a very small denominator is a strong bomb indicator.
        if (declared > 64 * 1024) {
            const la_int64_t compressed = archive_filter_bytes(ar, -1);
            // We cannot reliably isolate per-entry compressed size with libarchive for all
            // ZIP variants, so apply a conservative aggregate ratio check.
            if (compressed > 0) {
                const double ratio = static_cast<double>(totalBytes) / static_cast<double>(compressed);
                if (ratio > limits.maxCompressionRatio) {
                    fail(QStringLiteral("verdachte compressieverhouding (%1:1) bij %2")
                             .arg(ratio, 0, 'f', 1).arg(normalized));
                    out.remove();
                    break;
                }
            }
        }
    }

    archive_read_close(ar);
    archive_read_free(ar);

    if (failed) {
        result.ok = false;
        result.error = result.error.isEmpty() ? QStringLiteral("onveilig archief geweigerd") : result.error;
        return result;
    }
    result.ok = true;
    result.entries = entryCount;
    result.totalBytes = totalBytes;
    return result;
}

} // namespace daisy
