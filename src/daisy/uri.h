#pragma once

#include <QString>

namespace daisy {

struct UriResolution {
    bool ok = false;
    bool exists = false;
    bool escapedRoot = false;
    bool external = false;
    QString relPath;       ///< Normalized path relative to the book root.
    QString fragment;      ///< Decoded fragment (without '#').
    QString error;
};

struct SplitHref {
    QString path;
    QString query;
    QString fragment;
};

/// Split an href into path, query and fragment without decoding them.
SplitHref splitHref(const QString &href);

/// Percent-decode a UTF-8 path/fragment string (plus signs are preserved).
QString percentDecode(const QString &input);

/// Normalize a relative book path (backslashes -> slashes, . and .. resolved).
/// Returns an empty string if the path is absolute or escapes the book root.
QString normalizeBookPath(const QString &path, bool *escaped = nullptr, bool *absolute = nullptr);

/// Resolve an href relative to baseDocRel inside bookRoot. Supports percent-encoding,
/// spaces, backslashes, query/fragment, missing leading "./" and case-insensitive
/// lookup on case-sensitive filesystems. Never returns a path outside bookRoot.
UriResolution resolveBookUri(const QString &bookRoot, const QString &baseDocRel,
                             const QString &href, bool mustExist = true);

/// Find an existing file inside root case-insensitively; returns normalized relative path or empty.
QString findCaseInsensitiveFile(const QString &bookRoot, const QString &relPath);

/// Return true when candidate is inside (or equal to) root after canonicalization.
bool pathIsInsideRoot(const QString &root, const QString &candidate);

} // namespace daisy
