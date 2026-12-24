#include "daisy/ncc_parser.h"

#include "core/clock.h"
#include "daisy/encoding.h"
#include "daisy/html_lite.h"
#include "daisy/uri.h"

#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace daisy {

static QString normalizeWhitespace(const QString &s)
{
    return s.simplified();
}

static bool isPageClass(const QStringList &classes)
{
    for (const QString &c : classes) {
        const QString l = c.toLower();
        if (l == QLatin1String("page") || l.startsWith(QLatin1String("page-")))
            return true;
    }
    return false;
}

static NavKind kindForHeading(const QStringList &classes)
{
    static const QStringList specials = {
        QStringLiteral("footnote"), QStringLiteral("endnote"), QStringLiteral("sidebar"),
        QStringLiteral("note"), QStringLiteral("noteref"), QStringLiteral("annotation"),
    };
    for (const QString &c : classes) {
        const QString l = c.toLower();
        for (const QString &sp : specials) {
            if (l == sp || l.startsWith(sp + QLatin1Char('-')))
                return NavKind::Special;
        }
    }
    return NavKind::Heading;
}

static bool isVolumeRel(const QString &rel, QString *label)
{
    static const QRegularExpression re(
        QStringLiteral("^\\s*(\\d+)\\s*(?:van|of|/)\\s*(\\d+)\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(rel);
    if (!m.hasMatch())
        return false;
    if (label)
        *label = QStringLiteral("%1 van %2").arg(m.captured(1), m.captured(2));
    return true;
}

static void applyMeta(NccMetadata &meta, const QString &rawName, const QString &content)
{
    const QString name = rawName.trimmed().toLower();
    if (name.isEmpty())
        return;
    const QString value = content.trimmed();
    if (meta.values.contains(name) && name == QLatin1String("dc:creator")) {
        // Multiple creators are allowed; keep first in values and append author list.
    } else if (!meta.values.contains(name)) {
        meta.values.insert(name, value);
    }

    if (name == QLatin1String("dc:title") && meta.title.isEmpty())
        meta.title = value;
    else if (name == QLatin1String("dc:creator") || name == QLatin1String("dc:author") ||
             name == QLatin1String("ncc:author")) {
        if (!value.isEmpty() && !meta.authors.contains(value))
            meta.authors << value;
    } else if (name == QLatin1String("dc:language") && meta.language.isEmpty())
        meta.language = value;
    else if (name == QLatin1String("dc:publisher") && meta.publisher.isEmpty())
        meta.publisher = value;
    else if ((name == QLatin1String("ncc:narrator") || name == QLatin1String("dtb:narrator")) &&
             meta.narrator.isEmpty())
        meta.narrator = value;
    else if (name == QLatin1String("dc:date") && meta.date.isEmpty())
        meta.date = value;
    else if (name == QLatin1String("ncc:charset") && meta.charset.isEmpty())
        meta.charset = value;
    else if (name == QLatin1String("ncc:setinfo") && meta.setInfo.isEmpty())
        meta.setInfo = value;
    else if ((name == QLatin1String("ncc:format") || name == QLatin1String("dc:format")) &&
             meta.format.isEmpty())
        meta.format = value;
    else if (name == QLatin1String("ncc:generator") && meta.generator.isEmpty())
        meta.generator = value;
    else if (name == QLatin1String("ncc:totaltime") && meta.totalTimeRaw.isEmpty())
        meta.totalTimeRaw = value;
    else if (name == QLatin1String("ncc:page-front") && meta.pageFront.isEmpty())
        meta.pageFront = value;
    else if (name == QLatin1String("dc:identifier"))
        meta.identifiers << value;
    else if (name == QLatin1String("ncc:multimediatype") ||
             name == QLatin1String("dtb:multimediatype") ||
             name == QLatin1String("ncc:documenttype")) {
        if (meta.multimediaTypeRaw.isEmpty())
            meta.multimediaTypeRaw = value;
    }
}

NccData parseNcc(const QString &html, const QString &bookRoot, const QString &nccRelPath)
{
    NccData data;
    data.nccRelPath = nccRelPath;
    const QVector<HtmlToken> tokens = HtmlLite::tokenize(html);

    // Heading hierarchy stack: indices into data.navNodes, with heading tag level.
    struct StackEntry {
        int nodeIndex;
        int headingLevel;
        int depth;
    };
    QVector<StackEntry> headingStack;

    struct ActiveHeading {
        bool active = false;
        int nodeIndex = -1;
        int tagLevel = 0;
        int depth = 0;
        QString anchorHref;
        QString anchorRel;
        QString label;
        QString elementId;
        QStringList classes;
    } heading;

    struct ActivePage {
        bool active = false;
        int nodeIndex = -1;
        int depth = 0;
        QString anchorHref;
        QString anchorRel;
        QString label;
        QString elementId;
        QStringList classes;
    } page;

    // Navigation entries commonly repeat the same target document with different
    // fragments. Resolve each document path only once.
    QHash<QString, UriResolution> uriCache;
    auto resolveHref = [&](const QString &href) -> UriResolution {
        const SplitHref split = splitHref(href);
        if (split.path.isEmpty())
            return resolveBookUri(bookRoot, nccRelPath, href, false);
        const auto it = uriCache.constFind(split.path);
        UriResolution r;
        if (it != uriCache.constEnd()) {
            r = it.value();
        } else {
            r = resolveBookUri(bookRoot, nccRelPath, split.path, false);
            uriCache.insert(split.path, r);
        }
        r.fragment = percentDecode(split.fragment);
        return r;
    };

    auto finalizeHeading = [&]() {
        if (!heading.active)
            return;
        NavNode &node = data.navNodes[heading.nodeIndex];
        node.label = normalizeWhitespace(heading.label);
        if (node.label.isEmpty())
            node.label = QStringLiteral("Kop");
        node.classes = heading.classes;
        node.nccElementId = heading.elementId;
        node.kind = kindForHeading(heading.classes);
        node.headingLevel = heading.tagLevel;
        if (!heading.anchorHref.isEmpty()) {
            const SplitHref split = splitHref(heading.anchorHref);
            QString volumeLabel;
            if (isVolumeRel(heading.anchorRel, &volumeLabel)) {
                node.local = false;
                node.volumeLabel = volumeLabel;
                data.nonLocalVolumes << volumeLabel;
                data.diagnostics.append({Severity::Info, QStringLiteral("volume-reference"),
                                         QStringLiteral("Verwijzing naar ander deel: %1 (%2)")
                                             .arg(node.label, volumeLabel),
                                         nccRelPath, -1});
            }
            const UriResolution r = resolveHref(heading.anchorHref);
            if (r.external || r.escapedRoot) {
                node.local = false;
                if (node.volumeLabel.isEmpty())
                    node.volumeLabel = heading.anchorRel;
                data.diagnostics.append({Severity::Warning, QStringLiteral("nav-nonlocal"),
                                         QStringLiteral("Niet-lokale navigatieverwijzing '(%1)") .arg(heading.anchorHref),
                                         nccRelPath, -1});
            } else {
                node.targetFile = r.relPath;
                node.targetFragment = r.fragment;
                if (r.relPath.compare(nccRelPath, Qt::CaseInsensitive) == 0 && !r.fragment.isEmpty())
                    node.nccElementId = r.fragment;
                if (!r.exists && !r.relPath.endsWith(QLatin1String(".smil"), Qt::CaseInsensitive) &&
                    r.relPath.compare(nccRelPath, Qt::CaseInsensitive) != 0) {
                    // SMIL files are checked later by the timeline; log only clear misses.
                }
            }
        }
        heading = ActiveHeading{};
    };

    auto finalizePage = [&]() {
        if (!page.active)
            return;
        NavNode &node = data.navNodes[page.nodeIndex];
        node.label = normalizeWhitespace(page.label);
        if (node.label.isEmpty())
            node.label = node.nccElementId.isEmpty() ? QStringLiteral("Pagina") : node.nccElementId;
        node.classes = page.classes;
        QString href = page.anchorHref;
        if (!href.isEmpty()) {
            const SplitHref split = splitHref(href);
            QString volumeLabel;
            if (isVolumeRel(page.anchorRel, &volumeLabel)) {
                node.local = false;
                node.volumeLabel = volumeLabel;
                data.nonLocalVolumes << volumeLabel;
            }
            const UriResolution r = resolveHref(href);
            if (r.external || r.escapedRoot) {
                node.local = false;
                data.diagnostics.append({Severity::Warning, QStringLiteral("nav-nonlocal"),
                                         QStringLiteral("Niet-lokale paginageverwijzing '%1'").arg(href),
                                         nccRelPath, -1});
            } else {
                node.targetFile = r.relPath;
                node.targetFragment = r.fragment;
                if (r.relPath.compare(nccRelPath, Qt::CaseInsensitive) == 0 && !r.fragment.isEmpty())
                    node.nccElementId = r.fragment;
            }
        }
        if (!page.elementId.isEmpty())
            node.nccElementId = page.elementId;
        page = ActivePage{};
    };

    auto nodeFromHeadingStart = [&](int tagLevel, const QStringList &classes) {
        finalizeHeading();
        finalizePage();
        NavNode node;
        node.id = data.navNodes.size();
        node.kind = kindForHeading(classes);
        node.headingLevel = tagLevel;
        node.classes = classes;
        int parent = -1;
        int depth = 0;
        // Collapse stack until top has smaller heading level.
        while (!headingStack.isEmpty() && headingStack.last().headingLevel >= tagLevel)
            headingStack.removeLast();
        if (!headingStack.isEmpty()) {
            parent = headingStack.last().nodeIndex;
            depth = headingStack.last().depth;
        } else {
            parent = -1;
            depth = 0;
        }
        node.parent = parent;
        node.level = depth + 1;
        if (parent >= 0)
            data.navNodes[parent].children.append(node.id);
        const int idx = data.navNodes.size();
        data.navNodes.append(node);
        headingStack.append({idx, tagLevel, node.level});
        return idx;
    };

    auto nodeFromPageStart = [&](const QStringList &classes, const QString &elementId) {
        finalizePage();
        NavNode node;
        node.id = data.navNodes.size();
        node.kind = NavKind::Page;
        node.headingLevel = 0;
        node.classes = classes;
        node.nccElementId = elementId;
        int parent = -1;
        if (heading.active)
            parent = heading.nodeIndex;
        else if (!headingStack.isEmpty())
            parent = headingStack.last().nodeIndex;
        node.parent = parent;
        if (parent >= 0) {
            node.level = data.navNodes[parent].level + 1;
            data.navNodes[parent].children.append(node.id);
        } else {
            node.level = 1;
        }
        const int idx = data.navNodes.size();
        data.navNodes.append(node);
        return idx;
    };

    for (const HtmlToken &t : tokens) {
        if (t.type == HtmlToken::Type::StartTag) {
            if (t.name == QLatin1String("meta")) {
                const QString name = t.attr(QStringLiteral("name"));
                const QString content = t.attr(QStringLiteral("content"));
                if (!name.isEmpty())
                    applyMeta(data.meta, name, content);
                continue;
            }
            if (t.name == QLatin1String("base")) {
                const QString href = t.attr(QStringLiteral("href"));
                if (!href.isEmpty())
                    data.diagnostics.append({Severity::Info, QStringLiteral("ncc-base-ignored"),
                                             QStringLiteral("base href in NCC genegeerd: %1").arg(href),
                                             nccRelPath, -1});
                continue;
            }

            // Heading tags.
            if (t.name.size() == 2 && t.name.at(0) == QLatin1Char('h') &&
                t.name.at(1) >= QLatin1Char('1') && t.name.at(1) <= QLatin1Char('6')) {
                const int tagLevel = t.name.at(1).digitValue();
                const QStringList classes = t.attr(QStringLiteral("class")).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
                const int idx = nodeFromHeadingStart(tagLevel, classes);
                heading.active = true;
                heading.nodeIndex = idx;
                heading.tagLevel = tagLevel;
                heading.depth = 1;
                heading.classes = classes;
                heading.elementId = t.attr(QStringLiteral("id"));
                heading.label.clear();
                heading.anchorHref.clear();
                heading.anchorRel.clear();
                if (t.selfClosing) {
                    heading.depth = 0;
                    finalizeHeading();
                }
                continue;
            }

            const bool isSpanOrLink = (t.name == QLatin1String("span") || t.name == QLatin1String("a") ||
                                       t.name == QLatin1String("div"));
            const QStringList classes = t.attr(QStringLiteral("class")).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            if (isSpanOrLink && isPageClass(classes)) {
                const QString id = !t.attr(QStringLiteral("id")).isEmpty() ? t.attr(QStringLiteral("id"))
                                                                          : t.attr(QStringLiteral("name"));
                const int idx = nodeFromPageStart(classes, id);
                page.active = true;
                page.nodeIndex = idx;
                page.depth = 1;
                page.classes = classes;
                page.elementId = id;
                page.label.clear();
                page.anchorHref.clear();
                if (t.name == QLatin1String("a"))
                    page.anchorHref = t.attr(QStringLiteral("href"));
                page.anchorRel = t.attr(QStringLiteral("rel"));
                if (t.selfClosing) {
                    page.depth = 0;
                    finalizePage();
                }
                continue;
            }

            if (t.name == QLatin1String("a")) {
                const QString href = t.attr(QStringLiteral("href"));
                const QString rel = t.attr(QStringLiteral("rel"));
                const QString id = !t.attr(QStringLiteral("id")).isEmpty() ? t.attr(QStringLiteral("id"))
                                                                          : t.attr(QStringLiteral("name"));
                if (page.active) {
                    if (page.anchorHref.isEmpty() && !href.isEmpty()) {
                        page.anchorHref = href;
                        page.anchorRel = rel;
                    }
                    if (!t.selfClosing)
                        ++page.depth;
                } else if (heading.active) {
                    if (heading.anchorHref.isEmpty() && !href.isEmpty()) {
                        heading.anchorHref = href;
                        heading.anchorRel = rel;
                    }
                    if (heading.elementId.isEmpty() && !id.isEmpty())
                        heading.elementId = id;
                    if (!t.selfClosing)
                        ++heading.depth;
                }
                continue;
            }

            // Track nesting for tolerant end-tag handling.
            if (page.active) {
                if (t.name != QLatin1String("br") && t.name != QLatin1String("img") && !t.selfClosing)
                    ++page.depth;
            } else if (heading.active && t.name != QLatin1String("meta") && t.name != QLatin1String("link") &&
                       t.name != QLatin1String("br") && t.name != QLatin1String("img") && !t.selfClosing) {
                ++heading.depth;
            }
            continue;
        }

        if (t.type == HtmlToken::Type::EndTag) {
            if (page.active) {
                if (t.name == QLatin1String("span") || t.name == QLatin1String("a") ||
                    t.name == QLatin1String("div")) {
                    page.depth = qMax(0, page.depth - 1);
                    if (page.depth == 0)
                        finalizePage();
                }
                continue;
            }
            if (heading.active) {
                const QString hName = QStringLiteral("h%1").arg(heading.tagLevel);
                if (t.name == hName) {
                    heading.depth = 0;
                    finalizeHeading();
                    continue;
                }
                if (!t.name.isEmpty() && t.name != QLatin1String("meta") && t.name != QLatin1String("link")) {
                    heading.depth = qMax(0, heading.depth - 1);
                    if (heading.depth == 0)
                        finalizeHeading();
                }
            }
            continue;
        }

        if (t.type == HtmlToken::Type::Text) {
            if (heading.active)
                heading.label += QLatin1Char(' ') + t.text;
            if (page.active)
                page.label += QLatin1Char(' ') + t.text;
        }
    }
    finalizeHeading();
    finalizePage();

    // Post-process metadata semantics.
    NccMetadata &m = data.meta;
    const QString formatLower = m.format.toLower();
    if (formatLower.contains(QLatin1String("daisy 3")) ||
        formatLower.contains(QLatin1String("z39.86-2005")) ||
        formatLower.contains(QLatin1String("dtbook")))
        data.looksLikeDaisy3 = true;

    DtbType type = dtbTypeFromString(m.multimediaTypeRaw);
    if (type == DtbType::Unknown) {
        // Legacy producers stored the content type in ncc:format/dc:format.
        type = dtbTypeFromString(m.format);
    }
    const QString allMeta = m.values.values().join(QLatin1Char(' ')).toLower();
    if (type == DtbType::Unknown) {
        for (const QString &candidate : {QStringLiteral("audiofulltext"), QStringLiteral("audioparttext"),
                                         QStringLiteral("textpartaudio"), QStringLiteral("audioncc"),
                                         QStringLiteral("textncc"), QStringLiteral("audioonly")}) {
            if (allMeta.contains(candidate)) {
                type = dtbTypeFromString(candidate);
                break;
            }
        }
    }
    m.type = type;

    if (formatLower.contains(QLatin1String("2.02")) || formatLower.contains(QLatin1String("2.0")) ||
        formatLower.contains(QLatin1String("daisy 2")) ||
        formatLower.contains(QLatin1String("z39.86-2002")))
        data.isDaisy202 = true;
    if (type != DtbType::Unknown && !data.looksLikeDaisy3)
        data.isDaisy202 = true;
    if (m.multimediaTypeRaw.isEmpty() && type == DtbType::Unknown && m.format.isEmpty())
        data.isDaisy202 = false;

    if (!m.totalTimeRaw.isEmpty()) {
        double secs = 0.0;
        QString err;
        if (parseClockValue(m.totalTimeRaw, &secs, &err) && secs >= 0.0) {
            m.totalTimeSeconds = secs;
        } else {
            data.diagnostics.append({Severity::Warning, QStringLiteral("invalid-total-time"),
                                     QStringLiteral("Ongeldige ncc:totalTime '%1': %2")
                                         .arg(m.totalTimeRaw, err),
                                     nccRelPath, -1});
        }
    }
    if (data.looksLikeDaisy3) {
        data.diagnostics.append({Severity::Error, QStringLiteral("daisy3-not-supported"),
                                 QStringLiteral("Dit is een DAISY 3/DTBook-pakket; alleen DAISY 2.02 wordt ondersteund."),
                                 nccRelPath, -1});
    } else if (type == DtbType::Unknown) {
        data.diagnostics.append({Severity::Error, QStringLiteral("unknown-multimedia-type"),
                                 QStringLiteral("Onbekend of ontbrekend inhoudstype (ncc:multimediaType)."),
                                 nccRelPath, -1});
    }
    if (m.title.isEmpty())
        data.diagnostics.append({Severity::Warning, QStringLiteral("missing-title"),
                                 QStringLiteral("Geen dc:title gevonden in NCC."), nccRelPath, -1});
    if (data.navNodes.isEmpty())
        data.diagnostics.append({Severity::Warning, QStringLiteral("empty-navigation"),
                                 QStringLiteral("Geen navigatiekoppen of paginamarkeringen gevonden in NCC."),
                                 nccRelPath, -1});
    return data;
}

NccData loadNccFile(const QString &absolutePath, const QString &bookRoot,
                    const QString &nccRelPath, TextEncoding *usedEncoding)
{
    QFile f(absolutePath);
    if (!f.open(QIODevice::ReadOnly)) {
        NccData data;
        data.nccRelPath = nccRelPath;
        data.diagnostics.append({Severity::Error, QStringLiteral("ncc-unreadable"),
                                 QStringLiteral("NCC-bestand kan niet worden geopend: %1").arg(absolutePath),
                                 nccRelPath, -1});
        return data;
    }
    const QByteArray bytes = f.readAll();
    const QString html = decodeNccBytes(bytes, usedEncoding);
    return parseNcc(html, bookRoot, nccRelPath);
}

} // namespace daisy
