#include "ui/main_window.h"

#include "core/clock.h"
#include "playback/playback_session.h"
#include "playback/planner.h"
#include "ui/app_theme.h"
#include "ui/browser_view.h"
#include "ui/library_view.h"
#include "ui/reader_view.h"
#include "ui/shortcuts_dialog.h"
#include "ui/transport_bar.h"
#include "daisy/book_loader.h"
#include "library/catalog.h"
#include "library/cover_manager.h"
#include "library/import_service.h"
#include "library/settings.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QAccessible>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QStatusBar>
#include <QStyleHints>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>
#include <QWebEngineView>

static void initDaisyResources()
{
    Q_INIT_RESOURCE(resources);
}

namespace daisy {

MainWindow::MainWindow(const QString &baseDir, QWidget *parent)
    : QMainWindow(parent)
{
    initDaisyResources();
    setObjectName(QStringLiteral("mainWindow"));
    setWindowTitle(QStringLiteral("DaisyLinux — DAISY 2.02-speler"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/daisyplayer.svg")));
    setAcceptDrops(true);

    if (baseDir.isEmpty()) {
        settings_ = std::make_unique<Settings>();
        dataDir_ = settings_->appDataDir();
        cacheDir_ = settings_->cacheDir();
    } else {
        const QString base = QDir::cleanPath(baseDir);
        dataDir_ = QDir(base).absoluteFilePath(QStringLiteral("data"));
        cacheDir_ = QDir(base).absoluteFilePath(QStringLiteral("cache"));
        QDir().mkpath(dataDir_);
        QDir().mkpath(cacheDir_);
        settings_ = std::make_unique<Settings>(QDir(base).absoluteFilePath(QStringLiteral("settings.ini")));
    }
    QDir().mkpath(dataDir_);
    QDir().mkpath(cacheDir_);
    QDir().mkpath(QDir(dataDir_).absoluteFilePath(QStringLiteral("books")));

    // Apply the persisted appearance before widgets are built so every view
    // (including the embedded browser and reader) starts in the right theme.
    daisy::applyAppTheme(settings_->appTheme());

    catalog_ = std::make_unique<Catalog>();
    QString catalogError;
    catalogOk_ = catalog_->open(QDir(dataDir_).absoluteFilePath(QStringLiteral("catalog.sqlite")),
                                &catalogError);
    covers_ = std::make_unique<CoverManager>(dataDir_);
    importService_ = std::make_unique<ImportService>(
        catalog_.get(), covers_.get(), QDir(dataDir_).absoluteFilePath(QStringLiteral("books")),
        QDir(cacheDir_).absoluteFilePath(QStringLiteral("import-staging")));
    if (catalogOk_)
        importService_->cleanupOldStaging();

    buildUi();
    buildActions();

    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this,
            [this](Qt::ColorScheme) {
                if (!settings_ || settings_->appTheme() != AppTheme::System)
                    return;
                daisy::applyAppTheme(AppTheme::System);
                refreshThemeDependentViews();
                syncThemeActions();
            });

    qApp->installEventFilter(this);
    if (!catalogOk_) {
        announce(QStringLiteral("Catalogus kon niet worden geopend: %1").arg(catalogError));
        QTimer::singleShot(0, this, [this, catalogError]() {
            QMessageBox::critical(this, QStringLiteral("Catalogusfout"),
                                  QStringLiteral("De bibliotheekcatalogus kon niet worden geopend:\n\n%1")
                                      .arg(catalogError));
        });
    } else {
        const int count = catalog_->allBooks().size();
        announce(count == 0 ? QStringLiteral("Bibliotheek is leeg. Importeer een DAISY 2.02-boek om te beginnen.")
                            : QStringLiteral("Bibliotheek met %1 boek%2.").arg(count).arg(count == 1 ? QString() : QStringLiteral("en")));
    }
}

MainWindow::~MainWindow()
{
    if (qApp)
        qApp->removeEventFilter(this);
    // Close the reader and destroy the widget tree before services are torn down:
    // child widgets (reader/browser) still use the catalog, covers and settings.
    if (reader_ && readerOpen_) {
        reader_->closeBook(true);
        readerOpen_ = false;
    }
    if (QWidget *central = takeCentralWidget()) {
        delete central;
    }
    tabs_ = nullptr;
    library_ = nullptr;
    reader_ = nullptr;
    browser_ = nullptr;
    daisy::restoreOriginalAppTheme();
}

void MainWindow::buildUi()
{
    auto *central = new QWidget(this);
    central->setObjectName(QStringLiteral("mainCentral"));
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    tabs_ = new QTabWidget(central);
    tabs_->setObjectName(QStringLiteral("mainTabs"));
    tabs_->setAccessibleName(QStringLiteral("Hoofdsecties"));
    tabs_->setAccessibleDescription(QStringLiteral(
        "Drie secties: Bibliotheek, Lezer en Online bibliotheek. Gebruik Ctrl+1, Ctrl+2 en Ctrl+3 om te wisselen."));

    library_ = new LibraryView(catalog_.get(), covers_.get(), importService_.get(), settings_.get(), tabs_);
    reader_ = new ReaderView(catalog_.get(), covers_.get(), settings_.get(), tabs_);
    browser_ = new BrowserView(catalog_.get(), covers_.get(), importService_.get(), settings_.get(), tabs_);

    tabs_->addTab(library_, QStringLiteral("Bibliotheek"));
    tabs_->addTab(reader_, QStringLiteral("Lezer"));
    tabs_->addTab(browser_, QStringLiteral("Online bibliotheek"));
    tabs_->setTabToolTip(0, QStringLiteral("Bibliotheek met geïmporteerde DAISY 2.02-boeken (Ctrl+1)"));
    tabs_->setTabToolTip(1, QStringLiteral("Lezer met tekst, navigatie en bediening (Ctrl+2)"));
    tabs_->setTabToolTip(2, QStringLiteral("Interne browser voor online bibliotheken en omslag zoeken (Ctrl+3)"));
    layout->addWidget(tabs_);
    setCentralWidget(central);

    statusLabel_ = new QLabel(this);
    statusLabel_->setObjectName(QStringLiteral("statusLabel"));
    statusLabel_->setAccessibleName(QStringLiteral("Status"));
    statusLabel_->setAccessibleDescription(QStringLiteral("Korte statusmeldingen over wat de applicatie doet."));
    statusLabel_->setText(QStringLiteral("Klaar."));
    statusLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    statusLabel_->setWordWrap(false);
    statusLabel_->setMinimumWidth(300);
    statusBar()->addWidget(statusLabel_, 1);
    statusBar()->setAccessibleName(QStringLiteral("Statusbalk"));

    connect(tabs_, &QTabWidget::currentChanged, this, &MainWindow::onTabChanged);
    connect(library_, &LibraryView::openBookRequested, this, &MainWindow::onOpenBookRequested);
    connect(library_, &LibraryView::coverSearchRequested, this, &MainWindow::onCoverSearchRequested);
    connect(library_, &LibraryView::bookDeleted, this, &MainWindow::onBookDeleted);
    connect(library_, &LibraryView::coverUpdated, this, &MainWindow::onCoverUpdated);
    connect(library_, &LibraryView::statusMessage, this, &MainWindow::announce);
    connect(reader_, &ReaderView::statusMessage, this, &MainWindow::announce);
    connect(reader_, &ReaderView::externalLinkRequested, this, &MainWindow::onExternalLinkRequested);
    connect(reader_, &ReaderView::backToLibraryRequested, this, [this]() {
        tabs_->setCurrentWidget(library_);
    });
    connect(browser_, &BrowserView::statusMessage, this, &MainWindow::announce);
    connect(browser_, &BrowserView::bookImported, this, &MainWindow::onBrowserBookImported);
    connect(browser_, &BrowserView::coverUpdated, this, &MainWindow::onCoverUpdated);
}

void MainWindow::buildActions()
{
    auto *fileMenu = menuBar()->addMenu(QStringLiteral("&Bestand"));
    QAction *importFile = fileMenu->addAction(QStringLiteral("Importeer bestand (ZIP)..."));
    importFile->setShortcut(QKeySequence(QStringLiteral("Ctrl+O")));
    importFile->setStatusTip(QStringLiteral("Importeer een ZIP-bestand met een DAISY 2.02-boek"));
    connect(importFile, &QAction::triggered, this, &MainWindow::onImportFileAction);
    QAction *importDir = fileMenu->addAction(QStringLiteral("Importeer map of gemount medium..."));
    importDir->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")));
    connect(importDir, &QAction::triggered, this, &MainWindow::onImportDirectoryAction);
    fileMenu->addSeparator();
    QAction *quit = fileMenu->addAction(QStringLiteral("Afsluiten"));
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, this, &QWidget::close);

    auto *viewMenu = menuBar()->addMenu(QStringLiteral("&Weergave"));
    actionLibrary_ = viewMenu->addAction(QStringLiteral("Bibliotheek"));
    actionLibrary_->setShortcut(QKeySequence(QStringLiteral("Ctrl+1")));
    connect(actionLibrary_, &QAction::triggered, this, [this]() { tabs_->setCurrentWidget(library_); });
    actionReader_ = viewMenu->addAction(QStringLiteral("Lezer"));
    actionReader_->setShortcut(QKeySequence(QStringLiteral("Ctrl+2")));
    connect(actionReader_, &QAction::triggered, this, [this]() { tabs_->setCurrentWidget(reader_); });
    actionBrowser_ = viewMenu->addAction(QStringLiteral("Online bibliotheek"));
    actionBrowser_->setShortcut(QKeySequence(QStringLiteral("Ctrl+3")));
    connect(actionBrowser_, &QAction::triggered, this, [this]() { tabs_->setCurrentWidget(browser_); });

    viewMenu->addSeparator();
    auto *themeMenu = viewMenu->addMenu(QStringLiteral("&Thema"));
    themeMenu->setObjectName(QStringLiteral("themeMenu"));
    themeMenu->setToolTip(QStringLiteral("Kies licht, donker of het systeemthema voor de hele applicatie"));
    themeGroup_ = new QActionGroup(this);
    themeGroup_->setExclusive(true);
    auto addThemeAction = [&](AppTheme mode, const QString &text, const QString &objectName,
                              const QString &statusTip) {
        QAction *action = themeMenu->addAction(text);
        action->setObjectName(objectName);
        action->setCheckable(true);
        action->setStatusTip(statusTip);
        action->setToolTip(statusTip);
        action->setData(static_cast<int>(mode));
        themeGroup_->addAction(action);
        connect(action, &QAction::triggered, this, [this, mode]() {
            setAppThemeChoice(mode, true);
        });
        return action;
    };
    themeSystemAction_ = addThemeAction(
        AppTheme::System, QStringLiteral("Systeemthema volgen"), QStringLiteral("themeSystemAction"),
        QStringLiteral("Volg automatisch het lichte of donkere thema van de desktop"));
    themeLightAction_ = addThemeAction(
        AppTheme::Light, QStringLiteral("Licht thema"), QStringLiteral("themeLightAction"),
        QStringLiteral("Gebruik altijd een licht thema"));
    themeDarkAction_ = addThemeAction(
        AppTheme::Dark, QStringLiteral("Donkere modus"), QStringLiteral("themeDarkAction"),
        QStringLiteral("Gebruik altijd een donker thema"));
    syncThemeActions();

    auto *helpMenu = menuBar()->addMenu(QStringLiteral("&Help"));
    QAction *shortcuts = helpMenu->addAction(QStringLiteral("Sneltoetsen"));
    shortcuts->setShortcut(QKeySequence(Qt::Key_F1));
    connect(shortcuts, &QAction::triggered, this, &MainWindow::onShowShortcuts);
    QAction *about = helpMenu->addAction(QStringLiteral("Over DaisyLinux"));
    connect(about, &QAction::triggered, this, &MainWindow::onShowAbout);
}

void MainWindow::setAppThemeChoice(AppTheme theme, bool announceChange)
{
    if (!settings_)
        return;
    settings_->setAppTheme(theme);
    settings_->sync();
    daisy::applyAppTheme(theme);
    refreshThemeDependentViews();
    syncThemeActions();
    if (!announceChange)
        return;
    switch (theme) {
    case AppTheme::Dark:
        announce(QStringLiteral("Donkere modus ingeschakeld."));
        break;
    case AppTheme::Light:
        announce(QStringLiteral("Licht thema ingeschakeld."));
        break;
    case AppTheme::System:
        announce(QStringLiteral("Systeemthema gevolgd."));
        break;
    }
}

void MainWindow::refreshThemeDependentViews()
{
    if (reader_)
        reader_->refreshTheme();
    if (browser_)
        browser_->refreshTheme();
    if (QWidget *central = centralWidget())
        central->update();
    update();
}

void MainWindow::syncThemeActions()
{
    const AppTheme mode = settings_ ? settings_->appTheme() : AppTheme::System;
    QAction *active = nullptr;
    switch (mode) {
    case AppTheme::Dark:
        active = themeDarkAction_;
        break;
    case AppTheme::Light:
        active = themeLightAction_;
        break;
    case AppTheme::System:
        active = themeSystemAction_;
        break;
    }
    if (active && !active->isChecked())
        active->setChecked(true);
}

void MainWindow::announce(const QString &message)
{
    if (message.isEmpty() || !statusLabel_)
        return;
    if (statusLabel_->text() == message) {
        // Repeat announcements are still useful for screen readers; refresh the event below.
    }
    statusLabel_->setText(message);
    statusLabel_->setAccessibleDescription(message);
    statusLabel_->setToolTip(message);
    QAccessibleEvent event(statusLabel_, QAccessible::NameChanged);
    QAccessible::updateAccessibility(&event);
}

void MainWindow::onTabChanged(int index)
{
    if (shuttingDown_)
        return;
    if (index != 1 && reader_ && readerOpen_) {
        if (reader_->session()->state() == PlaybackSession::State::Playing)
            reader_->session()->pause();
        reader_->saveProgress();
    }
    if (index == 0 && library_)
        library_->refresh();
    if (index == 1 && reader_ && !reader_->hasBook()) {
        announce(QStringLiteral("Geen boek geopend in de lezer. Open een boek vanuit de bibliotheek."));
    }
}

void MainWindow::onImportFileAction()
{
    tabs_->setCurrentWidget(library_);
    library_->chooseImportFile();
}

void MainWindow::onImportDirectoryAction()
{
    tabs_->setCurrentWidget(library_);
    library_->chooseImportDirectory();
}

void MainWindow::importPath(const QString &path)
{
    importPaths({path});
}

void MainWindow::importPaths(const QStringList &paths)
{
    if (!catalogOk_) {
        announce(QStringLiteral("Importeren is niet mogelijk omdat de catalogus niet is geopend."));
        return;
    }
    if (tabs_)
        tabs_->setCurrentWidget(library_);
    if (library_)
        library_->importPaths(paths);
}

bool MainWindow::openBook(const QString &bookId, bool resume, bool showProgressPrompt)
{
    if (!catalogOk_ || !catalog_) {
        announce(QStringLiteral("Geen catalogus beschikbaar."));
        return false;
    }
    const auto bookOpt = catalog_->bookById(bookId);
    if (!bookOpt.has_value()) {
        announce(QStringLiteral("Boek niet gevonden in de bibliotheek."));
        return false;
    }
    const Book &book = *bookOpt;

    LoadedBook loaded = loadBookPackage(book.libraryPath, book.nccRelPath, false);
    if (!loaded.valid) {
        const QString msg = loaded.error.isEmpty()
                                ? QStringLiteral("Het boekpakket kon niet worden geladen.")
                                : loaded.error;
        announce(QStringLiteral("Boek kan niet worden geopend: %1").arg(msg));
        QMessageBox::warning(this, QStringLiteral("Boek kan niet worden geopend"),
                             QStringLiteral("Het boek '%1' kon niet worden geopend.\n\n%2")
                                 .arg(book.title, msg));
        return false;
    }

    // Overlay catalog metadata (cover, ID, persistent diagnostics/warnings).
    loaded.book = book;
    loaded.rootPath = book.libraryPath;
    loaded.nccRelPath = book.nccRelPath;
    auto shared = std::make_shared<LoadedBook>(std::move(loaded));

    std::optional<PlaybackPosition> start;
    const auto savedProgress = catalog_->loadProgress(bookId);
    if (savedProgress.has_value() && shared->timeline.phrases.size() > 0) {
        PlaybackPosition p = *savedProgress;
        if (p.phraseIndex >= 0 && p.phraseIndex < shared->timeline.phrases.size()) {
            if (resume) {
                start = p;
            } else if (showProgressPrompt &&
                       (p.phraseIndex > 0 || p.clipIndex > 0 || p.offsetSeconds > 0.05)) {
                const double t = globalTimeForPosition(shared->timeline.phrases, p);
                QMessageBox box(QMessageBox::Question, QStringLiteral("Verder lezen?"),
                                QStringLiteral("U was gebleven bij %1 (passage %2). Wilt u verder lezen vanaf die positie?")
                                    .arg(formatClock(t))
                                    .arg(p.phraseIndex + 1),
                                QMessageBox::NoButton, this);
                QPushButton *yes = box.addButton(QStringLiteral("Verder lezen"), QMessageBox::AcceptRole);
                box.addButton(QStringLiteral("Begin opnieuw"), QMessageBox::DestructiveRole);
                box.setDefaultButton(yes);
                box.exec();
                if (box.clickedButton() == yes)
                    start = p;
            }
        }
    }

    if (readerOpen_ && currentBookId_ != bookId)
        reader_->saveProgress();
    reader_->openBook(shared, start);
    readerOpen_ = true;
    currentBookId_ = bookId;
    settings_->setLastBookId(bookId);
    settings_->sync();
    tabs_->setCurrentWidget(reader_);
    setWindowTitle(QStringLiteral("%1 — DaisyLinux").arg(book.title));
    if (start.has_value())
        announce(QStringLiteral("Verder lezen in '%1' op %2.").arg(book.title, formatClock(globalTimeForPosition(shared->timeline.phrases, *start))));
    return true;
}

void MainWindow::onOpenBookRequested(const QString &bookId, bool resume)
{
    openBook(bookId, resume, true);
}

void MainWindow::onCoverSearchRequested(const Book &book)
{
    if (!book.id.isEmpty())
        settings_->setLastBookId(book.id);
    tabs_->setCurrentWidget(browser_);
    browser_->startCoverSearch(book);
}

void MainWindow::onBookDeleted(const QString &bookId)
{
    if (readerOpen_ && currentBookId_ == bookId) {
        reader_->closeBook(false);
        readerOpen_ = false;
        currentBookId_.clear();
        setWindowTitle(QStringLiteral("DaisyLinux — DAISY 2.02-speler"));
    }
    if (settings_->lastBookId() == bookId) {
        settings_->setLastBookId(QString());
        settings_->sync();
    }
    library_->refresh();
}

void MainWindow::onCoverUpdated(const QString &bookId)
{
    if (library_)
        library_->refresh();
    if (reader_ && reader_->currentBookId() == bookId)
        reader_->refreshBookMetadata();
    Q_UNUSED(bookId);
}

void MainWindow::onBrowserBookImported(const QString &bookId)
{
    Q_UNUSED(bookId);
    if (library_)
        library_->refresh();
}

void MainWindow::onExternalLinkRequested(const QUrl &url)
{
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https")) {
        announce(QStringLiteral("Alleen http- en https-koppelingen kunnen worden geopend."));
        return;
    }
    const auto answer = QMessageBox::question(
        this, QStringLiteral("Externe koppeling openen"),
        QStringLiteral("Deze tekst bevat een koppeling naar een externe website:\n\n%1\n\n"
                       "Wilt u deze koppeling openen in de interne browser?").arg(url.toString()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
        announce(QStringLiteral("Externe koppeling niet geopend."));
        return;
    }
    tabs_->setCurrentWidget(browser_);
    browser_->loadExternalUrl(url);
}

void MainWindow::onShowShortcuts()
{
    ShortcutsDialog::showShortcuts(this);
}

void MainWindow::onShowAbout()
{
    QString version = QStringLiteral("0.2.0");
#ifdef DAISY_VERSION
    version = QStringLiteral(DAISY_VERSION);
#endif
    QMessageBox::about(
        this, QStringLiteral("Over DaisyLinux"),
        QStringLiteral("<h3>DaisyLinux %1</h3>"
                       "<p>Toegankelijke offline DAISY 2.02-speler voor Linux.</p>"
                       "<p>Ondersteunt alle zes DAISY 2.02-inhoudstypen, gesynchroniseerde tekst, navigatie, "
                       "bladwijzers, een bibliotheek met omslagen, een interne browser voor online bibliotheken "
                       "en optioneel zoeken naar omslagen via Google Afbeeldingen.</p>"
                       "<p>Boektekst bevat geen actieve inhoud en boekbestanden worden als niet-vertrouwd verwerkt. "
                       "De applicatie omzeilt geen DRM of blokkades en bewaart geen wachtwoorden.</p>")
            .arg(version));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    shuttingDown_ = true;
    if (readerOpen_ && reader_) {
        reader_->saveProgress();
        if (reader_->session()->state() == PlaybackSession::State::Playing)
            reader_->session()->pause();
    }
    if (settings_)
        settings_->sync();
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData() && event->mimeData()->hasUrls()) {
        for (const QUrl &u : event->mimeData()->urls()) {
            if (u.isLocalFile()) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    event->ignore();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    QStringList paths;
    if (event->mimeData() && event->mimeData()->hasUrls()) {
        for (const QUrl &u : event->mimeData()->urls()) {
            if (u.isLocalFile())
                paths << u.toLocalFile();
        }
    }
    if (!paths.isEmpty()) {
        event->acceptProposedAction();
        importPaths(paths);
    } else {
        event->ignore();
    }
}

bool MainWindow::isEditableOrBrowserFocus() const
{
    QWidget *focus = QApplication::focusWidget();
    if (!focus)
        return false;
    if (qobject_cast<QLineEdit *>(focus) || qobject_cast<QAbstractSpinBox *>(focus) ||
        qobject_cast<QComboBox *>(focus))
        return true;
    if (qobject_cast<QAbstractButton *>(focus) || qobject_cast<QAbstractItemView *>(focus) ||
        qobject_cast<QAbstractSlider *>(focus) || qobject_cast<QTabBar *>(focus))
        return true;
    if (qobject_cast<QWebEngineView *>(focus))
        return true;
    if (focus->inherits("QWebEngineView") || focus->inherits("RenderWidgetHostViewQtDelegateWidget"))
        return true;
    if (browser_ && (focus == browser_ || browser_->isAncestorOf(focus)))
        return true;
    return false;
}

bool MainWindow::handleReaderShortcut(QKeyEvent *event)
{
    if (!tabs_ || tabs_->currentIndex() != 1 || !reader_ || !readerOpen_ || !reader_->hasBook())
        return false;
    if (isEditableOrBrowserFocus())
        return false;
    PlaybackSession *session = reader_->session();
    const int key = event->key();
    const Qt::KeyboardModifiers mods = event->modifiers() & (Qt::ControlModifier | Qt::AltModifier |
                                                             Qt::MetaModifier | Qt::ShiftModifier);

    if ((key == Qt::Key_PageUp || key == Qt::Key_PageDown) && mods == Qt::ControlModifier) {
        session->seekNextPage(key == Qt::Key_PageDown ? +1 : -1);
        return true;
    }
    if ((key == Qt::Key_PageUp || key == Qt::Key_PageDown) && mods == Qt::ShiftModifier) {
        session->seekNextHeadingSameOrHigher(key == Qt::Key_PageDown ? +1 : -1);
        return true;
    }
    if ((key == Qt::Key_Left || key == Qt::Key_Right) && mods == Qt::AltModifier) {
        reader_->jumpTime(key == Qt::Key_Right ? +1 : -1);
        return true;
    }
    if (mods != Qt::NoModifier)
        return false;

    switch (key) {
    case Qt::Key_Space:
        if (session->hasPlayableAudio()) {
            session->togglePlayPause();
        } else {
            announce(QStringLiteral("Dit is een alleen-tekstboek; er is geen audio om af te spelen."));
        }
        return true;
    case Qt::Key_Left:
    case Qt::Key_Down:
        session->stepPhrase(-1);
        return true;
    case Qt::Key_Right:
    case Qt::Key_Up:
        session->stepPhrase(+1);
        return true;
    case Qt::Key_PageUp:
        session->seekNextHeading(-1);
        return true;
    case Qt::Key_PageDown:
        session->seekNextHeading(+1);
        return true;
    case Qt::Key_B:
        reader_->addBookmark();
        return true;
    case Qt::Key_F:
        if (reader_->hasSynchronizedText()) {
            reader_->toggleFollow();
        } else if (reader_->hasTextDisplay()) {
            announce(QStringLiteral("Alleen-tekstboek: de weergave volgt de navigatie automatisch."));
        } else {
            announce(QStringLiteral("Dit boek heeft geen gesynchroniseerde tekst om te volgen."));
        }
        return true;
    case Qt::Key_BracketLeft:
        reader_->decreaseSpeed();
        return true;
    case Qt::Key_BracketRight:
        reader_->increaseSpeed();
        return true;
    case Qt::Key_M:
        reader_->toggleMute();
        return true;
    case Qt::Key_Escape:
        tabs_->setCurrentWidget(library_);
        return true;
    default:
        return false;
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    Q_UNUSED(watched);
    if (event->type() != QEvent::KeyPress)
        return false;
    if (!isActiveWindow())
        return false;
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget())
        return false;
    QKeyEvent *ke = static_cast<QKeyEvent *>(event);
    return handleReaderShortcut(ke);
}

} // namespace daisy
