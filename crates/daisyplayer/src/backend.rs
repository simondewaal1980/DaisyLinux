//! Qt/QML backend for DaisyLinux. All audio, parsing, library and browser
//! logic lives in `daisy-core`; this QObject exposes state and actions to QML.

use std::cell::RefCell;
use std::collections::{HashSet, VecDeque};
use std::path::{Path, PathBuf};
use std::pin::Pin;
use std::rc::Rc;
use std::sync::{Arc, Mutex};

use cxx_qt::CxxQtType;
use cxx_qt_lib::{QString, QStringList};
use daisy_core::browser::download_manager::{
    DownloadEvent, DownloadManager, DownloadPurpose, DownloadState,
};
use daisy_core::browser::start_page::start_page_html;
use daisy_core::clock::format_clock;
use daisy_core::cover_manager::{load_validated_image, CoverLimits, CoverManager};
use daisy_core::import_service::{ImportResult, ImportService};
use daisy_core::models::*;
use daisy_core::planner::{current_heading, global_time_for_position};
use daisy_core::playback::session::{PlaybackEvent, PlaybackSession, SessionEvent, State};
use daisy_core::settings::{
    app_theme_from_string, app_theme_to_string, AppTheme, ReaderTheme, Settings,
};
use daisy_core::{
    find_case_insensitive_file, load_book_package, percent_decode, render_reader_html, split_href,
    Catalog, FfmpegDecoder, LoadedBook,
};
use serde_json::{json, Value};

#[cxx_qt::bridge]
pub mod ffi {
    unsafe extern "C++" {
        include!("cxx-qt-lib/qstring.h");
        type QString = cxx_qt_lib::QString;

        include!("cxx-qt-lib/qstringlist.h");
        type QStringList = cxx_qt_lib::QStringList;
    }

    unsafe extern "RustQt" {
        #[qobject]
        #[qml_element]
        #[qproperty(QString, library_json, cxx_name = "libraryJson")]
        #[qproperty(i32, library_revision, cxx_name = "libraryRevision")]
        #[qproperty(QString, last_book_id, cxx_name = "lastBookId")]
        #[qproperty(QString, theme)]
        #[qproperty(bool, system_dark, cxx_name = "systemDark")]
        #[qproperty(QString, window_title, cxx_name = "windowTitle")]
        #[qproperty(QString, status_message, cxx_name = "statusMessage")]
        #[qproperty(i32, status_revision, cxx_name = "statusRevision")]
        #[qproperty(bool, alert_visible, cxx_name = "alertVisible")]
        #[qproperty(QString, alert_title, cxx_name = "alertTitle")]
        #[qproperty(QString, alert_text, cxx_name = "alertText")]
        #[qproperty(i32, alert_revision, cxx_name = "alertRevision")]
        #[qproperty(bool, choice_visible, cxx_name = "choiceVisible")]
        #[qproperty(QString, choice_titles_json, cxx_name = "choiceTitlesJson")]
        #[qproperty(i32, choice_revision, cxx_name = "choiceRevision")]
        #[qproperty(bool, delete_prompt_visible, cxx_name = "deletePromptVisible")]
        #[qproperty(QString, delete_prompt_path, cxx_name = "deletePromptPath")]
        #[qproperty(bool, progress_prompt_visible, cxx_name = "progressPromptVisible")]
        #[qproperty(QString, progress_prompt_text, cxx_name = "progressPromptText")]
        #[qproperty(i32, tab_request, cxx_name = "tabRequest")]
        #[qproperty(i32, tab_request_seq, cxx_name = "tabRequestSeq")]
        #[qproperty(QString, reader_meta_json, cxx_name = "readerMetaJson")]
        #[qproperty(i32, reader_meta_revision, cxx_name = "readerMetaRevision")]
        #[qproperty(QString, reader_nav_json, cxx_name = "readerNavJson")]
        #[qproperty(i32, reader_nav_revision, cxx_name = "readerNavRevision")]
        #[qproperty(QString, reader_bookmarks_json, cxx_name = "readerBookmarksJson")]
        #[qproperty(i32, reader_bookmarks_revision, cxx_name = "readerBookmarksRevision")]
        #[qproperty(QString, reader_html, cxx_name = "readerHtml")]
        #[qproperty(i32, reader_html_revision, cxx_name = "readerHtmlRevision")]
        #[qproperty(i32, reader_focus_start, cxx_name = "readerFocusStart")]
        #[qproperty(i32, reader_focus_end, cxx_name = "readerFocusEnd")]
        #[qproperty(i32, reader_focus_seq, cxx_name = "readerFocusSeq")]
        #[qproperty(bool, reader_focus_select, cxx_name = "readerFocusSelect")]
        #[qproperty(
            bool,
            external_link_prompt_visible,
            cxx_name = "externalLinkPromptVisible"
        )]
        #[qproperty(QString, external_link_url, cxx_name = "externalLinkUrl")]
        #[qproperty(QString, playback_json, cxx_name = "playbackJson")]
        #[qproperty(i32, playback_revision, cxx_name = "playbackRevision")]
        #[qproperty(QString, cover_json, cxx_name = "coverJson")]
        #[qproperty(i32, cover_revision, cxx_name = "coverRevision")]
        #[qproperty(QString, downloads_json, cxx_name = "downloadsJson")]
        #[qproperty(i32, downloads_revision, cxx_name = "downloadsRevision")]
        #[qproperty(QString, browser_request_url, cxx_name = "browserRequestUrl")]
        #[qproperty(i32, browser_request_seq, cxx_name = "browserRequestSeq")]
        #[qproperty(QString, start_page_file_url, cxx_name = "startPageFileUrl")]
        #[qproperty(QString, web_download_job_id, cxx_name = "webDownloadJobId")]
        #[qproperty(QString, web_download_directory, cxx_name = "webDownloadDirectory")]
        #[qproperty(QString, web_download_file_name, cxx_name = "webDownloadFileName")]
        #[qproperty(bool, smoke_test, cxx_name = "smokeTest")]
        type Backend = super::BackendRust;

        #[qinvokable]
        #[rust_name = "init"]
        fn init(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "poll"]
        fn poll(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "refresh_library"]
        fn refreshLibrary(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "import_paths"]
        fn importPaths(self: Pin<&mut Backend>, paths: &QStringList);

        #[qinvokable]
        #[rust_name = "import_path"]
        fn importPath(self: Pin<&mut Backend>, path: &QString);

        #[qinvokable]
        #[rust_name = "confirm_import_choice"]
        fn confirmImportChoice(self: Pin<&mut Backend>, indices: &QString);

        #[qinvokable]
        #[rust_name = "cancel_import_choice"]
        fn cancelImportChoice(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "answer_delete_source_zip"]
        fn answerDeleteSourceZip(self: Pin<&mut Backend>, delete_file: bool);

        #[qinvokable]
        #[rust_name = "open_book"]
        fn openBook(self: Pin<&mut Backend>, book_id: &QString, resume: bool);

        #[qinvokable]
        #[rust_name = "answer_progress_prompt"]
        fn answerProgressPrompt(self: Pin<&mut Backend>, resume: bool);

        #[qinvokable]
        #[rust_name = "delete_book"]
        fn deleteBook(self: Pin<&mut Backend>, book_id: &QString);

        #[qinvokable]
        #[rust_name = "tab_changed"]
        fn tabChanged(self: Pin<&mut Backend>, index: i32);

        #[qinvokable]
        #[rust_name = "close_alert"]
        fn closeAlert(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "preview_cover_file"]
        fn previewCoverFile(self: Pin<&mut Backend>, book_id: &QString, path: &QString);

        #[qinvokable]
        #[rust_name = "apply_cover_file"]
        fn applyCoverFile(self: Pin<&mut Backend>, book_id: &QString, path: &QString);

        #[qinvokable]
        #[rust_name = "restore_original_cover"]
        fn restoreOriginalCover(self: Pin<&mut Backend>, book_id: &QString);

        #[qinvokable]
        #[rust_name = "start_cover_search"]
        fn startCoverSearch(self: Pin<&mut Backend>, book_id: &QString);

        #[qinvokable]
        #[rust_name = "open_cover_search_in_browser"]
        fn openCoverSearchInBrowser(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "confirm_cover_search_notice"]
        fn confirmCoverSearchNotice(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "stop_cover_search"]
        fn stopCoverSearch(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "download_cover_url"]
        fn downloadCoverUrl(self: Pin<&mut Backend>, url: &QString);

        #[qinvokable]
        #[rust_name = "is_likely_google_thumbnail"]
        fn isLikelyGoogleThumbnail(self: Pin<&mut Backend>, url: &QString) -> bool;

        #[qinvokable]
        #[rust_name = "resolve_source_image_url"]
        fn resolveSourceImageUrl(
            self: Pin<&mut Backend>,
            anchor_url: &QString,
            media_url: &QString,
        ) -> QString;

        #[qinvokable]
        #[rust_name = "cancel_cover_preview"]
        fn cancelCoverPreview(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "apply_cover_preview"]
        fn applyCoverPreview(self: Pin<&mut Backend>, zoom: f64, pan_x: f64, pan_y: f64);

        #[qinvokable]
        #[rust_name = "play"]
        fn play(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "pause"]
        fn pause(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "toggle_play_pause"]
        fn togglePlayPause(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "stop_playback"]
        fn stopPlayback(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "step_phrase"]
        fn stepPhrase(self: Pin<&mut Backend>, delta: i32);

        #[qinvokable]
        #[rust_name = "seek_next_heading"]
        fn seekNextHeading(self: Pin<&mut Backend>, direction: i32);

        #[qinvokable]
        #[rust_name = "seek_next_heading_same_or_higher"]
        fn seekNextHeadingSameOrHigher(self: Pin<&mut Backend>, direction: i32);

        #[qinvokable]
        #[rust_name = "seek_next_page"]
        fn seekNextPage(self: Pin<&mut Backend>, direction: i32);

        #[qinvokable]
        #[rust_name = "seek_to_time"]
        fn seekToTime(self: Pin<&mut Backend>, seconds: f64);

        #[qinvokable]
        #[rust_name = "seek_by_time"]
        fn seekByTime(self: Pin<&mut Backend>, delta: f64);

        #[qinvokable]
        #[rust_name = "skip_to_next_playable"]
        fn skipToNextPlayable(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "set_speed"]
        fn setSpeed(self: Pin<&mut Backend>, speed: f64);

        #[qinvokable]
        #[rust_name = "increase_speed"]
        fn increaseSpeed(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "decrease_speed"]
        fn decreaseSpeed(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "set_volume"]
        fn setVolume(self: Pin<&mut Backend>, volume: f64);

        #[qinvokable]
        #[rust_name = "set_muted"]
        fn setMuted(self: Pin<&mut Backend>, muted: bool);

        #[qinvokable]
        #[rust_name = "toggle_mute"]
        fn toggleMute(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "set_sleep_timer_seconds"]
        fn setSleepTimerSeconds(self: Pin<&mut Backend>, seconds: i32);

        #[qinvokable]
        #[rust_name = "set_sleep_after_current_phrase"]
        fn setSleepAfterCurrentPhrase(self: Pin<&mut Backend>, enabled: bool);

        #[qinvokable]
        #[rust_name = "cancel_sleep_timer"]
        fn cancelSleepTimer(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "set_jump_seconds"]
        fn setJumpSeconds(self: Pin<&mut Backend>, seconds: i32);

        #[qinvokable]
        #[rust_name = "jump_time"]
        fn jumpTime(self: Pin<&mut Backend>, direction: i32);

        #[qinvokable]
        #[rust_name = "navigate_to_nav_node"]
        fn navigateToNavNode(self: Pin<&mut Backend>, nav_node_id: i32);

        #[qinvokable]
        #[rust_name = "open_reader_link"]
        fn openReaderLink(self: Pin<&mut Backend>, link: &QString);

        #[qinvokable]
        #[rust_name = "activate_reader_position"]
        fn activateReaderPosition(self: Pin<&mut Backend>, position: i32);

        #[qinvokable]
        #[rust_name = "answer_external_link_prompt"]
        fn answerExternalLinkPrompt(self: Pin<&mut Backend>, open: bool);

        #[qinvokable]
        #[rust_name = "activate_bookmark"]
        fn activateBookmark(self: Pin<&mut Backend>, bookmark_id: i32);

        #[qinvokable]
        #[rust_name = "remove_bookmark"]
        fn removeBookmark(self: Pin<&mut Backend>, bookmark_id: i32);

        #[qinvokable]
        #[rust_name = "add_bookmark"]
        fn addBookmark(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "toggle_follow"]
        fn toggleFollow(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "set_follow_enabled"]
        fn setFollowEnabled(self: Pin<&mut Backend>, enabled: bool);

        #[qinvokable]
        #[rust_name = "apply_theme"]
        fn applyTheme(self: Pin<&mut Backend>, theme: &QString);

        #[qinvokable]
        #[rust_name = "update_system_dark"]
        fn updateSystemDark(self: Pin<&mut Backend>, dark: bool);

        #[qinvokable]
        #[rust_name = "set_reader_font_size"]
        fn setReaderFontSize(self: Pin<&mut Backend>, size: i32);

        #[qinvokable]
        #[rust_name = "set_reader_line_height"]
        fn setReaderLineHeight(self: Pin<&mut Backend>, value: f64);

        #[qinvokable]
        #[rust_name = "set_reader_letter_spacing"]
        fn setReaderLetterSpacing(self: Pin<&mut Backend>, value: f64);

        #[qinvokable]
        #[rust_name = "set_reader_column_width"]
        fn setReaderColumnWidth(self: Pin<&mut Backend>, width: i32);

        #[qinvokable]
        #[rust_name = "set_reader_colors"]
        fn setReaderColors(self: Pin<&mut Backend>, text: &QString, background: &QString);

        #[qinvokable]
        #[rust_name = "set_reader_high_contrast"]
        fn setReaderHighContrast(self: Pin<&mut Backend>, enabled: bool);

        #[qinvokable]
        #[rust_name = "reset_reader_theme"]
        fn resetReaderTheme(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "reserve_web_download"]
        fn reserveWebDownload(self: Pin<&mut Backend>, name: &QString, purpose: &QString);

        #[qinvokable]
        #[rust_name = "update_web_download"]
        fn updateWebDownload(self: Pin<&mut Backend>, job_id: &QString, received: f64, total: f64);

        #[qinvokable]
        #[rust_name = "finish_web_download"]
        fn finishWebDownload(
            self: Pin<&mut Backend>,
            job_id: &QString,
            success: bool,
            error: &QString,
        );

        #[qinvokable]
        #[rust_name = "cancel_download"]
        fn cancelDownload(self: Pin<&mut Backend>, job_id: &QString);

        #[qinvokable]
        #[rust_name = "open_start_page"]
        fn openStartPage(self: Pin<&mut Backend>);

        #[qinvokable]
        #[rust_name = "report_browser_message"]
        fn reportBrowserMessage(self: Pin<&mut Backend>, message: &QString);
    }
}

pub struct BackendRust {
    library_json: QString,
    library_revision: i32,
    last_book_id: QString,
    theme: QString,
    system_dark: bool,
    window_title: QString,
    status_message: QString,
    status_revision: i32,
    alert_visible: bool,
    alert_title: QString,
    alert_text: QString,
    alert_revision: i32,
    choice_visible: bool,
    choice_titles_json: QString,
    choice_revision: i32,
    delete_prompt_visible: bool,
    delete_prompt_path: QString,
    progress_prompt_visible: bool,
    progress_prompt_text: QString,
    tab_request: i32,
    tab_request_seq: i32,
    reader_meta_json: QString,
    reader_meta_revision: i32,
    reader_nav_json: QString,
    reader_nav_revision: i32,
    reader_bookmarks_json: QString,
    reader_bookmarks_revision: i32,
    reader_html: QString,
    reader_html_revision: i32,
    reader_focus_start: i32,
    reader_focus_end: i32,
    reader_focus_seq: i32,
    reader_focus_select: bool,
    external_link_prompt_visible: bool,
    external_link_url: QString,
    playback_json: QString,
    playback_revision: i32,
    cover_json: QString,
    cover_revision: i32,
    downloads_json: QString,
    downloads_revision: i32,
    browser_request_url: QString,
    browser_request_seq: i32,
    start_page_file_url: QString,
    web_download_job_id: QString,
    web_download_directory: QString,
    web_download_file_name: QString,
    smoke_test: bool,

    // Internal state (not Q_PROPERTY).
    cache_dir: String,
    settings: Settings,
    catalog: Rc<RefCell<Catalog>>,
    covers: Rc<CoverManager>,
    import_service: Rc<ImportService>,
    downloads: Rc<RefCell<DownloadManager>>,
    catalog_error: Option<String>,
    session: PlaybackSession,
    loaded: Option<Arc<LoadedBook>>,
    session_events: Arc<Mutex<Vec<SessionEvent>>>,
    download_events: Arc<Mutex<Vec<DownloadEvent>>>,
    import_queue: VecDeque<String>,
    pending_choice_path: Option<String>,
    pending_choice_titles: Vec<String>,
    pending_progress_book_id: Option<String>,
    pending_progress_position: Option<PlaybackPosition>,
    pending_delete_zip: Option<String>,
    reader_current_doc: String,
    reader_last_element: String,
    reader_last_html_key: String,
    reader_view_override: Option<ReaderDocView>,
    startup_paths: Vec<String>,
    init_done: bool,
    cover_target_id: String,
    cover_target_title: String,
    cover_search_url: String,
    cover_notice_pending: bool,
    cover_edit_book_id: String,
    cover_preview_path: Option<String>,
    cover_preview_job: Option<String>,
    cover_preview_source: String,
    cover_preview_title: String,
    cover_notice_ack_pending: bool,
}

#[derive(Clone)]
struct ReaderDocView {
    doc: String,
    fragment: String,
}

enum ReaderLinkAction {
    Announce(String),
    External(String),
    ShowDoc {
        doc: String,
        fragment: String,
        focus: Option<(i32, i32)>,
    },
    SeekPhrase {
        phrase_index: i32,
        focus: Option<(i32, i32)>,
    },
    FocusRange(Option<(i32, i32)>),
}

fn has_uri_scheme(value: &str) -> bool {
    let mut chars = value.chars();
    let Some(first) = chars.next() else {
        return false;
    };
    if !first.is_ascii_alphabetic() {
        return false;
    }
    for c in chars {
        if c == ':' {
            return true;
        }
        if !(c.is_ascii_alphanumeric() || matches!(c, '+' | '-' | '.')) {
            return false;
        }
    }
    false
}

fn qs(value: &QString) -> String {
    String::from(value)
}

fn percent_encode_url_path(path: &str) -> String {
    let mut out = String::new();
    for b in path.as_bytes() {
        match *b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' | b'/' | b':' => {
                out.push(*b as char);
            }
            _ => out.push_str(&format!("%{:02X}", b)),
        }
    }
    out
}

fn file_url(path: &str) -> String {
    if path.is_empty() {
        return String::new();
    }
    format!("file://{}", percent_encode_url_path(path))
}

fn local_path_from_url(input: &str) -> String {
    let s = input.trim();
    if let Some(rest) = s.strip_prefix("file://") {
        return daisy_core::percent_decode(rest);
    }
    s.to_string()
}

fn cover_source_label(source: &str) -> String {
    match source {
        "package" => "uit het pakket",
        "title" => "titelpagina",
        "audio" => "ingesloten in audio",
        "user" => "lokaal gekozen",
        "google" => "Google Afbeeldingen",
        "generated" => "automatisch gegenereerd",
        "original" => "oorspronkelijke omslag",
        _ => "",
    }
    .to_string()
}

fn book_cover_url(book: &Book) -> String {
    if book.cover_path.is_empty() {
        return String::new();
    }
    let mut url = file_url(&book.cover_path);
    // QML's Image cachet op URL; een nieuwe mtime-forceert direct herladen
    // nadat een omslag op hetzelfde pad is bijgewerkt.
    if let Ok(modified) = std::fs::metadata(&book.cover_path).and_then(|m| m.modified()) {
        if let Ok(since_epoch) = modified.duration_since(std::time::UNIX_EPOCH) {
            url.push_str(&format!("?v={}", since_epoch.as_nanos()));
        }
    }
    url
}

fn authors_text(book: &Book) -> String {
    if book.authors.is_empty() {
        "Onbekende auteur".to_string()
    } else {
        book.authors.join(", ")
    }
}

fn book_meta_text(book: &Book) -> String {
    let mut parts: Vec<String> = Vec::new();
    parts.push(book.r#type.as_str().to_string());
    parts.push(format_clock(book.duration_seconds, false));
    if !book.language.is_empty() {
        parts.push(book.language.clone());
    }
    if !book.narrator.is_empty() {
        parts.push(format!("voorgelezen door {}", book.narrator));
    }
    parts.join(" · ")
}

fn nav_kind_text(node: &NavNode) -> String {
    let mut text = match node.kind {
        NavKind::Heading => {
            let level = if node.heading_level > 0 {
                node.heading_level
            } else {
                node.level
            };
            let mut t = format!("Kop niveau {}", level);
            if node.classes.iter().any(|c| c == "chapter") {
                t.push_str(" (hoofdstuk)");
            } else if node.classes.iter().any(|c| c == "title") {
                t.push_str(" (titel)");
            }
            t
        }
        NavKind::Page => "Pagina".to_string(),
        NavKind::Special => "Bijzonder onderdeel".to_string(),
    };
    if !node.local {
        let volume = if node.volume_label.is_empty() {
            "ander deel".to_string()
        } else {
            node.volume_label.clone()
        };
        text.push_str(&format!(" — niet lokaal: {}", volume));
    }
    text
}

fn build_nav_nodes_json(loaded: &LoadedBook) -> Value {
    let nodes = &loaded.nav_nodes;
    let mut out: Vec<Value> = Vec::new();
    let mut visiting: HashSet<i32> = HashSet::new();
    let mut visited: HashSet<i32> = HashSet::new();
    fn add_node(
        nodes: &[NavNode],
        id: i32,
        out: &mut Vec<Value>,
        visiting: &mut HashSet<i32>,
        visited: &mut HashSet<i32>,
    ) {
        if id < 0 || id as usize >= nodes.len() || !visited.insert(id) {
            return;
        }
        if !visiting.insert(id) {
            return;
        }
        let n = &nodes[id as usize];
        let mut label = n.label.clone();
        if label.is_empty() {
            label = "Naamloos onderdeel".to_string();
        }
        if !n.local {
            label.push_str(" (niet lokaal)");
        }
        out.push(json!({
            "id": n.id,
            "label": label,
            "kind": nav_kind_text(n),
            "level": n.level,
            "headingLevel": n.heading_level,
            "local": n.local,
            "phraseIndex": n.phrase_index,
            "parent": n.parent,
            "children": n.children,
            "isHeading": n.is_heading(),
            "isPage": n.is_page(),
        }));
        for &child in &n.children {
            add_node(nodes, child, out, visiting, visited);
        }
        visiting.remove(&id);
    }
    for n in nodes {
        if n.parent < 0 {
            add_node(nodes, n.id, &mut out, &mut visiting, &mut visited);
        }
    }
    for n in nodes {
        if !visited.contains(&n.id) {
            add_node(nodes, n.id, &mut out, &mut visiting, &mut visited);
        }
    }
    Value::Array(out)
}

fn crop_cover_with_view(
    image: &image::DynamicImage,
    zoom: f64,
    pan_x: f64,
    pan_y: f64,
) -> image::DynamicImage {
    let (w, h) = (image.width() as f64, image.height() as f64);
    let zoom = if zoom.is_finite() {
        zoom.clamp(1.0, 4.0)
    } else {
        1.0
    };
    let base_side = w.min(h);
    let side = (base_side / zoom).clamp(1.0, base_side);
    let x = ((w - side) * (0.5 + 0.5 * pan_x.clamp(-1.0, 1.0))).clamp(0.0, (w - side).max(0.0));
    let y = ((h - side) * (0.5 + 0.5 * pan_y.clamp(-1.0, 1.0))).clamp(0.0, (h - side).max(0.0));
    let cropped = image.crop_imm(
        x.round() as u32,
        y.round() as u32,
        side.round().max(1.0) as u32,
        side.round().max(1.0) as u32,
    );
    image::DynamicImage::ImageRgba8(image::imageops::resize(
        &cropped.to_rgba8(),
        600,
        600,
        image::imageops::FilterType::Triangle,
    ))
}

impl BackendRust {
    fn new() -> Self {
        let base_env = std::env::var("DAISY_DATA_DIR")
            .ok()
            .filter(|s| !s.is_empty());
        let (data_dir, cache_dir, settings) = if let Some(base) = &base_env {
            let base_path = PathBuf::from(base);
            let data = base_path.join("data").to_string_lossy().to_string();
            let cache = base_path.join("cache").to_string_lossy().to_string();
            let ini = base_path.join("settings.ini").to_string_lossy().to_string();
            (data, cache, Settings::from_ini(&ini))
        } else {
            (
                Settings::app_data_dir(),
                Settings::cache_dir(),
                Settings::new(),
            )
        };
        let _ = std::fs::create_dir_all(&data_dir);
        let _ = std::fs::create_dir_all(&cache_dir);
        let books_dir = Path::new(&data_dir)
            .join("books")
            .to_string_lossy()
            .to_string();
        let staging_dir = Path::new(&cache_dir)
            .join("import-staging")
            .to_string_lossy()
            .to_string();
        let downloads_dir = Path::new(&cache_dir)
            .join("downloads")
            .to_string_lossy()
            .to_string();
        let _ = std::fs::create_dir_all(&books_dir);

        let catalog = Rc::new(RefCell::new(Catalog::new()));
        let catalog_error = catalog
            .borrow_mut()
            .open(
                &Path::new(&data_dir)
                    .join("catalog.sqlite")
                    .to_string_lossy(),
            )
            .err();
        let covers = Rc::new(CoverManager::new(&data_dir));
        let import_service = Rc::new(ImportService::new(
            catalog.clone(),
            covers.clone(),
            &books_dir,
            &staging_dir,
        ));
        if catalog_error.is_none() {
            import_service.cleanup_old_staging();
        }
        let downloads = Rc::new(RefCell::new(DownloadManager::new(
            Some(import_service.clone()),
            covers.clone(),
            &staging_dir,
            &downloads_dir,
        )));
        let download_events = Arc::new(Mutex::new(Vec::new()));
        {
            let mut dm = downloads.borrow_mut();
            let log = download_events.clone();
            dm.add_listener(move |e| {
                log.lock()
                    .unwrap_or_else(|e| e.into_inner())
                    .push(e.clone());
            });
        }
        let session_events = Arc::new(Mutex::new(Vec::new()));
        let mut session = PlaybackSession::new();
        {
            let log = session_events.clone();
            session.add_listener(move |e| {
                log.lock()
                    .unwrap_or_else(|e| e.into_inner())
                    .push(e.clone());
            });
        }
        session.set_speed_available(FfmpegDecoder::is_atempo_available());
        session.set_volume(settings.volume());
        session.set_muted(settings.muted());

        let startup_paths: Vec<String> = std::env::var("DAISY_STARTUP_PATHS")
            .ok()
            .and_then(|s| serde_json::from_str(&s).ok())
            .unwrap_or_default();
        let smoke_test = std::env::var("DAISY_SMOKE_TEST")
            .map(|v| v == "1" || v.eq_ignore_ascii_case("true"))
            .unwrap_or(false);
        let theme = app_theme_to_string(settings.app_theme()).to_string();

        let mut backend = Self {
            library_json: QString::from("[]"),
            library_revision: 0,
            last_book_id: QString::from(""),
            theme: QString::from(&theme),
            system_dark: false,
            window_title: QString::from("DaisyLinux — DAISY 2.02-speler"),
            status_message: QString::from("Klaar."),
            status_revision: 0,
            alert_visible: false,
            alert_title: QString::from(""),
            alert_text: QString::from(""),
            alert_revision: -1,
            choice_visible: false,
            choice_titles_json: QString::from("[]"),
            choice_revision: -1,
            delete_prompt_visible: false,
            delete_prompt_path: QString::from(""),
            progress_prompt_visible: false,
            progress_prompt_text: QString::from(""),
            tab_request: 0,
            tab_request_seq: 0,
            reader_meta_json: QString::from("{\"open\":false}"),
            reader_meta_revision: 0,
            reader_nav_json: QString::from("[]"),
            reader_nav_revision: 0,
            reader_bookmarks_json: QString::from("[]"),
            reader_bookmarks_revision: 0,
            reader_html: QString::from(""),
            reader_html_revision: 0,
            reader_focus_start: 0,
            reader_focus_end: 0,
            reader_focus_seq: 0,
            reader_focus_select: false,
            external_link_prompt_visible: false,
            external_link_url: QString::from(""),
            playback_json: QString::from("{}"),
            playback_revision: 0,
            cover_json: QString::from("{}"),
            cover_revision: 0,
            downloads_json: QString::from("[]"),
            downloads_revision: 0,
            browser_request_url: QString::from(""),
            browser_request_seq: 0,
            start_page_file_url: QString::from(""),
            web_download_job_id: QString::from(""),
            web_download_directory: QString::from(""),
            web_download_file_name: QString::from(""),
            smoke_test,
            cache_dir,
            settings,
            catalog,
            covers,
            import_service,
            downloads,
            catalog_error,
            session,
            loaded: None,
            session_events,
            download_events,
            import_queue: VecDeque::new(),
            pending_choice_path: None,
            pending_choice_titles: Vec::new(),
            pending_progress_book_id: None,
            pending_progress_position: None,
            pending_delete_zip: None,
            reader_current_doc: String::new(),
            reader_last_element: String::new(),
            reader_last_html_key: String::new(),
            reader_view_override: None,
            startup_paths,
            init_done: false,
            cover_target_id: String::new(),
            cover_target_title: String::new(),
            cover_search_url: String::new(),
            cover_notice_pending: false,
            cover_edit_book_id: String::new(),
            cover_preview_path: None,
            cover_preview_job: None,
            cover_preview_source: String::new(),
            cover_preview_title: String::new(),
            cover_notice_ack_pending: false,
        };
        backend.write_start_page();
        backend
    }

    fn dark_active(&self) -> bool {
        match self.settings.app_theme() {
            AppTheme::Dark => true,
            AppTheme::Light => false,
            AppTheme::System => self.system_dark,
        }
    }

    fn write_start_page(&mut self) -> String {
        let html = start_page_html(self.dark_active());
        let path = Path::new(&self.cache_dir).join("start_page.html");
        let _ = std::fs::write(&path, html);
        file_url(&path.to_string_lossy())
    }

    fn effective_reader_theme(&self) -> ReaderTheme {
        daisy_core::settings::effective_reader_theme(
            &self.settings.reader_theme(),
            self.dark_active(),
        )
    }

    fn library_json_value(&self) -> Value {
        let books = self.catalog.borrow().all_books();
        let items: Vec<Value> = books
            .iter()
            .map(|b| {
                json!({
                    "id": b.id,
                    "title": b.title,
                    "author": authors_text(b),
                    "authors": b.authors,
                    "meta": book_meta_text(b),
                    "type": b.r#type.as_str(),
                    "language": b.language,
                    "publisher": b.publisher,
                    "narrator": b.narrator,
                    "durationText": format_clock(b.duration_seconds, false),
                    "coverUrl": book_cover_url(b),
                    "coverSource": b.cover_source,
                    "coverSourceLabel": cover_source_label(&b.cover_source),
                    "hasOriginalCover": !b.original_cover_path.is_empty(),
                    "warnings": b.warnings,
                    "warningCount": b.warnings.len(),
                    "isPartial": b.is_partial,
                    "setInfo": b.set_info,
                    "volumeLabel": b.volume_label,
                    "libraryPath": b.library_path,
                })
            })
            .collect();
        Value::Array(items)
    }

    fn reader_meta_json_value(&self) -> Value {
        let Some(loaded) = &self.loaded else {
            return json!({"open": false});
        };
        let book = self
            .catalog
            .borrow()
            .book_by_id(&loaded.book.id)
            .unwrap_or_else(|| loaded.book.clone());
        let theme = self.effective_reader_theme();
        let settings_theme = self.settings.reader_theme();
        let has_text = loaded.timeline.phrases.iter().any(|p| p.has_text());
        let has_sync = book.r#type.has_sync();
        let current_toc = current_heading(&loaded.nav_nodes, self.session.current_phrase_index());
        json!({
            "open": true,
            "bookId": book.id,
            "title": book.title,
            "author": authors_text(&book),
            "meta": book_meta_text(&book),
            "warningText": book.warnings.join("\n"),
            "warningCount": book.warnings.len(),
            "coverUrl": book_cover_url(&book),
            "hasText": has_text,
            "hasSyncText": has_sync,
            "followEnabled": self.settings.follow_text(),
            "currentHeading": current_toc.label,
            "theme": {
                "fontSize": settings_theme.font_size,
                "lineHeight": settings_theme.line_height,
                "letterSpacing": settings_theme.letter_spacing,
                "columnWidth": settings_theme.column_width,
                "textColor": settings_theme.text_color,
                "backgroundColor": settings_theme.background_color,
                "highContrast": settings_theme.high_contrast,
                "effectiveTextColor": theme.effective_text_color(),
                "effectiveBackgroundColor": theme.effective_background_color(),
                "effectiveLinkColor": theme.effective_link_color(),
            },
        })
    }

    fn bookmarks_json_value(&self) -> Value {
        let Some(loaded) = &self.loaded else {
            return Value::Array(Vec::new());
        };
        let bookmarks = self.catalog.borrow().bookmarks(&loaded.book.id);
        let items: Vec<Value> = bookmarks.iter().map(|b| {
            let t = global_time_for_position(&loaded.timeline.phrases, &b.position);
            json!({
                "id": b.id,
                "label": b.label,
                "kind": if b.kind == BookmarkKind::Automatic { "automatic" } else { "manual" },
                "kindLabel": if b.kind == BookmarkKind::Automatic { "Automatisch" } else { "Handmatig" },
                "time": format_clock(t, false),
                "phraseIndex": b.position.phrase_index,
                "clipIndex": b.position.clip_index,
                "offsetSeconds": b.position.offset_seconds,
            })
        }).collect();
        Value::Array(items)
    }

    fn playback_json_value(&self) -> Value {
        let state = match self.session.state() {
            State::Stopped => "stopped",
            State::Playing => "playing",
            State::Paused => "paused",
        };
        let pos = self.session.position();
        let global = self.session.global_time();
        let total = self.session.total_time();
        let speed_available = self.session.is_speed_available();
        let sleep_remaining = self.session.sleep_timer_remaining_ms();
        let sleep_after = self.session.sleep_after_current_phrase();
        let sleep_status = if sleep_after {
            "Slaaptimer: na huidige passage".to_string()
        } else if sleep_remaining > 0 {
            format!(
                "Slaaptimer: {}",
                format_clock(sleep_remaining as f64 / 1000.0, false)
            )
        } else {
            String::new()
        };
        let mut heading_label = String::new();
        let mut heading_id = -1i32;
        let mut highlight_fraction = 0.0f64;
        let mut has_highlight = false;
        if let Some(loaded) = &self.loaded {
            let ch = current_heading(&loaded.nav_nodes, pos.phrase_index);
            heading_label = ch.label;
            heading_id = ch.nav_node_id;
            if let Some(phrase) = loaded
                .timeline
                .phrases
                .get(pos.phrase_index.max(0) as usize)
            {
                if let Some(t) = &phrase.text {
                    if let Some(doc) = loaded.text_index.document(&t.document) {
                        let total_chars = doc.plain_text.chars().count().max(1);
                        if let Some(range) = doc.ranges.get(&t.element_id) {
                            let mid = ((range.start.max(0) as usize)
                                + (range.end.max(range.start).max(0) as usize))
                                / 2;
                            highlight_fraction = (mid as f64 / total_chars as f64).clamp(0.0, 1.0);
                            has_highlight = true;
                        }
                    }
                }
            }
        }
        json!({
            "state": state,
            "phraseIndex": pos.phrase_index,
            "clipIndex": pos.clip_index,
            "offsetSeconds": pos.offset_seconds,
            "positionSeconds": global,
            "totalSeconds": total,
            "positionText": format_clock(global, false),
            "totalTimeText": format_clock(total, false),
            "speed": self.session.speed(),
            "speedAvailable": speed_available,
            "volume": self.session.volume(),
            "muted": self.session.is_muted(),
            "jumpSeconds": self.settings.jump_seconds(),
            "sleepStatus": sleep_status,
            "sleepAfterPhrase": sleep_after,
            "headingText": heading_label,
            "headingNavId": heading_id,
            "highlightFraction": highlight_fraction,
            "hasHighlight": has_highlight,
        })
    }

    fn cover_json_value(&self) -> Value {
        json!({
            "active": !self.cover_target_id.is_empty(),
            "targetBookId": self.cover_target_id,
            "targetTitle": self.cover_target_title,
            "searchUrl": self.cover_search_url,
            "noticePending": self.cover_notice_pending,
            "noticeText": daisy_core::browser::cover_search::cover_search_notice_text(),
            "previewVisible": self.cover_preview_path.is_some(),
            "previewSourceUrl": self.cover_preview_path.as_ref().map(|p| file_url(p)).unwrap_or_default(),
            "previewTitle": self.cover_preview_title,
        })
    }

    fn downloads_json_value(&self) -> Value {
        let jobs = self.downloads.borrow().jobs();
        let items: Vec<Value> = jobs
            .iter()
            .map(|j| {
                json!({
                    "id": j.id,
                    "purpose": if j.purpose == DownloadPurpose::Cover { "cover" } else { "book" },
                    "suggestedName": j.suggested_name,
                    "safeName": j.safe_name,
                    "state": match j.state {
                        DownloadState::Active => "active",
                        DownloadState::Completed => "completed",
                        DownloadState::Cancelled => "cancelled",
                        DownloadState::Failed => "failed",
                    },
                    "receivedBytes": j.received_bytes,
                    "totalBytes": j.total_bytes,
                    "message": j.message,
                    "error": j.error,
                    "savedPath": j.saved_path,
                    "bookId": j.book_id,
                })
            })
            .collect();
        Value::Array(items)
    }

    fn resolve_reader_link(&self, link: &str) -> ReaderLinkAction {
        let raw = link.trim();
        if raw.is_empty() {
            return ReaderLinkAction::Announce("Verwijzing niet gevonden.".to_string());
        }
        let lower = raw.to_lowercase();
        if lower.starts_with("http://") || lower.starts_with("https://") {
            return ReaderLinkAction::External(raw.to_string());
        }
        if lower.starts_with("//") || has_uri_scheme(raw) {
            return ReaderLinkAction::Announce(
                "Alleen http- en https-koppelingen kunnen worden geopend.".to_string(),
            );
        }
        let Some(loaded) = &self.loaded else {
            return ReaderLinkAction::Announce("Er is geen boek geopend.".to_string());
        };
        let split = split_href(raw);
        let fragment = percent_decode(&split.fragment);
        let current_doc = self.reader_current_doc.clone();
        let target_doc = if split.path.is_empty() {
            current_doc.clone()
        } else {
            split.path.clone()
        };
        if target_doc.is_empty() {
            return ReaderLinkAction::Announce("Verwijzing niet gevonden.".to_string());
        }
        let mut actual = find_case_insensitive_file(&loaded.root_path, &target_doc);
        if actual.is_empty() && target_doc.contains('%') {
            let decoded = percent_decode(&target_doc);
            actual = find_case_insensitive_file(&loaded.root_path, &decoded);
        }
        if actual.is_empty() {
            return ReaderLinkAction::Announce(format!("Verwijzing niet gevonden: {}", target_doc));
        }
        if actual.to_lowercase().ends_with(".smil") {
            let phrase_index = loaded.timeline.resolve_smil_target(&actual, &fragment);
            if phrase_index >= 0 && (phrase_index as usize) < loaded.timeline.phrases.len() {
                let focus = loaded
                    .timeline
                    .phrases
                    .get(phrase_index as usize)
                    .and_then(|p| p.text.as_ref())
                    .and_then(|t| {
                        let doc = loaded.text_index.document(&t.document)?;
                        doc.ranges.get(&t.element_id).map(|r| (r.start, r.end))
                    });
                return ReaderLinkAction::SeekPhrase {
                    phrase_index,
                    focus,
                };
            }
            return ReaderLinkAction::Announce("Doel van de verwijzing niet gevonden.".to_string());
        }
        let mut doc = loaded.text_index.document(&actual);
        if doc.is_none() {
            let lower_actual = actual.to_lowercase();
            if lower_actual.ends_with(".html")
                || lower_actual.ends_with(".xhtml")
                || lower_actual.ends_with(".htm")
            {
                loaded
                    .text_index
                    .load_document(&loaded.root_path, &actual, "");
                doc = loaded.text_index.document(&actual);
            }
        }
        let Some(doc) = doc else {
            return ReaderLinkAction::Announce(format!("Verwijzing niet gevonden: {}", target_doc));
        };
        let same_doc = actual.eq_ignore_ascii_case(&current_doc);
        if same_doc {
            if fragment.is_empty() {
                return ReaderLinkAction::FocusRange(Some((0, 0)));
            }
            if let Some(range) = doc.ranges.get(&fragment) {
                return ReaderLinkAction::FocusRange(Some((range.start, range.end)));
            }
            return ReaderLinkAction::Announce("Doel van de verwijzing niet gevonden.".to_string());
        }
        let focus = doc
            .ranges
            .get(&fragment)
            .map(|r| (r.start, r.end))
            .or(Some((0, 0)));
        ReaderLinkAction::ShowDoc {
            doc: doc.rel_path.clone(),
            fragment,
            focus,
        }
    }

    fn build_reader_html_if_needed(&mut self, force: bool) -> Option<String> {
        let loaded = self.loaded.clone()?;
        if let Some(view) = self.reader_view_override.clone() {
            let key = format!("view:{}#{}", view.doc, view.fragment);
            if !force && key == self.reader_last_html_key {
                return None;
            }
            let doc = loaded.text_index.document(&view.doc)?;
            let html = render_reader_html(&doc, None);
            self.reader_current_doc = doc.rel_path.clone();
            self.reader_last_element = view.fragment;
            self.reader_last_html_key = key;
            return Some(html);
        }
        let pos = self.session.position();
        let phrase = loaded
            .timeline
            .phrases
            .get(pos.phrase_index.max(0) as usize)?;
        let text = phrase.text.as_ref()?;
        let doc_rel = text.document.clone();
        let element = text.element_id.clone();
        let key = format!("{}#{}", doc_rel, element);
        if !force && key == self.reader_last_html_key {
            return None;
        }
        let doc = loaded.text_index.document(&doc_rel)?;
        let range = doc.ranges.get(&element);
        let html = render_reader_html(&doc, range);
        self.reader_current_doc = doc.rel_path.clone();
        self.reader_last_element = element;
        self.reader_last_html_key = key;
        Some(html)
    }

    fn save_progress(&mut self) {
        let Some(loaded) = &self.loaded else {
            return;
        };
        if loaded.timeline.phrases.is_empty() {
            return;
        }
        let pos = self.session.position();
        let _ = self.catalog.borrow().save_progress(&loaded.book.id, &pos);
    }

    fn open_book_now(
        &mut self,
        book_id: &str,
        start: Option<PlaybackPosition>,
        show_progress_prompt: bool,
    ) -> Result<(String, bool), String> {
        let book = self
            .catalog
            .borrow()
            .book_by_id(book_id)
            .ok_or_else(|| "Boek niet gevonden in de bibliotheek.".to_string())?;
        let mut loaded = load_book_package(&book.library_path, &book.ncc_rel_path, false);
        if !loaded.valid {
            let msg = if loaded.error.is_empty() {
                "Het boekpakket kon niet worden geladen.".to_string()
            } else {
                loaded.error.clone()
            };
            return Err(msg);
        }
        loaded.book = book.clone();
        loaded.root_path = book.library_path.clone();
        loaded.ncc_rel_path = book.ncc_rel_path.clone();
        let saved = self.catalog.borrow().load_progress(book_id);
        let mut start_pos = start;
        if start_pos.is_none() && show_progress_prompt {
            if let Some(p) = saved.clone() {
                if p.phrase_index >= 0 && (p.phrase_index as usize) < loaded.timeline.phrases.len()
                {
                    let t = global_time_for_position(&loaded.timeline.phrases, &p);
                    if p.phrase_index > 0 || p.clip_index > 0 || p.offset_seconds > 0.05 {
                        let phrase_number = p.phrase_index + 1;
                        self.pending_progress_book_id = Some(book_id.to_string());
                        self.pending_progress_position = Some(p);
                        self.progress_prompt_text = QString::from(&format!(
                            "U was gebleven bij {} (passage {}). Wilt u verder lezen vanaf die positie?",
                            format_clock(t, false), phrase_number));
                        self.progress_prompt_visible = true;
                        return Ok(("".to_string(), true));
                    }
                }
            }
        }
        let shared = Arc::new(loaded);
        self.session.set_book(shared.clone());
        self.session.set_volume(self.settings.volume());
        self.session.set_muted(self.settings.muted());
        if let Some(p) = start_pos.take() {
            self.session.seek_to(&p);
        }
        self.loaded = Some(shared);
        self.reader_current_doc.clear();
        self.reader_last_element.clear();
        self.reader_last_html_key.clear();
        self.reader_view_override = None;
        self.session.set_sleep_after_current_phrase(false);
        self.session.cancel_sleep_timer();
        self.settings.set_last_book_id(book_id);
        self.settings.sync();
        // Drain baseline events from set_book/seek (they contain no playback events).
        self.session_events
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .clear();
        self.window_title = QString::from(&format!("{} — DaisyLinux", book.title));
        let msg = if let Some(p) = saved {
            if start_pos.is_none() && show_progress_prompt {
                // Prompt path returned earlier; here only when start was provided.
                let _ = p;
                format!("Boek geopend: {}", book.title)
            } else {
                format!("Boek geopend: {}", book.title)
            }
        } else {
            format!("Boek geopend: {}", book.title)
        };
        Ok((msg, false))
    }

    fn process_session_events_inner(&mut self) -> (Vec<String>, bool, bool, bool) {
        let events: Vec<SessionEvent> = self
            .session_events
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .drain(..)
            .collect();
        let mut messages = Vec::new();
        let mut bookmarks_changed = false;
        let mut phrase_changed = false;
        let mut finished = false;
        for ev in events {
            match ev {
                SessionEvent::Warning(msg) => messages.push(msg),
                SessionEvent::PhraseChanged(_) => phrase_changed = true,
                SessionEvent::Finished => finished = true,
                SessionEvent::PlaybackEvent(pe) => {
                    let reason = match pe {
                        PlaybackEvent::PlayStarted => "Afspelen",
                        PlaybackEvent::Paused => "Gepauzeerd",
                        PlaybackEvent::Stopped => "Gestopt",
                        PlaybackEvent::SleepTimer => "Slaaptimer",
                        PlaybackEvent::Finished => "Einde boek",
                    };
                    if self.add_automatic_bookmark(reason) {
                        bookmarks_changed = true;
                    }
                }
                _ => {}
            }
        }
        (messages, bookmarks_changed, phrase_changed, finished)
    }

    fn add_automatic_bookmark(&mut self, reason: &str) -> bool {
        let Some(loaded) = &self.loaded else {
            return false;
        };
        if loaded.timeline.phrases.is_empty() {
            return false;
        }
        let pos = self.session.position();
        if pos.phrase_index < 0 || (pos.phrase_index as usize) >= loaded.timeline.phrases.len() {
            return false;
        }
        let existing = self.catalog.borrow().bookmarks(&loaded.book.id);
        if existing.iter().any(|b| {
            b.kind == BookmarkKind::Automatic
                && b.position.phrase_index == pos.phrase_index
                && b.position.clip_index == pos.clip_index
                && (b.position.offset_seconds - pos.offset_seconds).abs() <= 0.05
        }) {
            return false;
        }
        let t = global_time_for_position(&loaded.timeline.phrases, &pos);
        let count_phrase = loaded
            .timeline
            .phrases
            .iter()
            .filter(|p| p.has_text() || p.clips.iter().any(|c| c.playable))
            .count();
        let _ = count_phrase;
        let label = format!(
            "{} — Passage {} — {}",
            reason,
            pos.phrase_index + 1,
            format_clock(t, false)
        );
        let bm = Bookmark {
            book_id: loaded.book.id.clone(),
            kind: BookmarkKind::Automatic,
            label,
            position: pos,
            ..Default::default()
        };
        self.catalog.borrow().add_bookmark(&bm).is_ok()
    }

    fn process_download_events_inner(&mut self) -> (Vec<String>, bool, bool, bool) {
        let events: Vec<DownloadEvent> = self
            .download_events
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .drain(..)
            .collect();
        let mut messages = Vec::new();
        let mut library_changed = false;
        let mut downloads_changed = false;
        let mut cover_ready = false;
        for ev in events {
            match ev {
                DownloadEvent::BookImportFinished(_, ok, message, _) => {
                    if !message.is_empty() {
                        messages.push(message);
                    }
                    if ok {
                        library_changed = true;
                    }
                    downloads_changed = true;
                }
                DownloadEvent::CoverReady(job_id, path) => {
                    if !self.cover_edit_book_id.is_empty() {
                        self.cover_preview_path = Some(path);
                        self.cover_preview_job = Some(job_id);
                        cover_ready = true;
                    } else {
                        self.downloads.borrow_mut().cleanup_job_files(&job_id);
                    }
                    downloads_changed = true;
                }
                DownloadEvent::JobChanged(_) | DownloadEvent::Completed(_) => {
                    downloads_changed = true;
                }
                DownloadEvent::CancelRequested(_) => {
                    downloads_changed = true;
                }
            }
        }
        (messages, library_changed, downloads_changed, cover_ready)
    }

    fn begin_import_path(&mut self, path: &str) -> ImportStep {
        let path = local_path_from_url(path);
        if path.is_empty() {
            return ImportStep::Nothing;
        }
        let res = self.import_service.import_path(&path, None);
        self.after_import_result(&path, res)
    }

    fn after_import_result(&mut self, path: &str, res: ImportResult) -> ImportStep {
        if res.needs_choice && !res.candidate_titles.is_empty() {
            self.pending_choice_path = Some(path.to_string());
            self.pending_choice_titles = res.candidate_titles.clone();
            return ImportStep::NeedsChoice(res.candidate_titles);
        }
        if res.cancelled {
            return ImportStep::Message("Importeren geannuleerd.".to_string());
        }
        if res.ok {
            let msg = if !res.message.is_empty() {
                res.message.clone()
            } else {
                "Boek geïmporteerd.".to_string()
            };
            if path.to_lowercase().ends_with(".zip") && !res.partial_selection && !res.duplicate {
                self.pending_delete_zip = Some(path.to_string());
                return ImportStep::Imported(msg, Some(path.to_string()));
            }
            return ImportStep::Imported(msg, None);
        }
        ImportStep::Error(if res.error.is_empty() {
            "Importeren mislukt.".to_string()
        } else {
            res.error
        })
    }
}

enum ImportStep {
    Nothing,
    NeedsChoice(Vec<String>),
    Imported(String, Option<String>),
    Message(String),
    Error(String),
}

impl ffi::Backend {
    fn announce(mut self: Pin<&mut Self>, message: impl Into<String>) {
        let message = message.into();
        let revision = *self.status_revision() + 1;
        self.as_mut().set_status_message(QString::from(&message));
        self.as_mut().set_status_revision(revision);
    }

    fn show_alert(mut self: Pin<&mut Self>, title: &str, text: &str) {
        let revision = *self.alert_revision() + 1;
        self.as_mut().set_alert_title(QString::from(title));
        self.as_mut().set_alert_text(QString::from(text));
        self.as_mut().set_alert_revision(revision);
        self.as_mut().set_alert_visible(true);
    }

    fn sync_library_props(mut self: Pin<&mut Self>) {
        let (json, last_id) = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            (
                me.library_json_value().to_string(),
                me.settings.last_book_id(),
            )
        };
        let rev = *self.library_revision() + 1;
        self.as_mut().set_library_json(QString::from(&json));
        self.as_mut().set_library_revision(rev);
        self.as_mut().set_last_book_id(QString::from(&last_id));
    }

    fn sync_reader_meta_props(mut self: Pin<&mut Self>) {
        let (meta_json, nav_json, bm_json, title) = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            let meta = me.reader_meta_json_value().to_string();
            let nav = match &me.loaded {
                Some(loaded) => build_nav_nodes_json(loaded).to_string(),
                None => "[]".to_string(),
            };
            let bm = me.bookmarks_json_value().to_string();
            let title = match &me.loaded {
                Some(loaded) => format!("{} — DaisyLinux", loaded.book.title),
                None => "DaisyLinux — DAISY 2.02-speler".to_string(),
            };
            (meta, nav, bm, title)
        };
        let meta_rev = *self.reader_meta_revision() + 1;
        self.as_mut()
            .set_reader_meta_json(QString::from(&meta_json));
        self.as_mut().set_reader_meta_revision(meta_rev);
        self.as_mut().set_reader_nav_json(QString::from(&nav_json));
        let nav_rev = *self.reader_nav_revision() + 1;
        self.as_mut().set_reader_nav_revision(nav_rev);
        self.as_mut()
            .set_reader_bookmarks_json(QString::from(&bm_json));
        let bm_rev = *self.reader_bookmarks_revision() + 1;
        self.as_mut().set_reader_bookmarks_revision(bm_rev);
        self.as_mut().set_window_title(QString::from(&title));
        let last_id = self.as_ref().rust().settings.last_book_id();
        self.as_mut().set_last_book_id(QString::from(&last_id));
    }

    fn sync_bookmarks_props(mut self: Pin<&mut Self>) {
        let bm_json = self.as_ref().rust().bookmarks_json_value().to_string();
        let rev = *self.reader_bookmarks_revision() + 1;
        self.as_mut()
            .set_reader_bookmarks_json(QString::from(&bm_json));
        self.as_mut().set_reader_bookmarks_revision(rev);
    }

    fn sync_reader_html_props(mut self: Pin<&mut Self>, force: bool) {
        let html = {
            let mut me = self.as_mut().rust_mut();
            me.build_reader_html_if_needed(force)
        };
        if let Some(html) = html {
            let rev = *self.reader_html_revision() + 1;
            self.as_mut().set_reader_html(QString::from(&html));
            self.as_mut().set_reader_html_revision(rev);
        }
    }

    fn request_reader_focus(mut self: Pin<&mut Self>, start: i32, end: i32, select: bool) {
        self.as_mut().set_reader_focus_start(start);
        self.as_mut().set_reader_focus_end(end);
        self.as_mut().set_reader_focus_select(select);
        let seq = *self.reader_focus_seq() + 1;
        self.as_mut().set_reader_focus_seq(seq);
    }

    fn sync_playback_props(mut self: Pin<&mut Self>) {
        let json = self.as_ref().rust().playback_json_value().to_string();
        let rev = *self.playback_revision() + 1;
        self.as_mut().set_playback_json(QString::from(&json));
        self.as_mut().set_playback_revision(rev);
    }

    fn sync_cover_props(mut self: Pin<&mut Self>) {
        let json = self.as_ref().rust().cover_json_value().to_string();
        let rev = *self.cover_revision() + 1;
        self.as_mut().set_cover_json(QString::from(&json));
        self.as_mut().set_cover_revision(rev);
    }

    fn sync_downloads_props(mut self: Pin<&mut Self>) {
        let json = self.as_ref().rust().downloads_json_value().to_string();
        let rev = *self.downloads_revision() + 1;
        self.as_mut().set_downloads_json(QString::from(&json));
        self.as_mut().set_downloads_revision(rev);
    }

    fn request_tab_prop(mut self: Pin<&mut Self>, index: i32) {
        let seq = *self.tab_request_seq() + 1;
        self.as_mut().set_tab_request(index);
        self.as_mut().set_tab_request_seq(seq);
    }

    fn request_browser_url_prop(mut self: Pin<&mut Self>, url: &str) {
        let seq = *self.browser_request_seq() + 1;
        self.as_mut().set_browser_request_url(QString::from(url));
        self.as_mut().set_browser_request_seq(seq);
    }

    fn process_session_events(mut self: Pin<&mut Self>) {
        let (messages, bookmarks_changed, phrase_changed, finished) = {
            let mut me = self.as_mut().rust_mut();
            me.process_session_events_inner()
        };
        if bookmarks_changed {
            self.as_mut().sync_bookmarks_props();
        }
        if phrase_changed {
            {
                let mut me = self.as_mut().rust_mut();
                me.reader_view_override = None;
            }
            self.as_mut().sync_reader_html_props(false);
        }
        if finished {
            let mut me = self.as_mut().rust_mut();
            me.save_progress();
        }
        if let Some(last) = messages.last() {
            self.as_mut().announce(last.clone());
        }
        self.as_mut().sync_playback_props();
    }

    fn process_download_events(mut self: Pin<&mut Self>) {
        let (messages, library_changed, downloads_changed, cover_ready) = {
            let mut me = self.as_mut().rust_mut();
            me.process_download_events_inner()
        };
        if library_changed {
            self.as_mut().sync_library_props();
        }
        if downloads_changed {
            self.as_mut().sync_downloads_props();
        }
        if cover_ready {
            self.as_mut().sync_cover_props();
        }
        if let Some(last) = messages.last() {
            self.as_mut().announce(last.clone());
        }
    }

    fn sync_reader_all(mut self: Pin<&mut Self>, force_html: bool) {
        self.as_mut().sync_reader_meta_props();
        self.as_mut().sync_reader_html_props(force_html);
        self.as_mut().sync_playback_props();
        self.as_mut().sync_cover_props();
    }

    fn handle_import_step(mut self: Pin<&mut Self>, step: ImportStep) -> bool {
        // Returns true when the import queue may continue immediately.
        match step {
            ImportStep::Nothing => true,
            ImportStep::NeedsChoice(titles) => {
                let json = serde_json::to_string(&titles).unwrap_or_else(|_| "[]".to_string());
                let rev = *self.choice_revision() + 1;
                self.as_mut().set_choice_titles_json(QString::from(&json));
                self.as_mut().set_choice_revision(rev);
                self.as_mut().set_choice_visible(true);
                false
            }
            ImportStep::Imported(msg, zip) => {
                self.as_mut().sync_library_props();
                self.as_mut().announce(msg);
                if let Some(zip) = zip {
                    self.as_mut().set_delete_prompt_path(QString::from(&zip));
                    self.as_mut().set_delete_prompt_visible(true);
                    false
                } else {
                    true
                }
            }
            ImportStep::Message(msg) => {
                self.as_mut().announce(msg);
                true
            }
            ImportStep::Error(msg) => {
                self.as_mut().show_alert("Import mislukt", &msg);
                self.as_mut().announce(msg);
                false
            }
        }
    }

    fn continue_import_queue(mut self: Pin<&mut Self>) {
        loop {
            if *self.choice_visible() || *self.delete_prompt_visible() {
                return;
            }
            let next = {
                let mut me = self.as_mut().rust_mut();
                me.import_queue.pop_front()
            };
            let Some(path) = next else {
                return;
            };
            let step = {
                let mut me = self.as_mut().rust_mut();
                me.begin_import_path(&path)
            };
            if !self.as_mut().handle_import_step(step) {
                return;
            }
        }
    }
}

impl ffi::Backend {
    fn open_book_flow(mut self: Pin<&mut Self>, book_id: &str, resume: bool) {
        if book_id.is_empty() {
            return;
        }
        let saved = self.as_ref().rust().catalog.borrow().load_progress(book_id);
        let (start, show_prompt) = if resume { (saved, false) } else { (None, true) };
        let result = {
            let mut me = self.as_mut().rust_mut();
            me.open_book_now(book_id, start, show_prompt)
        };
        match result {
            Ok((msg, prompted)) => {
                if prompted {
                    let text = {
                        let this = self.as_ref();
                        this.rust().progress_prompt_text.clone()
                    };
                    self.as_mut().set_progress_prompt_text(text);
                    self.as_mut().set_progress_prompt_visible(true);
                } else {
                    self.as_mut().set_progress_prompt_visible(false);
                    if !msg.is_empty() {
                        self.as_mut().announce(msg);
                    }
                    self.as_mut().sync_reader_all(true);
                    self.as_mut().request_tab_prop(1);
                }
            }
            Err(msg) => {
                self.as_mut()
                    .show_alert("Boek kan niet worden geopend", &msg);
                self.as_mut()
                    .announce(format!("Boek kan niet worden geopend: {}", msg));
            }
        }
    }

    pub fn init(mut self: Pin<&mut Self>) {
        if self.as_ref().rust().init_done {
            return;
        }
        let (start_url, catalog_error, startup_paths, count) = {
            let mut me = self.as_mut().rust_mut();
            me.init_done = true;
            let start = me.write_start_page();
            let err = me.catalog_error.clone();
            let paths = std::mem::take(&mut me.startup_paths);
            let count = if me.catalog.borrow().is_open() {
                me.catalog.borrow().all_books().len()
            } else {
                0
            };
            (start, err, paths, count)
        };
        self.as_mut()
            .set_start_page_file_url(QString::from(&start_url));
        {
            let theme = app_theme_to_string(self.as_ref().rust().settings.app_theme()).to_string();
            self.as_mut().set_theme(QString::from(&theme));
        }
        self.as_mut().sync_library_props();
        self.as_mut().sync_reader_all(true);
        self.as_mut().sync_downloads_props();
        if let Some(err) = catalog_error {
            self.as_mut().show_alert(
                "Catalogusfout",
                &format!(
                    "De bibliotheekcatalogus kon niet worden geopend:\n\n{}",
                    err
                ),
            );
            self.as_mut()
                .announce(format!("Catalogus kon niet worden geopend: {}", err));
            return;
        }
        if startup_paths.is_empty() {
            if count == 0 {
                self.as_mut()
                    .announce("Bibliotheek is leeg. Importeer een DAISY 2.02-boek om te beginnen.");
            } else {
                self.as_mut().announce(format!(
                    "Bibliotheek met {} boek{}.",
                    count,
                    if count == 1 { "" } else { "en" }
                ));
            }
        } else {
            let mut me = self.as_mut().rust_mut();
            for p in startup_paths {
                me.import_queue.push_back(p);
            }
        }
        self.as_mut().continue_import_queue();
    }

    pub fn poll(mut self: Pin<&mut Self>) {
        let has_book = self.as_ref().rust().loaded.is_some();
        if has_book {
            {
                let mut me = self.as_mut().rust_mut();
                me.session.poll();
            }
            self.as_mut().process_session_events();
        }
        let has_download_events = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            let guard = me.download_events.lock().unwrap_or_else(|e| e.into_inner());
            let nonempty = !guard.is_empty();
            drop(guard);
            nonempty
        };
        if has_download_events {
            self.as_mut().process_download_events();
        }
    }

    pub fn refresh_library(mut self: Pin<&mut Self>) {
        self.as_mut().sync_library_props();
    }

    pub fn import_paths(mut self: Pin<&mut Self>, paths: &QStringList) {
        {
            let mut me = self.as_mut().rust_mut();
            for p in paths.iter() {
                let s = local_path_from_url(&String::from(p));
                if !s.is_empty() {
                    me.import_queue.push_back(s);
                }
            }
        }
        self.as_mut().continue_import_queue();
    }

    pub fn import_path(mut self: Pin<&mut Self>, path: &QString) {
        let p = local_path_from_url(&qs(path));
        if p.is_empty() {
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.import_queue.push_back(p);
        }
        self.as_mut().continue_import_queue();
    }

    pub fn confirm_import_choice(mut self: Pin<&mut Self>, indices: &QString) {
        let text = qs(indices);
        let selected: Vec<usize> = text
            .split(',')
            .filter_map(|p| p.trim().parse::<usize>().ok())
            .collect();
        self.as_mut().set_choice_visible(false);
        let path = {
            let mut me = self.as_mut().rust_mut();
            me.pending_choice_titles.clear();
            me.pending_choice_path.take()
        };
        let Some(path) = path else {
            self.as_mut().continue_import_queue();
            return;
        };
        if selected.is_empty() {
            self.as_mut().announce("Importeren geannuleerd.");
            self.as_mut().continue_import_queue();
            return;
        }
        let chosen = selected.clone();
        let chooser: daisy_core::Chooser = Box::new(move |_titles: &[String]| chosen.clone());
        let res = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            me.import_service.import_path(&path, Some(&chooser))
        };
        let step = {
            let mut me = self.as_mut().rust_mut();
            me.after_import_result(&path, res)
        };
        let can_continue = self.as_mut().handle_import_step(step);
        if can_continue {
            self.as_mut().continue_import_queue();
        }
    }

    pub fn cancel_import_choice(mut self: Pin<&mut Self>) {
        self.as_mut().set_choice_visible(false);
        {
            let mut me = self.as_mut().rust_mut();
            me.pending_choice_path = None;
            me.pending_choice_titles.clear();
        }
        self.as_mut().announce("Importeren geannuleerd.");
        self.as_mut().continue_import_queue();
    }

    pub fn answer_delete_source_zip(mut self: Pin<&mut Self>, delete_file: bool) {
        self.as_mut().set_delete_prompt_visible(false);
        self.as_mut().set_delete_prompt_path(QString::from(""));
        let path = self.as_mut().rust_mut().pending_delete_zip.take();
        if let Some(path) = path {
            if delete_file {
                match std::fs::remove_file(&path) {
                    Ok(_) => self
                        .as_mut()
                        .announce(format!("Bronarchief verwijderd: {}", path)),
                    Err(e) => self
                        .as_mut()
                        .announce(format!("Bronarchief kon niet worden verwijderd: {}", e)),
                }
            } else {
                self.as_mut().announce("Bronarchief bewaard.");
            }
        }
        self.as_mut().continue_import_queue();
    }

    pub fn open_book(mut self: Pin<&mut Self>, book_id: &QString, resume: bool) {
        let id = qs(book_id);
        self.as_mut().open_book_flow(&id, resume);
    }

    pub fn answer_progress_prompt(mut self: Pin<&mut Self>, resume: bool) {
        self.as_mut().set_progress_prompt_visible(false);
        let (id, pos) = {
            let mut me = self.as_mut().rust_mut();
            (
                me.pending_progress_book_id.take(),
                me.pending_progress_position.take(),
            )
        };
        let Some(id) = id else {
            return;
        };
        let start = if resume { pos } else { None };
        let result = {
            let mut me = self.as_mut().rust_mut();
            me.open_book_now(&id, start, false)
        };
        match result {
            Ok((msg, _)) => {
                self.as_mut().announce(msg);
                self.as_mut().sync_reader_all(true);
                self.as_mut().request_tab_prop(1);
            }
            Err(msg) => {
                self.as_mut()
                    .show_alert("Boek kan niet worden geopend", &msg);
                self.as_mut()
                    .announce(format!("Boek kan niet worden geopend: {}", msg));
            }
        }
    }

    pub fn delete_book(mut self: Pin<&mut Self>, book_id: &QString) {
        let id = qs(book_id);
        if id.is_empty() {
            return;
        }
        let book = { self.as_ref().rust().catalog.borrow().book_by_id(&id) };
        let Some(book) = book else {
            self.as_mut().show_alert(
                "Verwijderen mislukt",
                "Boek niet gevonden in de bibliotheek.",
            );
            return;
        };
        let is_current = self
            .as_ref()
            .rust()
            .loaded
            .as_ref()
            .map(|l| l.book.id == id)
            .unwrap_or(false);
        if is_current {
            {
                let mut me = self.as_mut().rust_mut();
                me.loaded = None;
                me.session.stop();
                me.session_events
                    .lock()
                    .unwrap_or_else(|e| e.into_inner())
                    .clear();
                me.reader_current_doc.clear();
                me.reader_last_element.clear();
                me.reader_last_html_key.clear();
                me.reader_view_override = None;
                if me.settings.last_book_id() == id {
                    me.settings.set_last_book_id("");
                    me.settings.sync();
                }
            }
            self.as_mut().sync_reader_all(true);
            self.as_mut().set_reader_html(QString::from(""));
        }
        let res = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            me.import_service.remove_book(&book)
        };
        if res.ok {
            self.as_mut().sync_library_props();
            self.as_mut().announce(res.message);
        } else {
            self.as_mut().show_alert("Verwijderen mislukt", &res.error);
            self.as_mut().announce(res.error);
        }
    }

    pub fn tab_changed(mut self: Pin<&mut Self>, index: i32) {
        let has_book = self.as_ref().rust().loaded.is_some();
        if index != 1 && has_book {
            {
                let mut me = self.as_mut().rust_mut();
                if me.session.state() == State::Playing {
                    me.session.pause();
                }
            }
            self.as_mut().process_session_events();
            {
                let mut me = self.as_mut().rust_mut();
                me.save_progress();
            }
        }
        if index == 0 {
            self.as_mut().sync_library_props();
        }
        if index == 1 && !has_book {
            self.as_mut()
                .announce("Geen boek geopend in de lezer. Open een boek vanuit de bibliotheek.");
        }
    }

    pub fn close_alert(mut self: Pin<&mut Self>) {
        self.as_mut().set_alert_visible(false);
    }

    pub fn preview_cover_file(mut self: Pin<&mut Self>, book_id: &QString, path: &QString) {
        let id = qs(book_id);
        let path = local_path_from_url(&qs(path));
        if id.is_empty() || path.is_empty() {
            return;
        }
        if let Err(err) = load_validated_image(&path, &CoverLimits::default()) {
            self.as_mut().show_alert("Ongeldige afbeelding", &err);
            return;
        }
        let title = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            let title = me
                .catalog
                .borrow()
                .book_by_id(&id)
                .map(|b| b.title)
                .unwrap_or_default();
            title
        };
        {
            let mut me = self.as_mut().rust_mut();
            me.cover_edit_book_id = id;
            me.cover_preview_source = "user".to_string();
            me.cover_preview_job = None;
            me.cover_preview_path = Some(path);
            me.cover_preview_title = title;
        }
        self.as_mut().sync_cover_props();
    }

    pub fn apply_cover_file(mut self: Pin<&mut Self>, book_id: &QString, path: &QString) {
        let id = qs(book_id);
        let path = local_path_from_url(&qs(path));
        if id.is_empty() || path.is_empty() {
            return;
        }
        let img = match load_validated_image(&path, &CoverLimits::default()) {
            Ok(img) => img,
            Err(err) => {
                self.as_mut().show_alert("Ongeldige afbeelding", &err);
                return;
            }
        };
        let book = { self.as_ref().rust().catalog.borrow().book_by_id(&id) };
        let Some(book) = book else {
            return;
        };
        let saved = match self
            .as_ref()
            .rust()
            .covers
            .apply_cover_image(&book, &img, "user", false)
        {
            Ok(s) => s,
            Err(err) => {
                self.as_mut().show_alert("Omslag opslaan mislukt", &err);
                return;
            }
        };
        let _ = self.as_ref().rust().catalog.borrow().save_cover_info(
            &book.id,
            &saved,
            "user",
            &book.original_cover_path,
        );
        self.as_mut().sync_library_props();
        self.as_mut().sync_reader_meta_props();
        self.as_mut()
            .announce(format!("Omslag bijgewerkt voor '{}'.", book.title));
    }

    pub fn restore_original_cover(mut self: Pin<&mut Self>, book_id: &QString) {
        let id = qs(book_id);
        let book = { self.as_ref().rust().catalog.borrow().book_by_id(&id) };
        let Some(book) = book else {
            return;
        };
        let saved = match self.as_ref().rust().covers.restore_original_cover(&book) {
            Ok(s) => s,
            Err(err) => {
                self.as_mut()
                    .show_alert("Oorspronkelijke omslag herstellen mislukt", &err);
                return;
            }
        };
        let _ = self.as_ref().rust().catalog.borrow().save_cover_info(
            &book.id,
            &saved,
            "original",
            &book.original_cover_path,
        );
        self.as_mut().sync_library_props();
        self.as_mut().sync_reader_meta_props();
        self.as_mut().announce(format!(
            "Oorspronkelijke omslag hersteld voor '{}'.",
            book.title
        ));
    }

    pub fn start_cover_search(mut self: Pin<&mut Self>, book_id: &QString) {
        let id = qs(book_id);
        let book = { self.as_ref().rust().catalog.borrow().book_by_id(&id) };
        let Some(book) = book else {
            return;
        };
        let url = daisy_core::browser::cover_search::cover_search_url_for_book(&book);
        let pending = !self
            .as_ref()
            .rust()
            .settings
            .cover_search_notice_acknowledged();
        {
            let mut me = self.as_mut().rust_mut();
            me.cover_target_id = book.id.clone();
            me.cover_target_title = book.title.clone();
            me.cover_search_url = url;
            me.cover_notice_pending = pending;
            me.cover_preview_path = None;
            me.cover_preview_job = None;
        }
        self.as_mut().sync_cover_props();
        self.as_mut().request_tab_prop(2);
        self.as_mut()
            .announce(format!("Omslag zoeken voor '{}'.", book.title));
    }

    pub fn open_cover_search_in_browser(mut self: Pin<&mut Self>) {
        let url = {
            let mut me = self.as_mut().rust_mut();
            if me.cover_target_id.is_empty() {
                return;
            }
            me.cover_notice_pending = false;
            me.cover_search_url.clone()
        };
        self.as_mut().sync_cover_props();
        self.as_mut().request_browser_url_prop(&url);
        self.as_mut().announce(
            "Google Afbeeldingen geopend. Kies een afbeelding en gebruik 'Als omslag gebruiken'.",
        );
    }

    pub fn confirm_cover_search_notice(mut self: Pin<&mut Self>) {
        {
            let mut me = self.as_mut().rust_mut();
            me.settings.set_cover_search_notice_acknowledged(true);
            me.settings.sync();
            me.cover_notice_pending = false;
            me.cover_notice_ack_pending = true;
        }
        self.as_mut().open_cover_search_in_browser();
    }

    pub fn stop_cover_search(mut self: Pin<&mut Self>) {
        {
            let mut me = self.as_mut().rust_mut();
            me.cover_target_id.clear();
            me.cover_target_title.clear();
            me.cover_search_url.clear();
            me.cover_notice_pending = false;
            me.cover_notice_ack_pending = false;
        }
        self.as_mut().sync_cover_props();
        self.as_mut().announce("Omslag zoeken gestopt.");
    }

    pub fn is_likely_google_thumbnail(self: Pin<&mut Self>, url: &QString) -> bool {
        daisy_core::browser::cover_search::is_likely_google_thumbnail(&qs(url))
    }

    pub fn resolve_source_image_url(
        self: Pin<&mut Self>,
        anchor_url: &QString,
        media_url: &QString,
    ) -> QString {
        let resolved =
            daisy_core::browser::cover_search::source_image_url(&qs(anchor_url), &qs(media_url))
                .unwrap_or_default();
        QString::from(&resolved)
    }

    pub fn download_cover_url(mut self: Pin<&mut Self>, url: &QString) {
        let url = qs(url);
        let (target_id, target_title) = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            (me.cover_target_id.clone(), me.cover_target_title.clone())
        };
        if target_id.is_empty() || url.trim().is_empty() {
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.cover_edit_book_id = target_id;
            me.cover_preview_source = "google".to_string();
            me.cover_preview_title = target_title;
            me.cover_preview_path = None;
            me.cover_preview_job = None;
        }
        let id = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            let id = me.downloads.borrow_mut().start_download(
                url.trim(),
                "omslag.jpg",
                DownloadPurpose::Cover,
            );
            id
        };
        let job = self.as_ref().rust().downloads.borrow().job(&id);
        self.as_mut().process_download_events();
        if let Some(job) = job {
            if job.state == DownloadState::Failed {
                self.as_mut()
                    .show_alert("Omslag downloaden mislukt", &job.message);
                self.as_mut().announce(job.message);
                return;
            }
        }
        self.as_mut().sync_cover_props();
        self.as_mut()
            .announce("Afbeelding gedownload; pas de omslag aan en bevestig.");
    }

    pub fn cancel_cover_preview(mut self: Pin<&mut Self>) {
        let job = {
            let mut me = self.as_mut().rust_mut();
            me.cover_preview_path = None;
            me.cover_preview_title.clear();
            me.cover_preview_source.clear();
            me.cover_edit_book_id.clear();
            me.cover_preview_job.take()
        };
        if let Some(job) = job {
            let _ = self
                .as_ref()
                .rust()
                .downloads
                .borrow_mut()
                .cleanup_job_files(&job);
        }
        self.as_mut().sync_cover_props();
        self.as_mut().sync_downloads_props();
    }

    pub fn apply_cover_preview(mut self: Pin<&mut Self>, zoom: f64, pan_x: f64, pan_y: f64) {
        let (path, book_id, source, job) = {
            let mut me = self.as_mut().rust_mut();
            (
                me.cover_preview_path.clone(),
                me.cover_edit_book_id.clone(),
                me.cover_preview_source.clone(),
                me.cover_preview_job.take(),
            )
        };
        let Some(path) = path else {
            return;
        };
        if book_id.is_empty() {
            return;
        }
        let img = match load_validated_image(&path, &CoverLimits::default()) {
            Ok(img) => img,
            Err(err) => {
                self.as_mut().show_alert("Ongeldige afbeelding", &err);
                return;
            }
        };
        let cropped = crop_cover_with_view(&img, zoom, pan_x, pan_y);
        let book = { self.as_ref().rust().catalog.borrow().book_by_id(&book_id) };
        let Some(book) = book else {
            return;
        };
        let saved = match self
            .as_ref()
            .rust()
            .covers
            .apply_cover_image(&book, &cropped, &source, false)
        {
            Ok(s) => s,
            Err(err) => {
                self.as_mut().show_alert("Omslag opslaan mislukt", &err);
                return;
            }
        };
        let _ = self.as_ref().rust().catalog.borrow().save_cover_info(
            &book.id,
            &saved,
            &source,
            &book.original_cover_path,
        );
        if let Some(job) = job {
            let _ = self
                .as_ref()
                .rust()
                .downloads
                .borrow_mut()
                .cleanup_job_files(&job);
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.cover_preview_path = None;
            me.cover_preview_title.clear();
            me.cover_preview_source.clear();
            me.cover_edit_book_id.clear();
        }
        self.as_mut().sync_library_props();
        self.as_mut().sync_cover_props();
        self.as_mut().sync_downloads_props();
        self.as_mut().sync_reader_meta_props();
        self.as_mut()
            .announce(format!("Omslag bijgewerkt voor '{}'.", book.title));
    }

    pub fn play(mut self: Pin<&mut Self>) {
        if self.as_ref().rust().loaded.is_none() {
            self.as_mut()
                .announce("Er is geen boek geopend om af te spelen.");
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.session.play();
        }
        self.as_mut().process_session_events();
    }

    pub fn pause(mut self: Pin<&mut Self>) {
        {
            let mut me = self.as_mut().rust_mut();
            me.session.pause();
        }
        self.as_mut().process_session_events();
    }

    pub fn toggle_play_pause(mut self: Pin<&mut Self>) {
        if self.as_ref().rust().loaded.is_none() {
            self.as_mut()
                .announce("Er is geen boek geopend om af te spelen.");
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.session.toggle_play_pause();
        }
        self.as_mut().process_session_events();
    }

    pub fn stop_playback(mut self: Pin<&mut Self>) {
        {
            let mut me = self.as_mut().rust_mut();
            me.session.stop();
            me.save_progress();
        }
        self.as_mut().process_session_events();
    }

    pub fn step_phrase(mut self: Pin<&mut Self>, delta: i32) {
        if self.as_ref().rust().loaded.is_none() {
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.session.step_phrase(delta);
        }
        self.as_mut().process_session_events();
    }

    pub fn seek_next_heading(mut self: Pin<&mut Self>, direction: i32) {
        if self.as_ref().rust().loaded.is_none() {
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.session.seek_next_heading(direction);
        }
        self.as_mut().process_session_events();
    }

    pub fn seek_next_heading_same_or_higher(mut self: Pin<&mut Self>, direction: i32) {
        if self.as_ref().rust().loaded.is_none() {
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.session.seek_next_heading_same_or_higher(direction);
        }
        self.as_mut().process_session_events();
    }

    pub fn seek_next_page(mut self: Pin<&mut Self>, direction: i32) {
        if self.as_ref().rust().loaded.is_none() {
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.session.seek_next_page(direction);
        }
        self.as_mut().process_session_events();
    }

    pub fn seek_to_time(mut self: Pin<&mut Self>, seconds: f64) {
        if self.as_ref().rust().loaded.is_none() {
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.session.seek_to_time(seconds);
        }
        self.as_mut().process_session_events();
    }

    pub fn seek_by_time(mut self: Pin<&mut Self>, delta: f64) {
        if self.as_ref().rust().loaded.is_none() {
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.session.seek_by_time(delta);
        }
        self.as_mut().process_session_events();
    }

    pub fn skip_to_next_playable(mut self: Pin<&mut Self>) {
        if self.as_ref().rust().loaded.is_none() {
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.session.skip_to_next_playable();
        }
        self.as_mut().process_session_events();
    }

    pub fn set_speed(mut self: Pin<&mut Self>, speed: f64) {
        {
            let mut me = self.as_mut().rust_mut();
            me.session.set_speed(speed);
        }
        self.as_mut().process_session_events();
    }

    pub fn increase_speed(mut self: Pin<&mut Self>) {
        let s = (self.as_ref().rust().session.speed() + 0.25).min(3.0);
        self.as_mut().set_speed(s);
    }

    pub fn decrease_speed(mut self: Pin<&mut Self>) {
        let s = (self.as_ref().rust().session.speed() - 0.25).max(0.5);
        self.as_mut().set_speed(s);
    }

    pub fn set_volume(mut self: Pin<&mut Self>, volume: f64) {
        let v = volume.clamp(0.0, 1.0);
        {
            let mut me = self.as_mut().rust_mut();
            me.session.set_volume(v);
            me.settings.set_volume(v);
            me.settings.sync();
        }
        self.as_mut().sync_playback_props();
    }

    pub fn set_muted(mut self: Pin<&mut Self>, muted: bool) {
        {
            let mut me = self.as_mut().rust_mut();
            me.session.set_muted(muted);
            me.settings.set_muted(muted);
            me.settings.sync();
        }
        self.as_mut().sync_playback_props();
    }

    pub fn toggle_mute(mut self: Pin<&mut Self>) {
        let muted = !self.as_ref().rust().session.is_muted();
        self.as_mut().set_muted(muted);
    }

    pub fn set_sleep_timer_seconds(mut self: Pin<&mut Self>, seconds: i32) {
        {
            let mut me = self.as_mut().rust_mut();
            if seconds <= 0 {
                me.session.cancel_sleep_timer();
                me.session.set_sleep_after_current_phrase(false);
            } else {
                me.session.set_sleep_after_current_phrase(false);
                me.session
                    .set_sleep_timer_milliseconds(seconds as i64 * 1000);
            }
        }
        self.as_mut().sync_playback_props();
    }

    pub fn set_sleep_after_current_phrase(mut self: Pin<&mut Self>, enabled: bool) {
        {
            let mut me = self.as_mut().rust_mut();
            if enabled {
                me.session.cancel_sleep_timer();
            }
            me.session.set_sleep_after_current_phrase(enabled);
        }
        self.as_mut().sync_playback_props();
    }

    pub fn cancel_sleep_timer(mut self: Pin<&mut Self>) {
        {
            let mut me = self.as_mut().rust_mut();
            me.session.cancel_sleep_timer();
            me.session.set_sleep_after_current_phrase(false);
        }
        self.as_mut().sync_playback_props();
    }

    pub fn set_jump_seconds(mut self: Pin<&mut Self>, seconds: i32) {
        {
            let mut me = self.as_mut().rust_mut();
            me.settings.set_jump_seconds(seconds);
            me.settings.sync();
        }
        self.as_mut().sync_playback_props();
    }

    pub fn jump_time(mut self: Pin<&mut Self>, direction: i32) {
        if self.as_ref().rust().loaded.is_none() {
            return;
        }
        let seconds = self.as_ref().rust().settings.jump_seconds() as f64;
        let delta = if direction >= 0 { seconds } else { -seconds };
        {
            let mut me = self.as_mut().rust_mut();
            me.session.seek_by_time(delta);
        }
        self.as_mut().process_session_events();
    }

    pub fn navigate_to_nav_node(mut self: Pin<&mut Self>, nav_node_id: i32) {
        let target = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            let Some(loaded) = &me.loaded else {
                return;
            };
            match loaded.nav_node_by_id(nav_node_id) {
                Some(n) if !n.local => {
                    Err("Dit onderdeel ligt in een ander deel en is niet lokaal beschikbaar.")
                }
                Some(n) if n.phrase_index < 0 => {
                    Err("Dit onderdeel heeft geen afspeelbare passage.")
                }
                Some(n) => Ok(n.phrase_index),
                None => Err("Navigatieonderdeel niet gevonden."),
            }
        };
        match target {
            Ok(phrase_index) => {
                {
                    let mut me = self.as_mut().rust_mut();
                    me.reader_view_override = None;
                    me.session.seek_to_phrase(phrase_index);
                }
                self.as_mut().process_session_events();
            }
            Err(msg) => self.as_mut().announce(msg),
        }
    }

    pub fn open_reader_link(mut self: Pin<&mut Self>, link: &QString) {
        let raw = qs(link);
        let action = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            me.resolve_reader_link(&raw)
        };
        match action {
            ReaderLinkAction::Announce(msg) => self.as_mut().announce(msg),
            ReaderLinkAction::External(url) => {
                self.as_mut().set_external_link_url(QString::from(&url));
                self.as_mut().set_external_link_prompt_visible(true);
            }
            ReaderLinkAction::ShowDoc {
                doc,
                fragment,
                focus,
            } => {
                {
                    let mut me = self.as_mut().rust_mut();
                    me.reader_view_override = Some(ReaderDocView { doc, fragment });
                }
                self.as_mut().sync_reader_html_props(true);
                if let Some((start, end)) = focus {
                    self.as_mut().request_reader_focus(start, end, true);
                }
                self.as_mut().announce("Interne verwijzing geopend.");
            }
            ReaderLinkAction::SeekPhrase {
                phrase_index,
                focus,
            } => {
                {
                    let mut me = self.as_mut().rust_mut();
                    me.reader_view_override = None;
                    me.session.seek_to_phrase(phrase_index);
                }
                self.as_mut().process_session_events();
                if let Some((start, end)) = focus {
                    self.as_mut().request_reader_focus(start, end, false);
                }
                self.as_mut().announce("Interne verwijzing geopend.");
            }
            ReaderLinkAction::FocusRange(focus) => {
                if let Some((start, end)) = focus {
                    self.as_mut().request_reader_focus(start, end, true);
                }
                self.as_mut().announce("Interne verwijzing geopend.");
            }
        }
    }

    pub fn activate_reader_position(mut self: Pin<&mut Self>, position: i32) {
        if position < 0 {
            return;
        }
        let phrase_index = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            let Some(loaded) = &me.loaded else {
                return;
            };
            let doc_rel = me.reader_current_doc.clone();
            if doc_rel.is_empty() {
                return;
            }
            let Some(doc) = loaded.text_index.document(&doc_rel) else {
                return;
            };
            if doc
                .links
                .iter()
                .any(|l| position >= l.start && position < l.end)
            {
                return;
            }
            let mut found = -1i32;
            let nav_id = loaded.text_index.nav_node_at_position(&doc_rel, position);
            if nav_id >= 0 {
                if let Some(node) = loaded.nav_node_by_id(nav_id) {
                    if node.local && node.phrase_index >= 0 {
                        found = node.phrase_index;
                    }
                }
            }
            if found < 0 {
                for p in &loaded.timeline.phrases {
                    let Some(t) = &p.text else {
                        continue;
                    };
                    if !t.document.eq_ignore_ascii_case(&doc.rel_path) {
                        continue;
                    }
                    if let Some(range) = doc.ranges.get(&t.element_id) {
                        if position >= range.start && position <= range.end {
                            found = p.index;
                            break;
                        }
                    }
                }
            }
            if found < 0 {
                return;
            }
            found
        };
        {
            let mut me = self.as_mut().rust_mut();
            me.reader_view_override = None;
            me.session.seek_to_phrase(phrase_index);
        }
        self.as_mut().process_session_events();
        let total = self
            .as_ref()
            .rust()
            .loaded
            .as_ref()
            .map(|l| l.timeline.phrases.len())
            .unwrap_or(0);
        self.as_mut()
            .announce(format!("Naar passage {} van {}.", phrase_index + 1, total));
    }

    pub fn answer_external_link_prompt(mut self: Pin<&mut Self>, open: bool) {
        let url = qs(self.external_link_url());
        self.as_mut().set_external_link_prompt_visible(false);
        self.as_mut().set_external_link_url(QString::from(""));
        if !open {
            self.as_mut().announce("Externe koppeling niet geopend.");
            return;
        }
        let lower = url.to_lowercase();
        if !(lower.starts_with("http://") || lower.starts_with("https://")) {
            self.as_mut()
                .announce("Alleen http- en https-koppelingen kunnen worden geopend.");
            return;
        }
        self.as_mut().request_tab_prop(2);
        self.as_mut().request_browser_url_prop(&url);
        self.as_mut()
            .announce("Externe koppeling geopend in de interne browser.");
    }

    pub fn activate_bookmark(mut self: Pin<&mut Self>, bookmark_id: i32) {
        let (pos, found) = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            let Some(loaded) = &me.loaded else {
                return;
            };
            let result = match me
                .catalog
                .borrow()
                .bookmarks(&loaded.book.id)
                .into_iter()
                .find(|b| b.id == bookmark_id as i64)
            {
                Some(b) => (b.position, true),
                None => (PlaybackPosition::default(), false),
            };
            result
        };
        if !found {
            return;
        }
        {
            let mut me = self.as_mut().rust_mut();
            me.session.seek_to(&pos);
        }
        self.as_mut().process_session_events();
    }

    pub fn remove_bookmark(mut self: Pin<&mut Self>, bookmark_id: i32) {
        let _ = self
            .as_ref()
            .rust()
            .catalog
            .borrow()
            .remove_bookmark(bookmark_id as i64);
        self.as_mut().sync_bookmarks_props();
        self.as_mut().announce("Bladwijzer verwijderd.");
    }

    pub fn add_bookmark(mut self: Pin<&mut Self>) {
        let (book_id, label, pos) = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            let Some(loaded) = &me.loaded else {
                return;
            };
            if loaded.timeline.phrases.is_empty() {
                return;
            }
            let pos = me.session.position();
            let t = global_time_for_position(&loaded.timeline.phrases, &pos);
            (
                loaded.book.id.clone(),
                format!(
                    "Handmatige bladwijzer — Passage {} — {}",
                    pos.phrase_index + 1,
                    format_clock(t, false)
                ),
                pos,
            )
        };
        {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            let bm = Bookmark {
                book_id,
                kind: BookmarkKind::Manual,
                label,
                position: pos,
                ..Default::default()
            };
            let _ = me.catalog.borrow().add_bookmark(&bm);
        }
        self.as_mut().sync_bookmarks_props();
        self.as_mut().announce("Bladwijzer toegevoegd.");
    }

    pub fn toggle_follow(mut self: Pin<&mut Self>) {
        let enabled = !self.as_ref().rust().settings.follow_text();
        self.as_mut().set_follow_enabled(enabled);
    }

    pub fn set_follow_enabled(mut self: Pin<&mut Self>, enabled: bool) {
        {
            let mut me = self.as_mut().rust_mut();
            me.settings.set_follow_text(enabled);
            me.settings.sync();
        }
        self.as_mut().sync_reader_meta_props();
        self.as_mut().announce(if enabled {
            "Tekst volgen ingeschakeld."
        } else {
            "Tekst volgen uitgeschakeld."
        });
    }

    pub fn apply_theme(mut self: Pin<&mut Self>, theme: &QString) {
        let value = qs(theme);
        let parsed = app_theme_from_string(&value);
        let start_url = {
            let mut me = self.as_mut().rust_mut();
            me.settings.set_app_theme(parsed);
            me.settings.sync();
            me.theme = QString::from(app_theme_to_string(parsed));
            me.write_start_page()
        };
        self.as_mut()
            .set_theme(QString::from(app_theme_to_string(parsed)));
        self.as_mut()
            .set_start_page_file_url(QString::from(&start_url));
        self.as_mut().sync_reader_meta_props();
        self.as_mut().announce(match parsed {
            AppTheme::Dark => "Donkere modus ingeschakeld.",
            AppTheme::Light => "Licht thema ingeschakeld.",
            AppTheme::System => "Systeemthema gevolgd.",
        });
    }

    pub fn update_system_dark(mut self: Pin<&mut Self>, dark: bool) {
        if self.as_ref().rust().system_dark == dark {
            return;
        }
        let start_url = {
            let mut me = self.as_mut().rust_mut();
            me.system_dark = dark;
            me.write_start_page()
        };
        self.as_mut().set_system_dark(dark);
        self.as_mut()
            .set_start_page_file_url(QString::from(&start_url));
        self.as_mut().sync_reader_meta_props();
    }

    pub fn set_reader_font_size(mut self: Pin<&mut Self>, size: i32) {
        {
            let mut me = self.as_mut().rust_mut();
            let mut t = me.settings.reader_theme();
            t.font_size = size.clamp(9, 48);
            me.settings.set_reader_theme(&t);
            me.settings.sync();
        }
        self.as_mut().sync_reader_meta_props();
    }

    pub fn set_reader_line_height(mut self: Pin<&mut Self>, value: f64) {
        {
            let mut me = self.as_mut().rust_mut();
            let mut t = me.settings.reader_theme();
            t.line_height = value.clamp(1.0, 3.0);
            me.settings.set_reader_theme(&t);
            me.settings.sync();
        }
        self.as_mut().sync_reader_meta_props();
    }

    pub fn set_reader_letter_spacing(mut self: Pin<&mut Self>, value: f64) {
        {
            let mut me = self.as_mut().rust_mut();
            let mut t = me.settings.reader_theme();
            t.letter_spacing = value.clamp(-2.0, 6.0);
            me.settings.set_reader_theme(&t);
            me.settings.sync();
        }
        self.as_mut().sync_reader_meta_props();
    }

    pub fn set_reader_column_width(mut self: Pin<&mut Self>, width: i32) {
        {
            let mut me = self.as_mut().rust_mut();
            let mut t = me.settings.reader_theme();
            t.column_width = width.clamp(0, 2000);
            me.settings.set_reader_theme(&t);
            me.settings.sync();
        }
        self.as_mut().sync_reader_meta_props();
    }

    pub fn set_reader_colors(mut self: Pin<&mut Self>, text: &QString, background: &QString) {
        {
            let mut me = self.as_mut().rust_mut();
            let mut t = me.settings.reader_theme();
            let text = qs(text);
            let bg = qs(background);
            if daisy_core::settings::is_valid_color_name(&text) {
                t.text_color = text;
            }
            if daisy_core::settings::is_valid_color_name(&bg) {
                t.background_color = bg;
            }
            me.settings.set_reader_theme(&t);
            me.settings.sync();
        }
        self.as_mut().sync_reader_meta_props();
    }

    pub fn set_reader_high_contrast(mut self: Pin<&mut Self>, enabled: bool) {
        {
            let mut me = self.as_mut().rust_mut();
            let mut t = me.settings.reader_theme();
            t.high_contrast = enabled;
            me.settings.set_reader_theme(&t);
            me.settings.sync();
        }
        self.as_mut().sync_reader_meta_props();
    }

    pub fn reset_reader_theme(mut self: Pin<&mut Self>) {
        {
            let mut me = self.as_mut().rust_mut();
            let t = ReaderTheme::default();
            me.settings.set_reader_theme(&t);
            me.settings.sync();
        }
        self.as_mut().sync_reader_meta_props();
        self.as_mut()
            .announce("Lezersthema hersteld naar standaardwaarden.");
    }

    pub fn reserve_web_download(mut self: Pin<&mut Self>, name: &QString, purpose: &QString) {
        let mut name = qs(name);
        let purpose = qs(purpose);
        let is_cover = purpose == "cover";
        let purpose_enum = if is_cover {
            DownloadPurpose::Cover
        } else {
            DownloadPurpose::Book
        };
        if is_cover {
            if name.trim().is_empty() {
                name = "omslag-download".to_string();
            }
            let (target_id, target_title) = {
                let this_pin = self.as_ref();
                let me = this_pin.rust();
                (me.cover_target_id.clone(), me.cover_target_title.clone())
            };
            if target_id.is_empty() {
                self.as_mut().set_web_download_job_id(QString::from(""));
                self.as_mut().announce(
                    "Afbeelding downloaden mislukt: er is geen boek geselecteerd voor de omslag.",
                );
                return;
            }
            let mut me = self.as_mut().rust_mut();
            me.cover_edit_book_id = target_id;
            me.cover_preview_source = "google".to_string();
            me.cover_preview_title = target_title;
            me.cover_preview_path = None;
            me.cover_preview_job = None;
        }
        let (id, dir, file) = {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            let mut dm = me.downloads.borrow_mut();
            let id = dm.register_staging_download(&name, purpose_enum, "");
            let job = dm.job(&id);
            match job {
                Some(j) => (id, j.staging_dir, j.safe_name),
                None => (id, String::new(), String::new()),
            }
        };
        self.as_mut().set_web_download_job_id(QString::from(&id));
        self.as_mut()
            .set_web_download_directory(QString::from(&dir));
        self.as_mut()
            .set_web_download_file_name(QString::from(&file));
        self.as_mut().sync_downloads_props();
        if is_cover {
            self.as_mut().sync_cover_props();
        }
        self.as_mut()
            .announce(format!("Download gestart: {}", name));
    }

    pub fn update_web_download(
        mut self: Pin<&mut Self>,
        job_id: &QString,
        received: f64,
        total: f64,
    ) {
        let id = qs(job_id);
        {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            me.downloads
                .borrow_mut()
                .update_progress(&id, received as i64, total as i64);
        }
        self.as_mut().process_download_events();
    }

    pub fn finish_web_download(
        mut self: Pin<&mut Self>,
        job_id: &QString,
        success: bool,
        error: &QString,
    ) {
        let id = qs(job_id);
        let error = qs(error);
        {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            me.downloads
                .borrow_mut()
                .finish_download(&id, success, &error);
        }
        self.as_mut().process_download_events();
        let job = self.as_ref().rust().downloads.borrow().job(&id);
        if let Some(j) = job {
            if j.state == DownloadState::Failed {
                self.as_mut().announce(j.message);
            }
        }
    }

    pub fn cancel_download(mut self: Pin<&mut Self>, job_id: &QString) {
        let id = qs(job_id);
        {
            let this_pin = self.as_ref();
            let me = this_pin.rust();
            me.downloads.borrow_mut().cancel_download(&id);
        }
        self.as_mut().process_download_events();
    }

    pub fn open_start_page(mut self: Pin<&mut Self>) {
        let url = qs(self.start_page_file_url());
        self.as_mut().request_browser_url_prop(&url);
    }

    pub fn report_browser_message(mut self: Pin<&mut Self>, message: &QString) {
        let message = qs(message);
        if !message.is_empty() {
            self.as_mut().announce(message);
        }
    }
}

impl Default for BackendRust {
    fn default() -> Self {
        Self::new()
    }
}
