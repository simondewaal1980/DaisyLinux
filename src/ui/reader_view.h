#pragma once

#include "core/models.h"
#include "daisy/book_loader.h"
#include "library/catalog.h"
#include "library/cover_manager.h"
#include "library/settings.h"
#include "playback/playback_session.h"

#include <QElapsedTimer>
#include <QWidget>
#include <QString>
#include <QVector>
#include <memory>
#include <optional>

class QLabel;
class QPushButton;
class QFrame;
class QListWidget;
class QListWidgetItem;
class QStackedWidget;
class QTabWidget;
class QTimer;
class QTextBrowser;

namespace daisy {

class NavigationTree;
class TransportBar;
class ReaderTextBrowser;

class ReaderView : public QWidget {
    Q_OBJECT
public:
    ReaderView(Catalog *catalog, CoverManager *covers, Settings *settings,
               QWidget *parent = nullptr);
    ~ReaderView() override;

    PlaybackSession *session() const { return session_; }
    bool hasBook() const { return loaded_ != nullptr; }
    QString currentBookId() const;
    QString currentDocumentPath() const { return currentDocRel_; }
    bool isFollowEnabled() const { return followEnabled_; }
    bool hasSynchronizedText() const { return followSupported_; }
    bool hasTextDisplay() const { return hasTextMode_; }

    void openBook(std::shared_ptr<LoadedBook> loaded,
                  const std::optional<PlaybackPosition> &start = std::nullopt);
    void closeBook(bool save = true);
    void saveProgress();
    void refreshBookMetadata();
    /// Re-apply the reader appearance after an application theme change.
    void refreshTheme();

    void setFollowEnabled(bool enabled);
    void toggleFollow();
    void addBookmark();
    void removeSelectedBookmark();
    void increaseSpeed();
    void decreaseSpeed();
    void jumpTime(int direction);
    void toggleMute();

signals:
    void statusMessage(const QString &message);
    void externalLinkRequested(const QUrl &url);
    void backToLibraryRequested();

private slots:
    void onPhraseChanged(int phraseIndex);
    void onSessionStateChanged(PlaybackSession::State state);
    void onSessionWarning(const QString &message);
    void onPlaybackEvent(PlaybackSession::PlaybackEvent event);
    void onThemeButtonClicked();
    void onGoToClicked();
    void onFontDecrease();
    void onFontIncrease();
    void onWarningsButton();
    void onNavRequested(int navNodeId);
    void onAnchorClicked(const QUrl &url);
    void onTextClicked(int position);
    void onBookmarkActivated(QListWidgetItem *item);
    void onBookmarkDoubleClicked(QListWidgetItem *item);
    void onBookmarkSelectionChanged();
    void onScrollValueChanged(int value);
    void onProgressTimer();

private:
    void buildUi();
    void applyFollowEnabled(bool enabled, bool userInitiated);
    void updateFollowButton();
    void updateCoverImages();
    void updateHeaderText();
    void updateWarningBanner();
    void refreshBookmarks(qint64 selectId = -1);
    void createAutomaticBookmark(PlaybackSession::PlaybackEvent event);
    QString bookmarkDisplayText(const Bookmark &bookmark) const;
    bool renderCurrentDocument(const QString &docRel, const QString &targetId = QString(),
                               bool selectTarget = false);
    void applyDocumentFormatting();
    void applyReaderTheme();
    ReaderTheme effectiveTheme() const;
    void updateColumnMargins();
    void updateHighlight(bool allowScroll, bool switchToPhraseDocument = true,
                         bool forceScroll = false);
    void scrollRangeIntoView(const TextRange &range, bool selectTarget = false, bool center = false);
    bool phraseAtPosition(int position, int *phraseIndex) const;
    QString documentForPhrase(int phraseIndex) const;
    void clearDocumentView();
    bool isSyncedBook() const;

    Catalog *catalog_ = nullptr;
    CoverManager *covers_ = nullptr;
    Settings *settings_ = nullptr;

    PlaybackSession *session_ = nullptr;
    TransportBar *transport_ = nullptr;
    NavigationTree *navTree_ = nullptr;
    QTabWidget *sideTabs_ = nullptr;
    QListWidget *bookmarkList_ = nullptr;
    QPushButton *addBookmarkButton_ = nullptr;
    QPushButton *removeBookmarkButton_ = nullptr;
    ReaderTextBrowser *textBrowser_ = nullptr;
    QStackedWidget *contentStack_ = nullptr;
    QWidget *audioOnlyPage_ = nullptr;
    QLabel *bigCoverLabel_ = nullptr;
    QLabel *bigMessageLabel_ = nullptr;
    QLabel *coverSmallLabel_ = nullptr;
    QLabel *titleLabel_ = nullptr;
    QLabel *authorLabel_ = nullptr;
    QLabel *metaLabel_ = nullptr;
    QFrame *warningFrame_ = nullptr;
    QLabel *warningLabel_ = nullptr;
    QPushButton *warningButton_ = nullptr;
    QPushButton *followButton_ = nullptr;
    QPushButton *fontDecreaseButton_ = nullptr;
    QPushButton *fontIncreaseButton_ = nullptr;
    QPushButton *goToButton_ = nullptr;
    QPushButton *themeButton_ = nullptr;
    QPushButton *backButton_ = nullptr;
    QTimer *progressTimer_ = nullptr;
    QTimer *playbackTimer_ = nullptr;

    std::shared_ptr<LoadedBook> loaded_;
    QString currentDocRel_;
    QVector<Diagnostic> warningDiagnostics_;
    QVector<QString> warningLines_;
    bool hasTextMode_ = false;
    bool followEnabled_ = true;
    bool followSupported_ = false;
    bool programmaticScroll_ = false;
    QElapsedTimer scrollGuard_;
    bool suppressAnnouncements_ = false;
    bool suppressAutoBookmarks_ = false;
    bool loadingBook_ = false;
    bool forceScrollNext_ = false;
    int lastPhraseIndex_ = -1;
    QString lastHeadingAnnounced_;
};

} // namespace daisy
