#pragma once

#include <QByteArray>
#include <QString>

namespace daisy {

struct ArchiveLimits {
    qint64 maxTotalBytes = 2LL * 1024 * 1024 * 1024; ///< 2 GiB unpacked total
    qint64 maxEntryBytes = 512LL * 1024 * 1024;     ///< 512 MiB per file
    int maxEntries = 20000;
    double maxCompressionRatio = 200.0;             ///< per entry (for files > 64 KiB)
};

struct ExtractResult {
    bool ok = false;
    QString error;
    int entries = 0;
    qint64 totalBytes = 0;
};

/// Content-based ZIP detection (does not rely on the file extension).
bool isZipData(const QByteArray &headerOrFullData);

class ArchiveExtractor {
public:
    /// Safely extract a ZIP archive to an empty destination directory.
    /// Rejects absolute paths, .. traversal, symlinks/hardlinks, duplicate entries,
    /// excessive entry counts, zip bombs and excessive compression ratios.
    static ExtractResult extractZip(const QString &zipPath, const QString &destDir,
                                    const ArchiveLimits &limits = ArchiveLimits());
};

} // namespace daisy
