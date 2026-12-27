use regex::Regex;
use std::fs;
use std::path::{Component, Path, PathBuf};
use std::sync::OnceLock;

#[derive(Debug, Clone, Default)]
pub struct UriResolution {
    pub ok: bool,
    pub exists: bool,
    pub escaped_root: bool,
    pub external: bool,
    pub rel_path: String,
    pub fragment: String,
    pub error: String,
}

#[derive(Debug, Clone, Default)]
pub struct SplitHref {
    pub path: String,
    pub query: String,
    pub fragment: String,
}

pub fn split_href(href: &str) -> SplitHref {
    let mut result = SplitHref::default();
    let mut s = href.trim().to_string();
    if let Some(hash) = s.find('#') {
        result.fragment = s[hash + 1..].to_string();
        s.truncate(hash);
    }
    if let Some(q) = s.find('?') {
        result.query = s[q + 1..].to_string();
        s.truncate(q);
    }
    result.path = s;
    result
}

fn hex_val(b: u8) -> Option<u8> {
    match b {
        b'0'..=b'9' => Some(b - b'0'),
        b'a'..=b'f' => Some(b - b'a' + 10),
        b'A'..=b'F' => Some(b - b'A' + 10),
        _ => None,
    }
}

/// Percent-decode a UTF-8 path/fragment (plus signs are preserved).
pub fn percent_decode(input: &str) -> String {
    if !input.contains('%') {
        return input.to_string();
    }
    let bytes = input.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            if let (Some(h), Some(l)) = (hex_val(bytes[i + 1]), hex_val(bytes[i + 2])) {
                out.push((h << 4) | l);
                i += 3;
                continue;
            }
        }
        out.push(bytes[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).to_string()
}

pub fn normalize_book_path(path: &str) -> (String, bool, bool) {
    let escaped = false;
    let mut absolute = false;
    let mut p = path.replace('\\', "/");
    if p.starts_with('/') {
        absolute = true;
        p.remove(0);
    }
    let pb = p.as_bytes();
    if pb.len() >= 2 && pb[1] == b':' && pb[0].is_ascii_alphabetic() {
        return (String::new(), true, absolute);
    }
    let mut out: Vec<&str> = Vec::new();
    for part in p.split('/').filter(|s| !s.is_empty()) {
        if part == "." {
            continue;
        }
        if part == ".." {
            if out.is_empty() {
                return (String::new(), true, absolute);
            }
            out.pop();
            continue;
        }
        if part.chars().any(|c| (c as u32) < 0x20) {
            return (String::new(), true, absolute);
        }
        out.push(part);
    }
    (out.join("/"), escaped, absolute)
}

fn has_scheme(href: &str) -> bool {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| Regex::new(r"^[A-Za-z][A-Za-z0-9+.-]*:").unwrap());
    match re.find(href) {
        Some(m) => m.as_str().len() != 2,
        None => false,
    }
}

pub fn path_is_inside_root(root: &str, candidate: &str) -> bool {
    let Ok(canon_root) = fs::canonicalize(root) else {
        return false;
    };
    let Ok(canon_candidate) = fs::canonicalize(candidate) else {
        return false;
    };
    canon_candidate == canon_root || canon_candidate.starts_with(&canon_root)
}

/// Find an existing file inside root case-insensitively; returns normalized relative path or empty.
pub fn find_case_insensitive_file(book_root: &str, rel_path: &str) -> String {
    if rel_path.is_empty() {
        return String::new();
    }
    let root = PathBuf::from(book_root);
    let exact = root.join(rel_path);
    if exact.exists() && path_is_inside_root(book_root, exact.to_str().unwrap_or("")) {
        return rel_path.replace('\\', "/");
    }
    let mut current_rel = String::new();
    let mut current_abs = root.clone();
    for part in rel_path.split(['/', '\\']).filter(|s| !s.is_empty()) {
        let mut matched: Option<String> = None;
        if current_abs.join(part).exists() {
            matched = Some(part.to_string());
        } else if let Ok(entries) = fs::read_dir(&current_abs) {
            let lower = part.to_lowercase();
            for e in entries.flatten() {
                let name = e.file_name().to_string_lossy().to_string();
                if name.to_lowercase() == lower {
                    if matched.as_ref().map(|m| name < *m).unwrap_or(true) {
                        matched = Some(name);
                    }
                }
            }
        }
        let Some(m) = matched else {
            return String::new();
        };
        current_rel = if current_rel.is_empty() {
            m.clone()
        } else {
            format!("{}/{}", current_rel, m)
        };
        current_abs = current_abs.join(m);
    }
    if !path_is_inside_root(book_root, current_abs.to_str().unwrap_or("")) {
        return String::new();
    }
    current_rel
}

pub fn resolve_book_uri(
    book_root: &str,
    base_doc_rel: &str,
    href: &str,
    must_exist: bool,
) -> UriResolution {
    let mut res = UriResolution::default();
    let split = split_href(href);
    let raw_path = split.path;
    res.fragment = percent_decode(&split.fragment);

    if raw_path.is_empty() {
        res.ok = true;
        res.rel_path = base_doc_rel.to_string();
        res.exists = Path::new(book_root).join(base_doc_rel).exists();
        return res;
    }
    if raw_path.starts_with("//") || has_scheme(&raw_path) {
        res.external = true;
        res.error = format!("externe URI niet toegestaan in boekpakket: {}", href);
        return res;
    }

    let replaced = raw_path.replace('\\', "/");
    let decoded = percent_decode(&replaced);
    let normalized = if decoded.starts_with('/') {
        normalize_book_path(&decoded)
    } else {
        let base_dir = base_doc_rel
            .rfind('/')
            .map(|i| &base_doc_rel[..i])
            .unwrap_or("");
        if base_dir.is_empty() {
            normalize_book_path(&decoded)
        } else {
            normalize_book_path(&format!("{}/{}", base_dir, decoded))
        }
    };
    let (combined, escaped, _) = normalized;
    if escaped || combined.is_empty() {
        res.escaped_root = true;
        res.error = format!("pad buiten de boekmap geweigerd: {}", href);
        return res;
    }
    res.rel_path = combined.clone();
    let found = find_case_insensitive_file(book_root, &combined);
    if !found.is_empty() {
        res.exists = true;
        res.rel_path = found;
        res.ok = true;
        return res;
    }
    res.exists = false;
    if must_exist {
        res.ok = false;
        res.error = format!("bestand niet gevonden in boekpakket: {}", combined);
    } else {
        res.ok = true;
    }
    res
}

/// Simplified absolute path normalization for URL path comparisons.
#[allow(dead_code)]
pub fn clean_path(path: &str) -> String {
    let mut out: Vec<Component> = Vec::new();
    for c in Path::new(path).components() {
        out.push(c);
    }
    PathBuf::from_iter(out).to_string_lossy().to_string()
}
