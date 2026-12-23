#pragma once

#include "core/models.h"
#include "library/settings.h"

#include <QMainWindow>
#include <QString>
#include <QUrl>
#include <memory>

class QTabWidget;
class QLabel;
class QAction;
class QActionGroup;

namespace daisy {

class Settings;
class Catalog;
class CoverManager;
class ImportService;
class LibraryView;
class ReaderView;
class BrowserView;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    /// baseDir empty: standard user AppData/Cache locations and QSettings.
    /// baseDir non-empty: isolated data/cache/settings under baseDir (tests).
    explicit MainWindow(const QString &baseDir = QString(), QWidget *parent = nullptr);
    ~MainWindow() override;

    void importPath(const QString &path);
    void importPaths(const QStringList &paths);
    bool openBook(const QString &bookId, bool resume, bool showProgressPrompt = true);
    void announce(const QString &message);

    Catalog *catalog() const { return catalog_.get(); }
    CoverManager *coverManager() const { return covers_.get(); }
    ImportService *importService() const { return importService_.get(); }
    Settings *settings() const { return settings_.get(); }
    LibraryView *libraryView() const { return library_; }
    ReaderView *readerView() const { return reader_; }
    BrowserView *browserView() const { return browser_; }
    QString dataDirectory() const { return dataDir_; }
    QString cacheDirectory() const { return cacheDir_; }

protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onTabChanged(int index);
    void onOpenBookRequested(const QString &bookId, bool resume);
    void onCoverSearchRequested(const Book &book);
    void onBookDeleted(const QString &bookId);
    void onCoverUpdated(const QString &bookId);
    void onBrowserBookImported(const QString &bookId);
    void onExternalLinkRequested(const QUrl &url);
    void onShowShortcuts();
    void onShowAbout();
    void onImportFileAction();
    void onImportDirectoryAction();

private:
    void buildUi();
    void buildActions();
    void setAppThemeChoice(AppTheme theme, bool announceChange);
    void refreshThemeDependentViews();
    void syncThemeActions();
    bool isEditableOrBrowserFocus() const;
    bool handleReaderShortcut(QKeyEvent *event);

    std::unique_ptr<Settings> settings_;
    std::unique_ptr<Catalog> catalog_;
    std::unique_ptr<CoverManager> covers_;
    std::unique_ptr<ImportService> importService_;

    QString dataDir_;
    QString cacheDir_;
    bool catalogOk_ = false;

    QTabWidget *tabs_ = nullptr;
    LibraryView *library_ = nullptr;
    ReaderView *reader_ = nullptr;
    BrowserView *browser_ = nullptr;
    QLabel *statusLabel_ = nullptr;

    QAction *actionLibrary_ = nullptr;
    QAction *actionReader_ = nullptr;
    QAction *actionBrowser_ = nullptr;
    QActionGroup *themeGroup_ = nullptr;
    QAction *themeSystemAction_ = nullptr;
    QAction *themeLightAction_ = nullptr;
    QAction *themeDarkAction_ = nullptr;

    QString currentBookId_;
    bool readerOpen_ = false;
    bool shuttingDown_ = false;
};

} // namespace daisy
