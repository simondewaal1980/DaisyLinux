#pragma once

#include <QMutex>
#include <QVector>

namespace daisy {

/// Thread-safe bounded ring buffer for signed 16-bit interleaved PCM frames.
class PcmRingBuffer {
public:
    explicit PcmRingBuffer(int capacityFrames = 44100 * 2, int channels = 2);

    void clear();
    void setFinished(bool finished);
    bool isFinished() const;

    int capacityFrames() const;
    int framesAvailable() const;
    int framesFree() const;
    int channels() const;

    /// Append frames; returns the number of frames actually written (partial if full).
    int writeFrames(const qint16 *data, int frames);
    /// Read up to frames; returns the number read (may be 0 if empty).
    int readFrames(qint16 *out, int frames);

private:
    mutable QMutex mutex_;
    int channels_ = 2;
    int capacityFrames_ = 0;
    int readPos_ = 0;
    int writePos_ = 0;
    int available_ = 0;
    bool finished_ = false;
    QVector<qint16> data_;
};

} // namespace daisy
