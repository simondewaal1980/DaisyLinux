use crate::clock::parse_clock_value;
use crate::encoding::{decode_ncc_bytes, TextEncoding};
use crate::html_lite::{tokenize, HtmlToken, HtmlTokenType};
use crate::models::{Diagnostic, DtbType, NavKind, NavNode, Severity};
use crate::uri::{percent_decode, resolve_book_uri, split_href, UriResolution};
use regex::Regex;
use std::collections::HashMap;
use std::sync::OnceLock;

#[derive(Debug, Clone, Default)]
pub struct NccMetadata {
    pub title: String,
    pub authors: Vec<String>,
    pub language: String,
    pub publisher: String,
    pub narrator: String,
    pub date: String,
    pub charset: String,
    pub set_info: String,
    pub format: String,
    pub generator: String,
    pub multimedia_type_raw: String,
    pub total_time_raw: String,
    pub page_front: String,
    pub r#type: DtbType,
    pub total_time_seconds: f64,
    pub values: HashMap<String, String>,
    pub identifiers: Vec<String>,
}

#[derive(Debug, Clone, Default)]
pub struct NccData {
    pub meta: NccMetadata,
    pub nav_nodes: Vec<NavNode>,
    pub diagnostics: Vec<Diagnostic>,
    pub ncc_rel_path: String,
    pub is_daisy202: bool,
    pub looks_like_daisy3: bool,
    pub non_local_volumes: Vec<String>,
}

fn normalize_whitespace(s: &str) -> String {
    s.split_whitespace().collect::<Vec<_>>().join(" ")
}

fn is_page_class(classes: &[String]) -> bool {
    classes.iter().any(|c| {
        let l = c.to_lowercase();
        l == "page" || l.starts_with("page-")
    })
}

fn kind_for_heading(classes: &[String]) -> NavKind {
    const SPECIALS: [&str; 6] = [
        "footnote",
        "endnote",
        "sidebar",
        "note",
        "noteref",
        "annotation",
    ];
    for c in classes {
        let l = c.to_lowercase();
        for sp in SPECIALS {
            if l == sp || l.starts_with(&format!("{}-", sp)) {
                return NavKind::Special;
            }
        }
    }
    NavKind::Heading
}

fn is_volume_rel(rel: &str) -> Option<String> {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| Regex::new(r"(?i)^\s*(\d+)\s*(?:van|of|/)\s*(\d+)\s*$").unwrap());
    re.captures(rel).map(|c| format!("{} van {}", &c[1], &c[2]))
}

fn apply_meta(meta: &mut NccMetadata, raw_name: &str, content: &str) {
    let name = raw_name.trim().to_lowercase();
    if name.is_empty() {
        return;
    }
    let value = content.trim().to_string();
    if meta.values.contains_key(&name) && name == "dc:creator" {
        // multiple creators allowed
    } else if !meta.values.contains_key(&name) {
        meta.values.insert(name.clone(), value.clone());
    }

    match name.as_str() {
        "dc:title" if meta.title.is_empty() => meta.title = value,
        "dc:creator" | "dc:author" | "ncc:author" => {
            if !value.is_empty() && !meta.authors.contains(&value) {
                meta.authors.push(value);
            }
        }
        "dc:language" if meta.language.is_empty() => meta.language = value,
        "dc:publisher" if meta.publisher.is_empty() => meta.publisher = value,
        "ncc:narrator" | "dtb:narrator" if meta.narrator.is_empty() => meta.narrator = value,
        "dc:date" if meta.date.is_empty() => meta.date = value,
        "ncc:charset" if meta.charset.is_empty() => meta.charset = value,
        "ncc:setinfo" if meta.set_info.is_empty() => meta.set_info = value,
        "ncc:format" | "dc:format" if meta.format.is_empty() => meta.format = value,
        "ncc:generator" if meta.generator.is_empty() => meta.generator = value,
        "ncc:totaltime" if meta.total_time_raw.is_empty() => meta.total_time_raw = value,
        "ncc:page-front" if meta.page_front.is_empty() => meta.page_front = value,
        "dc:identifier" => meta.identifiers.push(value),
        "ncc:multimediatype" | "dtb:multimediatype" | "ncc:documenttype"
            if meta.multimedia_type_raw.is_empty() =>
        {
            meta.multimedia_type_raw = value;
        }
        _ => {}
    }
}

fn class_list(attr: &str) -> Vec<String> {
    attr.split_whitespace().map(|s| s.to_string()).collect()
}

#[derive(Clone)]
struct HeadingState {
    active: bool,
    node_index: i32,
    tag_level: i32,
    depth: i32,
    anchor_href: String,
    anchor_rel: String,
    label: String,
    element_id: String,
    classes: Vec<String>,
}

impl Default for HeadingState {
    fn default() -> Self {
        Self {
            active: false,
            node_index: -1,
            tag_level: 0,
            depth: 0,
            anchor_href: String::new(),
            anchor_rel: String::new(),
            label: String::new(),
            element_id: String::new(),
            classes: Vec::new(),
        }
    }
}

#[derive(Clone)]
struct PageState {
    active: bool,
    node_index: i32,
    depth: i32,
    anchor_href: String,
    anchor_rel: String,
    label: String,
    element_id: String,
    classes: Vec<String>,
}

impl Default for PageState {
    fn default() -> Self {
        Self {
            active: false,
            node_index: -1,
            depth: 0,
            anchor_href: String::new(),
            anchor_rel: String::new(),
            label: String::new(),
            element_id: String::new(),
            classes: Vec::new(),
        }
    }
}

#[allow(unused_assignments)]
pub fn parse_ncc(html: &str, book_root: &str, ncc_rel_path: &str) -> NccData {
    let mut data = NccData {
        ncc_rel_path: ncc_rel_path.to_string(),
        ..Default::default()
    };
    let tokens = tokenize(html, true);
    let mut heading_stack: Vec<(i32, i32, i32)> = Vec::new(); // (node_index, heading_level, depth)
    let mut heading = HeadingState::default();
    let mut page = PageState::default();
    let mut uri_cache: HashMap<String, UriResolution> = HashMap::new();

    let resolve_href = |href: &str, cache: &mut HashMap<String, UriResolution>| -> UriResolution {
        let split = split_href(href);
        if split.path.is_empty() {
            return resolve_book_uri(book_root, ncc_rel_path, href, false);
        }
        let mut r = if let Some(cached) = cache.get(&split.path) {
            cached.clone()
        } else {
            let res = resolve_book_uri(book_root, ncc_rel_path, &split.path, false);
            cache.insert(split.path.clone(), res.clone());
            res
        };
        r.fragment = percent_decode(&split.fragment);
        r
    };

    // Helper closures need mutable access to data; implement as nested fns via macro-like blocks.
    macro_rules! finalize_heading {
        () => {{
            if heading.active {
                let idx = heading.node_index as usize;
                let node = &mut data.nav_nodes[idx];
                node.label = normalize_whitespace(&heading.label);
                if node.label.is_empty() {
                    node.label = "Kop".to_string();
                }
                node.classes = heading.classes.clone();
                node.ncc_element_id = heading.element_id.clone();
                node.kind = kind_for_heading(&heading.classes);
                node.heading_level = heading.tag_level;
                if !heading.anchor_href.is_empty() {
                    if let Some(volume) = is_volume_rel(&heading.anchor_rel) {
                        node.local = false;
                        node.volume_label = volume.clone();
                        if !data.non_local_volumes.contains(&volume) {
                            data.non_local_volumes.push(volume.clone());
                        }
                        data.diagnostics.push(Diagnostic::new(
                            Severity::Info,
                            "volume-reference",
                            format!("Verwijzing naar ander deel: {} ({})", node.label, volume),
                            ncc_rel_path,
                            -1,
                        ));
                    }
                    let r = resolve_href(&heading.anchor_href, &mut uri_cache);
                    if r.external || r.escaped_root {
                        node.local = false;
                        if node.volume_label.is_empty() {
                            node.volume_label = heading.anchor_rel.clone();
                        }
                        data.diagnostics.push(Diagnostic::new(
                            Severity::Warning,
                            "nav-nonlocal",
                            format!(
                                "Niet-lokale navigatieverwijzing '({})'",
                                heading.anchor_href
                            ),
                            ncc_rel_path,
                            -1,
                        ));
                    } else {
                        node.target_file = r.rel_path.clone();
                        node.target_fragment = r.fragment.clone();
                        if r.rel_path.eq_ignore_ascii_case(ncc_rel_path) && !r.fragment.is_empty() {
                            node.ncc_element_id = r.fragment.clone();
                        }
                    }
                }
                heading = HeadingState::default();
            }
        }};
    }

    macro_rules! finalize_page {
        () => {{
            if page.active {
                let idx = page.node_index as usize;
                let node = &mut data.nav_nodes[idx];
                node.label = normalize_whitespace(&page.label);
                if node.label.is_empty() {
                    node.label = if node.ncc_element_id.is_empty() {
                        "Pagina".to_string()
                    } else {
                        node.ncc_element_id.clone()
                    };
                }
                node.classes = page.classes.clone();
                let href = page.anchor_href.clone();
                if !href.is_empty() {
                    if let Some(volume) = is_volume_rel(&page.anchor_rel) {
                        node.local = false;
                        node.volume_label = volume.clone();
                        if !data.non_local_volumes.contains(&volume) {
                            data.non_local_volumes.push(volume);
                        }
                    }
                    let r = resolve_href(&href, &mut uri_cache);
                    if r.external || r.escaped_root {
                        node.local = false;
                        data.diagnostics.push(Diagnostic::new(
                            Severity::Warning,
                            "nav-nonlocal",
                            format!("Niet-lokale paginageverwijzing '{}'", href),
                            ncc_rel_path,
                            -1,
                        ));
                    } else {
                        node.target_file = r.rel_path.clone();
                        node.target_fragment = r.fragment.clone();
                        if r.rel_path.eq_ignore_ascii_case(ncc_rel_path) && !r.fragment.is_empty() {
                            node.ncc_element_id = r.fragment.clone();
                        }
                    }
                }
                if !page.element_id.is_empty() {
                    node.ncc_element_id = page.element_id.clone();
                }
                page = PageState::default();
            }
        }};
    }

    let node_from_heading_start = |data: &mut NccData,
                                   heading_stack: &mut Vec<(i32, i32, i32)>,
                                   tag_level: i32,
                                   classes: &[String]|
     -> i32 {
        let mut node = NavNode::default();
        node.id = data.nav_nodes.len() as i32;
        node.kind = kind_for_heading(classes);
        node.heading_level = tag_level;
        node.classes = classes.to_vec();
        while let Some(&(_, hl, _)) = heading_stack.last() {
            if hl >= tag_level {
                heading_stack.pop();
            } else {
                break;
            }
        }
        let (parent, depth) = if let Some(&(pnode, _, pdepth)) = heading_stack.last() {
            (pnode, pdepth)
        } else {
            (-1, 0)
        };
        node.parent = parent;
        node.level = depth + 1;
        if parent >= 0 {
            let p = &mut data.nav_nodes[parent as usize];
            p.children.push(node.id);
        }
        let idx = node.id;
        data.nav_nodes.push(node);
        heading_stack.push((idx, tag_level, data.nav_nodes[idx as usize].level));
        idx
    };

    let node_from_page_start = |data: &mut NccData,
                                heading: &HeadingState,
                                heading_stack: &[(i32, i32, i32)],
                                classes: &[String],
                                element_id: &str|
     -> i32 {
        let mut node = NavNode::default();
        node.id = data.nav_nodes.len() as i32;
        node.kind = NavKind::Page;
        node.heading_level = 0;
        node.classes = classes.to_vec();
        node.ncc_element_id = element_id.to_string();
        let parent = if heading.active {
            heading.node_index
        } else if let Some(&(pnode, _, _)) = heading_stack.last() {
            pnode
        } else {
            -1
        };
        node.parent = parent;
        if parent >= 0 {
            node.level = data.nav_nodes[parent as usize].level + 1;
            let p = &mut data.nav_nodes[parent as usize];
            p.children.push(node.id);
        } else {
            node.level = 1;
        }
        let idx = node.id;
        data.nav_nodes.push(node);
        idx
    };

    for t in &tokens {
        match t.kind {
            HtmlTokenType::StartTag => {
                if t.name == "meta" {
                    let name = t.attr("name");
                    let content = t.attr("content");
                    if !name.is_empty() {
                        apply_meta(&mut data.meta, name, content);
                    }
                    continue;
                }
                if t.name == "base" {
                    let href = t.attr("href");
                    if !href.is_empty() {
                        data.diagnostics.push(Diagnostic::new(
                            Severity::Info,
                            "ncc-base-ignored",
                            format!("base href in NCC genegeerd: {}", href),
                            ncc_rel_path,
                            -1,
                        ));
                    }
                    continue;
                }
                let nb = t.name.as_bytes();
                if t.name.len() == 2 && nb[0] == b'h' && (b'1'..=b'6').contains(&nb[1]) {
                    finalize_heading!();
                    finalize_page!();
                    let tag_level = (nb[1] - b'0') as i32;
                    let classes = class_list(t.attr("class"));
                    let idx =
                        node_from_heading_start(&mut data, &mut heading_stack, tag_level, &classes);
                    heading.active = true;
                    heading.node_index = idx;
                    heading.tag_level = tag_level;
                    heading.depth = 1;
                    heading.classes = classes;
                    heading.element_id = t.attr("id").to_string();
                    heading.label.clear();
                    heading.anchor_href.clear();
                    heading.anchor_rel.clear();
                    if t.self_closing {
                        heading.depth = 0;
                        finalize_heading!();
                    }
                    continue;
                }
                let is_span_or_link = matches!(t.name.as_str(), "span" | "a" | "div");
                let classes = class_list(t.attr("class"));
                if is_span_or_link && is_page_class(&classes) {
                    let id = if !t.attr("id").is_empty() {
                        t.attr("id")
                    } else {
                        t.attr("name")
                    };
                    finalize_page!();
                    let idx =
                        node_from_page_start(&mut data, &heading, &heading_stack, &classes, id);
                    page.active = true;
                    page.node_index = idx;
                    page.depth = 1;
                    page.classes = classes;
                    page.element_id = id.to_string();
                    page.label.clear();
                    page.anchor_href.clear();
                    if t.name == "a" {
                        page.anchor_href = t.attr("href").to_string();
                    }
                    page.anchor_rel = t.attr("rel").to_string();
                    if t.self_closing {
                        page.depth = 0;
                        finalize_page!();
                    }
                    continue;
                }
                if t.name == "a" {
                    let href = t.attr("href");
                    let rel = t.attr("rel");
                    let id = if !t.attr("id").is_empty() {
                        t.attr("id")
                    } else {
                        t.attr("name")
                    };
                    if page.active {
                        if page.anchor_href.is_empty() && !href.is_empty() {
                            page.anchor_href = href.to_string();
                            page.anchor_rel = rel.to_string();
                        }
                        if !t.self_closing {
                            page.depth += 1;
                        }
                    } else if heading.active {
                        if heading.anchor_href.is_empty() && !href.is_empty() {
                            heading.anchor_href = href.to_string();
                            heading.anchor_rel = rel.to_string();
                        }
                        if heading.element_id.is_empty() && !id.is_empty() {
                            heading.element_id = id.to_string();
                        }
                        if !t.self_closing {
                            heading.depth += 1;
                        }
                    }
                    continue;
                }
                if page.active {
                    if t.name != "br" && t.name != "img" && !t.self_closing {
                        page.depth += 1;
                    }
                } else if heading.active
                    && t.name != "meta"
                    && t.name != "link"
                    && t.name != "br"
                    && t.name != "img"
                    && !t.self_closing
                {
                    heading.depth += 1;
                }
            }
            HtmlTokenType::EndTag => {
                if page.active {
                    if matches!(t.name.as_str(), "span" | "a" | "div") {
                        page.depth = (page.depth - 1).max(0);
                        if page.depth == 0 {
                            finalize_page!();
                        }
                    }
                    continue;
                }
                if heading.active {
                    let h_name = format!("h{}", heading.tag_level);
                    if t.name == h_name {
                        heading.depth = 0;
                        finalize_heading!();
                        continue;
                    }
                    if !t.name.is_empty() && t.name != "meta" && t.name != "link" {
                        heading.depth = (heading.depth - 1).max(0);
                        if heading.depth == 0 {
                            finalize_heading!();
                        }
                    }
                }
            }
            HtmlTokenType::Text => {
                if heading.active {
                    heading.label.push(' ');
                    heading.label.push_str(&t.text);
                }
                if page.active {
                    page.label.push(' ');
                    page.label.push_str(&t.text);
                }
            }
            _ => {}
        }
    }
    finalize_heading!();
    finalize_page!();

    // Metadata semantics.
    let format_lower = data.meta.format.to_lowercase();
    if format_lower.contains("daisy 3")
        || format_lower.contains("z39.86-2005")
        || format_lower.contains("dtbook")
    {
        data.looks_like_daisy3 = true;
    }
    let mut dtype = DtbType::from_str_lenient(&data.meta.multimedia_type_raw);
    if dtype == DtbType::Unknown {
        dtype = DtbType::from_str_lenient(&data.meta.format);
    }
    let all_meta = data
        .meta
        .values
        .values()
        .cloned()
        .collect::<Vec<_>>()
        .join(" ")
        .to_lowercase();
    if dtype == DtbType::Unknown {
        for candidate in [
            "audiofulltext",
            "audioparttext",
            "textpartaudio",
            "audioncc",
            "textncc",
            "audioonly",
        ] {
            if all_meta.contains(candidate) {
                dtype = DtbType::from_str_lenient(candidate);
                break;
            }
        }
    }
    data.meta.r#type = dtype;

    if format_lower.contains("2.02")
        || format_lower.contains("2.0")
        || format_lower.contains("daisy 2")
        || format_lower.contains("z39.86-2002")
    {
        data.is_daisy202 = true;
    }
    if dtype != DtbType::Unknown && !data.looks_like_daisy3 {
        data.is_daisy202 = true;
    }
    if data.meta.multimedia_type_raw.is_empty()
        && dtype == DtbType::Unknown
        && data.meta.format.is_empty()
    {
        data.is_daisy202 = false;
    }

    if !data.meta.total_time_raw.is_empty() {
        match parse_clock_value(&data.meta.total_time_raw) {
            Ok(secs) if secs >= 0.0 => data.meta.total_time_seconds = secs,
            Ok(_) => {}
            Err(err) => {
                data.diagnostics.push(Diagnostic::new(
                    Severity::Warning,
                    "invalid-total-time",
                    format!(
                        "Ongeldige ncc:totalTime '{}': {}",
                        data.meta.total_time_raw, err
                    ),
                    ncc_rel_path,
                    -1,
                ));
            }
        }
    } else {
        data.meta.total_time_seconds = -1.0;
    }
    if data.looks_like_daisy3 {
        data.diagnostics.push(Diagnostic::new(
            Severity::Error,
            "daisy3-not-supported",
            "Dit is een DAISY 3/DTBook-pakket; alleen DAISY 2.02 wordt ondersteund.",
            ncc_rel_path,
            -1,
        ));
    } else if dtype == DtbType::Unknown {
        data.diagnostics.push(Diagnostic::new(
            Severity::Error,
            "unknown-multimedia-type",
            "Onbekend of ontbrekend inhoudstype (ncc:multimediaType).",
            ncc_rel_path,
            -1,
        ));
    }
    if data.meta.title.is_empty() {
        data.diagnostics.push(Diagnostic::new(
            Severity::Warning,
            "missing-title",
            "Geen dc:title gevonden in NCC.",
            ncc_rel_path,
            -1,
        ));
    }
    if data.nav_nodes.is_empty() {
        data.diagnostics.push(Diagnostic::new(
            Severity::Warning,
            "empty-navigation",
            "Geen navigatiekoppen of paginamarkeringen gevonden in NCC.",
            ncc_rel_path,
            -1,
        ));
    }
    data
}

pub fn load_ncc_file(
    absolute_path: &str,
    book_root: &str,
    ncc_rel_path: &str,
) -> (NccData, TextEncoding) {
    let bytes = match std::fs::read(absolute_path) {
        Ok(b) => b,
        Err(_) => {
            let mut data = NccData {
                ncc_rel_path: ncc_rel_path.to_string(),
                ..Default::default()
            };
            data.diagnostics.push(Diagnostic::new(
                Severity::Error,
                "ncc-unreadable",
                format!("NCC-bestand kan niet worden geopend: {}", absolute_path),
                ncc_rel_path,
                -1,
            ));
            return (data, TextEncoding::Utf8);
        }
    };
    let mut used = TextEncoding::Utf8;
    let html = decode_ncc_bytes(&bytes, Some(&mut used));
    let data = parse_ncc(&html, book_root, ncc_rel_path);
    (data, used)
}

pub fn load_ncc_bytes(
    bytes: &[u8],
    book_root: &str,
    ncc_rel_path: &str,
) -> (NccData, TextEncoding) {
    let mut used = TextEncoding::Utf8;
    let html = decode_ncc_bytes(bytes, Some(&mut used));
    (parse_ncc(&html, book_root, ncc_rel_path), used)
}

// Helper used by tests/import for comments where the original had a token param.
#[allow(dead_code)]
fn _token_unused(_: &HtmlToken) {}
