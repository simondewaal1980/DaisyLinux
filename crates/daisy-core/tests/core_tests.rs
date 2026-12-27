mod support;

use daisy_core::archive::ArchiveLimits;
use daisy_core::clock::{format_clock, parse_clock_value};
use daisy_core::encoding::{decode_ncc_bytes, decode_text_bytes, detect_encoding, TextEncoding};
use daisy_core::html_lite::tokenize;
use daisy_core::importer::{remove_staging, stage_directory, stage_zip, PackageStager};
use daisy_core::models::*;
use daisy_core::natural_sort::{natural_less, natural_sort};
use daisy_core::ncc_parser::{load_ncc_file, parse_ncc};
use daisy_core::package_resolver::analyze_package_directory;
use daisy_core::planner::*;
use daisy_core::smil_parser::{parse_master_smil_refs, parse_smil};
use daisy_core::text_index::text_range_slice;
use daisy_core::uri::*;
use daisy_core::{load_book_package, render_reader_html, TextIndex};
use std::path::Path;
use support::*;

#[test]
fn clock_parser() {
    assert!((parse_clock_value("npt=12.345s").unwrap() - 12.345).abs() < 1e-9);
    assert_eq!(parse_clock_value("npt=1:02:03").unwrap(), 3723.0);
    assert_eq!(parse_clock_value("01:02:03.500").unwrap(), 3723.5);
    assert_eq!(parse_clock_value("02:03").unwrap(), 123.0);
    assert_eq!(parse_clock_value("15").unwrap(), 15.0);
    assert_eq!(parse_clock_value("250ms").unwrap(), 0.25);
    assert_eq!(parse_clock_value("2min").unwrap(), 120.0);
    assert_eq!(parse_clock_value("1.5").unwrap(), 1.5);
    assert_eq!(parse_clock_value("npt=0s").unwrap(), 0.0);
    assert!(parse_clock_value("abc").is_err());
    assert!(parse_clock_value("-1s").is_err());
    assert!(parse_clock_value("").is_err());
    assert!(parse_clock_value("1:99:00").is_err());
    assert!(parse_clock_value("1:2:3:4").is_err());
    assert!(parse_clock_value("10parsec").is_err());
    assert!(parse_clock_value("99999999999999999999").is_err());
    assert!(parse_clock_value("99999999999999h").is_err());
    assert!(parse_clock_value("1:00:00:00").is_err());
    assert_eq!(format_clock(3723.0, false), "1:02:03");
    assert_eq!(format_clock(125.0, false), "2:05");
    assert_eq!(format_clock(f64::INFINITY, false), "0:00");
    assert_eq!(format_clock(-5.0, false), "0:00");
}

#[test]
fn planner_heading_levels() {
    let mut nav: Vec<NavNode> = Vec::new();
    let mut add_nav =
        |id: i32, kind: NavKind, heading_level: i32, level: i32, phrase: i32, parent: i32| {
            let mut n = NavNode::default();
            n.id = id;
            n.kind = kind;
            n.heading_level = heading_level;
            n.level = level;
            n.phrase_index = phrase;
            n.parent = parent;
            n.local = true;
            n.label = format!("Kop {}", id);
            if parent >= 0 {
                nav[parent as usize].children.push(id);
            }
            nav.push(n);
        };
    add_nav(0, NavKind::Heading, 1, 1, 0, -1);
    add_nav(1, NavKind::Heading, 2, 2, 1, 0);
    add_nav(2, NavKind::Heading, 3, 3, 2, 1);
    add_nav(3, NavKind::Heading, 2, 2, 3, 0);
    add_nav(4, NavKind::Heading, 1, 1, 5, -1);
    add_nav(5, NavKind::Page, 0, 1, 4, -1);
    assert_eq!(next_heading_phrase(&nav, 1, 1, false), 2);
    assert_eq!(next_heading_phrase(&nav, 1, 1, true), 3);
    assert_eq!(next_heading_phrase(&nav, 2, 1, true), 3);
    assert_eq!(next_heading_phrase(&nav, 3, 1, true), 5);
    assert_eq!(next_heading_phrase(&nav, 2, -1, true), 1);
    assert_eq!(next_heading_phrase(&nav, 5, -1, true), 0);
    assert_eq!(current_heading(&nav, 2).level, 3);
    assert_eq!(current_heading(&nav, 4).level, 2);
    assert_eq!(next_page_phrase(&nav, 0, 1), 4);
    assert_eq!(next_page_phrase(&nav, 4, 1), -1);
    assert_eq!(next_page_phrase(&nav, 5, -1), 4);
}

#[test]
fn natural_sort_order() {
    let mut l = vec![
        "chapter10.smil",
        "chapter2.smil",
        "Chapter1.smil",
        "chapter02.smil",
    ];
    natural_sort(&mut l);
    assert_eq!(l[0], "Chapter1.smil");
    assert_eq!(l[1], "chapter2.smil");
    assert!(natural_less("a2", "a10"));
    assert!(!natural_less("a10", "a2"));
}

#[test]
fn encoding_detection() {
    assert_eq!(
        detect_encoding(b"\xEF\xBB\xBFhello", ""),
        TextEncoding::Utf8
    );
    assert_eq!(
        detect_encoding(b"<html><head><meta charset=\"iso-8859-1\"></head>", ""),
        TextEncoding::Iso88591
    );
    assert_eq!(detect_encoding(b"<html><head><meta http-equiv=\"Content-Type\" content=\"text/html; charset=windows-1252\"></head>", ""), TextEncoding::Windows1252);
    let mut win = b"<html><head><meta name=\"ncc:charset\" content=\"windows-1252\"></head><body>\x80</body></html>".to_vec();
    win.extend_from_slice(&[]);
    let mut used = TextEncoding::Utf8;
    let decoded = decode_text_bytes(&win, Some(&mut used), "");
    assert_eq!(used, TextEncoding::Windows1252);
    assert!(decoded.contains('\u{20AC}'));
    let old = b"<html><body>caf\xE9 \x93quote\x94</body></html>";
    assert_eq!(detect_encoding(old, ""), TextEncoding::Windows1252);
    let old_decoded = decode_text_bytes(old, Some(&mut used), "");
    assert_eq!(used, TextEncoding::Windows1252);
    assert!(old_decoded.contains("café"));
    assert!(old_decoded.contains('\u{201C}') && old_decoded.contains('\u{201D}'));
    let latin = decode_text_bytes(b"<meta charset=\"iso-8859-1\">caf\xe9", Some(&mut used), "");
    assert_eq!(used, TextEncoding::Iso88591);
    assert!(latin.contains("café"));
    let xml = decode_text_bytes(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?><x>é</x>".as_bytes(),
        Some(&mut used),
        "",
    );
    assert_eq!(used, TextEncoding::Utf8);
    assert!(xml.contains('é'));
}

#[test]
fn uri_resolution() {
    let tmp = tempfile::tempdir().unwrap();
    let root = tmp.path().to_string_lossy().to_string();
    write_file(&tmp.path().join("Text/Chapter 1.xhtml"), b"<html/>");
    write_file(&tmp.path().join("smil/chapter1.smil"), b"<smil/>");
    write_file(&tmp.path().join("audio/wav1.wav"), b"RIFF");
    write_file(&tmp.path().join("rootfile.txt"), b"x");
    let mut r = resolve_book_uri(
        &root,
        "smil/chapter1.smil",
        "../text/chapter%201.xhtml?x=1#frag%201",
        true,
    );
    assert!(r.ok, "{}", r.error);
    assert!(r.exists);
    assert_eq!(r.rel_path, "Text/Chapter 1.xhtml");
    assert_eq!(r.fragment, "frag 1");
    r = resolve_book_uri(&root, "text/chapter 1.xhtml", "..\\audio\\WAV1.WAV", true);
    assert!(r.ok && r.exists);
    assert_eq!(r.rel_path, "audio/wav1.wav");
    r = resolve_book_uri(&root, "smil/chapter1.smil", "./../rootfile.txt", true);
    assert!(r.ok && r.exists);
    assert_eq!(r.rel_path, "rootfile.txt");
    r = resolve_book_uri(&root, "smil/chapter1.smil", "chapter1.smil", true);
    assert!(r.ok && r.exists);
    assert_eq!(r.rel_path, "smil/chapter1.smil");
    r = resolve_book_uri(&root, "smil/chapter1.smil", "../../etc/passwd", true);
    assert!(!r.ok && r.escaped_root);
    r = resolve_book_uri(&root, "smil/chapter1.smil", "%2e%2e/%2e%2e/secret", true);
    assert!(!r.ok && r.escaped_root);
    r = resolve_book_uri(&root, "ncc.html", "https://example.org/x", true);
    assert!(!r.ok && r.external);
    r = resolve_book_uri(&root, "ncc.html", "javascript:alert(1)", true);
    assert!(!r.ok && r.external);
    r = resolve_book_uri(&root, "smil/chapter1.smil", "/rootfile.txt", true);
    assert!(r.ok && r.exists);
    assert_eq!(r.rel_path, "rootfile.txt");
    r = resolve_book_uri(
        &root,
        "smil/chapter1.smil",
        "../TEXT/chapter 1.XHTML#a",
        true,
    );
    assert!(r.ok && r.exists);
    assert_eq!(r.rel_path, "Text/Chapter 1.xhtml");
    assert!(!resolve_book_uri(&root, "ncc.html", "missing.html", false).exists);
    assert!(resolve_book_uri(&root, "ncc.html", "missing.html", false).ok);
}

#[test]
fn ncc_parser_legacy_and_tolerant() {
    let tmp = tempfile::tempdir().unwrap();
    let root = tmp.path().to_string_lossy().to_string();
    let html = "<html><head>\
        <meta name=dc:title content=\"Oud Boek &amp; Meer\">\
        <meta name='dc:creator' content='Auteur Een'>\
        <meta name=\"dc:creator\" content=\"Auteur Twee\">\
        <meta name=\"ncc:totaltime\" content=\"1:02:03\">\
        <meta name=\"ncc:format\" content=\"audioFullText\">\
        <meta name=\"ncc:page-front\" content=\"1\">\
        <meta name=\"ncc:setInfo\" content=\"1 van 2\">\
        <meta name=\"ncc:charset\" content=\"windows-1252\">\
        <link rel=stylesheet href=missing.css>\
        </head><body>\
        <h1 class=chapter><a id=\"h1id\" href=\"b.smil#p1\">Hoofdstuk 1</h1>\
        <span class=\"page-normal\" id=\"page_1\">1</span>\
        <h2 class=\"footnote\"><a rel=\"2 van 5\" href=\"../volume2/ncc.html#vol\">Deel 2</a></h2>\
        <li>niet gesloten</body>";
    let d = parse_ncc(html, &root, "ncc.html");
    assert_eq!(d.meta.title, "Oud Boek & Meer");
    assert_eq!(d.meta.authors, vec!["Auteur Een", "Auteur Twee"]);
    assert_eq!(d.meta.total_time_seconds, 3723.0);
    assert_eq!(d.meta.r#type, DtbType::AudioFullText);
    assert_eq!(d.meta.page_front, "1");
    assert_eq!(d.meta.set_info, "1 van 2");
    assert!(d.is_daisy202);
    assert_eq!(d.nav_nodes.len(), 3);
    assert_eq!(d.nav_nodes[0].label, "Hoofdstuk 1");
    assert_eq!(d.nav_nodes[0].heading_level, 1);
    assert_eq!(d.nav_nodes[0].classes, vec!["chapter"]);
    assert_eq!(d.nav_nodes[0].target_file, "b.smil");
    assert_eq!(d.nav_nodes[0].target_fragment, "p1");
    assert_eq!(d.nav_nodes[0].ncc_element_id, "h1id");
    assert!(d.nav_nodes[1].is_page());
    assert_eq!(d.nav_nodes[1].label, "1");
    assert_eq!(d.nav_nodes[1].parent, 0);
    assert!(d.nav_nodes[2].is_special());
    assert!(!d.nav_nodes[2].local);
    assert!(d.nav_nodes[2].volume_label.contains("2 van 5"));
    assert!(!d.non_local_volumes.is_empty());
    let d3 = parse_ncc("<html><head><meta name=\"dc:format\" content=\"DAISY 3.0\"><meta name=\"ncc:multimediaType\" content=\"audioFullText\"></head></html>", &root, "ncc.html");
    assert!(d3.looks_like_daisy3);
    assert!(!d3.diagnostics.is_empty());
}

#[test]
fn ncc_navigation_hierarchy() {
    let tmp = tempfile::tempdir().unwrap();
    let root = tmp.path();
    write_synthetic_book(root, &SyntheticBookOptions::default());
    let ncc = load_ncc_file(
        root.join("ncc.html").to_str().unwrap(),
        root.to_str().unwrap(),
        "ncc.html",
    )
    .0;
    assert_eq!(ncc.meta.title, "Synthetisch DAISY-boek");
    assert_eq!(ncc.meta.authors, vec!["Testauteur"]);
    assert_eq!(ncc.meta.r#type, DtbType::AudioFullText);
    assert_eq!(ncc.meta.total_time_seconds, 2.0);
    assert_eq!(ncc.nav_nodes.len(), 7);
    assert_eq!(ncc.nav_nodes[0].label, "Hoofdstuk 1");
    assert_eq!(ncc.nav_nodes[0].level, 1);
    assert_eq!(ncc.nav_nodes[0].parent, -1);
    assert_eq!(ncc.nav_nodes[0].children, vec![1, 2]);
    assert_eq!(ncc.nav_nodes[1].kind, NavKind::Page);
    assert_eq!(ncc.nav_nodes[1].parent, 0);
    assert_eq!(ncc.nav_nodes[1].level, 2);
    assert_eq!(ncc.nav_nodes[1].label, "1");
    assert_eq!(ncc.nav_nodes[1].target_file, "smil/chapter1.smil");
    assert_eq!(ncc.nav_nodes[2].label, "Sectie 1.1");
    assert_eq!(ncc.nav_nodes[2].parent, 0);
    assert_eq!(ncc.nav_nodes[2].level, 2);
    assert_eq!(ncc.nav_nodes[3].kind, NavKind::Page);
    assert_eq!(ncc.nav_nodes[3].parent, 2);
    assert_eq!(ncc.nav_nodes[4].label, "Hoofdstuk 2");
    assert_eq!(ncc.nav_nodes[4].parent, -1);
    assert_eq!(ncc.nav_nodes[5].kind, NavKind::Special);
    assert_eq!(ncc.nav_nodes[5].parent, 4);
    assert_eq!(ncc.nav_nodes[5].classes, vec!["footnote"]);
    assert_eq!(ncc.nav_nodes[6].kind, NavKind::Special);
    assert_eq!(ncc.nav_nodes[6].classes, vec!["sidebar"]);
    let labels: Vec<&str> = ncc.nav_nodes.iter().map(|n| n.label.as_str()).collect();
    assert_eq!(
        labels,
        vec![
            "Hoofdstuk 1",
            "1",
            "Sectie 1.1",
            "2",
            "Hoofdstuk 2",
            "Voetnoot",
            "Zijbalk"
        ]
    );
}

#[test]
fn smil_parser_works() {
    let tmp = tempfile::tempdir().unwrap();
    let root = tmp.path().to_string_lossy().to_string();
    write_file(
        &tmp.path().join("audio/a.wav"),
        &make_pcm_wav(0.5, 440.0, 44100, 1),
    );
    write_file(
        &tmp.path().join("text/doc.xhtml"),
        b"<html><body><p id=\"x\">x</p></body></html>",
    );
    let xml = "<?xml version=\"1.0\"?><!DOCTYPE smil PUBLIC \"-//W3C//DTD SMIL 2.0//EN\" \"http://example.org/smil.dtd\"><smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\"><body><seq id=\"s1\"><par id=\"par1\"><text id=\"txt1\" src=\"../text/doc.xhtml#x\"/><audio id=\"a1\" src=\"../audio/a.wav\" clip-begin=\"npt=0.100s\" clip-end=\"0.300s\"/><audio id=\"a2\" src=\"../audio/a.wav\" clip-begin=\"0s\"/></par><par id=\"par2\"><text src=\"../text/doc.xhtml#missing\"/></par></seq><audio id=\"solo\" src=\"../audio/a.wav\" clip-begin=\"0.2s\" clip-end=\"0.4s\"/><audio src=\"../audio/nope.wav\" clip-begin=\"bogus\" clip-end=\"0.5s\"/></body></smil>";
    let sd = parse_smil(xml, &root, "smil/test.smil");
    assert_eq!(sd.smil_rel_path, "smil/test.smil");
    assert_eq!(sd.phrases.len(), 4);
    assert_eq!(sd.phrases[0].clips.len(), 2);
    assert_eq!(sd.phrases[0].clips[0].begin, 0.1);
    assert_eq!(sd.phrases[0].clips[0].end, Some(0.3));
    assert!(sd.phrases[0].clips[0].playable);
    assert!(sd.phrases[0].clips[1].end.is_none());
    assert!(sd.phrases[0].text.is_some());
    assert_eq!(
        sd.phrases[0].text.as_ref().unwrap().document,
        "text/doc.xhtml"
    );
    assert_eq!(sd.phrases[0].text.as_ref().unwrap().element_id, "x");
    for id in ["par1", "txt1", "a1", "a2", "s1"] {
        assert_eq!(sd.id_to_phrase.get(id), Some(&0), "id {}", id);
    }
    assert_eq!(sd.phrases[1].clips.len(), 0);
    assert!(sd.phrases[1].text.is_some());
    assert_eq!(sd.phrases[1].text.as_ref().unwrap().element_id, "missing");
    assert_eq!(sd.phrases[2].clips.len(), 1);
    assert!(sd.phrases[2].text.is_none());
    assert_eq!(sd.id_to_phrase.get("solo"), Some(&2));
    assert_eq!(sd.phrases[3].clips.len(), 1);
    assert!(!sd.phrases[3].clips[0].playable);
    assert!(!sd.diagnostics.is_empty());
    assert!(sd
        .diagnostics
        .iter()
        .any(|d| d.code == "invalid-clip-begin"));
    assert!(sd.diagnostics.iter().any(|d| d.code == "missing-audio"));

    write_file(&tmp.path().join("secret.txt"), b"GEHEIM");
    let xxe = format!("<?xml version=\"1.0\"?><!DOCTYPE smil [<!ENTITY xxe SYSTEM \"file://{}/secret.txt\">]><smil><body><par><text src=\"text/doc.xhtml#&xxe;\"/></par></body></smil>", root);
    let evil = parse_smil(&xxe, &root, "evil.smil");
    for p in &evil.phrases {
        if let Some(t) = &p.text {
            assert!(!t.element_id.contains("GEHEIM"));
        }
    }
}

#[test]
fn fixtures_all_six_types() {
    for ty in [
        DtbType::AudioOnly,
        DtbType::AudioNcc,
        DtbType::AudioPartText,
        DtbType::AudioFullText,
        DtbType::TextPartAudio,
        DtbType::TextNcc,
    ] {
        let tmp = tempfile::tempdir().unwrap();
        let opts = SyntheticBookOptions {
            r#type: ty,
            ..Default::default()
        };
        write_synthetic_book(tmp.path(), &opts);
        let mut loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
        assert!(loaded.valid, "{}: {}", ty.as_str(), loaded.error);
        assert_eq!(loaded.book.r#type, ty);
        assert_eq!(loaded.book.title, "Synthetisch DAISY-boek");
        assert_eq!(loaded.book.authors, vec!["Testauteur"]);
        assert_eq!(loaded.book.language, "nl");
        assert_eq!(loaded.book.publisher, "Uitgeverij Test");
        assert_eq!(loaded.book.narrator, "Teststem");
        assert_eq!(loaded.book.duration_seconds, 2.0);
        assert!(!loaded.book.content_hash.is_empty());
        assert_eq!(loaded.timeline.phrases.len(), 4);
        assert_eq!(loaded.nav_nodes.len(), 7);
        for n in &loaded.nav_nodes {
            assert!(n.phrase_index >= 0, "{}", n.label);
        }
        assert_eq!(loaded.nav_nodes[0].phrase_index, 0);
        assert_eq!(loaded.nav_nodes[2].phrase_index, 1);
        assert_eq!(loaded.nav_nodes[4].phrase_index, 2);
        assert_eq!(loaded.nav_nodes[5].phrase_index, 3);
        match ty {
            DtbType::AudioOnly => {
                assert!(loaded.phrases()[0].has_audio() && !loaded.phrases()[0].has_text());
                assert_eq!(loaded.phrases()[0].clips.len(), 2);
                for p in loaded.phrases() {
                    assert!(p.has_audio() && !p.has_text());
                }
                assert_eq!(loaded.text_index.document_count(), 0);
            }
            DtbType::AudioNcc => {
                assert_eq!(loaded.text_index.document_count(), 1);
                for p in loaded.phrases() {
                    assert!(p.has_audio() && p.has_text());
                    assert_eq!(p.text.as_ref().unwrap().document, "ncc.html");
                }
            }
            DtbType::AudioPartText => {
                assert!(loaded.phrases()[0].has_text() && loaded.phrases()[1].has_text());
                assert!(!loaded.phrases()[2].has_text() && !loaded.phrases()[3].has_text());
                for p in loaded.phrases() {
                    assert!(p.has_audio());
                }
                assert_eq!(loaded.text_index.document_count(), 1);
            }
            DtbType::AudioFullText => {
                for p in loaded.phrases() {
                    assert!(p.has_audio() && p.has_text());
                }
                assert_eq!(loaded.phrases()[3].text.as_ref().unwrap().element_id, "fn1");
                assert_eq!(loaded.text_index.document_count(), 2);
            }
            DtbType::TextPartAudio => {
                assert!(loaded.phrases()[0].has_audio());
                assert!(loaded.phrases()[1].has_audio());
                assert!(!loaded.phrases()[2].has_audio() && loaded.phrases()[2].has_text());
                assert!(!loaded.phrases()[3].has_audio() && loaded.phrases()[3].has_text());
                assert_eq!(loaded.text_index.document_count(), 2);
            }
            DtbType::TextNcc => {
                for p in loaded.phrases() {
                    assert!(!p.has_audio() && p.has_text());
                    assert_eq!(p.text.as_ref().unwrap().document, "ncc.html");
                }
                assert_eq!(loaded.text_index.document_count(), 1);
            }
            _ => {}
        }
        if ty.has_audio() && ty != DtbType::TextPartAudio {
            assert_eq!(first_playable_phrase(loaded.phrases()), 0);
            assert_eq!(next_playable_phrase(loaded.phrases(), 0, 1), 1);
        }
        if ty == DtbType::TextPartAudio {
            assert_eq!(first_playable_phrase(loaded.phrases()), 0);
            assert_eq!(next_playable_phrase(loaded.phrases(), 1, 1), -1);
            assert_eq!(first_navigable_phrase(loaded.phrases()), 0);
        }
        if ty == DtbType::TextNcc {
            assert_eq!(first_playable_phrase(loaded.phrases()), -1);
        }
        assert_eq!(next_heading_phrase(&loaded.nav_nodes, 0, 1, false), 1);
        assert_eq!(next_heading_phrase(&loaded.nav_nodes, 1, 1, false), 2);
        assert_eq!(next_page_phrase(&loaded.nav_nodes, 0, 1), 1);
        assert_eq!(next_page_phrase(&loaded.nav_nodes, 1, 1), -1);
        assert_eq!(next_page_phrase(&loaded.nav_nodes, 3, -1), 1);
    }
}

#[test]
fn timeline_master_and_natural_order() {
    let tmp = tempfile::tempdir().unwrap();
    let opts = SyntheticBookOptions {
        use_master_smil: true,
        include_unreferenced_smil: true,
        ..Default::default()
    };
    write_synthetic_book(tmp.path(), &opts);
    let loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
    assert!(loaded.valid);
    assert_eq!(loaded.timeline.phrases.len(), 5);
    assert_eq!(loaded.timeline.phrases[0].smil_file, "smil/chapter2.smil");
    assert_eq!(loaded.timeline.phrases[0].smil_id, "p3");
    assert_eq!(loaded.timeline.phrases[1].smil_file, "smil/chapter2.smil");
    assert_eq!(loaded.timeline.phrases[2].smil_file, "smil/chapter1.smil");
    assert_eq!(loaded.timeline.phrases[3].smil_file, "smil/chapter1.smil");
    assert_eq!(loaded.timeline.phrases[4].smil_file, "smil/zz_extra.smil");
    assert_eq!(loaded.timeline.phrases[4].smil_id, "extra1");
    assert_eq!(loaded.timeline.phrases.len(), 5);
    assert_eq!(
        loaded
            .timeline
            .smil_id_to_phrase
            .get("smil/chapter2.smil#p3"),
        Some(&0)
    );
    assert_eq!(
        loaded
            .timeline
            .smil_id_to_phrase
            .get("smil/chapter1.smil#p1"),
        Some(&2)
    );
    assert_eq!(loaded.nav_nodes[0].phrase_index, 2);
    assert_eq!(loaded.nav_nodes[4].phrase_index, 0);
    assert_eq!(
        loaded
            .timeline
            .resolve_smil_target("smil/chapter1.smil", "p2"),
        3
    );
    assert_eq!(
        loaded.timeline.first_phrase_of_smil("smil/chapter1.smil"),
        2
    );
}

#[test]
fn fixture_diagnostics_missing_parts() {
    {
        let tmp = tempfile::tempdir().unwrap();
        let opts = SyntheticBookOptions {
            missing_audio_file: true,
            ..Default::default()
        };
        write_synthetic_book(tmp.path(), &opts);
        let loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
        assert!(loaded.valid);
        assert!(loaded.diagnostics.iter().any(|d| d.code == "missing-audio"));
        assert!(!loaded.phrases()[0].clips[0].playable);
        assert!(loaded.phrases()[1].has_audio());
        assert!(!loaded.book.warnings.is_empty());
        assert_eq!(next_playable_phrase(loaded.phrases(), 0, 1), 1);
    }
    {
        let tmp = tempfile::tempdir().unwrap();
        let opts = SyntheticBookOptions {
            invalid_clip_time: true,
            ..Default::default()
        };
        write_synthetic_book(tmp.path(), &opts);
        let loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
        assert!(loaded.valid);
        assert!(loaded
            .diagnostics
            .iter()
            .any(|d| d.code == "invalid-clip-begin"));
        assert!(!loaded.phrases()[0].clips[0].playable);
        assert!(loaded.phrases()[1].clips[0].playable);
    }
    {
        let tmp = tempfile::tempdir().unwrap();
        let opts = SyntheticBookOptions {
            missing_clip_end: true,
            ..Default::default()
        };
        write_synthetic_book(tmp.path(), &opts);
        let loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
        assert!(loaded.valid);
        assert!(loaded.phrases()[0].clips[1].end.is_none());
        assert_eq!(loaded.phrases()[0].clips[1].begin, 0.2);
    }
    {
        let tmp = tempfile::tempdir().unwrap();
        let opts = SyntheticBookOptions {
            legacy_aliases: true,
            ..Default::default()
        };
        write_synthetic_book(tmp.path(), &opts);
        let loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
        assert!(loaded.valid);
        assert_eq!(loaded.book.duration_seconds, 2.0);
        assert!(loaded.book.extra_metadata.contains_key("ncc:page-front"));
        assert!(loaded.book.extra_metadata.contains_key("ncc:totaltime"));
    }
    {
        let tmp = tempfile::tempdir().unwrap();
        let opts = SyntheticBookOptions {
            tricky_hrefs: true,
            ..Default::default()
        };
        write_synthetic_book(tmp.path(), &opts);
        let loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
        assert!(loaded.valid, "{}", loaded.error);
        assert_eq!(loaded.timeline.phrases.len(), 4);
        for i in 0..4 {
            assert!(loaded.phrases()[i].has_audio(), "{}", i);
        }
        for n in &loaded.nav_nodes {
            assert!(n.phrase_index >= 0, "{}", n.label);
        }
        assert!(loaded.phrases()[0].has_text());
        assert_eq!(
            loaded.phrases()[0].text.as_ref().unwrap().document,
            "text/chapter1.xhtml"
        );
    }
}

#[test]
fn fixture_encodings() {
    {
        let tmp = tempfile::tempdir().unwrap();
        let opts = SyntheticBookOptions {
            iso88591_ncc: true,
            title: "Café Boek".to_string(),
            ..Default::default()
        };
        write_synthetic_book(tmp.path(), &opts);
        let loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
        assert!(loaded.valid, "{}", loaded.error);
        assert_eq!(loaded.book.title, "Café Boek");
    }
    {
        let tmp = tempfile::tempdir().unwrap();
        let opts = SyntheticBookOptions {
            windows1252_ncc: true,
            title: "Café ’t Boek".to_string(),
            ..Default::default()
        };
        write_synthetic_book(tmp.path(), &opts);
        let loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
        assert!(loaded.valid, "{}", loaded.error);
        assert_eq!(loaded.book.title, "Café ’t Boek");
    }
    {
        let tmp = tempfile::tempdir().unwrap();
        let opts = SyntheticBookOptions {
            r#type: DtbType::AudioOnly,
            ..Default::default()
        };
        write_synthetic_book(tmp.path(), &opts);
        let mut data = std::fs::read(tmp.path().join("ncc.html")).unwrap();
        let text = String::from_utf8(data.clone()).unwrap();
        let text = text
            .replace("charset=utf-8", "charset=x-unknown-charset")
            .replace("<meta name=\"ncc:charset\" content=\"utf-8\">", "")
            .replace("Synthetisch DAISY-boek", "Synthetisch Café");
        // encode the é as Latin-1 byte so the file is not valid UTF-8
        let mut bytes = Vec::new();
        for c in text.chars() {
            if c as u32 <= 0xFF {
                bytes.push(c as u8);
            } else {
                bytes.extend_from_slice(c.to_string().as_bytes());
            }
        }
        let _ = &mut data;
        write_file(&tmp.path().join("ncc.html"), &bytes);
        let loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
        assert!(loaded.valid, "{}", loaded.error);
        assert_eq!(loaded.book.title, "Synthetisch Café");
    }
}

#[test]
fn text_index_sanitize_and_ranges() {
    let tmp = tempfile::tempdir().unwrap();
    let opts = SyntheticBookOptions {
        r#type: DtbType::AudioFullText,
        ..Default::default()
    };
    write_synthetic_book(tmp.path(), &opts);
    let mut loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
    assert!(loaded.valid);
    let prep = loaded.text_index.document("text/chapter1.xhtml").unwrap();
    let html = &prep.sanitized_html;
    assert!(!html.to_lowercase().contains("<script"));
    assert!(!html.to_lowercase().contains("alert("));
    assert!(!html.to_lowercase().contains("<form"));
    assert!(!html.to_lowercase().contains("iframe"));
    assert!(!html.to_lowercase().contains("onload"));
    assert!(!html.to_lowercase().contains("javascript:"));
    assert!(!html.to_lowercase().contains("https://evil"));
    assert!(!html.to_lowercase().contains("https://example.org/x.png"));
    assert!(!html.to_lowercase().contains("evil.css"));
    assert!(html.contains("src=\"images/local.png\""));
    assert!(html.contains("href=\"#fn1\""));
    assert!(html.contains("href=\"text/chapter2.xhtml#t3\""));
    assert!(html.contains("href=\"https://example.org/\""));
    for id in [
        "t1",
        "t2",
        "nested",
        "inner",
        "deep",
        "empty",
        "emptyspan",
        "tbl",
        "cell1",
        "cell2",
        "list",
        "item1",
        "fn1",
        "hazards",
        "localimg",
    ] {
        assert!(prep.ranges.contains_key(id), "{}", id);
    }
    assert!(!prep.ranges.contains_key("badlink"));
    assert!(!prep.ranges.contains_key("extimg"));
    let plain = prep.plain_text.clone();
    assert!(!plain.contains("DLM"));
    assert!(!plain.contains('\u{2063}'));
    let text_for = |id: &str| -> String {
        let r = prep.ranges.get(id).unwrap();
        text_range_slice(&plain, r)
            .split_whitespace()
            .collect::<Vec<_>>()
            .join(" ")
    };
    assert_eq!(text_for("t1"), "Hoofdstuk 1");
    assert!(text_for("t2").starts_with("Dit is tekst met een verwijzing"));
    assert!(text_for("nested").contains("Binnen diep genest."));
    assert_eq!(text_for("inner"), "Binnen diep genest.");
    assert_eq!(text_for("deep"), "diep");
    assert_eq!(text_for("empty"), "");
    assert_eq!(text_for("emptyspan"), "");
    assert_eq!(text_for("cell1"), "Cel één");
    assert_eq!(text_for("cell2"), "Cel twee");
    assert!(text_for("tbl").contains("Cel één"));
    assert!(text_for("tbl").contains("Cel twee"));
    assert_eq!(text_for("item1"), "Eerste punt");
    assert!(text_for("list").contains("Eerste punt"));
    assert!(text_for("list").contains("één — twee"));
    let r_empty = prep.ranges.get("empty").unwrap();
    assert!(r_empty.start <= r_empty.end);
    let t2 = prep.ranges.get("t2").unwrap().clone();
    let nav_id = loaded
        .text_index
        .nav_node_at_position("text/chapter1.xhtml", t2.end.min(t2.start + 1));
    assert!(nav_id >= 0);
    let nav = loaded.nav_node_by_id(nav_id).unwrap();
    assert!(nav.phrase_index == 0 || nav.phrase_index == 1);
}

#[test]
fn reader_html_preserves_links_and_highlight() {
    let tmp = tempfile::tempdir().unwrap();
    let opts = SyntheticBookOptions {
        r#type: DtbType::AudioFullText,
        ..Default::default()
    };
    write_synthetic_book(tmp.path(), &opts);
    let loaded = load_book_package(tmp.path().to_str().unwrap(), "", true);
    assert!(loaded.valid);
    let prep = loaded.text_index.document("text/chapter1.xhtml").unwrap();
    let t2 = prep.ranges.get("t2").unwrap().clone();
    let html = render_reader_html(&prep, Some(&t2));
    assert!(html.contains("<h1 id=\"t1\">Hoofdstuk 1</h1>"));
    assert!(html.contains("<a id=\"fnref\" href=\"#fn1\">"));
    assert!(html.contains("href=\"text/chapter2.xhtml#t3\">Naar hoofdstuk 2</a>"));
    assert!(html.contains("href=\"https://example.org/\">extern</a>"));
    assert!(!html.to_lowercase().contains("<script"));
    assert!(html.contains("<span style=\"background-color:#ffd54f;color:#111111;\">Dit is</span>"));
    assert!(!html.contains("<a id=\"fnref\" href=\"#fn1\"> "));
    let without_highlight = render_reader_html(&prep, None);
    assert!(!without_highlight.contains("background-color:#ffd54f"));
    assert!(without_highlight.contains("<h1 id=\"t1\">Hoofdstuk 1</h1>"));

    let plain_chars: Vec<char> = prep.plain_text.chars().collect();
    let link_text = |href: &str| -> String {
        let link = prep.links.iter().find(|l| l.href == href).unwrap();
        plain_chars[link.start as usize..link.end as usize]
            .iter()
            .collect()
    };
    assert_eq!(link_text("#fn1"), "een verwijzing");
    assert_eq!(link_text("text/chapter2.xhtml#t3"), "Naar hoofdstuk 2");
    assert_eq!(link_text("https://example.org/"), "extern");

    let ncc_tmp = tempfile::tempdir().unwrap();
    let ncc_opts = SyntheticBookOptions {
        r#type: DtbType::AudioNcc,
        include_ncc_paragraphs: true,
        ..Default::default()
    };
    write_synthetic_book(ncc_tmp.path(), &ncc_opts);
    let ncc_loaded = load_book_package(ncc_tmp.path().to_str().unwrap(), "", true);
    assert!(ncc_loaded.valid);
    let ncc_prep = ncc_loaded.text_index.document("ncc.html").unwrap();
    let ncc_chars: Vec<char> = ncc_prep.plain_text.chars().collect();
    let chapter_link = ncc_prep
        .links
        .iter()
        .find(|l| l.href == "smil/chapter2.smil#p3")
        .unwrap();
    let chapter_text: String = ncc_chars[chapter_link.start as usize..chapter_link.end as usize]
        .iter()
        .collect();
    assert_eq!(chapter_text, "Hoofdstuk 2");
    let ncc_html = render_reader_html(&ncc_prep, None);
    assert!(ncc_html.contains("<a href=\"smil/chapter2.smil#p3\">Hoofdstuk 2</a>"));
}

#[test]
fn importer_staging_and_multibook() {
    let tmp = tempfile::tempdir().unwrap();
    let staging_root = tmp.path().join("staging").to_string_lossy().to_string();
    let book_a = tmp.path().join("src/bookA");
    let book_b = tmp.path().join("src/bookB");
    write_synthetic_book(
        &book_a,
        &SyntheticBookOptions {
            title: "Boek A".to_string(),
            ..Default::default()
        },
    );
    write_synthetic_book(
        &book_b,
        &SyntheticBookOptions {
            title: "Boek B".to_string(),
            r#type: DtbType::AudioOnly,
            ..Default::default()
        },
    );
    let single_zip = tmp.path().join("single.zip");
    assert!(write_zip(
        &single_zip,
        &collect_zip_entries(&book_a, "BoekA-map"),
        true
    ));
    let staged = stage_zip(
        single_zip.to_str().unwrap(),
        &staging_root,
        &ArchiveLimits::default(),
    );
    assert!(staged.ok, "{}", staged.error);
    assert!(!staged.has_multiple_books());
    assert!(staged.analysis.root_dir.ends_with("BoekA-map"));
    let loaded = load_book_package(
        &staged.analysis.root_dir,
        &staged.analysis.ncc_rel_path,
        true,
    );
    assert!(loaded.valid);
    assert_eq!(loaded.book.title, "Boek A");
    assert!(remove_staging(&staged.staging_dir, &staging_root));
    assert!(!Path::new(&staged.staging_dir).exists());

    let multi_zip = tmp.path().join("multi.zip");
    let mut multi = collect_zip_entries(&book_a, "A");
    multi.extend(collect_zip_entries(&book_b, "B"));
    assert!(write_zip(&multi_zip, &multi, true));
    let multi_staged = stage_zip(
        multi_zip.to_str().unwrap(),
        &staging_root,
        &ArchiveLimits::default(),
    );
    assert!(multi_staged.ok, "{}", multi_staged.error);
    assert!(multi_staged.has_multiple_books());
    assert_eq!(multi_staged.analysis.candidate_roots.len(), 2);
    assert_eq!(multi_staged.analysis.candidate_titles.len(), 2);
    let titles = multi_staged.analysis.candidate_titles.join("|");
    assert!(titles.contains("Boek A"));
    assert!(titles.contains("Boek B"));
    remove_staging(&multi_staged.staging_dir, &staging_root);

    let epub_zip = tmp.path().join("epub.zip");
    assert!(write_zip(
        &epub_zip,
        &[
            ZipSpec::file("mimetype", b"application/epub+zip".to_vec()),
            ZipSpec::file("META-INF/container.xml", b"<container/>".to_vec()),
            ZipSpec::file("OEBPS/content.opf", b"<package/>".to_vec()),
        ],
        true
    ));
    let epub_staged = stage_zip(
        epub_zip.to_str().unwrap(),
        &staging_root,
        &ArchiveLimits::default(),
    );
    assert!(!epub_staged.ok);
    assert!(epub_staged.error.to_lowercase().contains("epub"));
    assert!(epub_staged.staging_dir.is_empty());
    assert!(std::fs::read_dir(&staging_root).unwrap().next().is_none());

    let d3_zip = tmp.path().join("daisy3.zip");
    assert!(write_zip(
        &d3_zip,
        &[
            ZipSpec::file("book.opf", b"<package/>".to_vec()),
            ZipSpec::file("book.ncx", b"<ncx/>".to_vec()),
        ],
        true
    ));
    let d3 = stage_zip(
        d3_zip.to_str().unwrap(),
        &staging_root,
        &ArchiveLimits::default(),
    );
    assert!(!d3.ok);
    assert!(d3.error.to_lowercase().contains("daisy 3"));
    assert!(std::fs::read_dir(&staging_root).unwrap().next().is_none());

    let linked = tmp.path().join("linked-book");
    std::fs::create_dir_all(&linked).unwrap();
    #[cfg(unix)]
    std::os::unix::fs::symlink("/etc/passwd", linked.join("secret")).unwrap();
    let bad_dir = stage_directory(
        linked.to_str().unwrap(),
        &staging_root,
        &ArchiveLimits::default(),
    );
    assert!(!bad_dir.ok);
    assert!(bad_dir.error.to_lowercase().contains("koppeling"));
    assert!(std::fs::read_dir(&staging_root).unwrap().next().is_none());

    let dir_staged = PackageStager::stage_directory(
        book_b.to_str().unwrap(),
        &staging_root,
        &ArchiveLimits::default(),
    );
    assert!(dir_staged.ok, "{}", dir_staged.error);
    assert_eq!(
        load_book_package(&dir_staged.analysis.root_dir, "", true)
            .book
            .title,
        "Boek B"
    );
    PackageStager::remove_staging(&dir_staged.staging_dir, &staging_root);
}

#[test]
fn archive_detection_and_package_sniffing() {
    assert!(daisy_core::archive::is_zip_data(b"PK\x03\x04"));
    assert!(!daisy_core::archive::is_zip_data(b"nope"));
    assert_eq!(
        daisy_core::package_resolver::sniff_package_kind("/nonexistent"),
        daisy_core::package_resolver::PackageKind::Unknown
    );
    assert!(!analyze_package_directory("/nonexistent").ok);
}
