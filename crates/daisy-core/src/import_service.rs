use crate::audio::decoder::FfmpegDecoder;
use crate::book_loader::{load_book_package, LoadedBook};
use crate::catalog::Catalog;
use crate::cover_manager::{validate_image_bytes, CoverLimits, CoverManager};
use crate::importer::{remove_staging, stage_path};
use crate::models::{Book, Diagnostic, Severity};
use crate::package_resolver::PackageAnalysis;
use std::cell::RefCell;
use std::fs;
use std::path::{Component, Path, PathBuf};
use std::rc::Rc;

pub type Chooser = Box<dyn Fn(&[String]) -> Vec<usize>>;

#[derive(Debug, Clone, Default)]
pub struct ImportResult {
    pub ok: bool,
    pub duplicate: bool,
    pub cancelled: bool,
    pub needs_choice: bool,
    pub partial_selection: bool,
    pub error: String,
    pub message: String,
    pub book_id: String,
    pub imported_book_ids: Vec<String>,
    pub candidate_titles: Vec<String>,
}

pub struct ImportService {
    catalog: Rc<RefCell<Catalog>>,
    covers: Rc<CoverManager>,
    books_dir: String,
    staging_dir: String,
}

fn clean_slashes(p: &str) -> String {
    p.replace('\\', "/")
}

fn absolute_clean(path: &str) -> String {
    let pb = PathBuf::from(path);
    let abs = if pb.is_absolute() {
        pb
    } else {
        std::env::current_dir().map(|c| c.join(&pb)).unwrap_or(pb)
    };
    let mut parts: Vec<Component> = Vec::new();
    for c in abs.components() {
        match c {
            Component::CurDir => {}
            Component::ParentDir => {
                if parts.len() > 1 {
                    parts.pop();
                }
            }
            other => parts.push(other),
        }
    }
    PathBuf::from_iter(parts).to_string_lossy().to_string()
}

fn copy_tree_regular(src_dir: &Path, dest_dir: &Path) -> Result<(), String> {
    if !src_dir.exists() {
        return Err(format!("bronmap niet gevonden: {}", src_dir.display()));
    }
    fs::create_dir_all(dest_dir)
        .map_err(|_| format!("kan doelmap niet aanmaken: {}", dest_dir.display()))?;
    let mut stack = vec![src_dir.to_path_buf()];
    while let Some(dir) = stack.pop() {
        let Ok(rd) = fs::read_dir(&dir) else {
            continue;
        };
        for e in rd.flatten() {
            let p = e.path();
            let rel = p
                .strip_prefix(src_dir)
                .map(|r| r.to_string_lossy().to_string())
                .unwrap_or_default();
            let meta =
                fs::symlink_metadata(&p).map_err(|_| format!("kan bron niet lezen: {}", rel))?;
            if meta.file_type().is_symlink() {
                return Err("symbolische koppeling geweigerd tijdens verplaatsen".to_string());
            }
            let dst = dest_dir.join(&rel);
            if meta.is_dir() {
                fs::create_dir_all(&dst)
                    .map_err(|_| format!("kan map niet aanmaken: {}", dst.display()))?;
                stack.push(p);
            } else if meta.is_file() {
                if let Some(parent) = dst.parent() {
                    fs::create_dir_all(parent)
                        .map_err(|_| format!("kan map niet aanmaken: {}", parent.display()))?;
                }
                fs::copy(&p, &dst).map_err(|_| format!("kan bestand niet kopiëren: {}", rel))?;
            } else {
                return Err("onregelmatig bestand geweigerd tijdens verplaatsen".to_string());
            }
        }
    }
    Ok(())
}

impl ImportService {
    pub fn new(
        catalog: Rc<RefCell<Catalog>>,
        covers: Rc<CoverManager>,
        library_books_dir: &str,
        staging_dir: &str,
    ) -> Self {
        Self {
            catalog,
            covers,
            books_dir: clean_slashes(library_books_dir),
            staging_dir: clean_slashes(staging_dir),
        }
    }

    pub fn library_books_dir(&self) -> String {
        self.books_dir.clone()
    }
    pub fn staging_dir(&self) -> String {
        self.staging_dir.clone()
    }
    pub fn catalog(&self) -> Rc<RefCell<Catalog>> {
        self.catalog.clone()
    }
    pub fn covers(&self) -> Rc<CoverManager> {
        self.covers.clone()
    }

    fn remove_directory_safe(&self, dir: &str) -> bool {
        if dir.is_empty() {
            return false;
        }
        let books_clean = absolute_clean(&self.books_dir);
        let dir_clean = absolute_clean(dir);
        if books_clean.is_empty() || !dir_clean.starts_with(&format!("{}/", books_clean)) {
            return false;
        }
        fs::remove_dir_all(&dir_clean).is_ok()
    }

    fn move_book_directory(&self, source_dir: &str, dest_dir: &str) -> Result<(), String> {
        let src = Path::new(source_dir);
        let dst = Path::new(dest_dir);
        if let Some(parent) = dst.parent() {
            fs::create_dir_all(parent)
                .map_err(|_| "kan bibliotheekmap niet aanmaken".to_string())?;
        }
        if dst.exists() {
            if !self.remove_directory_safe(dest_dir) {
                return Err(format!(
                    "bestaande doelmap kon niet worden opgeruimd: {}",
                    dest_dir
                ));
            }
        }
        if fs::rename(src, dst).is_ok() {
            return Ok(());
        }
        copy_tree_regular(src, dst)
    }

    fn write_diagnostics(&self, dest_dir: &str, loaded: &LoadedBook) {
        let daisy_dir = Path::new(dest_dir).join(".daisy");
        if fs::create_dir_all(&daisy_dir).is_err() {
            return;
        }
        let diags: Vec<serde_json::Value> = loaded
            .diagnostics
            .iter()
            .map(|d| {
                serde_json::json!({
                    "severity": d.severity.label(),
                    "code": d.code,
                    "message": d.message,
                    "file": d.file,
                    "phraseIndex": d.phrase_index,
                })
            })
            .collect();
        let root = serde_json::json!({
            "title": loaded.book.title,
            "contentHash": loaded.book.content_hash,
            "diagnostics": diags,
        });
        if let Ok(text) = serde_json::to_string_pretty(&root) {
            let _ = fs::write(daisy_dir.join("diagnostics.json"), text);
        }
    }

    fn import_book_root(&self, book_abs_root: &str, aggregate: &mut ImportResult) -> ImportResult {
        let mut result = ImportResult::default();
        if !self.catalog.borrow().is_open() {
            result.error = "catalogus is niet geopend".to_string();
            return result;
        }
        let mut loaded = load_book_package(book_abs_root, "", true);
        if !loaded.valid {
            result.error = if loaded.error.is_empty() {
                "het pakket is geen geldig DAISY 2.02-boek".to_string()
            } else {
                loaded.error.clone()
            };
            return result;
        }
        let existing = self
            .catalog
            .borrow()
            .book_exists_by_hash(&loaded.book.content_hash);
        if let Some(existing_id) = existing {
            result.ok = true;
            result.duplicate = true;
            result.book_id = existing_id.clone();
            result.message =
                "Dit boek staat al in de bibliotheek en is niet opnieuw geïmporteerd.".to_string();
            aggregate.duplicate = true;
            if aggregate.book_id.is_empty() {
                aggregate.book_id = existing_id;
            }
            if aggregate.message.is_empty() {
                aggregate.message = result.message.clone();
            }
            return result;
        }

        let dest_dir = Path::new(&self.books_dir)
            .join(&loaded.book.id)
            .to_string_lossy()
            .to_string();
        if let Err(err) = self.move_book_directory(book_abs_root, &dest_dir) {
            result.error = format!(
                "boek kon niet naar de bibliotheek worden verplaatst: {}",
                err
            );
            return result;
        }
        let cleanup_moved = || {
            self.remove_directory_safe(&dest_dir);
            self.covers.remove_covers(&loaded.book.id);
        };
        loaded.root_path = dest_dir.clone();
        loaded.book.library_path = dest_dir.clone();

        let mut checked_audio: std::collections::HashSet<String> = std::collections::HashSet::new();
        for (pi, phrase) in loaded.timeline.phrases.iter().enumerate() {
            for clip in &phrase.clips {
                if clip.source.is_empty() {
                    continue;
                }
                let key = clip.source.to_lowercase();
                if !checked_audio.insert(key) {
                    continue;
                }
                let abs_path = Path::new(&dest_dir).join(&clip.source);
                if !abs_path.exists() {
                    continue;
                }
                if let Err(probe_error) = FfmpegDecoder::check_playable(&abs_path.to_string_lossy())
                {
                    loaded.diagnostics.push(Diagnostic::new(
                        Severity::Warning,
                        "unsupported-codec",
                        format!("Niet-afspeelbare audio in {}: {}", clip.source, probe_error),
                        &clip.source,
                        pi as i32,
                    ));
                }
            }
        }
        loaded.book.warnings.clear();
        for d in &loaded.diagnostics {
            if d.severity != Severity::Info {
                loaded
                    .book
                    .warnings
                    .push(format!("{}: {}", d.code, d.message));
            }
        }

        let mut cover_ok = false;
        if let Some(candidate) = self.covers.detect_cover(&loaded) {
            if let Ok(img) = validate_image_bytes(&candidate.data, &CoverLimits::default()) {
                if let Ok(saved) =
                    self.covers
                        .apply_cover_image(&loaded.book, &img, &candidate.source, true)
                {
                    loaded.book.cover_path = saved;
                    loaded.book.cover_source = candidate.source.clone();
                    loaded.book.original_cover_path =
                        self.covers.original_cover_path_for(&loaded.book.id);
                    cover_ok = true;
                }
            }
        }
        if !cover_ok {
            match self.covers.apply_generated_cover(&loaded.book) {
                Ok(saved) => {
                    loaded.book.cover_path = saved;
                    loaded.book.cover_source = "generated".to_string();
                    loaded.book.original_cover_path.clear();
                }
                Err(err) => {
                    cleanup_moved();
                    result.error = format!("omslag kon niet worden aangemaakt: {}", err);
                    return result;
                }
            }
        }
        self.write_diagnostics(&dest_dir, &loaded);
        if let Err(err) = self.catalog.borrow().upsert_book(&loaded.book) {
            cleanup_moved();
            result.error = format!("boek kon niet in de catalogus worden opgenomen: {}", err);
            return result;
        }
        result.ok = true;
        result.book_id = loaded.book.id.clone();
        result.message = format!("Boek geïmporteerd: {}", loaded.book.title);
        aggregate.imported_book_ids.push(loaded.book.id.clone());
        aggregate.book_id = loaded.book.id.clone();
        result
    }

    pub fn import_staged(
        &self,
        staging_dir: &str,
        analysis: &PackageAnalysis,
        chooser: Option<&Chooser>,
    ) -> ImportResult {
        let _ = staging_dir;
        let mut aggregate = ImportResult::default();
        if !analysis.ok {
            aggregate.error = analysis.error.clone();
            return aggregate;
        }
        let mut selected_roots: Vec<String> = Vec::new();
        if analysis.candidate_roots.len() > 1 {
            let Some(chooser) = chooser else {
                aggregate.needs_choice = true;
                aggregate.candidate_titles = analysis.candidate_titles.clone();
                aggregate.message =
                    "Het archief bevat meerdere boeken; maak een keuze.".to_string();
                return aggregate;
            };
            let choice = chooser(&analysis.candidate_titles);
            if choice.is_empty() {
                aggregate.cancelled = true;
                aggregate.message = "Importeren geannuleerd.".to_string();
                return aggregate;
            }
            let mut used = std::collections::HashSet::new();
            for idx in choice {
                if idx >= analysis.candidate_roots.len() || !used.insert(idx) {
                    continue;
                }
                selected_roots.push(analysis.candidate_roots[idx].clone());
            }
            if selected_roots.is_empty() {
                aggregate.error = "geen geldige boekkeuze gemaakt".to_string();
                return aggregate;
            }
            aggregate.partial_selection = selected_roots.len() < analysis.candidate_roots.len();
        } else {
            selected_roots.push(analysis.root_dir.clone());
        }

        let mut errors: Vec<String> = Vec::new();
        let mut imported = 0;
        for root in &selected_roots {
            if !Path::new(root).exists() {
                errors.push("boekmap ontbreekt in staging".to_string());
                continue;
            }
            let r = self.import_book_root(root, &mut aggregate);
            if r.ok {
                if !r.duplicate {
                    imported += 1;
                }
            } else if !r.error.is_empty() {
                errors.push(r.error);
            }
        }
        if imported > 0 {
            aggregate.ok = true;
            aggregate.book_id = aggregate
                .imported_book_ids
                .first()
                .cloned()
                .unwrap_or_else(|| aggregate.book_id.clone());
            if aggregate.message.is_empty() || !aggregate.duplicate {
                if aggregate.imported_book_ids.len() == 1 {
                    aggregate.message = "Boek geïmporteerd.".to_string();
                } else {
                    aggregate.message = format!("{} boeken geïmporteerd.", imported);
                }
            }
        } else if aggregate.duplicate {
            aggregate.ok = true;
            if aggregate.message.is_empty() {
                aggregate.message = "Boek staat al in de bibliotheek.".to_string();
            }
        }
        if !errors.is_empty() {
            aggregate.error = errors.join("; ");
            if !aggregate.ok {
                aggregate.ok = false;
            }
        }
        aggregate
    }

    pub fn import_path(&self, path: &str, chooser: Option<&Chooser>) -> ImportResult {
        let mut result = ImportResult::default();
        if !self.catalog.borrow().is_open() {
            result.error = "catalogus is niet geopend".to_string();
            return result;
        }
        let staged = stage_path(
            path,
            &self.staging_dir,
            &crate::archive::ArchiveLimits::default(),
        );
        if !staged.ok {
            result.error = staged.error;
            return result;
        }
        let staging_dir = staged.staging_dir.clone();
        result = self.import_staged(&staging_dir, &staged.analysis, chooser);
        remove_staging(&staging_dir, &self.staging_dir);
        result
    }

    pub fn remove_book(&self, book: &Book) -> ImportResult {
        let mut result = ImportResult::default();
        if !self.catalog.borrow().is_open() {
            result.error = "catalogus is niet geopend".to_string();
            return result;
        }
        if book.id.is_empty() {
            result.error = "boek heeft geen ID".to_string();
            return result;
        }
        let path = absolute_clean(&book.library_path);
        let books_clean = absolute_clean(&self.books_dir);
        if path.is_empty() || !path.starts_with(&format!("{}/", books_clean)) {
            result.error =
                "boekmap ligt buiten de bibliotheekmap; verwijderen geweigerd".to_string();
            return result;
        }
        if let Err(err) = self.catalog.borrow().remove_book(&book.id) {
            result.error = format!("boek kon niet uit de catalogus worden verwijderd: {}", err);
            return result;
        }
        let mut files_ok = true;
        if Path::new(&path).exists() {
            files_ok = self.remove_directory_safe(&path);
        }
        self.covers.remove_covers(&book.id);
        if !files_ok {
            result.error =
                "catalogusitem verwijderd, maar sommige bestanden konden niet worden opgeruimd"
                    .to_string();
            return result;
        }
        result.ok = true;
        result.message = format!("Boek verwijderd: {}", book.title);
        result.book_id = book.id.clone();
        result
    }

    pub fn cleanup_old_staging(&self) -> i32 {
        let staging = Path::new(&self.staging_dir);
        let Ok(rd) = fs::read_dir(staging) else {
            return 0;
        };
        let mut removed = 0;
        let staging_clean = absolute_clean(&self.staging_dir);
        for e in rd.flatten() {
            let name = e.file_name().to_string_lossy().to_string();
            if !name.starts_with("import-") {
                continue;
            }
            let p = e.path();
            let clean = absolute_clean(&p.to_string_lossy());
            if !clean.starts_with(&format!("{}/", staging_clean)) {
                continue;
            }
            let is_symlink = fs::symlink_metadata(&p)
                .map(|m| m.file_type().is_symlink())
                .unwrap_or(false);
            if is_symlink {
                if fs::remove_file(&p).is_ok() {
                    removed += 1;
                }
            } else if fs::remove_dir_all(&p).is_ok() {
                removed += 1;
            }
        }
        removed
    }
}
