use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Serialize, Deserialize, Default)]
pub enum DtbType {
    #[default]
    Unknown,
    AudioOnly,
    AudioNcc,
    AudioPartText,
    AudioFullText,
    TextPartAudio,
    TextNcc,
}

impl DtbType {
    pub fn as_str(self) -> &'static str {
        match self {
            DtbType::AudioOnly => "audioOnly",
            DtbType::AudioNcc => "audioNcc",
            DtbType::AudioPartText => "audioPartText",
            DtbType::AudioFullText => "audioFullText",
            DtbType::TextPartAudio => "textPartAudio",
            DtbType::TextNcc => "textNcc",
            DtbType::Unknown => "onbekend",
        }
    }

    pub fn from_str_lenient(value: &str) -> DtbType {
        match value.trim().to_lowercase().as_str() {
            "audioonly" | "audio-only" => DtbType::AudioOnly,
            "audioncc" | "audio-ncc" => DtbType::AudioNcc,
            "audioparttext" | "audio-part-text" => DtbType::AudioPartText,
            "audiofulltext" | "audio-full-text" => DtbType::AudioFullText,
            "textpartaudio" | "text-part-audio" => DtbType::TextPartAudio,
            "textncc" | "text-ncc" => DtbType::TextNcc,
            _ => DtbType::Unknown,
        }
    }

    pub fn has_audio(self) -> bool {
        matches!(
            self,
            DtbType::AudioOnly
                | DtbType::AudioNcc
                | DtbType::AudioPartText
                | DtbType::AudioFullText
                | DtbType::TextPartAudio
        )
    }

    pub fn has_text(self) -> bool {
        matches!(
            self,
            DtbType::AudioNcc
                | DtbType::AudioPartText
                | DtbType::AudioFullText
                | DtbType::TextPartAudio
                | DtbType::TextNcc
        )
    }

    pub fn has_sync(self) -> bool {
        matches!(
            self,
            DtbType::AudioPartText | DtbType::AudioFullText | DtbType::TextPartAudio
        )
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize, Default)]
pub enum NavKind {
    #[default]
    Heading,
    Page,
    Special,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize, Default)]
pub enum Severity {
    Info,
    #[default]
    Warning,
    Error,
}

impl Severity {
    pub fn label(self) -> &'static str {
        match self {
            Severity::Info => "info",
            Severity::Warning => "waarschuwing",
            Severity::Error => "fout",
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct Diagnostic {
    pub severity: Severity,
    pub code: String,
    pub message: String,
    pub file: String,
    pub phrase_index: i32,
}

impl Diagnostic {
    pub fn new(
        severity: Severity,
        code: &str,
        message: impl Into<String>,
        file: impl Into<String>,
        phrase_index: i32,
    ) -> Self {
        Self {
            severity,
            code: code.to_string(),
            message: message.into(),
            file: file.into(),
            phrase_index,
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct NavNode {
    pub id: i32,
    pub label: String,
    pub level: i32,
    pub heading_level: i32,
    pub kind: NavKind,
    pub target_file: String,
    pub target_fragment: String,
    pub ncc_element_id: String,
    pub volume_label: String,
    pub local: bool,
    pub classes: Vec<String>,
    pub phrase_index: i32,
    pub parent: i32,
    pub children: Vec<i32>,
}

impl Default for NavNode {
    fn default() -> Self {
        Self {
            id: -1,
            label: String::new(),
            level: 1,
            heading_level: 0,
            kind: NavKind::Heading,
            target_file: String::new(),
            target_fragment: String::new(),
            ncc_element_id: String::new(),
            volume_label: String::new(),
            local: true,
            classes: Vec::new(),
            phrase_index: -1,
            parent: -1,
            children: Vec::new(),
        }
    }
}

impl NavNode {
    pub fn is_heading(&self) -> bool {
        self.kind == NavKind::Heading
    }
    pub fn is_page(&self) -> bool {
        self.kind == NavKind::Page
    }
    pub fn is_special(&self) -> bool {
        self.kind == NavKind::Special
    }
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct AudioClip {
    pub source: String,
    pub begin: f64,
    pub end: Option<f64>,
    pub original_href: String,
    pub playable: bool,
    pub error: String,
}

impl Default for AudioClip {
    fn default() -> Self {
        Self {
            source: String::new(),
            begin: 0.0,
            end: None,
            original_href: String::new(),
            playable: true,
            error: String::new(),
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct TextRef {
    pub document: String,
    pub element_id: String,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize, Default)]
pub struct Phrase {
    pub index: i32,
    pub clips: Vec<AudioClip>,
    pub text: Option<TextRef>,
    pub smil_file: String,
    pub smil_id: String,
    pub nav_node_id: i32,
    pub nav_node_ids: Vec<i32>,
}

impl Phrase {
    pub fn has_audio(&self) -> bool {
        !self.clips.is_empty()
    }
    pub fn has_text(&self) -> bool {
        self.text.is_some()
    }
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct Book {
    pub id: String,
    pub content_hash: String,
    pub title: String,
    pub authors: Vec<String>,
    pub language: String,
    pub publisher: String,
    pub narrator: String,
    pub date: String,
    pub duration_seconds: f64,
    pub r#type: DtbType,
    pub library_path: String,
    pub ncc_rel_path: String,
    pub import_date: String,
    pub cover_path: String,
    pub cover_source: String,
    pub original_cover_path: String,
    pub set_info: String,
    pub volume_label: String,
    pub is_partial: bool,
    pub warnings: Vec<String>,
    pub extra_metadata: BTreeMap<String, String>,
}

impl Default for Book {
    fn default() -> Self {
        Self {
            id: String::new(),
            content_hash: String::new(),
            title: String::new(),
            authors: Vec::new(),
            language: String::new(),
            publisher: String::new(),
            narrator: String::new(),
            date: String::new(),
            duration_seconds: 0.0,
            r#type: DtbType::Unknown,
            library_path: String::new(),
            ncc_rel_path: String::new(),
            import_date: String::new(),
            cover_path: String::new(),
            cover_source: String::new(),
            original_cover_path: String::new(),
            set_info: String::new(),
            volume_label: String::new(),
            is_partial: false,
            warnings: Vec::new(),
            extra_metadata: BTreeMap::new(),
        }
    }
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize, Default)]
pub struct PlaybackPosition {
    pub phrase_index: i32,
    pub clip_index: i32,
    pub offset_seconds: f64,
}

impl PlaybackPosition {
    pub fn new(phrase_index: i32, clip_index: i32, offset_seconds: f64) -> Self {
        Self {
            phrase_index,
            clip_index,
            offset_seconds,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize, Default)]
pub enum BookmarkKind {
    #[default]
    Manual,
    Automatic,
}

impl BookmarkKind {
    pub fn as_str(self) -> &'static str {
        match self {
            BookmarkKind::Automatic => "automatic",
            BookmarkKind::Manual => "manual",
        }
    }

    pub fn from_str_lenient(value: &str) -> Self {
        match value.trim().to_lowercase().as_str() {
            "automatic" | "auto" | "automatisch" => BookmarkKind::Automatic,
            _ => BookmarkKind::Manual,
        }
    }
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize, Default)]
pub struct Bookmark {
    pub id: i64,
    pub book_id: String,
    pub kind: BookmarkKind,
    pub label: String,
    pub position: PlaybackPosition,
    pub created: String,
}

impl Bookmark {
    pub fn is_automatic(&self) -> bool {
        self.kind == BookmarkKind::Automatic
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize, Default)]
pub struct TextRange {
    pub document: String,
    pub start: i32,
    pub end: i32,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize, Default)]
pub struct CoverCandidate {
    pub data: Vec<u8>,
    pub source: String,
    pub detail: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize, Default)]
pub struct CoverSearchQuery {
    pub title: String,
    pub author: String,
    pub language: String,
}

fn percent_encode_query(value: &str) -> String {
    let mut out = String::new();
    for b in value.as_bytes() {
        match *b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' => {
                out.push(*b as char);
            }
            b' ' => out.push('+'),
            _ => out.push_str(&format!("%{:02X}", b)),
        }
    }
    out
}

impl CoverSearchQuery {
    pub fn query_string(&self) -> String {
        let mut parts: Vec<String> = Vec::new();
        let t = self.title.split_whitespace().collect::<Vec<_>>().join(" ");
        if !t.is_empty() {
            parts.push(format!("\"{}\"", t));
        }
        let a = self.author.split_whitespace().collect::<Vec<_>>().join(" ");
        if !a.is_empty() {
            parts.push(a);
        }
        let lang = self.language.trim().to_lowercase();
        if lang.starts_with("nl") || lang.starts_with("af") {
            parts.push("boekomslag".to_string());
        } else {
            parts.push("book cover".to_string());
        }
        parts.join(" ")
    }

    pub fn google_images_url(&self) -> String {
        format!(
            "https://www.google.com/search?tbm=isch&q={}",
            percent_encode_query(&self.query_string())
        )
    }
}
