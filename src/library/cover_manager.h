#pragma once

#include "core/models.h"
#include "daisy/book_loader.h"

#include <QByteArray>
#include <QImage>
#include <QString>
#include <optional>

namespace daisy {

struct CoverLimits {
    qint64 maxBytes = 20LL * 1024 * 1024;
    int maxPixels = 40'000'000;
    int maxDimension = 12000;
};

/// Cover detection, validation, processing and local storage.
class CoverManager {
public:
    explicit CoverManager(const QString &appDataDir);

    QString coversDirectory() const;
    QString coverPathFor(const QString &bookId) const;
    QString originalCoverPathFor(const QString &bookId) const;

    // Detection in the priority order from the plan (package -> title/NCC -> embedded audio).
    std::optional<CoverCandidate> detectPackageCover(const LoadedBook &loaded) const;
    std::optional<CoverCandidate> detectTitleDocumentCover(const LoadedBook &loaded) const;
    std::optional<CoverCandidate> detectEmbeddedAudioCover(const LoadedBook &loaded) const;
    std::optional<CoverCandidate> detectCover(const LoadedBook &loaded) const;

    /// Validate, re-encode and crop a cover image; stores it under the app data covers directory.
    bool applyCoverImage(const Book &book, const QImage &image, const QString &source,
                         bool setAsOriginal, QString *savedPath = nullptr,
                         QString *error = nullptr);
    bool applyGeneratedCover(const Book &book, QString *savedPath = nullptr,
                             QString *error = nullptr);
    bool restoreOriginalCover(const Book &book, QString *savedPath = nullptr,
                              QString *error = nullptr);
    bool removeCovers(const QString &bookId);

    // Static validation/processing helpers (also used by the cover preview dialog/tests).
    static bool loadValidatedImage(const QString &path, QImage *out, QString *error = nullptr,
                                   const CoverLimits &limits = CoverLimits());
    static bool validateImageBytes(const QByteArray &data, QImage *out, QString *error = nullptr,
                                   const CoverLimits &limits = CoverLimits());
    static QByteArray encodePng(const QImage &image);
    static QImage cropSquare(const QImage &image, int size = 600);
    static QImage generateFallback(const QString &title, const QStringList &authors, int size = 600);

private:
    QString appDataDir_;
    QString coversDir_;

    bool writeCleanCover(const QString &path, const QImage &image, QString *error) const;
    bool writeAtomic(const QString &path, const QByteArray &data, QString *error) const;
};

} // namespace daisy
