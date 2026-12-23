#include "playback/playback_session.h"

#include "audio/qaudio_output.h"
#include "playback/planner.h"

#include <QDir>
#include <QMetaType>
#include <QSet>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace daisy {

struct PcmChunk {
    QByteArray data;
    int frames = 0;
    int phraseIndex = -1;
    int clipIndex = -1;
    double sourceStart = 0.0;
    double speed = 1.0;
};

struct WorkerEvent {
    int phraseIndex = -1;
    int clipIndex = -1;
    QString message;
};

struct WorkerShared {
    std::mutex mutex;
    std::condition_variable cvSpace;
    std::condition_variable cvData;
    std::queue<PcmChunk> queue;
    int queuedFrames = 0;
    int limitFrames = 44100 * 2; // ~2 seconds decoded ahead
    bool finished = false;
    std::queue<WorkerEvent> events;
};

struct RenderLogEntry {
    quint64 outputFrame = 0;
    int phraseIndex = -1;
    int clipIndex = -1;
    double sourceStart = 0.0;
    double speed = 1.0;
};

struct PendingChunk {
    PcmChunk chunk;
    int offsetFrames = 0;
};

static void workerMain(std::shared_ptr<WorkerShared> shared,
                       std::shared_ptr<std::atomic<bool>> cancel,
                       std::shared_ptr<LoadedBook> book,
                       PlaybackPosition start,
                       double speed,
                       PlaybackSession::DecoderFactory factory)
{
    auto pushEvent = [&](int phraseIndex, int clipIndex, const QString &message) {
        {
            std::lock_guard<std::mutex> lock(shared->mutex);
            shared->events.push({phraseIndex, clipIndex, message});
        }
        shared->cvData.notify_all();
    };

    auto finish = [&]() {
        {
            std::lock_guard<std::mutex> lock(shared->mutex);
            shared->finished = true;
        }
        shared->cvData.notify_all();
    };

    auto pushChunk = [&](PcmChunk chunk) -> bool {
        std::unique_lock<std::mutex> lock(shared->mutex);
        shared->cvSpace.wait(lock, [&] {
            return cancel->load() || shared->queuedFrames < shared->limitFrames;
        });
        if (cancel->load())
            return false;
        shared->queuedFrames += chunk.frames;
        shared->queue.push(std::move(chunk));
        shared->cvData.notify_all();
        return true;
    };

    try {
        if (!book || start.phraseIndex < 0 || start.phraseIndex >= book->timeline.phrases.size()) {
            finish();
            return;
        }

        const auto &phrases = book->timeline.phrases;
        bool stopping = false;
        for (int pi = start.phraseIndex; pi < phrases.size() && !stopping; ++pi) {
            if (cancel->load())
                break;
            const Phrase &phrase = phrases.at(pi);
            const int firstClip = (pi == start.phraseIndex) ? qMax(0, start.clipIndex) : 0;
            for (int ci = firstClip; ci < phrase.clips.size(); ++ci) {
                if (cancel->load())
                    break;
                const AudioClip &clip = phrase.clips.at(ci);
                if (!clip.playable) {
                    if (!clip.error.isEmpty())
                        pushEvent(pi, ci, clip.error);
                    continue;
                }
                const double clipOffset = (pi == start.phraseIndex && ci == start.clipIndex)
                                              ? qMax(0.0, start.offsetSeconds)
                                              : 0.0;
                if (clip.end.has_value() && clip.begin + clipOffset >= *clip.end - 1e-6)
                    continue;

                std::unique_ptr<ClipDecoder> decoder;
                if (factory)
                    decoder = factory();
                else
                    decoder = std::make_unique<FfmpegDecoder>();
                QString err;
                const QString absPath = QDir(book->rootPath).absoluteFilePath(clip.source);
                if (!decoder || !decoder->open(absPath, clip.begin + clipOffset, clip.end, speed, &err)) {
                    pushEvent(pi, ci, err.isEmpty()
                                           ? QStringLiteral("audiobestand kon niet worden geopend: %1").arg(clip.source)
                                           : err);
                    continue;
                }

                double sourceOffset = clipOffset;
                const double clipEndOffset = clip.end.has_value()
                                                 ? std::max(0.0, *clip.end - clip.begin)
                                                 : -1.0;
                std::vector<qint16> pcm(4096 * FfmpegDecoder::kChannels);
                while (!cancel->load()) {
                    const int got = decoder->readFrames(pcm.data(), 4096);
                    if (got < 0) {
                        pushEvent(pi, ci, decoder->lastError().isEmpty()
                                               ? QStringLiteral("decodeerfout in %1").arg(clip.source)
                                               : decoder->lastError());
                        break;
                    }
                    if (got == 0)
                        break;
                    PcmChunk chunk;
                    chunk.data = QByteArray(reinterpret_cast<const char *>(pcm.data()), got * 4);
                    chunk.frames = got;
                    chunk.phraseIndex = pi;
                    chunk.clipIndex = ci;
                    chunk.sourceStart = sourceOffset;
                    chunk.speed = speed;
                    if (!pushChunk(std::move(chunk))) {
                        stopping = true;
                        break;
                    }
                    sourceOffset += static_cast<double>(got) / FfmpegDecoder::kSampleRate * speed;
                    if (clipEndOffset >= 0.0 && sourceOffset >= clipEndOffset - 1e-6)
                        break;
                }
                if (stopping)
                    break;
            }
        }
    } catch (const std::exception &e) {
        try {
            pushEvent(-1, -1, QStringLiteral("Onverwachte fout bij het decoderen van audio: %1")
                                 .arg(QString::fromUtf8(e.what())));
        } catch (...) {
        }
    } catch (...) {
        try {
            pushEvent(-1, -1, QStringLiteral("Onverwachte fout bij het decoderen van audio."));
        } catch (...) {
        }
    }
    finish();
}

struct PlaybackSession::Impl {
    PlaybackSession *q = nullptr;

    std::shared_ptr<LoadedBook> book;
    DecoderFactory decoderFactory;
    OutputFactory outputFactory;
    std::unique_ptr<AudioOutput> output;

    State state = State::Stopped;
    PlaybackPosition current;
    PlaybackPosition epochAnchor;
    int lastReportedPhrase = -1;

    std::shared_ptr<WorkerShared> shared;
    std::shared_ptr<std::atomic<bool>> cancel;
    std::thread worker;

    std::optional<PendingChunk> pending;
    std::deque<RenderLogEntry> log;
    quint64 framesWritten = 0;
    qint64 playedOffset = 0;
    qint64 pausePlayedFrames = -1;
    qint64 lastPlayed = 0;
    bool epochActive = false;
    bool finishEmitted = false;
    int recoveryAttempts = 0;
    std::chrono::steady_clock::time_point lastRecoveryClock{};
    QSet<quint64> failedClips;
    QString lastWarning;

    static quint64 clipKey(int phraseIndex, int clipIndex)
    {
        return (static_cast<quint64>(static_cast<quint32>(phraseIndex)) << 32) |
               static_cast<quint32>(clipIndex);
    }

    bool phraseHasUsableAudio(int phraseIndex) const
    {
        if (!book || phraseIndex < 0 || phraseIndex >= book->timeline.phrases.size())
            return false;
        const Phrase &p = book->timeline.phrases.at(phraseIndex);
        for (int ci = 0; ci < p.clips.size(); ++ci) {
            if (p.clips.at(ci).playable && !failedClips.contains(clipKey(phraseIndex, ci)))
                return true;
        }
        return false;
    }

    int nextUsablePlayablePhrase(int fromPhrase, int direction) const
    {
        if (!book || direction == 0)
            return -1;
        const int step = direction > 0 ? 1 : -1;
        const int n = book->timeline.phrases.size();
        for (int i = fromPhrase + step; i >= 0 && i < n; i += step) {
            if (phraseHasUsableAudio(i))
                return i;
        }
        return -1;
    }

    double speed = 1.0;
    bool speedAvailable = true;
    qreal volume = 1.0;
    bool muted = false;

    bool sleepTimerActive = false;
    qint64 sleepRemainingMs = 0;
    bool sleepAfterPhrase = false;
    std::chrono::steady_clock::time_point lastPollClock = std::chrono::steady_clock::now();

    void emitWarning(const QString &msg)
    {
        lastWarning = msg;
        emit q->warning(msg);
    }

    qreal effectiveVolume() const { return muted ? 0.0 : volume; }

    void clearWorker()
    {
        if (cancel)
            cancel->store(true);
        if (shared) {
            {
                std::lock_guard<std::mutex> lock(shared->mutex);
                while (!shared->queue.empty())
                    shared->queue.pop();
                shared->queuedFrames = 0;
            }
            shared->cvSpace.notify_all();
            shared->cvData.notify_all();
        }
        if (worker.joinable())
            worker.join();
        cancel.reset();
        shared.reset();
    }

    void clearBuffered()
    {
        pending.reset();
        log.clear();
        framesWritten = 0;
        playedOffset = 0;
        pausePlayedFrames = -1;
        lastPlayed = 0;
    }

    void stopOutput()
    {
        if (output)
            output->stop();
    }

    bool ensureOutput(QString *error)
    {
        if (output)
            return true;
        if (outputFactory)
            output = outputFactory();
        else
            output = std::make_unique<QAudioSinkOutput>();
        if (!output) {
            if (error)
                *error = QStringLiteral("geen audio-uitgang beschikbaar");
            return false;
        }
        return true;
    }

    void startWorker(const PlaybackPosition &pos)
    {
        clearWorker();
        shared = std::make_shared<WorkerShared>();
        cancel = std::make_shared<std::atomic<bool>>(false);
        worker = std::thread(workerMain, shared, cancel, book, pos, speed, decoderFactory);
    }

    bool startEpoch(const PlaybackPosition &pos)
    {
        clearWorker();
        clearBuffered();
        epochActive = false;
        QString err;
        if (!ensureOutput(&err)) {
            emitWarning(QStringLiteral("Audio-uitgang niet beschikbaar: %1").arg(err));
            return false;
        }
        output->setVolume(effectiveVolume());
        if (!output->start(PcmFormat{}, &err)) {
            emitWarning(QStringLiteral("Audio-uitgang kon niet worden gestart: %1").arg(err));
            return false;
        }
        epochAnchor = pos;
        current = pos;
        lastReportedPhrase = pos.phraseIndex;
        finishEmitted = false;
        epochActive = true;
        startWorker(pos);
        lastPollClock = std::chrono::steady_clock::now();
        emit q->phraseChanged(pos.phraseIndex);
        emit q->positionChanged();
        return true;
    }

    void drainEvents()
    {
        if (!shared)
            return;
        std::queue<WorkerEvent> events;
        {
            std::lock_guard<std::mutex> lock(shared->mutex);
            std::swap(events, shared->events);
        }
        while (!events.empty()) {
            const WorkerEvent ev = events.front();
            events.pop();
            if (ev.phraseIndex >= 0 && ev.clipIndex >= 0)
                failedClips.insert(clipKey(ev.phraseIndex, ev.clipIndex));
            emitWarning(ev.message);
        }
    }

    bool normalizeStartForPlayback(PlaybackPosition *pos)
    {
        if (!book || book->timeline.phrases.isEmpty())
            return false;
        const auto &phrases = book->timeline.phrases;
        if (pos->phraseIndex < 0 || pos->phraseIndex >= phrases.size()) {
            int first = -1;
            for (int i = 0; i < phrases.size(); ++i) {
                if (phraseHasUsableAudio(i)) {
                    first = i;
                    break;
                }
            }
            if (first < 0)
                return false;
            *pos = startPositionForPhrase(phrases, first);
        }
        if (!phraseHasUsableAudio(pos->phraseIndex)) {
            const int next = nextUsablePlayablePhrase(pos->phraseIndex, +1);
            if (next >= 0) {
                *pos = startPositionForPhrase(phrases, next);
                emitWarning(QStringLiteral("Deze passage bevat geen afspeelbare audio; "
                                           "verder bij de volgende passage."));
                return true;
            }
            return false;
        }
        const Phrase &p = phrases.at(pos->phraseIndex);
        if (pos->clipIndex < 0 || pos->clipIndex >= p.clips.size())
            pos->clipIndex = 0;
        const auto usableClip = [&](int ci) {
            return ci >= 0 && ci < p.clips.size() && p.clips.at(ci).playable &&
                   !failedClips.contains(clipKey(pos->phraseIndex, ci));
        };
        if (!usableClip(pos->clipIndex)) {
            bool found = false;
            for (int ci = pos->clipIndex + 1; ci < p.clips.size(); ++ci) {
                if (usableClip(ci)) {
                    pos->clipIndex = ci;
                    pos->offsetSeconds = 0.0;
                    found = true;
                    break;
                }
            }
            if (!found) {
                for (int ci = 0; ci < p.clips.size(); ++ci) {
                    if (usableClip(ci)) {
                        pos->clipIndex = ci;
                        pos->offsetSeconds = 0.0;
                        found = true;
                        break;
                    }
                }
            }
            if (!found)
                return false;
        }
        pos->offsetSeconds = std::max(0.0, pos->offsetSeconds);
        return true;
    }

    void stopWorkerAndOutput(bool alsoStopOutput)
    {
        clearWorker();
        if (alsoStopOutput)
            stopOutput();
        clearBuffered();
        epochActive = false;
    }

    void pausePlayback(bool sleepTimer)
    {
        if (state != State::Playing)
            return;
        if (!sleepTimer) {
            // Update the clock before pausing (this may itself stop playback).
            q->poll();
            if (state != State::Playing)
                return;
        }
        if (output) {
            // Freeze the output clock at the pre-pause position; some backends
            // advance their processed counter while suspended or on resume.
            pausePlayedFrames = output->playedFrames();
            output->pause();
        }
        state = State::Paused;
        lastPollClock = std::chrono::steady_clock::now();
        emit q->stateChanged(state);
        emit q->positionChanged();
        if (sleepTimer) {
            // TransportBar listens to sleepTimerTriggered (connected first); the
            // playbackEvent lets the reader add the automatic sleep-timer bookmark
            // and make the final status announcement.
            emit q->sleepTimerTriggered();
            emit q->playbackEvent(PlaybackEvent::SleepTimer);
        } else {
            emit q->playbackEvent(PlaybackEvent::Paused);
        }
    }

    void updateClock()
    {
        if (!output || !epochActive)
            return;
        const qint64 rawPlayed = output->playedFrames();
        qint64 effective = rawPlayed - playedOffset;
        const qint64 maxPlayed = static_cast<qint64>(framesWritten);
        if (effective > maxPlayed || effective < lastPlayed) {
            // Impossible/backwards output clock (for example a backend reset or
            // suspend/resume jump): rebase so the book clock stays at the last
            // played position instead of skipping ahead and stopping the book.
            playedOffset = rawPlayed - lastPlayed;
            effective = lastPlayed;
        }
        const qint64 played = qBound<qint64>(0, effective, maxPlayed);
        lastPlayed = played;

        PlaybackPosition np = epochAnchor;
        if (!log.empty()) {
            while (log.size() > 1 && static_cast<qint64>(log[1].outputFrame) <= played)
                log.pop_front();
            const RenderLogEntry &e = log.front();
            if (played >= static_cast<qint64>(e.outputFrame)) {
                np.phraseIndex = e.phraseIndex;
                np.clipIndex = e.clipIndex;
                np.offsetSeconds = e.sourceStart +
                                   static_cast<double>(played - static_cast<qint64>(e.outputFrame)) /
                                       FfmpegDecoder::kSampleRate * e.speed;
                np.offsetSeconds = std::max(0.0, np.offsetSeconds);
                if (book && np.phraseIndex >= 0 && np.phraseIndex < book->timeline.phrases.size()) {
                    const Phrase &p = book->timeline.phrases.at(np.phraseIndex);
                    if (np.clipIndex >= 0 && np.clipIndex < p.clips.size()) {
                        const double d = knownClipDuration(p.clips.at(np.clipIndex));
                        if (d > 0.0)
                            np.offsetSeconds = std::min(np.offsetSeconds, d);
                    }
                }
            }
        }

        const bool phraseChanged = np.phraseIndex != lastReportedPhrase;
        const bool posChanged = phraseChanged || np.clipIndex != current.clipIndex ||
                                std::abs(np.offsetSeconds - current.offsetSeconds) > 1e-4;
        current = np;
        if (phraseChanged) {
            lastReportedPhrase = np.phraseIndex;
            emit q->phraseChanged(np.phraseIndex);
            if (sleepAfterPhrase && state == State::Playing) {
                sleepAfterPhrase = false;
                pausePlayback(true);
                return;
            }
        }
        if (posChanged)
            emit q->positionChanged();
    }

    void handleOutputError()
    {
        const QString msg = output && !output->errorString().isEmpty()
                                ? output->errorString()
                                : QStringLiteral("onbekende audiofout");
        const PlaybackPosition resumePos = current;
        stopWorkerAndOutput(false);
        if (output) {
            output->stop();
            output.reset();
        }
        if (!book || book->timeline.phrases.isEmpty())
            return;

        const auto now = std::chrono::steady_clock::now();
        if (recoveryAttempts > 0 &&
            std::chrono::duration_cast<std::chrono::seconds>(now - lastRecoveryClock).count() >= 10)
            recoveryAttempts = 0;

        if (recoveryAttempts < 3) {
            ++recoveryAttempts;
            lastRecoveryClock = now;
            emitWarning(QStringLiteral("Audio-uitgang viel weg (%1); opnieuw proberen...").arg(msg));
            QString err;
            if (ensureOutput(&err)) {
                PlaybackPosition p = resumePos;
                if (normalizeStartForPlayback(&p)) {
                    const bool wasPaused = (state == State::Paused);
                    if (startEpoch(p)) {
                        if (wasPaused) {
                            output->pause();
                            state = State::Paused;
                            lastPollClock = std::chrono::steady_clock::now();
                            emit q->stateChanged(state);
                        }
                        return;
                    }
                }
            }
        }
        epochActive = false;
        state = State::Paused;
        lastPollClock = std::chrono::steady_clock::now();
        emitWarning(QStringLiteral("Audio-uitgang niet beschikbaar: %1").arg(msg));
        emit q->stateChanged(state);
        emit q->playbackEvent(PlaybackEvent::Paused);
    }

    bool workerIsFinishedAndDrained() const
    {
        if (!shared)
            return false;
        std::lock_guard<std::mutex> lock(shared->mutex);
        return shared->finished && shared->queue.empty() && shared->events.empty();
    }

    void finishPlayback()
    {
        if (finishEmitted)
            return;
        finishEmitted = true;
        drainEvents();
        clearWorker();
        stopOutput();
        clearBuffered();
        epochActive = false;
        state = State::Stopped;
        lastPollClock = std::chrono::steady_clock::now();
        emit q->stateChanged(state);
        emit q->positionChanged();
        emit q->playbackEvent(PlaybackEvent::Finished);
        emit q->finished();
    }

    void checkCompletion()
    {
        if (!shared)
            return;
        if (pending.has_value())
            return;
        if (!workerIsFinishedAndDrained())
            return;
        // Events are drained first so warnings are reported before finished().
        drainEvents();
        const qint64 rawPlayed = output ? output->playedFrames() : 0;
        const qint64 played = std::max<qint64>(0, rawPlayed - playedOffset);
        if (framesWritten == 0 || played >= static_cast<qint64>(framesWritten))
            finishPlayback();
    }

    void checkSleepTimer()
    {
        const auto now = std::chrono::steady_clock::now();
        const qint64 elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastPollClock).count();
        lastPollClock = now;
        if (!sleepTimerActive)
            return;
        sleepRemainingMs -= std::max<qint64>(0, elapsedMs);
        if (sleepRemainingMs <= 0) {
            sleepTimerActive = false;
            sleepRemainingMs = 0;
            pausePlayback(true);
        }
    }
};

PlaybackSession::PlaybackSession(QObject *parent)
    : QObject(parent)
    , d_(std::make_unique<Impl>())
{
    d_->q = this;
    d_->speedAvailable = FfmpegDecoder::isAtempoAvailable();
    qRegisterMetaType<daisy::PlaybackSession::State>("daisy::PlaybackSession::State");
    qRegisterMetaType<daisy::PlaybackSession::PlaybackEvent>("daisy::PlaybackSession::PlaybackEvent");
}

PlaybackSession::~PlaybackSession()
{
    d_->stopWorkerAndOutput(true);
    if (d_->output)
        d_->output.reset();
}

void PlaybackSession::setBook(const std::shared_ptr<LoadedBook> &book)
{
    d_->stopWorkerAndOutput(true);
    d_->book = book;
    d_->failedClips.clear();
    d_->state = State::Stopped;
    d_->finishEmitted = false;
    d_->recoveryAttempts = 0;
    d_->sleepTimerActive = false;
    d_->sleepRemainingMs = 0;
    d_->sleepAfterPhrase = false;
    d_->lastReportedPhrase = -1;
    PlaybackPosition p;
    if (book && !book->timeline.phrases.isEmpty()) {
        int first = firstNavigablePhrase(book->timeline.phrases);
        if (first < 0)
            first = 0;
        p = startPositionForPhrase(book->timeline.phrases, first);
    }
    d_->current = p;
    d_->epochAnchor = p;
    emit positionChanged();
    emit stateChanged(d_->state);
}

std::shared_ptr<LoadedBook> PlaybackSession::book() const
{
    return d_->book;
}

void PlaybackSession::setDecoderFactory(DecoderFactory factory)
{
    d_->decoderFactory = std::move(factory);
}

void PlaybackSession::setOutputFactory(OutputFactory factory)
{
    d_->outputFactory = std::move(factory);
}

void PlaybackSession::setAudioOutput(std::unique_ptr<AudioOutput> output)
{
    if (d_->output)
        d_->output->stop();
    d_->output = std::move(output);
}

PlaybackSession::State PlaybackSession::state() const
{
    return d_->state;
}

bool PlaybackSession::isPlaying() const
{
    return d_->state == State::Playing;
}

bool PlaybackSession::hasPlayableAudio() const
{
    if (!d_->book)
        return false;
    for (int i = 0; i < d_->book->timeline.phrases.size(); ++i) {
        if (d_->phraseHasUsableAudio(i))
            return true;
    }
    return false;
}

void PlaybackSession::play()
{
    if (!d_->book || d_->book->timeline.phrases.isEmpty()) {
        d_->emitWarning(QStringLiteral("Er is geen boek geopend om af te spelen."));
        return;
    }
    if (d_->state == State::Playing)
        return;
    if (d_->state == State::Paused && d_->epochActive && d_->output) {
        const qint64 before = d_->output->playedFrames();
        if (d_->pausePlayedFrames >= 0 && before > d_->pausePlayedFrames)
            d_->playedOffset += before - d_->pausePlayedFrames;
        d_->output->resume();
        // Some backends (e.g. Qt 6.8 PulseAudio) advance processedUSecs on resume;
        // compensate that jump so the visual clock does not race ahead.
        const qint64 after = d_->output->playedFrames();
        if (after > before)
            d_->playedOffset += (after - before);
        d_->pausePlayedFrames = -1;
        d_->state = State::Playing;
        d_->lastPollClock = std::chrono::steady_clock::now();
        d_->recoveryAttempts = 0;
        emit stateChanged(d_->state);
        emit playbackEvent(PlaybackEvent::PlayStarted);
        poll();
        return;
    }
    if (!hasPlayableAudio()) {
        d_->emitWarning(QStringLiteral("Dit boek bevat alleen tekst; er is geen audio om af te spelen."));
        return;
    }
    PlaybackPosition start = d_->current;
    if (!d_->normalizeStartForPlayback(&start))
        return;
    d_->state = State::Playing;
    d_->recoveryAttempts = 0;
    if (!d_->startEpoch(start)) {
        d_->state = State::Stopped;
        emit stateChanged(d_->state);
        return;
    }
    emit stateChanged(d_->state);
    emit playbackEvent(PlaybackEvent::PlayStarted);
    poll();
}

void PlaybackSession::pause()
{
    d_->pausePlayback(false);
}

void PlaybackSession::togglePlayPause()
{
    if (d_->state == State::Playing)
        pause();
    else
        play();
}

void PlaybackSession::stop()
{
    const bool wasActive = d_->state != State::Stopped;
    // Capture the position actually reached while playing before tearing down.
    if (d_->state == State::Playing)
        poll();
    if (wasActive && d_->state == State::Stopped)
        return; // playback finished during poll(); finishPlayback() already reported it
    d_->stopWorkerAndOutput(true);
    d_->state = State::Stopped;
    d_->finishEmitted = false;
    emit stateChanged(d_->state);
    emit positionChanged();
    if (wasActive)
        emit playbackEvent(PlaybackEvent::Stopped);
}

void PlaybackSession::seekTo(const PlaybackPosition &pos)
{
    if (!d_->book || d_->book->timeline.phrases.isEmpty() || !std::isfinite(pos.offsetSeconds))
        return;
    const auto &phrases = d_->book->timeline.phrases;
    PlaybackPosition target = pos;
    target.phraseIndex = qBound(0, target.phraseIndex, phrases.size() - 1);
    const Phrase &p = phrases.at(target.phraseIndex);
    if (target.clipIndex < 0 || target.clipIndex >= p.clips.size())
        target.clipIndex = 0;
    target.offsetSeconds = std::max(0.0, target.offsetSeconds);

    const State prev = d_->state;
    const bool hasAudio = phraseHasPlayableAudio(p);

    if (prev == State::Playing) {
        if (!hasAudio || !hasPlayableAudio()) {
            d_->stopWorkerAndOutput(true);
            d_->current = target;
            d_->epochAnchor = target;
            d_->lastReportedPhrase = target.phraseIndex;
            if (d_->state != State::Paused) {
                d_->state = State::Paused;
                emit stateChanged(d_->state);
            }
            d_->emitWarning(QStringLiteral("Deze passage bevat geen afspeelbare audio."));
            emit phraseChanged(target.phraseIndex);
            emit positionChanged();
            return;
        }
        d_->epochActive = false;
        d_->clearWorker();
        d_->clearBuffered();
        d_->current = target;
        d_->state = State::Playing;
        if (!d_->startEpoch(target)) {
            d_->state = State::Paused;
            emit stateChanged(d_->state);
            return;
        }
        return;
    }

    if (prev == State::Paused) {
        d_->stopWorkerAndOutput(true);
        d_->current = target;
        d_->epochAnchor = target;
        d_->lastReportedPhrase = target.phraseIndex;
        d_->epochActive = false;
        if (!hasAudio && d_->state == State::Playing)
            d_->state = State::Paused;
        emit phraseChanged(target.phraseIndex);
        emit positionChanged();
        return;
    }

    // Stopped: just update the position.
    d_->current = target;
    d_->epochAnchor = target;
    d_->lastReportedPhrase = target.phraseIndex;
    emit phraseChanged(target.phraseIndex);
    emit positionChanged();
}

void PlaybackSession::seekToPhrase(int phraseIndex)
{
    if (!d_->book || d_->book->timeline.phrases.isEmpty())
        return;
    const int idx = qBound(0, phraseIndex, d_->book->timeline.phrases.size() - 1);
    seekTo(startPositionForPhrase(d_->book->timeline.phrases, idx));
}

void PlaybackSession::seekToTime(double seconds)
{
    if (!d_->book || !std::isfinite(seconds))
        return;
    seekTo(positionForTime(d_->book->timeline.phrases, seconds));
}

void PlaybackSession::seekByTime(double deltaSeconds)
{
    if (!d_->book || d_->book->timeline.phrases.isEmpty() ||
        !std::isfinite(deltaSeconds) || std::abs(deltaSeconds) < 1e-9)
        return;
    const auto &phrases = d_->book->timeline.phrases;
    const double total = totalKnownDuration(phrases);
    if (total <= 0.0)
        return; // No known audio timeline to jump through.
    const double target = globalTime() + deltaSeconds;
    if (target <= 0.0) {
        int first = firstPlayablePhrase(phrases);
        if (first < 0)
            first = firstNavigablePhrase(phrases);
        if (first < 0)
            first = 0;
        seekToPhrase(first);
        return;
    }
    if (target >= total) {
        // Land on the end of the last playable clip so a following backward jump
        // starts from the real end of the timeline.
        int last = lastPlayablePhrase(phrases);
        if (last < 0)
            last = phrases.size() - 1;
        PlaybackPosition pos = startPositionForPhrase(phrases, last);
        const Phrase &p = phrases.at(last);
        for (int ci = p.clips.size() - 1; ci >= 0; --ci) {
            if (p.clips.at(ci).playable) {
                pos.clipIndex = ci;
                pos.offsetSeconds = knownClipDuration(p.clips.at(ci));
                break;
            }
        }
        seekTo(pos);
        return;
    }
    seekTo(positionForTime(phrases, target));
}

void PlaybackSession::stepPhrase(int delta)
{
    if (!d_->book || delta == 0)
        return;
    const auto &phrases = d_->book->timeline.phrases;
    const int dir = delta > 0 ? 1 : -1;
    int target = -1;
    for (int i = 0; i < std::abs(delta); ++i) {
        const int from = target >= 0 ? target : d_->current.phraseIndex;
        target = nextNavigablePhrase(phrases, from, dir);
        if (target < 0)
            return;
    }
    seekToPhrase(target);
}

void PlaybackSession::seekNextHeading(int direction)
{
    if (!d_->book)
        return;
    const int target = nextHeadingPhrase(d_->book->navNodes, d_->current.phraseIndex, direction);
    if (target >= 0)
        seekToPhrase(target);
}

void PlaybackSession::seekNextHeadingSameOrHigher(int direction)
{
    if (!d_->book)
        return;
    const int target = nextHeadingPhrase(d_->book->navNodes, d_->current.phraseIndex, direction, true);
    if (target >= 0)
        seekToPhrase(target);
}

void PlaybackSession::seekNextPage(int direction)
{
    if (!d_->book)
        return;
    const int target = nextPagePhrase(d_->book->navNodes, d_->current.phraseIndex, direction);
    if (target >= 0)
        seekToPhrase(target);
}

int PlaybackSession::skipToNextPlayable()
{
    if (!d_->book)
        return -1;
    const int target = d_->nextUsablePlayablePhrase(d_->current.phraseIndex, +1);
    if (target < 0)
        return -1;
    seekToPhrase(target);
    return target;
}

PlaybackPosition PlaybackSession::position() const
{
    return d_->current;
}

double PlaybackSession::globalTime() const
{
    if (!d_->book)
        return 0.0;
    return globalTimeForPosition(d_->book->timeline.phrases, d_->current);
}

double PlaybackSession::totalTime() const
{
    if (!d_->book)
        return 0.0;
    double total = totalKnownDuration(d_->book->timeline.phrases);
    if (d_->book->book.durationSeconds > total)
        total = d_->book->book.durationSeconds;
    return total;
}

int PlaybackSession::currentPhraseIndex() const
{
    return d_->current.phraseIndex;
}

int PlaybackSession::currentClipIndex() const
{
    return d_->current.clipIndex;
}

void PlaybackSession::setSpeed(double speed)
{
    if (!std::isfinite(speed))
        return;
    speed = qBound(0.5, speed, 3.0);
    if (!d_->speedAvailable && std::abs(speed - 1.0) > 1e-6) {
        d_->emitWarning(QStringLiteral("Snelheidsregeling is niet beschikbaar in deze FFmpeg-build."));
        return;
    }
    if (std::abs(speed - d_->speed) < 1e-6)
        return;
    const bool wasPlaying = d_->state == State::Playing;
    const bool wasPaused = d_->state == State::Paused;
    if (wasPlaying)
        poll();
    const State stateNow = d_->state;
    const PlaybackPosition pos = d_->current;
    d_->speed = speed;

    if (stateNow == State::Playing || stateNow == State::Paused) {
        d_->clearWorker();
        d_->clearBuffered();
        if (d_->output)
            d_->output->stop();
        d_->epochActive = false;
        if (stateNow == State::Playing) {
            PlaybackPosition p = pos;
            if (d_->normalizeStartForPlayback(&p)) {
                d_->state = State::Playing;
                if (!d_->startEpoch(p)) {
                    d_->state = State::Paused;
                    emit stateChanged(d_->state);
                }
            } else {
                d_->state = State::Paused;
                emit stateChanged(d_->state);
            }
        } else {
            d_->current = pos;
            d_->epochAnchor = pos;
            d_->lastReportedPhrase = pos.phraseIndex;
        }
    }
    emit speedChanged(d_->speed);
}

double PlaybackSession::speed() const
{
    return d_->speed;
}

bool PlaybackSession::isSpeedAvailable() const
{
    return d_->speedAvailable;
}

void PlaybackSession::setSpeedAvailable(bool available)
{
    if (d_->speedAvailable == available)
        return;
    d_->speedAvailable = available;
    if (!available && d_->speed != 1.0)
        setSpeed(1.0);
}

void PlaybackSession::setVolume(qreal volume)
{
    if (!std::isfinite(volume))
        return;
    volume = qBound<qreal>(0.0, volume, 1.0);
    if (qFuzzyCompare(volume + 1.0, d_->volume + 1.0))
        return;
    d_->volume = volume;
    if (d_->output)
        d_->output->setVolume(d_->effectiveVolume());
    emit volumeChanged(d_->volume);
}

qreal PlaybackSession::volume() const
{
    return d_->volume;
}

void PlaybackSession::setMuted(bool muted)
{
    if (d_->muted == muted)
        return;
    d_->muted = muted;
    if (d_->output)
        d_->output->setVolume(d_->effectiveVolume());
    emit mutedChanged(d_->muted);
}

bool PlaybackSession::isMuted() const
{
    return d_->muted;
}

void PlaybackSession::setSleepTimerSeconds(int seconds)
{
    setSleepTimerMilliseconds(static_cast<qint64>(seconds) * 1000);
}

void PlaybackSession::setSleepTimerMilliseconds(qint64 ms)
{
    if (ms <= 0) {
        d_->sleepTimerActive = false;
        d_->sleepRemainingMs = 0;
    } else {
        d_->sleepTimerActive = true;
        d_->sleepRemainingMs = ms;
        d_->lastPollClock = std::chrono::steady_clock::now();
    }
}

void PlaybackSession::cancelSleepTimer()
{
    setSleepTimerMilliseconds(0);
}

qint64 PlaybackSession::sleepTimerRemainingMs() const
{
    return d_->sleepTimerActive ? std::max<qint64>(0, d_->sleepRemainingMs) : 0;
}

void PlaybackSession::setSleepAfterCurrentPhrase(bool enabled)
{
    d_->sleepAfterPhrase = enabled;
}

bool PlaybackSession::sleepAfterCurrentPhrase() const
{
    return d_->sleepAfterPhrase;
}

void PlaybackSession::poll()
{
    Impl &d = *d_;
    if (d.state != State::Playing)
        return;
    d.drainEvents();
    if (!d.output || !d.epochActive)
        return;
    d.updateClock();
    if (d.state != State::Playing)
        return;
    if (d.output->hasError()) {
        d.handleOutputError();
        return;
    }

    // Feed decoded chunks into the output within its free buffer space.
    while (d.state == State::Playing) {
        const qint64 freeBytes = d.output->bytesFree();
        if (freeBytes < 4)
            break;
        if (!d.pending) {
            PcmChunk chunk;
            bool got = false;
            if (d.shared) {
                {
                    std::lock_guard<std::mutex> lock(d.shared->mutex);
                    if (!d.shared->queue.empty()) {
                        chunk = std::move(d.shared->queue.front());
                        d.shared->queue.pop();
                        d.shared->queuedFrames -= chunk.frames;
                        got = true;
                    }
                }
                if (got)
                    d.shared->cvSpace.notify_all();
            }
            if (!got)
                break;
            PendingChunk pc;
            pc.chunk = std::move(chunk);
            pc.offsetFrames = 0;
            d.pending = std::move(pc);
        }
        const int bpf = 4;
        const int remaining = d.pending->chunk.frames - d.pending->offsetFrames;
        const int take = static_cast<int>(std::min<qint64>(remaining, freeBytes / bpf));
        if (take <= 0)
            break;
        const char *ptr = d.pending->chunk.data.constData() + d.pending->offsetFrames * bpf;
        const qint64 writtenBytes = d.output->write(ptr, static_cast<qint64>(take) * bpf);
        if (writtenBytes < 0) {
            d.handleOutputError();
            return;
        }
        const int writtenFrames = static_cast<int>(writtenBytes / bpf);
        if (writtenFrames <= 0)
            break;
        RenderLogEntry e;
        e.outputFrame = d.framesWritten;
        e.phraseIndex = d.pending->chunk.phraseIndex;
        e.clipIndex = d.pending->chunk.clipIndex;
        e.sourceStart = d.pending->chunk.sourceStart +
                        static_cast<double>(d.pending->offsetFrames) / FfmpegDecoder::kSampleRate *
                            d.pending->chunk.speed;
        e.speed = d.pending->chunk.speed;
        d.log.push_back(e);
        d.framesWritten += static_cast<quint64>(writtenFrames);
        d.pending->offsetFrames += writtenFrames;
        if (d.pending->offsetFrames >= d.pending->chunk.frames)
            d.pending.reset();
    }

    d.updateClock();
    if (d.state != State::Playing)
        return;
    d.checkCompletion();
    if (d.state != State::Playing)
        return;
    d.checkSleepTimer();
}

bool PlaybackSession::waitForBuffered(int minFrames, int timeoutMs)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (!d_->shared)
            return false;
        {
            std::lock_guard<std::mutex> lock(d_->shared->mutex);
            if (d_->shared->queuedFrames >= minFrames || d_->shared->finished ||
                !d_->shared->events.empty())
                return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

QString PlaybackSession::lastWarning() const
{
    return d_->lastWarning;
}

} // namespace daisy
