use crate::audio::output::{AudioOutput, PcmFormat};
use cpal::traits::{DeviceTrait, HostTrait, StreamTrait};
use std::collections::VecDeque;
use std::sync::{Arc, Mutex};

struct Shared {
    format: PcmFormat,
    buffer: VecDeque<f32>,
    capacity_frames: usize,
    played_frames: i64,
    paused: bool,
    started: bool,
    error: String,
    volume: f64,
}

impl Shared {
    fn queued_frames(&self) -> usize {
        self.buffer.len() / 2
    }
}

pub struct CpalAudioOutput {
    shared: Arc<Mutex<Shared>>,
    stream: Mutex<Option<cpal::Stream>>,
    device_channels: Mutex<u16>,
}

impl Default for CpalAudioOutput {
    fn default() -> Self {
        Self::new()
    }
}

impl CpalAudioOutput {
    pub fn new() -> Self {
        Self {
            shared: Arc::new(Mutex::new(Shared {
                format: PcmFormat::default(),
                buffer: VecDeque::new(),
                capacity_frames: 44100, // ~1 second
                played_frames: 0,
                paused: false,
                started: false,
                error: String::new(),
                volume: 1.0,
            })),
            stream: Mutex::new(None),
            device_channels: Mutex::new(2),
        }
    }

    fn lock(&self) -> std::sync::MutexGuard<'_, Shared> {
        self.shared.lock().unwrap_or_else(|e| e.into_inner())
    }
}

fn build_stream<T>(
    device: &cpal::Device,
    config: &cpal::StreamConfig,
    shared: Arc<Mutex<Shared>>,
    channels: usize,
) -> Result<cpal::Stream, cpal::Error>
where
    T: cpal::SizedSample + cpal::FromSample<f32>,
{
    let err_shared = shared.clone();
    device.build_output_stream(
        config.clone(),
        move |data: &mut [T], _| {
            let mut state = shared.lock().unwrap_or_else(|e| e.into_inner());
            let ch = channels.max(1);
            let frames = data.len() / ch;
            let vol = state.volume as f32;
            for f in 0..frames {
                let (l, r) = if state.started && !state.paused && state.buffer.len() >= 2 {
                    let l = state.buffer.pop_front().unwrap_or(0.0);
                    let r = state.buffer.pop_front().unwrap_or(0.0);
                    state.played_frames += 1;
                    (l, r)
                } else {
                    (0.0, 0.0)
                };
                for c in 0..ch {
                    let v = if c % 2 == 0 { l } else { r };
                    let scaled = (v * vol).clamp(-1.0, 1.0);
                    data[f * ch + c] = T::from_sample_(scaled);
                }
            }
        },
        move |err| {
            let mut state = err_shared.lock().unwrap_or_else(|e| e.into_inner());
            state.error = format!("audio-uitgangsfout: {}", err);
        },
        None,
    )
}

impl AudioOutput for CpalAudioOutput {
    fn start(&self, format: PcmFormat) -> Result<(), String> {
        self.stop();
        {
            let mut s = self.lock();
            s.format = format;
            s.buffer.clear();
            s.played_frames = 0;
            s.paused = false;
            s.error.clear();
            s.started = false;
        }
        let host = cpal::default_host();
        let Some(device) = host.default_output_device() else {
            return Err("Geen audio-uitgang beschikbaar.".to_string());
        };
        let default_cfg = device
            .default_output_config()
            .map_err(|e| format!("Geen audio-uitgang beschikbaar: {}", e))?;
        let mut chosen = default_cfg.clone();
        if chosen.sample_rate() != format.sample_rate as u32 {
            if let Ok(mut ranges) = device.supported_output_configs() {
                if let Some(found) = ranges.find(|r| {
                    r.channels() >= 2
                        && r.min_sample_rate() <= format.sample_rate as u32
                        && r.max_sample_rate() >= format.sample_rate as u32
                        && matches!(
                            r.sample_format(),
                            cpal::SampleFormat::F32 | cpal::SampleFormat::I16
                        )
                }) {
                    chosen = found.with_sample_rate(format.sample_rate as u32);
                }
            }
        }
        let config = chosen.config();
        let channels = config.channels as usize;
        *self
            .device_channels
            .lock()
            .unwrap_or_else(|e| e.into_inner()) = config.channels;
        let shared = self.shared.clone();
        let stream_result = match chosen.sample_format() {
            cpal::SampleFormat::F32 => build_stream::<f32>(&device, &config, shared, channels),
            cpal::SampleFormat::I16 => build_stream::<i16>(&device, &config, shared, channels),
            cpal::SampleFormat::U16 => build_stream::<u16>(&device, &config, shared, channels),
            other => {
                return Err(format!(
                    "Audio-uitgang ondersteunt sampleformaat {:?} niet.",
                    other
                ))
            }
        };
        let stream =
            stream_result.map_err(|e| format!("Audio-uitgang kon niet worden gestart: {}", e))?;
        stream
            .play()
            .map_err(|e| format!("Audio-uitgang kon niet worden gestart: {}", e))?;
        {
            let mut s = self.lock();
            s.started = true;
        }
        *self.stream.lock().unwrap_or_else(|e| e.into_inner()) = Some(stream);
        Ok(())
    }

    fn stop(&self) {
        {
            let mut s = self.lock();
            s.started = false;
            s.paused = false;
            s.buffer.clear();
        }
        *self.stream.lock().unwrap_or_else(|e| e.into_inner()) = None;
    }

    fn pause(&self) {
        self.lock().paused = true;
    }

    fn resume(&self) {
        self.lock().paused = false;
    }

    fn set_volume(&self, volume: f64) {
        self.lock().volume = volume.clamp(0.0, 1.0);
    }

    fn write(&self, data: &[u8]) -> i64 {
        let mut s = self.lock();
        if !s.started || s.paused || !s.error.is_empty() {
            return -1;
        }
        let frames = data.len() / 4;
        let free = s.capacity_frames.saturating_sub(s.queued_frames());
        let take_frames = frames.min(free);
        for i in 0..take_frames {
            let l = i16::from_le_bytes([data[i * 4], data[i * 4 + 1]]) as f32 / 32768.0;
            let r = i16::from_le_bytes([data[i * 4 + 2], data[i * 4 + 3]]) as f32 / 32768.0;
            s.buffer.push_back(l);
            s.buffer.push_back(r);
        }
        (take_frames * 4) as i64
    }

    fn bytes_free(&self) -> i64 {
        let s = self.lock();
        if !s.started || s.paused || !s.error.is_empty() {
            return 0;
        }
        let free = s.capacity_frames.saturating_sub(s.queued_frames());
        (free * 4) as i64
    }

    fn played_frames(&self) -> i64 {
        self.lock().played_frames
    }

    fn is_active(&self) -> bool {
        let s = self.lock();
        s.started && s.error.is_empty()
    }

    fn has_error(&self) -> bool {
        !self.lock().error.is_empty()
    }

    fn error_string(&self) -> String {
        self.lock().error.clone()
    }
}
