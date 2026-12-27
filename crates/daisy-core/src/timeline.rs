use crate::encoding::decode_text_bytes;
use crate::models::{Diagnostic, NavNode, Phrase, Severity};
use crate::natural_sort::natural_less;
use crate::ncc_parser::NccData;
use crate::smil_parser::{load_smil_file, parse_master_smil_refs};
use crate::uri::{find_case_insensitive_file, split_href};
use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Default)]
pub struct Timeline {
    pub phrases: Vec<Phrase>,
    /// "lowercase-relpath#id" -> global phrase index
    pub smil_id_to_phrase: HashMap<String, usize>,
    /// lowercase relpath -> global phrase indices
    pub phrases_by_smil: HashMap<String, Vec<usize>>,
    pub ordered_smil_files: Vec<String>,
    pub diagnostics: Vec<Diagnostic>,
}

impl Timeline {
    pub fn resolve_smil_target(&self, smil_file: &str, fragment: &str) -> i32 {
        let key = file_key(smil_file);
        if !fragment.is_empty() {
            let id_key = format!("{}#{}", key, fragment);
            if let Some(&v) = self.smil_id_to_phrase.get(&id_key) {
                return v as i32;
            }
        }
        self.first_phrase_of_smil(smil_file)
    }

    pub fn first_phrase_of_smil(&self, smil_file: &str) -> i32 {
        match self
            .phrases_by_smil
            .get(&file_key(smil_file))
            .and_then(|v| v.first())
        {
            Some(&v) => v as i32,
            None => -1,
        }
    }
}

pub fn file_key(rel: &str) -> String {
    rel.replace('\\', "/").to_lowercase()
}

fn is_ignored_rel(rel: &str) -> bool {
    rel.split('/')
        .any(|part| part.starts_with('.') || part.eq_ignore_ascii_case("__MACOSX"))
}

fn walk_files(root: &Path, dir: &Path, out: &mut Vec<String>) {
    let Ok(entries) = std::fs::read_dir(dir) else {
        return;
    };
    for e in entries.flatten() {
        let path = e.path();
        let Ok(ft) = e.file_type() else {
            continue;
        };
        if ft.is_symlink() {
            continue;
        }
        if ft.is_dir() {
            walk_files(root, &path, out);
        } else if ft.is_file() {
            if let Ok(rel) = path.strip_prefix(root) {
                let rel = rel.to_string_lossy().replace('\\', "/");
                if !is_ignored_rel(&rel) {
                    out.push(rel);
                }
            }
        }
    }
}

fn discover_smil_files(book_root: &str) -> Vec<String> {
    let root = PathBuf::from(book_root);
    let mut files = Vec::new();
    walk_files(&root, &root, &mut files);
    files.retain(|f| f.to_lowercase().ends_with(".smil"));
    files.sort_by(|a, b| {
        if a == b {
            std::cmp::Ordering::Equal
        } else if natural_less(a, b) {
            std::cmp::Ordering::Less
        } else {
            std::cmp::Ordering::Greater
        }
    });
    files
}

pub fn build_timeline(
    book_root: &str,
    ncc_rel_path: &str,
    _ncc: &NccData,
    nav_nodes: &mut Vec<NavNode>,
) -> Timeline {
    let mut tl = Timeline::default();
    let discovered = discover_smil_files(book_root);
    let mut ordered: Vec<String> = Vec::new();
    let mut seen_keys: HashSet<String> = HashSet::new();
    let add_ordered = |rel: &str, ordered: &mut Vec<String>, seen: &mut HashSet<String>| {
        if rel.is_empty() {
            return;
        }
        let key = file_key(rel);
        if seen.insert(key.clone()) {
            ordered.push(rel.to_string());
        }
    };

    let master_rel = find_case_insensitive_file(book_root, "master.smil");
    let mut used_master = false;
    if !master_rel.is_empty() {
        if let Ok(bytes) = std::fs::read(Path::new(book_root).join(&master_rel)) {
            let xml = decode_text_bytes(&bytes, None, "");
            let refs = parse_master_smil_refs(&xml, book_root, &master_rel);
            if !refs.is_empty() {
                used_master = true;
                for rel in refs {
                    add_ordered(&rel, &mut ordered, &mut seen_keys);
                }
            }
        }
    }

    if !used_master {
        for node in nav_nodes.iter() {
            if !node.local || node.target_file.is_empty() {
                continue;
            }
            if node.target_file.to_lowercase().ends_with(".smil") {
                let rel = node.target_file.clone();
                if !seen_keys.contains(&file_key(&rel)) {
                    let found = find_case_insensitive_file(book_root, &rel);
                    if !found.is_empty() {
                        let mut actual = found;
                        for d in &discovered {
                            if file_key(d) == file_key(&actual) {
                                actual = d.clone();
                                break;
                            }
                        }
                        add_ordered(&actual, &mut ordered, &mut seen_keys);
                    } else {
                        add_ordered(&rel, &mut ordered, &mut seen_keys);
                        tl.diagnostics.push(Diagnostic::new(
                            Severity::Warning,
                            "missing-smil",
                            format!("SMIL-bestand uit NCC niet gevonden: {}", rel),
                            ncc_rel_path,
                            -1,
                        ));
                    }
                }
            }
        }
    }

    for rel in &discovered {
        add_ordered(rel, &mut ordered, &mut seen_keys);
    }

    for rel in &ordered {
        let key = file_key(rel);
        let abs = Path::new(book_root).join(rel);
        if !abs.exists() {
            tl.diagnostics.push(Diagnostic::new(
                Severity::Warning,
                "missing-smil",
                format!("SMIL-bestand niet gevonden: {}", rel),
                rel,
                -1,
            ));
            continue;
        }
        let abs_str = abs.to_string_lossy().to_string();
        let sd = load_smil_file(&abs_str, book_root, rel);
        for d in &sd.diagnostics {
            tl.diagnostics.push(d.clone());
        }
        let mut global_indices: Vec<usize> = Vec::new();
        for sp in &sd.phrases {
            let index = tl.phrases.len();
            let mut p = Phrase {
                index: index as i32,
                clips: sp.clips.clone(),
                text: sp.text.clone(),
                smil_file: rel.clone(),
                smil_id: sp.local_id.clone(),
                nav_node_id: -1,
                nav_node_ids: Vec::new(),
            };
            // keep ids mapped below
            global_indices.push(index);
            p.index = index as i32;
            tl.phrases.push(p);
        }
        if !global_indices.is_empty() {
            tl.phrases_by_smil
                .entry(key.clone())
                .or_default()
                .extend(global_indices.iter().copied());
        }
        for (id, &local_idx) in &sd.id_to_phrase {
            if local_idx < global_indices.len() {
                let id_key = format!("{}#{}", key, id);
                let global = global_indices[local_idx];
                if !tl.smil_id_to_phrase.contains_key(&id_key) {
                    tl.smil_id_to_phrase.insert(id_key, global);
                } else {
                    tl.diagnostics.push(Diagnostic::new(
                        Severity::Warning,
                        "duplicate-phrase-id",
                        format!("Dubbel phrase-doel {}#{}", rel, id),
                        rel,
                        global as i32,
                    ));
                }
            }
        }
        tl.ordered_smil_files.push(rel.clone());
    }

    resolve_navigation_targets(ncc_rel_path, nav_nodes, &mut tl);
    tl
}

pub fn resolve_navigation_targets(
    ncc_rel_path: &str,
    nav_nodes: &mut [NavNode],
    timeline: &mut Timeline,
) {
    let ncc_key = file_key(ncc_rel_path);
    let mut doc_id_to_phrase: HashMap<String, i32> = HashMap::new();
    let mut any_id_to_phrase: HashMap<String, i32> = HashMap::new();
    for p in &timeline.phrases {
        let Some(text) = &p.text else {
            continue;
        };
        if !text.element_id.is_empty() {
            let doc_key = format!("{}\u{1f}{}", file_key(&text.document), text.element_id);
            doc_id_to_phrase.entry(doc_key).or_insert(p.index);
            match any_id_to_phrase.get_mut(&text.element_id) {
                None => {
                    any_id_to_phrase.insert(text.element_id.clone(), p.index);
                }
                Some(existing) => {
                    if *existing >= 0 && *existing != p.index {
                        *existing = -2;
                    }
                }
            }
        }
    }
    let match_text_ref = |doc_rel: &str, id: &str| -> i32 {
        if id.is_empty() {
            return -1;
        }
        let key = format!("{}\u{1f}{}", file_key(doc_rel), id);
        doc_id_to_phrase.get(&key).copied().unwrap_or(-1)
    };
    let match_any_doc_id = |id: &str| -> i32 {
        if id.is_empty() {
            return -1;
        }
        any_id_to_phrase.get(id).copied().unwrap_or(-1)
    };

    let mut new_diags: Vec<Diagnostic> = Vec::new();
    let mut updates: Vec<(usize, i32)> = Vec::new();
    for (ni, node) in nav_nodes.iter().enumerate() {
        if !node.local {
            continue;
        }
        let mut resolved = -1i32;
        if !node.target_file.is_empty() {
            if node.target_file.to_lowercase().ends_with(".smil") {
                let key = file_key(&node.target_file);
                let id_key = format!("{}#{}", key, node.target_fragment);
                if !node.target_fragment.is_empty() {
                    if let Some(&v) = timeline.smil_id_to_phrase.get(&id_key) {
                        resolved = v as i32;
                    } else {
                        new_diags.push(Diagnostic::new(
                            Severity::Warning,
                            "unknown-smil-id",
                            format!(
                                "Onbekend SMIL-doel '{}#{}' voor navigatie '{}'",
                                node.target_file, node.target_fragment, node.label
                            ),
                            &node.target_file,
                            -1,
                        ));
                        resolved = timeline.first_phrase_of_smil(&node.target_file);
                    }
                } else {
                    resolved = timeline.first_phrase_of_smil(&node.target_file);
                }
            } else {
                resolved = match_text_ref(&node.target_file, &node.target_fragment);
                if resolved < 0
                    && !node.target_fragment.is_empty()
                    && file_key(&node.target_file) == ncc_key
                {
                    resolved = match_any_doc_id(&node.target_fragment);
                }
            }
        }
        if resolved < 0 && !node.ncc_element_id.is_empty() {
            resolved = match_text_ref(ncc_rel_path, &node.ncc_element_id);
            if resolved < 0 {
                resolved = match_any_doc_id(&node.ncc_element_id);
            }
        }
        if resolved >= 0 && (resolved as usize) < timeline.phrases.len() {
            updates.push((ni, resolved));
        }
    }
    timeline.diagnostics.extend(new_diags);
    for (ni, resolved) in updates {
        nav_nodes[ni].phrase_index = resolved;
        let p = &mut timeline.phrases[resolved as usize];
        if !p.nav_node_ids.contains(&nav_nodes[ni].id) {
            p.nav_node_ids.push(nav_nodes[ni].id);
        }
        if p.nav_node_id < 0 || nav_nodes[ni].is_heading() {
            p.nav_node_id = nav_nodes[ni].id;
        }
    }
}

#[allow(dead_code)]
pub fn referenced_doc_from_href(href: &str) -> Option<String> {
    let split = split_href(href);
    if split.path.is_empty() {
        None
    } else {
        Some(split.path)
    }
}
