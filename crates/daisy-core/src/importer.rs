use crate::archive::{extract_zip, is_zip_data, ArchiveLimits};
use crate::package_resolver::{analyze_package_directory, PackageAnalysis};
use std::fs;
use std::path::{Path, PathBuf};
use uuid::Uuid;

#[derive(Debug, Clone, Default)]
pub struct StagingResult {
    pub ok: bool,
    pub error: String,
    pub staging_dir: String,
    pub analysis: PackageAnalysis,
    pub from_zip: bool,
    pub source_path: String,
}

impl StagingResult {
    pub fn has_multiple_books(&self) -> bool {
        self.analysis.candidate_roots.len() > 1
    }
}

fn make_staging_dir(staging_parent: &str) -> Result<String, String> {
    fs::create_dir_all(staging_parent)
        .map_err(|_| format!("kan stagingmap niet aanmaken: {}", staging_parent))?;
    let dir = Path::new(staging_parent).join(format!("import-{}", Uuid::new_v4()));
    fs::create_dir_all(&dir).map_err(|_| "kan tijdelijke stagingmap niet aanmaken".to_string())?;
    Ok(dir.to_string_lossy().to_string())
}

pub fn remove_staging(staging_dir: &str, staging_parent: &str) -> bool {
    if staging_dir.is_empty() || staging_parent.is_empty() {
        return false;
    }
    let parent_clean = clean_abs(staging_parent);
    let dir_clean = clean_abs(staging_dir);
    if parent_clean.is_empty() || !dir_clean.starts_with(&format!("{}/", parent_clean)) {
        return false;
    }
    fs::remove_dir_all(&dir_clean).is_ok()
}

fn clean_abs(p: &str) -> String {
    let pb = PathBuf::from(p);
    let abs = if pb.is_absolute() {
        pb
    } else {
        std::env::current_dir().map(|c| c.join(&pb)).unwrap_or(pb)
    };
    // Lexically normalize without touching the filesystem.
    let mut out: Vec<std::ffi::OsString> = Vec::new();
    for c in abs.components() {
        use std::path::Component::*;
        match c {
            RootDir => out.push("/".into()),
            CurDir => {}
            ParentDir => {
                if out.len() > 1 {
                    out.pop();
                }
            }
            Normal(s) => out.push(s.to_os_string()),
            Prefix(s) => out.push(s.as_os_str().to_os_string()),
        }
    }
    let mut result = PathBuf::new();
    for o in out {
        result.push(o);
    }
    result.to_string_lossy().to_string()
}

fn fail_staging(mut res: StagingResult, staging_parent: &str) -> StagingResult {
    if !res.staging_dir.is_empty() {
        remove_staging(&res.staging_dir, staging_parent);
    }
    res.ok = false;
    res.staging_dir.clear();
    res
}

pub fn stage_zip(zip_path: &str, staging_parent: &str, limits: &ArchiveLimits) -> StagingResult {
    let mut res = StagingResult {
        from_zip: true,
        source_path: zip_path.to_string(),
        ..Default::default()
    };
    let path = Path::new(zip_path);
    if !path.exists() || !path.is_file() {
        res.error = format!("ZIP-bestand niet gevonden: {}", zip_path);
        return res;
    }
    if let Ok(bytes) = fs::read(zip_path).map(|b| b.into_iter().take(4).collect::<Vec<u8>>()) {
        if !is_zip_data(&bytes) {
            res.error = "Het bestand is geen geldig ZIP-archief.".to_string();
            return res;
        }
    }
    match make_staging_dir(staging_parent) {
        Ok(dir) => res.staging_dir = dir,
        Err(e) => {
            res.error = e;
            return res;
        }
    }
    let er = extract_zip(zip_path, &res.staging_dir, limits);
    if !er.ok {
        res.error = format!("Archief geweigerd: {}", er.error);
        return fail_staging(res, staging_parent);
    }
    res.analysis = analyze_package_directory(&res.staging_dir);
    if !res.analysis.ok {
        res.error = res.analysis.error.clone();
        return fail_staging(res, staging_parent);
    }
    res.ok = true;
    res
}

fn copy_tree_regular(
    src: &Path,
    dst: &Path,
    entries: &mut usize,
    total: &mut u64,
    limits: &ArchiveLimits,
) -> Result<(), String> {
    let mut stack = vec![src.to_path_buf()];
    while let Some(dir) = stack.pop() {
        let Ok(rd) = fs::read_dir(&dir) else {
            continue;
        };
        for e in rd.flatten() {
            let p = e.path();
            let rel = p
                .strip_prefix(src)
                .map(|r| r.to_string_lossy().to_string())
                .unwrap_or_default();
            let meta =
                fs::symlink_metadata(&p).map_err(|_| format!("kan bron niet lezen: {}", rel))?;
            if meta.file_type().is_symlink() {
                return Err(format!(
                    "symbolische koppeling in bronmap geweigerd: {}",
                    rel
                ));
            }
            if meta.is_dir() {
                stack.push(p);
                continue;
            }
            if !meta.is_file() {
                return Err(format!(
                    "niet-regulier bestand in bronmap geweigerd: {}",
                    rel
                ));
            }
            *entries += 1;
            if *entries > limits.max_entries {
                return Err(format!(
                    "te veel bestanden in bronmap (limiet {})",
                    limits.max_entries
                ));
            }
            if meta.len() > limits.max_entry_bytes || *total + meta.len() > limits.max_total_bytes {
                return Err("bronmap overschrijdt uitpaklimiet".to_string());
            }
            let dest = dst.join(&rel);
            if !dest.starts_with(dst) {
                return Err(format!("onveilig pad in bronmap: {}", rel));
            }
            if let Some(parent) = dest.parent() {
                fs::create_dir_all(parent)
                    .map_err(|_| "kan map niet aanmaken in staging".to_string())?;
            }
            fs::copy(&p, &dest).map_err(|_| format!("kan bestand niet kopiëren: {}", rel))?;
            *total += meta.len();
        }
    }
    Ok(())
}

pub fn stage_directory(
    source_dir: &str,
    staging_parent: &str,
    limits: &ArchiveLimits,
) -> StagingResult {
    let mut res = StagingResult {
        from_zip: false,
        source_path: source_dir.to_string(),
        ..Default::default()
    };
    if !Path::new(source_dir).is_dir() {
        res.error = format!("map niet gevonden: {}", source_dir);
        return res;
    }
    match make_staging_dir(staging_parent) {
        Ok(dir) => res.staging_dir = dir,
        Err(e) => {
            res.error = e;
            return res;
        }
    }
    if let Ok(canon) = fs::canonicalize(&res.staging_dir) {
        let mut entries = 0usize;
        let mut total = 0u64;
        if let Err(e) = copy_tree_regular(
            Path::new(source_dir),
            &canon,
            &mut entries,
            &mut total,
            limits,
        ) {
            res.error = e;
            return fail_staging(res, staging_parent);
        }
    } else {
        res.error = "stagingmap is ongeldig".to_string();
        return fail_staging(res, staging_parent);
    }
    res.analysis = analyze_package_directory(&res.staging_dir);
    if !res.analysis.ok {
        res.error = res.analysis.error.clone();
        return fail_staging(res, staging_parent);
    }
    res.ok = true;
    res
}

pub fn stage_path(path: &str, staging_parent: &str, limits: &ArchiveLimits) -> StagingResult {
    let p = Path::new(path);
    if p.is_dir() {
        stage_directory(path, staging_parent, limits)
    } else if p.is_file() {
        stage_zip(path, staging_parent, limits)
    } else {
        StagingResult {
            error: format!("pad niet gevonden: {}", path),
            ..Default::default()
        }
    }
}

pub struct PackageStager;

impl PackageStager {
    pub fn stage_zip(
        zip_path: &str,
        staging_parent: &str,
        limits: &ArchiveLimits,
    ) -> StagingResult {
        stage_zip(zip_path, staging_parent, limits)
    }
    pub fn stage_directory(
        source_dir: &str,
        staging_parent: &str,
        limits: &ArchiveLimits,
    ) -> StagingResult {
        stage_directory(source_dir, staging_parent, limits)
    }
    pub fn stage_path(path: &str, staging_parent: &str, limits: &ArchiveLimits) -> StagingResult {
        stage_path(path, staging_parent, limits)
    }
    pub fn remove_staging(staging_dir: &str, staging_parent: &str) -> bool {
        remove_staging(staging_dir, staging_parent)
    }
}
