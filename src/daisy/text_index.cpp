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

struct MarkerPosition {
    int start = -1;
    int end = -1;
};

static bool parseMarker(const QString &text, int *index, bool *isEnd)
{
    if (text.size() < 7 || text.at(0) != QChar(0x2063))
        return false;
    const int dlm = text.indexOf(QStringLiteral("DLM"), 1);
    if (dlm < 0)
        return false;
    const int kindPos = text.size() - 2;
    if (kindPos <= dlm + 3)
        return false;
    const QChar kind = text.at(kindPos);
    if (kind != QLatin1Char('S') && kind != QLatin1Char('E'))
        return false;
    bool ok = false;
    const int idx = text.mid(dlm + 3, kindPos - (dlm + 3)).toInt(&ok);
    if (!ok)
        return false;
    if (index)
        *index = idx;
    if (isEnd)
        *isEnd = (kind == QLatin1Char('E'));
    return true;
}

// Locate all internal position markers in document coordinates and optionally record
// start/end positions per marker index in a single scan.
static QVector<MarkerSpan> findMarkerSpans(QTextDocument &doc,
                                           QHash<int, MarkerPosition> *positions = nullptr)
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
        if (positions) {
            int idx = -1;
            bool isEnd = false;
            if (parseMarker(c.selectedText(), &idx, &isEnd)) {
                auto it = positions->find(idx);
                if (it == positions->end())
                    it = positions->insert(idx, MarkerPosition{});
                if (isEnd && it.value().end < 0)
                    it.value().end = start;
                else if (!isEnd && it.value().start < 0)
                    it.value().start = start;
            }
        }
        from = end;
    }
    return spans;
}

// Prefix sums for fast conversion from marked-document positions to clean positions.
struct MarkerCleaner {
    QVector<MarkerSpan> spans;
    QVector<int> starts;
    QVector<int> prefix; // prefix[i] = total marker length of spans [0, i)

    explicit MarkerCleaner(QVector<MarkerSpan> in)
        : spans(std::move(in))
    {
        starts.reserve(spans.size());
        prefix.reserve(spans.size() + 1);
        prefix.append(0);
        for (const MarkerSpan &span : spans) {
            starts.append(span.start);
            prefix.append(prefix.last() + span.length);
        }
    }

    int clean(int position) const
    {
        if (spans.isEmpty() || position <= spans.first().start)
            return qMax(0, position);
        const int countBefore = static_cast<int>(
            std::lower_bound(starts.cbegin(), starts.cend(), position) - starts.cbegin());
        if (countBefore == 0)
            return qMax(0, position);
        int removed = prefix.at(countBefore - 1);
        const MarkerSpan &last = spans.at(countBefore - 1);
        if (last.start + last.length <= position)
            removed += last.length;
        else
            removed += position - last.start;
        return qMax(0, position - removed);
    }
};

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
    QHash<int, MarkerPosition> markerPositions;
    const MarkerCleaner cleaner(findMarkerSpans(doc, &markerPositions));

    QString plainCache;
    bool plainReady = false;
    auto plainText = [&]() -> const QString & {
        if (!plainReady) {
            plainCache = doc.toPlainText();
            plainReady = true;
        }
        return plainCache;
    };

    for (int i = 0; i < prep.ids.size(); ++i) {
        const QString &id = prep.ids.at(i);
        const MarkerPosition mp = markerPositions.value(i);
        int start = 0;
        int end = 0;
        if (mp.start >= 0) {
            // Start position after the start marker itself.
            start = mp.start + makeStartMarker(i).size();
        } else {
            // Fallback: locate in plain text if the document dropped the marker in a
            // structural context; clamp to valid range.
            const int p = plainText().indexOf(makeStartMarker(i));
            start = p >= 0 ? p + makeStartMarker(i).size() : 0;
        }
        if (mp.end >= 0) {
            end = mp.end;
        } else {
            const int p = plainText().indexOf(makeEndMarker(i));
            if (p >= 0)
                end = p;
            else
                end = doc.characterCount() - 1;
        }
        if (end < start)
            end = start;
        TextRange range;
        range.document = relPath;
        range.start = cleaner.clean(start);
        range.end = cleaner.clean(end);
        if (range.end < range.start)
            range.end = range.start;
        prep.ranges.insert(id, range);
    }

    const QString key = keyFor(relPath);
    pending_.remove(key);
    auto shared = std::make_shared<PreparedTextDocument>(std::move(prep));
    resolvePendingNavTargets(key, *shared);
    docs_.insert(key, std::move(shared));
    canonicalPaths_.insert(key, relPath);
    return true;
}

void TextIndex::registerDocument(const QString &bookRoot, const QString &relPath,
                                 const QString &encodingHint)
{
    const QString key = keyFor(relPath);
    if (docs_.contains(key) || pending_.contains(key))
        return;
    pending_.insert(key, PendingDocument{bookRoot, relPath, encodingHint});
    canonicalPaths_.insert(key, relPath);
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
    const QString key = keyFor(relPath);
    const auto it = docs_.constFind(key);
    if (it != docs_.constEnd())
        return it.value().get();

    const auto pit = pending_.constFind(key);
    if (pit == pending_.constEnd())
        return nullptr;

    const PendingDocument pending = pit.value();
    TextIndex *self = const_cast<TextIndex *>(this);
    self->pending_.remove(key);

    QFile f(QDir(pending.bookRoot).absoluteFilePath(pending.relPath));
    if (!f.open(QIODevice::ReadOnly)) {
        self->canonicalPaths_.remove(key);
        return nullptr;
    }
    const QByteArray bytes = f.readAll();
    const QString html = decodeTextBytes(bytes, nullptr, pending.encodingHint);
    if (!self->addDocument(pending.bookRoot, pending.relPath, html)) {
        self->canonicalPaths_.remove(key);
        return nullptr;
    }
    const auto loaded = self->docs_.constFind(key);
    return loaded != self->docs_.constEnd() ? loaded.value().get() : nullptr;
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

void TextIndex::registerNavTarget(const QString &relPath, const QString &elementId, int navNodeId)
{
    if (elementId.isEmpty())
        return;
    const QString key = keyFor(relPath);
    const auto it = docs_.constFind(key);
    if (it != docs_.constEnd()) {
        const auto rit = it.value()->ranges.constFind(elementId);
        if (rit != it.value()->ranges.constEnd())
            addNavRange(relPath, navNodeId, rit.value());
        return;
    }
    pendingNavTargets_[key].append({elementId, navNodeId});
}

void TextIndex::resolvePendingNavTargets(const QString &key, const PreparedTextDocument &prep)
{
    const auto it = pendingNavTargets_.find(key);
    if (it == pendingNavTargets_.end())
        return;
    const QVector<QPair<QString, int>> targets = it.value();
    pendingNavTargets_.erase(it);
    for (const auto &target : targets) {
        const auto rit = prep.ranges.constFind(target.first);
        if (rit != prep.ranges.constEnd())
            addNavRange(prep.relPath, target.second, rit.value());
    }
}

int TextIndex::navNodeAtPosition(const QString &relPath, int position) const
{
    const QString key = keyFor(relPath);
    if (!docs_.contains(key) && pending_.contains(key))
        document(relPath);
    const auto it = navRanges_.constFind(key);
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
    const QString key = keyFor(relPath);
    if (!docs_.contains(key) && pending_.contains(key))
        document(relPath);
    const auto it = navRanges_.constFind(key);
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
