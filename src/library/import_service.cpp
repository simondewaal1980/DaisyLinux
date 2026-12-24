#include "library/import_service.h"

#include "audio/decoder.h"
#include "core/natural_sort.h"
#include "daisy/book_loader.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>

namespace daisy {

ImportService::ImportService(Catalog *catalog, CoverManager *covers, const QString &libraryBooksDir,
                             const QString &stagingDir)
    : catalog_(catalog)
    , covers_(covers)
    , booksDir_(QDir::cleanPath(libraryBooksDir))
    , stagingDir_(QDir::cleanPath(stagingDir))
{
}

static bool copyTreeRegular(const QString &srcDir, const QString &destDir, QString *error)
{
    QDir src(srcDir);
    if (!src.exists()) {
        if (error)
            *error = QStringLiteral("bronmap niet gevonden: %1").arg(srcDir);
        return false;
    }
    if (!QDir().mkpath(destDir)) {
        if (error)
            *error = QStringLiteral("kan doelmap niet aanmaken: %1").arg(destDir);
        return false;
    }
    QSet<QString> createdDirs;
    createdDirs.insert(QDir::cleanPath(destDir));
    QDirIterator it(srcDir, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        const QString rel = src.relativeFilePath(fi.absoluteFilePath());
        const QString dst = QDir(destDir).absoluteFilePath(rel);
        if (fi.isSymLink()) {
            if (error)
                *error = QStringLiteral("symbolische koppeling geweigerd tijdens verplaatsen");
            return false;
        }
        if (fi.isDir()) {
            if (!createdDirs.contains(dst)) {
                if (!QDir().mkpath(dst)) {
                    if (error)
                        *error = QStringLiteral("kan map niet aanmaken: %1").arg(dst);
                    return false;
                }
                createdDirs.insert(dst);
            }
        } else if (fi.isFile()) {
            const int slash = dst.lastIndexOf(QLatin1Char('/'));
            const QString parent = slash > 0 ? dst.left(slash) : destDir;
            if (!createdDirs.contains(parent)) {
                if (!QDir().mkpath(parent)) {
                    if (error)
                        *error = QStringLiteral("kan map niet aanmaken: %1").arg(parent);
                    return false;
                }
                createdDirs.insert(parent);
            }
            if (!QFile::copy(fi.absoluteFilePath(), dst)) {
                if (error)
                    *error = QStringLiteral("kan bestand niet kopiëren: %1").arg(rel);
                return false;
            }
        } else {
            if (error)
                *error = QStringLiteral("onregelmatig bestand geweigerd tijdens verplaatsen");
            return false;
        }
    }
    return true;
}

bool ImportService::moveBookDirectory(const QString &sourceDir, const QString &destDir, QString *error)
{
    const QString src = QDir::cleanPath(sourceDir);
    const QString dst = QDir::cleanPath(destDir);
    if (!QDir().mkpath(QFileInfo(dst).absolutePath())) {
        if (error)
            *error = QStringLiteral("kan bibliotheekmap niet aanmaken");
        return false;
    }
    if (QFileInfo::exists(dst)) {
        if (!removeDirectorySafe(dst)) {
            if (error)
                *error = QStringLiteral("bestaande doelmap kon niet worden opgeruimd: %1").arg(dst);
            return false;
        }
    }
    if (QDir().rename(src, dst))
        return true;
    // Fallback for cross-filesystem moves: copy then leave staging cleanup to caller.
    if (!copyTreeRegular(src, dst, error))
        return false;
    return true;
}

bool ImportService::removeDirectorySafe(const QString &dir) const
{
    if (dir.isEmpty())
        return false;
    const QString booksCanonical = QFileInfo(booksDir_).canonicalFilePath();
    const QString dirCanonical = QFileInfo(dir).canonicalFilePath();
    const QString dirClean = QDir::cleanPath(QDir(dir).absolutePath());
    const QString booksClean = QDir::cleanPath(QDir(booksDir_).absolutePath());
    if (booksCanonical.isEmpty() && booksClean.isEmpty())
        return false;
    // Accept both existing canonical paths and not-yet-existing clean paths inside booksDir.
    bool inside = false;
    if (!booksCanonical.isEmpty() && !dirCanonical.isEmpty())
        inside = dirCanonical.startsWith(booksCanonical + QLatin1Char('/'));
    if (!inside && !booksClean.isEmpty())
        inside = dirClean.startsWith(booksClean + QLatin1Char('/'));
    if (!inside)
        return false;
    return QDir(dirClean).removeRecursively();
}

bool ImportService::writeDiagnostics(const QString &destDir, const LoadedBook &loaded) const
{
    const QString daisyDir = QDir(destDir).absoluteFilePath(QStringLiteral(".daisy"));
    if (!QDir().mkpath(daisyDir))
        return false;
    QJsonArray arr;
    for (const Diagnostic &d : loaded.diagnostics) {
        QJsonObject o;
        o.insert(QStringLiteral("severity"), d.severityLabel());
        o.insert(QStringLiteral("code"), d.code);
        o.insert(QStringLiteral("message"), d.message);
        o.insert(QStringLiteral("file"), d.file);
        o.insert(QStringLiteral("phraseIndex"), d.phraseIndex);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("title"), loaded.book.title);
    root.insert(QStringLiteral("contentHash"), loaded.book.contentHash);
    root.insert(QStringLiteral("diagnostics"), arr);
    QSaveFile f(QDir(daisyDir).absoluteFilePath(QStringLiteral("diagnostics.json")));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return f.commit();
}

ImportResult ImportService::importBookRoot(const QString &bookAbsRoot, const QString &stagingRoot,
                                           ImportResult &aggregate)
{
    ImportResult result;
    if (!catalog_ || !catalog_->isOpen()) {
        result.error = QStringLiteral("catalogus is niet geopend");
        return result;
    }
    if (!covers_) {
        result.error = QStringLiteral("omslagbeheer is niet beschikbaar");
        return result;
    }

    LoadedBook loaded = loadBookPackage(bookAbsRoot);
    if (!loaded.valid) {
        result.error = loaded.error.isEmpty()
                           ? QStringLiteral("het pakket is geen geldig DAISY 2.02-boek")
                           : loaded.error;
        return result;
    }

    QString existingId;
    if (catalog_->bookExistsByHash(loaded.book.contentHash, &existingId)) {
        result.ok = true;
        result.duplicate = true;
        result.bookId = existingId;
        result.message = QStringLiteral("Dit boek staat al in de bibliotheek en is niet opnieuw geïmporteerd.");
        aggregate.duplicate = true;
        if (aggregate.bookId.isEmpty())
            aggregate.bookId = existingId;
        if (aggregate.message.isEmpty())
            aggregate.message = result.message;
        return result;
    }

    const QString destDir = QDir(booksDir_).absoluteFilePath(loaded.book.id);
    QString err;
    if (!moveBookDirectory(bookAbsRoot, destDir, &err)) {
        result.error = QStringLiteral("boek kon niet naar de bibliotheek worden verplaatst: %1").arg(err);
        return result;
    }

    auto cleanupMoved = [&]() {
        removeDirectorySafe(destDir);
        covers_->removeCovers(loaded.book.id);
    };

    loaded.rootPath = destDir;
    loaded.book.libraryPath = destDir;

    // Probe unique audio files for unsupported codecs (e.g. legacy Sigtuna ADPCM2)
    // and persist the diagnostics with the book.
    QSet<QString> checkedAudio;
    for (int pi = 0; pi < loaded.timeline.phrases.size(); ++pi) {
        const Phrase &phrase = loaded.timeline.phrases.at(pi);
        for (const AudioClip &clip : phrase.clips) {
            if (clip.source.isEmpty())
                continue;
            const QString key = clip.source.toLower();
            if (checkedAudio.contains(key))
                continue;
            checkedAudio.insert(key);
            const QString absPath = QDir(destDir).absoluteFilePath(clip.source);
            if (!QFileInfo::exists(absPath))
                continue; // missing files are already reported by the parser
            QString probeError;
            if (!FfmpegDecoder::checkPlayable(absPath, &probeError)) {
                loaded.diagnostics.append({Severity::Warning, QStringLiteral("unsupported-codec"),
                                           QStringLiteral("Niet-afspeelbare audio in %1: %2")
                                               .arg(clip.source, probeError),
                                           clip.source, pi});
            }
        }
    }
    loaded.book.warnings.clear();
    for (const Diagnostic &d : loaded.diagnostics) {
        if (d.severity != Severity::Info)
            loaded.book.warnings << QStringLiteral("%1: %2").arg(d.code, d.message);
    }

    // Cover detection in priority order; fall back to a generated typographic card.
    bool coverOk = false;
    const auto candidate = covers_->detectCover(loaded);
    if (candidate.has_value()) {
        QImage img;
        if (CoverManager::validateImageBytes(candidate->data, &img, &err)) {
            QString saved;
            if (covers_->applyCoverImage(loaded.book, img, candidate->source, true, &saved, &err)) {
                loaded.book.coverPath = saved;
                loaded.book.coverSource = candidate->source;
                loaded.book.originalCoverPath = covers_->originalCoverPathFor(loaded.book.id);
                coverOk = true;
            }
        }
    }
    if (!coverOk) {
        QString saved;
        if (!covers_->applyGeneratedCover(loaded.book, &saved, &err)) {
            cleanupMoved();
            result.error = QStringLiteral("omslag kon niet worden aangemaakt: %1").arg(err);
            return result;
        }
        loaded.book.coverPath = saved;
        loaded.book.coverSource = QStringLiteral("generated");
        loaded.book.originalCoverPath.clear();
    }

    writeDiagnostics(destDir, loaded);

    if (!catalog_->upsertBook(loaded.book, &err)) {
        cleanupMoved();
        result.error = QStringLiteral("boek kon niet in de catalogus worden opgenomen: %1").arg(err);
        return result;
    }

    result.ok = true;
    result.bookId = loaded.book.id;
    result.message = QStringLiteral("Boek geïmporteerd: %1").arg(loaded.book.title);
    aggregate.importedBookIds << loaded.book.id;
    aggregate.bookId = loaded.book.id;
    return result;
}

ImportResult ImportService::importStaged(const QString &stagingDir, const PackageAnalysis &analysis,
                                         const Chooser &chooser)
{
    ImportResult aggregate;
    if (!analysis.ok) {
        aggregate.error = analysis.error;
        return aggregate;
    }
    QStringList selectedRoots;
    if (analysis.candidateRoots.size() > 1) {
        if (!chooser) {
            aggregate.needsChoice = true;
            aggregate.candidateTitles = analysis.candidateTitles;
            aggregate.message = QStringLiteral("Het archief bevat meerdere boeken; maak een keuze.");
            return aggregate;
        }
        const QList<int> choice = chooser(analysis.candidateTitles);
        if (choice.isEmpty()) {
            aggregate.cancelled = true;
            aggregate.message = QStringLiteral("Importeren geannuleerd.");
            return aggregate;
        }
        QSet<int> used;
        for (int idx : choice) {
            if (idx < 0 || idx >= analysis.candidateRoots.size() || used.contains(idx))
                continue;
            used.insert(idx);
            selectedRoots << analysis.candidateRoots.at(idx);
        }
        if (selectedRoots.isEmpty()) {
            aggregate.error = QStringLiteral("geen geldige boekkeuze gemaakt");
            return aggregate;
        }
        aggregate.partialSelection = selectedRoots.size() < analysis.candidateRoots.size();
    } else {
        selectedRoots << analysis.rootDir;
    }

    QStringList errors;
    int imported = 0;
    for (const QString &root : selectedRoots) {
        if (!QFileInfo::exists(root)) {
            errors << QStringLiteral("boekmap ontbreekt in staging");
            continue;
        }
        ImportResult r = importBookRoot(root, stagingDir, aggregate);
        if (r.ok) {
            if (r.duplicate) {
                // aggregate.duplicate already set; keep message
            } else {
                ++imported;
            }
        } else if (!r.error.isEmpty()) {
            errors << r.error;
        }
    }

    if (imported > 0) {
        aggregate.ok = true;
        aggregate.bookId = aggregate.importedBookIds.isEmpty()
                               ? aggregate.bookId
                               : aggregate.importedBookIds.first();
        if (aggregate.message.isEmpty() || !aggregate.duplicate) {
            if (aggregate.importedBookIds.size() == 1)
                aggregate.message = QStringLiteral("Boek geïmporteerd.");
            else
                aggregate.message = QStringLiteral("%1 boeken geïmporteerd.").arg(imported);
        }
    } else if (aggregate.duplicate) {
        aggregate.ok = true;
        if (aggregate.message.isEmpty())
            aggregate.message = QStringLiteral("Boek staat al in de bibliotheek.");
    }
    if (!errors.isEmpty()) {
        aggregate.error = errors.join(QStringLiteral("; "));
        if (!aggregate.ok)
            aggregate.ok = false;
    }
    return aggregate;
}

ImportResult ImportService::importPath(const QString &path, const Chooser &chooser)
{
    ImportResult result;
    if (!catalog_ || !catalog_->isOpen()) {
        result.error = QStringLiteral("catalogus is niet geopend");
        return result;
    }
    if (!covers_) {
        result.error = QStringLiteral("omslagbeheer is niet beschikbaar");
        return result;
    }
    const StagingResult staged = PackageStager::stagePath(path, stagingDir_);
    if (!staged.ok) {
        result.error = staged.error;
        return result;
    }
    const QString stagingDir = staged.stagingDir;
    result = importStaged(stagingDir, staged.analysis, chooser);
    PackageStager::removeStaging(stagingDir, stagingDir_);
    return result;
}

ImportResult ImportService::removeBook(const Book &book)
{
    ImportResult result;
    if (!catalog_ || !catalog_->isOpen()) {
        result.error = QStringLiteral("catalogus is niet geopend");
        return result;
    }
    if (book.id.isEmpty()) {
        result.error = QStringLiteral("boek heeft geen ID");
        return result;
    }
    const QString path = QDir::cleanPath(book.libraryPath);
    const QString booksClean = QDir::cleanPath(QDir(booksDir_).absolutePath());
    if (path.isEmpty() || !path.startsWith(booksClean + QLatin1Char('/'))) {
        result.error = QStringLiteral("boekmap ligt buiten de bibliotheekmap; verwijderen geweigerd");
        return result;
    }
    QString err;
    if (!catalog_->removeBook(book.id, &err)) {
        result.error = QStringLiteral("boek kon niet uit de catalogus worden verwijderd: %1").arg(err);
        return result;
    }
    bool filesOk = true;
    if (QFileInfo::exists(path))
        filesOk = removeDirectorySafe(path);
    if (covers_)
        covers_->removeCovers(book.id);
    if (!filesOk) {
        result.error = QStringLiteral("catalogusitem verwijderd, maar sommige bestanden konden niet worden opgeruimd");
        return result;
    }
    result.ok = true;
    result.message = QStringLiteral("Boek verwijderd: %1").arg(book.title);
    result.bookId = book.id;
    return result;
}

int ImportService::cleanupOldStaging()
{
    int removed = 0;
    QDir staging(stagingDir_);
    if (!staging.exists())
        return 0;
    const QString stagingClean = QDir::cleanPath(staging.absolutePath());
    const QStringList entries = staging.entryList(QStringList{QStringLiteral("import-*")},
                                                  QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QString &e : entries) {
        const QString p = staging.absoluteFilePath(e);
        const QString clean = QDir::cleanPath(p);
        if (!clean.startsWith(stagingClean + QLatin1Char('/')))
            continue;
        if (QFileInfo(p).isSymLink()) {
            if (QFile::remove(p))
                ++removed;
            continue;
        }
        if (QDir(clean).removeRecursively())
            ++removed;
    }
    return removed;
}

} // namespace daisy
