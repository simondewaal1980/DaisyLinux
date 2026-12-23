#include "daisy/smil_parser.h"

#include "core/clock.h"
#include "daisy/encoding.h"
#include "daisy/uri.h"

#include <QFile>
#include <QXmlStreamReader>

namespace daisy {

static QString localName(const QString &name)
{
    const int colon = name.lastIndexOf(QLatin1Char(':'));
    return colon >= 0 ? name.mid(colon + 1) : name;
}

static QString attrLocal(const QXmlStreamAttributes &attrs, const QString &name)
{
    for (const QXmlStreamAttribute &a : attrs) {
        if (localName(a.name().toString()).compare(name, Qt::CaseInsensitive) == 0)
            return a.value().toString();
    }
    return QString();
}

static bool hasAttrLocal(const QXmlStreamAttributes &attrs, const QString &name)
{
    for (const QXmlStreamAttribute &a : attrs) {
        if (localName(a.name().toString()).compare(name, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

// Strips DOCTYPE declarations so no external DTD is ever considered.
static QString stripDoctype(const QString &xml)
{
    QString out;
    out.reserve(xml.size());
    int pos = 0;
    while (pos < xml.size()) {
        const int idx = xml.indexOf(QLatin1String("<!DOCTYPE"), pos, Qt::CaseInsensitive);
        if (idx < 0) {
            out += xml.mid(pos);
            break;
        }
        out += xml.mid(pos, idx - pos);
        int i = idx + 9;
        int bracketDepth = 0;
        bool inQuote = false;
        QChar quote;
        while (i < xml.size()) {
            const QChar c = xml.at(i);
            if (inQuote) {
                if (c == quote)
                    inQuote = false;
            } else if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
                inQuote = true;
                quote = c;
            } else if (c == QLatin1Char('[')) {
                ++bracketDepth;
            } else if (c == QLatin1Char(']')) {
                if (bracketDepth > 0)
                    --bracketDepth;
            } else if (c == QLatin1Char('>') && bracketDepth == 0) {
                ++i;
                break;
            }
            ++i;
        }
        pos = i;
    }
    return out;
}

SmilData parseSmil(const QString &rawXml, const QString &bookRoot, const QString &smilRelPath)
{
    SmilData data;
    data.smilRelPath = smilRelPath;
    const QString xml = stripDoctype(rawXml);

    struct SeqScope {
        QString id;
        int firstPhrase = -1;
    };
    QVector<SeqScope> seqStack;
    QVector<int> parStack; // local phrase indices for open <par> elements
    QHash<QString, UriResolution> textUriCache;
    QHash<QString, UriResolution> audioUriCache;

    auto resolveCached = [&](QHash<QString, UriResolution> &cache, const QString &key,
                             const QString &href, bool includeFragment) -> UriResolution {
        const auto it = cache.constFind(key);
        if (it != cache.constEnd())
            return it.value();
        const UriResolution r = resolveBookUri(bookRoot, smilRelPath,
                                               includeFragment ? href : splitHref(href).path, false);
        cache.insert(key, r);
        return r;
    };

    auto registerPhraseId = [&](const QString &id, int phraseIndex) {
        if (id.isEmpty() || phraseIndex < 0)
            return;
        if (data.idToPhrase.contains(id)) {
            if (data.idToPhrase.value(id) != phraseIndex) {
                data.diagnostics.append({Severity::Warning, QStringLiteral("duplicate-smil-id"),
                                         QStringLiteral("Dubbel SMIL-ID '%1'; eerste verwijzing blijft gelden.").arg(id),
                                         smilRelPath, phraseIndex});
            }
            return;
        }
        data.idToPhrase.insert(id, phraseIndex);
        data.phrases[phraseIndex].ids << id;
    };

    auto newPhrase = [&](const QString &id) -> int {
        SmilPhrase p;
        p.localId = id;
        const int idx = data.phrases.size();
        data.phrases.append(p);
        for (SeqScope &scope : seqStack) {
            if (scope.firstPhrase < 0)
                scope.firstPhrase = idx;
        }
        registerPhraseId(id, idx);
        return idx;
    };

    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::Invalid) {
            data.diagnostics.append({Severity::Warning, QStringLiteral("smil-xml-error"),
                                     QStringLiteral("XML-fout in %1 (regel %2): %3")
                                         .arg(smilRelPath).arg(reader.lineNumber()).arg(reader.errorString()),
                                     smilRelPath, -1});
            break;
        }
        if (token == QXmlStreamReader::StartElement) {
            const QString tag = localName(reader.name().toString()).toLower();
            const QString id = attrLocal(reader.attributes(), QStringLiteral("id"));

            if (tag == QLatin1String("seq")) {
                SeqScope scope;
                scope.id = id;
                seqStack.append(scope);
                continue;
            }
            if (tag == QLatin1String("par")) {
                const int idx = newPhrase(id);
                parStack.append(idx);
                continue;
            }
            if (tag == QLatin1String("text")) {
                const QString src = attrLocal(reader.attributes(), QStringLiteral("src"));
                int phraseIndex = parStack.isEmpty() ? -1 : parStack.last();
                if (phraseIndex < 0) {
                    // Text outside a par becomes its own phrase (text-only / ncc text target).
                    phraseIndex = newPhrase(id);
                } else {
                    registerPhraseId(id, phraseIndex);
                }
                if (src.isEmpty()) {
                    data.diagnostics.append({Severity::Warning, QStringLiteral("text-without-src"),
                                             QStringLiteral("SMIL <text> zonder src in %1").arg(smilRelPath),
                                             smilRelPath, phraseIndex});
                    continue;
                }
                if (!data.phrases[phraseIndex].text.has_value()) {
                    const SplitHref split = splitHref(src);
                    if (split.path.isEmpty()) {
                        // Same-document reference: ignore as text reference.
                        continue;
                    }
                    const UriResolution r = resolveCached(textUriCache, src, src, true);
                    if (r.external || r.escapedRoot) {
                        data.diagnostics.append({Severity::Warning, QStringLiteral("text-outside-book"),
                                                 QStringLiteral("Tekstverwijzing buiten boekmap geweigerd: %1").arg(src),
                                                 smilRelPath, phraseIndex});
                        continue;
                    }
                    TextRef ref;
                    ref.document = r.relPath;
                    ref.elementId = r.fragment;
                    data.phrases[phraseIndex].text = ref;
                    if (!r.exists) {
                        data.diagnostics.append({Severity::Warning, QStringLiteral("missing-text-document"),
                                                 QStringLiteral("Tekstdocument niet gevonden: %1").arg(r.relPath),
                                                 smilRelPath, phraseIndex});
                    } else if (ref.elementId.isEmpty()) {
                        data.diagnostics.append({Severity::Warning, QStringLiteral("text-without-fragment"),
                                                 QStringLiteral("Tekstverwijzing zonder fragment-ID: %1").arg(src),
                                                 smilRelPath, phraseIndex});
                    }
                }
                continue;
            }
            if (tag == QLatin1String("audio")) {
                int phraseIndex = parStack.isEmpty() ? -1 : parStack.last();
                if (phraseIndex < 0) {
                    // Every <audio> outside a <par> is its own phrase without text.
                    phraseIndex = newPhrase(id);
                } else {
                    registerPhraseId(id, phraseIndex);
                }
                const QString src = attrLocal(reader.attributes(), QStringLiteral("src"));
                AudioClip clip;
                clip.originalHref = src;
                if (src.isEmpty()) {
                    clip.playable = false;
                    clip.error = QStringLiteral("audio zonder src");
                    data.diagnostics.append({Severity::Warning, QStringLiteral("audio-without-src"),
                                             QStringLiteral("SMIL <audio> zonder src in %1").arg(smilRelPath),
                                             smilRelPath, phraseIndex});
                    data.phrases[phraseIndex].clips.append(clip);
                    continue;
                }
                const UriResolution r = resolveCached(audioUriCache, src, src, false);
                if (r.external || r.escapedRoot || r.relPath.isEmpty()) {
                    clip.playable = false;
                    clip.error = QStringLiteral("audio buiten boekmap");
                    data.diagnostics.append({Severity::Warning, QStringLiteral("audio-outside-book"),
                                             QStringLiteral("Audioverwijzing buiten boekmap geweigerd: %1").arg(src),
                                             smilRelPath, phraseIndex});
                    data.phrases[phraseIndex].clips.append(clip);
                    continue;
                }
                clip.source = r.relPath;
                if (!r.exists) {
                    clip.playable = false;
                    clip.error = QStringLiteral("audiobestand niet gevonden");
                    data.diagnostics.append({Severity::Warning, QStringLiteral("missing-audio"),
                                             QStringLiteral("Audiobestand niet gevonden: %1 (verwijzing %2)")
                                                 .arg(r.relPath, src),
                                             smilRelPath, phraseIndex});
                }

                const QString beginStr = hasAttrLocal(reader.attributes(), QStringLiteral("clip-begin"))
                                             ? attrLocal(reader.attributes(), QStringLiteral("clip-begin"))
                                             : attrLocal(reader.attributes(), QStringLiteral("clipBegin"));
                double begin = 0.0;
                if (!beginStr.isEmpty()) {
                    QString err;
                    if (!parseClockValue(beginStr, &begin, &err) || begin < 0.0) {
                        clip.playable = false;
                        clip.error = QStringLiteral("ongeldige clip-begin");
                        data.diagnostics.append({Severity::Warning, QStringLiteral("invalid-clip-begin"),
                                                 QStringLiteral("Ongeldige clip-begin '%1' in %2: %3")
                                                     .arg(beginStr, smilRelPath, err),
                                                 smilRelPath, phraseIndex});
                        begin = 0.0;
                    }
                }
                clip.begin = begin;

                const QString endStr = hasAttrLocal(reader.attributes(), QStringLiteral("clip-end"))
                                           ? attrLocal(reader.attributes(), QStringLiteral("clip-end"))
                                           : attrLocal(reader.attributes(), QStringLiteral("clipEnd"));
                if (!endStr.isEmpty()) {
                    double end = 0.0;
                    QString err;
                    if (!parseClockValue(endStr, &end, &err) || end < 0.0) {
                        data.diagnostics.append({Severity::Warning, QStringLiteral("invalid-clip-end"),
                                                 QStringLiteral("Ongeldige clip-end '%1' in %2: %3")
                                                     .arg(endStr, smilRelPath, err),
                                                 smilRelPath, phraseIndex});
                        clip.playable = false;
                        clip.error = QStringLiteral("ongeldige clip-end");
                    } else if (end < begin) {
                        data.diagnostics.append({Severity::Warning, QStringLiteral("clip-end-before-begin"),
                                                 QStringLiteral("clip-end (%1) ligt voor clip-begin (%2) in %3")
                                                     .arg(endStr, beginStr, smilRelPath),
                                                 smilRelPath, phraseIndex});
                        clip.playable = false;
                        clip.error = QStringLiteral("clip-einde voor begin");
                    } else {
                        clip.end = end;
                    }
                }
                data.phrases[phraseIndex].clips.append(clip);
                continue;
            }
            if (tag == QLatin1String("ref") || tag == QLatin1String("body") ||
                tag == QLatin1String("smil")) {
                // Register container IDs to the first phrase they contain (set below for containers).
                if (!id.isEmpty() && tag == QLatin1String("ref")) {
                    // <ref src="...smil"> only affects master ordering, not phrases.
                }
            }
            continue;
        }
        if (token == QXmlStreamReader::EndElement) {
            const QString tag = localName(reader.name().toString()).toLower();
            if (tag == QLatin1String("seq")) {
                if (!seqStack.isEmpty()) {
                    const SeqScope scope = seqStack.takeLast();
                    if (!scope.id.isEmpty() && scope.firstPhrase >= 0)
                        registerPhraseId(scope.id, scope.firstPhrase);
                    else if (!scope.id.isEmpty() && scope.firstPhrase < 0)
                        data.diagnostics.append({Severity::Info, QStringLiteral("empty-seq-id"),
                                                 QStringLiteral("SMIL <seq id=\"%1\"> bevat geen phrases.").arg(scope.id),
                                                 smilRelPath, -1});
                }
            } else if (tag == QLatin1String("par")) {
                if (!parStack.isEmpty())
                    parStack.removeLast();
            }
        }
    }

    // Phrase local IDs for phrases that only had a nested ID (or none).
    for (int i = 0; i < data.phrases.size(); ++i) {
        if (data.phrases[i].localId.isEmpty() && !data.phrases[i].ids.isEmpty())
            data.phrases[i].localId = data.phrases[i].ids.first();
    }
    return data;
}

SmilData loadSmilFile(const QString &absolutePath, const QString &bookRoot,
                      const QString &smilRelPath)
{
    QFile f(absolutePath);
    if (!f.open(QIODevice::ReadOnly)) {
        SmilData data;
        data.smilRelPath = smilRelPath;
        data.diagnostics.append({Severity::Warning, QStringLiteral("smil-unreadable"),
                                 QStringLiteral("SMIL-bestand kan niet worden geopend: %1").arg(smilRelPath),
                                 smilRelPath, -1});
        return data;
    }
    const QByteArray bytes = f.readAll();
    const QString xml = decodeTextBytes(bytes);
    return parseSmil(xml, bookRoot, smilRelPath);
}

QStringList parseMasterSmilRefs(const QString &rawXml, const QString &bookRoot,
                                const QString &masterRelPath)
{
    QStringList refs;
    const QString xml = stripDoctype(rawXml);
    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::Invalid)
            break;
        if (token != QXmlStreamReader::StartElement)
            continue;
        const QString tag = localName(reader.name().toString()).toLower();
        if (tag == QLatin1String("ref") || tag == QLatin1String("audio") ||
            tag == QLatin1String("seq")) {
            const QString src = attrLocal(reader.attributes(), QStringLiteral("src"));
            if (src.isEmpty())
                continue;
            const SplitHref split = splitHref(src);
            if (split.path.isEmpty())
                continue;
            const UriResolution r = resolveBookUri(bookRoot, masterRelPath, split.path, true);
            if (r.ok && r.exists && r.relPath.endsWith(QLatin1String(".smil"), Qt::CaseInsensitive)) {
                if (!refs.contains(r.relPath, Qt::CaseInsensitive))
                    refs << r.relPath;
            }
        }
    }
    return refs;
}

} // namespace daisy
