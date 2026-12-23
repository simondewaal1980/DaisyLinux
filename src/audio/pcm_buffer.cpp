#include "audio/pcm_buffer.h"

#include <QMutexLocker>
#include <algorithm>

namespace daisy {

PcmRingBuffer::PcmRingBuffer(int capacityFrames, int channels)
    : channels_(qMax(1, channels))
    , capacityFrames_(qMax(1, capacityFrames))
    , data_(capacityFrames_ * channels_)
{
}

void PcmRingBuffer::clear()
{
    QMutexLocker lock(&mutex_);
    readPos_ = 0;
    writePos_ = 0;
    available_ = 0;
    finished_ = false;
}

void PcmRingBuffer::setFinished(bool finished)
{
    QMutexLocker lock(&mutex_);
    finished_ = finished;
}

bool PcmRingBuffer::isFinished() const
{
    QMutexLocker lock(&mutex_);
    return finished_;
}

int PcmRingBuffer::capacityFrames() const
{
    return capacityFrames_;
}

int PcmRingBuffer::framesAvailable() const
{
    QMutexLocker lock(&mutex_);
    return available_;
}

int PcmRingBuffer::framesFree() const
{
    QMutexLocker lock(&mutex_);
    return capacityFrames_ - available_;
}

int PcmRingBuffer::channels() const
{
    return channels_;
}

int PcmRingBuffer::writeFrames(const qint16 *data, int frames)
{
    if (!data || frames <= 0)
        return 0;
    QMutexLocker lock(&mutex_);
    const int toWrite = std::min(frames, capacityFrames_ - available_);
    for (int i = 0; i < toWrite; ++i) {
        for (int c = 0; c < channels_; ++c)
            data_[(writePos_ + i) % capacityFrames_ * channels_ + c] = data[i * channels_ + c];
    }
    writePos_ = (writePos_ + toWrite) % capacityFrames_;
    available_ += toWrite;
    return toWrite;
}

int PcmRingBuffer::readFrames(qint16 *out, int frames)
{
    if (!out || frames <= 0)
        return 0;
    QMutexLocker lock(&mutex_);
    const int toRead = std::min(frames, available_);
    for (int i = 0; i < toRead; ++i) {
        for (int c = 0; c < channels_; ++c)
            out[i * channels_ + c] = data_[(readPos_ + i) % capacityFrames_ * channels_ + c];
    }
    readPos_ = (readPos_ + toRead) % capacityFrames_;
    available_ -= toRead;
    return toRead;
}

} // namespace daisy
