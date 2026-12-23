#pragma once

#include "core/models.h"
#include "library/catalog.h"
#include "library/cover_manager.h"
#include "library/import_service.h"
#include "library/settings.h"

#include <QImage>
#include <QList>
#include <QVector>
#include <QWidget>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QListWidget;
class QListWidgetItem;

namespace daisy {

class BookListWidget;

class LibraryView : public QWidget {
    Q_OBJECT
public:
    LibraryView(Catalog *catalog, CoverManager *covers, ImportService *importService,
                Settings *settings, QWidget *parent = nullptr);

    void refresh();
    void importPaths(const QStringList &paths);
    void chooseImportFile();
    void chooseImportDirectory();
    QString selectedBookId() const;
    bool setCoverFromImage(const QString &bookId, const QImage &image, const QString &source,
                           QString *error = nullptr);
    bool restoreOriginalCoverFor(const QString &bookId, QString *error = nullptr);
    QListWidget *bookListForTest() const;

signals:
    void openBookRequested(const QString &bookId, bool resume);
    void coverSearchRequested(const Book &book);
    void bookDeleted(const QString &bookId);
    void coverUpdated(const QString &bookId);
    void statusMessage(const QString &message);

private slots:
    void onSelectionChanged();
    void onItemActivated(QListWidgetItem *item);
    void onImportFile();
    void onImportDirectory();
    void onOpenSelected();
    void onDeleteSelected();
    void onChangeCover();
    void onCoverSearch();
    void onRestoreOriginalCover();
    void onSearchChanged(const QString &text);
    void onSortChanged();
    void onViewModeChanged();
    void onContinueReading();

private:
    void buildUi();
    void rebuildList();
    void updateDetail();
    void updateContinueButton();
    std::optional<Book> selectedBook() const;
    QPixmap coverPixmapFor(const Book &book, int size) const;
    QString coverSourceLabel(const QString &source) const;
    void handleDroppedPaths(const QStringList &paths);

    Catalog *catalog_ = nullptr;
    CoverManager *covers_ = nullptr;
    ImportService *importService_ = nullptr;
    Settings *settings_ = nullptr;

    QVector<Book> allBooks_;
    QVector<Book> shownBooks_;
    bool importing_ = false;

    QLineEdit *searchEdit_ = nullptr;
    QComboBox *sortCombo_ = nullptr;
    QComboBox *viewCombo_ = nullptr;
    QPushButton *importFileButton_ = nullptr;
    QPushButton *importDirButton_ = nullptr;
    QPushButton *continueButton_ = nullptr;
    QLabel *emptyLabel_ = nullptr;
    BookListWidget *bookList_ = nullptr;

    QLabel *coverLabel_ = nullptr;
    QLabel *titleLabel_ = nullptr;
    QLabel *authorLabel_ = nullptr;
    QLabel *metaLabel_ = nullptr;
    QLabel *warningLabel_ = nullptr;
    QPushButton *openButton_ = nullptr;
    QPushButton *changeCoverButton_ = nullptr;
    QPushButton *coverSearchButton_ = nullptr;
    QPushButton *restoreCoverButton_ = nullptr;
    QPushButton *deleteButton_ = nullptr;
};

} // namespace daisy
