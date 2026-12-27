mod support;

use daisy_core::archive::{extract_zip, ArchiveLimits};
use daisy_core::cover_manager::*;
use daisy_core::html_lite::sanitize_book_xhtml;
use daisy_core::importer::stage_zip;
use daisy_core::models::*;
use daisy_core::ncc_parser::parse_ncc;
use daisy_core::smil_parser::parse_smil;
use daisy_core::{load_book_package, DownloadManager, TextIndex};
use image::{DynamicImage, GenericImageView, RgbImage};
use std::fs;
use std::path::Path;
use support::*;

fn patch_symlink_zip(path: &Path, entry: &str) {
    let mut data = fs::read(path).unwrap();
    let mut i = 0;
    while i + 46 <= data.len() {
        if &data[i..i + 4] == b"PK\x01\x02" {
            let name_len = u16::from_le_bytes([data[i + 28], data[i + 29]]) as usize;
            if i + 46 + name_len <= data.len()
                && &data[i + 46..i + 46 + name_len] == entry.as_bytes()
            {
                data[i + 5] = 3; // version made by: Unix
                let attrs = 0o120777u32 << 16;
                data[i + 38..i + 42].copy_from_slice(&attrs.to_le_bytes());
                break;
            }
        }
        i += 1;
    }
    fs::write(path, data).unwrap();
}

#[test]
fn zip_traversal_and_symlinks() {
    let tmp = tempfile::tempdir().unwrap();
    let outside = tmp.path().join("outside.txt");
    let bad_paths = [
        "../evil.txt",
        "/tmp/daisy-evil-absolute.txt",
        "a/../../evil.txt",
        "..\\evil.txt",
        "C:/evil.txt",
        "//evil.txt",
        "a/\x01/evil.txt",
    ];
    for bad in bad_paths {
        let z = tmp.path().join("bad.zip");
        assert!(write_zip(&z, &[ZipSpec::file(bad, b"evil".to_vec())], true));
        let dest = tmp.path().join("out");
        let _ = fs::remove_dir_all(&dest);
        fs::create_dir_all(&dest).unwrap();
        let r = extract_zip(
            z.to_str().unwrap(),
            dest.to_str().unwrap(),
            &ArchiveLimits::default(),
        );
        assert!(!r.ok, "{}", bad);
        assert!(!outside.exists());
        assert!(!tmp.path().join("evil.txt").exists());
        assert!(!dest.join("../evil.txt").exists());
    }
    let sym_zip = tmp.path().join("sym.zip");
    assert!(write_zip(
        &sym_zip,
        &[ZipSpec::file("link", b"/etc/passwd".to_vec())],
        true
    ));
    patch_symlink_zip(&sym_zip, "link");
    let sym_out = tmp.path().join("symout");
    fs::create_dir_all(&sym_out).unwrap();
    let sr = extract_zip(
        sym_zip.to_str().unwrap(),
        sym_out.to_str().unwrap(),
        &ArchiveLimits::default(),
    );
    assert!(!sr.ok);
    assert!(
        sr.error.to_lowercase().contains("symlink") || sr.error.to_lowercase().contains("hardlink")
    );
    assert!(!sym_out.join("link").exists());

    let good_zip = tmp.path().join("good.zip");
    assert!(write_zip(
        &good_zip,
        &[
            ZipSpec::dir("book/"),
            ZipSpec::file("book/ncc.html", b"<html></html>".to_vec()),
            ZipSpec::file("__MACOSX/._ncc.html", b"junk".to_vec()),
        ],
        true
    ));
    let good_out = tmp.path().join("goodout");
    fs::create_dir_all(&good_out).unwrap();
    let gr = extract_zip(
        good_zip.to_str().unwrap(),
        good_out.to_str().unwrap(),
        &ArchiveLimits::default(),
    );
    assert!(gr.ok, "{}", gr.error);
    assert_eq!(gr.entries, 3);
    assert!(good_out.join("book/ncc.html").exists());
}

#[test]
fn zip_limits_and_duplicates() {
    let tmp = tempfile::tempdir().unwrap();
    for names in [["a.txt", "a.txt"], ["A.txt", "a.txt"]] {
        let z = tmp.path().join("dup.zip");
        write_raw_zip(
            &z,
            &[
                (names[0], b"1", 0o100644 << 16),
                (names[1], b"2", 0o100644 << 16),
            ],
        );
        let out = tmp.path().join("dupout");
        let _ = fs::remove_dir_all(&out);
        fs::create_dir_all(&out).unwrap();
        let r = extract_zip(
            z.to_str().unwrap(),
            out.to_str().unwrap(),
            &ArchiveLimits::default(),
        );
        assert!(!r.ok);
        assert!(
            r.error.to_lowercase().contains("dubbele"),
            "err: {}",
            r.error
        );
    }
    {
        let mut entries = Vec::new();
        for i in 0..5 {
            entries.push(ZipSpec::file(&format!("f{}.txt", i), b"x".to_vec()));
        }
        let z = tmp.path().join("many.zip");
        assert!(write_zip(&z, &entries, true));
        let out = tmp.path().join("manyout");
        let _ = fs::remove_dir_all(&out);
        fs::create_dir_all(&out).unwrap();
        let lim = ArchiveLimits {
            max_entries: 3,
            ..Default::default()
        };
        let r = extract_zip(z.to_str().unwrap(), out.to_str().unwrap(), &lim);
        assert!(!r.ok);
        assert!(r.error.to_lowercase().contains("te veel"));
    }
    {
        let z = tmp.path().join("big.zip");
        assert!(write_zip(
            &z,
            &[ZipSpec::file("big.bin", vec![b'a'; 2000])],
            true
        ));
        let out = tmp.path().join("bigout");
        let _ = fs::remove_dir_all(&out);
        fs::create_dir_all(&out).unwrap();
        let lim = ArchiveLimits {
            max_entry_bytes: 1000,
            ..Default::default()
        };
        let r = extract_zip(z.to_str().unwrap(), out.to_str().unwrap(), &lim);
        assert!(!r.ok);
        assert!(r.error.to_lowercase().contains("te groot"));
        let lim2 = ArchiveLimits {
            max_total_bytes: 1500,
            ..Default::default()
        };
        let r2 = extract_zip(z.to_str().unwrap(), out.to_str().unwrap(), &lim2);
        assert!(!r2.ok);
        assert!(r2.error.to_lowercase().contains("limiet"));
        assert!(
            !out.join("big.bin").exists()
                || fs::metadata(out.join("big.bin")).unwrap().len() <= 1500
        );
    }
    {
        let bad = tmp.path().join("notzip.zip");
        write_file(&bad, b"this is not a zip");
        let sr = stage_zip(
            bad.to_str().unwrap(),
            tmp.path().join("stg").to_str().unwrap(),
            &ArchiveLimits::default(),
        );
        assert!(!sr.ok);
        assert!(!sr.error.is_empty());
    }
}

#[test]
fn zip_bomb_ratio() {
    let tmp = tempfile::tempdir().unwrap();
    let zeros = vec![0u8; 8 * 1024 * 1024];
    let z = tmp.path().join("bomb.zip");
    assert!(write_zip(
        &z,
        &[ZipSpec::file("zeros.bin", zeros.clone())],
        true
    ));
    assert!(fs::metadata(&z).unwrap().len() < 100 * 1024);
    let lim = ArchiveLimits {
        max_total_bytes: 64 * 1024 * 1024,
        max_compression_ratio: 20.0,
        ..Default::default()
    };
    let out = tmp.path().join("bombout");
    fs::create_dir_all(&out).unwrap();
    let r = extract_zip(z.to_str().unwrap(), out.to_str().unwrap(), &lim);
    assert!(!r.ok, "zip bomb compression ratio must be rejected");
    assert!(
        r.error.to_lowercase().contains("compressie") || r.error.to_lowercase().contains("limiet")
    );
    let out2 = tmp.path().join("bombout2");
    fs::create_dir_all(&out2).unwrap();
    let generous = ArchiveLimits {
        max_compression_ratio: 5000.0,
        ..Default::default()
    };
    let r2 = extract_zip(z.to_str().unwrap(), out2.to_str().unwrap(), &generous);
    assert!(r2.ok, "{}", r2.error);
    assert_eq!(
        fs::metadata(out2.join("zeros.bin")).unwrap().len(),
        zeros.len() as u64
    );
}

#[test]
fn xml_external_entities() {
    let tmp = tempfile::tempdir().unwrap();
    let secret = tmp.path().join("secret.txt");
    write_file(&secret, b"SUPERGEHEIM-12345");
    write_file(
        &tmp.path().join("audio/a.wav"),
        &make_pcm_wav(0.2, 440.0, 44100, 1),
    );
    let root = tmp.path().to_string_lossy().to_string();
    let xxe = format!("<?xml version=\"1.0\"?>\n<!DOCTYPE smil [<!ENTITY xxe SYSTEM \"file://{}\">]>\n<smil><body><par><text src=\"text/doc.xhtml#&xxe;\"/><audio src=\"audio/a.wav\" clip-begin=\"0s\" clip-end=\"0.1s\"/></par></body></smil>", secret.display());
    let sd = parse_smil(&xxe, &root, "evil.smil");
    for p in &sd.phrases {
        assert!(!p.local_id.contains("SUPERGEHEIM"));
        if let Some(t) = &p.text {
            assert!(!t.element_id.contains("SUPERGEHEIM"));
            assert!(!t.document.contains("SUPERGEHEIM"));
        }
    }
    let ncc = format!("<?xml version=\"1.0\"?>\n<!DOCTYPE html [<!ENTITY xxe SYSTEM \"file://{}\">]>\n<html><head><meta name=\"dc:title\" content=\"&xxe;\"><meta name=\"ncc:multimediaType\" content=\"audioOnly\"></head><body><h1><a href=\"a.smil#p1\">Hoofdstuk</a></h1></body></html>", secret.display());
    let nd = parse_ncc(&ncc, &root, "ncc.html");
    assert!(!nd.meta.title.contains("SUPERGEHEIM"));
    assert_eq!(nd.meta.r#type, DtbType::AudioOnly);

    let outside_wav = tmp.path().join("outside.wav");
    write_file(&outside_wav, &make_pcm_wav(0.2, 440.0, 44100, 1));
    let escaping = "<?xml version=\"1.0\"?><smil><body><par><audio src=\"../outside.wav\" clip-begin=\"0s\" clip-end=\"0.1s\"/></par></body></smil>";
    let ex = parse_smil(escaping, tmp.path().join("sub").to_str().unwrap(), "x.smil");
    assert_eq!(ex.phrases.len(), 1);
    assert!(!ex.phrases[0].clips[0].playable);
    assert!(!ex.diagnostics.is_empty());
}

#[test]
fn xhtml_sanitization() {
    let tmp = tempfile::tempdir().unwrap();
    fs::create_dir_all(tmp.path().join("text")).unwrap();
    fs::create_dir_all(tmp.path().join("images")).unwrap();
    write_file(
        &tmp.path().join("images/local.png"),
        &make_png_bytes(10, 10, 0),
    );
    write_file(
        &tmp.path().join("images/local.svg"),
        b"<svg xmlns=\"http://www.w3.org/2000/svg\"/>",
    );
    let evil = "<html><head><script>alert('x')</script><style>body{background:url(https://evil.example/x)}</style><link rel=\"stylesheet\" href=\"https://evil.example/x.css\"/><base href=\"https://evil.example/\"/><meta http-equiv=\"refresh\" content=\"0;url=https://evil.example/\"/></head><body onload=\"alert('body')\"><iframe src=\"https://evil.example/f\">frame</iframe><object data=\"https://evil.example/x.swf\">obj</object><embed src=\"https://evil.example/x.swf\"/><form action=\"https://evil.example/post\"><input name=\"x\"/><button>Verstuur</button></form><svg onload=\"alert(1)\"><script>alert(2)</script></svg><math><mtext>wiskunde</mtext></math><div id=\"box\" onclick=\"alert(1)\" style=\"background:url(https://evil.example/x)\">Veilige tekst</div><a id=\"ok\" href=\"#doel\">intern</a><a id=\"js\" href=\"javascript:alert(1)\">kwaad</a><a id=\"js2\" href=\"JaVa&#x09;ScRiPt:alert(1)\">kwaad2</a><a id=\"data\" href=\"data:text/html,&lt;script&gt;alert(1)&lt;/script&gt;\">kwaad3</a><a id=\"proto\" href=\"//evil.example/x\">proto</a><a id=\"file\" href=\"file:///etc/passwd\">file</a><a id=\"ext\" href=\"https://example.org/ok\">extern</a><a id=\"mail\" href=\"mailto:x@example.org\">mail</a><img src=\"https://evil.example/x.png\" onerror=\"alert(1)\" alt=\"extern\"/><img id=\"localimg\" src=\"../images/local.png\" alt=\"lokaal\"/><img src=\"../../etc/passwd\" alt=\"escape\"/><img src=\"../images/local.svg\" alt=\"svg\"/><img src=\"data:image/png;base64,AAAA\" alt=\"data\"/><p id=\"doel\" onmouseover=\"steal()\">Doel <b>tekst</b></p></body></html>";
    let root = tmp.path().to_string_lossy().to_string();
    let s = sanitize_book_xhtml(evil, &root, "text/doc.xhtml");
    let l = s.html.to_lowercase();
    for forbidden in [
        "<script",
        "alert(",
        "<style",
        "<link",
        "<base",
        "<meta",
        "<iframe",
        "<object",
        "<embed",
        "<form",
        "<input",
        "<button",
        "<svg",
        "<math",
        "onclick",
        "onerror",
        "onload",
        "onmouseover",
        "style=",
        "javascript:",
        "evil.example",
        "file:",
        "data:",
        "mailto:",
    ] {
        assert!(!l.contains(forbidden), "contains {}", forbidden);
    }
    assert!(l.contains("id=\"box\""));
    assert!(l.contains("veilige tekst"));
    assert!(l.contains("href=\"#doel\""));
    assert!(l.contains("href=\"https://example.org/ok\""));
    assert!(l.contains("src=\"images/local.png\""));
    assert!(!l.contains("local.svg"));
    assert!(l.contains("kwaad"));
    for id in ["box", "ok", "ext", "doel", "localimg"] {
        assert!(s.ids.contains(&id.to_string()), "{}", id);
    }
    for id in ["js", "js2", "data", "proto", "file"] {
        assert!(!s.ids.contains(&id.to_string()), "{}", id);
    }
    let mut idx = TextIndex::new();
    assert!(idx.add_document(&root, "text/doc.xhtml", evil));
    let prep = idx.document("text/doc.xhtml").unwrap();
    assert!(prep.ranges.contains_key("doel"));
    assert!(!prep.ranges.contains_key("js"));
    assert!(!prep.sanitized_html.contains("alert"));
}

#[test]
fn package_path_escapes() {
    let tmp = tempfile::tempdir().unwrap();
    let root = tmp.path().join("book");
    write_file(
        &tmp.path().join("outside.wav"),
        &make_pcm_wav(0.2, 440.0, 44100, 1),
    );
    write_file(
        &tmp.path().join("outside.xhtml"),
        b"<html><body><p id=\"t\">GEHEIM</p></body></html>",
    );
    write_file(
        &root.join("audio/a.wav"),
        &make_pcm_wav(0.3, 440.0, 44100, 1),
    );
    let ncc = "<html><head><meta name=\"dc:title\" content=\"Escape test\"><meta name=\"ncc:multimediaType\" content=\"audioFullText\"><meta name=\"ncc:format\" content=\"DAISY 2.02\"></head><body><h1><a href=\"../../outside.txt#x\">Buiten</a></h1><h1><a href=\"chapter.smil#p1\">Binnen</a></h1><h1><a href=\"chapter.smil#missing\">Onbekend</a></h1></body></html>";
    write_file(&root.join("ncc.html"), ncc.as_bytes());
    let smil = "<?xml version=\"1.0\"?><smil><body><seq><par id=\"p1\"><text src=\"../../outside.xhtml#t\"/><audio src=\"../outside.wav\" clip-begin=\"0s\" clip-end=\"0.2s\"/><audio src=\"audio/a.wav\" clip-begin=\"0s\" clip-end=\"0.2s\"/></par></seq></body></smil>";
    write_file(&root.join("chapter.smil"), smil.as_bytes());
    let mut loaded = load_book_package(root.to_str().unwrap(), "", true);
    assert!(loaded.valid, "{}", loaded.error);
    assert_eq!(loaded.timeline.phrases.len(), 1);
    let p = &loaded.timeline.phrases[0];
    assert!(p.text.is_none());
    assert_eq!(p.clips.len(), 2);
    assert!(!p.clips[0].playable);
    assert!(p.clips[1].playable);
    assert!(!loaded.nav_nodes[0].local);
    assert_eq!(loaded.nav_nodes[0].phrase_index, -1);
    assert!(loaded
        .diagnostics
        .iter()
        .any(|d| d.code == "unknown-smil-id"));
    assert!(loaded.diagnostics.iter().any(|d| d.code == "nav-nonlocal"));
    assert_eq!(loaded.nav_nodes[2].phrase_index, 0);
    for doc in loaded.text_index.document_paths() {
        assert!(!doc.contains("outside"));
    }
}

#[test]
fn image_validation() {
    let tmp = tempfile::tempdir().unwrap();
    let png = make_png_bytes(80, 60, 0);
    let jpg = make_jpeg_bytes(80, 60);
    let img = validate_image_bytes(&png, &CoverLimits::default()).unwrap();
    assert_eq!(img.dimensions(), (80, 60));
    let img = validate_image_bytes(&jpg, &CoverLimits::default()).unwrap();
    assert_eq!(img.dimensions(), (80, 60));
    {
        let mut raw = tempfile::tempdir().unwrap();
        let mut temp = RgbImage::from_pixel(50, 40, image::Rgb([10, 120, 80]));
        let p = raw.path().join("t.webp");
        let mut f = fs::File::create(&p).unwrap();
        let enc = image::codecs::webp::WebPEncoder::new_lossless(&mut f);
        enc.encode(temp.as_raw(), 50, 40, image::ExtendedColorType::Rgb8)
            .unwrap();
        drop(f);
        let webp = fs::read(&p).unwrap();
        let img = validate_image_bytes(&webp, &CoverLimits::default()).unwrap();
        assert_eq!(img.dimensions(), (50, 40));
    }
    let svg = b"<svg xmlns=\"http://www.w3.org/2000/svg\"><script>alert(1)</script></svg>";
    let mut err = String::new();
    assert!(validate_image_bytes(svg, &CoverLimits::default()).is_err());
    let bmp = [0x42, 0x4D];
    let mut bmp_data = bmp.to_vec();
    bmp_data.extend_from_slice(&[0u8; 64]);
    assert!(validate_image_bytes(&bmp_data, &CoverLimits::default()).is_err());
    assert!(validate_image_bytes(b"not an image", &CoverLimits::default()).is_err());
    assert!(validate_image_bytes(&[], &CoverLimits::default()).is_err());
    let svg_as_png = tmp.path().join("fake.png");
    write_file(&svg_as_png, svg);
    err = match load_validated_image(svg_as_png.to_str().unwrap(), &CoverLimits::default()) {
        Ok(_) => String::new(),
        Err(e) => e,
    };
    assert!(!err.is_empty());
    let bytes_limit = CoverLimits {
        max_bytes: 32,
        ..Default::default()
    };
    assert!(validate_image_bytes(&png, &bytes_limit).is_err());
    let pixel_limit = CoverLimits {
        max_pixels: 1000,
        ..Default::default()
    };
    assert!(validate_image_bytes(&png, &pixel_limit).is_err());
    let dim_limit = CoverLimits {
        max_dimension: 50,
        ..Default::default()
    };
    assert!(validate_image_bytes(&png, &dim_limit).is_err());

    let img = validate_image_bytes(&png, &CoverLimits::default()).unwrap();
    let clean = encode_png(&img);
    assert!(clean.starts_with(b"\x89PNG\r\n\x1a\n"));
    let clean_img = validate_image_bytes(&clean, &CoverLimits::default()).unwrap();
    let square = crop_square(&clean_img, 64);
    assert_eq!(square.dimensions(), (64, 64));
    let fallback = generate_fallback("Titel", &["Auteur".to_string()], 300);
    assert_eq!(fallback.dimensions(), (300, 300));
    assert!(validate_image_bytes(&encode_png(&fallback), &CoverLimits::default()).is_ok());

    let appdata = tmp.path().join("appdata");
    let covers = CoverManager::new(appdata.to_str().unwrap());
    let book = Book {
        id: "bookid123".to_string(),
        title: "Titel".to_string(),
        authors: vec!["Auteur".to_string()],
        ..Default::default()
    };
    let img = validate_image_bytes(&png, &CoverLimits::default()).unwrap();
    let saved = covers
        .apply_cover_image(&book, &img, "package", true)
        .unwrap();
    assert!(Path::new(&saved).exists());
    let orig = covers.original_cover_path_for(&book.id);
    assert!(Path::new(&orig).exists());
    let user_img = generate_fallback("Nieuw", &[], 200);
    let saved2 = covers
        .apply_cover_image(&book, &user_img, "user", false)
        .unwrap();
    assert_eq!(saved, saved2);
    assert!(Path::new(&orig).exists());
    fs::remove_file(&saved).unwrap();
    let restored = covers.restore_original_cover(&book).unwrap();
    assert!(Path::new(&restored).exists());
    assert!(covers.remove_covers(&book.id));
    assert!(!Path::new(&saved).exists());
    assert!(!Path::new(&orig).exists());
}

#[test]
fn download_file_names() {
    assert_eq!(
        DownloadManager::sanitize_file_name("../../etc/passwd"),
        "passwd"
    );
    assert_eq!(
        DownloadManager::sanitize_file_name("..\\..\\evil.zip"),
        "evil.zip"
    );
    assert_eq!(DownloadManager::sanitize_file_name("/"), "download");
    assert_eq!(DownloadManager::sanitize_file_name(""), "download");
    assert_eq!(DownloadManager::sanitize_file_name("."), "download");
    assert_eq!(DownloadManager::sanitize_file_name(".."), "download");
    assert_eq!(DownloadManager::sanitize_file_name("a/b/c.zip"), "c.zip");
    assert_eq!(
        DownloadManager::sanitize_file_name("con\x01trol\r\n.txt"),
        "control.txt"
    );
    assert_eq!(
        DownloadManager::sanitize_file_name("<script>.png"),
        "_script_.png"
    );
    assert_eq!(
        DownloadManager::sanitize_file_name("...verborgen..."),
        "verborgen"
    );
    let long_name = format!("{}.zip", "a".repeat(300));
    let safe = DownloadManager::sanitize_file_name(&long_name);
    assert!(safe.chars().count() <= 120);
    assert!(safe.ends_with(".zip"));
    for bad in ["../x", "a/b", "a\\b", "x\x01y", " . ", "..."] {
        let s = DownloadManager::sanitize_file_name(bad);
        assert!(!s.contains('/'));
        assert!(!s.contains('\\'));
        assert!(!s.starts_with('.'));
        assert!(!s.is_empty());
    }
}
