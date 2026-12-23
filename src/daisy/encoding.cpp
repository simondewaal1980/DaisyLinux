#include "daisy/encoding.h"

#include <QRegularExpression>
#include <QStringDecoder>
#include <QStringEncoder>

namespace daisy {

QString encodingName(TextEncoding enc)
{
    switch (enc) {
    case TextEncoding::Utf8: return QStringLiteral("UTF-8");
    case TextEncoding::Utf16LE: return QStringLiteral("UTF-16LE");
    case TextEncoding::Utf16BE: return QStringLiteral("UTF-16BE");
    case TextEncoding::Iso88591: return QStringLiteral("ISO-8859-1");
    case TextEncoding::Windows1252: return QStringLiteral("Windows-1252");
    }
    return QStringLiteral("UTF-8");
}

bool encodingFromLabel(const QString &label, TextEncoding *out)
{
    QString l = label.trimmed().toLower();
    // Strip quotes and trailing parameters such as "charset=windows-1252; foo".
    const int semi = l.indexOf(QLatin1Char(';'));
    if (semi >= 0)
        l = l.left(semi);
    l.remove(QLatin1Char('"'));
    l.remove(QLatin1Char('\''));
    l = l.trimmed();
    // content="text/html; charset=..."
    const int eq = l.lastIndexOf(QLatin1Char('='));
    if (eq >= 0 && l.contains(QLatin1String("charset")))
        l = l.mid(eq + 1).trimmed();
    if (l.isEmpty())
        return false;
    TextEncoding enc;
    if (l == QLatin1String("utf-8") || l == QLatin1String("utf8") || l == QLatin1String("unicode-1-1-utf-8")) {
        enc = TextEncoding::Utf8;
    } else if (l == QLatin1String("utf-16le") || l == QLatin1String("utf16le")) {
        enc = TextEncoding::Utf16LE;
    } else if (l == QLatin1String("utf-16be") || l == QLatin1String("utf16be")) {
        enc = TextEncoding::Utf16BE;
    } else if (l == QLatin1String("utf-16") || l == QLatin1String("utf16")) {
        enc = TextEncoding::Utf16LE;
    } else if (l == QLatin1String("iso-8859-1") || l == QLatin1String("iso8859-1") ||
               l == QLatin1String("iso_8859-1") || l == QLatin1String("latin1") ||
               l == QLatin1String("latin-1") || l == QLatin1String("l1") ||
               l == QLatin1String("iso-ir-100") || l == QLatin1String("cp819")) {
        enc = TextEncoding::Iso88591;
    } else if (l == QLatin1String("windows-1252") || l == QLatin1String("windows1252") ||
               l == QLatin1String("cp1252") || l == QLatin1String("win-1252") ||
               l == QLatin1String("ansi_x3.4-1968") || l == QLatin1String("us-ascii") ||
               l == QLatin1String("ascii")) {
        enc = TextEncoding::Windows1252;
    } else {
        return false;
    }
    if (out)
        *out = enc;
    return true;
}

static bool isValidUtf8(const QByteArray &bytes)
{
    QStringDecoder dec(QStringConverter::Utf8);
    const QString s = dec.decode(bytes);
    return !dec.hasError();
}

// Extract raw ASCII prefix up to maxBytes, with tags/attributes lowercased for scanning.
static QString asciiPrefix(const QByteArray &bytes, int maxBytes = 16384, int *offset = nullptr)
{
    const int n = qMin(bytes.size(), maxBytes);
    if (offset)
        *offset = n;
    return QString::fromLatin1(bytes.constData(), n);
}

static bool findMetaContent(const QString &ascii, const QString &nameNeedle,
                            QString *contentOut)
{
    // Simple, linear scan over meta tags; enough for encoding declarations.
    const QString lower = ascii.toLower();
    int pos = 0;
    while ((pos = lower.indexOf(QLatin1String("<meta"), pos)) >= 0) {
        const int end = lower.indexOf(QLatin1Char('>'), pos);
        if (end < 0)
            break;
        const QString tag = ascii.mid(pos, end - pos + 1);
        const QString tagLower = tag.toLower();
        if (tagLower.contains(nameNeedle.toLower())) {
            // Find content="..." (double or single quote, or unquoted).
            static const QRegularExpression contentRe(
                QStringLiteral("content\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s>]+))"),
                QRegularExpression::CaseInsensitiveOption);
            const auto m = contentRe.match(tag);
            if (m.hasMatch()) {
                QString c = m.captured(1);
                if (c.isEmpty())
                    c = m.captured(2);
                if (c.isEmpty())
                    c = m.captured(3);
                if (contentOut)
                    *contentOut = c.trimmed();
                return true;
            }
        }
        pos = end + 1;
    }
    return false;
}

static bool findMetaCharsetAttr(const QString &ascii, QString *charsetOut)
{
    static const QRegularExpression re(
        QStringLiteral("<meta\\b[^>]*\\bcharset\\s*=\\s*[\"']?([A-Za-z0-9._:-]+)"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(ascii);
    if (!m.hasMatch())
        return false;
    if (charsetOut)
        *charsetOut = m.captured(1);
    return true;
}

TextEncoding detectEncoding(const QByteArray &bytes, const QString &inheritedHint)
{
    if (bytes.startsWith("\xEF\xBB\xBF"))
        return TextEncoding::Utf8;
    if (bytes.startsWith("\xFF\xFE"))
        return TextEncoding::Utf16LE;
    if (bytes.startsWith("\xFE\xFF"))
        return TextEncoding::Utf16BE;

    const QString prefix = asciiPrefix(bytes);

    // 1. XML declaration: <?xml version="1.0" encoding="..."?>
    static const QRegularExpression xmlDeclRe(
        QStringLiteral("<\\?xml\\b[^>]*\\bencoding\\s*=\\s*[\"']([^\"']+)[\"']"),
        QRegularExpression::CaseInsensitiveOption);
    auto m = xmlDeclRe.match(prefix);
    if (m.hasMatch()) {
        TextEncoding enc;
        if (encodingFromLabel(m.captured(1), &enc))
            return enc;
    }

    // 2. http-equiv Content-Type or <meta charset="...">
    QString content;
    if (findMetaContent(prefix, QStringLiteral("http-equiv"), &content)) {
        TextEncoding enc;
        if (encodingFromLabel(content, &enc))
            return enc;
    }
    // Also handle content first, http-equiv later in the same tag.
    if (findMetaContent(prefix, QStringLiteral("content-type"), &content)) {
        TextEncoding enc;
        if (encodingFromLabel(content, &enc))
            return enc;
    }
    QString charset;
    if (findMetaCharsetAttr(prefix, &charset)) {
        TextEncoding enc;
        if (encodingFromLabel(charset, &enc))
            return enc;
    }

    // 3. ncc:charset metadata (also catches DAISY's older spelling).
    if (findMetaContent(prefix, QStringLiteral("ncc:charset"), &content)) {
        TextEncoding enc;
        if (encodingFromLabel(content, &enc))
            return enc;
    }

    // 4. inherited hint from the NCC (must be an actual encoding label).
    if (!inheritedHint.isEmpty()) {
        TextEncoding enc;
        if (encodingFromLabel(inheritedHint, &enc))
            return enc;
    }

    // 5. dc:language: only if it explicitly looks like an encoding label.
    if (findMetaContent(prefix, QStringLiteral("dc:language"), &content)) {
        TextEncoding enc;
        if (encodingFromLabel(content, &enc))
            return enc;
    }

    // 6. Fallback: valid UTF-8 (including pure ASCII) is modern UTF-8;
    //    otherwise old productions are treated as Windows-1252.
    if (isValidUtf8(bytes))
        return TextEncoding::Utf8;
    return TextEncoding::Windows1252;
}

QString decodeTextBytes(const QByteArray &bytes, TextEncoding *used, const QString &inheritedHint)
{
    const TextEncoding enc = detectEncoding(bytes, inheritedHint);
    if (used)
        *used = enc;
    QByteArray data = bytes;
    if (enc == TextEncoding::Utf8 && data.startsWith("\xEF\xBB\xBF"))
        data.remove(0, 3);
    if (enc == TextEncoding::Utf16LE && data.startsWith("\xFF\xFE"))
        data.remove(0, 2);
    if (enc == TextEncoding::Utf16BE && data.startsWith("\xFE\xFF"))
        data.remove(0, 2);

    switch (enc) {
    case TextEncoding::Utf8: {
        QStringDecoder dec(QStringConverter::Utf8);
        QString s = dec.decode(data);
        if (dec.hasError()) {
            // Replace malformed sequences; decoding must never crash or lose the rest.
            s = QStringDecoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless).decode(data);
            if (used)
                *used = TextEncoding::Utf8;
        }
        return s;
    }
    case TextEncoding::Utf16LE: {
        QStringDecoder dec(QStringConverter::Utf16LE);
        return dec.decode(data);
    }
    case TextEncoding::Utf16BE: {
        QStringDecoder dec(QStringConverter::Utf16BE);
        return dec.decode(data);
    }
    case TextEncoding::Iso88591:
        return QString::fromLatin1(data);
    case TextEncoding::Windows1252: {
        // Map Windows-1252 bytes 0x80-0x9F explicitly, decode the rest as Latin-1.
        static const uint16_t cp1252[32] = {
            0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
            0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
            0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
            0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
        };
        QString out;
        out.reserve(data.size());
        for (const char c : data) {
            const unsigned char u = static_cast<unsigned char>(c);
            if (u >= 0x80 && u <= 0x9F)
                out.append(QChar(cp1252[u - 0x80]));
            else
                out.append(QChar(u));
        }
        return out;
    }
    }
    return QString();
}

QString decodeNccBytes(const QByteArray &bytes, TextEncoding *used)
{
    return decodeTextBytes(bytes, used);
}

} // namespace daisy
