#include "daisy/text_index.h"

#include "daisy/encoding.h"
#include "daisy/html_lite.h"
#include "daisy/uri.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <algorithm>
#include <climits>
#include <QTextCursor>

namespace daisy {

static QString keyFor(const QString &rel)
{
    QString k = rel;
    k.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return k.toLower();
}

QString TextIndex::makeStartMarker(int idx)
{
    return QString(QChar(0x2063)) + QStringLiteral("DLM%1S").arg(idx) + QString(QChar(0x2063));
}

QString TextIndex::makeEndMarker(int idx)
{
    return QString(QChar(0x2063)) + QStringLiteral("DLM%1E").arg(idx) + QString(QChar(0x2063));
}

static const QRegularExpression &markerRegex()
{
    static const QRegularExpression re(QStringLiteral("\\x{2063}DLM\\d+[SE]\\x{2063}"));
    return re;
}

QString TextIndex::stripMarkers(const QString &text)
{
    QString out = text;
    out.remove(markerRegex());
    return out;
}

struct MarkerSpan {
    int start = 0;
    int length = 0;
};

// Locate all internal position markers in document coordinates.
static QVector<MarkerSpan> findMarkerSpans(QTextDocument &doc)
{
    QVector<MarkerSpan> spans;
    int from = 0;
    while (true) {
        const QTextCursor c = doc.find(markerRegex(), from);
        if (c.isNull() || !c.hasSelection())
            break;
        const int start = c.selectionStart();
        const int end = c.selectionEnd();
        spans.append({start, end - start});
        from = end;
    }
    return spans;
}

// Remove markers from a rendered document. Positions in the clean document are
// shifted by the lengths of the removed markers that precede them.
static int cleanPosition(int position, const QVector<MarkerSpan> &spans)
{
    int removed = 0;
    for (const MarkerSpan &span : spans) {
        if (span.start + span.length <= position) {
            removed += span.length;
        } else if (span.start < position) {
            removed += position - span.start;
            break;
        } else {
            break;
        }
    }
    return qMax(0, position - removed);
}

static void removeMarkerSpans(QTextDocument &doc, const QVector<MarkerSpan> &spans)
{
    QTextCursor cursor(&doc);
    cursor.beginEditBlock();
    for (int i = spans.size() - 1; i >= 0; --i) {
        const MarkerSpan &span = spans.at(i);
        cursor.setPosition(span.start);
        cursor.setPosition(span.start + span.length, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
    }
    cursor.endEditBlock();
}

struct MarkerInsertion {
    int pos = 0;
    int order = 0;
    QString text;
};

// Inject invisible markers around/inside elements that have an id.
// Markers are inserted after the start tag and before the matching end tag so the
// resulting character range covers the element's content. Void elements are wrapped.
static QString injectMarkers(const QString &html, const QStringList &ids,
                             QHash<int, QString> *idByMarkerIndex = nullptr)
{
    QHash<QString, int> idset;
    for (int i = 0; i < ids.size(); ++i)
        idset.insert(ids.at(i), i);
    if (idByMarkerIndex) {
        for (int i = 0; i < ids.size(); ++i)
            idByMarkerIndex->insert(i, ids.at(i));
    }

    const QVector<HtmlToken> tokens = HtmlLite::tokenize(html);
    QVector<MarkerInsertion> insertions;
    int order = 0;
    auto addInsertion = [&](int pos, const QString &text) {
        insertions.append({pos, order++, text});
    };

    static const QStringList voidTags = {
        QStringLiteral("area"), QStringLiteral("base"), QStringLiteral("br"), QStringLiteral("col"),
        QStringLiteral("embed"), QStringLiteral("hr"), QStringLiteral("img"), QStringLiteral("input"),
        QStringLiteral("link"), QStringLiteral("meta"), QStringLiteral("param"), QStringLiteral("source"),
        QStringLiteral("track"), QStringLiteral("wbr"),
    };

    struct OpenEntry {
        QString tag;
        int markerIndex = -1;
    };
    QVector<OpenEntry> stack;

    for (const HtmlToken &t : tokens) {
        if (t.type == HtmlToken::Type::StartTag) {
            const QString id = t.attr(QStringLiteral("id"));
            const int markerIndex = id.isEmpty() ? -1 : idset.value(id, -1);
            const bool isVoid = t.selfClosing || voidTags.contains(t.name);
            if (markerIndex >= 0) {
                if (isVoid) {
                    // Wrap void elements (br, img) with start/end markers.
                    addInsertion(t.startPos, TextIndex::makeStartMarker(markerIndex));
                    addInsertion(t.endPos, TextIndex::makeEndMarker(markerIndex));
                } else {
                    addInsertion(t.endPos, TextIndex::makeStartMarker(markerIndex));
                    stack.append({t.name, markerIndex});
                }
            } else if (!isVoid) {
                stack.append({t.name, -1});
            }
        } else if (t.type == HtmlToken::Type::EndTag) {
            // Find the innermost matching open element; tolerate mismatched markup.
            int match = -1;
            for (int i = stack.size() - 1; i >= 0; --i) {
                if (stack.at(i).tag == t.name) {
                    match = i;
                    break;
                }
            }
            if (match >= 0) {
                for (int i = stack.size() - 1; i >= match; --i) {
                    if (stack.at(i).markerIndex >= 0) {
                        if (i == match)
                            addInsertion(t.startPos, TextIndex::makeEndMarker(stack.at(i).markerIndex));
                        else
                            addInsertion(t.startPos, TextIndex::makeEndMarker(stack.at(i).markerIndex));
                    }
                }
                stack.resize(match);
            }
        }
    }
    // Close markers for any unclosed elements at the end of the document.
    for (int i = stack.size() - 1; i >= 0; --i) {
        if (stack.at(i).markerIndex >= 0)
            addInsertion(html.size(), TextIndex::makeEndMarker(stack.at(i).markerIndex));
    }

    std::sort(insertions.begin(), insertions.end(), [](const MarkerInsertion &a, const MarkerInsertion &b) {
        if (a.pos != b.pos)
            return a.pos < b.pos;
        return a.order < b.order;
    });

    QString out;
    out.reserve(html.size() + insertions.size() * 16);
    int last = 0;
    for (const MarkerInsertion &ins : insertions) {
        const int p = qBound(0, ins.pos, html.size());
        if (p > last) {
            out += html.mid(last, p - last);
            last = p;
        }
        out += ins.text;
    }
    if (last < html.size())
        out += html.mid(last);
    return out;
}

// Find marker via QTextDocument::find; returns false if not found.
static bool findMarker(QTextDocument &doc, const QString &marker, int *pos)
{
    QTextCursor c = doc.find(marker, 0);
    if (c.isNull() || !c.hasSelection())
        return false;
    *pos = c.selectionStart();
    return true;
}

bool TextIndex::addDocument(const QString &bookRoot, const QString &relPath, const QString &rawHtml)
{
    PreparedTextDocument prep;
    prep.relPath = relPath;
    prep.rawHtml = rawHtml;

    const SanitizedHtml sanitized = sanitizeBookXhtml(rawHtml, bookRoot, relPath);
    prep.sanitizedHtml = sanitized.html;
    prep.ids = sanitized.ids;
    prep.markedHtml = injectMarkers(prep.sanitizedHtml, prep.ids);

    QTextDocument doc;
    doc.setHtml(prep.markedHtml);
    const QVector<MarkerSpan> markerSpans = findMarkerSpans(doc);

    for (int i = 0; i < prep.ids.size(); ++i) {
        const QString &id = prep.ids.at(i);
        int startMarkerPos = -1;
        int endMarkerPos = -1;
        const bool s = findMarker(doc, TextIndex::makeStartMarker(i), &startMarkerPos);
        const bool e = findMarker(doc, TextIndex::makeEndMarker(i), &endMarkerPos);
        int start = 0;
        int end = 0;
        if (s) {
            // Start position after the start marker itself.
            start = startMarkerPos + TextIndex::makeStartMarker(i).size();
        } else {
            // Fallback: locate in plain text if the document dropped the marker in a
            // structural context; clamp to valid range.
            const QString plain = doc.toPlainText();
            const int p = plain.indexOf(TextIndex::makeStartMarker(i));
            start = p >= 0 ? p + TextIndex::makeStartMarker(i).size() : 0;
        }
        if (e) {
            end = endMarkerPos;
        } else {
            const QString plain = doc.toPlainText();
            const int p = plain.indexOf(TextIndex::makeEndMarker(i));
            if (p >= 0)
                end = p;
            else
                end = s ? doc.characterCount() - 1 : doc.characterCount() - 1;
        }
        if (end < start)
            end = start;
        TextRange range;
        range.document = relPath;
        range.start = cleanPosition(start, markerSpans);
        range.end = cleanPosition(end, markerSpans);
        if (range.end < range.start)
            range.end = range.start;
        prep.ranges.insert(id, range);
    }

    const QString key = keyFor(relPath);
    docs_.insert(key, prep);
    canonicalPaths_.insert(key, relPath);
    return true;
}

bool TextIndex::loadDocument(const QString &bookRoot, const QString &relPath,
                             const QString &encodingHint)
{
    const QString abs = QDir(bookRoot).absoluteFilePath(relPath);
    QFile f(abs);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray bytes = f.readAll();
    const QString html = decodeTextBytes(bytes, nullptr, encodingHint);
    return addDocument(bookRoot, relPath, html);
}

const PreparedTextDocument *TextIndex::document(const QString &relPath) const
{
    const auto it = docs_.constFind(keyFor(relPath));
    if (it == docs_.constEnd())
        return nullptr;
    return &it.value();
}

QStringList TextIndex::documentPaths() const
{
    QStringList out;
    for (auto it = canonicalPaths_.constBegin(); it != canonicalPaths_.constEnd(); ++it)
        out << it.value();
    out.sort(Qt::CaseInsensitive);
    return out;
}

void TextIndex::addNavRange(const QString &relPath, int navNodeId, const TextRange &range)
{
    NavTextRange r;
    r.navNodeId = navNodeId;
    r.start = range.start;
    r.end = range.end;
    navRanges_[keyFor(relPath)].append(r);
}

int TextIndex::navNodeAtPosition(const QString &relPath, int position) const
{
    const auto it = navRanges_.constFind(keyFor(relPath));
    if (it == navRanges_.constEnd())
        return -1;
    int best = -1;
    int bestSpan = INT_MAX;
    for (const NavTextRange &r : it.value()) {
        if (position >= r.start && position <= r.end) {
            const int span = r.end - r.start;
            if (span < bestSpan) {
                bestSpan = span;
                best = r.navNodeId;
            }
        }
    }
    return best;
}

int TextIndex::navNodeForRange(const QString &relPath, int start, int end) const
{
    const auto it = navRanges_.constFind(keyFor(relPath));
    if (it == navRanges_.constEnd())
        return -1;
    int best = -1;
    int bestDist = INT_MAX;
    for (const NavTextRange &r : it.value()) {
        if (r.start <= start && end <= r.end) {
            const int dist = (start - r.start) + (r.end - end);
            if (dist < bestDist) {
                bestDist = dist;
                best = r.navNodeId;
            }
        }
    }
    return best;
}

void TextIndex::renderDocument(const PreparedTextDocument &prep, QTextDocument *doc,
                               const QUrl &baseUrl, const QString &defaultStyleSheet)
{
    if (!doc)
        return;
    if (!defaultStyleSheet.isEmpty())
        doc->setDefaultStyleSheet(defaultStyleSheet);
    doc->setBaseUrl(baseUrl);
    doc->setHtml(prep.markedHtml);
    removeMarkerSpans(*doc, findMarkerSpans(*doc));
}

} // namespace daisy
