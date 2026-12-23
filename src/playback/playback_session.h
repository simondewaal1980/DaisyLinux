#pragma once

#include "audio/audio_output.h"
#include "audio/decoder.h"
#include "core/models.h"
#include "daisy/book_loader.h"

#include <QObject>
#include <QString>
#include <functional>
#include <memory>

namespace daisy {

/// Playback engine for a loaded DAISY book. Decodes clips sequentially in a worker
/// thread (with prebuffering across clip/SMIL boundaries) and pumps PCM to an
/// AudioOutput (QAudioSink in production, FakeAudioOutput in tests). The visual
/// clock is derived from frames actually played by the output.
class PlaybackSession : public QObject {
    Q_OBJECT
public:
    enum class State {
        Stopped,
        Playing,
        Paused,
    };
    Q_ENUM(State)

    /// Lifecycle boundaries that are worth an automatic bookmark. Paused and Stopped
    /// are user/UI pauses; SleepTimer is used when playback pauses because the sleep
    /// timer expired or reached the end of the current phrase.
    enum class PlaybackEvent {
        PlayStarted,
        Paused,
        Stopped,
        SleepTimer,
        Finished,
    };
    Q_ENUM(PlaybackEvent)

    using DecoderFactory = std::function<std::unique_ptr<ClipDecoder>()>;
    using OutputFactory = std::function<std::unique_ptr<AudioOutput>()>;

    explicit PlaybackSession(QObject *parent = nullptr);
    ~PlaybackSession() override;

    void setBook(const std::shared_ptr<LoadedBook> &book);
    std::shared_ptr<LoadedBook> book() const;

    void setDecoderFactory(DecoderFactory factory);
    void setOutputFactory(OutputFactory factory);
    /// Inject a specific output instance (e.g. FakeAudioOutput in tests). Takes ownership.
    void setAudioOutput(std::unique_ptr<AudioOutput> output);

    State state() const;
    bool isPlaying() const;
    bool hasPlayableAudio() const;

    void play();
    void pause();
    void togglePlayPause();
    void stop();

    void seekTo(const PlaybackPosition &pos);
    void seekToPhrase(int phraseIndex);
    void seekToTime(double seconds);
    /// Jump forwards/backwards relative to the current global playback time, clamped
    /// to the beginning and end of the book's known audio timeline.
    void seekByTime(double deltaSeconds);
    void stepPhrase(int delta);
    void seekNextHeading(int direction);
    void seekNextHeadingSameOrHigher(int direction);
    void seekNextPage(int direction);
    /// Skip to the next playable phrase; returns its index or -1.
    int skipToNextPlayable();

    PlaybackPosition position() const;
    double globalTime() const;
    double totalTime() const;
    int currentPhraseIndex() const;
    int currentClipIndex() const;

    void setSpeed(double speed);
    double speed() const;
    bool isSpeedAvailable() const;
    void setSpeedAvailable(bool available);

    void setVolume(qreal volume);
    qreal volume() const;
    void setMuted(bool muted);
    bool isMuted() const;

    void setSleepTimerSeconds(int seconds);
    void setSleepTimerMilliseconds(qint64 ms);
    void cancelSleepTimer();
    qint64 sleepTimerRemainingMs() const;
    void setSleepAfterCurrentPhrase(bool enabled);
    bool sleepAfterCurrentPhrase() const;

    /// Pump buffered audio to the output and update the clock. Called periodically
    /// by the UI timer and directly by tests.
    void poll();

    /// Test helper: wait until at least minFrames are buffered by the decoder worker
    /// or the worker has finished.
    bool waitForBuffered(int minFrames, int timeoutMs = 3000);

    QString lastWarning() const;

signals:
    void stateChanged(daisy::PlaybackSession::State state);
    void phraseChanged(int phraseIndex);
    void positionChanged();
    void warning(const QString &message);
    void finished();
    void sleepTimerTriggered();
    /// Emitted at play/stop/sleep-timer boundaries, after the state change, so the UI
    /// can store automatic bookmarks with the exact position and reason.
    void playbackEvent(daisy::PlaybackSession::PlaybackEvent event);
    void speedChanged(double speed);
    void volumeChanged(qreal volume);
    void mutedChanged(bool muted);

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace daisy

Q_DECLARE_METATYPE(daisy::PlaybackSession::State)
Q_DECLARE_METATYPE(daisy::PlaybackSession::PlaybackEvent)
