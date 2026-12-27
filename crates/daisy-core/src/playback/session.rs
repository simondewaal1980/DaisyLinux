use crate::audio::decoder::{ClipDecoder, FfmpegDecoder};
use crate::audio::output::{AudioOutput, PcmFormat};
use crate::book_loader::LoadedBook;
use crate::models::PlaybackPosition;
use crate::planner::*;
use std::collections::{HashSet, VecDeque};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Condvar, Mutex};
use std::thread::JoinHandle;
use std::time::{Duration, Instant};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum State {
    Stopped,
    Playing,
    Paused,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PlaybackEvent {
    PlayStarted,
    Paused,
    Stopped,
    SleepTimer,
    Finished,
}

#[derive(Debug, Clone)]
pub enum SessionEvent {
    StateChanged(State),
    PhraseChanged(i32),
    PositionChanged,
    Warning(String),
    Finished,
    SleepTimerTriggered,
    PlaybackEvent(PlaybackEvent),
    SpeedChanged(f64),
    VolumeChanged(f64),
    MutedChanged(bool),
}

pub type DecoderFactory = Arc<dyn Fn() -> Box<dyn ClipDecoder> + Send + Sync>;
pub type OutputFactory = Arc<dyn Fn() -> Option<Box<dyn AudioOutput>>>;

struct PcmChunk {
    data: Vec<u8>,
    frames: usize,
    phrase_index: i32,
    clip_index: i32,
    source_start: f64,
    speed: f64,
}

struct WorkerEvent {
    phrase_index: i32,
    clip_index: i32,
    message: String,
}

struct WorkerSharedInner {
    queue: VecDeque<PcmChunk>,
    queued_frames: usize,
    limit_frames: usize,
    finished: bool,
    events: VecDeque<WorkerEvent>,
}

struct WorkerShared {
    inner: Mutex<WorkerSharedInner>,
    cv_space: Condvar,
    cv_data: Condvar,
}

impl WorkerShared {
    fn new() -> Self {
        Self {
            inner: Mutex::new(WorkerSharedInner {
                queue: VecDeque::new(),
                queued_frames: 0,
                limit_frames: 44100 * 2,
                finished: false,
                events: VecDeque::new(),
            }),
            cv_space: Condvar::new(),
            cv_data: Condvar::new(),
        }
    }
    fn lock(&self) -> std::sync::MutexGuard<'_, WorkerSharedInner> {
        self.inner.lock().unwrap_or_else(|e| e.into_inner())
    }
}

struct RenderLogEntry {
    output_frame: u64,
    phrase_index: i32,
    clip_index: i32,
    source_start: f64,
    speed: f64,
}

struct PendingChunk {
    chunk: PcmChunk,
    offset_frames: usize,
}

fn clip_key(phrase_index: i32, clip_index: i32) -> u64 {
    ((phrase_index as u32 as u64) << 32) | (clip_index as u32 as u64)
}

fn worker_main(
    shared: Arc<WorkerShared>,
    cancel: Arc<AtomicBool>,
    book: Option<Arc<LoadedBook>>,
    start: PlaybackPosition,
    speed: f64,
    decoder_factory: Option<DecoderFactory>,
) {
    let push_event =
        |shared: &WorkerShared, phrase_index: i32, clip_index: i32, message: String| {
            let mut inner = shared.lock();
            inner.events.push_back(WorkerEvent {
                phrase_index,
                clip_index,
                message,
            });
            drop(inner);
            shared.cv_data.notify_all();
        };

    let result = catch_unwind(AssertUnwindSafe(|| {
        let Some(book) = book else {
            return;
        };
        if start.phrase_index < 0 || start.phrase_index as usize >= book.timeline.phrases.len() {
            return;
        }
        let phrases = &book.timeline.phrases;
        let mut stopping = false;
        for pi in (start.phrase_index as usize)..phrases.len() {
            if stopping || cancel.load(Ordering::SeqCst) {
                break;
            }
            let phrase = &phrases[pi];
            let first_clip = if pi == start.phrase_index as usize {
                start.clip_index.max(0) as usize
            } else {
                0
            };
            for ci in first_clip..phrase.clips.len() {
                if cancel.load(Ordering::SeqCst) {
                    break;
                }
                let clip = &phrase.clips[ci];
                if !clip.playable {
                    if !clip.error.is_empty() {
                        push_event(&shared, pi as i32, ci as i32, clip.error.clone());
                    }
                    continue;
                }
                let clip_offset = if pi == start.phrase_index as usize
                    && ci == start.clip_index.max(0) as usize
                {
                    start.offset_seconds.max(0.0)
                } else {
                    0.0
                };
                if let Some(end) = clip.end {
                    if clip.begin + clip_offset >= end - 1e-6 {
                        continue;
                    }
                }
                let mut decoder: Box<dyn ClipDecoder> = match &decoder_factory {
                    Some(f) => f(),
                    None => Box::new(FfmpegDecoder::new()),
                };
                let abs_path = std::path::Path::new(&book.root_path).join(&clip.source);
                let abs_str = abs_path.to_string_lossy().to_string();
                if let Err(err) = decoder.open(&abs_str, clip.begin + clip_offset, clip.end, speed)
                {
                    let msg = if err.is_empty() {
                        format!("audiobestand kon niet worden geopend: {}", clip.source)
                    } else {
                        err
                    };
                    push_event(&shared, pi as i32, ci as i32, msg);
                    continue;
                }
                let mut source_offset = clip_offset;
                let clip_end_offset = clip.end.map(|e| (e - clip.begin).max(0.0)).unwrap_or(-1.0);
                let mut pcm = vec![0i16; 4096 * 2];
                loop {
                    if cancel.load(Ordering::SeqCst) {
                        break;
                    }
                    let got = decoder.read_frames(&mut pcm);
                    if got < 0 {
                        let msg = decoder.last_error();
                        let msg = if msg.is_empty() {
                            format!("decodeerfout in {}", clip.source)
                        } else {
                            msg
                        };
                        push_event(&shared, pi as i32, ci as i32, msg);
                        break;
                    }
                    if got == 0 {
                        break;
                    }
                    let frames = got as usize;
                    let mut bytes = Vec::with_capacity(frames * 4);
                    for &s in &pcm[..frames * 2] {
                        bytes.extend_from_slice(&s.to_le_bytes());
                    }
                    let chunk = PcmChunk {
                        data: bytes,
                        frames,
                        phrase_index: pi as i32,
                        clip_index: ci as i32,
                        source_start: source_offset,
                        speed,
                    };
                    // push chunk with backpressure
                    let pushed = {
                        let mut inner = shared.lock();
                        while !cancel.load(Ordering::SeqCst)
                            && inner.queued_frames >= inner.limit_frames
                        {
                            inner = shared
                                .cv_space
                                .wait(inner)
                                .unwrap_or_else(|e| e.into_inner());
                        }
                        if cancel.load(Ordering::SeqCst) {
                            false
                        } else {
                            inner.queued_frames += chunk.frames;
                            inner.queue.push_back(chunk);
                            drop(inner);
                            shared.cv_data.notify_all();
                            true
                        }
                    };
                    if !pushed {
                        stopping = true;
                        break;
                    }
                    source_offset += frames as f64 / FfmpegDecoder::SAMPLE_RATE as f64 * speed;
                    if clip_end_offset >= 0.0 && source_offset >= clip_end_offset - 1e-6 {
                        break;
                    }
                }
                if stopping {
                    break;
                }
            }
        }
    }));
    if let Err(payload) = result {
        let detail = if let Some(s) = payload.downcast_ref::<&str>() {
            (*s).to_string()
        } else if let Some(s) = payload.downcast_ref::<String>() {
            s.clone()
        } else {
            "onbekende fout".to_string()
        };
        push_event(
            &shared,
            -1,
            -1,
            format!("Onverwachte fout bij het decoderen van audio: {}", detail),
        );
    }
    let mut inner = shared.lock();
    inner.finished = true;
    drop(inner);
    shared.cv_data.notify_all();
    shared.cv_space.notify_all();
}

pub struct PlaybackSession {
    book: Option<Arc<LoadedBook>>,
    decoder_factory: Option<DecoderFactory>,
    output_factory: Option<OutputFactory>,
    output: Option<Box<dyn AudioOutput>>,
    state: State,
    current: PlaybackPosition,
    epoch_anchor: PlaybackPosition,
    last_reported_phrase: i32,
    shared: Option<Arc<WorkerShared>>,
    cancel: Option<Arc<AtomicBool>>,
    worker: Option<JoinHandle<()>>,
    pending: Option<PendingChunk>,
    log: VecDeque<RenderLogEntry>,
    frames_written: u64,
    played_offset: i64,
    pause_played_frames: i64,
    last_played: i64,
    epoch_active: bool,
    finish_emitted: bool,
    recovery_attempts: i32,
    last_recovery_clock: Instant,
    failed_clips: HashSet<u64>,
    last_warning: String,
    speed: f64,
    speed_available: bool,
    volume: f64,
    muted: bool,
    sleep_timer_active: bool,
    sleep_remaining_ms: i64,
    sleep_after_phrase: bool,
    last_poll_clock: Instant,
    listeners: Vec<Box<dyn Fn(&SessionEvent)>>,
}

impl Default for PlaybackSession {
    fn default() -> Self {
        Self::new()
    }
}

impl PlaybackSession {
    pub fn new() -> Self {
        Self {
            book: None,
            decoder_factory: None,
            output_factory: None,
            output: None,
            state: State::Stopped,
            current: PlaybackPosition::default(),
            epoch_anchor: PlaybackPosition::default(),
            last_reported_phrase: -1,
            shared: None,
            cancel: None,
            worker: None,
            pending: None,
            log: VecDeque::new(),
            frames_written: 0,
            played_offset: 0,
            pause_played_frames: -1,
            last_played: 0,
            epoch_active: false,
            finish_emitted: false,
            recovery_attempts: 0,
            last_recovery_clock: Instant::now(),
            failed_clips: HashSet::new(),
            last_warning: String::new(),
            speed: 1.0,
            speed_available: FfmpegDecoder::is_atempo_available(),
            volume: 1.0,
            muted: false,
            sleep_timer_active: false,
            sleep_remaining_ms: 0,
            sleep_after_phrase: false,
            last_poll_clock: Instant::now(),
            listeners: Vec::new(),
        }
    }

    pub fn add_listener<F: Fn(&SessionEvent) + 'static>(&mut self, f: F) {
        self.listeners.push(Box::new(f));
    }

    fn emit(&self, event: SessionEvent) {
        for l in &self.listeners {
            l(&event);
        }
    }

    fn emit_warning(&mut self, msg: impl Into<String>) {
        let msg = msg.into();
        self.last_warning = msg.clone();
        self.emit(SessionEvent::Warning(msg));
    }

    pub fn set_book(&mut self, book: Arc<LoadedBook>) {
        self.stop_worker_and_output(true);
        self.book = Some(book);
        self.failed_clips.clear();
        self.state = State::Stopped;
        self.finish_emitted = false;
        self.recovery_attempts = 0;
        self.sleep_timer_active = false;
        self.sleep_remaining_ms = 0;
        self.sleep_after_phrase = false;
        self.last_reported_phrase = -1;
        let mut p = PlaybackPosition::default();
        if let Some(b) = &self.book {
            if !b.timeline.phrases.is_empty() {
                let mut first = first_navigable_phrase(&b.timeline.phrases);
                if first < 0 {
                    first = 0;
                }
                p = start_position_for_phrase(&b.timeline.phrases, first);
            }
        }
        self.current = p.clone();
        self.epoch_anchor = p;
        self.emit(SessionEvent::PositionChanged);
        self.emit(SessionEvent::StateChanged(self.state));
    }

    pub fn book(&self) -> Option<Arc<LoadedBook>> {
        self.book.clone()
    }

    pub fn set_decoder_factory<F>(&mut self, factory: F)
    where
        F: Fn() -> Box<dyn ClipDecoder> + Send + Sync + 'static,
    {
        self.decoder_factory = Some(Arc::new(factory));
    }

    pub fn set_output_factory<F>(&mut self, factory: F)
    where
        F: Fn() -> Option<Box<dyn AudioOutput>> + 'static,
    {
        self.output_factory = Some(Arc::new(factory));
    }

    pub fn set_audio_output(&mut self, output: Box<dyn AudioOutput>) {
        if let Some(old) = &self.output {
            old.stop();
        }
        self.output = Some(output);
    }

    pub fn state(&self) -> State {
        self.state
    }
    pub fn is_playing(&self) -> bool {
        self.state == State::Playing
    }

    fn phrase_has_usable_audio(&self, phrase_index: i32) -> bool {
        let Some(book) = &self.book else {
            return false;
        };
        if phrase_index < 0 || phrase_index as usize >= book.timeline.phrases.len() {
            return false;
        }
        let p = &book.timeline.phrases[phrase_index as usize];
        p.clips.iter().enumerate().any(|(ci, c)| {
            c.playable
                && !self
                    .failed_clips
                    .contains(&clip_key(phrase_index, ci as i32))
        })
    }

    fn next_usable_playable_phrase(&self, from_phrase: i32, direction: i32) -> i32 {
        let Some(book) = &self.book else {
            return -1;
        };
        if direction == 0 {
            return -1;
        }
        let step = if direction > 0 { 1 } else { -1 };
        let n = book.timeline.phrases.len() as i32;
        let mut i = from_phrase + step;
        while i >= 0 && i < n {
            if self.phrase_has_usable_audio(i) {
                return i;
            }
            i += step;
        }
        -1
    }

    pub fn has_playable_audio(&self) -> bool {
        let Some(book) = &self.book else {
            return false;
        };
        (0..book.timeline.phrases.len() as i32).any(|i| self.phrase_has_usable_audio(i))
    }

    fn effective_volume(&self) -> f64 {
        if self.muted {
            0.0
        } else {
            self.volume
        }
    }

    fn clear_worker(&mut self) {
        if let Some(cancel) = &self.cancel {
            cancel.store(true, Ordering::SeqCst);
        }
        if let Some(shared) = &self.shared {
            {
                let mut inner = shared.lock();
                inner.queue.clear();
                inner.queued_frames = 0;
            }
            shared.cv_space.notify_all();
            shared.cv_data.notify_all();
        }
        if let Some(handle) = self.worker.take() {
            let _ = handle.join();
        }
        self.cancel = None;
        self.shared = None;
    }

    fn clear_buffered(&mut self) {
        self.pending = None;
        self.log.clear();
        self.frames_written = 0;
        self.played_offset = 0;
        self.pause_played_frames = -1;
        self.last_played = 0;
    }

    fn stop_output(&mut self) {
        if let Some(o) = &self.output {
            o.stop();
        }
    }

    fn ensure_output(&mut self) -> Result<(), String> {
        if self.output.is_some() {
            return Ok(());
        }
        if let Some(factory) = &self.output_factory {
            self.output = factory();
        } else {
            self.output = Some(Box::new(crate::audio::cpal_output::CpalAudioOutput::new()));
        }
        if self.output.is_none() {
            return Err("geen audio-uitgang beschikbaar".to_string());
        }
        Ok(())
    }

    fn start_worker(&mut self, pos: PlaybackPosition) {
        self.clear_worker();
        let shared = Arc::new(WorkerShared::new());
        let cancel = Arc::new(AtomicBool::new(false));
        self.shared = Some(shared.clone());
        self.cancel = Some(cancel.clone());
        let book = self.book.clone();
        let speed = self.speed;
        let factory = self.decoder_factory.clone();
        self.worker = Some(std::thread::spawn(move || {
            worker_main(shared, cancel, book, pos, speed, factory);
        }));
    }

    fn start_epoch(&mut self, pos: PlaybackPosition) -> bool {
        self.clear_worker();
        self.clear_buffered();
        self.epoch_active = false;
        if let Err(err) = self.ensure_output() {
            self.emit_warning(format!("Audio-uitgang niet beschikbaar: {}", err));
            return false;
        }
        let effective = self.effective_volume();
        if let Some(o) = &self.output {
            o.set_volume(effective);
        }
        let start_res = self.output.as_ref().unwrap().start(PcmFormat::default());
        if let Err(err) = start_res {
            self.emit_warning(format!("Audio-uitgang kon niet worden gestart: {}", err));
            return false;
        }
        self.epoch_anchor = pos.clone();
        self.current = pos.clone();
        self.last_reported_phrase = pos.phrase_index;
        self.finish_emitted = false;
        self.epoch_active = true;
        self.start_worker(pos.clone());
        self.last_poll_clock = Instant::now();
        self.emit(SessionEvent::PhraseChanged(pos.phrase_index));
        self.emit(SessionEvent::PositionChanged);
        true
    }

    fn drain_events(&mut self) {
        let events: Vec<WorkerEvent> = {
            let Some(shared) = &self.shared else {
                return;
            };
            let mut inner = shared.lock();
            inner.events.drain(..).collect()
        };
        for ev in events {
            if ev.phrase_index >= 0 && ev.clip_index >= 0 {
                self.failed_clips
                    .insert(clip_key(ev.phrase_index, ev.clip_index));
            }
            self.emit_warning(ev.message);
        }
    }

    fn normalize_start_for_playback(&mut self, pos: &mut PlaybackPosition) -> bool {
        let Some(book) = &self.book else {
            return false;
        };
        if book.timeline.phrases.is_empty() {
            return false;
        }
        let len = book.timeline.phrases.len() as i32;
        if pos.phrase_index < 0 || pos.phrase_index >= len {
            let mut first = -1;
            for i in 0..len {
                if self.phrase_has_usable_audio(i) {
                    first = i;
                    break;
                }
            }
            if first < 0 {
                return false;
            }
            *pos = start_position_for_phrase(&book.timeline.phrases, first);
        }
        if !self.phrase_has_usable_audio(pos.phrase_index) {
            let next = self.next_usable_playable_phrase(pos.phrase_index, 1);
            if next >= 0 {
                *pos = start_position_for_phrase(&book.timeline.phrases, next);
                self.emit_warning(
                    "Deze passage bevat geen afspeelbare audio; verder bij de volgende passage.",
                );
                return true;
            }
            return false;
        }
        let clip_count = book.timeline.phrases[pos.phrase_index as usize].clips.len() as i32;
        if pos.clip_index < 0 || pos.clip_index >= clip_count {
            pos.clip_index = 0;
        }
        let usable_clip = |this: &Self, ci: i32| -> bool {
            if ci < 0 || ci >= clip_count {
                return false;
            }
            let Some(book) = &this.book else {
                return false;
            };
            let p = &book.timeline.phrases[pos.phrase_index as usize];
            let c = &p.clips[ci as usize];
            c.playable && !this.failed_clips.contains(&clip_key(pos.phrase_index, ci))
        };
        if !usable_clip(self, pos.clip_index) {
            let mut found = false;
            for ci in (pos.clip_index + 1)..clip_count {
                if usable_clip(self, ci) {
                    pos.clip_index = ci;
                    pos.offset_seconds = 0.0;
                    found = true;
                    break;
                }
            }
            if !found {
                for ci in 0..clip_count {
                    if usable_clip(self, ci) {
                        pos.clip_index = ci;
                        pos.offset_seconds = 0.0;
                        found = true;
                        break;
                    }
                }
            }
            if !found {
                return false;
            }
        }
        pos.offset_seconds = pos.offset_seconds.max(0.0);
        true
    }

    fn stop_worker_and_output(&mut self, also_stop_output: bool) {
        self.clear_worker();
        if also_stop_output {
            self.stop_output();
        }
        self.clear_buffered();
        self.epoch_active = false;
    }

    fn pause_playback(&mut self, sleep_timer: bool) {
        if self.state != State::Playing {
            return;
        }
        if !sleep_timer {
            self.poll();
            if self.state != State::Playing {
                return;
            }
        }
        if let Some(o) = &self.output {
            self.pause_played_frames = o.played_frames();
            o.pause();
        }
        self.state = State::Paused;
        self.last_poll_clock = Instant::now();
        self.emit(SessionEvent::StateChanged(self.state));
        self.emit(SessionEvent::PositionChanged);
        if sleep_timer {
            self.emit(SessionEvent::SleepTimerTriggered);
            self.emit(SessionEvent::PlaybackEvent(PlaybackEvent::SleepTimer));
        } else {
            self.emit(SessionEvent::PlaybackEvent(PlaybackEvent::Paused));
        }
    }

    fn update_clock(&mut self) {
        if self.output.is_none() || !self.epoch_active {
            return;
        }
        let raw_played = self.output.as_ref().unwrap().played_frames();
        let mut effective = raw_played - self.played_offset;
        let max_played = self.frames_written as i64;
        if effective > max_played || effective < self.last_played {
            self.played_offset = raw_played - self.last_played;
            effective = self.last_played;
        }
        let played = effective.clamp(0, max_played);
        self.last_played = played;
        let mut np = self.epoch_anchor.clone();
        if !self.log.is_empty() {
            while self.log.len() > 1 && self.log[1].output_frame as i64 <= played {
                self.log.pop_front();
            }
            let e = self.log.front().unwrap();
            if played >= e.output_frame as i64 {
                np.phrase_index = e.phrase_index;
                np.clip_index = e.clip_index;
                np.offset_seconds = e.source_start
                    + (played - e.output_frame as i64) as f64 / FfmpegDecoder::SAMPLE_RATE as f64
                        * e.speed;
                np.offset_seconds = np.offset_seconds.max(0.0);
                if let Some(book) = &self.book {
                    if np.phrase_index >= 0
                        && (np.phrase_index as usize) < book.timeline.phrases.len()
                    {
                        let p = &book.timeline.phrases[np.phrase_index as usize];
                        if np.clip_index >= 0 && (np.clip_index as usize) < p.clips.len() {
                            let d = known_clip_duration(&p.clips[np.clip_index as usize]);
                            if d > 0.0 {
                                np.offset_seconds = np.offset_seconds.min(d);
                            }
                        }
                    }
                }
            }
        }
        let phrase_changed = np.phrase_index != self.last_reported_phrase;
        let pos_changed = phrase_changed
            || np.clip_index != self.current.clip_index
            || (np.offset_seconds - self.current.offset_seconds).abs() > 1e-4;
        self.current = np;
        if phrase_changed {
            self.last_reported_phrase = self.current.phrase_index;
            self.emit(SessionEvent::PhraseChanged(self.current.phrase_index));
            if self.sleep_after_phrase && self.state == State::Playing {
                self.sleep_after_phrase = false;
                self.pause_playback(true);
                return;
            }
        }
        if pos_changed {
            self.emit(SessionEvent::PositionChanged);
        }
    }

    fn handle_output_error(&mut self) {
        let msg = match &self.output {
            Some(o) if !o.error_string().is_empty() => o.error_string(),
            _ => "onbekende audiofout".to_string(),
        };
        let resume_pos = self.current.clone();
        self.stop_worker_and_output(false);
        if let Some(old) = &self.output {
            old.stop();
        }
        self.output = None;
        let Some(book) = &self.book else {
            return;
        };
        if book.timeline.phrases.is_empty() {
            return;
        }
        let now = Instant::now();
        if self.recovery_attempts > 0
            && now.duration_since(self.last_recovery_clock).as_secs() >= 10
        {
            self.recovery_attempts = 0;
        }
        if self.recovery_attempts < 3 {
            self.recovery_attempts += 1;
            self.last_recovery_clock = now;
            self.emit_warning(format!(
                "Audio-uitgang viel weg ({}); opnieuw proberen...",
                msg
            ));
            if self.ensure_output().is_ok() {
                let mut p = resume_pos;
                if self.normalize_start_for_playback(&mut p) {
                    let was_paused = self.state == State::Paused;
                    if self.start_epoch(p) {
                        if was_paused {
                            if let Some(o) = &self.output {
                                o.pause();
                            }
                            self.state = State::Paused;
                            self.last_poll_clock = Instant::now();
                            self.emit(SessionEvent::StateChanged(self.state));
                        }
                        return;
                    }
                }
            }
        }
        self.epoch_active = false;
        self.state = State::Paused;
        self.last_poll_clock = Instant::now();
        self.emit_warning(format!("Audio-uitgang niet beschikbaar: {}", msg));
        self.emit(SessionEvent::StateChanged(self.state));
        self.emit(SessionEvent::PlaybackEvent(PlaybackEvent::Paused));
    }

    fn worker_is_finished_and_drained(&self) -> bool {
        let Some(shared) = &self.shared else {
            return false;
        };
        let inner = shared.lock();
        inner.finished && inner.queue.is_empty() && inner.events.is_empty()
    }

    fn finish_playback(&mut self) {
        if self.finish_emitted {
            return;
        }
        self.finish_emitted = true;
        self.drain_events();
        self.clear_worker();
        self.stop_output();
        self.clear_buffered();
        self.epoch_active = false;
        self.state = State::Stopped;
        self.last_poll_clock = Instant::now();
        self.emit(SessionEvent::StateChanged(self.state));
        self.emit(SessionEvent::PositionChanged);
        self.emit(SessionEvent::PlaybackEvent(PlaybackEvent::Finished));
        self.emit(SessionEvent::Finished);
    }

    fn check_completion(&mut self) {
        if self.shared.is_none() {
            return;
        }
        if self.pending.is_some() {
            return;
        }
        if !self.worker_is_finished_and_drained() {
            return;
        }
        self.drain_events();
        let raw_played = self.output.as_ref().map(|o| o.played_frames()).unwrap_or(0);
        let played = (raw_played - self.played_offset).max(0);
        if self.frames_written == 0 || played >= self.frames_written as i64 {
            self.finish_playback();
        }
    }

    fn check_sleep_timer(&mut self) {
        let now = Instant::now();
        let elapsed_ms = now.duration_since(self.last_poll_clock).as_millis() as i64;
        self.last_poll_clock = now;
        if !self.sleep_timer_active {
            return;
        }
        self.sleep_remaining_ms -= elapsed_ms.max(0);
        if self.sleep_remaining_ms <= 0 {
            self.sleep_timer_active = false;
            self.sleep_remaining_ms = 0;
            self.pause_playback(true);
        }
    }

    pub fn play(&mut self) {
        let has_book = self
            .book
            .as_ref()
            .map(|b| !b.timeline.phrases.is_empty())
            .unwrap_or(false);
        if !has_book {
            self.emit_warning("Er is geen boek geopend om af te spelen.");
            return;
        }
        if self.state == State::Playing {
            return;
        }
        if self.state == State::Paused && self.epoch_active && self.output.is_some() {
            let before = self.output.as_ref().unwrap().played_frames();
            if self.pause_played_frames >= 0 && before > self.pause_played_frames {
                self.played_offset += before - self.pause_played_frames;
            }
            self.output.as_ref().unwrap().resume();
            let after = self.output.as_ref().unwrap().played_frames();
            if after > before {
                self.played_offset += after - before;
            }
            self.pause_played_frames = -1;
            self.state = State::Playing;
            self.last_poll_clock = Instant::now();
            self.recovery_attempts = 0;
            self.emit(SessionEvent::StateChanged(self.state));
            self.emit(SessionEvent::PlaybackEvent(PlaybackEvent::PlayStarted));
            self.poll();
            return;
        }
        if !self.has_playable_audio() {
            self.emit_warning("Dit boek bevat alleen tekst; er is geen audio om af te spelen.");
            return;
        }
        let mut start = self.current.clone();
        if !self.normalize_start_for_playback(&mut start) {
            return;
        }
        self.state = State::Playing;
        self.recovery_attempts = 0;
        if !self.start_epoch(start) {
            self.state = State::Stopped;
            self.emit(SessionEvent::StateChanged(self.state));
            return;
        }
        self.emit(SessionEvent::StateChanged(self.state));
        self.emit(SessionEvent::PlaybackEvent(PlaybackEvent::PlayStarted));
        self.poll();
    }

    pub fn pause(&mut self) {
        self.pause_playback(false);
    }

    pub fn toggle_play_pause(&mut self) {
        if self.state == State::Playing {
            self.pause();
        } else {
            self.play();
        }
    }

    pub fn stop(&mut self) {
        let was_active = self.state != State::Stopped;
        if self.state == State::Playing {
            self.poll();
        }
        if was_active && self.state == State::Stopped {
            return;
        }
        self.stop_worker_and_output(true);
        self.state = State::Stopped;
        self.finish_emitted = false;
        self.emit(SessionEvent::StateChanged(self.state));
        self.emit(SessionEvent::PositionChanged);
        if was_active {
            self.emit(SessionEvent::PlaybackEvent(PlaybackEvent::Stopped));
        }
    }

    pub fn seek_to(&mut self, pos: &PlaybackPosition) {
        let Some(book) = self.book.clone() else {
            return;
        };
        if book.timeline.phrases.is_empty() || !pos.offset_seconds.is_finite() {
            return;
        }
        let phrases = &book.timeline.phrases;
        let mut target = pos.clone();
        target.phrase_index = target.phrase_index.clamp(0, phrases.len() as i32 - 1);
        let p = &phrases[target.phrase_index as usize];
        if target.clip_index < 0 || target.clip_index as usize >= p.clips.len() {
            target.clip_index = 0;
        }
        target.offset_seconds = target.offset_seconds.max(0.0);
        let prev = self.state;
        let has_audio = phrase_has_playable_audio(p);
        if prev == State::Playing {
            if !has_audio || !self.has_playable_audio() {
                self.stop_worker_and_output(true);
                self.current = target.clone();
                self.epoch_anchor = target.clone();
                self.last_reported_phrase = target.phrase_index;
                if self.state != State::Paused {
                    self.state = State::Paused;
                    self.emit(SessionEvent::StateChanged(self.state));
                }
                self.emit_warning("Deze passage bevat geen afspeelbare audio.");
                self.emit(SessionEvent::PhraseChanged(target.phrase_index));
                self.emit(SessionEvent::PositionChanged);
                return;
            }
            self.epoch_active = false;
            self.clear_worker();
            self.clear_buffered();
            self.current = target.clone();
            self.state = State::Playing;
            if !self.start_epoch(target) {
                self.state = State::Paused;
                self.emit(SessionEvent::StateChanged(self.state));
            }
            return;
        }
        if prev == State::Paused {
            self.stop_worker_and_output(true);
            self.current = target.clone();
            self.epoch_anchor = target.clone();
            self.last_reported_phrase = target.phrase_index;
            self.epoch_active = false;
            if !has_audio && self.state == State::Playing {
                self.state = State::Paused;
            }
            self.emit(SessionEvent::PhraseChanged(target.phrase_index));
            self.emit(SessionEvent::PositionChanged);
            return;
        }
        self.current = target.clone();
        self.epoch_anchor = target.clone();
        self.last_reported_phrase = target.phrase_index;
        self.emit(SessionEvent::PhraseChanged(target.phrase_index));
        self.emit(SessionEvent::PositionChanged);
    }

    pub fn seek_to_phrase(&mut self, phrase_index: i32) {
        let Some(book) = self.book.clone() else {
            return;
        };
        if book.timeline.phrases.is_empty() {
            return;
        }
        let idx = phrase_index.clamp(0, book.timeline.phrases.len() as i32 - 1);
        let pos = start_position_for_phrase(&book.timeline.phrases, idx);
        self.seek_to(&pos);
    }

    pub fn seek_to_time(&mut self, seconds: f64) {
        let Some(book) = self.book.clone() else {
            return;
        };
        if !seconds.is_finite() {
            return;
        }
        let pos = position_for_time(&book.timeline.phrases, seconds);
        self.seek_to(&pos);
    }

    pub fn seek_by_time(&mut self, delta_seconds: f64) {
        {
            let Some(book) = &self.book else {
                return;
            };
            if book.timeline.phrases.is_empty()
                || !delta_seconds.is_finite()
                || delta_seconds.abs() < 1e-9
            {
                return;
            }
        }
        let book = self.book.clone().unwrap();
        let phrases = &book.timeline.phrases;
        let total = total_known_duration(phrases);
        if total <= 0.0 {
            return;
        }
        let target = self.global_time() + delta_seconds;
        if target <= 0.0 {
            let mut first = first_playable_phrase(phrases);
            if first < 0 {
                first = first_navigable_phrase(phrases);
            }
            if first < 0 {
                first = 0;
            }
            self.seek_to_phrase(first);
            return;
        }
        if target >= total {
            let mut last = last_playable_phrase(phrases);
            if last < 0 {
                last = phrases.len() as i32 - 1;
            }
            let mut pos = start_position_for_phrase(phrases, last);
            let p = &phrases[last as usize];
            for ci in (0..p.clips.len()).rev() {
                if p.clips[ci].playable {
                    pos.clip_index = ci as i32;
                    pos.offset_seconds = known_clip_duration(&p.clips[ci]);
                    break;
                }
            }
            self.seek_to(&pos);
            return;
        }
        let pos = position_for_time(phrases, target);
        self.seek_to(&pos);
    }

    pub fn step_phrase(&mut self, delta: i32) {
        let Some(book) = self.book.clone() else {
            return;
        };
        if delta == 0 {
            return;
        }
        let phrases = &book.timeline.phrases;
        let dir = if delta > 0 { 1 } else { -1 };
        let mut target = -1;
        for _ in 0..delta.abs() {
            let from = if target >= 0 {
                target
            } else {
                self.current.phrase_index
            };
            target = next_navigable_phrase(phrases, from, dir);
            if target < 0 {
                return;
            }
        }
        self.seek_to_phrase(target);
    }

    pub fn seek_next_heading(&mut self, direction: i32) {
        let Some(book) = self.book.clone() else {
            return;
        };
        let target =
            next_heading_phrase(&book.nav_nodes, self.current.phrase_index, direction, false);
        if target >= 0 {
            self.seek_to_phrase(target);
        }
    }

    pub fn seek_next_heading_same_or_higher(&mut self, direction: i32) {
        let Some(book) = self.book.clone() else {
            return;
        };
        let target =
            next_heading_phrase(&book.nav_nodes, self.current.phrase_index, direction, true);
        if target >= 0 {
            self.seek_to_phrase(target);
        }
    }

    pub fn seek_next_page(&mut self, direction: i32) {
        let Some(book) = self.book.clone() else {
            return;
        };
        let target = next_page_phrase(&book.nav_nodes, self.current.phrase_index, direction);
        if target >= 0 {
            self.seek_to_phrase(target);
        }
    }

    pub fn skip_to_next_playable(&mut self) -> i32 {
        if self.book.is_none() {
            return -1;
        }
        let target = self.next_usable_playable_phrase(self.current.phrase_index, 1);
        if target < 0 {
            return -1;
        }
        self.seek_to_phrase(target);
        target
    }

    pub fn position(&self) -> PlaybackPosition {
        self.current.clone()
    }

    pub fn global_time(&self) -> f64 {
        match &self.book {
            Some(b) => global_time_for_position(&b.timeline.phrases, &self.current),
            None => 0.0,
        }
    }

    pub fn total_time(&self) -> f64 {
        let Some(b) = &self.book else {
            return 0.0;
        };
        let mut total = total_known_duration(&b.timeline.phrases);
        if b.book.duration_seconds > total {
            total = b.book.duration_seconds;
        }
        total
    }

    pub fn current_phrase_index(&self) -> i32 {
        self.current.phrase_index
    }
    pub fn current_clip_index(&self) -> i32 {
        self.current.clip_index
    }

    pub fn set_speed(&mut self, speed: f64) {
        if !speed.is_finite() {
            return;
        }
        let speed = speed.clamp(0.5, 3.0);
        if !self.speed_available && (speed - 1.0).abs() > 1e-6 {
            self.emit_warning("Snelheidsregeling is niet beschikbaar in deze FFmpeg-build.");
            return;
        }
        if (speed - self.speed).abs() < 1e-6 {
            return;
        }
        let was_playing = self.state == State::Playing;
        let _was_paused = self.state == State::Paused;
        if was_playing {
            self.poll();
        }
        let state_now = self.state;
        let pos = self.current.clone();
        self.speed = speed;
        if state_now == State::Playing || state_now == State::Paused {
            self.clear_worker();
            self.clear_buffered();
            if let Some(o) = &self.output {
                o.stop();
            }
            self.epoch_active = false;
            if state_now == State::Playing {
                let mut p = pos;
                if self.normalize_start_for_playback(&mut p) {
                    self.state = State::Playing;
                    if !self.start_epoch(p) {
                        self.state = State::Paused;
                        self.emit(SessionEvent::StateChanged(self.state));
                    }
                } else {
                    self.state = State::Paused;
                    self.emit(SessionEvent::StateChanged(self.state));
                }
            } else {
                self.current = pos.clone();
                self.epoch_anchor = pos.clone();
                self.last_reported_phrase = pos.phrase_index;
            }
        }
        self.emit(SessionEvent::SpeedChanged(self.speed));
    }

    pub fn speed(&self) -> f64 {
        self.speed
    }
    pub fn is_speed_available(&self) -> bool {
        self.speed_available
    }

    pub fn set_speed_available(&mut self, available: bool) {
        if self.speed_available == available {
            return;
        }
        self.speed_available = available;
        if !available && (self.speed - 1.0).abs() > 1e-9 {
            self.set_speed(1.0);
        }
    }

    pub fn set_volume(&mut self, volume: f64) {
        if !volume.is_finite() {
            return;
        }
        let volume = volume.clamp(0.0, 1.0);
        let old = self.volume;
        if (volume - old).abs() < 1e-6 {
            return;
        }
        self.volume = volume;
        let effective = self.effective_volume();
        if let Some(o) = &self.output {
            o.set_volume(effective);
        }
        self.emit(SessionEvent::VolumeChanged(self.volume));
    }

    pub fn volume(&self) -> f64 {
        self.volume
    }

    pub fn set_muted(&mut self, muted: bool) {
        if self.muted == muted {
            return;
        }
        self.muted = muted;
        let effective = self.effective_volume();
        if let Some(o) = &self.output {
            o.set_volume(effective);
        }
        self.emit(SessionEvent::MutedChanged(self.muted));
    }

    pub fn is_muted(&self) -> bool {
        self.muted
    }

    pub fn set_sleep_timer_seconds(&mut self, seconds: i32) {
        self.set_sleep_timer_milliseconds(seconds as i64 * 1000);
    }

    pub fn set_sleep_timer_milliseconds(&mut self, ms: i64) {
        if ms <= 0 {
            self.sleep_timer_active = false;
            self.sleep_remaining_ms = 0;
        } else {
            self.sleep_timer_active = true;
            self.sleep_remaining_ms = ms;
            self.last_poll_clock = Instant::now();
        }
    }

    pub fn cancel_sleep_timer(&mut self) {
        self.set_sleep_timer_milliseconds(0);
    }

    pub fn sleep_timer_remaining_ms(&self) -> i64 {
        if self.sleep_timer_active {
            self.sleep_remaining_ms.max(0)
        } else {
            0
        }
    }

    pub fn set_sleep_after_current_phrase(&mut self, enabled: bool) {
        self.sleep_after_phrase = enabled;
    }

    pub fn sleep_after_current_phrase(&self) -> bool {
        self.sleep_after_phrase
    }

    pub fn poll(&mut self) {
        if self.state != State::Playing {
            return;
        }
        self.drain_events();
        if self.output.is_none() || !self.epoch_active {
            return;
        }
        self.update_clock();
        if self.state != State::Playing {
            return;
        }
        if self.output.as_ref().map(|o| o.has_error()).unwrap_or(false) {
            self.handle_output_error();
            return;
        }
        while self.state == State::Playing {
            let free_bytes = match &self.output {
                Some(o) => o.bytes_free(),
                None => break,
            };
            if free_bytes < 4 {
                break;
            }
            if self.pending.is_none() {
                let mut got_chunk: Option<PcmChunk> = None;
                if let Some(shared) = &self.shared {
                    let mut inner = shared.lock();
                    if let Some(chunk) = inner.queue.pop_front() {
                        inner.queued_frames = inner.queued_frames.saturating_sub(chunk.frames);
                        got_chunk = Some(chunk);
                    }
                }
                if let Some(chunk) = got_chunk {
                    if let Some(shared) = &self.shared {
                        shared.cv_space.notify_all();
                    }
                    self.pending = Some(PendingChunk {
                        chunk,
                        offset_frames: 0,
                    });
                } else {
                    break;
                }
            }
            let Some(pending) = self.pending.as_mut() else {
                break;
            };
            let bpf = 4usize;
            let remaining = pending.chunk.frames - pending.offset_frames;
            let take = remaining.min((free_bytes / bpf as i64).max(0) as usize);
            if take == 0 {
                break;
            }
            let start = pending.offset_frames * bpf;
            let end = start + take * bpf;
            let written_bytes = match &self.output {
                Some(o) => o.write(&pending.chunk.data[start..end]),
                None => -1,
            };
            if written_bytes < 0 {
                self.handle_output_error();
                return;
            }
            let written_frames = (written_bytes / bpf as i64) as usize;
            if written_frames == 0 {
                break;
            }
            let entry = RenderLogEntry {
                output_frame: self.frames_written,
                phrase_index: pending.chunk.phrase_index,
                clip_index: pending.chunk.clip_index,
                source_start: pending.chunk.source_start
                    + pending.offset_frames as f64 / FfmpegDecoder::SAMPLE_RATE as f64
                        * pending.chunk.speed,
                speed: pending.chunk.speed,
            };
            self.log.push_back(entry);
            self.frames_written += written_frames as u64;
            pending.offset_frames += written_frames;
            if pending.offset_frames >= pending.chunk.frames {
                self.pending = None;
            }
        }
        self.update_clock();
        if self.state != State::Playing {
            return;
        }
        self.check_completion();
        if self.state != State::Playing {
            return;
        }
        self.check_sleep_timer();
    }

    pub fn wait_for_buffered(&self, min_frames: usize, timeout_ms: u64) -> bool {
        let deadline = Instant::now() + Duration::from_millis(timeout_ms);
        while Instant::now() < deadline {
            let Some(shared) = &self.shared else {
                return false;
            };
            {
                let inner = shared.lock();
                if inner.queued_frames >= min_frames || inner.finished || !inner.events.is_empty() {
                    return true;
                }
            }
            std::thread::sleep(Duration::from_millis(2));
        }
        false
    }

    pub fn last_warning(&self) -> String {
        self.last_warning.clone()
    }
}

impl Drop for PlaybackSession {
    fn drop(&mut self) {
        self.stop_worker_and_output(true);
        self.output = None;
    }
}
