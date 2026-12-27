use crate::archive::is_zip_data;
use crate::cover_manager::{load_validated_image, CoverLimits, CoverManager};
use crate::import_service::{Chooser, ImportService};
use std::collections::HashMap;
use std::fs::{self, File};
use std::io::{BufRead, BufReader, Read, Write};
use std::net::TcpStream;
use std::path::{Component, Path, PathBuf};
use std::rc::Rc;
use std::time::Duration;
use uuid::Uuid;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum DownloadPurpose {
    Book,
    Cover,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum DownloadState {
    Active,
    Completed,
    Cancelled,
    Failed,
}

#[derive(Debug, Clone)]
pub struct DownloadJob {
    pub id: String,
    pub purpose: DownloadPurpose,
    pub source_url: String,
    pub suggested_name: String,
    pub safe_name: String,
    pub staging_dir: String,
    pub staging_path: String,
    pub saved_path: String,
    pub received_bytes: i64,
    pub total_bytes: i64,
    pub state: DownloadState,
    pub error: String,
    pub message: String,
    pub book_id: String,
}

#[derive(Debug, Clone)]
pub enum DownloadEvent {
    JobChanged(String),
    Completed(String),
    CoverReady(String, String),
    BookImportFinished(String, bool, String, String),
    CancelRequested(String),
}

pub struct DownloadManager {
    import_service: Option<Rc<ImportService>>,
    staging_dir: String,
    downloads_dir: String,
    chooser: Option<Chooser>,
    jobs: HashMap<String, DownloadJob>,
    listeners: Vec<Box<dyn Fn(&DownloadEvent)>>,
}

fn absolute_clean(path: &str) -> String {
    let pb = PathBuf::from(path);
    let abs = if pb.is_absolute() {
        pb
    } else {
        std::env::current_dir().map(|c| c.join(&pb)).unwrap_or(pb)
    };
    let mut parts: Vec<Component> = Vec::new();
    for c in abs.components() {
        match c {
            Component::CurDir => {}
            Component::ParentDir => {
                if parts.len() > 1 {
                    parts.pop();
                }
            }
            other => parts.push(other),
        }
    }
    PathBuf::from_iter(parts).to_string_lossy().to_string()
}

impl DownloadManager {
    pub fn new(
        import_service: Option<Rc<ImportService>>,
        _covers: Rc<CoverManager>,
        staging_dir: &str,
        downloads_dir: &str,
    ) -> Self {
        let _ = fs::create_dir_all(staging_dir);
        let _ = fs::create_dir_all(downloads_dir);
        let dm = Self {
            import_service,
            staging_dir: absolute_clean(staging_dir),
            downloads_dir: absolute_clean(downloads_dir),
            chooser: None,
            jobs: HashMap::new(),
            listeners: Vec::new(),
        };
        // Clean up staging directories left behind by an earlier crashed session.
        let container = Path::new(&dm.staging_dir).join("downloads");
        if let Ok(rd) = fs::read_dir(&container) {
            let staging_clean = dm.staging_dir.clone();
            for e in rd.flatten() {
                let p = e.path();
                let clean = absolute_clean(&p.to_string_lossy());
                if !clean.starts_with(&format!("{}/", staging_clean)) {
                    continue;
                }
                let is_symlink = fs::symlink_metadata(&p)
                    .map(|m| m.file_type().is_symlink())
                    .unwrap_or(false);
                if is_symlink {
                    let _ = fs::remove_file(&p);
                } else {
                    let _ = fs::remove_dir_all(&p);
                }
            }
            let _ = fs::remove_dir(&container);
        }
        dm
    }

    pub fn add_listener<F: Fn(&DownloadEvent) + 'static>(&mut self, f: F) {
        self.listeners.push(Box::new(f));
    }

    fn emit(&self, event: DownloadEvent) {
        for l in &self.listeners {
            l(&event);
        }
    }

    pub fn set_import_chooser(&mut self, chooser: Chooser) {
        self.chooser = Some(chooser);
    }

    pub fn sanitize_file_name(suggested: &str) -> String {
        let s = suggested.replace('\\', "/");
        let mut s = s.rsplit('/').next().unwrap_or("").trim().to_string();
        let mut clean = String::new();
        for c in s.chars() {
            let u = c as u32;
            if u < 0x20 || u == 0x7F {
                continue;
            }
            if matches!(c, '<' | '>' | ':' | '"' | '|' | '?' | '*') {
                clean.push('_');
            } else {
                clean.push(c);
            }
        }
        while clean.starts_with('.') {
            clean.remove(0);
        }
        while clean.ends_with('.') || clean.ends_with(' ') {
            clean.pop();
        }
        s = clean;
        let chars: Vec<char> = s.chars().collect();
        if chars.len() > 120 {
            let suffix = Path::new(&s)
                .extension()
                .map(|e| e.to_string_lossy().to_string())
                .unwrap_or_default();
            if !suffix.is_empty() && suffix.len() < 15 {
                let keep = 120 - suffix.len() - 1;
                let prefix: String = chars.iter().take(keep).collect();
                s = format!("{}.{}", prefix.trim_end_matches('.'), suffix);
            } else {
                s = chars.iter().take(120).collect();
            }
        }
        if s.is_empty() || s == "." || s == ".." {
            s = "download".to_string();
        }
        s = s.replace('/', "_").replace('\\', "_");
        s
    }

    pub fn max_download_bytes(purpose: DownloadPurpose) -> i64 {
        match purpose {
            DownloadPurpose::Cover => 25 * 1024 * 1024,
            DownloadPurpose::Book => 3 * 1024 * 1024 * 1024,
        }
    }

    fn remove_job_dir_safe(&self, dir: &str) -> bool {
        if dir.is_empty() {
            return false;
        }
        let staging_clean = absolute_clean(&self.staging_dir);
        let dir_clean = absolute_clean(dir);
        if !dir_clean.starts_with(&format!("{}/", staging_clean)) {
            return false;
        }
        let ok = fs::remove_dir_all(&dir_clean).is_ok();
        let _ = fs::remove_dir(Path::new(&self.staging_dir).join("downloads"));
        ok
    }

    pub fn register_staging_download(
        &mut self,
        suggested_name: &str,
        purpose: DownloadPurpose,
        source_url: &str,
    ) -> String {
        let id = Uuid::new_v4().to_string();
        let safe_name = Self::sanitize_file_name(suggested_name);
        let staging_dir = Path::new(&self.staging_dir)
            .join("downloads")
            .join(&id)
            .to_string_lossy()
            .to_string();
        let staging_path = Path::new(&staging_dir)
            .join(&safe_name)
            .to_string_lossy()
            .to_string();
        let _ = fs::create_dir_all(&staging_dir);
        let job = DownloadJob {
            id: id.clone(),
            purpose,
            source_url: source_url.to_string(),
            suggested_name: suggested_name.to_string(),
            safe_name,
            staging_dir,
            staging_path,
            saved_path: String::new(),
            received_bytes: 0,
            total_bytes: -1,
            state: DownloadState::Active,
            error: String::new(),
            message: String::new(),
            book_id: String::new(),
        };
        self.jobs.insert(id.clone(), job);
        self.emit(DownloadEvent::JobChanged(id.clone()));
        id
    }

    pub fn update_progress(&mut self, job_id: &str, received: i64, total: i64) {
        let (purpose, staging_dir, max_bytes) = {
            let Some(job) = self.jobs.get_mut(job_id) else {
                return;
            };
            if job.state != DownloadState::Active {
                return;
            }
            job.received_bytes = received.max(0);
            job.total_bytes = total;
            (
                job.purpose,
                job.staging_dir.clone(),
                Self::max_download_bytes(job.purpose),
            )
        };
        if received.max(0) > max_bytes {
            let msg = format!(
                "Download is te groot (limiet {} MB).",
                max_bytes / (1024 * 1024)
            );
            if let Some(job) = self.jobs.get_mut(job_id) {
                job.state = DownloadState::Failed;
                job.error = msg.clone();
                job.message = msg.clone();
            }
            self.remove_job_dir_safe(&staging_dir);
            self.emit(DownloadEvent::CancelRequested(job_id.to_string()));
            self.emit(DownloadEvent::JobChanged(job_id.to_string()));
            self.emit(DownloadEvent::Completed(job_id.to_string()));
            if purpose == DownloadPurpose::Book {
                self.emit(DownloadEvent::BookImportFinished(
                    job_id.to_string(),
                    false,
                    msg,
                    String::new(),
                ));
            }
            return;
        }
        self.emit(DownloadEvent::JobChanged(job_id.to_string()));
    }

    pub fn start_download(
        &mut self,
        url: &str,
        suggested_name: &str,
        purpose: DownloadPurpose,
    ) -> String {
        if !url.starts_with("http://") && !url.starts_with("https://") {
            return String::new();
        }
        let id = self.register_staging_download(suggested_name, purpose, url);
        let staging_path = match self.jobs.get(&id) {
            Some(j) => j.staging_path.clone(),
            None => return id,
        };
        let max_bytes = Self::max_download_bytes(purpose);
        match download_http_to_file(url, &staging_path, max_bytes) {
            Ok(_) => self.finish_download(&id, true, ""),
            Err(e) => self.finish_download(&id, false, &e),
        }
        id
    }

    fn keep_as_regular_file(&mut self, job_id: &str) -> Option<String> {
        let (staging_path, safe_name, id) = {
            let job = self.jobs.get(job_id)?;
            (
                job.staging_path.clone(),
                job.safe_name.clone(),
                job.id.clone(),
            )
        };
        if !Path::new(&staging_path).exists() {
            return None;
        }
        if fs::create_dir_all(&self.downloads_dir).is_err() {
            return None;
        }
        let name = Self::sanitize_file_name(&safe_name);
        let mut dest = Path::new(&self.downloads_dir)
            .join(&name)
            .to_string_lossy()
            .to_string();
        if Path::new(&dest).exists() {
            let base = Path::new(&name)
                .file_stem()
                .map(|s| s.to_string_lossy().to_string())
                .unwrap_or_else(|| name.clone());
            let ext = Path::new(&name)
                .extension()
                .map(|e| format!(".{}", e.to_string_lossy()))
                .unwrap_or_default();
            let short_id: String = id.chars().take(8).collect();
            dest = Path::new(&self.downloads_dir)
                .join(format!("{}-{}{}", base, short_id, ext))
                .to_string_lossy()
                .to_string();
        }
        if fs::rename(&staging_path, &dest).is_err() {
            if fs::copy(&staging_path, &dest).is_err() {
                return None;
            }
            let _ = fs::remove_file(&staging_path);
        }
        if let Some(job) = self.jobs.get_mut(job_id) {
            job.saved_path = dest.clone();
        }
        Some(format!(
            "Geen bruikbaar DAISY 2.02-bestand. Het bestand is als gewoon bestand bewaard: {}",
            dest
        ))
    }

    fn fail_active_job(&mut self, job_id: &str, error: &str, keep_file: bool, custom_prefix: bool) {
        let (purpose, staging_dir, error_msg) = {
            let Some(job) = self.jobs.get_mut(job_id) else {
                return;
            };
            if job.state != DownloadState::Active {
                return;
            }
            job.state = DownloadState::Failed;
            job.error = if error.is_empty() {
                "download mislukt".to_string()
            } else {
                error.to_string()
            };
            job.message = job.error.clone();
            (job.purpose, job.staging_dir.clone(), job.error.clone())
        };
        if keep_file {
            if let Some(saved_msg) = self.keep_as_regular_file(job_id) {
                if let Some(job) = self.jobs.get_mut(job_id) {
                    if custom_prefix {
                        job.message = format!(
                            "Geen bruikbaar DAISY 2.02-bestand: {} Het bestand is bewaard: {}",
                            error_msg, job.saved_path
                        );
                    } else {
                        job.message = saved_msg;
                    }
                }
            } else if let Some(job) = self.jobs.get_mut(job_id) {
                if custom_prefix {
                    job.message = format!("Geen bruikbaar DAISY 2.02-bestand: {}", error_msg);
                }
            }
        }
        let final_message = self
            .jobs
            .get(job_id)
            .map(|j| j.message.clone())
            .unwrap_or_default();
        self.remove_job_dir_safe(&staging_dir);
        self.emit(DownloadEvent::JobChanged(job_id.to_string()));
        self.emit(DownloadEvent::Completed(job_id.to_string()));
        if purpose == DownloadPurpose::Book {
            self.emit(DownloadEvent::BookImportFinished(
                job_id.to_string(),
                false,
                final_message,
                String::new(),
            ));
        }
    }

    pub fn finish_download(&mut self, job_id: &str, success: bool, error: &str) {
        let info = {
            let Some(job) = self.jobs.get(job_id) else {
                return;
            };
            if job.state != DownloadState::Active {
                return;
            }
            (
                job.purpose,
                job.staging_path.clone(),
                job.staging_dir.clone(),
            )
        };
        let (purpose, staging_path, staging_dir) = info;
        if !success {
            self.fail_active_job(job_id, error, false, false);
            return;
        }
        let file_size = fs::metadata(&staging_path)
            .map(|m| m.len() as i64)
            .unwrap_or(-1);
        if file_size <= 0 {
            self.fail_active_job(
                job_id,
                "download leverde geen bruikbaar bestand op",
                false,
                false,
            );
            return;
        }
        if let Some(job) = self.jobs.get_mut(job_id) {
            if job.received_bytes == 0 {
                job.received_bytes = file_size;
            }
            if job.total_bytes < 0 {
                job.total_bytes = file_size;
            }
        }

        if purpose == DownloadPurpose::Cover {
            match load_validated_image(&staging_path, &CoverLimits::default()) {
                Ok(_) => {
                    if let Some(job) = self.jobs.get_mut(job_id) {
                        job.state = DownloadState::Completed;
                        job.message =
                            "Afbeelding gedownload; klaar om als omslag te gebruiken.".to_string();
                    }
                    self.emit(DownloadEvent::JobChanged(job_id.to_string()));
                    self.emit(DownloadEvent::CoverReady(job_id.to_string(), staging_path));
                    self.emit(DownloadEvent::Completed(job_id.to_string()));
                }
                Err(e) => {
                    let msg = format!("Geen geldige afbeelding (alleen JPEG, PNG of WebP): {}", e);
                    self.fail_active_job(job_id, &msg, false, false);
                }
            }
            return;
        }

        // Purpose Book: determine real file type from content.
        let mut header = [0u8; 4];
        let mut read_n = 0usize;
        if let Ok(mut f) = File::open(&staging_path) {
            read_n = f.read(&mut header).unwrap_or(0);
        }
        if read_n < 4 || !is_zip_data(&header[..read_n]) {
            self.fail_active_job(job_id, "Geen bruikbaar DAISY 2.02-bestand.", true, false);
            return;
        }
        let Some(import) = self.import_service.clone() else {
            self.fail_active_job(job_id, "importservice is niet beschikbaar", false, false);
            return;
        };
        let res = import.import_path(&staging_path, self.chooser.as_ref());
        if res.ok {
            let final_message = if res.message.is_empty() {
                "Boek geïmporteerd.".to_string()
            } else {
                res.message.clone()
            };
            if let Some(job) = self.jobs.get_mut(job_id) {
                job.state = DownloadState::Completed;
                job.book_id = res.book_id.clone();
                job.message = final_message.clone();
            }
            self.remove_job_dir_safe(&staging_dir);
            self.emit(DownloadEvent::JobChanged(job_id.to_string()));
            self.emit(DownloadEvent::Completed(job_id.to_string()));
            self.emit(DownloadEvent::BookImportFinished(
                job_id.to_string(),
                true,
                final_message,
                res.book_id,
            ));
            return;
        }
        let err = if res.error.is_empty() {
            "Geen bruikbaar DAISY 2.02-bestand.".to_string()
        } else {
            res.error
        };
        self.fail_active_job(job_id, &err, true, true);
    }

    pub fn cancel_download(&mut self, job_id: &str) {
        let (staging_dir, still_active) = {
            let Some(job) = self.jobs.get_mut(job_id) else {
                return;
            };
            if job.state != DownloadState::Active {
                return;
            }
            job.state = DownloadState::Cancelled;
            job.message = "Download geannuleerd.".to_string();
            (job.staging_dir.clone(), true)
        };
        if !still_active {
            return;
        }
        self.emit(DownloadEvent::CancelRequested(job_id.to_string()));
        self.remove_job_dir_safe(&staging_dir);
        self.emit(DownloadEvent::JobChanged(job_id.to_string()));
        self.emit(DownloadEvent::Completed(job_id.to_string()));
    }

    pub fn cleanup_job_files(&mut self, job_id: &str) {
        let active = self
            .jobs
            .get(job_id)
            .map(|j| j.state == DownloadState::Active)
            .unwrap_or(false);
        if active {
            self.cancel_download(job_id);
        }
        let Some(job) = self.jobs.get(job_id) else {
            return;
        };
        let staging_dir = job.staging_dir.clone();
        let saved_path = job.saved_path.clone();
        let purpose = job.purpose;
        self.remove_job_dir_safe(&staging_dir);
        if !saved_path.is_empty()
            && Path::new(&saved_path).exists()
            && purpose == DownloadPurpose::Cover
        {
            let _ = fs::remove_file(&saved_path);
        }
    }

    pub fn job(&self, job_id: &str) -> Option<DownloadJob> {
        self.jobs.get(job_id).cloned()
    }

    pub fn jobs(&self) -> Vec<DownloadJob> {
        let mut out: Vec<DownloadJob> = self.jobs.values().cloned().collect();
        out.sort_by(|a, b| a.id.cmp(&b.id));
        out
    }
}

impl Drop for DownloadManager {
    fn drop(&mut self) {
        let dirs: Vec<String> = self.jobs.values().map(|j| j.staging_dir.clone()).collect();
        for d in dirs {
            self.remove_job_dir_safe(&d);
        }
    }
}

struct ParsedUrl {
    host: String,
    port: u16,
    path: String,
    host_header: String,
}

fn parse_http_url(url: &str) -> Result<ParsedUrl, String> {
    let rest = url
        .strip_prefix("http://")
        .ok_or_else(|| "alleen http-downloads worden ondersteund".to_string())?;
    let (host_port, path) = match rest.find('/') {
        Some(i) => (&rest[..i], &rest[i..]),
        None => (rest, "/"),
    };
    if host_port.is_empty() {
        return Err("ongeldige URL".to_string());
    }
    let (host, port) = if let Some((h, p)) = host_port.rsplit_once(':') {
        if let Ok(port) = p.parse::<u16>() {
            (h.to_string(), port)
        } else {
            (host_port.to_string(), 80)
        }
    } else {
        (host_port.to_string(), 80)
    };
    Ok(ParsedUrl {
        host,
        port,
        path: path.to_string(),
        host_header: host_port.to_string(),
    })
}

fn download_http_to_file(url: &str, dest: &str, max_bytes: i64) -> Result<i64, String> {
    let mut current = url.to_string();
    for _ in 0..8 {
        if current.starts_with("https://") {
            let status = crate::external_command("curl")
                .args([
                    "-L",
                    "--fail",
                    "--silent",
                    "--show-error",
                    "--max-time",
                    "30",
                    "-A",
                    "DaisyLinux/1.0",
                    "--max-filesize",
                    &max_bytes.to_string(),
                    "-o",
                    dest,
                    &current,
                ])
                .status()
                .map_err(|_| {
                    "HTTPS-download kon niet worden gestart (curl ontbreekt)".to_string()
                })?;
            if !status.success() {
                let _ = fs::remove_file(dest);
                return Err("HTTPS-download mislukt".to_string());
            }
            let size = fs::metadata(dest).map(|m| m.len() as i64).unwrap_or(0);
            if size <= 0 {
                return Err("download leverde geen bruikbaar bestand op".to_string());
            }
            if size > max_bytes {
                let _ = fs::remove_file(dest);
                return Err(format!(
                    "Download is te groot (limiet {} MB).",
                    max_bytes / (1024 * 1024)
                ));
            }
            return Ok(size);
        }
        let parsed = parse_http_url(&current)?;
        let addr = format!("{}:{}", parsed.host, parsed.port);
        let mut stream =
            TcpStream::connect(&addr).map_err(|e| format!("verbinding mislukt: {}", e))?;
        let _ = stream.set_read_timeout(Some(Duration::from_secs(30)));
        let _ = stream.set_write_timeout(Some(Duration::from_secs(30)));
        let request = format!("GET {} HTTP/1.1\r\nHost: {}\r\nUser-Agent: DaisyLinux/0.1\r\nConnection: close\r\n\r\n",
                              parsed.path, parsed.host_header);
        stream
            .write_all(request.as_bytes())
            .map_err(|e| format!("verzoek mislukt: {}", e))?;
        let mut reader = BufReader::new(stream);
        let mut status_line = String::new();
        reader
            .read_line(&mut status_line)
            .map_err(|e| format!("antwoord kon niet worden gelezen: {}", e))?;
        let mut parts = status_line.split_whitespace();
        let _http = parts.next();
        let status: i32 = parts.next().and_then(|s| s.parse().ok()).unwrap_or(0);
        let mut headers: HashMap<String, String> = HashMap::new();
        loop {
            let mut line = String::new();
            let n = reader
                .read_line(&mut line)
                .map_err(|e| format!("antwoord kon niet worden gelezen: {}", e))?;
            if n == 0 || line == "\r\n" || line == "\n" {
                break;
            }
            if let Some((k, v)) = line.split_once(':') {
                headers.insert(k.trim().to_lowercase(), v.trim().to_string());
            }
        }
        if matches!(status, 301 | 302 | 303 | 307 | 308) {
            let location = headers
                .get("location")
                .cloned()
                .ok_or_else(|| "omleiding zonder Location".to_string())?;
            current = if location.starts_with("http://") || location.starts_with("https://") {
                location
            } else if location.starts_with('/') {
                format!("http://{}:{}{}", parsed.host, parsed.port, location)
            } else {
                let base = parsed.path.rsplit_once('/').map(|(b, _)| b).unwrap_or("");
                format!(
                    "http://{}:{}{}/{}",
                    parsed.host, parsed.port, base, location
                )
            };
            continue;
        }
        if status != 200 {
            return Err(format!("HTTP-status {}", status));
        }
        let mut file =
            File::create(dest).map_err(|e| format!("kan stagingbestand niet aanmaken: {}", e))?;
        let mut received: i64 = 0;
        let mut buf = [0u8; 64 * 1024];
        loop {
            let n = reader
                .read(&mut buf)
                .map_err(|e| format!("download mislukt: {}", e))?;
            if n == 0 {
                break;
            }
            received += n as i64;
            if received > max_bytes {
                return Err(format!(
                    "Download is te groot (limiet {} MB).",
                    max_bytes / (1024 * 1024)
                ));
            }
            file.write_all(&buf[..n])
                .map_err(|e| format!("schrijffout tijdens download: {}", e))?;
        }
        file.flush()
            .map_err(|e| format!("schrijffout tijdens download: {}", e))?;
        return Ok(received);
    }
    Err("te veel omleidingen".to_string())
}
