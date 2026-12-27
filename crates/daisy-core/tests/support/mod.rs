#![allow(dead_code)]

use daisy_core::html_lite::{escape_attr, escape_html};
use daisy_core::models::DtbType;
use image::{ImageFormat, Rgb, RgbImage};
use std::fs;
use std::io::Cursor;
use std::path::Path;
use zip::write::SimpleFileOptions;
use zip::{CompressionMethod, ZipWriter};

#[derive(Clone)]
pub struct SyntheticBookOptions {
    pub r#type: DtbType,
    pub title: String,
    pub author: String,
    pub publisher: String,
    pub narrator: String,
    pub language: String,
    pub use_master_smil: bool,
    pub include_unreferenced_smil: bool,
    pub missing_clip_end: bool,
    pub invalid_clip_time: bool,
    pub legacy_aliases: bool,
    pub write_audio_files: bool,
    pub missing_audio_file: bool,
    pub multiple_clips: bool,
    pub tricky_hrefs: bool,
    pub iso88591_ncc: bool,
    pub windows1252_ncc: bool,
    pub package_cover: bool,
    pub title_document_cover: bool,
    pub script_hazards: bool,
    pub include_ncc_paragraphs: bool,
}

impl Default for SyntheticBookOptions {
    fn default() -> Self {
        Self {
            r#type: DtbType::AudioFullText,
            title: "Synthetisch DAISY-boek".to_string(),
            author: "Testauteur".to_string(),
            publisher: "Uitgeverij Test".to_string(),
            narrator: "Teststem".to_string(),
            language: "nl".to_string(),
            use_master_smil: false,
            include_unreferenced_smil: false,
            missing_clip_end: false,
            invalid_clip_time: false,
            legacy_aliases: false,
            write_audio_files: true,
            missing_audio_file: false,
            multiple_clips: true,
            tricky_hrefs: false,
            iso88591_ncc: false,
            windows1252_ncc: false,
            package_cover: false,
            title_document_cover: false,
            script_hazards: true,
            include_ncc_paragraphs: true,
        }
    }
}

pub fn write_file(path: &Path, data: &[u8]) {
    if let Some(parent) = path.parent() {
        let _ = fs::create_dir_all(parent);
    }
    let _ = fs::write(path, data);
}

pub fn make_png_bytes(width: u32, height: u32, hue: u32) -> Vec<u8> {
    let r = ((hue * 67) % 256) as u8;
    let g = (((hue * 67) + 80) % 256) as u8;
    let b = (((hue * 67) + 160) % 256) as u8;
    let mut img = RgbImage::from_pixel(width.max(1), height.max(1), Rgb([r, g, b]));
    for x in 0..img.width() {
        for y in 0..img.height() {
            if x == 0
                || y == 0
                || x + 1 == img.width()
                || y + 1 == img.height()
                || x == y
                || x + y == img.width().saturating_sub(1)
            {
                img.put_pixel(x, y, Rgb([255, 255, 255]));
            }
        }
    }
    let mut out = Cursor::new(Vec::new());
    let _ = image::DynamicImage::ImageRgb8(img).write_to(&mut out, ImageFormat::Png);
    out.into_inner()
}

pub fn make_jpeg_bytes(width: u32, height: u32) -> Vec<u8> {
    let img = RgbImage::from_pixel(width.max(1), height.max(1), Rgb([40, 120, 170]));
    let mut out = Vec::new();
    let mut cursor = Cursor::new(&mut out);
    let mut enc = image::codecs::jpeg::JpegEncoder::new_with_quality(&mut cursor, 80);
    let _ = enc.encode_image(&img);
    out
}

pub fn make_pcm_wav(seconds: f64, frequency: f64, sample_rate: i32, channels: i32) -> Vec<u8> {
    let sample_rate = if sample_rate <= 0 { 44100 } else { sample_rate };
    let channels = if channels <= 0 { 1 } else { channels };
    let frames = (seconds * sample_rate as f64).round() as i32;
    let data_bytes = frames * channels * 2;
    let mut out = vec![0u8; 44 + data_bytes as usize];
    out[0..4].copy_from_slice(b"RIFF");
    out[4..8].copy_from_slice(&((36 + data_bytes) as u32).to_le_bytes());
    out[8..12].copy_from_slice(b"WAVE");
    out[12..16].copy_from_slice(b"fmt ");
    out[16..20].copy_from_slice(&16u32.to_le_bytes());
    out[20..22].copy_from_slice(&1u16.to_le_bytes());
    out[22..24].copy_from_slice(&(channels as u16).to_le_bytes());
    out[24..28].copy_from_slice(&(sample_rate as u32).to_le_bytes());
    out[28..32].copy_from_slice(&((sample_rate * channels * 2) as u32).to_le_bytes());
    out[32..34].copy_from_slice(&((channels * 2) as u16).to_le_bytes());
    out[34..36].copy_from_slice(&16u16.to_le_bytes());
    out[36..40].copy_from_slice(b"data");
    out[40..44].copy_from_slice(&(data_bytes as u32).to_le_bytes());
    for i in 0..frames {
        let t = i as f64 / sample_rate as f64;
        let env = (i as f64 / (0.02 * sample_rate as f64)).min(1.0)
            * ((frames - i) as f64 / (0.02 * sample_rate as f64)).min(1.0);
        let v = ((2.0 * std::f64::consts::PI * frequency * t).sin() * 12000.0 * env) as i16;
        for c in 0..channels {
            let offset = 44 + ((i * channels + c) * 2) as usize;
            out[offset..offset + 2].copy_from_slice(&v.to_le_bytes());
        }
    }
    out
}

pub fn encode_cp1252(text: &str) -> Vec<u8> {
    const SPECIAL: [char; 32] = [
        '\u{20AC}', '\u{0081}', '\u{201A}', '\u{0192}', '\u{201E}', '\u{2026}', '\u{2020}',
        '\u{2021}', '\u{02C6}', '\u{2030}', '\u{0160}', '\u{2039}', '\u{0152}', '\u{008D}',
        '\u{017D}', '\u{008F}', '\u{0090}', '\u{2018}', '\u{2019}', '\u{201C}', '\u{201D}',
        '\u{2022}', '\u{2013}', '\u{2014}', '\u{02DC}', '\u{2122}', '\u{0161}', '\u{203A}',
        '\u{0153}', '\u{009D}', '\u{017E}', '\u{0178}',
    ];
    let mut out = Vec::new();
    for c in text.chars() {
        let u = c as u32;
        if u < 0x80 {
            out.push(u as u8);
            continue;
        }
        if let Some(i) = SPECIAL.iter().position(|&x| x == c) {
            out.push(0x80 + i as u8);
        } else if u <= 0xFF {
            out.push(u as u8);
        } else {
            out.push(b'?');
        }
    }
    out
}

pub fn encode_latin1(text: &str) -> Vec<u8> {
    text.chars()
        .map(|c| {
            let u = c as u32;
            if u <= 0xFF {
                u as u8
            } else {
                b'?'
            }
        })
        .collect()
}

pub struct ZipSpec {
    pub path: String,
    pub data: Vec<u8>,
    pub directory: bool,
    pub store_only: bool,
}

impl ZipSpec {
    pub fn file(path: &str, data: impl Into<Vec<u8>>) -> Self {
        Self {
            path: path.to_string(),
            data: data.into(),
            directory: false,
            store_only: false,
        }
    }
    pub fn dir(path: &str) -> Self {
        Self {
            path: path.to_string(),
            data: Vec::new(),
            directory: true,
            store_only: true,
        }
    }
}

pub fn write_zip(zip_path: &Path, entries: &[ZipSpec], compress: bool) -> bool {
    if let Some(parent) = zip_path.parent() {
        let _ = fs::create_dir_all(parent);
    }
    let Ok(file) = fs::File::create(zip_path) else {
        return false;
    };
    let mut writer = ZipWriter::new(file);
    for spec in entries {
        let mut opts = SimpleFileOptions::default().compression_method(
            if compress && !spec.store_only && !spec.directory {
                CompressionMethod::Deflated
            } else {
                CompressionMethod::Stored
            },
        );
        if spec.directory {
            opts = opts.unix_permissions(0o755);
            if writer
                .add_directory(spec.path.trim_end_matches('/'), opts)
                .is_err()
            {
                return false;
            }
        } else {
            opts = opts.unix_permissions(0o644);
            if writer.start_file(&spec.path, opts).is_err() {
                return false;
            }
            use std::io::Write;
            if let Err(e) = writer.write_all(&spec.data) {
                let _ = e;
                return false;
            }
        }
    }
    writer.finish().is_ok()
}

pub fn collect_zip_entries(dir: &Path, prefix: &str) -> Vec<ZipSpec> {
    let mut out = Vec::new();
    fn walk(root: &Path, dir: &Path, prefix: &str, out: &mut Vec<ZipSpec>) {
        let Ok(rd) = fs::read_dir(dir) else {
            return;
        };
        let mut entries: Vec<_> = rd.flatten().collect();
        entries.sort_by_key(|e| e.file_name());
        for e in entries {
            let p = e.path();
            let Ok(meta) = fs::metadata(&p) else {
                continue;
            };
            if meta.is_dir() {
                walk(root, &p, prefix, out);
            } else if meta.is_file() {
                let rel = p
                    .strip_prefix(root)
                    .map(|r| r.to_string_lossy().replace('\\', "/"))
                    .unwrap_or_default();
                let path = if prefix.is_empty() {
                    rel
                } else {
                    format!("{}/{}", prefix, rel)
                };
                if let Ok(data) = fs::read(&p) {
                    out.push(ZipSpec::file(&path, data));
                }
            }
        }
    }
    walk(dir, dir, prefix, &mut out);
    out
}

fn par_xml(
    opts: &SyntheticBookOptions,
    phrase_no: i32,
    id: &str,
    with_audio: bool,
    wav_name: &str,
    _multi_clip: bool,
    two_clips: bool,
    text_src: &dyn Fn(i32) -> String,
) -> String {
    let mut x = format!("    <par id=\"{}\">\n", id);
    let ts = text_src(phrase_no);
    if !ts.is_empty() {
        x.push_str(&format!("      <text src=\"{}\"/>\n", escape_attr(&ts)));
    }
    if with_audio {
        let src = if opts.tricky_hrefs {
            format!("..\\audio\\{}.wav", wav_name)
        } else {
            format!("../audio/{}.wav", wav_name)
        };
        let src = escape_attr(&src);
        let begin = if opts.invalid_clip_time && phrase_no == 1 {
            "abc"
        } else {
            "npt=0.000s"
        };
        let end_seconds = match phrase_no {
            1 => "0.200s",
            2 => "0.300s",
            3 => "0.350s",
            _ => "0.250s",
        };
        let end = format!("npt={}", end_seconds);
        if two_clips {
            x.push_str(&format!(
                "      <audio id=\"{}a\" src=\"{}\" clip-begin=\"{}\" clip-end=\"{}\"/>\n",
                id, src, begin, end
            ));
            let end2 = if opts.missing_clip_end {
                String::new()
            } else {
                " clip-end=\"npt=0.400s\"".to_string()
            };
            x.push_str(&format!(
                "      <audio id=\"{}b\" src=\"{}\" clip-begin=\"npt=0.200s\"{}/>\n",
                id, src, end2
            ));
        } else {
            let end_attr = if opts.missing_clip_end && phrase_no == 2 {
                String::new()
            } else {
                format!(" clip-end=\"{}\"", end)
            };
            x.push_str(&format!(
                "      <audio id=\"{}a\" src=\"{}\" clip-begin=\"{}\"{}/>\n",
                id, src, begin, end_attr
            ));
        }
    }
    x.push_str("    </par>\n");
    x
}

pub fn write_synthetic_book(root: &Path, opts: &SyntheticBookOptions) {
    let _ = fs::create_dir_all(root);
    let ty = opts.r#type;
    let has_audio = ty.has_audio();
    let ncc_text = matches!(ty, DtbType::AudioNcc | DtbType::TextNcc);
    let xhtml_text = matches!(
        ty,
        DtbType::AudioPartText | DtbType::AudioFullText | DtbType::TextPartAudio
    );
    let text_in_ncc = ncc_text;
    let audio_chapter1 = has_audio;
    let audio_chapter2 = has_audio && ty != DtbType::TextPartAudio;
    let text_all_phrases = ty != DtbType::AudioOnly;
    let text_chapter2 = matches!(
        ty,
        DtbType::AudioFullText | DtbType::TextPartAudio | DtbType::TextNcc
    );
    let charset_label = if opts.iso88591_ncc {
        "iso-8859-1"
    } else if opts.windows1252_ncc {
        "windows-1252"
    } else {
        "utf-8"
    };

    let mut ncc = String::new();
    ncc.push_str(&format!(
        "<!DOCTYPE html>\n<html>\n<head>\n<title>{}</title>\n",
        escape_html(&opts.title)
    ));
    ncc.push_str(&format!(
        "<meta http-equiv=\"Content-Type\" content=\"text/html; charset={}\">\n",
        charset_label
    ));
    ncc.push_str(&format!(
        "<meta name=\"dc:title\" content=\"{}\">\n",
        escape_attr(&opts.title)
    ));
    ncc.push_str(&format!(
        "<meta name=\"dc:creator\" content=\"{}\">\n",
        escape_attr(&opts.author)
    ));
    ncc.push_str(&format!(
        "<meta name=\"dc:language\" content=\"{}\">\n",
        escape_attr(&opts.language)
    ));
    ncc.push_str(&format!(
        "<meta name=\"dc:publisher\" content=\"{}\">\n",
        escape_attr(&opts.publisher)
    ));
    ncc.push_str(&format!(
        "<meta name=\"ncc:narrator\" content=\"{}\">\n",
        escape_attr(&opts.narrator)
    ));
    ncc.push_str(&format!(
        "<meta name=\"ncc:multimediaType\" content=\"{}\">\n",
        ty.as_str()
    ));
    if opts.legacy_aliases {
        ncc.push_str("<meta name=\"ncc:totaltime\" content=\"00:00:02\">\n");
    } else {
        ncc.push_str("<meta name=\"ncc:totalTime\" content=\"00:00:02\">\n");
    }
    ncc.push_str("<meta name=\"ncc:format\" content=\"DAISY 2.02\">\n");
    ncc.push_str(&format!(
        "<meta name=\"ncc:charset\" content=\"{}\">\n",
        charset_label
    ));
    ncc.push_str("<meta name=\"ncc:generator\" content=\"DaisyLinux tests\">\n");
    if opts.legacy_aliases {
        ncc.push_str("<meta name=\"ncc:page-front\" content=\"1\">\n");
    }
    ncc.push_str("</head>\n<body>\n");

    let href_for = |smil: &str, id: &str| -> String {
        if opts.tricky_hrefs {
            if smil == "smil/chapter1.smil" {
                return format!("smil\\chapter1.smil#{}", id);
            }
            if smil == "smil/chapter2.smil" {
                return format!("./SMIL/Chapter2.smil#{}", id);
            }
        }
        format!("{}#{}", smil, id)
    };

    ncc.push_str(&format!(
        "<h1 class=\"title\" id=\"h1\"><a href=\"{}\">Hoofdstuk 1</a></h1>\n",
        escape_attr(&href_for("smil/chapter1.smil", "p1"))
    ));
    ncc.push_str(&format!(
        "<span class=\"page-normal\" id=\"page_1\"><a href=\"{}\">1</a></span>\n",
        escape_attr(&href_for("smil/chapter1.smil", "p1"))
    ));
    ncc.push_str(&format!(
        "<h2 class=\"section\"><a href=\"{}\">Sectie 1.1</a></h2>\n",
        escape_attr(&href_for("smil/chapter1.smil", "p2"))
    ));
    ncc.push_str(&format!(
        "<span class=\"page-normal\" id=\"page_2\"><a href=\"{}\">2</a></span>\n",
        escape_attr(&href_for("smil/chapter1.smil", "p2"))
    ));
    if text_in_ncc && opts.include_ncc_paragraphs {
        ncc.push_str(
            "<p id=\"t_ncc1\">NCC-tekst één met <em>opmaak</em> en niet-ASCII: één café.</p>\n",
        );
        ncc.push_str(
            "<p id=\"t_ncc2\">NCC-tekst twee — met een <a href=\"#t_ncc4\">verwijzing</a>.</p>\n",
        );
    }
    ncc.push_str("<p id=\"page_3\">3</p>\n");
    ncc.push_str(&format!(
        "<h1 class=\"chapter\"><a href=\"{}\">Hoofdstuk 2</a></h1>\n",
        escape_attr(&href_for("smil/chapter2.smil", "p3"))
    ));
    ncc.push_str(&format!(
        "<h2 class=\"footnote\"><a href=\"{}\">Voetnoot</a></h2>\n",
        escape_attr(&href_for("smil/chapter2.smil", "p4"))
    ));
    ncc.push_str(&format!(
        "<h2 class=\"sidebar\"><a href=\"{}\">Zijbalk</a></h2>\n",
        escape_attr(&href_for("smil/chapter2.smil", "p4"))
    ));
    if text_in_ncc && opts.include_ncc_paragraphs {
        ncc.push_str("<p id=\"t_ncc3\">NCC-tekst drie met cijfers 123.</p>\n");
        ncc.push_str("<p id=\"t_ncc4\">NCC-tekst vier, slot.</p>\n");
    }
    ncc.push_str("</body>\n</html>\n");

    let ncc_bytes = if opts.iso88591_ncc {
        encode_latin1(&ncc)
    } else if opts.windows1252_ncc {
        encode_cp1252(&ncc)
    } else {
        ncc.into_bytes()
    };
    write_file(&root.join("ncc.html"), &ncc_bytes);

    let text_src = |phrase_no: i32| -> String {
        if !text_all_phrases {
            return String::new();
        }
        if text_in_ncc {
            return format!("../ncc.html#t_ncc{}", phrase_no);
        }
        if phrase_no <= 2 {
            if opts.tricky_hrefs && phrase_no == 1 {
                return "..\\text\\chapter1.xhtml#t1".to_string();
            }
            if opts.tricky_hrefs && phrase_no == 2 {
                return "..%2Ftext%2FChapter1.XHTML#t2".to_string();
            }
            return format!(
                "../text/chapter1.xhtml#t{}",
                if phrase_no == 1 { 1 } else { 2 }
            );
        }
        if !text_chapter2 {
            return String::new();
        }
        format!(
            "../text/chapter2.xhtml#{}",
            if phrase_no == 3 { "t3" } else { "fn1" }
        )
    };

    let mut smil1 = String::from("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\"><head></head><body><seq id=\"chapter1\">\n");
    smil1.push_str(&par_xml(
        opts,
        1,
        "p1",
        audio_chapter1,
        "wav1",
        opts.multiple_clips,
        opts.multiple_clips,
        &text_src,
    ));
    smil1.push_str(&par_xml(
        opts,
        2,
        "p2",
        audio_chapter1,
        "wav2",
        false,
        false,
        &text_src,
    ));
    smil1.push_str("</seq></body></smil>\n");
    write_file(&root.join("smil/chapter1.smil"), smil1.as_bytes());

    let mut smil2 = String::from("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\"><head></head><body><seq id=\"chapter2\">\n");
    smil2.push_str(&par_xml(
        opts,
        3,
        "p3",
        audio_chapter2,
        "wav3",
        false,
        false,
        &text_src,
    ));
    smil2.push_str(&par_xml(
        opts,
        4,
        "p4",
        audio_chapter2,
        "wav4",
        false,
        false,
        &text_src,
    ));
    smil2.push_str("</seq></body></smil>\n");
    write_file(&root.join("smil/chapter2.smil"), smil2.as_bytes());

    if opts.include_unreferenced_smil {
        let extra = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\"><head></head><body><seq>\n  <par id=\"extra1\"><audio src=\"../audio/wav4.wav\" clip-begin=\"0s\" clip-end=\"0.1s\"/></par>\n</seq></body></smil>\n";
        write_file(&root.join("smil/zz_extra.smil"), extra.as_bytes());
    }
    if opts.use_master_smil {
        let master = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\"><body><seq>\n  <ref src=\"smil/chapter2.smil\"/>\n  <ref src=\"smil/chapter1.smil\"/>\n</seq></body></smil>\n";
        write_file(&root.join("master.smil"), master.as_bytes());
    }
    if opts.write_audio_files {
        for i in 1..=4 {
            if opts.missing_audio_file && i == 1 {
                continue;
            }
            let freq = 330.0 + i as f64 * 55.0;
            write_file(
                &root.join(format!("audio/wav{}.wav", i)),
                &make_pcm_wav(0.6, freq, 44100, 1),
            );
        }
    }
    if xhtml_text {
        let mut ch1 = String::from("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Hoofdstuk 1</title>\n");
        if opts.script_hazards {
            ch1.push_str("<link rel=\"stylesheet\" href=\"https://example.org/evil.css\"/>\n");
            ch1.push_str("<script>alert('xss')</script><style>body{background:url(http://example.org/x)}</style>\n");
        }
        ch1.push_str("</head><body onload=\"alert('body')\">\n");
        ch1.push_str("<h1 id=\"t1\">Hoofdstuk 1</h1>\n");
        ch1.push_str("<p id=\"t2\">Dit is <em>tekst</em> met <a id=\"fnref\" href=\"#fn1\">een verwijzing</a> en niet-ASCII: één café — 漢字.</p>\n");
        ch1.push_str("<div id=\"nested\"><p id=\"inner\">Binnen <span id=\"deep\">diep</span> genest.</p></div>\n");
        ch1.push_str("<a id=\"empty\"></a><span id=\"emptyspan\"></span>\n");
        ch1.push_str("<table id=\"tbl\"><tr><td id=\"cell1\">Cel één</td><td id=\"cell2\">Cel twee</td></tr></table>\n");
        ch1.push_str("<ul id=\"list\"><li id=\"item1\">Eerste punt</li><li>één — twee</li></ul>\n");
        if opts.script_hazards {
            ch1.push_str("<form action=\"https://evil.example/post\"><input name=\"x\"><button>Verstuur</button></form>\n");
            ch1.push_str("<iframe src=\"https://evil.example/frame\">frame</iframe>\n");
            ch1.push_str("<p id=\"hazards\"><a id=\"badlink\" href=\"javascript:alert(1)\">kwaad</a><img id=\"extimg\" src=\"https://example.org/x.png\" alt=\"extern\"/><img id=\"localimg\" src=\"../images/local.png\" alt=\"lokaal\"/></p>\n");
        }
        ch1.push_str("<p id=\"fn1\"><a href=\"chapter2.xhtml#t3\">Naar hoofdstuk 2</a> <a id=\"extlink\" href=\"https://example.org/\" rel=\"noopener\">extern</a></p>\n");
        ch1.push_str("</body></html>\n");
        write_file(&root.join("text/chapter1.xhtml"), ch1.as_bytes());

        let ch2 = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Hoofdstuk 2</title></head><body>\n<h1 id=\"t3\">Hoofdstuk 2</h1>\n<p id=\"t4\">Tweede hoofdstuk met <strong>nadruk</strong>.</p>\n<p id=\"fn1\">Voetnoottekst met een <a href=\"chapter1.xhtml#t1\">terugverwijzing</a>.</p>\n</body></html>\n";
        write_file(&root.join("text/chapter2.xhtml"), ch2.as_bytes());
        write_file(&root.join("images/local.png"), &make_png_bytes(24, 24, 1));
    }
    if opts.package_cover {
        write_file(&root.join("cover.png"), &make_png_bytes(120, 160, 2));
    }
    if opts.title_document_cover {
        write_file(
            &root.join("images/titlecover.png"),
            &make_png_bytes(140, 180, 3),
        );
        let title = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Titel</title></head><body><img src=\"../images/titlecover.png\" alt=\"Omslag van het boek\"/></body></html>\n";
        write_file(&root.join("text/title.xhtml"), title.as_bytes());
    }
}

pub fn png_bytes(width: u32, height: u32) -> Vec<u8> {
    make_png_bytes(width, height, 0)
}

pub fn utf8_file(path: &Path, content: &str) {
    write_file(path, content.as_bytes());
}

pub fn crc32(data: &[u8]) -> u32 {
    let mut crc: u32 = 0xFFFF_FFFF;
    for &b in data {
        crc ^= b as u32;
        for _ in 0..8 {
            let mask = (crc & 1).wrapping_neg();
            crc = (crc >> 1) ^ (0xEDB8_8320 & mask);
        }
    }
    !crc
}

/// Minimal raw ZIP writer supporting duplicate names and explicit Unix modes.
pub fn write_raw_zip(path: &Path, entries: &[(&str, &[u8], u32)]) {
    let mut out: Vec<u8> = Vec::new();
    let mut central: Vec<u8> = Vec::new();
    for (name, data, attrs) in entries {
        let offset = out.len() as u32;
        let crc = crc32(data);
        let size = data.len() as u32;
        let name_bytes = name.as_bytes();
        out.extend_from_slice(&0x04034b50u32.to_le_bytes());
        out.extend_from_slice(&20u16.to_le_bytes());
        out.extend_from_slice(&0u16.to_le_bytes());
        out.extend_from_slice(&0u16.to_le_bytes());
        out.extend_from_slice(&0u16.to_le_bytes());
        out.extend_from_slice(&0u16.to_le_bytes());
        out.extend_from_slice(&crc.to_le_bytes());
        out.extend_from_slice(&size.to_le_bytes());
        out.extend_from_slice(&size.to_le_bytes());
        out.extend_from_slice(&(name_bytes.len() as u16).to_le_bytes());
        out.extend_from_slice(&0u16.to_le_bytes());
        out.extend_from_slice(name_bytes);
        out.extend_from_slice(data);

        central.extend_from_slice(&0x02014b50u32.to_le_bytes());
        central.extend_from_slice(&0x0314u16.to_le_bytes()); // version made by Unix
        central.extend_from_slice(&20u16.to_le_bytes());
        central.extend_from_slice(&0u16.to_le_bytes());
        central.extend_from_slice(&0u16.to_le_bytes());
        central.extend_from_slice(&0u16.to_le_bytes());
        central.extend_from_slice(&0u16.to_le_bytes());
        central.extend_from_slice(&crc.to_le_bytes());
        central.extend_from_slice(&size.to_le_bytes());
        central.extend_from_slice(&size.to_le_bytes());
        central.extend_from_slice(&(name_bytes.len() as u16).to_le_bytes());
        central.extend_from_slice(&0u16.to_le_bytes());
        central.extend_from_slice(&0u16.to_le_bytes());
        central.extend_from_slice(&0u16.to_le_bytes());
        central.extend_from_slice(&0u16.to_le_bytes());
        central.extend_from_slice(&attrs.to_le_bytes());
        central.extend_from_slice(&offset.to_le_bytes());
        central.extend_from_slice(name_bytes);
    }
    let cd_offset = out.len() as u32;
    let cd_size = central.len() as u32;
    out.extend_from_slice(&central);
    out.extend_from_slice(&0x06054b50u32.to_le_bytes());
    out.extend_from_slice(&0u16.to_le_bytes());
    out.extend_from_slice(&0u16.to_le_bytes());
    out.extend_from_slice(&(entries.len() as u16).to_le_bytes());
    out.extend_from_slice(&(entries.len() as u16).to_le_bytes());
    out.extend_from_slice(&cd_size.to_le_bytes());
    out.extend_from_slice(&cd_offset.to_le_bytes());
    out.extend_from_slice(&0u16.to_le_bytes());
    write_file(path, &out);
}
