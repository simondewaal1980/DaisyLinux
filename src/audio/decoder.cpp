#include "audio/decoder.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>

namespace daisy {

static QString avErrorString(int err)
{
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(err, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

struct FfmpegDecoder::Impl {
    AVFormatContext *fmt = nullptr;
    AVCodecContext *codec = nullptr;
    SwrContext *swr = nullptr;
    AVFrame *frame = nullptr;
    AVPacket *pkt = nullptr;
    AVFilterGraph *graph = nullptr;
    AVFilterContext *src = nullptr;
    AVFilterContext *sink = nullptr;
    int streamIndex = -1;
    AVRational timeBase{1, 1};
    int64_t streamStart = 0;
    int srcRate = 0;

    QByteArray pending;
    bool demuxEof = false;
    bool decoderEof = false;
    bool inputFinished = false;
    bool filterFlushed = false;
    bool done = false;
    bool failed = false;
    QString error;

    int64_t targetStartSample = 0;
    std::optional<int64_t> targetEndSample;
    int64_t fallbackNextSample = 0;
    bool havePts = false;
    int64_t lastSwrEndSample = 0;

    double speed = 1.0;
    bool useSpeed = false;
    int64_t filterInputPts = 0;

    void setError(const QString &msg)
    {
        if (!failed) {
            failed = true;
            error = msg;
        }
    }

    void clearAll()
    {
        if (graph)
            avfilter_graph_free(&graph);
        graph = nullptr;
        src = nullptr;
        sink = nullptr;
        if (swr)
            swr_free(&swr);
        if (frame)
            av_frame_free(&frame);
        if (pkt)
            av_packet_free(&pkt);
        if (codec)
            avcodec_free_context(&codec);
        if (fmt)
            avformat_close_input(&fmt);
        fmt = nullptr;
        codec = nullptr;
        swr = nullptr;
        frame = nullptr;
        pkt = nullptr;
        streamIndex = -1;
        srcRate = 0;
        pending.clear();
        demuxEof = decoderEof = inputFinished = filterFlushed = done = failed = false;
        error.clear();
        targetStartSample = 0;
        targetEndSample.reset();
        fallbackNextSample = 0;
        havePts = false;
        lastSwrEndSample = 0;
        speed = 1.0;
        useSpeed = false;
        filterInputPts = 0;
    }
};

FfmpegDecoder::FfmpegDecoder()
    : d_(std::make_unique<Impl>())
{
}

FfmpegDecoder::~FfmpegDecoder()
{
    close();
}

void FfmpegDecoder::close()
{
    if (d_)
        d_->clearAll();
}

QString FfmpegDecoder::lastError() const
{
    return d_ ? d_->error : QString();
}

bool FfmpegDecoder::usesSpeedFilter() const
{
    return d_ && d_->useSpeed;
}

bool FfmpegDecoder::isAtempoAvailable()
{
    return avfilter_get_by_name("atempo") != nullptr;
}

static QString unsupportedFormatDiagnostic(const QByteArray &head)
{
    const QByteArray lower = head.left(8192).toLower();
    if (lower.contains("sigtuna") || lower.contains("adpcm2")) {
        return QStringLiteral("Sigtuna-ADPCM2 wordt niet ondersteund; deze clip wordt overgeslagen.");
    }
    return QString();
}

QString FfmpegDecoder::detectUnsupportedFormat(const QString &filePath)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    return unsupportedFormatDiagnostic(f.read(8192));
}

static quint16 readLe16(const QByteArray &data, int offset)
{
    const auto *d = reinterpret_cast<const unsigned char *>(data.constData());
    return static_cast<quint16>(d[offset] | (d[offset + 1] << 8));
}

static quint32 readLe32(const QByteArray &data, int offset)
{
    const auto *d = reinterpret_cast<const unsigned char *>(data.constData());
    return static_cast<quint32>(d[offset] | (d[offset + 1] << 8) |
                                (d[offset + 2] << 16) | (d[offset + 3] << 24));
}

// Returns true when a WAV header is complete enough in head and uses a codec
// that FFmpeg always decodes (PCM, IEEE float, MS/IMA ADPCM or MPEG audio).
static bool isSupportedWavHeader(const QByteArray &head, qint64 fileSize)
{
    if (head.size() < 12 || std::memcmp(head.constData(), "RIFF", 4) != 0 ||
        std::memcmp(head.constData() + 8, "WAVE", 4) != 0) {
        return false;
    }
    bool haveFmt = false;
    quint16 formatTag = 0;
    qint64 pos = 12;
    while (pos + 8 <= fileSize && pos + 8 <= head.size()) {
        const QByteArray chunkId = head.mid(static_cast<int>(pos), 4);
        const quint32 chunkSize = readLe32(head, static_cast<int>(pos) + 4);
        if (chunkId == "fmt ") {
            if (chunkSize < 16 || pos + 8 + 16 > head.size())
                return false;
            formatTag = readLe16(head, static_cast<int>(pos) + 8);
            const quint16 channels = readLe16(head, static_cast<int>(pos) + 10);
            const quint32 sampleRate = readLe32(head, static_cast<int>(pos) + 12);
            const quint16 blockAlign = readLe16(head, static_cast<int>(pos) + 20);
            if (channels == 0 || sampleRate == 0 || blockAlign == 0)
                return false;
            haveFmt = true;
        } else if (chunkId == "data") {
            if (!haveFmt || chunkSize == 0)
                return false;
            switch (formatTag) {
            case 0x0001: // PCM
            case 0x0003: // IEEE float
            case 0x0002: // MS ADPCM
            case 0x0011: // IMA ADPCM
            case 0x0050: // MPEG Layer I/II
            case 0x0055: // MP3
                return true;
            default:
                return false; // Let FFmpeg identify/validate exotic codecs.
            }
        }
        const qint64 next = pos + 8 + static_cast<qint64>(chunkSize) + (chunkSize & 1u);
        if (next <= pos || next > fileSize)
            return false;
        pos = next;
        if (pos + 8 > head.size())
            return false;
    }
    return false;
}

static bool isMpegAudioHeader(const unsigned char *p)
{
    if (p[0] != 0xFF || (p[1] & 0xE0) != 0xE0)
        return false;
    const unsigned version = (p[1] >> 3) & 0x03; // 0=2.5, 1=reserved, 2=2, 3=1
    const unsigned layer = (p[1] >> 1) & 0x03;   // 0=reserved, 1=III, 2=II, 3=I
    const unsigned bitrate = (p[2] >> 4) & 0x0F;
    const unsigned sampleRate = (p[2] >> 2) & 0x03;
    if (version == 1 || layer == 0 || bitrate == 0 || bitrate == 15 || sampleRate == 3)
        return false;
    AVCodecID codecId = AV_CODEC_ID_MP3;
    if (layer == 3)
        codecId = AV_CODEC_ID_MP1;
    else if (layer == 2)
        codecId = AV_CODEC_ID_MP2;
    return avcodec_find_decoder(codecId) != nullptr;
}

static bool isSupportedMpegAudio(QFile &file, const QByteArray &initialHead)
{
    const auto *bytes = reinterpret_cast<const unsigned char *>(initialHead.constData());
    const qint64 fileSize = file.size();
    if (initialHead.size() >= 10 && initialHead.startsWith("ID3")) {
        if (bytes[3] == 0xFF || bytes[4] == 0xFF)
            return false;
        const quint32 tagSize = (static_cast<quint32>(bytes[6]) << 21) |
                                (static_cast<quint32>(bytes[7]) << 14) |
                                (static_cast<quint32>(bytes[8]) << 7) |
                                static_cast<quint32>(bytes[9]);
        const qint64 frameStart = 10 + static_cast<qint64>(tagSize) +
                                  ((bytes[5] & 0x10) ? 10 : 0);
        if (frameStart < 10 || frameStart >= fileSize)
            return false;
        QByteArray frames;
        if (frameStart < initialHead.size()) {
            frames = initialHead.mid(static_cast<int>(frameStart), 8192);
        } else {
            if (!file.seek(frameStart))
                return false;
            frames = file.read(8192);
        }
        const auto *f = reinterpret_cast<const unsigned char *>(frames.constData());
        for (int i = 0; i + 4 <= frames.size(); ++i) {
            if (isMpegAudioHeader(f + i) && fileSize - (frameStart + i) >= 24)
                return true;
        }
        return false;
    }
    for (int i = 0; i + 4 <= initialHead.size(); ++i) {
        if (isMpegAudioHeader(bytes + i) && fileSize - i >= 24)
            return true;
    }
    return false;
}

static bool filterCreate(AVFilterGraph *graph, AVFilterContext **ctx, const AVFilter *filter,
                         const QString &name, const QString &args, QString *error)
{
    const int r = avfilter_graph_create_filter(ctx, filter, name.toUtf8().constData(),
                                               args.isEmpty() ? nullptr : args.toUtf8().constData(),
                                               nullptr, graph);
    if (r < 0) {
        if (error)
            *error = QStringLiteral("filter '%1' kon niet worden aangemaakt: %2").arg(name, avErrorString(r));
        return false;
    }
    return true;
}

bool FfmpegDecoder::open(const QString &filePath, double beginSeconds,
                         std::optional<double> endSeconds, double speed, QString *error)
{
    close();
    Impl &d = *d_;
    if (!std::isfinite(beginSeconds) || beginSeconds < 0.0 || beginSeconds > 1.0e7 ||
        !std::isfinite(speed)) {
        d.setError(QStringLiteral("ongeldig audiobereik of snelheid"));
        if (error)
            *error = d.error;
        return false;
    }
    if (endSeconds.has_value() &&
        (!std::isfinite(*endSeconds) || *endSeconds < 0.0 || *endSeconds > 1.0e7)) {
        d.setError(QStringLiteral("ongeldig clip-einde"));
        if (error)
            *error = d.error;
        return false;
    }
    d.speed = speed;
    d.targetStartSample = static_cast<int64_t>(std::llround(beginSeconds * kSampleRate));
    if (endSeconds.has_value()) {
        d.targetEndSample = static_cast<int64_t>(std::llround(*endSeconds * kSampleRate));
        if (*d.targetEndSample <= d.targetStartSample) {
            d.setError(QStringLiteral("ongeldig clipbereik: einde ligt voor begin"));
            if (error)
                *error = d.error;
            return false;
        }
    }

    const QString unsupported = detectUnsupportedFormat(filePath);
    if (!unsupported.isEmpty()) {
        d.setError(unsupported);
        if (error)
            *error = d.error;
        return false;
    }

    if (!std::isfinite(speed) || speed < 0.5 || speed > 3.0) {
        d.setError(QStringLiteral("snelheid buiten bereik (0,5x–3x)"));
        if (error)
            *error = d.error;
        return false;
    }
    d.useSpeed = std::abs(speed - 1.0) > 0.0001;
    if (d.useSpeed && !isAtempoAvailable()) {
        d.setError(QStringLiteral("Snelheidsregeling met behoud van stemhoogte is niet beschikbaar "
                                  "(FFmpeg atempo-filter ontbreekt)."));
        if (error)
            *error = d.error;
        return false;
    }

    int ret = avformat_open_input(&d.fmt, QFile::encodeName(filePath).constData(), nullptr, nullptr);
    if (ret < 0) {
        d.setError(QStringLiteral("audiobestand kan niet worden geopend: %1").arg(avErrorString(ret)));
        if (error)
            *error = d.error;
        return false;
    }
    ret = avformat_find_stream_info(d.fmt, nullptr);
    if (ret < 0) {
        d.setError(QStringLiteral("audiogegevens kunnen niet worden gelezen: %1").arg(avErrorString(ret)));
        if (error)
            *error = d.error;
        return false;
    }
    const int streamIdx = av_find_best_stream(d.fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (streamIdx < 0) {
        d.setError(QStringLiteral("geen audiospoor gevonden in %1").arg(QFileInfo(filePath).fileName()));
        if (error)
            *error = d.error;
        return false;
    }
    d.streamIndex = streamIdx;
    AVStream *st = d.fmt->streams[streamIdx];
    d.timeBase = st->time_base;
    d.streamStart = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;

    const AVCodec *decoder = avcodec_find_decoder(st->codecpar->codec_id);
    if (!decoder) {
        d.setError(QStringLiteral("niet-ondersteunde audiocodec: %1")
                       .arg(QString::fromUtf8(avcodec_get_name(st->codecpar->codec_id))));
        if (error)
            *error = d.error;
        return false;
    }
    d.codec = avcodec_alloc_context3(decoder);
    if (!d.codec) {
        d.setError(QStringLiteral("geheugenfout bij initialiseren decoder"));
        if (error)
            *error = d.error;
        return false;
    }
    ret = avcodec_parameters_to_context(d.codec, st->codecpar);
    if (ret < 0) {
        d.setError(QStringLiteral("codecparameters kunnen niet worden ingesteld: %1").arg(avErrorString(ret)));
        if (error)
            *error = d.error;
        return false;
    }
    d.codec->pkt_timebase = st->time_base;
    ret = avcodec_open2(d.codec, decoder, nullptr);
    if (ret < 0) {
        d.setError(QStringLiteral("audiocodec %1 kan niet worden geopend: %2")
                       .arg(QString::fromUtf8(decoder->name), avErrorString(ret)));
        if (error)
            *error = d.error;
        return false;
    }
    if (d.codec->ch_layout.nb_channels <= 0) {
        const int ch = st->codecpar->ch_layout.nb_channels > 0 ? st->codecpar->ch_layout.nb_channels : 2;
        av_channel_layout_default(&d.codec->ch_layout, ch);
    }
    d.srcRate = d.codec->sample_rate > 0 ? d.codec->sample_rate
                                         : (st->codecpar->sample_rate > 0 ? st->codecpar->sample_rate : kSampleRate);
    if (d.codec->sample_rate <= 0)
        d.codec->sample_rate = d.srcRate;
    if (d.codec->sample_fmt == AV_SAMPLE_FMT_NONE) {
        d.setError(QStringLiteral("onbekend sampleformaat voor audiocodec"));
        if (error)
            *error = d.error;
        return false;
    }

    AVChannelLayout outLayout;
    av_channel_layout_default(&outLayout, kChannels);
    ret = swr_alloc_set_opts2(&d.swr, &outLayout, AV_SAMPLE_FMT_S16, kSampleRate,
                              &d.codec->ch_layout, d.codec->sample_fmt, d.srcRate, 0, nullptr);
    if (ret < 0 || !d.swr || swr_init(d.swr) < 0) {
        av_channel_layout_uninit(&outLayout);
        d.setError(QStringLiteral("audio-omzetting naar PCM-formaat kon niet worden ingesteld"));
        if (error)
            *error = d.error;
        return false;
    }
    av_channel_layout_uninit(&outLayout);

    if (d.useSpeed) {
        d.graph = avfilter_graph_alloc();
        if (!d.graph) {
            d.setError(QStringLiteral("filtergrafiek kon niet worden aangemaakt"));
            if (error)
                *error = d.error;
            return false;
        }
        const QString bufferArgs = QStringLiteral(
            "time_base=1/44100:sample_rate=44100:sample_fmt=s16:channel_layout=stereo");
        QString ferr;
        if (!filterCreate(d.graph, &d.src, avfilter_get_by_name("abuffer"), QStringLiteral("in"),
                          bufferArgs, &ferr) ||
            !filterCreate(d.graph, &d.sink, avfilter_get_by_name("abuffersink"), QStringLiteral("out"),
                          QString(), &ferr)) {
            d.setError(ferr);
            if (error)
                *error = d.error;
            return false;
        }
        QVector<double> factors;
        double remaining = speed;
        while (remaining > 2.0) {
            factors << 2.0;
            remaining /= 2.0;
        }
        factors << remaining;
        AVFilterContext *prev = d.src;
        for (int i = 0; i < factors.size(); ++i) {
            AVFilterContext *ctx = nullptr;
            // Use an integer fraction expression instead of a decimal literal: FFmpeg's
            // option expression parser follows the process numeric locale (e.g. comma
            // decimal separator in nl_NL), which would make "1.5" fail.
            const qint64 numerator = static_cast<qint64>(std::llround(factors.at(i) * 1000000.0));
            const QString args = QStringLiteral("tempo=%1/1000000").arg(numerator);
            if (!filterCreate(d.graph, &ctx, avfilter_get_by_name("atempo"),
                              QStringLiteral("atempo%1").arg(i), args, &ferr)) {
                d.setError(QStringLiteral("Snelheidsregeling (atempo) is niet beschikbaar: %1").arg(ferr));
                if (error)
                    *error = d.error;
                return false;
            }
            if (avfilter_link(prev, 0, ctx, 0) < 0) {
                d.setError(QStringLiteral("filterketen kon niet worden gekoppeld"));
                if (error)
                    *error = d.error;
                return false;
            }
            prev = ctx;
        }
        if (avfilter_link(prev, 0, d.sink, 0) < 0 ||
            avfilter_graph_config(d.graph, nullptr) < 0) {
            d.setError(QStringLiteral("filterketen voor snelheidsregeling kon niet worden geconfigureerd"));
            if (error)
                *error = d.error;
            return false;
        }
    }

    d.frame = av_frame_alloc();
    d.pkt = av_packet_alloc();
    if (!d.frame || !d.pkt) {
        d.setError(QStringLiteral("geheugenfout bij initialiseren decoder"));
        if (error)
            *error = d.error;
        return false;
    }

    // Seek to the requested clip start (backwards to a keyframe, then discard exact samples).
    if (beginSeconds > 0.001) {
        const int64_t targetTs = d.streamStart +
            av_rescale_q(static_cast<int64_t>(std::llround(beginSeconds * AV_TIME_BASE)),
                         AV_TIME_BASE_Q, d.timeBase);
        int sr = avformat_seek_file(d.fmt, d.streamIndex, INT64_MIN, targetTs, targetTs,
                                    AVSEEK_FLAG_BACKWARD);
        if (sr < 0)
            sr = av_seek_frame(d.fmt, d.streamIndex, targetTs, AVSEEK_FLAG_BACKWARD);
        if (sr >= 0) {
            avcodec_flush_buffers(d.codec);
            d.fallbackNextSample = d.targetStartSample;
        } else {
            // Fall back to sequential decoding from the current (start) position.
            d.fallbackNextSample = 0;
        }
    } else {
        d.fallbackNextSample = 0;
    }
    return true;
}

int FfmpegDecoder::readFrames(qint16 *out, int maxFrames)
{
    Impl &d = *d_;
    if (d.failed)
        return -1;
    if (!d.fmt || !out || maxFrames <= 0)
        return maxFrames <= 0 ? 0 : -1;

    auto pullSink = [&]() -> bool {
        while (d.sink) {
            AVFrame *fo = av_frame_alloc();
            if (!fo) {
                d.setError(QStringLiteral("geheugenfout in audiofilter"));
                return false;
            }
            const int r = av_buffersink_get_frame(d.sink, fo);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) {
                av_frame_free(&fo);
                break;
            }
            if (r < 0) {
                av_frame_free(&fo);
                d.setError(QStringLiteral("fout in audiofilter: %1").arg(avErrorString(r)));
                return false;
            }
            d.pending.append(reinterpret_cast<const char *>(fo->data[0]), fo->nb_samples * 4);
            av_frame_free(&fo);
        }
        return true;
    };

    auto flushFilter = [&]() -> bool {
        if (!d.useSpeed || d.filterFlushed)
            return true;
        d.filterFlushed = true;
        const int r = av_buffersrc_add_frame_flags(d.src, nullptr, 0);
        if (r < 0 && r != AVERROR_EOF) {
            d.setError(QStringLiteral("audiofilter kon niet worden afgerond: %1").arg(avErrorString(r)));
            return false;
        }
        return pullSink();
    };

    auto feedFilter = [&](const char *data, int frames) -> bool {
        AVFrame *f = av_frame_alloc();
        if (!f) {
            d.setError(QStringLiteral("geheugenfout in audiofilter"));
            return false;
        }
        f->nb_samples = frames;
        f->format = AV_SAMPLE_FMT_S16;
        f->sample_rate = kSampleRate;
        av_channel_layout_default(&f->ch_layout, kChannels);
        if (av_frame_get_buffer(f, 0) < 0) {
            av_frame_free(&f);
            d.setError(QStringLiteral("audiobuffer voor filter kon niet worden gereserveerd"));
            return false;
        }
        std::memcpy(f->data[0], data, static_cast<size_t>(frames) * 4);
        f->pts = d.filterInputPts;
        d.filterInputPts += frames;
        const int r = av_buffersrc_add_frame_flags(d.src, f, AV_BUFFERSRC_FLAG_KEEP_REF);
        av_frame_free(&f);
        if (r < 0) {
            d.setError(QStringLiteral("audiofilter kon niet worden gevuld: %1").arg(avErrorString(r)));
            return false;
        }
        return pullSink();
    };

    auto flushSwr = [&]() -> bool {
        if (!d.swr)
            return true;
        const int maxOut = 4096;
        QByteArray buf;
        buf.resize(maxOut * 4);
        uint8_t *outPtr = reinterpret_cast<uint8_t *>(buf.data());
        const int n = swr_convert(d.swr, &outPtr, maxOut, nullptr, 0);
        if (n < 0) {
            d.setError(QStringLiteral("fout bij afronden audioconversie: %1").arg(avErrorString(n)));
            return false;
        }
        if (n > 0) {
            const int64_t startSample = d.lastSwrEndSample;
            int kStart = static_cast<int>(std::max<int64_t>(0, d.targetStartSample - startSample));
            int kEnd = n;
            if (d.targetEndSample.has_value())
                kEnd = static_cast<int>(std::min<int64_t>(kEnd, *d.targetEndSample - startSample));
            kStart = std::min(kStart, n);
            kEnd = std::max(kEnd, 0);
            if (kEnd > kStart) {
                const int frames = kEnd - kStart;
                const char *ptr = buf.constData() + kStart * 4;
                if (d.useSpeed) {
                    if (!feedFilter(ptr, frames))
                        return false;
                } else {
                    d.pending.append(ptr, frames * 4);
                }
            }
            d.lastSwrEndSample = startSample + n;
        }
        return true;
    };

    auto processFrame = [&](AVFrame *fr) -> bool {
        int64_t startSample = 0;
        if (fr->best_effort_timestamp != AV_NOPTS_VALUE) {
            startSample = av_rescale_q(fr->best_effort_timestamp - d.streamStart,
                                       d.timeBase, AVRational{1, kSampleRate});
        } else if (fr->pts != AV_NOPTS_VALUE) {
            startSample = av_rescale_q(fr->pts - d.streamStart,
                                       d.timeBase, AVRational{1, kSampleRate});
        } else {
            startSample = d.fallbackNextSample;
        }
        const int64_t frameOutLen = av_rescale_q(fr->nb_samples, AVRational{1, d.srcRate},
                                                 AVRational{1, kSampleRate});
        d.fallbackNextSample = startSample + std::max<int64_t>(frameOutLen, 1);

        if (d.targetEndSample.has_value() && startSample >= *d.targetEndSample) {
            d.inputFinished = true;
            return true;
        }
        const int swrDelay = swr_get_delay(d.swr, d.srcRate);
        const int outMax = static_cast<int>(av_rescale_rnd(swrDelay + fr->nb_samples,
                                                           kSampleRate, d.srcRate, AV_ROUND_UP)) + 32;
        QByteArray conv;
        conv.resize(outMax * 4);
        uint8_t *outPtr = reinterpret_cast<uint8_t *>(conv.data());
        const int outSamples = swr_convert(d.swr, &outPtr, outMax,
                                           const_cast<const uint8_t **>(fr->extended_data),
                                           fr->nb_samples);
        if (outSamples < 0) {
            d.setError(QStringLiteral("fout bij audio-omzetting: %1").arg(avErrorString(outSamples)));
            return false;
        }
        if (outSamples == 0)
            return true;

        int kStart = static_cast<int>(std::max<int64_t>(0, d.targetStartSample - startSample));
        int kEnd = outSamples;
        if (d.targetEndSample.has_value()) {
            kEnd = static_cast<int>(std::min<int64_t>(kEnd, *d.targetEndSample - startSample));
        }
        kStart = std::min(kStart, outSamples);
        kEnd = std::max(kEnd, 0);
        if (kEnd > kStart) {
            const int frames = kEnd - kStart;
            const char *ptr = conv.constData() + kStart * 4;
            if (d.useSpeed) {
                if (!feedFilter(ptr, frames))
                    return false;
            } else {
                d.pending.append(ptr, frames * 4);
            }
        }
        d.lastSwrEndSample = startSample + outSamples;
        if (d.targetEndSample.has_value() && startSample + outSamples >= *d.targetEndSample)
            d.inputFinished = true;
        return true;
    };

    auto receiveFrame = [&]() -> int {
        while (true) {
            if (d.decoderEof)
                return 0;
            const int ret = avcodec_receive_frame(d.codec, d.frame);
            if (ret == 0)
                return 1;
            if (ret == AVERROR_EOF) {
                d.decoderEof = true;
                return 0;
            }
            if (ret != AVERROR(EAGAIN)) {
                d.setError(QStringLiteral("decodeerfout: %1").arg(avErrorString(ret)));
                return -1;
            }
            if (d.demuxEof) {
                // After the drain packet was sent the decoder should return frames
                // or EOF; EAGAIN here means no more output is forthcoming.
                d.decoderEof = true;
                return 0;
            }
            bool progressed = false;
            while (!progressed) {
                const int r = av_read_frame(d.fmt, d.pkt);
                if (r == AVERROR_EOF) {
                    d.demuxEof = true;
                    const int s = avcodec_send_packet(d.codec, nullptr);
                    if (s < 0 && s != AVERROR_EOF && s != AVERROR(EAGAIN)) {
                        d.setError(QStringLiteral("decodeerfout bij afronden: %1").arg(avErrorString(s)));
                        return -1;
                    }
                    progressed = true;
                    break;
                }
                if (r < 0) {
                    d.setError(QStringLiteral("fout bij lezen audiobestand: %1").arg(avErrorString(r)));
                    return -1;
                }
                if (d.pkt->stream_index != d.streamIndex) {
                    av_packet_unref(d.pkt);
                    continue;
                }
                const int s = avcodec_send_packet(d.codec, d.pkt);
                av_packet_unref(d.pkt);
                if (s < 0 && s != AVERROR(EAGAIN) && s != AVERROR_EOF) {
                    d.setError(QStringLiteral("decodeerfout bij aanleveren pakket: %1").arg(avErrorString(s)));
                    return -1;
                }
                progressed = true;
            }
        }
    };

    while (d.pending.size() / 4 < maxFrames && !d.done && !d.failed) {
        if (d.inputFinished) {
            if (!flushSwr())
                break;
            if (d.useSpeed) {
                if (!flushFilter())
                    break;
            }
            d.done = true;
            break;
        }
        const int got = receiveFrame();
        if (got < 0)
            break;
        if (got == 0) {
            d.inputFinished = true;
            continue;
        }
        if (!processFrame(d.frame)) {
            av_frame_unref(d.frame);
            break;
        }
        av_frame_unref(d.frame);
    }

    if (d.pending.size() / 4 < 4 && d.failed)
        return -1;
    const int available = static_cast<int>(d.pending.size() / 4);
    const int n = std::min(maxFrames, available);
    if (n > 0) {
        std::memcpy(out, d.pending.constData(), static_cast<size_t>(n) * 4);
        d.pending.remove(0, n * 4);
    }
    return n;
}

bool FfmpegDecoder::checkPlayable(const QString &filePath, QString *error)
{
    {
        QFile probe(filePath);
        if (probe.open(QIODevice::ReadOnly)) {
            const QByteArray head = probe.read(8192);
            const QString unsupported = unsupportedFormatDiagnostic(head);
            if (!unsupported.isEmpty()) {
                if (error)
                    *error = unsupported;
                return false;
            }
            // Fast header validation for the common DAISY formats. This avoids
            // spawning a full FFmpeg format probe for every audio clip on import.
            const qint64 size = probe.size();
            const bool looksWav = head.size() >= 12 &&
                                  std::memcmp(head.constData(), "RIFF", 4) == 0 &&
                                  std::memcmp(head.constData() + 8, "WAVE", 4) == 0;
            if (looksWav ? isSupportedWavHeader(head, size)
                         : isSupportedMpegAudio(probe, head))
                return true;
        }
    }
    AVFormatContext *fmt = nullptr;
    int ret = avformat_open_input(&fmt, QFile::encodeName(filePath).constData(), nullptr, nullptr);
    if (ret < 0) {
        if (error)
            *error = QStringLiteral("audiobestand kan niet worden geopend: %1").arg(avErrorString(ret));
        return false;
    }
    // Import-time diagnostics only need the codec identity, not a full analysis pass.
    fmt->probesize = 64 * 1024;
    fmt->max_analyze_duration = 250000;
    if (avformat_find_stream_info(fmt, nullptr) < 0) {
        avformat_close_input(&fmt);
        if (error)
            *error = QStringLiteral("audiogegevens kunnen niet worden gelezen");
        return false;
    }
    const int idx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (idx < 0) {
        avformat_close_input(&fmt);
        if (error)
            *error = QStringLiteral("geen audiospoor gevonden");
        return false;
    }
    AVStream *st = fmt->streams[idx];
    const AVCodec *dec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!dec) {
        const QString name = QString::fromUtf8(avcodec_get_name(st->codecpar->codec_id));
        avformat_close_input(&fmt);
        if (error)
            *error = QStringLiteral("niet-ondersteunde audiocodec: %1").arg(name);
        return false;
    }
    avformat_close_input(&fmt);
    return true;
}

bool FfmpegDecoder::probe(const QString &filePath, double *durationSeconds, QString *codecName,
                          QString *error)
{
    AVFormatContext *fmt = nullptr;
    const int ret = avformat_open_input(&fmt, QFile::encodeName(filePath).constData(), nullptr, nullptr);
    if (ret < 0) {
        if (error)
            *error = QStringLiteral("kan audiobestand niet openen: %1").arg(avErrorString(ret));
        return false;
    }
    if (avformat_find_stream_info(fmt, nullptr) < 0) {
        avformat_close_input(&fmt);
        if (error)
            *error = QStringLiteral("audiogegevens kunnen niet worden gelezen");
        return false;
    }
    const int idx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (idx < 0) {
        avformat_close_input(&fmt);
        if (error)
            *error = QStringLiteral("geen audiospoor gevonden");
        return false;
    }
    AVStream *st = fmt->streams[idx];
    if (durationSeconds) {
        if (st->duration != AV_NOPTS_VALUE)
            *durationSeconds = st->duration * av_q2d(st->time_base);
        else if (fmt->duration != AV_NOPTS_VALUE)
            *durationSeconds = fmt->duration / static_cast<double>(AV_TIME_BASE);
        else
            *durationSeconds = 0.0;
    }
    if (codecName) {
        const AVCodec *dec = avcodec_find_decoder(st->codecpar->codec_id);
        *codecName = dec ? QString::fromUtf8(dec->name)
                         : QString::fromUtf8(avcodec_get_name(st->codecpar->codec_id));
    }
    avformat_close_input(&fmt);
    return true;
}

} // namespace daisy
