use crate::encoding::decode_text_bytes;
use crate::html_lite::{sanitize_book_xhtml, tokenize, HtmlTokenType};
use crate::models::TextRange;
use std::collections::{HashMap, HashSet};
use std::path::Path;
use std::sync::{Arc, Mutex, MutexGuard};

#[derive(Debug, Clone, Default)]
pub struct TextLinkRange {
    pub start: i32,
    pub end: i32,
    pub href: String,
}

#[derive(Debug, Clone, Default)]
pub struct PreparedTextDocument {
    pub rel_path: String,
    pub raw_html: String,
    pub sanitized_html: String,
    pub plain_text: String,
    pub ids: Vec<String>,
    pub ranges: HashMap<String, TextRange>,
    pub links: Vec<TextLinkRange>,
}

impl PreparedTextDocument {
    pub fn plain_text(&self) -> &str {
        &self.plain_text
    }
}

#[derive(Debug, Clone, Copy)]
pub struct NavTextRange {
    pub nav_node_id: i32,
    pub start: i32,
    pub end: i32,
}

fn key_for(rel: &str) -> String {
    rel.replace('\\', "/").to_lowercase()
}

fn is_block_tag(name: &str) -> bool {
    matches!(
        name,
        "p" | "div"
            | "h1"
            | "h2"
            | "h3"
            | "h4"
            | "h5"
            | "h6"
            | "li"
            | "tr"
            | "table"
            | "ul"
            | "ol"
            | "blockquote"
            | "pre"
            | "dd"
            | "dt"
            | "section"
            | "article"
            | "header"
            | "footer"
            | "aside"
            | "nav"
            | "main"
            | "figure"
            | "figcaption"
            | "center"
            | "caption"
            | "dl"
            | "address"
            | "hr"
    )
}

fn is_void_tag(name: &str) -> bool {
    matches!(
        name,
        "area"
            | "base"
            | "br"
            | "col"
            | "embed"
            | "hr"
            | "img"
            | "input"
            | "link"
            | "meta"
            | "param"
            | "source"
            | "track"
            | "wbr"
    )
}

struct OpenTag {
    name: String,
    id: Option<String>,
    link_href: Option<String>,
    link_start: i32,
}

struct RangeBuilder {
    text: String,
    ranges: HashMap<String, TextRange>,
    ids: Vec<String>,
    id_set: HashSet<String>,
    open_tags: Vec<OpenTag>,
    links: Vec<TextLinkRange>,
    pending_space: bool,
}

impl RangeBuilder {
    fn new(ids: &[String], rel_path: &str) -> Self {
        let id_set: HashSet<String> = ids.iter().cloned().collect();
        let mut ranges = HashMap::new();
        for id in ids {
            ranges.insert(
                id.clone(),
                TextRange {
                    document: rel_path.to_string(),
                    start: 0,
                    end: 0,
                },
            );
        }
        Self {
            text: String::new(),
            ranges,
            ids: ids.to_vec(),
            id_set,
            open_tags: Vec::new(),
            links: Vec::new(),
            pending_space: false,
        }
    }

    fn pos(&self) -> i32 {
        self.text.chars().count() as i32
    }

    fn pending_space_len(&self) -> i32 {
        if self.pending_space && !self.text.is_empty() && !self.text.ends_with('\n') {
            1
        } else {
            0
        }
    }

    fn ensure_block_break(&mut self) {
        if !self.text.is_empty() && !self.text.ends_with('\n') {
            self.text.push('\n');
        }
        self.pending_space = false;
    }

    fn append_text(&mut self, s: &str) {
        for c in s.chars() {
            if c.is_whitespace() || c == '\u{00A0}' {
                if !self.text.is_empty() && !self.text.ends_with('\n') {
                    self.pending_space = true;
                }
            } else {
                if self.pending_space && !self.text.is_empty() && !self.text.ends_with('\n') {
                    self.text.push(' ');
                }
                self.pending_space = false;
                self.text.push(c);
            }
        }
    }

    fn start_tag(&mut self, name: &str, attrs: &[(String, String)], self_closing: bool) {
        if is_block_tag(name) {
            self.ensure_block_break();
        }
        if name == "br" {
            self.text.push('\n');
            self.pending_space = false;
            return;
        }
        let id = attrs
            .iter()
            .find(|(n, _)| n == "id")
            .map(|(_, v)| v.clone())
            .filter(|v| self.id_set.contains(v));
        let link_href = if name == "a" {
            attrs
                .iter()
                .find(|(n, _)| n == "href")
                .map(|(_, v)| v.clone())
                .filter(|v| !v.is_empty())
        } else {
            None
        };
        let start = self.pos() + self.pending_space_len();
        let is_void = is_void_tag(name) || self_closing;
        if let Some(id) = &id {
            if let Some(r) = self.ranges.get_mut(id) {
                r.start = start;
                if is_void {
                    r.end = start;
                }
            }
        }
        if let Some(href) = link_href {
            if is_void {
                self.links.push(TextLinkRange {
                    start,
                    end: start,
                    href,
                });
                if let Some(id) = &id {
                    if let Some(r) = self.ranges.get_mut(id) {
                        r.end = start;
                    }
                }
                return;
            }
            self.open_tags.push(OpenTag {
                name: name.to_string(),
                id,
                link_href: Some(href),
                link_start: start,
            });
        } else if is_void {
            if let Some(id) = &id {
                if let Some(r) = self.ranges.get_mut(id) {
                    r.end = start;
                }
            }
        } else {
            self.open_tags.push(OpenTag {
                name: name.to_string(),
                id,
                link_href: None,
                link_start: start,
            });
        }
    }

    fn end_tag(&mut self, name: &str) {
        if is_block_tag(name) && !is_void_tag(name) {
            self.close_matching(name);
            self.ensure_block_break();
        } else if !is_void_tag(name) {
            self.close_matching(name);
        }
    }

    fn close_matching(&mut self, name: &str) {
        if let Some(pos) = self.open_tags.iter().rposition(|t| t.name == name) {
            let end = self.pos();
            let popped: Vec<OpenTag> = self.open_tags.drain(pos..).collect();
            for tag in popped {
                if let Some(id) = tag.id {
                    if let Some(r) = self.ranges.get_mut(&id) {
                        r.end = end.max(r.start);
                    }
                }
                if let Some(href) = tag.link_href {
                    self.links.push(TextLinkRange {
                        start: tag.link_start,
                        end: end.max(tag.link_start),
                        href,
                    });
                }
            }
        }
    }

    fn finish(
        mut self,
        rel_path: &str,
    ) -> (String, HashMap<String, TextRange>, Vec<TextLinkRange>) {
        let end = self.pos();
        let remaining = std::mem::take(&mut self.open_tags);
        for tag in remaining {
            if let Some(id) = tag.id {
                if let Some(r) = self.ranges.get_mut(&id) {
                    if r.end < r.start {
                        r.end = end.max(r.start);
                    }
                }
            }
            if let Some(href) = tag.link_href {
                self.links.push(TextLinkRange {
                    start: tag.link_start,
                    end: end.max(tag.link_start),
                    href,
                });
            }
        }
        for id in self.ids.clone() {
            if let Some(r) = self.ranges.get_mut(&id) {
                if r.end < r.start {
                    r.end = end.max(r.start);
                }
                r.document = rel_path.to_string();
            }
        }
        while self.text.ends_with(' ') {
            self.text.pop();
        }
        (self.text, self.ranges, self.links)
    }
}

pub fn render_plain_text(
    sanitized_html: &str,
    ids: &[String],
    rel_path: &str,
    raw_html: &str,
) -> (String, HashMap<String, TextRange>, Vec<TextLinkRange>) {
    let tokens = tokenize(sanitized_html, true);
    let mut builder = RangeBuilder::new(ids, rel_path);
    for t in &tokens {
        match t.kind {
            HtmlTokenType::StartTag => {
                let attrs: Vec<(String, String)> = t
                    .attributes
                    .iter()
                    .map(|a| (a.name.clone(), a.value.clone()))
                    .collect();
                builder.start_tag(&t.name, &attrs, t.self_closing);
            }
            HtmlTokenType::EndTag => builder.end_tag(&t.name),
            HtmlTokenType::Text => builder.append_text(&t.text),
            _ => {}
        }
    }
    let _ = raw_html;
    builder.finish(rel_path)
}

struct ReaderHtmlRenderer {
    html: String,
    plain_pos: usize,
    last_newline: bool,
    pending_space: bool,
    highlight: Option<(usize, usize)>,
}

impl ReaderHtmlRenderer {
    fn new(highlight: Option<(usize, usize)>) -> Self {
        Self {
            html: String::new(),
            plain_pos: 0,
            last_newline: true,
            pending_space: false,
            highlight,
        }
    }

    fn ensure_block_break(&mut self) {
        if self.plain_pos > 0 && !self.last_newline {
            self.plain_pos += 1;
            self.last_newline = true;
        }
        self.pending_space = false;
    }

    fn push_text_char(&mut self, c: char, span_open: &mut bool) {
        let in_highlight = self
            .highlight
            .map(|(s, e)| self.plain_pos >= s && self.plain_pos < e)
            .unwrap_or(false);
        if in_highlight != *span_open {
            if in_highlight {
                self.html
                    .push_str("<span style=\"background-color:#ffd54f;color:#111111;\">");
            } else {
                self.html.push_str("</span>");
            }
            *span_open = in_highlight;
        }
        match c {
            '&' => self.html.push_str("&amp;"),
            '<' => self.html.push_str("&lt;"),
            '>' => self.html.push_str("&gt;"),
            _ => self.html.push(c),
        }
        self.plain_pos += 1;
        self.last_newline = false;
    }

    fn flush_pending_space(&mut self) {
        if self.pending_space && self.plain_pos > 0 && !self.last_newline {
            let mut span_open = false;
            self.push_text_char(' ', &mut span_open);
            if span_open {
                self.html.push_str("</span>");
            }
        }
        self.pending_space = false;
    }

    fn append_text(&mut self, text: &str) {
        let mut span_open = false;
        for c in text.chars() {
            if c.is_whitespace() || c == '\u{00A0}' {
                if self.plain_pos > 0 && !self.last_newline {
                    self.pending_space = true;
                }
            } else {
                if self.pending_space && self.plain_pos > 0 && !self.last_newline {
                    self.push_text_char(' ', &mut span_open);
                }
                self.pending_space = false;
                self.push_text_char(c, &mut span_open);
            }
        }
        if span_open {
            self.html.push_str("</span>");
        }
    }
}

/// Render a prepared text document as safe rich HTML for the reader, optionally
/// highlighting one character range (offsets match `plain_text`).
pub fn render_reader_html(prep: &PreparedTextDocument, highlight: Option<&TextRange>) -> String {
    let highlight = highlight.and_then(|r| {
        let start = r.start.max(0) as usize;
        let end = r.end.max(r.start).max(0) as usize;
        if end > start {
            Some((start, end))
        } else {
            None
        }
    });
    let tokens = tokenize(&prep.sanitized_html, true);
    let chars: Vec<char> = prep.sanitized_html.chars().collect();
    let total = chars.len();
    let raw_slice = |start: usize, end: usize| -> String {
        chars[start.min(total)..end.min(total)].iter().collect()
    };
    let mut renderer = ReaderHtmlRenderer::new(highlight);
    for t in &tokens {
        match t.kind {
            HtmlTokenType::StartTag => {
                if t.name == "img" {
                    // Images are not part of the plain-text index; skipping them
                    // keeps click offsets aligned with the rendered text.
                    continue;
                }
                if is_block_tag(&t.name) {
                    renderer.ensure_block_break();
                }
                if t.name == "br" {
                    renderer.plain_pos += 1;
                    renderer.last_newline = true;
                    renderer.pending_space = false;
                    renderer.html.push_str("<br/>");
                    continue;
                }
                if !is_block_tag(&t.name) {
                    renderer.flush_pending_space();
                }
                renderer.html.push_str(&raw_slice(t.start_pos, t.end_pos));
            }
            HtmlTokenType::EndTag => {
                if is_block_tag(&t.name) && !is_void_tag(&t.name) {
                    renderer.ensure_block_break();
                }
                renderer.html.push_str(&raw_slice(t.start_pos, t.end_pos));
            }
            HtmlTokenType::Text => renderer.append_text(&t.text),
            _ => {}
        }
    }
    renderer.html
}

#[derive(Debug, Clone)]
struct PendingDocument {
    book_root: String,
    rel_path: String,
    encoding_hint: String,
}

#[derive(Debug, Default)]
struct TextIndexInner {
    docs: HashMap<String, Arc<PreparedTextDocument>>,
    canonical_paths: HashMap<String, String>,
    pending: HashMap<String, PendingDocument>,
    nav_ranges: HashMap<String, Vec<NavTextRange>>,
    pending_nav_targets: HashMap<String, Vec<(String, i32)>>,
}

#[derive(Debug, Default)]
pub struct TextIndex {
    inner: Mutex<TextIndexInner>,
}

impl TextIndex {
    pub fn new() -> Self {
        Self::default()
    }

    fn lock(&self) -> MutexGuard<'_, TextIndexInner> {
        self.inner.lock().unwrap_or_else(|e| e.into_inner())
    }

    pub fn add_document(&self, book_root: &str, rel_path: &str, raw_html: &str) -> bool {
        let sanitized = sanitize_book_xhtml(raw_html, book_root, rel_path);
        let (plain, ranges, links) =
            render_plain_text(&sanitized.html, &sanitized.ids, rel_path, raw_html);
        let prep = Arc::new(PreparedTextDocument {
            rel_path: rel_path.to_string(),
            raw_html: raw_html.to_string(),
            sanitized_html: sanitized.html,
            plain_text: plain,
            ids: sanitized.ids,
            ranges,
            links,
        });
        let key = key_for(rel_path);
        let mut inner = self.lock();
        inner.pending.remove(&key);
        if let Some(targets) = inner.pending_nav_targets.remove(&key) {
            for (element_id, nav_node_id) in targets {
                if let Some(range) = prep.ranges.get(&element_id) {
                    inner
                        .nav_ranges
                        .entry(key.clone())
                        .or_default()
                        .push(NavTextRange {
                            nav_node_id,
                            start: range.start,
                            end: range.end,
                        });
                }
            }
        }
        inner.docs.insert(key.clone(), prep);
        inner.canonical_paths.insert(key, rel_path.to_string());
        true
    }

    pub fn register_document(&self, book_root: &str, rel_path: &str, encoding_hint: &str) {
        let key = key_for(rel_path);
        let mut inner = self.lock();
        if inner.docs.contains_key(&key) || inner.pending.contains_key(&key) {
            return;
        }
        inner.pending.insert(
            key.clone(),
            PendingDocument {
                book_root: book_root.to_string(),
                rel_path: rel_path.to_string(),
                encoding_hint: encoding_hint.to_string(),
            },
        );
        inner.canonical_paths.insert(key, rel_path.to_string());
    }

    pub fn load_document(&self, book_root: &str, rel_path: &str, encoding_hint: &str) -> bool {
        let abs = Path::new(book_root).join(rel_path);
        let Ok(bytes) = std::fs::read(abs) else {
            return false;
        };
        let html = decode_text_bytes(&bytes, None, encoding_hint);
        self.add_document(book_root, rel_path, &html)
    }

    pub fn document(&self, rel_path: &str) -> Option<Arc<PreparedTextDocument>> {
        let key = key_for(rel_path);
        let pending = {
            let mut inner = self.lock();
            if let Some(d) = inner.docs.get(&key) {
                return Some(d.clone());
            }
            match inner.pending.remove(&key) {
                Some(p) => p,
                None => return None,
            }
        };
        let abs = Path::new(&pending.book_root).join(&pending.rel_path);
        let bytes = match std::fs::read(abs) {
            Ok(b) => b,
            Err(_) => {
                self.lock().canonical_paths.remove(&key);
                return None;
            }
        };
        let html = decode_text_bytes(&bytes, None, &pending.encoding_hint);
        if !self.add_document(&pending.book_root, &pending.rel_path, &html) {
            self.lock().canonical_paths.remove(&key);
            return None;
        }
        self.lock().docs.get(&key).cloned()
    }

    pub fn document_paths(&self) -> Vec<String> {
        let inner = self.lock();
        let mut out: Vec<String> = inner.canonical_paths.values().cloned().collect();
        out.sort_by_key(|s| s.to_lowercase());
        out
    }

    pub fn document_count(&self) -> usize {
        let inner = self.lock();
        inner.docs.len() + inner.pending.len()
    }

    pub fn add_nav_range(&self, rel_path: &str, nav_node_id: i32, range: &TextRange) {
        let mut inner = self.lock();
        inner
            .nav_ranges
            .entry(key_for(rel_path))
            .or_default()
            .push(NavTextRange {
                nav_node_id,
                start: range.start,
                end: range.end,
            });
    }

    pub fn register_nav_target(&self, rel_path: &str, element_id: &str, nav_node_id: i32) {
        if element_id.is_empty() {
            return;
        }
        let key = key_for(rel_path);
        let mut inner = self.lock();
        if let Some(doc) = inner.docs.get(&key) {
            if let Some(range) = doc.ranges.get(element_id) {
                let range = range.clone();
                inner.nav_ranges.entry(key).or_default().push(NavTextRange {
                    nav_node_id,
                    start: range.start,
                    end: range.end,
                });
            }
            return;
        }
        inner
            .pending_nav_targets
            .entry(key)
            .or_default()
            .push((element_id.to_string(), nav_node_id));
    }

    pub fn nav_node_at_position(&self, rel_path: &str, position: i32) -> i32 {
        let key = key_for(rel_path);
        {
            let inner = self.lock();
            if !inner.docs.contains_key(&key) && inner.pending.contains_key(&key) {
                drop(inner);
                let _ = self.document(rel_path);
            }
        }
        let inner = self.lock();
        let Some(ranges) = inner.nav_ranges.get(&key) else {
            return -1;
        };
        let mut best = -1;
        let mut best_span = i32::MAX;
        for r in ranges {
            if position >= r.start && position <= r.end {
                let span = r.end - r.start;
                if span < best_span {
                    best_span = span;
                    best = r.nav_node_id;
                }
            }
        }
        best
    }

    pub fn nav_node_for_range(&self, rel_path: &str, start: i32, end: i32) -> i32 {
        let key = key_for(rel_path);
        {
            let inner = self.lock();
            if !inner.docs.contains_key(&key) && inner.pending.contains_key(&key) {
                drop(inner);
                let _ = self.document(rel_path);
            }
        }
        let inner = self.lock();
        let Some(ranges) = inner.nav_ranges.get(&key) else {
            return -1;
        };
        let mut best = -1;
        let mut best_dist = i32::MAX;
        for r in ranges {
            if r.start <= start && end <= r.end {
                let dist = (start - r.start) + (r.end - end);
                if dist < best_dist {
                    best_dist = dist;
                    best = r.nav_node_id;
                }
            }
        }
        best
    }

    pub fn range_for(&self, rel_path: &str, element_id: &str) -> Option<TextRange> {
        let doc = self.document(rel_path)?;
        doc.ranges.get(element_id).cloned()
    }

    pub fn plain_text_for(&self, rel_path: &str) -> Option<String> {
        Some(self.document(rel_path)?.plain_text.clone())
    }

    pub fn render_document(prep: &PreparedTextDocument) -> String {
        prep.sanitized_html.clone()
    }

    pub fn strip_markers(text: &str) -> String {
        let mut out = String::with_capacity(text.len());
        let mut chars = text.chars().peekable();
        while let Some(c) = chars.next() {
            if c == '\u{2063}' {
                let mut buf = String::new();
                while let Some(&n) = chars.peek() {
                    if n == '\u{2063}' {
                        chars.next();
                        break;
                    }
                    buf.push(n);
                    chars.next();
                }
                if !(buf.starts_with("DLM") && (buf.ends_with('S') || buf.ends_with('E'))) {
                    out.push(c);
                    out.push_str(&buf);
                }
            } else {
                out.push(c);
            }
        }
        out
    }
}

/// Convert a text range in plain text to a slice of that text.
pub fn text_range_slice(plain: &str, range: &TextRange) -> String {
    let chars: Vec<char> = plain.chars().collect();
    let start = range.start.max(0) as usize;
    let end = (range.end.max(range.start).max(0) as usize).min(chars.len());
    if start >= chars.len() || start >= end {
        return String::new();
    }
    chars[start..end].iter().collect()
}
