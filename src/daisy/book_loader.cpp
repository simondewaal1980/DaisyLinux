#include "daisy/book_loader.h"

#include "core/natural_sort.h"
#include "daisy/encoding.h"
#include "daisy/package_resolver.h"
#include "daisy/uri.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <algorithm>

namespace daisy {

static QString cleanRel(const QString &rel)
{
    QString r = rel;
    r.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return r;
}

static bool ignoredRel(const QString &rel)
{
    const QStringList parts = rel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        if (p.startsWith(QLatin1Char('.')) || p.compare(QLatin1String("__MACOSX"), Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

QString computeBookContentHash(const QString &bookRoot)
{
    QDir root(bookRoot);
    QStringList rels;
    QDirIterator it(bookRoot, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString rel = root.relativeFilePath(it.filePath());
        if (ignoredRel(rel))
            continue;
        rels << cleanRel(rel);
    }
    std::sort(rels.begin(), rels.end(), naturalLess);

    QCryptographicHash hash(QCryptographicHash::Sha256);
    static const QSet<QString> textExt = {
        QStringLiteral("html"), QStringLiteral("htm"), QStringLiteral("xhtml"),
        QStringLiteral("xml"), QStringLiteral("smil"), QStringLiteral("css"),
        QStringLiteral("txt"), QStringLiteral("opf"), QStringLiteral("ncx"),
        QStringLiteral("svg"), QStringLiteral("opf"),
    };
    for (const QString &rel : rels) {
        const QString abs = root.absoluteFilePath(rel);
        QFileInfo fi(abs);
        QFile f(abs);
        // Include relative path (case-insensitive content identity) and size.
        hash.addData(rel.toLower().toUtf8());
        hash.addData(QByteArrayView("\0", 1));
        hash.addData(QByteArray::number(fi.size()));
        hash.addData(QByteArrayView("\0", 1));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QString ext = fi.suffix().toLower();
        if (textExt.contains(ext)) {
            const QByteArray data = f.readAll();
            if (ext == QLatin1String("html") || ext == QLatin1String("htm") ||
                ext == QLatin1String("xhtml") || ext == QLatin1String("xml") ||
                ext == QLatin1String("smil") || ext == QLatin1String("ncx") ||
                ext == QLatin1String("opf")) {
                // Decode text to normalize encoding differences in the fingerprint.
                QString text = decodeTextBytes(data);
                text = text.simplified();
                hash.addData(text.toUtf8());
            } else {
                hash.addData(data);
            }
        } else {
            // Large binary assets: hash sampled head and tail plus size, which is enough
            // to distinguish books without reading gigabytes during import.
            const QByteArray head = f.read(32 * 1024);
            hash.addData(head);
            if (fi.size() > 32 * 1024) {
                f.seek(qMax<qint64>(0, fi.size() - 32 * 1024));
                hash.addData(f.read(32 * 1024));
            }
        }
        hash.addData(QByteArrayView("\0", 1));
    }
    return QString::fromLatin1(hash.result().toHex());
}

static double estimateDuration(const Timeline &timeline)
{
    double total = 0.0;
    for (const Phrase &p : timeline.phrases) {
        for (const AudioClip &c : p.clips) {
            if (!c.playable)
                continue;
            if (c.end.has_value()) {
                const double d = *c.end - c.begin;
                if (d > 0.0)
                    total += d;
            }
        }
    }
    return total;
}

static void addUniqueDiagnostic(QVector<Diagnostic> &list, const Diagnostic &d)
{
    for (const Diagnostic &existing : list) {
        if (existing.code == d.code && existing.file == d.file &&
            existing.message == d.message && existing.phraseIndex == d.phraseIndex)
            return;
    }
    list.append(d);
}

const NavNode *LoadedBook::navNodeById(int id) const
{
    const int idx = navNodeIndexById(id);
    return idx >= 0 ? &navNodes.at(idx) : nullptr;
}

int LoadedBook::navNodeIndexById(int id) const
{
    for (int i = 0; i < navNodes.size(); ++i) {
        if (navNodes.at(i).id == id)
            return i;
    }
    return -1;
}

QString LoadedBook::diagnosticSummary() const
{
    QStringList lines;
    for (const Diagnostic &d : diagnostics) {
        if (d.severity == Severity::Info)
            continue;
        lines << QStringLiteral("[%1] %2%3").arg(d.severityLabel(), d.code,
                                                 d.message.isEmpty() ? QString() : QStringLiteral(": ") + d.message);
    }
    return lines.join(QLatin1Char('\n'));
}

QStringList referencedTextDocuments(const LoadedBook &loaded)
{
    QSet<QString> keys;
    QStringList out;
    auto add = [&](const QString &doc) {
        if (doc.isEmpty())
            return;
        const QString key = cleanRel(doc).toLower();
        if (keys.contains(key))
            return;
        keys.insert(key);
        out << doc;
    };
    for (const Phrase &p : loaded.timeline.phrases) {
        if (p.text.has_value())
            add(p.text->document);
    }
    for (const NavNode &n : loaded.navNodes) {
        if (!n.targetFile.isEmpty() &&
            !n.targetFile.endsWith(QLatin1String(".smil"), Qt::CaseInsensitive))
            add(n.targetFile);
    }
    std::sort(out.begin(), out.end(), naturalLess);
    return out;
}

LoadedBook loadBookPackage(const QString &rootDir, const QString &nccRelPath,
                           bool computeContentHash)
{
    LoadedBook loaded;
    QString root = QDir::cleanPath(rootDir);
    QString nccRel = nccRelPath;

    if (nccRel.isEmpty()) {
        const QString found = findCaseInsensitiveFile(root, QStringLiteral("ncc.html"));
        if (!found.isEmpty() && found.compare(QLatin1String("ncc.html"), Qt::CaseInsensitive) == 0) {
            nccRel = found;
        } else {
            const PackageAnalysis analysis = analyzePackageDirectory(root);
            if (!analysis.ok) {
                loaded.error = analysis.error;
                loaded.diagnostics.append({Severity::Error, QStringLiteral("not-daisy202"),
                                           analysis.error, QString(), -1});
                return loaded;
            }
            if (!analysis.candidateRoots.isEmpty()) {
                loaded.error = QStringLiteral("Het pakket bevat meerdere DAISY-boeken; kies eerst een boek.");
                loaded.diagnostics.append({Severity::Error, QStringLiteral("multiple-books"),
                                           loaded.error, QString(), -1});
                return loaded;
            }
            root = analysis.rootDir;
            nccRel = analysis.nccRelPath;
        }
    } else {
        const QString actual = findCaseInsensitiveFile(root, nccRel);
        if (actual.isEmpty()) {
            loaded.error = QStringLiteral("NCC-bestand niet gevonden: %1").arg(nccRel);
            loaded.diagnostics.append({Severity::Error, QStringLiteral("ncc-missing"), loaded.error, nccRel, -1});
            return loaded;
        }
        nccRel = actual;
    }

    const QString nccAbs = QDir(root).absoluteFilePath(nccRel);
    if (!QFileInfo::exists(nccAbs)) {
        loaded.error = QStringLiteral("NCC-bestand niet gevonden: %1").arg(nccRel);
        loaded.diagnostics.append({Severity::Error, QStringLiteral("ncc-missing"), loaded.error, nccRel, -1});
        return loaded;
    }

    TextEncoding nccEncoding = TextEncoding::Utf8;
    const NccData ncc = loadNccFile(nccAbs, root, nccRel, &nccEncoding);
    QVector<Diagnostic> diagnostics;
    for (const Diagnostic &d : ncc.diagnostics)
        addUniqueDiagnostic(diagnostics, d);

    if (ncc.looksLikeDaisy3) {
        loaded.error = QStringLiteral("Dit is een DAISY 3/DTBook-pakket; alleen DAISY 2.02 wordt ondersteund.");
        loaded.diagnostics = diagnostics;
        return loaded;
    }
    if (ncc.meta.type == DtbType::Unknown) {
        loaded.error = QStringLiteral("Geen geldig DAISY 2.02-inhoudstype gevonden in NCC "
                                      "(ncc:multimediaType ontbreekt of is onbekend).");
        diagnostics.append({Severity::Error, QStringLiteral("unknown-multimedia-type"), loaded.error, nccRel, -1});
        loaded.diagnostics = diagnostics;
        return loaded;
    }
    if (!ncc.isDaisy202) {
        loaded.error = QStringLiteral("Het pakket is geen DAISY 2.02-boek.");
        diagnostics.append({Severity::Error, QStringLiteral("not-daisy202"), loaded.error, nccRel, -1});
        loaded.diagnostics = diagnostics;
        return loaded;
    }

    loaded.rootPath = root;
    loaded.nccRelPath = nccRel;
    loaded.navNodes = ncc.navNodes;
    loaded.timeline = buildTimeline(root, nccRel, ncc, loaded.navNodes);
    for (const Diagnostic &d : loaded.timeline.diagnostics)
        addUniqueDiagnostic(diagnostics, d);

    if (loaded.timeline.phrases.isEmpty()) {
        diagnostics.append({Severity::Warning, QStringLiteral("empty-timeline"),
                            QStringLiteral("Geen passages of afspeelbare onderdelen gevonden in de SMIL-bestanden."),
                            nccRel, -1});
    }

    // Build the text index for every referenced XHTML document plus ncc.html when it
    // contains text fragments referenced by SMIL or navigation.
    loaded.textIndex = std::make_shared<TextIndex>();
    QString encodingHint = ncc.meta.charset;
    if (encodingHint.isEmpty())
        encodingHint = encodingName(nccEncoding);
    QStringList docs = referencedTextDocuments(loaded);
    // Always load ncc.html when it supplies text references or navigation element IDs.
    bool needsNcc = false;
    for (const Phrase &p : loaded.timeline.phrases) {
        if (p.text.has_value() && cleanRel(p.text->document).compare(nccRel, Qt::CaseInsensitive) == 0) {
            needsNcc = true;
            break;
        }
    }
    if (!needsNcc) {
        for (const NavNode &n : loaded.navNodes) {
            if (!n.local && n.nccElementId.isEmpty())
                continue;
            if (n.targetFile.compare(nccRel, Qt::CaseInsensitive) == 0 ||
                (!n.nccElementId.isEmpty() && n.targetFile.isEmpty())) {
                needsNcc = true;
                break;
            }
        }
    }
    if (needsNcc) {
        bool already = false;
        for (const QString &d : docs) {
            if (cleanRel(d).compare(nccRel, Qt::CaseInsensitive) == 0) {
                already = true;
                break;
            }
        }
        if (!already)
            docs << nccRel;
    }

    QSet<QString> loadedKeys;
    for (const QString &doc : docs) {
        const QString key = cleanRel(doc).toLower();
        if (loadedKeys.contains(key))
            continue;
        loadedKeys.insert(key);
        const QString actual = findCaseInsensitiveFile(root, doc);
        if (actual.isEmpty()) {
            addUniqueDiagnostic(diagnostics, {Severity::Warning, QStringLiteral("missing-text-document"),
                                              QStringLiteral("Tekstdocument niet gevonden: %1").arg(doc),
                                              doc, -1});
            continue;
        }
        const QString abs = QDir(root).absoluteFilePath(actual);
        if (!QFileInfo(abs).isReadable()) {
            addUniqueDiagnostic(diagnostics, {Severity::Warning, QStringLiteral("text-unreadable"),
                                              QStringLiteral("Tekstdocument kon niet worden gelezen: %1").arg(actual),
                                              actual, -1});
            continue;
        }
        loaded.textIndex->registerDocument(root, actual, encodingHint);
    }

    // Attach navigation nodes to their phrase text elements. Resolving the element ID
    // to a character range happens lazily when that document is actually loaded.
    for (const NavNode &node : loaded.navNodes) {
        if (!node.local || node.phraseIndex < 0 ||
            node.phraseIndex >= loaded.timeline.phrases.size())
            continue;
        const Phrase &p = loaded.timeline.phrases.at(node.phraseIndex);
        if (!p.text.has_value() || p.text->elementId.isEmpty())
            continue;
        loaded.textIndex->registerNavTarget(p.text->document, p.text->elementId, node.id);
    }

    loaded.diagnostics = diagnostics;

    Book b;
    if (computeContentHash) {
        b.contentHash = computeBookContentHash(root);
        b.id = b.contentHash.left(32);
    }
    b.title = ncc.meta.title.trimmed();
    if (b.title.isEmpty())
        b.title = QStringLiteral("Onbekende titel");
    b.authors = ncc.meta.authors;
    b.language = ncc.meta.language;
    b.publisher = ncc.meta.publisher;
    b.narrator = ncc.meta.narrator;
    b.date = ncc.meta.date;
    b.durationSeconds = ncc.meta.totalTimeSeconds >= 0.0 ? ncc.meta.totalTimeSeconds
                                                         : estimateDuration(loaded.timeline);
    b.type = ncc.meta.type;
    b.libraryPath = root;
    b.nccRelPath = nccRel;
    b.importDate = QDateTime::currentDateTimeUtc();
    b.setInfo = ncc.meta.setInfo;
    b.volumeLabel = ncc.nonLocalVolumes.join(QStringLiteral(", "));
    b.isPartial = !b.setInfo.isEmpty() || !b.volumeLabel.isEmpty();
    b.extraMetadata = ncc.meta.values;
    QStringList warnings;
    for (const Diagnostic &d : loaded.diagnostics) {
        if (d.severity != Severity::Info)
            warnings << QStringLiteral("%1: %2").arg(d.code, d.message);
    }
    b.warnings = warnings;
    loaded.book = b;
    loaded.valid = true;
    return loaded;
}

} // namespace daisy
