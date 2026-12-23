#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace daisy {

struct HtmlAttr {
    QString name;   ///< lower-case attribute name
    QString value;  ///< entity-decoded value
};

struct HtmlToken {
    enum class Type { StartTag, EndTag, Text, Comment, Doctype, Declaration };
    Type type = Type::Text;
    QString name;   ///< lower-case tag name for StartTag/EndTag
    QVector<HtmlAttr> attributes;
    bool selfClosing = false;
    bool rawText = false;
    QString text;   ///< text content for Text/Comment/Doctype/Declaration
    int startPos = -1;
    int endPos = -1;

    bool hasAttr(const QString &attr) const;
    QString attr(const QString &attr) const;
};

/// Tolerant, non-validating HTML/XHTML tokenizer. Never resolves external entities
/// and never performs network or file access.
class HtmlLite {
public:
    static QVector<HtmlToken> tokenize(const QString &html, bool decodeEntities = true);
    static QString decodeEntities(const QString &text);
    static QString escapeHtml(const QString &text);
    static QString escapeAttr(const QString &text);
};

struct SanitizedHtml {
    QString html;
    QStringList ids;
};

/// Sanitize a book XHTML document for QTextDocument display.
/// Removes active content, forms, frames, external resources and event handlers,
/// resolves local links/images inside the book root and keeps internal fragments.
SanitizedHtml sanitizeBookXhtml(const QString &html, const QString &bookRoot,
                                const QString &baseDocRel);

/// Collect all id / a[name] values in a document (for tests and cover scanning).
QStringList extractHtmlIds(const QString &html);

} // namespace daisy
