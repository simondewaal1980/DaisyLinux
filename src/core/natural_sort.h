#pragma once

#include <QString>
#include <QStringList>

namespace daisy {

/// Case-insensitive natural comparison: "chapter2.smil" sorts before "chapter10.smil".
bool naturalLess(const QString &a, const QString &b);
bool naturalLessPath(const QString &a, const QString &b);
void naturalSort(QStringList &list);

} // namespace daisy
