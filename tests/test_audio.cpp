#include "test_support.h"

#include <QtTest/QtTest>

#include "audio/audio_output.h"
#include "audio/decoder.h"
#include "audio/pcm_buffer.h"
#include "audio/qaudio_output.h"
#include "playback/planner.h"
#include "playback/playback_session.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cmath>
#include <stdexcept>
#include <QCoreApplication>

using namespace daisy;
using namespace daisy::test;

namespace {

class SyntheticDecoder : public ClipDecoder {
public:
    bool open(const QString &filePath, double beginSeconds, std::optional<double> endSeconds,
              double speed, QString *error) override
    {
        if (filePath.contains(QStringLiteral("fail-codec"))) {
            if (error)
                *error = QStringLiteral("niet-ondersteunde audiocodec: synthetic-fail");
            error_ = QStringLiteral("niet-ondersteunde audiocodec: synthetic-fail");
            return false;
        }
        begin_ = beginSeconds;
        end_ = endSeconds;
        speed_ = speed;
        const double dur = endSeconds.has_value() ? std::max(0.0, *endSeconds - beginSeconds)
                                                  : std::max(0.0, 1.0 - beginSeconds);
        totalFrames_ = static_cast<qint64>(std::llround(dur * 44100.0 / speed));
        pos_ = 0;
        error_.clear();
        return true;
    }
    int readFrames(qint16 *out, int maxFrames) override
    {
        if (!out || maxFrames <= 0)
            return 0;
        const qint64 remain = totalFrames_ - pos_;
        if (remain <= 0)
            return 0;
        const int n = static_cast<int>(std::min<qint64>(maxFrames, remain));
        for (int i = 0; i < n; ++i) {
            // A deterministic ramp-like waveform that is non-silent and stereo-identical.
            const qint16 v = static_cast<qint16>((pos_ + i) % 2000) - 1000;
            out[i * 2] = v;
            out[i * 2 + 1] = v;
        }
        pos_ += n;
        return n;
    }
    QString lastError() const override { return error_; }

private:
    double begin_ = 0;
    std::optional<double> end_;
    double speed_ = 1.0;
    qint64 totalFrames_ = 0;
    qint64 pos_ = 0;
    QString error_;
};

struct AdvanceHarness {
    PlaybackSession *session = nullptr;
    FakeAudioOutput *output = nullptr;
    int pollMs = 20;

    void advance(int totalMs, int stepMs = 20)
    {
        int done = 0;
        while (done < totalMs) {
            const int step = std::min(stepMs, totalMs - done);
            session->poll();
            if (output)
                output->advanceMs(step);
            session->poll();
            done += step;
            if (output && output->bytesFree() > 0)
                session->poll();
        }
    }
    void pump(int ms = 20)
    {
        const auto deadline = QDeadlineTimer(ms);
        while (!deadline.hasExpired())
            session->poll();
    }
};

std::shared_ptr<LoadedBook> makeFixtureBook(QTemporaryDir &tmp, bool missingAudio = false)
{
    SyntheticBookOptions opts;
    opts.type = DtbType::AudioFullText;
    opts.missingAudioFile = missingAudio;
    writeSyntheticBook(tmp.path(), opts);
    QFile ncc(tmp.filePath(QStringLiteral("ncc.html")));
    Q_UNUSED(ncc);
    auto loaded = std::make_shared<LoadedBook>(loadBookPackage(tmp.path()));
    return loaded;
}

std::shared_ptr<LoadedBook> makeSingleClipBook(double durationSeconds)
{
    auto loaded = std::make_shared<LoadedBook>();
    loaded->valid = true;
    loaded->rootPath = QStringLiteral("/tmp");
    loaded->book.title = QStringLiteral("Enkel fragment");
    Phrase phrase;
    phrase.index = 0;
    AudioClip clip;
    clip.source = QStringLiteral("audio/long.wav");
    clip.playable = true;
    clip.begin = 0.0;
    clip.end = durationSeconds;
    phrase.clips.append(clip);
    loaded->timeline.phrases.append(phrase);
    return loaded;
}

} // namespace

class TestAudio : public QObject {
    Q_OBJECT
private slots:
    void fakeOutputAndRingBuffer();
    void configureLinuxAudioBackendUsesPulse();
    void decoderWavTrimAndSeek();
    void decoderSpeedPitch();
    void decoderMp2Mp3();
    void decoderUnsupportedAndInvalid();
    void sessionPlayPauseSeekAndClock();
    void sessionTimeJump();
    void sessionSpeedAndVolume();
    void sessionPlaybackLifecycleEvents();
    void sessionSleepTimers();
    void sessionSkipBrokenAndFinish();
    void sessionDeviceLoss();
    void sessionClockAnomaliesAndWorkerException();
    void sessionTransientOutputErrorsRecover();
    void sessionResumeAndSpeedKeepRemainingClip();
};

void TestAudio::fakeOutputAndRingBuffer()
{
    FakeAudioOutput out;
    out.setCapacityFrames(10);
    PcmFormat fmt;
    QVERIFY(out.start(fmt));
    QCOMPARE(out.bytesFree(), 10 * 4);
    QByteArray block(12 * 4, '\x11');
    QCOMPARE(out.write(block.constData(), block.size()), 10 * 4);
    QCOMPARE(out.bytesFree(), 0);
    QCOMPARE(out.write(block.constData(), 4), 0);
    out.advanceFrames(4);
    QCOMPARE(out.playedFrames(), 4);
    QCOMPARE(out.pendingFrames(), 6);
    QCOMPARE(out.playedData().size(), 4 * 4);
    out.pause();
    QVERIFY(out.bytesFree() == 0);
    out.advanceFrames(100);
    QCOMPARE(out.playedFrames(), 4);
    out.resume();
    out.setVolume(0.25);
    QCOMPARE(out.volume(), 0.25);
    out.setVolume(5.0);
    QCOMPARE(out.volume(), 1.0);
    out.simulateError(QStringLiteral("weg"));
    QVERIFY(out.hasError());
    QCOMPARE(out.errorString(), QStringLiteral("weg"));
    QVERIFY(!out.isActive());
    const int starts = out.startCount();
    out.failNextStart(QStringLiteral("geen apparaat"));
    QString err;
    QVERIFY(!out.start(fmt, &err));
    QCOMPARE(err, QStringLiteral("geen apparaat"));
    QCOMPARE(out.startCount(), starts + 1);
    QVERIFY(out.start(fmt));

    PcmRingBuffer ring(8, 1);
    QCOMPARE(ring.framesFree(), 8);
    QVector<qint16> in(12);
    for (int i = 0; i < in.size(); ++i)
        in[i] = static_cast<qint16>(i);
    QCOMPARE(ring.writeFrames(in.data(), in.size()), 8);
    QCOMPARE(ring.framesAvailable(), 8);
    QVector<qint16> outBuf(5);
    QCOMPARE(ring.readFrames(outBuf.data(), 5), 5);
    QCOMPARE(outBuf, QVector<qint16>({0, 1, 2, 3, 4}));
    QCOMPARE(ring.writeFrames(in.data() + 8, 4), 4);
    QVector<qint16> rest(12);
    QCOMPARE(ring.readFrames(rest.data(), 12), 7);
    QCOMPARE(rest.mid(0, 7), QVector<qint16>({5, 6, 7, 8, 9, 10, 11}));
    ring.setFinished(true);
    QVERIFY(ring.isFinished());
    ring.clear();
    QVERIFY(!ring.isFinished());
}

void TestAudio::configureLinuxAudioBackendUsesPulse()
{
    const bool hadBackend = qEnvironmentVariableIsSet("QT_AUDIO_BACKEND");
    const QByteArray oldBackend = qgetenv("QT_AUDIO_BACKEND");
    const bool hadRuntime = qEnvironmentVariableIsSet("XDG_RUNTIME_DIR");
    const QByteArray oldRuntime = qgetenv("XDG_RUNTIME_DIR");
    const bool hadServer = qEnvironmentVariableIsSet("PULSE_SERVER");
    const QByteArray oldServer = qgetenv("PULSE_SERVER");
    auto restore = [&]() {
        if (hadBackend) qputenv("QT_AUDIO_BACKEND", oldBackend); else qunsetenv("QT_AUDIO_BACKEND");
        if (hadRuntime) qputenv("XDG_RUNTIME_DIR", oldRuntime); else qunsetenv("XDG_RUNTIME_DIR");
        if (hadServer) qputenv("PULSE_SERVER", oldServer); else qunsetenv("PULSE_SERVER");
    };

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    qunsetenv("QT_AUDIO_BACKEND");
    qunsetenv("PULSE_SERVER");
    qputenv("XDG_RUNTIME_DIR", tmp.path().toLocal8Bit());
    configureLinuxAudioBackend();
    QVERIFY(!qEnvironmentVariableIsSet("QT_AUDIO_BACKEND"));

    QVERIFY(QDir(tmp.path()).mkpath(QStringLiteral("pulse")));
    QFile socket(tmp.filePath(QStringLiteral("pulse/native")));
    QVERIFY(socket.open(QIODevice::WriteOnly));
    socket.close();
    configureLinuxAudioBackend();
    QCOMPARE(qgetenv("QT_AUDIO_BACKEND"), QByteArray("pulseaudio"));

    qputenv("QT_AUDIO_BACKEND", "pipewire");
    configureLinuxAudioBackend();
    QCOMPARE(qgetenv("QT_AUDIO_BACKEND"), QByteArray("pipewire"));
    restore();
}

void TestAudio::decoderWavTrimAndSeek()
{
    QTemporaryDir tmp;
    const QString wav = tmp.filePath(QStringLiteral("tone.wav"));
    writeFile(wav, makePcmWav(0.6, 440.0, 44100, 1));

    double dur = 0;
    QString codec;
    QVERIFY(FfmpegDecoder::probe(wav, &dur, &codec));
    QVERIFY(std::abs(dur - 0.6) < 0.02);
    QVERIFY(codec.contains(QStringLiteral("pcm"), Qt::CaseInsensitive));

    FfmpegDecoder dec;
    QString err;
    QVERIFY2(dec.open(wav, 0.1, 0.3, 1.0, &err), qPrintable(err));
    QVector<qint16> pcm(4096 * 2);
    qint64 total = 0;
    qint16 peak = 0;
    while (true) {
        const int got = dec.readFrames(pcm.data(), 4096);
        QVERIFY2(got >= 0, qPrintable(dec.lastError()));
        if (got == 0)
            break;
        total += got;
        for (int i = 0; i < got * 2; ++i) {
            peak = std::max<qint16>(peak, std::abs(pcm[i]));
            // Mono source is upmixed to identical stereo channels.
            if (i % 2 == 1)
                QCOMPARE(pcm[i], pcm[i - 1]);
        }
    }
    const qint64 expected = static_cast<qint64>(std::llround(0.2 * 44100));
    QVERIFY2(std::abs(total - expected) < 300, qPrintable(QStringLiteral("%1 vs %2").arg(total).arg(expected)));
    QVERIFY(peak > 5000);

    // Open ended clip (until EOF) and begin offset.
    FfmpegDecoder dec2;
    QVERIFY2(dec2.open(wav, 0.1, std::nullopt, 1.0, &err), qPrintable(err));
    qint64 total2 = 0;
    while (true) {
        const int got = dec2.readFrames(pcm.data(), 4096);
        QVERIFY(got >= 0);
        if (got == 0)
            break;
        total2 += got;
    }
    QVERIFY2(std::abs(total2 - 0.5 * 44100) < 500, qPrintable(QString::number(total2)));

    // Begin beyond EOF yields no frames (EOF immediately).
    FfmpegDecoder dec3;
    QVERIFY2(dec3.open(wav, 2.0, std::nullopt, 1.0, &err), qPrintable(err));
    QCOMPARE(dec3.readFrames(pcm.data(), 1024), 0);

    // Invalid range rejected.
    FfmpegDecoder dec4;
    QVERIFY(!dec4.open(wav, 0.3, 0.2, 1.0, &err));
    QVERIFY(!err.isEmpty());
}

void TestAudio::decoderSpeedPitch()
{
    QTemporaryDir tmp;
    const QString wav = tmp.filePath(QStringLiteral("tone.wav"));
    writeFile(wav, makePcmWav(0.8, 440.0, 44100, 1));

    auto decodeStats = [&](double speed, qint64 *frames, double *zeroCrossingsPerSec, double *peakOut) {
        FfmpegDecoder dec;
        QString err;
        if (!dec.open(wav, 0.0, 0.8, speed, &err)) {
            qWarning("open failed: %s", qPrintable(err));
            return false;
        }
        QVector<qint16> pcm(4096 * 2);
        qint64 total = 0;
        int lastSign = 0;
        qint64 crossings = 0;
        qint16 peak = 0;
        while (true) {
            const int got = dec.readFrames(pcm.data(), 4096);
            if (got < 0)
                return false;
            if (got == 0)
                break;
            for (int i = 0; i < got; ++i) {
                const qint16 s = pcm[i * 2];
                peak = std::max<qint16>(peak, std::abs(s));
                const int sign = s > 0 ? 1 : (s < 0 ? -1 : 0);
                if (sign != 0 && lastSign != 0 && sign != lastSign)
                    ++crossings;
                if (sign != 0)
                    lastSign = sign;
            }
            total += got;
        }
        *frames = total;
        *peakOut = peak;
        *zeroCrossingsPerSec = total > 0 ? static_cast<double>(crossings) * 44100.0 / total : 0.0;
        return true;
    };

    qint64 f1 = 0, f15 = 0, f2 = 0, f25 = 0;
    double z1 = 0, z15 = 0, z2 = 0, z25 = 0, p = 0;
    QVERIFY(decodeStats(1.0, &f1, &z1, &p));
    QVERIFY(decodeStats(1.5, &f15, &z15, &p));
    QVERIFY(decodeStats(2.0, &f2, &z2, &p));
    QVERIFY(decodeStats(2.5, &f25, &z25, &p));
    QVERIFY(std::abs(z1 - 880.0) < 60.0); // 2 zero crossings per 440 Hz cycle
    QVERIFY2(std::abs(f15 - f1 / 1.5) < f1 * 0.05, qPrintable(QStringLiteral("%1 vs %2").arg(f15).arg(f1 / 1.5)));
    QVERIFY2(std::abs(f2 - f1 / 2.0) < f1 * 0.05, qPrintable(QStringLiteral("%1 vs %2").arg(f2).arg(f1 / 2.0)));
    QVERIFY2(std::abs(f25 - f1 / 2.5) < f1 * 0.06, qPrintable(QStringLiteral("%1 vs %2").arg(f25).arg(f1 / 2.5)));
    // Pitch must be preserved by atempo at 1.5x and 2x (not resampled).
    QVERIFY2(std::abs(z15 - 880.0) < 90.0, qPrintable(QString::number(z15)));
    QVERIFY2(std::abs(z2 - 880.0) < 90.0, qPrintable(QString::number(z2)));
}

void TestAudio::decoderMp2Mp3()
{
    const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpeg.isEmpty())
        QSKIP("ffmpeg binary not available to synthesise MP2/MP3 fixtures");
    QTemporaryDir tmp;
    const QString wav = tmp.filePath(QStringLiteral("src.wav"));
    writeFile(wav, makePcmWav(1.0, 440.0, 44100, 1));
    const QString mp3 = tmp.filePath(QStringLiteral("tone.mp3"));
    const QString mp2 = tmp.filePath(QStringLiteral("tone.mp2"));

    auto encode = [&](const QString &out, const QString &codec) {
        QProcess p;
        p.start(ffmpeg, {QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"),
                         QStringLiteral("error"), QStringLiteral("-y"), QStringLiteral("-i"), wav,
                         QStringLiteral("-c:a"), codec, QStringLiteral("-b:a"), QStringLiteral("96k"), out});
        if (!p.waitForFinished(30000))
            return false;
        return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0 && QFileInfo(out).size() > 100;
    };
    if (!encode(mp3, QStringLiteral("libmp3lame")))
        QSKIP("MP3 encoder not available in ffmpeg");
    if (!encode(mp2, QStringLiteral("mp2")))
        QSKIP("MP2 encoder not available in ffmpeg");

    for (const QString &path : {mp3, mp2}) {
        double dur = 0;
        QString codec;
        QVERIFY(FfmpegDecoder::checkPlayable(path));
        QVERIFY2(FfmpegDecoder::probe(path, &dur, &codec), qPrintable(path));
        QVERIFY2(std::abs(dur - 1.0) < 0.15, qPrintable(QStringLiteral("%1: %2").arg(path).arg(dur)));
        FfmpegDecoder dec;
        QString err;
        QVERIFY2(dec.open(path, 0.2, 0.6, 1.0, &err), qPrintable(err));
        QVector<qint16> pcm(4096 * 2);
        qint64 total = 0;
        qint16 peak = 0;
        while (true) {
            const int got = dec.readFrames(pcm.data(), 4096);
            QVERIFY2(got >= 0, qPrintable(dec.lastError()));
            if (got == 0)
                break;
            total += got;
            for (int i = 0; i < got * 2; ++i)
                peak = std::max<qint16>(peak, std::abs(pcm[i]));
        }
        // Codec delay/padding means slight deviation is possible, but clip boundaries
        // must be honoured to within a small tolerance (not a whole extra second).
        const double gotSec = total / 44100.0;
        QVERIFY2(std::abs(gotSec - 0.4) < 0.08, qPrintable(QStringLiteral("%1: %2 s (%3 frames)")
                                                               .arg(QFileInfo(path).fileName())
                                                               .arg(gotSec)
                                                               .arg(total)));
        QVERIFY2(peak > 3000, qPrintable(QStringLiteral("%1 peak %2").arg(path).arg(peak)));

        // Speed 1.5 on compressed input.
        FfmpegDecoder fast;
        QVERIFY2(fast.open(path, 0.1, 0.7, 1.5, &err), qPrintable(err));
        qint64 fastFrames = 0;
        while (true) {
            const int got = fast.readFrames(pcm.data(), 4096);
            QVERIFY(got >= 0);
            if (got == 0)
                break;
            fastFrames += got;
        }
        const double fastSec = fastFrames / 44100.0;
        QVERIFY2(std::abs(fastSec - 0.4) < 0.1, qPrintable(QStringLiteral("%1 fast: %2 s")
                                                               .arg(QFileInfo(path).fileName())
                                                               .arg(fastSec)));
    }
}

void TestAudio::decoderUnsupportedAndInvalid()
{
    QTemporaryDir tmp;
    const QString sigtuna = tmp.filePath(QStringLiteral("old.wav"));
    writeFile(sigtuna, QByteArray("RIFF....WAVEfmt Sigtuna ADPCM2 data", 36));
    QVERIFY(!FfmpegDecoder::detectUnsupportedFormat(sigtuna).isEmpty());
    QVERIFY(FfmpegDecoder::detectUnsupportedFormat(sigtuna).contains(QStringLiteral("Sigtuna")));
    FfmpegDecoder dec;
    QString err;
    QVERIFY(!FfmpegDecoder::checkPlayable(sigtuna, &err));
    QVERIFY(err.contains(QStringLiteral("Sigtuna")) || err.contains(QStringLiteral("ADPCM2")));
    err.clear();
    QVERIFY(!dec.open(sigtuna, 0, std::nullopt, 1.0, &err));
    QVERIFY(err.contains(QStringLiteral("Sigtuna")) || err.contains(QStringLiteral("ADPCM2")));

    const QString garbage = tmp.filePath(QStringLiteral("garbage.mp3"));
    writeFile(garbage, QByteArray("not audio at all"));
    QVERIFY(!FfmpegDecoder::checkPlayable(garbage));
    QVERIFY(!dec.open(garbage, 0, std::nullopt, 1.0, &err));
    QVERIFY(!err.isEmpty());

    const QString id3Only = tmp.filePath(QStringLiteral("id3only.mp3"));
    writeFile(id3Only, QByteArray("ID3\x03\x00\x00\x00\x00\x00\x00not audio", 19));
    QVERIFY(!FfmpegDecoder::checkPlayable(id3Only));

    QTemporaryDir tmp2;
    const QString wav = tmp2.filePath(QStringLiteral("tone.wav"));
    writeFile(wav, makePcmWav(0.2));
    QVERIFY(FfmpegDecoder::checkPlayable(wav));
    QVERIFY(!dec.open(wav, 0.0, 0.2, 10.0, &err)); // speed out of range
    QVERIFY(!dec.open(wav, 0.0, 0.2, std::numeric_limits<double>::quiet_NaN(), &err));
    QVERIFY(!dec.open(wav, 1e30, 1e30 + 1.0, 1.0, &err));
    QVERIFY(!dec.open(wav, 0.0, 1e30, 1.0, &err));
    QVERIFY(!dec.open(wav, std::numeric_limits<double>::quiet_NaN(), std::nullopt, 1.0, &err));
    if (FfmpegDecoder::isAtempoAvailable()) {
        QVERIFY(dec.open(wav, 0.0, 0.2, 1.25, &err));
        QVERIFY(dec.usesSpeedFilter());
    }
}

void TestAudio::sessionPlayPauseSeekAndClock()
{
    QTemporaryDir tmp;
    auto loaded = makeFixtureBook(tmp);
    QVERIFY(loaded->valid);
    PlaybackSession session;
    session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
    auto *fake = new FakeAudioOutput;
    fake->setCapacityFrames(4410); // 100 ms backpressure to exercise chunk splitting
    session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
    session.setBook(loaded);
    QCOMPARE(session.state(), PlaybackSession::State::Stopped);
    QVERIFY(session.hasPlayableAudio());
    QVERIFY(!session.isPlaying());
    QCOMPARE(session.position().phraseIndex, 0);

    QSignalSpy phraseSpy(&session, &PlaybackSession::phraseChanged);
    QSignalSpy stateSpy(&session, &PlaybackSession::stateChanged);
    QSignalSpy posSpy(&session, &PlaybackSession::positionChanged);

    AdvanceHarness h{&session, fake};
    session.play();
    QCOMPARE(session.state(), PlaybackSession::State::Playing);
    QVERIFY(stateSpy.count() >= 1);
    QVERIFY(session.waitForBuffered(4410));
    session.poll();
    QVERIFY(fake->pendingFrames() <= 4410);
    QCOMPARE(session.position().phraseIndex, 0);
    QCOMPARE(session.position().offsetSeconds, 0.0);

    // 90 ms played: still in phrase 0, clip 0 (clip 1 starts at 0.2 s).
    h.advance(90);
    QCOMPARE(session.position().phraseIndex, 0);
    QCOMPARE(session.position().clipIndex, 0);
    QVERIFY2(std::abs(session.position().offsetSeconds - 0.09) < 0.015,
             qPrintable(QString::number(session.position().offsetSeconds)));
    QVERIFY2(std::abs(session.globalTime() - 0.09) < 0.02,
             qPrintable(QString::number(session.globalTime())));

    // Cross the clip boundary within the same phrase (seamless, same phrase highlighted).
    h.advance(160); // total ~250 ms
    QCOMPARE(session.position().phraseIndex, 0);
    QCOMPARE(session.position().clipIndex, 1);
    QVERIFY2(std::abs(session.position().offsetSeconds - 0.05) < 0.025,
             qPrintable(QString::number(session.position().offsetSeconds)));

    // Cross the SMIL/phrase boundary at 0.4 s into phrase 1.
    h.advance(200); // total ~450 ms
    QCOMPARE(session.position().phraseIndex, 1);
    QCOMPARE(session.position().clipIndex, 0);
    QVERIFY2(std::abs(session.position().offsetSeconds - 0.05) < 0.025,
             qPrintable(QString::number(session.position().offsetSeconds)));
    QVERIFY(phraseSpy.count() >= 2);
    QVERIFY(posSpy.count() > 2);

    // Pause freezes the clock even if time passes; resume continues without a jump.
    const double beforePause = session.position().offsetSeconds;
    session.pause();
    QCOMPARE(session.state(), PlaybackSession::State::Paused);
    fake->advanceMs(500);
    session.poll();
    QCOMPARE(session.state(), PlaybackSession::State::Paused);
    QCOMPARE(session.position().offsetSeconds, beforePause);
    h.advance(20);
    QCOMPARE(session.position().offsetSeconds, beforePause);

    session.play();
    QCOMPARE(session.state(), PlaybackSession::State::Playing);
    h.advance(100);
    QVERIFY2(session.position().offsetSeconds > beforePause + 0.06,
             qPrintable(QStringLiteral("%1 -> %2").arg(beforePause).arg(session.position().offsetSeconds)));
    QVERIFY(session.position().offsetSeconds < beforePause + 0.16);

    // Seek inside a later phrase while playing: epoch restarts near requested offset.
    session.seekTo(PlaybackPosition{2, 0, 0.1});
    QVERIFY(session.isPlaying());
    QCOMPARE(session.position().phraseIndex, 2);
    QVERIFY(std::abs(session.position().offsetSeconds - 0.1) < 0.001);
    QVERIFY(session.waitForBuffered(4410));
    h.advance(100);
    QCOMPARE(session.position().phraseIndex, 2);
    QVERIFY2(std::abs(session.position().offsetSeconds - 0.2) < 0.03,
             qPrintable(QString::number(session.position().offsetSeconds)));
    // Global time: phrase 2 starts at 0.7 s (0.4 + 0.3), offset 0.2 -> 0.9 s.
    QVERIFY2(std::abs(session.globalTime() - 0.9) < 0.04,
             qPrintable(QString::number(session.globalTime())));

    // Pause + seek + resume restarts at the new phrase.
    session.pause();
    session.seekTo(PlaybackPosition{3, 0, 0.05});
    QCOMPARE(session.state(), PlaybackSession::State::Paused);
    QCOMPARE(session.position().phraseIndex, 3);
    session.play();
    QVERIFY(session.isPlaying());
    QVERIFY(session.waitForBuffered(4410));
    h.advance(100);
    QCOMPARE(session.position().phraseIndex, 3);
    QVERIFY2(std::abs(session.position().offsetSeconds - 0.15) < 0.03,
             qPrintable(QString::number(session.position().offsetSeconds)));

    // Stopped seek updates position without playback.
    session.stop();
    QCOMPARE(session.state(), PlaybackSession::State::Stopped);
    session.seekToPhrase(1);
    QCOMPARE(session.position().phraseIndex, 1);
    QCOMPARE(session.state(), PlaybackSession::State::Stopped);
    // Step phrase from stopped.
    session.stepPhrase(+1);
    QCOMPARE(session.position().phraseIndex, 2);
    session.stepPhrase(-1);
    QCOMPARE(session.position().phraseIndex, 1);
    // Time seeking lands in the right phrase.
    session.seekToTime(0.75);
    QCOMPARE(session.position().phraseIndex, 2);
    QVERIFY(std::abs(session.position().offsetSeconds - 0.05) < 0.001);
}

void TestAudio::sessionTimeJump()
{
    QTemporaryDir tmp;
    auto loaded = makeFixtureBook(tmp);
    QVERIFY(loaded->valid);
    PlaybackSession session;
    session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
    auto *fake = new FakeAudioOutput;
    fake->setCapacityFrames(8820);
    session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
    session.setBook(loaded);
    const double knownTotal = totalKnownDuration(loaded->timeline.phrases);
    QVERIFY(std::abs(knownTotal - 1.3) < 1e-3);
    QVERIFY(session.totalTime() >= knownTotal);

    session.seekToTime(0.3);
    QVERIFY(std::abs(session.globalTime() - 0.3) < 1e-3);
    session.seekByTime(0.3);
    QVERIFY(std::abs(session.globalTime() - 0.6) < 1e-3);
    session.seekByTime(-0.5);
    QVERIFY(std::abs(session.globalTime() - 0.1) < 1e-3);

    // Large jumps are clamped to the end/start of the known audio timeline.
    session.seekByTime(30.0);
    QVERIFY(std::abs(session.globalTime() - knownTotal) < 1e-3);
    QCOMPARE(session.position().phraseIndex, 3);
    session.seekByTime(-300.0);
    QCOMPARE(session.position().phraseIndex, 0);
    QCOMPARE(session.position().clipIndex, 0);
    QCOMPARE(session.position().offsetSeconds, 0.0);
    QCOMPARE(session.globalTime(), 0.0);

    // Relative jumping also works while playing and keeps playback active.
    session.seekToTime(0.2);
    session.play();
    QVERIFY(session.isPlaying());
    session.seekByTime(0.55); // 0.75 s -> phrase 2, offset 0.05 s
    QVERIFY(session.isPlaying());
    QVERIFY(std::abs(session.globalTime() - 0.75) < 1e-3);
    QCOMPARE(session.position().phraseIndex, 2);
    QVERIFY(std::abs(session.position().offsetSeconds - 0.05) < 1e-3);

    // Zero delta is a no-op; a session without a book also does nothing.
    session.seekByTime(0.0);
    QVERIFY(std::abs(session.globalTime() - 0.75) < 1e-3);
    session.stop();
    PlaybackSession empty;
    empty.seekByTime(30.0);
    QCOMPARE(empty.globalTime(), 0.0);
}

void TestAudio::sessionSpeedAndVolume()
{
    QTemporaryDir tmp;
    auto loaded = makeFixtureBook(tmp);
    PlaybackSession session;
    session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
    auto *fake = new FakeAudioOutput;
    fake->setCapacityFrames(8820);
    session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
    session.setBook(loaded);
    session.setSpeedAvailable(true);
    QSignalSpy speedSpy(&session, &PlaybackSession::speedChanged);
    QSignalSpy warnSpy(&session, &PlaybackSession::warning);

    AdvanceHarness h{&session, fake};
    session.play();
    QVERIFY(session.waitForBuffered(8820));
    h.advance(40);
    const double posAt1x = session.position().offsetSeconds;
    QVERIFY(std::abs(posAt1x - 0.04) < 0.025);

    session.setSpeed(2.0);
    QCOMPARE(session.speed(), 2.0);
    QVERIFY(speedSpy.count() >= 1);
    QVERIFY(session.isPlaying());
    QVERIFY(session.waitForBuffered(4410));
    const double posAfterSpeedChange = session.position().offsetSeconds;
    h.advance(50);
    const double delta = session.position().offsetSeconds - posAfterSpeedChange;
    QVERIFY2(std::abs(delta - 0.1) < 0.04, qPrintable(QStringLiteral("delta %1").arg(delta)));
    QCOMPARE(session.position().phraseIndex, 0);

    // Out-of-range speed is clamped.
    session.setSpeed(99.0);
    QCOMPARE(session.speed(), 3.0);
    session.setSpeed(0.1);
    QCOMPARE(session.speed(), 0.5);
    session.setSpeed(1.0);
    QCOMPARE(session.speed(), 1.0);

    // Volume and mute are applied to the output.
    session.setVolume(0.4);
    QCOMPARE(session.volume(), 0.4);
    QVERIFY(std::abs(fake->volume() - 0.4) < 0.001);
    session.setMuted(true);
    QCOMPARE(fake->volume(), 0.0);
    session.setVolume(0.9);
    QCOMPARE(fake->volume(), 0.0);
    session.setMuted(false);
    QVERIFY(std::abs(fake->volume() - 0.9) < 0.001);

    // When speed control is unavailable, 1x stays usable and the button is disabled.
    session.pause();
    session.setSpeed(1.0);
    session.setSpeedAvailable(false);
    QVERIFY(!session.isSpeedAvailable());
    const int warnBefore = warnSpy.count();
    session.setSpeed(2.0);
    QCOMPARE(session.speed(), 1.0);
    QVERIFY(warnSpy.count() > warnBefore);
    session.setSpeedAvailable(true);
    QVERIFY(session.isSpeedAvailable());
    session.setSpeed(2.0);
    QCOMPARE(session.speed(), 2.0);
    session.setSpeedAvailable(false);
    QCOMPARE(session.speed(), 1.0);
}

void TestAudio::sessionPlaybackLifecycleEvents()
{
    QTemporaryDir tmp;
    auto loaded = makeFixtureBook(tmp);
    PlaybackSession session;
    session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
    auto *fake = new FakeAudioOutput;
    fake->setCapacityFrames(8820);
    session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
    session.setBook(loaded);
    QSignalSpy eventSpy(&session, &PlaybackSession::playbackEvent);
    const auto lastEvent = [&eventSpy]() {
        return eventSpy.last().at(0).value<PlaybackSession::PlaybackEvent>();
    };

    // Merely loading a book does not create a playback event.
    QCOMPARE(eventSpy.count(), 0);

    AdvanceHarness h{&session, fake};
    session.play();
    QCOMPARE(eventSpy.count(), 1);
    QCOMPARE(lastEvent(), PlaybackSession::PlaybackEvent::PlayStarted);
    QVERIFY(session.waitForBuffered(4410));
    h.advance(120);
    session.pause();
    QCOMPARE(eventSpy.count(), 2);
    QCOMPARE(lastEvent(), PlaybackSession::PlaybackEvent::Paused);
    QVERIFY(session.position().offsetSeconds > 0.05);
    // Repeating pause and stopping an already stopped session do not add events.
    session.pause();
    QCOMPARE(eventSpy.count(), 2);

    session.play();
    QCOMPARE(eventSpy.count(), 3);
    QCOMPARE(lastEvent(), PlaybackSession::PlaybackEvent::PlayStarted);
    QVERIFY(session.waitForBuffered(4410));
    h.advance(100);
    session.stop();
    QCOMPARE(eventSpy.count(), 4);
    QCOMPARE(lastEvent(), PlaybackSession::PlaybackEvent::Stopped);
    session.stop();
    QCOMPARE(eventSpy.count(), 4);
}

void TestAudio::sessionSleepTimers()
{
    {
        QTemporaryDir tmp;
        auto loaded = makeFixtureBook(tmp);
        PlaybackSession session;
        session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
        auto *fake = new FakeAudioOutput;
        fake->setCapacityFrames(8820);
        session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
        session.setBook(loaded);
        QSignalSpy sleepSpy(&session, &PlaybackSession::sleepTimerTriggered);
        QSignalSpy eventSpy(&session, &PlaybackSession::playbackEvent);
        AdvanceHarness h{&session, fake};
        session.play();
        QCOMPARE(eventSpy.count(), 1);
        QCOMPARE(eventSpy.last().at(0).value<PlaybackSession::PlaybackEvent>(),
                 PlaybackSession::PlaybackEvent::PlayStarted);
        QVERIFY(session.waitForBuffered(4410));
        session.setSleepAfterCurrentPhrase(true);
        QVERIFY(session.sleepAfterCurrentPhrase());
        // Cross from phrase 0 (ends 0.4 s) into phrase 1.
        h.advance(500);
        QCOMPARE(session.state(), PlaybackSession::State::Paused);
        QVERIFY(!session.sleepAfterCurrentPhrase());
        QCOMPARE(sleepSpy.count(), 1);
        QCOMPARE(eventSpy.count(), 2);
        QCOMPARE(eventSpy.last().at(0).value<PlaybackSession::PlaybackEvent>(),
                 PlaybackSession::PlaybackEvent::SleepTimer);
        QVERIFY(session.position().phraseIndex >= 1);
        // No second trigger.
        h.advance(100);
        QCOMPARE(sleepSpy.count(), 1);
        QCOMPARE(eventSpy.count(), 2);
    }
    {
        QTemporaryDir tmp;
        auto loaded = makeFixtureBook(tmp);
        PlaybackSession session;
        session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
        auto *fake = new FakeAudioOutput;
        fake->setCapacityFrames(8820);
        session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
        session.setBook(loaded);
        QSignalSpy sleepSpy(&session, &PlaybackSession::sleepTimerTriggered);
        QSignalSpy eventSpy(&session, &PlaybackSession::playbackEvent);
        session.play();
        session.setSleepTimerMilliseconds(60);
        QVERIFY(session.sleepTimerRemainingMs() > 0);
        for (int i = 0; i < 100 && session.state() == PlaybackSession::State::Playing; ++i) {
            QTest::qWait(10);
            session.poll();
        }
        QCOMPARE(session.state(), PlaybackSession::State::Paused);
        QCOMPARE(sleepSpy.count(), 1);
        QCOMPARE(session.sleepTimerRemainingMs(), 0);
        QCOMPARE(eventSpy.last().at(0).value<PlaybackSession::PlaybackEvent>(),
                 PlaybackSession::PlaybackEvent::SleepTimer);
        // Remaining time was consumed only while playing; pause froze it before expiry.
        session.play();
        QCOMPARE(eventSpy.last().at(0).value<PlaybackSession::PlaybackEvent>(),
                 PlaybackSession::PlaybackEvent::PlayStarted);
        session.setSleepTimerMilliseconds(5000);
        session.pause();
        QCOMPARE(eventSpy.last().at(0).value<PlaybackSession::PlaybackEvent>(),
                 PlaybackSession::PlaybackEvent::Paused);
        QTest::qWait(50);
        session.poll();
        QVERIFY(session.sleepTimerRemainingMs() > 4000);
        session.cancelSleepTimer();
        QCOMPARE(session.sleepTimerRemainingMs(), 0);
    }
}

void TestAudio::sessionSkipBrokenAndFinish()
{
    // Broken/missing audio at the start is skipped with a warning; playback finishes.
    {
        QTemporaryDir tmp;
        auto loaded = makeFixtureBook(tmp, true); // wav1 missing -> phrase 0 unplayable
        QVERIFY(!phraseHasPlayableAudio(loaded->phrases().at(0)));
        QVERIFY(phraseHasPlayableAudio(loaded->phrases().at(1)));
        PlaybackSession session;
        session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
        auto *fake = new FakeAudioOutput;
        fake->setCapacityFrames(8820);
        session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
        session.setBook(loaded);
        QSignalSpy warnSpy(&session, &PlaybackSession::warning);
        QSignalSpy finishedSpy(&session, &PlaybackSession::finished);
        AdvanceHarness h{&session, fake};
        session.play();
        QVERIFY(session.isPlaying());
        QVERIFY(warnSpy.count() >= 1);
        QCOMPARE(session.position().phraseIndex, 1);
        QVERIFY(session.waitForBuffered(4410));
        h.advance(100);
        QVERIFY(session.position().phraseIndex == 1);
        // Skip to the next playable phrase, then advance through the rest (~1.1 s).
        const int skipped = session.skipToNextPlayable();
        QCOMPARE(skipped, 2);
        for (int i = 0; i < 220 && session.state() == PlaybackSession::State::Playing; ++i) {
            session.poll();
            fake->advanceMs(20);
            session.poll();
            QCoreApplication::processEvents();
        }
        QCOMPARE(finishedSpy.count(), 1);
        QCOMPARE(session.state(), PlaybackSession::State::Stopped);
    }
    // Decoder failures for one phrase are logged and the next playable phrase continues.
    {
        QTemporaryDir tmp;
        SyntheticBookOptions opts;
        opts.type = DtbType::AudioFullText;
        writeSyntheticBook(tmp.path(), opts);
        // Rename wav2 so a decoder can fail on it, but keep the file present for SMIL checks.
        auto loaded = std::make_shared<LoadedBook>(loadBookPackage(tmp.path()));
        QVERIFY(loaded->valid);
        PlaybackSession session;
        session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
        auto *fake = new FakeAudioOutput;
        fake->setCapacityFrames(4410);
        session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
        // Replace phrase 1's clip source with a path the synthetic decoder rejects.
        loaded->timeline.phrases[1].clips[0].source = QStringLiteral("audio/fail-codec.wav");
        session.setBook(loaded);
        QSignalSpy warnSpy(&session, &PlaybackSession::warning);
        AdvanceHarness h{&session, fake};
        session.play();
        QVERIFY(session.waitForBuffered(4410));
        for (int i = 0; i < 100 && warnSpy.isEmpty(); ++i) {
            session.poll();
            QTest::qWait(5);
        }
        QVERIFY(warnSpy.count() > 0);
        bool sawCodecWarning = false;
        for (int i = 0; i < warnSpy.count(); ++i) {
            if (warnSpy.at(i).at(0).toString().contains(QStringLiteral("niet-ondersteunde")))
                sawCodecWarning = true;
        }
        QVERIFY(sawCodecWarning);
        // Skip button jumps to a following playable phrase.
        const int skipped = session.skipToNextPlayable();
        QVERIFY(skipped >= 2);
        QCOMPARE(session.position().phraseIndex, skipped);
    }
    // Text-only books refuse to play with a clear warning, but navigation still works.
    {
        QTemporaryDir tmp;
        SyntheticBookOptions opts;
        opts.type = DtbType::TextNcc;
        writeSyntheticBook(tmp.path(), opts);
        auto loaded = std::make_shared<LoadedBook>(loadBookPackage(tmp.path()));
        QVERIFY(loaded->valid);
        PlaybackSession session;
        session.setBook(loaded);
        QVERIFY(!session.hasPlayableAudio());
        QSignalSpy warnSpy(&session, &PlaybackSession::warning);
        session.play();
        QCOMPARE(session.state(), PlaybackSession::State::Stopped);
        QCOMPARE(warnSpy.count(), 1);
        QVERIFY(warnSpy.at(0).at(0).toString().contains(QStringLiteral("alleen tekst")));
        session.seekNextHeading(+1);
        QCOMPARE(session.position().phraseIndex, 1);
    }
}

void TestAudio::sessionDeviceLoss()
{
    QTemporaryDir tmp;
    auto loaded = makeFixtureBook(tmp);
    {
        PlaybackSession session;
        session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
        auto *fake = new FakeAudioOutput;
        fake->setCapacityFrames(4410);
        session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
        session.setBook(loaded);
        session.play();
        QVERIFY(session.waitForBuffered(4410));
        session.poll();
        fake->advanceMs(50);
        session.poll();
        QVERIFY(session.isPlaying());
        QVERIFY2(session.position().offsetSeconds > 0.0,
                 qPrintable(QString::number(session.position().offsetSeconds)));
        QSignalSpy warnSpy(&session, &PlaybackSession::warning);
        fake->simulateError(QStringLiteral("apparaat losgekoppeld"));
        // Recovery factory returns a fresh fake output so recovery can succeed.
        session.setOutputFactory([] {
            auto *f = new FakeAudioOutput;
            f->setCapacityFrames(4410);
            return std::unique_ptr<AudioOutput>(f);
        });
        session.poll();
        QVERIFY(warnSpy.count() >= 1);
        QCOMPARE(session.state(), PlaybackSession::State::Playing);
        QVERIFY(session.position().offsetSeconds > 0.0);
        session.stop();
    }
    {
        // Without a usable replacement output, playback pauses with a clear warning.
        PlaybackSession session;
        session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
        auto *fake = new FakeAudioOutput;
        fake->setCapacityFrames(4410);
        session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
        session.setOutputFactory([] { return std::unique_ptr<AudioOutput>(); });
        session.setBook(loaded);
        session.play();
        QVERIFY(session.waitForBuffered(4410));
        QSignalSpy warnSpy(&session, &PlaybackSession::warning);
        fake->simulateError(QStringLiteral("apparaat weg"));
        session.poll();
        QCOMPARE(session.state(), PlaybackSession::State::Paused);
        QVERIFY(warnSpy.count() >= 2);
        QVERIFY(session.lastWarning().contains(QStringLiteral("niet beschikbaar")));
    }
}

void TestAudio::sessionClockAnomaliesAndWorkerException()
{
    {
        QTemporaryDir tmp;
        auto loaded = makeFixtureBook(tmp);
        PlaybackSession session;
        session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
        auto *fake = new FakeAudioOutput;
        fake->setCapacityFrames(8820);
        session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
        session.setBook(loaded);
        AdvanceHarness h{&session, fake};
        session.play();
        QVERIFY(session.waitForBuffered(4410));
        h.advance(150);
        const double before = session.globalTime();
        QVERIFY(before > 0.05);

        // A hostile/buggy backend clock jump must not skip through the book or
        // stop playback early.
        fake->advancePlayedClock(44100LL * 60);
        session.poll();
        QCOMPARE(session.state(), PlaybackSession::State::Playing);
        QVERIFY2(session.globalTime() < before + 0.2, qPrintable(QString::number(session.globalTime())));
        // Backwards clock reset must not move the position backwards either.
        fake->advancePlayedClock(-44100LL * 120);
        session.poll();
        QCOMPARE(session.state(), PlaybackSession::State::Playing);
        QVERIFY(session.globalTime() >= before - 0.01);
        h.advance(60);
        QVERIFY2(session.globalTime() > before,
                 qPrintable(QStringLiteral("before=%1 now=%2 state=%3")
                                .arg(before).arg(session.globalTime()).arg(static_cast<int>(session.state()))));

        // Raw clock advance while paused is compensated on resume.
        session.pause();
        const double pausedAt = session.globalTime();
        fake->advancePlayedClock(44100LL * 30);
        session.play();
        QCOMPARE(session.state(), PlaybackSession::State::Playing);
        session.poll();
        QVERIFY2(std::abs(session.globalTime() - pausedAt) < 0.05,
                 qPrintable(QStringLiteral("%1 vs %2").arg(session.globalTime()).arg(pausedAt)));
    }
    {
        // An exception thrown by a decoder factory must not terminate the process;
        // it becomes a warning and the session finishes cleanly.
        QTemporaryDir tmp;
        auto loaded = makeFixtureBook(tmp);
        PlaybackSession session;
        session.setDecoderFactory([]() -> std::unique_ptr<ClipDecoder> {
            throw std::runtime_error("decoder failure");
        });
        auto *fake = new FakeAudioOutput;
        fake->setCapacityFrames(8820);
        session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
        session.setBook(loaded);
        QSignalSpy warnSpy(&session, &PlaybackSession::warning);
        QSignalSpy finishedSpy(&session, &PlaybackSession::finished);
        session.play();
        for (int i = 0; i < 200 && session.state() == PlaybackSession::State::Playing; ++i) {
            QTest::qWait(5);
            session.poll();
        }
        QCOMPARE(session.state(), PlaybackSession::State::Stopped);
        QCOMPARE(finishedSpy.count(), 1);
        bool sawWarning = false;
        for (int i = 0; i < warnSpy.count(); ++i) {
            if (warnSpy.at(i).at(0).toString().contains(QStringLiteral("Onverwachte fout")))
                sawWarning = true;
        }
        QVERIFY(sawWarning);
    }
}

void TestAudio::sessionTransientOutputErrorsRecover()
{
    QTemporaryDir tmp;
    auto loaded = makeFixtureBook(tmp);
    PlaybackSession session;
    session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
    auto *initial = new FakeAudioOutput;
    initial->setCapacityFrames(4410);
    session.setAudioOutput(std::unique_ptr<AudioOutput>(initial));
    QVector<FakeAudioOutput *> created;
    session.setOutputFactory([&created]() {
        auto *f = new FakeAudioOutput;
        f->setCapacityFrames(4410);
        created.append(f);
        return std::unique_ptr<AudioOutput>(f);
    });
    session.setBook(loaded);
    session.play();
    QVERIFY(session.waitForBuffered(4410));
    session.poll();

    initial->simulateError(QStringLiteral("weg 1"));
    session.poll();
    QCOMPARE(session.state(), PlaybackSession::State::Playing);
    QCOMPARE(created.size(), 1);
    QVERIFY(session.waitForBuffered(4410));
    session.poll();

    created.at(0)->simulateError(QStringLiteral("weg 2"));
    session.poll();
    QCOMPARE(session.state(), PlaybackSession::State::Playing);
    QCOMPARE(created.size(), 2);
    QVERIFY(session.waitForBuffered(4410));
    session.poll();

    created.at(1)->simulateError(QStringLiteral("weg 3"));
    session.poll();
    QCOMPARE(session.state(), PlaybackSession::State::Playing);
    QCOMPARE(created.size(), 3);
    QVERIFY(session.waitForBuffered(4410));
    session.poll();

    // A fourth failure within the recovery window pauses with a warning rather
    // than looping forever.
    created.at(2)->simulateError(QStringLiteral("weg 4"));
    session.poll();
    QCOMPARE(session.state(), PlaybackSession::State::Paused);
    QVERIFY(session.lastWarning().contains(QStringLiteral("niet beschikbaar")));
}

void TestAudio::sessionResumeAndSpeedKeepRemainingClip()
{
    const auto loaded = makeSingleClipBook(2.0);
    {
        // Resuming half-way through a clip must play the full remaining 1.5 s,
        // not stop after 1.0 s because the offset was subtracted twice.
        PlaybackSession session;
        session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
        auto *fake = new FakeAudioOutput;
        fake->setCapacityFrames(8820);
        session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
        session.setBook(loaded);
        session.seekTo(PlaybackPosition{0, 0, 0.5});
        QCOMPARE(session.position().offsetSeconds, 0.5);
        QSignalSpy finishedSpy(&session, &PlaybackSession::finished);
        session.play();
        QVERIFY(session.waitForBuffered(4410));
        AdvanceHarness h{&session, fake};
        h.advance(1200);
        QCOMPARE(session.state(), PlaybackSession::State::Playing);
        QVERIFY2(session.globalTime() > 1.5, qPrintable(QString::number(session.globalTime())));
        for (int i = 0; i < 200 && session.state() == PlaybackSession::State::Playing; ++i)
            h.advance(20);
        QCOMPARE(session.state(), PlaybackSession::State::Stopped);
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY(session.globalTime() >= 1.9);
    }
    {
        // Changing speed mid-clip restarts decoding at the current offset and
        // must still play the whole remainder of that clip.
        PlaybackSession session;
        session.setDecoderFactory([] { return std::make_unique<SyntheticDecoder>(); });
        auto *fake = new FakeAudioOutput;
        fake->setCapacityFrames(8820);
        session.setAudioOutput(std::unique_ptr<AudioOutput>(fake));
        session.setBook(loaded);
        session.play();
        QVERIFY(session.waitForBuffered(4410));
        AdvanceHarness h{&session, fake};
        h.advance(1000);
        QVERIFY(session.globalTime() > 0.8);
        session.setSpeed(2.0);
        QCOMPARE(session.speed(), 2.0);
        QVERIFY(session.isPlaying());
        QVERIFY(session.waitForBuffered(4410));
        h.advance(300);
        QCOMPARE(session.state(), PlaybackSession::State::Playing);
        QVERIFY2(session.globalTime() < 1.95, qPrintable(QString::number(session.globalTime())));
        QVERIFY2(session.globalTime() > 1.2, qPrintable(QString::number(session.globalTime())));
    }
}

QTEST_MAIN(TestAudio)
#include "test_audio.moc"
