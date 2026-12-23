#pragma once

#include "core/models.h"

#include <QString>
#include <QVector>

namespace daisy {

/// Duration of a clip when both bounds are known; <= 0 when the end is open.
double knownClipDuration(const AudioClip &clip);
bool phraseHasPlayableAudio(const Phrase &phrase);
bool phraseIsNavigable(const Phrase &phrase);

/// Sum of known clip durations in a phrase (0 if unknown).
double phraseDuration(const Phrase &phrase);
/// Sum of known phrase durations before phraseIndex.
double phraseStartTime(const QVector<Phrase> &phrases, int phraseIndex);
double totalKnownDuration(const QVector<Phrase> &phrases);
double globalTimeForPosition(const QVector<Phrase> &phrases, const PlaybackPosition &pos);

PlaybackPosition startPositionForPhrase(const QVector<Phrase> &phrases, int phraseIndex);

/// Find the next phrase (direction +1/-1) satisfying the predicate.
int nextPlayablePhrase(const QVector<Phrase> &phrases, int fromPhrase, int direction);
int nextNavigablePhrase(const QVector<Phrase> &phrases, int fromPhrase, int direction);
int firstPlayablePhrase(const QVector<Phrase> &phrases);
int lastPlayablePhrase(const QVector<Phrase> &phrases);
int firstNavigablePhrase(const QVector<Phrase> &phrases);

/// Locate a phrase/clip offset for an absolute time in seconds.
PlaybackPosition positionForTime(const QVector<Phrase> &phrases, double seconds);

/// Navigation helpers over the flat NCC navigation tree (in document order).
int nextHeadingPhrase(const QVector<NavNode> &navNodes, int currentPhrase, int direction,
                      bool sameOrHigherOnly = false);
int nextPagePhrase(const QVector<NavNode> &navNodes, int currentPhrase, int direction);
struct HeadingInfo {
    int level = 0;
    int navNodeId = -1;
    QString label;
};
HeadingInfo currentHeading(const QVector<NavNode> &navNodes, int currentPhrase);
int findNavNodeByLabel(const QVector<NavNode> &navNodes, const QString &label);

} // namespace daisy
