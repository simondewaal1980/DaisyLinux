#include "ui/shortcuts_dialog.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace daisy {

ShortcutsDialog::ShortcutsDialog(QWidget *parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("shortcutsDialog"));
    setWindowTitle(QStringLiteral("Sneltoetsen"));
    setModal(true);
    resize(620, 520);

    auto *layout = new QVBoxLayout(this);
    auto *intro = new QLabel(
        QStringLiteral("Sneltoetsen in de lezer. Ze zijn uitgeschakeld wanneer een tekstveld of de browser focus heeft."),
        this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    table_ = new QTableWidget(this);
    table_->setObjectName(QStringLiteral("shortcutsTable"));
    table_->setAccessibleName(QStringLiteral("Overzicht van sneltoetsen"));
    table_->setColumnCount(2);
    table_->setHorizontalHeaderLabels({QStringLiteral("Sneltoets"), QStringLiteral("Actie")});
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setTabKeyNavigation(false);
    table_->setShowGrid(true);

    const QVector<QPair<QString, QString>> shortcuts = {
        {QStringLiteral("Spatie"), QStringLiteral("Afspelen of pauzeren")},
        {QStringLiteral("Pijl links / omlaag"), QStringLiteral("Vorige passage")},
        {QStringLiteral("Pijl rechts / omhoog"), QStringLiteral("Volgende passage")},
        {QStringLiteral("PageUp"), QStringLiteral("Vorige kop")},
        {QStringLiteral("PageDown"), QStringLiteral("Volgende kop")},
        {QStringLiteral("Shift+PageUp / PageDown"), QStringLiteral("Vorige/volgende kop van hetzelfde of hoger niveau")},
        {QStringLiteral("Ctrl+PageUp"), QStringLiteral("Vorige pagina")},
        {QStringLiteral("Ctrl+PageDown"), QStringLiteral("Volgende pagina")},
        {QStringLiteral("Alt+Pijl links / Alt+Pijl rechts"),
         QStringLiteral("Tijdsprong terug of vooruit (30 seconden tot 5 minuten, gekozen in de bedieningsbalk)")},
        {QStringLiteral("B"), QStringLiteral("Handmatige bladwijzer toevoegen op de huidige positie")},
        {QStringLiteral("F"), QStringLiteral("Tekst volgen aan- of uitzetten")},
        {QStringLiteral("[ / ]"), QStringLiteral("Afspeelsnelheid lager of hoger")},
        {QStringLiteral("M"), QStringLiteral("Geluid dempen of weer aanzetten")},
        {QStringLiteral("Escape"), QStringLiteral("Terug naar de bibliotheek")},
        {QStringLiteral("F1"), QStringLiteral("Dit sneltoetsenoverzicht tonen")},
        {QStringLiteral("Ctrl+1"), QStringLiteral("Naar de bibliotheek")},
        {QStringLiteral("Ctrl+2"), QStringLiteral("Naar de lezer")},
        {QStringLiteral("Ctrl+3"), QStringLiteral("Naar de online bibliotheek")},
    };
    table_->setRowCount(shortcuts.size());
    for (int i = 0; i < shortcuts.size(); ++i) {
        auto *keyItem = new QTableWidgetItem(shortcuts.at(i).first);
        auto *actionItem = new QTableWidgetItem(shortcuts.at(i).second);
        keyItem->setFlags(keyItem->flags() & ~Qt::ItemIsEditable);
        actionItem->setFlags(actionItem->flags() & ~Qt::ItemIsEditable);
        keyItem->setData(Qt::AccessibleTextRole, shortcuts.at(i).first + QStringLiteral(", ") + shortcuts.at(i).second);
        table_->setItem(i, 0, keyItem);
        table_->setItem(i, 1, actionItem);
    }
    table_->resizeRowsToContents();
    layout->addWidget(table_, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    if (QPushButton *close = buttons->button(QDialogButtonBox::Close)) {
        close->setText(QStringLiteral("Sluiten"));
        close->setAccessibleName(QStringLiteral("Sneltoetsen sluiten"));
        close->setDefault(true);
    }
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

void ShortcutsDialog::showShortcuts(QWidget *parent)
{
    ShortcutsDialog dialog(parent);
    dialog.exec();
}

} // namespace daisy
