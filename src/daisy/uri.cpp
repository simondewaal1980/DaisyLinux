#include "daisy/uri.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUrl>

namespace daisy {

SplitHref splitHref(const QString &href)
{
    SplitHref result;
    QString s = href.trimmed();
    const int hash = s.indexOf(QLatin1Char('#'));
    if (hash >= 0) {
        result.fragment = s.mid(hash + 1);
        s = s.left(hash);
    }
    const int q = s.indexOf(QLatin1Char('?'));
    if (q >= 0) {
        result.query = s.mid(q + 1);
        s = s.left(q);
    }
    result.path = s;
    return result;
}

QString percentDecode(const QString &input)
{
    if (!input.contains(QLatin1Char('%')))
        return input;
    return QString::fromUtf8(QByteArray::fromPercentEncoding(input.toUtf8()));
}

QString normalizeBookPath(const QString &path, bool *escaped, bool *absolute)
{
    if (escaped)
        *escaped = false;
    if (absolute)
        *absolute = false;
    QString p = path;
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (p.startsWith(QLatin1Char('/'))) {
        if (absolute)
            *absolute = true;
        // A leading slash is interpreted as book-root relative, never host-root relative.
        p.remove(0, 1);
    }
    // Reject drive letters / schemes that survived normalization.
    if (p.size() >= 2 && p.at(1) == QLatin1Char(':') && p.at(0).isLetter()) {
        if (escaped)
            *escaped = true;
        return QString();
    }
    const QStringList parts = p.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QStringList out;
    for (const QString &part : parts) {
        if (part == QLatin1String("."))
            continue;
        if (part == QLatin1String("..")) {
            if (out.isEmpty()) {
                if (escaped)
                    *escaped = true;
                return QString();
            }
            out.removeLast();
            continue;
        }
        // NUL and control characters cannot appear in safe paths.
        bool bad = false;
        for (const QChar c : part) {
            if (c.unicode() < 0x20) {
                bad = true;
                break;
            }
        }
        if (bad) {
            if (escaped)
                *escaped = true;
            return QString();
        }
        out << part;
    }
    return out.join(QLatin1Char('/'));
}

static bool hasScheme(const QString &href)
{
    static const QRegularExpression schemeRe(QStringLiteral("^[A-Za-z][A-Za-z0-9+.-]*:"));
    // A single letter followed by ':' is a Windows drive letter, not a network scheme.
    const auto m = schemeRe.match(href);
    if (!m.hasMatch())
        return false;
    return !(m.capturedLength() == 2);
}

QString findCaseInsensitiveFile(const QString &bookRoot, const QString &relPath)
{
    if (relPath.isEmpty())
        return QString();
    QDir root(bookRoot);
    const QString exact = root.absoluteFilePath(relPath);
    if (QFileInfo::exists(exact) && pathIsInsideRoot(bookRoot, exact))
        return relPath;

    const QStringList parts = relPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QString currentRel;
    QString currentAbs = bookRoot;
    for (int i = 0; i < parts.size(); ++i) {
        const QString &part = parts.at(i);
        QDir dir(currentAbs);
        QString match;
        if (dir.exists(part)) {
            match = part;
        } else {
            const QStringList entries = dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
            const QString lower = part.toLower();
            for (const QString &e : entries) {
                if (e.toLower() == lower) {
                    if (!match.isEmpty() && match != e) {
                        // Ambiguous case-only duplicates: prefer deterministic natural order,
                        // callers cannot rely on randomized directory order.
                        if (e < match)
                            match = e;
                    } else {
                        match = e;
                    }
                }
            }
        }
        if (match.isEmpty())
            return QString();
        currentRel = currentRel.isEmpty() ? match : currentRel + QLatin1Char('/') + match;
        currentAbs = QDir(currentAbs).absoluteFilePath(match);
    }
    if (!pathIsInsideRoot(bookRoot, currentAbs))
        return QString();
    return currentRel;
}

bool pathIsInsideRoot(const QString &root, const QString &candidate)
{
    const QString canonicalRoot = QFileInfo(root).canonicalFilePath();
    const QString canonicalCandidate = QFileInfo(candidate).canonicalFilePath();
    if (canonicalRoot.isEmpty() || canonicalCandidate.isEmpty())
        return false;
    if (canonicalCandidate == canonicalRoot)
        return true;
    return canonicalCandidate.startsWith(canonicalRoot + QLatin1Char('/'));
}

UriResolution resolveBookUri(const QString &bookRoot, const QString &baseDocRel,
                             const QString &href, bool mustExist)
{
    UriResolution res;

    SplitHref split = splitHref(href);
    QString rawPath = split.path;
    res.fragment = percentDecode(split.fragment);

    if (rawPath.isEmpty()) {
        // Same-document fragment reference.
        res.ok = true;
        res.relPath = baseDocRel;
        res.exists = QFileInfo::exists(QDir(bookRoot).absoluteFilePath(baseDocRel));
        return res;
    }

    if (rawPath.startsWith(QLatin1String("//")) || hasScheme(rawPath)) {
        res.external = true;
        res.error = QStringLiteral("externe URI niet toegestaan in boekpakket: %1").arg(href);
        return res;
    }

    rawPath.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QString decoded = percentDecode(rawPath);

    bool absolute = false;
    bool escaped = false;
    QString combined;
    if (decoded.startsWith(QLatin1Char('/'))) {
        combined = normalizeBookPath(decoded, &escaped, &absolute);
    } else {
        QString baseDir;
        const int slash = baseDocRel.lastIndexOf(QLatin1Char('/'));
        if (slash >= 0)
            baseDir = baseDocRel.left(slash);
        combined = normalizeBookPath(baseDir.isEmpty() ? decoded : baseDir + QLatin1Char('/') + decoded,
                                     &escaped, &absolute);
    }
    if (escaped || combined.isEmpty()) {
        res.escapedRoot = true;
        res.error = QStringLiteral("pad buiten de boekmap geweigerd: %1").arg(href);
        return res;
    }
    res.relPath = combined;
    const QString found = findCaseInsensitiveFile(bookRoot, combined);
    if (!found.isEmpty()) {
        res.exists = true;
        res.relPath = found;
        res.ok = true;
        return res;
    }
    res.exists = false;
    if (mustExist) {
        res.ok = false;
        res.error = QStringLiteral("bestand niet gevonden in boekpakket: %1").arg(combined);
    } else {
        res.ok = true;
    }
    return res;
}

} // namespace daisy
