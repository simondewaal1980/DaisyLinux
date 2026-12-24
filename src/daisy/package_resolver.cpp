#include "daisy/package_resolver.h"

#include "core/natural_sort.h"
#include "daisy/encoding.h"
#include "daisy/ncc_parser.h"
#include "daisy/uri.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>

namespace daisy {

static bool isIgnoredPath(const QString &rel)
{
    const QStringList parts = rel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        if (p.startsWith(QLatin1Char('.')))
            return true;
        if (p.compare(QLatin1String("__MACOSX"), Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

QStringList findBookRoots(const QString &dir)
{
    QStringList roots;
    QSet<QString> seen;
    QDir base(dir);
    if (!base.exists())
        return roots;

    // Prefer a root-level ncc.html: a package whose root is already the DTB directory.
    const QString rootNcc = findCaseInsensitiveFile(dir, QStringLiteral("ncc.html"));
    if (!rootNcc.isEmpty() && rootNcc.compare(QLatin1String("ncc.html"), Qt::CaseInsensitive) == 0) {
        roots << QDir::cleanPath(dir);
        return roots;
    }

    QDirIterator it(dir, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString abs = it.filePath();
        const QString rel = base.relativeFilePath(abs);
        if (isIgnoredPath(rel))
            continue;
        if (QFileInfo(abs).fileName().compare(QLatin1String("ncc.html"), Qt::CaseInsensitive) != 0)
            continue;
        const QString root = QDir::cleanPath(QFileInfo(abs).absolutePath());
        const QString key = root.toLower();
        if (!seen.contains(key)) {
            seen.insert(key);
            roots << root;
        }
    }
    std::sort(roots.begin(), roots.end(), [&](const QString &a, const QString &b) {
        return naturalLess(base.relativeFilePath(a), base.relativeFilePath(b));
    });
    return roots;
}

PackageKind sniffPackageKind(const QString &dir)
{
    QDir base(dir);
    // EPUB mimetype file.
    QFile mimetype(base.absoluteFilePath(QStringLiteral("mimetype")));
    if (mimetype.open(QIODevice::ReadOnly)) {
        const QByteArray m = mimetype.read(200).trimmed();
        if (m == "application/epub+zip")
            return PackageKind::Epub;
    }
    if (QFileInfo::exists(base.absoluteFilePath(QStringLiteral("META-INF/container.xml"))))
        return PackageKind::Epub;

    // DAISY 3 / DTBook packages use .opf + .ncx and no ncc.html.
    QDirIterator it(dir, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    bool hasOpc = false;
    bool hasNcc = false;
    bool hasNcx = false;
    while (it.hasNext()) {
        it.next();
        const QString rel = base.relativeFilePath(it.filePath());
        if (isIgnoredPath(rel))
            continue;
        const QString name = QFileInfo(it.filePath()).fileName().toLower();
        if (name == QLatin1String("ncc.html"))
            hasNcc = true;
        else if (name.endsWith(QLatin1String(".opf")))
            hasOpc = true;
        else if (name.endsWith(QLatin1String(".ncx")))
            hasNcx = true;
    }
    if (hasNcc)
        return PackageKind::Daisy202;
    if (hasOpc || hasNcx)
        return PackageKind::Daisy3;
    return PackageKind::Unknown;
}

static QString readNccTitle(const QString &nccAbs)
{
    QFile f(nccAbs);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    const QByteArray bytes = f.readAll();
    const QString html = decodeNccBytes(bytes);
    // Cheap title extraction via the real NCC parser on a synthetic minimal root.
    const QString root = QFileInfo(nccAbs).absolutePath();
    const NccData ncc = parseNcc(html, root, QStringLiteral("ncc.html"));
    return ncc.meta.title;
}

PackageAnalysis analyzePackageDirectory(const QString &dir)
{
    PackageAnalysis a;
    QFileInfo fi(dir);
    if (!fi.exists() || !fi.isDir()) {
        a.error = QStringLiteral("de opgegeven map bestaat niet");
        return a;
    }

    // A root-level ncc.html always wins (even when nested folders also exist).
    // Check it before sniffing the package kind so normal books avoid a full
    // recursive directory scan during import.
    const QString rootNcc = findCaseInsensitiveFile(dir, QStringLiteral("ncc.html"));
    if (!rootNcc.isEmpty() && rootNcc.compare(QLatin1String("ncc.html"), Qt::CaseInsensitive) == 0) {
        a.ok = true;
        a.kind = PackageKind::Daisy202;
        a.rootDir = QDir::cleanPath(dir);
        a.nccRelPath = rootNcc;
        return a;
    }

    a.kind = sniffPackageKind(dir);
    const QStringList roots = findBookRoots(dir);
    if (roots.isEmpty()) {
        if (a.kind == PackageKind::Epub) {
            a.error = QStringLiteral("Dit is een EPUB-bestand. EPUB wordt niet ondersteund; "
                                     "alleen DAISY 2.02-boeken kunnen worden geïmporteerd.");
        } else if (a.kind == PackageKind::Daisy3) {
            a.error = QStringLiteral("Dit lijkt een DAISY 3/DTBook-pakket. Alleen DAISY 2.02 wordt ondersteund.");
        } else {
            a.error = QStringLiteral("Geen bruikbaar DAISY 2.02-pakket gevonden (ncc.html ontbreekt).");
        }
        return a;
    }

    if (roots.size() == 1) {
        a.ok = true;
        a.kind = PackageKind::Daisy202;
        a.rootDir = roots.first();
        a.nccRelPath = findCaseInsensitiveFile(a.rootDir, QStringLiteral("ncc.html"));
        return a;
    }

    // Several DTB directories: caller must let the user choose.
    a.candidateRoots = roots;
    for (const QString &root : roots) {
        const QString nccRel = findCaseInsensitiveFile(root, QStringLiteral("ncc.html"));
        QString title;
        if (!nccRel.isEmpty())
            title = readNccTitle(QDir(root).absoluteFilePath(nccRel));
        if (title.isEmpty())
            title = QFileInfo(root).fileName();
        a.candidateTitles << title;
    }
    a.kind = PackageKind::Daisy202;
    a.ok = true;
    a.error.clear();
    return a;
}

} // namespace daisy
