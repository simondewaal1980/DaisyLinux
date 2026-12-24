#pragma once

#include "core/models.h"
#include "daisy/importer.h"
#include "library/catalog.h"
#include "library/cover_manager.h"

#include <QString>
#include <QStringList>
#include <functional>

namespace daisy {

struct ImportResult {
    bool ok = false;
    bool duplicate = false;
    bool cancelled = false;
    bool needsChoice = false;
    bool partialSelection = false;
    QString error;
    QString message;
    QString bookId;
    QStringList importedBookIds;
    QStringList candidateTitles;
};

/// Imports folders/ZIPs atomically into the library, detects covers and registers
/// books in the SQLite catalog. Staging is always cleaned up on failure.
class ImportService {
public:
    using Chooser = std::function<QList<int>(const QStringList &titles)>;

    ImportService(Catalog *catalog, CoverManager *covers, const QString &libraryBooksDir,
                  const QString &stagingDir);

    QString libraryBooksDir() const { return booksDir_; }
    QString stagingDir() const { return stagingDir_; }

    ImportResult importPath(const QString &path, const Chooser &chooser = {});
    ImportResult importStaged(const QString &stagingDir, const PackageAnalysis &analysis,
                              const Chooser &chooser = {});
    ImportResult removeBook(const Book &book);

    /// Remove leftover import-* directories from earlier crashed runs.
    int cleanupOldStaging();

private:
    ImportResult importBookRoot(const QString &bookAbsRoot, const QString &stagingRoot,
                                ImportResult &aggregate);
    bool moveBookDirectory(const QString &sourceDir, const QString &destDir, QString *error);
    bool writeDiagnostics(const QString &destDir, const LoadedBook &loaded) const;
    bool removeDirectorySafe(const QString &dir) const;

    Catalog *catalog_ = nullptr;
    CoverManager *covers_ = nullptr;
    QString booksDir_;
    QString stagingDir_;
};

} // namespace daisy
