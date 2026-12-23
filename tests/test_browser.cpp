#include "test_support.h"

#include <QtTest/QtTest>

#include "browser/cover_search.h"
#include "browser/download_manager.h"
#include "browser/start_page.h"
#include "daisy/html_lite.h"
#include "library/catalog.h"
#include "library/cover_manager.h"
#include "library/import_service.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

using namespace daisy;
using namespace daisy::test;

namespace {

class LocalHttpServer : public QTcpServer {
public:
    struct Response {
        int status = 200;
        QByteArray contentType = "application/octet-stream";
        QByteArray body;
        QByteArray location;
    };
    QHash<QString, Response> routes;
    QVector<QString> requests;

    explicit LocalHttpServer(QObject *parent = nullptr) : QTcpServer(parent)
    {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (hasPendingConnections()) {
                QTcpSocket *s = nextPendingConnection();
                auto buffer = std::make_shared<QByteArray>();
                connect(s, &QTcpSocket::readyRead, this, [this, s, buffer]() {
                    buffer->append(s->readAll());
                    const int headerEnd = buffer->indexOf("\r\n\r\n");
                    if (headerEnd < 0)
                        return;
                    const QString firstLine = QString::fromLatin1(buffer->left(buffer->indexOf("\r\n")));
                    const QStringList parts = firstLine.split(QLatin1Char(' '));
                    QString path = parts.size() >= 2 ? parts.at(1) : QStringLiteral("/");
                    const int q = path.indexOf(QLatin1Char('?'));
                    if (q >= 0)
                        path = path.left(q);
                    requests << path;
                    Response r = routes.value(path);
                    if (!routes.contains(path)) {
                        r.status = 404;
                        r.body = QByteArray("not found");
                        r.contentType = "text/plain";
                    }
                    QByteArray statusText = r.status == 200 ? "OK"
                                            : r.status == 302 ? "Found" : "Not Found";
                    QByteArray response = "HTTP/1.1 " + QByteArray::number(r.status) + " " + statusText + "\r\n";
                    response += "Content-Type: " + r.contentType + "\r\n";
                    response += "Content-Length: " + QByteArray::number(r.body.size()) + "\r\n";
                    if (!r.location.isEmpty())
                        response += "Location: " + r.location + "\r\n";
                    response += "Connection: close\r\n\r\n";
                    response += r.body;
                    s->write(response);
                    s->flush();
                    s->disconnectFromHost();
                    buffer->clear();
                });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
    }
};

} // namespace

class TestBrowser : public QObject {
    Q_OBJECT
private slots:
    void startPageAndCoverSearchHelpers();
    void httpDownloadBookImport();
    void httpDownloadContentSniffingAndErrors();
    void httpDownloadCoverFlow();
    void httpDownloadRedirectAndCancel();
    void webEngineStagingIntegration();
    void staleStagingCleanup();
};

void TestBrowser::startPageAndCoverSearchHelpers()
{
    const auto links = onlineLibraryLinks();
    QCOMPARE(links.size(), 3);
    QStringList urls;
    for (const auto &l : links)
        urls << l.url;
    QVERIFY(urls.contains(QStringLiteral("https://www.passendlezen.nl/")));
    QVERIFY(urls.contains(QStringLiteral("https://www.accessiblebooksconsortium.org/en/globalbooks")));
    QVERIFY(urls.contains(QStringLiteral("https://www.abcglobalbooks.org/")));
    const QString html = startPageHtml();
    for (const QString &u : urls)
        QVERIFY2(html.contains(u), qPrintable(u));
    QVERIFY(html.contains(QStringLiteral("lang=\"nl\"")));
    QVERIFY(!html.contains(QStringLiteral("<script"), Qt::CaseInsensitive));
    QVERIFY(!html.contains(QStringLiteral("<img"), Qt::CaseInsensitive));
    QVERIFY(html.contains(QStringLiteral("Passend Lezen")));
    QVERIFY(html.contains(QStringLiteral("ABC Global Book Service")));
    QVERIFY(!startPageUrl().isEmpty());

    // Dark start page carries the same links with accessible dark colours.
    const QString darkHtml = startPageHtml(true);
    for (const QString &u : urls)
        QVERIFY2(darkHtml.contains(u), qPrintable(u));
    QVERIFY(darkHtml.contains(QStringLiteral("color-scheme")));
    QVERIFY(darkHtml.contains(QStringLiteral("#17181a")));
    QVERIFY(darkHtml.contains(QStringLiteral("#f2f3f5")));
    QVERIFY(darkHtml.contains(QStringLiteral("#8ab4f8")));
    QVERIFY(!darkHtml.contains(QStringLiteral("<script"), Qt::CaseInsensitive));
    QVERIFY(!darkHtml.contains(QStringLiteral("<img"), Qt::CaseInsensitive));

    Book book;
    book.title = QStringLiteral("De Test Titel");
    book.authors = {QStringLiteral("Jan Jansen")};
    book.language = QStringLiteral("nl");
    CoverSearchQuery q = coverSearchQueryForBook(book);
    QCOMPARE(q.queryString(), QStringLiteral("\"De Test Titel\" Jan Jansen boekomslag"));
    QVERIFY(coverSearchUrlForBook(book).startsWith(QStringLiteral("https://www.google.com/search?")));
    QVERIFY(coverSearchUrlForBook(book).contains(QStringLiteral("tbm=isch")));
    QVERIFY(coverSearchUrlForBook(book).contains(QStringLiteral("De%20Test%20Titel")) ||
            coverSearchUrlForBook(book).contains(QStringLiteral("De+Test+Titel")) ||
            coverSearchUrlForBook(book).contains(QStringLiteral("De%20Test%20Titel")));
    book.language = QStringLiteral("en");
    QCOMPARE(coverSearchQueryForBook(book).queryString(),
             QStringLiteral("\"De Test Titel\" Jan Jansen book cover"));
    book.authors.clear();
    QCOMPARE(coverSearchQueryForBook(book).queryString(), QStringLiteral("\"De Test Titel\" book cover"));
    const QString notice = coverSearchNoticeText();
    QVERIFY(notice.contains(QStringLiteral("Google")));
    QVERIFY(notice.contains(QStringLiteral("titel"), Qt::CaseInsensitive));
    QVERIFY(notice.contains(QStringLiteral("auteur"), Qt::CaseInsensitive));
    QVERIFY(isLikelyGoogleThumbnail(QUrl(QStringLiteral("https://encrypted-tbn0.gstatic.com/images?q=tbn:abc"))));
    QVERIFY(isLikelyGoogleThumbnail(QUrl(QStringLiteral("https://www.google.com/imgres?imgurl=x"))));
    QVERIFY(!isLikelyGoogleThumbnail(QUrl(QStringLiteral("https://example.org/cover.jpg"))));
}

void TestBrowser::httpDownloadBookImport()
{
    QTemporaryDir tmp;
    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Gedownload Boek");
    opts.type = DtbType::AudioFullText;
    opts.packageCover = true;
    const QString src = tmp.filePath(QStringLiteral("src/book"));
    writeSyntheticBook(src, opts);
    const QString zipPath = tmp.filePath(QStringLiteral("good.zip"));
    QVERIFY(writeZip(zipPath, collectZipEntries(src, QStringLiteral("Gedownload"))));
    QFile zf(zipPath);
    QVERIFY(zf.open(QIODevice::ReadOnly));
    const QByteArray zipBytes = zf.readAll();

    LocalHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    const quint16 port = server.serverPort();
    server.routes.insert(QStringLiteral("/good.zip"),
                         {200, QByteArray("application/zip"), zipBytes, QByteArray()});
    server.routes.insert(QStringLiteral("/redirect"),
                         {302, QByteArray("text/plain"), QByteArray(), QByteArray("/good.zip")});

    const QString appData = tmp.filePath(QStringLiteral("appdata"));
    const QString booksDir = tmp.filePath(QStringLiteral("library/books"));
    const QString stagingDir = tmp.filePath(QStringLiteral("cache/staging"));
    const QString downloadsDir = tmp.filePath(QStringLiteral("cache/downloads"));
    Catalog catalog(QStringLiteral("test-download-1"));
    QString err;
    QVERIFY2(catalog.open(appData + QStringLiteral("/catalog.sqlite"), &err), qPrintable(err));
    CoverManager covers(appData);
    ImportService svc(&catalog, &covers, booksDir, stagingDir);
    DownloadManager dm(&svc, &covers, stagingDir, downloadsDir);

    const QUrl url(QStringLiteral("http://127.0.0.1:%1/good.zip").arg(port));
    QSignalSpy completedSpy(&dm, &DownloadManager::completed);
    QSignalSpy bookSpy(&dm, &DownloadManager::bookImportFinished);
    const QString id = dm.startDownload(url, QStringLiteral("../../evil.zip"), DownloadPurpose::Book);
    QVERIFY(!id.isEmpty());
    auto jobOpt = dm.job(id);
    QVERIFY(jobOpt.has_value());
    QCOMPARE(jobOpt->safeName, QStringLiteral("evil.zip"));
    QVERIFY(jobOpt->stagingPath.startsWith(stagingDir));
    QVERIFY(!jobOpt->stagingPath.contains(QStringLiteral("..")));

    QTRY_VERIFY_WITH_TIMEOUT(completedSpy.count() >= 1, 5000);
    jobOpt = dm.job(id);
    QVERIFY(jobOpt.has_value());
    QCOMPARE(jobOpt->state, DownloadState::Completed);
    QVERIFY(!jobOpt->bookId.isEmpty());
    QCOMPARE(bookSpy.count(), 1);
    QCOMPARE(bookSpy.at(0).at(1).toBool(), true);
    QCOMPARE(catalog.allBooks().size(), 1);
    QCOMPARE(catalog.allBooks().at(0).title, QStringLiteral("Gedownload Boek"));
    QVERIFY(QFileInfo::exists(catalog.allBooks().at(0).libraryPath + QStringLiteral("/ncc.html")));
    QVERIFY(!QDir(jobOpt->stagingDir).exists());
    QVERIFY(!QFileInfo::exists(downloadsDir + QStringLiteral("/evil.zip")));
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

    // Following a redirect in the same session also imports (deduplicated here because same content).
    const int completedBefore = completedSpy.count();
    const QString id2 = dm.startDownload(QUrl(QStringLiteral("http://127.0.0.1:%1/redirect").arg(port)),
                                         QStringLiteral("book.zip"), DownloadPurpose::Book);
    QVERIFY(!id2.isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(completedSpy.count() > completedBefore, 5000);
    auto job2 = dm.job(id2);
    QCOMPARE(job2->state, DownloadState::Completed);
    QVERIFY(job2->message.contains(QStringLiteral("al in de bibliotheek"), Qt::CaseInsensitive) ||
            job2->message.contains(QStringLiteral("geïmporteerd"), Qt::CaseInsensitive));
    QCOMPARE(catalog.allBooks().size(), 1);
    QVERIFY(server.requests.contains(QStringLiteral("/redirect")));
    QVERIFY(server.requests.contains(QStringLiteral("/good.zip")));
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
}

void TestBrowser::httpDownloadContentSniffingAndErrors()
{
    QTemporaryDir tmp;
    SyntheticBookOptions opts;
    opts.title = QStringLiteral("Als PNG verpakt");
    opts.type = DtbType::AudioOnly;
    const QString src = tmp.filePath(QStringLiteral("src/book"));
    writeSyntheticBook(src, opts);
    const QString zipPath = tmp.filePath(QStringLiteral("actuallyzip.png"));
    QVERIFY(writeZip(zipPath, collectZipEntries(src)));
    QFile zf(zipPath);
    QVERIFY(zf.open(QIODevice::ReadOnly));
    const QByteArray zipBytes = zf.readAll();

    // An EPUB zip (valid ZIP container, not DAISY) and plain text.
    QTemporaryDir epubTmp;
    const QString epubPath = epubTmp.filePath(QStringLiteral("book.epub"));
    QVERIFY(writeZip(epubPath, {
        {QStringLiteral("mimetype"), QByteArray("application/epub+zip")},
        {QStringLiteral("META-INF/container.xml"), QByteArray("<container/>")},
    }));
    QFile ef(epubPath);
    QVERIFY(ef.open(QIODevice::ReadOnly));
    const QByteArray epubBytes = ef.readAll();

    LocalHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    const quint16 port = server.serverPort();
    server.routes.insert(QStringLiteral("/actuallyzip.png"),
                         {200, QByteArray("image/png"), zipBytes, QByteArray()});
    server.routes.insert(QStringLiteral("/book.epub"),
                         {200, QByteArray("application/epub+zip"), epubBytes, QByteArray()});
    server.routes.insert(QStringLiteral("/notes.txt"),
                         {200, QByteArray("text/plain"), QByteArray("hello notes"), QByteArray()});

    const QString appData = tmp.filePath(QStringLiteral("appdata"));
    const QString booksDir = tmp.filePath(QStringLiteral("library/books"));
    const QString stagingDir = tmp.filePath(QStringLiteral("cache/staging"));
    const QString downloadsDir = tmp.filePath(QStringLiteral("cache/downloads"));
    Catalog catalog(QStringLiteral("test-download-2"));
    QString err;
    QVERIFY(catalog.open(appData + QStringLiteral("/catalog.sqlite"), &err));
    CoverManager covers(appData);
    ImportService svc(&catalog, &covers, booksDir, stagingDir);
    DownloadManager dm(&svc, &covers, stagingDir, downloadsDir);
    QSignalSpy completed(&dm, &DownloadManager::completed);

    auto waitJob = [&](const QString &id) {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 5000) {
            const auto j = dm.job(id);
            if (j && j->state != DownloadState::Active)
                return *j;
            QTest::qWait(5);
            QCoreApplication::processEvents();
        }
        return dm.job(id).value_or(DownloadJob{});
    };

    // Valid DAISY ZIP served with .png name and generic content type: content decides.
    const QString id = dm.startDownload(QUrl(QStringLiteral("http://127.0.0.1:%1/actuallyzip.png").arg(port)),
                                        QStringLiteral("cover.png"), DownloadPurpose::Book);
    const DownloadJob j = waitJob(id);
    QCOMPARE(j.state, DownloadState::Completed);
    QVERIFY(!j.bookId.isEmpty());
    QCOMPARE(catalog.allBooks().size(), 1);
    QCOMPARE(catalog.allBooks().at(0).title, QStringLiteral("Als PNG verpakt"));

    // EPUB is a valid ZIP but not a usable DAISY 2.02 package; kept as ordinary file with message.
    const QString epubId = dm.startDownload(QUrl(QStringLiteral("http://127.0.0.1:%1/book.epub").arg(port)),
                                            QStringLiteral("../../download.epub"), DownloadPurpose::Book);
    const DownloadJob ej = waitJob(epubId);
    QCOMPARE(ej.state, DownloadState::Failed);
    QVERIFY(ej.message.contains(QStringLiteral("Geen bruikbaar DAISY 2.02-bestand")) ||
            ej.message.contains(QStringLiteral("EPUB")));
    QVERIFY(!ej.savedPath.isEmpty());
    QVERIFY(QFileInfo::exists(ej.savedPath));
    QVERIFY(ej.savedPath.startsWith(downloadsDir));
    QVERIFY(!ej.savedPath.contains(QStringLiteral("..")));
    QVERIFY(!QDir(ej.stagingDir).exists());
    QCOMPARE(catalog.allBooks().size(), 1);

    // Plain text file: not silently imported; a clear message and kept file.
    const QString txtId = dm.startDownload(QUrl(QStringLiteral("http://127.0.0.1:%1/notes.txt").arg(port)),
                                           QStringLiteral("../../notes.txt"), DownloadPurpose::Book);
    const DownloadJob tj = waitJob(txtId);
    QCOMPARE(tj.state, DownloadState::Failed);
    QVERIFY(tj.message.contains(QStringLiteral("Geen bruikbaar DAISY 2.02-bestand")));
    QVERIFY(QFileInfo::exists(tj.savedPath));
    QVERIFY(tj.savedPath.endsWith(QStringLiteral(".txt")));
    QCOMPARE(catalog.allBooks().size(), 1);

    // 404 produces a failed job and cleans staging.
    const QString missId = dm.startDownload(QUrl(QStringLiteral("http://127.0.0.1:%1/missing.zip").arg(port)),
                                            QStringLiteral("missing.zip"), DownloadPurpose::Book);
    const DownloadJob mj = waitJob(missId);
    QCOMPARE(mj.state, DownloadState::Failed);
    QVERIFY(!mj.error.isEmpty());
    QVERIFY(!QDir(mj.stagingDir).exists());
    QVERIFY(QDir(stagingDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
    QVERIFY(completed.count() >= 4);

    // Non-http schemes are refused.
    QVERIFY(dm.startDownload(QUrl(QStringLiteral("file:///etc/passwd")), QStringLiteral("x"), DownloadPurpose::Book).isEmpty());
    QVERIFY(dm.startDownload(QUrl(QStringLiteral("ftp://example.org/x")), QStringLiteral("x"), DownloadPurpose::Book).isEmpty());
}

void TestBrowser::httpDownloadCoverFlow()
{
    QTemporaryDir tmp;
    const QByteArray png = makePngBytes(150, 100, 4);
    LocalHttpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    const quint16 port = server.serverPort();
    server.routes.insert(QStringLiteral("/cover.png"),
                         {200, QByteArray("image/png"), png, QByteArray()});
    server.routes.insert(QStringLiteral("/cover.bin"),
                         {200, QByteArray("application/octet-stream"), png, QByteArray()});
    server.routes.insert(QStringLiteral("/cover.txt"),
                         {200, QByteArray("text/plain"), QByteArray("not an image"), QByteArray()});
    server.routes.insert(QStringLiteral("/badaudio.mp3"),
                         {200, QByteArray("audio/mpeg"), QByteArray("garbage"), QByteArray()});

    const QString appData = tmp.filePath(QStringLiteral("appdata"));
    const QString booksDir = tmp.filePath(QStringLiteral("library/books"));
    const QString stagingDir = tmp.filePath(QStringLiteral("cache/staging"));
    const QString downloadsDir = tmp.filePath(QStringLiteral("cache/downloads"));
    Catalog catalog(QStringLiteral("test-download-cover"));
    QString err;
    QVERIFY(catalog.open(appData + QStringLiteral("/catalog.sqlite"), &err));
    CoverManager covers(appData);
    ImportService svc(&catalog, &covers, booksDir, stagingDir);
    DownloadManager dm(&svc, &covers, stagingDir, downloadsDir);
    QSignalSpy coverSpy(&dm, &DownloadManager::coverReady);
    QSignalSpy bookSpy(&dm, &DownloadManager::bookImportFinished);

    auto waitJob = [&](const QString &id) {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 5000) {
            const auto j = dm.job(id);
            if (j && j->state != DownloadState::Active)
                return *j;
            QTest::qWait(5);
            QCoreApplication::processEvents();
        }
        return dm.job(id).value_or(DownloadJob{});
    };

    const QString id = dm.startDownload(QUrl(QStringLiteral("http://127.0.0.1:%1/cover.png").arg(port)),
                                        QStringLiteral("omslag.png"), DownloadPurpose::Cover);
    const DownloadJob j = waitJob(id);
    QCOMPARE(j.state, DownloadState::Completed);
    QVERIFY(QFileInfo::exists(j.stagingPath));
    QCOMPARE(coverSpy.count(), 1);
    QCOMPARE(coverSpy.at(0).at(0).toString(), id);
    QVERIFY(bookSpy.isEmpty()); // cover downloads are never imported as books
    QVERIFY(catalog.allBooks().isEmpty());
    QImage img;
    QVERIFY(CoverManager::loadValidatedImage(j.stagingPath, &img, &err));
    QCOMPARE(img.size(), QSize(150, 100));
    // The staged file remains until preview is saved/cancelled, then cleanup removes it.
    dm.cleanupJobFiles(id);
    QVERIFY(!QDir(j.stagingDir).exists());

    // Image with misleading extension/content type still accepted for cover purpose by content.
    const QString binId = dm.startDownload(QUrl(QStringLiteral("http://127.0.0.1:%1/cover.bin").arg(port)),
                                           QStringLiteral("bla.zip"), DownloadPurpose::Cover);
    const DownloadJob bj = waitJob(binId);
    QCOMPARE(bj.state, DownloadState::Completed);
    QCOMPARE(coverSpy.count(), 2);
    QVERIFY(catalog.allBooks().isEmpty());
    dm.cleanupJobFiles(binId);

    // Non-image fails with a clear message and is not kept in staging.
    const QString txtId = dm.startDownload(QUrl(QStringLiteral("http://127.0.0.1:%1/cover.txt").arg(port)),
                                           QStringLiteral("omslag.png"), DownloadPurpose::Cover);
    const DownloadJob tj = waitJob(txtId);
    QCOMPARE(tj.state, DownloadState::Failed);
    QVERIFY(tj.message.contains(QStringLiteral("Geen geldige afbeelding")) ||
            tj.error.contains(QStringLiteral("Geen geldige afbeelding")));
    QVERIFY(!QDir(tj.stagingDir).exists());

    // Audio offered as cover is rejected (only JPEG/PNG/WebP images).
    const QString audId = dm.startDownload(QUrl(QStringLiteral("http://127.0.0.1:%1/badaudio.mp3").arg(port)),
                                           QStringLiteral("cover.png"), DownloadPurpose::Cover);
    const DownloadJob aj = waitJob(audId);
    QCOMPARE(aj.state, DownloadState::Failed);
    QVERIFY(!QDir(aj.stagingDir).exists());
    QVERIFY(catalog.allBooks().isEmpty());
}

void TestBrowser::httpDownloadRedirectAndCancel()
{
    // Redirect test is covered in httpDownloadBookImport; here we test cancellation
    // of an active reserved (WebEngine-style) download and oversized progress.
    QTemporaryDir tmp;
    const QString appData = tmp.filePath(QStringLiteral("appdata"));
    const QString stagingDir = tmp.filePath(QStringLiteral("cache/staging"));
    const QString downloadsDir = tmp.filePath(QStringLiteral("cache/downloads"));
    CoverManager covers(appData);
    DownloadManager dm(nullptr, &covers, stagingDir, downloadsDir);
    QSignalSpy cancelSpy(&dm, &DownloadManager::cancelRequested);

    const QString id = dm.registerStagingDownload(QStringLiteral("../../evil.png"), DownloadPurpose::Cover,
                                                  QUrl(QStringLiteral("https://example.org/x.png")));
    auto job = dm.job(id);
    QVERIFY(job.has_value());
    QCOMPARE(job->safeName, QStringLiteral("evil.png"));
    QVERIFY(job->stagingPath.startsWith(stagingDir));
    QDir().mkpath(job->stagingDir);
    writeFile(job->stagingPath, makePngBytes(10, 10, 0));
    dm.updateProgress(id, 100, 100);
    dm.cancelDownload(id);
    QCOMPARE(dm.job(id)->state, DownloadState::Cancelled);
    QVERIFY(!QDir(job->stagingDir).exists());
    QVERIFY(cancelSpy.count() >= 1);

    // Oversized cover download is aborted via progress and cleaned up.
    const QString bigId = dm.registerStagingDownload(QStringLiteral("huge.png"), DownloadPurpose::Cover);
    const auto bj = dm.job(bigId);
    QDir().mkpath(bj->stagingDir);
    writeFile(bj->stagingPath, "x");
    QSignalSpy completedSpy(&dm, &DownloadManager::completed);
    dm.updateProgress(bigId, DownloadManager::maxDownloadBytes(DownloadPurpose::Cover) + 1,
                      DownloadManager::maxDownloadBytes(DownloadPurpose::Cover) + 100);
    QCOMPARE(dm.job(bigId)->state, DownloadState::Failed);
    QVERIFY(dm.job(bigId)->message.contains(QStringLiteral("te groot")));
    QVERIFY(!QDir(bj->stagingDir).exists());
    QCOMPARE(completedSpy.count(), 1);
}

void TestBrowser::webEngineStagingIntegration()
{
    // Simulates the BrowserView adapter: reserve staging, WebEngine writes the file,
    // progress updates flow into DownloadManager, then finishDownload triggers import/cover.
    QTemporaryDir tmp;
    SyntheticBookOptions opts;
    opts.title = QStringLiteral("WebEngine Boek");
    opts.type = DtbType::AudioOnly;
    const QString src = tmp.filePath(QStringLiteral("src/book"));
    writeSyntheticBook(src, opts);
    const QString zipPath = tmp.filePath(QStringLiteral("book.zip"));
    QVERIFY(writeZip(zipPath, collectZipEntries(src)));
    QFile zf(zipPath);
    QVERIFY(zf.open(QIODevice::ReadOnly));
    const QByteArray zipBytes = zf.readAll();

    const QString appData = tmp.filePath(QStringLiteral("appdata"));
    const QString booksDir = tmp.filePath(QStringLiteral("library/books"));
    const QString stagingDir = tmp.filePath(QStringLiteral("cache/staging"));
    const QString downloadsDir = tmp.filePath(QStringLiteral("cache/downloads"));
    Catalog catalog(QStringLiteral("test-we-adapter"));
    QString err;
    QVERIFY(catalog.open(appData + QStringLiteral("/catalog.sqlite"), &err));
    CoverManager covers(appData);
    ImportService svc(&catalog, &covers, booksDir, stagingDir);
    DownloadManager dm(&svc, &covers, stagingDir, downloadsDir);
    QSignalSpy coverSpy(&dm, &DownloadManager::coverReady);
    QSignalSpy bookSpy(&dm, &DownloadManager::bookImportFinished);

    // Cover download via reserved staging.
    const QString coverJobId = dm.registerStagingDownload(QStringLiteral("bron-afbeelding.png"),
                                                          DownloadPurpose::Cover,
                                                          QUrl(QStringLiteral("https://www.google.com/imgres?x=1")));
    auto cj = dm.job(coverJobId);
    QVERIFY(cj.has_value());
    QDir().mkpath(cj->stagingDir);
    writeFile(cj->stagingPath, makePngBytes(80, 80, 7));
    dm.updateProgress(coverJobId, 1000, 1000);
    dm.finishDownload(coverJobId, true);
    QCOMPARE(dm.job(coverJobId)->state, DownloadState::Completed);
    QCOMPARE(coverSpy.count(), 1);
    QVERIFY(QFileInfo::exists(dm.job(coverJobId)->stagingPath));
    QVERIFY(catalog.allBooks().isEmpty());
    dm.cleanupJobFiles(coverJobId);

    // Book download via reserved staging.
    const QString bookJobId = dm.registerStagingDownload(QStringLiteral("boek.zip"),
                                                         DownloadPurpose::Book);
    auto bj = dm.job(bookJobId);
    QDir().mkpath(bj->stagingDir);
    writeFile(bj->stagingPath, zipBytes);
    dm.updateProgress(bookJobId, zipBytes.size(), zipBytes.size());
    dm.finishDownload(bookJobId, true);
    QCOMPARE(dm.job(bookJobId)->state, DownloadState::Completed);
    QCOMPARE(bookSpy.count(), 1);
    QCOMPARE(bookSpy.at(0).at(1).toBool(), true);
    QCOMPARE(catalog.allBooks().size(), 1);
    QCOMPARE(catalog.allBooks().at(0).title, QStringLiteral("WebEngine Boek"));
    QVERIFY(!QDir(bj->stagingDir).exists());
    // Repeated finishDownload on a terminal job is ignored.
    dm.finishDownload(bookJobId, true);
    QCOMPARE(bookSpy.count(), 1);
    QCOMPARE(catalog.allBooks().size(), 1);

    // Failed WebEngine download cleans up.
    const QString failId = dm.registerStagingDownload(QStringLiteral("stuk.zip"), DownloadPurpose::Book);
    const auto fj = dm.job(failId);
    QDir().mkpath(fj->stagingDir);
    writeFile(fj->stagingPath, "partial");
    dm.finishDownload(failId, false, QStringLiteral("verbinding verbroken"));
    QCOMPARE(dm.job(failId)->state, DownloadState::Failed);
    QVERIFY(dm.job(failId)->message.contains(QStringLiteral("verbinding verbroken")));
    QVERIFY(!QDir(fj->stagingDir).exists());
}


void TestBrowser::staleStagingCleanup()
{
    QTemporaryDir tmp;
    const QString appData = tmp.filePath(QStringLiteral("appdata"));
    const QString stagingDir = tmp.filePath(QStringLiteral("cache/staging"));
    const QString downloadsDir = tmp.filePath(QStringLiteral("cache/downloads"));
    writeFile(stagingDir + QStringLiteral("/downloads/stale-job/partial.bin"), "partial");
    writeFile(stagingDir + QStringLiteral("/downloads/stale-job/nested/more.bin"), "partial");
    CoverManager covers(appData);
    {
        DownloadManager dm(nullptr, &covers, stagingDir, downloadsDir);
        QVERIFY(!QDir(stagingDir + QStringLiteral("/downloads/stale-job")).exists());
        // A reserved job's staging directory is cleaned when the manager is destroyed.
        const QString id = dm.registerStagingDownload(QStringLiteral("omslag.png"), DownloadPurpose::Cover);
        const auto job = dm.job(id);
        writeFile(job->stagingPath, makePngBytes(20, 20, 0));
        dm.updateProgress(id, 100, 100);
        dm.finishDownload(id, true);
        QVERIFY(QDir(job->stagingDir).exists());
    }
    QVERIFY(!QDir(stagingDir + QStringLiteral("/downloads")).exists() ||
            QDir(stagingDir + QStringLiteral("/downloads")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
}

QTEST_MAIN(TestBrowser)
#include "test_browser.moc"
