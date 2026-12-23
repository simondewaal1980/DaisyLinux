#include "audio/audio_output.h"

#include <algorithm>

namespace daisy {

bool FakeAudioOutput::start(const PcmFormat &format, QString *error)
{
    ++startCount_;
    format_ = format;
    if (failStart_) {
        failStart_ = false;
        error_ = true;
        errorMessage_ = failMessage_;
        started_ = false;
        if (error)
            *error = errorMessage_;
        return false;
    }
    buffer_.clear();
    playedData_.clear();
    playedFrames_ = 0;
    writtenFrames_ = 0;
    droppedFrames_ = 0;
    paused_ = false;
    error_ = false;
    errorMessage_.clear();
    started_ = true;
    return true;
}

void FakeAudioOutput::stop()
{
    started_ = false;
    paused_ = false;
    buffer_.clear();
}

void FakeAudioOutput::pause()
{
    if (started_)
        paused_ = true;
}

void FakeAudioOutput::resume()
{
    if (started_)
        paused_ = false;
}

void FakeAudioOutput::setVolume(qreal volume)
{
    volume_ = qBound<qreal>(0.0, volume, 1.0);
}

qint64 FakeAudioOutput::bytesFree() const
{
    if (!started_ || paused_)
        return 0;
    if (capacityFrames_ <= 0)
        return 1LL << 30;
    const qint64 pending = pendingFrames();
    return std::max<qint64>(0, capacityFrames_ - pending) * bytesPerFrame();
}

qint64 FakeAudioOutput::write(const char *data, qint64 bytes)
{
    if (!started_ || paused_ || error_)
        return -1;
    if (bytes <= 0)
        return 0;
    const int bpf = bytesPerFrame();
    if (bpf <= 0)
        return 0;
    qint64 maxBytes = bytes - (bytes % bpf);
    const qint64 freeBytes = bytesFree();
    maxBytes = std::min(maxBytes, freeBytes);
    if (maxBytes <= 0)
        return 0;
    buffer_.append(data, static_cast<int>(maxBytes));
    writtenFrames_ += maxBytes / bpf;
    return maxBytes;
}

qint64 FakeAudioOutput::playedFrames() const
{
    return playedFrames_;
}

bool FakeAudioOutput::isActive() const
{
    return started_ && !error_;
}

bool FakeAudioOutput::hasError() const
{
    return error_;
}

QString FakeAudioOutput::errorString() const
{
    return errorMessage_;
}

void FakeAudioOutput::advanceFrames(qint64 frames)
{
    if (!started_ || paused_ || error_ || frames <= 0)
        return;
    const int bpf = bytesPerFrame();
    if (bpf <= 0)
        return;
    qint64 available = buffer_.size() / bpf;
    const qint64 play = std::min(frames, available);
    if (play <= 0) {
        droppedFrames_ += frames;
        return;
    }
    playedData_.append(buffer_.constData(), static_cast<int>(play * bpf));
    buffer_.remove(0, static_cast<int>(play * bpf));
    playedFrames_ += play;
    droppedFrames_ += frames - play;
}

void FakeAudioOutput::advanceMs(int ms)
{
    if (format_.sampleRate <= 0)
        return;
    advanceFrames(static_cast<qint64>(format_.sampleRate) * ms / 1000);
}

void FakeAudioOutput::simulateError(const QString &message)
{
    error_ = true;
    errorMessage_ = message;
}

} // namespace daisy
