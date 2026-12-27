// Hulpprogramma's die de applicatie aanroept (ffmpeg, ffprobe, curl) moeten de
// bibliotheken van het hostsysteem gebruiken. In een .deb of AppImage zet de
// launcher LD_LIBRARY_PATH op de gebundelde Qt-runtime; als dat blijft staan,
// kunnen systeemprogramma's een te oude OpenSSL/GLib uit de bundel laden.
pub(crate) fn external_command(program: &str) -> std::process::Command {
    let mut command = std::process::Command::new(program);
    command.env_remove("LD_LIBRARY_PATH");
    command.env_remove("LD_LIBRARY_PATH_ORIG");
    command
}

pub mod archive;
pub mod audio;
pub mod book_loader;
pub mod browser;
pub mod catalog;
pub mod clock;
pub mod cover_manager;
pub mod encoding;
pub mod html_lite;
pub mod import_service;
pub mod importer;
pub mod models;
pub mod natural_sort;
pub mod ncc_parser;
pub mod package_resolver;
pub mod planner;
pub mod playback;
pub mod settings;
pub mod smil_parser;
pub mod text_index;
pub mod timeline;
pub mod uri;

pub use audio::decoder::{ClipDecoder, FfmpegDecoder};
pub use audio::output::{AudioOutput, FakeAudioOutput, PcmFormat};
pub use audio::pcm_buffer::PcmRingBuffer;
pub use book_loader::{
    compute_book_content_hash, load_book_package, referenced_text_documents, LoadedBook,
};
pub use browser::cover_search::*;
pub use browser::download_manager::*;
pub use browser::start_page::*;
pub use catalog::Catalog;
pub use clock::{format_clock, parse_clock_value};
pub use cover_manager::CoverManager;
pub use html_lite::{
    decode_entities, extract_html_ids, sanitize_book_xhtml, tokenize, HtmlLite, SanitizedHtml,
};
pub use import_service::{Chooser, ImportResult, ImportService};
pub use importer::{
    remove_staging, stage_directory, stage_path, stage_zip, PackageStager, StagingResult,
};
pub use models::*;
pub use ncc_parser::{load_ncc_file, parse_ncc, NccData, NccMetadata};
pub use package_resolver::{
    analyze_package_directory, find_book_roots, PackageAnalysis, PackageKind,
};
pub use planner::*;
pub use playback::session::{PlaybackEvent, PlaybackSession, SessionEvent, State};
pub use settings::{AppTheme, ReaderTheme, Settings};
pub use smil_parser::{parse_master_smil_refs, parse_smil, SmilData, SmilPhrase};
pub use text_index::{
    render_reader_html, NavTextRange, PreparedTextDocument, TextIndex, TextLinkRange,
};
pub use timeline::{build_timeline, resolve_navigation_targets, Timeline};
pub use uri::{
    find_case_insensitive_file, normalize_book_path, path_is_inside_root, percent_decode,
    resolve_book_uri, split_href, UriResolution,
};
