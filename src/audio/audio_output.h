#pragma once

#include <QByteArray>
#include <QString>

namespace daisy {

struct PcmFormat {
    int sampleRate = 44100;
    int channels = 2;
    int bytesPerFrame() const { return channels * 2; } // signed 16-bit
};

/// Abstract PCM sink. The playback session only depends on this interface,
/// which allows deterministic tests with FakeAudioOutput.
class AudioOutput {
public:
    virtual ~AudioOutput() = default;
    virtual bool start(const PcmFormat &format, QString *error = nullptr) = 0;
    virtual void stop() = 0;
    virtual void pause() = 0;
    virtual void resume() = 0;
    virtual void setVolume(qreal volume) = 0;
    virtual qint64 write(const char *data, qint64 bytes) = 0;
    virtual qint64 bytesFree() const = 0;
    virtual qint64 playedFrames() const = 0;
    virtual bool isActive() const = 0;
    virtual bool hasError() const { return false; }
    virtual QString errorString() const { return QString(); }
};

/// Deterministic in-memory audio output used by tests. Frames only advance when
/// advanceFrames()/advanceMs() is called.
class FakeAudioOutput : public AudioOutput {
public:
    bool start(const PcmFormat &format, QString *error = nullptr) override;
    void stop() override;
    void pause() override;
    void resume() override;
    void setVolume(qreal volume) override;
    qint64 write(const char *data, qint64 bytes) override;
    qint64 bytesFree() const override;
    qint64 playedFrames() const override;
    bool isActive() const override;
    bool hasError() const override;
    QString errorString() const override;

    // Test controls
    void setCapacityFrames(qint64 frames) { capacityFrames_ = frames; } ///< <=0 means unlimited
    void advanceFrames(qint64 frames);
    void advanceMs(int ms);
    void simulateError(const QString &message);
    void failNextStart(const QString &message) { failStart_ = true; failMessage_ = message; }
    qint64 writtenFrames() const { return writtenFrames_; }
    qint64 pendingFrames() const { return buffer_.size() / bytesPerFrame(); }
    qint64 droppedFrames() const { return droppedFrames_; }
    /// Test helper: advance the reported playback counter without playing audio,
    /// simulating a backend clock jump/reset anomaly.
    void advancePlayedClock(qint64 frames) { playedFrames_ += frames; }
    const QByteArray &playedData() const { return playedData_; }
    qreal volume() const { return volume_; }
    bool isPaused() const { return paused_; }
    PcmFormat format() const { return format_; }
    int startCount() const { return startCount_; }

private:
    int bytesPerFrame() const { return format_.bytesPerFrame(); }
    PcmFormat format_;
    bool started_ = false;
    bool paused_ = false;
    bool error_ = false;
    QString errorMessage_;
    bool failStart_ = false;
    QString failMessage_;
    qreal volume_ = 1.0;
    qint64 capacityFrames_ = 0;
    qint64 playedFrames_ = 0;
    qint64 writtenFrames_ = 0;
    qint64 droppedFrames_ = 0;
    int startCount_ = 0;
    QByteArray buffer_;
    QByteArray playedData_;
};

} // namespace daisy
