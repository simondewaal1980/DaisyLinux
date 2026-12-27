mod support;

use daisy_core::audio::decoder::{ClipDecoder, FfmpegDecoder};
use daisy_core::audio::output::{AudioOutput, FakeAudioOutput, PcmFormat};
use daisy_core::audio::pcm_buffer::PcmRingBuffer;
use daisy_core::book_loader::LoadedBook;
use daisy_core::models::{AudioClip, Phrase, PlaybackPosition};
use daisy_core::planner::*;
use daisy_core::playback::session::*;
use daisy_core::DtbType;
use std::cell::RefCell;
use std::fs;
use std::path::Path;
use std::rc::Rc;
use std::sync::{Arc, Mutex};
use std::time::Duration;
use support::*;

struct SyntheticDecoder {
    total_frames: i64,
    pos: i64,
    error: String,
}

impl SyntheticDecoder {
    fn new() -> Self {
        Self {
            total_frames: 0,
            pos: 0,
            error: String::new(),
        }
    }
}

impl ClipDecoder for SyntheticDecoder {
    fn open(
        &mut self,
        file_path: &str,
        begin_seconds: f64,
        end_seconds: Option<f64>,
        speed: f64,
    ) -> Result<(), String> {
        if file_path.contains("fail-codec") {
            self.error = "niet-ondersteunde audiocodec: synthetic-fail".to_string();
            return Err(self.error.clone());
        }
        let dur = match end_seconds {
            Some(end) => (end - begin_seconds).max(0.0),
            None => (1.0 - begin_seconds).max(0.0),
        };
        self.total_frames = (dur * 44100.0 / speed).round() as i64;
        self.pos = 0;
        self.error.clear();
        Ok(())
    }

    fn read_frames(&mut self, out: &mut [i16]) -> i32 {
        let max_frames = out.len() / 2;
        if max_frames == 0 {
            return 0;
        }
        let remain = self.total_frames - self.pos;
        if remain <= 0 {
            return 0;
        }
        let n = remain.min(max_frames as i64) as usize;
        for i in 0..n {
            let v = ((self.pos + i as i64) % 2000) as i16 - 1000;
            out[i * 2] = v;
            out[i * 2 + 1] = v;
        }
        self.pos += n as i64;
        n as i32
    }

    fn last_error(&self) -> String {
        self.error.clone()
    }
}

fn fixture_book(tmp: &Path, missing_audio: bool) -> Arc<LoadedBook> {
    write_synthetic_book(
        tmp,
        &SyntheticBookOptions {
            missing_audio_file: missing_audio,
            ..Default::default()
        },
    );
    Arc::new(daisy_core::load_book_package(
        tmp.to_str().unwrap(),
        "",
        true,
    ))
}

fn single_clip_book(duration: f64) -> Arc<LoadedBook> {
    let mut loaded = LoadedBook::default();
    loaded.valid = true;
    loaded.root_path = "/tmp".to_string();
    loaded.book.title = "Enkel fragment".to_string();
    let mut phrase = Phrase::default();
    phrase.index = 0;
    phrase.clips.push(AudioClip {
        source: "audio/long.wav".to_string(),
        playable: true,
        begin: 0.0,
        end: Some(duration),
        ..Default::default()
    });
    loaded.timeline.phrases.push(phrase);
    Arc::new(loaded)
}

fn advance(session: &mut PlaybackSession, fake: &FakeAudioOutput, total_ms: i64, step_ms: i64) {
    let mut done = 0;
    while done < total_ms {
        let step = step_ms.min(total_ms - done);
        session.poll();
        // Give the decoder worker real time to stay ahead of simulated playback,
        // mirroring the UI timer that polls the engine while audio plays.
        let mut tries = 0;
        while fake.pending_frames() < step && tries < 500 && session.state() == State::Playing {
            session.poll();
            std::thread::sleep(Duration::from_millis(1));
            tries += 1;
        }
        fake.advance_ms(step as i32);
        session.poll();
        done += step;
        if fake.bytes_free() > 0 {
            session.poll();
        }
    }
}

fn event_log(session: &mut PlaybackSession) -> Arc<Mutex<Vec<SessionEvent>>> {
    let log = Arc::new(Mutex::new(Vec::new()));
    let l = log.clone();
    session.add_listener(move |e| {
        l.lock().unwrap().push(e.clone());
    });
    log
}

fn count<F: Fn(&SessionEvent) -> bool>(log: &Arc<Mutex<Vec<SessionEvent>>>, f: F) -> usize {
    log.lock().unwrap().iter().filter(|e| f(e)).count()
}

fn last_playback_event(log: &Arc<Mutex<Vec<SessionEvent>>>) -> Option<PlaybackEvent> {
    log.lock().unwrap().iter().rev().find_map(|e| match e {
        SessionEvent::PlaybackEvent(p) => Some(*p),
        _ => None,
    })
}

#[test]
fn fake_output_and_ring_buffer() {
    let out = FakeAudioOutput::new();
    out.set_capacity_frames(10);
    let fmt = PcmFormat::default();
    assert!(out.start(fmt).is_ok());
    assert_eq!(out.bytes_free(), 10 * 4);
    let block = vec![0x11u8; 12 * 4];
    assert_eq!(out.write(&block), 10 * 4);
    assert_eq!(out.bytes_free(), 0);
    assert_eq!(out.write(&block[..4]), 0);
    out.advance_frames(4);
    assert_eq!(out.played_frames(), 4);
    assert_eq!(out.pending_frames(), 6);
    assert_eq!(out.played_data().len(), 4 * 4);
    out.pause();
    assert_eq!(out.bytes_free(), 0);
    out.advance_frames(100);
    assert_eq!(out.played_frames(), 4);
    out.resume();
    out.set_volume(0.25);
    assert_eq!(out.volume(), 0.25);
    out.set_volume(5.0);
    assert_eq!(out.volume(), 1.0);
    out.simulate_error("weg");
    assert!(out.has_error());
    assert_eq!(out.error_string(), "weg");
    assert!(!out.is_active());
    let starts = out.start_count();
    out.fail_next_start("geen apparaat");
    assert_eq!(out.start(fmt), Err("geen apparaat".to_string()));
    assert_eq!(out.start_count(), starts + 1);
    assert!(out.start(fmt).is_ok());

    let ring = PcmRingBuffer::new(8, 1);
    assert_eq!(ring.frames_free(), 8);
    let input = vec![0i16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11];
    assert_eq!(ring.write_frames(&input, 12), 8);
    assert_eq!(ring.frames_available(), 8);
    let mut out_buf = vec![0i16; 5];
    assert_eq!(ring.read_frames(&mut out_buf, 5), 5);
    assert_eq!(out_buf, vec![0, 1, 2, 3, 4]);
    assert_eq!(ring.write_frames(&input[8..], 4), 4);
    let mut rest = vec![0i16; 12];
    assert_eq!(ring.read_frames(&mut rest, 12), 7);
    assert_eq!(&rest[..7], &[5, 6, 7, 8, 9, 10, 11]);
    ring.set_finished(true);
    assert!(ring.is_finished());
    ring.clear();
    assert!(!ring.is_finished());
}

#[test]
fn decoder_wav_trim_and_seek() {
    let tmp = tempfile::tempdir().unwrap();
    let wav = tmp.path().join("tone.wav");
    write_file(&wav, &make_pcm_wav(0.6, 440.0, 44100, 1));
    let wav_s = wav.to_str().unwrap();
    let (dur, codec) = FfmpegDecoder::probe(wav_s).unwrap();
    assert!((dur - 0.6).abs() < 0.02, "dur {}", dur);
    assert!(codec.to_lowercase().contains("pcm"), "{}", codec);

    let mut dec = FfmpegDecoder::new();
    dec.open(wav_s, 0.1, Some(0.3), 1.0).unwrap();
    let mut pcm = vec![0i16; 4096 * 2];
    let mut total = 0i64;
    let mut peak = 0i16;
    loop {
        let got = dec.read_frames(&mut pcm);
        assert!(got >= 0, "{}", dec.last_error());
        if got == 0 {
            break;
        }
        total += got as i64;
        for i in 0..(got as usize * 2) {
            peak = peak.max(pcm[i].abs());
            if i % 2 == 1 {
                assert_eq!(pcm[i], pcm[i - 1]);
            }
        }
    }
    let expected = (0.2f64 * 44100.0).round() as i64;
    assert!((total - expected).abs() < 300, "{} vs {}", total, expected);
    assert!(peak > 5000);

    let mut dec2 = FfmpegDecoder::new();
    dec2.open(wav_s, 0.1, None, 1.0).unwrap();
    let mut total2 = 0i64;
    loop {
        let got = dec2.read_frames(&mut pcm);
        assert!(got >= 0);
        if got == 0 {
            break;
        }
        total2 += got as i64;
    }
    assert!((total2 as f64 - 0.5 * 44100.0).abs() < 500.0, "{}", total2);

    let mut dec3 = FfmpegDecoder::new();
    dec3.open(wav_s, 2.0, None, 1.0).unwrap();
    assert_eq!(dec3.read_frames(&mut pcm[..1024]), 0);

    let mut dec4 = FfmpegDecoder::new();
    assert!(dec4.open(wav_s, 0.3, Some(0.2), 1.0).is_err());
}

#[test]
fn decoder_speed_pitch() {
    let tmp = tempfile::tempdir().unwrap();
    let wav = tmp.path().join("tone.wav");
    write_file(&wav, &make_pcm_wav(0.8, 440.0, 44100, 1));
    let wav_s = wav.to_str().unwrap();
    let decode_stats = |speed: f64| -> (i64, f64, i16) {
        let mut dec = FfmpegDecoder::new();
        dec.open(wav_s, 0.0, Some(0.8), speed)
            .unwrap_or_else(|e| panic!("open failed: {}", e));
        let mut pcm = vec![0i16; 4096 * 2];
        let mut total = 0i64;
        let mut last_sign = 0i32;
        let mut crossings = 0i64;
        let mut peak = 0i16;
        loop {
            let got = dec.read_frames(&mut pcm);
            assert!(got >= 0);
            if got == 0 {
                break;
            }
            for i in 0..(got as usize) {
                let s = pcm[i * 2];
                peak = peak.max(s.abs());
                let sign = if s > 0 {
                    1
                } else if s < 0 {
                    -1
                } else {
                    0
                };
                if sign != 0 && last_sign != 0 && sign != last_sign {
                    crossings += 1;
                }
                if sign != 0 {
                    last_sign = sign;
                }
            }
            total += got as i64;
        }
        let zps = if total > 0 {
            crossings as f64 * 44100.0 / total as f64
        } else {
            0.0
        };
        (total, zps, peak)
    };
    let (f1, z1, _) = decode_stats(1.0);
    let (f15, z15, _) = decode_stats(1.5);
    let (f2, z2, _) = decode_stats(2.0);
    let (f25, z25, _) = decode_stats(2.5);
    assert!((z1 - 880.0).abs() < 60.0, "z1 {}", z1);
    assert!(
        (f15 as f64 - f1 as f64 / 1.5).abs() < f1 as f64 * 0.05,
        "{} vs {}",
        f15,
        f1 as f64 / 1.5
    );
    assert!((f2 as f64 - f1 as f64 / 2.0).abs() < f1 as f64 * 0.05);
    assert!((f25 as f64 - f1 as f64 / 2.5).abs() < f1 as f64 * 0.06);
    assert!((z15 - 880.0).abs() < 90.0, "z15 {}", z15);
    assert!((z2 - 880.0).abs() < 90.0, "z2 {}", z2);
}

#[test]
fn decoder_mp2_mp3() {
    if std::process::Command::new("ffmpeg")
        .arg("-version")
        .output()
        .is_err()
    {
        return;
    }
    let tmp = tempfile::tempdir().unwrap();
    let wav = tmp.path().join("src.wav");
    write_file(&wav, &make_pcm_wav(1.0, 440.0, 44100, 1));
    let mp3 = tmp.path().join("tone.mp3");
    let mp2 = tmp.path().join("tone.mp2");
    for (out, codec) in [(&mp3, "libmp3lame"), (&mp2, "mp2")] {
        let status = std::process::Command::new("ffmpeg")
            .args(["-hide_banner", "-loglevel", "error", "-y", "-i"])
            .arg(&wav)
            .args(["-c:a", codec, "-b:a", "96k"])
            .arg(out)
            .status()
            .unwrap();
        assert!(status.success());
    }
    for path in [&mp3, &mp2] {
        let ps = path.to_str().unwrap();
        FfmpegDecoder::check_playable(ps).unwrap_or_else(|e| panic!("{}: {}", ps, e));
        let (dur, _codec) = FfmpegDecoder::probe(ps).unwrap();
        assert!((dur - 1.0).abs() < 0.15, "{}: {}", ps, dur);
        let mut dec = FfmpegDecoder::new();
        dec.open(ps, 0.2, Some(0.6), 1.0).unwrap();
        let mut pcm = vec![0i16; 4096 * 2];
        let mut total = 0i64;
        let mut peak = 0i16;
        loop {
            let got = dec.read_frames(&mut pcm);
            assert!(got >= 0);
            if got == 0 {
                break;
            }
            total += got as i64;
            for i in 0..(got as usize * 2) {
                peak = peak.max(pcm[i].abs());
            }
        }
        let got_sec = total as f64 / 44100.0;
        assert!(
            (got_sec - 0.4).abs() < 0.08,
            "{}: {} s ({} frames)",
            ps,
            got_sec,
            total
        );
        assert!(peak > 3000, "{} peak {}", ps, peak);
        let mut fast = FfmpegDecoder::new();
        fast.open(ps, 0.1, Some(0.7), 1.5).unwrap();
        let mut fast_frames = 0i64;
        loop {
            let got = fast.read_frames(&mut pcm);
            assert!(got >= 0);
            if got == 0 {
                break;
            }
            fast_frames += got as i64;
        }
        let fast_sec = fast_frames as f64 / 44100.0;
        assert!((fast_sec - 0.4).abs() < 0.1, "{} fast: {} s", ps, fast_sec);
    }
}

#[test]
fn decoder_unsupported_and_invalid() {
    let tmp = tempfile::tempdir().unwrap();
    let sigtuna = tmp.path().join("old.wav");
    let mut sig = b"RIFF....WAVEfmt Sigtuna ADPCM2 data".to_vec();
    sig.resize(36, 0);
    write_file(&sigtuna, &sig);
    let ss = sigtuna.to_str().unwrap();
    assert!(!FfmpegDecoder::detect_unsupported_format(ss).is_empty());
    assert!(FfmpegDecoder::detect_unsupported_format(ss).contains("Sigtuna"));
    let err = FfmpegDecoder::check_playable(ss).unwrap_err();
    assert!(err.contains("Sigtuna") || err.contains("ADPCM2"));
    let mut dec = FfmpegDecoder::new();
    let err = dec.open(ss, 0.0, None, 1.0).unwrap_err();
    assert!(err.contains("Sigtuna") || err.contains("ADPCM2"));

    let garbage = tmp.path().join("garbage.mp3");
    write_file(&garbage, b"not audio at all");
    assert!(FfmpegDecoder::check_playable(garbage.to_str().unwrap()).is_err());
    assert!(dec.open(garbage.to_str().unwrap(), 0.0, None, 1.0).is_err());

    let id3only = tmp.path().join("id3only.mp3");
    write_file(&id3only, b"ID3\x03\x00\x00\x00\x00\x00\x00not audio");
    assert!(FfmpegDecoder::check_playable(id3only.to_str().unwrap()).is_err());

    let tmp2 = tempfile::tempdir().unwrap();
    let wav = tmp2.path().join("tone.wav");
    write_file(&wav, &make_pcm_wav(0.2, 440.0, 44100, 1));
    let ws = wav.to_str().unwrap();
    assert!(FfmpegDecoder::check_playable(ws).is_ok());
    assert!(dec.open(ws, 0.0, Some(0.2), 10.0).is_err());
    assert!(dec.open(ws, 0.0, Some(0.2), f64::NAN).is_err());
    assert!(dec.open(ws, 1e30, Some(1e30 + 1.0), 1.0).is_err());
    assert!(dec.open(ws, 0.0, Some(1e30), 1.0).is_err());
    assert!(dec.open(ws, f64::NAN, None, 1.0).is_err());
    if FfmpegDecoder::is_atempo_available() {
        dec.open(ws, 0.0, Some(0.2), 1.25).unwrap();
        assert!(dec.uses_speed_filter());
    }
}

fn session_with_fixture(tmp: &Path) -> (PlaybackSession, FakeAudioOutput, Arc<LoadedBook>) {
    let loaded = fixture_book(tmp, false);
    assert!(loaded.valid);
    let mut session = PlaybackSession::new();
    session.set_decoder_factory(|| Box::new(SyntheticDecoder::new()));
    let fake = FakeAudioOutput::new();
    fake.set_capacity_frames(4410);
    session.set_audio_output(Box::new(fake.clone()));
    session.set_book(loaded.clone());
    (session, fake, loaded)
}

#[test]
fn session_play_pause_seek_and_clock() {
    let tmp = tempfile::tempdir().unwrap();
    let (mut session, fake, loaded) = session_with_fixture(tmp.path());
    assert_eq!(session.state(), State::Stopped);
    assert!(session.has_playable_audio());
    assert!(!session.is_playing());
    assert_eq!(session.position().phrase_index, 0);
    let log = event_log(&mut session);

    session.play();
    assert_eq!(session.state(), State::Playing);
    assert!(count(&log, |e| matches!(e, SessionEvent::StateChanged(_))) >= 1);
    assert!(session.wait_for_buffered(4410, 3000));
    session.poll();
    assert!(fake.pending_frames() <= 4410);
    assert_eq!(session.position().phrase_index, 0);
    assert_eq!(session.position().offset_seconds, 0.0);

    advance(&mut session, &fake, 90, 20);
    assert_eq!(session.position().phrase_index, 0);
    assert_eq!(session.position().clip_index, 0);
    assert!(
        (session.position().offset_seconds - 0.09).abs() < 0.015,
        "{}",
        session.position().offset_seconds
    );
    assert!(
        (session.global_time() - 0.09).abs() < 0.02,
        "{}",
        session.global_time()
    );

    advance(&mut session, &fake, 160, 20);
    assert_eq!(session.position().phrase_index, 0);
    assert_eq!(session.position().clip_index, 1);
    assert!(
        (session.position().offset_seconds - 0.05).abs() < 0.025,
        "{}",
        session.position().offset_seconds
    );

    advance(&mut session, &fake, 200, 20);
    assert_eq!(session.position().phrase_index, 1);
    assert_eq!(session.position().clip_index, 0);
    assert!(
        (session.position().offset_seconds - 0.05).abs() < 0.025,
        "{}",
        session.position().offset_seconds
    );
    assert!(count(&log, |e| matches!(e, SessionEvent::PhraseChanged(_))) >= 2);
    assert!(count(&log, |e| matches!(e, SessionEvent::PositionChanged)) > 2);

    let before_pause = session.position().offset_seconds;
    session.pause();
    assert_eq!(session.state(), State::Paused);
    fake.advance_ms(500);
    session.poll();
    assert_eq!(session.state(), State::Paused);
    assert_eq!(session.position().offset_seconds, before_pause);
    advance(&mut session, &fake, 20, 20);
    assert_eq!(session.position().offset_seconds, before_pause);

    session.play();
    assert_eq!(session.state(), State::Playing);
    advance(&mut session, &fake, 100, 20);
    assert!(
        session.position().offset_seconds > before_pause + 0.06,
        "{} -> {}",
        before_pause,
        session.position().offset_seconds
    );
    assert!(session.position().offset_seconds < before_pause + 0.16);

    session.seek_to(&PlaybackPosition::new(2, 0, 0.1));
    assert!(session.is_playing());
    assert_eq!(session.position().phrase_index, 2);
    assert!((session.position().offset_seconds - 0.1).abs() < 0.001);
    assert!(session.wait_for_buffered(4410, 3000));
    advance(&mut session, &fake, 100, 20);
    assert_eq!(session.position().phrase_index, 2);
    assert!(
        (session.position().offset_seconds - 0.2).abs() < 0.03,
        "{}",
        session.position().offset_seconds
    );
    assert!(
        (session.global_time() - 0.9).abs() < 0.04,
        "{}",
        session.global_time()
    );

    session.pause();
    session.seek_to(&PlaybackPosition::new(3, 0, 0.05));
    assert_eq!(session.state(), State::Paused);
    assert_eq!(session.position().phrase_index, 3);
    session.play();
    assert!(session.is_playing());
    assert!(session.wait_for_buffered(4410, 3000));
    advance(&mut session, &fake, 100, 20);
    assert_eq!(session.position().phrase_index, 3);
    assert!(
        (session.position().offset_seconds - 0.15).abs() < 0.03,
        "{}",
        session.position().offset_seconds
    );

    session.stop();
    assert_eq!(session.state(), State::Stopped);
    session.seek_to_phrase(1);
    assert_eq!(session.position().phrase_index, 1);
    assert_eq!(session.state(), State::Stopped);
    session.step_phrase(1);
    assert_eq!(session.position().phrase_index, 2);
    session.step_phrase(-1);
    assert_eq!(session.position().phrase_index, 1);
    session.seek_to_time(0.75);
    assert_eq!(session.position().phrase_index, 2);
    assert!((session.position().offset_seconds - 0.05).abs() < 0.001);
    let _ = loaded;
}

#[test]
fn session_time_jump() {
    let tmp = tempfile::tempdir().unwrap();
    let (mut session, fake, loaded) = session_with_fixture(tmp.path());
    fake.set_capacity_frames(8820);
    let known_total = total_known_duration(&loaded.timeline.phrases);
    assert!((known_total - 1.3).abs() < 1e-3, "{}", known_total);
    assert!(session.total_time() >= known_total);
    session.seek_to_time(0.3);
    assert!((session.global_time() - 0.3).abs() < 1e-3);
    session.seek_by_time(0.3);
    assert!((session.global_time() - 0.6).abs() < 1e-3);
    session.seek_by_time(-0.5);
    assert!((session.global_time() - 0.1).abs() < 1e-3);
    session.seek_by_time(30.0);
    assert!((session.global_time() - known_total).abs() < 1e-3);
    assert_eq!(session.position().phrase_index, 3);
    session.seek_by_time(-300.0);
    assert_eq!(session.position().phrase_index, 0);
    assert_eq!(session.position().clip_index, 0);
    assert_eq!(session.position().offset_seconds, 0.0);
    assert_eq!(session.global_time(), 0.0);

    session.seek_to_time(0.2);
    session.play();
    assert!(session.is_playing());
    session.seek_by_time(0.55);
    assert!(session.is_playing());
    assert!((session.global_time() - 0.75).abs() < 1e-3);
    assert_eq!(session.position().phrase_index, 2);
    assert!((session.position().offset_seconds - 0.05).abs() < 1e-3);
    session.seek_by_time(0.0);
    assert!((session.global_time() - 0.75).abs() < 1e-3);
    session.stop();
    let mut empty = PlaybackSession::new();
    empty.seek_by_time(30.0);
    assert_eq!(empty.global_time(), 0.0);
}

#[test]
fn session_speed_and_volume() {
    let tmp = tempfile::tempdir().unwrap();
    let (mut session, fake, _) = session_with_fixture(tmp.path());
    fake.set_capacity_frames(8820);
    session.set_speed_available(true);
    let log = event_log(&mut session);
    session.play();
    assert!(session.wait_for_buffered(8820, 3000));
    advance(&mut session, &fake, 40, 20);
    let pos_at_1x = session.position().offset_seconds;
    assert!((pos_at_1x - 0.04).abs() < 0.025, "{}", pos_at_1x);

    session.set_speed(2.0);
    assert_eq!(session.speed(), 2.0);
    assert!(count(&log, |e| matches!(e, SessionEvent::SpeedChanged(_))) >= 1);
    assert!(session.is_playing());
    assert!(session.wait_for_buffered(4410, 3000));
    let pos_after_speed = session.position().offset_seconds;
    advance(&mut session, &fake, 50, 20);
    let delta = session.position().offset_seconds - pos_after_speed;
    assert!((delta - 0.1).abs() < 0.04, "delta {}", delta);
    assert_eq!(session.position().phrase_index, 0);

    session.set_speed(99.0);
    assert_eq!(session.speed(), 3.0);
    session.set_speed(0.1);
    assert_eq!(session.speed(), 0.5);
    session.set_speed(1.0);
    assert_eq!(session.speed(), 1.0);

    session.set_volume(0.4);
    assert_eq!(session.volume(), 0.4);
    assert!((fake.volume() - 0.4).abs() < 0.001);
    session.set_muted(true);
    assert_eq!(fake.volume(), 0.0);
    session.set_volume(0.9);
    assert_eq!(fake.volume(), 0.0);
    session.set_muted(false);
    assert!((fake.volume() - 0.9).abs() < 0.001);

    session.pause();
    session.set_speed(1.0);
    session.set_speed_available(false);
    assert!(!session.is_speed_available());
    let warn_before = count(&log, |e| matches!(e, SessionEvent::Warning(_)));
    session.set_speed(2.0);
    assert_eq!(session.speed(), 1.0);
    assert!(count(&log, |e| matches!(e, SessionEvent::Warning(_))) > warn_before);
    session.set_speed_available(true);
    assert!(session.is_speed_available());
    session.set_speed(2.0);
    assert_eq!(session.speed(), 2.0);
    session.set_speed_available(false);
    assert_eq!(session.speed(), 1.0);
}

#[test]
fn session_playback_lifecycle_events() {
    let tmp = tempfile::tempdir().unwrap();
    let (mut session, fake, _) = session_with_fixture(tmp.path());
    fake.set_capacity_frames(8820);
    let log = event_log(&mut session);
    assert_eq!(
        count(&log, |e| matches!(e, SessionEvent::PlaybackEvent(_))),
        0
    );
    session.play();
    assert_eq!(
        count(&log, |e| matches!(e, SessionEvent::PlaybackEvent(_))),
        1
    );
    assert_eq!(last_playback_event(&log), Some(PlaybackEvent::PlayStarted));
    assert!(session.wait_for_buffered(4410, 3000));
    advance(&mut session, &fake, 120, 20);
    session.pause();
    assert_eq!(
        count(&log, |e| matches!(e, SessionEvent::PlaybackEvent(_))),
        2
    );
    assert_eq!(last_playback_event(&log), Some(PlaybackEvent::Paused));
    assert!(session.position().offset_seconds > 0.05);
    session.pause();
    assert_eq!(
        count(&log, |e| matches!(e, SessionEvent::PlaybackEvent(_))),
        2
    );
    session.play();
    assert_eq!(
        count(&log, |e| matches!(e, SessionEvent::PlaybackEvent(_))),
        3
    );
    assert_eq!(last_playback_event(&log), Some(PlaybackEvent::PlayStarted));
    assert!(session.wait_for_buffered(4410, 3000));
    advance(&mut session, &fake, 100, 20);
    session.stop();
    assert_eq!(
        count(&log, |e| matches!(e, SessionEvent::PlaybackEvent(_))),
        4
    );
    assert_eq!(last_playback_event(&log), Some(PlaybackEvent::Stopped));
    session.stop();
    assert_eq!(
        count(&log, |e| matches!(e, SessionEvent::PlaybackEvent(_))),
        4
    );
}

#[test]
fn session_sleep_timers() {
    {
        let tmp = tempfile::tempdir().unwrap();
        let (mut session, fake, _) = session_with_fixture(tmp.path());
        fake.set_capacity_frames(8820);
        let log = event_log(&mut session);
        session.play();
        assert_eq!(last_playback_event(&log), Some(PlaybackEvent::PlayStarted));
        assert!(session.wait_for_buffered(4410, 3000));
        session.set_sleep_after_current_phrase(true);
        assert!(session.sleep_after_current_phrase());
        advance(&mut session, &fake, 500, 20);
        assert_eq!(session.state(), State::Paused);
        assert!(!session.sleep_after_current_phrase());
        assert_eq!(
            count(&log, |e| matches!(e, SessionEvent::SleepTimerTriggered)),
            1
        );
        assert_eq!(
            count(&log, |e| matches!(e, SessionEvent::PlaybackEvent(_))),
            2
        );
        assert_eq!(last_playback_event(&log), Some(PlaybackEvent::SleepTimer));
        assert!(session.position().phrase_index >= 1);
        advance(&mut session, &fake, 100, 20);
        assert_eq!(
            count(&log, |e| matches!(e, SessionEvent::SleepTimerTriggered)),
            1
        );
        assert_eq!(
            count(&log, |e| matches!(e, SessionEvent::PlaybackEvent(_))),
            2
        );
    }
    {
        let tmp = tempfile::tempdir().unwrap();
        let (mut session, fake, _) = session_with_fixture(tmp.path());
        fake.set_capacity_frames(8820);
        let log = event_log(&mut session);
        session.play();
        session.set_sleep_timer_milliseconds(60);
        assert!(session.sleep_timer_remaining_ms() > 0);
        for _ in 0..100 {
            if session.state() != State::Playing {
                break;
            }
            std::thread::sleep(Duration::from_millis(10));
            session.poll();
        }
        assert_eq!(session.state(), State::Paused);
        assert_eq!(
            count(&log, |e| matches!(e, SessionEvent::SleepTimerTriggered)),
            1
        );
        assert_eq!(session.sleep_timer_remaining_ms(), 0);
        assert_eq!(last_playback_event(&log), Some(PlaybackEvent::SleepTimer));
        session.play();
        assert_eq!(last_playback_event(&log), Some(PlaybackEvent::PlayStarted));
        session.set_sleep_timer_milliseconds(5000);
        session.pause();
        assert_eq!(last_playback_event(&log), Some(PlaybackEvent::Paused));
        std::thread::sleep(Duration::from_millis(50));
        session.poll();
        assert!(session.sleep_timer_remaining_ms() > 4000);
        session.cancel_sleep_timer();
        assert_eq!(session.sleep_timer_remaining_ms(), 0);
    }
}

#[test]
fn session_skip_broken_and_finish() {
    {
        let tmp = tempfile::tempdir().unwrap();
        let loaded = fixture_book(tmp.path(), true);
        assert!(!phrase_has_playable_audio(&loaded.phrases()[0]));
        assert!(phrase_has_playable_audio(&loaded.phrases()[1]));
        let mut session = PlaybackSession::new();
        session.set_decoder_factory(|| Box::new(SyntheticDecoder::new()));
        let fake = FakeAudioOutput::new();
        fake.set_capacity_frames(8820);
        session.set_audio_output(Box::new(fake.clone()));
        session.set_book(loaded);
        let log = event_log(&mut session);
        session.play();
        assert!(session.is_playing());
        assert!(count(&log, |e| matches!(e, SessionEvent::Warning(_))) >= 1);
        assert_eq!(session.position().phrase_index, 1);
        assert!(session.wait_for_buffered(4410, 3000));
        advance(&mut session, &fake, 100, 20);
        assert_eq!(session.position().phrase_index, 1);
        assert_eq!(session.skip_to_next_playable(), 2);
        for _ in 0..220 {
            if session.state() != State::Playing {
                break;
            }
            advance(&mut session, &fake, 20, 20);
        }
        assert_eq!(count(&log, |e| matches!(e, SessionEvent::Finished)), 1);
        assert_eq!(session.state(), State::Stopped);
    }
    {
        let tmp = tempfile::tempdir().unwrap();
        write_synthetic_book(tmp.path(), &SyntheticBookOptions::default());
        let mut loaded = daisy_core::load_book_package(tmp.path().to_str().unwrap(), "", true);
        assert!(loaded.valid);
        loaded.timeline.phrases[1].clips[0].source = "audio/fail-codec.wav".to_string();
        let mut session = PlaybackSession::new();
        session.set_decoder_factory(|| Box::new(SyntheticDecoder::new()));
        let fake = FakeAudioOutput::new();
        fake.set_capacity_frames(4410);
        session.set_audio_output(Box::new(fake.clone()));
        session.set_book(Arc::new(loaded));
        let log = event_log(&mut session);
        session.play();
        assert!(session.wait_for_buffered(4410, 3000));
        for _ in 0..100 {
            if count(&log, |e| matches!(e, SessionEvent::Warning(_))) > 0 {
                break;
            }
            session.poll();
            std::thread::sleep(Duration::from_millis(5));
        }
        assert!(count(&log, |e| matches!(e, SessionEvent::Warning(_))) > 0);
        assert!(log
            .lock()
            .unwrap()
            .iter()
            .any(|e| matches!(e, SessionEvent::Warning(m) if m.contains("niet-ondersteunde"))));
        let skipped = session.skip_to_next_playable();
        assert!(skipped >= 2, "skipped {}", skipped);
        assert_eq!(session.position().phrase_index, skipped);
    }
    {
        let tmp = tempfile::tempdir().unwrap();
        write_synthetic_book(
            tmp.path(),
            &SyntheticBookOptions {
                r#type: DtbType::TextNcc,
                ..Default::default()
            },
        );
        let loaded = Arc::new(daisy_core::load_book_package(
            tmp.path().to_str().unwrap(),
            "",
            true,
        ));
        assert!(loaded.valid);
        let mut session = PlaybackSession::new();
        session.set_book(loaded);
        assert!(!session.has_playable_audio());
        let log = event_log(&mut session);
        session.play();
        assert_eq!(session.state(), State::Stopped);
        let warnings: Vec<String> = log
            .lock()
            .unwrap()
            .iter()
            .filter_map(|e| match e {
                SessionEvent::Warning(m) => Some(m.clone()),
                _ => None,
            })
            .collect();
        assert_eq!(warnings.len(), 1);
        assert!(warnings[0].contains("alleen tekst"));
        session.seek_next_heading(1);
        assert_eq!(session.position().phrase_index, 1);
    }
}

#[test]
fn session_device_loss() {
    let tmp = tempfile::tempdir().unwrap();
    let loaded = fixture_book(tmp.path(), false);
    {
        let mut session = PlaybackSession::new();
        session.set_decoder_factory(|| Box::new(SyntheticDecoder::new()));
        let fake = FakeAudioOutput::new();
        fake.set_capacity_frames(4410);
        session.set_audio_output(Box::new(fake.clone()));
        session.set_book(loaded.clone());
        session.play();
        assert!(session.wait_for_buffered(4410, 3000));
        session.poll();
        fake.advance_ms(50);
        session.poll();
        assert!(session.is_playing());
        assert!(session.position().offset_seconds > 0.0);
        let log = event_log(&mut session);
        fake.simulate_error("apparaat losgekoppeld");
        session.set_output_factory(|| {
            let f = FakeAudioOutput::new();
            f.set_capacity_frames(4410);
            Some(Box::new(f))
        });
        session.poll();
        assert!(count(&log, |e| matches!(e, SessionEvent::Warning(_))) >= 1);
        assert_eq!(session.state(), State::Playing);
        assert!(session.position().offset_seconds > 0.0);
        session.stop();
    }
    {
        let mut session = PlaybackSession::new();
        session.set_decoder_factory(|| Box::new(SyntheticDecoder::new()));
        let fake = FakeAudioOutput::new();
        fake.set_capacity_frames(4410);
        session.set_audio_output(Box::new(fake.clone()));
        session.set_output_factory(|| None);
        session.set_book(loaded);
        session.play();
        assert!(session.wait_for_buffered(4410, 3000));
        let log = event_log(&mut session);
        fake.simulate_error("apparaat weg");
        session.poll();
        assert_eq!(session.state(), State::Paused);
        assert!(count(&log, |e| matches!(e, SessionEvent::Warning(_))) >= 2);
        assert!(session.last_warning().contains("niet beschikbaar"));
    }
}

#[test]
fn session_clock_anomalies_and_worker_exception() {
    {
        let tmp = tempfile::tempdir().unwrap();
        let loaded = fixture_book(tmp.path(), false);
        let mut session = PlaybackSession::new();
        session.set_decoder_factory(|| Box::new(SyntheticDecoder::new()));
        let fake = FakeAudioOutput::new();
        fake.set_capacity_frames(8820);
        session.set_audio_output(Box::new(fake.clone()));
        session.set_book(loaded);
        session.play();
        assert!(session.wait_for_buffered(4410, 3000));
        advance(&mut session, &fake, 150, 20);
        let before = session.global_time();
        assert!(before > 0.05);
        fake.advance_played_clock(44100 * 60);
        session.poll();
        assert_eq!(session.state(), State::Playing);
        assert!(
            session.global_time() < before + 0.2,
            "{}",
            session.global_time()
        );
        fake.advance_played_clock(-44100 * 120);
        session.poll();
        assert_eq!(session.state(), State::Playing);
        assert!(
            session.global_time() >= before - 0.01,
            "before={} now={}",
            before,
            session.global_time()
        );
        advance(&mut session, &fake, 60, 20);
        assert!(
            session.global_time() > before,
            "before={} now={} state={:?}",
            before,
            session.global_time(),
            session.state()
        );

        session.pause();
        let paused_at = session.global_time();
        fake.advance_played_clock(44100 * 30);
        session.play();
        assert_eq!(session.state(), State::Playing);
        session.poll();
        assert!(
            (session.global_time() - paused_at).abs() < 0.05,
            "{} vs {}",
            session.global_time(),
            paused_at
        );
    }
    {
        let tmp = tempfile::tempdir().unwrap();
        let loaded = fixture_book(tmp.path(), false);
        let mut session = PlaybackSession::new();
        session.set_decoder_factory(|| -> Box<dyn ClipDecoder> { panic!("decoder failure") });
        let fake = FakeAudioOutput::new();
        fake.set_capacity_frames(8820);
        session.set_audio_output(Box::new(fake));
        session.set_book(loaded);
        let log = event_log(&mut session);
        session.play();
        for _ in 0..200 {
            if session.state() != State::Playing {
                break;
            }
            std::thread::sleep(Duration::from_millis(5));
            session.poll();
        }
        assert_eq!(session.state(), State::Stopped);
        assert_eq!(count(&log, |e| matches!(e, SessionEvent::Finished)), 1);
        assert!(log
            .lock()
            .unwrap()
            .iter()
            .any(|e| matches!(e, SessionEvent::Warning(m) if m.contains("Onverwachte fout"))));
    }
}

#[test]
fn session_transient_output_errors_recover() {
    let tmp = tempfile::tempdir().unwrap();
    let loaded = fixture_book(tmp.path(), false);
    let mut session = PlaybackSession::new();
    session.set_decoder_factory(|| Box::new(SyntheticDecoder::new()));
    let initial = FakeAudioOutput::new();
    initial.set_capacity_frames(4410);
    session.set_audio_output(Box::new(initial.clone()));
    let created: Rc<RefCell<Vec<FakeAudioOutput>>> = Rc::new(RefCell::new(Vec::new()));
    let created_clone = created.clone();
    session.set_output_factory(move || {
        let f = FakeAudioOutput::new();
        f.set_capacity_frames(4410);
        created_clone.borrow_mut().push(f.clone());
        Some(Box::new(f))
    });
    session.set_book(loaded);
    session.play();
    assert!(session.wait_for_buffered(4410, 3000));
    session.poll();

    initial.simulate_error("weg 1");
    session.poll();
    assert_eq!(session.state(), State::Playing);
    assert_eq!(created.borrow().len(), 1);
    assert!(session.wait_for_buffered(4410, 3000));
    session.poll();

    created.borrow()[0].simulate_error("weg 2");
    session.poll();
    assert_eq!(session.state(), State::Playing);
    assert_eq!(created.borrow().len(), 2);
    assert!(session.wait_for_buffered(4410, 3000));
    session.poll();

    created.borrow()[1].simulate_error("weg 3");
    session.poll();
    assert_eq!(session.state(), State::Playing);
    assert_eq!(created.borrow().len(), 3);
    assert!(session.wait_for_buffered(4410, 3000));
    session.poll();

    created.borrow()[2].simulate_error("weg 4");
    session.poll();
    assert_eq!(session.state(), State::Paused);
    assert!(session.last_warning().contains("niet beschikbaar"));
}

#[test]
fn session_resume_and_speed_keep_remaining_clip() {
    let loaded = single_clip_book(2.0);
    {
        let mut session = PlaybackSession::new();
        session.set_decoder_factory(|| Box::new(SyntheticDecoder::new()));
        let fake = FakeAudioOutput::new();
        fake.set_capacity_frames(8820);
        session.set_audio_output(Box::new(fake.clone()));
        session.set_book(loaded.clone());
        session.seek_to(&PlaybackPosition::new(0, 0, 0.5));
        assert_eq!(session.position().offset_seconds, 0.5);
        let log = event_log(&mut session);
        session.play();
        assert!(session.wait_for_buffered(4410, 3000));
        advance(&mut session, &fake, 1200, 20);
        assert_eq!(session.state(), State::Playing);
        assert!(session.global_time() > 1.5, "{}", session.global_time());
        for _ in 0..200 {
            if session.state() != State::Playing {
                break;
            }
            advance(&mut session, &fake, 20, 20);
        }
        assert_eq!(session.state(), State::Stopped);
        assert_eq!(count(&log, |e| matches!(e, SessionEvent::Finished)), 1);
        assert!(session.global_time() >= 1.9, "{}", session.global_time());
    }
    {
        let mut session = PlaybackSession::new();
        session.set_decoder_factory(|| Box::new(SyntheticDecoder::new()));
        let fake = FakeAudioOutput::new();
        fake.set_capacity_frames(8820);
        session.set_audio_output(Box::new(fake.clone()));
        session.set_book(loaded);
        session.play();
        assert!(session.wait_for_buffered(4410, 3000));
        advance(&mut session, &fake, 1000, 20);
        assert!(session.global_time() > 0.8, "{}", session.global_time());
        session.set_speed(2.0);
        assert_eq!(session.speed(), 2.0);
        assert!(session.is_playing());
        assert!(session.wait_for_buffered(4410, 3000));
        advance(&mut session, &fake, 300, 20);
        assert_eq!(session.state(), State::Playing);
        assert!(session.global_time() < 1.95, "{}", session.global_time());
        assert!(session.global_time() > 1.2, "{}", session.global_time());
    }
}
