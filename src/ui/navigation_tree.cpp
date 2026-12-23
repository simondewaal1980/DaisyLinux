#include "ui/navigation_tree.h"

#include <QBrush>
#include <QEvent>
#include <QHeaderView>
#include <QPalette>

namespace daisy {

static QString kindText(const NavNode &node)
{
    switch (node.kind) {
    case NavKind::Heading: {
        const int level = node.headingLevel > 0 ? node.headingLevel : node.level;
        QString text = QStringLiteral("Kop niveau %1").arg(level);
        if (node.classes.contains(QStringLiteral("chapter")))
            text += QStringLiteral(" (hoofdstuk)");
        else if (node.classes.contains(QStringLiteral("title")))
            text += QStringLiteral(" (titel)");
        return text;
    }
    case NavKind::Page:
        return QStringLiteral("Pagina");
    case NavKind::Special:
        return QStringLiteral("Bijzonder onderdeel");
    }
    return QStringLiteral("Onderdeel");
}

NavigationTree::NavigationTree(QWidget *parent)
    : QTreeWidget(parent)
{
    setObjectName(QStringLiteral("navigationTree"));
    setColumnCount(2);
    setHeaderLabels({QStringLiteral("Onderdeel"), QStringLiteral("Soort")});
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(0, QHeaderView::Stretch);
    header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    setRootIsDecorated(true);
    setAlternatingRowColors(true);
    setUniformRowHeights(true);
    setAccessibleName(QStringLiteral("Navigatieboom"));
    setAccessibleDescription(QStringLiteral("Koppen, paginamarkeringen en bijzondere onderdelen van het boek. "
                                            "Gebruik pijltjestoetsen en Enter om te navigeren."));
    setSelectionMode(QAbstractItemView::SingleSelection);
    connect(this, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item, int) {
        if (!item)
            return;
        const int id = item->data(0, Qt::UserRole).toInt();
        emit navigateRequested(id);
    });
    connect(this, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
        if (!item)
            return;
        const int id = item->data(0, Qt::UserRole).toInt();
        emit navigateRequested(id);
    });
}

void NavigationTree::clearTree()
{
    clear();
    nodes_.clear();
}

void NavigationTree::addNodeItem(const NavNode &node, const QVector<NavNode> &nodes,
                                 QTreeWidgetItem *parentItem)
{
    QString label = node.label;
    if (label.isEmpty())
        label = QStringLiteral("Naamloos onderdeel");
    QString kind = kindText(node);
    if (!node.local) {
        const QString volume = node.volumeLabel.isEmpty() ? QStringLiteral("ander deel") : node.volumeLabel;
        kind += QStringLiteral(" — niet lokaal: %1").arg(volume);
        label += QStringLiteral(" (niet lokaal)");
    }
    auto *item = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(this);
    item->setText(0, label);
    item->setText(1, kind);
    item->setData(0, Qt::UserRole, node.id);
    item->setData(0, Qt::AccessibleTextRole, label + QStringLiteral(", ") + kind);
    item->setToolTip(0, label + QStringLiteral(" — ") + kind);
    if (!node.local) {
        item->setData(0, Qt::UserRole + 1, true);
        item->setForeground(0, QBrush(palette().color(QPalette::Disabled, QPalette::Text)));
    }
    for (int childId : node.children) {
        if (childId >= 0 && childId < nodes.size())
            addNodeItem(nodes.at(childId), nodes, item);
    }
}

void NavigationTree::updateNonLocalColors()
{
    const QBrush brush(palette().color(QPalette::Disabled, QPalette::Text));
    QTreeWidgetItemIterator it(this);
    while (*it) {
        if ((*it)->data(0, Qt::UserRole + 1).toBool())
            (*it)->setForeground(0, brush);
        ++it;
    }
}

void NavigationTree::changeEvent(QEvent *event)
{
    QTreeWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange ||
        event->type() == QEvent::ApplicationPaletteChange) {
        updateNonLocalColors();
    }
}

void NavigationTree::setNavNodes(const QVector<NavNode> &nodes)
{
    nodes_ = nodes;
    clear();
    // Children vectors are authoritative; roots are nodes without a parent.
    for (const NavNode &node : nodes) {
        if (node.parent < 0)
            addNodeItem(node, nodes, nullptr);
    }
    // Defensive: if malformed data left nodes unreachable, add them as roots.
    for (const NavNode &node : nodes) {
        bool found = false;
        QTreeWidgetItemIterator it(this);
        while (*it) {
            if ((*it)->data(0, Qt::UserRole).toInt() == node.id) {
                found = true;
                break;
            }
            ++it;
        }
        if (!found)
            addNodeItem(node, nodes, nullptr);
    }
    expandAll();
}

void NavigationTree::setCurrentPhrase(int phraseIndex, const QVector<NavNode> &nodes)
{
    if (phraseIndex < 0)
        return;
    // Prefer a heading node, then a page/special node, matching the phrase.
    int targetId = -1;
    bool targetIsHeading = false;
    for (const NavNode &n : nodes) {
        if (!n.local || n.phraseIndex != phraseIndex)
            continue;
        if (n.isHeading() && !targetIsHeading) {
            targetId = n.id;
            targetIsHeading = true;
        } else if (targetId < 0) {
            targetId = n.id;
        }
    }
    if (targetId < 0)
        return;
    QTreeWidgetItemIterator it(this);
    while (*it) {
        if ((*it)->data(0, Qt::UserRole).toInt() == targetId) {
            if (currentItem() != *it) {
                setCurrentItem(*it);
                scrollToItem(*it, QAbstractItemView::PositionAtCenter);
            }
            return;
        }
        ++it;
    }
}

} // namespace daisy
