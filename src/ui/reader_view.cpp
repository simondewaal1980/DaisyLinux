#include "ui/reader_view.h"

#include "core/clock.h"
#include "daisy/text_index.h"
#include "daisy/uri.h"
#include "playback/planner.h"
#include "ui/app_theme.h"
#include "ui/navigation_tree.h"
#include "ui/transport_bar.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QLineEdit>
#include <QListWidget>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <functional>

namespace daisy {

class ReaderTextBrowser : public QTextBrowser {
public:
    std::function<void(int)> onTextClicked;

    explicit ReaderTextBrowser(QWidget *parent = nullptr)
        : QTextBrowser(parent)
    {
    }

    void setColumnMargins(int left, int right)
    {
        if (columnLeft_ == left && columnRight_ == right)
            return;
        columnLeft_ = left;
        columnRight_ = right;
        setViewportMargins(left, 0, right, 0);
    }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        pressPos_ = event->pos();
        QTextBrowser::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton &&
            (event->pos() - pressPos_).manhattanLength() <= QApplication::startDragDistance()) {
            const int pos = cursorForPosition(event->pos()).position();
            bool onLink = false;
            for (int p : {pos - 1, pos, pos + 1}) {
                if (p < 0 || p >= document()->characterCount())
                    continue;
                QTextCursor c(document());
                c.setPosition(p);
                if (!c.charFormat().anchorHref().isEmpty()) {
                    onLink = true;
                    break;
                }
            }
            if (!onLink && onTextClicked)
                onTextClicked(pos);
        }
        QTextBrowser::mouseReleaseEvent(event);
    }

private:
    QPoint pressPos_;
    int columnLeft_ = -1;
    int columnRight_ = -1;
};

class ReaderThemeDialog : public QDialog {
public:
    explicit ReaderThemeDialog(const ReaderTheme &stored, QWidget *parent = nullptr)
        : QDialog(parent)
        , theme_(stored)
        , storedTheme_(stored)
        , initialEffective_(effectiveReaderTheme(stored, isDarkAppTheme()))
    {
        const ReaderTheme &initial = initialEffective_;
        setWindowTitle(QStringLiteral("Weergave-instellingen"));
        setModal(true);
        auto *layout = new QVBoxLayout(this);
        auto *intro = new QLabel(
            QStringLiteral("Stel de boektekst in op uw leesvoorkeuren. Deze instellingen gelden voor alle boeken."),
            this);
        intro->setWordWrap(true);
        layout->addWidget(intro);

        auto *form = new QFormLayout;
        fontSize_ = new QSpinBox(this);
        fontSize_->setRange(9, 48);
        fontSize_->setSuffix(QStringLiteral(" pt"));
        fontSize_->setValue(qBound(9, initial.fontSize, 48));
        fontSize_->setAccessibleName(QStringLiteral("Lettergrootte"));
        form->addRow(QStringLiteral("&Lettergrootte:"), fontSize_);

        lineHeight_ = new QDoubleSpinBox(this);
        lineHeight_->setRange(1.0, 3.0);
        lineHeight_->setSingleStep(0.1);
        lineHeight_->setDecimals(1);
        lineHeight_->setSuffix(QStringLiteral("×"));
        lineHeight_->setValue(qBound(1.0, initial.lineHeight, 3.0));
        lineHeight_->setAccessibleName(QStringLiteral("Regelhoogte"));
        form->addRow(QStringLiteral("&Regelhoogte:"), lineHeight_);

        letterSpacing_ = new QDoubleSpinBox(this);
        letterSpacing_->setRange(-2.0, 6.0);
        letterSpacing_->setSingleStep(0.25);
        letterSpacing_->setDecimals(2);
        letterSpacing_->setSuffix(QStringLiteral(" px"));
        letterSpacing_->setValue(qBound(-2.0, initial.letterSpacing, 6.0));
        letterSpacing_->setAccessibleName(QStringLiteral("Letterafstand"));
        form->addRow(QStringLiteral("&Letterafstand:"), letterSpacing_);

        columnWidth_ = new QSpinBox(this);
        columnWidth_->setRange(0, 2000);
        columnWidth_->setSingleStep(20);
        columnWidth_->setSuffix(QStringLiteral(" px"));
        columnWidth_->setSpecialValueText(QStringLiteral("Onbeperkt"));
        columnWidth_->setValue(qBound(0, initial.columnWidth, 2000));
        columnWidth_->setAccessibleName(QStringLiteral("Kolombreedte"));
        form->addRow(QStringLiteral("&Kolombreedte:"), columnWidth_);

        highContrast_ = new QCheckBox(
            QStringLiteral("Hoog contrast (zwarte achtergrond, witte tekst, gele koppelingen)"), this);
        highContrast_->setChecked(stored.highContrast);
        highContrast_->setAccessibleName(QStringLiteral("Hoog contrast"));
        form->addRow(QString(), highContrast_);

        textColor_ = QColor(initial.textColor);
        if (!textColor_.isValid())
            textColor_ = QColor(QStringLiteral("#111111"));
        backgroundColor_ = QColor(initial.backgroundColor);
        if (!backgroundColor_.isValid())
            backgroundColor_ = QColor(QStringLiteral("#faf8f3"));

        textColorButton_ = new QPushButton(QStringLiteral("Tekstkleur kiezen..."), this);
        textColorButton_->setAccessibleName(QStringLiteral("Tekstkleur kiezen"));
        backgroundColorButton_ = new QPushButton(QStringLiteral("Achtergrondkleur kiezen..."), this);
        backgroundColorButton_->setAccessibleName(QStringLiteral("Achtergrondkleur kiezen"));
        form->addRow(QStringLiteral("Tekstkleur:"), textColorButton_);
        form->addRow(QStringLiteral("Achtergrondkleur:"), backgroundColorButton_);
        layout->addLayout(form);

        preview_ = new QLabel(QStringLiteral("Voorbeeld: dit is hoe de boektekst wordt weergegeven."), this);
        preview_->setWordWrap(true);
        preview_->setMinimumHeight(64);
        preview_->setAlignment(Qt::AlignCenter);
        preview_->setAccessibleName(QStringLiteral("Voorbeeld van de leesweergave"));
        layout->addWidget(preview_);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        if (QPushButton *ok = buttons->button(QDialogButtonBox::Ok)) {
            ok->setText(QStringLiteral("Toepassen"));
            ok->setAccessibleName(QStringLiteral("Weergave toepassen"));
        }
        if (QPushButton *cancel = buttons->button(QDialogButtonBox::Cancel)) {
            cancel->setText(QStringLiteral("Annuleren"));
            cancel->setAccessibleName(QStringLiteral("Annuleren"));
        }
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);

        connect(fontSize_, &QSpinBox::valueChanged, this, [this]() { updatePreview(); });
        connect(lineHeight_, &QDoubleSpinBox::valueChanged, this, [this]() { updatePreview(); });
        connect(letterSpacing_, &QDoubleSpinBox::valueChanged, this, [this]() { updatePreview(); });
        connect(highContrast_, &QCheckBox::toggled, this, [this](bool on) {
            textColorButton_->setEnabled(!on);
            backgroundColorButton_->setEnabled(!on);
            updatePreview();
        });
        connect(textColorButton_, &QPushButton::clicked, this, [this]() {
            const QColor c = QColorDialog::getColor(textColor_, this, QStringLiteral("Tekstkleur"));
            if (c.isValid()) {
                textColor_ = c;
                updatePreview();
            }
        });
        connect(backgroundColorButton_, &QPushButton::clicked, this, [this]() {
            const QColor c = QColorDialog::getColor(backgroundColor_, this, QStringLiteral("Achtergrondkleur"));
            if (c.isValid()) {
                backgroundColor_ = c;
                updatePreview();
            }
        });
        textColorButton_->setEnabled(!highContrast_->isChecked());
        backgroundColorButton_->setEnabled(!highContrast_->isChecked());
        updatePreview();
    }

    ReaderTheme theme() const { return theme_; }

protected:
    void accept() override
    {
        const QString initialText = QColor(initialEffective_.textColor).name();
        const QString initialBackground = QColor(initialEffective_.backgroundColor).name();
        theme_ = storedTheme_;
        theme_.fontSize = fontSize_->value();
        theme_.lineHeight = lineHeight_->value();
        theme_.letterSpacing = letterSpacing_->value();
        theme_.columnWidth = columnWidth_->value();
        theme_.highContrast = highContrast_->isChecked();
        // Keep the stored colours when the user did not touch them, so the
        // default reader palette can keep following light/dark app themes.
        if (textColor_.name() != initialText)
            theme_.textColor = textColor_.name();
        if (backgroundColor_.name() != initialBackground)
            theme_.backgroundColor = backgroundColor_.name();
        QDialog::accept();
    }

private:
    void updatePreview()
    {
        const QColor text = highContrast_->isChecked() ? QColor(Qt::white) : textColor_;
        const QColor bg = highContrast_->isChecked() ? QColor(Qt::black) : backgroundColor_;
        const QColor border = highContrast_->isChecked() ? QColor(QStringLiteral("#ffffff"))
                             : (bg.lightness() < 128 ? QColor(QStringLiteral("#55575c"))
                                                     : QColor(QStringLiteral("#bbbbbb")));
        preview_->setStyleSheet(QStringLiteral(
                                    "QLabel { font-size: %1pt; color: %2; background-color: %3; padding: 12px; "
                                    "border: 1px solid %4; }")
                                    .arg(fontSize_->value())
                                    .arg(text.name(), bg.name(), border.name()));
    }

    ReaderTheme theme_;
    ReaderTheme storedTheme_;
    ReaderTheme initialEffective_;
    QSpinBox *fontSize_ = nullptr;
    QDoubleSpinBox *lineHeight_ = nullptr;
    QDoubleSpinBox *letterSpacing_ = nullptr;
    QSpinBox *columnWidth_ = nullptr;
    QCheckBox *highContrast_ = nullptr;
    QPushButton *textColorButton_ = nullptr;
    QPushButton *backgroundColorButton_ = nullptr;
    QLabel *preview_ = nullptr;
    QColor textColor_;
    QColor backgroundColor_;
};


class GoToDialog : public QDialog {
public:
    GoToDialog(const QVector<NavNode> &navNodes, double totalTime, QWidget *parent = nullptr)
        : QDialog(parent)
        , totalTime_(totalTime)
    {
        setObjectName(QStringLiteral("goToDialog"));
        setWindowTitle(QStringLiteral("Ga naar"));
        setModal(true);
        resize(460, 360);
        auto *layout = new QVBoxLayout(this);
        auto *intro = new QLabel(QStringLiteral("Ga direct naar een pagina, een percentage van het boek of een tijd."), this);
        intro->setWordWrap(true);
        layout->addWidget(intro);

        tabs_ = new QTabWidget(this);
        tabs_->setObjectName(QStringLiteral("goToTabs"));
        tabs_->setAccessibleName(QStringLiteral("Manier van navigeren"));

        auto *pageTab = new QWidget(tabs_);
        auto *pageLayout = new QVBoxLayout(pageTab);
        auto *pageLabel = new QLabel(QStringLiteral("Kies een pagina:"), pageTab);
        pageList_ = new QListWidget(pageTab);
        pageList_->setObjectName(QStringLiteral("goToPageList"));
        pageList_->setAccessibleName(QStringLiteral("Paginamarkeringen in het boek"));
        pageLabel->setBuddy(pageList_);
        for (const NavNode &n : navNodes) {
            if (!n.isPage() || !n.local || n.phraseIndex < 0)
                continue;
            auto *item = new QListWidgetItem(n.label.isEmpty() ? QStringLiteral("Pagina") : n.label, pageList_);
            item->setData(Qt::UserRole, n.phraseIndex);
            item->setData(Qt::AccessibleTextRole, QStringLiteral("Pagina %1").arg(item->text()));
        }
        if (pageList_->count() > 0)
            pageList_->setCurrentRow(0);
        else {
            auto *empty = new QLabel(QStringLiteral("Dit boek heeft geen paginamarkeringen."), pageTab);
            empty->setWordWrap(true);
            pageLayout->addWidget(empty);
        }
        pageLayout->addWidget(pageLabel);
        pageLayout->addWidget(pageList_, 1);
        tabs_->addTab(pageTab, QStringLiteral("Pagina"));

        auto *percentTab = new QWidget(tabs_);
        auto *percentLayout = new QVBoxLayout(percentTab);
        auto *percentLabel = new QLabel(QStringLiteral("Ga naar percentage van het boek:"), percentTab);
        percentSpin_ = new QSpinBox(percentTab);
        percentSpin_->setObjectName(QStringLiteral("goToPercentSpin"));
        percentSpin_->setRange(0, 100);
        percentSpin_->setSuffix(QStringLiteral(" %"));
        percentSpin_->setValue(0);
        percentSpin_->setAccessibleName(QStringLiteral("Percentage van het boek"));
        percentLabel->setBuddy(percentSpin_);
        percentLayout->addWidget(percentLabel);
        percentLayout->addWidget(percentSpin_);
        percentLayout->addStretch(1);
        tabs_->addTab(percentTab, QStringLiteral("Percentage"));

        auto *timeTab = new QWidget(tabs_);
        auto *timeLayout = new QVBoxLayout(timeTab);
        auto *timeLabel = new QLabel(QStringLiteral("Ga naar tijd (bijvoorbeeld 1:23 of 83 seconden):"), timeTab);
        timeEdit_ = new QLineEdit(timeTab);
        timeEdit_->setObjectName(QStringLiteral("goToTimeEdit"));
        timeEdit_->setAccessibleName(QStringLiteral("Tijd om naartoe te gaan"));
        timeEdit_->setPlaceholderText(QStringLiteral("mm:ss"));
        timeLabel->setBuddy(timeEdit_);
        timeLayout->addWidget(timeLabel);
        timeLayout->addWidget(timeEdit_);
        timeLayout->addStretch(1);
        tabs_->addTab(timeTab, QStringLiteral("Tijd"));

        layout->addWidget(tabs_, 1);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        if (QPushButton *go = buttons->button(QDialogButtonBox::Ok)) {
            go->setText(QStringLiteral("Ga"));
            go->setAccessibleName(QStringLiteral("Naar gekozen positie gaan"));
            go->setDefault(true);
        }
        if (QPushButton *cancel = buttons->button(QDialogButtonBox::Cancel)) {
            cancel->setText(QStringLiteral("Annuleren"));
            cancel->setAccessibleName(QStringLiteral("Navigeren annuleren"));
        }
        connect(buttons, &QDialogButtonBox::accepted, this, &GoToDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);
    }

    std::optional<int> chosenPhrase() const { return chosenPhrase_; }
    std::optional<double> chosenTime() const { return chosenTime_; }

protected:
    void accept() override
    {
        const int tab = tabs_->currentIndex();
        if (tab == 0) {
            QListWidgetItem *item = pageList_->currentItem();
            if (!item) {
                QMessageBox::information(this, QStringLiteral("Ga naar pagina"),
                                         QStringLiteral("Kies eerst een pagina."));
                return;
            }
            chosenPhrase_ = item->data(Qt::UserRole).toInt();
        } else if (tab == 1) {
            chosenTime_ = totalTime_ > 0.0 ? totalTime_ * percentSpin_->value() / 100.0 : 0.0;
        } else {
            QString err;
            double seconds = 0.0;
            if (!parseClockValue(timeEdit_->text(), &seconds, &err) || seconds < 0.0) {
                QMessageBox::warning(this, QStringLiteral("Ongeldige tijd"),
                                     QStringLiteral("Voer een geldige tijd in (bijvoorbeeld 1:23 of 83):\n%1").arg(err));
                return;
            }
            chosenTime_ = seconds;
        }
        QDialog::accept();
    }

private:
    double totalTime_ = 0.0;
    QTabWidget *tabs_ = nullptr;
    QListWidget *pageList_ = nullptr;
    QSpinBox *percentSpin_ = nullptr;
    QLineEdit *timeEdit_ = nullptr;
    std::optional<int> chosenPhrase_;
    std::optional<double> chosenTime_;
};

ReaderView::ReaderView(Catalog *catalog, CoverManager *covers, Settings *settings, QWidget *parent)
    : QWidget(parent)
    , catalog_(catalog)
    , covers_(covers)
    , settings_(settings)
{
    setObjectName(QStringLiteral("readerView"));
    scrollGuard_.start();
    session_ = new PlaybackSession(this);
    buildUi();
    transport_->setSession(session_);
    if (settings_)
        transport_->setJumpSeconds(settings_->jumpSeconds());
    connect(transport_, &TransportBar::jumpSecondsChanged, this, [this](int seconds) {
        if (settings_) {
            settings_->setJumpSeconds(seconds);
            settings_->sync();
        }
    });

    connect(session_, &PlaybackSession::phraseChanged, this, &ReaderView::onPhraseChanged);
    connect(session_, &PlaybackSession::stateChanged, this, &ReaderView::onSessionStateChanged);
    connect(session_, &PlaybackSession::warning, this, &ReaderView::onSessionWarning);
    connect(session_, &PlaybackSession::playbackEvent, this, &ReaderView::onPlaybackEvent);
    connect(session_, &PlaybackSession::finished, this, [this]() {
        if (!suppressAnnouncements_)
            emit statusMessage(QStringLiteral("Einde van het boek bereikt."));
    });
    connect(transport_, &TransportBar::statusMessage, this, &ReaderView::statusMessage);

    progressTimer_ = new QTimer(this);
    progressTimer_->setInterval(5000);
    connect(progressTimer_, &QTimer::timeout, this, &ReaderView::onProgressTimer);

    // PlaybackSession only decodes ahead in its worker thread; decoded PCM must be
    // pumped into the audio output continuously while playing. Without this timer
    // QAudioSink runs dry after the initial buffer and no sound is heard.
    playbackTimer_ = new QTimer(this);
    playbackTimer_->setObjectName(QStringLiteral("playbackPumpTimer"));
    playbackTimer_->setTimerType(Qt::PreciseTimer);
    playbackTimer_->setInterval(10);
    connect(playbackTimer_, &QTimer::timeout, session_, &PlaybackSession::poll);
    connect(session_, &PlaybackSession::stateChanged, this, [this](PlaybackSession::State state) {
        if (state == PlaybackSession::State::Playing) {
            if (!playbackTimer_->isActive())
                playbackTimer_->start();
        } else {
            playbackTimer_->stop();
        }
    });
    applyReaderTheme();
    updateFollowButton();
}

ReaderView::~ReaderView()
{
    if (loaded_ && catalog_)
        saveProgress();
    if (session_) {
        session_->stop();
        session_->setBook(nullptr);
    }
}

void ReaderView::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    // Header with cover, metadata and reader controls.
    auto *header = new QFrame(this);
    header->setFrameShape(QFrame::StyledPanel);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(8, 6, 8, 6);

    coverSmallLabel_ = new QLabel(header);
    coverSmallLabel_->setObjectName(QStringLiteral("readerCoverSmall"));
    coverSmallLabel_->setFixedSize(72, 96);
    coverSmallLabel_->setAlignment(Qt::AlignCenter);
    coverSmallLabel_->setAccessibleName(QStringLiteral("Omslag"));
    headerLayout->addWidget(coverSmallLabel_);

    auto *titles = new QVBoxLayout;
    titleLabel_ = new QLabel(QStringLiteral("Geen boek geopend"), header);
    titleLabel_->setObjectName(QStringLiteral("readerTitleLabel"));
    titleLabel_->setWordWrap(true);
    titleLabel_->setAccessibleName(QStringLiteral("Boektitel"));
    QFont titleFont = titleLabel_->font();
    titleFont.setBold(true);
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.25);
    titleLabel_->setFont(titleFont);
    authorLabel_ = new QLabel(header);
    authorLabel_->setObjectName(QStringLiteral("readerAuthorLabel"));
    authorLabel_->setWordWrap(true);
    authorLabel_->setAccessibleName(QStringLiteral("Auteur"));
    metaLabel_ = new QLabel(header);
    metaLabel_->setObjectName(QStringLiteral("readerMetaLabel"));
    metaLabel_->setWordWrap(true);
    metaLabel_->setAccessibleName(QStringLiteral("Boekgegevens"));
    titles->addWidget(titleLabel_);
    titles->addWidget(authorLabel_);
    titles->addWidget(metaLabel_);
    headerLayout->addLayout(titles, 1);

    followButton_ = new QPushButton(QStringLiteral("Tekst volgen"), header);
    followButton_->setObjectName(QStringLiteral("readerFollowButton"));
    followButton_->setCheckable(true);
    followButton_->setAccessibleName(QStringLiteral("Tekst volgen"));
    connect(followButton_, &QPushButton::clicked, this, [this](bool checked) {
        applyFollowEnabled(checked, true);
    });
    fontDecreaseButton_ = new QPushButton(QStringLiteral("A−"), header);
    fontDecreaseButton_->setObjectName(QStringLiteral("readerFontDecreaseButton"));
    fontDecreaseButton_->setAccessibleName(QStringLiteral("Tekst kleiner"));
    fontDecreaseButton_->setToolTip(QStringLiteral("Tekst kleiner"));
    connect(fontDecreaseButton_, &QPushButton::clicked, this, &ReaderView::onFontDecrease);
    fontIncreaseButton_ = new QPushButton(QStringLiteral("A+"), header);
    fontIncreaseButton_->setObjectName(QStringLiteral("readerFontIncreaseButton"));
    fontIncreaseButton_->setAccessibleName(QStringLiteral("Tekst groter"));
    fontIncreaseButton_->setToolTip(QStringLiteral("Tekst groter"));
    connect(fontIncreaseButton_, &QPushButton::clicked, this, &ReaderView::onFontIncrease);
    goToButton_ = new QPushButton(QStringLiteral("Ga naar..."), header);
    goToButton_->setObjectName(QStringLiteral("readerGoToButton"));
    goToButton_->setAccessibleName(QStringLiteral("Ga naar pagina, percentage of tijd"));
    goToButton_->setToolTip(QStringLiteral("Spring direct naar een pagina, percentage of tijd"));
    connect(goToButton_, &QPushButton::clicked, this, &ReaderView::onGoToClicked);
    themeButton_ = new QPushButton(QStringLiteral("Weergave..."), header);
    themeButton_->setObjectName(QStringLiteral("readerThemeButton"));
    themeButton_->setAccessibleName(QStringLiteral("Weergave-instellingen"));
    themeButton_->setToolTip(QStringLiteral("Lettergrootte, regelhoogte, kleuren en hoog contrast aanpassen"));
    connect(themeButton_, &QPushButton::clicked, this, &ReaderView::onThemeButtonClicked);
    backButton_ = new QPushButton(QStringLiteral("Bibliotheek"), header);
    backButton_->setObjectName(QStringLiteral("readerBackButton"));
    backButton_->setAccessibleName(QStringLiteral("Terug naar bibliotheek"));
    backButton_->setToolTip(QStringLiteral("Terug naar de bibliotheek (Escape)"));
    connect(backButton_, &QPushButton::clicked, this, &ReaderView::backToLibraryRequested);

    headerLayout->addWidget(followButton_);
    headerLayout->addWidget(fontDecreaseButton_);
    headerLayout->addWidget(fontIncreaseButton_);
    headerLayout->addWidget(goToButton_);
    headerLayout->addWidget(themeButton_);
    headerLayout->addWidget(backButton_);
    root->addWidget(header);

    // Warning banner for partially broken books.
    warningFrame_ = new QFrame(this);
    warningFrame_->setObjectName(QStringLiteral("readerWarningFrame"));
    warningFrame_->setFrameShape(QFrame::StyledPanel);
    warningFrame_->setAccessibleName(QStringLiteral("Waarschuwing bij boek"));
    auto *warningLayout = new QHBoxLayout(warningFrame_);
    warningLayout->setContentsMargins(8, 4, 8, 4);
    warningLabel_ = new QLabel(warningFrame_);
    warningLabel_->setWordWrap(true);
    warningLabel_->setAccessibleName(QStringLiteral("Waarschuwingstekst"));
    warningButton_ = new QPushButton(QStringLiteral("Bekijk waarschuwingen"), warningFrame_);
    warningButton_->setObjectName(QStringLiteral("readerWarningButton"));
    warningButton_->setAccessibleName(QStringLiteral("Waarschuwingen bekijken"));
    connect(warningButton_, &QPushButton::clicked, this, &ReaderView::onWarningsButton);
    warningLayout->addWidget(warningLabel_, 1);
    warningLayout->addWidget(warningButton_);
    warningFrame_->hide();
    root->addWidget(warningFrame_);

    // Main area: navigation/bookmarks on the left, book content on the right.
    auto *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setObjectName(QStringLiteral("readerSplitter"));
    sideTabs_ = new QTabWidget(this);
    sideTabs_->setObjectName(QStringLiteral("readerSideTabs"));
    sideTabs_->setAccessibleName(QStringLiteral("Navigatie en bladwijzers"));
    sideTabs_->setMinimumWidth(240);

    navTree_ = new NavigationTree(sideTabs_);
    connect(navTree_, &NavigationTree::navigateRequested, this, &ReaderView::onNavRequested);
    sideTabs_->addTab(navTree_, QStringLiteral("Navigatie"));

    auto *bookmarkPage = new QWidget(sideTabs_);
    auto *bookmarkLayout = new QVBoxLayout(bookmarkPage);
    bookmarkLayout->setContentsMargins(4, 4, 4, 4);
    auto *bookmarkInfo = new QLabel(
        QStringLiteral("Handmatig: voeg zelf een bladwijzer toe met de knop of de toets B. "
                       "Automatisch: bij afspelen, pauzeren, stoppen, het einde van het boek en de "
                       "slaaptimer wordt de positie automatisch gemarkeerd (maximaal %1 bewaard).")
            .arg(Catalog::kMaxAutomaticBookmarksPerBook),
        bookmarkPage);
    bookmarkInfo->setObjectName(QStringLiteral("bookmarkInfoLabel"));
    bookmarkInfo->setWordWrap(true);
    bookmarkInfo->setAccessibleName(QStringLiteral("Uitleg over handmatige en automatische bladwijzers"));
    bookmarkInfo->setAccessibleDescription(bookmarkInfo->text());
    bookmarkLayout->addWidget(bookmarkInfo);
    bookmarkList_ = new QListWidget(bookmarkPage);
    bookmarkList_->setObjectName(QStringLiteral("bookmarksList"));
    bookmarkList_->setAccessibleName(QStringLiteral("Bladwijzers"));
    bookmarkList_->setAccessibleDescription(
        QStringLiteral("Handmatige en automatische bladwijzers in dit boek. "
                       "Druk op Enter of dubbelklik om naar een bladwijzer te gaan."));
    connect(bookmarkList_, &QListWidget::itemActivated, this, &ReaderView::onBookmarkActivated);
    connect(bookmarkList_, &QListWidget::itemDoubleClicked, this, &ReaderView::onBookmarkDoubleClicked);
    connect(bookmarkList_, &QListWidget::itemSelectionChanged, this, &ReaderView::onBookmarkSelectionChanged);
    bookmarkLayout->addWidget(bookmarkList_, 1);
    auto *bookmarkButtons = new QHBoxLayout;
    addBookmarkButton_ = new QPushButton(QStringLiteral("Bladwijzer toevoegen"), bookmarkPage);
    addBookmarkButton_->setObjectName(QStringLiteral("addBookmarkButton"));
    addBookmarkButton_->setAccessibleName(QStringLiteral("Handmatige bladwijzer toevoegen"));
    addBookmarkButton_->setToolTip(QStringLiteral("Voeg een handmatige bladwijzer toe op de huidige positie (B)"));
    addBookmarkButton_->setEnabled(false);
    connect(addBookmarkButton_, &QPushButton::clicked, this, &ReaderView::addBookmark);
    removeBookmarkButton_ = new QPushButton(QStringLiteral("Verwijderen"), bookmarkPage);
    removeBookmarkButton_->setObjectName(QStringLiteral("removeBookmarkButton"));
    removeBookmarkButton_->setAccessibleName(QStringLiteral("Geselecteerde bladwijzer verwijderen"));
    removeBookmarkButton_->setEnabled(false);
    connect(removeBookmarkButton_, &QPushButton::clicked, this, &ReaderView::removeSelectedBookmark);
    bookmarkButtons->addWidget(addBookmarkButton_);
    bookmarkButtons->addWidget(removeBookmarkButton_);
    bookmarkLayout->addLayout(bookmarkButtons);
    sideTabs_->addTab(bookmarkPage, QStringLiteral("Bladwijzers"));
    splitter->addWidget(sideTabs_);

    contentStack_ = new QStackedWidget(this);
    contentStack_->setObjectName(QStringLiteral("readerContentStack"));
    textBrowser_ = new ReaderTextBrowser(contentStack_);
    textBrowser_->setObjectName(QStringLiteral("readerTextBrowser"));
    textBrowser_->setAccessibleName(QStringLiteral("Boektekst"));
    textBrowser_->setAccessibleDescription(QStringLiteral("Boektekst zonder actieve inhoud."));
    textBrowser_->setReadOnly(true);
    textBrowser_->setOpenLinks(false);
    textBrowser_->setOpenExternalLinks(false);
    textBrowser_->setUndoRedoEnabled(false);
    textBrowser_->setFrameShape(QFrame::NoFrame);
    textBrowser_->setContextMenuPolicy(Qt::DefaultContextMenu);
    textBrowser_->onTextClicked = [this](int pos) { onTextClicked(pos); };
    connect(textBrowser_, &QTextBrowser::anchorClicked, this, &ReaderView::onAnchorClicked);
    connect(textBrowser_->verticalScrollBar(), &QScrollBar::valueChanged,
            this, &ReaderView::onScrollValueChanged);
    contentStack_->addWidget(textBrowser_);

    audioOnlyPage_ = new QWidget(contentStack_);
    auto *audioLayout = new QVBoxLayout(audioOnlyPage_);
    audioLayout->setAlignment(Qt::AlignCenter);
    bigCoverLabel_ = new QLabel(audioOnlyPage_);
    bigCoverLabel_->setObjectName(QStringLiteral("readerBigCover"));
    bigCoverLabel_->setAlignment(Qt::AlignCenter);
    bigCoverLabel_->setMinimumSize(320, 320);
    bigCoverLabel_->setAccessibleName(QStringLiteral("Grote omslag"));
    bigMessageLabel_ = new QLabel(audioOnlyPage_);
    bigMessageLabel_->setObjectName(QStringLiteral("readerBigMessage"));
    bigMessageLabel_->setWordWrap(true);
    bigMessageLabel_->setAlignment(Qt::AlignCenter);
    bigMessageLabel_->setMaximumWidth(480);
    audioLayout->addWidget(bigCoverLabel_, 0, Qt::AlignCenter);
    audioLayout->addWidget(bigMessageLabel_, 0, Qt::AlignCenter);
    contentStack_->addWidget(audioOnlyPage_);
    textBrowser_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    splitter->addWidget(contentStack_);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({300, 800});
    root->addWidget(splitter, 1);

    transport_ = new TransportBar(this);
    root->addWidget(transport_);
}

ReaderTheme ReaderView::effectiveTheme() const
{
    if (!settings_)
        return ReaderTheme{};
    return effectiveReaderTheme(settings_->readerTheme(), isDarkAppTheme());
}

void ReaderView::refreshTheme()
{
    applyReaderTheme();
}

void ReaderView::applyDocumentFormatting()
{
    QTextDocument *doc = textBrowser_->document();
    if (!doc || !settings_)
        return;
    const ReaderTheme theme = effectiveTheme();
    QTextCursor all(doc);
    all.select(QTextCursor::Document);
    QTextCharFormat cf;
    cf.setFontLetterSpacing(theme.letterSpacing);
    all.mergeCharFormat(cf);
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        QTextCursor c(block);
        QTextBlockFormat bf = c.blockFormat();
        bf.setLineHeight(theme.lineHeight * 100.0, QTextBlockFormat::ProportionalHeight);
        c.setBlockFormat(bf);
    }
}

void ReaderView::applyReaderTheme()
{
    if (!textBrowser_ || !settings_)
        return;
    const ReaderTheme theme = effectiveTheme();
    const QColor text(theme.effectiveTextColor());
    const QColor bg(theme.effectiveBackgroundColor());
    QPalette pal = textBrowser_->palette();
    pal.setColor(QPalette::Base, bg);
    pal.setColor(QPalette::Window, bg);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::Link, QColor(theme.effectiveLinkColor()));
    pal.setColor(QPalette::Highlight, theme.highContrast ? QColor(QStringLiteral("#0055aa"))
                                                         : QColor(QStringLiteral("#1a5fb4")));
    pal.setColor(QPalette::HighlightedText, Qt::white);
    textBrowser_->setPalette(pal);
    textBrowser_->viewport()->setAutoFillBackground(true);

    if (loaded_ && !currentDocRel_.isEmpty() && loaded_->textIndex &&
        loaded_->textIndex->document(currentDocRel_)) {
        const int savedScroll = textBrowser_->verticalScrollBar()->value();
        programmaticScroll_ = true;
        scrollGuard_.restart();
        renderCurrentDocument(currentDocRel_);
        textBrowser_->verticalScrollBar()->setValue(savedScroll);
        programmaticScroll_ = false;
        scrollGuard_.restart();
        updateHighlight(false, false);
    }
    updateColumnMargins();
}

void ReaderView::updateColumnMargins()
{
    if (!textBrowser_ || !settings_)
        return;
    const int target = effectiveTheme().columnWidth;
    int margin = 0;
    if (target > 0) {
        const int available = textBrowser_->width();
        if (available > target)
            margin = (available - target) / 2;
    }
    textBrowser_->setColumnMargins(margin, margin);
}

bool ReaderView::renderCurrentDocument(const QString &docRel, const QString &targetId, bool selectTarget)
{
    if (!loaded_ || !loaded_->textIndex)
        return false;
    const PreparedTextDocument *prep = loaded_->textIndex->document(docRel);
    if (!prep)
        return false;
    const QUrl baseUrl = QUrl::fromLocalFile(QDir(loaded_->rootPath).absolutePath() + QLatin1Char('/'));
    const ReaderTheme theme = effectiveTheme();
    programmaticScroll_ = true;
    scrollGuard_.restart();
    TextIndex::renderDocument(*prep, textBrowser_->document(), baseUrl, readerThemeCss(theme));
    currentDocRel_ = prep->relPath;
    textBrowser_->setExtraSelections({});
    applyDocumentFormatting();
    programmaticScroll_ = false;
    scrollGuard_.restart();
    textBrowser_->setAccessibleDescription(
        QStringLiteral("Boektekst van %1, document %2.").arg(loaded_->book.title, prep->relPath));
    if (!targetId.isEmpty()) {
        const auto it = prep->ranges.constFind(targetId);
        if (it != prep->ranges.constEnd())
            scrollRangeIntoView(it.value(), selectTarget);
    }
    return true;
}

void ReaderView::scrollRangeIntoView(const TextRange &range, bool selectTarget, bool center)
{
    QTextDocument *doc = textBrowser_->document();
    if (!doc)
        return;
    const int maxPos = qMax(0, doc->characterCount() - 1);
    const int start = qBound(0, range.start, maxPos);
    const int end = qBound(start, range.end, maxPos);
    programmaticScroll_ = true;
    scrollGuard_.restart();
    if (selectTarget) {
        QTextCursor c(doc);
        c.setPosition(start);
        if (end > start)
            c.setPosition(end, QTextCursor::KeepAnchor);
        textBrowser_->setTextCursor(c);
        textBrowser_->ensureCursorVisible();
    } else {
        QTextCursor c(doc);
        c.setPosition(start);
        const QRect rect = textBrowser_->cursorRect(c);
        const QRect visible = textBrowser_->viewport()->rect();
        if (center && !rect.isEmpty()) {
            // Explicit navigation or re-enabling "Tekst volgen" always brings the
            // current phrase into view, even when it is technically still visible at
            // the edge of the viewport. Centre it so the surrounding text is readable.
            textBrowser_->setTextCursor(c);
            QScrollBar *bar = textBrowser_->verticalScrollBar();
            const int target = bar->value() + rect.top() -
                               (visible.height() - rect.height()) / 2;
            bar->setValue(qBound(bar->minimum(), target, bar->maximum()));
        } else if (rect.isEmpty() || !visible.contains(rect.center()) ||
                   rect.top() < visible.top() || rect.bottom() > visible.bottom()) {
            textBrowser_->setTextCursor(c);
            textBrowser_->ensureCursorVisible();
        }
    }
    programmaticScroll_ = false;
    scrollGuard_.restart();
}

void ReaderView::updateHighlight(bool allowScroll, bool switchToPhraseDocument, bool forceScroll)
{
    if (!loaded_ || loaded_->timeline.phrases.isEmpty()) {
        if (textBrowser_)
            textBrowser_->setExtraSelections({});
        return;
    }
    const int pi = session_->position().phraseIndex;
    if (pi < 0 || pi >= loaded_->timeline.phrases.size()) {
        textBrowser_->setExtraSelections({});
        return;
    }
    const Phrase &phrase = loaded_->timeline.phrases.at(pi);
    if (!phrase.text.has_value() || phrase.text->document.isEmpty() || phrase.text->elementId.isEmpty() ||
        !loaded_->textIndex) {
        textBrowser_->setExtraSelections({});
        return;
    }
    const PreparedTextDocument *prep = loaded_->textIndex->document(phrase.text->document);
    if (!prep) {
        textBrowser_->setExtraSelections({});
        return;
    }
    if (currentDocRel_.compare(prep->relPath, Qt::CaseInsensitive) != 0) {
        if (!switchToPhraseDocument || !hasTextMode_) {
            textBrowser_->setExtraSelections({});
            return;
        }
        renderCurrentDocument(prep->relPath);
    }
    const auto it = prep->ranges.constFind(phrase.text->elementId);
    if (it == prep->ranges.constEnd()) {
        textBrowser_->setExtraSelections({});
        return;
    }
    const TextRange range = it.value();
    QTextDocument *doc = textBrowser_->document();
    const int maxPos = qMax(0, doc->characterCount() - 1);
    QTextCursor c(doc);
    c.setPosition(qBound(0, range.start, maxPos));
    c.setPosition(qBound(0, range.end, maxPos), QTextCursor::KeepAnchor);
    QTextEdit::ExtraSelection sel;
    sel.cursor = c;
    const ReaderTheme theme = effectiveTheme();
    sel.format.setBackground(QColor(theme.highContrast ? QStringLiteral("#ffff00") : QStringLiteral("#ffe89a")));
    sel.format.setForeground(QColor(QStringLiteral("#000000")));
    textBrowser_->setExtraSelections({sel});

    const bool shouldFollow = followEnabled_ && (followSupported_ || !session_->hasPlayableAudio());
    const bool shouldScroll = allowScroll && (forceScroll || forceScrollNext_ || shouldFollow);
    if (shouldScroll)
        scrollRangeIntoView(range, false, forceScroll);
    forceScrollNext_ = false;
}

bool ReaderView::phraseAtPosition(int position, int *phraseIndex) const
{
    if (!loaded_ || !loaded_->textIndex)
        return false;
    const int navId = loaded_->textIndex->navNodeAtPosition(currentDocRel_, position);
    if (navId >= 0) {
        if (const NavNode *node = loaded_->navNodeById(navId)) {
            if (node->phraseIndex >= 0) {
                if (phraseIndex)
                    *phraseIndex = node->phraseIndex;
                return true;
            }
        }
    }
    const PreparedTextDocument *prep = loaded_->textIndex->document(currentDocRel_);
    if (!prep)
        return false;
    for (const Phrase &p : loaded_->timeline.phrases) {
        if (!p.text.has_value())
            continue;
        if (p.text->document.compare(prep->relPath, Qt::CaseInsensitive) != 0)
            continue;
        const auto it = prep->ranges.constFind(p.text->elementId);
        if (it == prep->ranges.constEnd())
            continue;
        if (position >= it.value().start && position <= it.value().end) {
            if (phraseIndex)
                *phraseIndex = p.index;
            return true;
        }
    }
    return false;
}

void ReaderView::onTextClicked(int position)
{
    if (!loaded_ || !hasTextMode_)
        return;
    int phraseIndex = -1;
    if (!phraseAtPosition(position, &phraseIndex))
        return;
    session_->seekToPhrase(phraseIndex);
    emit statusMessage(QStringLiteral("Naar passage %1 van %2.")
                           .arg(phraseIndex + 1)
                           .arg(loaded_->timeline.phrases.size()));
}

void ReaderView::onAnchorClicked(const QUrl &url)
{
    if (!loaded_)
        return;
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("http") || scheme == QLatin1String("https")) {
        emit externalLinkRequested(url);
        return;
    }
    if (!scheme.isEmpty() && scheme != QLatin1String("file")) {
        emit statusMessage(QStringLiteral("Alleen http- en https-koppelingen kunnen worden geopend."));
        return;
    }
    QString targetDoc;
    QString fragment = url.fragment(QUrl::FullyDecoded);
    if (scheme == QLatin1String("file")) {
        const QString path = QDir::cleanPath(url.path(QUrl::FullyDecoded));
        const QString root = QDir::cleanPath(loaded_->rootPath);
        if (path == root || path == root + QLatin1Char('/')) {
            targetDoc = currentDocRel_;
        } else if (path.startsWith(root + QLatin1Char('/'))) {
            targetDoc = path.mid(root.size() + 1);
        } else {
            emit statusMessage(QStringLiteral("Verwijzing buiten het boek is geweigerd."));
            return;
        }
    } else if (url.path().isEmpty()) {
        targetDoc = currentDocRel_;
    } else {
        // Relative path resolved against the current document.
        const UriResolution r = resolveBookUri(loaded_->rootPath, QString(), url.toString(), true);
        if (!r.ok || r.external || r.escapedRoot) {
            emit statusMessage(QStringLiteral("Verwijzing niet gevonden in het boek."));
            return;
        }
        targetDoc = r.relPath;
        if (fragment.isEmpty())
            fragment = r.fragment;
    }
    QString actual = findCaseInsensitiveFile(loaded_->rootPath, targetDoc);
    if (!actual.isEmpty() && loaded_->textIndex && !loaded_->textIndex->document(actual)) {
        const QFileInfo info(actual);
        const QString suffix = info.suffix().toLower();
        if (suffix == QLatin1String("html") || suffix == QLatin1String("xhtml") ||
            suffix == QLatin1String("htm")) {
            loaded_->textIndex->loadDocument(loaded_->rootPath, actual);
        }
    }
    if (actual.isEmpty() || !loaded_->textIndex || !loaded_->textIndex->document(actual)) {
        // Links in NCC text (and some XHTML documents) point directly to a SMIL
        // phrase instead of a text document. Resolve them through the timeline
        // just like the navigation tree does.
        if (!actual.isEmpty() && actual.endsWith(QLatin1String(".smil"), Qt::CaseInsensitive)) {
            const int phraseIndex = loaded_->timeline.resolveSmilTarget(actual, fragment);
            if (phraseIndex >= 0 && phraseIndex < loaded_->timeline.phrases.size()) {
                forceScrollNext_ = true;
                session_->seekToPhrase(phraseIndex);
                if (forceScrollNext_) {
                    updateHighlight(true, true, true);
                    forceScrollNext_ = false;
                }
                emit statusMessage(QStringLiteral("Interne verwijzing geopend."));
                return;
            }
            emit statusMessage(QStringLiteral("Doel van de verwijzing niet gevonden."));
            return;
        }
        emit statusMessage(QStringLiteral("Verwijzing niet gevonden: %1").arg(targetDoc));
        return;
    }
    if (actual.compare(currentDocRel_, Qt::CaseInsensitive) == 0 && !fragment.isEmpty()) {
        const PreparedTextDocument *prep = loaded_->textIndex->document(actual);
        if (prep) {
            const auto it = prep->ranges.constFind(fragment);
            if (it != prep->ranges.constEnd()) {
                scrollRangeIntoView(it.value(), true);
                emit statusMessage(QStringLiteral("Interne verwijzing geopend."));
                return;
            }
        }
        emit statusMessage(QStringLiteral("Doel van de verwijzing niet gevonden."));
        return;
    }
    renderCurrentDocument(actual, fragment, true);
    emit statusMessage(QStringLiteral("Interne verwijzing geopend."));
}

void ReaderView::onNavRequested(int navNodeId)
{
    if (!loaded_)
        return;
    const NavNode *node = loaded_->navNodeById(navNodeId);
    if (!node)
        return;
    if (!node->local) {
        emit statusMessage(QStringLiteral("Niet-lokaal deel: %1 (%2). Dit deel is niet in het pakket aanwezig.")
                               .arg(node->label,
                                    node->volumeLabel.isEmpty() ? QStringLiteral("ander volume") : node->volumeLabel));
        return;
    }
    if (node->phraseIndex < 0) {
        emit statusMessage(QStringLiteral("Voor '%1' is geen passage beschikbaar.").arg(node->label));
        return;
    }
    forceScrollNext_ = true;
    session_->seekToPhrase(node->phraseIndex);
    if (forceScrollNext_) {
        updateHighlight(true, true, true);
        forceScrollNext_ = false;
    }
}

void ReaderView::onPhraseChanged(int phraseIndex)
{
    if (!loaded_)
        return;
    lastPhraseIndex_ = phraseIndex;
    navTree_->setCurrentPhrase(phraseIndex, loaded_->navNodes);
    const HeadingInfo hi = currentHeading(loaded_->navNodes, phraseIndex);
    if (!hi.label.isEmpty() && hi.label != lastHeadingAnnounced_) {
        lastHeadingAnnounced_ = hi.label;
        if (!suppressAnnouncements_)
            emit statusMessage(QStringLiteral("Hoofdstuk: %1").arg(hi.label));
    }
    updateHighlight(true, true, forceScrollNext_);
    forceScrollNext_ = false;
    if (!loadingBook_)
        saveProgress();
}

void ReaderView::onSessionStateChanged(PlaybackSession::State state)
{
    if (loadingBook_ || suppressAnnouncements_ || !loaded_)
        return;
    switch (state) {
    case PlaybackSession::State::Playing:
        emit statusMessage(QStringLiteral("Afspelen."));
        break;
    case PlaybackSession::State::Paused:
        emit statusMessage(QStringLiteral("Gepauzeerd."));
        saveProgress();
        break;
    case PlaybackSession::State::Stopped:
        emit statusMessage(QStringLiteral("Gestopt."));
        saveProgress();
        break;
    }
}

void ReaderView::onSessionWarning(const QString &message)
{
    if (!message.isEmpty())
        emit statusMessage(QStringLiteral("Let op: %1").arg(message));
}

void ReaderView::onScrollValueChanged(int)
{
    if (programmaticScroll_ || (scrollGuard_.isValid() && scrollGuard_.elapsed() < 150))
        return;
    if (loadingBook_ || !loaded_ || !hasTextMode_ || !followSupported_)
        return;
    if (!followEnabled_)
        return;
    applyFollowEnabled(false, false);
    emit statusMessage(QStringLiteral("Handmatig gescrold: tekst volgen tijdelijk uit. "
                                      "Druk op F of gebruik de knop om weer te volgen."));
}

void ReaderView::applyFollowEnabled(bool enabled, bool userInitiated)
{
    if (!hasTextMode_) {
        followEnabled_ = false;
    } else if (!session_->hasPlayableAudio()) {
        // Text-only books always scroll to the navigated passage.
        followEnabled_ = true;
    } else {
        followEnabled_ = enabled;
    }
    if (followSupported_ && userInitiated && settings_) {
        settings_->setFollowText(followEnabled_);
        settings_->sync();
    }
    updateFollowButton();
    if (followEnabled_) {
        updateHighlight(true, true, true);
        if (userInitiated)
            emit statusMessage(QStringLiteral("Tekst volgen aan."));
    } else if (userInitiated) {
        emit statusMessage(QStringLiteral("Tekst volgen uit."));
    }
}

void ReaderView::updateFollowButton()
{
    if (!followButton_)
        return;
    QSignalBlocker b(followButton_);
    followButton_->setChecked(followEnabled_);
    const bool textOnly = hasTextMode_ && !session_->hasPlayableAudio();
    followButton_->setEnabled((followSupported_ || textOnly) && loaded_ != nullptr);
    if (!loaded_) {
        followButton_->setToolTip(QStringLiteral("Open een boek om tekst te volgen."));
    } else if (!hasTextMode_) {
        followButton_->setToolTip(QStringLiteral("Dit boek heeft geen gesynchroniseerde tekst."));
    } else if (textOnly) {
        followButton_->setToolTip(QStringLiteral("Alleen-tekstboek: de weergave scrollt automatisch naar de gekozen passage."));
    } else {
        followButton_->setToolTip(QStringLiteral("Markeer de huidige passage en scroll automatisch mee (F)."));
    }
    followButton_->setAccessibleDescription(followButton_->toolTip());
}

void ReaderView::setFollowEnabled(bool enabled)
{
    applyFollowEnabled(enabled, true);
}

void ReaderView::toggleFollow()
{
    if (!hasTextMode_)
        return;
    if (!session_->hasPlayableAudio())
        return;
    applyFollowEnabled(!followEnabled_, true);
}

void ReaderView::updateCoverImages()
{
    if (!loaded_)
        return;
    QPixmap pix;
    if (!loaded_->book.coverPath.isEmpty() && QFileInfo::exists(loaded_->book.coverPath))
        pix.load(loaded_->book.coverPath);
    if (pix.isNull() && covers_)
        pix = QPixmap::fromImage(CoverManager::generateFallback(loaded_->book.title, loaded_->book.authors, 600));
    const QString desc = QStringLiteral("Omslag van %1").arg(loaded_->book.title);
    coverSmallLabel_->setPixmap(pix.scaled(72, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    coverSmallLabel_->setAccessibleName(QStringLiteral("Omslag"));
    coverSmallLabel_->setAccessibleDescription(desc);
    bigCoverLabel_->setPixmap(pix.scaled(380, 380, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    bigCoverLabel_->setAccessibleName(QStringLiteral("Grote omslag"));
    bigCoverLabel_->setAccessibleDescription(desc);
}

void ReaderView::updateHeaderText()
{
    if (!loaded_)
        return;
    const Book &b = loaded_->book;
    titleLabel_->setText(b.title);
    titleLabel_->setAccessibleDescription(QStringLiteral("Boektitel: %1").arg(b.title));
    authorLabel_->setText(b.authors.isEmpty() ? QStringLiteral("Onbekende auteur")
                                             : b.authors.join(QStringLiteral(", ")));
    QStringList meta;
    meta << QStringLiteral("Type: %1").arg(dtbTypeToString(b.type));
    meta << QStringLiteral("Duur: %1").arg(formatClock(b.durationSeconds));
    if (!b.language.isEmpty())
        meta << QStringLiteral("Taal: %1").arg(b.language);
    if (!b.narrator.isEmpty())
        meta << QStringLiteral("Voorlezer: %1").arg(b.narrator);
    if (!b.publisher.isEmpty())
        meta << QStringLiteral("Uitgever: %1").arg(b.publisher);
    if (!b.setInfo.isEmpty())
        meta << QStringLiteral("Deel: %1").arg(b.setInfo);
    metaLabel_->setText(meta.join(QStringLiteral(" · ")));
    metaLabel_->setAccessibleDescription(meta.join(QStringLiteral(", ")));
    updateCoverImages();
}

void ReaderView::updateWarningBanner()
{
    warningDiagnostics_.clear();
    warningLines_.clear();
    if (loaded_) {
        QStringList diagnosticMessages;
        for (const Diagnostic &d : loaded_->diagnostics) {
            if (d.severity == Severity::Info)
                continue;
            warningDiagnostics_.append(d);
            diagnosticMessages << d.message;
            QString line = QStringLiteral("[%1] %2").arg(d.severityLabel(), d.message);
            if (!d.code.isEmpty())
                line += QStringLiteral(" (%1)").arg(d.code);
            if (!d.file.isEmpty())
                line += QStringLiteral(" — %1").arg(d.file);
            warningLines_ << line;
        }
        // Merge persisted warnings from the catalog (e.g. codec diagnostics recorded
        // at import time) without duplicating fresh parser diagnostics.
        for (const QString &stored : loaded_->book.warnings) {
            bool already = false;
            for (const QString &msg : diagnosticMessages) {
                if (!msg.isEmpty() && stored.contains(msg)) {
                    already = true;
                    break;
                }
            }
            if (!already && !warningLines_.contains(stored))
                warningLines_ << QStringLiteral("[waarschuwing] %1").arg(stored);
        }
    }
    if (warningLines_.isEmpty()) {
        warningFrame_->hide();
        return;
    }
    warningLabel_->setText(QStringLiteral("Dit boek is gedeeltelijk beschadigd of onvolledig (%1 waarschuwing%2). "
                                          "Niet-afspeelbare onderdelen worden overgeslagen.")
                               .arg(warningLines_.size())
                               .arg(warningLines_.size() == 1 ? QString() : QStringLiteral("en")));
    warningButton_->setText(QStringLiteral("Bekijk waarschuwingen (%1)").arg(warningLines_.size()));
    warningButton_->setAccessibleName(QStringLiteral("Waarschuwingen bekijken (%1)").arg(warningLines_.size()));
    warningFrame_->show();
}

void ReaderView::onWarningsButton()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Waarschuwingen bij dit boek"));
    dialog.setModal(true);
    auto *layout = new QVBoxLayout(&dialog);
    auto *label = new QLabel(QStringLiteral("Het boek is geopend, maar de volgende onderdelen zijn overgeslagen of beschadigd:"), &dialog);
    label->setWordWrap(true);
    layout->addWidget(label);
    auto *list = new QListWidget(&dialog);
    list->setAccessibleName(QStringLiteral("Lijst met waarschuwingen"));
    list->setWordWrap(true);
    for (const QString &line : warningLines_)
        list->addItem(line);
    layout->addWidget(list, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    if (QPushButton *close = buttons->button(QDialogButtonBox::Close)) {
        close->setText(QStringLiteral("Sluiten"));
        close->setAccessibleName(QStringLiteral("Waarschuwingen sluiten"));
    }
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

void ReaderView::onGoToClicked()
{
    if (!loaded_)
        return;
    GoToDialog dialog(loaded_->navNodes, session_->totalTime(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (dialog.chosenPhrase().has_value()) {
        session_->seekToPhrase(*dialog.chosenPhrase());
        emit statusMessage(QStringLiteral("Naar pagina %1.").arg(dialog.chosenPhrase().value() + 1));
    } else if (dialog.chosenTime().has_value()) {
        session_->seekToTime(*dialog.chosenTime());
        emit statusMessage(QStringLiteral("Naar %1.").arg(formatClock(*dialog.chosenTime())));
    }
}

void ReaderView::onThemeButtonClicked()
{
    if (!settings_) {
        emit statusMessage(QStringLiteral("Weergave-instellingen zijn niet beschikbaar."));
        return;
    }
    ReaderThemeDialog dialog(settings_->readerTheme(), this);
    if (dialog.exec() == QDialog::Accepted) {
        settings_->setReaderTheme(dialog.theme());
        settings_->sync();
        applyReaderTheme();
        emit statusMessage(QStringLiteral("Weergave aangepast."));
    }
}

void ReaderView::onFontDecrease()
{
    if (!settings_)
        return;
    ReaderTheme theme = settings_->readerTheme();
    theme.fontSize = qMax(9, theme.fontSize - 2);
    settings_->setReaderTheme(theme);
    settings_->sync();
    applyReaderTheme();
    emit statusMessage(QStringLiteral("Lettergrootte %1 punten.").arg(theme.fontSize));
}

void ReaderView::onFontIncrease()
{
    if (!settings_)
        return;
    ReaderTheme theme = settings_->readerTheme();
    theme.fontSize = qMin(48, theme.fontSize + 2);
    settings_->setReaderTheme(theme);
    settings_->sync();
    applyReaderTheme();
    emit statusMessage(QStringLiteral("Lettergrootte %1 punten.").arg(theme.fontSize));
}

QString ReaderView::bookmarkDisplayText(const Bookmark &bookmark) const
{
    QString base = bookmark.label;
    if (loaded_) {
        const double t = globalTimeForPosition(loaded_->timeline.phrases, bookmark.position);
        if (!base.contains(QStringLiteral(" — ")))
            base += QStringLiteral(" — %1").arg(formatClock(t));
    }
    return QStringLiteral("%1 — %2").arg(bookmark.isAutomatic() ? QStringLiteral("Automatisch")
                                                               : QStringLiteral("Handmatig"),
                                      base);
}

void ReaderView::refreshBookmarks(qint64 selectId)
{
    qint64 wantedId = selectId;
    if (wantedId < 0 && bookmarkList_->currentItem())
        wantedId = bookmarkList_->currentItem()->data(Qt::UserRole).toLongLong();
    bookmarkList_->clear();
    if (!loaded_ || !catalog_) {
        addBookmarkButton_->setEnabled(false);
        removeBookmarkButton_->setEnabled(false);
        sideTabs_->setTabText(1, QStringLiteral("Bladwijzers"));
        return;
    }
    const auto marks = catalog_->bookmarks(loaded_->book.id);
    int selectedRow = -1;
    for (const Bookmark &bm : marks) {
        const QString text = bookmarkDisplayText(bm);
        auto *item = new QListWidgetItem(text, bookmarkList_);
        item->setData(Qt::UserRole, bm.id);
        item->setData(Qt::UserRole + 1, bm.position.phraseIndex);
        item->setData(Qt::UserRole + 2, bm.position.clipIndex);
        item->setData(Qt::UserRole + 3, bm.position.offsetSeconds);
        item->setData(Qt::UserRole + 4, bm.isAutomatic() ? 1 : 0);
        item->setToolTip(text);
        const QString accessible = bm.isAutomatic()
                                       ? QStringLiteral("Automatische bladwijzer: %1").arg(bm.label)
                                       : QStringLiteral("Handmatige bladwijzer: %1").arg(bm.label);
        item->setData(Qt::AccessibleTextRole, accessible);
        if (bm.id == wantedId)
            selectedRow = bookmarkList_->count() - 1;
    }
    sideTabs_->setTabText(1, marks.isEmpty() ? QStringLiteral("Bladwijzers")
                                             : QStringLiteral("Bladwijzers (%1)").arg(marks.size()));
    if (selectedRow >= 0)
        bookmarkList_->setCurrentRow(selectedRow);
    addBookmarkButton_->setEnabled(!loaded_->book.id.isEmpty());
    removeBookmarkButton_->setEnabled(bookmarkList_->currentItem() != nullptr);
}

void ReaderView::onBookmarkSelectionChanged()
{
    removeBookmarkButton_->setEnabled(bookmarkList_->currentItem() != nullptr);
}

void ReaderView::onBookmarkActivated(QListWidgetItem *item)
{
    if (!item)
        return;
    PlaybackPosition pos;
    pos.phraseIndex = item->data(Qt::UserRole + 1).toInt();
    pos.clipIndex = item->data(Qt::UserRole + 2).toInt();
    pos.offsetSeconds = item->data(Qt::UserRole + 3).toDouble();
    session_->seekTo(pos);
    emit statusMessage(QStringLiteral("Naar bladwijzer: %1").arg(item->text()));
}

void ReaderView::onBookmarkDoubleClicked(QListWidgetItem *item)
{
    onBookmarkActivated(item);
}

void ReaderView::createAutomaticBookmark(PlaybackSession::PlaybackEvent event)
{
    if (!loaded_ || !catalog_ || loaded_->book.id.isEmpty() || loaded_->timeline.phrases.isEmpty())
        return;
    if (loadingBook_ || suppressAutoBookmarks_ || session_->book() != loaded_)
        return;
    const PlaybackPosition pos = session_->position();
    if (pos.phraseIndex < 0 || pos.phraseIndex >= loaded_->timeline.phrases.size())
        return;

    // Keep the automatic markers readable: do not add another automatic marker for
    // the exact same position (for example play immediately followed by pause, or
    // pause followed by closing the reader). Manual bookmarks are never deduplicated.
    const auto existing = catalog_->bookmarks(loaded_->book.id);
    for (const Bookmark &bm : existing) {
        if (!bm.isAutomatic() || bm.position.phraseIndex != pos.phraseIndex ||
            bm.position.clipIndex != pos.clipIndex)
            continue;
        if (qAbs(bm.position.offsetSeconds - pos.offsetSeconds) <= 0.05)
            return;
    }

    QString reason;
    QString statusPrefix;
    switch (event) {
    case PlaybackSession::PlaybackEvent::PlayStarted:
        reason = QStringLiteral("Afspelen");
        statusPrefix = QStringLiteral("Afspelen");
        break;
    case PlaybackSession::PlaybackEvent::Paused:
        reason = QStringLiteral("Pauzeren");
        statusPrefix = QStringLiteral("Gepauzeerd");
        break;
    case PlaybackSession::PlaybackEvent::Stopped:
        reason = QStringLiteral("Stoppen");
        statusPrefix = QStringLiteral("Gestopt");
        break;
    case PlaybackSession::PlaybackEvent::SleepTimer:
        reason = QStringLiteral("Slaaptimer");
        statusPrefix = QStringLiteral("Slaaptimer: afspelen gepauzeerd");
        break;
    case PlaybackSession::PlaybackEvent::Finished:
        reason = QStringLiteral("Einde boek");
        statusPrefix = QStringLiteral("Einde van het boek bereikt");
        break;
    }

    const HeadingInfo hi = currentHeading(loaded_->navNodes, pos.phraseIndex);
    const QString place = hi.label.isEmpty() ? QStringLiteral("Passage %1").arg(pos.phraseIndex + 1) : hi.label;
    const double t = globalTimeForPosition(loaded_->timeline.phrases, pos);
    Bookmark bm;
    bm.bookId = loaded_->book.id;
    bm.kind = BookmarkKind::Automatic;
    bm.label = QStringLiteral("%1 — %2 — %3").arg(reason, place, formatClock(t));
    bm.position = pos;
    bm.created = QDateTime::currentDateTimeUtc();
    QString err;
    if (catalog_->addBookmark(bm, &err) < 0) {
        emit statusMessage(QStringLiteral("Automatische bladwijzer kon niet worden opgeslagen: %1").arg(err));
        return;
    }
    refreshBookmarks();
    emit statusMessage(QStringLiteral("%1. Automatische bladwijzer toegevoegd: %2.").arg(statusPrefix, bm.label));
}

void ReaderView::onPlaybackEvent(PlaybackSession::PlaybackEvent event)
{
    createAutomaticBookmark(event);
}

void ReaderView::addBookmark()
{
    if (!loaded_ || !catalog_ || loaded_->book.id.isEmpty())
        return;
    const PlaybackPosition pos = session_->position();
    const HeadingInfo hi = currentHeading(loaded_->navNodes, pos.phraseIndex);
    const QString place = hi.label.isEmpty() ? QStringLiteral("Passage %1").arg(pos.phraseIndex + 1) : hi.label;
    const double t = globalTimeForPosition(loaded_->timeline.phrases, pos);
    Bookmark bm;
    bm.bookId = loaded_->book.id;
    bm.kind = BookmarkKind::Manual;
    bm.label = QStringLiteral("%1 — %2").arg(place, formatClock(t));
    bm.position = pos;
    bm.created = QDateTime::currentDateTimeUtc();
    QString err;
    const qint64 id = catalog_->addBookmark(bm, &err);
    if (id < 0) {
        emit statusMessage(QStringLiteral("Bladwijzer kon niet worden opgeslagen: %1").arg(err));
        return;
    }
    refreshBookmarks(id);
    emit statusMessage(QStringLiteral("Handmatige bladwijzer toegevoegd: %1").arg(bm.label));
}

void ReaderView::removeSelectedBookmark()
{
    if (!catalog_ || !loaded_)
        return;
    QListWidgetItem *item = bookmarkList_->currentItem();
    if (!item)
        return;
    const qint64 id = item->data(Qt::UserRole).toLongLong();
    QString err;
    if (!catalog_->removeBookmark(id, &err)) {
        emit statusMessage(QStringLiteral("Bladwijzer kon niet worden verwijderd: %1").arg(err));
        return;
    }
    refreshBookmarks();
    emit statusMessage(QStringLiteral("Bladwijzer verwijderd."));
}

void ReaderView::saveProgress()
{
    if (!loaded_ || !catalog_ || loaded_->book.id.isEmpty())
        return;
    if (loaded_->timeline.phrases.isEmpty())
        return;
    if (session_->book() != loaded_)
        return;
    const PlaybackPosition pos = session_->position();
    if (pos.phraseIndex < 0 || pos.phraseIndex >= loaded_->timeline.phrases.size())
        return;
    QString err;
    if (!catalog_->saveProgress(loaded_->book.id, pos, &err))
        emit statusMessage(QStringLiteral("Voortgang kon niet worden opgeslagen: %1").arg(err));
}

void ReaderView::onProgressTimer()
{
    if (loaded_ && session_ && session_->state() != PlaybackSession::State::Stopped)
        saveProgress();
}

void ReaderView::refreshBookMetadata()
{
    if (!loaded_ || !catalog_)
        return;
    const auto updated = catalog_->bookById(loaded_->book.id);
    if (!updated.has_value())
        return;
    loaded_->book = *updated;
    updateHeaderText();
    if (loaded_->book.id.isEmpty())
        refreshBookmarks();
}

void ReaderView::openBook(std::shared_ptr<LoadedBook> loaded,
                          const std::optional<PlaybackPosition> &start)
{
    if (!loaded || !loaded->valid)
        return;
    if (loaded_)
        closeBook(true);

    suppressAnnouncements_ = true;
    loadingBook_ = true;
    loaded_ = std::move(loaded);
    session_->setBook(loaded_);
    if (start.has_value()) {
        PlaybackPosition p = *start;
        if (p.phraseIndex < 0 || p.phraseIndex >= loaded_->timeline.phrases.size()) {
            p.phraseIndex = qBound(0, p.phraseIndex, qMax(0, loaded_->timeline.phrases.size() - 1));
        }
        session_->seekTo(p);
    }

    currentDocRel_.clear();
    lastPhraseIndex_ = -1;
    lastHeadingAnnounced_.clear();
    forceScrollNext_ = false;
    programmaticScroll_ = true;
    textBrowser_->clear();
    textBrowser_->setExtraSelections({});
    programmaticScroll_ = false;

    hasTextMode_ = loaded_->textIndex && loaded_->textIndex->documentCount() > 0;
    updateHeaderText();
    navTree_->setNavNodes(loaded_->navNodes);
    updateWarningBanner();
    refreshBookmarks();

    const int pi = session_->position().phraseIndex;
    const Phrase *phrase = (pi >= 0 && pi < loaded_->timeline.phrases.size())
                               ? &loaded_->timeline.phrases.at(pi)
                               : nullptr;
    if (hasTextMode_) {
        contentStack_->setCurrentWidget(textBrowser_);
        if (phrase && phrase->text.has_value() && loaded_->textIndex->document(phrase->text->document)) {
            const PreparedTextDocument *prep = loaded_->textIndex->document(phrase->text->document);
            renderCurrentDocument(prep->relPath);
        } else if (!loaded_->textIndex->documentPaths().isEmpty()) {
            renderCurrentDocument(loaded_->textIndex->documentPaths().first());
        }
    } else {
        contentStack_->setCurrentWidget(audioOnlyPage_);
        if (dtbTypeHasText(loaded_->book.type)) {
            bigMessageLabel_->setText(
                QStringLiteral("De tekst van dit boek kon niet worden geladen. "
                               "Controleer de waarschuwingen hierboven. Alleen audio is beschikbaar."));
        } else {
            bigMessageLabel_->setText(
                QStringLiteral("Dit boek bevat alleen audio. Gebruik de navigatieboom en de bedieningsbalk om te luisteren. "
                               "Er is geen gesynchroniseerde tekst om mee te lezen."));
        }
        textBrowser_->setExtraSelections({});
    }

    followSupported_ = hasTextMode_ && session_->hasPlayableAudio();
    if (!hasTextMode_)
        followEnabled_ = false;
    else if (!session_->hasPlayableAudio())
        followEnabled_ = true;
    else
        followEnabled_ = settings_ ? settings_->followText() : true;
    updateFollowButton();

    if (hasTextMode_ && phrase) {
        updateHighlight(true, true, true);
    }
    if (phrase) {
        const HeadingInfo hi = currentHeading(loaded_->navNodes, pi);
        lastHeadingAnnounced_ = hi.label;
        navTree_->setCurrentPhrase(pi, loaded_->navNodes);
    }

    loadingBook_ = false;
    suppressAnnouncements_ = false;
    transport_->refreshAll();
    progressTimer_->start();
    applyReaderTheme();
    if (hasTextMode_ && phrase && !loaded_->timeline.phrases.isEmpty())
        updateHighlight(true, true, true);
    programmaticScroll_ = true;
    scrollGuard_.restart();
    programmaticScroll_ = false;
    emit statusMessage(QStringLiteral("Boek geopend: %1").arg(loaded_->book.title));
}

void ReaderView::closeBook(bool save)
{
    if (save)
        saveProgress();
    progressTimer_->stop();
    playbackTimer_->stop();
    const bool previousSuppressAuto = suppressAutoBookmarks_;
    if (!save)
        suppressAutoBookmarks_ = true;
    session_->stop();
    suppressAutoBookmarks_ = previousSuppressAuto;
    session_->setBook(nullptr);
    loaded_.reset();
    textBrowser_->clear();
    textBrowser_->setExtraSelections({});
    currentDocRel_.clear();
    hasTextMode_ = false;
    followSupported_ = false;
    followEnabled_ = false;
    lastPhraseIndex_ = -1;
    lastHeadingAnnounced_.clear();
    navTree_->clearTree();
    bookmarkList_->clear();
    addBookmarkButton_->setEnabled(false);
    removeBookmarkButton_->setEnabled(false);
    sideTabs_->setTabText(1, QStringLiteral("Bladwijzers"));
    warningFrame_->hide();
    warningDiagnostics_.clear();
    warningLines_.clear();
    titleLabel_->setText(QStringLiteral("Geen boek geopend"));
    authorLabel_->clear();
    metaLabel_->clear();
    coverSmallLabel_->clear();
    bigCoverLabel_->clear();
    bigMessageLabel_->clear();
    contentStack_->setCurrentWidget(textBrowser_);
    updateFollowButton();
    transport_->refreshAll();
}

QString ReaderView::currentBookId() const
{
    return loaded_ ? loaded_->book.id : QString();
}

bool ReaderView::isSyncedBook() const
{
    if (!loaded_)
        return false;
    for (const Phrase &p : loaded_->timeline.phrases) {
        if (p.hasText() && p.hasAudio())
            return true;
    }
    return false;
}

void ReaderView::increaseSpeed()
{
    if (!session_->isSpeedAvailable()) {
        emit statusMessage(QStringLiteral("Snelheidsregeling is niet beschikbaar in deze FFmpeg-build."));
        return;
    }
    const QList<double> speeds = {0.5, 0.75, 1.0, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0};
    double next = speeds.last();
    for (double s : speeds) {
        if (s > session_->speed() + 1e-6) {
            next = s;
            break;
        }
    }
    session_->setSpeed(next);
    emit statusMessage(QStringLiteral("Snelheid %1×.").arg(next));
}

void ReaderView::decreaseSpeed()
{
    if (!session_->isSpeedAvailable()) {
        emit statusMessage(QStringLiteral("Snelheidsregeling is niet beschikbaar in deze FFmpeg-build."));
        return;
    }
    const QList<double> speeds = {0.5, 0.75, 1.0, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0};
    double prev = speeds.first();
    for (int i = speeds.size() - 1; i >= 0; --i) {
        if (speeds.at(i) < session_->speed() - 1e-6) {
            prev = speeds.at(i);
            break;
        }
    }
    session_->setSpeed(prev);
    emit statusMessage(QStringLiteral("Snelheid %1×.").arg(prev));
}

void ReaderView::jumpTime(int direction)
{
    if (transport_)
        transport_->jumpTime(direction);
}

void ReaderView::toggleMute()
{
    if (!session_)
        return;
    const bool muted = !session_->isMuted();
    session_->setMuted(muted);
    emit statusMessage(muted ? QStringLiteral("Geluid gedempt.") : QStringLiteral("Geluid aan."));
}

} // namespace daisy

#include "ui/reader_view.moc"
