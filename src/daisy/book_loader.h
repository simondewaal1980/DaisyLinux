#pragma once

#include "core/models.h"
#include "daisy/ncc_parser.h"
#include "daisy/text_index.h"
#include "daisy/timeline.h"

#include <QString>
#include <QVector>
#include <memory>

namespace daisy {

struct LoadedBook {
    bool valid = false;
    QString error;
    Book book;
    QString rootPath;
    QString nccRelPath;
    QVector<NavNode> navNodes;
    Timeline timeline;
    QVector<Diagnostic> diagnostics;
    std::shared_ptr<TextIndex> textIndex;

    const QVector<Phrase> &phrases() const { return timeline.phrases; }
    const NavNode *navNodeById(int id) const;
    int navNodeIndexById(int id) const;
    QString diagnosticSummary() const;
};

/// Compute a content-derived fingerprint for deduplication (file names, sizes and
/// the content of text-based documents; audio/image files by size and sampled bytes).
QString computeBookContentHash(const QString &bookRoot);

/// Load and validate a DAISY 2.02 book from a directory containing ncc.html.
/// Computing the content hash reads the text files and all audio/image headers; pass
/// false when the caller already has the catalog entry (e.g. when opening a book).
LoadedBook loadBookPackage(const QString &rootDir, const QString &nccRelPath = QString(),
                           bool computeContentHash = true);

/// Find all text documents (XHTML/ncc) referenced by a loaded book, used by tests.
QStringList referencedTextDocuments(const LoadedBook &loaded);

} // namespace daisy
