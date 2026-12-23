#pragma once

#include "core/models.h"
#include "daisy/ncc_parser.h"

#include <QHash>
#include <QStringList>
#include <QVector>

namespace daisy {

struct Timeline {
    QVector<Phrase> phrases;
    QHash<QString, int> smilIdToPhrase;       ///< "lowercase-relpath#id" -> global phrase
    QHash<QString, QVector<int>> phrasesBySmil;
    QStringList orderedSmilFiles;
    QVector<Diagnostic> diagnostics;

    int resolveSmilTarget(const QString &smilFile, const QString &fragment) const;
    int firstPhraseOfSmil(const QString &smilFile) const;
};

/// Build the global playback order. The NCC's navigation nodes are updated in place
/// (phraseIndex / navNodeIds) and diagnostics are appended to the timeline.
Timeline buildTimeline(const QString &bookRoot, const QString &nccRelPath,
                       const NccData &ncc, QVector<NavNode> &navNodes);

/// Resolve NCC targets that point to text documents/phrases (also used for pages).
void resolveNavigationTargets(const QString &nccRelPath, QVector<NavNode> &navNodes,
                              Timeline &timeline);

} // namespace daisy
