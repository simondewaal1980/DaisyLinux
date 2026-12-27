use crate::book_loader::LoadedBook;
use crate::encoding::decode_text_bytes;
use crate::html_lite::tokenize;
use crate::natural_sort::natural_less;
use crate::uri::{resolve_book_uri, split_href};
use image::{DynamicImage, GenericImageView, Rgb, RgbImage, Rgba, RgbaImage};
use std::collections::HashSet;
use std::fs;
use std::io::Cursor;
use std::path::{Path, PathBuf};
use crate::external_command;
use std::process::Stdio;

#[derive(Debug, Clone)]
pub struct CoverLimits {
    pub max_bytes: u64,
    pub max_pixels: u64,
    pub max_dimension: u32,
}

impl Default for CoverLimits {
    fn default() -> Self {
        Self {
            max_bytes: 20 * 1024 * 1024,
            max_pixels: 40_000_000,
            max_dimension: 12000,
        }
    }
}

pub struct CoverManager {
    covers_dir: String,
}

fn is_allowed_ext(suffix: &str) -> bool {
    matches!(
        suffix.to_lowercase().as_str(),
        "jpg" | "jpeg" | "png" | "webp"
    )
}

fn ignored_rel(rel: &str) -> bool {
    rel.split('/')
        .any(|p| p.starts_with('.') || p.eq_ignore_ascii_case("__MACOSX"))
}

fn walk_files(root: &Path, dir: &Path, out: &mut Vec<(String, PathBuf)>) {
    let Ok(rd) = fs::read_dir(dir) else {
        return;
    };
    for e in rd.flatten() {
        let p = e.path();
        let Ok(ft) = fs::symlink_metadata(&p).map(|m| m.file_type()) else {
            continue;
        };
        if ft.is_symlink() {
            continue;
        }
        if ft.is_dir() {
            walk_files(root, &p, out);
        } else if ft.is_file() {
            if let Ok(rel) = p.strip_prefix(root) {
                let rel = rel.to_string_lossy().replace('\\', "/");
                if !ignored_rel(&rel) {
                    out.push((rel, p));
                }
            }
        }
    }
}

pub fn validate_image_bytes(data: &[u8], limits: &CoverLimits) -> Result<DynamicImage, String> {
    if data.is_empty() || data.len() as u64 > limits.max_bytes {
        return Err("afbeeldingsgegevens zijn leeg of te groot".to_string());
    }
    let format = image::guess_format(data).map_err(|_| {
        "afbeeldingsformaat is niet toegestaan (alleen JPEG, PNG en WebP)".to_string()
    })?;
    let format_name = match format {
        image::ImageFormat::Jpeg => "jpeg",
        image::ImageFormat::Png => "png",
        image::ImageFormat::WebP => "webp",
        other => {
            return Err(format!(
                "afbeeldingsformaat '{}' is niet toegestaan (alleen JPEG, PNG en WebP)",
                other
                    .extensions_str()
                    .first()
                    .copied()
                    .unwrap_or("onbekend")
            ))
        }
    };
    let _ = format_name;
    let reader = image::ImageReader::with_format(Cursor::new(data), format);
    let (w, h) = reader
        .into_dimensions()
        .map_err(|_| "afbeelding heeft ongeldige afmetingen".to_string())?;
    if w == 0 || h == 0 {
        return Err("afbeelding heeft ongeldige afmetingen".to_string());
    }
    if w > limits.max_dimension
        || h > limits.max_dimension
        || (w as u64) * (h as u64) > limits.max_pixels
    {
        return Err(format!("afbeelding is te groot ({}×{})", w, h));
    }
    let img = image::load_from_memory_with_format(data, format)
        .map_err(|_| "afbeelding kon niet worden gedecodeerd".to_string())?;
    let (dw, dh) = img.dimensions();
    if dw > limits.max_dimension
        || dh > limits.max_dimension
        || (dw as u64) * (dh as u64) > limits.max_pixels
    {
        return Err("afbeelding is te groot na decoderen".to_string());
    }
    Ok(img)
}

pub fn load_validated_image(path: &str, limits: &CoverLimits) -> Result<DynamicImage, String> {
    let p = Path::new(path);
    let meta =
        fs::metadata(p).map_err(|_| format!("afbeeldingsbestand niet gevonden: {}", path))?;
    if !meta.is_file() {
        return Err(format!("afbeeldingsbestand niet gevonden: {}", path));
    }
    if meta.len() == 0 || meta.len() > limits.max_bytes {
        return Err(format!(
            "afbeeldingsbestand is te groot of leeg (maximaal {} bytes)",
            limits.max_bytes
        ));
    }
    let data =
        fs::read(p).map_err(|_| format!("afbeeldingsbestand kan niet worden gelezen: {}", path))?;
    validate_image_bytes(&data, limits)
}

pub fn encode_png(image: &DynamicImage) -> Vec<u8> {
    let mut out = Cursor::new(Vec::new());
    if image.write_to(&mut out, image::ImageFormat::Png).is_ok() {
        out.into_inner()
    } else {
        Vec::new()
    }
}

pub fn crop_square(image: &DynamicImage, size: u32) -> DynamicImage {
    if size == 0 {
        return DynamicImage::new_rgb8(0, 0);
    }
    let (w, h) = image.dimensions();
    let side = w.min(h);
    let x = (w - side) / 2;
    let y = (h - side) / 2;
    let cropped = image.crop_imm(x, y, side, side);
    DynamicImage::ImageRgba8(image::imageops::resize(
        &cropped.to_rgba8(),
        size,
        size,
        image::imageops::FilterType::Triangle,
    ))
}

fn load_font() -> Option<fontdue::Font> {
    let candidates = [
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
    ];
    for p in candidates {
        if let Ok(bytes) = fs::read(p) {
            if let Ok(font) = fontdue::Font::from_bytes(bytes, fontdue::FontSettings::default()) {
                return Some(font);
            }
        }
    }
    None
}

fn draw_text(
    img: &mut RgbaImage,
    font: &fontdue::Font,
    text: &str,
    x0: i32,
    y0: i32,
    max_width: u32,
    px: f32,
    color: Rgba<u8>,
) -> i32 {
    let mut x = x0;
    let mut y = y0;
    let line_height = (px * 1.25) as i32;
    for word in text.split_whitespace() {
        let word_width: f32 = word
            .chars()
            .map(|c| font.metrics(c, px).advance_width)
            .sum::<f32>()
            + px * 0.35;
        if x > x0 && x + word_width as i32 > x0 + max_width as i32 {
            x = x0;
            y += line_height;
        }
        for ch in word.chars() {
            let (metrics, bitmap) = font.rasterize(ch, px);
            let gx = x + metrics.xmin;
            let gy = y - (metrics.ymin + metrics.height as i32);
            for row in 0..metrics.height {
                for col in 0..metrics.width {
                    let cov = bitmap[row * metrics.width + col] as u16;
                    if cov == 0 {
                        continue;
                    }
                    let px_x = gx + col as i32;
                    let px_y = gy + row as i32;
                    if px_x < 0
                        || px_y < 0
                        || px_x as u32 >= img.width()
                        || px_y as u32 >= img.height()
                    {
                        continue;
                    }
                    let p = img.get_pixel_mut(px_x as u32, px_y as u32);
                    let a = cov as u32;
                    let inv = 255 - a;
                    p.0[0] = ((p.0[0] as u32 * inv + color.0[0] as u32 * a) / 255) as u8;
                    p.0[1] = ((p.0[1] as u32 * inv + color.0[1] as u32 * a) / 255) as u8;
                    p.0[2] = ((p.0[2] as u32 * inv + color.0[2] as u32 * a) / 255) as u8;
                    p.0[3] = 255;
                }
            }
            x += metrics.advance_width as i32;
        }
        x += (px * 0.35) as i32;
    }
    y + line_height
}

pub fn generate_fallback(title: &str, authors: &[String], size: u32) -> DynamicImage {
    let size = if size == 0 { 600 } else { size };
    let mut img = RgbImage::from_pixel(size, size, Rgb([0x1f, 0x4e, 0x79]));
    let margin = size / 20;
    for x in margin..(size.saturating_sub(margin)) {
        for &y in &[margin, size.saturating_sub(margin).saturating_sub(3)] {
            for k in 0..3u32 {
                if y + k < size {
                    img.put_pixel(x, y + k, Rgb([0xd9, 0xe8, 0xf5]));
                }
            }
        }
    }
    for y in margin..(size.saturating_sub(margin)) {
        for &x in &[margin, size.saturating_sub(margin).saturating_sub(3)] {
            for k in 0..3u32 {
                if x + k < size {
                    img.put_pixel(x + k, y, Rgb([0xd9, 0xe8, 0xf5]));
                }
            }
        }
    }
    let mut rgba: RgbaImage = DynamicImage::ImageRgb8(img).to_rgba8();
    if let Some(font) = load_font() {
        let display_title = {
            let t = title.trim();
            if t.is_empty() {
                "Onbekende titel"
            } else {
                t
            }
        };
        let title_px = (size as f32 / 13.0).max(12.0);
        draw_text(
            &mut rgba,
            &font,
            display_title,
            margin as i32 * 2,
            (size / 8) as i32,
            size.saturating_sub(margin * 4),
            title_px,
            Rgba([255, 255, 255, 255]),
        );
        let author_text = if authors.is_empty() {
            "Onbekende auteur".to_string()
        } else {
            authors.join(", ")
        };
        let author_px = (size as f32 / 20.0).max(10.0);
        draw_text(
            &mut rgba,
            &font,
            &author_text,
            margin as i32 * 2,
            (size * 5 / 8) as i32,
            size.saturating_sub(margin * 4),
            author_px,
            Rgba([255, 255, 255, 255]),
        );
        let foot_px = (size as f32 / 28.0).max(8.0);
        draw_text(
            &mut rgba,
            &font,
            "DAISY 2.02",
            margin as i32 * 2,
            (size.saturating_sub(margin * 3)) as i32 - foot_px as i32,
            size.saturating_sub(margin * 4),
            foot_px,
            Rgba([0xd9, 0xe8, 0xf5, 255]),
        );
    }
    DynamicImage::ImageRgba8(rgba)
}

impl CoverManager {
    pub fn new(app_data_dir: &str) -> Self {
        let covers_dir = Path::new(app_data_dir)
            .join("covers")
            .to_string_lossy()
            .to_string();
        Self { covers_dir }
    }

    pub fn covers_directory(&self) -> String {
        self.covers_dir.clone()
    }

    pub fn cover_path_for(&self, book_id: &str) -> String {
        Path::new(&self.covers_dir)
            .join(format!("{}.png", book_id))
            .to_string_lossy()
            .to_string()
    }

    pub fn original_cover_path_for(&self, book_id: &str) -> String {
        Path::new(&self.covers_dir)
            .join(format!("{}.original.png", book_id))
            .to_string_lossy()
            .to_string()
    }

    fn write_atomic(&self, path: &str, data: &[u8]) -> Result<(), String> {
        if let Some(parent) = Path::new(path).parent() {
            fs::create_dir_all(parent).map_err(|_| "kan omslagmap niet aanmaken".to_string())?;
        }
        let tmp = format!("{}.tmp-{}", path, std::process::id());
        fs::write(&tmp, data).map_err(|_| format!("kan omslagbestand niet schrijven: {}", path))?;
        fs::rename(&tmp, path)
            .map_err(|_| "omslag kon niet atomair worden opgeslagen".to_string())?;
        Ok(())
    }

    fn write_clean_cover(&self, path: &str, image: &DynamicImage) -> Result<(), String> {
        let png = encode_png(image);
        if png.is_empty() {
            return Err("afbeelding kon niet als schone PNG worden gecodeerd".to_string());
        }
        self.write_atomic(path, &png)
    }

    pub fn apply_cover_image(
        &self,
        book: &crate::models::Book,
        image: &DynamicImage,
        _source: &str,
        set_as_original: bool,
    ) -> Result<String, String> {
        if book.id.is_empty() {
            return Err("boek heeft geen geldig ID".to_string());
        }
        let (w, h) = image.dimensions();
        if w == 0 || h == 0 {
            return Err("ongeldige omslagafbeelding".to_string());
        }
        let square = crop_square(image, 600);
        let cover_path = self.cover_path_for(&book.id);
        self.write_clean_cover(&cover_path, &square)?;
        if set_as_original {
            let max_dim = 1600u32;
            let original = if w > max_dim || h > max_dim {
                image.resize(max_dim, max_dim, image::imageops::FilterType::Triangle)
            } else {
                image.clone()
            };
            self.write_clean_cover(&self.original_cover_path_for(&book.id), &original)?;
        }
        Ok(cover_path)
    }

    pub fn apply_generated_cover(&self, book: &crate::models::Book) -> Result<String, String> {
        let img = generate_fallback(&book.title, &book.authors, 600);
        self.apply_cover_image(book, &img, "generated", false)
    }

    pub fn restore_original_cover(&self, book: &crate::models::Book) -> Result<String, String> {
        let original = self.original_cover_path_for(&book.id);
        let img = load_validated_image(&original, &CoverLimits::default())?;
        self.apply_cover_image(book, &img, "original", false)
    }

    pub fn remove_covers(&self, book_id: &str) -> bool {
        let mut ok = true;
        for p in [
            self.cover_path_for(book_id),
            self.original_cover_path_for(book_id),
        ] {
            if Path::new(&p).exists() && fs::remove_file(&p).is_err() {
                ok = false;
            }
        }
        ok
    }

    pub fn detect_package_cover(
        &self,
        loaded: &LoadedBook,
    ) -> Option<crate::models::CoverCandidate> {
        let root = PathBuf::from(&loaded.root_path);
        let mut all = Vec::new();
        walk_files(&root, &root, &mut all);
        let exact = [
            "cover",
            "omslag",
            "front",
            "cover-image",
            "coverimage",
            "frontcover",
            "cover-front",
            "bookcover",
            "book-cover",
        ];
        let mut entries: Vec<(i32, String)> = Vec::new();
        for (rel, abs) in &all {
            let suffix = abs
                .extension()
                .map(|e| e.to_string_lossy().to_string())
                .unwrap_or_default();
            if !is_allowed_ext(&suffix) {
                continue;
            }
            let base = abs
                .file_stem()
                .map(|s| s.to_string_lossy().to_lowercase())
                .unwrap_or_default();
            let score = if exact.contains(&base.as_str()) {
                Some(0)
            } else if base.starts_with("cover")
                || base.starts_with("omslag")
                || base.starts_with("front")
            {
                Some(1)
            } else {
                None
            };
            if let Some(sc) = score {
                let parts = rel.split('/').count() as i32;
                entries.push((sc * 1000 + parts, rel.clone()));
            }
        }
        entries.sort_by(|a, b| {
            if a.0 != b.0 {
                a.0.cmp(&b.0)
            } else if a.1 == b.1 {
                std::cmp::Ordering::Equal
            } else if natural_less(&a.1, &b.1) {
                std::cmp::Ordering::Less
            } else {
                std::cmp::Ordering::Greater
            }
        });
        for (_, rel) in entries {
            if let Ok(img) =
                load_validated_image(&root.join(&rel).to_string_lossy(), &CoverLimits::default())
            {
                let png = encode_png(&img);
                if !png.is_empty() {
                    return Some(crate::models::CoverCandidate {
                        data: png,
                        source: "package".to_string(),
                        detail: rel,
                    });
                }
            }
        }
        None
    }

    pub fn detect_title_document_cover(
        &self,
        loaded: &LoadedBook,
    ) -> Option<crate::models::CoverCandidate> {
        let root = PathBuf::from(&loaded.root_path);
        let mut all = Vec::new();
        walk_files(&root, &root, &mut all);
        let mut docs: Vec<(i32, String)> = Vec::new();
        for (rel, abs) in &all {
            let suffix = abs
                .extension()
                .map(|e| e.to_string_lossy().to_lowercase())
                .unwrap_or_default();
            if !matches!(suffix.as_str(), "html" | "htm" | "xhtml") {
                continue;
            }
            let stem = abs
                .file_stem()
                .map(|s| s.to_string_lossy().to_lowercase())
                .unwrap_or_default();
            let mut score = 1000;
            if stem.contains("title")
                || stem.contains("titel")
                || stem.contains("front")
                || stem.contains("cover")
            {
                score = 0;
            }
            if rel.eq_ignore_ascii_case(&loaded.ncc_rel_path) {
                score = 10;
            }
            if score < 500 {
                docs.push((score, rel.clone()));
            }
        }
        if !loaded.ncc_rel_path.is_empty()
            && !docs
                .iter()
                .any(|(_, r)| r.eq_ignore_ascii_case(&loaded.ncc_rel_path))
        {
            docs.push((10, loaded.ncc_rel_path.clone()));
        }
        docs.sort_by(|a, b| {
            if a.0 != b.0 {
                a.0.cmp(&b.0)
            } else if a.1 == b.1 {
                std::cmp::Ordering::Equal
            } else if natural_less(&a.1, &b.1) {
                std::cmp::Ordering::Less
            } else {
                std::cmp::Ordering::Greater
            }
        });
        let hint = loaded
            .book
            .extra_metadata
            .get("ncc:charset")
            .cloned()
            .unwrap_or_default();
        let mut images: Vec<(i32, i32, String, String, String)> = Vec::new();
        let mut seen_docs: HashSet<String> = HashSet::new();
        for (doc_score, doc_rel) in &docs {
            if !seen_docs.insert(doc_rel.to_lowercase()) {
                continue;
            }
            let abs = root.join(doc_rel);
            let Ok(bytes) = fs::read(&abs) else {
                continue;
            };
            let html = decode_text_bytes(&bytes, None, &hint);
            if !html.to_lowercase().contains("<img") {
                continue;
            }
            for t in tokenize(&html, true) {
                if t.kind != crate::html_lite::HtmlTokenType::StartTag || t.name != "img" {
                    continue;
                }
                let src = t.attr("src").trim().to_string();
                if src.is_empty() || src.to_lowercase().starts_with("data:") {
                    continue;
                }
                let split = split_href(&src);
                if split.path.is_empty() {
                    continue;
                }
                let r = resolve_book_uri(&loaded.root_path, doc_rel, &split.path, true);
                if !r.ok || !r.exists || r.external || r.escaped_root {
                    continue;
                }
                let suffix = Path::new(&r.rel_path)
                    .extension()
                    .map(|e| e.to_string_lossy().to_string())
                    .unwrap_or_default();
                if !is_allowed_ext(&suffix) {
                    continue;
                }
                let meta = format!(
                    "{} {} {}",
                    src,
                    t.attr("alt"),
                    format!("{} {}", t.attr("class"), t.attr("id"))
                )
                .to_lowercase();
                let coverish = ["cover", "omslag", "front", "titel", "title"]
                    .iter()
                    .any(|k| meta.contains(k));
                let priority = if coverish { 0 } else { 1 };
                images.push((
                    priority,
                    *doc_score,
                    doc_rel.clone(),
                    r.rel_path.clone(),
                    format!("{}#{}", doc_rel, src),
                ));
            }
        }
        images.sort_by(|a, b| {
            if a.0 != b.0 {
                a.0.cmp(&b.0)
            } else if a.1 != b.1 {
                a.1.cmp(&b.1)
            } else if a.4 == b.4 {
                std::cmp::Ordering::Equal
            } else if natural_less(&a.4, &b.4) {
                std::cmp::Ordering::Less
            } else {
                std::cmp::Ordering::Greater
            }
        });
        for (_, _, _, rel, detail) in images {
            if let Ok(img) =
                load_validated_image(&root.join(&rel).to_string_lossy(), &CoverLimits::default())
            {
                let png = encode_png(&img);
                if !png.is_empty() {
                    return Some(crate::models::CoverCandidate {
                        data: png,
                        source: "title".to_string(),
                        detail,
                    });
                }
            }
        }
        None
    }

    pub fn detect_embedded_audio_cover(
        &self,
        loaded: &LoadedBook,
    ) -> Option<crate::models::CoverCandidate> {
        let mut checked: HashSet<String> = HashSet::new();
        for p in &loaded.timeline.phrases {
            for clip in &p.clips {
                if clip.source.is_empty() || !checked.insert(clip.source.clone()) {
                    continue;
                }
                let abs = Path::new(&loaded.root_path).join(&clip.source);
                if !abs.exists() {
                    continue;
                }
                let Ok(mut f) = fs::File::open(&abs) else {
                    continue;
                };
                let mut head = vec![0u8; 64 * 1024];
                let n = std::io::Read::read(&mut f, &mut head).unwrap_or(0);
                head.truncate(n);
                if !has_embedded_cover_marker(&head) {
                    continue;
                }
                let out = external_command("ffmpeg")
                    .args(["-hide_banner", "-loglevel", "error", "-nostdin", "-i"])
                    .arg(&abs)
                    .args([
                        "-map",
                        "0:v:0",
                        "-frames:v",
                        "1",
                        "-f",
                        "image2pipe",
                        "-vcodec",
                        "png",
                        "-",
                    ])
                    .stdin(Stdio::null())
                    .output();
                if let Ok(o) = out {
                    if !o.stdout.is_empty() {
                        if let Ok(img) = validate_image_bytes(&o.stdout, &CoverLimits::default()) {
                            let png = encode_png(&img);
                            if !png.is_empty() {
                                return Some(crate::models::CoverCandidate {
                                    data: png,
                                    source: "audio".to_string(),
                                    detail: clip.source.clone(),
                                });
                            }
                        }
                    }
                }
            }
        }
        None
    }

    pub fn detect_cover(&self, loaded: &LoadedBook) -> Option<crate::models::CoverCandidate> {
        if let Some(c) = self.detect_package_cover(loaded) {
            return Some(c);
        }
        if let Some(c) = self.detect_title_document_cover(loaded) {
            return Some(c);
        }
        self.detect_embedded_audio_cover(loaded)
    }
}

fn has_embedded_cover_marker(head: &[u8]) -> bool {
    let lower = String::from_utf8_lossy(head).to_lowercase();
    if lower.contains("apic") || lower.contains("pict") || lower.contains("covr") {
        return true;
    }
    if head.len() >= 16 && &head[0..3] == b"ID3" && head[3] == 2 {
        let tail = String::from_utf8_lossy(&head[10..]).to_lowercase();
        if tail.contains("pic") {
            return true;
        }
    }
    false
}
