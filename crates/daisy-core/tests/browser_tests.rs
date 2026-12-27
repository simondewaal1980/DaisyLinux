mod support;

use daisy_core::browser::cover_search::*;
use daisy_core::browser::download_manager::*;
use daisy_core::browser::start_page::*;
use daisy_core::catalog::Catalog;
use daisy_core::cover_manager::{load_validated_image, CoverLimits, CoverManager};
use daisy_core::import_service::ImportService;
use daisy_core::models::{Book, DtbType};
use std::cell::RefCell;
use std::collections::HashMap;
use std::fs;
use std::io::{Read, Write};
use std::net::TcpListener;
use std::path::Path;
use std::rc::Rc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread::JoinHandle;
use std::time::Duration;
use support::*;

struct Route {
    status: u16,
    content_type: String,
    body: Vec<u8>,
    location: String,
}

struct LocalHttpServer {
    port: u16,
    requests: Arc<Mutex<Vec<String>>>,
    stop: Arc<AtomicBool>,
    handle: Option<JoinHandle<()>>,
}

impl LocalHttpServer {
    fn start(routes: HashMap<String, Route>) -> Self {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        listener.set_nonblocking(true).unwrap();
        let port = listener.local_addr().unwrap().port();
        let requests = Arc::new(Mutex::new(Vec::new()));
        let stop = Arc::new(AtomicBool::new(false));
        let requests2 = requests.clone();
        let stop2 = stop.clone();
        let handle = std::thread::spawn(move || {
            while !stop2.load(Ordering::SeqCst) {
                match listener.accept() {
                    Ok((mut stream, _)) => {
                        let _ = stream.set_read_timeout(Some(Duration::from_secs(2)));
                        let mut buf = Vec::new();
                        let mut tmp = [0u8; 1024];
                        loop {
                            let n = match stream.read(&mut tmp) {
                                Ok(0) => break,
                                Ok(n) => n,
                                Err(_) => break,
                            };
                            buf.extend_from_slice(&tmp[..n]);
                            if buf.windows(4).any(|w| w == b"\r\n\r\n") {
                                break;
                            }
                        }
                        let text = String::from_utf8_lossy(&buf);
                        let first = text.lines().next().unwrap_or("");
                        let path = first.split_whitespace().nth(1).unwrap_or("/").to_string();
                        let path = path.split('?').next().unwrap_or("/").to_string();
                        requests2.lock().unwrap().push(path.clone());
                        let route = routes.get(&path);
                        let (status, ctype, body, location) = match route {
                            Some(r) => (
                                r.status,
                                r.content_type.clone(),
                                r.body.clone(),
                                r.location.clone(),
                            ),
                            None => (
                                404,
                                "text/plain".to_string(),
                                b"not found".to_vec(),
                                String::new(),
                            ),
                        };
                        let mut resp = format!(
                            "HTTP/1.1 {} {}\r\nContent-Type: {}\r\nContent-Length: {}\r\n",
                            status,
                            if status == 200 {
                                "OK"
                            } else if status == 302 {
                                "Found"
                            } else {
                                "Not Found"
                            },
                            ctype,
                            body.len()
                        );
                        if !location.is_empty() {
                            resp.push_str(&format!("Location: {}\r\n", location));
                        }
                        resp.push_str("Connection: close\r\n\r\n");
                        let _ = stream.write_all(resp.as_bytes());
                        let _ = stream.write_all(&body);
                        let _ = stream.flush();
                    }
                    Err(ref e) if e.kind() == std::io::ErrorKind::WouldBlock => {
                        std::thread::sleep(Duration::from_millis(1));
                    }
                    Err(_) => break,
                }
            }
        });
        Self {
            port,
            requests,
            stop,
            handle: Some(handle),
        }
    }
    fn url(&self, path: &str) -> String {
        format!("http://127.0.0.1:{}{}", self.port, path)
    }
}

impl Drop for LocalHttpServer {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::SeqCst);
        if let Some(h) = self.handle.take() {
            let _ = h.join();
        }
    }
}

fn test_env(
    tmp: &Path,
) -> (
    Rc<RefCell<Catalog>>,
    Rc<CoverManager>,
    Rc<ImportService>,
    String,
    String,
    String,
) {
    let appdata = tmp.join("appdata");
    let books_dir = tmp.join("library/books");
    let staging_dir = tmp.join("cache/staging");
    let downloads_dir = tmp.join("cache/downloads");
    let catalog = Rc::new(RefCell::new(Catalog::new()));
    catalog
        .borrow_mut()
        .open(appdata.join("catalog.sqlite").to_str().unwrap())
        .unwrap();
    let covers = Rc::new(CoverManager::new(appdata.to_str().unwrap()));
    let svc = Rc::new(ImportService::new(
        catalog.clone(),
        covers.clone(),
        books_dir.to_str().unwrap(),
        staging_dir.to_str().unwrap(),
    ));
    (
        catalog,
        covers,
        svc,
        staging_dir.to_string_lossy().to_string(),
        downloads_dir.to_string_lossy().to_string(),
        books_dir.to_string_lossy().to_string(),
    )
}

fn event_spy(dm: &mut DownloadManager) -> Arc<Mutex<Vec<DownloadEvent>>> {
    let events = Arc::new(Mutex::new(Vec::new()));
    let e2 = events.clone();
    dm.add_listener(move |e| e2.lock().unwrap().push(e.clone()));
    events
}

fn count_completed(events: &Arc<Mutex<Vec<DownloadEvent>>>) -> usize {
    events
        .lock()
        .unwrap()
        .iter()
        .filter(|e| matches!(e, DownloadEvent::Completed(_)))
        .count()
}

#[test]
fn start_page_and_cover_search_helpers() {
    let links = online_library_links();
    assert_eq!(links.len(), 3);
    let urls: Vec<&str> = links.iter().map(|l| l.url.as_str()).collect();
    assert!(urls.contains(&"https://www.passendlezen.nl/"));
    assert!(urls.contains(&"https://www.accessiblebooksconsortium.org/en/globalbooks"));
    assert!(urls.contains(&"https://www.abcglobalbooks.org/"));
    let html = start_page_html(false);
    for u in &urls {
        assert!(html.contains(u), "{}", u);
    }
    assert!(html.contains("lang=\"nl\""));
    assert!(!html.to_lowercase().contains("<script"));
    assert!(!html.to_lowercase().contains("<img"));
    assert!(html.contains("Passend Lezen"));
    assert!(html.contains("ABC Global Book Service"));
    assert!(!start_page_url().is_empty());

    let dark = start_page_html(true);
    for u in &urls {
        assert!(dark.contains(u));
    }
    assert!(dark.contains("color-scheme"));
    assert!(dark.contains("#17181a"));
    assert!(dark.contains("#f2f3f5"));
    assert!(dark.contains("#8ab4f8"));
    assert!(!dark.to_lowercase().contains("<script"));
    assert!(!dark.to_lowercase().contains("<img"));

    let mut book = Book::default();
    book.title = "De Test Titel".to_string();
    book.authors = vec!["Jan Jansen".to_string()];
    book.language = "nl".to_string();
    let q = cover_search_query_for_book(&book);
    assert_eq!(q.query_string(), "\"De Test Titel\" Jan Jansen boekomslag");
    let url = cover_search_url_for_book(&book);
    assert!(url.starts_with("https://www.google.com/search?"));
    assert!(url.contains("tbm=isch"));
    assert!(
        url.contains("De+Test+Titel")
            || url.contains("De%20Test%20Titel")
            || url.contains("De%20Test+Titel")
    );
    book.language = "en".to_string();
    assert_eq!(
        cover_search_query_for_book(&book).query_string(),
        "\"De Test Titel\" Jan Jansen book cover"
    );
    book.authors.clear();
    assert_eq!(
        cover_search_query_for_book(&book).query_string(),
        "\"De Test Titel\" book cover"
    );
    let notice = cover_search_notice_text();
    assert!(notice.contains("Google"));
    assert!(notice.to_lowercase().contains("titel"));
    assert!(notice.to_lowercase().contains("auteur"));
    assert!(is_likely_google_thumbnail(
        "https://encrypted-tbn0.gstatic.com/images?q=tbn:abc"
    ));
    assert!(is_likely_google_thumbnail(
        "https://www.google.com/imgres?imgurl=x"
    ));
    assert!(!is_likely_google_thumbnail("https://example.org/cover.jpg"));

    assert_eq!(
        source_image_url(
            "https://www.google.com/imgres?imgurl=https%3A%2F%2Fexample.org%2Fcover.jpg&x=1",
            "https://encrypted-tbn0.gstatic.com/images?q=tbn:abc"
        ),
        Some("https://example.org/cover.jpg".to_string())
    );
    assert_eq!(
        source_image_url("", "https://example.org/cover.jpg"),
        Some("https://example.org/cover.jpg".to_string())
    );
    assert_eq!(
        source_image_url("https://example.org/page", "https://example.org/cover.jpg"),
        Some("https://example.org/cover.jpg".to_string())
    );
    assert_eq!(
        source_image_url(
            "https://example.org/page",
            "https://encrypted-tbn0.gstatic.com/images?q=tbn:abc"
        ),
        None
    );
    assert_eq!(
        source_image_url(
            "https://example.org/other.png",
            "https://encrypted-tbn0.gstatic.com/images?q=tbn:abc"
        ),
        Some("https://example.org/other.png".to_string())
    );
}

#[test]
fn http_download_book_import() {
    let tmp = tempfile::tempdir().unwrap();
    let opts = SyntheticBookOptions {
        title: "Gedownload Boek".to_string(),
        package_cover: true,
        ..Default::default()
    };
    let src = tmp.path().join("src/book");
    write_synthetic_book(&src, &opts);
    let zip_path = tmp.path().join("good.zip");
    assert!(write_zip(
        &zip_path,
        &collect_zip_entries(&src, "Gedownload"),
        true
    ));
    let zip_bytes = fs::read(&zip_path).unwrap();

    let mut routes = HashMap::new();
    routes.insert(
        "/good.zip".to_string(),
        Route {
            status: 200,
            content_type: "application/zip".to_string(),
            body: zip_bytes,
            location: String::new(),
        },
    );
    routes.insert(
        "/redirect".to_string(),
        Route {
            status: 302,
            content_type: "text/plain".to_string(),
            body: Vec::new(),
            location: "/good.zip".to_string(),
        },
    );
    let server = LocalHttpServer::start(routes);

    let (catalog, covers, svc, staging_dir, downloads_dir, _) = test_env(tmp.path());
    let mut dm = DownloadManager::new(Some(svc), covers, &staging_dir, &downloads_dir);
    let events = event_spy(&mut dm);

    let id = dm.start_download(
        &server.url("/good.zip"),
        "../../evil.zip",
        DownloadPurpose::Book,
    );
    assert!(!id.is_empty());
    let job = dm.job(&id).unwrap();
    assert_eq!(job.safe_name, "evil.zip");
    assert!(job.staging_path.starts_with(&staging_dir));
    assert!(!job.staging_path.contains(".."));
    let job = dm.job(&id).unwrap();
    assert_eq!(job.state, DownloadState::Completed, "{}", job.message);
    assert!(!job.book_id.is_empty());
    assert_eq!(
        events
            .lock()
            .unwrap()
            .iter()
            .filter(|e| matches!(e, DownloadEvent::BookImportFinished(_, true, _, _)))
            .count(),
        1
    );
    assert_eq!(catalog.borrow().all_books().len(), 1);
    assert_eq!(catalog.borrow().all_books()[0].title, "Gedownload Boek");
    let lib = catalog.borrow().all_books()[0].library_path.clone();
    assert!(Path::new(&lib).join("ncc.html").exists());
    assert!(!Path::new(&job.staging_dir).exists());
    assert!(!Path::new(&downloads_dir).join("evil.zip").exists());
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());

    let before = count_completed(&events);
    let id2 = dm.start_download(&server.url("/redirect"), "book.zip", DownloadPurpose::Book);
    assert!(!id2.is_empty());
    assert!(count_completed(&events) > before);
    let job2 = dm.job(&id2).unwrap();
    assert_eq!(job2.state, DownloadState::Completed);
    assert!(
        job2.message.to_lowercase().contains("al in de bibliotheek")
            || job2.message.to_lowercase().contains("geïmporteerd")
    );
    assert_eq!(catalog.borrow().all_books().len(), 1);
    assert!(server
        .requests
        .lock()
        .unwrap()
        .contains(&"/redirect".to_string()));
    assert!(server
        .requests
        .lock()
        .unwrap()
        .contains(&"/good.zip".to_string()));
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());
}

#[test]
fn http_download_content_sniffing_and_errors() {
    let tmp = tempfile::tempdir().unwrap();
    let src = tmp.path().join("src/book");
    write_synthetic_book(
        &src,
        &SyntheticBookOptions {
            title: "Als PNG verpakt".to_string(),
            r#type: DtbType::AudioOnly,
            ..Default::default()
        },
    );
    let zip_path = tmp.path().join("actuallyzip.png");
    assert!(write_zip(&zip_path, &collect_zip_entries(&src, ""), true));
    let zip_bytes = fs::read(&zip_path).unwrap();

    let epub_path = tmp.path().join("book.epub");
    assert!(write_zip(
        &epub_path,
        &[
            ZipSpec::file("mimetype", b"application/epub+zip".to_vec()),
            ZipSpec::file("META-INF/container.xml", b"<container/>".to_vec()),
        ],
        true
    ));
    let epub_bytes = fs::read(&epub_path).unwrap();

    let mut routes = HashMap::new();
    routes.insert(
        "/actuallyzip.png".to_string(),
        Route {
            status: 200,
            content_type: "image/png".to_string(),
            body: zip_bytes,
            location: String::new(),
        },
    );
    routes.insert(
        "/book.epub".to_string(),
        Route {
            status: 200,
            content_type: "application/epub+zip".to_string(),
            body: epub_bytes,
            location: String::new(),
        },
    );
    routes.insert(
        "/notes.txt".to_string(),
        Route {
            status: 200,
            content_type: "text/plain".to_string(),
            body: b"hello notes".to_vec(),
            location: String::new(),
        },
    );
    let server = LocalHttpServer::start(routes);

    let (catalog, covers, svc, staging_dir, downloads_dir, _) = test_env(tmp.path());
    let mut dm = DownloadManager::new(Some(svc), covers, &staging_dir, &downloads_dir);
    let events = event_spy(&mut dm);

    let id = dm.start_download(
        &server.url("/actuallyzip.png"),
        "cover.png",
        DownloadPurpose::Book,
    );
    let j = dm.job(&id).unwrap();
    assert_eq!(j.state, DownloadState::Completed, "{}", j.message);
    assert!(!j.book_id.is_empty());
    assert_eq!(catalog.borrow().all_books().len(), 1);
    assert_eq!(catalog.borrow().all_books()[0].title, "Als PNG verpakt");

    let epub_id = dm.start_download(
        &server.url("/book.epub"),
        "../../download.epub",
        DownloadPurpose::Book,
    );
    let ej = dm.job(&epub_id).unwrap();
    assert_eq!(ej.state, DownloadState::Failed);
    assert!(
        ej.message.contains("Geen bruikbaar DAISY 2.02-bestand") || ej.message.contains("EPUB"),
        "{}",
        ej.message
    );
    assert!(!ej.saved_path.is_empty());
    assert!(Path::new(&ej.saved_path).exists());
    assert!(ej.saved_path.starts_with(&downloads_dir));
    assert!(!ej.saved_path.contains(".."));
    assert!(!Path::new(&ej.staging_dir).exists());
    assert_eq!(catalog.borrow().all_books().len(), 1);

    let txt_id = dm.start_download(
        &server.url("/notes.txt"),
        "../../notes.txt",
        DownloadPurpose::Book,
    );
    let tj = dm.job(&txt_id).unwrap();
    assert_eq!(tj.state, DownloadState::Failed);
    assert!(
        tj.message.contains("Geen bruikbaar DAISY 2.02-bestand"),
        "{}",
        tj.message
    );
    assert!(Path::new(&tj.saved_path).exists());
    assert!(tj.saved_path.ends_with(".txt"));
    assert_eq!(catalog.borrow().all_books().len(), 1);

    let miss_id = dm.start_download(
        &server.url("/missing.zip"),
        "missing.zip",
        DownloadPurpose::Book,
    );
    let mj = dm.job(&miss_id).unwrap();
    assert_eq!(mj.state, DownloadState::Failed);
    assert!(!mj.error.is_empty());
    assert!(!Path::new(&mj.staging_dir).exists());
    assert!(fs::read_dir(&staging_dir).unwrap().next().is_none());
    assert!(count_completed(&events) >= 4);

    assert!(dm
        .start_download("file:///etc/passwd", "x", DownloadPurpose::Book)
        .is_empty());
    assert!(dm
        .start_download("ftp://example.org/x", "x", DownloadPurpose::Book)
        .is_empty());
}

#[test]
fn http_download_cover_flow() {
    let tmp = tempfile::tempdir().unwrap();
    let png = make_png_bytes(150, 100, 4);
    let mut routes = HashMap::new();
    routes.insert(
        "/cover.png".to_string(),
        Route {
            status: 200,
            content_type: "image/png".to_string(),
            body: png.clone(),
            location: String::new(),
        },
    );
    routes.insert(
        "/cover.bin".to_string(),
        Route {
            status: 200,
            content_type: "application/octet-stream".to_string(),
            body: png.clone(),
            location: String::new(),
        },
    );
    routes.insert(
        "/cover.txt".to_string(),
        Route {
            status: 200,
            content_type: "text/plain".to_string(),
            body: b"not an image".to_vec(),
            location: String::new(),
        },
    );
    routes.insert(
        "/badaudio.mp3".to_string(),
        Route {
            status: 200,
            content_type: "audio/mpeg".to_string(),
            body: b"garbage".to_vec(),
            location: String::new(),
        },
    );
    let server = LocalHttpServer::start(routes);

    let (catalog, covers, svc, staging_dir, downloads_dir, _) = test_env(tmp.path());
    let mut dm = DownloadManager::new(Some(svc), covers, &staging_dir, &downloads_dir);
    let events = event_spy(&mut dm);

    let id = dm.start_download(
        &server.url("/cover.png"),
        "omslag.png",
        DownloadPurpose::Cover,
    );
    let j = dm.job(&id).unwrap();
    assert_eq!(j.state, DownloadState::Completed, "{}", j.message);
    assert!(Path::new(&j.staging_path).exists());
    assert_eq!(
        events
            .lock()
            .unwrap()
            .iter()
            .filter(|e| matches!(e, DownloadEvent::CoverReady(_, _)))
            .count(),
        1
    );
    assert_eq!(
        events
            .lock()
            .unwrap()
            .iter()
            .filter(|e| matches!(e, DownloadEvent::BookImportFinished(_, _, _, _)))
            .count(),
        0
    );
    assert!(catalog.borrow().all_books().is_empty());
    let img = load_validated_image(&j.staging_path, &CoverLimits::default()).unwrap();
    assert_eq!(image::GenericImageView::dimensions(&img), (150, 100));
    dm.cleanup_job_files(&id);
    assert!(!Path::new(&j.staging_dir).exists());

    let bin_id = dm.start_download(&server.url("/cover.bin"), "bla.zip", DownloadPurpose::Cover);
    let bj = dm.job(&bin_id).unwrap();
    assert_eq!(bj.state, DownloadState::Completed, "{}", bj.message);
    assert_eq!(
        events
            .lock()
            .unwrap()
            .iter()
            .filter(|e| matches!(e, DownloadEvent::CoverReady(_, _)))
            .count(),
        2
    );
    assert!(catalog.borrow().all_books().is_empty());
    dm.cleanup_job_files(&bin_id);

    let txt_id = dm.start_download(
        &server.url("/cover.txt"),
        "omslag.png",
        DownloadPurpose::Cover,
    );
    let tj = dm.job(&txt_id).unwrap();
    assert_eq!(tj.state, DownloadState::Failed);
    assert!(
        tj.message.contains("Geen geldige afbeelding")
            || tj.error.contains("Geen geldige afbeelding"),
        "msg={} err={}",
        tj.message,
        tj.error
    );
    assert!(!Path::new(&tj.staging_dir).exists());

    let aud_id = dm.start_download(
        &server.url("/badaudio.mp3"),
        "cover.png",
        DownloadPurpose::Cover,
    );
    let aj = dm.job(&aud_id).unwrap();
    assert_eq!(aj.state, DownloadState::Failed);
    assert!(!Path::new(&aj.staging_dir).exists());
    assert!(catalog.borrow().all_books().is_empty());
}

#[test]
fn http_download_redirect_and_cancel() {
    let tmp = tempfile::tempdir().unwrap();
    let appdata = tmp.path().join("appdata");
    let staging_dir = tmp
        .path()
        .join("cache/staging")
        .to_string_lossy()
        .to_string();
    let downloads_dir = tmp
        .path()
        .join("cache/downloads")
        .to_string_lossy()
        .to_string();
    let covers = Rc::new(CoverManager::new(appdata.to_str().unwrap()));
    let mut dm = DownloadManager::new(None, covers, &staging_dir, &downloads_dir);
    let events = event_spy(&mut dm);

    let id = dm.register_staging_download(
        "../../evil.png",
        DownloadPurpose::Cover,
        "https://example.org/x.png",
    );
    let job = dm.job(&id).unwrap();
    assert_eq!(job.safe_name, "evil.png");
    assert!(job.staging_path.starts_with(&staging_dir));
    assert!(Path::new(&job.staging_dir).exists());
    write_file(Path::new(&job.staging_path), &make_png_bytes(10, 10, 0));
    dm.update_progress(&id, 100, 100);
    dm.cancel_download(&id);
    assert_eq!(dm.job(&id).unwrap().state, DownloadState::Cancelled);
    assert!(!Path::new(&job.staging_dir).exists());
    assert!(events
        .lock()
        .unwrap()
        .iter()
        .any(|e| matches!(e, DownloadEvent::CancelRequested(_))));

    let big_id = dm.register_staging_download("huge.png", DownloadPurpose::Cover, "");
    let bj = dm.job(&big_id).unwrap();
    write_file(Path::new(&bj.staging_path), b"x");
    let completed_before = count_completed(&events);
    let max = DownloadManager::max_download_bytes(DownloadPurpose::Cover);
    dm.update_progress(&big_id, max + 1, max + 100);
    assert_eq!(dm.job(&big_id).unwrap().state, DownloadState::Failed);
    assert!(dm.job(&big_id).unwrap().message.contains("te groot"));
    assert!(!Path::new(&bj.staging_dir).exists());
    assert_eq!(count_completed(&events), completed_before + 1);
}

#[test]
fn webengine_staging_integration() {
    let tmp = tempfile::tempdir().unwrap();
    let src = tmp.path().join("src/book");
    write_synthetic_book(
        &src,
        &SyntheticBookOptions {
            title: "WebEngine Boek".to_string(),
            r#type: DtbType::AudioOnly,
            ..Default::default()
        },
    );
    let zip_path = tmp.path().join("book.zip");
    assert!(write_zip(&zip_path, &collect_zip_entries(&src, ""), true));
    let zip_bytes = fs::read(&zip_path).unwrap();

    let (catalog, covers, svc, staging_dir, downloads_dir, _) = test_env(tmp.path());
    let mut dm = DownloadManager::new(Some(svc), covers, &staging_dir, &downloads_dir);
    let events = event_spy(&mut dm);

    let cover_job = dm.register_staging_download(
        "bron-afbeelding.png",
        DownloadPurpose::Cover,
        "https://www.google.com/imgres?x=1",
    );
    let cj = dm.job(&cover_job).unwrap();
    write_file(Path::new(&cj.staging_path), &make_png_bytes(80, 80, 7));
    dm.update_progress(&cover_job, 1000, 1000);
    dm.finish_download(&cover_job, true, "");
    assert_eq!(dm.job(&cover_job).unwrap().state, DownloadState::Completed);
    assert_eq!(
        events
            .lock()
            .unwrap()
            .iter()
            .filter(|e| matches!(e, DownloadEvent::CoverReady(_, _)))
            .count(),
        1
    );
    assert!(Path::new(&dm.job(&cover_job).unwrap().staging_path).exists());
    assert!(catalog.borrow().all_books().is_empty());
    dm.cleanup_job_files(&cover_job);

    let book_job = dm.register_staging_download("boek.zip", DownloadPurpose::Book, "");
    let bj = dm.job(&book_job).unwrap();
    write_file(Path::new(&bj.staging_path), &zip_bytes);
    dm.update_progress(&book_job, zip_bytes.len() as i64, zip_bytes.len() as i64);
    dm.finish_download(&book_job, true, "");
    assert_eq!(dm.job(&book_job).unwrap().state, DownloadState::Completed);
    assert_eq!(
        events
            .lock()
            .unwrap()
            .iter()
            .filter(|e| matches!(e, DownloadEvent::BookImportFinished(_, true, _, _)))
            .count(),
        1
    );
    assert_eq!(catalog.borrow().all_books().len(), 1);
    assert_eq!(catalog.borrow().all_books()[0].title, "WebEngine Boek");
    assert!(!Path::new(&bj.staging_dir).exists());
    dm.finish_download(&book_job, true, "");
    assert_eq!(
        events
            .lock()
            .unwrap()
            .iter()
            .filter(|e| matches!(e, DownloadEvent::BookImportFinished(_, true, _, _)))
            .count(),
        1
    );
    assert_eq!(catalog.borrow().all_books().len(), 1);

    let fail_id = dm.register_staging_download("stuk.zip", DownloadPurpose::Book, "");
    let fj = dm.job(&fail_id).unwrap();
    write_file(Path::new(&fj.staging_path), b"partial");
    dm.finish_download(&fail_id, false, "verbinding verbroken");
    assert_eq!(dm.job(&fail_id).unwrap().state, DownloadState::Failed);
    assert!(dm
        .job(&fail_id)
        .unwrap()
        .message
        .contains("verbinding verbroken"));
    assert!(!Path::new(&fj.staging_dir).exists());
}

#[test]
fn stale_staging_cleanup() {
    let tmp = tempfile::tempdir().unwrap();
    let appdata = tmp.path().join("appdata");
    let staging_dir = tmp
        .path()
        .join("cache/staging")
        .to_string_lossy()
        .to_string();
    let downloads_dir = tmp
        .path()
        .join("cache/downloads")
        .to_string_lossy()
        .to_string();
    write_file(
        Path::new(&staging_dir)
            .join("downloads/stale-job/partial.bin")
            .as_path(),
        b"partial",
    );
    write_file(
        Path::new(&staging_dir)
            .join("downloads/stale-job/nested/more.bin")
            .as_path(),
        b"partial",
    );
    let covers = Rc::new(CoverManager::new(appdata.to_str().unwrap()));
    {
        let mut dm = DownloadManager::new(None, covers, &staging_dir, &downloads_dir);
        assert!(!Path::new(&staging_dir).join("downloads/stale-job").exists());
        let id = dm.register_staging_download("omslag.png", DownloadPurpose::Cover, "");
        let job = dm.job(&id).unwrap();
        write_file(Path::new(&job.staging_path), &make_png_bytes(20, 20, 0));
        dm.update_progress(&id, 100, 100);
        dm.finish_download(&id, true, "");
        assert!(Path::new(&job.staging_dir).exists());
    }
    assert!(
        !Path::new(&staging_dir).join("downloads").exists()
            || fs::read_dir(Path::new(&staging_dir).join("downloads"))
                .unwrap()
                .next()
                .is_none()
    );
}
