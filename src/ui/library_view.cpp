#include "ui/library_view.h"

#include "core/clock.h"
#include "core/natural_sort.h"
#include "daisy/archive.h"
#include "ui/cover_dialog.h"
#include "ui/import_choice_dialog.h"

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace daisy {

class BookListWidget : public QListWidget {
public:
    std::function<void(const QStringList &)> onFilesDropped;

    explicit BookListWidget(QWidget *parent = nullptr)
        : QListWidget(parent)
    {
        setAcceptDrops(true);
        setDragEnabled(false);
        setDropIndicatorShown(false);
    }

protected:
    void dragEnterEvent(QDragEnterEvent *event) override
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

    void dragMoveEvent(QDragMoveEvent *event) override
    {
        if (event->mimeData() && event->mimeData()->hasUrls())
            event->acceptProposedAction();
        else
            event->ignore();
    }

    void dropEvent(QDropEvent *event) override
    {
        QStringList paths;
        if (event->mimeData() && event->mimeData()->hasUrls()) {
            for (const QUrl &u : event->mimeData()->urls()) {
                if (u.isLocalFile())
                    paths << u.toLocalFile();
            }
        }
        if (!paths.isEmpty() && onFilesDropped)
            onFilesDropped(paths);
        event->acceptProposedAction();
    }
};

static bool isZipFileSource(const QString &path)
{
    if (!QFileInfo(path).isFile())
        return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    return isZipData(f.read(4));
}

static bool confirmDeleteSourceZip(QWidget *parent, const QString &zipPath, bool duplicate)
{
    QMessageBox box(parent);
    box.setObjectName(QStringLiteral("deleteSourceZipDialog"));
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(QStringLiteral("ZIP-bestand verwijderen?"));
    box.setTextFormat(Qt::PlainText);
    box.setText(duplicate ? QStringLiteral("Het boek staat al in de bibliotheek.")
                          : QStringLiteral("Het boek is geïmporteerd."));
    box.setInformativeText(
        QStringLiteral("Mag het oorspronkelijke ZIP-bestand worden verwijderd?\n\n%1\n\n"
                       "Het uitgepakte boek blijft beschikbaar in de bibliotheek.")
            .arg(QDir::toNativeSeparators(zipPath)));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    box.setDefaultButton(QMessageBox::No);
    box.setEscapeButton(QMessageBox::No);
    if (QAbstractButton *yes = box.button(QMessageBox::Yes))
        yes->setText(QStringLiteral("ZIP verwijderen"));
    if (QAbstractButton *no = box.button(QMessageBox::No))
        no->setText(QStringLiteral("Bewaren"));
    return box.exec() == QMessageBox::Yes;
}

static QString humanType(DtbType type)
{
    switch (type) {
    case DtbType::AudioOnly: return QStringLiteral("alleen audio");
    case DtbType::AudioNcc: return QStringLiteral("audio met NCC-navigatie");
    case DtbType::AudioPartText: return QStringLiteral("audio met gedeeltelijke tekst");
    case DtbType::AudioFullText: return QStringLiteral("audio met volledige tekst");
    case DtbType::TextPartAudio: return QStringLiteral("tekst met gedeeltelijke audio");
    case DtbType::TextNcc: return QStringLiteral("alleen tekst");
    case DtbType::Unknown: return QStringLiteral("onbekend");
    }
    return QStringLiteral("onbekend");
}

LibraryView::LibraryView(Catalog *catalog, CoverManager *covers, ImportService *importService,
                         Settings *settings, QWidget *parent)
    : QWidget(parent)
    , catalog_(catalog)
    , covers_(covers)
    , importService_(importService)
    , settings_(settings)
{
    setObjectName(QStringLiteral("libraryView"));
    setAcceptDrops(true);
    buildUi();
    refresh();
}

void LibraryView::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    auto *header = new QHBoxLayout;
    auto *heading = new QLabel(QStringLiteral("Bibliotheek"), this);
    QFont headingFont = heading->font();
    headingFont.setBold(true);
    headingFont.setPointSizeF(headingFont.pointSizeF() * 1.4);
    heading->setFont(headingFont);
    heading->setAccessibleName(QStringLiteral("Bibliotheek"));
    header->addWidget(heading);

    auto *searchLabel = new QLabel(QStringLiteral("Zoeken:"), this);
    searchEdit_ = new QLineEdit(this);
    searchEdit_->setObjectName(QStringLiteral("librarySearchEdit"));
    searchEdit_->setPlaceholderText(QStringLiteral("Zoek op titel of auteur"));
    searchEdit_->setClearButtonEnabled(true);
    searchEdit_->setAccessibleName(QStringLiteral("Zoeken in de bibliotheek"));
    searchEdit_->setAccessibleDescription(QStringLiteral("Filtert de boeken op titel of auteur."));
    searchLabel->setBuddy(searchEdit_);
    header->addWidget(searchLabel);
    header->addWidget(searchEdit_, 1);

    auto *sortLabel = new QLabel(QStringLiteral("Sorteren:"), this);
    sortCombo_ = new QComboBox(this);
    sortCombo_->setObjectName(QStringLiteral("librarySortCombo"));
    sortCombo_->setAccessibleName(QStringLiteral("Sorteren"));
    sortCombo_->addItem(QStringLiteral("Titel (A–Z)"), QStringLiteral("title"));
    sortCombo_->addItem(QStringLiteral("Auteur (A–Z)"), QStringLiteral("author"));
    sortCombo_->addItem(QStringLiteral("Recent geïmporteerd"), QStringLiteral("recent"));
    sortCombo_->addItem(QStringLiteral("Laatst gelezen"), QStringLiteral("lastread"));
    sortLabel->setBuddy(sortCombo_);
    header->addWidget(sortLabel);
    header->addWidget(sortCombo_);

    auto *viewLabel = new QLabel(QStringLiteral("Weergave:"), this);
    viewCombo_ = new QComboBox(this);
    viewCombo_->setObjectName(QStringLiteral("libraryViewCombo"));
    viewCombo_->setAccessibleName(QStringLiteral("Bibliotheekweergave"));
    viewCombo_->addItem(QStringLiteral("Raster"), QStringLiteral("grid"));
    viewCombo_->addItem(QStringLiteral("Lijst"), QStringLiteral("list"));
    viewLabel->setBuddy(viewCombo_);
    header->addWidget(viewLabel);
    header->addWidget(viewCombo_);

    importFileButton_ = new QPushButton(QStringLiteral("Bestand importeren..."), this);
    importFileButton_->setObjectName(QStringLiteral("importFileButton"));
    importFileButton_->setAccessibleName(QStringLiteral("DAISY-bestand of ZIP importeren"));
    importFileButton_->setToolTip(QStringLiteral("Importeer een ZIP-bestand met een DAISY 2.02-boek"));
    importDirButton_ = new QPushButton(QStringLiteral("Map importeren..."), this);
    importDirButton_->setObjectName(QStringLiteral("importDirectoryButton"));
    importDirButton_->setAccessibleName(QStringLiteral("DAISY-map importeren"));
    importDirButton_->setToolTip(QStringLiteral("Importeer een uitgepakte map of gemount medium met een DAISY 2.02-boek"));
    header->addWidget(importFileButton_);
    header->addWidget(importDirButton_);
    root->addLayout(header);

    auto *continueRow = new QHBoxLayout;
    continueButton_ = new QPushButton(this);
    continueButton_->setObjectName(QStringLiteral("continueReadingButton"));
    continueButton_->setAccessibleName(QStringLiteral("Verder lezen"));
    continueButton_->setVisible(false);
    continueRow->addWidget(continueButton_);
    continueRow->addStretch(1);
    root->addLayout(continueRow);

    emptyLabel_ = new QLabel(
        QStringLiteral("De bibliotheek is nog leeg. Importeer een DAISY 2.02-boek als map of ZIP-bestand, "
                       "of sleep een bestand of map naar dit venster."),
        this);
    emptyLabel_->setObjectName(QStringLiteral("libraryEmptyLabel"));
    emptyLabel_->setWordWrap(true);
    emptyLabel_->setAlignment(Qt::AlignCenter);
    emptyLabel_->setAccessibleName(QStringLiteral("Bibliotheek is leeg"));
    emptyLabel_->setMinimumHeight(80);
    root->addWidget(emptyLabel_);

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setObjectName(QStringLiteral("librarySplitter"));

    bookList_ = new BookListWidget(splitter);
    bookList_->setObjectName(QStringLiteral("libraryBookList"));
    bookList_->setAccessibleName(QStringLiteral("Boeken in de bibliotheek"));
    bookList_->setAccessibleDescription(QStringLiteral(
        "Lijst met geïmporteerde boeken. Gebruik de pijltjestoetsen om te bladeren en Enter om een boek te openen."));
    bookList_->setSelectionMode(QAbstractItemView::SingleSelection);
    bookList_->setUniformItemSizes(false);
    bookList_->setWordWrap(true);
    bookList_->setSpacing(6);
    bookList_->setResizeMode(QListView::Adjust);
    bookList_->setMovement(QListView::Static);
    bookList_->onFilesDropped = [this](const QStringList &paths) { handleDroppedPaths(paths); };
    connect(bookList_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *, QListWidgetItem *) {
        onSelectionChanged();
    });
    connect(bookList_, &QListWidget::itemActivated, this, &LibraryView::onItemActivated);
    splitter->addWidget(bookList_);

    auto *detail = new QFrame(splitter);
    detail->setObjectName(QStringLiteral("libraryDetailPanel"));
    detail->setFrameShape(QFrame::StyledPanel);
    detail->setMinimumWidth(300);
    auto *detailLayout = new QVBoxLayout(detail);
    detailLayout->setContentsMargins(10, 10, 10, 10);

    coverLabel_ = new QLabel(detail);
    coverLabel_->setObjectName(QStringLiteral("libraryDetailCover"));
    coverLabel_->setAlignment(Qt::AlignCenter);
    coverLabel_->setMinimumSize(240, 240);
    coverLabel_->setAccessibleName(QStringLiteral("Boekomslag"));
    detailLayout->addWidget(coverLabel_, 0, Qt::AlignCenter);

    titleLabel_ = new QLabel(detail);
    titleLabel_->setObjectName(QStringLiteral("libraryDetailTitle"));
    titleLabel_->setWordWrap(true);
    titleLabel_->setAccessibleName(QStringLiteral("Titel van het geselecteerde boek"));
    QFont titleFont = titleLabel_->font();
    titleFont.setBold(true);
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.15);
    titleLabel_->setFont(titleFont);
    detailLayout->addWidget(titleLabel_);

    authorLabel_ = new QLabel(detail);
    authorLabel_->setObjectName(QStringLiteral("libraryDetailAuthor"));
    authorLabel_->setWordWrap(true);
    authorLabel_->setAccessibleName(QStringLiteral("Auteur van het geselecteerde boek"));
    detailLayout->addWidget(authorLabel_);

    metaLabel_ = new QLabel(detail);
    metaLabel_->setObjectName(QStringLiteral("libraryDetailMeta"));
    metaLabel_->setWordWrap(true);
    metaLabel_->setAccessibleName(QStringLiteral("Gegevens van het geselecteerde boek"));
    metaLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(metaLabel_);

    warningLabel_ = new QLabel(detail);
    warningLabel_->setObjectName(QStringLiteral("libraryDetailWarnings"));
    warningLabel_->setWordWrap(true);
    warningLabel_->setAccessibleName(QStringLiteral("Waarschuwingen bij het boek"));
    detailLayout->addWidget(warningLabel_);

    auto *actions = new QVBoxLayout;
    openButton_ = new QPushButton(QStringLiteral("Openen"), detail);
    openButton_->setObjectName(QStringLiteral("libraryOpenButton"));
    openButton_->setAccessibleName(QStringLiteral("Geselecteerd boek openen"));
    changeCoverButton_ = new QPushButton(QStringLiteral("Omslag wijzigen..."), detail);
    changeCoverButton_->setObjectName(QStringLiteral("libraryChangeCoverButton"));
    changeCoverButton_->setAccessibleName(QStringLiteral("Omslag wijzigen"));
    coverSearchButton_ = new QPushButton(QStringLiteral("Omslag zoeken..."), detail);
    coverSearchButton_->setObjectName(QStringLiteral("libraryCoverSearchButton"));
    coverSearchButton_->setAccessibleName(QStringLiteral("Omslag zoeken met Google Afbeeldingen"));
    coverSearchButton_->setToolTip(QStringLiteral("Zoek optioneel een omslag via Google Afbeeldingen in de interne browser"));
    restoreCoverButton_ = new QPushButton(QStringLiteral("Oorspronkelijke omslag herstellen"), detail);
    restoreCoverButton_->setObjectName(QStringLiteral("libraryRestoreCoverButton"));
    restoreCoverButton_->setAccessibleName(QStringLiteral("Oorspronkelijke omslag herstellen"));
    deleteButton_ = new QPushButton(QStringLiteral("Verwijderen..."), detail);
    deleteButton_->setObjectName(QStringLiteral("libraryDeleteButton"));
    deleteButton_->setAccessibleName(QStringLiteral("Geselecteerd boek verwijderen"));
    actions->addWidget(openButton_);
    actions->addWidget(coverSearchButton_);
    actions->addWidget(changeCoverButton_);
    actions->addWidget(restoreCoverButton_);
    actions->addWidget(deleteButton_);
    detailLayout->addLayout(actions);
    detailLayout->addStretch(1);
    splitter->addWidget(detail);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    splitter->setSizes({700, 380});
    root->addWidget(splitter, 1);

    connect(searchEdit_, &QLineEdit::textChanged, this, &LibraryView::onSearchChanged);
    connect(sortCombo_, &QComboBox::currentIndexChanged, this, &LibraryView::onSortChanged);
    connect(viewCombo_, &QComboBox::currentIndexChanged, this, &LibraryView::onViewModeChanged);
    connect(importFileButton_, &QPushButton::clicked, this, &LibraryView::onImportFile);
    connect(importDirButton_, &QPushButton::clicked, this, &LibraryView::onImportDirectory);
    connect(continueButton_, &QPushButton::clicked, this, &LibraryView::onContinueReading);
    connect(openButton_, &QPushButton::clicked, this, &LibraryView::onOpenSelected);
    connect(changeCoverButton_, &QPushButton::clicked, this, &LibraryView::onChangeCover);
    connect(coverSearchButton_, &QPushButton::clicked, this, &LibraryView::onCoverSearch);
    connect(restoreCoverButton_, &QPushButton::clicked, this, &LibraryView::onRestoreOriginalCover);
    connect(deleteButton_, &QPushButton::clicked, this, &LibraryView::onDeleteSelected);

    if (settings_) {
        const QString sort = settings_->librarySort();
        const int si = sortCombo_->findData(sort);
        if (si >= 0) {
            QSignalBlocker b(sortCombo_);
            sortCombo_->setCurrentIndex(si);
        }
        const QString viewMode = settings_->libraryViewMode();
        const int vi = viewCombo_->findData(viewMode);
        if (vi >= 0) {
            QSignalBlocker b(viewCombo_);
            viewCombo_->setCurrentIndex(vi);
        }
    }
}

QPixmap LibraryView::coverPixmapFor(const Book &book, int size) const
{
    QPixmap pix;
    if (!book.coverPath.isEmpty() && QFileInfo::exists(book.coverPath))
        pix.load(book.coverPath);
    if (pix.isNull())
        pix = QPixmap::fromImage(CoverManager::generateFallback(book.title, book.authors, 600));
    return pix.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QString LibraryView::coverSourceLabel(const QString &source) const
{
    if (source == QLatin1String("package"))
        return QStringLiteral("automatisch gevonden in het pakket");
    if (source == QLatin1String("title"))
        return QStringLiteral("afbeelding uit de titelpagina of NCC");
    if (source == QLatin1String("audio"))
        return QStringLiteral("ingesloten afbeelding in de audiometadata");
    if (source == QLatin1String("user"))
        return QStringLiteral("gekozen lokaal bestand");
    if (source == QLatin1String("google"))
        return QStringLiteral("gekozen via Google Afbeeldingen");
    if (source == QLatin1String("original"))
        return QStringLiteral("oorspronkelijke omslag");
    if (source == QLatin1String("generated"))
        return QStringLiteral("automatisch gegenereerde kaart");
    return source;
}

std::optional<Book> LibraryView::selectedBook() const
{
    QListWidgetItem *item = bookList_->currentItem();
    if (!item)
        return std::nullopt;
    const QString id = item->data(Qt::UserRole).toString();
    for (const Book &b : allBooks_) {
        if (b.id == id)
            return b;
    }
    return std::nullopt;
}

QString LibraryView::selectedBookId() const
{
    const auto b = selectedBook();
    return b ? b->id : QString();
}

QListWidget *LibraryView::bookListForTest() const
{
    return bookList_;
}

void LibraryView::refresh()
{
    if (!catalog_)
        return;
    const QString previouslySelected = selectedBookId();
    allBooks_ = catalog_->allBooks();
    updateContinueButton();
    rebuildList();
    if (!previouslySelected.isEmpty()) {
        for (int i = 0; i < bookList_->count(); ++i) {
            if (bookList_->item(i)->data(Qt::UserRole).toString() == previouslySelected) {
                bookList_->setCurrentRow(i);
                break;
            }
        }
    }
    updateDetail();
}

void LibraryView::updateContinueButton()
{
    if (!settings_) {
        continueButton_->setVisible(false);
        return;
    }
    const QString lastId = settings_->lastBookId();
    QString title;
    for (const Book &b : allBooks_) {
        if (b.id == lastId) {
            title = b.title;
            break;
        }
    }
    if (title.isEmpty()) {
        continueButton_->setVisible(false);
        continueButton_->setText(QString());
        return;
    }
    continueButton_->setText(QStringLiteral("Verder lezen: %1").arg(title));
    continueButton_->setAccessibleName(QStringLiteral("Verder lezen in %1").arg(title));
    continueButton_->setVisible(true);
}

void LibraryView::rebuildList()
{
    if (!bookList_)
        return;
    const QString filter = searchEdit_ ? searchEdit_->text().trimmed() : QString();
    const QString viewMode = viewCombo_ ? viewCombo_->currentData().toString() : QStringLiteral("grid");
    const bool grid = (viewMode != QLatin1String("list"));
    const QString sort = sortCombo_ ? sortCombo_->currentData().toString() : QStringLiteral("title");
    const QString lastBookId = settings_ ? settings_->lastBookId() : QString();

    shownBooks_.clear();
    for (const Book &b : allBooks_) {
        if (!filter.isEmpty()) {
            bool match = b.title.contains(filter, Qt::CaseInsensitive);
            if (!match) {
                for (const QString &a : b.authors) {
                    if (a.contains(filter, Qt::CaseInsensitive)) {
                        match = true;
                        break;
                    }
                }
            }
            if (!match)
                continue;
        }
        shownBooks_.append(b);
    }
    std::sort(shownBooks_.begin(), shownBooks_.end(), [&](const Book &a, const Book &b) {
        if (sort == QLatin1String("author")) {
            const QString aa = a.authors.isEmpty() ? QString() : a.authors.first();
            const QString ba = b.authors.isEmpty() ? QString() : b.authors.first();
            const int c = QString::localeAwareCompare(aa, ba);
            if (c != 0)
                return c < 0;
        } else if (sort == QLatin1String("recent")) {
            if (a.importDate != b.importDate)
                return a.importDate > b.importDate;
        } else if (sort == QLatin1String("lastread")) {
            const bool al = (a.id == lastBookId);
            const bool bl = (b.id == lastBookId);
            if (al != bl)
                return al;
            if (a.importDate != b.importDate)
                return a.importDate > b.importDate;
        }
        return naturalLess(a.title, b.title);
    });

    const QString keepId = selectedBookId();
    QSignalBlocker blocker(bookList_);
    bookList_->clear();
    bookList_->setViewMode(grid ? QListView::IconMode : QListView::ListMode);
    bookList_->setIconSize(grid ? QSize(160, 160) : QSize(64, 64));
    if (grid) {
        bookList_->setGridSize(QSize(210, 270));
        bookList_->setWordWrap(true);
        bookList_->setSpacing(8);
    } else {
        bookList_->setGridSize(QSize());
        bookList_->setWordWrap(false);
        bookList_->setSpacing(2);
    }
    for (const Book &b : shownBooks_) {
        const QString authors = b.authors.isEmpty() ? QStringLiteral("Onbekende auteur")
                                                    : b.authors.join(QStringLiteral(", "));
        QString text;
        if (grid)
            text = QStringLiteral("%1\n%2").arg(b.title, authors);
        else
            text = QStringLiteral("%1\n%2 — %3 — %4")
                       .arg(b.title, authors, humanType(b.type), formatClock(b.durationSeconds));
        auto *item = new QListWidgetItem(QIcon(coverPixmapFor(b, grid ? 160 : 64)), text, bookList_);
        item->setData(Qt::UserRole, b.id);
        const QString accessible = QStringLiteral("%1, %2, %3, %4")
                                       .arg(b.title, authors, humanType(b.type),
                                            formatClock(b.durationSeconds));
        item->setData(Qt::AccessibleTextRole, accessible);
        item->setData(Qt::AccessibleDescriptionRole,
                      b.warnings.isEmpty() ? QStringLiteral("Geen waarschuwingen")
                                           : QStringLiteral("%1 waarschuwingen").arg(b.warnings.size()));
        item->setToolTip(accessible);
        if (grid)
            item->setSizeHint(QSize(200, 250));
    }
    emptyLabel_->setVisible(shownBooks_.isEmpty());
    if (!shownBooks_.isEmpty()) {
        int rowToSelect = 0;
        if (!keepId.isEmpty()) {
            for (int i = 0; i < bookList_->count(); ++i) {
                if (bookList_->item(i)->data(Qt::UserRole).toString() == keepId) {
                    rowToSelect = i;
                    break;
                }
            }
        }
        bookList_->setCurrentRow(rowToSelect);
    }
    blocker.unblock();
    updateDetail();
}

void LibraryView::updateDetail()
{
    const auto opt = selectedBook();
    if (!opt.has_value()) {
        coverLabel_->setPixmap(QPixmap());
        coverLabel_->setText(QStringLiteral("Selecteer een boek"));
        coverLabel_->setAccessibleDescription(QStringLiteral("Geen boek geselecteerd"));
        titleLabel_->setText(QStringLiteral("Geen boek geselecteerd"));
        authorLabel_->clear();
        metaLabel_->clear();
        warningLabel_->clear();
        openButton_->setEnabled(false);
        changeCoverButton_->setEnabled(false);
        coverSearchButton_->setEnabled(false);
        restoreCoverButton_->setEnabled(false);
        deleteButton_->setEnabled(false);
        return;
    }
    const Book &b = *opt;
    openButton_->setEnabled(true);
    changeCoverButton_->setEnabled(true);
    coverSearchButton_->setEnabled(true);
    deleteButton_->setEnabled(true);
    restoreCoverButton_->setEnabled(!b.originalCoverPath.isEmpty() && QFileInfo::exists(b.originalCoverPath));

    coverLabel_->setPixmap(coverPixmapFor(b, 240));
    coverLabel_->setAccessibleDescription(QStringLiteral("Omslag van %1, bron: %2")
                                              .arg(b.title, coverSourceLabel(b.coverSource)));
    titleLabel_->setText(b.title);
    titleLabel_->setAccessibleDescription(QStringLiteral("Titel: %1").arg(b.title));
    authorLabel_->setText(b.authors.isEmpty() ? QStringLiteral("Onbekende auteur")
                                              : b.authors.join(QStringLiteral(", ")));
    authorLabel_->setAccessibleDescription(QStringLiteral("Auteur: %1").arg(authorLabel_->text()));
    QStringList meta;
    meta << QStringLiteral("Inhoudstype: %1 (%2)").arg(dtbTypeToString(b.type), humanType(b.type));
    meta << QStringLiteral("Duur: %1").arg(formatClock(b.durationSeconds));
    if (!b.language.isEmpty())
        meta << QStringLiteral("Taal: %1").arg(b.language);
    if (!b.publisher.isEmpty())
        meta << QStringLiteral("Uitgever: %1").arg(b.publisher);
    if (!b.narrator.isEmpty())
        meta << QStringLiteral("Voorlezer: %1").arg(b.narrator);
    if (!b.date.isEmpty())
        meta << QStringLiteral("Datum: %1").arg(b.date);
    meta << QStringLiteral("Geïmporteerd: %1").arg(b.importDate.toLocalTime().toString(QStringLiteral("dd-MM-yyyy HH:mm")));
    meta << QStringLiteral("Omslag: %1").arg(coverSourceLabel(b.coverSource));
    if (!b.setInfo.isEmpty())
        meta << QStringLiteral("Set: %1").arg(b.setInfo);
    if (!b.volumeLabel.isEmpty())
        meta << QStringLiteral("Volumeverwijzingen: %1").arg(b.volumeLabel);
    metaLabel_->setText(meta.join(QLatin1Char('\n')));
    metaLabel_->setAccessibleDescription(meta.join(QStringLiteral("; ")));
    if (!b.warnings.isEmpty()) {
        warningLabel_->setText(QStringLiteral("Let op: %1 waarschuwing%2 bij dit boek. "
                                              "Het boek is geopend met een waarschuwingsoverzicht.")
                                   .arg(b.warnings.size())
                                   .arg(b.warnings.size() == 1 ? QString() : QStringLiteral("en")));
    } else {
        warningLabel_->clear();
    }
    const QString progressText = QStringLiteral("Omslag wijzigen van %1").arg(b.title);
    changeCoverButton_->setAccessibleName(progressText);
    coverSearchButton_->setAccessibleName(QStringLiteral("Omslag zoeken voor %1").arg(b.title));
    restoreCoverButton_->setAccessibleName(QStringLiteral("Oorspronkelijke omslag van %1 herstellen").arg(b.title));
    deleteButton_->setAccessibleName(QStringLiteral("%1 verwijderen").arg(b.title));
}

void LibraryView::onSelectionChanged()
{
    updateDetail();
}

void LibraryView::onItemActivated(QListWidgetItem *item)
{
    if (!item)
        return;
    const QString id = item->data(Qt::UserRole).toString();
    if (id.isEmpty())
        return;
    if (settings_) {
        settings_->setLastBookId(id);
        settings_->sync();
    }
    emit openBookRequested(id, false);
}

void LibraryView::onOpenSelected()
{
    const auto b = selectedBook();
    if (!b.has_value())
        return;
    if (settings_) {
        settings_->setLastBookId(b->id);
        settings_->sync();
    }
    emit openBookRequested(b->id, false);
}

void LibraryView::onSearchChanged(const QString &)
{
    rebuildList();
}

void LibraryView::onSortChanged()
{
    if (settings_ && sortCombo_) {
        settings_->setLibrarySort(sortCombo_->currentData().toString());
        settings_->sync();
    }
    rebuildList();
}

void LibraryView::onViewModeChanged()
{
    if (settings_ && viewCombo_) {
        settings_->setLibraryViewMode(viewCombo_->currentData().toString());
        settings_->sync();
    }
    rebuildList();
}

void LibraryView::chooseImportFile()
{
    onImportFile();
}

void LibraryView::chooseImportDirectory()
{
    onImportDirectory();
}

void LibraryView::onImportFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("DAISY-bestand of ZIP importeren"), QString(),
        QStringLiteral("DAISY-archieven (*.zip);;Alle bestanden (*)"));
    if (!path.isEmpty())
        importPaths({path});
}

void LibraryView::onImportDirectory()
{
    const QString path = QFileDialog::getExistingDirectory(
        this, QStringLiteral("DAISY-map of gemount medium importeren"));
    if (!path.isEmpty())
        importPaths({path});
}

void LibraryView::handleDroppedPaths(const QStringList &paths)
{
    importPaths(paths);
}

void LibraryView::importPaths(const QStringList &paths)
{
    if (!importService_ || !catalog_ || paths.isEmpty() || importing_)
        return;
    importing_ = true;
    QStringList errors;
    QStringList successes;
    bool anyImported = false;
    QString lastImportedId;
    for (const QString &path : paths) {
        emit statusMessage(QStringLiteral("Bezig met importeren: %1").arg(QFileInfo(path).fileName()));
        // Repaint the status message without letting user input recurse into
        // another import operation while this one is still running.
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        const bool sourceIsZip = isZipFileSource(path);
        const ImportResult r = importService_->importPath(path, [this](const QStringList &titles) {
            return ImportChoiceDialog::choose(this, titles);
        });
        if (r.ok) {
            if (r.duplicate) {
                successes << (r.message.isEmpty() ? QStringLiteral("Boek staat al in de bibliotheek.") : r.message);
            } else {
                anyImported = true;
                if (!r.importedBookIds.isEmpty())
                    lastImportedId = r.importedBookIds.last();
                successes << (r.message.isEmpty() ? QStringLiteral("Boek geïmporteerd.") : r.message);
            }
            // The ZIP has been fully extracted into the library. Offer to remove the
            // original archive so it cannot be extracted again by accident.
            if (sourceIsZip && r.error.isEmpty() && !r.partialSelection && QFileInfo::exists(path)) {
                if (confirmDeleteSourceZip(this, path, r.duplicate)) {
                    if (QFile::remove(path)) {
                        successes << QStringLiteral("ZIP-bestand verwijderd.");
                    } else {
                        QMessageBox::warning(
                            this, QStringLiteral("ZIP-bestand niet verwijderd"),
                            QStringLiteral("Het ZIP-bestand kon niet worden verwijderd:\n\n%1")
                                .arg(QDir::toNativeSeparators(path)));
                    }
                }
            }
        } else if (r.cancelled) {
            successes << QStringLiteral("Importeren geannuleerd.");
        } else if (!r.error.isEmpty()) {
            errors << r.error;
        }
    }
    importing_ = false;
    if (anyImported)
        refresh();
    if (!lastImportedId.isEmpty()) {
        for (int i = 0; i < bookList_->count(); ++i) {
            if (bookList_->item(i)->data(Qt::UserRole).toString() == lastImportedId) {
                bookList_->setCurrentRow(i);
                break;
            }
        }
        updateDetail();
    }
    const QString successText = successes.join(QStringLiteral(" "));
    if (!successText.isEmpty())
        emit statusMessage(successText);
    if (!errors.isEmpty()) {
        const QString errorText = errors.join(QStringLiteral("\n"));
        emit statusMessage(QStringLiteral("Importeren mislukt: %1").arg(errorText));
        QMessageBox::warning(this, QStringLiteral("Importeren mislukt"),
                             QStringLiteral("Het importeren is niet gelukt:\n\n%1").arg(errorText));
    }
}

bool LibraryView::setCoverFromImage(const QString &bookId, const QImage &image, const QString &source,
                                    QString *error)
{
    if (!catalog_ || !covers_) {
        if (error)
            *error = QStringLiteral("bibliotheekdiensten zijn niet beschikbaar");
        return false;
    }
    auto bookOpt = catalog_->bookById(bookId);
    if (!bookOpt.has_value()) {
        if (error)
            *error = QStringLiteral("boek niet gevonden");
        return false;
    }
    Book book = *bookOpt;
    QString saved;
    QString err;
    if (!covers_->applyCoverImage(book, image, source, false, &saved, &err)) {
        if (error)
            *error = err;
        return false;
    }
    if (!catalog_->saveCoverInfo(book.id, saved, source, book.originalCoverPath, &err)) {
        if (error)
            *error = err;
        return false;
    }
    refresh();
    emit coverUpdated(book.id);
    emit statusMessage(QStringLiteral("Omslag opgeslagen."));
    return true;
}

bool LibraryView::restoreOriginalCoverFor(const QString &bookId, QString *error)
{
    if (!catalog_ || !covers_) {
        if (error)
            *error = QStringLiteral("bibliotheekdiensten zijn niet beschikbaar");
        return false;
    }
    const auto bookOpt = catalog_->bookById(bookId);
    if (!bookOpt.has_value()) {
        if (error)
            *error = QStringLiteral("boek niet gevonden");
        return false;
    }
    Book book = *bookOpt;
    QString saved;
    QString err;
    if (!covers_->restoreOriginalCover(book, &saved, &err)) {
        if (error)
            *error = err;
        return false;
    }
    if (!catalog_->saveCoverInfo(book.id, saved, QStringLiteral("original"), book.originalCoverPath, &err)) {
        if (error)
            *error = err;
        return false;
    }
    refresh();
    emit coverUpdated(book.id);
    emit statusMessage(QStringLiteral("Oorspronkelijke omslag hersteld."));
    return true;
}

void LibraryView::onChangeCover()
{
    const auto bookOpt = selectedBook();
    if (!bookOpt.has_value() || !covers_)
        return;
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Omslag kiezen"), QString(),
        QStringLiteral("Afbeeldingen (*.jpg *.jpeg *.png *.webp)"));
    if (path.isEmpty())
        return;
    QImage img;
    QString err;
    if (!CoverManager::loadValidatedImage(path, &img, &err)) {
        QMessageBox::warning(this, QStringLiteral("Ongeldige omslagafbeelding"),
                             QStringLiteral("De gekozen afbeelding kan niet als omslag worden gebruikt.\n\n%1")
                                 .arg(err));
        return;
    }
    CoverDialog dialog(img, bookOpt->title, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QImage edited = dialog.editedCover(600);
    if (!setCoverFromImage(bookOpt->id, edited, QStringLiteral("user"), &err)) {
        QMessageBox::warning(this, QStringLiteral("Omslag opslaan mislukt"), err);
    }
}

void LibraryView::onCoverSearch()
{
    const auto bookOpt = selectedBook();
    if (!bookOpt.has_value())
        return;
    emit coverSearchRequested(*bookOpt);
}

void LibraryView::onRestoreOriginalCover()
{
    const auto bookOpt = selectedBook();
    if (!bookOpt.has_value())
        return;
    if (bookOpt->originalCoverPath.isEmpty() || !QFileInfo::exists(bookOpt->originalCoverPath)) {
        QMessageBox::information(this, QStringLiteral("Geen oorspronkelijke omslag"),
                                 QStringLiteral("Voor dit boek is geen oorspronkelijke omslag bewaard."));
        return;
    }
    QString err;
    if (!restoreOriginalCoverFor(bookOpt->id, &err)) {
        QMessageBox::warning(this, QStringLiteral("Herstellen mislukt"), err);
    }
}

void LibraryView::onDeleteSelected()
{
    const auto bookOpt = selectedBook();
    if (!bookOpt.has_value() || !importService_)
        return;
    const QString title = bookOpt->title;
    const auto answer = QMessageBox::question(
        this, QStringLiteral("Boek verwijderen"),
        QStringLiteral("Weet u zeker dat u '%1' en de bijbehorende bestanden en omslag wilt verwijderen?\n\n"
                       "Deze actie kan niet ongedaan worden gemaakt.").arg(title),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;
    const QString id = bookOpt->id;
    const ImportResult r = importService_->removeBook(*bookOpt);
    if (!r.ok) {
        QMessageBox::warning(this, QStringLiteral("Verwijderen mislukt"), r.error);
        return;
    }
    if (settings_ && settings_->lastBookId() == id) {
        settings_->setLastBookId(QString());
        settings_->sync();
    }
    refresh();
    emit bookDeleted(id);
    emit statusMessage(QStringLiteral("Boek verwijderd: %1").arg(title));
}

void LibraryView::onContinueReading()
{
    if (!settings_)
        return;
    const QString id = settings_->lastBookId();
    if (id.isEmpty())
        return;
    for (const Book &b : allBooks_) {
        if (b.id == id) {
            emit openBookRequested(id, true);
            return;
        }
    }
}

} // namespace daisy

#include "ui/library_view.moc"
