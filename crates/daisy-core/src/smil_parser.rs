use crate::clock::parse_clock_value;
use crate::encoding::decode_text_bytes;
use crate::models::{AudioClip, Diagnostic, Phrase, Severity, TextRef};
use crate::uri::{percent_decode, resolve_book_uri, split_href, UriResolution};
use roxmltree::{Document, Node};
use std::collections::HashMap;

#[derive(Debug, Clone, Default)]
pub struct SmilPhrase {
    pub clips: Vec<AudioClip>,
    pub text: Option<TextRef>,
    pub local_id: String,
    pub ids: Vec<String>,
}

#[derive(Debug, Clone, Default)]
pub struct SmilData {
    pub smil_rel_path: String,
    pub phrases: Vec<SmilPhrase>,
    pub id_to_phrase: HashMap<String, usize>,
    pub diagnostics: Vec<Diagnostic>,
}

fn strip_doctype(xml: &str) -> String {
    let mut out = String::with_capacity(xml.len());
    let lower = xml.to_lowercase();
    let bytes = xml.as_bytes();
    let mut pos = 0usize;
    while pos < xml.len() {
        let Some(rel) = lower[pos..].find("<!doctype") else {
            out.push_str(&xml[pos..]);
            break;
        };
        let idx = pos + rel;
        out.push_str(&xml[pos..idx]);
        let mut i = idx + 9;
        let mut bracket_depth = 0i32;
        let mut in_quote: Option<u8> = None;
        while i < bytes.len() {
            let c = bytes[i];
            if let Some(q) = in_quote {
                if c == q {
                    in_quote = None;
                }
            } else if c == b'"' || c == b'\'' {
                in_quote = Some(c);
            } else if c == b'[' {
                bracket_depth += 1;
            } else if c == b']' {
                if bracket_depth > 0 {
                    bracket_depth -= 1;
                }
            } else if c == b'>' && bracket_depth == 0 {
                i += 1;
                break;
            }
            i += 1;
        }
        pos = i;
    }
    out
}

fn attr_local(node: Node, name: &str) -> String {
    for a in node.attributes() {
        if a.name().eq_ignore_ascii_case(name) {
            return a.value().to_string();
        }
    }
    String::new()
}

fn has_attr_local(node: Node, name: &str) -> bool {
    for a in node.attributes() {
        if a.name().eq_ignore_ascii_case(name) {
            return true;
        }
    }
    false
}

struct ParseState<'a> {
    data: SmilData,
    book_root: &'a str,
    smil_rel: &'a str,
    seq_stack: Vec<(String, i32)>,
    par_stack: Vec<usize>,
    text_uri_cache: HashMap<String, UriResolution>,
    audio_uri_cache: HashMap<String, UriResolution>,
}

impl<'a> ParseState<'a> {
    fn resolve_cached(
        &mut self,
        cache: &mut HashMap<String, UriResolution>,
        path: &str,
    ) -> UriResolution {
        if let Some(r) = cache.get(path) {
            return r.clone();
        }
        let r = resolve_book_uri(self.book_root, self.smil_rel, path, false);
        cache.insert(path.to_string(), r.clone());
        r
    }

    fn register_phrase_id(&mut self, id: &str, phrase_index: i32) {
        if id.is_empty() || phrase_index < 0 {
            return;
        }
        let idx = phrase_index as usize;
        if let Some(&existing) = self.data.id_to_phrase.get(id) {
            if existing != idx {
                self.data.diagnostics.push(Diagnostic::new(
                    Severity::Warning,
                    "duplicate-smil-id",
                    format!("Dubbel SMIL-ID '{}'; eerste verwijzing blijft gelden.", id),
                    self.smil_rel,
                    phrase_index,
                ));
            }
            return;
        }
        self.data.id_to_phrase.insert(id.to_string(), idx);
        self.data.phrases[idx].ids.push(id.to_string());
    }

    fn new_phrase(&mut self, id: &str) -> i32 {
        let idx = self.data.phrases.len() as i32;
        self.data.phrases.push(SmilPhrase {
            local_id: id.to_string(),
            ..Default::default()
        });
        for scope in &mut self.seq_stack {
            if scope.1 < 0 {
                scope.1 = idx;
            }
        }
        self.register_phrase_id(id, idx);
        idx
    }

    fn handle_element(&mut self, node: Node) {
        let tag = node.tag_name().name().to_lowercase();
        let id = attr_local(node, "id");
        match tag.as_str() {
            "seq" => {
                self.seq_stack.push((id, -1));
                for child in node.children().filter(|n| n.is_element()) {
                    self.handle_element(child);
                }
                if let Some((scope_id, first)) = self.seq_stack.pop() {
                    if !scope_id.is_empty() && first >= 0 {
                        let fid = first;
                        self.register_phrase_id(&scope_id, fid);
                    } else if !scope_id.is_empty() {
                        self.data.diagnostics.push(Diagnostic::new(
                            Severity::Info,
                            "empty-seq-id",
                            format!("SMIL <seq id=\"{}\"> bevat geen phrases.", scope_id),
                            self.smil_rel,
                            -1,
                        ));
                    }
                }
                return;
            }
            "par" => {
                let idx = self.new_phrase(&id);
                self.par_stack.push(idx as usize);
                for child in node.children().filter(|n| n.is_element()) {
                    self.handle_element(child);
                }
                self.par_stack.pop();
                return;
            }
            "text" => {
                let mut phrase_index = self.par_stack.last().map(|&v| v as i32).unwrap_or(-1);
                if phrase_index < 0 {
                    phrase_index = self.new_phrase(&id);
                } else {
                    self.register_phrase_id(&id, phrase_index);
                }
                let pi = phrase_index as usize;
                let src = attr_local(node, "src");
                if src.is_empty() {
                    self.data.diagnostics.push(Diagnostic::new(
                        Severity::Warning,
                        "text-without-src",
                        format!("SMIL <text> zonder src in {}", self.smil_rel),
                        self.smil_rel,
                        phrase_index,
                    ));
                    return;
                }
                if self.data.phrases[pi].text.is_none() {
                    let split = split_href(&src);
                    if split.path.is_empty() {
                        return;
                    }
                    let mut r = {
                        let path = split.path.clone();
                        let mut cache = std::mem::take(&mut self.text_uri_cache);
                        let res = self.resolve_cached(&mut cache, &path);
                        self.text_uri_cache = cache;
                        res
                    };
                    r.fragment = percent_decode(&split.fragment);
                    if r.external || r.escaped_root {
                        self.data.diagnostics.push(Diagnostic::new(
                            Severity::Warning,
                            "text-outside-book",
                            format!("Tekstverwijzing buiten boekmap geweigerd: {}", src),
                            self.smil_rel,
                            phrase_index,
                        ));
                        return;
                    }
                    let ref_doc = r.rel_path.clone();
                    self.data.phrases[pi].text = Some(TextRef {
                        document: r.rel_path,
                        element_id: r.fragment,
                    });
                    if !r.exists {
                        self.data.diagnostics.push(Diagnostic::new(
                            Severity::Warning,
                            "missing-text-document",
                            format!("Tekstdocument niet gevonden: {}", ref_doc),
                            self.smil_rel,
                            phrase_index,
                        ));
                    } else if self.data.phrases[pi]
                        .text
                        .as_ref()
                        .map(|t| t.element_id.is_empty())
                        .unwrap_or(false)
                    {
                        self.data.diagnostics.push(Diagnostic::new(
                            Severity::Warning,
                            "text-without-fragment",
                            format!("Tekstverwijzing zonder fragment-ID: {}", src),
                            self.smil_rel,
                            phrase_index,
                        ));
                    }
                }
                return;
            }
            "audio" => {
                let mut phrase_index = self.par_stack.last().map(|&v| v as i32).unwrap_or(-1);
                if phrase_index < 0 {
                    phrase_index = self.new_phrase(&id);
                } else {
                    self.register_phrase_id(&id, phrase_index);
                }
                let pi = phrase_index as usize;
                let src = attr_local(node, "src");
                let mut clip = AudioClip {
                    original_href: src.clone(),
                    ..Default::default()
                };
                if src.is_empty() {
                    clip.playable = false;
                    clip.error = "audio zonder src".to_string();
                    self.data.diagnostics.push(Diagnostic::new(
                        Severity::Warning,
                        "audio-without-src",
                        format!("SMIL <audio> zonder src in {}", self.smil_rel),
                        self.smil_rel,
                        phrase_index,
                    ));
                    self.data.phrases[pi].clips.push(clip);
                    return;
                }
                let split = split_href(&src);
                let r = {
                    let path = split.path.clone();
                    let mut cache = std::mem::take(&mut self.audio_uri_cache);
                    let res = self.resolve_cached(&mut cache, &path);
                    self.audio_uri_cache = cache;
                    res
                };
                if r.external || r.escaped_root || r.rel_path.is_empty() {
                    clip.playable = false;
                    clip.error = "audio buiten boekmap".to_string();
                    self.data.diagnostics.push(Diagnostic::new(
                        Severity::Warning,
                        "audio-outside-book",
                        format!("Audioverwijzing buiten boekmap geweigerd: {}", src),
                        self.smil_rel,
                        phrase_index,
                    ));
                    self.data.phrases[pi].clips.push(clip);
                    return;
                }
                clip.source = r.rel_path.clone();
                if !r.exists {
                    clip.playable = false;
                    clip.error = "audiobestand niet gevonden".to_string();
                    self.data.diagnostics.push(Diagnostic::new(
                        Severity::Warning,
                        "missing-audio",
                        format!(
                            "Audiobestand niet gevonden: {} (verwijzing {})",
                            r.rel_path, src
                        ),
                        self.smil_rel,
                        phrase_index,
                    ));
                }

                let begin_str = if has_attr_local(node, "clip-begin") {
                    attr_local(node, "clip-begin")
                } else {
                    attr_local(node, "clipBegin")
                };
                let mut begin = 0.0;
                if !begin_str.is_empty() {
                    match parse_clock_value(&begin_str) {
                        Ok(v) if v >= 0.0 => begin = v,
                        Ok(_) => {}
                        Err(err) => {
                            clip.playable = false;
                            clip.error = "ongeldige clip-begin".to_string();
                            self.data.diagnostics.push(Diagnostic::new(
                                Severity::Warning,
                                "invalid-clip-begin",
                                format!(
                                    "Ongeldige clip-begin '{}' in {}: {}",
                                    begin_str, self.smil_rel, err
                                ),
                                self.smil_rel,
                                phrase_index,
                            ));
                            begin = 0.0;
                        }
                    }
                }
                clip.begin = begin;

                let end_str = if has_attr_local(node, "clip-end") {
                    attr_local(node, "clip-end")
                } else {
                    attr_local(node, "clipEnd")
                };
                if !end_str.is_empty() {
                    match parse_clock_value(&end_str) {
                        Ok(end) if end >= 0.0 => {
                            if end < begin {
                                self.data.diagnostics.push(Diagnostic::new(
                                    Severity::Warning,
                                    "clip-end-before-begin",
                                    format!(
                                        "clip-end ({}) ligt voor clip-begin ({}) in {}",
                                        end_str, begin_str, self.smil_rel
                                    ),
                                    self.smil_rel,
                                    phrase_index,
                                ));
                                clip.playable = false;
                                clip.error = "clip-einde voor begin".to_string();
                            } else {
                                clip.end = Some(end);
                            }
                        }
                        Ok(_) => {
                            clip.playable = false;
                            clip.error = "ongeldige clip-end".to_string();
                        }
                        Err(err) => {
                            self.data.diagnostics.push(Diagnostic::new(
                                Severity::Warning,
                                "invalid-clip-end",
                                format!(
                                    "Ongeldige clip-end '{}' in {}: {}",
                                    end_str, self.smil_rel, err
                                ),
                                self.smil_rel,
                                phrase_index,
                            ));
                            clip.playable = false;
                            clip.error = "ongeldige clip-end".to_string();
                        }
                    }
                }
                self.data.phrases[pi].clips.push(clip);
                return;
            }
            _ => {}
        }
        for child in node.children().filter(|n| n.is_element()) {
            self.handle_element(child);
        }
    }
}

pub fn parse_smil(raw_xml: &str, book_root: &str, smil_rel_path: &str) -> SmilData {
    let xml = strip_doctype(raw_xml);
    let mut state = ParseState {
        data: SmilData {
            smil_rel_path: smil_rel_path.to_string(),
            ..Default::default()
        },
        book_root,
        smil_rel: smil_rel_path,
        seq_stack: Vec::new(),
        par_stack: Vec::new(),
        text_uri_cache: HashMap::new(),
        audio_uri_cache: HashMap::new(),
    };
    match Document::parse(&xml) {
        Ok(doc) => {
            state.handle_element(doc.root_element());
        }
        Err(e) => {
            state.data.diagnostics.push(Diagnostic::new(
                Severity::Warning,
                "smil-xml-error",
                format!("XML-fout in {}: {}", smil_rel_path, e),
                smil_rel_path,
                -1,
            ));
        }
    }
    let mut data = state.data;
    for p in &mut data.phrases {
        if p.local_id.is_empty() && !p.ids.is_empty() {
            p.local_id = p.ids[0].clone();
        }
    }
    data
}

pub fn load_smil_file(absolute_path: &str, book_root: &str, smil_rel_path: &str) -> SmilData {
    match std::fs::read(absolute_path) {
        Ok(bytes) => {
            let xml = decode_text_bytes(&bytes, None, "");
            parse_smil(&xml, book_root, smil_rel_path)
        }
        Err(_) => {
            let mut data = SmilData {
                smil_rel_path: smil_rel_path.to_string(),
                ..Default::default()
            };
            data.diagnostics.push(Diagnostic::new(
                Severity::Warning,
                "smil-unreadable",
                format!("SMIL-bestand kan niet worden geopend: {}", smil_rel_path),
                smil_rel_path,
                -1,
            ));
            data
        }
    }
}

pub fn parse_master_smil_refs(
    raw_xml: &str,
    book_root: &str,
    master_rel_path: &str,
) -> Vec<String> {
    let mut refs: Vec<String> = Vec::new();
    let xml = strip_doctype(raw_xml);
    let Ok(doc) = Document::parse(&xml) else {
        return refs;
    };
    for node in doc.descendants().filter(|n| n.is_element()) {
        let tag = node.tag_name().name().to_lowercase();
        if !matches!(tag.as_str(), "ref" | "audio" | "seq") {
            continue;
        }
        let src = attr_local(node, "src");
        if src.is_empty() {
            continue;
        }
        let split = split_href(&src);
        if split.path.is_empty() {
            continue;
        }
        let r = resolve_book_uri(book_root, master_rel_path, &split.path, true);
        if r.ok
            && r.exists
            && r.rel_path.to_lowercase().ends_with(".smil")
            && !refs
                .iter()
                .any(|x: &String| x.eq_ignore_ascii_case(&r.rel_path))
        {
            refs.push(r.rel_path);
        }
    }
    refs
}

#[allow(dead_code)]
pub fn smil_phrase_to_phrase(sp: &SmilPhrase) -> Phrase {
    Phrase {
        clips: sp.clips.clone(),
        text: sp.text.clone(),
        ..Default::default()
    }
}
