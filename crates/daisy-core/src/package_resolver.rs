use crate::encoding::decode_ncc_bytes;
use crate::natural_sort::natural_less;
use crate::ncc_parser::parse_ncc;
use crate::uri::find_case_insensitive_file;
use std::fs;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PackageKind {
    Unknown,
    Daisy202,
    Daisy3,
    Epub,
}

#[derive(Debug, Clone, Default)]
pub struct PackageAnalysis {
    pub ok: bool,
    pub kind: Option<PackageKind>,
    pub error: String,
    pub root_dir: String,
    pub ncc_rel_path: String,
    pub candidate_roots: Vec<String>,
    pub candidate_titles: Vec<String>,
}

impl PackageAnalysis {
    pub fn kind(&self) -> PackageKind {
        self.kind.unwrap_or(PackageKind::Unknown)
    }
}

fn is_ignored_path(rel: &str) -> bool {
    rel.split('/')
        .any(|p| p.starts_with('.') || p.eq_ignore_ascii_case("__MACOSX"))
}

fn clean_path_str(p: &Path) -> String {
    let mut s = p.to_string_lossy().to_string();
    while s.len() > 1 && s.ends_with('/') {
        s.pop();
    }
    if s.is_empty() {
        ".".to_string()
    } else {
        s
    }
}

fn walk_files(root: &Path, dir: &Path, out: &mut Vec<PathBuf>) {
    let Ok(entries) = fs::read_dir(dir) else {
        return;
    };
    for e in entries.flatten() {
        let p = e.path();
        let Ok(ft) = fs::symlink_metadata(&p).map(|m| m.file_type()) else {
            continue;
        };
        if ft.is_symlink() {
            continue;
        }
        if ft.is_dir() {
            walk_files(root, &p, out);
        } else if ft.is_file() {
            out.push(p);
        }
    }
}

fn index_files(dir: &str) -> Vec<(String, PathBuf)> {
    let root = PathBuf::from(dir);
    let mut all = Vec::new();
    walk_files(&root, &root, &mut all);
    let mut out: Vec<(String, PathBuf)> = Vec::new();
    for p in all {
        let rel = p
            .strip_prefix(&root)
            .map(|r| r.to_string_lossy().replace('\\', "/"))
            .unwrap_or_default();
        if is_ignored_path(&rel) {
            continue;
        }
        out.push((rel, p));
    }
    out.sort_by(|a, b| {
        if a.0 == b.0 {
            std::cmp::Ordering::Equal
        } else if natural_less(&a.0, &b.0) {
            std::cmp::Ordering::Less
        } else {
            std::cmp::Ordering::Greater
        }
    });
    out
}

pub fn find_book_roots(dir: &str) -> Vec<String> {
    if !Path::new(dir).exists() {
        return Vec::new();
    }
    let root_ncc = find_case_insensitive_file(dir, "ncc.html");
    if !root_ncc.is_empty() && root_ncc.eq_ignore_ascii_case("ncc.html") {
        return vec![clean_path_str(Path::new(dir))];
    }
    let files = index_files(dir);
    let mut roots: Vec<String> = Vec::new();
    let mut seen: std::collections::HashSet<String> = std::collections::HashSet::new();
    for (rel, p) in files {
        if !p
            .file_name()
            .map(|n| n.to_string_lossy().eq_ignore_ascii_case("ncc.html"))
            .unwrap_or(false)
        {
            continue;
        }
        let _ = rel;
        if let Some(parent) = p.parent() {
            let root = clean_path_str(parent);
            if seen.insert(root.to_lowercase()) {
                roots.push(root);
            }
        }
    }
    let base = Path::new(dir);
    roots.sort_by(|a, b| {
        let ra = Path::new(a)
            .strip_prefix(base)
            .map(|x| x.to_string_lossy().to_string())
            .unwrap_or_default();
        let rb = Path::new(b)
            .strip_prefix(base)
            .map(|x| x.to_string_lossy().to_string())
            .unwrap_or_default();
        if ra == rb {
            std::cmp::Ordering::Equal
        } else if natural_less(&ra, &rb) {
            std::cmp::Ordering::Less
        } else {
            std::cmp::Ordering::Greater
        }
    });
    roots
}

pub fn sniff_package_kind(dir: &str) -> PackageKind {
    let base = Path::new(dir);
    if let Ok(bytes) = fs::read(base.join("mimetype")) {
        let m = String::from_utf8_lossy(&bytes[..bytes.len().min(200)])
            .trim()
            .to_string();
        if m == "application/epub+zip" {
            return PackageKind::Epub;
        }
    }
    if base.join("META-INF/container.xml").exists() {
        return PackageKind::Epub;
    }
    let files = index_files(dir);
    let mut has_opc = false;
    let mut has_ncc = false;
    let mut has_ncx = false;
    for (rel, p) in files {
        let _ = rel;
        let name = p
            .file_name()
            .map(|n| n.to_string_lossy().to_lowercase())
            .unwrap_or_default();
        if name == "ncc.html" {
            has_ncc = true;
        } else if name.ends_with(".opf") {
            has_opc = true;
        } else if name.ends_with(".ncx") {
            has_ncx = true;
        }
    }
    if has_ncc {
        return PackageKind::Daisy202;
    }
    if has_opc || has_ncx {
        return PackageKind::Daisy3;
    }
    PackageKind::Unknown
}

fn read_ncc_title(ncc_abs: &Path) -> String {
    let Ok(bytes) = fs::read(ncc_abs) else {
        return String::new();
    };
    let html = decode_ncc_bytes(&bytes, None);
    let root = ncc_abs
        .parent()
        .map(|p| p.to_string_lossy().to_string())
        .unwrap_or_default();
    let ncc = parse_ncc(&html, &root, "ncc.html");
    ncc.meta.title
}

pub fn analyze_package_directory(dir: &str) -> PackageAnalysis {
    let mut a = PackageAnalysis::default();
    let path = Path::new(dir);
    if !path.exists() || !path.is_dir() {
        a.error = "de opgegeven map bestaat niet".to_string();
        return a;
    }
    let root_ncc = find_case_insensitive_file(dir, "ncc.html");
    if !root_ncc.is_empty() && root_ncc.eq_ignore_ascii_case("ncc.html") {
        a.ok = true;
        a.kind = Some(PackageKind::Daisy202);
        a.root_dir = clean_path_str(path);
        a.ncc_rel_path = root_ncc;
        return a;
    }
    a.kind = Some(sniff_package_kind(dir));
    let roots = find_book_roots(dir);
    if roots.is_empty() {
        a.error = match a.kind() {
            PackageKind::Epub => "Dit is een EPUB-bestand. EPUB wordt niet ondersteund; alleen DAISY 2.02-boeken kunnen worden geïmporteerd.".to_string(),
            PackageKind::Daisy3 => "Dit lijkt een DAISY 3/DTBook-pakket. Alleen DAISY 2.02 wordt ondersteund.".to_string(),
            _ => "Geen bruikbaar DAISY 2.02-pakket gevonden (ncc.html ontbreekt).".to_string(),
        };
        return a;
    }
    if roots.len() == 1 {
        a.ok = true;
        a.kind = Some(PackageKind::Daisy202);
        a.root_dir = roots[0].clone();
        a.ncc_rel_path = find_case_insensitive_file(&a.root_dir, "ncc.html");
        return a;
    }
    a.candidate_roots = roots.clone();
    for root in &roots {
        let ncc_rel = find_case_insensitive_file(root, "ncc.html");
        let mut title = String::new();
        if !ncc_rel.is_empty() {
            title = read_ncc_title(&Path::new(root).join(&ncc_rel));
        }
        if title.is_empty() {
            title = Path::new(root)
                .file_name()
                .map(|n| n.to_string_lossy().to_string())
                .unwrap_or_default();
        }
        a.candidate_titles.push(title);
    }
    a.kind = Some(PackageKind::Daisy202);
    a.ok = true;
    a.error.clear();
    a
}
