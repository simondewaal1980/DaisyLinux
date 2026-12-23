#pragma once

#include <QByteArray>
#include <QString>

namespace daisy {

enum class TextEncoding {
    Utf8,
    Utf16LE,
    Utf16BE,
    Iso88591,
    Windows1252,
};

QString encodingName(TextEncoding enc);
bool encodingFromLabel(const QString &label, TextEncoding *out);

/// Detect text encoding from BOM, XML declaration, http-equiv/meta charset,
/// ncc:charset, an optional inherited hint and finally fallback heuristics.
TextEncoding detectEncoding(const QByteArray &bytes, const QString &inheritedHint = QString());

QString decodeTextBytes(const QByteArray &bytes, TextEncoding *used = nullptr,
                        const QString &inheritedHint = QString());
QString decodeNccBytes(const QByteArray &bytes, TextEncoding *used = nullptr);

} // namespace daisy
