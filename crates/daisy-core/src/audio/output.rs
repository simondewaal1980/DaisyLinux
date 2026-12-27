use std::collections::VecDeque;
use std::sync::{Arc, Mutex};

#[derive(Debug, Clone, Copy)]
pub struct PcmFormat {
    pub sample_rate: i32,
    pub channels: i32,
}

impl Default for PcmFormat {
    fn default() -> Self {
        Self {
            sample_rate: 44100,
            channels: 2,
        }
    }
}

impl PcmFormat {
    pub fn bytes_per_frame(&self) -> i32 {
        self.channels * 2
    }
}

/// Abstract PCM sink. All methods take &self so tests can keep a shared handle.
pub trait AudioOutput: Send {
    fn start(&self, format: PcmFormat) -> Result<(), String>;
    fn stop(&self);
    fn pause(&self);
    fn resume(&self);
    fn set_volume(&self, volume: f64);
    /// Write bytes (must be a multiple of bytes_per_frame); returns bytes written or -1.
    fn write(&self, data: &[u8]) -> i64;
    fn bytes_free(&self) -> i64;
    fn played_frames(&self) -> i64;
    fn is_active(&self) -> bool;
    fn has_error(&self) -> bool {
        false
    }
    fn error_string(&self) -> String {
        String::new()
    }
}

struct FakeInner {
    format: PcmFormat,
    started: bool,
    paused: bool,
    error: bool,
    error_message: String,
    fail_start: bool,
    fail_message: String,
    volume: f64,
    capacity_frames: i64,
    played_frames: i64,
    written_frames: i64,
    dropped_frames: i64,
    start_count: i32,
    buffer: VecDeque<u8>,
    played_data: Vec<u8>,
}

#[derive(Clone)]
pub struct FakeAudioOutput {
    inner: Arc<Mutex<FakeInner>>,
}

impl Default for FakeAudioOutput {
    fn default() -> Self {
        Self::new()
    }
}

impl FakeAudioOutput {
    pub fn new() -> Self {
        Self {
            inner: Arc::new(Mutex::new(FakeInner {
                format: PcmFormat::default(),
                started: false,
                paused: false,
                error: false,
                error_message: String::new(),
                fail_start: false,
                fail_message: String::new(),
                volume: 1.0,
                capacity_frames: 0,
                played_frames: 0,
                written_frames: 0,
                dropped_frames: 0,
                start_count: 0,
                buffer: VecDeque::new(),
                played_data: Vec::new(),
            })),
        }
    }

    fn lock(&self) -> std::sync::MutexGuard<'_, FakeInner> {
        self.inner.lock().unwrap_or_else(|e| e.into_inner())
    }

    pub fn set_capacity_frames(&self, frames: i64) {
        self.lock().capacity_frames = frames;
    }
    pub fn written_frames(&self) -> i64 {
        self.lock().written_frames
    }
    pub fn pending_frames(&self) -> i64 {
        let i = self.lock();
        (i.buffer.len() / i.format.bytes_per_frame().max(1) as usize) as i64
    }
    pub fn dropped_frames(&self) -> i64 {
        self.lock().dropped_frames
    }
    pub fn played_data(&self) -> Vec<u8> {
        self.lock().played_data.clone()
    }
    pub fn volume(&self) -> f64 {
        self.lock().volume
    }
    pub fn is_paused(&self) -> bool {
        self.lock().paused
    }
    pub fn format(&self) -> PcmFormat {
        self.lock().format
    }
    pub fn start_count(&self) -> i32 {
        self.lock().start_count
    }

    pub fn advance_frames(&self, frames: i64) {
        let mut i = self.lock();
        if !i.started || i.paused || i.error || frames <= 0 {
            return;
        }
        let bpf = i.format.bytes_per_frame().max(1) as usize;
        let available = (i.buffer.len() / bpf) as i64;
        let play = frames.min(available);
        if play <= 0 {
            i.dropped_frames += frames;
            return;
        }
        let bytes = (play as usize) * bpf;
        let first: Vec<u8> = i.buffer.drain(..bytes).collect();
        i.played_data.extend_from_slice(&first);
        i.played_frames += play;
        i.dropped_frames += frames - play;
    }

    pub fn advance_ms(&self, ms: i32) {
        let sr = self.lock().format.sample_rate;
        if sr <= 0 {
            return;
        }
        self.advance_frames(sr as i64 * ms as i64 / 1000);
    }

    pub fn simulate_error(&self, message: &str) {
        let mut i = self.lock();
        i.error = true;
        i.error_message = message.to_string();
    }

    pub fn fail_next_start(&self, message: &str) {
        let mut i = self.lock();
        i.fail_start = true;
        i.fail_message = message.to_string();
    }

    pub fn advance_played_clock(&self, frames: i64) {
        self.lock().played_frames += frames;
    }
}

impl AudioOutput for FakeAudioOutput {
    fn start(&self, format: PcmFormat) -> Result<(), String> {
        let mut i = self.lock();
        i.start_count += 1;
        i.format = format;
        if i.fail_start {
            i.fail_start = false;
            i.error = true;
            i.error_message = i.fail_message.clone();
            i.started = false;
            return Err(i.error_message.clone());
        }
        i.buffer.clear();
        i.played_data.clear();
        i.played_frames = 0;
        i.written_frames = 0;
        i.dropped_frames = 0;
        i.paused = false;
        i.error = false;
        i.error_message.clear();
        i.started = true;
        Ok(())
    }

    fn stop(&self) {
        let mut i = self.lock();
        i.started = false;
        i.paused = false;
        i.buffer.clear();
    }

    fn pause(&self) {
        let mut i = self.lock();
        if i.started {
            i.paused = true;
        }
    }

    fn resume(&self) {
        let mut i = self.lock();
        if i.started {
            i.paused = false;
        }
    }

    fn set_volume(&self, volume: f64) {
        self.lock().volume = volume.clamp(0.0, 1.0);
    }

    fn bytes_free(&self) -> i64 {
        let i = self.lock();
        if !i.started || i.paused {
            return 0;
        }
        if i.capacity_frames <= 0 {
            return 1 << 30;
        }
        let bpf = i.format.bytes_per_frame().max(1) as i64;
        let pending = (i.buffer.len() as i64) / bpf;
        (i.capacity_frames - pending).max(0) * bpf
    }

    fn write(&self, data: &[u8]) -> i64 {
        let mut i = self.lock();
        if !i.started || i.paused || i.error {
            return -1;
        }
        if data.is_empty() {
            return 0;
        }
        let bpf = i.format.bytes_per_frame().max(1) as i64;
        let mut max_bytes = data.len() as i64 - (data.len() as i64 % bpf);
        let free = {
            if !i.started || i.paused {
                0
            } else if i.capacity_frames <= 0 {
                1 << 30
            } else {
                let pending = (i.buffer.len() as i64) / bpf;
                (i.capacity_frames - pending).max(0) * bpf
            }
        };
        max_bytes = max_bytes.min(free);
        if max_bytes <= 0 {
            return 0;
        }
        let take = max_bytes as usize;
        i.buffer.extend(&data[..take]);
        i.written_frames += max_bytes / bpf;
        max_bytes
    }

    fn played_frames(&self) -> i64 {
        self.lock().played_frames
    }

    fn is_active(&self) -> bool {
        let i = self.lock();
        i.started && !i.error
    }

    fn has_error(&self) -> bool {
        self.lock().error
    }

    fn error_string(&self) -> String {
        self.lock().error_message.clone()
    }
}
