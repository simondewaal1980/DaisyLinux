#pragma once

#include <QDialog>
#include <QList>
#include <QStringList>

class QListWidget;
class QPushButton;

namespace daisy {

/// Multi-select dialog shown when an archive contains several DAISY books.
/// The user chooses which books to import; cancelling returns an empty list.
class ImportChoiceDialog : public QDialog {
    Q_OBJECT
public:
    explicit ImportChoiceDialog(const QStringList &titles, QWidget *parent = nullptr);

    QList<int> selectedIndices() const;

    /// Convenience helper used by the import chooser callback.
    static QList<int> choose(QWidget *parent, const QStringList &titles);

private:
    QListWidget *list_ = nullptr;
    QPushButton *importButton_ = nullptr;
};

} // namespace daisy
