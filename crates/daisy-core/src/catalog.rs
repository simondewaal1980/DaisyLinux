use crate::models::{Book, Bookmark, BookmarkKind, DtbType, PlaybackPosition};
use chrono::Utc;
use rusqlite::{params, Connection, OptionalExtension};

pub const MAX_AUTOMATIC_BOOKMARKS_PER_BOOK: i64 = 5;
pub const SCHEMA_VERSION: i32 = 3;

pub struct Catalog {
    conn: Option<Connection>,
    path: String,
}

impl Default for Catalog {
    fn default() -> Self {
        Self::new()
    }
}

impl Catalog {
    pub fn new() -> Self {
        Self {
            conn: None,
            path: String::new(),
        }
    }

    pub fn open(&mut self, database_path: &str) -> Result<(), String> {
        self.close();
        if let Some(parent) = std::path::Path::new(database_path).parent() {
            if !parent.as_os_str().is_empty() {
                std::fs::create_dir_all(parent)
                    .map_err(|_| format!("kan catalogusmap niet aanmaken: {}", parent.display()))?;
            }
        }
        let conn = Connection::open(database_path)
            .map_err(|e| format!("kan catalogusdatabase niet openen: {}", e))?;
        conn.execute_batch("PRAGMA foreign_keys = ON")
            .map_err(|e| e.to_string())?;
        self.conn = Some(conn);
        self.path = database_path.to_string();
        if let Err(e) = self.migrate() {
            self.close();
            return Err(e);
        }
        Ok(())
    }

    pub fn close(&mut self) {
        self.conn = None;
        self.path.clear();
    }

    pub fn is_open(&self) -> bool {
        self.conn.is_some()
    }
    pub fn database_path(&self) -> String {
        self.path.clone()
    }

    pub fn schema_version(&self) -> i32 {
        let Some(conn) = &self.conn else {
            return -1;
        };
        conn.query_row("PRAGMA user_version", [], |r| r.get::<_, i32>(0))
            .unwrap_or(-1)
    }

    fn migrate(&mut self) -> Result<(), String> {
        let current = self.schema_version();
        if current > SCHEMA_VERSION {
            return Err(format!(
                "De catalogus heeft een nieuwere schemaversie ({}) dan deze applicatie ondersteunt ({}).",
                current, SCHEMA_VERSION));
        }
        if current == SCHEMA_VERSION {
            return Ok(());
        }
        let mut version = current;
        if version == 0 {
            let conn = self.conn.as_mut().unwrap();
            let tx = conn.transaction().map_err(|e| e.to_string())?;
            for sql in [
                "CREATE TABLE books (id TEXT PRIMARY KEY, content_hash TEXT NOT NULL UNIQUE, title TEXT NOT NULL, authors TEXT NOT NULL DEFAULT '[]', language TEXT, publisher TEXT, narrator TEXT, date TEXT, duration_seconds REAL NOT NULL DEFAULT 0, dtb_type TEXT NOT NULL, library_path TEXT NOT NULL, ncc_rel_path TEXT, import_date TEXT, cover_path TEXT, set_info TEXT, volume_label TEXT)",
                "CREATE TABLE progress (book_id TEXT PRIMARY KEY REFERENCES books(id) ON DELETE CASCADE, phrase_index INTEGER NOT NULL DEFAULT 0, clip_index INTEGER NOT NULL DEFAULT 0, offset_seconds REAL NOT NULL DEFAULT 0, updated_at TEXT)",
                "CREATE TABLE bookmarks (id INTEGER PRIMARY KEY AUTOINCREMENT, book_id TEXT NOT NULL REFERENCES books(id) ON DELETE CASCADE, label TEXT NOT NULL, phrase_index INTEGER NOT NULL DEFAULT 0, clip_index INTEGER NOT NULL DEFAULT 0, offset_seconds REAL NOT NULL DEFAULT 0, created_at TEXT)",
                "PRAGMA user_version = 1",
            ] {
                tx.execute_batch(sql).map_err(|e| e.to_string())?;
            }
            tx.commit().map_err(|e| e.to_string())?;
            version = 1;
        }
        if version == 1 {
            let conn = self.conn.as_mut().unwrap();
            let tx = conn.transaction().map_err(|e| e.to_string())?;
            for sql in [
                "ALTER TABLE books ADD COLUMN cover_source TEXT",
                "ALTER TABLE books ADD COLUMN original_cover_path TEXT",
                "ALTER TABLE books ADD COLUMN is_partial INTEGER NOT NULL DEFAULT 0",
                "ALTER TABLE books ADD COLUMN warnings TEXT NOT NULL DEFAULT '[]'",
                "ALTER TABLE books ADD COLUMN extra_metadata TEXT NOT NULL DEFAULT '{}'",
                "CREATE INDEX idx_books_title ON books(title)",
                "CREATE INDEX idx_bookmarks_book ON bookmarks(book_id)",
                "PRAGMA user_version = 2",
            ] {
                tx.execute_batch(sql).map_err(|e| e.to_string())?;
            }
            tx.commit().map_err(|e| e.to_string())?;
            version = 2;
        }
        if version == 2 {
            let conn = self.conn.as_mut().unwrap();
            let tx = conn.transaction().map_err(|e| e.to_string())?;
            for sql in [
                "ALTER TABLE bookmarks ADD COLUMN kind TEXT NOT NULL DEFAULT 'manual'",
                "CREATE INDEX IF NOT EXISTS idx_bookmarks_book_kind ON bookmarks(book_id, kind)",
                "PRAGMA user_version = 3",
            ] {
                tx.execute_batch(sql).map_err(|e| e.to_string())?;
            }
            tx.commit().map_err(|e| e.to_string())?;
            version = 3;
        }
        if version == SCHEMA_VERSION {
            Ok(())
        } else {
            Err("catalogusmigratie mislukt".to_string())
        }
    }

    fn conn(&self) -> Result<&Connection, String> {
        self.conn
            .as_ref()
            .ok_or_else(|| "catalogus is niet geopend".to_string())
    }

    pub fn upsert_book(&self, book: &Book) -> Result<(), String> {
        let conn = self.conn()?;
        let authors = serde_json::to_string(&book.authors).unwrap_or_else(|_| "[]".to_string());
        let warnings = serde_json::to_string(&book.warnings).unwrap_or_else(|_| "[]".to_string());
        let extra =
            serde_json::to_string(&book.extra_metadata).unwrap_or_else(|_| "{}".to_string());
        conn.execute(
            "INSERT INTO books (id, content_hash, title, authors, language, publisher, narrator, date, duration_seconds, dtb_type, library_path, ncc_rel_path, import_date, cover_path, set_info, volume_label, cover_source, original_cover_path, is_partial, warnings, extra_metadata) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) ON CONFLICT(id) DO UPDATE SET content_hash=excluded.content_hash, title=excluded.title, authors=excluded.authors, language=excluded.language, publisher=excluded.publisher, narrator=excluded.narrator, date=excluded.date, duration_seconds=excluded.duration_seconds, dtb_type=excluded.dtb_type, library_path=excluded.library_path, ncc_rel_path=excluded.ncc_rel_path, import_date=excluded.import_date, cover_path=excluded.cover_path, set_info=excluded.set_info, volume_label=excluded.volume_label, cover_source=excluded.cover_source, original_cover_path=excluded.original_cover_path, is_partial=excluded.is_partial, warnings=excluded.warnings, extra_metadata=excluded.extra_metadata",
            params![
                book.id, book.content_hash, book.title, authors, book.language,
                book.publisher, book.narrator, book.date, book.duration_seconds,
                book.r#type.as_str(), book.library_path, book.ncc_rel_path,
                book.import_date, book.cover_path, book.set_info, book.volume_label,
                book.cover_source, book.original_cover_path, if book.is_partial { 1 } else { 0 },
                warnings, extra
            ],
        ).map_err(|e| e.to_string())?;
        Ok(())
    }

    pub fn remove_book(&self, book_id: &str) -> Result<(), String> {
        let conn = self.conn()?;
        conn.execute("DELETE FROM bookmarks WHERE book_id = ?", params![book_id])
            .map_err(|e| e.to_string())?;
        conn.execute("DELETE FROM progress WHERE book_id = ?", params![book_id])
            .map_err(|e| e.to_string())?;
        conn.execute("DELETE FROM books WHERE id = ?", params![book_id])
            .map_err(|e| e.to_string())?;
        Ok(())
    }

    pub fn book_exists_by_hash(&self, content_hash: &str) -> Option<String> {
        let conn = self.conn.as_ref()?;
        conn.query_row(
            "SELECT id FROM books WHERE content_hash = ?",
            params![content_hash],
            |r| r.get::<_, String>(0),
        )
        .optional()
        .ok()
        .flatten()
    }

    fn book_from_row(row: &rusqlite::Row) -> rusqlite::Result<Book> {
        let text = |name: &str| -> String {
            row.get::<_, Option<String>>(name)
                .ok()
                .flatten()
                .unwrap_or_default()
        };
        let authors_json = text("authors");
        let authors: Vec<String> = serde_json::from_str(&authors_json).unwrap_or_default();
        let warnings_json = text("warnings");
        let warnings: Vec<String> = serde_json::from_str(&warnings_json).unwrap_or_default();
        let extra_json = text("extra_metadata");
        let extra: std::collections::BTreeMap<String, String> =
            serde_json::from_str(&extra_json).unwrap_or_default();
        let dtb_type = text("dtb_type");
        Ok(Book {
            id: text("id"),
            content_hash: text("content_hash"),
            title: text("title"),
            authors,
            language: text("language"),
            publisher: text("publisher"),
            narrator: text("narrator"),
            date: text("date"),
            duration_seconds: row
                .get::<_, Option<f64>>("duration_seconds")
                .ok()
                .flatten()
                .unwrap_or(0.0),
            r#type: DtbType::from_str_lenient(&dtb_type),
            library_path: text("library_path"),
            ncc_rel_path: text("ncc_rel_path"),
            import_date: text("import_date"),
            cover_path: text("cover_path"),
            cover_source: text("cover_source"),
            original_cover_path: text("original_cover_path"),
            set_info: text("set_info"),
            volume_label: text("volume_label"),
            is_partial: row
                .get::<_, Option<i32>>("is_partial")
                .ok()
                .flatten()
                .unwrap_or(0)
                != 0,
            warnings,
            extra_metadata: extra,
        })
    }

    pub fn book_by_id(&self, book_id: &str) -> Option<Book> {
        let conn = self.conn.as_ref()?;
        conn.query_row(
            "SELECT * FROM books WHERE id = ?",
            params![book_id],
            Self::book_from_row,
        )
        .optional()
        .ok()
        .flatten()
    }

    pub fn all_books(&self) -> Vec<Book> {
        let Some(conn) = &self.conn else {
            return Vec::new();
        };
        let Ok(mut stmt) = conn.prepare("SELECT * FROM books ORDER BY title COLLATE NOCASE, id")
        else {
            return Vec::new();
        };
        let Ok(rows) = stmt.query_map([], Self::book_from_row) else {
            return Vec::new();
        };
        rows.flatten().collect()
    }

    pub fn save_cover_info(
        &self,
        book_id: &str,
        cover_path: &str,
        cover_source: &str,
        original_cover_path: &str,
    ) -> Result<(), String> {
        let conn = self.conn()?;
        let changed = conn.execute(
            "UPDATE books SET cover_path = ?, cover_source = ?, original_cover_path = ? WHERE id = ?",
            params![cover_path, cover_source, original_cover_path, book_id],
        ).map_err(|e| e.to_string())?;
        if changed == 0 {
            return Err("boek niet gevonden in catalogus".to_string());
        }
        Ok(())
    }

    pub fn save_progress(&self, book_id: &str, position: &PlaybackPosition) -> Result<(), String> {
        let conn = self.conn()?;
        conn.execute(
            "INSERT INTO progress (book_id, phrase_index, clip_index, offset_seconds, updated_at) VALUES (?, ?, ?, ?, ?) ON CONFLICT(book_id) DO UPDATE SET phrase_index=excluded.phrase_index, clip_index=excluded.clip_index, offset_seconds=excluded.offset_seconds, updated_at=excluded.updated_at",
            params![book_id, position.phrase_index, position.clip_index, position.offset_seconds,
                    Utc::now().format("%Y-%m-%dT%H:%M:%SZ").to_string()],
        ).map_err(|e| e.to_string())?;
        Ok(())
    }

    pub fn load_progress(&self, book_id: &str) -> Option<PlaybackPosition> {
        let conn = self.conn.as_ref()?;
        conn.query_row(
            "SELECT phrase_index, clip_index, offset_seconds FROM progress WHERE book_id = ?",
            params![book_id],
            |r| {
                Ok(PlaybackPosition {
                    phrase_index: r.get(0)?,
                    clip_index: r.get(1)?,
                    offset_seconds: r.get(2)?,
                })
            },
        )
        .optional()
        .ok()
        .flatten()
    }

    pub fn add_bookmark(&self, bookmark: &Bookmark) -> Result<i64, String> {
        let conn = self.conn()?;
        let created = if bookmark.created.is_empty() {
            Utc::now().format("%Y-%m-%dT%H:%M:%SZ").to_string()
        } else {
            bookmark.created.clone()
        };
        conn.execute(
            "INSERT INTO bookmarks (book_id, kind, label, phrase_index, clip_index, offset_seconds, created_at) VALUES (?, ?, ?, ?, ?, ?, ?)",
            params![bookmark.book_id, bookmark.kind.as_str(), bookmark.label,
                    bookmark.position.phrase_index, bookmark.position.clip_index,
                    bookmark.position.offset_seconds, created],
        ).map_err(|e| e.to_string())?;
        let id = conn.last_insert_rowid();
        if bookmark.kind == BookmarkKind::Automatic {
            conn.execute(
                "DELETE FROM bookmarks WHERE book_id = ? AND kind = 'automatic' AND id NOT IN (SELECT id FROM bookmarks WHERE book_id = ? AND kind = 'automatic' ORDER BY created_at DESC, id DESC LIMIT ?)",
                params![bookmark.book_id, bookmark.book_id, MAX_AUTOMATIC_BOOKMARKS_PER_BOOK],
            ).map_err(|e| e.to_string())?;
        }
        Ok(id)
    }

    pub fn remove_bookmark(&self, id: i64) -> Result<(), String> {
        let conn = self.conn()?;
        conn.execute("DELETE FROM bookmarks WHERE id = ?", params![id])
            .map_err(|e| e.to_string())?;
        Ok(())
    }

    pub fn rename_bookmark(&self, id: i64, label: &str) -> Result<(), String> {
        let conn = self.conn()?;
        conn.execute(
            "UPDATE bookmarks SET label = ? WHERE id = ?",
            params![label, id],
        )
        .map_err(|e| e.to_string())?;
        Ok(())
    }

    pub fn bookmarks(&self, book_id: &str) -> Vec<Bookmark> {
        let Some(conn) = &self.conn else {
            return Vec::new();
        };
        let Ok(mut stmt) = conn.prepare(
            "SELECT id, book_id, kind, label, phrase_index, clip_index, offset_seconds, created_at FROM bookmarks WHERE book_id = ? ORDER BY phrase_index, clip_index, offset_seconds, id") else {
            return Vec::new();
        };
        let Ok(rows) = stmt.query_map(params![book_id], |r| {
            let kind: String = r.get::<_, Option<String>>(2)?.unwrap_or_default();
            Ok(Bookmark {
                id: r.get::<_, Option<i64>>(0)?.unwrap_or(-1),
                book_id: r.get::<_, Option<String>>(1)?.unwrap_or_default(),
                kind: BookmarkKind::from_str_lenient(&kind),
                label: r.get::<_, Option<String>>(3)?.unwrap_or_default(),
                position: PlaybackPosition {
                    phrase_index: r.get::<_, Option<i32>>(4)?.unwrap_or(0),
                    clip_index: r.get::<_, Option<i32>>(5)?.unwrap_or(0),
                    offset_seconds: r.get::<_, Option<f64>>(6)?.unwrap_or(0.0),
                },
                created: r.get::<_, Option<String>>(7)?.unwrap_or_default(),
            })
        }) else {
            return Vec::new();
        };
        rows.flatten().collect()
    }
}
