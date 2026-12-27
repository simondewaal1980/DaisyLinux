use std::collections::HashMap;
use std::fs;
use std::path::PathBuf;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum AppTheme {
    System,
    Light,
    Dark,
}

pub fn app_theme_to_string(theme: AppTheme) -> &'static str {
    match theme {
        AppTheme::Light => "light",
        AppTheme::Dark => "dark",
        AppTheme::System => "system",
    }
}

pub fn app_theme_from_string(value: &str) -> AppTheme {
    match value.trim().to_lowercase().as_str() {
        "light" => AppTheme::Light,
        "dark" => AppTheme::Dark,
        _ => AppTheme::System,
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct ReaderTheme {
    pub font_size: i32,
    pub line_height: f64,
    pub letter_spacing: f64,
    pub column_width: i32,
    pub text_color: String,
    pub background_color: String,
    pub high_contrast: bool,
}

impl Default for ReaderTheme {
    fn default() -> Self {
        Self {
            font_size: 18,
            line_height: 1.5,
            letter_spacing: 0.0,
            column_width: 720,
            text_color: "#111111".to_string(),
            background_color: "#faf8f3".to_string(),
            high_contrast: false,
        }
    }
}

pub fn is_valid_color_name(value: &str) -> bool {
    let v = value.trim();
    if let Some(hex) = v.strip_prefix('#') {
        let len = hex.len();
        return matches!(len, 3 | 4 | 6 | 8) && hex.chars().all(|c| c.is_ascii_hexdigit());
    }
    matches!(
        v.to_lowercase().as_str(),
        "black"
            | "white"
            | "red"
            | "green"
            | "blue"
            | "yellow"
            | "gray"
            | "grey"
            | "transparent"
            | "navy"
            | "teal"
            | "maroon"
            | "olive"
            | "purple"
            | "silver"
    )
}

fn hex_rgb(color: &str) -> Option<(u8, u8, u8)> {
    let hex = color.trim().strip_prefix('#')?;
    let parse = |s: &str| u8::from_str_radix(s, 16).ok();
    match hex.len() {
        3 => Some((
            parse(&hex[0..1])? * 17,
            parse(&hex[1..2])? * 17,
            parse(&hex[2..3])? * 17,
        )),
        6 => Some((parse(&hex[0..2])?, parse(&hex[2..4])?, parse(&hex[4..6])?)),
        _ => None,
    }
}

fn color_lightness(color: &str) -> u8 {
    if let Some((r, g, b)) = hex_rgb(color) {
        let max = r.max(g).max(b);
        let min = r.min(g).min(b);
        ((max as u16 + min as u16) / 2) as u8
    } else {
        128
    }
}

impl ReaderTheme {
    pub fn effective_text_color(&self) -> String {
        if self.high_contrast {
            "#ffffff".to_string()
        } else if is_valid_color_name(&self.text_color) {
            self.text_color.clone()
        } else {
            "#111111".to_string()
        }
    }

    pub fn effective_background_color(&self) -> String {
        if self.high_contrast {
            "#000000".to_string()
        } else if is_valid_color_name(&self.background_color) {
            self.background_color.clone()
        } else {
            "#faf8f3".to_string()
        }
    }

    pub fn effective_link_color(&self) -> String {
        if self.high_contrast {
            return "#ffff00".to_string();
        }
        let bg = self.effective_background_color();
        if color_lightness(&bg) < 128 {
            "#8ab4f8".to_string()
        } else {
            "#1f4e79".to_string()
        }
    }
}

/// Build the CSS for the reader document.
pub fn reader_theme_css(theme: &ReaderTheme) -> String {
    let text = theme.effective_text_color();
    let bg = theme.effective_background_color();
    let link = theme.effective_link_color();
    let line_height = ((theme.line_height * 100.0 + 0.5).floor() as i32).clamp(100, 300);
    let mut css = String::new();
    css.push_str(&format!(
        "body {{ font-size: {}pt; color: {}; background-color: {}; }}\n",
        theme.font_size, text, bg
    ));
    css.push_str(&format!(
        "p, div, li, dd, dt {{ line-height: {}%; margin-top: 0.35em; margin-bottom: 0.35em; }}\n",
        line_height
    ));
    css.push_str(&format!(
        "h1, h2, h3, h4, h5, h6 {{ color: {}; margin-top: 0.8em; margin-bottom: 0.4em; }}\n",
        text
    ));
    css.push_str(&format!(
        "a {{ color: {}; text-decoration: underline; }}\n",
        link
    ));
    css.push_str("blockquote { margin-left: 1.5em; margin-right: 1em; }\n");
    css.push_str("table { border-collapse: collapse; }\n");
    let border = if theme.high_contrast {
        "#ffffff"
    } else if color_lightness(&bg) < 128 {
        "#55575c"
    } else {
        "#bbbbbb"
    };
    css.push_str(&format!(
        "td, th {{ padding: 3px 6px; border: 1px solid {}; }}\n",
        border
    ));
    css
}

/// Effective reader theme rendered with the current app appearance.
pub fn effective_reader_theme(theme: &ReaderTheme, dark_app: bool) -> ReaderTheme {
    if !dark_app || theme.high_contrast {
        return theme.clone();
    }
    let default_text = theme.text_color.eq_ignore_ascii_case("#111111");
    let default_bg = theme.background_color.eq_ignore_ascii_case("#faf8f3");
    if !default_text || !default_bg {
        return theme.clone();
    }
    let mut adapted = theme.clone();
    adapted.text_color = "#f2f3f5".to_string();
    adapted.background_color = "#1b1c1f".to_string();
    adapted
}

pub struct Settings {
    ini_path: Option<String>,
    values: HashMap<String, String>,
}

impl Settings {
    pub fn default_ini_path() -> String {
        if let Ok(xdg) = std::env::var("XDG_CONFIG_HOME") {
            if !xdg.is_empty() {
                return format!("{}/daisyplayer/settings.ini", xdg.trim_end_matches('/'));
            }
        }
        let home = std::env::var("HOME").unwrap_or_else(|_| ".".to_string());
        format!("{}/.config/daisyplayer/settings.ini", home)
    }

    pub fn new() -> Self {
        Self::from_ini(&Self::default_ini_path())
    }

    pub fn from_ini(path: &str) -> Self {
        let mut s = Self {
            ini_path: Some(path.to_string()),
            values: HashMap::new(),
        };
        s.load_from_disk();
        s
    }

    fn load_from_disk(&mut self) {
        let Some(path) = &self.ini_path else {
            return;
        };
        let Ok(text) = fs::read_to_string(path) else {
            return;
        };
        let mut section = String::new();
        for line in text.lines() {
            let line = line.trim();
            if line.is_empty() || line.starts_with('#') || line.starts_with(';') {
                continue;
            }
            if line.starts_with('[') && line.ends_with(']') {
                section = line[1..line.len() - 1].to_string();
                continue;
            }
            if let Some(eq) = line.find('=') {
                let key = line[..eq].trim();
                let mut value = line[eq + 1..].trim().to_string();
                if value.len() >= 2 && value.starts_with('"') && value.ends_with('"') {
                    let unescaped = value[1..value.len() - 1]
                        .replace("\\\"", "\"")
                        .replace("\\n", "\n")
                        .replace("\\\\", "\\");
                    value = unescaped;
                }
                let full = if section.is_empty() {
                    key.to_string()
                } else {
                    format!("{}/{}", section, key)
                };
                self.values.insert(full, value);
            }
        }
    }

    fn value(&self, key: &str) -> Option<&String> {
        self.values.get(key)
    }

    fn set_value(&mut self, key: &str, value: String) {
        self.values.insert(key.to_string(), value);
        self.persist();
    }

    fn persist(&self) {
        let Some(path) = &self.ini_path else {
            return;
        };
        if let Some(parent) = PathBuf::from(path).parent() {
            let _ = fs::create_dir_all(parent);
        }
        let mut sections: HashMap<String, Vec<(String, String)>> = HashMap::new();
        for (k, v) in &self.values {
            if let Some(slash) = k.find('/') {
                let sec = k[..slash].to_string();
                let key = k[slash + 1..].to_string();
                sections.entry(sec).or_default().push((key, v.clone()));
            } else {
                sections
                    .entry(String::new())
                    .or_default()
                    .push((k.clone(), v.clone()));
            }
        }
        let mut secs: Vec<String> = sections.keys().cloned().collect();
        secs.sort();
        let mut out = String::new();
        for sec in secs {
            if !sec.is_empty() {
                out.push_str(&format!("[{}]\n", sec));
            }
            let mut entries = sections.remove(&sec).unwrap_or_default();
            entries.sort_by(|a, b| a.0.cmp(&b.0));
            for (k, v) in entries {
                let escaped = v
                    .replace('\\', "\\\\")
                    .replace('\n', "\\n")
                    .replace('"', "\\\"");
                if esc_needs_quote(&escaped) {
                    out.push_str(&format!("{} = \"{}\"\n", k, escaped));
                } else {
                    out.push_str(&format!("{} = {}\n", k, escaped));
                }
            }
            out.push('\n');
        }
        let _ = fs::write(path, out);
    }

    fn parse_i32(&self, key: &str, default: i32) -> i32 {
        self.value(key)
            .and_then(|v| v.trim().parse::<i32>().ok())
            .unwrap_or(default)
    }
    fn parse_f64(&self, key: &str, default: f64) -> f64 {
        self.value(key)
            .and_then(|v| v.trim().parse::<f64>().ok())
            .unwrap_or(default)
    }
    fn parse_bool(&self, key: &str, default: bool) -> bool {
        match self.value(key).map(|v| v.trim().to_lowercase()) {
            Some(v) => v == "true" || v == "1" || v == "yes" || v == "on",
            None => default,
        }
    }

    pub fn reader_theme(&self) -> ReaderTheme {
        let d = ReaderTheme::default();
        ReaderTheme {
            font_size: self.parse_i32("reader/fontSize", d.font_size).clamp(9, 48),
            line_height: self
                .parse_f64("reader/lineHeight", d.line_height)
                .clamp(1.0, 3.0),
            letter_spacing: self
                .parse_f64("reader/letterSpacing", d.letter_spacing)
                .clamp(-2.0, 6.0),
            column_width: self
                .parse_i32("reader/columnWidth", d.column_width)
                .clamp(0, 2000),
            text_color: self
                .value("reader/textColor")
                .cloned()
                .unwrap_or(d.text_color),
            background_color: self
                .value("reader/backgroundColor")
                .cloned()
                .unwrap_or(d.background_color),
            high_contrast: self.parse_bool("reader/highContrast", d.high_contrast),
        }
    }

    pub fn set_reader_theme(&mut self, theme: &ReaderTheme) {
        self.set_value("reader/fontSize", theme.font_size.to_string());
        self.set_value("reader/lineHeight", format!("{}", theme.line_height));
        self.set_value("reader/letterSpacing", format!("{}", theme.letter_spacing));
        self.set_value("reader/columnWidth", theme.column_width.to_string());
        self.set_value("reader/textColor", theme.text_color.clone());
        self.set_value("reader/backgroundColor", theme.background_color.clone());
        self.set_value("reader/highContrast", theme.high_contrast.to_string());
    }

    pub fn app_theme(&self) -> AppTheme {
        app_theme_from_string(
            self.value("appearance/theme")
                .map(|s| s.as_str())
                .unwrap_or("system"),
        )
    }

    pub fn set_app_theme(&mut self, theme: AppTheme) {
        self.set_value("appearance/theme", app_theme_to_string(theme).to_string());
    }

    pub fn volume(&self) -> f64 {
        self.parse_f64("audio/volume", 1.0).clamp(0.0, 1.0)
    }
    pub fn set_volume(&mut self, volume: f64) {
        self.set_value("audio/volume", format!("{}", volume.clamp(0.0, 1.0)));
    }
    pub fn muted(&self) -> bool {
        self.parse_bool("audio/muted", false)
    }
    pub fn set_muted(&mut self, muted: bool) {
        self.set_value("audio/muted", muted.to_string());
    }
    pub fn jump_seconds(&self) -> i32 {
        self.parse_i32("playback/jumpSeconds", 30).clamp(30, 300)
    }
    pub fn set_jump_seconds(&mut self, seconds: i32) {
        self.set_value("playback/jumpSeconds", seconds.clamp(30, 300).to_string());
    }
    pub fn library_view_mode(&self) -> String {
        self.value("library/viewMode")
            .cloned()
            .unwrap_or_else(|| "grid".to_string())
    }
    pub fn set_library_view_mode(&mut self, mode: &str) {
        self.set_value("library/viewMode", mode.to_string());
    }
    pub fn library_sort(&self) -> String {
        self.value("library/sort")
            .cloned()
            .unwrap_or_else(|| "title".to_string())
    }
    pub fn set_library_sort(&mut self, sort: &str) {
        self.set_value("library/sort", sort.to_string());
    }
    pub fn last_book_id(&self) -> String {
        self.value("library/lastBookId")
            .cloned()
            .unwrap_or_default()
    }
    pub fn set_last_book_id(&mut self, id: &str) {
        self.set_value("library/lastBookId", id.to_string());
    }
    pub fn follow_text(&self) -> bool {
        self.parse_bool("reader/followText", true)
    }
    pub fn set_follow_text(&mut self, follow: bool) {
        self.set_value("reader/followText", follow.to_string());
    }
    pub fn cover_search_notice_acknowledged(&self) -> bool {
        self.parse_bool("browser/coverNoticeAcknowledged", false)
    }
    pub fn set_cover_search_notice_acknowledged(&mut self, acknowledged: bool) {
        self.set_value("browser/coverNoticeAcknowledged", acknowledged.to_string());
    }

    pub fn app_data_dir() -> String {
        if let Ok(xdg) = std::env::var("XDG_DATA_HOME") {
            if !xdg.is_empty() {
                return format!("{}/daisyplayer", xdg.trim_end_matches('/'));
            }
        }
        let home = std::env::var("HOME").unwrap_or_else(|_| ".".to_string());
        format!("{}/.local/share/daisyplayer", home)
    }

    pub fn cache_dir() -> String {
        if let Ok(xdg) = std::env::var("XDG_CACHE_HOME") {
            if !xdg.is_empty() {
                return format!("{}/daisyplayer", xdg.trim_end_matches('/'));
            }
        }
        let home = std::env::var("HOME").unwrap_or_else(|_| ".".to_string());
        format!("{}/.cache/daisyplayer", home)
    }

    pub fn sync(&self) {
        self.persist();
    }
}

impl Default for Settings {
    fn default() -> Self {
        Self::new()
    }
}

fn esc_needs_quote(v: &str) -> bool {
    v.is_empty()
        || v.contains(' ')
        || v.contains('"')
        || v.contains(':')
        || v.contains(',')
        || v.contains(';')
        || v.contains('#')
}
