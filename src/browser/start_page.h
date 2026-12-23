#pragma once

#include <QString>
#include <QVector>

namespace daisy {

struct OnlineLibraryLink {
    QString id;
    QString title;
    QString description;
    QString url;
};

/// Central list of online library links; adjust here when sites change URLs.
QVector<OnlineLibraryLink> onlineLibraryLinks();

/// Local accessible start page (no external resources) with links to Passend Lezen
/// and the ABC Global Book Service information page and beneficiary application.
/// darkMode selects the dark colour scheme matching the application theme.
QString startPageHtml(bool darkMode = false);

/// Constant used as base URL for the internal start page.
QString startPageUrl();

} // namespace daisy
