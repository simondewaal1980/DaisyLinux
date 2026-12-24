#include "library/cover_manager.h"

#include "core/natural_sort.h"
#include "daisy/encoding.h"
#include "daisy/html_lite.h"
#include "daisy/uri.h"

#include <QBuffer>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QSaveFile>
#include <QSet>

extern "C" {
#include <libavformat/avformat.h>
}

namespace daisy {

static bool isAllowedImageFormat(const QByteArray &format)
{
    const QByteArray f = format.toLower();
    return f == "jpeg" || f == "jpg" || f == "png" || f == "webp";
}

static bool isAllowedImageExtension(const QString &suffix)
{
    const QString s = suffix.toLower();
    return s == "jpg" || s == "jpeg" || s == "png" || s == "webp";
}

static bool readValidatedReader(QImageReader &reader, QImage *out, QString *error,
                                const CoverLimits &limits)
{
    if (!reader.canRead()) {
        if (error)
            *error = QStringLiteral("afbeelding kan niet worden gelezen: %1").arg(reader.errorString());
        return false;
    }
    const QByteArray format = reader.format().toLower();
    if (!isAllowedImageFormat(format)) {
        if (error)
            *error = QStringLiteral("afbeeldingsformaat '%1' is niet toegestaan (alleen JPEG, PNG en WebP)")
                         .arg(QString::fromLatin1(format));
        return false;
    }
    const QSize size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0) {
        if (error)
            *error = QStringLiteral("afbeelding heeft ongeldige afmetingen");
        return false;
    }
    if (size.width() > limits.maxDimension || size.height() > limits.maxDimension ||
        static_cast<qint64>(size.width()) * size.height() > limits.maxPixels) {
        if (error)
            *error = QStringLiteral("afbeelding is te groot (%1×%2)").arg(size.width()).arg(size.height());
        return false;
    }
    QImage img;
    if (!reader.read(&img) || img.isNull()) {
        if (error)
            *error = QStringLiteral("afbeelding kon niet worden gedecodeerd: %1").arg(reader.errorString());
        return false;
    }
    if (img.width() > limits.maxDimension || img.height() > limits.maxDimension ||
        static_cast<qint64>(img.width()) * img.height() > limits.maxPixels) {
        if (error)
            *error = QStringLiteral("afbeelding is te groot na decoderen");
        return false;
    }
    if (out)
        *out = img;
    return true;
}

bool CoverManager::loadValidatedImage(const QString &path, QImage *out, QString *error,
                                      const CoverLimits &limits)
{
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile()) {
        if (error)
            *error = QStringLiteral("afbeeldingsbestand niet gevonden: %1").arg(path);
        return false;
    }
    if (fi.size() <= 0 || fi.size() > limits.maxBytes) {
        if (error)
            *error = QStringLiteral("afbeeldingsbestand is te groot of leeg (maximaal %1 bytes)").arg(limits.maxBytes);
        return false;
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    return readValidatedReader(reader, out, error, limits);
}

bool CoverManager::validateImageBytes(const QByteArray &data, QImage *out, QString *error,
                                       const CoverLimits &limits)
{
    if (data.isEmpty() || data.size() > limits.maxBytes) {
        if (error)
            *error = QStringLiteral("afbeeldingsgegevens zijn leeg of te groot");
        return false;
    }
    QBuffer buffer;
    buffer.setData(data);
    if (!buffer.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("afbeeldingsgegevens kunnen niet worden gelezen");
        return false;
    }
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    return readValidatedReader(reader, out, error, limits);
}

QByteArray CoverManager::encodePng(const QImage &image)
{
    if (image.isNull())
        return QByteArray();
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly))
        return QByteArray();
    QImageWriter writer(&buffer, "png");
    writer.setFormat("png");
    // Re-encoding strips metadata and any non-pixel payload from the source image.
    if (!writer.write(image))
        return QByteArray();
    return bytes;
}

QImage CoverManager::cropSquare(const QImage &image, int size)
{
    if (image.isNull() || size <= 0)
        return QImage();
    const int side = qMin(image.width(), image.height());
    const int x = (image.width() - side) / 2;
    const int y = (image.height() - side) / 2;
    const QImage cropped = image.copy(x, y, side, side);
    QImage square(size, size, QImage::Format_RGB32);
    square.fill(Qt::white);
    QPainter p(&square);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(QRect(0, 0, size, size), cropped);
    p.end();
    return square;
}

QImage CoverManager::generateFallback(const QString &title, const QStringList &authors, int size)
{
    if (size <= 0)
        size = 600;
    QImage img(size, size, QImage::Format_RGB32);
    img.fill(QColor(0x1f, 0x4e, 0x79));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(0xd9, 0xe8, 0xf5), 3));
    const int margin = size / 20;
    p.drawRect(QRect(margin, margin, size - 2 * margin, size - 2 * margin));

    const QString displayTitle = title.trimmed().isEmpty()
                                     ? QStringLiteral("Onbekende titel")
                                     : title.trimmed();
    QFont titleFont(QStringLiteral("Sans Serif"));
    titleFont.setBold(true);
    titleFont.setPixelSize(size / 13);
    p.setFont(titleFont);
    p.setPen(Qt::white);
    const QRect titleRect(margin * 2, size / 8, size - margin * 4, size / 2);
    int flags = Qt::AlignCenter | Qt::TextWordWrap;
    p.drawText(titleRect, flags, displayTitle);

    QString authorText = authors.isEmpty() ? QStringLiteral("Onbekende auteur")
                                           : authors.join(QStringLiteral(", "));
    QFont authorFont(QStringLiteral("Sans Serif"));
    authorFont.setPixelSize(size / 20);
    p.setFont(authorFont);
    const QRect authorRect(margin * 2, size * 5 / 8, size - margin * 4, size / 6);
    p.drawText(authorRect, flags, authorText);

    QFont footFont(QStringLiteral("Sans Serif"));
    footFont.setPixelSize(size / 28);
    p.setFont(footFont);
    p.setPen(QColor(0xd9, 0xe8, 0xf5));
    p.drawText(QRect(margin * 2, size - margin * 3, size - margin * 4, margin * 2),
               Qt::AlignCenter, QStringLiteral("DAISY 2.02"));
    p.end();
    return img;
}

CoverManager::CoverManager(const QString &appDataDir)
    : appDataDir_(appDataDir)
    , coversDir_(QDir(appDataDir).absoluteFilePath(QStringLiteral("covers")))
{
}

QString CoverManager::coversDirectory() const
{
    return coversDir_;
}

QString CoverManager::coverPathFor(const QString &bookId) const
{
    return QDir(coversDir_).absoluteFilePath(bookId + QStringLiteral(".png"));
}

QString CoverManager::originalCoverPathFor(const QString &bookId) const
{
    return QDir(coversDir_).absoluteFilePath(bookId + QStringLiteral(".original.png"));
}

bool CoverManager::writeAtomic(const QString &path, const QByteArray &data, QString *error) const
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        if (error)
            *error = QStringLiteral("kan omslagmap niet aanmaken");
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QStringLiteral("kan omslagbestand niet schrijven: %1").arg(path);
        return false;
    }
    if (f.write(data) != data.size() || !f.commit()) {
        if (error)
            *error = QStringLiteral("omslag kon niet atomair worden opgeslagen");
        return false;
    }
    return true;
}

bool CoverManager::writeCleanCover(const QString &path, const QImage &image, QString *error) const
{
    const QByteArray png = encodePng(image);
    if (png.isEmpty()) {
        if (error)
            *error = QStringLiteral("afbeelding kon niet als schone PNG worden gecodeerd");
        return false;
    }
    return writeAtomic(path, png, error);
}

bool CoverManager::applyCoverImage(const Book &book, const QImage &image, const QString &source,
                                   bool setAsOriginal, QString *savedPath, QString *error)
{
    if (book.id.isEmpty()) {
        if (error)
            *error = QStringLiteral("boek heeft geen geldig ID");
        return false;
    }
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        if (error)
            *error = QStringLiteral("ongeldige omslagafbeelding");
        return false;
    }
    const QImage square = cropSquare(image, 600);
    const QString coverPath = coverPathFor(book.id);
    if (!writeCleanCover(coverPath, square, error))
        return false;

    if (setAsOriginal) {
        // Keep the uncropped image (scaled down to a sane size) for "restore original".
        QImage original = image;
        const int maxDim = 1600;
        if (original.width() > maxDim || original.height() > maxDim)
            original = original.scaled(maxDim, maxDim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (!writeCleanCover(originalCoverPathFor(book.id), original, error))
            return false;
    }
    if (savedPath)
        *savedPath = coverPath;
    return true;
}

bool CoverManager::applyGeneratedCover(const Book &book, QString *savedPath, QString *error)
{
    const QImage img = generateFallback(book.title, book.authors, 600);
    return applyCoverImage(book, img, QStringLiteral("generated"), false, savedPath, error);
}

bool CoverManager::restoreOriginalCover(const Book &book, QString *savedPath, QString *error)
{
    const QString originalPath = originalCoverPathFor(book.id);
    QImage img;
    if (!loadValidatedImage(originalPath, &img, error))
        return false;
    return applyCoverImage(book, img, QStringLiteral("original"), false, savedPath, error);
}

bool CoverManager::removeCovers(const QString &bookId)
{
    bool ok = true;
    for (const QString &p : {coverPathFor(bookId), originalCoverPathFor(bookId)}) {
        if (QFileInfo::exists(p) && !QFile::remove(p))
            ok = false;
    }
    return ok;
}

std::optional<CoverCandidate> CoverManager::detectPackageCover(const LoadedBook &loaded) const
{
    struct Entry {
        int score;
        QString rel;
    };
    QVector<Entry> entries;
    QDir root(loaded.rootPath);
    QDirIterator it(loaded.rootPath, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString abs = it.filePath();
        const QString rel = root.relativeFilePath(abs);
        const QStringList parts = rel.split(QLatin1Char('/'));
        bool skip = false;
        for (const QString &p : parts) {
            if (p.startsWith(QLatin1Char('.')) || p.compare(QLatin1String("__MACOSX"), Qt::CaseInsensitive) == 0) {
                skip = true;
                break;
            }
        }
        if (skip)
            continue;
        const QFileInfo fi(abs);
        if (!isAllowedImageExtension(fi.suffix()))
            continue;
        const QString base = fi.completeBaseName().toLower();
        int score = -1;
        static const QSet<QString> exact = {
            QStringLiteral("cover"), QStringLiteral("omslag"), QStringLiteral("front"),
            QStringLiteral("cover-image"), QStringLiteral("coverimage"),
            QStringLiteral("frontcover"), QStringLiteral("cover-front"),
            QStringLiteral("bookcover"), QStringLiteral("book-cover"),
        };
        if (exact.contains(base))
            score = 0;
        else if (base.startsWith(QLatin1String("cover")) || base.startsWith(QLatin1String("omslag")) ||
                 base.startsWith(QLatin1String("front")))
            score = 1;
        if (score >= 0)
            entries.append({score * 1000 + static_cast<int>(parts.size()), rel});
    }
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        if (a.score != b.score)
            return a.score < b.score;
        return naturalLess(a.rel, b.rel);
    });
    for (const Entry &e : entries) {
        QImage img;
        if (!loadValidatedImage(root.absoluteFilePath(e.rel), &img, nullptr))
            continue;
        CoverCandidate c;
        const QByteArray png = encodePng(img);
        if (png.isEmpty())
            continue;
        c.data = png;
        c.source = QStringLiteral("package");
        c.detail = e.rel;
        return c;
    }
    return std::nullopt;
}

std::optional<CoverCandidate> CoverManager::detectTitleDocumentCover(const LoadedBook &loaded) const
{
    struct Doc {
        int score;
        QString rel;
    };
    QVector<Doc> docs;
    QDir root(loaded.rootPath);
    QDirIterator it(loaded.rootPath, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString abs = it.filePath();
        const QString rel = root.relativeFilePath(abs);
        const QStringList parts = rel.split(QLatin1Char('/'));
        bool skip = false;
        for (const QString &p : parts) {
            if (p.startsWith(QLatin1Char('.')) || p.compare(QLatin1String("__MACOSX"), Qt::CaseInsensitive) == 0) {
                skip = true;
                break;
            }
        }
        if (skip)
            continue;
        const QFileInfo fi(abs);
        const QString suffix = fi.suffix().toLower();
        if (suffix != QLatin1String("html") && suffix != QLatin1String("htm") &&
            suffix != QLatin1String("xhtml"))
            continue;
        const QString stem = fi.completeBaseName().toLower();
        int score = 1000;
        if (stem.contains(QLatin1String("title")) || stem.contains(QLatin1String("titel")) ||
            stem.contains(QLatin1String("front")) || stem.contains(QLatin1String("cover")))
            score = 0;
        if (rel.compare(loaded.nccRelPath, Qt::CaseInsensitive) == 0)
            score = 10;
        if (score < 500)
            docs.append({score, rel});
    }
    if (loaded.nccRelPath.isEmpty() == false) {
        bool present = false;
        for (const Doc &d : docs) {
            if (d.rel.compare(loaded.nccRelPath, Qt::CaseInsensitive) == 0) {
                present = true;
                break;
            }
        }
        if (!present)
            docs.append({10, loaded.nccRelPath});
    }
    std::sort(docs.begin(), docs.end(), [](const Doc &a, const Doc &b) {
        if (a.score != b.score)
            return a.score < b.score;
        return naturalLess(a.rel, b.rel);
    });

    struct ImgCandidate {
        int priority;
        int docScore;
        QString docRel;
        QString src;
        QString detail;
    };
    QVector<ImgCandidate> images;
    const QString hint = loaded.book.extraMetadata.value(QStringLiteral("ncc:charset"));
    QSet<QString> seenDocs;
    for (const Doc &d : docs) {
        if (seenDocs.contains(d.rel.toLower()))
            continue;
        seenDocs.insert(d.rel.toLower());
        QFile f(root.absoluteFilePath(d.rel));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QString html = decodeTextBytes(f.readAll(), nullptr, hint);
        if (!html.contains(QLatin1String("<img"), Qt::CaseInsensitive))
            continue;
        for (const HtmlToken &t : HtmlLite::tokenize(html)) {
            if (t.type != HtmlToken::Type::StartTag || t.name != QLatin1String("img"))
                continue;
            const QString src = t.attr(QStringLiteral("src")).trimmed();
            if (src.isEmpty() || src.startsWith(QLatin1String("data:"), Qt::CaseInsensitive))
                continue;
            const SplitHref split = splitHref(src);
            if (split.path.isEmpty())
                continue;
            const UriResolution r = resolveBookUri(loaded.rootPath, d.rel, split.path, true);
            if (!r.ok || !r.exists || r.external || r.escapedRoot)
                continue;
            if (!isAllowedImageExtension(QFileInfo(r.relPath).suffix()))
                continue;
            const QString meta = (src + QLatin1Char(' ') + t.attr(QStringLiteral("alt")) +
                                  QLatin1Char(' ') + t.attr(QStringLiteral("class")) +
                                  QLatin1Char(' ') + t.attr(QStringLiteral("id"))).toLower();
            const bool coverish = meta.contains(QLatin1String("cover")) ||
                                  meta.contains(QLatin1String("omslag")) ||
                                  meta.contains(QLatin1String("front")) ||
                                  meta.contains(QLatin1String("titel")) ||
                                  meta.contains(QLatin1String("title"));
            images.append({coverish ? 0 : 1, d.score, d.rel, r.relPath, d.rel + QStringLiteral("#") + src});
        }
    }
    std::sort(images.begin(), images.end(), [](const ImgCandidate &a, const ImgCandidate &b) {
        if (a.priority != b.priority)
            return a.priority < b.priority;
        if (a.docScore != b.docScore)
            return a.docScore < b.docScore;
        return naturalLess(a.detail, b.detail);
    });
    for (const ImgCandidate &c : images) {
        QImage img;
        if (!loadValidatedImage(root.absoluteFilePath(c.src), &img, nullptr))
            continue;
        const QByteArray png = encodePng(img);
        if (png.isEmpty())
            continue;
        CoverCandidate out;
        out.data = png;
        out.source = QStringLiteral("title");
        out.detail = c.detail;
        return out;
    }
    return std::nullopt;
}

static bool containsAsciiIgnoreCase(const QByteArray &data, const char *lowerNeedle)
{
    const int needleLen = static_cast<int>(qstrlen(lowerNeedle));
    if (needleLen == 0 || data.size() < needleLen)
        return false;
    const char *hay = data.constData();
    const int hayLen = data.size();
    for (int i = 0; i <= hayLen - needleLen; ++i) {
        int j = 0;
        for (; j < needleLen; ++j) {
            char c = hay[i + j];
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c + ('a' - 'A'));
            if (c != lowerNeedle[j])
                break;
        }
        if (j == needleLen)
            return true;
    }
    return false;
}

static bool hasEmbeddedAudioCoverMarker(const QByteArray &head)
{
    if (containsAsciiIgnoreCase(head, "apic") || containsAsciiIgnoreCase(head, "pict") ||
        containsAsciiIgnoreCase(head, "covr"))
        return true;
    // ID3v2.2 uses a three-character "PIC" frame instead of "APIC".
    if (head.size() >= 16 && head.startsWith("ID3") &&
        (static_cast<unsigned char>(head.at(3)) & 0xFF) == 2 &&
        containsAsciiIgnoreCase(head.mid(10), "pic"))
        return true;
    return false;
}

std::optional<CoverCandidate> CoverManager::detectEmbeddedAudioCover(const LoadedBook &loaded) const
{
    QSet<QString> checked;
    for (const Phrase &p : loaded.timeline.phrases) {
        for (const AudioClip &clip : p.clips) {
            if (clip.source.isEmpty() || checked.contains(clip.source))
                continue;
            checked.insert(clip.source);
            const QString abs = QDir(loaded.rootPath).absoluteFilePath(clip.source);
            if (!QFileInfo::exists(abs))
                continue;
            // Cheap signature test first: avoids opening every audio file with
            // FFmpeg when the book has no embedded cover metadata at all.
            {
                QFile audioFile(abs);
                if (!audioFile.open(QIODevice::ReadOnly))
                    continue;
                const QByteArray head = audioFile.read(64 * 1024);
                if (!hasEmbeddedAudioCoverMarker(head))
                    continue;
            }
            AVFormatContext *fmt = nullptr;
            if (avformat_open_input(&fmt, QFile::encodeName(abs).constData(), nullptr, nullptr) < 0)
                continue;
            if (avformat_find_stream_info(fmt, nullptr) >= 0) {
                for (unsigned i = 0; i < fmt->nb_streams; ++i) {
                    AVStream *st = fmt->streams[i];
                    if ((st->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0)
                        continue;
                    const AVPacket &pic = st->attached_pic;
                    if (!pic.data || pic.size <= 0)
                        continue;
                    const QByteArray data(reinterpret_cast<const char *>(pic.data), pic.size);
                    QImage img;
                    if (!validateImageBytes(data, &img, nullptr))
                        continue;
                    const QByteArray png = encodePng(img);
                    if (png.isEmpty())
                        continue;
                    CoverCandidate c;
                    c.data = png;
                    c.source = QStringLiteral("audio");
                    c.detail = clip.source;
                    avformat_close_input(&fmt);
                    return c;
                }
            }
            avformat_close_input(&fmt);
        }
    }
    return std::nullopt;
}

std::optional<CoverCandidate> CoverManager::detectCover(const LoadedBook &loaded) const
{
    if (auto c = detectPackageCover(loaded))
        return c;
    if (auto c = detectTitleDocumentCover(loaded))
        return c;
    if (auto c = detectEmbeddedAudioCover(loaded))
        return c;
    return std::nullopt;
}

} // namespace daisy
