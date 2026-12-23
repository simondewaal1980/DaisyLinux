#include "core/natural_sort.h"

#include <algorithm>

namespace daisy {

static bool naturalLessRec(const QString &a, const QString &b, int ia, int ib)
{
    const int na = a.size();
    const int nb = b.size();
    while (ia < na && ib < nb) {
        const QChar ca = a.at(ia);
        const QChar cb = b.at(ib);
        if (ca.isDigit() && cb.isDigit()) {
            int sa = ia;
            int sb = ib;
            while (sa < na && a.at(sa) == QLatin1Char('0'))
                ++sa;
            while (sb < nb && b.at(sb) == QLatin1Char('0'))
                ++sb;
            int ea = sa;
            int eb = sb;
            while (ea < na && a.at(ea).isDigit())
                ++ea;
            while (eb < nb && b.at(eb).isDigit())
                ++eb;
            const int la = ea - sa;
            const int lb = eb - sb;
            if (la != lb)
                return la < lb;
            const QString da = a.mid(sa, la);
            const QString db = b.mid(sb, lb);
            if (da != db)
                return da < db;
            // Leading zeros: shorter (fewer zeros) first for determinism.
            const int za = sa - ia;
            const int zb = sb - ib;
            if (za != zb)
                return za < zb;
            ia = ea;
            ib = eb;
            continue;
        }
        const QChar la = ca.toLower();
        const QChar lb = cb.toLower();
        if (la != lb)
            return la < lb;
        ++ia;
        ++ib;
    }
    if (ia != na || ib != nb)
        return (na - ia) < (nb - ib);
    return a < b; // stable tie-breaker with case
}

bool naturalLess(const QString &a, const QString &b)
{
    if (a == b)
        return false;
    return naturalLessRec(a, b, 0, 0);
}

bool naturalLessPath(const QString &a, const QString &b)
{
    return naturalLess(a, b);
}

void naturalSort(QStringList &list)
{
    std::sort(list.begin(), list.end(), naturalLess);
}

} // namespace daisy
