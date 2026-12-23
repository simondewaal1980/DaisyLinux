#include "browser/start_page.h"

#include "daisy/html_lite.h"

namespace daisy {

QVector<OnlineLibraryLink> onlineLibraryLinks()
{
    return {
        {QStringLiteral("passendlezen"), QStringLiteral("Passend Lezen"),
         QStringLiteral("Nederlandse bibliotheek voor mensen met een leesbeperking. "
                        "Inloggen gebeurt op de officiële website (lidmaatschap vereist)."),
         QStringLiteral("https://www.passendlezen.nl/")},
        {QStringLiteral("abc-info"), QStringLiteral("ABC Global Book Service — informatie"),
         QStringLiteral("Informatie over de Accessible Books Consortium Global Book Service. "
                        "Toegang verloopt via een erkende instelling."),
         QStringLiteral("https://www.accessiblebooksconsortium.org/en/globalbooks")},
        {QStringLiteral("abc-app"), QStringLiteral("ABC Beneficiary Application"),
         QStringLiteral("Aanvraagportaal van de ABC Global Book Service voor begunstigden."),
         QStringLiteral("https://www.abcglobalbooks.org/")},
    };
}

QString startPageUrl()
{
    return QStringLiteral("daisy-start://home/");
}

QString startPageHtml(bool darkMode)
{
    const QString background = darkMode ? QStringLiteral("#17181a") : QStringLiteral("#faf8f3");
    const QString foreground = darkMode ? QStringLiteral("#f2f3f5") : QStringLiteral("#111111");
    const QString link = darkMode ? QStringLiteral("#8ab4f8") : QStringLiteral("#1f4e79");
    const QString noteBackground = darkMode ? QStringLiteral("#3a2e00") : QStringLiteral("#fff3cd");
    const QString noteForeground = darkMode ? QStringLiteral("#ffe08a") : QStringLiteral("#3a2f00");
    const QString noteBorder = darkMode ? QStringLiteral("#b38f00") : QStringLiteral("#7a5c00");

    QString html;
    html += QStringLiteral(
        "<!DOCTYPE html><html lang=\"nl\"><head><meta charset=\"utf-8\">"
        "<meta name=\"color-scheme\" content=\"%1\">"
        "<title>Online bibliotheek — DaisyLinux</title>"
        "<style>")
                .arg(darkMode ? QStringLiteral("dark") : QStringLiteral("light"));
    html += QStringLiteral(
        "body{font-family:sans-serif;font-size:18pt;line-height:1.5;margin:2em;"
        "background:%1;color:%2;max-width:50em}"
        "h1{font-size:1.6em} a{color:%3;text-decoration:underline}"
        "li{margin-bottom:1.2em} .note{background:%4;color:%5;"
        "border:2px solid %6;padding:1em;border-radius:8px}"
        "</style></head><body>")
                .arg(background, foreground, link, noteBackground, noteForeground, noteBorder);
    html += QStringLiteral("<h1>Online bibliotheek</h1>");
    html += QStringLiteral("<p>Kies een online bibliotheek. De pagina's openen in deze interne browser. "
                           "Je logt in op de officiële website; DaisyLinux bewaart geen wachtwoorden.</p>");
    html += QStringLiteral("<div class=\"note\"><strong>Let op:</strong> Passend Lezen vereist lidmaatschap. "
                           "De ABC Global Book Service is geen openbare bibliotheek; toegang verloopt via "
                           "een account dat een erkende instelling verstrekt.</div>");
    html += QStringLiteral("<ul>");
    for (const OnlineLibraryLink &link : onlineLibraryLinks()) {
        html += QStringLiteral("<li><a href=\"%1\"><strong>%2</strong></a><br>%3</li>")
                    .arg(HtmlLite::escapeAttr(link.url), HtmlLite::escapeHtml(link.title),
                         HtmlLite::escapeHtml(link.description));
    }
    html += QStringLiteral("</ul>");
    html += QStringLiteral("<p>Alleen bestanden die de dienst zelf als downloadbaar DAISY 2.02-bestand aanbiedt, "
                           "kunnen automatisch worden geïmporteerd. Andere formaten en beveiligde apps vallen buiten "
                           "de import.</p>");
    html += QStringLiteral("</body></html>");
    return html;
}

} // namespace daisy
