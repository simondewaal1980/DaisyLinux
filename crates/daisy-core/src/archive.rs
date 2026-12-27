use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};

#[derive(Debug, Clone)]
pub struct ArchiveLimits {
    pub max_total_bytes: u64,
    pub max_entry_bytes: u64,
    pub max_entries: usize,
    pub max_compression_ratio: f64,
}

impl Default for ArchiveLimits {
    fn default() -> Self {
        Self {
            max_total_bytes: 2 * 1024 * 1024 * 1024,
            max_entry_bytes: 512 * 1024 * 1024,
            max_entries: 20_000,
            max_compression_ratio: 200.0,
        }
    }
}

#[derive(Debug, Clone, Default)]
pub struct ExtractResult {
    pub ok: bool,
    pub error: String,
    pub entries: i32,
    pub total_bytes: i64,
}

/// Content-based ZIP detection.
pub fn is_zip_data(data: &[u8]) -> bool {
    if data.len() < 4 {
        return false;
    }
    data[0] == b'P' && data[1] == b'K' && matches!((data[2], data[3]), (3, 4) | (5, 6) | (7, 8))
}

fn normalize_entry_path(raw: &str) -> Result<String, String> {
    if raw.is_empty() {
        return Err("leeg pad in archief".to_string());
    }
    for c in raw.chars() {
        let u = c as u32;
        if u == 0 || (u < 0x20 && c != '\n' && c != '\r') {
            return Err("ongeldig teken in archiefpad".to_string());
        }
    }
    let p = raw.replace('\\', "/");
    if p.starts_with('/') {
        return Err(format!("absoluut pad in archief geweigerd: {}", raw));
    }
    let pb = p.as_bytes();
    if pb.len() >= 2 && pb[1] == b':' && pb[0].is_ascii_alphabetic() {
        return Err(format!("schijfpad in archief geweigerd: {}", raw));
    }
    let is_dir = p.ends_with('/');
    let mut out: Vec<&str> = Vec::new();
    for part in p.split('/').filter(|s| !s.is_empty()) {
        if part == "." {
            continue;
        }
        if part == ".." {
            return Err(format!("padverwijzing '..' in archief geweigerd: {}", raw));
        }
        out.push(part);
    }
    if out.is_empty() {
        return Err(format!("leeg genormaliseerd pad in archief: {}", raw));
    }
    let mut result = out.join("/");
    if is_dir {
        result.push('/');
    }
    Ok(result)
}

fn check_duplicate_entries(zip_path: &str) -> Result<(), String> {
    let mut file =
        File::open(zip_path).map_err(|e| format!("ZIP-bestand kan niet worden geopend: {}", e))?;
    let len = file.seek(SeekFrom::End(0)).map_err(|e| e.to_string())?;
    let tail_len = len.min(65557);
    file.seek(SeekFrom::Start(len - tail_len))
        .map_err(|e| e.to_string())?;
    let mut tail = vec![0u8; tail_len as usize];
    file.read_exact(&mut tail).map_err(|e| e.to_string())?;
    let Some(eocd_rel) = (0..tail.len().saturating_sub(21))
        .rev()
        .find(|&i| &tail[i..i + 4] == b"PK\x05\x06")
    else {
        return Ok(());
    };
    let e = eocd_rel;
    let entries = u16::from_le_bytes([tail[e + 10], tail[e + 11]]) as usize;
    let cd_size =
        u32::from_le_bytes([tail[e + 12], tail[e + 13], tail[e + 14], tail[e + 15]]) as usize;
    let cd_offset =
        u32::from_le_bytes([tail[e + 16], tail[e + 17], tail[e + 18], tail[e + 19]]) as usize;
    if cd_offset as u64 + cd_size as u64 > len {
        return Ok(());
    }
    file.seek(SeekFrom::Start(cd_offset as u64))
        .map_err(|e| e.to_string())?;
    let mut central = vec![0u8; cd_size];
    file.read_exact(&mut central).map_err(|e| e.to_string())?;
    let mut pos = 0usize;
    let mut seen: std::collections::HashSet<String> = std::collections::HashSet::new();
    for _ in 0..entries {
        if pos + 46 > central.len() || &central[pos..pos + 4] != b"PK\x01\x02" {
            break;
        }
        let name_len = u16::from_le_bytes([central[pos + 28], central[pos + 29]]) as usize;
        let extra_len = u16::from_le_bytes([central[pos + 30], central[pos + 31]]) as usize;
        let comment_len = u16::from_le_bytes([central[pos + 32], central[pos + 33]]) as usize;
        if pos + 46 + name_len > central.len() {
            break;
        }
        let name = String::from_utf8_lossy(&central[pos + 46..pos + 46 + name_len]).to_string();
        if let Ok(norm) = normalize_entry_path(&name) {
            let key = norm.trim_end_matches('/').to_lowercase();
            if !seen.insert(key) {
                return Err(format!("dubbele entry in archief geweigerd: {}", name));
            }
        }
        pos += 46 + name_len + extra_len + comment_len;
    }
    Ok(())
}

pub fn extract_zip(zip_path: &str, dest_dir: &str, limits: &ArchiveLimits) -> ExtractResult {
    let mut result = ExtractResult::default();
    if !Path::new(zip_path).exists() {
        result.error = format!("ZIP-bestand niet gevonden: {}", zip_path);
        return result;
    }
    if let Err(_) = fs::create_dir_all(dest_dir) {
        result.error = "kan stagingmap niet aanmaken".to_string();
        return result;
    }
    let Ok(dest_canonical) = fs::canonicalize(dest_dir) else {
        result.error = "stagingmap is ongeldig".to_string();
        return result;
    };
    if let Err(e) = check_duplicate_entries(zip_path) {
        result.error = e;
        return result;
    }
    let file = match File::open(zip_path) {
        Ok(f) => f,
        Err(e) => {
            result.error = format!("ZIP-bestand kan niet worden geopend: {}", e);
            return result;
        }
    };
    let mut archive = match zip::ZipArchive::new(file) {
        Ok(a) => a,
        Err(e) => {
            result.error = format!("archief kon niet worden gelezen: {}", e);
            return result;
        }
    };

    let mut seen_paths: std::collections::HashSet<String> = std::collections::HashSet::new();
    let mut total_bytes: u64 = 0;
    let entry_total = archive.len();
    for i in 0..entry_total {
        let count = i + 1;
        if count > limits.max_entries {
            result.error = format!("te veel entries in archief (limiet {})", limits.max_entries);
            return result;
        }
        let mut entry = match archive.by_index(i) {
            Ok(e) => e,
            Err(e) => {
                result.error = format!("archief kon niet worden gelezen: {}", e);
                return result;
            }
        };
        let raw_name = entry.name().to_string();
        let normalized = match normalize_entry_path(&raw_name) {
            Ok(v) => v,
            Err(e) => {
                result.error = e;
                return result;
            }
        };

        if let Some(mode) = entry.unix_mode() {
            let ft = mode & 0o170000;
            if ft == 0o120000 {
                result.error = format!("symlink of hardlink in archief geweigerd: {}", normalized);
                return result;
            }
            if ft != 0 && ft != 0o100000 && ft != 0o040000 {
                result.error = format!(
                    "niet-regulier bestandstype in archief geweigerd: {}",
                    normalized
                );
                return result;
            }
        }

        let is_dir = entry.is_dir() || normalized.ends_with('/');
        let dedupe_path = normalized.trim_end_matches('/').to_string();
        let key = dedupe_path.to_lowercase();
        if !seen_paths.insert(key) {
            result.error = format!("dubbele entry in archief geweigerd: {}", normalized);
            return result;
        }
        let clean_abs: PathBuf = dest_canonical.join(&dedupe_path);
        // Lexical safety check: component-based join has no traversal at this point.
        if !clean_abs.starts_with(&dest_canonical) {
            result.error = format!("pad buiten stagingmap geweigerd: {}", normalized);
            return result;
        }
        if is_dir {
            if let Err(e) = fs::create_dir_all(&clean_abs) {
                result.error = format!("map kon niet worden aangemaakt: {} ({})", dedupe_path, e);
                return result;
            }
            continue;
        }

        let declared = entry.size();
        if declared > limits.max_entry_bytes {
            result.error = format!("bestand te groot in archief: {}", normalized);
            return result;
        }
        if total_bytes + declared > limits.max_total_bytes {
            result.error = format!(
                "totale uitpaklimiet overschreden (limiet {} bytes)",
                limits.max_total_bytes
            );
            return result;
        }
        if declared > 64 * 1024 {
            let compressed = entry.compressed_size();
            let ratio = if compressed > 0 {
                declared as f64 / compressed as f64
            } else {
                1.0
            };
            if ratio > limits.max_compression_ratio {
                result.error = format!(
                    "verdachte compressieverhouding ({:.1}:1) bij {}",
                    ratio, normalized
                );
                return result;
            }
        }
        if let Some(parent) = clean_abs.parent() {
            if let Err(e) = fs::create_dir_all(parent) {
                result.error = format!(
                    "map kon niet worden aangemaakt: {} ({})",
                    parent.display(),
                    e
                );
                return result;
            }
        }
        let mut out = match File::create(&clean_abs) {
            Ok(f) => f,
            Err(_) => {
                result.error = format!("kan bestand niet schrijven: {}", dedupe_path);
                return result;
            }
        };
        let mut entry_bytes: u64 = 0;
        let mut buf = [0u8; 64 * 1024];
        loop {
            let n = match entry.read(&mut buf) {
                Ok(n) => n,
                Err(e) => {
                    result.error = format!("fout bij uitpakken van {}: {}", dedupe_path, e);
                    drop(out);
                    let _ = fs::remove_file(&clean_abs);
                    return result;
                }
            };
            if n == 0 {
                break;
            }
            entry_bytes += n as u64;
            if entry_bytes > limits.max_entry_bytes
                || total_bytes + entry_bytes > limits.max_total_bytes
            {
                result.error = format!("uitpaklimiet overschreden tijdens {}", dedupe_path);
                drop(out);
                let _ = fs::remove_file(&clean_abs);
                return result;
            }
            if out.write_all(&buf[..n]).is_err() {
                result.error = format!("schrijffout bij uitpakken van {}", dedupe_path);
                drop(out);
                let _ = fs::remove_file(&clean_abs);
                return result;
            }
        }
        drop(out);
        total_bytes += entry_bytes;
    }

    result.ok = true;
    result.entries = entry_total as i32;
    result.total_bytes = total_bytes as i64;
    result
}
