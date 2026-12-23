#include "core/clock.h"

#include <QRegularExpression>
#include <cmath>

namespace daisy {

bool parseClockValue(const QString &text, double *seconds, QString *error)
{
    if (seconds)
        *seconds = 0.0;
    QString s = text.trimmed();
    if (s.isEmpty()) {
        if (error)
            *error = QStringLiteral("lege klokwaarde");
        return false;
    }
    if (s.startsWith(QLatin1String("npt="), Qt::CaseInsensitive))
        s = s.mid(4).trimmed();
    if (s.isEmpty()) {
        if (error)
            *error = QStringLiteral("lege klokwaarde na npt=");
        return false;
    }
    if (s.startsWith(QLatin1Char('-'))) {
        if (error)
            *error = QStringLiteral("negatieve klokwaarde");
        return false;
    }

    if (s.contains(QLatin1Char(':'))) {
        const QStringList parts = s.split(QLatin1Char(':'));
        if (parts.size() < 2 || parts.size() > 3) {
            if (error)
                *error = QStringLiteral("ongeldige klokwaarde '%1'").arg(text);
            return false;
        }
        double total = 0.0;
        for (int i = 0; i < parts.size(); ++i) {
            bool ok = false;
            const QString p = parts.at(i).trimmed();
            const double v = p.toDouble(&ok);
            if (!ok || v < 0.0 || std::isnan(v) || std::isinf(v)) {
                if (error)
                    *error = QStringLiteral("ongeldige klokwaarde '%1'").arg(text);
                return false;
            }
            if (i > 0 && v >= 60.0) {
                if (error)
                    *error = QStringLiteral("minuten/seconden buiten bereik in '%1'").arg(text);
                return false;
            }
            if (i == 0 && parts.size() == 2 && v >= 60.0) {
                // mm:ss allows more than 59 minutes only in the leading field;
                // for two fields the first is minutes, so any non-negative value is fine.
            }
            total = total * 60.0 + v;
        }
        if (!std::isfinite(total) || total > kMaxClockSeconds) {
            if (error)
                *error = QStringLiteral("klokwaarde buiten bereik in '%1'").arg(text);
            return false;
        }
        if (seconds)
            *seconds = total;
        return true;
    }

    static const QRegularExpression re(
        QStringLiteral("^([0-9]+(?:[.,][0-9]+)?)\\s*([a-zA-Z]*)$"));
    const QRegularExpressionMatch m = re.match(s);
    if (!m.hasMatch()) {
        if (error)
            *error = QStringLiteral("ongeldige klokwaarde '%1'").arg(text);
        return false;
    }
    QString number = m.captured(1);
    number.replace(QLatin1Char(','), QLatin1Char('.'));
    bool ok = false;
    const double value = number.toDouble(&ok);
    if (!ok || std::isnan(value) || std::isinf(value) || value < 0.0) {
        if (error)
            *error = QStringLiteral("ongeldige klokwaarde '%1'").arg(text);
        return false;
    }
    const QString unit = m.captured(2).toLower();
    double factor = 1.0;
    if (unit.isEmpty() || unit == QLatin1String("s") || unit == QLatin1String("sec")) {
        factor = 1.0;
    } else if (unit == QLatin1String("ms")) {
        factor = 0.001;
    } else if (unit == QLatin1String("min")) {
        factor = 60.0;
    } else if (unit == QLatin1String("h")) {
        factor = 3600.0;
    } else {
        if (error)
            *error = QStringLiteral("onbekende tijdseenheid in '%1'").arg(text);
        return false;
    }
    const double total = value * factor;
    if (!std::isfinite(total) || total > kMaxClockSeconds) {
        if (error)
            *error = QStringLiteral("klokwaarde buiten bereik in '%1'").arg(text);
        return false;
    }
    if (seconds)
        *seconds = total;
    return true;
}

QString formatClock(double seconds, bool forceHours)
{
    if (!std::isfinite(seconds) || seconds < 0.0)
        seconds = 0.0;
    // Keep hostile or corrupted metadata from overflowing the qint64 conversion.
    if (seconds > 1.0e15)
        seconds = 1.0e15;
    const qint64 total = static_cast<qint64>(std::floor(seconds + 0.5));
    const qint64 h = total / 3600;
    const qint64 m = (total % 3600) / 60;
    const qint64 s = total % 60;
    if (h > 0 || forceHours)
        return QStringLiteral("%1:%2:%3")
            .arg(h)
            .arg(m, 2, 10, QLatin1Char('0'))
            .arg(s, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

} // namespace daisy
