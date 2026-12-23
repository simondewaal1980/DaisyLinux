#include "ui/browser_view.h"

#include "browser/cover_search.h"
#include "browser/start_page.h"
#include "daisy/archive.h"
#include "ui/app_theme.h"
#include "ui/cover_dialog.h"
#include "ui/import_choice_dialog.h"

#include <QAction>
#include <QColor>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QShowEvent>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWebEngineDownloadRequest>
#include <QWebEngineHistory>
#include <QWebEngineNewWindowRequest>
#include <QWebEnginePage>
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
#include <QWebEnginePermission>
#endif
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineView>

namespace daisy {

class BrowserPage : public QWebEnginePage {
public:
    std::function<void(const QUrl &)> onBlockedNavigation;
    QUrl startPageLocalUrl;

    explicit BrowserPage(QWebEngineProfile *profile, QObject *parent = nullptr)
        : QWebEnginePage(profile, parent)
    {
    }

protected:
    bool acceptNavigationRequest(const QUrl &url, NavigationType, bool) override
    {
        const QString scheme = url.scheme().toLower();
        if (scheme == QLatin1String("http") || scheme == QLatin1String("https"))
            return true;
        if (scheme == QLatin1String("daisy-start") && url.host() == QLatin1String("home"))
            return true;
        if (url == QUrl(QStringLiteral("about:blank")))
            return true;
        if (startPageLocalUrl.isValid() &&
            url.adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment) == startPageLocalUrl)
            return true;
        if (onBlockedNavigation)
            onBlockedNavigation(url);
        return false;
    }

    QWebEnginePage *createWindow(WebWindowType) override
    {
        // New windows are handled in newWindowRequested (same view or refused).
        return nullptr;
    }
};

class BrowserWebView : public QWebEngineView {
public:
    std::function<bool(const QPoint &localPos, const QPoint &globalPos)> onContextMenu;

    explicit BrowserWebView(QWidget *parent = nullptr)
        : QWebEngineView(parent)
    {
    }

protected:
    void contextMenuEvent(QContextMenuEvent *event) override
    {
        if (onContextMenu && onContextMenu(event->pos(), event->globalPos())) {
            event->accept();
            return;
        }
        QWebEngineView::contextMenuEvent(event);
    }
};

static bool isHttpUrl(const QUrl &url)
{
    return url.isValid() &&
           (url.scheme().compare(QLatin1String("http"), Qt::CaseInsensitive) == 0 ||
            url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0);
}

static QString formatBytes(qint64 bytes)
{
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 kB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
}

BrowserView::BrowserView(Catalog *catalog, CoverManager *covers, ImportService *importService,
                         Settings *settings, QWidget *parent)
    : QWidget(parent)
    , catalog_(catalog)
    , covers_(covers)
    , importService_(importService)
    , settings_(settings)
{
    setObjectName(QStringLiteral("browserView"));
    const QString cacheBase = settings_ ? settings_->cacheDir() : QDir::homePath();
    const QString stagingDir = QDir(cacheBase).absoluteFilePath(QStringLiteral("browser-staging"));
    const QString downloadsDir = QDir(cacheBase).absoluteFilePath(QStringLiteral("downloads"));
    downloads_ = new DownloadManager(importService_, covers_, stagingDir, downloadsDir, this);
    downloads_->setImportChooser([this](const QStringList &titles) {
        return ImportChoiceDialog::choose(this, titles);
    });
    connect(downloads_, &DownloadManager::jobChanged, this, &BrowserView::onJobChanged);
    connect(downloads_, &DownloadManager::completed, this, &BrowserView::onJobCompleted);
    connect(downloads_, &DownloadManager::coverReady, this, &BrowserView::onCoverReady);
    connect(downloads_, &DownloadManager::bookImportFinished, this, &BrowserView::onBookImportFinished);
    connect(downloads_, &DownloadManager::cancelRequested, this, &BrowserView::onCancelRequested);
    buildUi();
}

BrowserView::~BrowserView()
{
    // Disconnect before cancelling: cancellation can emit stateChanged
    // synchronously and the handler mutates activeRequests_.
    const auto requests = activeRequests_;
    activeRequests_.clear();
    for (const QPointer<QWebEngineDownloadRequest> &req : requests) {
        if (req) {
            req->disconnect(this);
            req->cancel();
        }
    }
    // The engine profile must outlive all pages/views; delete in explicit order.
    if (view_) {
        BrowserWebView *v = view_;
        view_ = nullptr;
        page_ = nullptr;
        delete v;
    }
    if (profile_) {
        QWebEngineProfile *p = profile_;
        profile_ = nullptr;
        delete p;
    }
}

void BrowserView::buildUi()
{
    darkTheme_ = isDarkAppTheme();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(4);

    // Cover search panel (book context, privacy notice and explicit search action).
    auto *coverPanel = new QFrame(this);
    coverPanel->setObjectName(QStringLiteral("browserCoverPanel"));
    coverPanel->setFrameShape(QFrame::StyledPanel);
    auto *coverLayout = new QVBoxLayout(coverPanel);
    coverLayout->setContentsMargins(8, 6, 8, 6);
    coverInfoLabel_ = new QLabel(coverPanel);
    coverInfoLabel_->setObjectName(QStringLiteral("browserCoverInfoLabel"));
    coverInfoLabel_->setWordWrap(true);
    QFont infoFont = coverInfoLabel_->font();
    infoFont.setBold(true);
    coverInfoLabel_->setFont(infoFont);
    coverInfoLabel_->setAccessibleName(QStringLiteral("Boek waarvoor u een omslag zoekt"));
    coverLayout->addWidget(coverInfoLabel_);
    coverNoticeLabel_ = new QLabel(coverSearchNoticeText(), coverPanel);
    coverNoticeLabel_->setObjectName(QStringLiteral("browserCoverNotice"));
    coverNoticeLabel_->setWordWrap(true);
    coverNoticeLabel_->setAccessibleName(QStringLiteral("Privacy-mededeling over Google Afbeeldingen"));
    coverLayout->addWidget(coverNoticeLabel_);
    auto *coverButtons = new QHBoxLayout;
    coverSearchButton_ = new QPushButton(QStringLiteral("Zoek op Google Afbeeldingen"), coverPanel);
    coverSearchButton_->setObjectName(QStringLiteral("browserCoverSearchButton"));
    coverSearchButton_->setAccessibleName(QStringLiteral("Zoek omslag op Google Afbeeldingen"));
    coverSearchButton_->setToolTip(QStringLiteral(
        "Opent Google Afbeeldingen met titel en auteur als zoekterm. Er wordt pas gezocht na deze klik."));
    coverLocalFileButton_ = new QPushButton(QStringLiteral("Lokaal bestand kiezen..."), coverPanel);
    coverLocalFileButton_->setObjectName(QStringLiteral("browserCoverLocalButton"));
    coverLocalFileButton_->setAccessibleName(QStringLiteral("Lokaal omslagbestand kiezen"));
    coverLocalFileButton_->setToolTip(QStringLiteral(
        "Kies een lokaal opgeslagen afbeelding als omslag (bijvoorbeeld na opslaan via de browser)."));
    coverStopButton_ = new QPushButton(QStringLiteral("Omslag zoeken sluiten"), coverPanel);
    coverStopButton_->setObjectName(QStringLiteral("browserCoverStopButton"));
    coverStopButton_->setAccessibleName(QStringLiteral("Omslag zoeken sluiten"));
    coverButtons->addWidget(coverSearchButton_);
    coverButtons->addWidget(coverLocalFileButton_);
    coverButtons->addWidget(coverStopButton_);
    coverButtons->addStretch(1);
    coverLayout->addLayout(coverButtons);
    coverPanel->hide();
    coverPanel_ = coverPanel;
    root->addWidget(coverPanel);

    // Navigation bar.
    auto *navRow = new QHBoxLayout;
    backButton_ = new QPushButton(QStringLiteral("Terug"), this);
    backButton_->setObjectName(QStringLiteral("browserBackButton"));
    backButton_->setAccessibleName(QStringLiteral("Terug in de browser"));
    forwardButton_ = new QPushButton(QStringLiteral("Vooruit"), this);
    forwardButton_->setObjectName(QStringLiteral("browserForwardButton"));
    forwardButton_->setAccessibleName(QStringLiteral("Vooruit in de browser"));
    reloadButton_ = new QPushButton(QStringLiteral("Vernieuwen"), this);
    reloadButton_->setObjectName(QStringLiteral("browserReloadButton"));
    reloadButton_->setAccessibleName(QStringLiteral("Pagina vernieuwen"));
    stopButton_ = new QPushButton(QStringLiteral("Stoppen"), this);
    stopButton_->setObjectName(QStringLiteral("browserStopButton"));
    stopButton_->setAccessibleName(QStringLiteral("Laden stoppen"));
    homeButton_ = new QPushButton(QStringLiteral("Startpagina"), this);
    homeButton_->setObjectName(QStringLiteral("browserHomeButton"));
    homeButton_->setAccessibleName(QStringLiteral("Naar de startpagina van de online bibliotheek"));
    auto *addressLabel = new QLabel(QStringLiteral("Adres:"), this);
    addressEdit_ = new QLineEdit(this);
    addressEdit_->setObjectName(QStringLiteral("browserAddressEdit"));
    addressEdit_->setAccessibleName(QStringLiteral("Webadres"));
    addressEdit_->setPlaceholderText(QStringLiteral("Voer een http- of https-adres in"));
    addressEdit_->setClearButtonEnabled(true);
    addressLabel->setBuddy(addressEdit_);
    navRow->addWidget(backButton_);
    navRow->addWidget(forwardButton_);
    navRow->addWidget(reloadButton_);
    navRow->addWidget(stopButton_);
    navRow->addWidget(homeButton_);
    navRow->addWidget(addressLabel);
    navRow->addWidget(addressEdit_, 1);
    root->addLayout(navRow);

    progressBar_ = new QProgressBar(this);
    progressBar_->setObjectName(QStringLiteral("browserProgressBar"));
    progressBar_->setMaximumHeight(6);
    progressBar_->setTextVisible(false);
    progressBar_->setAccessibleName(QStringLiteral("Laadvoortgang"));
    progressBar_->hide();
    root->addWidget(progressBar_);

    // WebEngine profile and view (persistent cookies/session, separate from reader).
    if (settings_) {
        QDir().mkpath(QDir(settings_->appDataDir()).absoluteFilePath(QStringLiteral("browser-profile")));
        QDir().mkpath(QDir(settings_->cacheDir()).absoluteFilePath(QStringLiteral("browser-cache")));
    }
    const QString cacheBaseForStart = settings_ ? settings_->cacheDir() : QDir::homePath();
    QDir().mkpath(cacheBaseForStart);
    startPageFilePath_ = QDir(cacheBaseForStart).absoluteFilePath(QStringLiteral("startpage.html"));
    profile_ = new QWebEngineProfile(QStringLiteral("DaisyLinuxBrowser"), this);
    profile_->setPersistentStoragePath(
        QDir(settings_ ? settings_->appDataDir() : QDir::homePath()).absoluteFilePath(QStringLiteral("browser-profile")));
    profile_->setCachePath(
        QDir(settings_ ? settings_->cacheDir() : QDir::homePath()).absoluteFilePath(QStringLiteral("browser-cache")));
    profile_->setHttpCacheType(QWebEngineProfile::DiskHttpCache);
    profile_->setPersistentCookiesPolicy(QWebEngineProfile::AllowPersistentCookies);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    profile_->setPersistentPermissionsPolicy(QWebEngineProfile::PersistentPermissionsPolicy::AskEveryTime);
#endif
    profile_->setSpellCheckEnabled(false);
    if (QWebEngineSettings *s = profile_->settings()) {
        s->setAttribute(QWebEngineSettings::JavascriptEnabled, true);
        s->setAttribute(QWebEngineSettings::PluginsEnabled, false);
        s->setAttribute(QWebEngineSettings::FullScreenSupportEnabled, false);
        s->setAttribute(QWebEngineSettings::HyperlinkAuditingEnabled, false);
        s->setAttribute(QWebEngineSettings::DnsPrefetchEnabled, false);
        s->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, false);
        s->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, true);
        s->setAttribute(QWebEngineSettings::ErrorPageEnabled, true);
        s->setAttribute(QWebEngineSettings::JavascriptCanAccessClipboard, false);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        s->setAttribute(QWebEngineSettings::ForceDarkMode, darkTheme_);
#endif
    }

    auto *view = new BrowserWebView(this);
    view_ = view;
    view_->setObjectName(QStringLiteral("browserWebView"));
    view_->setAccessibleName(QStringLiteral("Interne browser"));
    view_->setAccessibleDescription(QStringLiteral(
        "Webweergave voor online bibliotheken en het zoeken naar omslagen. Alleen http- en https-koppelingen en de startpagina zijn toegestaan."));
    page_ = new BrowserPage(profile_, view_);
    page_->setBackgroundColor(darkTheme_ ? QColor(QStringLiteral("#17181a"))
                                         : QColor(QStringLiteral("#ffffff")));
    page_->startPageLocalUrl = QUrl::fromLocalFile(startPageFilePath_);
    page_->onBlockedNavigation = [this](const QUrl &url) {
        emit statusMessage(QStringLiteral("Navigatie naar '%1' geweigerd: alleen http- en https-adressen en de startpagina zijn toegestaan.")
                               .arg(url.toString()));
    };
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    connect(page_, &QWebEnginePage::permissionRequested, this,
            [this](QWebEnginePermission permission) {
                if (!permission.isValid())
                    return;
                permission.deny();
                emit statusMessage(QStringLiteral("Toestemmingsverzoek van een website geweigerd "
                                                  "(camera, microfoon, locatie, meldingen en dergelijke staan uit)."));
            });
#else
    connect(page_, &QWebEnginePage::featurePermissionRequested, this,
            [this](const QUrl &origin, QWebEnginePage::Feature feature) {
                page_->setFeaturePermission(origin, feature, QWebEnginePage::PermissionDeniedByUser);
                emit statusMessage(QStringLiteral("Toestemmingsverzoek van een website geweigerd "
                                                  "(camera, microfoon, locatie, meldingen en dergelijke staan uit)."));
            });
#endif
    connect(page_, &QWebEnginePage::newWindowRequested, this,
            [this](QWebEngineNewWindowRequest &request) {
                const QUrl url = request.requestedUrl();
                if (isHttpUrl(url)) {
                    request.openIn(page_);
                    emit statusMessage(QStringLiteral("Nieuw venster geopend in dezelfde weergave."));
                } else {
                    emit statusMessage(QStringLiteral("Nieuw venster geweigerd: alleen http- en https-koppelingen zijn toegestaan."));
                }
            });
    view_->setPage(page_);
    view->onContextMenu = [this](const QPoint &localPos, const QPoint &globalPos) {
        if (!coverMode_)
            return false;
        return showContextMenuForCoverMode(localPos, globalPos);
    };
    connect(page_, &QWebEnginePage::loadStarted, this, &BrowserView::onLoadStarted);
    connect(page_, &QWebEnginePage::loadProgress, this, &BrowserView::onLoadProgress);
    connect(page_, &QWebEnginePage::loadFinished, this, &BrowserView::onLoadFinished);
    connect(page_, &QWebEnginePage::urlChanged, this, &BrowserView::onUrlChanged);
    connect(profile_, &QWebEngineProfile::downloadRequested, this, &BrowserView::onDownloadRequested);
    root->addWidget(view_, 1);

    // Visible downloads panel with progress and cancel.
    auto *dlPanel = new QFrame(this);
    dlPanel->setObjectName(QStringLiteral("browserDownloadsPanel"));
    dlPanel->setFrameShape(QFrame::StyledPanel);
    auto *dlLayout = new QVBoxLayout(dlPanel);
    dlLayout->setContentsMargins(6, 4, 6, 4);
    auto *dlLabel = new QLabel(QStringLiteral("Downloads"), dlPanel);
    QFont dlFont = dlLabel->font();
    dlFont.setBold(true);
    dlLabel->setFont(dlFont);
    dlLayout->addWidget(dlLabel);
    downloadsList_ = new QListWidget(dlPanel);
    downloadsList_->setObjectName(QStringLiteral("browserDownloadsList"));
    downloadsList_->setAccessibleName(QStringLiteral("Lijst met downloads en hun voortgang"));
    downloadsList_->setMaximumHeight(110);
    downloadsList_->setSelectionMode(QAbstractItemView::SingleSelection);
    connect(downloadsList_, &QListWidget::itemSelectionChanged, this, &BrowserView::onDownloadSelectionChanged);
    dlLayout->addWidget(downloadsList_);
    auto *dlButtons = new QHBoxLayout;
    cancelDownloadButton_ = new QPushButton(QStringLiteral("Geselecteerde download annuleren"), dlPanel);
    cancelDownloadButton_->setObjectName(QStringLiteral("browserCancelDownloadButton"));
    cancelDownloadButton_->setAccessibleName(QStringLiteral("Geselecteerde download annuleren"));
    cancelDownloadButton_->setEnabled(false);
    connect(cancelDownloadButton_, &QPushButton::clicked, this, &BrowserView::onCancelSelectedDownload);
    dlButtons->addWidget(cancelDownloadButton_);
    dlButtons->addStretch(1);
    dlLayout->addLayout(dlButtons);
    dlPanel->hide();
    downloadsPanel_ = dlPanel;
    root->addWidget(downloadsPanel_);

    connect(backButton_, &QPushButton::clicked, this, [this]() {
        page_->triggerAction(QWebEnginePage::Back);
    });
    connect(forwardButton_, &QPushButton::clicked, this, [this]() {
        page_->triggerAction(QWebEnginePage::Forward);
    });
    connect(reloadButton_, &QPushButton::clicked, this, [this]() {
        page_->triggerAction(QWebEnginePage::Reload);
    });
    connect(stopButton_, &QPushButton::clicked, this, [this]() {
        page_->triggerAction(QWebEnginePage::Stop);
    });
    connect(homeButton_, &QPushButton::clicked, this, &BrowserView::goHome);
    connect(addressEdit_, &QLineEdit::returnPressed, this, &BrowserView::onAddressEntered);
    connect(coverSearchButton_, &QPushButton::clicked, this, &BrowserView::onCoverSearchClicked);
    connect(coverLocalFileButton_, &QPushButton::clicked, this, &BrowserView::onCoverLocalFileClicked);
    connect(coverStopButton_, &QPushButton::clicked, this, &BrowserView::onCoverPanelStop);

    backButton_->setEnabled(false);
    forwardButton_->setEnabled(false);
    reloadButton_->setEnabled(false);
    stopButton_->setEnabled(false);
    addressEdit_->setEnabled(true);
    coverNoticeLabel_->setText(coverSearchNoticeText());
}

void BrowserView::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (!initializedHome_) {
        initializedHome_ = true;
        goHome();
    }
}

void BrowserView::goHome()
{
    if (!page_)
        return;
    initializedHome_ = true;
    QDir().mkpath(QFileInfo(startPageFilePath_).absolutePath());
    QSaveFile file(startPageFilePath_);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(startPageHtml(darkTheme_).toUtf8());
        file.commit();
    }
    const QUrl localUrl = QUrl::fromLocalFile(startPageFilePath_);
    page_->startPageLocalUrl = localUrl;
    page_->load(localUrl);
    if (addressEdit_)
        addressEdit_->setText(startPageUrl());
    emit statusMessage(QStringLiteral("Startpagina van de online bibliotheek."));
}

void BrowserView::refreshTheme()
{
    const bool dark = isDarkAppTheme();
    if (darkTheme_ == dark)
        return;
    darkTheme_ = dark;
    if (profile_) {
        if (QWebEngineSettings *s = profile_->settings()) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
            s->setAttribute(QWebEngineSettings::ForceDarkMode, dark);
#else
            Q_UNUSED(s);
#endif
        }
    }
    if (page_) {
        page_->setBackgroundColor(dark ? QColor(QStringLiteral("#17181a"))
                                       : QColor(QStringLiteral("#ffffff")));
        const QUrl current = page_->url();
        const bool atHome = initializedHome_ &&
                            (current == QUrl::fromLocalFile(startPageFilePath_) ||
                             current.scheme().compare(QLatin1String("daisy-start"), Qt::CaseInsensitive) == 0);
        if (atHome)
            goHome();
    }
    if (view_)
        view_->update();
}

void BrowserView::loadExternalUrl(const QUrl &url)
{
    if (!page_)
        return;
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("daisy-start")) {
        goHome();
        return;
    }
    if (!isHttpUrl(url)) {
        emit statusMessage(QStringLiteral("Alleen http- en https-adressen kunnen worden geopend."));
        return;
    }
    page_->load(url);
    emit statusMessage(QStringLiteral("Pagina laden: %1").arg(url.toString()));
}

QString BrowserView::currentUrlString() const
{
    if (page_) {
        const QUrl u = page_->url();
        if (u == QUrl::fromLocalFile(startPageFilePath_))
            return startPageUrl();
        if (u.isValid() && !u.isEmpty() && u.scheme() != QLatin1String("about"))
            return u.toString();
    }
    return addressEdit_ ? addressEdit_->text() : QString();
}

QWebEngineView *BrowserView::webViewForTest() const
{
    return view_;
}

bool BrowserView::navigateFromAddress(const QString &input)
{
    QString text = input.trimmed();
    if (text.isEmpty())
        return false;
    if (text.compare(startPageUrl(), Qt::CaseInsensitive) == 0 ||
        text.compare(QStringLiteral("start"), Qt::CaseInsensitive) == 0 ||
        text.compare(QStringLiteral("startpagina"), Qt::CaseInsensitive) == 0) {
        goHome();
        return true;
    }
    if (!text.contains(QStringLiteral("://"))) {
        if (text.startsWith(QLatin1String("http:")) || text.startsWith(QLatin1String("https:"))) {
            // has scheme without // (rare); leave to QUrl
        } else if (text.contains(QLatin1Char(':')) &&
                   !text.startsWith(QLatin1String("http:")) && !text.startsWith(QLatin1String("https:"))) {
            emit statusMessage(QStringLiteral("Alleen http- en https-adressen kunnen worden geopend."));
            return false;
        } else {
            text.prepend(QStringLiteral("https://"));
        }
    }
    const QUrl url = QUrl::fromUserInput(text);
    if (!isHttpUrl(url)) {
        emit statusMessage(QStringLiteral("Alleen http- en https-adressen kunnen worden geopend."));
        return false;
    }
    loadExternalUrl(url);
    return true;
}

void BrowserView::onAddressEntered()
{
    navigateFromAddress(addressEdit_->text());
}

void BrowserView::onLoadStarted()
{
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    progressBar_->show();
    updateNavigationButtons();
}

void BrowserView::onLoadProgress(int progress)
{
    progressBar_->setValue(progress);
}

void BrowserView::onLoadFinished(bool ok)
{
    progressBar_->hide();
    updateNavigationButtons();
    if (ok) {
        const QString title = page_->title();
        emit statusMessage(title.isEmpty() ? QStringLiteral("Pagina geladen.")
                                           : QStringLiteral("Pagina geladen: %1").arg(title));
    } else {
        emit statusMessage(QStringLiteral("De pagina kon niet worden geladen: %1").arg(page_->url().toString()));
    }
}

void BrowserView::onUrlChanged(const QUrl &url)
{
    if (addressEdit_ && !addressEdit_->hasFocus()) {
        if (url.scheme() == QLatin1String("daisy-start") ||
            url == QUrl::fromLocalFile(startPageFilePath_))
            addressEdit_->setText(startPageUrl());
        else
            addressEdit_->setText(url.toString());
    }
    updateNavigationButtons();
}

void BrowserView::updateNavigationButtons()
{
    if (!page_ || !view_)
        return;
    backButton_->setEnabled(view_->history()->canGoBack());
    forwardButton_->setEnabled(view_->history()->canGoForward());
    const bool loading = page_->isLoading();
    reloadButton_->setEnabled(!loading);
    stopButton_->setEnabled(loading);
}

void BrowserView::startCoverSearch(const Book &book)
{
    coverMode_ = true;
    coverTargetBook_ = book;
    if (catalog_) {
        if (const auto fresh = catalog_->bookById(book.id))
            coverTargetBook_ = *fresh;
    }
    rebuildCoverPanel();
    coverPanel_->show();
    coverSearchButton_->setFocus(Qt::OtherFocusReason);
    emit statusMessage(QStringLiteral("Omslag zoeken voor '%1'. Klik op 'Zoek op Google Afbeeldingen' om te zoeken.")
                           .arg(coverTargetBook_.title));
}

void BrowserView::rebuildCoverPanel()
{
    if (!coverMode_ || !coverPanel_) {
        if (coverPanel_)
            coverPanel_->hide();
        return;
    }
    coverInfoLabel_->setText(
        QStringLiteral("Omslag zoeken voor: %1 — %2")
            .arg(coverTargetBook_.title,
                 coverTargetBook_.authors.isEmpty() ? QStringLiteral("Onbekende auteur")
                                                    : coverTargetBook_.authors.join(QStringLiteral(", "))));
    coverNoticeLabel_->setText(coverSearchNoticeText());
}

void BrowserView::leaveCoverSearch()
{
    coverMode_ = false;
    coverTargetBook_ = Book();
    pendingDownloadPurposes_.clear();
    if (coverPanel_)
        coverPanel_->hide();
    emit statusMessage(QStringLiteral("Omslag zoeken gesloten."));
}

void BrowserView::onCoverPanelStop()
{
    leaveCoverSearch();
}

void BrowserView::onCoverSearchClicked()
{
    if (!coverMode_ || coverTargetBook_.id.isEmpty())
        return;
    if (settings_ && !settings_->coverSearchNoticeAcknowledged()) {
        QMessageBox box(QMessageBox::Information, QStringLiteral("Omslag zoeken via Google Afbeeldingen"),
                        coverSearchNoticeText(), QMessageBox::NoButton, this);
        QPushButton *ok = box.addButton(QStringLiteral("Akkoord en zoeken"), QMessageBox::AcceptRole);
        box.addButton(QStringLiteral("Annuleren"), QMessageBox::RejectRole);
        box.setDefaultButton(ok);
        box.exec();
        if (box.clickedButton() != ok)
            return;
        settings_->setCoverSearchNoticeAcknowledged(true);
        settings_->sync();
    }
    const QString url = coverSearchUrlForBook(coverTargetBook_);
    loadExternalUrl(QUrl(url));
    emit statusMessage(QStringLiteral("Google Afbeeldingen wordt geopend met titel en auteur als zoekterm."));
}

void BrowserView::onCoverLocalFileClicked()
{
    if (!coverMode_ || coverTargetBook_.id.isEmpty())
        return;
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Lokaal omslagbestand kiezen"), QString(),
        QStringLiteral("Afbeeldingen (*.jpg *.jpeg *.png *.webp)"));
    if (path.isEmpty())
        return;
    QImage img;
    QString err;
    if (!CoverManager::loadValidatedImage(path, &img, &err)) {
        QMessageBox::warning(this, QStringLiteral("Ongeldige omslagafbeelding"),
                             QStringLiteral("De gekozen afbeelding kan niet als omslag worden gebruikt.\n\n%1").arg(err));
        return;
    }
    CoverDialog dialog(img, coverTargetBook_.title, this);
    if (dialog.exec() != QDialog::Accepted) {
        emit statusMessage(QStringLiteral("Omslag niet opgeslagen."));
        return;
    }
    applyCoverForTarget(dialog.editedCover(600), QStringLiteral("user"));
}

bool BrowserView::applyCoverForTarget(const QImage &image, const QString &source)
{
    if (!catalog_ || !covers_ || coverTargetBook_.id.isEmpty())
        return false;
    Book book = catalog_->bookById(coverTargetBook_.id).value_or(coverTargetBook_);
    QString saved;
    QString err;
    if (!covers_->applyCoverImage(book, image, source, false, &saved, &err)) {
        emit statusMessage(QStringLiteral("Omslag opslaan mislukt: %1").arg(err));
        QMessageBox::warning(this, QStringLiteral("Omslag opslaan mislukt"), err);
        return false;
    }
    if (!catalog_->saveCoverInfo(book.id, saved, source, book.originalCoverPath, &err)) {
        emit statusMessage(QStringLiteral("Omslag opslaan mislukt: %1").arg(err));
        QMessageBox::warning(this, QStringLiteral("Omslag opslaan mislukt"), err);
        return false;
    }
    book.coverPath = saved;
    book.coverSource = source;
    coverTargetBook_ = book;
    emit coverUpdated(book.id);
    emit statusMessage(QStringLiteral("Omslag opgeslagen."));
    return true;
}

bool BrowserView::triggerCoverDownload(const QUrl &imageUrl, const QUrl &anchorUrl)
{
    if (!isHttpUrl(imageUrl)) {
        emit statusMessage(QStringLiteral("Deze afbeeldingskoppeling is niet toegestaan (alleen http en https)."));
        return false;
    }
    if (isLikelyGoogleThumbnail(imageUrl)) {
        QMessageBox box(QMessageBox::Warning, QStringLiteral("Lage resolutie"),
                        QStringLiteral("Dit is waarschijnlijk een lage-resolutie Google-thumbnail. "
                                       "Voor een scherpe omslag kunt u beter eerst de bronafbeelding openen "
                                       "en die als omslag gebruiken."),
                        QMessageBox::NoButton, this);
        QPushButton *sourceButton = box.addButton(QStringLiteral("Bronafbeelding openen"), QMessageBox::AcceptRole);
        QPushButton *useButton = box.addButton(QStringLiteral("Toch gebruiken"), QMessageBox::DestructiveRole);
        box.addButton(QStringLiteral("Annuleren"), QMessageBox::RejectRole);
        box.setDefaultButton(sourceButton);
        box.exec();
        if (box.clickedButton() == sourceButton) {
            openSourceImage(anchorUrl, imageUrl);
            return true;
        }
        if (box.clickedButton() != useButton)
            return false;
    }
    QString name = QFileInfo(imageUrl.path(QUrl::FullyDecoded)).fileName();
    if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
        name = QStringLiteral("omslag-download");
    pendingDownloadPurposes_.enqueue(DownloadPurpose::Cover);
    // Avoid leaving a stale queued purpose if the browser refuses to start the download.
    QTimer::singleShot(6000, this, [this]() {
        if (!pendingDownloadPurposes_.isEmpty())
            pendingDownloadPurposes_.clear();
    });
    page_->download(imageUrl, name);
    emit statusMessage(QStringLiteral("Download gestart voor omslag: %1").arg(name));
    return true;
}

bool BrowserView::openSourceImage(const QUrl &anchorUrl, const QUrl &imageUrl)
{
    QUrl sourceUrl;
    if (isHttpUrl(anchorUrl)) {
        QUrlQuery query(anchorUrl);
        if (query.hasQueryItem(QStringLiteral("imgurl"))) {
            const QString raw = query.queryItemValue(QStringLiteral("imgurl"), QUrl::FullyDecoded);
            sourceUrl = QUrl(raw);
            if (!isHttpUrl(sourceUrl))
                sourceUrl = QUrl(QUrl::fromPercentEncoding(query.queryItemValue(QStringLiteral("imgurl")).toUtf8()));
        } else if (!isLikelyGoogleThumbnail(anchorUrl) &&
                   anchorUrl.path() != QLatin1String("/imgres") &&
                   anchorUrl.path() != QLatin1String("/search")) {
            const QString p = anchorUrl.path().toLower();
            if (p.endsWith(QLatin1String(".jpg")) || p.endsWith(QLatin1String(".jpeg")) ||
                p.endsWith(QLatin1String(".png")) || p.endsWith(QLatin1String(".webp")))
                sourceUrl = anchorUrl;
        }
    }
    if (!isHttpUrl(sourceUrl) && isHttpUrl(imageUrl) && !isLikelyGoogleThumbnail(imageUrl))
        sourceUrl = imageUrl;
    if (!isHttpUrl(sourceUrl)) {
        emit statusMessage(QStringLiteral("Geen bronafbeelding gevonden. Open de afbeelding via Google of "
                                          "gebruik de afbeelding als omslag."));
        return false;
    }
    loadExternalUrl(sourceUrl);
    return true;
}

bool BrowserView::showContextMenuForCoverMode(const QPoint &localViewPos, const QPoint &globalPos)
{
    if (!coverMode_ || !page_)
        return false;
    const qreal zoom = page_->zoomFactor() > 0.01 ? page_->zoomFactor() : 1.0;
    const double x = localViewPos.x() / zoom;
    const double y = localViewPos.y() / zoom;
    const QString script = QStringLiteral(
                               "(function(){var el=document.elementFromPoint(%1,%2);"
                               "while(el && el.tagName!=='IMG'){el=el.parentElement;}"
                               "if(!el) return '';"
                               "var a=el.closest?el.closest('a'):null;"
                               "return JSON.stringify({src: el.currentSrc || el.src || '',"
                               "anchor: a ? a.href : ''});})()")
                               .arg(x)
                               .arg(y);
    QPointer<BrowserView> self(this);
    page_->runJavaScript(script, [self, globalPos](const QVariant &result) {
        if (!self)
            return;
        QUrl srcUrl;
        QUrl anchorUrl;
        const QString json = result.toString();
        if (!json.isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
            if (doc.isObject()) {
                const QJsonObject obj = doc.object();
                srcUrl = QUrl(obj.value(QStringLiteral("src")).toString());
                anchorUrl = QUrl(obj.value(QStringLiteral("anchor")).toString());
            }
        }
        QMenu menu;
        menu.setObjectName(QStringLiteral("coverContextMenu"));
        menu.setAccessibleName(QStringLiteral("Contextmenu voor afbeeldingen"));
        QAction *useAction = nullptr;
        QAction *sourceAction = nullptr;
        if (isHttpUrl(srcUrl)) {
            useAction = menu.addAction(QStringLiteral("Als omslag gebruiken"));
            useAction->setObjectName(QStringLiteral("coverUseAction"));
            sourceAction = menu.addAction(QStringLiteral("Bronafbeelding openen"));
            sourceAction->setObjectName(QStringLiteral("coverSourceAction"));
        } else {
            QAction *none = menu.addAction(QStringLiteral("Geen afbeelding onder de cursor"));
            none->setEnabled(false);
        }
        menu.addSeparator();
        QAction *backAction = menu.addAction(QStringLiteral("Terug"));
        backAction->setEnabled(self->view_->history()->canGoBack());
        QAction *forwardAction = menu.addAction(QStringLiteral("Vooruit"));
        forwardAction->setEnabled(self->view_->history()->canGoForward());
        QAction *reloadAction = menu.addAction(QStringLiteral("Vernieuwen"));
        QAction *homeAction = menu.addAction(QStringLiteral("Startpagina"));
        QAction *chosen = menu.exec(globalPos);
        if (!chosen || !self)
            return;
        if (chosen == useAction) {
            self->triggerCoverDownload(srcUrl, anchorUrl);
        } else if (chosen == sourceAction) {
            self->openSourceImage(anchorUrl, srcUrl);
        } else if (chosen == backAction) {
            self->page_->triggerAction(QWebEnginePage::Back);
        } else if (chosen == forwardAction) {
            self->page_->triggerAction(QWebEnginePage::Forward);
        } else if (chosen == reloadAction) {
            self->page_->triggerAction(QWebEnginePage::Reload);
        } else if (chosen == homeAction) {
            self->goHome();
        }
    });
    return true;
}

void BrowserView::onCoverReady(const QString &jobId, const QString &filePath)
{
    if (!coverMode_ || coverTargetBook_.id.isEmpty()) {
        downloads_->cleanupJobFiles(jobId);
        emit statusMessage(QStringLiteral("Afbeelding gedownload, maar er is geen boek geselecteerd voor de omslag."));
        return;
    }
    QImage img;
    QString err;
    if (!CoverManager::loadValidatedImage(filePath, &img, &err)) {
        emit statusMessage(QStringLiteral("Ongeldige omslagafbeelding: %1").arg(err));
        downloads_->cleanupJobFiles(jobId);
        return;
    }
    CoverDialog dialog(img, coverTargetBook_.title, this);
    if (dialog.exec() == QDialog::Accepted) {
        if (applyCoverForTarget(dialog.editedCover(600), QStringLiteral("google")))
            emit statusMessage(QStringLiteral("Omslag opgeslagen en direct bijgewerkt."));
    } else {
        emit statusMessage(QStringLiteral("Omslag niet opgeslagen."));
    }
    downloads_->cleanupJobFiles(jobId);
}

void BrowserView::onDownloadRequested(QWebEngineDownloadRequest *request)
{
    if (!request || !downloads_)
        return;
    DownloadPurpose purpose = DownloadPurpose::Book;
    if (!pendingDownloadPurposes_.isEmpty())
        purpose = pendingDownloadPurposes_.dequeue();
    QString suggested = request->downloadFileName();
    if (purpose == DownloadPurpose::Cover && suggested.trimmed().isEmpty())
        suggested = QStringLiteral("omslag-download");
    const QString jobId = downloads_->registerStagingDownload(suggested, purpose, request->url());
    const auto job = downloads_->job(jobId);
    if (!job.has_value()) {
        request->cancel();
        return;
    }
    request->setDownloadDirectory(job->stagingDir);
    request->setDownloadFileName(job->safeName);
    activeRequests_.insert(jobId, request);
    connect(request, &QWebEngineDownloadRequest::receivedBytesChanged, this, [this, jobId, request]() {
        if (!downloads_)
            return;
        downloads_->updateProgress(jobId, request->receivedBytes(), request->totalBytes());
        if (const auto j = downloads_->job(jobId); j && j->state == DownloadState::Failed)
            request->cancel();
    });
    connect(request, &QWebEngineDownloadRequest::totalBytesChanged, this, [this, jobId, request]() {
        if (downloads_)
            downloads_->updateProgress(jobId, request->receivedBytes(), request->totalBytes());
    });
    connect(request, &QWebEngineDownloadRequest::stateChanged, this,
            [this, jobId, request](QWebEngineDownloadRequest::DownloadState state) {
                if (state == QWebEngineDownloadRequest::DownloadRequested ||
                    state == QWebEngineDownloadRequest::DownloadInProgress)
                    return;
                activeRequests_.remove(jobId);
                if (!downloads_)
                    return;
                if (state == QWebEngineDownloadRequest::DownloadCompleted) {
                    downloads_->finishDownload(jobId, true);
                } else if (state == QWebEngineDownloadRequest::DownloadCancelled) {
                    downloads_->finishDownload(jobId, false, QStringLiteral("Download geannuleerd."));
                } else {
                    downloads_->finishDownload(jobId, false, request->interruptReasonString());
                }
            });
    request->accept();
    downloadsPanel_->show();
    updateDownloadsList();
    emit statusMessage(QStringLiteral("Download gestart: %1").arg(job->safeName));
}

QWebEngineDownloadRequest *BrowserView::requestForJob(const QString &jobId) const
{
    const QPointer<QWebEngineDownloadRequest> req = activeRequests_.value(jobId);
    return req ? req.data() : nullptr;
}

void BrowserView::onCancelRequested(const QString &jobId)
{
    if (QWebEngineDownloadRequest *req = requestForJob(jobId))
        req->cancel();
}

void BrowserView::onJobChanged(const QString &)
{
    if (downloadsPanel_ && downloads_ && !downloads_->jobs().isEmpty())
        downloadsPanel_->show();
    updateDownloadsList();
}

void BrowserView::onJobCompleted(const QString &jobId)
{
    updateDownloadsList();
    if (!downloads_)
        return;
    const auto job = downloads_->job(jobId);
    if (!job.has_value())
        return;
    if (job->state == DownloadState::Failed) {
        emit statusMessage(job->message.isEmpty() ? job->error : job->message);
        if (job->purpose == DownloadPurpose::Cover) {
            // A failed image download is announced; the user can retry or choose a local file.
            coverInfoLabel_->setToolTip(job->message);
        }
    } else if (job->state == DownloadState::Cancelled) {
        emit statusMessage(QStringLiteral("Download geannuleerd."));
    }
}

void BrowserView::onBookImportFinished(const QString &, bool ok, const QString &message,
                                       const QString &bookId)
{
    if (!message.isEmpty())
        emit statusMessage(message);
    if (ok && !bookId.isEmpty())
        emit bookImported(bookId);
}

void BrowserView::updateDownloadsList()
{
    if (!downloads_ || !downloadsList_ || !downloadsPanel_)
        return;
    const QVector<DownloadJob> jobs = downloads_->jobs();
    if (jobs.isEmpty()) {
        downloadsPanel_->hide();
        downloadsList_->clear();
        cancelDownloadButton_->setEnabled(false);
        return;
    }
    downloadsPanel_->show();
    const QString keep = downloadsList_->currentItem()
                             ? downloadsList_->currentItem()->data(Qt::UserRole).toString()
                             : lastDownloadSelectedJob_;
    QSignalBlocker blocker(downloadsList_);
    downloadsList_->clear();
    int selectRow = -1;
    for (const DownloadJob &job : jobs) {
        QString prefix = (job.purpose == DownloadPurpose::Cover) ? QStringLiteral("Omslag") : QStringLiteral("Boek");
        QString stateText;
        switch (job.state) {
        case DownloadState::Active: {
            if (job.totalBytes > 0) {
                const int pct = static_cast<int>((job.receivedBytes * 100) / job.totalBytes);
                stateText = QStringLiteral("bezig — %1% (%2 van %3)")
                                .arg(pct)
                                .arg(formatBytes(job.receivedBytes), formatBytes(job.totalBytes));
            } else {
                stateText = QStringLiteral("bezig — %1 ontvangen").arg(formatBytes(job.receivedBytes));
            }
            break;
        }
        case DownloadState::Completed:
            stateText = QStringLiteral("voltooid — %1").arg(job.message);
            break;
        case DownloadState::Cancelled:
            stateText = QStringLiteral("geannuleerd — %1").arg(job.message);
            break;
        case DownloadState::Failed:
            stateText = QStringLiteral("mislukt — %1").arg(job.message.isEmpty() ? job.error : job.message);
            break;
        }
        if (!job.savedPath.isEmpty() && job.state == DownloadState::Failed)
            stateText += QStringLiteral(" (bewaard als %1)").arg(job.savedPath);
        const QString text = QStringLiteral("%1: %2 — %3").arg(prefix, job.safeName, stateText);
        auto *item = new QListWidgetItem(text, downloadsList_);
        item->setData(Qt::UserRole, job.id);
        item->setData(Qt::AccessibleTextRole, text);
        item->setToolTip(text);
        if (job.id == keep)
            selectRow = downloadsList_->count() - 1;
    }
    if (selectRow < 0)
        selectRow = 0;
    if (selectRow >= 0) {
        downloadsList_->setCurrentRow(selectRow);
        lastDownloadSelectedJob_ = downloadsList_->item(selectRow)->data(Qt::UserRole).toString();
    }
    blocker.unblock();
    onDownloadSelectionChanged();
}

void BrowserView::onDownloadSelectionChanged()
{
    if (!downloadsList_ || !cancelDownloadButton_)
        return;
    QListWidgetItem *item = downloadsList_->currentItem();
    bool active = false;
    if (item && downloads_) {
        lastDownloadSelectedJob_ = item->data(Qt::UserRole).toString();
        const auto job = downloads_->job(lastDownloadSelectedJob_);
        active = job.has_value() && job->state == DownloadState::Active;
    }
    cancelDownloadButton_->setEnabled(active);
}

void BrowserView::onCancelSelectedDownload()
{
    if (!downloadsList_ || !downloads_)
        return;
    QListWidgetItem *item = downloadsList_->currentItem();
    if (!item)
        return;
    const QString jobId = item->data(Qt::UserRole).toString();
    downloads_->cancelDownload(jobId);
    emit statusMessage(QStringLiteral("Download geannuleerd."));
    updateDownloadsList();
}

} // namespace daisy
