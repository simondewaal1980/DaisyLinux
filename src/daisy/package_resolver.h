#pragma once

#include <QString>
#include <QStringList>

namespace daisy {

enum class PackageKind {
    Unknown,
    Daisy202,
    Daisy3,
    Epub,
};

struct PackageAnalysis {
    bool ok = false;
    PackageKind kind = PackageKind::Unknown;
    QString error;
    QString rootDir;              ///< Directory that contains the book (if single).
    QString nccRelPath;           ///< NCC path relative to rootDir.
    QStringList candidateRoots;   ///< Multiple DTB directories in one archive.
    QStringList candidateTitles;  ///< Best-effort titles for candidate roots.
};

/// Analyze a directory (unpacked archive or mounted path) for DAISY 2.02 packages.
/// Finds ncc.html case-insensitively in the root or in one enclosing directory.
/// Multiple book directories yield candidateRoots for a user choice.
PackageAnalysis analyzePackageDirectory(const QString &dir);

/// Find all ncc.html files, grouped per DTB root, ignoring __MACOSX and hidden dirs.
QStringList findBookRoots(const QString &dir);

/// Determine the package kind without extracting (content sniffing / known markers).
PackageKind sniffPackageKind(const QString &dir);

} // namespace daisy
