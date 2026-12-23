#include "test_support.h"

#include <QtTest/QtTest>

#include "core/clock.h"
#include "core/models.h"
#include "core/natural_sort.h"
#include "daisy/archive.h"
#include "daisy/book_loader.h"
#include "daisy/encoding.h"
#include "daisy/html_lite.h"
#include "daisy/importer.h"
#include "daisy/ncc_parser.h"
#include "daisy/package_resolver.h"
#include "daisy/smil_parser.h"
#include "daisy/text_index.h"
#include "daisy/timeline.h"
#include "daisy/uri.h"
#include "playback/planner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QTextDocument>
#include <limits>

using namespace daisy;
using namespace daisy::test;

class TestDaisyCore : public QObject {
    Q_OBJECT
private slots:
    void clockParser();
    void plannerHeadingLevels();
    void naturalSortOrder();
    void encodingDetection();
    void uriResolution();
    void nccParserLegacyAndTolerant();
    void nccNavigationHierarchy();
    void smilParser();
    void fixturesAllSixTypes();
    void timelineMasterAndNaturalOrder();
    void fixtureDiagnosticsAndMissingParts();
    void fixtureEncodings();
    void textIndexSanitizeAndRanges();
    void importerStagingAndMultiBook();
};


void TestDaisyCore::plannerHeadingLevels()
{
    QVector<NavNode> nav;
    auto addNav = [&](int id, NavKind kind, int headingLevel, int level, int phraseIndex, int parent) {
        NavNode n;
        n.id = id;
        n.kind = kind;
        n.headingLevel = headingLevel;
        n.level = level;
        n.phraseIndex = phraseIndex;
        n.parent = parent;
        n.local = true;
        n.label = QStringLiteral("Kop %1").arg(id);
        if (parent >= 0)
            nav[parent].children.append(id);
        nav.append(n);
    };
    addNav(0, NavKind::Heading, 1, 1, 0, -1);
    addNav(1, NavKind::Heading, 2, 2, 1, 0);
    addNav(2, NavKind::Heading, 3, 3, 2, 1);
    addNav(3, NavKind::Heading, 2, 2, 3, 0);
    addNav(4, NavKind::Heading, 1, 1, 5, -1);
    addNav(5, NavKind::Page, 0, 1, 4, -1);

    // From phrase 1 (h2) the next heading is h3 phrase 2, but "same or higher" skips it.
    QCOMPARE(nextHeadingPhrase(nav, 1, +1, false), 2);
    QCOMPARE(nextHeadingPhrase(nav, 1, +1, true), 3);
    QCOMPARE(nextHeadingPhrase(nav, 2, +1, true), 3);
    QCOMPARE(nextHeadingPhrase(nav, 3, +1, true), 5);
    QCOMPARE(nextHeadingPhrase(nav, 2, -1, true), 1);
    QCOMPARE(nextHeadingPhrase(nav, 5, -1, true), 0);
    QCOMPARE(currentHeading(nav, 2).level, 3);
    QCOMPARE(currentHeading(nav, 4).level, 2); // still under heading at phrase 3
    QCOMPARE(nextPagePhrase(nav, 0, +1), 4);
    QCOMPARE(nextPagePhrase(nav, 4, +1), -1);
    QCOMPARE(nextPagePhrase(nav, 5, -1), 4);
}

void TestDaisyCore::clockParser()
{
    double s = -1;
    QVERIFY(parseClockValue(QStringLiteral("npt=12.345s"), &s));
    QCOMPARE(s, 12.345);
    QVERIFY(parseClockValue(QStringLiteral("npt=1:02:03"), &s));
    QCOMPARE(s, 3723.0);
    QVERIFY(parseClockValue(QStringLiteral("01:02:03.500"), &s));
    QCOMPARE(s, 3723.5);
    QVERIFY(parseClockValue(QStringLiteral("02:03"), &s));
    QCOMPARE(s, 123.0);
    QVERIFY(parseClockValue(QStringLiteral("15"), &s));
    QCOMPARE(s, 15.0);
    QVERIFY(parseClockValue(QStringLiteral("250ms"), &s));
    QCOMPARE(s, 0.25);
    QVERIFY(parseClockValue(QStringLiteral("2min"), &s));
    QCOMPARE(s, 120.0);
    QVERIFY(parseClockValue(QStringLiteral("1.5"), &s));
    QCOMPARE(s, 1.5);
    QVERIFY(parseClockValue(QStringLiteral("npt=0s"), &s));
    QCOMPARE(s, 0.0);

    QString err;
    QVERIFY(!parseClockValue(QStringLiteral("abc"), &s, &err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!parseClockValue(QStringLiteral("-1s"), &s));
    QVERIFY(!parseClockValue(QStringLiteral(""), &s));
    QVERIFY(!parseClockValue(QStringLiteral("1:99:00"), &s));
    QVERIFY(!parseClockValue(QStringLiteral("1:2:3:4"), &s));
    QVERIFY(!parseClockValue(QStringLiteral("10parsec"), &s));
    QVERIFY(!parseClockValue(QStringLiteral("99999999999999999999"), &s));
    QVERIFY(!parseClockValue(QStringLiteral("99999999999999h"), &s));
    QVERIFY(!parseClockValue(QStringLiteral("1:00:00:00"), &s));
    QCOMPARE(formatClock(3723), QStringLiteral("1:02:03"));
    QCOMPARE(formatClock(125), QStringLiteral("2:05"));
    QCOMPARE(formatClock(std::numeric_limits<double>::infinity()), QStringLiteral("0:00"));
    QCOMPARE(formatClock(-5.0), QStringLiteral("0:00"));
}

void TestDaisyCore::naturalSortOrder()
{
    QStringList l = {QStringLiteral("chapter10.smil"), QStringLiteral("chapter2.smil"),
                     QStringLiteral("Chapter1.smil"), QStringLiteral("chapter02.smil")};
    daisy::naturalSort(l);
    QCOMPARE(l.first(), QStringLiteral("Chapter1.smil"));
    QCOMPARE(l.at(1), QStringLiteral("chapter2.smil"));
    QVERIFY(naturalLess(QStringLiteral("a2"), QStringLiteral("a10")));
    QVERIFY(!naturalLess(QStringLiteral("a10"), QStringLiteral("a2")));
}

void TestDaisyCore::encodingDetection()
{
    QCOMPARE(detectEncoding(QByteArray("\xEF\xBB\xBFhello")), TextEncoding::Utf8);
    QCOMPARE(detectEncoding("<html><head><meta charset=\"iso-8859-1\"></head>"), TextEncoding::Iso88591);
    QCOMPARE(detectEncoding("<html><head><meta http-equiv=\"Content-Type\" content=\"text/html; charset=windows-1252\"></head>"),
             TextEncoding::Windows1252);
    QByteArray win;
    win.append("<html><head><meta name=\"ncc:charset\" content=\"windows-1252\"></head><body>\x80</body></html>");
    TextEncoding used = TextEncoding::Utf8;
    const QString decoded = decodeTextBytes(win, &used);
    QCOMPARE(used, TextEncoding::Windows1252);
    QVERIFY(decoded.contains(QChar(0x20AC))); // 0x80 -> euro in cp1252
    // Invalid UTF-8 without declaration falls back to Windows-1252 for old productions.
    QByteArray old = "<html><body>caf\xE9 \x93quote\x94</body></html>";
    QCOMPARE(detectEncoding(old), TextEncoding::Windows1252);
    const QString oldDecoded = decodeTextBytes(old, &used);
    QCOMPARE(used, TextEncoding::Windows1252);
    QVERIFY(oldDecoded.contains(QStringLiteral("café")));
    QVERIFY(oldDecoded.contains(QChar(0x201C)) && oldDecoded.contains(QChar(0x201D)));
    // Declared ISO-8859-1 decodes as Latin-1 even for bytes that differ in cp1252.
    const QString latin = decodeTextBytes("<meta charset=\"iso-8859-1\">caf\xe9", &used);
    QCOMPARE(used, TextEncoding::Iso88591);
    QVERIFY(latin.contains(QStringLiteral("café")));
    // XML declaration.
    const QString xml = decodeTextBytes("<?xml version=\"1.0\" encoding=\"UTF-8\"?><x>é</x>", &used);
    QCOMPARE(used, TextEncoding::Utf8);
    QVERIFY(xml.contains(QStringLiteral("é")));
}

void TestDaisyCore::uriResolution()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    writeFile(tmp.filePath(QStringLiteral("Text/Chapter 1.xhtml")), "<html/>");
    writeFile(tmp.filePath(QStringLiteral("smil/chapter1.smil")), "<smil/>");
    writeFile(tmp.filePath(QStringLiteral("audio/wav1.wav")), "RIFF");
    writeFile(tmp.filePath(QStringLiteral("rootfile.txt")), "x");

    auto r = resolveBookUri(tmp.path(), QStringLiteral("smil/chapter1.smil"), QStringLiteral("../text/chapter%201.xhtml?x=1#frag%201"));
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(r.exists);
    QCOMPARE(r.relPath, QStringLiteral("Text/Chapter 1.xhtml"));
    QCOMPARE(r.fragment, QStringLiteral("frag 1"));

    r = resolveBookUri(tmp.path(), QStringLiteral("text/chapter 1.xhtml"), QStringLiteral("..\\audio\\WAV1.WAV"));
    QVERIFY(r.ok);
    QVERIFY(r.exists);
    QCOMPARE(r.relPath, QStringLiteral("audio/wav1.wav"));

    r = resolveBookUri(tmp.path(), QStringLiteral("smil/chapter1.smil"), QStringLiteral("./../rootfile.txt"));
    QVERIFY(r.ok && r.exists);
    QCOMPARE(r.relPath, QStringLiteral("rootfile.txt"));

    // Missing leading ./ and plain spaces.
    r = resolveBookUri(tmp.path(), QStringLiteral("smil/chapter1.smil"), QStringLiteral("chapter1.smil"));
    QVERIFY(r.ok && r.exists);
    QCOMPARE(r.relPath, QStringLiteral("smil/chapter1.smil"));

    // Escapes are rejected.
    r = resolveBookUri(tmp.path(), QStringLiteral("smil/chapter1.smil"), QStringLiteral("../../etc/passwd"));
    QVERIFY(!r.ok);
    QVERIFY(r.escapedRoot);
    r = resolveBookUri(tmp.path(), QStringLiteral("smil/chapter1.smil"), QStringLiteral("%2e%2e/%2e%2e/secret"));
    QVERIFY(!r.ok);
    QVERIFY(r.escapedRoot);
    r = resolveBookUri(tmp.path(), QStringLiteral("ncc.html"), QStringLiteral("https://example.org/x"));
    QVERIFY(!r.ok);
    QVERIFY(r.external);
    r = resolveBookUri(tmp.path(), QStringLiteral("ncc.html"), QStringLiteral("javascript:alert(1)"));
    QVERIFY(!r.ok);
    QVERIFY(r.external);
    // Root-relative stays inside the book root.
    r = resolveBookUri(tmp.path(), QStringLiteral("smil/chapter1.smil"), QStringLiteral("/rootfile.txt"));
    QVERIFY(r.ok && r.exists);
    QCOMPARE(r.relPath, QStringLiteral("rootfile.txt"));

    // Case-insensitive directory lookup; query stripped; external rejected; outside path rejected.
    r = resolveBookUri(tmp.path(), QStringLiteral("smil/chapter1.smil"), QStringLiteral("../TEXT/chapter 1.XHTML#a"));
    QVERIFY(r.ok && r.exists);
    QCOMPARE(r.relPath, QStringLiteral("Text/Chapter 1.xhtml"));
    QVERIFY(!resolveBookUri(tmp.path(), QStringLiteral("ncc.html"), QStringLiteral("missing.html"), false).exists);
    QVERIFY(resolveBookUri(tmp.path(), QStringLiteral("ncc.html"), QStringLiteral("missing.html"), false).ok);
}

void TestDaisyCore::nccParserLegacyAndTolerant()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString html = QStringLiteral(
        "<html><head>"
        "<meta name=dc:title content=\"Oud Boek &amp; Meer\">"
        "<meta name='dc:creator' content='Auteur Een'>"
        "<meta name=\"dc:creator\" content=\"Auteur Twee\">"
        "<meta name=\"ncc:totaltime\" content=\"1:02:03\">"
        "<meta name=\"ncc:format\" content=\"audioFullText\">"
        "<meta name=\"ncc:page-front\" content=\"1\">"
        "<meta name=\"ncc:setInfo\" content=\"1 van 2\">"
        "<meta name=\"ncc:charset\" content=\"windows-1252\">"
        "<link rel=stylesheet href=missing.css>"
        "</head><body>"
        "<h1 class=chapter><a id=\"h1id\" href=\"b.smil#p1\">Hoofdstuk 1</h1>"
        "<span class=\"page-normal\" id=\"page_1\">1</span>"
        "<h2 class=\"footnote\"><a rel=\"2 van 5\" href=\"../volume2/ncc.html#vol\">Deel 2</a></h2>"
        "<li>niet gesloten"
        "</body>");
    NccData d = parseNcc(html, tmp.path(), QStringLiteral("ncc.html"));
    QCOMPARE(d.meta.title, QStringLiteral("Oud Boek & Meer"));
    QCOMPARE(d.meta.authors, QStringList({QStringLiteral("Auteur Een"), QStringLiteral("Auteur Twee")}));
    QCOMPARE(d.meta.totalTimeSeconds, 3723.0);
    QCOMPARE(d.meta.type, DtbType::AudioFullText);
    QCOMPARE(d.meta.pageFront, QStringLiteral("1"));
    QCOMPARE(d.meta.setInfo, QStringLiteral("1 van 2"));
    QVERIFY(d.isDaisy202);
    QCOMPARE(d.navNodes.size(), 3);
    QCOMPARE(d.navNodes.at(0).label, QStringLiteral("Hoofdstuk 1"));
    QCOMPARE(d.navNodes.at(0).headingLevel, 1);
    QCOMPARE(d.navNodes.at(0).classes, QStringList({QStringLiteral("chapter")}));
    QCOMPARE(d.navNodes.at(0).targetFile, QStringLiteral("b.smil"));
    QCOMPARE(d.navNodes.at(0).targetFragment, QStringLiteral("p1"));
    QCOMPARE(d.navNodes.at(0).nccElementId, QStringLiteral("h1id"));
    QVERIFY(d.navNodes.at(1).isPage());
    QCOMPARE(d.navNodes.at(1).label, QStringLiteral("1"));
    QCOMPARE(d.navNodes.at(1).parent, 0);
    QVERIFY(d.navNodes.at(2).isSpecial());
    QVERIFY(!d.navNodes.at(2).local);
    QVERIFY(d.navNodes.at(2).volumeLabel.contains(QStringLiteral("2 van 5")));
    QVERIFY(!d.nonLocalVolumes.isEmpty());
    // Unknown ID diagnostics from timeline are tested elsewhere; a broken DAISY 3 marker must be rejected.
    NccData d3 = parseNcc(QStringLiteral("<html><head><meta name=\"dc:format\" content=\"DAISY 3.0\">"
                                         "<meta name=\"ncc:multimediaType\" content=\"audioFullText\"></head></html>"),
                          tmp.path(), QStringLiteral("ncc.html"));
    QVERIFY(d3.looksLikeDaisy3);
    QVERIFY(!d3.diagnostics.isEmpty());
}

void TestDaisyCore::nccNavigationHierarchy()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    SyntheticBookOptions opts;
    writeSyntheticBook(tmp.path(), opts);
    NccData ncc = loadNccFile(tmp.filePath(QStringLiteral("ncc.html")), tmp.path(),
                              QStringLiteral("ncc.html"));
    QCOMPARE(ncc.meta.title, QStringLiteral("Synthetisch DAISY-boek"));
    QCOMPARE(ncc.meta.authors, QStringList({QStringLiteral("Testauteur")}));
    QCOMPARE(ncc.meta.type, DtbType::AudioFullText);
    QCOMPARE(ncc.meta.totalTimeSeconds, 2.0);
    QCOMPARE(ncc.navNodes.size(), 7);
    QCOMPARE(ncc.navNodes.at(0).label, QStringLiteral("Hoofdstuk 1"));
    QCOMPARE(ncc.navNodes.at(0).level, 1);
    QCOMPARE(ncc.navNodes.at(0).parent, -1);
    QCOMPARE(ncc.navNodes.at(0).children, QVector<int>({1, 2}));
    QCOMPARE(ncc.navNodes.at(1).kind, NavKind::Page);
    QCOMPARE(ncc.navNodes.at(1).parent, 0);
    QCOMPARE(ncc.navNodes.at(1).level, 2);
    QCOMPARE(ncc.navNodes.at(1).label, QStringLiteral("1"));
    QCOMPARE(ncc.navNodes.at(1).targetFile, QStringLiteral("smil/chapter1.smil"));
    QCOMPARE(ncc.navNodes.at(2).label, QStringLiteral("Sectie 1.1"));
    QCOMPARE(ncc.navNodes.at(2).parent, 0);
    QCOMPARE(ncc.navNodes.at(2).level, 2);
    QCOMPARE(ncc.navNodes.at(3).kind, NavKind::Page);
    QCOMPARE(ncc.navNodes.at(3).parent, 2);
    QCOMPARE(ncc.navNodes.at(4).label, QStringLiteral("Hoofdstuk 2"));
    QCOMPARE(ncc.navNodes.at(4).parent, -1);
    QCOMPARE(ncc.navNodes.at(5).kind, NavKind::Special);
    QCOMPARE(ncc.navNodes.at(5).parent, 4);
    QCOMPARE(ncc.navNodes.at(5).classes, QStringList({QStringLiteral("footnote")}));
    QCOMPARE(ncc.navNodes.at(6).kind, NavKind::Special);
    QCOMPARE(ncc.navNodes.at(6).classes, QStringList({QStringLiteral("sidebar")}));
    // Order of navigation nodes must match document order.
    QStringList labels;
    for (const NavNode &n : ncc.navNodes)
        labels << n.label;
    QCOMPARE(labels, QStringList({QStringLiteral("Hoofdstuk 1"), QStringLiteral("1"), QStringLiteral("Sectie 1.1"),
                                  QStringLiteral("2"), QStringLiteral("Hoofdstuk 2"), QStringLiteral("Voetnoot"),
                                  QStringLiteral("Zijbalk")}));
}

void TestDaisyCore::smilParser()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    writeFile(tmp.filePath(QStringLiteral("audio/a.wav")), makePcmWav(0.5));
    writeFile(tmp.filePath(QStringLiteral("text/doc.xhtml")), "<html><body><p id=\"x\">x</p></body></html>");
    const QString xml = QStringLiteral(
        "<?xml version=\"1.0\"?><!DOCTYPE smil PUBLIC \"-//W3C//DTD SMIL 2.0//EN\" \"http://example.org/smil.dtd\">"
        "<smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\"><body><seq id=\"s1\">"
        "<par id=\"par1\"><text id=\"txt1\" src=\"../text/doc.xhtml#x\"/>"
        "<audio id=\"a1\" src=\"../audio/a.wav\" clip-begin=\"npt=0.100s\" clip-end=\"0.300s\"/>"
        "<audio id=\"a2\" src=\"../audio/a.wav\" clip-begin=\"0s\"/></par>"
        "<par id=\"par2\"><text src=\"../text/doc.xhtml#missing\"/></par>"
        "</seq>"
        "<audio id=\"solo\" src=\"../audio/a.wav\" clip-begin=\"0.2s\" clip-end=\"0.4s\"/>"
        "<audio src=\"../audio/nope.wav\" clip-begin=\"bogus\" clip-end=\"0.5s\"/>"
        "</body></smil>");
    SmilData sd = parseSmil(xml, tmp.path(), QStringLiteral("smil/test.smil"));
    Q_UNUSED(sd);
    // The SMIL is in smil/, so ../text resolves to text/. Paths relative to smilRelPath.
    QCOMPARE(sd.smilRelPath, QStringLiteral("smil/test.smil"));

    QCOMPARE(sd.phrases.size(), 4);
    // par1: two clips in document order, text reference, IDs all map to phrase 0.
    QCOMPARE(sd.phrases.at(0).clips.size(), 2);
    QCOMPARE(sd.phrases.at(0).clips.at(0).begin, 0.1);
    QCOMPARE(sd.phrases.at(0).clips.at(0).end.value(), 0.3);
    QVERIFY(sd.phrases.at(0).clips.at(0).playable);
    QVERIFY(!sd.phrases.at(0).clips.at(1).end.has_value());
    QVERIFY(sd.phrases.at(0).text.has_value());
    QCOMPARE(sd.phrases.at(0).text->document, QStringLiteral("text/doc.xhtml"));
    QCOMPARE(sd.phrases.at(0).text->elementId, QStringLiteral("x"));
    QCOMPARE(sd.idToPhrase.value(QStringLiteral("par1")), 0);
    QCOMPARE(sd.idToPhrase.value(QStringLiteral("txt1")), 0);
    QCOMPARE(sd.idToPhrase.value(QStringLiteral("a1")), 0);
    QCOMPARE(sd.idToPhrase.value(QStringLiteral("a2")), 0);
    QCOMPARE(sd.idToPhrase.value(QStringLiteral("s1")), 0);
    // par2 text-only.
    QCOMPARE(sd.phrases.at(1).clips.size(), 0);
    QVERIFY(sd.phrases.at(1).text.has_value());
    QCOMPARE(sd.phrases.at(1).text->elementId, QStringLiteral("missing"));
    // audio outside par becomes a phrase without text.
    QCOMPARE(sd.phrases.at(2).clips.size(), 1);
    QVERIFY(!sd.phrases.at(2).text.has_value());
    QCOMPARE(sd.idToPhrase.value(QStringLiteral("solo")), 2);
    // missing file / invalid clock clip is retained as unplayable with diagnostics.
    QCOMPARE(sd.phrases.at(3).clips.size(), 1);
    QVERIFY(!sd.phrases.at(3).clips.at(0).playable);
    QVERIFY(!sd.diagnostics.isEmpty());
    bool hasInvalidBegin = false, hasMissingAudio = false;
    for (const Diagnostic &d : sd.diagnostics) {
        if (d.code == QLatin1String("invalid-clip-begin"))
            hasInvalidBegin = true;
        if (d.code == QLatin1String("missing-audio"))
            hasMissingAudio = true;
    }
    QVERIFY(hasInvalidBegin);
    QVERIFY(hasMissingAudio);

    // External entity declarations are never fetched or expanded.
    writeFile(tmp.filePath(QStringLiteral("secret.txt")), "GEHEIM");
    const QString xxe = QStringLiteral(
        "<?xml version=\"1.0\"?><!DOCTYPE smil [<!ENTITY xxe SYSTEM \"file://" ) + tmp.filePath(QStringLiteral("secret.txt")) + QStringLiteral(
        "\">]><smil><body><par><text src=\"text/doc.xhtml#&xxe;\"/></par></body></smil>");
    SmilData evil = parseSmil(xxe, tmp.path(), QStringLiteral("evil.smil"));
    for (const SmilPhrase &p : evil.phrases) {
        if (p.text.has_value())
            QVERIFY(!p.text->elementId.contains(QStringLiteral("GEHEIM")));
    }
}

void TestDaisyCore::fixturesAllSixTypes()
{
    const QVector<DtbType> types = {
        DtbType::AudioOnly, DtbType::AudioNcc, DtbType::AudioPartText,
        DtbType::AudioFullText, DtbType::TextPartAudio, DtbType::TextNcc,
    };
    for (DtbType type : types) {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        SyntheticBookOptions opts;
        opts.type = type;
        writeSyntheticBook(tmp.path(), opts);
        LoadedBook loaded = loadBookPackage(tmp.path());
        QVERIFY2(loaded.valid, qPrintable(QStringLiteral("%1: %2").arg(dtbTypeToString(type), loaded.error)));
        QCOMPARE(loaded.book.type, type);
        QCOMPARE(loaded.book.title, QStringLiteral("Synthetisch DAISY-boek"));
        QCOMPARE(loaded.book.authors, QStringList({QStringLiteral("Testauteur")}));
        QCOMPARE(loaded.book.language, QStringLiteral("nl"));
        QCOMPARE(loaded.book.publisher, QStringLiteral("Uitgeverij Test"));
        QCOMPARE(loaded.book.narrator, QStringLiteral("Teststem"));
        QCOMPARE(loaded.book.durationSeconds, 2.0);
        QVERIFY(!loaded.book.contentHash.isEmpty());
        QVERIFY(loaded.textIndex != nullptr);
        QCOMPARE(loaded.timeline.phrases.size(), 4);
        QCOMPARE(loaded.navNodes.size(), 7);
        // Every navigable heading/page resolves to a phrase index.
        for (const NavNode &n : loaded.navNodes) {
            QVERIFY2(n.phraseIndex >= 0, qPrintable(n.label));
        }
        QCOMPARE(loaded.navNodes.at(0).phraseIndex, 0);
        QCOMPARE(loaded.navNodes.at(2).phraseIndex, 1);
        QCOMPARE(loaded.navNodes.at(4).phraseIndex, 2);
        QCOMPARE(loaded.navNodes.at(5).phraseIndex, 3);

        const bool expectAudio = dtbTypeHasAudio(type);
        if (type == DtbType::AudioOnly) {
            QVERIFY(loaded.phrases().at(0).hasAudio());
            QVERIFY(!loaded.phrases().at(0).hasText());
            QCOMPARE(loaded.phrases().at(0).clips.size(), 2);
            for (const Phrase &p : loaded.phrases())
                QVERIFY(p.hasAudio() && !p.hasText());
            QCOMPARE(loaded.textIndex->documentCount(), 0);
        } else if (type == DtbType::AudioNcc) {
            QCOMPARE(loaded.textIndex->documentCount(), 1);
            for (const Phrase &p : loaded.phrases()) {
                QVERIFY(p.hasAudio());
                QVERIFY(p.hasText());
                QCOMPARE(p.text->document, QStringLiteral("ncc.html"));
            }
        } else if (type == DtbType::AudioPartText) {
            QVERIFY(loaded.phrases().at(0).hasText() && loaded.phrases().at(1).hasText());
            QVERIFY(!loaded.phrases().at(2).hasText() && !loaded.phrases().at(3).hasText());
            for (const Phrase &p : loaded.phrases())
                QVERIFY(p.hasAudio());
            QCOMPARE(loaded.textIndex->documentCount(), 1);
        } else if (type == DtbType::AudioFullText) {
            for (const Phrase &p : loaded.phrases()) {
                QVERIFY(p.hasAudio() && p.hasText());
            }
            QCOMPARE(loaded.phrases().at(3).text->elementId, QStringLiteral("fn1"));
            QCOMPARE(loaded.textIndex->documentCount(), 2);
        } else if (type == DtbType::TextPartAudio) {
            QVERIFY(loaded.phrases().at(0).hasAudio());
            QVERIFY(loaded.phrases().at(1).hasAudio());
            QVERIFY(!loaded.phrases().at(2).hasAudio() && loaded.phrases().at(2).hasText());
            QVERIFY(!loaded.phrases().at(3).hasAudio() && loaded.phrases().at(3).hasText());
            QCOMPARE(loaded.textIndex->documentCount(), 2);
        } else if (type == DtbType::TextNcc) {
            for (const Phrase &p : loaded.phrases()) {
                QVERIFY(!p.hasAudio());
                QVERIFY(p.hasText());
                QCOMPARE(p.text->document, QStringLiteral("ncc.html"));
            }
            QCOMPARE(loaded.textIndex->documentCount(), 1);
        }
        Q_UNUSED(expectAudio);

        // Planner navigation: first playable / next playable.
        if (dtbTypeHasAudio(type) && type != DtbType::TextPartAudio) {
            QCOMPARE(firstPlayablePhrase(loaded.phrases()), 0);
            QCOMPARE(nextPlayablePhrase(loaded.phrases(), 0, +1), 1);
        }
        if (type == DtbType::TextPartAudio) {
            QCOMPARE(firstPlayablePhrase(loaded.phrases()), 0);
            QCOMPARE(nextPlayablePhrase(loaded.phrases(), 1, +1), -1);
            QCOMPARE(firstNavigablePhrase(loaded.phrases()), 0);
        }
        if (type == DtbType::TextNcc)
            QCOMPARE(firstPlayablePhrase(loaded.phrases()), -1);
        // Planner navigation across headings/pages.
        QCOMPARE(nextHeadingPhrase(loaded.navNodes, 0, +1), 1);
        QCOMPARE(nextHeadingPhrase(loaded.navNodes, 1, +1), 2);
        QCOMPARE(nextPagePhrase(loaded.navNodes, 0, +1), 1);
        QCOMPARE(nextPagePhrase(loaded.navNodes, 1, +1), -1);
        QCOMPARE(nextPagePhrase(loaded.navNodes, 3, -1), 1);
    }
}

void TestDaisyCore::timelineMasterAndNaturalOrder()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    SyntheticBookOptions opts;
    opts.useMasterSmil = true;
    opts.includeUnreferencedSmil = true;
    writeSyntheticBook(tmp.path(), opts);
    LoadedBook loaded = loadBookPackage(tmp.path());
    QVERIFY(loaded.valid);
    // master orders chapter2 then chapter1; unreferenced extra is appended in natural order.
    QCOMPARE(loaded.timeline.phrases.size(), 5);
    QCOMPARE(loaded.timeline.phrases.at(0).smilFile, QStringLiteral("smil/chapter2.smil"));
    QCOMPARE(loaded.timeline.phrases.at(0).smilId, QStringLiteral("p3"));
    QCOMPARE(loaded.timeline.phrases.at(1).smilFile, QStringLiteral("smil/chapter2.smil"));
    QCOMPARE(loaded.timeline.phrases.at(2).smilFile, QStringLiteral("smil/chapter1.smil"));
    QCOMPARE(loaded.timeline.phrases.at(3).smilFile, QStringLiteral("smil/chapter1.smil"));
    QCOMPARE(loaded.timeline.phrases.at(4).smilFile, QStringLiteral("smil/zz_extra.smil"));
    QCOMPARE(loaded.timeline.phrases.at(4).smilId, QStringLiteral("extra1"));
    // No SMIL included twice.
    QStringList seen;
    for (const QString &f : loaded.timeline.orderedSmilFiles) {
        const QString lower = f.toLower();
        QVERIFY2(!seen.contains(lower), qPrintable(f));
        seen << lower;
    }
    QCOMPARE(loaded.timeline.smilIdToPhrase.value(QStringLiteral("smil/chapter2.smil#p3")), 0);
    QCOMPARE(loaded.timeline.smilIdToPhrase.value(QStringLiteral("smil/chapter1.smil#p1")), 2);
    // Nav targets were remapped to the new global order.
    QCOMPARE(loaded.navNodes.at(0).phraseIndex, 2); // Hoofdstuk 1 -> chapter1#p1
    QCOMPARE(loaded.navNodes.at(4).phraseIndex, 0); // Hoofdstuk 2 -> chapter2#p3
    QCOMPARE(loaded.timeline.resolveSmilTarget(QStringLiteral("smil/chapter1.smil"), QStringLiteral("p2")), 3);
    QCOMPARE(loaded.timeline.firstPhraseOfSmil(QStringLiteral("smil/chapter1.smil")), 2);
}

void TestDaisyCore::fixtureDiagnosticsAndMissingParts()
{
    {
        QTemporaryDir tmp;
        SyntheticBookOptions opts;
        opts.missingAudioFile = true;
        writeSyntheticBook(tmp.path(), opts);
        LoadedBook loaded = loadBookPackage(tmp.path());
        QVERIFY(loaded.valid);
        bool hasMissing = false;
        for (const Diagnostic &d : loaded.diagnostics)
            if (d.code == QLatin1String("missing-audio"))
                hasMissing = true;
        QVERIFY(hasMissing);
        QVERIFY(!loaded.phrases().at(0).clips.at(0).playable);
        QVERIFY(loaded.phrases().at(1).hasAudio());
        QVERIFY(!loaded.book.warnings.isEmpty());
        QCOMPARE(nextPlayablePhrase(loaded.phrases(), 0, +1), 1);
    }
    {
        QTemporaryDir tmp;
        SyntheticBookOptions opts;
        opts.invalidClipTime = true;
        writeSyntheticBook(tmp.path(), opts);
        LoadedBook loaded = loadBookPackage(tmp.path());
        QVERIFY(loaded.valid);
        bool hasInvalid = false;
        for (const Diagnostic &d : loaded.diagnostics)
            if (d.code == QLatin1String("invalid-clip-begin"))
                hasInvalid = true;
        QVERIFY(hasInvalid);
        QVERIFY(!loaded.phrases().at(0).clips.at(0).playable);
        QVERIFY(loaded.phrases().at(1).clips.at(0).playable);
    }
    {
        QTemporaryDir tmp;
        SyntheticBookOptions opts;
        opts.missingClipEnd = true;
        writeSyntheticBook(tmp.path(), opts);
        LoadedBook loaded = loadBookPackage(tmp.path());
        QVERIFY(loaded.valid);
        // Missing clip-end means until EOF.
        QVERIFY(!loaded.phrases().at(0).clips.at(1).end.has_value());
        QCOMPARE(loaded.phrases().at(0).clips.at(1).begin, 0.2);
    }
    {
        QTemporaryDir tmp;
        SyntheticBookOptions opts;
        opts.legacyAliases = true;
        writeSyntheticBook(tmp.path(), opts);
        LoadedBook loaded = loadBookPackage(tmp.path());
        QVERIFY(loaded.valid);
        QCOMPARE(loaded.book.durationSeconds, 2.0);
        QVERIFY(loaded.book.extraMetadata.contains(QStringLiteral("ncc:page-front")));
        QVERIFY(loaded.book.extraMetadata.contains(QStringLiteral("ncc:totaltime")));
    }
    {
        // Tricky hrefs: backslashes, percent encoding, missing ./ and case differences.
        QTemporaryDir tmp;
        SyntheticBookOptions opts;
        opts.trickyHrefs = true;
        writeSyntheticBook(tmp.path(), opts);
        LoadedBook loaded = loadBookPackage(tmp.path());
        QVERIFY2(loaded.valid, qPrintable(loaded.error));
        QCOMPARE(loaded.timeline.phrases.size(), 4);
        for (int i = 0; i < 4; ++i)
            QVERIFY2(loaded.phrases().at(i).hasAudio(), qPrintable(QString::number(i)));
        for (const NavNode &n : loaded.navNodes)
            QVERIFY2(n.phraseIndex >= 0, qPrintable(n.label));
        QVERIFY(loaded.phrases().at(0).hasText());
        QCOMPARE(loaded.phrases().at(0).text->document, QStringLiteral("text/chapter1.xhtml"));
    }
}

void TestDaisyCore::fixtureEncodings()
{
    {
        QTemporaryDir tmp;
        SyntheticBookOptions opts;
        opts.iso88591Ncc = true;
        opts.title = QStringLiteral("Café Boek");
        writeSyntheticBook(tmp.path(), opts);
        LoadedBook loaded = loadBookPackage(tmp.path());
        QVERIFY2(loaded.valid, qPrintable(loaded.error));
        QCOMPARE(loaded.book.title, QStringLiteral("Café Boek"));
    }
    {
        QTemporaryDir tmp;
        SyntheticBookOptions opts;
        opts.windows1252Ncc = true;
        opts.title = QStringLiteral("Café ’t Boek");
        writeSyntheticBook(tmp.path(), opts);
        LoadedBook loaded = loadBookPackage(tmp.path());
        QVERIFY2(loaded.valid, qPrintable(loaded.error));
        QCOMPARE(loaded.book.title, QStringLiteral("Café ’t Boek"));
    }
    {
        // Legacy production without declarations: Windows-1252 fallback.
        QTemporaryDir tmp;
        SyntheticBookOptions opts;
        opts.type = DtbType::AudioOnly;
        writeSyntheticBook(tmp.path(), opts);
        QFile f(tmp.filePath(QStringLiteral("ncc.html")));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QByteArray data = f.readAll();
        f.close();
        data.replace("charset=utf-8", "charset=x-unknown-charset");
        data.replace("<meta name=\"ncc:charset\" content=\"utf-8\">", "");
        // Put an invalid UTF-8 byte in the title to force the cp1252 fallback.
        data.replace("Synthetisch DAISY-boek", "Synthetisch Caf\xE9");
        writeFile(tmp.filePath(QStringLiteral("ncc.html")), data);
        LoadedBook loaded = loadBookPackage(tmp.path());
        QVERIFY2(loaded.valid, qPrintable(loaded.error));
        QCOMPARE(loaded.book.title, QStringLiteral("Synthetisch Café"));
    }
}

void TestDaisyCore::textIndexSanitizeAndRanges()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    SyntheticBookOptions opts;
    opts.type = DtbType::AudioFullText;
    writeSyntheticBook(tmp.path(), opts);
    LoadedBook loaded = loadBookPackage(tmp.path());
    QVERIFY(loaded.valid);
    const PreparedTextDocument *prep = loaded.textIndex->document(QStringLiteral("text/chapter1.xhtml"));
    QVERIFY(prep != nullptr);
    const QString &html = prep->sanitizedHtml;
    QVERIFY(!html.contains(QStringLiteral("<script"), Qt::CaseInsensitive));
    QVERIFY(!html.contains(QStringLiteral("alert("), Qt::CaseInsensitive));
    QVERIFY(!html.contains(QStringLiteral("<form"), Qt::CaseInsensitive));
    QVERIFY(!html.contains(QStringLiteral("iframe"), Qt::CaseInsensitive));
    QVERIFY(!html.contains(QStringLiteral("onload"), Qt::CaseInsensitive));
    QVERIFY(!html.contains(QStringLiteral("javascript:"), Qt::CaseInsensitive));
    QVERIFY(!html.contains(QStringLiteral("https://evil"), Qt::CaseInsensitive));
    QVERIFY(!html.contains(QStringLiteral("https://example.org/x.png"), Qt::CaseInsensitive));
    QVERIFY(!html.contains(QStringLiteral("evil.css"), Qt::CaseInsensitive));
    QVERIFY(html.contains(QStringLiteral("src=\"images/local.png\"")));
    QVERIFY(html.contains(QStringLiteral("href=\"#fn1\"")));
    QVERIFY(html.contains(QStringLiteral("href=\"text/chapter2.xhtml#t3\"")));
    QVERIFY(html.contains(QStringLiteral("href=\"https://example.org/\"")));

    const QStringList expectedIds = {
        QStringLiteral("t1"), QStringLiteral("t2"), QStringLiteral("nested"), QStringLiteral("inner"),
        QStringLiteral("deep"), QStringLiteral("empty"), QStringLiteral("emptyspan"), QStringLiteral("tbl"),
        QStringLiteral("cell1"), QStringLiteral("cell2"), QStringLiteral("list"), QStringLiteral("item1"),
        QStringLiteral("fn1"), QStringLiteral("hazards"), QStringLiteral("localimg"),
    };
    for (const QString &id : expectedIds)
        QVERIFY2(prep->ranges.contains(id), qPrintable(id));
    QVERIFY(!prep->ranges.contains(QStringLiteral("badlink")));
    QVERIFY(!prep->ranges.contains(QStringLiteral("extimg")));

    QTextDocument doc;
    TextIndex::renderDocument(*prep, &doc, QUrl::fromLocalFile(tmp.path() + QLatin1Char('/')));
    QVERIFY2(!doc.toPlainText().contains(QStringLiteral("DLM")), qPrintable(doc.toPlainText()));
    QVERIFY(!doc.toPlainText().contains(QChar(0x2063)));
    auto textFor = [&](const QString &id) {
        const TextRange r = prep->ranges.value(id);
        QTextCursor c(&doc);
        c.setPosition(qBound(0, r.start, doc.characterCount() - 1));
        c.setPosition(qBound(0, r.end, doc.characterCount() - 1), QTextCursor::KeepAnchor);
        QString s = c.selectedText();
        s.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
        s = TextIndex::stripMarkers(s);
        return s.simplified();
    };
    QCOMPARE(textFor(QStringLiteral("t1")), QStringLiteral("Hoofdstuk 1"));
    QVERIFY(textFor(QStringLiteral("t2")).startsWith(QStringLiteral("Dit is tekst met een verwijzing")));
    QVERIFY(textFor(QStringLiteral("nested")).contains(QStringLiteral("Binnen diep genest.")));
    QCOMPARE(textFor(QStringLiteral("inner")), QStringLiteral("Binnen diep genest."));
    QCOMPARE(textFor(QStringLiteral("deep")), QStringLiteral("diep"));
    QCOMPARE(textFor(QStringLiteral("empty")), QString());
    QCOMPARE(textFor(QStringLiteral("emptyspan")), QString());
    QCOMPARE(textFor(QStringLiteral("cell1")), QStringLiteral("Cel één"));
    QCOMPARE(textFor(QStringLiteral("cell2")), QStringLiteral("Cel twee"));
    QVERIFY(textFor(QStringLiteral("tbl")).contains(QStringLiteral("Cel één")));
    QVERIFY(textFor(QStringLiteral("tbl")).contains(QStringLiteral("Cel twee")));
    QCOMPARE(textFor(QStringLiteral("item1")), QStringLiteral("Eerste punt"));
    QVERIFY(textFor(QStringLiteral("list")).contains(QStringLiteral("Eerste punt")));
    QVERIFY(textFor(QStringLiteral("list")).contains(QStringLiteral("één — twee")));
    QVERIFY(prep->ranges.value(QStringLiteral("empty")).start <= prep->ranges.value(QStringLiteral("empty")).end);

    // Reverse lookup: a position inside t2 maps to a navigation node pointing at phrase 0/1.
    const TextRange t2 = prep->ranges.value(QStringLiteral("t2"));
    const int navId = loaded.textIndex->navNodeAtPosition(QStringLiteral("text/chapter1.xhtml"),
                                                          qMin(t2.end, t2.start + 1));
    QVERIFY(navId >= 0);
    const NavNode *nav = loaded.navNodeById(navId);
    QVERIFY(nav != nullptr);
    QVERIFY(nav->phraseIndex == 0 || nav->phraseIndex == 1);
}

void TestDaisyCore::importerStagingAndMultiBook()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString stagingRoot = tmp.filePath(QStringLiteral("staging"));
    const QString bookA = tmp.filePath(QStringLiteral("src/bookA"));
    const QString bookB = tmp.filePath(QStringLiteral("src/bookB"));
    SyntheticBookOptions oa;
    oa.title = QStringLiteral("Boek A");
    writeSyntheticBook(bookA, oa);
    SyntheticBookOptions ob;
    ob.title = QStringLiteral("Boek B");
    ob.type = DtbType::AudioOnly;
    writeSyntheticBook(bookB, ob);

    // Single book directory with one enclosing folder inside a ZIP.
    const QString singleZip = tmp.filePath(QStringLiteral("single.zip"));
    QVector<ZipSpec> entries = collectZipEntries(bookA, QStringLiteral("BoekA-map"));
    QVERIFY(writeZip(singleZip, entries));
    StagingResult staged = PackageStager::stageZip(singleZip, stagingRoot);
    QVERIFY2(staged.ok, qPrintable(staged.error));
    QVERIFY(!staged.hasMultipleBooks());
    QVERIFY(staged.analysis.rootDir.endsWith(QStringLiteral("BoekA-map")));
    LoadedBook loaded = loadBookPackage(staged.analysis.rootDir, staged.analysis.nccRelPath);
    QVERIFY(loaded.valid);
    QCOMPARE(loaded.book.title, QStringLiteral("Boek A"));
    QVERIFY(PackageStager::removeStaging(staged.stagingDir, stagingRoot));
    QVERIFY(!QDir(staged.stagingDir).exists());

    // Two books in one ZIP -> choice between candidates.
    const QString multiZip = tmp.filePath(QStringLiteral("multi.zip"));
    QVector<ZipSpec> multi = collectZipEntries(bookA, QStringLiteral("A"));
    multi += collectZipEntries(bookB, QStringLiteral("B"));
    QVERIFY(writeZip(multiZip, multi));
    StagingResult multiStaged = PackageStager::stageZip(multiZip, stagingRoot);
    QVERIFY2(multiStaged.ok, qPrintable(multiStaged.error));
    QVERIFY(multiStaged.hasMultipleBooks());
    QCOMPARE(multiStaged.analysis.candidateRoots.size(), 2);
    QCOMPARE(multiStaged.analysis.candidateTitles.size(), 2);
    QVERIFY(multiStaged.analysis.candidateTitles.join(QLatin1Char('|')).contains(QStringLiteral("Boek A")));
    QVERIFY(multiStaged.analysis.candidateTitles.join(QLatin1Char('|')).contains(QStringLiteral("Boek B")));
    PackageStager::removeStaging(multiStaged.stagingDir, stagingRoot);

    // Non-DAISY archives are rejected cleanly with a clear message.
    const QString epubZip = tmp.filePath(QStringLiteral("epub.zip"));
    QVERIFY(writeZip(epubZip, {
        {QStringLiteral("mimetype"), QByteArray("application/epub+zip")},
        {QStringLiteral("META-INF/container.xml"), QByteArray("<container/>")},
        {QStringLiteral("OEBPS/content.opf"), QByteArray("<package/>")},
    }));
    StagingResult epubStaged = PackageStager::stageZip(epubZip, stagingRoot);
    QVERIFY(!epubStaged.ok);
    QVERIFY(epubStaged.error.contains(QStringLiteral("EPUB"), Qt::CaseInsensitive));
    QVERIFY(epubStaged.stagingDir.isEmpty());
    QVERIFY(QDir(stagingRoot).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    const QString daisy3Zip = tmp.filePath(QStringLiteral("daisy3.zip"));
    QVERIFY(writeZip(daisy3Zip, {
        {QStringLiteral("book.opf"), QByteArray("<package/>")},
        {QStringLiteral("book.ncx"), QByteArray("<ncx/>")},
    }));
    StagingResult d3Staged = PackageStager::stageZip(daisy3Zip, stagingRoot);
    QVERIFY(!d3Staged.ok);
    QVERIFY(d3Staged.error.contains(QStringLiteral("DAISY 3"), Qt::CaseInsensitive));
    QVERIFY(QDir(stagingRoot).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    // Folder staging copies safely and rejects symlinks.
    const QString linkedDir = tmp.filePath(QStringLiteral("linked-book"));
    QDir().mkpath(linkedDir);
    QVERIFY(QFile::link(QStringLiteral("/etc/passwd"), linkedDir + QStringLiteral("/secret")));
    StagingResult badDir = PackageStager::stageDirectory(linkedDir, stagingRoot);
    QVERIFY(!badDir.ok);
    QVERIFY(badDir.error.contains(QStringLiteral("koppeling"), Qt::CaseInsensitive));
    QVERIFY(QDir(stagingRoot).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    // Duplicate folder staging works.
    StagingResult dirStaged = PackageStager::stageDirectory(bookB, stagingRoot);
    QVERIFY2(dirStaged.ok, qPrintable(dirStaged.error));
    QCOMPARE(loadBookPackage(dirStaged.analysis.rootDir).book.title, QStringLiteral("Boek B"));
    PackageStager::removeStaging(dirStaged.stagingDir, stagingRoot);
}

QTEST_MAIN(TestDaisyCore)
#include "test_daisy_core.moc"
