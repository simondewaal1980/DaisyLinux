#pragma once

#include <QDialog>

class QTableWidget;

namespace daisy {

class ShortcutsDialog : public QDialog {
    Q_OBJECT
public:
    explicit ShortcutsDialog(QWidget *parent = nullptr);
    static void showShortcuts(QWidget *parent);

private:
    QTableWidget *table_ = nullptr;
};

} // namespace daisy
