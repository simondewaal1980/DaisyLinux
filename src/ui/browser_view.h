#pragma once

#include "core/models.h"
#include "browser/download_manager.h"
#include "library/catalog.h"
#include "library/cover_manager.h"
#include "library/import_service.h"
#include "library/settings.h"

#include <QHash>
#include <QPointer>
#include <QQueue>
#include <QWidget>
#include <optional>

class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QWebEngineDownloadRequest;
class QWebEngineProfile;
class QWebEngineView;

namespace daisy {

class BrowserPage;
class BrowserWebView;

class BrowserView : public QWidget {
    Q_OBJECT
public:
    BrowserView(Catalog *catalog, CoverManager *covers, ImportService *importService,
                Settings *settings, QWidget *parent = nullptr);
    ~BrowserView() override;

    void goHome();
    void loadExternalUrl(const QUrl &url);
    void refreshTheme();
    void startCoverSearch(const Book &book);
    void leaveCoverSearch();
    bool isCoverMode() const { return coverMode_; }
    QString targetCoverBookId() const { return coverTargetBook_.id; }
    DownloadManager *downloadManager() const { return downloads_; }
    QString currentUrlString() const;
    QWebEngineView *webViewForTest() const;

signals:
    void statusMessage(const QString &message);
    void bookImported(const QString &bookId);
    void coverUpdated(const QString &bookId);

protected:
    void showEvent(QShowEvent *event) override;

private slots:
    void onAddressEntered();
    void onLoadStarted();
    void onLoadProgress(int progress);
    void onLoadFinished(bool ok);
    void onUrlChanged(const QUrl &url);
    void onCoverSearchClicked();
    void onCoverLocalFileClicked();
    void onCoverPanelStop();
    void onDownloadRequested(QWebEngineDownloadRequest *request);
    void onJobChanged(const QString &jobId);
    void onJobCompleted(const QString &jobId);
    void onCoverReady(const QString &jobId, const QString &filePath);
    void onBookImportFinished(const QString &jobId, bool ok, const QString &message,
                              const QString &bookId);
    void onCancelRequested(const QString &jobId);
    void onDownloadSelectionChanged();
    void onCancelSelectedDownload();

private:
    void buildUi();
    void updateNavigationButtons();
    bool navigateFromAddress(const QString &input);
    bool triggerCoverDownload(const QUrl &imageUrl, const QUrl &anchorUrl);
    bool openSourceImage(const QUrl &anchorUrl, const QUrl &imageUrl);
    bool applyCoverForTarget(const QImage &image, const QString &source);
    void updateDownloadsList();
    void rebuildCoverPanel();
    bool showContextMenuForCoverMode(const QPoint &localViewPos, const QPoint &globalPos);
    QWebEngineDownloadRequest *requestForJob(const QString &jobId) const;

    Catalog *catalog_ = nullptr;
    CoverManager *covers_ = nullptr;
    ImportService *importService_ = nullptr;
    Settings *settings_ = nullptr;

    DownloadManager *downloads_ = nullptr;
    QWebEngineProfile *profile_ = nullptr;
    BrowserPage *page_ = nullptr;
    BrowserWebView *view_ = nullptr;

    QPushButton *backButton_ = nullptr;
    QPushButton *forwardButton_ = nullptr;
    QPushButton *reloadButton_ = nullptr;
    QPushButton *stopButton_ = nullptr;
    QPushButton *homeButton_ = nullptr;
    QLineEdit *addressEdit_ = nullptr;
    QProgressBar *progressBar_ = nullptr;

    QWidget *coverPanel_ = nullptr;
    QLabel *coverInfoLabel_ = nullptr;
    QLabel *coverNoticeLabel_ = nullptr;
    QPushButton *coverSearchButton_ = nullptr;
    QPushButton *coverLocalFileButton_ = nullptr;
    QPushButton *coverStopButton_ = nullptr;

    QWidget *downloadsPanel_ = nullptr;
    QListWidget *downloadsList_ = nullptr;
    QPushButton *cancelDownloadButton_ = nullptr;

    bool initializedHome_ = false;
    bool coverMode_ = false;
    bool darkTheme_ = false;
    Book coverTargetBook_;
    QQueue<DownloadPurpose> pendingDownloadPurposes_;
    QHash<QString, QPointer<QWebEngineDownloadRequest>> activeRequests_;
    QString lastDownloadSelectedJob_;
    QString startPageFilePath_;
};

} // namespace daisy
