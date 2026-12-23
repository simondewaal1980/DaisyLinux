#include "test_support.h"

#include <QtTest/QtTest>

#include "browser/download_manager.h"
#include "daisy/archive.h"
#include "daisy/book_loader.h"
#include "daisy/html_lite.h"
#include "daisy/importer.h"
#include "daisy/ncc_parser.h"
#include "daisy/smil_parser.h"
#include "daisy/text_index.h"
#include "library/cover_manager.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageWriter>
#include <QTemporaryDir>

using namespace daisy;
using namespace daisy::test;

class TestSecurity : public QObject {
    Q_OBJECT
private slots:
    void zipTraversalAndSymlinks();
    void zipLimitsAndDuplicates();
    void zipBombRatio();
    void xmlExternalEntities();
    void xhtmlSanitization();
    void packagePathEscapes();
    void imageValidation();
    void downloadFileNames();
};

void TestSecurity::zipTraversalAndSymlinks()
{
    QTemporaryDir tmp;
    const QString outside = tmp.filePath(QStringLiteral("outside.txt"));
    const QVector<QString> badPaths = {
        QStringLiteral("../evil.txt"),
        QStringLiteral("/tmp/daisy-evil-absolute.txt"),
        QStringLiteral("a/../../evil.txt"),
        QStringLiteral("..\\evil.txt"),
        QStringLiteral("C:/evil.txt"),
        QStringLiteral("//evil.txt"),
        QStringLiteral("a/\x01/evil.txt"),
    };
    for (const QString &bad : badPaths) {
        const QString z = tmp.filePath(QStringLiteral("bad.zip"));
        QVERIFY(writeZip(z, {{bad, QByteArray("evil")}}));
        const QString dest = tmp.filePath(QStringLiteral("out"));
        QDir(dest).removeRecursively();
        QDir().mkpath(dest);
        const ExtractResult r = ArchiveExtractor::extractZip(z, dest);
        QVERIFY2(!r.ok, qPrintable(bad));
        QVERIFY(!QFileInfo::exists(outside));
        QVERIFY(!QFileInfo::exists(tmp.filePath(QStringLiteral("evil.txt"))));
        QVERIFY(!QFileInfo::exists(dest + QStringLiteral("/../evil.txt")));
    }

    const QString symZip = tmp.filePath(QStringLiteral("sym.zip"));
    QVector<ZipSpec> entries;
    ZipSpec sym;
    sym.path = QStringLiteral("link");
    sym.symlink = true;
    sym.linkTarget = QStringLiteral("/etc/passwd");
    entries << sym;
    QVERIFY(writeZip(symZip, entries));
    const QString symOut = tmp.filePath(QStringLiteral("symout"));
    QDir().mkpath(symOut);
    const ExtractResult sr = ArchiveExtractor::extractZip(symZip, symOut);
    QVERIFY(!sr.ok);
    QVERIFY(sr.error.contains(QStringLiteral("symlink"), Qt::CaseInsensitive) ||
            sr.error.contains(QStringLiteral("hardlink"), Qt::CaseInsensitive));
    QVERIFY(!QFileInfo::exists(symOut + QStringLiteral("/link")));

    // A normal archive with a directory extracts fine.
    const QString goodZip = tmp.filePath(QStringLiteral("good.zip"));
    ZipSpec dirEntry;
    dirEntry.path = QStringLiteral("book/");
    dirEntry.directory = true;
    QVERIFY(writeZip(goodZip, {dirEntry, {QStringLiteral("book/ncc.html"), QByteArray("<html></html>")},
                               {QStringLiteral("__MACOSX/._ncc.html"), QByteArray("junk")}}));
    const QString goodOut = tmp.filePath(QStringLiteral("goodout"));
    QDir().mkpath(goodOut);
    const ExtractResult gr = ArchiveExtractor::extractZip(goodZip, goodOut);
    QVERIFY2(gr.ok, qPrintable(gr.error));
    QCOMPARE(gr.entries, 3);
    QVERIFY(QFileInfo::exists(goodOut + QStringLiteral("/book/ncc.html")));
}

void TestSecurity::zipLimitsAndDuplicates()
{
    QTemporaryDir tmp;
    // Duplicate entries (same case and case-only).
    for (const QStringList &names : {QStringList{QStringLiteral("a.txt"), QStringLiteral("a.txt")},
                                     QStringList{QStringLiteral("A.txt"), QStringLiteral("a.txt")}}) {
        const QString z = tmp.filePath(QStringLiteral("dup.zip"));
        QVERIFY(writeZip(z, {{names.at(0), QByteArray("1")}, {names.at(1), QByteArray("2")}}));
        const QString out = tmp.filePath(QStringLiteral("dupout"));
        QDir().mkpath(out);
        const ExtractResult r = ArchiveExtractor::extractZip(z, out);
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QStringLiteral("dubbele"), Qt::CaseInsensitive));
    }
    // Entry count limit.
    {
        QVector<ZipSpec> many;
        for (int i = 0; i < 5; ++i)
            many.append({QStringLiteral("f%1.txt").arg(i), QByteArray("x")});
        const QString z = tmp.filePath(QStringLiteral("many.zip"));
        QVERIFY(writeZip(z, many));
        ArchiveLimits lim;
        lim.maxEntries = 3;
        const QString out = tmp.filePath(QStringLiteral("manyout"));
        QDir().mkpath(out);
        const ExtractResult r = ArchiveExtractor::extractZip(z, out, lim);
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QStringLiteral("te veel"), Qt::CaseInsensitive));
    }
    // Per-entry and total byte limits.
    {
        const QString z = tmp.filePath(QStringLiteral("big.zip"));
        QVERIFY(writeZip(z, {{QStringLiteral("big.bin"), QByteArray(2000, 'a')}}));
        ArchiveLimits lim;
        lim.maxEntryBytes = 1000;
        const QString out = tmp.filePath(QStringLiteral("bigout"));
        QDir().mkpath(out);
        ExtractResult r = ArchiveExtractor::extractZip(z, out, lim);
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QStringLiteral("te groot"), Qt::CaseInsensitive));
        lim = ArchiveLimits();
        lim.maxTotalBytes = 1500;
        r = ArchiveExtractor::extractZip(z, out, lim);
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(QStringLiteral("limiet"), Qt::CaseInsensitive));
        QVERIFY(!QFileInfo::exists(out + QStringLiteral("/big.bin")) ||
                QFileInfo(out + QStringLiteral("/big.bin")).size() <= 1500);
    }
    // Encrypted/invalid archive data is refused by the stager.
    {
        const QString bad = tmp.filePath(QStringLiteral("notzip.zip"));
        writeFile(bad, QByteArray("this is not a zip"));
        const StagingResult sr = PackageStager::stageZip(bad, tmp.filePath(QStringLiteral("stg")));
        QVERIFY(!sr.ok);
        QVERIFY(!sr.error.isEmpty());
    }
}

void TestSecurity::zipBombRatio()
{
    QTemporaryDir tmp;
    QTemporaryDir sourceTmp;
    // 8 MiB of zeros compresses to a few KiB.
    QByteArray zeros(8 * 1024 * 1024, '\0');
    const QString z = tmp.filePath(QStringLiteral("bomb.zip"));
    QVERIFY(writeZip(z, {{QStringLiteral("zeros.bin"), zeros}}, nullptr, true));
    QVERIFY(QFileInfo(z).size() < 100 * 1024);
    ArchiveLimits lim;
    lim.maxTotalBytes = 64LL * 1024 * 1024;
    lim.maxCompressionRatio = 20.0;
    const QString out = tmp.filePath(QStringLiteral("bombout"));
    QDir().mkpath(out);
    const ExtractResult r = ArchiveExtractor::extractZip(z, out, lim);
    QVERIFY2(!r.ok, "zip bomb compression ratio must be rejected");
    QVERIFY(r.error.contains(QStringLiteral("compressie"), Qt::CaseInsensitive) ||
            r.error.contains(QStringLiteral("limiet"), Qt::CaseInsensitive));
    // With a generous limit the same archive is fine (no false positives).
    ArchiveLimits generous;
    generous.maxCompressionRatio = 5000.0;
    const QString out2 = tmp.filePath(QStringLiteral("bombout2"));
    QDir().mkpath(out2);
    const ExtractResult r2 = ArchiveExtractor::extractZip(z, out2, generous);
    QVERIFY2(r2.ok, qPrintable(r2.error));
    QCOMPARE(QFileInfo(out2 + QStringLiteral("/zeros.bin")).size(), zeros.size());
}

void TestSecurity::xmlExternalEntities()
{
    QTemporaryDir tmp;
    const QString secretPath = tmp.filePath(QStringLiteral("secret.txt"));
    writeFile(secretPath, "SUPERGEHEIM-12345");
    writeFile(tmp.filePath(QStringLiteral("audio/a.wav")), makePcmWav(0.2));

    const QString xxe = QStringLiteral(
        "<?xml version=\"1.0\"?>\n"
        "<!DOCTYPE smil [<!ENTITY xxe SYSTEM \"file://") + secretPath + QStringLiteral("\">]>\n"
        "<smil><body><par><text src=\"text/doc.xhtml#&xxe;\"/>"
        "<audio src=\"audio/a.wav\" clip-begin=\"0s\" clip-end=\"0.1s\"/></par></body></smil>");
    SmilData sd = parseSmil(xxe, tmp.path(), QStringLiteral("evil.smil"));
    for (const SmilPhrase &p : sd.phrases) {
        QVERIFY(!p.localId.contains(QStringLiteral("SUPERGEHEIM")));
        if (p.text.has_value()) {
            QVERIFY(!p.text->elementId.contains(QStringLiteral("SUPERGEHEIM")));
            QVERIFY(!p.text->document.contains(QStringLiteral("SUPERGEHEIM")));
        }
    }

    // NCC with an external DOCTYPE/entity must not include file contents.
    const QString ncc = QStringLiteral(
        "<?xml version=\"1.0\"?>\n<!DOCTYPE html [<!ENTITY xxe SYSTEM \"file://") + secretPath +
        QStringLiteral("\">]>\n<html><head>"
        "<meta name=\"dc:title\" content=\"&xxe;\">"
        "<meta name=\"ncc:multimediaType\" content=\"audioOnly\"></head>"
        "<body><h1><a href=\"a.smil#p1\">Hoofdstuk</a></h1></body></html>");
    NccData nd = parseNcc(ncc, tmp.path(), QStringLiteral("ncc.html"));
    QVERIFY(!nd.meta.title.contains(QStringLiteral("SUPERGEHEIM")));
    QCOMPARE(nd.meta.type, DtbType::AudioOnly);

    // A SMIL file with a path escaping the book root is rejected.
    const QString outsideWav = tmp.filePath(QStringLiteral("outside.wav"));
    writeFile(outsideWav, makePcmWav(0.2));
    const QString escaping = QStringLiteral(
        "<?xml version=\"1.0\"?><smil><body><par><audio src=\"../outside.wav\" clip-begin=\"0s\" clip-end=\"0.1s\"/></par></body></smil>");
    SmilData ex = parseSmil(escaping, tmp.filePath(QStringLiteral("sub")), QStringLiteral("x.smil"));
    QVERIFY(ex.phrases.size() == 1);
    QVERIFY(!ex.phrases.at(0).clips.at(0).playable);
    QVERIFY(!ex.diagnostics.isEmpty());
}

void TestSecurity::xhtmlSanitization()
{
    QTemporaryDir tmp;
    QDir().mkpath(tmp.filePath(QStringLiteral("text")));
    QDir().mkpath(tmp.filePath(QStringLiteral("images")));
    writeFile(tmp.filePath(QStringLiteral("images/local.png")), makePngBytes(10, 10, 0));
    writeFile(tmp.filePath(QStringLiteral("images/local.svg")), "<svg xmlns=\"http://www.w3.org/2000/svg\"/>");
    const QString evil = QStringLiteral(
        "<html><head>"
        "<script>alert('x')</script><style>body{background:url(https://evil.example/x)}</style>"
        "<link rel=\"stylesheet\" href=\"https://evil.example/x.css\"/>"
        "<base href=\"https://evil.example/\"/><meta http-equiv=\"refresh\" content=\"0;url=https://evil.example/\"/>"
        "</head><body onload=\"alert('body')\">"
        "<iframe src=\"https://evil.example/f\">frame</iframe>"
        "<object data=\"https://evil.example/x.swf\">obj</object><embed src=\"https://evil.example/x.swf\"/>"
        "<form action=\"https://evil.example/post\"><input name=\"x\"/><button>Verstuur</button></form>"
        "<svg onload=\"alert(1)\"><script>alert(2)</script></svg>"
        "<math><mtext>wiskunde</mtext></math>"
        "<div id=\"box\" onclick=\"alert(1)\" style=\"background:url(https://evil.example/x)\">Veilige tekst</div>"
        "<a id=\"ok\" href=\"#doel\">intern</a>"
        "<a id=\"js\" href=\"javascript:alert(1)\">kwaad</a>"
        "<a id=\"js2\" href=\"JaVa&#x09;ScRiPt:alert(1)\">kwaad2</a>"
        "<a id=\"data\" href=\"data:text/html,&lt;script&gt;alert(1)&lt;/script&gt;\">kwaad3</a>"
        "<a id=\"proto\" href=\"//evil.example/x\">proto</a>"
        "<a id=\"file\" href=\"file:///etc/passwd\">file</a>"
        "<a id=\"ext\" href=\"https://example.org/ok\">extern</a>"
        "<a id=\"mail\" href=\"mailto:x@example.org\">mail</a>"
        "<img src=\"https://evil.example/x.png\" onerror=\"alert(1)\" alt=\"extern\"/>"
        "<img id=\"localimg\" src=\"../images/local.png\" alt=\"lokaal\"/>"
        "<img src=\"../../etc/passwd\" alt=\"escape\"/>"
        "<img src=\"../images/local.svg\" alt=\"svg\"/>"
        "<img src=\"data:image/png;base64,AAAA\" alt=\"data\"/>"
        "<p id=\"doel\" onmouseover=\"steal()\">Doel <b>tekst</b></p>"
        "</body></html>");
    const SanitizedHtml s = sanitizeBookXhtml(evil, tmp.path(), QStringLiteral("text/doc.xhtml"));
    const QString l = s.html.toLower();
    QVERIFY(!l.contains(QStringLiteral("<script")));
    QVERIFY(!l.contains(QStringLiteral("alert(")));
    QVERIFY(!l.contains(QStringLiteral("<style")));
    QVERIFY(!l.contains(QStringLiteral("<link")));
    QVERIFY(!l.contains(QStringLiteral("<base")));
    QVERIFY(!l.contains(QStringLiteral("<meta")));
    QVERIFY(!l.contains(QStringLiteral("<iframe")));
    QVERIFY(!l.contains(QStringLiteral("<object")));
    QVERIFY(!l.contains(QStringLiteral("<embed")));
    QVERIFY(!l.contains(QStringLiteral("<form")));
    QVERIFY(!l.contains(QStringLiteral("<input")));
    QVERIFY(!l.contains(QStringLiteral("<button")));
    QVERIFY(!l.contains(QStringLiteral("<svg")));
    QVERIFY(!l.contains(QStringLiteral("<math")));
    QVERIFY(!l.contains(QStringLiteral("onclick")));
    QVERIFY(!l.contains(QStringLiteral("onerror")));
    QVERIFY(!l.contains(QStringLiteral("onload")));
    QVERIFY(!l.contains(QStringLiteral("onmouseover")));
    QVERIFY(!l.contains(QStringLiteral("style=")));
    QVERIFY(!l.contains(QStringLiteral("javascript:")));
    QVERIFY(!l.contains(QStringLiteral("evil.example")));
    QVERIFY(!l.contains(QStringLiteral("file:")));
    QVERIFY(!l.contains(QStringLiteral("data:")));
    QVERIFY(!l.contains(QStringLiteral("mailto:")));
    QVERIFY(l.contains(QStringLiteral("id=\"box\"")));
    QVERIFY(l.contains(QStringLiteral("veilige tekst")));
    QVERIFY(l.contains(QStringLiteral("href=\"#doel\"")));
    QVERIFY(l.contains(QStringLiteral("href=\"https://example.org/ok\"")));
    QVERIFY(l.contains(QStringLiteral("src=\"images/local.png\"")));
    QVERIFY(!l.contains(QStringLiteral("local.svg")));
    QVERIFY(l.contains(QStringLiteral("kwaad")));
    const QStringList ids = s.ids;
    QVERIFY(ids.contains(QStringLiteral("box")));
    QVERIFY(ids.contains(QStringLiteral("ok")));
    QVERIFY(ids.contains(QStringLiteral("ext")));
    QVERIFY(ids.contains(QStringLiteral("doel")));
    QVERIFY(ids.contains(QStringLiteral("localimg")));
    QVERIFY(!ids.contains(QStringLiteral("js")));
    QVERIFY(!ids.contains(QStringLiteral("js2")));
    QVERIFY(!ids.contains(QStringLiteral("data")));
    QVERIFY(!ids.contains(QStringLiteral("proto")));
    QVERIFY(!ids.contains(QStringLiteral("file")));

    // TextIndex still indexes only surviving IDs and handles sanitized content.
    TextIndex idx;
    QVERIFY(idx.addDocument(tmp.path(), QStringLiteral("text/doc.xhtml"), evil));
    const PreparedTextDocument *prep = idx.document(QStringLiteral("text/doc.xhtml"));
    QVERIFY(prep != nullptr);
    QVERIFY(prep->ranges.contains(QStringLiteral("doel")));
    QVERIFY(!prep->ranges.contains(QStringLiteral("js")));
    QVERIFY(!prep->sanitizedHtml.contains(QStringLiteral("alert")));
}

void TestSecurity::packagePathEscapes()
{
    QTemporaryDir tmp;
    const QString root = tmp.filePath(QStringLiteral("book"));
    writeFile(tmp.filePath(QStringLiteral("outside.wav")), makePcmWav(0.2));
    writeFile(tmp.filePath(QStringLiteral("outside.xhtml")), "<html><body><p id=\"t\">GEHEIM</p></body></html>");
    writeFile(root + QStringLiteral("/audio/a.wav"), makePcmWav(0.3));
    const QString ncc = QStringLiteral(
        "<html><head>"
        "<meta name=\"dc:title\" content=\"Escape test\">"
        "<meta name=\"ncc:multimediaType\" content=\"audioFullText\">"
        "<meta name=\"ncc:format\" content=\"DAISY 2.02\">"
        "</head><body>"
        "<h1><a href=\"../../outside.txt#x\">Buiten</a></h1>"
        "<h1><a href=\"chapter.smil#p1\">Binnen</a></h1>"
        "<h1><a href=\"chapter.smil#missing\">Onbekend</a></h1>"
        "</body></html>");
    writeFile(root + QStringLiteral("/ncc.html"), ncc.toUtf8());
    const QString smil = QStringLiteral(
        "<?xml version=\"1.0\"?><smil><body><seq>"
        "<par id=\"p1\"><text src=\"../../outside.xhtml#t\"/>"
        "<audio src=\"../outside.wav\" clip-begin=\"0s\" clip-end=\"0.2s\"/>"
        "<audio src=\"audio/a.wav\" clip-begin=\"0s\" clip-end=\"0.2s\"/></par>"
        "</seq></body></smil>");
    writeFile(root + QStringLiteral("/chapter.smil"), smil.toUtf8());
    LoadedBook loaded = loadBookPackage(root);
    QVERIFY2(loaded.valid, qPrintable(loaded.error));
    QCOMPARE(loaded.timeline.phrases.size(), 1);
    const Phrase &p = loaded.timeline.phrases.at(0);
    QVERIFY(!p.text.has_value());
    QCOMPARE(p.clips.size(), 2);
    QVERIFY(!p.clips.at(0).playable);
    QVERIFY(p.clips.at(1).playable);
    QVERIFY(!loaded.navNodes.at(0).local);
    QCOMPARE(loaded.navNodes.at(0).phraseIndex, -1);
    bool unknownLogged = false;
    bool nonLocalLogged = false;
    for (const Diagnostic &d : loaded.diagnostics) {
        if (d.code == QLatin1String("unknown-smil-id"))
            unknownLogged = true;
        if (d.code == QLatin1String("nav-nonlocal"))
            nonLocalLogged = true;
    }
    QVERIFY(unknownLogged);
    QVERIFY(nonLocalLogged);
    // Unknown fragment falls back to the first phrase of the SMIL file.
    QCOMPARE(loaded.navNodes.at(2).phraseIndex, 0);
    for (const QString &docPath : loaded.textIndex->documentPaths())
        QVERIFY(!docPath.contains(QStringLiteral("outside")));
}

void TestSecurity::imageValidation()
{
    QTemporaryDir tmp;
    const QByteArray png = makePngBytes(80, 60, 0);
    const QByteArray jpg = makeJpegBytes(80, 60);
    QImage img;
    QVERIFY(CoverManager::validateImageBytes(png, &img));
    QCOMPARE(img.size(), QSize(80, 60));
    QVERIFY(CoverManager::validateImageBytes(jpg, &img));
    QVERIFY(!img.isNull());

    // WebP (plugin is present in this environment; make a real WebP via QImageWriter).
    {
        QImage temp(50, 40, QImage::Format_RGB32);
        temp.fill(QColor(10, 120, 80));
        QByteArray webp;
        QBuffer buf(&webp);
        buf.open(QIODevice::WriteOnly);
        QImageWriter writer(&buf, "webp");
        QVERIFY2(writer.write(temp), qPrintable(writer.errorString()));
        QVERIFY(CoverManager::validateImageBytes(webp, &img));
        QCOMPARE(img.size(), QSize(50, 40));
    }

    // SVG, disguised SVG, corrupt data and active formats are rejected.
    const QByteArray svg("<svg xmlns=\"http://www.w3.org/2000/svg\"><script>alert(1)</script></svg>");
    QString err;
    QVERIFY(!CoverManager::validateImageBytes(svg, &img, &err));
    QVERIFY(!err.isEmpty());
    const QByteArray bmp("\x42\x4D" + QByteArray(64, '\0'));
    QVERIFY(!CoverManager::validateImageBytes(bmp, &img, &err));
    QVERIFY(!CoverManager::validateImageBytes(QByteArray("not an image"), &img, &err));
    QVERIFY(!CoverManager::validateImageBytes(QByteArray(), &img, &err));

    // File extension is not trusted; content decides.
    const QString svgAsPng = tmp.filePath(QStringLiteral("fake.png"));
    writeFile(svgAsPng, svg);
    QVERIFY(!CoverManager::loadValidatedImage(svgAsPng, &img, &err));

    // Size and pixel limits.
    CoverLimits bytesLimit;
    bytesLimit.maxBytes = 32;
    QVERIFY(!CoverManager::validateImageBytes(png, &img, &err, bytesLimit));
    CoverLimits pixelLimit;
    pixelLimit.maxPixels = 1000;
    QVERIFY(!CoverManager::validateImageBytes(png, &img, &err, pixelLimit));
    CoverLimits dimLimit;
    dimLimit.maxDimension = 50;
    QVERIFY(!CoverManager::validateImageBytes(png, &img, &err, dimLimit));

    // Re-encoding produces a clean PNG and square cropped output.
    const QByteArray clean = CoverManager::encodePng(img);
    QVERIFY(clean.startsWith("\x89PNG\r\n\x1a\n"));
    QImage cleanImg;
    QVERIFY(CoverManager::validateImageBytes(clean, &cleanImg));
    const QImage square = CoverManager::cropSquare(cleanImg, 64);
    QCOMPARE(square.size(), QSize(64, 64));
    QCOMPARE(square.format(), QImage::Format_RGB32);

    const QImage fallback = CoverManager::generateFallback(QStringLiteral("Titel"), {QStringLiteral("Auteur")}, 300);
    QCOMPARE(fallback.size(), QSize(300, 300));
    QVERIFY(!fallback.isNull());
    QVERIFY(CoverManager::validateImageBytes(CoverManager::encodePng(fallback), &img));

    // CoverManager storage round-trip and original restore in an isolated app data dir.
    CoverManager covers(tmp.filePath(QStringLiteral("appdata")));
    Book book;
    book.id = QStringLiteral("bookid123");
    book.title = QStringLiteral("Titel");
    book.authors = {QStringLiteral("Auteur")};
    QString saved, origSaved;
    QVERIFY(covers.applyCoverImage(book, img, QStringLiteral("package"), true, &saved, &err));
    QVERIFY(QFileInfo::exists(saved));
    origSaved = covers.originalCoverPathFor(book.id);
    QVERIFY(QFileInfo::exists(origSaved));
    const QImage userImg = CoverManager::generateFallback(QStringLiteral("Nieuw"), {}, 200);
    QString saved2;
    QVERIFY(covers.applyCoverImage(book, userImg, QStringLiteral("user"), false, &saved2, &err));
    QCOMPARE(saved, saved2);
    QVERIFY(QFileInfo::exists(origSaved));
    // Simulate a deleted/changed display cover and restore original.
    QVERIFY(QFile::remove(saved));
    QString restored;
    QVERIFY2(covers.restoreOriginalCover(book, &restored, &err), qPrintable(err));
    QVERIFY(QFileInfo::exists(restored));
    QVERIFY(covers.removeCovers(book.id));
    QVERIFY(!QFileInfo::exists(saved));
    QVERIFY(!QFileInfo::exists(origSaved));
}

void TestSecurity::downloadFileNames()
{
    QCOMPARE(DownloadManager::sanitizeFileName(QStringLiteral("../../etc/passwd")), QStringLiteral("passwd"));
    QCOMPARE(DownloadManager::sanitizeFileName(QStringLiteral("..\\..\\evil.zip")), QStringLiteral("evil.zip"));
    QCOMPARE(DownloadManager::sanitizeFileName(QStringLiteral("/")), QStringLiteral("download"));
    QCOMPARE(DownloadManager::sanitizeFileName(QString()), QStringLiteral("download"));
    QCOMPARE(DownloadManager::sanitizeFileName(QStringLiteral(".")), QStringLiteral("download"));
    QCOMPARE(DownloadManager::sanitizeFileName(QStringLiteral("..")), QStringLiteral("download"));
    QCOMPARE(DownloadManager::sanitizeFileName(QStringLiteral("a/b/c.zip")), QStringLiteral("c.zip"));
    QCOMPARE(DownloadManager::sanitizeFileName(QStringLiteral("con\x01trol\r\n.txt")), QStringLiteral("control.txt"));
    QCOMPARE(DownloadManager::sanitizeFileName(QStringLiteral("<script>.png")), QStringLiteral("_script_.png"));
    QCOMPARE(DownloadManager::sanitizeFileName(QStringLiteral("...verborgen...")), QStringLiteral("verborgen"));
    const QString longName = QString(300, QLatin1Char('a')) + QStringLiteral(".zip");
    const QString safeLong = DownloadManager::sanitizeFileName(longName);
    QVERIFY(safeLong.size() <= 120);
    QVERIFY(safeLong.endsWith(QStringLiteral(".zip")));
    for (const QString &bad : {QStringLiteral("../x"), QStringLiteral("a/b"), QStringLiteral("a\\b"),
                               QStringLiteral("x\x01y"), QStringLiteral(" . "), QStringLiteral("...")}) {
        const QString s = DownloadManager::sanitizeFileName(bad);
        QVERIFY(!s.contains(QLatin1Char('/')));
        QVERIFY(!s.contains(QLatin1Char('\\')));
        QVERIFY(!s.startsWith(QLatin1Char('.')));
        QVERIFY(!s.isEmpty());
    }
}

QTEST_MAIN(TestSecurity)
#include "test_security.moc"
