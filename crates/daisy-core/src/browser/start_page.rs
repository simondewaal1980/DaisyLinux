#[derive(Debug, Clone)]
pub struct OnlineLibraryLink {
    pub id: String,
    pub title: String,
    pub description: String,
    pub url: String,
}

/// Central list of online library links.
pub fn online_library_links() -> Vec<OnlineLibraryLink> {
    vec![
        OnlineLibraryLink {
            id: "passendlezen".to_string(),
            title: "Passend Lezen".to_string(),
            description: "Nederlandse bibliotheek voor mensen met een leesbeperking. Inloggen gebeurt op de officiële website (lidmaatschap vereist).".to_string(),
            url: "https://www.passendlezen.nl/".to_string(),
        },
        OnlineLibraryLink {
            id: "abc-info".to_string(),
            title: "ABC Global Book Service — informatie".to_string(),
            description: "Informatie over de Accessible Books Consortium Global Book Service. Toegang verloopt via een erkende instelling.".to_string(),
            url: "https://www.accessiblebooksconsortium.org/en/globalbooks".to_string(),
        },
        OnlineLibraryLink {
            id: "abc-app".to_string(),
            title: "ABC Beneficiary Application".to_string(),
            description: "Aanvraagportaal van de ABC Global Book Service voor begunstigden.".to_string(),
            url: "https://www.abcglobalbooks.org/".to_string(),
        },
    ]
}

pub fn start_page_url() -> String {
    "daisy-start://home/".to_string()
}

fn escape_attr(text: &str) -> String {
    text.replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
        .replace('"', "&quot;")
}

fn escape_html(text: &str) -> String {
    text.replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
}

pub fn start_page_html(dark_mode: bool) -> String {
    let background = if dark_mode { "#17181a" } else { "#faf8f3" };
    let foreground = if dark_mode { "#f2f3f5" } else { "#111111" };
    let link = if dark_mode { "#8ab4f8" } else { "#1f4e79" };
    let note_background = if dark_mode { "#3a2e00" } else { "#fff3cd" };
    let note_foreground = if dark_mode { "#ffe08a" } else { "#3a2f00" };
    let note_border = if dark_mode { "#b38f00" } else { "#7a5c00" };
    let scheme = if dark_mode { "dark" } else { "light" };

    let mut html = String::new();
    html.push_str(&format!(
        "<!DOCTYPE html><html lang=\"nl\"><head><meta charset=\"utf-8\"><meta name=\"color-scheme\" content=\"{}\"><title>Online bibliotheek — DaisyLinux</title><style>",
        scheme));
    html.push_str(&format!(
        "body{{font-family:sans-serif;font-size:18pt;line-height:1.5;margin:2em;background:{};color:{};max-width:50em}}h1{{font-size:1.6em}} a{{color:{};text-decoration:underline}}li{{margin-bottom:1.2em}} .note{{background:{};color:{};border:2px solid {};padding:1em;border-radius:8px}}</style></head><body>",
        background, foreground, link, note_background, note_foreground, note_border));
    html.push_str("<h1>Online bibliotheek</h1>");
    html.push_str("<p>Kies een online bibliotheek. De pagina's openen in deze interne browser. Je logt in op de officiële website; DaisyLinux bewaart geen wachtwoorden.</p>");
    html.push_str("<div class=\"note\"><strong>Let op:</strong> Passend Lezen vereist lidmaatschap. De ABC Global Book Service is geen openbare bibliotheek; toegang verloopt via een account dat een erkende instelling verstrekt.</div>");
    html.push_str("<ul>");
    for link_item in online_library_links() {
        html.push_str(&format!(
            "<li><a href=\"{}\"><strong>{}</strong></a><br>{}</li>",
            escape_attr(&link_item.url),
            escape_html(&link_item.title),
            escape_html(&link_item.description)
        ));
    }
    html.push_str("</ul>");
    html.push_str("<p>Alleen bestanden die de dienst zelf als downloadbaar DAISY 2.02-bestand aanbiedt, kunnen automatisch worden geïmporteerd. Andere formaten en beveiligde apps vallen buiten de import.</p>");
    html.push_str("</body></html>");
    html
}
