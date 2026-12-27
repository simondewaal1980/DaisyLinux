use std::fs::File;
use std::io::{Read, Seek, SeekFrom};
use crate::external_command;
use std::process::{Child, ChildStdout, Stdio};
use std::sync::OnceLock;

/// Streaming PCM decoder for one audio clip. Output is signed 16-bit
/// interleaved stereo at 44100 Hz, optionally time-scaled with pitch preservation.
pub trait ClipDecoder: Send {
    fn open(
        &mut self,
        file_path: &str,
        begin_seconds: f64,
        end_seconds: Option<f64>,
        speed: f64,
    ) -> Result<(), String>;
    /// Read up to out.len()/2 stereo frames. Returns frames read, 0 at EOF, -1 on error.
    fn read_frames(&mut self, out: &mut [i16]) -> i32;
    fn last_error(&self) -> String;
    fn uses_speed_filter(&self) -> bool {
        false
    }
}

pub struct FfmpegDecoder {
    child: Option<Child>,
    stdout: Option<ChildStdout>,
    byte_buf: Vec<u8>,
    byte_pos: usize,
    expected_frames: Option<u64>,
    produced_frames: u64,
    error: String,
    failed: bool,
    done: bool,
    uses_speed: bool,
}

impl Default for FfmpegDecoder {
    fn default() -> Self {
        Self::new()
    }
}

impl FfmpegDecoder {
    pub const SAMPLE_RATE: i32 = 44100;
    pub const CHANNELS: i32 = 2;

    pub fn new() -> Self {
        Self {
            child: None,
            stdout: None,
            byte_buf: Vec::new(),
            byte_pos: 0,
            expected_frames: None,
            produced_frames: 0,
            error: String::new(),
            failed: false,
            done: false,
            uses_speed: false,
        }
    }

    pub fn close(&mut self) {
        self.stdout = None;
        if let Some(mut c) = self.child.take() {
            let _ = c.kill();
            let _ = c.wait();
        }
        self.byte_buf.clear();
        self.byte_pos = 0;
        self.expected_frames = None;
        self.produced_frames = 0;
        self.error.clear();
        self.failed = false;
        self.done = false;
        self.uses_speed = false;
    }

    pub fn is_atempo_available() -> bool {
        static AVAILABLE: OnceLock<bool> = OnceLock::new();
        *AVAILABLE.get_or_init(|| {
            match external_command("ffmpeg")
                .args(["-hide_banner", "-filters"])
                .stdin(Stdio::null())
                .output()
            {
                Ok(out) => String::from_utf8_lossy(&out.stdout).contains(" atempo "),
                Err(_) => false,
            }
        })
    }

    pub fn detect_unsupported_format(file_path: &str) -> String {
        let Ok(mut f) = File::open(file_path) else {
            return String::new();
        };
        let mut head = vec![0u8; 8192];
        let n = f.read(&mut head).unwrap_or(0);
        let lower = String::from_utf8_lossy(&head[..n]).to_lowercase();
        if lower.contains("sigtuna") || lower.contains("adpcm2") {
            return "Sigtuna-ADPCM2 wordt niet ondersteund; deze clip wordt overgeslagen."
                .to_string();
        }
        String::new()
    }

    pub fn check_playable(file_path: &str) -> Result<(), String> {
        let mut f = match File::open(file_path) {
            Ok(f) => f,
            Err(_) => return Err("audiobestand kan niet worden geopend".to_string()),
        };
        let mut head = vec![0u8; 8192];
        let n = f.read(&mut head).unwrap_or(0);
        head.truncate(n);
        let lower = String::from_utf8_lossy(&head).to_lowercase();
        if lower.contains("sigtuna") || lower.contains("adpcm2") {
            return Err(
                "Sigtuna-ADPCM2 wordt niet ondersteund; deze clip wordt overgeslagen.".to_string(),
            );
        }
        let file_size = f.metadata().map(|m| m.len() as i64).unwrap_or(0);
        let looks_wav = head.len() >= 12 && &head[0..4] == b"RIFF" && &head[8..12] == b"WAVE";
        if looks_wav {
            if is_supported_wav_header(&head, file_size) {
                return Ok(());
            }
        } else if is_supported_mpeg_audio(&mut f, &head, file_size) {
            return Ok(());
        }
        // Fallback: ffprobe validates stream and codec.
        let out = external_command("ffprobe")
            .args([
                "-v",
                "error",
                "-select_streams",
                "a:0",
                "-show_entries",
                "stream=codec_name",
                "-of",
                "json",
                file_path,
            ])
            .stdin(Stdio::null())
            .output();
        if let Ok(o) = out {
            if o.status.success() {
                if let Ok(v) = serde_json::from_slice::<serde_json::Value>(&o.stdout) {
                    if let Some(codec) = v["streams"][0]["codec_name"].as_str() {
                        if !codec.is_empty() {
                            return Ok(());
                        }
                    }
                }
            }
        }
        Err(
            "audiobestand kan niet worden geopend of bevat geen ondersteunde audiocodec"
                .to_string(),
        )
    }

    /// Returns (durationSeconds, codecName).
    pub fn probe(file_path: &str) -> Result<(f64, String), String> {
        let out = external_command("ffprobe")
            .args([
                "-v",
                "error",
                "-select_streams",
                "a:0",
                "-show_entries",
                "stream=codec_name,duration:format=duration",
                "-of",
                "json",
                file_path,
            ])
            .stdin(Stdio::null())
            .output()
            .map_err(|_| "kan audiobestand niet openen".to_string())?;
        if !out.status.success() {
            return Err("audiogegevens kunnen niet worden gelezen".to_string());
        }
        let v: serde_json::Value = serde_json::from_slice(&out.stdout)
            .map_err(|_| "audiogegevens kunnen niet worden gelezen".to_string())?;
        let stream = &v["streams"][0];
        if stream.is_null() {
            return Err("geen audiospoor gevonden".to_string());
        }
        let codec = stream["codec_name"].as_str().unwrap_or("").to_string();
        if codec.is_empty() {
            return Err("geen audiospoor gevonden".to_string());
        }
        let dur = stream["duration"]
            .as_str()
            .and_then(|s| s.parse::<f64>().ok())
            .or_else(|| {
                v["format"]["duration"]
                    .as_str()
                    .and_then(|s| s.parse::<f64>().ok())
            })
            .unwrap_or(0.0);
        Ok((dur, codec))
    }
}

fn le16(d: &[u8], o: usize) -> u16 {
    u16::from_le_bytes([d[o], d[o + 1]])
}
fn le32(d: &[u8], o: usize) -> u32 {
    u32::from_le_bytes([d[o], d[o + 1], d[o + 2], d[o + 3]])
}

fn is_supported_wav_header(head: &[u8], file_size: i64) -> bool {
    if head.len() < 12 || &head[0..4] != b"RIFF" || &head[8..12] != b"WAVE" {
        return false;
    }
    let mut have_fmt = false;
    let mut format_tag: u16 = 0;
    let mut pos: i64 = 12;
    while pos + 8 <= file_size && (pos + 8) as usize <= head.len() {
        let p = pos as usize;
        let chunk_id = &head[p..p + 4];
        let chunk_size = le32(head, p + 4) as i64;
        if chunk_id == b"fmt " {
            if chunk_size < 16 || p + 8 + 16 > head.len() {
                return false;
            }
            format_tag = le16(head, p + 8);
            let channels = le16(head, p + 10);
            let sample_rate = le32(head, p + 12);
            let block_align = le16(head, p + 20);
            if channels == 0 || sample_rate == 0 || block_align == 0 {
                return false;
            }
            have_fmt = true;
        } else if chunk_id == b"data" {
            if !have_fmt || chunk_size == 0 {
                return false;
            }
            return matches!(
                format_tag,
                0x0001 | 0x0003 | 0x0002 | 0x0011 | 0x0050 | 0x0055
            );
        }
        let next = pos + 8 + chunk_size + (chunk_size & 1);
        if next <= pos || next > file_size {
            return false;
        }
        pos = next;
        if pos + 8 > head.len() as i64 {
            return false;
        }
    }
    false
}

fn is_mpeg_audio_header(p: &[u8]) -> bool {
    if p.len() < 4 || p[0] != 0xFF || (p[1] & 0xE0) != 0xE0 {
        return false;
    }
    let version = (p[1] >> 3) & 0x03;
    let layer = (p[1] >> 1) & 0x03;
    let bitrate = (p[2] >> 4) & 0x0F;
    let sample_rate = (p[2] >> 2) & 0x03;
    !(version == 1 || layer == 0 || bitrate == 0 || bitrate == 15 || sample_rate == 3)
}

fn is_supported_mpeg_audio(file: &mut File, head: &[u8], file_size: i64) -> bool {
    if head.len() >= 10 && &head[0..3] == b"ID3" {
        if head[3] == 0xFF || head[4] == 0xFF {
            return false;
        }
        let tag_size = ((head[6] as u32) << 21)
            | ((head[7] as u32) << 14)
            | ((head[8] as u32) << 7)
            | head[9] as u32;
        let frame_start = 10i64 + tag_size as i64 + if head[5] & 0x10 != 0 { 10 } else { 0 };
        if frame_start < 10 || frame_start >= file_size {
            return false;
        }
        let frames: Vec<u8> = if frame_start < head.len() as i64 {
            head[frame_start as usize..].to_vec()
        } else {
            if file.seek(SeekFrom::Start(frame_start as u64)).is_err() {
                return false;
            }
            let mut b = vec![0u8; 8192];
            let n = file.read(&mut b).unwrap_or(0);
            b.truncate(n);
            b
        };
        for i in 0..frames.len().saturating_sub(3) {
            if is_mpeg_audio_header(&frames[i..]) && file_size - (frame_start + i as i64) >= 24 {
                return true;
            }
        }
        return false;
    }
    for i in 0..head.len().saturating_sub(3) {
        if is_mpeg_audio_header(&head[i..]) && file_size - i as i64 >= 24 {
            return true;
        }
    }
    false
}

impl ClipDecoder for FfmpegDecoder {
    fn open(
        &mut self,
        file_path: &str,
        begin_seconds: f64,
        end_seconds: Option<f64>,
        speed: f64,
    ) -> Result<(), String> {
        self.close();
        if !begin_seconds.is_finite()
            || !(0.0..=1.0e7).contains(&begin_seconds)
            || !speed.is_finite()
        {
            let msg = "ongeldig audiobereik of snelheid".to_string();
            self.error = msg.clone();
            return Err(msg);
        }
        if let Some(end) = end_seconds {
            if !end.is_finite() || !(0.0..=1.0e7).contains(&end) {
                let msg = "ongeldig clip-einde".to_string();
                self.error = msg.clone();
                return Err(msg);
            }
            if end <= begin_seconds {
                let msg = "ongeldig clipbereik: einde ligt voor begin".to_string();
                self.error = msg.clone();
                return Err(msg);
            }
            self.expected_frames = Some(
                (((end - begin_seconds) * Self::SAMPLE_RATE as f64 / speed).round()).max(0.0)
                    as u64,
            );
        }
        let unsupported = Self::detect_unsupported_format(file_path);
        if !unsupported.is_empty() {
            self.error = unsupported.clone();
            return Err(unsupported);
        }
        if !(0.5..=3.0).contains(&speed) {
            let msg = "snelheid buiten bereik (0,5x–3x)".to_string();
            self.error = msg.clone();
            return Err(msg);
        }
        self.uses_speed = (speed - 1.0).abs() > 0.0001;
        if self.uses_speed && !Self::is_atempo_available() {
            let msg = "Snelheidsregeling met behoud van stemhoogte is niet beschikbaar (FFmpeg atempo-filter ontbreekt).".to_string();
            self.error = msg.clone();
            return Err(msg);
        }
        if let Err(e) = Self::check_playable(file_path) {
            self.error = e.clone();
            return Err(e);
        }
        let mut cmd = external_command("ffmpeg");
        cmd.args(["-hide_banner", "-loglevel", "error", "-nostdin"]);
        if begin_seconds > 0.0 {
            cmd.arg("-ss").arg(format!("{:.6}", begin_seconds));
        }
        if let Some(end) = end_seconds {
            cmd.arg("-t")
                .arg(format!("{:.6}", (end - begin_seconds).max(0.0)));
        }
        cmd.arg("-i").arg(file_path);
        if self.uses_speed {
            cmd.arg("-af").arg(format!("atempo={:.6}", speed));
        }
        cmd.args([
            "-vn", "-sn", "-dn", "-ac", "2", "-ar", "44100", "-f", "s16le", "pipe:1",
        ]);
        cmd.stdin(Stdio::null())
            .stdout(Stdio::piped())
            .stderr(Stdio::null());
        match cmd.spawn() {
            Ok(mut child) => {
                self.stdout = child.stdout.take();
                self.child = Some(child);
                Ok(())
            }
            Err(e) => {
                let msg = format!("audiobestand kan niet worden geopend: {}", e);
                self.error = msg.clone();
                Err(msg)
            }
        }
    }

    fn read_frames(&mut self, out: &mut [i16]) -> i32 {
        if self.failed {
            return -1;
        }
        let max_frames = out.len() / 2;
        if max_frames == 0 {
            return 0;
        }
        if self.done {
            return 0;
        }
        let mut frames = 0usize;
        let mut tmp = [0u8; 16384];
        loop {
            // Consume complete stereo frames (4 bytes: L,R) from byte_buf.
            while self.byte_pos + 4 <= self.byte_buf.len() && frames < max_frames {
                if let Some(exp) = self.expected_frames {
                    if self.produced_frames >= exp {
                        self.done = true;
                        break;
                    }
                }
                let l = i16::from_le_bytes([
                    self.byte_buf[self.byte_pos],
                    self.byte_buf[self.byte_pos + 1],
                ]);
                let r = i16::from_le_bytes([
                    self.byte_buf[self.byte_pos + 2],
                    self.byte_buf[self.byte_pos + 3],
                ]);
                out[frames * 2] = l;
                out[frames * 2 + 1] = r;
                frames += 1;
                self.produced_frames += 1;
                self.byte_pos += 4;
            }
            if self.done {
                break;
            }
            if frames >= max_frames {
                break;
            }
            if let Some(exp) = self.expected_frames {
                if self.produced_frames >= exp {
                    self.done = true;
                    break;
                }
            }
            if self.byte_pos > 0 {
                self.byte_buf.drain(..self.byte_pos);
                self.byte_pos = 0;
            }
            let Some(stdout) = self.stdout.as_mut() else {
                self.done = true;
                break;
            };
            match stdout.read(&mut tmp) {
                Ok(0) => {
                    self.done = true;
                    self.stdout = None;
                    if let Some(mut c) = self.child.take() {
                        let _ = c.wait();
                    }
                    break;
                }
                Ok(n) => {
                    self.byte_buf.extend_from_slice(&tmp[..n]);
                }
                Err(e) => {
                    self.failed = true;
                    self.error = format!("fout bij lezen audiogegevens: {}", e);
                    if frames == 0 {
                        return -1;
                    }
                    break;
                }
            }
        }
        if self.done {
            self.stdout = None;
            if let Some(mut c) = self.child.take() {
                let _ = c.kill();
                let _ = c.wait();
            }
        }
        frames as i32
    }

    fn last_error(&self) -> String {
        self.error.clone()
    }
    fn uses_speed_filter(&self) -> bool {
        self.uses_speed
    }
}

impl Drop for FfmpegDecoder {
    fn drop(&mut self) {
        self.close();
    }
}
