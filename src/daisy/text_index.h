#pragma once

#include "core/models.h"

#include <QHash>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QTextDocument>
#include <QUrl>
#include <QVector>
#include <memory>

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
    /// Register a known text document without reading or parsing it yet. The document
    /// is loaded lazily on first access through document().
    void registerDocument(const QString &bookRoot, const QString &relPath,
                          const QString &encodingHint = QString());

    const PreparedTextDocument *document(const QString &relPath) const;
    QStringList documentPaths() const;
    int documentCount() const
    {
        return static_cast<int>(docs_.size() + pending_.size());
    }

    void addNavRange(const QString &relPath, int navNodeId, const TextRange &range);
    /// Register a navigation node for an element ID without forcing the document to be
    /// loaded immediately; the range is attached when the document is indexed.
    void registerNavTarget(const QString &relPath, const QString &elementId, int navNodeId);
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
    struct PendingDocument {
        QString bookRoot;
        QString relPath;
        QString encodingHint;
    };

    void resolvePendingNavTargets(const QString &key, const PreparedTextDocument &prep);

    QHash<QString, std::shared_ptr<PreparedTextDocument>> docs_; ///< key: lower-case relative path
    QHash<QString, QString> canonicalPaths_;                 ///< lower-case -> actual rel path
    QHash<QString, PendingDocument> pending_;                ///< deferred documents by lower-case key
    QHash<QString, QVector<NavTextRange>> navRanges_;         ///< key: lower-case rel path
    QHash<QString, QVector<QPair<QString, int>>> pendingNavTargets_; ///< doc key -> (elementId, navNodeId)
};

} // namespace daisy
