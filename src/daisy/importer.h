#pragma once

#include "daisy/archive.h"
#include "daisy/package_resolver.h"

#include <QString>

namespace daisy {

struct StagingResult {
    bool ok = false;
    QString error;
    QString stagingDir;       ///< Temporary directory owned by this import
    PackageAnalysis analysis;
    bool fromZip = false;
    QString sourcePath;

    bool hasMultipleBooks() const { return analysis.candidateRoots.size() > 1; }
};

/// Core staging helpers shared by the library import service and tests.
class PackageStager {
public:
    /// Extract a ZIP safely into a fresh staging directory and analyze its contents.
    static StagingResult stageZip(const QString &zipPath, const QString &stagingParent,
                                  const ArchiveLimits &limits = ArchiveLimits());

    /// Copy a directory safely (rejecting symlinks, enforcing limits) into staging.
    static StagingResult stageDirectory(const QString &sourceDir, const QString &stagingParent,
                                        const ArchiveLimits &limits = ArchiveLimits());

    /// Dispatch on the filesystem type of path (directory or ZIP file).
    static StagingResult stagePath(const QString &path, const QString &stagingParent,
                                   const ArchiveLimits &limits = ArchiveLimits());

    /// Remove a staging directory tree; refuses paths outside stagingParent.
    static bool removeStaging(const QString &stagingDir, const QString &stagingParent);
};

} // namespace daisy
