#include "core/models.h"

#include <QUrl>
#include <QUrlQuery>

namespace daisy {

QString dtbTypeToString(DtbType type)
{
    switch (type) {
    case DtbType::AudioOnly: return QStringLiteral("audioOnly");
    case DtbType::AudioNcc: return QStringLiteral("audioNcc");
    case DtbType::AudioPartText: return QStringLiteral("audioPartText");
    case DtbType::AudioFullText: return QStringLiteral("audioFullText");
    case DtbType::TextPartAudio: return QStringLiteral("textPartAudio");
    case DtbType::TextNcc: return QStringLiteral("textNcc");
    case DtbType::Unknown: return QStringLiteral("onbekend");
    }
    return QStringLiteral("onbekend");
}

DtbType dtbTypeFromString(const QString &value)
{
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("audioonly") || v == QLatin1String("audio-only"))
        return DtbType::AudioOnly;
    if (v == QLatin1String("audioncc") || v == QLatin1String("audio-ncc"))
        return DtbType::AudioNcc;
    if (v == QLatin1String("audioparttext") || v == QLatin1String("audio-part-text"))
        return DtbType::AudioPartText;
    if (v == QLatin1String("audiofulltext") || v == QLatin1String("audio-full-text"))
        return DtbType::AudioFullText;
    if (v == QLatin1String("textpartaudio") || v == QLatin1String("text-part-audio"))
        return DtbType::TextPartAudio;
    if (v == QLatin1String("textncc") || v == QLatin1String("text-ncc"))
        return DtbType::TextNcc;
    return DtbType::Unknown;
}

bool dtbTypeHasAudio(DtbType type)
{
    switch (type) {
    case DtbType::AudioOnly:
    case DtbType::AudioNcc:
    case DtbType::AudioPartText:
    case DtbType::AudioFullText:
    case DtbType::TextPartAudio:
        return true;
    case DtbType::TextNcc:
    case DtbType::Unknown:
        return false;
    }
    return false;
}

bool dtbTypeHasText(DtbType type)
{
    switch (type) {
    case DtbType::AudioNcc:
    case DtbType::AudioPartText:
    case DtbType::AudioFullText:
    case DtbType::TextPartAudio:
    case DtbType::TextNcc:
        return true;
    case DtbType::AudioOnly:
    case DtbType::Unknown:
        return false;
    }
    return false;
}

bool dtbTypeHasSync(DtbType type)
{
    switch (type) {
    case DtbType::AudioPartText:
    case DtbType::AudioFullText:
    case DtbType::TextPartAudio:
        return true;
    default:
        return false;
    }
}

QString bookmarkKindToString(BookmarkKind kind)
{
    switch (kind) {
    case BookmarkKind::Automatic: return QStringLiteral("automatic");
    case BookmarkKind::Manual: return QStringLiteral("manual");
    }
    return QStringLiteral("manual");
}

BookmarkKind bookmarkKindFromString(const QString &value)
{
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("automatic") || v == QLatin1String("auto") || v == QLatin1String("automatisch"))
        return BookmarkKind::Automatic;
    return BookmarkKind::Manual;
}

QString Diagnostic::severityLabel() const
{
    switch (severity) {
    case Severity::Info: return QStringLiteral("info");
    case Severity::Warning: return QStringLiteral("waarschuwing");
    case Severity::Error: return QStringLiteral("fout");
    }
    return QStringLiteral("melding");
}

QString CoverSearchQuery::queryString() const
{
    QStringList parts;
    QString t = title.simplified();
    if (!t.isEmpty())
        parts << QStringLiteral("\"%1\"").arg(t);
    QString a = author.simplified();
    if (!a.isEmpty())
        parts << a;
    const QString lang = language.trimmed().toLower();
    if (lang.startsWith(QLatin1String("nl")) || lang.startsWith(QLatin1String("af")))
        parts << QStringLiteral("boekomslag");
    else
        parts << QStringLiteral("book cover");
    return parts.join(QLatin1Char(' '));
}

QString CoverSearchQuery::googleImagesUrl() const
{
    QUrl url(QStringLiteral("https://www.google.com/search"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("tbm"), QStringLiteral("isch"));
    q.addQueryItem(QStringLiteral("q"), queryString());
    url.setQuery(q);
    return url.toString(QUrl::FullyEncoded);
}

} // namespace daisy
