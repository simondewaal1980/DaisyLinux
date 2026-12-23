#include "daisy/timeline.h"

#include "core/natural_sort.h"
#include "daisy/encoding.h"
#include "daisy/smil_parser.h"
#include "daisy/uri.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <algorithm>

namespace daisy {

static QString fileKey(const QString &rel)
{
    QString k = rel;
    k.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return k.toLower();
}

int Timeline::resolveSmilTarget(const QString &smilFile, const QString &fragment) const
{
    const QString key = fileKey(smilFile);
    if (!fragment.isEmpty()) {
        const auto it = smilIdToPhrase.constFind(key + QLatin1Char('#') + fragment);
        if (it != smilIdToPhrase.constEnd())
            return it.value();
    }
    return firstPhraseOfSmil(smilFile);
}

int Timeline::firstPhraseOfSmil(const QString &smilFile) const
{
    const auto it = phrasesBySmil.constFind(fileKey(smilFile));
    if (it == phrasesBySmil.constEnd() || it.value().isEmpty())
        return -1;
    return it.value().first();
}

static QStringList discoverSmilFiles(const QString &bookRoot)
{
    QStringList files;
    QDir root(bookRoot);
    QDirIterator it(bookRoot, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString abs = it.filePath();
        const QString rel = root.relativeFilePath(abs);
        // Ignore hidden metadata and macOS resource forks.
        const QStringList parts = rel.split(QLatin1Char('/'));
        bool skip = false;
        for (const QString &part : parts) {
            if (part.startsWith(QLatin1Char('.')) || part.compare(QLatin1String("__MACOSX"), Qt::CaseInsensitive) == 0) {
                skip = true;
                break;
            }
        }
        if (skip)
            continue;
        if (QFileInfo(abs).suffix().compare(QLatin1String("smil"), Qt::CaseInsensitive) == 0)
            files << rel;
    }
    std::sort(files.begin(), files.end(), naturalLess);
    return files;
}

Timeline buildTimeline(const QString &bookRoot, const QString &nccRelPath,
                       const NccData &ncc, QVector<NavNode> &navNodes)
{
    Timeline tl;
    QStringList discovered = discoverSmilFiles(bookRoot);

    QStringList ordered;
    QSet<QString> seenKeys;

    auto addOrdered = [&](const QString &rel) {
        if (rel.isEmpty())
            return;
        const QString key = fileKey(rel);
        if (seenKeys.contains(key))
            return;
        seenKeys.insert(key);
        ordered << rel;
    };

    // 1. master.smil in the package root takes precedence.
    const QString masterRel = findCaseInsensitiveFile(bookRoot, QStringLiteral("master.smil"));
    bool usedMaster = false;
    if (!masterRel.isEmpty()) {
        QFile mf(QDir(bookRoot).absoluteFilePath(masterRel));
        if (mf.open(QIODevice::ReadOnly)) {
            const QString xml = decodeTextBytes(mf.readAll());
            const QStringList refs = parseMasterSmilRefs(xml, bookRoot, masterRel);
            if (!refs.isEmpty()) {
                usedMaster = true;
                for (const QString &rel : refs)
                    addOrdered(rel);
            }
        }
    }

    // 2. Otherwise (or when master.smil had no refs), order by first NCC references.
    if (!usedMaster) {
        for (const NavNode &node : navNodes) {
            if (!node.local || node.targetFile.isEmpty())
                continue;
            if (node.targetFile.endsWith(QLatin1String(".smil"), Qt::CaseInsensitive)) {
                QString rel = node.targetFile;
                if (!seenKeys.contains(fileKey(rel))) {
                    const QString found = findCaseInsensitiveFile(bookRoot, rel);
                    if (!found.isEmpty()) {
                        // Use actual on-disk case.
                        QString actual = found;
                        for (const QString &d : discovered) {
                            if (fileKey(d) == fileKey(found)) {
                                actual = d;
                                break;
                            }
                        }
                        addOrdered(actual);
                    } else {
                        addOrdered(rel);
                        tl.diagnostics.append({Severity::Warning, QStringLiteral("missing-smil"),
                                               QStringLiteral("SMIL-bestand uit NCC niet gevonden: %1").arg(rel),
                                               nccRelPath, -1});
                    }
                }
            }
        }
    }

    // 3. Append every remaining SMIL file in natural sort order.
    for (const QString &rel : discovered)
        addOrdered(rel);

    // Parse each SMIL once, in order.
    QHash<QString, SmilData> parsed;
    for (const QString &rel : ordered) {
        const QString key = fileKey(rel);
        const QString abs = QDir(bookRoot).absoluteFilePath(rel);
        if (!QFileInfo::exists(abs)) {
            if (!parsed.contains(key)) {
                tl.diagnostics.append({Severity::Warning, QStringLiteral("missing-smil"),
                                       QStringLiteral("SMIL-bestand niet gevonden: %1").arg(rel),
                                       rel, -1});
            }
            continue;
        }
        SmilData sd = loadSmilFile(abs, bookRoot, rel);
        for (const Diagnostic &d : sd.diagnostics)
            tl.diagnostics.append(d);

        // Global phrase indices for this file.
        int firstGlobal = -1;
        QVector<int> globalIndices;
        for (int localIdx = 0; localIdx < sd.phrases.size(); ++localIdx) {
            const SmilPhrase &sp = sd.phrases[localIdx];
            Phrase p;
            p.index = tl.phrases.size();
            p.clips = sp.clips;
            p.text = sp.text;
            p.smilFile = rel;
            p.smilId = sp.localId;
            globalIndices << p.index;
            if (firstGlobal < 0)
                firstGlobal = p.index;
            tl.phrases.append(p);
        }
        if (!globalIndices.isEmpty()) {
            tl.phrasesBySmil[key].append(globalIndices);
            // Also register the relative path as written in master/NCC (case variations).
            if (rel != key)
                tl.phrasesBySmil[key] = tl.phrasesBySmil.value(key);
        } else {
            // Ensure key exists but with empty list? Not needed; firstPhrase returns -1.
        }
        for (auto it = sd.idToPhrase.constBegin(); it != sd.idToPhrase.constEnd(); ++it) {
            const int localIdx = it.value();
            if (localIdx >= 0 && localIdx < globalIndices.size()) {
                const QString idKey = key + QLatin1Char('#') + it.key();
                if (!tl.smilIdToPhrase.contains(idKey))
                    tl.smilIdToPhrase.insert(idKey, globalIndices[localIdx]);
                else
                    tl.diagnostics.append({Severity::Warning, QStringLiteral("duplicate-phrase-id"),
                                           QStringLiteral("Dubbel phrase-doel %1#%2").arg(rel, it.key()),
                                           rel, globalIndices[localIdx]});
            }
        }
        parsed.insert(key, sd);
        tl.orderedSmilFiles << rel;
    }

    resolveNavigationTargets(nccRelPath, navNodes, tl);
    return tl;
}

void resolveNavigationTargets(const QString &nccRelPath, QVector<NavNode> &navNodes,
                              Timeline &timeline)
{
    const QString nccKey = fileKey(nccRelPath);

    // Index text references once instead of scanning every phrase for every nav node.
    QHash<QString, int> docIdToPhrase;
    QHash<QString, int> anyIdToPhrase;
    for (const Phrase &p : timeline.phrases) {
        if (!p.text.has_value())
            continue;
        if (!p.text->elementId.isEmpty()) {
            const QString docKey = fileKey(p.text->document) + QChar(0x1f) + p.text->elementId;
            if (!docIdToPhrase.contains(docKey))
                docIdToPhrase.insert(docKey, p.index);
            auto anyIt = anyIdToPhrase.find(p.text->elementId);
            if (anyIt == anyIdToPhrase.end())
                anyIdToPhrase.insert(p.text->elementId, p.index);
            else if (anyIt.value() >= 0 && anyIt.value() != p.index)
                anyIt.value() = -2; // ambiguous across phrases
        }
    }

    auto matchTextRef = [&](const QString &docRel, const QString &id) -> int {
        if (id.isEmpty())
            return -1;
        const QString docKey = fileKey(docRel) + QChar(0x1f) + id;
        const auto it = docIdToPhrase.constFind(docKey);
        return it != docIdToPhrase.constEnd() ? it.value() : -1;
    };

    auto matchAnyDocId = [&](const QString &id) -> int {
        if (id.isEmpty())
            return -1;
        const auto it = anyIdToPhrase.constFind(id);
        return it != anyIdToPhrase.constEnd() ? it.value() : -1;
    };

    for (NavNode &node : navNodes) {
        if (!node.local)
            continue;
        int resolved = -1;
        if (!node.targetFile.isEmpty()) {
            if (node.targetFile.endsWith(QLatin1String(".smil"), Qt::CaseInsensitive)) {
                const QString key = fileKey(node.targetFile);
                const QString idKey = key + QLatin1Char('#') + node.targetFragment;
                if (!node.targetFragment.isEmpty()) {
                    const auto it = timeline.smilIdToPhrase.constFind(idKey);
                    if (it != timeline.smilIdToPhrase.constEnd()) {
                        resolved = it.value();
                    } else {
                        timeline.diagnostics.append({Severity::Warning, QStringLiteral("unknown-smil-id"),
                                                     QStringLiteral("Onbekend SMIL-doel '%1#%2' voor navigatie '%3'")
                                                         .arg(node.targetFile, node.targetFragment, node.label),
                                                     node.targetFile, -1});
                        resolved = timeline.firstPhraseOfSmil(node.targetFile);
                    }
                } else {
                    resolved = timeline.firstPhraseOfSmil(node.targetFile);
                }
            } else {
                // Target to a text document (often ncc.html#page_1 or xhtml#id).
                resolved = matchTextRef(node.targetFile, node.targetFragment);
                if (resolved < 0 && !node.targetFragment.isEmpty() && fileKey(node.targetFile) == nccKey) {
                    // Page spans may be matched through the ncc document directly.
                    resolved = matchAnyDocId(node.targetFragment);
                }
            }
        }
        if (resolved < 0 && !node.nccElementId.isEmpty()) {
            resolved = matchTextRef(nccRelPath, node.nccElementId);
            if (resolved < 0) {
                const int any = matchAnyDocId(node.nccElementId);
                if (any >= 0)
                    resolved = any;
            }
        }
        if (resolved >= 0 && resolved < timeline.phrases.size()) {
            node.phraseIndex = resolved;
            Phrase &p = timeline.phrases[resolved];
            if (!p.navNodeIds.contains(node.id))
                p.navNodeIds.append(node.id);
            if (p.navNodeId < 0 || node.isHeading())
                p.navNodeId = node.id;
        }
    }
}

} // namespace daisy
