#pragma once

#include "core/models.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QTextDocument>
#include <QUrl>
#include <QVector>

namespace daisy {

struct PreparedTextDocument {
    QString relPath;
    QString rawHtml;
    QString sanitizedHtml;
    QString markedHtml;                 ///< Sanitized HTML with internal position markers for indexing only
    QStringList ids;
    QHash<QString, TextRange> ranges;   ///< Element ID -> range in rendered QTextDocument
};

struct NavTextRange {
    int navNodeId = -1;
    int start = 0;
    int end = 0;
};

class TextIndex {
public:
    /// Sanitize and index a document; baseDocRel is relative to bookRoot.
    bool addDocument(const QString &bookRoot, const QString &relPath, const QString &rawHtml);
    bool loadDocument(const QString &bookRoot, const QString &relPath,
                      const QString &encodingHint = QString());

    const PreparedTextDocument *document(const QString &relPath) const;
    QStringList documentPaths() const;
    int documentCount() const { return docs_.size(); }

    void addNavRange(const QString &relPath, int navNodeId, const TextRange &range);
    int navNodeAtPosition(const QString &relPath, int position) const;
    int navNodeForRange(const QString &relPath, int start, int end) const;

    static QString makeStartMarker(int idx);
    static QString makeEndMarker(int idx);
    static QString stripMarkers(const QString &text);

    /// Render a prepared document into an existing QTextDocument without internal markers.
    static void renderDocument(const PreparedTextDocument &prep, QTextDocument *doc,
                               const QUrl &baseUrl = QUrl(),
                               const QString &defaultStyleSheet = QString());

private:
    QHash<QString, PreparedTextDocument> docs_;              ///< key: lower-case relative path
    QHash<QString, QString> canonicalPaths_;                 ///< lower-case -> actual rel path
    QHash<QString, QVector<NavTextRange>> navRanges_;         ///< key: lower-case rel path
};

} // namespace daisy
