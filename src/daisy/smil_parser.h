#pragma once

#include "core/models.h"

#include <QHash>
#include <QString>
#include <QVector>

namespace daisy {

struct SmilPhrase {
    QVector<AudioClip> clips;
    std::optional<TextRef> text;
    QString localId;
    QStringList ids;
};

struct SmilData {
    QString smilRelPath;
    QVector<SmilPhrase> phrases;
    QHash<QString, int> idToPhrase; ///< SMIL ID -> local phrase index
    QVector<Diagnostic> diagnostics;
};

/// Parse a SMIL document (already decoded to Unicode). Audio and text hrefs are
/// resolved relative to the SMIL file, never outside bookRoot.
SmilData parseSmil(const QString &xml, const QString &bookRoot, const QString &smilRelPath);

/// Load and parse a SMIL file; encoding is detected from declarations/BOM.
SmilData loadSmilFile(const QString &absolutePath, const QString &bookRoot,
                      const QString &smilRelPath);

/// Extract SMIL file references from master.smil (for timeline ordering).
QStringList parseMasterSmilRefs(const QString &xml, const QString &bookRoot,
                                const QString &masterRelPath);

} // namespace daisy
