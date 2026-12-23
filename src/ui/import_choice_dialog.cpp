#include "ui/import_choice_dialog.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace daisy {

ImportChoiceDialog::ImportChoiceDialog(const QStringList &titles, QWidget *parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("importChoiceDialog"));
    setWindowTitle(QStringLiteral("Meerdere boeken gevonden"));
    setModal(true);
    resize(520, 360);

    auto *layout = new QVBoxLayout(this);
    auto *intro = new QLabel(
        QStringLiteral("Dit archief bevat meerdere DAISY-boeken. Vink de boeken aan die u wilt importeren."),
        this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("importChoiceList"));
    list_->setAccessibleName(QStringLiteral("Beschikbare boeken in het archief"));
    list_->setAccessibleDescription(QStringLiteral("Vink een of meer boeken aan en kies daarna Importeren."));
    for (int i = 0; i < titles.size(); ++i) {
        const QString title = titles.at(i).trimmed().isEmpty()
                                  ? QStringLiteral("Boek %1").arg(i + 1)
                                  : titles.at(i);
        auto *item = new QListWidgetItem(QStringLiteral("%1 (boek %2)").arg(title).arg(i + 1), list_);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        item->setCheckState(Qt::Unchecked);
        item->setData(Qt::UserRole, i);
        item->setData(Qt::AccessibleTextRole, title);
    }
    layout->addWidget(list_, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    importButton_ = buttons->button(QDialogButtonBox::Ok);
    if (importButton_) {
        importButton_->setText(QStringLiteral("Importeren"));
        importButton_->setAccessibleName(QStringLiteral("Geselecteerde boeken importeren"));
    }
    if (QPushButton *cancel = buttons->button(QDialogButtonBox::Cancel)) {
        cancel->setText(QStringLiteral("Annuleren"));
        cancel->setAccessibleName(QStringLiteral("Annuleren"));
    }
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(list_, &QListWidget::itemChanged, this, [this]() {
        if (!importButton_)
            return;
        bool any = false;
        for (int i = 0; i < list_->count(); ++i) {
            if (list_->item(i)->checkState() == Qt::Checked) {
                any = true;
                break;
            }
        }
        importButton_->setEnabled(any);
    });
    if (importButton_)
        importButton_->setEnabled(false);
}

QList<int> ImportChoiceDialog::selectedIndices() const
{
    QList<int> out;
    for (int i = 0; i < list_->count(); ++i) {
        QListWidgetItem *item = list_->item(i);
        if (item->checkState() == Qt::Checked)
            out << item->data(Qt::UserRole).toInt();
    }
    return out;
}

QList<int> ImportChoiceDialog::choose(QWidget *parent, const QStringList &titles)
{
    ImportChoiceDialog dialog(titles, parent);
    if (dialog.exec() != QDialog::Accepted)
        return {};
    return dialog.selectedIndices();
}

} // namespace daisy
