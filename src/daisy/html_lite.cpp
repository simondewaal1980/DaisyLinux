#include "daisy/html_lite.h"

#include "daisy/uri.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace daisy {

bool HtmlToken::hasAttr(const QString &attr) const
{
    for (const auto &a : attributes) {
        if (a.name == attr)
            return true;
    }
    return false;
}

QString HtmlToken::attr(const QString &attr) const
{
    for (const auto &a : attributes) {
        if (a.name == attr)
            return a.value;
    }
    return QString();
}

static bool isSpace(QChar c)
{
    return c == QLatin1Char(' ') || c == QLatin1Char('\t') || c == QLatin1Char('\n') ||
           c == QLatin1Char('\r') || c == QLatin1Char('\f');
}

static bool isNameChar(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_') ||
           c == QLatin1Char(':') || c == QLatin1Char('.');
}

QString HtmlLite::decodeEntities(const QString &text)
{
    if (!text.contains(QLatin1Char('&')))
        return text;
    static const QHash<QString, QString> named = {
        {QStringLiteral("amp"), QStringLiteral("&")},
        {QStringLiteral("lt"), QStringLiteral("<")},
        {QStringLiteral("gt"), QStringLiteral(">")},
        {QStringLiteral("quot"), QStringLiteral("\"")},
        {QStringLiteral("apos"), QStringLiteral("'")},
        {QStringLiteral("nbsp"), QString(QChar(0x00A0))},
        {QStringLiteral("mdash"), QString(QChar(0x2014))},
        {QStringLiteral("ndash"), QString(QChar(0x2013))},
        {QStringLiteral("hellip"), QString(QChar(0x2026))},
        {QStringLiteral("lsquo"), QString(QChar(0x2018))},
        {QStringLiteral("rsquo"), QString(QChar(0x2019))},
        {QStringLiteral("ldquo"), QString(QChar(0x201C))},
        {QStringLiteral("rdquo"), QString(QChar(0x201D))},
        {QStringLiteral("euro"), QString(QChar(0x20AC))},
        {QStringLiteral("copy"), QString(QChar(0x00A9))},
        {QStringLiteral("reg"), QString(QChar(0x00AE))},
        {QStringLiteral("trade"), QString(QChar(0x2122))},
        {QStringLiteral("deg"), QString(QChar(0x00B0))},
        {QStringLiteral("eacute"), QString(QChar(0x00E9))},
        {QStringLiteral("egrave"), QString(QChar(0x00E8))},
        {QStringLiteral("ecirc"), QString(QChar(0x00EA))},
        {QStringLiteral("auml"), QString(QChar(0x00E4))},
        {QStringLiteral("ouml"), QString(QChar(0x00F6))},
        {QStringLiteral("uuml"), QString(QChar(0x00FC))},
        {QStringLiteral("Auml"), QString(QChar(0x00C4))},
        {QStringLiteral("Ouml"), QString(QChar(0x00D6))},
        {QStringLiteral("Uuml"), QString(QChar(0x00DC))},
        {QStringLiteral("ccedil"), QString(QChar(0x00E7))},
        {QStringLiteral("szlig"), QString(QChar(0x00DF))},
        {QStringLiteral("agrave"), QString(QChar(0x00E0))},
        {QStringLiteral("acirc"), QString(QChar(0x00E2))},
        {QStringLiteral("ocirc"), QString(QChar(0x00F4))},
        {QStringLiteral("ucirc"), QString(QChar(0x00FB))},
        {QStringLiteral("icirc"), QString(QChar(0x00EE))},
        {QStringLiteral("iuml"), QString(QChar(0x00EF))},
        {QStringLiteral("euml"), QString(QChar(0x00EB))},
    };

    QString out;
    out.reserve(text.size());
    int i = 0;
    const int n = text.size();
    while (i < n) {
        const QChar c = text.at(i);
        if (c != QLatin1Char('&')) {
            out.append(c);
            ++i;
            continue;
        }
        const int semi = text.indexOf(QLatin1Char(';'), i + 1);
        const int limit = qMin(n, i + 16);
        if (semi < 0 || semi > limit) {
            out.append(c);
            ++i;
            continue;
        }
        const QString body = text.mid(i + 1, semi - i - 1);
        bool replaced = false;
        if (body.startsWith(QLatin1Char('#'))) {
            bool ok = false;
            uint code = 0;
            if (body.size() > 1 && (body.at(1) == QLatin1Char('x') || body.at(1) == QLatin1Char('X')))
                code = body.mid(2).toUInt(&ok, 16);
            else
                code = body.mid(1).toUInt(&ok, 10);
            if (ok && code > 0 && code <= 0x10FFFF && !(code >= 0xD800 && code <= 0xDFFF)) {
                out.append(QString::fromUcs4(reinterpret_cast<const char32_t *>(&code), 1));
                i = semi + 1;
                replaced = true;
            }
        } else {
            const auto it = named.constFind(body);
            if (it != named.constEnd()) {
                out.append(it.value());
                i = semi + 1;
                replaced = true;
            }
        }
        if (!replaced) {
            out.append(c);
            ++i;
        }
    }
    return out;
}

QString HtmlLite::escapeHtml(const QString &text)
{
    QString out;
    out.reserve(text.size() + 16);
    for (const QChar c : text) {
        switch (c.unicode()) {
        case '&': out += QLatin1String("&amp;"); break;
        case '<': out += QLatin1String("&lt;"); break;
        case '>': out += QLatin1String("&gt;"); break;
        default:
            if (c.unicode() < 0x20 && c != QLatin1Char('\n') && c != QLatin1Char('\r') &&
                c != QLatin1Char('\t'))
                out += QLatin1Char(' ');
            else
                out.append(c);
            break;
        }
    }
    return out;
}

QString HtmlLite::escapeAttr(const QString &text)
{
    QString out;
    out.reserve(text.size() + 16);
    for (const QChar c : text) {
        switch (c.unicode()) {
        case '&': out += QLatin1String("&amp;"); break;
        case '<': out += QLatin1String("&lt;"); break;
        case '>': out += QLatin1String("&gt;"); break;
        case '"': out += QLatin1String("&quot;"); break;
        default: out.append(c); break;
        }
    }
    return out;
}

QVector<HtmlToken> HtmlLite::tokenize(const QString &html, bool decodeEntities)
{
    QVector<HtmlToken> tokens;
    const int n = html.size();
    int pos = 0;

    auto addText = [&](int start, int end, bool raw) {
        if (end <= start)
            return;
        QString text = html.mid(start, end - start);
        if (decodeEntities && !raw)
            text = decodeEntities ? HtmlLite::decodeEntities(text) : text;
        if (text.isEmpty())
            return;
        HtmlToken t;
        t.type = HtmlToken::Type::Text;
        t.text = text;
        t.rawText = raw;
        t.startPos = start;
        t.endPos = end;
        tokens.append(t);
    };

    while (pos < n) {
        const QChar c = html.at(pos);
        if (c != QLatin1Char('<')) {
            int next = html.indexOf(QLatin1Char('<'), pos);
            if (next < 0)
                next = n;
            addText(pos, next, false);
            pos = next;
            continue;
        }

        if (html.mid(pos, 4) == QLatin1String("<!--")) {
            int end = html.indexOf(QLatin1String("-->"), pos + 4);
            int contentEnd = end < 0 ? n : end;
            HtmlToken t;
            t.type = HtmlToken::Type::Comment;
            t.text = html.mid(pos + 4, contentEnd - (pos + 4));
            t.startPos = pos;
            t.endPos = end < 0 ? n : end + 3;
            tokens.append(t);
            pos = end < 0 ? n : end + 3;
            continue;
        }
        if (html.mid(pos, 9) == QLatin1String("<![CDATA[")) {
            int end = html.indexOf(QLatin1String("]]>"), pos + 9);
            int contentEnd = end < 0 ? n : end;
            HtmlToken t;
            t.type = HtmlToken::Type::Text;
            t.text = html.mid(pos + 9, contentEnd - (pos + 9));
            t.rawText = true;
            t.startPos = pos;
            t.endPos = end < 0 ? n : end + 3;
            tokens.append(t);
            pos = end < 0 ? n : end + 3;
            continue;
        }
        if (html.mid(pos, 2) == QLatin1String("<!")) {
            int end = html.indexOf(QLatin1Char('>'), pos + 2);
            HtmlToken t;
            t.type = HtmlToken::Type::Doctype;
            t.text = html.mid(pos, (end < 0 ? n : end + 1) - pos);
            t.startPos = pos;
            t.endPos = end < 0 ? n : end + 1;
            tokens.append(t);
            pos = end < 0 ? n : end + 1;
            continue;
        }
        if (html.mid(pos, 2) == QLatin1String("<?")) {
            int end = html.indexOf(QLatin1Char('>'), pos + 2);
            if (end < 0)
                end = html.indexOf(QLatin1String("?>"), pos + 2);
            HtmlToken t;
            t.type = HtmlToken::Type::Declaration;
            t.text = html.mid(pos, (end < 0 ? n : end + 1) - pos);
            t.startPos = pos;
            t.endPos = end < 0 ? n : end + 1;
            tokens.append(t);
            pos = end < 0 ? n : end + 1;
            continue;
        }
        if (pos + 1 < n && html.at(pos + 1) == QLatin1Char('/')) {
            int i = pos + 2;
            while (i < n && isSpace(html.at(i)))
                ++i;
            int nameStart = i;
            while (i < n && isNameChar(html.at(i)))
                ++i;
            const QString name = html.mid(nameStart, i - nameStart).toLower();
            int end = html.indexOf(QLatin1Char('>'), i);
            if (end < 0)
                end = n - 1;
            HtmlToken t;
            t.type = HtmlToken::Type::EndTag;
            t.name = name;
            t.startPos = pos;
            t.endPos = end + 1;
            tokens.append(t);
            pos = end + 1;
            continue;
        }
        if (pos + 1 < n && html.at(pos + 1).isLetter()) {
            int i = pos + 1;
            int nameStart = i;
            while (i < n && isNameChar(html.at(i)))
                ++i;
            const QString name = html.mid(nameStart, i - nameStart).toLower();
            HtmlToken t;
            t.type = HtmlToken::Type::StartTag;
            t.name = name;
            t.startPos = pos;
            bool closed = false;
            while (i < n) {
                while (i < n && isSpace(html.at(i)))
                    ++i;
                if (i >= n)
                    break;
                const QChar ch = html.at(i);
                if (ch == QLatin1Char('>')) {
                    ++i;
                    closed = true;
                    break;
                }
                if (ch == QLatin1Char('/')) {
                    if (i + 1 < n && html.at(i + 1) == QLatin1Char('>')) {
                        t.selfClosing = true;
                        i += 2;
                        closed = true;
                        break;
                    }
                    ++i;
                    continue;
                }
                int attrStart = i;
                while (i < n && !isSpace(html.at(i)) && html.at(i) != QLatin1Char('=') &&
                       html.at(i) != QLatin1Char('>') && html.at(i) != QLatin1Char('/'))
                    ++i;
                if (i == attrStart) {
                    ++i;
                    continue;
                }
                QString attrName = html.mid(attrStart, i - attrStart).toLower();
                while (i < n && isSpace(html.at(i)))
                    ++i;
                QString attrValue;
                if (i < n && html.at(i) == QLatin1Char('=')) {
                    ++i;
                    while (i < n && isSpace(html.at(i)))
                        ++i;
                    if (i < n && (html.at(i) == QLatin1Char('"') || html.at(i) == QLatin1Char('\''))) {
                        const QChar quote = html.at(i);
                        ++i;
                        int valStart = i;
                        while (i < n && html.at(i) != quote)
                            ++i;
                        attrValue = html.mid(valStart, i - valStart);
                        if (i < n)
                            ++i; // closing quote
                    } else {
                        int valStart = i;
                        while (i < n && !isSpace(html.at(i)) && html.at(i) != QLatin1Char('>'))
                            ++i;
                        attrValue = html.mid(valStart, i - valStart);
                        if (attrValue.endsWith(QLatin1Char('/')) && i < n && html.at(i) == QLatin1Char('>')) {
                            attrValue.chop(1);
                            t.selfClosing = true;
                        }
                    }
                    if (decodeEntities)
                        attrValue = HtmlLite::decodeEntities(attrValue);
                } else {
                    attrValue = QString(); // boolean attribute
                }
                if (attrName == QLatin1String("xml:lang")) // normalize xml:lang for use
                    attrName = QStringLiteral("lang");
                t.attributes.append({attrName, attrValue});
            }
            pos = closed ? i : n;
            t.endPos = pos;
            tokens.append(t);

            // Raw text elements: script/style content is scanned as raw text so
            // angle brackets inside do not become tags.
            if (!t.selfClosing && (name == QLatin1String("script") || name == QLatin1String("style"))) {
                const QString closeNeedle = QStringLiteral("</") + name;
                const int close = html.indexOf(closeNeedle, pos, Qt::CaseInsensitive);
                if (close < 0) {
                    addText(pos, n, true);
                    pos = n;
                } else {
                    addText(pos, close, true);
                    pos = close;
                }
            }
            continue;
        }
        // Lone '<' is plain text.
        int next = html.indexOf(QLatin1Char('<'), pos + 1);
        if (next < 0)
            next = n;
        addText(pos, next, false);
        pos = next;
    }
    return tokens;
}

static bool isVoidTag(const QString &name)
{
    static const QSet<QString> voidTags = {
        QStringLiteral("area"), QStringLiteral("base"), QStringLiteral("br"), QStringLiteral("col"),
        QStringLiteral("embed"), QStringLiteral("hr"), QStringLiteral("img"), QStringLiteral("input"),
        QStringLiteral("link"), QStringLiteral("meta"), QStringLiteral("param"), QStringLiteral("source"),
        QStringLiteral("track"), QStringLiteral("wbr"),
    };
    return voidTags.contains(name);
}

static bool isDropWithContent(const QString &name)
{
    static const QSet<QString> drop = {
        QStringLiteral("script"), QStringLiteral("style"), QStringLiteral("iframe"),
        QStringLiteral("frame"), QStringLiteral("frameset"), QStringLiteral("object"),
        QStringLiteral("embed"), QStringLiteral("applet"), QStringLiteral("form"),
        QStringLiteral("svg"), QStringLiteral("math"), QStringLiteral("template"),
        QStringLiteral("canvas"), QStringLiteral("audio"), QStringLiteral("video"),
        QStringLiteral("source"), QStringLiteral("track"), QStringLiteral("map"),
    };
    return drop.contains(name);
}

static bool isAllowedTag(const QString &name)
{
    static const QSet<QString> allowed = {
        QStringLiteral("a"), QStringLiteral("abbr"), QStringLiteral("acronym"), QStringLiteral("address"),
        QStringLiteral("article"), QStringLiteral("aside"), QStringLiteral("b"), QStringLiteral("bdi"),
        QStringLiteral("bdo"), QStringLiteral("big"), QStringLiteral("blockquote"), QStringLiteral("br"),
        QStringLiteral("caption"), QStringLiteral("center"), QStringLiteral("cite"), QStringLiteral("code"),
        QStringLiteral("col"), QStringLiteral("colgroup"), QStringLiteral("dd"), QStringLiteral("del"),
        QStringLiteral("dfn"), QStringLiteral("div"), QStringLiteral("dl"), QStringLiteral("dt"),
        QStringLiteral("em"), QStringLiteral("figcaption"), QStringLiteral("figure"), QStringLiteral("footer"),
        QStringLiteral("h1"), QStringLiteral("h2"), QStringLiteral("h3"), QStringLiteral("h4"),
        QStringLiteral("h5"), QStringLiteral("h6"), QStringLiteral("header"), QStringLiteral("hr"),
        QStringLiteral("i"), QStringLiteral("img"), QStringLiteral("ins"), QStringLiteral("kbd"),
        QStringLiteral("li"), QStringLiteral("main"), QStringLiteral("mark"), QStringLiteral("nav"),
        QStringLiteral("ol"), QStringLiteral("p"), QStringLiteral("pre"), QStringLiteral("q"),
        QStringLiteral("s"), QStringLiteral("samp"), QStringLiteral("section"), QStringLiteral("small"),
        QStringLiteral("span"), QStringLiteral("strike"), QStringLiteral("strong"), QStringLiteral("sub"),
        QStringLiteral("sup"), QStringLiteral("table"), QStringLiteral("tbody"), QStringLiteral("td"),
        QStringLiteral("tfoot"), QStringLiteral("th"), QStringLiteral("thead"), QStringLiteral("time"),
        QStringLiteral("tr"), QStringLiteral("tt"), QStringLiteral("u"), QStringLiteral("ul"),
        QStringLiteral("var"), QStringLiteral("wbr"),
    };
    return allowed.contains(name);
}

static bool isSafeExternalLink(const QString &href)
{
    const QString l = href.trimmed().toLower();
    return l.startsWith(QLatin1String("http://")) || l.startsWith(QLatin1String("https://"));
}

static bool hasUnsafeScheme(const QString &href)
{
    const QString l = href.trimmed().toLower();
    if (l.startsWith(QLatin1String("http://")) || l.startsWith(QLatin1String("https://")))
        return false;
    // Strip whitespace/control characters before checking the scheme: browsers
    // ignore them inside schemes (e.g. "java\nscript:").
    QString compact;
    compact.reserve(l.size());
    for (const QChar c : l) {
        if (c.unicode() > 0x20 && c.unicode() != 0x7F)
            compact.append(c);
    }
    static const QRegularExpression schemeRe(QStringLiteral("^[a-z][a-z0-9+.-]*:"));
    return schemeRe.match(compact).hasMatch();
}

SanitizedHtml sanitizeBookXhtml(const QString &html, const QString &bookRoot,
                                const QString &baseDocRel)
{
    SanitizedHtml result;
    const QVector<HtmlToken> tokens = HtmlLite::tokenize(html);
    QString out;
    out.reserve(html.size());
    QStringList ids;
    QSet<QString> idSet;

    QString skipTag;
    int skipDepth = 0;

    auto addId = [&](const QString &id) {
        if (!id.isEmpty() && !idSet.contains(id)) {
            idSet.insert(id);
            ids << id;
        }
    };

    for (const HtmlToken &t : tokens) {
        if (t.type == HtmlToken::Type::Text) {
            if (skipDepth > 0)
                continue;
            QString clean = t.text;
            clean.remove(QChar(0x2063)); // reserve U+2063 for internal position markers
            out += HtmlLite::escapeHtml(clean);
            continue;
        }
        if (t.type == HtmlToken::Type::Comment || t.type == HtmlToken::Type::Doctype ||
            t.type == HtmlToken::Type::Declaration)
            continue;

        if (t.type == HtmlToken::Type::StartTag) {
            const QString &name = t.name;
            if (skipDepth > 0) {
                if (name == skipTag && !t.selfClosing)
                    ++skipDepth;
                continue;
            }
            if (isDropWithContent(name)) {
                if (!t.selfClosing && !isVoidTag(name)) {
                    skipTag = name;
                    skipDepth = 1;
                }
                continue;
            }
            if (!isAllowedTag(name))
                continue; // unwrap unknown/unsupported container tags

            // Attributes allowed by our reader theme.
            QString id = t.attr(QStringLiteral("id"));
            if (name == QLatin1String("a") && id.isEmpty())
                id = t.attr(QStringLiteral("name"));
            id.remove(QChar(0x2063));
            id.remove(QLatin1Char('\n'));
            id.remove(QLatin1Char('\r'));

            QString href;
            if (name == QLatin1String("a")) {
                const QString rawHref = t.attr(QStringLiteral("href")).trimmed();
                if (!rawHref.isEmpty()) {
                    if (rawHref.startsWith(QLatin1Char('#'))) {
                        href = rawHref;
                    } else if (isSafeExternalLink(rawHref)) {
                        href = rawHref;
                    } else if (!hasUnsafeScheme(rawHref)) {
                        const SplitHref split = splitHref(rawHref);
                        if (split.path.isEmpty()) {
                            if (!split.fragment.isEmpty())
                                href = QLatin1Char('#') + split.fragment;
                        } else {
                            UriResolution r = resolveBookUri(bookRoot, baseDocRel, split.path, true);
                            if (r.ok && !r.external && !r.escapedRoot) {
                                href = r.relPath;
                                if (!split.fragment.isEmpty())
                                    href += QLatin1Char('#') + split.fragment;
                            }
                        }
                    }
                }
            }

            QString imgSrc;
            bool keepElement = true;
            if (name == QLatin1String("img")) {
                const QString rawSrc = t.attr(QStringLiteral("src")).trimmed();
                if (rawSrc.isEmpty() || hasUnsafeScheme(rawSrc) || rawSrc.startsWith(QLatin1String("//"))) {
                    keepElement = false;
                } else {
                    const SplitHref split = splitHref(rawSrc);
                    UriResolution r = resolveBookUri(bookRoot, baseDocRel, split.path, true);
                    if (!r.ok || r.external || r.escapedRoot || !r.exists) {
                        keepElement = false;
                    } else {
                        QString lower = r.relPath.toLower();
                        if (lower.endsWith(QLatin1String(".svg")) ||
                            lower.endsWith(QLatin1String(".svgz")) ||
                            lower.endsWith(QLatin1String(".html")) ||
                            lower.endsWith(QLatin1String(".xhtml")) ||
                            lower.endsWith(QLatin1String(".js")))
                            keepElement = false;
                        else
                            imgSrc = r.relPath;
                    }
                }
                if (!keepElement)
                    continue;
            }
            if (name == QLatin1String("a") && t.hasAttr(QStringLiteral("href")) && href.isEmpty())
                keepElement = false; // strip unsafe link but keep its text
            if (!keepElement)
                continue;

            if (!id.isEmpty())
                addId(id);

            out += QLatin1Char('<') + name;
            if (!id.isEmpty())
                out += QStringLiteral(" id=\"") + HtmlLite::escapeAttr(id) + QLatin1Char('"');
            const QString lang = t.attr(QStringLiteral("lang"));
            if (!lang.isEmpty())
                out += QStringLiteral(" lang=\"") + HtmlLite::escapeAttr(lang) + QLatin1Char('"');
            const QString dir = t.attr(QStringLiteral("dir")).toLower();
            if (dir == QLatin1String("ltr") || dir == QLatin1String("rtl"))
                out += QStringLiteral(" dir=\"") + dir + QLatin1Char('"');
            if (name == QLatin1String("a") && !href.isEmpty())
                out += QStringLiteral(" href=\"") + HtmlLite::escapeAttr(href) + QLatin1Char('"');
            if (name == QLatin1String("img")) {
                out += QStringLiteral(" src=\"") + HtmlLite::escapeAttr(imgSrc) + QLatin1Char('"');
                out += QStringLiteral(" alt=\"") + HtmlLite::escapeAttr(t.attr(QStringLiteral("alt"))) + QLatin1Char('"');
                const QString w = t.attr(QStringLiteral("width"));
                const QString h = t.attr(QStringLiteral("height"));
                bool wok = false, hok = false;
                const int wi = w.toInt(&wok);
                const int hi = h.toInt(&hok);
                if (wok && wi > 0 && wi <= 4096)
                    out += QStringLiteral(" width=\"%1\"").arg(wi);
                if (hok && hi > 0 && hi <= 4096)
                    out += QStringLiteral(" height=\"%1\"").arg(hi);
            }
            if (name == QLatin1String("td") || name == QLatin1String("th")) {
                const QString cs = t.attr(QStringLiteral("colspan"));
                const QString rs = t.attr(QStringLiteral("rowspan"));
                bool ok = false;
                const int csi = cs.toInt(&ok);
                if (ok && csi >= 1 && csi <= 100)
                    out += QStringLiteral(" colspan=\"%1\"").arg(csi);
                const int rsi = rs.toInt(&ok);
                if (ok && rsi >= 1 && rsi <= 100)
                    out += QStringLiteral(" rowspan=\"%1\"").arg(rsi);
            }
            const QString title = t.attr(QStringLiteral("title"));
            if (!title.isEmpty())
                out += QStringLiteral(" title=\"") + HtmlLite::escapeAttr(title) + QLatin1Char('"');
            const QString alt = t.attr(QStringLiteral("alt"));
            if (name != QLatin1String("img") && !alt.isEmpty())
                out += QStringLiteral(" alt=\"") + HtmlLite::escapeAttr(alt) + QLatin1Char('"');
            if (t.selfClosing || isVoidTag(name))
                out += QLatin1String("/>");
            else
                out += QLatin1Char('>');
            continue;
        }

        if (t.type == HtmlToken::Type::EndTag) {
            const QString &name = t.name;
            if (skipDepth > 0) {
                if (name == skipTag) {
                    --skipDepth;
                    if (skipDepth <= 0)
                        skipTag.clear();
                }
                continue;
            }
            if (!isAllowedTag(name) || isVoidTag(name))
                continue;
            out += QStringLiteral("</") + name + QLatin1Char('>');
        }
    }

    result.html = out;
    result.ids = ids;
    return result;
}

QStringList extractHtmlIds(const QString &html)
{
    QStringList ids;
    QSet<QString> seen;
    for (const HtmlToken &t : HtmlLite::tokenize(html)) {
        if (t.type != HtmlToken::Type::StartTag)
            continue;
        QString id = t.attr(QStringLiteral("id"));
        if (id.isEmpty() && t.name == QLatin1String("a"))
            id = t.attr(QStringLiteral("name"));
        if (!id.isEmpty() && !seen.contains(id)) {
            seen.insert(id);
            ids << id;
        }
    }
    return ids;
}

} // namespace daisy
