use crate::uri::{normalize_book_path, percent_decode, resolve_book_uri, split_href};
use std::collections::{HashMap, HashSet};
use std::sync::OnceLock;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum HtmlTokenType {
    StartTag,
    EndTag,
    Text,
    Comment,
    Doctype,
    Declaration,
}

#[derive(Debug, Clone, Default)]
pub struct HtmlAttr {
    pub name: String,
    pub value: String,
}

#[derive(Debug, Clone, Default)]
pub struct HtmlToken {
    pub kind: HtmlTokenType,
    pub name: String,
    pub attributes: Vec<HtmlAttr>,
    pub self_closing: bool,
    pub raw_text: bool,
    pub text: String,
    pub start_pos: usize,
    pub end_pos: usize,
}

impl Default for HtmlTokenType {
    fn default() -> Self {
        HtmlTokenType::Text
    }
}

impl HtmlToken {
    pub fn has_attr(&self, attr: &str) -> bool {
        self.attributes.iter().any(|a| a.name == attr)
    }
    pub fn attr(&self, attr: &str) -> &str {
        self.attributes
            .iter()
            .find(|a| a.name == attr)
            .map(|a| a.value.as_str())
            .unwrap_or("")
    }
}

fn is_space(c: char) -> bool {
    matches!(c, ' ' | '\t' | '\n' | '\r' | '\u{000C}')
}

fn is_name_char(c: char) -> bool {
    c.is_alphanumeric() || matches!(c, '-' | '_' | ':' | '.')
}

fn named_entities() -> &'static HashMap<&'static str, &'static str> {
    static MAP: OnceLock<HashMap<&'static str, &'static str>> = OnceLock::new();
    MAP.get_or_init(|| {
        HashMap::from([
            ("amp", "&"),
            ("lt", "<"),
            ("gt", ">"),
            ("quot", "\""),
            ("apos", "'"),
            ("nbsp", "\u{00A0}"),
            ("mdash", "\u{2014}"),
            ("ndash", "\u{2013}"),
            ("hellip", "\u{2026}"),
            ("lsquo", "\u{2018}"),
            ("rsquo", "\u{2019}"),
            ("ldquo", "\u{201C}"),
            ("rdquo", "\u{201D}"),
            ("euro", "\u{20AC}"),
            ("copy", "\u{00A9}"),
            ("reg", "\u{00AE}"),
            ("trade", "\u{2122}"),
            ("deg", "\u{00B0}"),
            ("eacute", "\u{00E9}"),
            ("egrave", "\u{00E8}"),
            ("ecirc", "\u{00EA}"),
            ("auml", "\u{00E4}"),
            ("ouml", "\u{00F6}"),
            ("uuml", "\u{00FC}"),
            ("Auml", "\u{00C4}"),
            ("Ouml", "\u{00D6}"),
            ("Uuml", "\u{00DC}"),
            ("ccedil", "\u{00E7}"),
            ("szlig", "\u{00DF}"),
            ("agrave", "\u{00E0}"),
            ("acirc", "\u{00E2}"),
            ("ocirc", "\u{00F4}"),
            ("ucirc", "\u{00FB}"),
            ("icirc", "\u{00EE}"),
            ("iuml", "\u{00EF}"),
            ("euml", "\u{00EB}"),
        ])
    })
}

pub fn decode_entities(text: &str) -> String {
    if !text.contains('&') {
        return text.to_string();
    }
    let chars: Vec<char> = text.chars().collect();
    let n = chars.len();
    let mut out = String::with_capacity(text.len());
    let mut i = 0;
    let named = named_entities();
    while i < n {
        let c = chars[i];
        if c != '&' {
            out.push(c);
            i += 1;
            continue;
        }
        let semi = (i + 1..n.min(i + 17)).find(|&j| chars[j] == ';');
        let Some(semi) = semi else {
            out.push(c);
            i += 1;
            continue;
        };
        let body: String = chars[i + 1..semi].iter().collect();
        let mut replaced = false;
        if let Some(rest) = body.strip_prefix('#') {
            let parsed = if let Some(hex) = rest.strip_prefix(['x', 'X']) {
                u32::from_str_radix(hex, 16).ok()
            } else {
                rest.parse::<u32>().ok()
            };
            if let Some(code) = parsed {
                if code > 0 && code <= 0x10FFFF && !(0xD800..=0xDFFF).contains(&code) {
                    if let Some(ch) = char::from_u32(code) {
                        out.push(ch);
                        i = semi + 1;
                        replaced = true;
                    }
                }
            }
        } else if let Some(v) = named.get(body.as_str()) {
            out.push_str(v);
            i = semi + 1;
            replaced = true;
        }
        if !replaced {
            out.push(c);
            i += 1;
        }
    }
    out
}

pub fn escape_html(text: &str) -> String {
    let mut out = String::with_capacity(text.len() + 16);
    for c in text.chars() {
        match c {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            c if (c as u32) < 0x20 && !matches!(c, '\n' | '\r' | '\t') => out.push(' '),
            c => out.push(c),
        }
    }
    out
}

pub fn escape_attr(text: &str) -> String {
    let mut out = String::with_capacity(text.len() + 16);
    for c in text.chars() {
        match c {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            '"' => out.push_str("&quot;"),
            c => out.push(c),
        }
    }
    out
}

fn slice(chars: &[char], start: usize, end: usize) -> String {
    chars[start.min(chars.len())..end.min(chars.len())]
        .iter()
        .collect()
}

fn lower_chars(chars: &[char]) -> String {
    chars.iter().collect::<String>().to_lowercase()
}

pub fn tokenize(html: &str, decode_ent: bool) -> Vec<HtmlToken> {
    let chars: Vec<char> = html.chars().collect();
    let n = chars.len();
    let mut tokens: Vec<HtmlToken> = Vec::new();
    let mut pos = 0usize;

    let add_text = |tokens: &mut Vec<HtmlToken>, start: usize, end: usize, raw: bool| {
        if end <= start {
            return;
        }
        let raw_text = slice(&chars, start, end);
        let text = if decode_ent && !raw {
            decode_entities(&raw_text)
        } else {
            raw_text
        };
        if text.is_empty() {
            return;
        }
        tokens.push(HtmlToken {
            kind: HtmlTokenType::Text,
            text,
            raw_text: raw,
            start_pos: start,
            end_pos: end,
            ..Default::default()
        });
    };

    while pos < n {
        let c = chars[pos];
        if c != '<' {
            let next = chars[pos..]
                .iter()
                .position(|&x| x == '<')
                .map(|i| pos + i)
                .unwrap_or(n);
            add_text(&mut tokens, pos, next, false);
            pos = next;
            continue;
        }
        let starts = |needle: &str| -> bool {
            let nc: Vec<char> = needle.chars().collect();
            pos + nc.len() <= n && chars[pos..pos + nc.len()] == nc[..]
        };
        if starts("<!--") {
            let rel = chars[pos + 4..]
                .windows(3)
                .position(|w| w == ['-', '-', '>']);
            let end = rel.map(|i| pos + 4 + i);
            let content_end = end.unwrap_or(n);
            tokens.push(HtmlToken {
                kind: HtmlTokenType::Comment,
                text: slice(&chars, pos + 4, content_end),
                start_pos: pos,
                end_pos: end.map(|e| e + 3).unwrap_or(n),
                ..Default::default()
            });
            pos = end.map(|e| e + 3).unwrap_or(n);
            continue;
        }
        if starts("<![CDATA[") {
            let rel = chars[pos + 9..]
                .windows(3)
                .position(|w| w == [']', ']', '>']);
            let end = rel.map(|i| pos + 9 + i);
            let content_end = end.unwrap_or(n);
            tokens.push(HtmlToken {
                kind: HtmlTokenType::Text,
                text: slice(&chars, pos + 9, content_end),
                raw_text: true,
                start_pos: pos,
                end_pos: end.map(|e| e + 3).unwrap_or(n),
                ..Default::default()
            });
            pos = end.map(|e| e + 3).unwrap_or(n);
            continue;
        }
        if starts("<!") {
            let end = chars[pos + 2..]
                .iter()
                .position(|&x| x == '>')
                .map(|i| pos + 2 + i);
            tokens.push(HtmlToken {
                kind: HtmlTokenType::Doctype,
                text: slice(&chars, pos, end.map(|e| e + 1).unwrap_or(n)),
                start_pos: pos,
                end_pos: end.map(|e| e + 1).unwrap_or(n),
                ..Default::default()
            });
            pos = end.map(|e| e + 1).unwrap_or(n);
            continue;
        }
        if starts("<?") {
            let mut end = chars[pos + 2..]
                .iter()
                .position(|&x| x == '>')
                .map(|i| pos + 2 + i);
            if end.is_none() {
                end = chars[pos + 2..]
                    .windows(2)
                    .position(|w| w == ['?', '>'])
                    .map(|i| pos + 2 + i);
            }
            tokens.push(HtmlToken {
                kind: HtmlTokenType::Declaration,
                text: slice(&chars, pos, end.map(|e| e + 1).unwrap_or(n)),
                start_pos: pos,
                end_pos: end.map(|e| e + 1).unwrap_or(n),
                ..Default::default()
            });
            pos = end.map(|e| e + 1).unwrap_or(n);
            continue;
        }
        if pos + 1 < n && chars[pos + 1] == '/' {
            let mut i = pos + 2;
            while i < n && is_space(chars[i]) {
                i += 1;
            }
            let name_start = i;
            while i < n && is_name_char(chars[i]) {
                i += 1;
            }
            let name = lower_chars(&chars[name_start..i]);
            let mut end = chars[i..].iter().position(|&x| x == '>').map(|off| i + off);
            if end.is_none() {
                end = if n > 0 { Some(n - 1) } else { Some(0) };
            }
            let end = end.unwrap_or(n - 1);
            tokens.push(HtmlToken {
                kind: HtmlTokenType::EndTag,
                name,
                start_pos: pos,
                end_pos: end + 1,
                ..Default::default()
            });
            pos = end + 1;
            continue;
        }
        if pos + 1 < n && chars[pos + 1].is_alphabetic() {
            let mut i = pos + 1;
            let name_start = i;
            while i < n && is_name_char(chars[i]) {
                i += 1;
            }
            let name = lower_chars(&chars[name_start..i]);
            let mut t = HtmlToken {
                kind: HtmlTokenType::StartTag,
                name: name.clone(),
                start_pos: pos,
                ..Default::default()
            };
            let mut closed = false;
            while i < n {
                while i < n && is_space(chars[i]) {
                    i += 1;
                }
                if i >= n {
                    break;
                }
                let ch = chars[i];
                if ch == '>' {
                    i += 1;
                    closed = true;
                    break;
                }
                if ch == '/' {
                    if i + 1 < n && chars[i + 1] == '>' {
                        t.self_closing = true;
                        i += 2;
                        closed = true;
                        break;
                    }
                    i += 1;
                    continue;
                }
                let attr_start = i;
                while i < n
                    && !is_space(chars[i])
                    && chars[i] != '='
                    && chars[i] != '>'
                    && chars[i] != '/'
                {
                    i += 1;
                }
                if i == attr_start {
                    i += 1;
                    continue;
                }
                let mut attr_name = lower_chars(&chars[attr_start..i]);
                while i < n && is_space(chars[i]) {
                    i += 1;
                }
                let mut attr_value = String::new();
                if i < n && chars[i] == '=' {
                    i += 1;
                    while i < n && is_space(chars[i]) {
                        i += 1;
                    }
                    if i < n && (chars[i] == '"' || chars[i] == '\'') {
                        let quote = chars[i];
                        i += 1;
                        let val_start = i;
                        while i < n && chars[i] != quote {
                            i += 1;
                        }
                        attr_value = slice(&chars, val_start, i);
                        if i < n {
                            i += 1;
                        }
                    } else {
                        let val_start = i;
                        while i < n && !is_space(chars[i]) && chars[i] != '>' {
                            i += 1;
                        }
                        attr_value = slice(&chars, val_start, i);
                        if attr_value.ends_with('/') && i < n && chars[i] == '>' {
                            attr_value.pop();
                            t.self_closing = true;
                        }
                    }
                    if decode_ent {
                        attr_value = decode_entities(&attr_value);
                    }
                }
                if attr_name == "xml:lang" {
                    attr_name = "lang".to_string();
                }
                t.attributes.push(HtmlAttr {
                    name: attr_name,
                    value: attr_value,
                });
            }
            pos = if closed { i } else { n };
            t.end_pos = pos;
            tokens.push(t.clone());

            if !t.self_closing && (name == "script" || name == "style") {
                let close_needle: Vec<char> = format!("</{}", name).chars().collect();
                let close = if pos + close_needle.len() <= n {
                    chars[pos..]
                        .windows(close_needle.len())
                        .position(|w| {
                            w.iter()
                                .zip(close_needle.iter())
                                .all(|(a, b)| a.to_ascii_lowercase() == *b)
                        })
                        .map(|i| pos + i)
                } else {
                    None
                };
                if let Some(close) = close {
                    add_text(&mut tokens, pos, close, true);
                    pos = close;
                } else {
                    add_text(&mut tokens, pos, n, true);
                    pos = n;
                }
            }
            continue;
        }
        // Lone '<' is plain text.
        let next = chars[pos + 1..]
            .iter()
            .position(|&x| x == '<')
            .map(|i| pos + 1 + i)
            .unwrap_or(n);
        add_text(&mut tokens, pos, next, false);
        pos = next;
    }
    tokens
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

fn is_drop_with_content(name: &str) -> bool {
    matches!(
        name,
        "script"
            | "style"
            | "iframe"
            | "frame"
            | "frameset"
            | "object"
            | "embed"
            | "applet"
            | "form"
            | "svg"
            | "math"
            | "template"
            | "canvas"
            | "audio"
            | "video"
            | "source"
            | "track"
            | "map"
    )
}

fn is_allowed_tag(name: &str) -> bool {
    matches!(
        name,
        "a" | "abbr"
            | "acronym"
            | "address"
            | "article"
            | "aside"
            | "b"
            | "bdi"
            | "bdo"
            | "big"
            | "blockquote"
            | "br"
            | "caption"
            | "center"
            | "cite"
            | "code"
            | "col"
            | "colgroup"
            | "dd"
            | "del"
            | "dfn"
            | "div"
            | "dl"
            | "dt"
            | "em"
            | "figcaption"
            | "figure"
            | "footer"
            | "h1"
            | "h2"
            | "h3"
            | "h4"
            | "h5"
            | "h6"
            | "header"
            | "hr"
            | "i"
            | "img"
            | "ins"
            | "kbd"
            | "li"
            | "main"
            | "mark"
            | "nav"
            | "ol"
            | "p"
            | "pre"
            | "q"
            | "s"
            | "samp"
            | "section"
            | "small"
            | "span"
            | "strike"
            | "strong"
            | "sub"
            | "sup"
            | "table"
            | "tbody"
            | "td"
            | "tfoot"
            | "th"
            | "thead"
            | "time"
            | "tr"
            | "tt"
            | "u"
            | "ul"
            | "var"
            | "wbr"
    )
}

fn has_unsafe_scheme(href: &str) -> bool {
    let l = href.trim().to_lowercase();
    if l.starts_with("http://") || l.starts_with("https://") {
        return false;
    }
    let compact: String = l
        .chars()
        .filter(|&c| (c as u32) > 0x20 && (c as u32) != 0x7F)
        .collect();
    static RE: OnceLock<regex::Regex> = OnceLock::new();
    let re = RE.get_or_init(|| regex::Regex::new(r"^[a-z][a-z0-9+.-]*:").unwrap());
    re.is_match(&compact)
}

#[derive(Debug, Clone, Default)]
pub struct SanitizedHtml {
    pub html: String,
    pub ids: Vec<String>,
}

pub fn sanitize_book_xhtml(html: &str, book_root: &str, base_doc_rel: &str) -> SanitizedHtml {
    let tokens = tokenize(html, true);
    let mut out = String::with_capacity(html.len());
    let mut ids: Vec<String> = Vec::new();
    let mut id_set: HashSet<String> = HashSet::new();
    let mut skip_tag = String::new();
    let mut skip_depth = 0i32;

    for t in &tokens {
        match t.kind {
            HtmlTokenType::Text => {
                if skip_depth > 0 {
                    continue;
                }
                let clean = t.text.replace('\u{2063}', "");
                out.push_str(&escape_html(&clean));
            }
            HtmlTokenType::Comment | HtmlTokenType::Doctype | HtmlTokenType::Declaration => {}
            HtmlTokenType::StartTag => {
                let name = t.name.as_str();
                if skip_depth > 0 {
                    if name == skip_tag && !t.self_closing {
                        skip_depth += 1;
                    }
                    continue;
                }
                if is_drop_with_content(name) {
                    if !t.self_closing && !is_void_tag(name) {
                        skip_tag = name.to_string();
                        skip_depth = 1;
                    }
                    continue;
                }
                if !is_allowed_tag(name) {
                    continue;
                }

                let mut id = t.attr("id").to_string();
                if name == "a" && id.is_empty() {
                    id = t.attr("name").to_string();
                }
                id = id.replace('\u{2063}', "").replace(['\n', '\r'], "");

                let mut href = String::new();
                if name == "a" {
                    let raw = t.attr("href").trim();
                    if !raw.is_empty() {
                        let l = raw.to_lowercase();
                        let has_scheme = regex::Regex::new(r"^[A-Za-z][A-Za-z0-9+.-]*:")
                            .unwrap()
                            .is_match(raw);
                        if raw.starts_with('#') {
                            href = raw.to_string();
                        } else if l.starts_with("http://") || l.starts_with("https://") {
                            href = raw.to_string();
                        } else if !has_unsafe_scheme(raw) {
                            if has_scheme {
                                // drive-letter style or unknown scheme without ://
                                // handled by resolve below for relative paths
                            }
                            let split = split_href(raw);
                            if split.path.is_empty() {
                                if !split.fragment.is_empty() && !has_scheme {
                                    href = format!("#{}", split.fragment);
                                }
                            } else if !has_scheme {
                                let r =
                                    resolve_book_uri(book_root, base_doc_rel, &split.path, true);
                                if r.ok && !r.external && !r.escaped_root {
                                    href = r.rel_path;
                                    if !split.fragment.is_empty() {
                                        href.push('#');
                                        href.push_str(&split.fragment);
                                    }
                                }
                            }
                        }
                    }
                }

                let mut img_src = String::new();
                let mut keep = true;
                if name == "img" {
                    let raw_src = t.attr("src").trim();
                    if raw_src.is_empty() || has_unsafe_scheme(raw_src) || raw_src.starts_with("//")
                    {
                        keep = false;
                    } else {
                        let split = split_href(raw_src);
                        let r = resolve_book_uri(book_root, base_doc_rel, &split.path, true);
                        if !r.ok || r.external || r.escaped_root || !r.exists {
                            keep = false;
                        } else {
                            let lower = r.rel_path.to_lowercase();
                            if lower.ends_with(".svg")
                                || lower.ends_with(".svgz")
                                || lower.ends_with(".html")
                                || lower.ends_with(".xhtml")
                                || lower.ends_with(".js")
                            {
                                keep = false;
                            } else {
                                img_src = r.rel_path;
                            }
                        }
                    }
                }
                if name == "a" && t.has_attr("href") && href.is_empty() {
                    keep = false;
                }
                if !keep {
                    continue;
                }
                if !id.is_empty() && id_set.insert(id.clone()) {
                    ids.push(id.clone());
                }
                out.push('<');
                out.push_str(name);
                if !id.is_empty() {
                    out.push_str(&format!(" id=\"{}\"", escape_attr(&id)));
                }
                let lang = t.attr("lang");
                if !lang.is_empty() {
                    out.push_str(&format!(" lang=\"{}\"", escape_attr(lang)));
                }
                let dir = t.attr("dir").to_lowercase();
                if dir == "ltr" || dir == "rtl" {
                    out.push_str(&format!(" dir=\"{}\"", dir));
                }
                if name == "a" && !href.is_empty() {
                    out.push_str(&format!(" href=\"{}\"", escape_attr(&href)));
                }
                if name == "img" {
                    out.push_str(&format!(" src=\"{}\"", escape_attr(&img_src)));
                    out.push_str(&format!(" alt=\"{}\"", escape_attr(t.attr("alt"))));
                    if let Ok(w) = t.attr("width").parse::<i32>() {
                        if w > 0 && w <= 4096 {
                            out.push_str(&format!(" width=\"{}\"", w));
                        }
                    }
                    if let Ok(h) = t.attr("height").parse::<i32>() {
                        if h > 0 && h <= 4096 {
                            out.push_str(&format!(" height=\"{}\"", h));
                        }
                    }
                }
                if name == "td" || name == "th" {
                    if let Ok(cs) = t.attr("colspan").parse::<i32>() {
                        if (1..=100).contains(&cs) {
                            out.push_str(&format!(" colspan=\"{}\"", cs));
                        }
                    }
                    if let Ok(rs) = t.attr("rowspan").parse::<i32>() {
                        if (1..=100).contains(&rs) {
                            out.push_str(&format!(" rowspan=\"{}\"", rs));
                        }
                    }
                }
                let title = t.attr("title");
                if !title.is_empty() {
                    out.push_str(&format!(" title=\"{}\"", escape_attr(title)));
                }
                let alt = t.attr("alt");
                if name != "img" && !alt.is_empty() {
                    out.push_str(&format!(" alt=\"{}\"", escape_attr(alt)));
                }
                if t.self_closing || is_void_tag(name) {
                    out.push_str("/>");
                } else {
                    out.push('>');
                }
            }
            HtmlTokenType::EndTag => {
                let name = t.name.as_str();
                if skip_depth > 0 {
                    if name == skip_tag {
                        skip_depth -= 1;
                        if skip_depth <= 0 {
                            skip_tag.clear();
                        }
                    }
                    continue;
                }
                if !is_allowed_tag(name) || is_void_tag(name) {
                    continue;
                }
                out.push_str(&format!("</{}>", name));
            }
        }
    }
    SanitizedHtml { html: out, ids }
}

pub fn extract_html_ids(html: &str) -> Vec<String> {
    let mut ids = Vec::new();
    let mut seen = HashSet::new();
    for t in tokenize(html, true) {
        if t.kind != HtmlTokenType::StartTag {
            continue;
        }
        let mut id = t.attr("id").to_string();
        if id.is_empty() && t.name == "a" {
            id = t.attr("name").to_string();
        }
        if !id.is_empty() && seen.insert(id.clone()) {
            ids.push(id);
        }
    }
    ids
}

#[allow(dead_code)]
pub fn normalize_href_path(input: &str) -> String {
    percent_decode(&normalize_book_path(input).0)
}

pub struct HtmlLite;

impl HtmlLite {
    pub fn tokenize(html: &str, decode_entities: bool) -> Vec<HtmlToken> {
        tokenize(html, decode_entities)
    }
    pub fn decode_entities(text: &str) -> String {
        decode_entities(text)
    }
    pub fn escape_html(text: &str) -> String {
        escape_html(text)
    }
    pub fn escape_attr(text: &str) -> String {
        escape_attr(text)
    }
}
