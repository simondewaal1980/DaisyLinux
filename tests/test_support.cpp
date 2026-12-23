#include "test_support.h"

#include "daisy/html_lite.h"

#include <QBuffer>
#include <QColor>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageWriter>
#include <QPainter>
#include <QtMath>

#include <archive.h>
#include <archive_entry.h>

#include <cmath>

namespace daisy {
namespace test {

void writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    f.write(data);
    f.close();
}

QByteArray makePngBytes(int width, int height, int hue)
{
    QImage img(width, height, QImage::Format_RGB32);
    img.fill(QColor::fromHsv((hue * 67) % 360, 160, 200));
    QPainter p(&img);
    p.setPen(Qt::white);
    p.drawRect(2, 2, width - 5, height - 5);
    p.drawLine(0, 0, width - 1, height - 1);
    p.end();
    QByteArray out;
    QBuffer buf(&out);
    buf.open(QIODevice::WriteOnly);
    QImageWriter w(&buf, "png");
    w.write(img);
    buf.close();
    return out;
}

QByteArray makeJpegBytes(int width, int height)
{
    QImage img(width, height, QImage::Format_RGB32);
    img.fill(QColor(40, 120, 170));
    QByteArray out;
    QBuffer buf(&out);
    buf.open(QIODevice::WriteOnly);
    QImageWriter w(&buf, "jpeg");
    w.setQuality(80);
    w.write(img);
    buf.close();
    return out;
}

QByteArray makePcmWav(double seconds, double frequency, int sampleRate, int channels)
{
    if (sampleRate <= 0)
        sampleRate = 44100;
    if (channels <= 0)
        channels = 1;
    const int frames = static_cast<int>(std::llround(seconds * sampleRate));
    const int dataBytes = frames * channels * 2;
    QByteArray out;
    out.resize(44 + dataBytes);
    char *d = out.data();
    auto put32 = [&](int offset, quint32 v) {
        d[offset] = char(v & 0xFF);
        d[offset + 1] = char((v >> 8) & 0xFF);
        d[offset + 2] = char((v >> 16) & 0xFF);
        d[offset + 3] = char((v >> 24) & 0xFF);
    };
    auto put16 = [&](int offset, quint16 v) {
        d[offset] = char(v & 0xFF);
        d[offset + 1] = char((v >> 8) & 0xFF);
    };
    memcpy(d, "RIFF", 4);
    put32(4, static_cast<quint32>(36 + dataBytes));
    memcpy(d + 8, "WAVE", 4);
    memcpy(d + 12, "fmt ", 4);
    put32(16, 16);
    put16(20, 1); // PCM
    put16(22, static_cast<quint16>(channels));
    put32(24, static_cast<quint32>(sampleRate));
    put32(28, static_cast<quint32>(sampleRate * channels * 2));
    put16(32, static_cast<quint16>(channels * 2));
    put16(34, 16);
    memcpy(d + 36, "data", 4);
    put32(40, static_cast<quint32>(dataBytes));
    qint16 *samples = reinterpret_cast<qint16 *>(d + 44);
    for (int i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        const double env = std::min(1.0, i / (0.02 * sampleRate)) *
                           std::min(1.0, (frames - i) / (0.02 * sampleRate));
        const qint16 v = static_cast<qint16>(std::sin(2.0 * M_PI * frequency * t) * 12000.0 * env);
        for (int c = 0; c < channels; ++c)
            samples[i * channels + c] = v;
    }
    return out;
}

static QByteArray encodeCp1252(const QString &text)
{
    static const QChar special[32] = {
        QChar(0x20AC), QChar(0x0081), QChar(0x201A), QChar(0x0192), QChar(0x201E), QChar(0x2026),
        QChar(0x2020), QChar(0x2021), QChar(0x02C6), QChar(0x2030), QChar(0x0160), QChar(0x2039),
        QChar(0x0152), QChar(0x008D), QChar(0x017D), QChar(0x008F), QChar(0x0090), QChar(0x2018),
        QChar(0x2019), QChar(0x201C), QChar(0x201D), QChar(0x2022), QChar(0x2013), QChar(0x2014),
        QChar(0x02DC), QChar(0x2122), QChar(0x0161), QChar(0x203A), QChar(0x0153), QChar(0x009D),
        QChar(0x017E), QChar(0x0178),
    };
    QByteArray out;
    for (const QChar c : text) {
        const ushort u = c.unicode();
        if (u < 0x80) {
            out.append(static_cast<char>(u));
            continue;
        }
        bool mapped = false;
        for (int i = 0; i < 32; ++i) {
            if (special[i] == c) {
                out.append(static_cast<char>(0x80 + i));
                mapped = true;
                break;
            }
        }
        if (!mapped)
            out.append(u <= 0xFF ? static_cast<char>(u) : '?');
    }
    return out;
}

static QString esc(const QString &s)
{
    return HtmlLite::escapeAttr(s);
}

void writeSyntheticBook(const QString &rootDir, const SyntheticBookOptions &opts)
{
    QDir().mkpath(rootDir);
    const DtbType type = opts.type;
    const bool hasAudio = dtbTypeHasAudio(type);
    const bool nccText = (type == DtbType::AudioNcc || type == DtbType::TextNcc);
    const bool xhtmlText = (type == DtbType::AudioPartText || type == DtbType::AudioFullText ||
                            type == DtbType::TextPartAudio);
    const bool textInNcc = nccText;
    const bool audioChapter1 = hasAudio;
    const bool audioChapter2 = hasAudio && type != DtbType::TextPartAudio;
    const bool textAllPhrases = (type != DtbType::AudioOnly);
    const bool textChapter2 = (type == DtbType::AudioFullText || type == DtbType::TextPartAudio ||
                               type == DtbType::TextNcc);

    const QString charsetLabel = opts.iso88591Ncc ? QStringLiteral("iso-8859-1")
                                                  : (opts.windows1252Ncc ? QStringLiteral("windows-1252")
                                                                         : QStringLiteral("utf-8"));

    QString ncc;
    ncc += QStringLiteral("<!DOCTYPE html>\n<html>\n<head>\n<title>%1</title>\n").arg(esc(opts.title));
    ncc += QStringLiteral("<meta http-equiv=\"Content-Type\" content=\"text/html; charset=%1\">\n").arg(charsetLabel);
    ncc += QStringLiteral("<meta name=\"dc:title\" content=\"%1\">\n").arg(esc(opts.title));
    ncc += QStringLiteral("<meta name=\"dc:creator\" content=\"%1\">\n").arg(esc(opts.author));
    ncc += QStringLiteral("<meta name=\"dc:language\" content=\"%1\">\n").arg(esc(opts.language));
    ncc += QStringLiteral("<meta name=\"dc:publisher\" content=\"%1\">\n").arg(esc(opts.publisher));
    ncc += QStringLiteral("<meta name=\"ncc:narrator\" content=\"%1\">\n").arg(esc(opts.narrator));
    ncc += QStringLiteral("<meta name=\"ncc:multimediaType\" content=\"%1\">\n").arg(dtbTypeToString(type));
    if (opts.legacyAliases)
        ncc += QStringLiteral("<meta name=\"ncc:totaltime\" content=\"00:00:02\">\n");
    else
        ncc += QStringLiteral("<meta name=\"ncc:totalTime\" content=\"00:00:02\">\n");
    ncc += QStringLiteral("<meta name=\"ncc:format\" content=\"DAISY 2.02\">\n");
    ncc += QStringLiteral("<meta name=\"ncc:charset\" content=\"%1\">\n").arg(charsetLabel);
    ncc += QStringLiteral("<meta name=\"ncc:generator\" content=\"DaisyLinux tests\">\n");
    if (opts.legacyAliases)
        ncc += QStringLiteral("<meta name=\"ncc:page-front\" content=\"1\">\n");
    ncc += QStringLiteral("</head>\n<body>\n");

    auto hrefFor = [&](const QString &smil, const QString &id) {
        if (opts.trickyHrefs) {
            if (smil == QLatin1String("smil/chapter1.smil"))
                return QStringLiteral("smil\\chapter1.smil#%1").arg(id);
            if (smil == QLatin1String("smil/chapter2.smil"))
                return QStringLiteral("./SMIL/Chapter2.smil#%1").arg(id);
        }
        return QStringLiteral("%1#%2").arg(smil, id);
    };

    ncc += QStringLiteral("<h1 class=\"title\" id=\"h1\"><a href=\"%1\">Hoofdstuk 1</a></h1>\n")
               .arg(esc(hrefFor(QStringLiteral("smil/chapter1.smil"), QStringLiteral("p1"))));
    ncc += QStringLiteral("<span class=\"page-normal\" id=\"page_1\"><a href=\"%1\">1</a></span>\n")
               .arg(esc(hrefFor(QStringLiteral("smil/chapter1.smil"), QStringLiteral("p1"))));
    ncc += QStringLiteral("<h2 class=\"section\"><a href=\"%1\">Sectie 1.1</a></h2>\n")
               .arg(esc(hrefFor(QStringLiteral("smil/chapter1.smil"), QStringLiteral("p2"))));
    ncc += QStringLiteral("<span class=\"page-normal\" id=\"page_2\"><a href=\"%1\">2</a></span>\n")
               .arg(esc(hrefFor(QStringLiteral("smil/chapter1.smil"), QStringLiteral("p2"))));
    if (textInNcc && opts.includeNccParagraphs) {
        ncc += QStringLiteral("<p id=\"t_ncc1\">NCC-tekst één met <em>opmaak</em> en niet-ASCII: één café.</p>\n");
        ncc += QStringLiteral("<p id=\"t_ncc2\">NCC-tekst twee — met een <a href=\"#t_ncc4\">verwijzing</a>.</p>\n");
    }
    ncc += QStringLiteral("<p id=\"page_3\">3</p>\n");
    ncc += QStringLiteral("<h1 class=\"chapter\"><a href=\"%1\">Hoofdstuk 2</a></h1>\n")
               .arg(esc(hrefFor(QStringLiteral("smil/chapter2.smil"), QStringLiteral("p3"))));
    ncc += QStringLiteral("<h2 class=\"footnote\"><a href=\"%1\">Voetnoot</a></h2>\n")
               .arg(esc(hrefFor(QStringLiteral("smil/chapter2.smil"), QStringLiteral("p4"))));
    ncc += QStringLiteral("<h2 class=\"sidebar\"><a href=\"%1\">Zijbalk</a></h2>\n")
               .arg(esc(hrefFor(QStringLiteral("smil/chapter2.smil"), QStringLiteral("p4"))));
    if (textInNcc && opts.includeNccParagraphs) {
        ncc += QStringLiteral("<p id=\"t_ncc3\">NCC-tekst drie met cijfers 123.</p>\n");
        ncc += QStringLiteral("<p id=\"t_ncc4\">NCC-tekst vier, slot.</p>\n");
    }
    ncc += QStringLiteral("</body>\n</html>\n");

    QByteArray nccBytes;
    if (opts.iso88591Ncc)
        nccBytes = ncc.toLatin1();
    else if (opts.windows1252Ncc)
        nccBytes = encodeCp1252(ncc);
    else
        nccBytes = ncc.toUtf8();
    writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("ncc.html")), nccBytes);

    auto textSrc = [&](int phraseNo) -> QString {
        if (!textAllPhrases)
            return QString();
        if (textInNcc) {
            if (phraseNo == 3 || phraseNo == 4) {
                if (!textChapter2 && type == DtbType::AudioNcc) {
                    // AudioNcc still references ncc text for chapter 2.
                }
            }
            return QStringLiteral("../ncc.html#t_ncc%1").arg(phraseNo);
        }
        if (phraseNo <= 2) {
            if (opts.trickyHrefs && phraseNo == 1)
                return QStringLiteral("..\\text\\chapter1.xhtml#t1");
            if (opts.trickyHrefs && phraseNo == 2)
                return QStringLiteral("..%2Ftext%2FChapter1.XHTML#t2");
            return QStringLiteral("../text/chapter1.xhtml#t%1").arg(phraseNo == 1 ? 1 : 2);
        }
        if (!textChapter2)
            return QString();
        return QStringLiteral("../text/chapter2.xhtml#%1").arg(phraseNo == 3 ? QStringLiteral("t3")
                                                                             : QStringLiteral("fn1"));
    };

    auto audioSrc = [&](const QString &name) {
        if (opts.trickyHrefs)
            return QStringLiteral("..\\audio\\%1.wav").arg(name);
        return QStringLiteral("../audio/%1.wav").arg(name);
    };

    auto parXml = [&](int phraseNo, const QString &id, bool withAudio, const QString &wavName,
                      bool multiClip, bool twoClips) -> QString {
        QString x = QStringLiteral("    <par id=\"%1\">\n").arg(id);
        const QString ts = textSrc(phraseNo);
        if (!ts.isEmpty())
            x += QStringLiteral("      <text src=\"%1\"/>\n").arg(esc(ts));
        if (withAudio) {
            const QString src = esc(audioSrc(wavName));
            QString begin = (opts.invalidClipTime && phraseNo == 1) ? QStringLiteral("abc") : QStringLiteral("npt=0.000s");
            const QString endSeconds = phraseNo == 1 ? QStringLiteral("0.200s")
                                       : phraseNo == 2 ? QStringLiteral("0.300s")
                                       : phraseNo == 3 ? QStringLiteral("0.350s")
                                                       : QStringLiteral("0.250s");
            QString end = QStringLiteral("npt=") + endSeconds;
            if (twoClips) {
                x += QStringLiteral("      <audio id=\"%1a\" src=\"%2\" clip-begin=\"%3\" clip-end=\"%4\"/>\n")
                         .arg(id, src, begin, end);
                const QString end2 = opts.missingClipEnd ? QString() : QStringLiteral(" clip-end=\"npt=0.400s\"");
                x += QStringLiteral("      <audio id=\"%1b\" src=\"%2\" clip-begin=\"npt=0.200s\"%3/>\n")
                         .arg(id, src, end2);
            } else {
                QString endAttr = QStringLiteral(" clip-end=\"%1\"").arg(end);
                if (opts.missingClipEnd && phraseNo == 2)
                    endAttr.clear();
                x += QStringLiteral("      <audio id=\"%1a\" src=\"%2\" clip-begin=\"%3\"%4/>\n")
                         .arg(id, src, begin, endAttr);
            }
        }
        x += QStringLiteral("    </par>\n");
        return x;
    };

    bool okay = true;
    QString smil1 = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                   "<smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\"><head></head><body><seq id=\"chapter1\">\n");
    smil1 += parXml(1, QStringLiteral("p1"), audioChapter1, QStringLiteral("wav1"),
                    opts.multipleClips, opts.multipleClips);
    smil1 += parXml(2, QStringLiteral("p2"), audioChapter1, QStringLiteral("wav2"), false, false);
    smil1 += QStringLiteral("</seq></body></smil>\n");
    writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("smil/chapter1.smil")), smil1.toUtf8());

    QString smil2 = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                   "<smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\"><head></head><body><seq id=\"chapter2\">\n");
    smil2 += parXml(3, QStringLiteral("p3"), audioChapter2, QStringLiteral("wav3"), false, false);
    smil2 += parXml(4, QStringLiteral("p4"), audioChapter2, QStringLiteral("wav4"), false, false);
    smil2 += QStringLiteral("</seq></body></smil>\n");
    writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("smil/chapter2.smil")), smil2.toUtf8());

    if (opts.includeUnreferencedSmil) {
        const QString extra = QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\"><head></head><body><seq>\n"
            "  <par id=\"extra1\"><audio src=\"../audio/wav4.wav\" clip-begin=\"0s\" clip-end=\"0.1s\"/></par>\n"
            "</seq></body></smil>\n");
        writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("smil/zz_extra.smil")), extra.toUtf8());
    }
    if (opts.useMasterSmil) {
        const QString master = QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\"><body><seq>\n"
            "  <ref src=\"smil/chapter2.smil\"/>\n"
            "  <ref src=\"smil/chapter1.smil\"/>\n"
            "</seq></body></smil>\n");
        writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("master.smil")), master.toUtf8());
    }

    if (opts.writeAudioFiles) {
        for (int i = 1; i <= 4; ++i) {
            if (opts.missingAudioFile && i == 1)
                continue;
            const double freq = 330.0 + i * 55.0;
            writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("audio/wav%1.wav").arg(i)),
                      makePcmWav(0.6, freq));
        }
    }

    if (xhtmlText) {
        QString ch1 = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                     "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Hoofdstuk 1</title>\n");
        if (opts.scriptHazards) {
            ch1 += QStringLiteral("<link rel=\"stylesheet\" href=\"https://example.org/evil.css\"/>\n");
            ch1 += QStringLiteral("<script>alert('xss')</script><style>body{background:url(http://example.org/x)}</style>\n");
        }
        ch1 += QStringLiteral("</head><body onload=\"alert('body')\">\n");
        ch1 += QStringLiteral("<h1 id=\"t1\">Hoofdstuk 1</h1>\n");
        ch1 += QStringLiteral("<p id=\"t2\">Dit is <em>tekst</em> met <a id=\"fnref\" href=\"#fn1\">een verwijzing</a> "
                              "en niet-ASCII: één café — 漢字.</p>\n");
        ch1 += QStringLiteral("<div id=\"nested\"><p id=\"inner\">Binnen <span id=\"deep\">diep</span> genest.</p></div>\n");
        ch1 += QStringLiteral("<a id=\"empty\"></a><span id=\"emptyspan\"></span>\n");
        ch1 += QStringLiteral("<table id=\"tbl\"><tr><td id=\"cell1\">Cel één</td><td id=\"cell2\">Cel twee</td></tr></table>\n");
        ch1 += QStringLiteral("<ul id=\"list\"><li id=\"item1\">Eerste punt</li><li>één — twee</li></ul>\n");
        if (opts.scriptHazards) {
            ch1 += QStringLiteral("<form action=\"https://evil.example/post\"><input name=\"x\"><button>Verstuur</button></form>\n");
            ch1 += QStringLiteral("<iframe src=\"https://evil.example/frame\">frame</iframe>\n");
            ch1 += QStringLiteral("<p id=\"hazards\"><a id=\"badlink\" href=\"javascript:alert(1)\">kwaad</a>"
                                  "<img id=\"extimg\" src=\"https://example.org/x.png\" alt=\"extern\"/>"
                                  "<img id=\"localimg\" src=\"../images/local.png\" alt=\"lokaal\"/></p>\n");
        }
        ch1 += QStringLiteral("<p id=\"fn1\"><a href=\"chapter2.xhtml#t3\">Naar hoofdstuk 2</a> "
                              "<a id=\"extlink\" href=\"https://example.org/\" rel=\"noopener\">extern</a></p>\n");
        ch1 += QStringLiteral("</body></html>\n");
        writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("text/chapter1.xhtml")), ch1.toUtf8());

        QString ch2 = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                     "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Hoofdstuk 2</title></head><body>\n"
                                     "<h1 id=\"t3\">Hoofdstuk 2</h1>\n"
                                     "<p id=\"t4\">Tweede hoofdstuk met <strong>nadruk</strong>.</p>\n"
                                     "<p id=\"fn1\">Voetnoottekst met een <a href=\"chapter1.xhtml#t1\">terugverwijzing</a>.</p>\n"
                                     "</body></html>\n");
        writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("text/chapter2.xhtml")), ch2.toUtf8());
        writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("images/local.png")), makePngBytes(24, 24, 1));
    }

    if (opts.packageCover) {
        writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("cover.png")), makePngBytes(120, 160, 2));
    }
    if (opts.titleDocumentCover) {
        writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("images/titlecover.png")), makePngBytes(140, 180, 3));
        const QString title = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                             "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Titel</title></head>"
                                             "<body><img src=\"../images/titlecover.png\" alt=\"Omslag van het boek\"/></body></html>\n");
        writeFile(QDir(rootDir).absoluteFilePath(QStringLiteral("text/title.xhtml")), title.toUtf8());
    }
}

bool writeZip(const QString &zipPath, const QVector<ZipSpec> &entries, QString *error, bool compress)
{
    QDir().mkpath(QFileInfo(zipPath).absolutePath());
    archive *ar = archive_write_new();
    archive_write_set_format_zip(ar);
    if (compress)
        archive_write_set_format_option(ar, "zip", "compression", "deflate");
    else
        archive_write_set_format_option(ar, "zip", "compression", "store");
    if (archive_write_open_filename(ar, QFile::encodeName(zipPath).constData()) != ARCHIVE_OK) {
        if (error)
            *error = QString::fromLocal8Bit(archive_error_string(ar));
        archive_write_free(ar);
        return false;
    }
    for (const ZipSpec &spec : entries) {
        archive_entry *entry = archive_entry_new();
        archive_entry_set_pathname(entry, spec.path.toUtf8().constData());
        if (spec.symlink) {
            archive_entry_set_filetype(entry, AE_IFLNK);
            archive_entry_set_perm(entry, 0777);
            archive_entry_set_symlink(entry, spec.linkTarget.toUtf8().constData());
            archive_entry_set_size(entry, 0);
            archive_write_header(ar, entry);
        } else if (spec.hardlink) {
            archive_entry_set_filetype(entry, AE_IFREG);
            archive_entry_set_perm(entry, 0644);
            archive_entry_set_hardlink(entry, spec.linkTarget.toUtf8().constData());
            archive_entry_set_size(entry, 0);
            archive_write_header(ar, entry);
        } else if (spec.directory) {
            archive_entry_set_filetype(entry, AE_IFDIR);
            archive_entry_set_perm(entry, 0755);
            archive_entry_set_size(entry, 0);
            archive_write_header(ar, entry);
        } else {
            archive_entry_set_filetype(entry, AE_IFREG);
            archive_entry_set_perm(entry, 0644);
            archive_entry_set_size(entry, spec.data.size());
            archive_write_header(ar, entry);
            if (!spec.data.isEmpty())
                archive_write_data(ar, spec.data.constData(), spec.data.size());
        }
        archive_entry_free(entry);
    }
    archive_write_close(ar);
    archive_write_free(ar);
    return true;
}

QVector<ZipSpec> collectZipEntries(const QString &dir, const QString &prefix)
{
    QVector<ZipSpec> out;
    QDir root(dir);
    QDirIterator it(dir, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString rel = root.relativeFilePath(it.filePath());
        QFile f(it.filePath());
        if (!f.open(QIODevice::ReadOnly))
            continue;
        ZipSpec spec;
        spec.path = prefix.isEmpty() ? rel : prefix + QLatin1Char('/') + rel;
        spec.data = f.readAll();
        out.append(spec);
    }
    return out;
}

} // namespace test
} // namespace daisy
