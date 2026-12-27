use std::sync::Mutex;

pub struct PcmRingBuffer {
    inner: Mutex<Inner>,
}

struct Inner {
    channels: usize,
    capacity_frames: usize,
    data: Vec<i16>,
    read_pos: usize,
    write_pos: usize,
    available: usize,
    finished: bool,
}

impl PcmRingBuffer {
    pub fn new(capacity_frames: i32, channels: i32) -> Self {
        let ch = channels.max(1) as usize;
        let cap = capacity_frames.max(1) as usize;
        Self {
            inner: Mutex::new(Inner {
                channels: ch,
                capacity_frames: cap,
                data: vec![0; cap * ch],
                read_pos: 0,
                write_pos: 0,
                available: 0,
                finished: false,
            }),
        }
    }

    fn lock(&self) -> std::sync::MutexGuard<'_, Inner> {
        self.inner.lock().unwrap_or_else(|e| e.into_inner())
    }

    pub fn clear(&self) {
        let mut i = self.lock();
        i.read_pos = 0;
        i.write_pos = 0;
        i.available = 0;
        i.finished = false;
    }

    pub fn set_finished(&self, finished: bool) {
        self.lock().finished = finished;
    }

    pub fn is_finished(&self) -> bool {
        self.lock().finished
    }

    pub fn capacity_frames(&self) -> i32 {
        self.lock().capacity_frames as i32
    }

    pub fn frames_available(&self) -> i32 {
        self.lock().available as i32
    }

    pub fn frames_free(&self) -> i32 {
        let i = self.lock();
        (i.capacity_frames - i.available) as i32
    }

    pub fn channels(&self) -> i32 {
        self.lock().channels as i32
    }

    pub fn write_frames(&self, data: &[i16], frames: i32) -> i32 {
        if frames <= 0 {
            return 0;
        }
        let frame_count = frames as usize;
        if data.len() < frame_count * self.channels() as usize {
            return 0;
        }
        let mut i = self.lock();
        let to_write = frame_count.min(i.capacity_frames - i.available);
        let channels = i.channels;
        let cap = i.capacity_frames;
        let write_pos = i.write_pos;
        for f in 0..to_write {
            let dst = ((write_pos + f) % cap) * channels;
            for c in 0..channels {
                i.data[dst + c] = data[f * channels + c];
            }
        }
        i.write_pos = (write_pos + to_write) % cap;
        i.available += to_write;
        to_write as i32
    }

    pub fn read_frames(&self, out: &mut [i16], frames: i32) -> i32 {
        if frames <= 0 {
            return 0;
        }
        let frame_count = frames as usize;
        let mut i = self.lock();
        let channels = i.channels;
        if out.len() < frame_count * channels {
            return 0;
        }
        let to_read = frame_count.min(i.available);
        let cap = i.capacity_frames;
        let read_pos = i.read_pos;
        for f in 0..to_read {
            let src = ((read_pos + f) % cap) * channels;
            for c in 0..channels {
                out[f * channels + c] = i.data[src + c];
            }
        }
        i.read_pos = (read_pos + to_read) % cap;
        i.available -= to_read;
        to_read as i32
    }
}
