/// Upper bound for parsed clock values (~115 days).
pub const MAX_CLOCK_SECONDS: f64 = 10_000_000.0;

/// Parse a SMIL/NCC clock value: npt=12.3s, npt=1:02:03, hh:mm:ss.mmm, mm:ss,
/// bare seconds, or explicit ms/min/h suffixes.
pub fn parse_clock_value(text: &str) -> Result<f64, String> {
    let original = text;
    let mut s = text.trim();
    if s.is_empty() {
        return Err("lege klokwaarde".to_string());
    }
    if s.len() >= 4 && s[..4].eq_ignore_ascii_case("npt=") {
        s = s[4..].trim();
    }
    if s.is_empty() {
        return Err("lege klokwaarde na npt=".to_string());
    }
    if s.starts_with('-') {
        return Err("negatieve klokwaarde".to_string());
    }
    if s.contains(':') {
        let parts: Vec<&str> = s.split(':').collect();
        if parts.len() < 2 || parts.len() > 3 {
            return Err(format!("ongeldige klokwaarde '{}'", original));
        }
        let mut total = 0.0;
        for (i, part) in parts.iter().enumerate() {
            let p = part.trim();
            let v: f64 = p
                .parse()
                .map_err(|_| format!("ongeldige klokwaarde '{}'", original))?;
            if !v.is_finite() || v < 0.0 {
                return Err(format!("ongeldige klokwaarde '{}'", original));
            }
            if i > 0 && v >= 60.0 {
                return Err(format!("minuten/seconden buiten bereik in '{}'", original));
            }
            total = total * 60.0 + v;
        }
        if !total.is_finite() || total > MAX_CLOCK_SECONDS {
            return Err(format!("klokwaarde buiten bereik in '{}'", original));
        }
        return Ok(total);
    }

    // ^([0-9]+(?:[.,][0-9]+)?)\s*([a-zA-Z]*)$
    let bytes = s.as_bytes();
    let mut i = 0;
    while i < bytes.len() && bytes[i].is_ascii_digit() {
        i += 1;
    }
    if i == 0 {
        return Err(format!("ongeldige klokwaarde '{}'", original));
    }
    if i < bytes.len() && (bytes[i] == b'.' || bytes[i] == b',') {
        i += 1;
        let frac_start = i;
        while i < bytes.len() && bytes[i].is_ascii_digit() {
            i += 1;
        }
        if i == frac_start {
            return Err(format!("ongeldige klokwaarde '{}'", original));
        }
    }
    let number = s[..i].replace(',', ".");
    let unit = s[i..].trim().to_lowercase();
    if !unit.chars().all(|c| c.is_ascii_alphabetic()) {
        return Err(format!("ongeldige klokwaarde '{}'", original));
    }
    let value: f64 = number
        .parse()
        .map_err(|_| format!("ongeldige klokwaarde '{}'", original))?;
    if !value.is_finite() || value < 0.0 {
        return Err(format!("ongeldige klokwaarde '{}'", original));
    }
    let factor = match unit.as_str() {
        "" | "s" | "sec" => 1.0,
        "ms" => 0.001,
        "min" => 60.0,
        "h" => 3600.0,
        _ => return Err(format!("onbekende tijdseenheid in '{}'", original)),
    };
    let total = value * factor;
    if !total.is_finite() || total > MAX_CLOCK_SECONDS {
        return Err(format!("klokwaarde buiten bereik in '{}'", original));
    }
    Ok(total)
}

/// Format seconds as h:mm:ss or mm:ss for display.
pub fn format_clock(seconds: f64, force_hours: bool) -> String {
    let mut seconds = seconds;
    if !seconds.is_finite() || seconds < 0.0 {
        seconds = 0.0;
    }
    if seconds > 1.0e15 {
        seconds = 1.0e15;
    }
    let total = (seconds + 0.5).floor() as i64;
    let h = total / 3600;
    let m = (total % 3600) / 60;
    let s = total % 60;
    if h > 0 || force_hours {
        format!("{}:{:02}:{:02}", h, m, s)
    } else {
        format!("{}:{:02}", m, s)
    }
}
