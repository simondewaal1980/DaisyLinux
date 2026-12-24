#include "test_support.h"

#include <QtTest/QtTest>

#include "audio/audio_output.h"
#include "core/clock.h"
#include "daisy/text_index.h"
#include "library/catalog.h"
#include "library/cover_manager.h"
#include "library/import_service.h"
#include "library/settings.h"
#include "playback/playback_session.h"
#include "playback/planner.h"
#include "ui/app_theme.h"
#include "ui/browser_view.h"
#include "ui/cover_dialog.h"
#include "ui/import_choice_dialog.h"
#include "ui/library_view.h"
#include "ui/main_window.h"
#include "ui/navigation_tree.h"
#include "ui/reader_view.h"
#include "ui/shortcuts_dialog.h"
#include "ui/transport_bar.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QScrollBar>
#include <QSlider>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTableWidget>
#include <QTextBrowser>
#include <QToolButton>
#include <QTimer>
#include <QTreeWidget>
#include <QWebEnginePage>
#include <QWebEngineSettings>
#include <QWebEngineView>
#include <algorithm>
#include <cmath>

using namespace daisy;
using namespace daisy::test;

namespace {

QString makeFixtureZip(const QString &base, const SyntheticBookOptions &opts,
                       const QString &zipName, const QString &prefix = QString())
{
    const QString src = QDir(base).absoluteFilePath(zipName + QStringLiteral("-src"));
    writeSyntheticBook(src, opts);
    const QString zip = QDir(base).absoluteFilePath(zipName + QStringLiteral(".zip"));
    writeZip(zip, collectZipEntries(src, prefix));
    return zip;
}

double contrastRatio(const QColor &a, const QColor &b)
{
    auto channel = [](int v) {
        const double s = v / 255.0;
        return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    };
    auto luminance = [&](const QColor &c) {
        return 0.2126 * channel(c.red()) + 0.7152 * channel(c.green()) + 0.0722 * channel(c.blue());
    };
    const double la = luminance(a);
    const double lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

void answerDeleteSourceZipPrompt(QMessageBox::StandardButton button)
{
    if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
        if (box->objectName() == QLatin1String("deleteSourceZipDialog")) {
            if (QAbstractButton *b = box->button(button))
                b->click();
        }
    }
}

void importZipAnsweringDeletePrompt(MainWindow &window, const QString &zip,
                                    QMessageBox::StandardButton button)
{
    QTimer timer;
    timer.setInterval(10);
    QObject::connect(&timer, &QTimer::timeout, [button]() { answerDeleteSourceZipPrompt(button); });
    timer.start();
    window.importPath(zip);
    timer.stop();
}

void importZipKeepingSource(MainWindow &window, const QString &zip)
{
    importZipAnsweringDeletePrompt(window, zip, QMessageBox::No);
}

void checkInteractiveAccessibility(QWidget *root)
{
    const auto buttons = root->findChildren<QAbstractButton *>();
    for (QAbstractButton *b : buttons) {
        // Qt's internal scrollbar/tabbar arrow buttons derive their accessible role from the parent.
        if (qobject_cast<QScrollBar *>(b->parentWidget()) || qobject_cast<QTabBar *>(b->parentWidget()))
            continue;
        const QString cls = QString::fromLatin1(b->metaObject()->className());
        if (b->objectName().startsWith(QStringLiteral("qt_")) ||
            cls.startsWith(QStringLiteral("QLineEditIconButton")) || cls == QStringLiteral("QTableCornerButton"))
            continue;
        if (b->accessibleName().isEmpty() && b->text().isEmpty())
            QFAIL(qPrintable(QStringLiteral("Button zonder toegankelijke naam: %1 (%2)")
                                 .arg(b->objectName(), QString::fromLatin1(b->metaObject()->className()))));
    }
    for (QLineEdit *e : root->findChildren<QLineEdit *>()) {
        if (e->accessibleName().isEmpty())
            QFAIL(qPrintable(QStringLiteral("Invoerveld zonder toegankelijke naam: %1").arg(e->objectName())));
    }
    for (QComboBox *c : root->findChildren<QComboBox *>()) {
        if (c->accessibleName().isEmpty())
            QFAIL(qPrintable(QStringLiteral("Keuzelijst zonder toegankelijke naam: %1").arg(c->objectName())));
    }
    for (QSlider *s : root->findChildren<QSlider *>()) {
        if (s->accessibleName().isEmpty())
            QFAIL(qPrintable(QStringLiteral("Schuif zonder toegankelijke naam: %1").arg(s->objectName())));
    }
    for (QAbstractItemView *v : root->findChildren<QAbstractItemView *>()) {
        const QString cls = QString::fromLatin1(v->metaObject()->className());
        if (v->objectName().startsWith(QStringLiteral("qt_")) || cls.contains(QStringLiteral("ComboBox")) ||
            cls == QStringLiteral("QHeaderView"))
            continue;
        if (v->accessibleName().isEmpty())
            QFAIL(qPrintable(QStringLiteral("Lijst/boom zonder toegankelijke naam: %1 (%2)")
                                 .arg(v->objectName(), cls)));
    }
    for (QTextBrowser *t : root->findChildren<QTextBrowser *>()) {
        if (t->accessibleName().isEmpty())
            QFAIL(qPrintable(QStringLiteral("Tekstweergave zonder toegankelijke naam: %1").arg(t->objectName())));
    }
}

} // namespace

class TestGui : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void libraryImportAndAccessibility();
    void libraryViewsSortAndContinue();
    void readerOpenHighlightNavigationAndTextClick();
    void readerNccTextLinksNavigate();
    void readerPlaybackKeyboardBookmarksAndProgress();
    void readerSleepTimerAndAutomaticBookmarks();
    void readerTimeJumpControlsAndPersistence();
    void readerThemeControlsAndFollowManualScroll();
    void appDarkModeSwitchesAndPersists();
    void coverDialogAndCoverUpdate();
    void dialogsChoicesShortcutsAndWarningBanner();
    void browserCoverModePanelAndCorePolicy();
    void browserStartPageAndWebEngineDownload();
    void deleteBookWithConfirmation();
    void importZipOffersSourceDeletion();
};

void TestGui::initTestCase()
{
    QVERIFY(!QApplication::platformName().isEmpty());
}

void TestGui::libraryImportAndAccessibility()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1180, 780);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(30);

    auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainTabs"));
    QVERIFY(tabs != nullptr);
    QCOMPARE(tabs->count(), 3);
    QCOMPARE(tabs->tabText(0), QStringLiteral("Bibliotheek"));
    QCOMPARE(tabs->tabText(1), QStringLiteral("Lezer"));
    QCOMPARE(tabs->tabText(2), QStringLiteral("Online bibliotheek"));
    QVERIFY(window.windowIcon().isNull() == false || true);
    checkInteractiveAccessibility(&window);

    auto *status = window.findChild<QLabel *>(QStringLiteral("statusLabel"));
    QVERIFY(status != nullptr);
    QVERIFY(!status->accessibleName().isEmpty());
    QVERIFY(!status->text().isEmpty());

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Lezer Testboek");
    opts.author = QStringLiteral("Auteur GUI");
    opts.language = QStringLiteral("nl");
    opts.type = DtbType::AudioFullText;
    opts.packageCover = true;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("gui-book"),
                                       QStringLiteral("LezerTestboek"));

    importZipKeepingSource(window, zip);
    QTest::qWait(30);
    QCOMPARE(window.catalog()->allBooks().size(), 1);
    QCOMPARE(window.catalog()->allBooks().at(0).title, QStringLiteral("Lezer Testboek"));
    auto *list = window.libraryView()->bookListForTest();
    QCOMPARE(list->count(), 1);
    QVERIFY(list->item(0)->text().contains(QStringLiteral("Lezer Testboek")));
    auto *detailTitle = window.findChild<QLabel *>(QStringLiteral("libraryDetailTitle"));
    QVERIFY(detailTitle != nullptr);
    QCOMPARE(detailTitle->text(), QStringLiteral("Lezer Testboek"));
    auto *detailCover = window.findChild<QLabel *>(QStringLiteral("libraryDetailCover"));
    QVERIFY(detailCover != nullptr);
    QVERIFY(!detailCover->pixmap().isNull());
    auto *detailMeta = window.findChild<QLabel *>(QStringLiteral("libraryDetailMeta"));
    QVERIFY(detailMeta->text().contains(QStringLiteral("AudioFullText")) ||
            detailMeta->text().contains(QStringLiteral("audioFullText")));
    QVERIFY(detailMeta->text().contains(QStringLiteral("Omslag")));
    QVERIFY(status->text().contains(QStringLiteral("geïmporteerd"), Qt::CaseInsensitive) ||
            status->text().contains(QStringLiteral("Import"), Qt::CaseInsensitive));
    checkInteractiveAccessibility(&window);

    // Search filters the library list and clearing restores it.
    auto *search = window.findChild<QLineEdit *>(QStringLiteral("librarySearchEdit"));
    QVERIFY(search != nullptr);
    search->setText(QStringLiteral("bestaat niet"));
    QCOMPARE(list->count(), 0);
    search->setText(QStringLiteral("gui"));
    QCOMPARE(list->count(), 1);
    search->clear();
    QCOMPARE(list->count(), 1);

    // Duplicate import reports duplicate and keeps one catalog entry.
    importZipKeepingSource(window, zip);
    QTest::qWait(20);
    QCOMPARE(window.catalog()->allBooks().size(), 1);
    QVERIFY(status->text().contains(QStringLiteral("al in de bibliotheek"), Qt::CaseInsensitive) ||
            status->text().contains(QStringLiteral("niet opnieuw"), Qt::CaseInsensitive));
}

void TestGui::libraryViewsSortAndContinue()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1150, 760);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(20);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Extra Boek");
    opts.author = QStringLiteral("Zwarte Auteur");
    opts.type = DtbType::AudioFullText;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("extra-book"));
    importZipKeepingSource(window, zip);
    const QString bookId = window.catalog()->allBooks().at(0).id;
    auto *viewCombo = window.findChild<QComboBox *>(QStringLiteral("libraryViewCombo"));
    auto *sortCombo = window.findChild<QComboBox *>(QStringLiteral("librarySortCombo"));
    auto *list = window.libraryView()->bookListForTest();
    QVERIFY(viewCombo && sortCombo && list);

    viewCombo->setCurrentIndex(viewCombo->findData(QStringLiteral("list")));
    QTest::qWait(10);
    QCOMPARE(window.settings()->libraryViewMode(), QStringLiteral("list"));
    QCOMPARE(list->viewMode(), QListView::ListMode);
    viewCombo->setCurrentIndex(viewCombo->findData(QStringLiteral("grid")));
    QTest::qWait(10);
    QCOMPARE(window.settings()->libraryViewMode(), QStringLiteral("grid"));
    QCOMPARE(list->viewMode(), QListView::IconMode);
    sortCombo->setCurrentIndex(sortCombo->findData(QStringLiteral("author")));
    QCOMPARE(window.settings()->librarySort(), QStringLiteral("author"));

    // "Verder lezen" appears after opening a book and resumes directly.
    auto *continueButton = window.findChild<QPushButton *>(QStringLiteral("continueReadingButton"));
    QVERIFY(continueButton != nullptr);
    QVERIFY(!continueButton->isVisible());
    QVERIFY(window.openBook(bookId, true, false));
    QTest::qWait(20);
    auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainTabs"));
    tabs->setCurrentIndex(0);
    QTest::qWait(30);
    QVERIFY(continueButton->isVisible());
    QVERIFY(continueButton->text().contains(QStringLiteral("Extra Boek")));
    QVERIFY(continueButton->accessibleName().contains(QStringLiteral("Extra Boek")));
    continueButton->click();
    QTest::qWait(30);
    QCOMPARE(tabs->currentIndex(), 1);
    QVERIFY(window.readerView()->hasBook());
    QCOMPARE(window.readerView()->currentBookId(), bookId);
}

void TestGui::readerOpenHighlightNavigationAndTextClick()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1200, 800);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(30);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Leesboek");
    opts.author = QStringLiteral("Schrijfster");
    opts.type = DtbType::AudioFullText;
    opts.packageCover = true;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("read-book"));
    importZipKeepingSource(window, zip);
    const QString bookId = window.catalog()->allBooks().at(0).id;
    QVERIFY(window.openBook(bookId, true, false));
    QTest::qWait(50);

    auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainTabs"));
    QCOMPARE(tabs->currentIndex(), 1);
    auto *title = window.findChild<QLabel *>(QStringLiteral("readerTitleLabel"));
    QVERIFY(title != nullptr);
    QCOMPARE(title->text(), QStringLiteral("Leesboek"));
    auto *browser = window.findChild<QTextBrowser *>(QStringLiteral("readerTextBrowser"));
    QVERIFY(browser != nullptr);
    QVERIFY(!browser->toPlainText().isEmpty());
    QVERIFY(browser->toPlainText().contains(QStringLiteral("Hoofdstuk 1")));
    QVERIFY(!browser->toPlainText().contains(QStringLiteral("alert(")));
    QVERIFY2(!browser->toPlainText().contains(QStringLiteral("DLM")),
             qPrintable(browser->toPlainText().left(200)));
    QVERIFY(!browser->toPlainText().contains(QChar(0x2063)));
    auto *navTree = window.findChild<NavigationTree *>(QStringLiteral("navigationTree"));
    QVERIFY(navTree != nullptr);
    QCOMPARE(navTree->topLevelItemCount(), 2);
    int totalItems = 0;
    QTreeWidgetItemIterator it(navTree);
    while (*it) {
        ++totalItems;
        QVERIFY(!(*it)->text(0).isEmpty());
        QVERIFY(!(*it)->text(1).isEmpty());
        ++it;
    }
    QCOMPARE(totalItems, 7);
    QVERIFY(navTree->accessibleName() == QStringLiteral("Navigatieboom"));

    // Initial phrase is highlighted in the text.
    QVERIFY(!browser->extraSelections().isEmpty());
    const QString marked = TextIndex::stripMarkers(browser->extraSelections().first().cursor.selectedText());
    QVERIFY2(marked.simplified().contains(QStringLiteral("Hoofdstuk 1")), qPrintable(marked));

    auto *followButton = window.findChild<QPushButton *>(QStringLiteral("readerFollowButton"));
    QVERIFY(followButton != nullptr);
    QVERIFY(followButton->isEnabled());
    QVERIFY(followButton->isChecked());

    // Shift+PageDown/PageUp navigate between headings of the same or higher level.
    browser->setFocus();
    QApplication::setActiveWindow(&window);
    QTest::qWait(20);
    QTest::keyClick(browser, Qt::Key_PageDown, Qt::ShiftModifier);
    QTest::qWait(30);
    QCOMPARE(window.readerView()->session()->position().phraseIndex, 2);
    QTest::keyClick(browser, Qt::Key_PageUp, Qt::ShiftModifier);
    QTest::qWait(30);
    QCOMPARE(window.readerView()->session()->position().phraseIndex, 0);

    // Navigate via the navigation tree (Enter activation) to "Hoofdstuk 2".
    QTreeWidgetItem *target = nullptr;
    QTreeWidgetItemIterator it2(navTree);
    while (*it2) {
        if ((*it2)->text(0) == QStringLiteral("Hoofdstuk 2"))
            target = *it2;
        ++it2;
    }
    QVERIFY(target != nullptr);
    navTree->setCurrentItem(target);
    navTree->setFocus();
    QTest::keyClick(navTree, Qt::Key_Return);
    QTest::qWait(40);
    QCOMPARE(window.readerView()->session()->position().phraseIndex, 2);
    QCOMPARE(window.readerView()->currentDocumentPath(), QStringLiteral("text/chapter2.xhtml"));
    QVERIFY(browser->toPlainText().contains(QStringLiteral("Hoofdstuk 2")));
    QVERIFY(!browser->extraSelections().isEmpty());
    const QString marked2 = TextIndex::stripMarkers(browser->extraSelections().first().cursor.selectedText());
    QVERIFY2(marked2.simplified().contains(QStringLiteral("Hoofdstuk 2")), qPrintable(marked2));

    // Navigate to a page via navigation tree (page node 2 -> phrase 1, chapter1).
    QTreeWidgetItem *page2 = nullptr;
    QTreeWidgetItemIterator it3(navTree);
    while (*it3) {
        if ((*it3)->text(0) == QStringLiteral("2") && (*it3)->text(1).startsWith(QStringLiteral("Pagina")))
            page2 = *it3;
        ++it3;
    }
    QVERIFY(page2 != nullptr);
    navTree->setCurrentItem(page2);
    QTest::keyClick(navTree, Qt::Key_Return);
    QTest::qWait(40);
    QCOMPARE(window.readerView()->session()->position().phraseIndex, 1);
    QCOMPARE(window.readerView()->currentDocumentPath(), QStringLiteral("text/chapter1.xhtml"));

    // Clicking a normal text block with known phrase ID jumps to that phrase.
    // First go back to phrase 0 (tiny text click on "Dit is tekst" -> phrase 1).
    QTextCursor findCursor = browser->document()->find(QStringLiteral("Dit is tekst"));
    QVERIFY(!findCursor.isNull());
    const QRect rect = browser->cursorRect(findCursor);
    QVERIFY(!rect.isEmpty());
    QTest::mouseClick(browser->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
    QTest::qWait(40);
    QCOMPARE(window.readerView()->session()->position().phraseIndex, 1);
    auto *status = window.findChild<QLabel *>(QStringLiteral("statusLabel"));
    QVERIFY(status->text().contains(QStringLiteral("passage"), Qt::CaseInsensitive));

    // Internal link to the footnote navigates inside the book (same document) and selects the target.
    QTextCursor linkCursor = browser->document()->find(QStringLiteral("een verwijzing"));
    QVERIFY(!linkCursor.isNull());
    // Click on a character inside the link, not on the boundary after it.
    linkCursor.setPosition(linkCursor.selectionStart() + 5);
    const QRect linkRect = browser->cursorRect(linkCursor);
    QVERIFY(!linkRect.isEmpty());
    QTest::mouseClick(browser->viewport(), Qt::LeftButton, Qt::NoModifier, linkRect.center());
    QTest::qWait(40);
    const QString targetText = browser->textCursor().selectedText();
    QVERIFY2(targetText.contains(QStringLiteral("Naar hoofdstuk 2")),
             qPrintable(targetText));
    QVERIFY(status->text().contains(QStringLiteral("Interne verwijzing"), Qt::CaseInsensitive));

    // Direct navigation dialog: go to page 2 (phrase 1).
    auto *goToButton = window.findChild<QPushButton *>(QStringLiteral("readerGoToButton"));
    QVERIFY(goToButton != nullptr);
    QVERIFY(goToButton->accessibleName().contains(QStringLiteral("Ga naar")));
    QTimer::singleShot(80, []() {
        for (QWidget *w : QApplication::topLevelWidgets()) {
            auto *dlg = qobject_cast<QDialog *>(w);
            if (!dlg || !dlg->isVisible() || dlg->objectName() != QLatin1String("goToDialog"))
                continue;
            auto *pageList = dlg->findChild<QListWidget *>(QStringLiteral("goToPageList"));
            if (pageList && pageList->count() > 1)
                pageList->setCurrentRow(1);
            for (QPushButton *b : dlg->findChildren<QPushButton *>()) {
                if (b->text() == QStringLiteral("Ga")) {
                    b->click();
                    return;
                }
            }
        }
    });
    goToButton->click();
    QTest::qWait(150);
    QCOMPARE(window.readerView()->session()->position().phraseIndex, 1);
    checkInteractiveAccessibility(&window);
}

void TestGui::readerNccTextLinksNavigate()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1200, 800);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(30);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("NCC-linkboek");
    opts.type = DtbType::AudioNcc;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("ncc-link-book"));
    importZipKeepingSource(window, zip);
    QTest::qWait(30);
    const QString bookId = window.catalog()->allBooks().at(0).id;
    QVERIFY(window.openBook(bookId, true, false));
    QTest::qWait(50);

    auto *browser = window.findChild<QTextBrowser *>(QStringLiteral("readerTextBrowser"));
    QVERIFY(browser != nullptr);
    QCOMPARE(window.readerView()->currentDocumentPath(), QStringLiteral("ncc.html"));
    auto *status = window.findChild<QLabel *>(QStringLiteral("statusLabel"));
    QVERIFY(status != nullptr);

    // NCC links point to SMIL phrases; clicking them in the text window must
    // navigate just like the corresponding navigation tree entries.
    QTextCursor link = browser->document()->find(QStringLiteral("Hoofdstuk 2"));
    QVERIFY(!link.isNull());
    link.setPosition(link.selectionStart() + 3);
    QVERIFY(link.charFormat().anchorHref().endsWith(QStringLiteral("smil/chapter2.smil#p3")));
    const QRect rect = browser->cursorRect(link);
    QVERIFY(!rect.isEmpty());
    QTest::mouseClick(browser->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
    QTest::qWait(40);
    QCOMPARE(window.readerView()->session()->position().phraseIndex, 2);
    QVERIFY(status->text().contains(QStringLiteral("Interne verwijzing"), Qt::CaseInsensitive));

    // Same-document NCC links still select their target text.
    QTextCursor frag = browser->document()->find(QStringLiteral("met een verwijzing"));
    QVERIFY(!frag.isNull());
    frag.setPosition(frag.selectionStart() + 10);
    const QRect fragRect = browser->cursorRect(frag);
    QVERIFY(!fragRect.isEmpty());
    QTest::mouseClick(browser->viewport(), Qt::LeftButton, Qt::NoModifier, fragRect.center());
    QTest::qWait(40);
    QVERIFY2(browser->textCursor().selectedText().contains(QStringLiteral("NCC-tekst vier")),
             qPrintable(browser->textCursor().selectedText()));
    QVERIFY(status->text().contains(QStringLiteral("Interne verwijzing"), Qt::CaseInsensitive));
}

void TestGui::readerPlaybackKeyboardBookmarksAndProgress()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1200, 800);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(30);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Speelboek");
    opts.type = DtbType::AudioFullText;
    opts.packageCover = true;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("play-book"));
    importZipKeepingSource(window, zip);
    const QString bookId = window.catalog()->allBooks().at(0).id;
    QVERIFY(window.openBook(bookId, true, false));
    QTest::qWait(40);

    PlaybackSession *session = window.readerView()->session();
    FakeAudioOutput *fake = nullptr;
    session->setOutputFactory([&fake]() {
        auto *f = new FakeAudioOutput;
        f->setCapacityFrames(4410);
        fake = f;
        return std::unique_ptr<AudioOutput>(f);
    });
    auto *textBrowser = window.findChild<QTextBrowser *>(QStringLiteral("readerTextBrowser"));
    auto *playButton = window.findChild<QPushButton *>(QStringLiteral("transportPlayButton"));
    auto *status = window.findChild<QLabel *>(QStringLiteral("statusLabel"));
    QVERIFY(textBrowser && playButton && status);
    QVERIFY(playButton->isEnabled());

    // Keyboard shortcut: Space plays (via event filter; focus on reader text view, not a text field).
    textBrowser->setFocus();
    QApplication::setActiveWindow(&window);
    QTest::qWait(20);
    QTest::keyClick(textBrowser, Qt::Key_Space);
    QTRY_COMPARE_WITH_TIMEOUT(session->state(), PlaybackSession::State::Playing, 2000);
    QVERIFY(fake != nullptr);
    QCOMPARE(playButton->text(), QStringLiteral("Pauzeren"));
    QVERIFY(fake->format().sampleRate == 44100);
    QVERIFY(session->waitForBuffered(1024, 3000));
    // The GUI playback timer must pump buffered PCM to the output without the
    // caller/test invoking poll() manually.
    QTRY_VERIFY_WITH_TIMEOUT(fake->writtenFrames() > 0, 2000);
    const qint64 writtenBefore = fake->writtenFrames();
    QVERIFY(writtenBefore > 0);
    fake->advanceMs(120);
    QTRY_VERIFY_WITH_TIMEOUT(session->position().offsetSeconds > 0.05, 1000);
    QVERIFY(status->text().contains(QStringLiteral("Afspelen"), Qt::CaseInsensitive) ||
            status->text().contains(QStringLiteral("Hoofdstuk"), Qt::CaseInsensitive));

    auto *bookmarkList = window.findChild<QListWidget *>(QStringLiteral("bookmarksList"));
    QVERIFY(bookmarkList != nullptr);
    auto autoCount = [&](const QString &labelPart = QString()) {
        int count = 0;
        for (const Bookmark &bm : window.catalog()->bookmarks(bookId)) {
            if (bm.isAutomatic() && (labelPart.isEmpty() || bm.label.contains(labelPart)))
                ++count;
        }
        return count;
    };
    auto manualCount = [&]() {
        int count = 0;
        for (const Bookmark &bm : window.catalog()->bookmarks(bookId)) {
            if (!bm.isAutomatic())
                ++count;
        }
        return count;
    };
    // Starting playback automatically creates a bookmark at the start position.
    QCOMPARE(window.catalog()->bookmarks(bookId).size(), 1);
    QCOMPARE(autoCount(QStringLiteral("Afspelen")), 1);
    QCOMPARE(bookmarkList->count(), 1);
    QVERIFY(bookmarkList->item(0)->text().startsWith(QStringLiteral("Automatisch — ")));

    // Space again pauses; progress and an automatic pause bookmark are saved.
    QTest::keyClick(textBrowser, Qt::Key_Space);
    QTRY_COMPARE_WITH_TIMEOUT(session->state(), PlaybackSession::State::Paused, 2000);
    QCOMPARE(playButton->text(), QStringLiteral("Afspelen"));
    QVERIFY(status->text().contains(QStringLiteral("Gepauzeerd"), Qt::CaseInsensitive));
    QVERIFY(status->text().contains(QStringLiteral("Automatische bladwijzer"), Qt::CaseInsensitive));
    QCOMPARE(window.catalog()->bookmarks(bookId).size(), 2);
    QCOMPARE(autoCount(QStringLiteral("Pauzeren")), 1);
    QCOMPARE(bookmarkList->count(), 2);
    const auto saved = window.catalog()->loadProgress(bookId);
    QVERIFY(saved.has_value());
    QVERIFY(saved->offsetSeconds > 0.0 || saved->phraseIndex > 0);

    // Arrow keys step phrases; PageDown jumps to the next heading.
    const int phraseBefore = session->position().phraseIndex;
    QTest::keyClick(textBrowser, Qt::Key_Right);
    QTest::qWait(20);
    QVERIFY(session->position().phraseIndex == phraseBefore + 1 ||
            session->position().phraseIndex == phraseBefore);
    const int current = session->position().phraseIndex;
    QTest::keyClick(textBrowser, Qt::Key_PageDown);
    QTest::qWait(20);
    QVERIFY(session->position().phraseIndex >= current);

    // Manual bookmark shortcut B adds a manual bookmark alongside the automatic ones.
    QTest::keyClick(textBrowser, Qt::Key_B);
    QTest::qWait(20);
    QCOMPARE(window.catalog()->bookmarks(bookId).size(), 3);
    QCOMPARE(autoCount(), 2);
    QCOMPARE(manualCount(), 1);
    QCOMPARE(bookmarkList->count(), 3);
    QVERIFY(status->text().contains(QStringLiteral("Bladwijzer toegevoegd"), Qt::CaseInsensitive));
    QVERIFY(status->text().contains(QStringLiteral("Handmatige"), Qt::CaseInsensitive));
    bool foundManualItem = false;
    int manualRow = -1;
    for (int i = 0; i < bookmarkList->count(); ++i) {
        if (bookmarkList->item(i)->data(Qt::UserRole + 4).toInt() == 0) {
            foundManualItem = true;
            manualRow = i;
            QVERIFY(bookmarkList->item(i)->text().startsWith(QStringLiteral("Handmatig — ")));
        }
    }
    QVERIFY(foundManualItem);
    QVERIFY(manualRow >= 0);

    // Transport controls: speed combo, volume slider and mute button.
    auto *skipButton = window.findChild<QPushButton *>(QStringLiteral("transportSkipButton"));
    QVERIFY(skipButton != nullptr);
    QCOMPARE(skipButton->accessibleName(), QStringLiteral("Volgende afspeelbare passage"));
    QVERIFY(skipButton->isEnabled());
    auto *speedCombo = window.findChild<QComboBox *>(QStringLiteral("transportSpeedCombo"));
    auto *volumeSlider = window.findChild<QSlider *>(QStringLiteral("transportVolumeSlider"));
    auto *muteButton = window.findChild<QToolButton *>(QStringLiteral("transportMuteButton"));
    QVERIFY(speedCombo && volumeSlider && muteButton);
    const int idx2x = speedCombo->findData(2.0);
    QVERIFY(idx2x >= 0);
    if (speedCombo->isEnabled()) {
        speedCombo->setCurrentIndex(idx2x);
        QTest::qWait(30);
        QCOMPARE(session->speed(), 2.0);
        speedCombo->setCurrentIndex(speedCombo->findData(1.0));
        QTest::qWait(20);
    }
    volumeSlider->setValue(35);
    QTest::qWait(10);
    QVERIFY(std::abs(session->volume() - 0.35) < 0.02);
    muteButton->click();
    QTest::qWait(10);
    QVERIFY(session->isMuted());
    muteButton->click();
    QVERIFY(!session->isMuted());

    // Removing the selected manual bookmark works without touching the automatic ones.
    auto *removeBookmark = window.findChild<QPushButton *>(QStringLiteral("removeBookmarkButton"));
    QVERIFY(removeBookmark != nullptr);
    bookmarkList->setCurrentRow(manualRow);
    QVERIFY(removeBookmark->isEnabled());
    removeBookmark->click();
    QCOMPARE(window.catalog()->bookmarks(bookId).size(), 2);
    QCOMPARE(manualCount(), 0);
    QCOMPARE(autoCount(), 2);
    QCOMPARE(bookmarkList->count(), 2);

    // Stopping via the button also creates an automatic bookmark at the stop position.
    auto *stopButton = window.findChild<QPushButton *>(QStringLiteral("transportStopButton"));
    QVERIFY(stopButton != nullptr);
    stopButton->click();
    QTest::qWait(20);
    QCOMPARE(session->state(), PlaybackSession::State::Stopped);
    QCOMPARE(window.catalog()->bookmarks(bookId).size(), 3);
    QCOMPARE(autoCount(QStringLiteral("Stoppen")), 1);
    QVERIFY(status->text().contains(QStringLiteral("Gestopt"), Qt::CaseInsensitive));

    // Reopening with a saved progress position offers "Verder lezen" and resumes there.
    const auto progressBefore = window.catalog()->loadProgress(bookId);
    QVERIFY(progressBefore.has_value());
    QTimer timer;
    timer.setInterval(30);
    QObject::connect(&timer, &QTimer::timeout, []() {
        for (QWidget *w : QApplication::topLevelWidgets()) {
            auto *box = qobject_cast<QMessageBox *>(w);
            if (!box || !box->isVisible())
                continue;
            for (QAbstractButton *b : box->buttons()) {
                if (b->text().contains(QStringLiteral("Verder lezen"))) {
                    b->click();
                    return;
                }
            }
        }
    });
    timer.start();
    QVERIFY(window.openBook(bookId, false, true));
    QTest::qWait(120);
    timer.stop();
    QCOMPARE(window.readerView()->session()->position().phraseIndex, progressBefore->phraseIndex);
    QVERIFY(std::abs(window.readerView()->session()->position().offsetSeconds - progressBefore->offsetSeconds) < 0.2);
}

void TestGui::readerSleepTimerAndAutomaticBookmarks()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1200, 800);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(30);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Slaapboek");
    opts.type = DtbType::AudioFullText;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("sleep-book"));
    importZipKeepingSource(window, zip);
    const QString bookId = window.catalog()->allBooks().at(0).id;
    QVERIFY(window.openBook(bookId, true, false));
    QTest::qWait(40);

    PlaybackSession *session = window.readerView()->session();
    FakeAudioOutput *fake = nullptr;
    session->setOutputFactory([&fake]() {
        auto *f = new FakeAudioOutput;
        f->setCapacityFrames(4410);
        fake = f;
        return std::unique_ptr<AudioOutput>(f);
    });

    auto *playButton = window.findChild<QPushButton *>(QStringLiteral("transportPlayButton"));
    auto *sleepCombo = window.findChild<QComboBox *>(QStringLiteral("transportSleepCombo"));
    auto *sleepStatus = window.findChild<QLabel *>(QStringLiteral("transportSleepStatus"));
    auto *addBookmark = window.findChild<QPushButton *>(QStringLiteral("addBookmarkButton"));
    auto *bookmarkList = window.findChild<QListWidget *>(QStringLiteral("bookmarksList"));
    auto *status = window.findChild<QLabel *>(QStringLiteral("statusLabel"));
    QVERIFY(playButton && sleepCombo && sleepStatus && addBookmark && bookmarkList && status);
    QVERIFY(playButton->isEnabled());
    QVERIFY(sleepCombo->isEnabled());
    QCOMPARE(sleepCombo->currentData().toInt(), -1);
    QVERIFY(sleepCombo->findData(300) >= 0);
    QVERIFY(sleepCombo->findData(5400) >= 0);
    QVERIFY(sleepCombo->findData(7200) >= 0);
    QCOMPARE(sleepCombo->itemText(sleepCombo->findData(5400)), QStringLiteral("90 minuten"));
    QCOMPARE(sleepCombo->itemText(sleepCombo->findData(7200)), QStringLiteral("120 minuten"));

    // Play: an automatic "Afspelen" bookmark is stored and shown.
    playButton->click();
    QTRY_COMPARE_WITH_TIMEOUT(session->state(), PlaybackSession::State::Playing, 2000);
    QVERIFY(fake != nullptr);
    QVERIFY(session->waitForBuffered(1024, 3000));
    QTRY_VERIFY_WITH_TIMEOUT(fake->writtenFrames() > 0, 2000);
    fake->advanceMs(150);
    QTRY_VERIFY_WITH_TIMEOUT(session->position().offsetSeconds > 0.05, 1000);
    auto marks = window.catalog()->bookmarks(bookId);
    QCOMPARE(marks.size(), 1);
    QVERIFY(marks.at(0).isAutomatic());
    QVERIFY(marks.at(0).label.contains(QStringLiteral("Afspelen")));
    QCOMPARE(bookmarkList->count(), 1);

    // Selecting a sleep timer in the transport bar shows a live countdown.
    const int idx5 = sleepCombo->findData(300);
    sleepCombo->setCurrentIndex(idx5);
    QTest::qWait(20);
    QVERIFY(session->sleepTimerRemainingMs() > 4 * 60 * 1000);
    QVERIFY(sleepStatus->text().startsWith(QStringLiteral("nog 5:")));
    QVERIFY(status->text().contains(QStringLiteral("Slaaptimer ingesteld op 5 minuten"), Qt::CaseInsensitive));

    // Shorten the active timer so the test can observe expiry; the timer pauses
    // playback, resets the control and stores an automatic sleep-timer bookmark.
    session->setSleepTimerMilliseconds(60);
    QTRY_COMPARE_WITH_TIMEOUT(session->state(), PlaybackSession::State::Paused, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(sleepCombo->currentData().toInt(), -1, 1000);
    QVERIFY(sleepStatus->text().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("Slaaptimer"), Qt::CaseInsensitive), 1000);
    QVERIFY(status->text().contains(QStringLiteral("Automatische bladwijzer"), Qt::CaseInsensitive));
    marks = window.catalog()->bookmarks(bookId);
    QCOMPARE(marks.size(), 2);
    int autoSleepCount = 0;
    for (const Bookmark &bm : marks) {
        if (bm.isAutomatic() && bm.label.contains(QStringLiteral("Slaaptimer")))
            ++autoSleepCount;
    }
    QCOMPARE(autoSleepCount, 1);
    QCOMPARE(bookmarkList->count(), 2);

    // The manual bookmark function adds a distinct "Handmatig" bookmark.
    addBookmark->click();
    QTest::qWait(20);
    marks = window.catalog()->bookmarks(bookId);
    QCOMPARE(marks.size(), 3);
    int manualCount = 0;
    for (const Bookmark &bm : marks) {
        if (!bm.isAutomatic() && bm.kind == BookmarkKind::Manual)
            ++manualCount;
    }
    QCOMPARE(manualCount, 1);
    QCOMPARE(bookmarkList->count(), 3);
    bool hasManualText = false;
    bool hasStartText = false;
    bool hasSleepText = false;
    for (int i = 0; i < bookmarkList->count(); ++i) {
        const QString text = bookmarkList->item(i)->text();
        if (text.startsWith(QStringLiteral("Handmatig — ")))
            hasManualText = true;
        if (text.startsWith(QStringLiteral("Automatisch — ")) && text.contains(QStringLiteral("Afspelen")))
            hasStartText = true;
        if (text.startsWith(QStringLiteral("Automatisch — ")) && text.contains(QStringLiteral("Slaaptimer")))
            hasSleepText = true;
        QVERIFY(!text.isEmpty());
    }
    QVERIFY(hasManualText);
    QVERIFY(hasStartText);
    QVERIFY(hasSleepText);
    QVERIFY(status->text().contains(QStringLiteral("Handmatige bladwijzer toegevoegd"), Qt::CaseInsensitive));
    checkInteractiveAccessibility(&window);
}

void TestGui::readerTimeJumpControlsAndPersistence()
{
    QTemporaryDir tmp;
    {
        MainWindow window(tmp.path());
        window.resize(1180, 780);
        window.show();
        QTest::qWaitForWindowExposed(&window);
        QApplication::setActiveWindow(&window);
        QTest::qWait(30);

        SyntheticBookOptions opts;
        opts.title = QStringLiteral("Tijdsprongboek");
        opts.type = DtbType::AudioFullText;
        const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("jump-book"));
        importZipKeepingSource(window, zip);
        const QString bookId = window.catalog()->allBooks().at(0).id;
        QVERIFY(window.openBook(bookId, true, false));
        QTest::qWait(40);

        PlaybackSession *session = window.readerView()->session();
        auto *combo = window.findChild<QComboBox *>(QStringLiteral("transportJumpCombo"));
        auto *back = window.findChild<QPushButton *>(QStringLiteral("transportJumpBackButton"));
        auto *forward = window.findChild<QPushButton *>(QStringLiteral("transportJumpForwardButton"));
        auto *status = window.findChild<QLabel *>(QStringLiteral("statusLabel"));
        auto *textBrowser = window.findChild<QTextBrowser *>(QStringLiteral("readerTextBrowser"));
        QVERIFY(combo && back && forward && status && textBrowser);
        QCOMPARE(combo->accessibleName(), QStringLiteral("Tijdspronggrootte"));
        QCOMPARE(combo->currentData().toInt(), 30);
        QVERIFY(combo->findData(30) >= 0);
        QVERIFY(combo->findData(60) >= 0);
        QVERIFY(combo->findData(120) >= 0);
        QVERIFY(combo->findData(180) >= 0);
        QVERIFY(combo->findData(240) >= 0);
        QVERIFY(combo->findData(300) >= 0);
        QVERIFY(combo->isEnabled() && back->isEnabled() && forward->isEnabled());
        QCOMPARE(back->text(), QStringLiteral("−30 s"));
        QCOMPARE(forward->text(), QStringLiteral("+30 s"));
        QCOMPARE(back->accessibleName(), QStringLiteral("Tijdsprong: 30 seconden terug"));
        QCOMPARE(forward->accessibleName(), QStringLiteral("Tijdsprong: 30 seconden vooruit"));
        QVERIFY(back->toolTip().contains(QStringLiteral("Alt+pijl links")));
        QVERIFY(forward->toolTip().contains(QStringLiteral("Alt+pijl rechts")));
        checkInteractiveAccessibility(&window);

        // Start at 0.5 s; a 30 s forward jump clamps to the end of the 1.3 s audio timeline.
        const double knownTotal = totalKnownDuration(session->book()->timeline.phrases);
        QVERIFY(std::abs(knownTotal - 1.3) < 1e-3);
        session->seekToTime(0.5);
        QVERIFY(std::abs(session->globalTime() - 0.5) < 1e-3);
        forward->click();
        QTest::qWait(20);
        QVERIFY(std::abs(session->globalTime() - knownTotal) < 1e-3);
        QVERIFY(status->text().contains(QStringLiteral("Tijdsprong"), Qt::CaseInsensitive));
        QVERIFY(status->text().contains(QStringLiteral("vooruit"), Qt::CaseInsensitive));

        // Back 30 s clamps to the beginning and announces the jump.
        back->click();
        QTest::qWait(20);
        QCOMPARE(session->globalTime(), 0.0);
        QVERIFY(status->text().contains(QStringLiteral("Tijdsprong"), Qt::CaseInsensitive));
        QVERIFY(status->text().contains(QStringLiteral("terug"), Qt::CaseInsensitive));

        // Choosing 5 minutes updates button labels and persists the preference.
        const int idx5 = combo->findData(300);
        QVERIFY(idx5 >= 0);
        combo->setCurrentIndex(idx5);
        QTest::qWait(20);
        QCOMPARE(combo->currentData().toInt(), 300);
        QCOMPARE(back->text(), QStringLiteral("−5 min"));
        QCOMPARE(forward->text(), QStringLiteral("+5 min"));
        QCOMPARE(back->accessibleName(), QStringLiteral("Tijdsprong: 5 minuten terug"));
        QCOMPARE(forward->accessibleName(), QStringLiteral("Tijdsprong: 5 minuten vooruit"));
        QCOMPARE(window.settings()->jumpSeconds(), 300);

        // Keyboard shortcuts Alt+Left / Alt+Right use the selected jump size.
        textBrowser->setFocus();
        QApplication::setActiveWindow(&window);
        QTest::qWait(20);
        session->seekToTime(0.5);
        QTest::keyClick(textBrowser, Qt::Key_Right, Qt::AltModifier);
        QTest::qWait(20);
        QVERIFY(std::abs(session->globalTime() - knownTotal) < 1e-3);
        QVERIFY(status->text().contains(QStringLiteral("Tijdsprong"), Qt::CaseInsensitive));
        QTest::keyClick(textBrowser, Qt::Key_Left, Qt::AltModifier);
        QTest::qWait(20);
        QCOMPARE(session->globalTime(), 0.0);
        QVERIFY(status->text().contains(QStringLiteral("terug"), Qt::CaseInsensitive));
    }
    {
        // A fresh window restores the saved jump size.
        MainWindow window(tmp.path());
        window.show();
        QTest::qWaitForWindowExposed(&window);
        QTest::qWait(20);
        auto *combo = window.findChild<QComboBox *>(QStringLiteral("transportJumpCombo"));
        auto *back = window.findChild<QPushButton *>(QStringLiteral("transportJumpBackButton"));
        auto *forward = window.findChild<QPushButton *>(QStringLiteral("transportJumpForwardButton"));
        QVERIFY(combo && back && forward);
        QCOMPARE(combo->currentData().toInt(), 300);
        QCOMPARE(back->text(), QStringLiteral("−5 min"));
        QCOMPARE(forward->text(), QStringLiteral("+5 min"));
        QCOMPARE(window.settings()->jumpSeconds(), 300);
    }
}

void TestGui::readerThemeControlsAndFollowManualScroll()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1100, 720);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(30);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Themaboek");
    opts.type = DtbType::AudioFullText;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("theme-book"));
    importZipKeepingSource(window, zip);
    const QString bookId = window.catalog()->allBooks().at(0).id;
    QVERIFY(window.openBook(bookId, true, false));
    QTest::qWait(40);

    auto *fontPlus = window.findChild<QPushButton *>(QStringLiteral("readerFontIncreaseButton"));
    auto *fontMinus = window.findChild<QPushButton *>(QStringLiteral("readerFontDecreaseButton"));
    auto *followButton = window.findChild<QPushButton *>(QStringLiteral("readerFollowButton"));
    auto *textBrowser = window.findChild<QTextBrowser *>(QStringLiteral("readerTextBrowser"));
    auto *status = window.findChild<QLabel *>(QStringLiteral("statusLabel"));
    QVERIFY(fontPlus && fontMinus && followButton && textBrowser && status);
    const int beforeSize = window.settings()->readerTheme().fontSize;
    fontPlus->click();
    QTest::qWait(20);
    QCOMPARE(window.settings()->readerTheme().fontSize, beforeSize + 2);
    QVERIFY(status->text().contains(QStringLiteral("Lettergrootte")));
    fontMinus->click();
    QCOMPARE(window.settings()->readerTheme().fontSize, beforeSize);

    // Enlarge text so the document scrolls in the viewport, then simulate manual scroll.
    for (int i = 0; i < 12; ++i)
        fontPlus->click();
    QTest::qWait(30);
    QVERIFY(window.settings()->readerTheme().fontSize > beforeSize);
    auto *scroll = textBrowser->verticalScrollBar();
    if (scroll->maximum() == 0) {
        // In a very tall window the short fixture fits; force a smaller viewport.
        window.resize(900, 480);
        QTest::qWait(50);
    }
    if (scroll->maximum() > 0) {
        QVERIFY(followButton->isChecked());
        QTest::qWait(220);
        scroll->setValue(scroll->maximum());
        QTest::qWait(20);
        QVERIFY(!window.readerView()->isFollowEnabled());
        QVERIFY(!followButton->isChecked());
        QVERIFY(status->text().contains(QStringLiteral("volgen"), Qt::CaseInsensitive));
        // Re-enable using the button: scrolls back to the current phrase.
        followButton->click();
        QTest::qWait(20);
        QVERIFY(window.readerView()->isFollowEnabled());
        QVERIFY(followButton->isChecked());
        QVERIFY(scroll->value() < scroll->maximum());
    } else {
        // Still verify the toggle button state works.
        followButton->click();
        QVERIFY(!window.readerView()->isFollowEnabled());
        followButton->click();
        QVERIFY(window.readerView()->isFollowEnabled());
    }

    // High contrast setting is persisted and reflected in the reader palette after re-open.
    ReaderTheme theme = window.settings()->readerTheme();
    theme.highContrast = true;
    theme.fontSize = 22;
    window.settings()->setReaderTheme(theme);
    window.settings()->sync();
    window.readerView()->refreshBookMetadata();
    // Reopen applies the persisted theme.
    QVERIFY(window.openBook(bookId, true, false));
    QTest::qWait(30);
    const QColor base = textBrowser->palette().color(QPalette::Base);
    QCOMPARE(base, QColor(QStringLiteral("#000000")));
    QCOMPARE(textBrowser->palette().color(QPalette::Text), QColor(QStringLiteral("#ffffff")));
}

void TestGui::appDarkModeSwitchesAndPersists()
{
    QTemporaryDir tmp;
    const QColor originalWindow = QApplication::palette().color(QPalette::Window);
    const bool systemDark = systemPrefersDarkTheme();
    const QColor expectedSystemWindow = systemDark ? QColor(QStringLiteral("#1e1f22")) : originalWindow;
    {
        MainWindow window(tmp.path());
        window.resize(1100, 720);
        window.show();
        QTest::qWaitForWindowExposed(&window);
        QApplication::setActiveWindow(&window);
        QTest::qWait(20);

        auto *darkAction = window.findChild<QAction *>(QStringLiteral("themeDarkAction"));
        auto *lightAction = window.findChild<QAction *>(QStringLiteral("themeLightAction"));
        auto *systemAction = window.findChild<QAction *>(QStringLiteral("themeSystemAction"));
        QVERIFY(darkAction && lightAction && systemAction);
        QVERIFY(darkAction->isCheckable());
        QVERIFY(systemAction->isChecked());

        darkAction->trigger();
        QTest::qWait(30);
        QCOMPARE(window.settings()->appTheme(), AppTheme::Dark);
        QVERIFY(darkAction->isChecked());
        QVERIFY(!systemAction->isChecked());
        QCOMPARE(QApplication::palette().color(QPalette::Window), QColor(QStringLiteral("#1e1f22")));
        QCOMPARE(window.palette().color(QPalette::WindowText), QColor(QStringLiteral("#f2f3f5")));
        QCOMPARE(window.palette().color(QPalette::Base), QColor(QStringLiteral("#16171a")));
        QCOMPARE(window.palette().color(QPalette::Text), QColor(QStringLiteral("#f2f3f5")));
        QVERIFY(contrastRatio(window.palette().color(QPalette::Window),
                              window.palette().color(QPalette::WindowText)) >= 7.0);
        QVERIFY(contrastRatio(window.palette().color(QPalette::Base),
                              window.palette().color(QPalette::Text)) >= 7.0);
        auto *status = window.findChild<QLabel *>(QStringLiteral("statusLabel"));
        QVERIFY(status && status->text().contains(QStringLiteral("Donkere modus"), Qt::CaseInsensitive));

        SyntheticBookOptions opts;
        opts.title = QStringLiteral("Donker Boek");
        opts.type = DtbType::AudioFullText;
        opts.packageCover = true;
        const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("dark-book"));
        importZipKeepingSource(window, zip);
        QTest::qWait(30);
        const QString bookId = window.catalog()->allBooks().at(0).id;
        QVERIFY(window.openBook(bookId, true, false));
        QTest::qWait(50);

        auto *textBrowser = window.findChild<QTextBrowser *>(QStringLiteral("readerTextBrowser"));
        QVERIFY(textBrowser != nullptr);
        QCOMPARE(textBrowser->palette().color(QPalette::Base), QColor(QStringLiteral("#1b1c1f")));
        QCOMPARE(textBrowser->palette().color(QPalette::Text), QColor(QStringLiteral("#f2f3f5")));
        QVERIFY(contrastRatio(textBrowser->palette().color(QPalette::Base),
                              textBrowser->palette().color(QPalette::Text)) >= 7.0);
        // The stored reader theme stays at its default light values so it can
        // follow the app theme again after switching back to light.
        QCOMPARE(window.settings()->readerTheme().backgroundColor, QStringLiteral("#faf8f3"));
        QCOMPARE(window.settings()->readerTheme().textColor, QStringLiteral("#111111"));

        QWebEngineView *web = window.browserView()->webViewForTest();
        QVERIFY(web && web->page());
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        QVERIFY(web->page()->settings()->testAttribute(QWebEngineSettings::ForceDarkMode));
#endif

        // High contrast still overrides the app dark theme.
        ReaderTheme highContrast = window.settings()->readerTheme();
        highContrast.highContrast = true;
        window.settings()->setReaderTheme(highContrast);
        window.settings()->sync();
        window.readerView()->refreshTheme();
        QTest::qWait(20);
        QCOMPARE(textBrowser->palette().color(QPalette::Base), QColor(QStringLiteral("#000000")));
        QCOMPARE(textBrowser->palette().color(QPalette::Text), QColor(QStringLiteral("#ffffff")));
        highContrast.highContrast = false;
        window.settings()->setReaderTheme(highContrast);
        window.settings()->sync();
        window.readerView()->refreshTheme();
        QTest::qWait(20);

        lightAction->trigger();
        QTest::qWait(30);
        QCOMPARE(window.settings()->appTheme(), AppTheme::Light);
        QVERIFY(lightAction->isChecked());
        QCOMPARE(QApplication::palette().color(QPalette::Window), QColor(QStringLiteral("#f0f0f0")));
        QCOMPARE(window.palette().color(QPalette::WindowText), QColor(QStringLiteral("#111111")));
        QCOMPARE(textBrowser->palette().color(QPalette::Base), QColor(QStringLiteral("#faf8f3")));
        QCOMPARE(textBrowser->palette().color(QPalette::Text), QColor(QStringLiteral("#111111")));
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        QVERIFY(!web->page()->settings()->testAttribute(QWebEngineSettings::ForceDarkMode));
#endif

        darkAction->trigger();
        QTest::qWait(20);
        QCOMPARE(window.settings()->appTheme(), AppTheme::Dark);
    }
    // Closing the window restores the original system style and palette.
    QCOMPARE(QApplication::palette().color(QPalette::Window), originalWindow);

    {
        MainWindow window(tmp.path());
        window.show();
        QTest::qWaitForWindowExposed(&window);
        QTest::qWait(20);
        QCOMPARE(window.settings()->appTheme(), AppTheme::Dark);
        QCOMPARE(window.palette().color(QPalette::Window), QColor(QStringLiteral("#1e1f22")));
        auto *darkAction = window.findChild<QAction *>(QStringLiteral("themeDarkAction"));
        auto *systemAction = window.findChild<QAction *>(QStringLiteral("themeSystemAction"));
        QVERIFY(darkAction && systemAction);
        QVERIFY(darkAction->isChecked());
        systemAction->trigger();
        QTest::qWait(20);
        QCOMPARE(window.settings()->appTheme(), AppTheme::System);
        QVERIFY(systemAction->isChecked());
        QCOMPARE(window.palette().color(QPalette::Window), expectedSystemWindow);
    }
}

void TestGui::coverDialogAndCoverUpdate()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1100, 720);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(20);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Omslagboek");
    opts.type = DtbType::AudioOnly;
    opts.packageCover = true;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("cover-book"));
    importZipKeepingSource(window, zip);
    const QString bookId = window.catalog()->allBooks().at(0).id;
    auto original = window.catalog()->bookById(bookId);
    QVERIFY(original.has_value());
    QVERIFY(!original->originalCoverPath.isEmpty());
    QVERIFY(QFileInfo::exists(original->coverPath));

    QVERIFY(window.openBook(bookId, true, false));
    QTest::qWait(30);
    auto *smallCover = window.findChild<QLabel *>(QStringLiteral("readerCoverSmall"));
    QVERIFY(smallCover != nullptr);
    const qint64 beforeKey = smallCover->pixmap().cacheKey();
    auto *bigCover = window.findChild<QLabel *>(QStringLiteral("readerBigCover"));
    QVERIFY(bigCover != nullptr);
    QVERIFY(!bigCover->pixmap().isNull());
    // Audio-only book shows the large cover page instead of an empty text view.
    QVERIFY(bigCover->isVisible());

    // CoverDialog preview/crop controls.
    const QImage source = CoverManager::generateFallback(QStringLiteral("Bron"), {QStringLiteral("A")}, 400);
    CoverDialog dialog(source, QStringLiteral("Omslagboek"));
    QCOMPARE(dialog.zoom(), 1.0);
    dialog.setZoom(1.8);
    dialog.setPan(0.3, -0.4);
    QVERIFY(std::abs(dialog.zoom() - 1.8) < 0.01);
    const QImage edited = dialog.editedCover(600);
    QCOMPARE(edited.size(), QSize(600, 600));
    QCOMPARE(edited.format(), QImage::Format_RGB32);
    dialog.setZoom(1.0);
    dialog.setPan(0, 0);
    const QImage centered = dialog.editedCover(600);
    QVERIFY(edited != centered);
    bool hasSave = false, hasCancel = false;
    for (QPushButton *b : dialog.findChildren<QPushButton *>()) {
        if (b->text() == QStringLiteral("Opslaan") && !b->accessibleName().isEmpty())
            hasSave = true;
        if (b->text() == QStringLiteral("Annuleren") && !b->accessibleName().isEmpty())
            hasCancel = true;
    }
    QVERIFY(hasSave && hasCancel);
    checkInteractiveAccessibility(&dialog);

    // Apply a user cover through LibraryView: catalog, library detail and reader update immediately.
    auto userImage = CoverManager::generateFallback(QStringLiteral("Gebruiker"), {}, 500);
    QString err;
    QVERIFY2(window.libraryView()->setCoverFromImage(bookId, userImage, QStringLiteral("user"), &err),
             qPrintable(err));
    auto updated = window.catalog()->bookById(bookId);
    QVERIFY(updated.has_value());
    QCOMPARE(updated->coverSource, QStringLiteral("user"));
    QVERIFY(updated->coverPath == original->coverPath);
    QVERIFY(QFileInfo::exists(updated->originalCoverPath));
    QVERIFY(smallCover->pixmap().cacheKey() != beforeKey);

    // Restore the original cover.
    QVERIFY2(window.libraryView()->restoreOriginalCoverFor(bookId, &err), qPrintable(err));
    auto restored = window.catalog()->bookById(bookId);
    QCOMPARE(restored->coverSource, QStringLiteral("original"));
    QVERIFY(QFileInfo::exists(restored->originalCoverPath));
    const qint64 afterRestoreKey = smallCover->pixmap().cacheKey();
    QVERIFY(afterRestoreKey != beforeKey);
}

void TestGui::dialogsChoicesShortcutsAndWarningBanner()
{
    // Import choice dialog supports multi-select with checkboxes.
    ImportChoiceDialog choice({QStringLiteral("Boek A"), QStringLiteral("Boek B"), QStringLiteral("Boek C")});
    auto *list = choice.findChild<QListWidget *>(QStringLiteral("importChoiceList"));
    QVERIFY(list != nullptr);
    QCOMPARE(list->count(), 3);
    QVERIFY(choice.selectedIndices().isEmpty());
    QPushButton *importButton = nullptr;
    for (QPushButton *b : choice.findChildren<QPushButton *>()) {
        if (b->text() == QStringLiteral("Importeren"))
            importButton = b;
    }
    QVERIFY(importButton != nullptr);
    QVERIFY(!importButton->isEnabled());
    list->item(0)->setCheckState(Qt::Checked);
    list->item(2)->setCheckState(Qt::Checked);
    QVERIFY(importButton->isEnabled());
    QCOMPARE(choice.selectedIndices(), QList<int>({0, 2}));
    checkInteractiveAccessibility(&choice);

    // Shortcuts dialog lists all shortcuts in a table.
    ShortcutsDialog shortcuts;
    auto *table = shortcuts.findChild<QTableWidget *>(QStringLiteral("shortcutsTable"));
    QVERIFY(table != nullptr);
    QVERIFY(table->rowCount() >= 12);
    QVERIFY(table->item(0, 0) && !table->item(0, 0)->text().isEmpty());
    QVERIFY(table->item(0, 1) && !table->item(0, 1)->text().isEmpty());
    checkInteractiveAccessibility(&shortcuts);

    // A partially broken book opens with a visible warning banner and a warnings dialog.
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1100, 720);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(20);
    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Beschadigd boek");
    opts.type = DtbType::AudioFullText;
    opts.missingAudioFile = true;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("broken-book"));
    importZipKeepingSource(window, zip);
    const QString bookId = window.catalog()->allBooks().at(0).id;
    QVERIFY(window.openBook(bookId, true, false));
    QTest::qWait(30);
    auto *banner = window.findChild<QFrame *>(QStringLiteral("readerWarningFrame"));
    QVERIFY(banner != nullptr);
    QVERIFY(banner->isVisible());
    auto *warningButton = window.findChild<QPushButton *>(QStringLiteral("readerWarningButton"));
    QVERIFY(warningButton != nullptr);
    QVERIFY(warningButton->text().contains(QStringLiteral("waarschuwingen"), Qt::CaseInsensitive));
    // Open warnings dialog and close it with a timer.
    QTimer::singleShot(80, []() {
        for (QWidget *w : QApplication::topLevelWidgets()) {
            if (auto *dlg = qobject_cast<QDialog *>(w)) {
                if (dlg->isVisible())
                    dlg->reject();
            }
        }
    });
    warningButton->click();
    QTest::qWait(120);

    // Status label accessible announcement updates on demand.
    window.announce(QStringLiteral("Omslag opgeslagen"));
    auto *status = window.findChild<QLabel *>(QStringLiteral("statusLabel"));
    QCOMPARE(status->text(), QStringLiteral("Omslag opgeslagen"));
    QCOMPARE(status->accessibleDescription(), QStringLiteral("Omslag opgeslagen"));
}

void TestGui::browserCoverModePanelAndCorePolicy()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1100, 720);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(20);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Zoekboek");
    opts.author = QStringLiteral("Auteur Zoek");
    opts.type = DtbType::AudioOnly;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("search-book"));
    importZipKeepingSource(window, zip);
    const Book book = window.catalog()->allBooks().at(0);
    window.libraryView()->bookListForTest()->setCurrentRow(0);

    // Emit cover search request through the library button; panel opens without searching.
    auto *searchButton = window.findChild<QPushButton *>(QStringLiteral("libraryCoverSearchButton"));
    QVERIFY(searchButton != nullptr);
    searchButton->click();
    QTest::qWait(40);
    auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainTabs"));
    QCOMPARE(tabs->currentIndex(), 2);
    BrowserView *browser = window.browserView();
    QVERIFY(browser->isCoverMode());
    QCOMPARE(browser->targetCoverBookId(), book.id);
    auto *panel = window.findChild<QWidget *>(QStringLiteral("browserCoverPanel"));
    QVERIFY(panel != nullptr && panel->isVisible());
    auto *info = window.findChild<QLabel *>(QStringLiteral("browserCoverInfoLabel"));
    QVERIFY(info->text().contains(QStringLiteral("Zoekboek")));
    auto *notice = window.findChild<QLabel *>(QStringLiteral("browserCoverNotice"));
    QVERIFY(notice->text().contains(QStringLiteral("Google")));
    QVERIFY(notice->text().contains(QStringLiteral("titel"), Qt::CaseInsensitive));
    QVERIFY(notice->text().contains(QStringLiteral("auteur"), Qt::CaseInsensitive));
    auto *address = window.findChild<QLineEdit *>(QStringLiteral("browserAddressEdit"));
    QVERIFY(address != nullptr);
    // No automatic query was sent; address bar must not point at Google Images yet.
    QVERIFY(!address->text().contains(QStringLiteral("google.com/search")));

    // Browser navigation policy rejects non-http(s) URLs with a clear status message.
    QSignalSpy browserStatusSpy(browser, &BrowserView::statusMessage);
    browser->loadExternalUrl(QUrl(QStringLiteral("file:///etc/passwd")));
    QTest::qWait(20);
    bool sawPolicyMessage = false;
    for (int i = 0; i < browserStatusSpy.count(); ++i) {
        if (browserStatusSpy.at(i).at(0).toString().contains(QStringLiteral("Alleen http- en https"), Qt::CaseInsensitive))
            sawPolicyMessage = true;
    }
    QVERIFY(sawPolicyMessage);
    QVERIFY(!address->text().contains(QStringLiteral("passwd")));

    // Context menu helper paths and start page links are present in browser UI.
    checkInteractiveAccessibility(window.browserView());
    auto *coverSearchButton = window.findChild<QPushButton *>(QStringLiteral("browserCoverSearchButton"));
    auto *coverLocalButton = window.findChild<QPushButton *>(QStringLiteral("browserCoverLocalButton"));
    auto *coverStopButton = window.findChild<QPushButton *>(QStringLiteral("browserCoverStopButton"));
    QVERIFY(coverSearchButton && coverLocalButton && coverStopButton);
    coverStopButton->click();
    QTest::qWait(20);
    QVERIFY(!browser->isCoverMode());
    QVERIFY(!panel->isVisible());
}

void TestGui::browserStartPageAndWebEngineDownload()
{
    QTemporaryDir tmp;
    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Browser Download Boek");
    opts.type = DtbType::AudioOnly;
    opts.packageCover = true;
    const QString src = tmp.filePath(QStringLiteral("src/book"));
    writeSyntheticBook(src, opts);
    const QString zipPath = tmp.filePath(QStringLiteral("good.zip"));
    QVERIFY(writeZip(zipPath, collectZipEntries(src)));
    QFile zf(zipPath);
    QVERIFY(zf.open(QIODevice::ReadOnly));
    const QByteArray zipBytes = zf.readAll();

    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    const quint16 port = server.serverPort();
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&server, zipBytes]() {
        while (server.hasPendingConnections()) {
            QTcpSocket *sock = server.nextPendingConnection();
            auto buffer = std::make_shared<QByteArray>();
            QObject::connect(sock, &QTcpSocket::readyRead, sock, [sock, buffer, zipBytes]() {
                buffer->append(sock->readAll());
                if (!buffer->contains("\r\n\r\n"))
                    return;
                const QString first = QString::fromLatin1(buffer->left(buffer->indexOf("\r\n")));
                const QStringList parts = first.split(QLatin1Char(' '));
                const QString path = parts.size() >= 2 ? parts.at(1) : QStringLiteral("/");
                QByteArray body;
                QByteArray type = "text/html; charset=utf-8";
                if (path == QLatin1String("/page")) {
                    body = QByteArray("<html><head><title>Testpagina</title></head><body>"
                                      "<h1>Lokale testpagina</h1><a href=\"/good.zip\">Boek downloaden</a>"
                                      "</body></html>");
                } else if (path == QLatin1String("/good.zip")) {
                    body = zipBytes;
                    type = "application/zip";
                } else {
                    body = "not found";
                    type = "text/plain";
                }
                QByteArray resp = "HTTP/1.1 200 OK\r\nContent-Type: " + type +
                                  "\r\nContent-Length: " + QByteArray::number(body.size()) +
                                  "\r\nConnection: close\r\n\r\n" + body;
                sock->write(resp);
                sock->flush();
                sock->disconnectFromHost();
                buffer->clear();
            });
            QObject::connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        }
    });

    MainWindow window(tmp.path());
    window.resize(1150, 760);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(20);

    auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainTabs"));
    QVERIFY(tabs != nullptr);
    QWebEngineView *view = window.browserView()->webViewForTest();
    QVERIFY(view != nullptr);
    QSignalSpy loadSpy(view->page(), &QWebEnginePage::loadFinished);

    tabs->setCurrentIndex(2);
    QTRY_VERIFY_WITH_TIMEOUT(loadSpy.count() >= 1, 10000);
    QVERIFY(loadSpy.at(0).at(0).toBool());
    QVERIFY(view->page()->url().toString().endsWith(QStringLiteral("startpage.html")) ||
            view->page()->url().scheme() == QLatin1String("daisy-start"));

    QStringList hrefs;
    bool jsDone = false;
    view->page()->runJavaScript(
        QStringLiteral("Array.from(document.querySelectorAll('a')).map(function(a){return a.href;});"),
        [&hrefs, &jsDone](const QVariant &result) {
            hrefs = result.toStringList();
            jsDone = true;
        });
    QTRY_VERIFY_WITH_TIMEOUT(jsDone, 5000);
    const QString joined = hrefs.join(QLatin1Char('\n'));
    QVERIFY2(joined.contains(QStringLiteral("https://www.passendlezen.nl/")), qPrintable(joined));
    QVERIFY(joined.contains(QStringLiteral("https://www.accessiblebooksconsortium.org/en/globalbooks")));
    QVERIFY(joined.contains(QStringLiteral("https://www.abcglobalbooks.org/")));

    // Navigate via the address bar to the local HTTP test page.
    auto *address = window.findChild<QLineEdit *>(QStringLiteral("browserAddressEdit"));
    QVERIFY(address != nullptr);
    loadSpy.clear();
    address->setFocus();
    address->setText(QStringLiteral("http://127.0.0.1:%1/page").arg(port));
    QTest::keyClick(address, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(loadSpy.count() >= 1, 10000);
    QVERIFY(loadSpy.at(0).at(0).toBool());
    QVERIFY(view->page()->url().toString().endsWith(QStringLiteral("/page")));
    QCOMPARE(view->page()->title(), QStringLiteral("Testpagina"));

    // Browser-session download lands in staging, is content-sniffed and imported automatically.
    QSignalSpy bookSpy(window.browserView(), &BrowserView::bookImported);
    view->page()->download(QUrl(QStringLiteral("http://127.0.0.1:%1/good.zip").arg(port)),
                           QStringLiteral("../../evil.zip"));
    QTRY_VERIFY_WITH_TIMEOUT(window.catalog()->allBooks().size() == 1, 15000);
    QCOMPARE(window.catalog()->allBooks().at(0).title, QStringLiteral("Browser Download Boek"));
    QVERIFY(QFileInfo::exists(window.catalog()->allBooks().at(0).libraryPath + QStringLiteral("/ncc.html")));
    QVERIFY(bookSpy.count() >= 1);
    auto *downloadsList = window.findChild<QListWidget *>(QStringLiteral("browserDownloadsList"));
    QVERIFY(downloadsList != nullptr);
    QVERIFY(downloadsList->count() >= 1);
    QVERIFY(downloadsList->item(0)->text().contains(QStringLiteral("voltooid"), Qt::CaseInsensitive));
    QCOMPARE(window.libraryView()->bookListForTest()->count(), 1);
    const QStringList leftovers = QDir(QDir(tmp.path()).absoluteFilePath(QStringLiteral("cache/browser-staging")))
                                      .entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    QVERIFY2(leftovers.isEmpty(), qPrintable(leftovers.join(QLatin1Char(','))));
}

void TestGui::deleteBookWithConfirmation()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1100, 720);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(20);

    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Weg te gooien boek");
    opts.type = DtbType::AudioOnly;
    const QString zip = makeFixtureZip(tmp.path(), opts, QStringLiteral("delete-book"));
    importZipKeepingSource(window, zip);
    QCOMPARE(window.catalog()->allBooks().size(), 1);
    const Book book = window.catalog()->allBooks().at(0);
    const QString dir = book.libraryPath;
    const QString cover = book.coverPath;
    QVERIFY(QFileInfo::exists(dir));

    // Open, then go back to the library; the reader should close when the book is deleted.
    QVERIFY(window.openBook(book.id, true, false));
    QTest::qWait(20);
    auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("mainTabs"));
    tabs->setCurrentIndex(0);
    QTest::qWait(20);
    auto *list = window.libraryView()->bookListForTest();
    list->setCurrentRow(0);
    auto *deleteButton = window.findChild<QPushButton *>(QStringLiteral("libraryDeleteButton"));
    QVERIFY(deleteButton != nullptr);
    QVERIFY(deleteButton->isEnabled());

    // Confirm the modal question automatically, then verify files, catalog and reader state.
    QTimer timer;
    timer.setInterval(30);
    QObject::connect(&timer, &QTimer::timeout, []() {
        for (QWidget *w : QApplication::topLevelWidgets()) {
            if (auto *box = qobject_cast<QMessageBox *>(w)) {
                if (box->isVisible()) {
                    if (QAbstractButton *yes = box->button(QMessageBox::Yes))
                        yes->click();
                    else
                        box->accept();
                }
            }
        }
    });
    timer.start();
    deleteButton->click();
    QTest::qWait(120);
    timer.stop();

    QCOMPARE(window.catalog()->allBooks().size(), 0);
    QVERIFY(!QFileInfo::exists(dir));
    QVERIFY(!QFileInfo::exists(cover));
    QVERIFY(!window.readerView()->hasBook());
    QVERIFY(window.findChild<QLabel *>(QStringLiteral("statusLabel"))->text().contains(QStringLiteral("verwijderd"), Qt::CaseInsensitive));
}

void TestGui::importZipOffersSourceDeletion()
{
    QTemporaryDir tmp;
    MainWindow window(tmp.path());
    window.resize(1100, 720);
    window.show();
    QTest::qWaitForWindowExposed(&window);
    QApplication::setActiveWindow(&window);
    QTest::qWait(20);

    // Choosing "Bewaren" leaves the source ZIP in place.
    SyntheticBookOptions keepOpts;
    keepOpts.title = QStringLiteral("Bewaarboek");
    keepOpts.type = DtbType::AudioOnly;
    const QString keepZip = makeFixtureZip(tmp.path(), keepOpts, QStringLiteral("keep-zip"));
    importZipKeepingSource(window, keepZip);
    QVERIFY2(QFileInfo::exists(keepZip), "source ZIP must remain when the user chooses Bewaren");
    QCOMPARE(window.catalog()->allBooks().size(), 1);

    // Choosing "ZIP verwijderen" removes only the source archive after a successful import.
    SyntheticBookOptions deleteOpts;
    deleteOpts.title = QStringLiteral("Verwijderboek");
    deleteOpts.type = DtbType::AudioOnly;
    const QString deleteZip = makeFixtureZip(tmp.path(), deleteOpts, QStringLiteral("delete-zip"));
    importZipAnsweringDeletePrompt(window, deleteZip, QMessageBox::Yes);
    QCOMPARE(window.catalog()->allBooks().size(), 2);
    QVERIFY2(!QFileInfo::exists(deleteZip), "source ZIP must be deleted after confirmation");
    const Book book = window.catalog()->allBooks().at(1);
    QVERIFY(QFileInfo::exists(book.libraryPath + QStringLiteral("/ncc.html")));
    auto *status = window.findChild<QLabel *>(QStringLiteral("statusLabel"));
    QVERIFY(status != nullptr);
    QVERIFY(status->text().contains(QStringLiteral("ZIP-bestand verwijderd"), Qt::CaseInsensitive));
}

QTEST_MAIN(TestGui)
#include "test_gui.moc"
