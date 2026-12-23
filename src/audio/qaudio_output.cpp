#include "audio/qaudio_output.h"

#include <QAudioDevice>
#include <QMediaDevices>
#include <cmath>

namespace daisy {

/// On Linux, prefer Qt Multimedia's PulseAudio backend when a PulseAudio or
/// PipeWire-Pulse socket is available. Qt's PipeWire backend does not expose
/// Bluetooth loopback sinks (e.g. bluez_output.*) and ignores the server's
/// default sink, which makes playback fall back to the built-in speaker.
/// An explicit QT_AUDIO_BACKEND from the user is always respected.
void configureLinuxAudioBackend()
{
#ifdef Q_OS_LINUX
    if (qEnvironmentVariableIsSet("QT_AUDIO_BACKEND"))
        return;
    const bool hasPulseServer = !qEnvironmentVariableIsEmpty("PULSE_SERVER");
    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    const bool hasPulseSocket =
        !runtimeDir.isEmpty() &&
        QFileInfo::exists(runtimeDir + QStringLiteral("/pulse/native"));
    if (hasPulseServer || hasPulseSocket)
        qputenv("QT_AUDIO_BACKEND", "pulseaudio");
#endif
}

QAudioSinkOutput::~QAudioSinkOutput()
{
    stop();
}

static bool isFatalSinkError(QtAudio::Error error)
{
    // In push mode Qt's PulseAudio/PipeWire backend reports UnderrunError whenever
    // the buffer runs dry temporarily. That is recoverable: writing more PCM makes
    // the sink active again. Treating it as a device failure used to stop books at
    // arbitrary moments after a short scheduling hiccup.
    return error != QtAudio::NoError && error != QtAudio::UnderrunError;
}

bool QAudioSinkOutput::start(const PcmFormat &format, QString *error)
{
    stop();
    format_ = format;
    error_.clear();

    configureLinuxAudioBackend();
    const QAudioDevice device = QMediaDevices::defaultAudioOutput();
    if (device.isNull()) {
        error_ = QStringLiteral("Geen audio-uitgang beschikbaar.");
        if (error)
            *error = error_;
        return false;
    }

    QAudioFormat af;
    af.setSampleRate(format.sampleRate);
    af.setChannelCount(format.channels);
    af.setSampleFormat(QAudioFormat::Int16);
    if (!device.isFormatSupported(af)) {
        error_ = QStringLiteral("De audio-uitgang ondersteunt het PCM-formaat (%1 Hz, %2 kanalen) niet.")
                     .arg(format.sampleRate).arg(format.channels);
        if (error)
            *error = error_;
        return false;
    }

    sink_ = new QAudioSink(device, af);
    const qsizetype bufferFrames = qMax(1024, format.sampleRate / 10); // ~100 ms
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    sink_->setBufferFrameCount(bufferFrames);
#else
    sink_->setBufferSize(bufferFrames * format.channels * static_cast<qsizetype>(sizeof(qint16)));
#endif
    sink_->setVolume(volume_);
    io_ = sink_->start();
    if (!io_ || sink_->error() != QtAudio::NoError ||
        sink_->state() == QtAudio::StoppedState) {
        error_ = QStringLiteral("Audio-uitgang kon niet worden gestart: %1")
                     .arg(static_cast<int>(sink_->error()));
        if (error)
            *error = error_;
        stop();
        return false;
    }
    return true;
}

void QAudioSinkOutput::stop()
{
    if (sink_) {
        sink_->stop();
        delete sink_;
        sink_ = nullptr;
    }
    io_ = nullptr;
}

void QAudioSinkOutput::pause()
{
    if (sink_ && sink_->state() == QtAudio::ActiveState)
        sink_->suspend();
}

void QAudioSinkOutput::resume()
{
    if (sink_ && sink_->state() == QtAudio::SuspendedState)
        sink_->resume();
}

void QAudioSinkOutput::setVolume(qreal volume)
{
    if (!std::isfinite(volume))
        return;
    volume_ = qBound<qreal>(0.0, volume, 1.0);
    if (sink_)
        sink_->setVolume(volume_);
}

qint64 QAudioSinkOutput::write(const char *data, qint64 bytes)
{
    if (!io_ || !sink_ || bytes <= 0)
        return -1;
    const qint64 freeBytes = sink_->bytesFree();
    const qint64 toWrite = qMin(bytes, freeBytes);
    if (toWrite <= 0)
        return 0;
    const qint64 written = io_->write(data, toWrite);
    if (written < 0)
        error_ = QStringLiteral("schrijven naar audio-uitgang mislukt");
    return written;
}

qint64 QAudioSinkOutput::bytesFree() const
{
    if (!sink_ || !io_)
        return 0;
    const auto state = sink_->state();
    if (state == QtAudio::SuspendedState || state == QtAudio::StoppedState)
        return 0;
    return qMax<qint64>(0, static_cast<qint64>(sink_->bytesFree()));
}

qint64 QAudioSinkOutput::playedFrames() const
{
    if (!sink_ || format_.sampleRate <= 0)
        return 0;
    const qint64 usec = sink_->processedUSecs();
    return qMax<qint64>(0, usec * format_.sampleRate / 1000000);
}

bool QAudioSinkOutput::isActive() const
{
    if (!sink_ || !io_)
        return false;
    const auto st = sink_->state();
    return !isFatalSinkError(sink_->error()) &&
           (st == QtAudio::ActiveState || st == QtAudio::IdleState || st == QtAudio::SuspendedState);
}

bool QAudioSinkOutput::hasError() const
{
    if (!error_.isEmpty())
        return true;
    if (!sink_)
        return false;
    const auto error = sink_->error();
    if (error == QtAudio::UnderrunError)
        return false;
    if (isFatalSinkError(error))
        return true;
    // The backend stopping the stream unexpectedly (for example after the audio
    // device disappears) leaves bytesFree() at zero forever; surface it as an error
    // so PlaybackSession can recover instead of silently hanging.
    return sink_->state() == QtAudio::StoppedState;
}

QString QAudioSinkOutput::errorString() const
{
    if (!error_.isEmpty())
        return error_;
    if (!sink_)
        return QString();
    const auto error = sink_->error();
    if (error == QtAudio::UnderrunError)
        return QString();
    if (isFatalSinkError(error))
        return QStringLiteral("QAudioSink-fout %1").arg(static_cast<int>(error));
    if (sink_->state() == QtAudio::StoppedState)
        return QStringLiteral("De audio-uitgang is onverwacht gestopt.");
    return QString();
}

} // namespace daisy
