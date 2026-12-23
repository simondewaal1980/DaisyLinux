#pragma once

#include "core/models.h"

#include <QHash>
#include <QSet>
#include <QTreeWidget>
#include <QVector>

class QEvent;

namespace daisy {

class NavigationTree : public QTreeWidget {
    Q_OBJECT
public:
    explicit NavigationTree(QWidget *parent = nullptr);

    void setNavNodes(const QVector<NavNode> &nodes);
    void setCurrentPhrase(int phraseIndex, const QVector<NavNode> &nodes);
    void clearTree();

signals:
    void navigateRequested(int navNodeId);

protected:
    void changeEvent(QEvent *event) override;

private:
    void addNodeItem(const NavNode &node, const QVector<NavNode> &nodes,
                     QTreeWidgetItem *parentItem, QSet<int> *visiting = nullptr);
    void updateNonLocalColors();
    QVector<NavNode> nodes_;
    QHash<int, QTreeWidgetItem *> itemsById_;
};

} // namespace daisy
