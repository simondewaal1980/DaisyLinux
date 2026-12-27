use crate::models::{Book, CoverSearchQuery};

pub fn cover_search_query_for_book(book: &Book) -> CoverSearchQuery {
    CoverSearchQuery {
        title: book.title.clone(),
        author: book.authors.first().cloned().unwrap_or_default(),
        language: book.language.clone(),
    }
}

pub fn cover_search_url_for_book(book: &Book) -> String {
    cover_search_query_for_book(book).google_images_url()
}

pub fn cover_search_notice_text() -> String {
    "Bij het zoeken naar een omslag worden de titel en auteur van dit boek als zoekterm naar Google verstuurd. Er wordt pas gezocht nadat je dit bevestigt. Google kan toestemmings-, cookie- of captchapagina's tonen; handel die zelf af in de browser. DaisyLinux omzeilt geen blokkades en downloadt nooit automatisch zoekresultaten.".to_string()
}

pub fn is_likely_google_thumbnail(url: &str) -> bool {
    let rest = url.split_once("://").map(|(_, r)| r).unwrap_or(url);
    let (host_port, path) = match rest.find('/') {
        Some(i) => (&rest[..i], &rest[i..]),
        None => (rest, ""),
    };
    let host = host_port.split(':').next().unwrap_or("").to_lowercase();
    let path_lower = path.to_lowercase();
    if host.contains("gstatic.com") && (host.contains("encrypted-tbn") || host.contains("tbn")) {
        return true;
    }
    if (host == "google.com" || host.ends_with(".google.com")) && path_lower.contains("/imgres") {
        return true;
    }
    false
}

fn is_http_url(value: &str) -> bool {
    let lower = value.trim().to_lowercase();
    lower.starts_with("http://") || lower.starts_with("https://")
}

fn query_parameter(url: &str, name: &str) -> Option<String> {
    let query = url.split_once('?')?.1;
    let query = query.split('#').next().unwrap_or(query);
    for part in query.split('&') {
        let (key, value) = part.split_once('=').unwrap_or((part, ""));
        if key.eq_ignore_ascii_case(name) && !value.is_empty() {
            return Some(value.to_string());
        }
    }
    None
}

fn url_path_lower(url: &str) -> String {
    let rest = url.split_once("://").map(|(_, r)| r).unwrap_or(url);
    let rest = rest.split('#').next().unwrap_or(rest);
    let rest = rest.split('?').next().unwrap_or(rest);
    let path = rest.find('/').map(|i| &rest[i..]).unwrap_or("");
    path.to_lowercase()
}

/// Bepaalt de bronafbeelding voor "Bronafbeelding openen" in de omslagzoeker.
/// Google Afbeeldingen-links kunnen de oorspronkelijke afbeelding in de
/// `imgurl`-queryparameter hebben; daarnaast accepteren we directe
/// afbeeldings-URL's en weigeren we Google-thumbnails als bron.
pub fn source_image_url(anchor_url: &str, media_url: &str) -> Option<String> {
    let anchor = anchor_url.trim();
    let media = media_url.trim();
    let mut source = String::new();
    if is_http_url(anchor) {
        if let Some(raw) = query_parameter(anchor, "imgurl") {
            let decoded = crate::percent_decode(&raw);
            let decoded = decoded.trim();
            if is_http_url(decoded) {
                source = decoded.to_string();
            } else {
                let twice = crate::percent_decode(decoded);
                let twice = twice.trim();
                if is_http_url(twice) {
                    source = twice.to_string();
                }
            }
        } else if !is_likely_google_thumbnail(anchor) {
            let path = url_path_lower(anchor);
            if !path.contains("/imgres")
                && !path.contains("/search")
                && (path.ends_with(".jpg")
                    || path.ends_with(".jpeg")
                    || path.ends_with(".png")
                    || path.ends_with(".webp"))
            {
                source = anchor.to_string();
            }
        }
    }
    if !is_http_url(&source) && is_http_url(media) && !is_likely_google_thumbnail(media) {
        source = media.to_string();
    }
    if is_http_url(&source) {
        Some(source)
    } else {
        None
    }
}
