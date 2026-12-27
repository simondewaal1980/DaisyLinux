mod support;

use daisy_core::catalog::{Catalog, SCHEMA_VERSION};
use daisy_core::cover_manager::{CoverLimits, CoverManager};
use daisy_core::import_service::ImportService;
use daisy_core::models::*;
use daisy_core::settings::*;
use daisy_core::{load_book_package, Settings};
use image::GenericImageView;
use std::cell::RefCell;
use std::fs;
use std::path::Path;
use std::rc::Rc;
use support::*;

fn sample_book(id: &str, hash: &str) -> Book {
    Book {
        id: id.to_string(),
        content_hash: hash.to_string(),
        title: "Titel één".to_string(),
        authors: vec!["Auteur A".to_string(), "Auteur B".to_string()],
        language: "nl".to_string(),
        publisher: "Uitgever".to_string(),
        narrator: "Stem".to_string(),
        date: "2026".to_string(),
        duration_seconds: 123.5,
        r#type: DtbType::AudioFullText,
        library_path: format!("/tmp/libraries/{}", id),
        ncc_rel_path: "ncc.html".to_string(),
        import_date: "2026-12-23T10:00:00Z".to_string(),
        cover_path: format!("/tmp/covers/{}.png", id),
        cover_source: "package".to_string(),
        original_cover_path: format!("/tmp/covers/{}.original.png", id),
        set_info: "1 van 2".to_string(),
        volume_label: "1 van 2".to_string(),
        is_partial: true,
        warnings: vec!["waarschuwing 1".to_string(), "waarschuwing 2".to_string()],
        extra_metadata: [("ncc:generator".to_string(), "test".to_string())]
            .into_iter()
            .collect(),
    }
}

#[test]
fn catalog_crud_progress_and_bookmarks() {
    let tmp = tempfile::tempdir().unwrap();
    let db_path = tmp.path().join("nested/data/catalog.sqlite");
    let mut cat = Catalog::new();
    cat.open(db_path.to_str().unwrap()).unwrap();
    assert!(cat.is_open());
    assert_eq!(cat.schema_version(), SCHEMA_VERSION);
    assert!(db_path.exists());

    let mut b = sample_book("book1", "hash1");
    cat.upsert_book(&b).unwrap();
    assert_eq!(cat.book_exists_by_hash("hash1"), Some("book1".to_string()));
    assert_eq!(cat.book_exists_by_hash("other"), None);
    let loaded = cat.book_by_id("book1").unwrap();
    assert_eq!(loaded.title, b.title);
    assert_eq!(loaded.authors, b.authors);
    assert_eq!(loaded.language, b.language);
    assert_eq!(loaded.duration_seconds, b.duration_seconds);
    assert_eq!(loaded.r#type, b.r#type);
    assert_eq!(loaded.library_path, b.library_path);
    assert_eq!(loaded.cover_source, b.cover_source);
    assert_eq!(loaded.original_cover_path, b.original_cover_path);
    assert!(loaded.is_partial);
    assert_eq!(loaded.warnings, b.warnings);
    assert_eq!(loaded.extra_metadata.get("ncc:generator").unwrap(), "test");
    assert!(cat.book_by_id("missing").is_none());

    b.title = "Nieuwe titel".to_string();
    b.cover_path = "/tmp/newcover.png".to_string();
    b.cover_source = "user".to_string();
    cat.upsert_book(&b).unwrap();
    cat.save_cover_info("book1", "/tmp/other.png", "google", "/tmp/orig.png")
        .unwrap();
    let loaded = cat.book_by_id("book1").unwrap();
    assert_eq!(loaded.title, "Nieuwe titel");
    assert_eq!(loaded.cover_path, "/tmp/other.png");
    assert_eq!(loaded.cover_source, "google");
    assert_eq!(loaded.original_cover_path, "/tmp/orig.png");
    assert!(cat.save_cover_info("nope", "a", "b", "c").is_err());

    let mut b2 = sample_book("book2", "hash2");
    b2.title = "Aaa tweede".to_string();
    cat.upsert_book(&b2).unwrap();
    assert_eq!(cat.all_books().len(), 2);
    assert_eq!(cat.all_books()[0].title, "Aaa tweede");

    let pos = PlaybackPosition::new(3, 1, 1.25);
    cat.save_progress("book1", &pos).unwrap();
    let got = cat.load_progress("book1").unwrap();
    assert_eq!(got.phrase_index, 3);
    assert_eq!(got.clip_index, 1);
    assert!((got.offset_seconds - 1.25).abs() < 1e-6);
    assert!(cat.load_progress("missing").is_none());
    cat.save_progress("book1", &PlaybackPosition::new(4, 0, 0.5))
        .unwrap();
    assert_eq!(cat.load_progress("book1").unwrap().phrase_index, 4);

    assert_eq!(BookmarkKind::Manual.as_str(), "manual");
    assert_eq!(BookmarkKind::Automatic.as_str(), "automatic");
    assert_eq!(
        BookmarkKind::from_str_lenient("automatic"),
        BookmarkKind::Automatic
    );
    assert_eq!(
        BookmarkKind::from_str_lenient("manual"),
        BookmarkKind::Manual
    );
    assert_eq!(
        BookmarkKind::from_str_lenient("iets anders"),
        BookmarkKind::Manual
    );

    let mut bm = Bookmark::default();
    bm.book_id = b.id.clone();
    bm.kind = BookmarkKind::Manual;
    bm.label = "Mijn bladwijzer".to_string();
    bm.position = PlaybackPosition::new(2, 0, 0.25);
    let bm_id = cat.add_bookmark(&bm).unwrap();
    assert!(bm_id > 0);
    assert!(!cat.bookmarks(&b.id)[0].is_automatic());
    let mut bm2 = bm.clone();
    bm2.label = "Tweede".to_string();
    bm2.position = PlaybackPosition::new(1, 0, 0.1);
    let bm2_id = cat.add_bookmark(&bm2).unwrap();
    assert!(bm2_id > 0);
    let auto_bm = Bookmark {
        book_id: b.id.clone(),
        kind: BookmarkKind::Automatic,
        label: "Afspelen — Passage 1 — 0:00".to_string(),
        position: PlaybackPosition::new(0, 0, 0.0),
        ..Default::default()
    };
    let auto_id = cat.add_bookmark(&auto_bm).unwrap();
    let marks = cat.bookmarks(&b.id);
    assert_eq!(marks.len(), 3);
    assert_eq!(marks[0].id, auto_id);
    assert_eq!(marks[0].kind, BookmarkKind::Automatic);
    assert!(marks[0].is_automatic());
    assert_eq!(marks[1].position.phrase_index, 1);
    assert_eq!(marks[1].kind, BookmarkKind::Manual);
    assert_eq!(marks[2].label, "Mijn bladwijzer");
    assert_eq!(marks[2].kind, BookmarkKind::Manual);
    cat.rename_bookmark(bm_id, "Hernoemd").unwrap();
    cat.remove_bookmark(bm2_id).unwrap();
    assert_eq!(cat.bookmarks(&b.id).len(), 2);
    cat.remove_bookmark(999999).unwrap();
    cat.close();
    assert!(!cat.is_open());

    let mut cat2 = Catalog::new();
    cat2.open(db_path.to_str().unwrap()).unwrap();
    assert!(cat2.book_by_id(&b.id).is_some());
    let persisted = cat2.bookmarks(&b.id);
    assert_eq!(persisted.len(), 2);
    assert_eq!(persisted[0].kind, BookmarkKind::Automatic);
    assert_eq!(persisted[1].kind, BookmarkKind::Manual);
    assert_eq!(persisted[1].label, "Hernoemd");
    assert!(cat2.load_progress(&b.id).is_some());
    cat2.remove_book(&b.id).unwrap();
    assert!(cat2.book_by_id(&b.id).is_none());
    assert!(cat2.bookmarks(&b.id).is_empty());
    assert!(cat2.load_progress(&b.id).is_none());
    assert_eq!(cat2.all_books().len(), 1);
}

#[test]
fn catalog_limits_automatic_bookmarks() {
    let tmp = tempfile::tempdir().unwrap();
    let mut cat = Catalog::new();
    cat.open(tmp.path().join("cat.sqlite").to_str().unwrap())
        .unwrap();
    let b = sample_book("limit1", "limit-hash");
    cat.upsert_book(&b).unwrap();
    let mut manual = Bookmark::default();
    manual.book_id = b.id.clone();
    manual.kind = BookmarkKind::Manual;
    manual.label = "Vast".to_string();
    manual.position = PlaybackPosition::new(0, 0, 0.0);
    manual.created = "2026-01-01T00:00:00Z".to_string();
    assert!(cat.add_bookmark(&manual).unwrap() > 0);
    for i in 0..7 {
        let bm = Bookmark {
            book_id: b.id.clone(),
            kind: BookmarkKind::Automatic,
            label: format!("Auto {}", i),
            position: PlaybackPosition::new(i + 1, 0, 0.0),
            created: format!("2026-01-01T00:00:{:02}Z", i + 1),
            ..Default::default()
        };
        assert!(cat.add_bookmark(&bm).unwrap() > 0);
    }
    let marks = cat.bookmarks(&b.id);
    let auto: Vec<&Bookmark> = marks.iter().filter(|m| m.is_automatic()).collect();
    assert_eq!(auto.len(), 5);
    assert!(marks
        .iter()
        .any(|m| m.kind == BookmarkKind::Manual && m.label == "Vast"));
    let auto_labels: Vec<&str> = auto.iter().map(|m| m.label.as_str()).collect();
    for i in 2..7 {
        assert!(auto_labels.contains(&format!("Auto {}", i).as_str()));
    }
    assert!(!auto_labels.contains(&"Auto 0"));
    assert!(!auto_labels.contains(&"Auto 1"));
}

fn create_v1_db(path: &Path) {
    let conn = rusqlite::Connection::open(path).unwrap();
    conn.execute_batch("
        CREATE TABLE books (id TEXT PRIMARY KEY, content_hash TEXT NOT NULL UNIQUE,
         title TEXT NOT NULL, authors TEXT NOT NULL DEFAULT '[]', language TEXT,
         publisher TEXT, narrator TEXT, date TEXT, duration_seconds REAL NOT NULL DEFAULT 0,
         dtb_type TEXT NOT NULL, library_path TEXT NOT NULL, ncc_rel_path TEXT,
         import_date TEXT, cover_path TEXT, set_info TEXT, volume_label TEXT);
        CREATE TABLE progress (book_id TEXT PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE,
         phrase_index INTEGER NOT NULL DEFAULT 0, clip_index INTEGER NOT NULL DEFAULT 0,
         offset_seconds REAL NOT NULL DEFAULT 0, updated_at TEXT);
        CREATE TABLE bookmarks (id INTEGER PRIMARY KEY AUTOINCREMENT,
         book_id TEXT NOT NULL REFERENCES books(id) ON DELETE CASCADE, label TEXT NOT NULL,
         phrase_index INTEGER NOT NULL DEFAULT 0, clip_index INTEGER NOT NULL DEFAULT 0,
         offset_seconds REAL NOT NULL DEFAULT 0, created_at TEXT);
        INSERT INTO books (id, content_hash, title, authors, duration_seconds, dtb_type, library_path)
         VALUES ('old1', 'oldhash', 'Oud boek', '[\"Oude Auteur\"]', 42.0, 'audioOnly', '/tmp/old1');
        INSERT INTO progress (book_id, phrase_index, clip_index, offset_seconds) VALUES ('old1', 7, 1, 2.5);
        INSERT INTO bookmarks (book_id, label, phrase_index) VALUES ('old1', 'Oud merkteken', 3);
        PRAGMA user_version = 1;
    ").unwrap();
}

#[test]
fn catalog_migrates_v1_database() {
    let tmp = tempfile::tempdir().unwrap();
    let db = tmp.path().join("v1.sqlite");
    create_v1_db(&db);
    let mut cat = Catalog::new();
    cat.open(db.to_str().unwrap()).unwrap();
    assert_eq!(cat.schema_version(), 3);
    let b = cat.book_by_id("old1").unwrap();
    assert_eq!(b.title, "Oud boek");
    assert_eq!(b.authors, vec!["Oude Auteur"]);
    assert_eq!(b.r#type, DtbType::AudioOnly);
    assert!(!b.is_partial);
    assert!(b.warnings.is_empty());
    assert!(b.cover_source.is_empty());
    assert!(b.original_cover_path.is_empty());
    assert!(b.extra_metadata.is_empty());
    let p = cat.load_progress("old1").unwrap();
    assert_eq!(p.phrase_index, 7);
    let marks = cat.bookmarks("old1");
    assert_eq!(marks.len(), 1);
    assert_eq!(marks[0].kind, BookmarkKind::Manual);
    assert_eq!(marks[0].label, "Oud merkteken");
    cat.save_cover_info("old1", "c.png", "user", "o.png")
        .unwrap();
    assert_eq!(cat.book_by_id("old1").unwrap().cover_source, "user");
    cat.upsert_book(&sample_book("new1", "newhash")).unwrap();
    cat.close();
    {
        let conn = rusqlite::Connection::open(&db).unwrap();
        conn.execute_batch("PRAGMA user_version = 99").unwrap();
    }
    let mut cat_newer = Catalog::new();
    let err = cat_newer.open(db.to_str().unwrap()).unwrap_err();
    assert!(err.to_lowercase().contains("nieuwere"));
}

#[test]
fn catalog_migrates_v2_database() {
    let tmp = tempfile::tempdir().unwrap();
    let db = tmp.path().join("v2.sqlite");
    {
        let conn = rusqlite::Connection::open(&db).unwrap();
        conn.execute_batch("
            CREATE TABLE books (id TEXT PRIMARY KEY, content_hash TEXT NOT NULL UNIQUE,
             title TEXT NOT NULL, authors TEXT NOT NULL DEFAULT '[]', language TEXT,
             publisher TEXT, narrator TEXT, date TEXT, duration_seconds REAL NOT NULL DEFAULT 0,
             dtb_type TEXT NOT NULL, library_path TEXT NOT NULL, ncc_rel_path TEXT,
             import_date TEXT, cover_path TEXT, set_info TEXT, volume_label TEXT,
             cover_source TEXT, original_cover_path TEXT,
             is_partial INTEGER NOT NULL DEFAULT 0, warnings TEXT NOT NULL DEFAULT '[]',
             extra_metadata TEXT NOT NULL DEFAULT '{}');
            CREATE TABLE progress (book_id TEXT PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE,
             phrase_index INTEGER NOT NULL DEFAULT 0, clip_index INTEGER NOT NULL DEFAULT 0,
             offset_seconds REAL NOT NULL DEFAULT 0, updated_at TEXT);
            CREATE TABLE bookmarks (id INTEGER PRIMARY KEY AUTOINCREMENT,
             book_id TEXT NOT NULL REFERENCES books(id) ON DELETE CASCADE, label TEXT NOT NULL,
             phrase_index INTEGER NOT NULL DEFAULT 0, clip_index INTEGER NOT NULL DEFAULT 0,
             offset_seconds REAL NOT NULL DEFAULT 0, created_at TEXT);
            CREATE INDEX idx_books_title ON books(title);
            CREATE INDEX idx_bookmarks_book ON bookmarks(book_id);
            INSERT INTO books (id, content_hash, title, authors, duration_seconds, dtb_type, library_path)
             VALUES ('v2book', 'v2hash', 'Versie 2 boek', '[]', 12.0, 'audioOnly', '/tmp/v2book');
            INSERT INTO bookmarks (book_id, label, phrase_index) VALUES ('v2book', 'Bestaand', 2);
            PRAGMA user_version = 2;
        ").unwrap();
    }
    let mut cat = Catalog::new();
    cat.open(db.to_str().unwrap()).unwrap();
    assert_eq!(cat.schema_version(), SCHEMA_VERSION);
    let marks = cat.bookmarks("v2book");
    assert_eq!(marks.len(), 1);
    assert_eq!(marks[0].kind, BookmarkKind::Manual);
    let auto = Bookmark {
        book_id: "v2book".to_string(),
        kind: BookmarkKind::Automatic,
        label: "Slaaptimer — Passage 3 — 0:10".to_string(),
        position: PlaybackPosition::new(2, 0, 10.0),
        ..Default::default()
    };
    assert!(cat.add_bookmark(&auto).unwrap() > 0);
    let marks = cat.bookmarks("v2book");
    assert_eq!(marks.len(), 2);
    assert_eq!(marks[1].kind, BookmarkKind::Automatic);
}

#[test]
fn settings_persistence_and_theme() {
    let tmp = tempfile::tempdir().unwrap();
    let ini = tmp.path().join("settings.ini");
    let ini_s = ini.to_str().unwrap();
    let theme = ReaderTheme {
        font_size: 26,
        line_height: 1.8,
        letter_spacing: 1.5,
        column_width: 640,
        text_color: "#222222".to_string(),
        background_color: "#ffffff".to_string(),
        high_contrast: false,
    };
    {
        let mut s = Settings::from_ini(ini_s);
        s.set_reader_theme(&theme);
        s.set_volume(0.65);
        s.set_muted(true);
        s.set_jump_seconds(300);
        s.set_library_view_mode("list");
        s.set_library_sort("author");
        s.set_last_book_id("book-xyz");
        s.set_follow_text(false);
        s.set_cover_search_notice_acknowledged(true);
        s.set_app_theme(AppTheme::Dark);
        s.sync();
    }
    {
        let s = Settings::from_ini(ini_s);
        assert_eq!(s.reader_theme(), theme);
        assert_eq!(s.app_theme(), AppTheme::Dark);
        assert_eq!(app_theme_to_string(AppTheme::Dark), "dark");
        assert_eq!(app_theme_from_string("light"), AppTheme::Light);
        assert_eq!(app_theme_from_string("onbekend"), AppTheme::System);
        assert_eq!(s.volume(), 0.65);
        assert!(s.muted());
        assert_eq!(s.jump_seconds(), 300);
        assert_eq!(s.library_view_mode(), "list");
        assert_eq!(s.library_sort(), "author");
        assert_eq!(s.last_book_id(), "book-xyz");
        assert!(!s.follow_text());
        assert!(s.cover_search_notice_acknowledged());
        assert_eq!(s.reader_theme().effective_text_color(), "#222222");
        let css = reader_theme_css(&s.reader_theme());
        assert!(css.contains("font-size: 26pt"));
        assert!(css.contains("line-height: 180%"));
        assert!(css.contains("#222222"));
    }
    {
        let mut s = Settings::from_ini(ini_s);
        let t = ReaderTheme {
            font_size: 500,
            line_height: 9.0,
            letter_spacing: 100.0,
            column_width: 99999,
            text_color: "not-a-color".to_string(),
            background_color: "#badbad".to_string(),
            high_contrast: true,
        };
        s.set_reader_theme(&t);
        s.set_jump_seconds(5);
        assert_eq!(s.jump_seconds(), 30);
        s.set_jump_seconds(999);
        assert_eq!(s.jump_seconds(), 300);
        let r = s.reader_theme();
        assert_eq!(r.font_size, 48);
        assert_eq!(r.line_height, 3.0);
        assert_eq!(r.letter_spacing, 6.0);
        assert_eq!(r.column_width, 2000);
        assert!(r.high_contrast);
        assert_eq!(r.effective_text_color(), "#ffffff");
        assert_eq!(r.effective_background_color(), "#000000");
        assert_eq!(r.effective_link_color(), "#ffff00");
        let css = reader_theme_css(&r);
        assert!(css.contains("#ffffff"));
        assert!(css.contains("#000000"));
        assert!(css.contains("#ffff00"));
        assert!(!Settings::app_data_dir().is_empty());
        assert!(!Settings::cache_dir().is_empty());
        s.set_app_theme(AppTheme::Light);
        assert_eq!(s.app_theme(), AppTheme::Light);
        s.set_app_theme(AppTheme::System);
        assert_eq!(s.app_theme(), AppTheme::System);
    }
}

#[test]
fn cover_detection_priorities() {
    let tmp = tempfile::tempdir().unwrap();
    let appdata = tmp.path().join("appdata");
    {
        let opts = SyntheticBookOptions {
            package_cover: true,
            title_document_cover: true,
            ..Default::default()
        };
        let root = tmp.path().join("book-both");
        write_synthetic_book(&root, &opts);
        let loaded = load_book_package(root.to_str().unwrap(), "", true);
        assert!(loaded.valid);
        let cm = CoverManager::new(appdata.to_str().unwrap());
        let pkg = cm.detect_package_cover(&loaded).unwrap();
        assert_eq!(pkg.source, "package");
        assert!(pkg.detail.contains("cover.png"));
        let img =
            daisy_core::cover_manager::validate_image_bytes(&pkg.data, &CoverLimits::default())
                .unwrap();
        assert_eq!(img.width(), 120);
        let title = cm.detect_title_document_cover(&loaded).unwrap();
        assert_eq!(title.source, "title");
        assert!(title.detail.contains("title.xhtml"));
        let overall = cm.detect_cover(&loaded).unwrap();
        assert_eq!(overall.source, "package");
    }
    {
        let opts = SyntheticBookOptions {
            title_document_cover: true,
            ..Default::default()
        };
        let root = tmp.path().join("book-title");
        write_synthetic_book(&root, &opts);
        let loaded = load_book_package(root.to_str().unwrap(), "", true);
        assert!(loaded.valid);
        let cm = CoverManager::new(appdata.to_str().unwrap());
        assert!(cm.detect_package_cover(&loaded).is_none());
        let overall = cm.detect_cover(&loaded).unwrap();
        assert_eq!(overall.source, "title");
        assert!(daisy_core::cover_manager::validate_image_bytes(
            &overall.data,
            &CoverLimits::default()
        )
        .is_ok());
    }
    {
        let opts = SyntheticBookOptions {
            r#type: DtbType::AudioOnly,
            ..Default::default()
        };
        let root = tmp.path().join("book-ncc-cover");
        write_synthetic_book(&root, &opts);
        write_file(
            &root.join("images/ncc_omslag.png"),
            &make_png_bytes(100, 120, 5),
        );
        let mut ncc = fs::read_to_string(root.join("ncc.html")).unwrap();
        ncc = ncc.replace(
            "</body>",
            "<p><img src=\"images/ncc_omslag.png\" alt=\"Omslag\"/></p></body>",
        );
        write_file(&root.join("ncc.html"), ncc.as_bytes());
        let loaded = load_book_package(root.to_str().unwrap(), "", true);
        assert!(loaded.valid);
        let cm = CoverManager::new(appdata.to_str().unwrap());
        let overall = cm.detect_cover(&loaded).unwrap();
        assert_eq!(overall.source, "title");
        assert!(overall.detail.contains("ncc.html"));
    }
    {
        let opts = SyntheticBookOptions {
            r#type: DtbType::AudioOnly,
            ..Default::default()
        };
        let root = tmp.path().join("book-plain");
        write_synthetic_book(&root, &opts);
        let mut loaded = load_book_package(root.to_str().unwrap(), "", true);
        assert!(loaded.valid);
        let cm = CoverManager::new(appdata.to_str().unwrap());
        assert!(cm.detect_cover(&loaded).is_none());
        loaded.book.id = "plain1".to_string();
        let saved = cm.apply_generated_cover(&loaded.book).unwrap();
        assert!(Path::new(&saved).exists());
        let img = daisy_core::cover_manager::load_validated_image(&saved, &CoverLimits::default())
            .unwrap();
        assert_eq!(img.dimensions(), (600, 600));
    }
    {
        let wav = support::make_pcm_wav(0.2, 440.0, 44100, 1);
        let opts = SyntheticBookOptions {
            r#type: DtbType::AudioOnly,
            ..Default::default()
        };
        let root = tmp.path().join("book-audio-cover");
        write_synthetic_book(&root, &opts);
        let wav_path = root.join("audio/wav1.wav");
        let cover = tmp.path().join("id3cover.png");
        let mp3 = tmp.path().join("embedded.mp3");
        write_file(&cover, &make_png_bytes(96, 96, 9));
        let status = std::process::Command::new("ffmpeg")
            .args(["-hide_banner", "-loglevel", "error", "-y", "-i"])
            .arg(&wav_path)
            .arg("-i")
            .arg(&cover)
            .args([
                "-map",
                "0:a",
                "-map",
                "1:v",
                "-c:a",
                "libmp3lame",
                "-b:a",
                "64k",
                "-c:v",
                "png",
                "-disposition:v",
                "attached_pic",
                "-id3v2_version",
                "3",
            ])
            .arg(&mp3)
            .status()
            .unwrap();
        assert!(status.success());
        assert!(fs::metadata(&mp3).unwrap().len() > 100);
        fs::remove_file(&wav_path).unwrap();
        fs::copy(&mp3, &wav_path).unwrap();
        let loaded = load_book_package(root.to_str().unwrap(), "", true);
        assert!(loaded.valid);
        let cm = CoverManager::new(appdata.to_str().unwrap());
        let embedded = cm
            .detect_embedded_audio_cover(&loaded)
            .expect("ID3 APIC cover should be detected");
        assert_eq!(embedded.source, "audio");
        let img = daisy_core::cover_manager::validate_image_bytes(
            &embedded.data,
            &CoverLimits::default(),
        )
        .unwrap();
        assert_eq!(img.dimensions(), (96, 96));
    }
}

#[test]
fn import_service_atomic_and_dedupe() {
    let tmp = tempfile::tempdir().unwrap();
    let appdata = tmp.path().join("appdata");
    let books_dir = tmp.path().join("library/books");
    let staging_dir = tmp.path().join("cache/staging");
    let catalog = Rc::new(RefCell::new(Catalog::new()));
    catalog
        .borrow_mut()
        .open(appdata.join("catalog.sqlite").to_str().unwrap())
        .unwrap();
    let covers = Rc::new(CoverManager::new(appdata.to_str().unwrap()));
    let svc = ImportService::new(
        catalog.clone(),
        covers.clone(),
        books_dir.to_str().unwrap(),
        staging_dir.to_str().unwrap(),
    );

    let opts = SyntheticBookOptions {
        title: "Importboek Eén".to_string(),
        package_cover: true,
        ..Default::default()
    };
    let src = tmp.path().join("src/import1");
    write_synthetic_book(&src, &opts);
    let zip1 = tmp.path().join("import1.zip");
    assert!(write_zip(
        &zip1,
        &collect_zip_entries(&src, "ImportboekEén"),
        true
    ));
    let r = svc.import_path(zip1.to_str().unwrap(), None);
    assert!(r.ok, "{}", r.error);
    assert!(!r.duplicate);
    assert_eq!(r.imported_book_ids.len(), 1);
    assert!(!r.book_id.is_empty());
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());
    let b = catalog.borrow().book_by_id(&r.book_id).unwrap();
    assert_eq!(b.title, "Importboek Eén");
    assert_eq!(b.r#type, DtbType::AudioFullText);
    assert!(b.library_path.starts_with(books_dir.to_str().unwrap()));
    assert!(Path::new(&b.library_path).join("ncc.html").exists());
    assert!(Path::new(&b.library_path)
        .join(".daisy/diagnostics.json")
        .exists());
    assert!(Path::new(&b.cover_path).exists());
    assert!(Path::new(&b.original_cover_path).exists());
    assert_eq!(b.cover_source, "package");
    let cover_img =
        daisy_core::cover_manager::load_validated_image(&b.cover_path, &CoverLimits::default())
            .unwrap();
    assert_eq!(cover_img.dimensions(), (600, 600));

    let r = svc.import_path(zip1.to_str().unwrap(), None);
    assert!(r.ok);
    assert!(r.duplicate);
    assert_eq!(catalog.borrow().all_books().len(), 1);
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());

    let opts2 = SyntheticBookOptions {
        title: "Importboek Eén".to_string(),
        r#type: DtbType::AudioOnly,
        ..Default::default()
    };
    let src2 = tmp.path().join("src/import2");
    write_synthetic_book(&src2, &opts2);
    let zip2 = tmp.path().join("import2.zip");
    assert!(write_zip(&zip2, &collect_zip_entries(&src2, ""), true));
    let r = svc.import_path(zip2.to_str().unwrap(), None);
    assert!(r.ok, "{}", r.error);
    assert!(!r.duplicate);
    assert_eq!(catalog.borrow().all_books().len(), 2);
    let b2 = catalog.borrow().book_by_id(&r.book_id).unwrap();
    assert_eq!(b2.title, "Importboek Eén");
    assert_eq!(b2.r#type, DtbType::AudioOnly);
    assert_eq!(b2.cover_source, "generated");
    assert!(b2.original_cover_path.is_empty());
    assert!(Path::new(&b2.cover_path).exists());
    assert!(b2.id != b.id);
}

#[test]
fn import_service_multibook_and_invalid() {
    let tmp = tempfile::tempdir().unwrap();
    let appdata = tmp.path().join("appdata");
    let books_dir = tmp.path().join("library/books");
    let staging_dir = tmp.path().join("cache/staging");
    let catalog = Rc::new(RefCell::new(Catalog::new()));
    catalog
        .borrow_mut()
        .open(appdata.join("catalog.sqlite").to_str().unwrap())
        .unwrap();
    let covers = Rc::new(CoverManager::new(appdata.to_str().unwrap()));
    let svc = ImportService::new(
        catalog.clone(),
        covers.clone(),
        books_dir.to_str().unwrap(),
        staging_dir.to_str().unwrap(),
    );

    let dir_a = tmp.path().join("src/a");
    let dir_b = tmp.path().join("src/b");
    write_synthetic_book(
        &dir_a,
        &SyntheticBookOptions {
            title: "Multi Een".to_string(),
            ..Default::default()
        },
    );
    write_synthetic_book(
        &dir_b,
        &SyntheticBookOptions {
            title: "Multi Twee".to_string(),
            r#type: DtbType::AudioOnly,
            ..Default::default()
        },
    );
    let multi_zip = tmp.path().join("multi.zip");
    let mut entries = collect_zip_entries(&dir_a, "A");
    entries.extend(collect_zip_entries(&dir_b, "B"));
    assert!(write_zip(&multi_zip, &entries, true));

    let no_choice = svc.import_path(multi_zip.to_str().unwrap(), None);
    assert!(!no_choice.ok);
    assert!(no_choice.needs_choice);
    assert_eq!(no_choice.candidate_titles.len(), 2);
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());

    let seen = Rc::new(RefCell::new(Vec::<String>::new()));
    let seen2 = seen.clone();
    let chooser: daisy_core::Chooser = Box::new(move |titles: &[String]| {
        *seen2.borrow_mut() = titles.to_vec();
        vec![1]
    });
    let chosen = svc.import_path(multi_zip.to_str().unwrap(), Some(&chooser));
    assert_eq!(seen.borrow().len(), 2);
    assert!(chosen.ok, "{}", chosen.error);
    assert_eq!(chosen.imported_book_ids.len(), 1);
    assert_eq!(catalog.borrow().all_books().len(), 1);
    assert_eq!(catalog.borrow().all_books()[0].title, "Multi Twee");
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());

    let cancel_chooser: daisy_core::Chooser = Box::new(|_| Vec::new());
    let cancelled = svc.import_path(multi_zip.to_str().unwrap(), Some(&cancel_chooser));
    assert!(!cancelled.ok);
    assert!(cancelled.cancelled);
    assert_eq!(catalog.borrow().all_books().len(), 1);
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());

    let epub_zip = tmp.path().join("book.epub");
    assert!(write_zip(
        &epub_zip,
        &[
            ZipSpec::file("mimetype", b"application/epub+zip".to_vec()),
            ZipSpec::file("META-INF/container.xml", b"<container/>".to_vec()),
        ],
        true
    ));
    let epub = svc.import_path(epub_zip.to_str().unwrap(), None);
    assert!(!epub.ok);
    assert!(epub.error.to_lowercase().contains("epub"));
    assert_eq!(catalog.borrow().all_books().len(), 1);
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());

    let bad_ncc_zip = tmp.path().join("badncc.zip");
    assert!(write_zip(&bad_ncc_zip, &[
        ZipSpec::file("ncc.html", b"<html><head><meta name=\"dc:title\" content=\"Geen DAISY\"></head><body></body></html>".to_vec()),
    ], true));
    let bad = svc.import_path(bad_ncc_zip.to_str().unwrap(), None);
    assert!(!bad.ok);
    assert!(!bad.error.is_empty());
    assert_eq!(catalog.borrow().all_books().len(), 1);
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());
    assert_eq!(fs::read_dir(&books_dir).unwrap().count(), 1);
}

#[test]
fn import_service_directory_and_remove() {
    let tmp = tempfile::tempdir().unwrap();
    let appdata = tmp.path().join("appdata");
    let books_dir = tmp.path().join("library/books");
    let staging_dir = tmp.path().join("cache/staging");
    let catalog = Rc::new(RefCell::new(Catalog::new()));
    catalog
        .borrow_mut()
        .open(appdata.join("catalog.sqlite").to_str().unwrap())
        .unwrap();
    let covers = Rc::new(CoverManager::new(appdata.to_str().unwrap()));
    let svc = ImportService::new(
        catalog.clone(),
        covers.clone(),
        books_dir.to_str().unwrap(),
        staging_dir.to_str().unwrap(),
    );

    let opts = SyntheticBookOptions {
        title: "Mapboek".to_string(),
        r#type: DtbType::AudioPartText,
        ..Default::default()
    };
    let source_dir = tmp.path().join("mounted/book");
    write_synthetic_book(&source_dir, &opts);
    let r = svc.import_path(source_dir.to_str().unwrap(), None);
    assert!(r.ok, "{}", r.error);
    assert!(!r.duplicate);
    let b = catalog.borrow().book_by_id(&r.book_id).unwrap();
    assert_eq!(b.title, "Mapboek");
    assert!(source_dir.join("ncc.html").exists());
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());
    catalog
        .borrow()
        .save_progress(&b.id, &PlaybackPosition::new(1, 0, 0.2))
        .unwrap();
    let mut bm = Bookmark::default();
    bm.book_id = b.id.clone();
    bm.label = "Merk".to_string();
    assert!(catalog.borrow().add_bookmark(&bm).unwrap() > 0);
    let book_dir = b.library_path.clone();
    let cover_path = b.cover_path.clone();
    let removed = svc.remove_book(&b);
    assert!(removed.ok, "{}", removed.error);
    assert!(!Path::new(&book_dir).exists());
    assert!(!Path::new(&cover_path).exists());
    assert!(catalog.borrow().book_by_id(&b.id).is_none());
    assert!(catalog.borrow().bookmarks(&b.id).is_empty());

    let other = tempfile::tempdir().unwrap();
    write_file(&other.path().join("keep.txt"), b"keep");
    let mut outside = sample_book("outside", "outsidehash");
    outside.library_path = other.path().to_string_lossy().to_string();
    catalog.borrow().upsert_book(&outside).unwrap();
    let refused = svc.remove_book(&outside);
    assert!(!refused.ok);
    assert!(refused.error.contains("buiten"));
    assert!(other.path().join("keep.txt").exists());
    assert!(catalog.borrow().book_by_id("outside").is_some());

    fs::create_dir_all(staging_dir.join("import-stale")).unwrap();
    write_file(&staging_dir.join("import-stale/partial"), b"x");
    assert_eq!(svc.cleanup_old_staging(), 1);
    assert!(!staging_dir.join("import-stale").exists());
}

#[test]
fn import_service_codec_diagnostics() {
    let tmp = tempfile::tempdir().unwrap();
    let appdata = tmp.path().join("appdata");
    let books_dir = tmp.path().join("library/books");
    let staging_dir = tmp.path().join("cache/staging");
    let catalog = Rc::new(RefCell::new(Catalog::new()));
    catalog
        .borrow_mut()
        .open(appdata.join("catalog.sqlite").to_str().unwrap())
        .unwrap();
    let covers = Rc::new(CoverManager::new(appdata.to_str().unwrap()));
    let svc = ImportService::new(
        catalog.clone(),
        covers.clone(),
        books_dir.to_str().unwrap(),
        staging_dir.to_str().unwrap(),
    );

    let opts = SyntheticBookOptions {
        title: "Sigtuna boek".to_string(),
        r#type: DtbType::AudioOnly,
        ..Default::default()
    };
    let src = tmp.path().join("src/book");
    write_synthetic_book(&src, &opts);
    write_file(
        &src.join("audio/wav1.wav"),
        b"RIFF1234WAVEfmt Sigtuna ADPCM2 data",
    );
    let zip = tmp.path().join("sigtuna.zip");
    assert!(write_zip(&zip, &collect_zip_entries(&src, ""), true));
    let r = svc.import_path(zip.to_str().unwrap(), None);
    assert!(r.ok, "{}", r.error);
    let book = catalog.borrow().book_by_id(&r.book_id).unwrap();
    assert!(
        book.warnings
            .iter()
            .any(|w| w.contains("Sigtuna") || w.contains("unsupported-codec")),
        "{:?}",
        book.warnings
    );
    let diag =
        fs::read_to_string(Path::new(&book.library_path).join(".daisy/diagnostics.json")).unwrap();
    assert!(diag.contains("unsupported-codec"));
    assert!(diag.contains("Sigtuna") || diag.contains("ADPCM2"));
}
