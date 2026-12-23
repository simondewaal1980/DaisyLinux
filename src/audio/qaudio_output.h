#pragma once

#include "audio/audio_output.h"

#include <QAudioFormat>
#include <QAudioSink>
#include <QFileInfo>
#include <QIODevice>
#include <QString>

namespace daisy {

void configureLinuxAudioBackend();

/// Real audio output using QAudioSink in push mode. Decoding, buffering and the
/// playback clock live in PlaybackSession; this class only moves PCM to the device.
class QAudioSinkOutput : public AudioOutput {
public:
    QAudioSinkOutput() = default;
    ~QAudioSinkOutput() override;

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

private:
    PcmFormat format_;
    QAudioSink *sink_ = nullptr;
    QIODevice *io_ = nullptr;
    QString error_;
    qreal volume_ = 1.0;
};

} // namespace daisy
