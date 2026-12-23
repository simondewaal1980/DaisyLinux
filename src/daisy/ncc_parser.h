#pragma once

#include "core/models.h"
#include "daisy/encoding.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace daisy {

struct NccMetadata {
    QString title;
    QStringList authors;
    QString language;
    QString publisher;
    QString narrator;
    QString date;
    QString charset;
    QString setInfo;
    QString format;
    QString generator;
    QString multimediaTypeRaw;
    QString totalTimeRaw;
    QString pageFront;
    DtbType type = DtbType::Unknown;
    double totalTimeSeconds = -1.0;
    QHash<QString, QString> values; ///< lower-case meta name -> content
    QStringList identifiers;
};

struct NccData {
    NccMetadata meta;
    QVector<NavNode> navNodes;
    QVector<Diagnostic> diagnostics;
    QString nccRelPath;
    bool isDaisy202 = false;
    bool looksLikeDaisy3 = false;
    QStringList nonLocalVolumes;
};

/// Parse NCC content (already decoded to Unicode). bookRoot is used to resolve
/// relative target hrefs and verify they stay inside the package.
NccData parseNcc(const QString &html, const QString &bookRoot, const QString &nccRelPath);

/// Read an NCC file from disk; detects encoding from BOM/declarations/metadata.
NccData loadNccFile(const QString &absolutePath, const QString &bookRoot,
                    const QString &nccRelPath, TextEncoding *usedEncoding = nullptr);

} // namespace daisy
