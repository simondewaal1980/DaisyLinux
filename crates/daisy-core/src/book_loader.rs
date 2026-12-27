use crate::encoding::{decode_text_bytes, encoding_name};
use crate::models::{Book, Diagnostic, DtbType, NavNode, Phrase, Severity};
use crate::natural_sort::natural_less;
use crate::ncc_parser::load_ncc_file;
use crate::package_resolver::analyze_package_directory;
use crate::text_index::TextIndex;
use crate::timeline::{build_timeline, Timeline};
use crate::uri::find_case_insensitive_file;
use chrono::Utc;
use std::collections::HashSet;
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};

#[derive(Debug, Default)]
pub struct LoadedBook {
    pub valid: bool,
    pub error: String,
    pub book: Book,
    pub root_path: String,
    pub ncc_rel_path: String,
    pub nav_nodes: Vec<NavNode>,
    pub timeline: Timeline,
    pub diagnostics: Vec<Diagnostic>,
    pub text_index: TextIndex,
}

impl LoadedBook {
    pub fn phrases(&self) -> &[Phrase] {
        &self.timeline.phrases
    }
    pub fn phrases_mut(&mut self) -> &mut Vec<Phrase> {
        &mut self.timeline.phrases
    }

    pub fn nav_node_by_id(&self, id: i32) -> Option<&NavNode> {
        self.nav_nodes.iter().find(|n| n.id == id)
    }

    pub fn nav_node_index_by_id(&self, id: i32) -> Option<usize> {
        self.nav_nodes.iter().position(|n| n.id == id)
    }

    pub fn diagnostic_summary(&self) -> String {
        self.diagnostics
            .iter()
            .filter(|d| d.severity != Severity::Info)
            .map(|d| {
                let suffix = if d.message.is_empty() {
                    String::new()
                } else {
                    format!(": {}", d.message)
                };
                format!("[{}] {}{}", d.severity.label(), d.code, suffix)
            })
            .collect::<Vec<_>>()
            .join("\n")
    }
}

fn clean_rel(rel: &str) -> String {
    rel.replace('\\', "/")
}

fn ignored_rel(rel: &str) -> bool {
    rel.split('/')
        .any(|p| p.starts_with('.') || p.eq_ignore_ascii_case("__MACOSX"))
}

fn walk_files(root: &Path, dir: &Path, out: &mut Vec<String>) {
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
            if let Ok(rel) = p.strip_prefix(root) {
                let rel = rel.to_string_lossy().replace('\\', "/");
                if !ignored_rel(&rel) {
                    out.push(rel);
                }
            }
        }
    }
}

/// Content-derived fingerprint for deduplication.
pub fn compute_book_content_hash(book_root: &str) -> String {
    let root = PathBuf::from(book_root);
    let mut rels: Vec<String> = Vec::new();
    walk_files(&root, &root, &mut rels);
    rels.sort_by(|a, b| {
        if a == b {
            std::cmp::Ordering::Equal
        } else if natural_less(a, b) {
            std::cmp::Ordering::Less
        } else {
            std::cmp::Ordering::Greater
        }
    });
    let text_ext = [
        "html", "htm", "xhtml", "xml", "smil", "css", "txt", "opf", "ncx", "svg",
    ];
    let decoded_ext = ["html", "htm", "xhtml", "xml", "smil", "ncx", "opf"];
    let mut hasher = blake3::Hasher::new();
    for rel in &rels {
        let abs = root.join(rel);
        let Ok(meta) = fs::metadata(&abs) else {
            continue;
        };
        hasher.update(rel.to_lowercase().as_bytes());
        hasher.update(&[0]);
        hasher.update(meta.len().to_string().as_bytes());
        hasher.update(&[0]);
        let Ok(mut f) = File::open(&abs) else {
            continue;
        };
        let ext = Path::new(rel)
            .extension()
            .map(|e| e.to_string_lossy().to_lowercase())
            .unwrap_or_default();
        if text_ext.contains(&ext.as_str()) {
            let mut data = Vec::new();
            if f.read_to_end(&mut data).is_ok() {
                if decoded_ext.contains(&ext.as_str()) {
                    let text = decode_text_bytes(&data, None, "");
                    let simplified = text.split_whitespace().collect::<Vec<_>>().join(" ");
                    hasher.update(simplified.as_bytes());
                } else {
                    hasher.update(&data);
                }
            }
        } else {
            let mut head = vec![0u8; 32 * 1024];
            if let Ok(n) = f.read(&mut head) {
                hasher.update(&head[..n]);
            }
            if meta.len() > 32 * 1024 {
                let _ = f.seek(SeekFrom::Start(meta.len() - 32 * 1024));
                let mut tail = vec![0u8; 32 * 1024];
                if let Ok(n) = f.read(&mut tail) {
                    hasher.update(&tail[..n]);
                }
            }
        }
        hasher.update(&[0]);
    }
    hasher.finalize().to_hex().to_string()
}

fn estimate_duration(timeline: &Timeline) -> f64 {
    let mut total = 0.0;
    for p in &timeline.phrases {
        for c in &p.clips {
            if !c.playable {
                continue;
            }
            if let Some(end) = c.end {
                let d = end - c.begin;
                if d > 0.0 {
                    total += d;
                }
            }
        }
    }
    total
}

fn add_unique_diagnostic(list: &mut Vec<Diagnostic>, d: &Diagnostic) {
    if !list.iter().any(|e| {
        e.code == d.code
            && e.file == d.file
            && e.message == d.message
            && e.phrase_index == d.phrase_index
    }) {
        list.push(d.clone());
    }
}

pub fn referenced_text_documents(loaded: &LoadedBook) -> Vec<String> {
    let mut keys: HashSet<String> = HashSet::new();
    let mut out: Vec<String> = Vec::new();
    let mut add = |doc: &str| {
        if doc.is_empty() {
            return;
        }
        let key = clean_rel(doc).to_lowercase();
        if keys.insert(key) {
            out.push(doc.to_string());
        }
    };
    for p in &loaded.timeline.phrases {
        if let Some(t) = &p.text {
            add(&t.document);
        }
    }
    for n in &loaded.nav_nodes {
        if !n.target_file.is_empty() && !n.target_file.to_lowercase().ends_with(".smil") {
            add(&n.target_file);
        }
    }
    out.sort_by(|a, b| {
        if a == b {
            std::cmp::Ordering::Equal
        } else if natural_less(a, b) {
            std::cmp::Ordering::Less
        } else {
            std::cmp::Ordering::Greater
        }
    });
    out
}

fn join_text_documents(phrases: &[Phrase], nav_nodes: &[NavNode]) -> Vec<String> {
    let mut keys: HashSet<String> = HashSet::new();
    let mut out: Vec<String> = Vec::new();
    let mut add = |doc: &str| {
        if doc.is_empty() {
            return;
        }
        let key = clean_rel(doc).to_lowercase();
        if keys.insert(key) {
            out.push(doc.to_string());
        }
    };
    for p in phrases {
        if let Some(t) = &p.text {
            add(&t.document);
        }
    }
    for n in nav_nodes {
        if !n.target_file.is_empty() && !n.target_file.to_lowercase().ends_with(".smil") {
            add(&n.target_file);
        }
    }
    out.sort_by(|a, b| {
        if a == b {
            std::cmp::Ordering::Equal
        } else if natural_less(a, b) {
            std::cmp::Ordering::Less
        } else {
            std::cmp::Ordering::Greater
        }
    });
    out
}

pub fn load_book_package(
    root_dir: &str,
    ncc_rel_path: &str,
    compute_content_hash: bool,
) -> LoadedBook {
    let mut loaded = LoadedBook::default();
    let mut root = root_dir.trim_end_matches('/').to_string();
    let mut ncc_rel = ncc_rel_path.to_string();

    if ncc_rel.is_empty() {
        let found = find_case_insensitive_file(&root, "ncc.html");
        if !found.is_empty() && found.eq_ignore_ascii_case("ncc.html") {
            ncc_rel = found;
        } else {
            let analysis = analyze_package_directory(&root);
            if !analysis.ok {
                loaded.error = analysis.error.clone();
                loaded.diagnostics.push(Diagnostic::new(
                    Severity::Error,
                    "not-daisy202",
                    &analysis.error,
                    "",
                    -1,
                ));
                return loaded;
            }
            if !analysis.candidate_roots.is_empty() {
                loaded.error =
                    "Het pakket bevat meerdere DAISY-boeken; kies eerst een boek.".to_string();
                loaded.diagnostics.push(Diagnostic::new(
                    Severity::Error,
                    "multiple-books",
                    &loaded.error,
                    "",
                    -1,
                ));
                return loaded;
            }
            root = analysis.root_dir;
            ncc_rel = analysis.ncc_rel_path;
        }
    } else {
        let actual = find_case_insensitive_file(&root, &ncc_rel);
        if actual.is_empty() {
            loaded.error = format!("NCC-bestand niet gevonden: {}", ncc_rel);
            loaded.diagnostics.push(Diagnostic::new(
                Severity::Error,
                "ncc-missing",
                &loaded.error,
                &ncc_rel,
                -1,
            ));
            return loaded;
        }
        ncc_rel = actual;
    }

    let ncc_abs = Path::new(&root).join(&ncc_rel);
    if !ncc_abs.exists() {
        loaded.error = format!("NCC-bestand niet gevonden: {}", ncc_rel);
        loaded.diagnostics.push(Diagnostic::new(
            Severity::Error,
            "ncc-missing",
            &loaded.error,
            &ncc_rel,
            -1,
        ));
        return loaded;
    }
    let ncc_abs_str = ncc_abs.to_string_lossy().to_string();
    let (ncc, ncc_encoding) = load_ncc_file(&ncc_abs_str, &root, &ncc_rel);
    let mut diagnostics: Vec<Diagnostic> = Vec::new();
    for d in &ncc.diagnostics {
        add_unique_diagnostic(&mut diagnostics, d);
    }
    if ncc.looks_like_daisy3 {
        loaded.error =
            "Dit is een DAISY 3/DTBook-pakket; alleen DAISY 2.02 wordt ondersteund.".to_string();
        loaded.diagnostics = diagnostics;
        return loaded;
    }
    if ncc.meta.r#type == DtbType::Unknown {
        loaded.error = "Geen geldig DAISY 2.02-inhoudstype gevonden in NCC (ncc:multimediaType ontbreekt of is onbekend).".to_string();
        diagnostics.push(Diagnostic::new(
            Severity::Error,
            "unknown-multimedia-type",
            &loaded.error,
            &ncc_rel,
            -1,
        ));
        loaded.diagnostics = diagnostics;
        return loaded;
    }
    if !ncc.is_daisy202 {
        loaded.error = "Het pakket is geen DAISY 2.02-boek.".to_string();
        diagnostics.push(Diagnostic::new(
            Severity::Error,
            "not-daisy202",
            &loaded.error,
            &ncc_rel,
            -1,
        ));
        loaded.diagnostics = diagnostics;
        return loaded;
    }

    loaded.root_path = root.clone();
    loaded.ncc_rel_path = ncc_rel.clone();
    loaded.nav_nodes = ncc.nav_nodes.clone();
    loaded.timeline = build_timeline(&root, &ncc_rel, &ncc, &mut loaded.nav_nodes);
    let timeline_diags = loaded.timeline.diagnostics.clone();
    for d in &timeline_diags {
        add_unique_diagnostic(&mut diagnostics, d);
    }
    if loaded.timeline.phrases.is_empty() {
        diagnostics.push(Diagnostic::new(
            Severity::Warning,
            "empty-timeline",
            "Geen passages of afspeelbare onderdelen gevonden in de SMIL-bestanden.",
            &ncc_rel,
            -1,
        ));
    }

    let encoding_hint = if !ncc.meta.charset.is_empty() {
        ncc.meta.charset.clone()
    } else {
        encoding_name(ncc_encoding).to_string()
    };
    let mut docs = join_text_documents(&loaded.timeline.phrases, &loaded.nav_nodes);
    let needs_ncc = {
        let mut need = loaded.timeline.phrases.iter().any(|p| {
            p.text
                .as_ref()
                .map(|t| clean_rel(&t.document).eq_ignore_ascii_case(&ncc_rel))
                .unwrap_or(false)
        });
        if !need {
            need = loaded.nav_nodes.iter().any(|n| {
                if !n.local && n.ncc_element_id.is_empty() {
                    return false;
                }
                n.target_file.eq_ignore_ascii_case(&ncc_rel)
                    || (!n.ncc_element_id.is_empty() && n.target_file.is_empty())
            });
        }
        need
    };
    if needs_ncc
        && !docs
            .iter()
            .any(|d| clean_rel(d).eq_ignore_ascii_case(&ncc_rel))
    {
        docs.push(ncc_rel.clone());
    }

    let mut loaded_keys: HashSet<String> = HashSet::new();
    for doc in &docs {
        let key = clean_rel(doc).to_lowercase();
        if !loaded_keys.insert(key) {
            continue;
        }
        let actual = find_case_insensitive_file(&root, doc);
        if actual.is_empty() {
            let d = Diagnostic::new(
                Severity::Warning,
                "missing-text-document",
                format!("Tekstdocument niet gevonden: {}", doc),
                doc,
                -1,
            );
            add_unique_diagnostic(&mut diagnostics, &d);
            continue;
        }
        let abs = Path::new(&root).join(&actual);
        if File::open(&abs).is_err() {
            let d = Diagnostic::new(
                Severity::Warning,
                "text-unreadable",
                format!(
                    "Tekstdocument kon niet worden gelezen: {}",
                    abs.to_string_lossy()
                ),
                &actual,
                -1,
            );
            add_unique_diagnostic(&mut diagnostics, &d);
            continue;
        }
        loaded
            .text_index
            .register_document(&root, &actual, &encoding_hint);
    }

    for node in &loaded.nav_nodes {
        if !node.local || node.phrase_index < 0 {
            continue;
        }
        let pi = node.phrase_index as usize;
        if pi >= loaded.timeline.phrases.len() {
            continue;
        }
        let p = &loaded.timeline.phrases[pi];
        if let Some(t) = &p.text {
            if !t.element_id.is_empty() {
                loaded
                    .text_index
                    .register_nav_target(&t.document, &t.element_id, node.id);
            }
        }
    }

    loaded.diagnostics = diagnostics;
    // Clone book from ncc without borrowing loaded mutably.
    let mut book = Book::default();
    if compute_content_hash {
        book.content_hash = compute_book_content_hash(&root);
        book.id = book.content_hash.chars().take(32).collect();
    }
    book.title = ncc.meta.title.trim().to_string();
    if book.title.is_empty() {
        book.title = "Onbekende titel".to_string();
    }
    book.authors = ncc.meta.authors.clone();
    book.language = ncc.meta.language.clone();
    book.publisher = ncc.meta.publisher.clone();
    book.narrator = ncc.meta.narrator.clone();
    book.date = ncc.meta.date.clone();
    book.duration_seconds = if ncc.meta.total_time_seconds >= 0.0 {
        ncc.meta.total_time_seconds
    } else {
        estimate_duration(&loaded.timeline)
    };
    book.r#type = ncc.meta.r#type;
    book.library_path = root;
    book.ncc_rel_path = ncc_rel;
    book.import_date = Utc::now().format("%Y-%m-%dT%H:%M:%SZ").to_string();
    book.set_info = ncc.meta.set_info.clone();
    book.volume_label = ncc.non_local_volumes.join(", ");
    book.is_partial = !book.set_info.is_empty() || !book.volume_label.is_empty();
    book.extra_metadata = ncc
        .meta
        .values
        .iter()
        .map(|(k, v)| (k.clone(), v.clone()))
        .collect();
    let mut warnings = Vec::new();
    for d in &loaded.diagnostics {
        if d.severity != Severity::Info {
            warnings.push(format!("{}: {}", d.code, d.message));
        }
    }
    book.warnings = warnings;
    loaded.book = book;
    loaded.valid = true;
    loaded
}
