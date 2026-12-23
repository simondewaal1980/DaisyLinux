#include "playback/planner.h"

#include <algorithm>
#include <cmath>

namespace daisy {

double knownClipDuration(const AudioClip &clip)
{
    if (!clip.playable || !clip.end.has_value())
        return 0.0;
    return std::max(0.0, *clip.end - clip.begin);
}

bool phraseHasPlayableAudio(const Phrase &phrase)
{
    for (const AudioClip &c : phrase.clips) {
        if (c.playable)
            return true;
    }
    return false;
}

bool phraseIsNavigable(const Phrase &phrase)
{
    return phrase.hasText() || phraseHasPlayableAudio(phrase);
}

double phraseDuration(const Phrase &phrase)
{
    double total = 0.0;
    for (const AudioClip &c : phrase.clips)
        total += knownClipDuration(c);
    return total;
}

double phraseStartTime(const QVector<Phrase> &phrases, int phraseIndex)
{
    double total = 0.0;
    const int end = qBound(0, phraseIndex, phrases.size());
    for (int i = 0; i < end; ++i)
        total += phraseDuration(phrases.at(i));
    return total;
}

double totalKnownDuration(const QVector<Phrase> &phrases)
{
    double total = 0.0;
    for (const Phrase &p : phrases)
        total += phraseDuration(p);
    return total;
}

double globalTimeForPosition(const QVector<Phrase> &phrases, const PlaybackPosition &pos)
{
    if (phrases.isEmpty())
        return 0.0;
    const int pi = qBound(0, pos.phraseIndex, phrases.size() - 1);
    double total = phraseStartTime(phrases, pi);
    const Phrase &p = phrases.at(pi);
    for (int i = 0; i < pos.clipIndex && i < p.clips.size(); ++i)
        total += knownClipDuration(p.clips.at(i));
    if (pos.clipIndex >= 0 && pos.clipIndex < p.clips.size()) {
        const double maxDur = knownClipDuration(p.clips.at(pos.clipIndex));
        total += maxDur > 0.0 ? qBound(0.0, pos.offsetSeconds, maxDur) : std::max(0.0, pos.offsetSeconds);
    }
    return total;
}

PlaybackPosition startPositionForPhrase(const QVector<Phrase> &phrases, int phraseIndex)
{
    PlaybackPosition pos;
    pos.phraseIndex = qBound(0, phraseIndex, qMax(0, phrases.size() - 1));
    pos.clipIndex = 0;
    pos.offsetSeconds = 0.0;
    if (pos.phraseIndex < phrases.size()) {
        const Phrase &p = phrases.at(pos.phraseIndex);
        // Prefer the first playable clip when the phrase has both broken and playable clips.
        for (int i = 0; i < p.clips.size(); ++i) {
            if (p.clips.at(i).playable) {
                pos.clipIndex = i;
                break;
            }
        }
    }
    return pos;
}

int nextPlayablePhrase(const QVector<Phrase> &phrases, int fromPhrase, int direction)
{
    if (phrases.isEmpty() || direction == 0)
        return -1;
    const int step = direction > 0 ? 1 : -1;
    int i = fromPhrase + step;
    while (i >= 0 && i < phrases.size()) {
        if (phraseHasPlayableAudio(phrases.at(i)))
            return i;
        i += step;
    }
    return -1;
}

int nextNavigablePhrase(const QVector<Phrase> &phrases, int fromPhrase, int direction)
{
    if (phrases.isEmpty() || direction == 0)
        return -1;
    const int step = direction > 0 ? 1 : -1;
    int i = fromPhrase + step;
    while (i >= 0 && i < phrases.size()) {
        if (phraseIsNavigable(phrases.at(i)))
            return i;
        i += step;
    }
    return -1;
}

int firstPlayablePhrase(const QVector<Phrase> &phrases)
{
    for (int i = 0; i < phrases.size(); ++i) {
        if (phraseHasPlayableAudio(phrases.at(i)))
            return i;
    }
    return -1;
}

int lastPlayablePhrase(const QVector<Phrase> &phrases)
{
    for (int i = phrases.size() - 1; i >= 0; --i) {
        if (phraseHasPlayableAudio(phrases.at(i)))
            return i;
    }
    return -1;
}

int firstNavigablePhrase(const QVector<Phrase> &phrases)
{
    for (int i = 0; i < phrases.size(); ++i) {
        if (phraseIsNavigable(phrases.at(i)))
            return i;
    }
    return -1;
}

PlaybackPosition positionForTime(const QVector<Phrase> &phrases, double seconds)
{
    PlaybackPosition pos;
    if (phrases.isEmpty())
        return pos;
    double remaining = std::max(0.0, seconds);
    for (int i = 0; i < phrases.size(); ++i) {
        const Phrase &p = phrases.at(i);
        double phrDur = phraseDuration(p);
        if (remaining <= phrDur + 1e-6 && phrDur > 0.0) {
            pos.phraseIndex = i;
            double rem = remaining;
            for (int ci = 0; ci < p.clips.size(); ++ci) {
                const AudioClip &c = p.clips.at(ci);
                if (!c.playable)
                    continue;
                const double d = knownClipDuration(c);
                if (d <= 0.0 || rem <= d + 1e-6) {
                    pos.clipIndex = ci;
                    pos.offsetSeconds = qBound(0.0, rem, d > 0.0 ? d : rem);
                    return pos;
                }
                rem -= d;
            }
            pos.clipIndex = 0;
            pos.offsetSeconds = 0.0;
            return pos;
        }
        remaining -= phrDur;
    }
    // Beyond known duration: return last playable phrase start (or last phrase).
    int last = lastPlayablePhrase(phrases);
    if (last < 0)
        last = phrases.size() - 1;
    return startPositionForPhrase(phrases, last);
}

int nextHeadingPhrase(const QVector<NavNode> &navNodes, int currentPhrase, int direction,
                      bool sameOrHigherOnly)
{
    if (direction == 0)
        return -1;
    // Determine current heading level if sameOrHigherOnly is requested.
    int currentHeadingLevel = 0;
    if (sameOrHigherOnly) {
        int bestPhrase = -1;
        for (const NavNode &n : navNodes) {
            if (!n.isHeading() || !n.local || n.phraseIndex < 0)
                continue;
            if (n.phraseIndex <= currentPhrase && n.phraseIndex >= bestPhrase) {
                bestPhrase = n.phraseIndex;
                currentHeadingLevel = n.headingLevel > 0 ? n.headingLevel : n.level;
            }
        }
        if (currentHeadingLevel <= 0)
            currentHeadingLevel = 1;
    }

    if (direction > 0) {
        int best = -1;
        int bestPhrase = INT_MAX;
        for (const NavNode &n : navNodes) {
            if (!n.isHeading() || !n.local || n.phraseIndex < 0)
                continue;
            if (n.phraseIndex <= currentPhrase)
                continue;
            const int lvl = n.headingLevel > 0 ? n.headingLevel : n.level;
            if (sameOrHigherOnly && lvl > currentHeadingLevel)
                continue;
            if (n.phraseIndex < bestPhrase) {
                bestPhrase = n.phraseIndex;
                best = n.phraseIndex;
            }
        }
        return best;
    }
    int best = -1;
    int bestPhrase = -1;
    for (const NavNode &n : navNodes) {
        if (!n.isHeading() || !n.local || n.phraseIndex < 0)
            continue;
        if (n.phraseIndex >= currentPhrase)
            continue;
        const int lvl = n.headingLevel > 0 ? n.headingLevel : n.level;
        if (sameOrHigherOnly && lvl > currentHeadingLevel)
            continue;
        if (n.phraseIndex > bestPhrase) {
            bestPhrase = n.phraseIndex;
            best = n.phraseIndex;
        }
    }
    return best;
}

int nextPagePhrase(const QVector<NavNode> &navNodes, int currentPhrase, int direction)
{
    if (direction == 0)
        return -1;
    if (direction > 0) {
        int best = -1;
        int bestPhrase = INT_MAX;
        for (const NavNode &n : navNodes) {
            if (!n.isPage() || !n.local || n.phraseIndex < 0)
                continue;
            if (n.phraseIndex <= currentPhrase)
                continue;
            if (n.phraseIndex < bestPhrase) {
                bestPhrase = n.phraseIndex;
                best = n.phraseIndex;
            }
        }
        return best;
    }
    int best = -1;
    int bestPhrase = -1;
    for (const NavNode &n : navNodes) {
        if (!n.isPage() || !n.local || n.phraseIndex < 0)
            continue;
        if (n.phraseIndex >= currentPhrase)
            continue;
        if (n.phraseIndex > bestPhrase) {
            bestPhrase = n.phraseIndex;
            best = n.phraseIndex;
        }
    }
    return best;
}

HeadingInfo currentHeading(const QVector<NavNode> &navNodes, int currentPhrase)
{
    HeadingInfo info;
    int bestPhrase = -1;
    for (const NavNode &n : navNodes) {
        if (!n.isHeading() || !n.local || n.phraseIndex < 0)
            continue;
        if (n.phraseIndex <= currentPhrase && n.phraseIndex >= bestPhrase) {
            bestPhrase = n.phraseIndex;
            info.level = n.headingLevel > 0 ? n.headingLevel : n.level;
            info.navNodeId = n.id;
            info.label = n.label;
        }
    }
    return info;
}

int findNavNodeByLabel(const QVector<NavNode> &navNodes, const QString &label)
{
    const QString needle = label.trimmed();
    if (needle.isEmpty())
        return -1;
    for (const NavNode &n : navNodes) {
        if (n.label.compare(needle, Qt::CaseInsensitive) == 0 && n.local && n.phraseIndex >= 0)
            return n.id;
    }
    return -1;
}

} // namespace daisy
