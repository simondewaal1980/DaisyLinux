use regex::Regex;
use std::sync::OnceLock;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TextEncoding {
    Utf8,
    Utf16Le,
    Utf16Be,
    Iso88591,
    Windows1252,
}

pub fn encoding_name(enc: TextEncoding) -> &'static str {
    match enc {
        TextEncoding::Utf8 => "UTF-8",
        TextEncoding::Utf16Le => "UTF-16LE",
        TextEncoding::Utf16Be => "UTF-16BE",
        TextEncoding::Iso88591 => "ISO-8859-1",
        TextEncoding::Windows1252 => "Windows-1252",
    }
}

pub fn encoding_from_label(label: &str) -> Option<TextEncoding> {
    let mut l = label.trim().to_lowercase();
    if let Some(i) = l.find(';') {
        l.truncate(i);
    }
    l = l.replace(['"', '\''], "");
    l = l.trim().to_string();
    if let Some(eq) = l.rfind('=') {
        if l.contains("charset") {
            l = l[eq + 1..].trim().to_string();
        }
    }
    if l.is_empty() {
        return None;
    }
    Some(match l.as_str() {
        "utf-8" | "utf8" | "unicode-1-1-utf-8" => TextEncoding::Utf8,
        "utf-16le" | "utf16le" | "utf-16" | "utf16" => TextEncoding::Utf16Le,
        "utf-16be" | "utf16be" => TextEncoding::Utf16Be,
        "iso-8859-1" | "iso8859-1" | "iso_8859-1" | "latin1" | "latin-1" | "l1" | "iso-ir-100"
        | "cp819" => TextEncoding::Iso88591,
        "windows-1252" | "windows1252" | "cp1252" | "win-1252" | "ansi_x3.4-1968" | "us-ascii"
        | "ascii" => TextEncoding::Windows1252,
        _ => return None,
    })
}

fn is_valid_utf8(bytes: &[u8]) -> bool {
    std::str::from_utf8(bytes).is_ok()
}

fn find_meta_content(ascii: &str, name_needle: &str) -> Option<String> {
    let lower = ascii.to_lowercase();
    let needle = name_needle.to_lowercase();
    static CONTENT_RE: OnceLock<Regex> = OnceLock::new();
    let content_re = CONTENT_RE.get_or_init(|| {
        Regex::new(r#"(?i)content\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+))"#).unwrap()
    });
    let mut pos = 0;
    while let Some(rel) = lower[pos..].find("<meta") {
        let start = pos + rel;
        let Some(end_rel) = lower[start..].find('>') else {
            break;
        };
        let end = start + end_rel;
        let tag = &ascii[start..end + 1];
        let tag_lower = tag.to_lowercase();
        if tag_lower.contains(&needle) {
            if let Some(c) = content_re.captures(tag) {
                let v = c
                    .get(1)
                    .or_else(|| c.get(2))
                    .or_else(|| c.get(3))
                    .map(|m| m.as_str())
                    .unwrap_or("");
                return Some(v.trim().to_string());
            }
        }
        pos = end + 1;
    }
    None
}

fn find_meta_charset_attr(ascii: &str) -> Option<String> {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| {
        Regex::new(r#"(?i)<meta\b[^>]*\bcharset\s*=\s*["']?([A-Za-z0-9._:-]+)"#).unwrap()
    });
    re.captures(ascii).map(|c| c[1].to_string())
}

pub fn detect_encoding(bytes: &[u8], inherited_hint: &str) -> TextEncoding {
    if bytes.starts_with(&[0xEF, 0xBB, 0xBF]) {
        return TextEncoding::Utf8;
    }
    if bytes.starts_with(&[0xFF, 0xFE]) {
        return TextEncoding::Utf16Le;
    }
    if bytes.starts_with(&[0xFE, 0xFF]) {
        return TextEncoding::Utf16Be;
    }
    let n = bytes.len().min(16384);
    let prefix = String::from_utf8_lossy(&bytes[..n]).to_string();

    static XML_RE: OnceLock<Regex> = OnceLock::new();
    let xml_re = XML_RE.get_or_init(|| {
        Regex::new(r#"(?i)<\?xml\b[^>]*\bencoding\s*=\s*["']([^"']+)["']"#).unwrap()
    });
    if let Some(c) = xml_re.captures(&prefix) {
        if let Some(enc) = encoding_from_label(&c[1]) {
            return enc;
        }
    }

    let mut content;
    if let Some(c) = find_meta_content(&prefix, "http-equiv") {
        content = c;
        if let Some(enc) = encoding_from_label(&content) {
            return enc;
        }
    }
    if let Some(c) = find_meta_content(&prefix, "content-type") {
        content = c;
        if let Some(enc) = encoding_from_label(&content) {
            return enc;
        }
    }
    if let Some(charset) = find_meta_charset_attr(&prefix) {
        if let Some(enc) = encoding_from_label(&charset) {
            return enc;
        }
    }
    if let Some(c) = find_meta_content(&prefix, "ncc:charset") {
        if let Some(enc) = encoding_from_label(&c) {
            return enc;
        }
    }
    if !inherited_hint.is_empty() {
        if let Some(enc) = encoding_from_label(inherited_hint) {
            return enc;
        }
    }
    if let Some(c) = find_meta_content(&prefix, "dc:language") {
        if let Some(enc) = encoding_from_label(&c) {
            return enc;
        }
    }
    if is_valid_utf8(bytes) {
        TextEncoding::Utf8
    } else {
        TextEncoding::Windows1252
    }
}

const CP1252: [u16; 32] = [
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039,
    0x0152, 0x008D, 0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
];

pub fn decode_text_bytes(
    bytes: &[u8],
    used: Option<&mut TextEncoding>,
    inherited_hint: &str,
) -> String {
    let enc = detect_encoding(bytes, inherited_hint);
    if let Some(u) = used {
        *u = enc;
    }
    let data: &[u8] = match enc {
        TextEncoding::Utf8 if bytes.starts_with(&[0xEF, 0xBB, 0xBF]) => &bytes[3..],
        TextEncoding::Utf16Le if bytes.starts_with(&[0xFF, 0xFE]) => &bytes[2..],
        TextEncoding::Utf16Be if bytes.starts_with(&[0xFE, 0xFF]) => &bytes[2..],
        _ => bytes,
    };
    match enc {
        TextEncoding::Utf8 => String::from_utf8_lossy(data).to_string(),
        TextEncoding::Utf16Le => {
            let units: Vec<u16> = data
                .chunks_exact(2)
                .map(|c| u16::from_le_bytes([c[0], c[1]]))
                .collect();
            char::decode_utf16(units)
                .map(|r| r.unwrap_or('\u{FFFD}'))
                .collect()
        }
        TextEncoding::Utf16Be => {
            let units: Vec<u16> = data
                .chunks_exact(2)
                .map(|c| u16::from_be_bytes([c[0], c[1]]))
                .collect();
            char::decode_utf16(units)
                .map(|r| r.unwrap_or('\u{FFFD}'))
                .collect()
        }
        TextEncoding::Iso88591 => data.iter().map(|&b| b as char).collect(),
        TextEncoding::Windows1252 => {
            let mut out = String::with_capacity(data.len());
            for &b in data {
                if (0x80..=0x9F).contains(&b) {
                    out.push(
                        char::from_u32(CP1252[(b - 0x80) as usize] as u32).unwrap_or('\u{FFFD}'),
                    );
                } else {
                    out.push(b as char);
                }
            }
            out
        }
    }
}

pub fn decode_ncc_bytes(bytes: &[u8], used: Option<&mut TextEncoding>) -> String {
    decode_text_bytes(bytes, used, "")
}
