#pragma once

#include <QString>
#include <memory>
#include <optional>

namespace daisy {

/// Streaming PCM decoder for one audio clip. Output is canonical signed 16-bit
/// interleaved stereo at 44100 Hz, optionally time-scaled with pitch preservation.
class ClipDecoder {
public:
    virtual ~ClipDecoder() = default;
    virtual bool open(const QString &filePath, double beginSeconds,
                      std::optional<double> endSeconds, double speed,
                      QString *error = nullptr) = 0;
    /// Read up to maxFrames stereo frames into out. Returns frames read, 0 at EOF, -1 on error.
    virtual int readFrames(qint16 *out, int maxFrames) = 0;
    virtual QString lastError() const = 0;
    virtual bool usesSpeedFilter() const { return false; }
};

class FfmpegDecoder : public ClipDecoder {
public:
    FfmpegDecoder();
    ~FfmpegDecoder() override;

    bool open(const QString &filePath, double beginSeconds, std::optional<double> endSeconds,
              double speed, QString *error = nullptr) override;
    int readFrames(qint16 *out, int maxFrames) override;
    QString lastError() const override;
    bool usesSpeedFilter() const override;
    void close();

    /// True when the FFmpeg build exposes the atempo filter.
    static bool isAtempoAvailable();
    /// Detect known unsupported legacy formats (Sigtuna ADPCM2) with a clear message.
    static QString detectUnsupportedFormat(const QString &filePath);
    /// Probe basic audio information without decoding.
    static bool probe(const QString &filePath, double *durationSeconds, QString *codecName,
                      QString *error = nullptr);
    /// Check whether a file has a supported audio codec and is decodable (no samples decoded).
    static bool checkPlayable(const QString &filePath, QString *error = nullptr);

    static constexpr int kSampleRate = 44100;
    static constexpr int kChannels = 2;

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace daisy
