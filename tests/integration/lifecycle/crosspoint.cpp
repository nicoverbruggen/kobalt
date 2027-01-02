#include "suite.h"
#include "fixture.h"
#include "reader_access.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "app/reader/settings/pages/kosync_page.h"
#include "reading/crosspoint.h"
#include "reading/highlight_session.h"
#include "reading/bookmark_session.h"
#include "support/column_pairs_book.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/controls/panel.h"
#include <QCheckBox>
#include <QLabel>
#include <QTcpServer>
#include <QTcpSocket>

using namespace lifecycle;

namespace {
using HandleRequest =
        std::function<void(const QByteArray &, const QByteArray &, QTcpSocket *, QJsonObject &)>;

void serve(QTcpServer &server, HandleRequest handle)
{
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&server, handle] {
        auto *socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [handle, socket] {
            const auto buffer = socket->peek(socket->bytesAvailable());
            const int pos = buffer.indexOf("\r\n\r\n");
            if (pos < 0)
                return;
            const auto header = buffer.left(pos).toLower();
            const auto body = buffer.mid(pos + 4);
            const auto length = QRegularExpression("content-length: (\\d+)")
                                        .match(QString::fromLatin1(header))
                                        .captured(1)
                                        .toInt();
            if (body.size() < length)
                return;
            socket->readAll();
            QJsonObject answer;
            handle(header, body, socket, answer);
            if (answer.isEmpty())
                return;
            const auto bytes = QJsonDocument(answer).toJson();
            socket->write(
                    "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                    + QByteArray::number(bytes.size()) + "\r\n\r\n" + bytes);
            socket->disconnectFromHost();
        });
    });
}

void serveHighlight(QTcpServer &server, int &pulls)
{
    serve(server,
          [&pulls](const QByteArray &header, const QByteArray &, QTcpSocket *,
                   QJsonObject &answer) {
              QJsonArray rows;
              if (header.contains("/clippings/"))
                  rows.append(QJsonObject{ { "id", "layout" },
                                           { "spine", 0 },
                                           { "text", "world" },
                                           { "created_at", 1700000000 },
                                           { "color", "green" },
                                           { "note", QJsonValue::Null },
                                           { "deleted", 0 },
                                           { "revision", 1 },
                                           { "start_offset", 7 },
                                           { "end_offset", 12 } });
              const auto doc = header.split(' ').at(1).split('?').first().split('/').last();
              answer = { { "sync_version", 2 },
                         { "document", QString::fromLatin1(doc) },
                         { "cursor", int(rows.size()) },
                         { "more", false },
                         { "items", rows } };
              ++pulls;
          });
}
} // namespace

void ReaderLifecycleTests::kosyncChapterBack()
{
    const auto paths = testPaths();
    QVERIFY(test::writeBook(paths.directory, "chapters.epub", test::linkBook()));
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://fixture.invalid" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "pb" },
                                 { "server_system", "crosspoint" },
                                 { "crosspoint_sync_v2", false },
                                 { "sync_on_open", false },
                                 { "automatic", true } }));
    auto http = std::make_shared<KosyncHttpState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [http](ReaderHostServices &services) {
        services.hardware.brand = ReaderBrand::PocketBook;
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(paths.directory + "/chapters.epub", nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 15000);
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    reader::ReaderTestAccess access(host.window());
    auto *session = host.session();
    QVERIFY(session->goToChapter(1));
    QTRY_VERIFY(!session->busy());
    access.sync().synchronize(true);
    QTRY_VERIFY(http->uploads == 1 && !access.sync().busy());
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    QCOMPARE(http->lastUploadPath, QString("/syncs/progress"));
    const auto middle = http->lastUpload;
    http->readBody = QJsonDocument(middle).toJson();

    // Request sync before the chapter jump has delivered its new frame.
    QVERIFY(session->goToChapter(0));
    access.sync().synchronize(true);
    QTRY_VERIFY(!session->busy() && !access.sync().busy());
    QCOMPARE(http->uploads, 2);
    QCOMPARE(http->lastUploadPath, QString("/api/v1/progress"));
    QCOMPARE(http->lastUpload.value("progress").toString(),
             kosync::uploadPosition(session->state().value("position").toString()));
    QVERIFY(http->lastUpload.value("percentage").toDouble()
            < middle.value("percentage").toDouble());
}

void ReaderLifecycleTests::kosyncPocketBookWake_data()
{
    QTest::addColumn<QString>("action");
    for (const auto *name : { "sleep-upload", "retry", "late-link", "sleep-again", "manual",
                              "remote", "offline", "suspended" })
        QTest::newRow(name) << QString::fromLatin1(name);
}

// Wake must reconcile the page and highlight even if Wi-Fi returns after the wake deadline.
void ReaderLifecycleTests::kosyncPocketBookWake()
{
    QFETCH(QString, action);
    const auto paths = testPaths();
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QVERIFY(test::writeBook(paths.directory, "wake.epub", test::lookupBook()));
    QVERIFY(storage::writeJson(
            paths.syncAccount(),
            { { "schema", 1 },
              { "server", QString("http://127.0.0.1:%1").arg(server.serverPort()) },
              { "username", "reader" },
              { "key", QString(32, 'a') },
              { "device_id", "pb" },
              { "always_show_sync_button", true },
              { "server_system", "crosspoint" },
              { "crosspoint_sync_v2", true },
              { "sync_on_open", false },
              { "automatic", true } }));
    QJsonArray uploaded;
    serve(server,
          [&](const QByteArray &header, const QByteArray &body, QTcpSocket *, QJsonObject &answer) {
              const auto doc = header.split(' ').at(1).split('?').first().split('/').last();
              if (header.startsWith("put ")) {
                  uploaded = QJsonDocument::fromJson(body).object().value("items").toArray();
                  answer = { { "accepted", uploaded.size() } };
              } else {
                  answer = { { "sync_version", 2 },
                             { "document", QString::fromLatin1(doc) },
                             { "cursor", 0 },
                             { "more", false },
                             { "items", QJsonArray{} } };
              }
          });
    auto http = std::make_shared<KosyncHttpState>();
    auto radio = std::make_shared<SyncNetworkState>();
    qint64 bootMs = 100000;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.hardware.brand = ReaderBrand::PocketBook;
        services.lifecycle.monotonicMilliseconds = [&] { return bootMs; };
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
        services.integrations.syncNetwork = [radio] {
            return std::make_unique<TestSyncNetwork>(radio);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(paths.directory + "/wake.epub", nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 15000);
    auto *reader = host.window();
    Canvas canvas(reader, nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    reader::ReaderTestAccess access(reader);
    const auto first = host.session()->state().value("position").toString();
    QVERIFY(host.session()->go(1));
    QTRY_VERIFY(!host.session()->busy());
    const QJsonObject clipping{ { "id", "wake" },      { "spine", 0 },
                                { "text", "world" },   { "created_at", 1700000000 },
                                { "color", "green" },  { "deleted", 0 },
                                { "start_offset", 7 }, { "end_offset", 12 } };
    auto rows = crosspoint::planClippings(paths.directory + "/wake.epub",
                                          host.session()->syncDigest(), {}, { clipping })
                        .incoming;
    QCOMPARE(rows.size(), 1);
    QVERIFY(access.marks()->applySync(access.marks()->generation(), rows));
    const auto position = host.session()->state().value("position").toString();
    QVERIFY(!position.isEmpty() && position != first);
    QStringList triggers;
    bool uploadedPosition = false, committedAnnotations = false;
    initializeDiagnostics(paths.directory + "/diagnostics", true);
    pauseDiagnostics(false);
    const auto restore = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (QThread::currentThread() != qApp->thread())
            return;
        const auto name = event.value("event").toString();
        if (name == "kosync-attempt")
            triggers.append(event.value("trigger").toString());
        if (name == "kosync-position-uploaded")
            uploadedPosition = true;
        if (name == "kosync-annotations-finished")
            committedAnnotations = event.value("committed").toBool();
    });
    reader->sleepReader();
    QCOMPARE(radio->requests, 1);
    QVERIFY(reader->pendingNetworkSync() && radio->completed && !radio->interactive);
    QCOMPARE(http->requests, 0);
    if (action == "sleep-upload") {
        radio->connected = true;
        std::exchange(radio->completed, {})(true);
        QTRY_VERIFY(!reader->pendingNetworkSync());
        QCOMPARE(triggers, QStringList({ "sleep" }));
        QCOMPARE(http->uploads, 1);
        QCOMPARE(http->lastUpload.value("progress").toString(), kosync::uploadPosition(position));
        QVERIFY(uploadedPosition && committedAnnotations);
        QCOMPARE(uploaded.size(), 1);
        QCOMPARE(radio->releases, 1);
        return;
    }
    std::exchange(radio->completed, {})(false);
    QVERIFY(!reader->pendingNetworkSync());
    QCOMPARE(radio->releases, 1);
    reader->wakeReader();
    QTRY_VERIFY(radio->completed);
    QVERIFY(!radio->interactive);
    QCOMPARE(triggers, QStringList({ "sleep", "wake" }));
    std::exchange(radio->completed, {})(false);
    auto *retry = reader->findChild<QTimer *>("kosyncWakeRetry");
    auto *recovery = reader->findChild<QTimer *>("kosyncWakeRecovery");
    QVERIFY(retry && retry->isActive() && recovery && !recovery->isActive());
    const auto fire = [](QTimer *timer) {
        timer->stop();
        QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
    };
    if (action != "retry" && action != "manual") {
        QVERIFY(runKosyncDeadline(reader, 10000));
        QVERIFY(!retry->isActive() && recovery->isActive() && !reader->pendingOpeningSync());
        if (action == "suspended") {
            // Advance the boot clock while Qt's timer still has five seconds left.
            bootMs += 8000;
            QTRY_COMPARE_WITH_TIMEOUT(recovery->interval(), 10000, 1000);
        } else {
            fire(recovery);
        }
        QCOMPARE(radio->requests, 2);
        QVERIFY(recovery->isActive());
        QCOMPARE(recovery->interval(), 10000);
        if (action == "offline") {
            fire(recovery);
            QCOMPARE(recovery->interval(), 20000);
            fire(recovery);
            QVERIFY(!recovery->isActive());
            QCOMPARE(radio->requests, 2);
            QCOMPARE(http->requests, 0);
            return;
        }
        if (action == "remote") {
            http->readBody = QJsonDocument(QJsonObject{ { "progress", first },
                                                        { "device", "Other" },
                                                        { "device_id", "other" },
                                                        { "percentage", 0.1 },
                                                        { "timestamp", 2 } })
                                     .toJson();
        }
        if (action == "sleep-again") {
            reader->sleepReader();
            QVERIFY(!recovery->isActive());
            QCOMPARE(http->requests, 0);
            return;
        }
        radio->connected = true;
        if (action == "suspended") {
            bootMs += 12000;
            QTRY_VERIFY_WITH_TIMEOUT(!recovery->isActive(), 1000);
        } else {
            fire(recovery);
        }
        QCOMPARE(radio->requests, 2);
    } else {
        if (action == "manual") {
            auto *button = reader->findChild<QPushButton *>("readingMenuKosyncManual");
            auto *page = reader->findChild<QWidget *>("readingPage");
            QVERIFY(page && button);
            QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
            QTRY_VERIFY(button->isVisible());
            QVERIFY(click(canvas, button));
        } else
            fire(retry);
        QVERIFY(!retry->isActive() && radio->completed);
        QCOMPARE(radio->interactive, action == "manual");
        radio->connected = true;
        std::exchange(radio->completed, {})(true);
    }
    QTRY_VERIFY_WITH_TIMEOUT(!access.sync().busy(), 10000);
    if (action == "remote") {
        QTRY_VERIFY(panelVisible(reader, "kosyncChoice"));
        QCOMPARE(http->uploads, 0);
        QCOMPARE(host.session()->state().value("position").toString(), position);
    } else {
        QCOMPARE(http->uploads, 1);
        QCOMPARE(http->lastUpload.value("progress").toString(), kosync::uploadPosition(position));
    }
    QCOMPARE(uploadedPosition, action != "remote");
    QVERIFY(committedAnnotations);
    if (action == "late-link" || action == "remote" || action == "suspended")
        QCOMPARE(triggers.last(), QString("wake-recovery"));
    QCOMPARE(uploaded.size(), 1);
    QCOMPARE(uploaded.first().toObject().value("id").toString(), QString("wake"));
    QVERIFY(!recovery->isActive());
}

// Beta 12 saved credentials without a product label or an annotation preference.
void ReaderLifecycleTests::kosyncCrosspointUpgrade()
{
    auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://books.example" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "existing" },
                                 { "automatic", true } }));
    QVERIFY(test::writeBook(profile, "sample.epub", test::lookupBook()));
    auto http = std::make_shared<KosyncHttpState>();
    http->bookmarkProbe =
            R"({"document":"00000000000000000000000000000000","sync_version":2,"cursor":0,"items":[],"more":false})";

    // A background sync can borrow Wi-Fi just for the exchange.
    struct TemporaryWifi final : SyncNetwork
    {
        bool online = false;

        bool connected() const override { return online; }

        void prepare(bool, std::function<void(bool)> done) override
        {
            online = true;
            done(true);
        }

        void release() override { online = false; }

        void cancel() override { }
    };

    for (int attempt = 0; attempt < 2; ++attempt) {
        const int before = http->requests;
        ReaderFixture host(paths, testFonts, testPlaceholder);
        host.configureServices = [&](ReaderHostServices &services) {
            services.integrations.syncNetwork = [] { return std::make_unique<TemporaryWifi>(); };
            services.integrations.kosyncHttp = [http] {
                return std::make_unique<KosyncHttp>(http);
            };
        };
        CloseHost cleanup{ host };
        QSignalSpy opened(&host, &ReaderFixture::opened);
        host.open(profile + "/sample.epub", nativeSize);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        Canvas canvas(host.window(), nativeSize);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        reader::ReaderTestAccess access(host.window());
        QTRY_VERIFY(http->requests > before && !access.sync().busy());
        const auto cancel = [&] {
            return host.window()->findChild<QPushButton *>("kosyncAnnotationsCancel");
        };
        if (!attempt) {
            QTRY_VERIFY(cancel() && cancel()->isVisible());
            cancel()->click();
        } else {
            QVERIFY(!cancel());
        }
        kosync::Client saved(paths.syncAccount());
        QVERIFY(saved.canSyncAnnotations());
        QVERIFY(!saved.needsAnnotationOffer());
        QVERIFY(!saved.syncAnnotations());
    }
}

void ReaderLifecycleTests::kosyncCrosspointMatching_data()
{
    QTest::addColumn<QString>("sourceName");
    QTest::newRow("named EPUB") << QStringLiteral("Café.epub");
    QTest::newRow("MIME only") << QStringLiteral("");
}

// Switching to Binary must restore annotation sync even when Android supplied no name.
void ReaderLifecycleTests::kosyncCrosspointMatching()
{
    QFETCH(QString, sourceName);
    const auto paths = testPaths();
    int pulls = 0;
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QVERIFY(storage::writeJson(
            paths.syncAccount(),
            { { "schema", 1 },
              { "server", QString("http://127.0.0.1:%1").arg(server.serverPort()) },
              { "username", "reader" },
              { "key", QString(32, 'a') },
              { "device_id", "reader" },
              { "server_system", "crosspoint" },
              { "crosspoint_sync_v2", true },
              { "match_method", "filename" },
              { "automatic", false } }));
    QVERIFY(test::writeBook(profile, "import.epub", test::lookupBook()));
    auto http = std::make_shared<KosyncHttpState>();
    ReaderLifecycleController host(
            paths, testFonts, testPlaceholder,
            [http] {
                auto services = desktop::readerHostServices();
                services.integrations.kosyncHttp = [http] {
                    return std::make_unique<KosyncHttp>(http);
                };
                return services;
            },
            [](Qt::ScreenOrientation) {});
    const auto drain = qScopeGuard([&] {
        host.closeForShutdown();
        if (!QTest::qWaitFor([&] { return host.idle(); }, 10000))
            QTest::qFail("Reader did not drain", __FILE__, __LINE__);
    });
    host.setOpeningResources(
            [sourceName](OpenRequest &request) { request.syncFilename = sourceName; });
    host.open(profile + "/import.epub", nativeSize);
    QTRY_VERIFY_WITH_TIMEOUT(host.reading(), 30000);
    auto *reader = host.window();
    reader->show();
    QVERIFY(QTest::qWaitForWindowExposed(reader));
    reader::ReaderTestAccess access(reader);
    QTRY_VERIFY(!reader->automation().busy());
    QVERIFY(access.sync().syncClient()->filenameMatching());
    QVERIFY(access.sync().syncClient()->syncAnnotations());
    serveHighlight(server, pulls);
    const auto press = [reader](const char *name) {
        auto *button = reader->findChild<QAbstractButton *>(name);
        if (!button || !button->isVisible() || !button->isEnabled())
            return false;
        button->click();
        return true;
    };
    QTest::mouseClick(reader->findChild<QWidget *>("readingPage"), Qt::LeftButton);
    QVERIFY(press("readingMenuSettings"));
    QVERIFY(press("settingsKosync"));
    QVERIFY(press("kosyncDeviceOptions"));
    QVERIFY(press("kosyncMatching"));
    QVERIFY(press("kosyncBinary"));
    QVERIFY(!access.sync().syncClient()->filenameMatching());
    QVERIFY(press("kosyncBack"));
    QVERIFY(press("kosyncNow"));
    QTRY_VERIFY(http->requests && !access.sync().busy());
    QCOMPARE(pulls, 2);
    QCOMPARE(access.marks()->highlights().size(), 1);
}

// A manual override can point at a server that only speaks standard KOSync.
void ReaderLifecycleTests::kosyncCrosspointFallback()
{
    const auto paths = testPaths();
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto url = QString("http://127.0.0.1:%1").arg(server.serverPort());
    int calls = 0;
    serve(server,
          [&](const QByteArray &header, const QByteArray &, QTcpSocket *socket,
              QJsonObject &answer) {
              QVERIFY(header.startsWith("get /api/v1/clippings/"));
              ++calls;
              if (calls == 3) {
                  socket->write(
                          "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
                  socket->disconnectFromHost();
                  return;
              }
              answer = { { "sync_version", 1 } };
          });
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", url },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "test" },
                                 { "automatic", false },
                                 { "sync_on_open", false },
                                 { "server_type", "crosspoint" },
                                 { "server_system", "crosspoint" },
                                 { "crosspoint_sync_v2", true } }));
    QVERIFY(test::writeBook(profile, "sample.epub", test::lookupBook()));
    auto http = std::make_shared<KosyncHttpState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(profile + "/sample.epub", nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    reader::ReaderTestAccess access(host.window());
    auto *client = access.sync().syncClient();
    // Android queues progress separately. Neither an offline pause nor its
    // foreground retry confirms that the progress endpoint worked.
    QVERIFY(client->setMode(kosync::Mode::Automatic));
    int attempts = 0;
    const auto handoff = [&](const QJsonObject &) { return ++attempts > 1; };
    access.sync().deferOnPause(handoff);
    QCOMPARE(attempts, 1);
    QTRY_VERIFY(!access.sync().busy());
    QCOMPARE(calls, 1);
    // Retrying only the rejected progress job must not pull annotations twice.
    access.sync().deferOnPause(handoff);
    QCOMPARE(attempts, 2);
    QVERIFY(!access.sync().busy());
    QVERIFY(client->syncAnnotations());
    access.sync().returnFromPause();
    QTRY_VERIFY(!access.sync().busy());
    QCOMPARE(calls, 2);
    QVERIFY(client->syncAnnotations() && !client->fallbackPending());
    QVERIFY(client->setMode(kosync::Mode::Manual));
    auto *settings = openSettings(host, "settingsKosync");
    QVERIFY(settings && client->syncAnnotations());
    auto *sync = settings->findChild<QPushButton *>("kosyncNow");
    auto *type = settings->findChild<QPushButton *>("kosyncServerType");
    auto *option = settings->findChild<QCheckBox *>("kosyncAnnotations");
    QVERIFY(sync && type && option && option->isChecked());
    sync->click();
    QTRY_VERIFY(!access.sync().busy());
    QCOMPARE(calls, 3);
    QVERIFY(client->syncAnnotations() && !client->fallbackPending());
    sync->click();
    QTRY_VERIFY(host.window()->findChild<QPushButton *>("kosyncFallbackOk"));
    auto *warning = host.window()->findChild<QPushButton *>("kosyncFallbackOk");
    QVERIFY(warning->isVisible());
    QCOMPARE(calls, 4);
    QCOMPARE(http->uploads, 2);
    QVERIFY(client->lastSync().isValid());
    QVERIFY(!client->syncAnnotations() && option->isHidden()
            && !access.marks()->syncPolicy.syncColors);
    QVERIFY(kosync::Client(paths.syncAccount()).fallbackPending());
    warning->click();
    kosync::Client restored(paths.syncAccount());
    QVERIFY(!restored.fallbackPending() && restored.signedIn());
    QCOMPARE(restored.serverType(), kosync::ServerType::Standard);
    const auto requests = http->requests;
    sync->click();
    QTRY_VERIFY(!access.sync().busy());
    QVERIFY(http->requests > requests);
    QCOMPARE(calls, 4);
    const auto select = [&](const char *name) {
        type->click();
        auto *choice = host.window()->findChild<QAbstractButton *>(name);
        QVERIFY(choice && choice->isVisible());
        choice->click();
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncServerTypeDialog"));
    };
    select("kosyncTypeCrosspoint");
    QTRY_VERIFY(host.window()->findChild<QPushButton *>("kosyncAnnotationsCancel"));
    host.window()->findChild<QPushButton *>("kosyncAnnotationsCancel")->click();
    settings->findChild<QPushButton *>("kosyncDeviceOptions")->click();
    QVERIFY(!option->isHidden() && option->isEnabled() && !option->isChecked());
    QCOMPARE(kosync::Client(paths.syncAccount()).serverType(), kosync::ServerType::CrossPoint);
    select("kosyncTypeStandard");
    QVERIFY(!option->isHidden() && !option->isEnabled());
    select("kosyncTypeAuto");
    QCOMPARE(kosync::Client(paths.syncAccount()).serverType(), kosync::ServerType::Automatic);
}

// A local v2 endpoint exchanges two passages and the second sync makes no changes.
void ReaderLifecycleTests::kosyncCrosspointClippings()
{
    auto paths = testPaths();
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto port = qEnvironmentVariableIntValue("KOBALT_CROSSPOINT_TEST_PORT");
    const auto url = port ? QString("http://127.0.0.1:%1").arg(port)
                          : QString("http://127.0.0.1:%1/prefix").arg(server.serverPort());
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", url },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "mac" },
                                 { "server_system", "crosspoint" },
                                 { "crosspoint_annotations", true },
                                 { "automatic", false } }));
    const auto path = profile + "/sample.epub";
    // The offsets used below count the decoded text, including the characters
    // before Bonjour. The doctype must not split a text node at an entity.
    auto book = test::lookupBook();
    book["one.xhtml"]
            .prepend("<!DOCTYPE html SYSTEM 'xhtml11.dtd'>")
            .replace("Reader’s", "Reader&rsquo;s")
            .replace("café", "caf&eacute;");
    QVERIFY(test::writeBook(profile, "sample.epub", book));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    auto http = std::make_shared<KosyncHttpState>();
    host.configureServices = [&](ReaderHostServices &services) {
        if (!port)
            services.integrations.kosyncHttp = [http] {
                return std::make_unique<KosyncHttp>(http);
            };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(path, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    reader::ReaderTestAccess access(host.window());
    auto *marks = access.marks();
    QVERIFY(marks);
    const auto digest = host.session()->syncDigest();
    QCOMPARE(digest.size(), 32);
    QJsonObject clipping{ { "id", "first" },     { "spine", 0 },
                          { "text", "world" },   { "created_at", 1700000000 },
                          { "note", "My note" }, { "color", "green" },
                          { "start_offset", 7 }, { "end_offset", 12 },
                          { "deleted", 0 } };
    auto repeated = clipping;
    repeated["text"] = "Densemarker";
    QCOMPARE(crosspoint::planClippings(path, digest, {}, { repeated }).skipped, 1);
    auto unicode = clipping;
    unicode["text"] = "Bonjour";
    auto sample = crosspoint::planClippings(path, digest, {}, { unicode });
    QCOMPARE(sample.incoming.size(), 1);
    auto astral = sample.incoming.first();
    TextRange verified;
    bool located = false;
    host.session()->textRange(astral.start, astral.end, [&](TextRange range) {
        verified = range;
        located = true;
    });
    QTRY_VERIFY(located);
    QCOMPARE(verified.text, QString("Bonjour"));
    astral.id = "sample";
    const auto mapped = crosspoint::planClippings(path, digest, { astral }, {}).uploads;
    QCOMPARE(mapped.size(), 1);
    const auto prefix = QString::fromUtf8(
            "Hello, world! “Reader’s” don't café café naïve.A rainbow and cooperation.An extra\xc2\xadordinary word can wrap across lines.Astral A𐐀word. ");
    QCOMPARE(mapped.first().toObject()["start_offset"].toInt(), prefix.toUcs4().size());
    unicode["text"] = "café";
    const auto accented = crosspoint::planClippings(path, digest, {}, { unicode });
    QCOMPARE(accented.incoming.size(), 1);
    const auto &range = accented.incoming.first();
    QCOMPARE(range.start,
             QString("/body[1]/DocFragment[1]/body[1]/p[1]/text()[1].%1")
                     .arg(prefix.indexOf("café")));
    located = false;
    host.session()->textRange(range.start, range.end, [&](TextRange text) {
        verified = text;
        located = true;
    });
    QTRY_VERIFY(located);
    QCOMPARE(verified.text, QString("café"));
    astral.note = QString(2049, QChar(0x00e9));
    QCOMPARE(crosspoint::planClippings(path, digest, { astral }, {}).skipped, 1);
    auto local = crosspoint::planClippings(path, digest, {}, { clipping });
    QCOMPARE(local.incoming.size(), 1);
    auto row = local.incoming.first();
    QCOMPARE(row.start, QString("/body[1]/DocFragment[1]/body[1]/p[1]/text()[1].7"));
    row.id = "05a9ed7d-15fc-435c-b966-b0fb394b3392";
    {
        // The first create never arrived. The retry committed but lost its reply.
        auto mark = row;
        const auto first = crosspoint::planClippings(path, digest, { mark }, {});
        mark.note = "Retry";
        const auto retry = crosspoint::planClippings(path, digest, { mark }, {}, first.pending);
        QCOMPARE(retry.uploads.size(), 1);
        auto echo = retry.uploads.first().toObject();
        mark.note = "Later";
        const auto later =
                crosspoint::planClippings(path, digest, { mark }, { echo }, retry.pending);
        QCOMPARE(later.patches.size(), 1);
        QCOMPARE(later.patches.first().toObject().value("note").toString(), mark.note);

        // A lost reply must not acknowledge an incoming edit before local save.
        auto remoteNote = echo;
        remoteNote["note"] = "Another reader";
        auto recolored = mark;
        recolored.note = echo.value("note").toString();
        recolored.color = "pink";
        const auto colorPut =
                crosspoint::planClippings(path, digest, { recolored }, { remoteNote }, retry.state);
        QCOMPARE(colorPut.uploads.size(), 1);
        remoteNote["color"] = recolored.color;
        const auto resumed = crosspoint::planClippings(path, digest, { recolored }, { remoteNote },
                                                       colorPut.pending);
        QVERIFY(resumed.patches.isEmpty());
        QCOMPARE(resumed.local.first().note, QString("Another reader"));

        auto remoteColor = echo;
        remoteColor["color"] = "blue";
        const auto notePatch =
                crosspoint::planClippings(path, digest, { mark }, { remoteColor }, retry.state);
        QCOMPARE(notePatch.patches.size(), 1);
        remoteColor["note"] = mark.note;
        const auto pulled = crosspoint::planClippings(path, digest, { mark }, { remoteColor },
                                                      notePatch.pending);
        QVERIFY(pulled.uploads.isEmpty());
        QCOMPARE(pulled.local.first().color, QString("blue"));

        auto unplaced = recolored;
        unplaced.start = "invalid";
        const auto skippedRange =
                crosspoint::planClippings(path, digest, { unplaced }, { remoteNote }, retry.state);
        QCOMPARE(skippedRange.skipped, 1);
        QVERIFY(skippedRange.uploads.isEmpty());
        unplaced = skippedRange.local.first();
        QCOMPARE(unplaced.note, QString("Another reader"));
        unplaced.note = "After import";
        const auto edit = crosspoint::planClippings(path, digest, { unplaced }, { remoteNote },
                                                    skippedRange.state);
        QCOMPARE(edit.patches.size(), 1);
        QCOMPARE(edit.patches.first().toObject().value("note").toString(), unplaced.note);

        // A range PUT and a note PATCH both committed before suspension.
        auto moved = sample.incoming.first();
        moved.id = mark.id;
        moved.note = "Adjusted";
        moved.color = "pink";
        const auto adjusted =
                crosspoint::planClippings(path, digest, { moved }, { echo }, retry.state);
        QCOMPARE(adjusted.uploads.size(), 1);
        QCOMPARE(adjusted.patches.size(), 1);
        echo = adjusted.uploads.first().toObject();
        echo["note"] = moved.note;
        // A lost response to our own move must not block a later deletion.
        const auto erase = crosspoint::planClippings(path, digest, {}, { echo }, adjusted.pending);
        QCOMPARE(erase.conflicts, 0);
        QCOMPARE(erase.uploads.size(), 1);
        QCOMPARE(erase.uploads.first().toObject()["deleted"].toInt(), 1);
        moved.note = "Newer";
        moved.color = "yellow";
        const auto next =
                crosspoint::planClippings(path, digest, { moved }, { echo }, adjusted.pending);
        QVERIFY(next.incoming.isEmpty());
        QCOMPARE(next.patches.size(), 1);
        QCOMPARE(next.patches.first().toObject().value("note").toString(), moved.note);
        QCOMPARE(next.uploads.size(), 1);
        QCOMPARE(next.uploads.first().toObject().value("color").toString(), moved.color);
    }
    {
        // The note upload succeeded but its reply was lost. Clearing the note
        // restores its original value while a web edit creates a third version.
        auto mark = row;
        mark.note.clear();
        const auto initial = crosspoint::planClippings(path, digest, { mark }, {});
        mark.note = "Sent";
        const auto sent =
                crosspoint::planClippings(path, digest, { mark }, initial.uploads, initial.state);
        QCOMPARE(sent.patches.size(), 1);
        mark.note.clear();
        auto remote = initial.uploads.first().toObject();
        remote["note"] = "Web edit";
        const auto conflict =
                crosspoint::planClippings(path, digest, { mark }, { remote }, sent.pending);
        QCOMPARE(conflict.conflicts, 1);
        QVERIFY(conflict.local.first().note.isEmpty());
        QCOMPARE(conflict.reviews.first().remote, QString("Web edit"));
        QVERIFY(conflict.patches.isEmpty() && conflict.uploads.isEmpty());
        QCOMPARE(conflict.state, sent.pending);
        remote["note"] = "Sent";
        const auto echoed =
                crosspoint::planClippings(path, digest, { mark }, { remote }, sent.pending);
        QCOMPARE(echoed.conflicts, 0);
        QCOMPARE(echoed.patches.size(), 1);
        QVERIFY(echoed.patches.first().toObject()["note"].isNull());
    }
    {
        QVERIFY(crosspoint::supportsBook("file:///books/Title.KEPUB.EPUB"));
        QVERIFY(!crosspoint::supportsBook("managed-id"));
        QVERIFY(!crosspoint::supportsBook("file:///books/title.txt"));
        auto styled = row;
        styled.style = "dotted";
        styled.note = QString(2048, QChar(0xe9));
        auto imported = styled;
        imported.id = "cp:" + QString(64, 'b');
        const auto maximumId = crosspoint::planClippings(path, digest, { imported }, {});
        QCOMPARE(maximumId.uploads.size(), 1);
        QCOMPARE(maximumId.uploads.first().toObject()["id"].toString(), imported.id.mid(3));
        imported.id += 'b';
        QCOMPARE(crosspoint::planClippings(path, digest, { imported }, {}).skipped, 1);
        const auto initial = crosspoint::planClippings(path, digest, { styled }, {});
        QCOMPARE(initial.uploads.size(), 1);
        QCOMPARE(initial.local.first().style, styled.style);
        auto server = initial.uploads.first().toObject();
        QVERIFY(!server.contains("style"));
        auto moved = mapped.first().toObject();
        moved["id"] = server.value("id");
        moved["note"] = styled.note;
        const auto adjusted =
                crosspoint::planClippings(path, digest, { styled }, { moved }, initial.state);
        QCOMPARE(adjusted.incoming.size(), 1);
        QCOMPARE(adjusted.incoming.first().id, styled.id);
        QCOMPARE(adjusted.incoming.first().style, styled.style);
        auto other = styled;
        other.text = "world!";
        other.end = "/body[1]/DocFragment[1]/body[1]/p[1]/text()[1].13";
        const auto competing =
                crosspoint::planClippings(path, digest, { other }, { moved }, initial.state);
        QCOMPARE(competing.conflicts, 1);
        QVERIFY(competing.incoming.isEmpty() && competing.uploads.isEmpty());
        QCOMPARE(competing.local.first().text, other.text);
        QCOMPARE(competing.state, initial.state);
        const auto same = crosspoint::planClippings(path, digest, adjusted.incoming, { moved },
                                                    initial.state);
        QCOMPARE(same.conflicts, 0);
        QCOMPARE(same.state, adjusted.state);
        const auto erase = crosspoint::planClippings(path, digest, {}, { moved }, initial.state);
        QCOMPARE(erase.conflicts, 1);
        QVERIFY(erase.uploads.isEmpty());
        QCOMPARE(erase.state, initial.state);
        styled.note = "Local";
        server["note"] = "Remote";
        auto firstContact = crosspoint::planClippings(path, digest, { styled }, { server });
        QCOMPARE(firstContact.conflicts, 1);
        firstContact.reviews.first().choice = crosspoint::Review::Local;
        const auto attempt = crosspoint::planClippings(path, digest, { styled }, { server }, {},
                                                       firstContact.reviews.first());
        QCOMPARE(attempt.patches.size(), 1);
        auto acceptedRow = server;
        acceptedRow["note"] = styled.note;
        const auto retried = crosspoint::planClippings(path, digest, { styled }, { acceptedRow },
                                                       attempt.pending);
        QVERIFY(retried.patches.isEmpty() && retried.uploads.isEmpty());
        const auto afterFailure =
                crosspoint::planClippings(path, digest, {}, { server }, attempt.pending);
        QCOMPARE(afterFailure.conflicts, 1);
        QVERIFY(afterFailure.uploads.isEmpty());
        const auto conflict =
                crosspoint::planClippings(path, digest, { styled }, { server }, initial.state);
        QCOMPARE(conflict.conflicts, 1);
        QCOMPARE(conflict.local.first().note, styled.note);
        QVERIFY(conflict.patches.isEmpty() && conflict.uploads.isEmpty());
        const auto repeated =
                crosspoint::planClippings(path, digest, { styled }, { server }, conflict.state);
        QCOMPARE(repeated.conflicts, 1);
        auto choice = repeated.reviews.first();
        choice.choice = crosspoint::Review::Server;
        const auto accepted = crosspoint::planClippings(path, digest, { styled }, { server },
                                                        repeated.state, choice);
        QCOMPARE(accepted.local.first().note, QString("Remote"));
        QVERIFY(accepted.patches.isEmpty());
        choice.choice = crosspoint::Review::Local;
        const auto resolution = crosspoint::planClippings(path, digest, { styled }, { server },
                                                          repeated.state, choice);
        QCOMPARE(resolution.patches.size(), 1);
        QCOMPARE(resolution.patches.first().toObject()["note"].toString(), styled.note);
        const auto localDelete =
                crosspoint::planClippings(path, digest, {}, { server }, initial.state);
        QCOMPARE(localDelete.conflicts, 1);
        QVERIFY(localDelete.uploads.isEmpty());
        server["revision"] = 2;
        const auto staleRetry =
                crosspoint::planClippings(path, digest, { styled }, { server }, resolution.pending);
        QCOMPARE(staleRetry.conflicts, 1);
        QVERIFY(staleRetry.patches.isEmpty());
        QCOMPARE(crosspoint::planClippings(path, digest, { styled }, { server }, repeated.state,
                                           choice)
                         .conflicts,
                 1);
        server.remove("revision");
        const auto reverted = initial.uploads.first().toObject();
        auto outdated = crosspoint::planClippings(path, digest, { styled }, { reverted },
                                                  repeated.state, choice);
        QCOMPARE(outdated.conflicts, 1);
        QVERIFY(outdated.patches.isEmpty());
        outdated.reviews.first().choice = crosspoint::Review::Server;
        const auto kept = crosspoint::planClippings(path, digest, { styled }, { reverted },
                                                    repeated.state, outdated.reviews.first());
        QCOMPARE(kept.local.first().note, reverted["note"].toString());
        QVERIFY(kept.patches.isEmpty());
        server["note"] = "Another remote edit";
        QCOMPARE(crosspoint::planClippings(path, digest, { styled }, { server }, repeated.state,
                                           choice)
                         .conflicts,
                 1);
        server["deleted"] = 1;
        const auto removed =
                crosspoint::planClippings(path, digest, { styled }, { server }, initial.state);
        QCOMPARE(removed.conflicts, 1);
        QCOMPARE(removed.local.first().note, styled.note);
        styled.note = QString(2049, QChar(0xe9));
        const auto large =
                crosspoint::planClippings(path, digest, { styled }, { server }, initial.state);
        QCOMPARE(large.skipped, 1);
        QCOMPARE(large.local.first().note, styled.note);
    }
    row.style = "underline";
    QVERIFY(marks->applySync(marks->generation(), { row }));
    QTRY_VERIFY(!marks->saving() && marks->sync());
    clipping["id"] = "second";
    clipping["text"] = "rainbow";
    clipping["start_offset"] = QJsonValue::Null;
    clipping["end_offset"] = QJsonValue::Null;
    QJsonArray rows{ clipping }, pinRows;
    int writes = 0, reads = 0;
    bool loseReply = false, offline = false, holdPatch = false, stale = false;
    int failedPulls = 0, heldPulls = 0;
    bool holdPull = false;
    serve(server,
          [&](const QByteArray &header, const QByteArray &body, QTcpSocket *socket,
              QJsonObject &answer) {
              QVERIFY(header.contains("x-auth-user: reader"));
              QVERIFY(header.contains("x-auth-key: " + QByteArray(32, 'a')));
              const bool pins = header.contains("/prefix/api/v1/bookmarks/" + digest);
              QVERIFY(pins || header.contains("/prefix/api/v1/clippings/" + digest));
              if (offline) {
                  ++failedPulls;
                  socket->abort();
                  return;
              }
              if (header.startsWith("patch ")) {
                  QVERIFY(header.contains("/second "));
                  auto item = rows.first().toObject();
                  if (stale) {
                      QCOMPARE(QJsonDocument::fromJson(body).object().value("revision").toInt(), 2);
                      stale = false;
                      item["note"] = "Changed during upload";
                      item["revision"] = 3;
                      rows[0] = item;
                      socket->write(
                              "HTTP/1.1 409 Conflict\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
                      socket->disconnectFromHost();
                      return;
                  }
                  item["note"] = QJsonDocument::fromJson(body).object().value("note");
                  rows[0] = item;
                  if (!holdPatch)
                      answer = { { "updated", true } };
                  return;
              }
              if (pins) {
                  QVERIFY(header.startsWith("get "));
                  answer = { { "sync_version", 2 },
                             { "document", QString::fromLatin1(digest) },
                             { "cursor", int(pinRows.size()) },
                             { "more", false },
                             { "items", pinRows } };
              } else if (header.startsWith("get ")) {
                  const bool first = header.contains("?cursor=0&limit=8");
                  QVERIFY(first || header.contains("?cursor=1&limit=8"));
                  if (holdPull) {
                      ++heldPulls;
                      return;
                  }
                  ++reads;
                  const QJsonArray tombstone{ QJsonObject{ { "id", "deleted" },
                                                           { "deleted", 1 } } };
                  answer = { { "sync_version", 2 },
                             { "document", QString::fromLatin1(digest) },
                             { "cursor", first ? 1 : rows.size() + 1 },
                             { "more", first },
                             { "items", first ? tombstone : rows } };
              } else {
                  QVERIFY(header.startsWith("put "));
                  ++writes;
                  auto batch = QJsonDocument::fromJson(body).object()["items"].toArray();
                  QCOMPARE(batch.size(), 1);
                  auto item = batch.first().toObject();
                  const bool instant = item["id"].toString() == "instant";
                  if (!instant)
                      QCOMPARE(item["id"].toString(), QString("05a9ed7d15fc435cb966b0fb394b3392"));
                  if (item["deleted"].toInt()) {
                      rows[instant ? 2 : 1] = item;
                  } else {
                      QCOMPARE(item["note"].toString(), QString("My note"));
                      QCOMPARE(item["start_offset"].toInt(), 7);
                      QCOMPARE(item["end_offset"].toInt(), 12);
                      item["deleted"] = 0;
                      rows.append(item);
                  }
                  if (loseReply) {
                      socket->abort();
                      return;
                  }
                  answer = { { "accepted", 1 } };
              }
          });
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    auto *client = access.sync().syncClient();
    QVERIFY(client && !client->syncAnnotations());
    HighlightStore other(paths.annotations(), "file:///other.kepub.epub", QByteArray(64, '2'),
                         "Other", paths.database());
    HighlightStore excluded(paths.annotations(), "file:///other.txt", QByteArray(64, '3'), "Text",
                            paths.database());
    HighlightStore managed(paths.annotations(), "managed-id", QByteArray(64, '4'), "Managed",
                           paths.database());
    auto dotted = row;
    dotted.style = "dotted";
    for (auto *store : { &other, &excluded, &managed }) {
        QVERIFY(store->load());
        store->setHighlights({ dotted });
        QVERIFY(store->save());
    }
    auto *settings = openSettings(host, "settingsKosync");
    QVERIFY(settings);
    auto *sync = settings->findChild<QPushButton *>("kosyncNow");
    QVERIFY(sync);
    auto *option = settings->findChild<QCheckBox *>("kosyncAnnotations");
    QVERIFY(option && !option->isChecked());
    const auto confirmation = [&] {
        return dynamic_cast<ui::ChoiceModal *>(
                host.window()->findChild<QWidget *>("kosyncAnnotationsDialog"));
    };
    QTRY_VERIFY(confirmation());
    QVERIFY(sync->isEnabled());
    QCOMPARE(confirmation()->descriptionLabel()->text(), strings::get("crosspoint.confirm"));
    host.window()->findChild<QPushButton *>("kosyncAnnotationsCancel")->click();
    QVERIFY(!client->syncAnnotations());
    QVERIFY(!kosync::Client(paths.syncAccount()).needsAnnotationOffer());
    QCOMPARE(marks->highlights().first().style, QString("underline"));
    QTRY_VERIFY(!host.window()->findChild<QPushButton *>("kosyncAnnotationsCancel"));
    settings->findChild<QPushButton *>("kosyncDeviceOptions")->click();
    option->click();
    QTRY_VERIFY(host.window()->findChild<QPushButton *>("kosyncAnnotationsConfirm"));
    host.window()->findChild<QPushButton *>("kosyncAnnotationsConfirm")->click();
    QTRY_VERIFY(client->syncAnnotations());
    settings->findChild<QPushButton *>("kosyncBack")->click();
    QVERIFY(kosync::Client(paths.syncAccount()).syncAnnotations());
    QCOMPARE(marks->highlights().first().style, QString("underline"));
    for (auto *store : { &other, &excluded, &managed }) {
        QVERIFY(store->load());
        QCOMPARE(store->highlights().size(), 1);
        QCOMPARE(store->highlights().first().style, QString("dotted"));
        QCOMPARE(store->highlights().first().color, row.color);
    }
    const auto longNote = QString(2049, QChar(0xe9));
    QVERIFY(marks->setNote(row.id, longNote));
    QTRY_VERIFY(!marks->saving());
    Highlight savedNote;
    QVERIFY(marks->detail(row.id, &savedNote));
    QCOMPARE(savedNote.note, longNote);
    QVERIFY(marks->setNote(row.id, row.note));
    QTRY_VERIFY(!marks->saving());
    auto *status = settings->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    auto run = [&](const QString &expected = strings::get("crosspoint.success")) {
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening") && sync->isEnabled()
                    && !marks->saving());
        sync->click();
        QTRY_VERIFY_WITH_TIMEOUT(!access.sync().busy() && sync->isEnabled(), 15000);
        QCOMPARE(status->text(), expected);
    };
    kosync::detail::Transport web(*this, nullptr, nullptr);
    QJsonObject remoteItem;
    auto readServer = [&](bool bookmark) {
        bool finished = false;
        client->clippings(
                web, digest, 0, {},
                [&](int code, const QJsonObject &page, QString error) {
                    finished = true;
                    QCOMPARE(error, QString());
                    QCOMPARE(code, 200);
                    const auto items = page["items"].toArray();
                    QCOMPARE(items.size(), 1);
                    remoteItem = items.first().toObject();
                },
                bookmark);
        QTRY_VERIFY(finished);
    };
    auto *pins = access.pins();
    QVERIFY(pins);
    access.hideSync(true);
    QVERIFY(!marks->syncPolicy.syncColors && !pins->syncPolicy.syncBookmarks);
    access.hideSync(false);
    QVERIFY(marks->syncPolicy.syncColors && pins->syncPolicy.syncBookmarks);
    Bookmark pin{ row.start, "Intro", "world", QDateTime::currentDateTimeUtc(), "First", "star" };
    // After the page lookup times out, leave new bookmarks unpaired for the next sync.
    crosspoint::ClippingPlan unresolved;
    crosspoint::planBookmarks(unresolved, { pin }, {}, {});
    QCOMPARE(unresolved.bookmarks.size(), 1);
    QCOMPARE(unresolved.skipped, 1);
    QVERIFY(unresolved.bookmarkUploads.isEmpty() && unresolved.pending.isEmpty()
            && unresolved.state.isEmpty());
    crosspoint::ClippingPlan outgoing;
    crosspoint::planBookmarks(outgoing, unresolved.bookmarks, {}, { { pin.position, 0.75 } });
    QCOMPARE(outgoing.bookmarkUploads.size(), 1);
    auto live = outgoing.bookmarkUploads.first().toObject();
    QCOMPARE(live["percentage"].toDouble(), 0.75);
    crosspoint::ClippingPlan firstPage;
    crosspoint::planBookmarks(firstPage, { pin }, {}, { { pin.position, 0. } });
    QCOMPARE(firstPage.bookmarkUploads.size(), 1);
    QCOMPARE(firstPage.bookmarkUploads.first().toObject()["percentage"].toDouble(-1), 0.);
    {
        auto longPin = pin;
        longPin.name = QString(65, QChar(0xe9));
        crosspoint::ClippingPlan oversized;
        crosspoint::planBookmarks(oversized, { longPin }, { live }, {});
        QCOMPARE(oversized.skipped, 1);
        QCOMPARE(oversized.bookmarks.first().name, longPin.name);
        QVERIFY(oversized.bookmarkUploads.isEmpty());
    }
    {
        auto edited = pin;
        edited.name = "Second";
        auto renamed = live;
        renamed["name"] = "Server";
        auto duplicate = pin;
        duplicate.position = live.value("xpath").toString();
        crosspoint::ClippingPlan ambiguous;
        ambiguous.state = outgoing.state;
        crosspoint::planBookmarks(ambiguous, { edited, duplicate }, { renamed }, {});
        QCOMPARE(ambiguous.skipped, 2);
        QCOMPARE(ambiguous.bookmarks.size(), 2);
        QCOMPARE(ambiguous.bookmarks.first().name, edited.name);
        QCOMPARE(ambiguous.bookmarks.last().name, duplicate.name);
        QCOMPARE(ambiguous.state, outgoing.state);
        QVERIFY(ambiguous.bookmarkUploads.isEmpty() && ambiguous.reviews.isEmpty());
        crosspoint::ClippingPlan localDelete;
        localDelete.state = outgoing.state;
        crosspoint::planBookmarks(localDelete, {}, { renamed }, {});
        QCOMPARE(localDelete.conflicts, 1);
        QVERIFY(localDelete.bookmarkUploads.isEmpty());
        for (const auto &state : { QJsonObject{}, outgoing.state }) {
            crosspoint::ClippingPlan conflict;
            conflict.state = state;
            crosspoint::planBookmarks(conflict, { edited }, { renamed }, {});
            QCOMPARE(conflict.conflicts, 1);
            QVERIFY(conflict.bookmarkUploads.isEmpty());
            QCOMPARE(conflict.bookmarks.first().name, edited.name);
            auto choice = conflict.reviews.first();
            choice.choice = crosspoint::Review::Server;
            crosspoint::ClippingPlan resolved;
            resolved.state = state;
            crosspoint::planBookmarks(resolved, { edited }, { renamed }, {}, choice);
            QCOMPARE(resolved.bookmarks.first().name, QString("Server"));
            QCOMPARE(resolved.bookmarks.first().icon, edited.icon);
            QVERIFY(resolved.bookmarkUploads.isEmpty());
            if (!state.isEmpty()) {
                crosspoint::ClippingPlan reverted;
                reverted.state = state;
                crosspoint::planBookmarks(reverted, { edited }, { live }, {}, choice);
                QCOMPARE(reverted.conflicts, 1);
                QVERIFY(reverted.bookmarkUploads.isEmpty());
            }
            choice.choice = crosspoint::Review::Local;
            crosspoint::ClippingPlan mine;
            mine.state = state;
            crosspoint::planBookmarks(mine, { edited }, { renamed }, {}, choice);
            QCOMPARE(mine.bookmarkUploads.size(), 1);
            crosspoint::ClippingPlan retry;
            retry.state = mine.pending;
            crosspoint::planBookmarks(retry, { edited }, { renamed }, {});
            QCOMPARE(retry.conflicts, 1);
            QVERIFY(retry.bookmarkUploads.isEmpty());
            crosspoint::ClippingPlan afterFailure;
            afterFailure.state = mine.pending;
            crosspoint::planBookmarks(afterFailure, {}, { renamed }, {});
            QCOMPARE(afterFailure.conflicts, 1);
            QVERIFY(afterFailure.bookmarkUploads.isEmpty());

            auto deleted = renamed;
            deleted["deleted"] = 1;
            auto newer = edited;
            newer.name = "Renamed offline";
            crosspoint::ClippingPlan remoteDelete;
            remoteDelete.state = mine.pending;
            crosspoint::planBookmarks(remoteDelete, { newer }, { deleted }, {});
            QCOMPARE(remoteDelete.conflicts, 1);
            QCOMPARE(remoteDelete.bookmarks.size(), 1);
            QCOMPARE(remoteDelete.bookmarks.first().name, newer.name);
            QCOMPARE(remoteDelete.bookmarks.first().icon, newer.icon);
            QCOMPARE(remoteDelete.state, mine.pending);
            QVERIFY(remoteDelete.bookmarkUploads.isEmpty());
        }
        crosspoint::ClippingPlan rename;
        rename.state = outgoing.pending;
        crosspoint::planBookmarks(rename, { edited }, { live }, {});
        QCOMPARE(rename.bookmarkUploads.size(), 1);
        // A local revert after a lost reply must survive an unrelated server rename.
        crosspoint::ClippingPlan reverted;
        reverted.state = rename.pending;
        crosspoint::planBookmarks(reverted, { pin }, { renamed }, {});
        QCOMPARE(reverted.conflicts, 1);
        QCOMPARE(reverted.bookmarks.first().name, pin.name);
        QCOMPARE(reverted.reviews.first().remote, QString("Server"));
        QCOMPARE(reverted.state, rename.pending);
        QVERIFY(reverted.bookmarkUploads.isEmpty());
        edited.name = "Third";
        crosspoint::ClippingPlan later;
        later.state = rename.pending;
        crosspoint::planBookmarks(later, { edited }, rename.bookmarkUploads, {});
        QCOMPARE(later.bookmarkUploads.size(), 1);
        QCOMPARE(later.bookmarkUploads.first().toObject().value("name").toString(), edited.name);
    }
    auto removed = live;
    removed["deleted"] = 1;
    crosspoint::ClippingPlan observed;
    crosspoint::planBookmarks(observed, {}, { removed }, {});
    crosspoint::planBookmarks(observed, {}, { live }, {});
    QCOMPARE(observed.bookmarks.size(), 1);
    QVERIFY(observed.bookmarkUploads.isEmpty());
    QVERIFY(!outgoing.bookmarkUploads.first().toObject().value("xpath").toString().isEmpty());
    QCOMPARE(outgoing.bookmarkUploads.first().toObject().value("name").toString(), pin.name);
    if (port) {
        QVERIFY(pins->applySync({ pin }));
        QTRY_VERIFY(!pins->saving());
    }
    run();
    if (QTest::currentTestFailed())
        return;
    QCOMPARE(marks->highlights().size(), port ? 1 : 2);
    auto *reviewChanges = settings->findChild<QPushButton *>("crosspointReviewChanges");
    QVERIFY(reviewChanges && !reviewChanges->isVisible());
    const auto openReview = [&] {
        QVERIFY(!host.window()->findChild<QWidget *>("crosspointReview"));
        QVERIFY(reviewChanges->isVisible() && reviewChanges->isEnabled());
        reviewChanges->click();
        QTRY_VERIFY(host.window()->findChild<QWidget *>("crosspointReview"));
    };
    if (port) {
        QVERIFY(pins->setPin(pins->bookmarks().first().localId, "Edited", "star"));
        QVERIFY(marks->setNote(row.id, "Revised"));
        QVERIFY(client->setMode(kosync::Mode::Automatic));
        bool deferred = false;
        access.sync().deferOnPause([&](const QJsonObject &) {
            deferred = true;
            return true;
        });
        QVERIFY(deferred);
        access.sync().deferOnPause([](const QJsonObject &) {
            QTest::qFail("duplicate pause", __FILE__, __LINE__);
            return false;
        });
        QVERIFY(access.sync().busy());
        access.sync().returnFromPause();
        QTRY_VERIFY(!access.sync().busy());
        QVERIFY(status->text().isEmpty());
        readServer(false);
        QCOMPARE(remoteItem.value("note").toString(), QString("Revised"));
        QVERIFY(marks->updateAppearance(row.id, "pink", {}));
        run();
        readServer(false);
        QCOMPARE(remoteItem.value("note").toString(), QString("Revised"));
        QCOMPARE(remoteItem.value("color").toString(), QString("pink"));
        readServer(true);
        QCOMPARE(remoteItem.value("name").toString(), QString("Edited"));
        QVERIFY(!remoteItem.contains("icon"));
        QCOMPARE(pins->bookmarks().first().name, QString("Edited"));
        QCOMPARE(pins->bookmarks().first().icon, QString("star"));
        QVERIFY(marks->setNote(row.id, {}));
        run();
        readServer(false);
        QVERIFY(remoteItem.value("note").toString().isEmpty());
        const auto staleRevision = remoteItem.value("revision");
        bool updated = false;
        client->patchNote(web, digest, remoteItem.value("id").toString(),
                          { { "note", "Web edit" }, { "revision", remoteItem.value("revision") } },
                          [&](int code, QJsonObject, QString) { updated = code == 200; });
        QTRY_VERIFY(updated);
        int rejected = 0;
        client->patchNote(web, digest, remoteItem.value("id").toString(),
                          { { "note", "Stale edit" }, { "revision", staleRevision } },
                          [&](int code, QJsonObject, QString) { rejected = code; });
        QTRY_COMPARE(rejected, 409);
        run();
        Highlight received;
        QVERIFY(marks->detail(row.id, &received));
        QCOMPARE(received.note, QString("Web edit"));
        // Dismiss a live conflict and check both copies before choosing the local draft.
        readServer(false);
        QVERIFY(marks->setNote(row.id, "Offline draft"));
        updated = false;
        client->patchNote(
                web, digest, remoteItem.value("id").toString(),
                { { "note", "Later web edit" }, { "revision", remoteItem.value("revision") } },
                [&](int code, QJsonObject, QString) { updated = code == 200; });
        QTRY_VERIFY(updated);
        const auto warning =
                strings::get("crosspoint.partial").arg(strings::get("crosspoint.conflict_one"));
        QVERIFY(client->setMode(kosync::Mode::Manual));
        run(warning);
        openReview();
        auto *dialog = host.window()->findChild<QWidget *>("crosspointReview");
        QVERIFY(dialog && dialog->isVisible());
        auto *later = dialog->findChild<QPushButton *>("crosspointLater");
        QVERIFY(later && later->isVisible());
        later->click();
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("crosspointReview"));
        readServer(false);
        QCOMPARE(remoteItem.value("note").toString(), QString("Later web edit"));
        QVERIFY(marks->detail(row.id, &received));
        QCOMPARE(received.note, QString("Offline draft"));
        // Add a second conflict. Pick it first without resolving the note.
        readServer(true);
        QVERIFY(pins->setPin(pins->bookmarks().first().localId, "Offline name", "star"));
        remoteItem["name"] = "Web name";
        updated = false;
        client->clippings(
                web, digest, 0, { remoteItem },
                [&](int code, QJsonObject, QString) { updated = code == 200; }, true);
        QTRY_VERIFY(updated && !pins->saving());
        // The toolbar reports the conflict without interrupting the reader.
        settings->hide();
        auto *manual = host.window()->findChild<QPushButton *>("readingMenuKosyncManual");
        QVERIFY(manual && !manual->isHidden() && manual->isEnabled());
        manual->click();
        auto *confirm = host.window()->findChild<QPushButton *>("kosyncManualConfirm");
        QVERIFY(confirm && confirm->isVisible());
        confirm->click();
        QTRY_VERIFY(!access.sync().busy());
        auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
        QCOMPARE(page->notice, strings::get("crosspoint.review_notice"));
        // Binding the Sync page after the toolbar request must keep its conflicts.
        auto *panel =
                dynamic_cast<reader::KosyncPage *>(settings->findChild<QWidget *>("kosyncPage"));
        QVERIFY(panel);
        access.sync().attachPage(*panel);
        settings->show();
        QVERIFY(!host.window()->findChild<QWidget *>("crosspointReview"));
        QVERIFY(reviewChanges->isVisible());
        reviewChanges->click();
        auto *secondChange = host.window()->findChild<QPushButton *>("crosspointChange1");
        QVERIFY(secondChange && secondChange->isVisible());
        secondChange->click();
        auto *webName = host.window()->findChild<QPushButton *>("crosspointKeepServer");
        QVERIFY(webName && webName->isVisible());
        webName->click();
        QTRY_VERIFY(!access.sync().busy());
        QCOMPARE(pins->bookmarks().first().name, QString("Web name"));
        QCOMPARE(pins->bookmarks().first().icon, QString("star"));
        QVERIFY(marks->detail(row.id, &received));
        QCOMPARE(received.note, QString("Offline draft"));
        readServer(false);
        QCOMPARE(remoteItem.value("note").toString(), QString("Later web edit"));
        openReview();
        auto *mine = host.window()->findChild<QPushButton *>("crosspointKeepLocal");
        QVERIFY(mine && mine->isVisible());
        mine->click();
        QTRY_VERIFY(!access.sync().busy());
        readServer(false);
        QCOMPARE(remoteItem.value("note").toString(), received.note);
        QVERIFY(!reviewChanges->isVisible());
        // Move the highlight without changing its ID. The server must see
        // the new range and keep the note set through the web endpoint.
        auto adjusted = crosspoint::planClippings(path, digest, {}, { clipping }).incoming;
        QCOMPARE(adjusted.size(), 1);
        adjusted[0].id = row.id;
        adjusted[0].note = received.note;
        adjusted[0].color = received.color;
        QVERIFY(marks->applySync(marks->generation(), adjusted));
        run();
        readServer(false);
        QCOMPARE(remoteItem.value("text").toString(), QString("rainbow"));
        QCOMPARE(remoteItem.value("note").toString(), QString("Offline draft"));
    } else {
        // A missing or malformed field must not clear a paired note.
        const auto originalRow = rows.first().toObject();
        for (auto value : { QJsonValue(QJsonValue::Undefined), QJsonValue(42) }) {
            auto broken = originalRow;
            broken.insert("note", value);
            rows[0] = broken;
            run(strings::get("crosspoint.partial").arg(strings::get("kosync.invalid_response")));
            Highlight retained;
            QVERIFY(marks->detail("cp:second", &retained));
            QCOMPARE(retained.note, originalRow["note"].toString());
            QVERIFY(client->syncAnnotations());
        }
        rows[0] = originalRow;
        Highlight original;
        QVERIFY(marks->detail("cp:second", &original));
        const auto editGeneration = marks->generation();
        QObject editor;
        marks->setNoteEditor(&editor, original.id);
        auto changed = rows.first().toObject();
        changed["note"] = QStringLiteral("Changed elsewhere\n").repeated(55);
        changed["revision"] = 2;
        changed["color"] = "pink";
        rows[0] = changed;
        // A pull during typing must leave the exit save and the conflict baseline intact.
        run();
        Highlight untouched;
        QVERIFY(marks->detail(original.id, &untouched));
        QCOMPARE(untouched.note, original.note);
        QVERIFY(marks->setEditorNote(original, editGeneration, "Offline edit", false));
        marks->setNoteEditor(nullptr, {});
        run(strings::get("crosspoint.partial").arg(strings::get("crosspoint.conflict_one")));
        Highlight received;
        QVERIFY(marks->detail("cp:second", &received));
        QCOMPARE(received.note, QString("Offline edit"));
        QCOMPARE(rows.first().toObject().value("note"), changed.value("note"));
        openReview();
        auto *compare = host.window()->findChild<QPushButton *>("crosspointCompare");
        auto *mine = host.window()->findChild<QPushButton *>("crosspointKeepLocal");
        auto *serverCopy = host.window()->findChild<QPushButton *>("crosspointKeepServer");
        QVERIFY(compare && compare->isVisible() && mine && mine->isVisible() && serverCopy
                && serverCopy->isVisible());
        compare->click();
        auto *serverTab = host.window()->findChild<QPushButton *>("crosspointServerTab");
        QVERIFY(serverTab && serverTab->isChecked());
        auto *next = host.window()->findChild<QPushButton *>("crosspointReaderNext");
        auto *previous = host.window()->findChild<QPushButton *>("crosspointReaderPrevious");
        QVERIFY(next && next->isVisible() && next->isEnabled());
        QVERIFY(previous && !previous->isEnabled());
        next->click();
        QVERIFY(previous->isEnabled());
        QVERIFY(!mine->isVisible() && !serverCopy->isVisible());
        auto *closeReader = host.window()->findChild<QPushButton *>("crosspointReaderClose");
        QVERIFY(closeReader && closeReader->isVisible());
        closeReader->click();
        QVERIFY(mine->isVisible() && serverCopy->isVisible());
        // The server can change again between the confirmation pull and PATCH.
        stale = true;
        mine->click();
        QTRY_VERIFY(!access.sync().busy());
        QVERIFY(!stale && client->syncAnnotations());
        QCOMPARE(status->text(),
                 strings::get("crosspoint.partial").arg(strings::get("crosspoint.stale")));
        QVERIFY(marks->detail("cp:second", &received));
        QCOMPARE(received.note, QString("Offline edit"));
        run(strings::get("crosspoint.partial").arg(strings::get("crosspoint.conflict_one")));
        openReview();
        auto *keep = host.window()->findChild<QPushButton *>("crosspointKeepServer");
        QVERIFY(keep && keep->isVisible());
        keep->click();
        QTRY_VERIFY(!access.sync().busy());
        QVERIFY(marks->detail("cp:second", &received));
        QCOMPARE(received.note, QString("Changed during upload"));
        QCOMPARE(received.color, QString("pink"));
        // Suspend after the server commits the PATCH. The return pull
        // fails offline, then a later local edit must supersede our own PATCH.
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
        QVERIFY(client->setMode(kosync::Mode::Automatic));
        QVERIFY(marks->setNote("cp:second", "Sent before pause"));
        holdPatch = true;
        access.sync().deferOnPause([](const QJsonObject &) { return true; });
        QTRY_COMPARE(rows.first().toObject().value("note").toString(),
                     QString("Sent before pause"));
        offline = true;
        access.sync().returnFromPause();
        QTRY_VERIFY(failedPulls > 0 && !access.sync().busy());
        QVERIFY(marks->setNote("cp:second", "Newer offline edit"));
        offline = holdPatch = false;
        QVERIFY(client->setMode(kosync::Mode::Manual));
        run();
        QCOMPARE(rows.first().toObject().value("note").toString(), QString("Newer offline edit"));
        changed["deleted"] = 1;
        rows[0] = changed;
        run();
        QCOMPARE(marks->highlights().size(), 1);
    }
    if (port)
        QVERIFY(pins->remove(pins->bookmarks().first().localId));
    QVERIFY(marks->remove(row.id));
    if (!port) {
        // Lose the response after the server accepts the deletion.
        loseReply = true;
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening") && !marks->saving());
        sync->click();
        QTRY_VERIFY(writes >= 2 && !access.sync().busy() && sync->isEnabled());
        loseReply = false;
        QVERIFY(status->text() != strings::get("crosspoint.success"));
        host.window()->sleepReader();
        host.window()->wakeReader();
        QTRY_VERIFY(!host.session()->busy());
    } else {
        run();
    }
    run();
    QCOMPARE(marks->highlights().size(), 0);
    QVERIFY(pins->bookmarks().isEmpty());
    if (port) {
        readServer(false);
        QCOMPARE(remoteItem.value("deleted").toInt(), 1);
        readServer(true);
        QCOMPARE(remoteItem.value("deleted").toInt(), 1);
    } else {
        QCOMPARE(reads, 26); // The exchange during editing also pulls both lists.
        QCOMPARE(rows.at(1).toObject().value("deleted").toInt(), 1);
        // Delete during the import callback, before the first save can report success.
        clipping["id"] = "instant";
        rows.append(clipping);
        const auto original = marks->changed;
        bool deleted = false;
        marks->changed = [&] {
            if (original)
                original();
            if (!deleted && !marks->highlights().isEmpty()) {
                deleted = true;
                QVERIFY(marks->remove("cp:instant"));
            }
        };
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
        sync->click();
        QTRY_VERIFY(deleted);
        QTRY_VERIFY(!access.sync().busy() && sync->isEnabled() && !marks->saving());
        marks->changed = original;
        run();
        QCOMPARE(rows.last().toObject().value("deleted").toInt(), 1);
        QVERIFY(marks->highlights().isEmpty());

        // A server move and a new passage both overlap a saved word. Retrying
        // must neither upload the old range nor delete the unpaired passage.
        auto word = clipping, moved = clipping, extra = clipping;
        word["id"] = "word";
        word["text"] = "world";
        moved["id"] = "moved";
        extra["id"] = "extra";
        extra["text"] = "world!";
        rows = { word, moved };
        run();
        QCOMPARE(marks->highlights().size(), 2);
        moved["text"] = "Hello, world!";
        rows = { word, moved, extra };
        const auto beforeOverlap = writes;
        for (int attempt = 0; attempt < 2; ++attempt) {
            run(strings::get("crosspoint.partial").arg(strings::get("crosspoint.result").arg(2)));
            QCOMPARE(writes, beforeOverlap);
            QCOMPARE(marks->highlights().size(), 2);
            Highlight kept;
            QVERIFY(marks->detail("cp:moved", &kept));
            QCOMPARE(kept.text, QString("rainbow"));
        }
        word["deleted"] = 1;
        rows = { word, moved };
        run();
        Highlight accepted;
        QVERIFY(marks->detail("cp:moved", &accepted));
        QCOMPARE(accepted.text, moved["text"].toString());

        // Modify keeps the original name while open. Saving just the icon
        // leaves a remote rename for the next pull.
        live["deleted"] = 0;
        pinRows = { live };
        pin.icon = "map";
        QVERIFY(pins->applySync({ pin }));
        QTRY_VERIFY(!pins->saving());
        run();
        auto *list =
                dynamic_cast<BookmarkList *>(host.window()->findChild<QWidget *>("bookmarkList"));
        QVERIFY(list);
        BookmarkRow entry{ pin.position, pin.chapter, pin.excerpt, pin.created, 0 };
        entry.pinName = pin.name;
        entry.pinIcon = pin.icon;
        entry.localId = pins->bookmarks().first().localId;
        list->showBookmarks({ entry });
        auto *more = list->findChild<QPushButton *>("bookmarkMore0");
        QVERIFY(more);
        more->click();
        auto *modify = host.window()->findChild<QPushButton *>("bookmarkPin");
        QVERIFY(modify);
        modify->click();
        QCOMPARE(pins->editedPin(), entry.localId);
        live["name"] = "Renamed";
        pinRows = { live };
        run();
        QCOMPARE(pins->bookmarks().first().name, pin.name);
        auto *icon = host.window()->findChild<QPushButton *>("pinIcon_flag");
        auto *save = host.window()->findChild<QPushButton *>("pinSave");
        QVERIFY(icon && save && save->isVisible());
        icon->click();
        save->click();
        QTRY_VERIFY(pins->editedPin().isEmpty() && !pins->saving());
        list->hide();
        run();
        QCOMPARE(pins->bookmarks().first().name, QString("Renamed"));
        QCOMPARE(pins->bookmarks().first().icon, QString("flag"));

        const auto rejectProgress = [](const QJsonObject &) {
            QTest::qFail("pending progress queued", __FILE__, __LINE__);
            return false;
        };
        // A pending reading choice must not block an independent pause pull.
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
        http->readBody =
                R"({"progress":"/body/DocFragment[1]/body/p[1]/text()[1].7","percentage":0.7,"device":"Other","device_id":"remote","timestamp":1})";
        QVERIFY(client->setMode(kosync::Mode::Automatic));
        holdPull = true;
        sync->click();
        QTRY_COMPARE(heldPulls, 1);
        // Keep the choice deferred until the reader returns to the foreground.
        settings->findChild<QPushButton *>("kosyncDeviceOptions")->click();
        access.sync().deferOnPause(rejectProgress);
        QTRY_COMPARE(heldPulls, 2);
        holdPull = false;
        access.sync().returnFromPause();
        QTRY_COMPARE(status->text(), strings::get("kosync.pending"));
        auto skipped = clipping;
        skipped["id"] = "unplaced";
        skipped["text"] = "Absent from this book";
        rows.append(skipped);
        const auto before = reads;
        access.sync().deferOnPause(rejectProgress);
        QTRY_VERIFY(reads == before + 2 && !access.sync().busy());
        settings->hide();
        access.hideMenu();
        access.sync().returnFromPause();
        QVERIFY(!access.sync().busy());
        auto *choice = dynamic_cast<ui::ChoiceModal *>(
                host.window()->findChild<QWidget *>("kosyncChoice"));
        QVERIFY(choice);
        QVERIFY(choice->isVisible());
        QVERIFY(!choice->primaryButton()->isEnabled());
        access.sync().deferOnPause(rejectProgress);
        QVERIFY(access.sync().busy());
        access.sync().returnFromPause();
        QTRY_VERIFY(choice->primaryButton()->isEnabled());
        QTRY_VERIFY(!access.sync().busy());
        // Resolve the choice before a subsequent foreground retry finishes.
        access.sync().deferOnPause(rejectProgress);
        access.sync().returnFromPause();
        QVERIFY(access.sync().busy());
        const int uploads = http->uploads;
        choice->secondaryButton()->click();
        QTRY_COMPARE(http->uploads, uploads + 1);
        QTRY_VERIFY(!access.sync().busy());
        QCOMPARE(status->text(),
                 strings::get("crosspoint.partial").arg(strings::get("crosspoint.result_one")));
        settings->show();
    }
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    option->click();
    QVERIFY(!client->syncAnnotations());
    QVERIFY(!marks->syncPolicy.syncColors);
    option->click();
    QTRY_VERIFY(confirmation());
    QCOMPARE(confirmation()->descriptionLabel()->text(), strings::get("crosspoint.confirm"));
    confirmation()->secondaryButton()->click();
    QVERIFY(!client->syncAnnotations());
    if (!port)
        return;

    // A second device should pull only the new rows when it opens this book.
    QVERIFY(client->setSyncAnnotations(true));
    bool seeded = false;
    // The v2 API and the reader allow a 64-byte clipping ID.
    auto sampleRow = mapped.first().toObject();
    const QString remoteId(64, 'b');
    const auto sampleId = "cp:" + remoteId;
    sampleRow["id"] = remoteId;
    const QJsonObject layout{ { "start_page", 2 }, { "end_page", 3 },
                              { "pages", 20 },     { "start_word", 4 },
                              { "end_word", 6 },   { "words", 320 },
                              { "para", 7 },       { "layout_signature", 123456 } };
    for (auto it = layout.begin(); it != layout.end(); ++it)
        sampleRow[it.key()] = it.value();
    client->clippings(web, digest, 0, { sampleRow },
                      [&](int code, QJsonObject, QString) { seeded = code == 200; });
    QTRY_VERIFY(seeded);
    seeded = false;
    client->clippings(
            web, digest, 0,
            { QJsonObject{ { "id", "newpin" },
                           { "xpath", row.start },
                           { "percentage", 0.0 },
                           { "name", "Web name" } } },
            [&](int code, QJsonObject, QString) { seeded = code == 200; }, true);
    QTRY_VERIFY(seeded);
    host.shutdown();
    QTRY_VERIFY(host.idle());
    QTemporaryDir directory;
    storage::Paths fresh{ directory.path() };
    auto account = storage::readJson(paths.syncAccount());
    account["automatic"] = true;
    account["device_id"] = "another-reader";
    QVERIFY(storage::writeJson(fresh.syncAccount(), account));
    ReaderFixture second(fresh, testFonts, testPlaceholder);
    CloseHost closeSecond{ second };
    QSignalSpy openedAgain(&second, &ReaderFixture::opened);
    second.open(path, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(openedAgain.count(), 1, 15000);
    bool shown = false;
    second.window()->preparePresentation([&](bool ok) { shown = ok; });
    QTRY_VERIFY(shown);
    // Open both fixtures before either canvas takes input.
    ReaderFixture first(paths, testFonts, testPlaceholder);
    CloseHost closeFirst{ first };
    QSignalSpy reopened(&first, &ReaderFixture::opened);
    first.open(path, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(reopened.count(), 1, 15000);
    reader::ReaderTestAccess original(first.window());
    QVERIFY(original.sync().syncClient()->setMode(kosync::Mode::Manual));
    Canvas secondCanvas(second.window(), nativeSize);
    secondCanvas.show();
    reader::ReaderTestAccess otherReader(second.window());
    auto *imported = otherReader.marks();
    auto *importedPins = otherReader.pins();
    QTRY_VERIFY_WITH_TIMEOUT(!imported->saving() && imported->highlights().size() == 1, 10000);
    QTRY_VERIFY(!importedPins->saving() && importedPins->bookmarks().size() == 1);
    QCOMPARE(importedPins->bookmarks().first().name, QString("Web name"));
    QVERIFY(importedPins->bookmarks().first().icon.isEmpty());
    Highlight freshRow;
    QVERIFY(imported->detail(sampleId, &freshRow));
    QCOMPARE(freshRow.text, QString("Bonjour"));

    // Reconnect each profile explicitly after its offline edits.
    QVERIFY(otherReader.sync().syncClient()->setMode(kosync::Mode::Manual));
    using Review = crosspoint::Review;
    QVector<Review> reviews;
    const auto exchange = [&](ReaderFixture &device, const QString &expected = {},
                              Review decision = {}) {
        reader::ReaderTestAccess access(device.window());
        bool finished = false;
        QString result;
        QObject owner;
        crosspoint::synchronize(
                &owner, *access.sync().syncClient(), *device.session(), *access.marks(),
                *access.pins(),
                [&](QString error, kosync::AnnotationResult outcome, QVector<Review> items) {
                    reviews = std::move(items);
                    QCOMPARE(outcome, kosync::AnnotationResult::Committed);
                    result = error;
                    finished = true;
                },
                decision);
        QTRY_VERIFY_WITH_TIMEOUT(finished, 10000);
        QCOMPARE(result, expected);
    };
    exchange(first);
    QVERIFY(original.marks()->detail(sampleId, &freshRow));
    QCOMPARE(original.pins()->bookmarks().size(), 1);
    // Changing only the color must leave the reader's page and word anchors intact.
    QVERIFY(original.marks()->updateAppearance(sampleId, "pink", {}));
    exchange(first);
    QJsonObject recolored;
    otherReader.sync().syncClient()->clippings(
            web, digest, 0, {}, [&](int code, QJsonObject page, QString) {
                QCOMPARE(code, 200);
                for (const auto &item : page["items"].toArray())
                    if (item.toObject()["id"].toString() == remoteId)
                        recolored = item.toObject();
            });
    QTRY_VERIFY(!recolored.isEmpty());
    QCOMPARE(recolored["color"].toString(), QString("pink"));
    for (auto it = layout.begin(); it != layout.end(); ++it)
        QCOMPARE(recolored.value(it.key()), it.value());
    // Server limits count bytes. Reject neither the local edit nor its existing server copy.
    const auto limit = QString::fromUtf8("😀").repeated(1024);
    QVERIFY(original.marks()->setNote(sampleId, limit));
    exchange(first);
    exchange(second);
    QVERIFY(imported->detail(sampleId, &freshRow));
    QCOMPARE(freshRow.note, limit);
    QVERIFY(original.marks()->setNote(sampleId, limit + "x"));
    exchange(first, strings::get("crosspoint.result_one"));
    exchange(second);
    QVERIFY(imported->detail(sampleId, &freshRow));
    QCOMPARE(freshRow.note, limit);
    QVERIFY(original.marks()->detail(sampleId, &freshRow));
    QCOMPARE(freshRow.note, limit + "x");
    // The long note and a bookmark renamed on both readers count separately.
    QVERIFY(importedPins->setPin(importedPins->bookmarks().first().localId, "Server name", "star"));
    exchange(second);
    QVERIFY(original.pins()->setPin(original.pins()->bookmarks().first().localId, "Local name",
                                    "star"));
    exchange(first,
             "Skipped 2 items: 1 with conflicting edits, 1 too long or not matching this "
             "book. Compare versions in Review changes.");
    if (QTest::currentTestFailed())
        return;
    QCOMPARE(reviews.size(), 1);
    auto renamed = reviews.first();
    renamed.choice = Review::Local;
    exchange(first, strings::get("crosspoint.result_one"), renamed);
    exchange(second);
    if (QTest::currentTestFailed())
        return;
    QCOMPARE(importedPins->bookmarks().first().name, QString("Local name"));
    const auto conflict = [](int count) {
        return count == 1 ? strings::get("crosspoint.conflict_one")
                          : strings::get("crosspoint.conflict").arg(count);
    };
    for (bool reverse : { false, true }) {
        auto &online = reverse ? second : first;
        auto &offline = reverse ? first : second;
        reader::ReaderTestAccess writer(online.window()), editor(offline.window());
        const QString saved = reverse ? "Second online" : "First online";
        const QString draft = reverse ? "First offline" : "Second offline";
        QVERIFY(writer.marks()->setNote(sampleId, saved));
        QVERIFY(editor.marks()->setNote(sampleId, draft));
        QVERIFY(writer.pins()->setPin(writer.pins()->bookmarks().first().localId, saved, "star"));
        QVERIFY(editor.pins()->setPin(editor.pins()->bookmarks().first().localId, draft, "star"));
        exchange(online);
        if (QTest::currentTestFailed())
            return;
        // Background retries must preserve both versions, including a cleared note.
        exchange(offline, conflict(2));
        QCOMPARE(reviews.size(), 2);
        QVERIFY(reviews.last().key.startsWith("b"));
        QCOMPARE(reviews.first().excerpt, QString("Bonjour"));
        auto review = reviews.first();
        QCOMPARE(review.local, draft);
        QCOMPARE(review.remote, saved);
        QVERIFY(editor.marks()->detail(sampleId, &freshRow));
        QCOMPARE(freshRow.note, draft);
        QCOMPARE(editor.pins()->bookmarks().first().name, draft);

        // Even a revert to the last common text invalidates the choice.
        const auto revised = reverse ? QString() : limit;
        QVERIFY(writer.marks()->setNote(sampleId, revised));
        exchange(online);
        review.choice = Review::Server;
        exchange(offline, conflict(2), review);
        QCOMPARE(reviews.size(), 2);
        review = reviews.first();
        QCOMPARE(review.choice, Review::Undecided);
        QCOMPARE(review.local, draft);
        QCOMPARE(review.remote, revised);
        review.choice = reverse ? Review::Server : Review::Local;
        exchange(offline, conflict(1), review);
        QCOMPARE(reviews.size(), 1);
        review = reviews.first();
        QVERIFY(review.key.startsWith("b"));
        QCOMPARE(review.local, draft);
        QCOMPARE(review.remote, saved);
        review.choice = reverse ? Review::Local : Review::Server;
        exchange(offline, {}, review);
        QVERIFY(reviews.isEmpty());
        exchange(online);
        exchange(offline);
        for (auto *reader : { &original, &otherReader }) {
            QVERIFY(reader->marks()->detail(sampleId, &freshRow));
            QCOMPARE(freshRow.note, reverse ? QString() : draft);
            QCOMPARE(reader->pins()->bookmarks().first().name, reverse ? draft : saved);
            QCOMPARE(reader->pins()->bookmarks().first().icon, QString("star"));
        }
    }
    const auto sharedName = importedPins->bookmarks().first().name;
    QVERIFY(importedPins->setPin(importedPins->bookmarks().first().localId, {}, {}));
    exchange(second);
    exchange(first);
    QVERIFY(importedPins->bookmarks().first().icon.isEmpty());
    QCOMPARE(importedPins->bookmarks().first().name, sharedName);
    QCOMPARE(original.pins()->bookmarks().first().name, sharedName);
    // An offline deletion must not erase a passage moved on the other reader.
    QVERIFY(original.marks()->remove(sampleId));
    auto moved = crosspoint::planClippings(path, digest, {}, { clipping }).incoming;
    QCOMPARE(moved.size(), 1);
    moved[0].id = sampleId;
    moved[0].note = freshRow.note;
    moved[0].color = freshRow.color;
    QVERIFY(imported->applySync(imported->generation(), moved));
    exchange(second);
    exchange(first, strings::get("crosspoint.diverged_one"));
    if (QTest::currentTestFailed())
        return;
    exchange(second);
    Highlight retained;
    QVERIFY(imported->detail(sampleId, &retained));
    QCOMPARE(retained.text, QString("rainbow"));
    QVERIFY(original.marks()->highlights().isEmpty());
    QVERIFY(imported->applySync(imported->generation(), { freshRow }));
    exchange(second);

    // A deletion on each reader competes with an edit on the other.
    QVERIFY(imported->setNote(sampleId, "Late note"));
    QVERIFY(original.pins()->setPin(original.pins()->bookmarks().first().localId, "Late rename",
                                    "star"));
    QVERIFY(importedPins->remove(importedPins->bookmarks().first().localId));
    exchange(first);
    const auto diverged = strings::get("crosspoint.diverged").arg(2);
    exchange(second, diverged);
    exchange(first);
    exchange(second, diverged);
    QVERIFY(original.marks()->highlights().isEmpty());
    QCOMPARE(original.pins()->bookmarks().first().name, QString("Late rename"));
    QVERIFY(imported->detail(sampleId, &freshRow));
    QCOMPARE(freshRow.note, QString("Late note"));
    QVERIFY(importedPins->bookmarks().isEmpty());
}

// Verify published EPUB anchors with the reader engine, then export them back to the same offsets.
// Before Hybrid shows the whole book, a bookmark is sent with its place in the
// whole book and not in the loaded chapter.
void ReaderLifecycleTests::kosyncCrosspointBookmarkPlace()
{
    renderingMode::setOverride(2);
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    auto paths = testPaths();
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto serverName = QString("http://127.0.0.1:%1/my books").arg(server.serverPort());
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", serverName },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "mac" },
                                 { "server_system", "crosspoint" },
                                 { "crosspoint_sync_v2", true },
                                 { "automatic", false } }));
    const auto path = profile + "/places.epub";
    QVERIFY(test::writeBook(profile, "places.epub", test::columnPairsBook(3, 8)));
    const auto identity = QUrl::fromLocalFile(path).toString();
    const auto open = [&](ReaderSession &reader, const QJsonObject &saved) {
        auto lease = std::make_shared<SourceLease>();
        bool ready = false;
        reader.open({ identity,
                      path,
                      { 600, 800 },
                      saved,
                      {},
                      lease,
                      localResourceFactory(path, lease) },
                    [&](OpeningResult result) { ready = result.ready(); });
        QTRY_VERIFY(ready && !reader.busy() && !reader.preparingNeighbours());
        QTRY_VERIFY(reader.bookPages() > 0);
    };
    QJsonObject saved;
    {
        ReaderSession first(testFonts, testPlaceholder);
        open(first, {});
        if (QTest::currentTestFailed())
            return;
        saved = { { "fingerprint", QString::fromLatin1(first.sourceHash()) },
                  { "page_estimate", first.state().value("page_estimate") },
                  { "position", "/body/DocFragment[2]/body/p[1]/text().0" } };
    }
    ReaderSession session(testFonts, testPlaceholder);
    open(session, saved);
    if (QTest::currentTestFailed())
        return;
    QVERIFY(session.state().contains("book_fraction")
            && !session.state().value("whole_book_ready").toBool());
    QCOMPARE(session.pages(), 8);
    QCOMPARE(session.bookPages(), 11);
    const auto layout = [&] {
        return bookmarkLayoutKey(session.pages(), session.state(), { 600, 800 });
    };
    HighlightSession marks(session, layout, paths.annotations(), identity, session.sourceHash(),
                           session.title(), paths.database());
    BookmarkSession pins(session, layout, paths.annotations(), identity, session.sourceHash(),
                         session.title(), paths.database());
    marks.syncPolicy = pins.syncPolicy = crosspoint::policy;
    const auto now = QDateTime::currentDateTimeUtc();
    QVERIFY(pins.applySync(
            { { "/body/DocFragment[1]/body/p[3]/text().0", "First", "First 2", now },
              { "/body/DocFragment[2]/body/p[7]/text().0", "Second", "Second 6", now } }));
    QTRY_VERIFY(!pins.saving() && !marks.saving());
    QMap<QString, double> sent;
    serve(server,
          [&](const QByteArray &header, const QByteArray &body, QTcpSocket *, QJsonObject &answer) {
              if (header.startsWith("get ")) {
                  answer = { { "sync_version", 2 },
                             { "document", QString::fromLatin1(session.syncDigest()) },
                             { "cursor", 0 },
                             { "more", false },
                             { "items", QJsonArray() } };
                  return;
              }
              const auto items = QJsonDocument::fromJson(body).object()["items"].toArray();
              for (const auto &item : items)
                  sent.insert(item.toObject()["summary"].toString(),
                              item.toObject()["percentage"].toDouble(-1));
              answer = { { "accepted", items.size() } };
          });
    kosync::Client client(paths.syncAccount());
    QObject owner;
    bool finished = false;
    crosspoint::synchronize(&owner, client, session, marks, pins,
                            [&](QString error, kosync::AnnotationResult result, auto) {
                                QCOMPARE(error, QString());
                                QCOMPARE(int(result), int(kosync::AnnotationResult::Committed));
                                finished = true;
                            });
    QTRY_VERIFY_WITH_TIMEOUT(finished, 15000);
    QCOMPARE(sent.size(), 2);
    // The page in a chapter without a layout is an estimate from its text.
    QVERIFY(sent.value("First 2") >= 1. / 11 && sent.value("First 2") <= 3. / 11);
    QCOMPARE(sent.value("Second 6"), 9. / 11);

    // Earlier clients paired bookmarks using the display URL. Reopening an
    // account with an encoded path must keep those pairings in the same scope.
    const auto identityBytes = serverName.toUtf8() + '\0' + "reader" + '\0' + session.syncDigest();
    const auto scope = QCryptographicHash::hash(identityBytes, QCryptographicHash::Sha256).toHex();
    const auto snapshot = marks.syncSnapshot();
    QVERIFY(snapshot);
    QJsonObject pairs;
    QVERIFY(AnnotationDatabase::exchangeState(
            snapshot->syncBook(), { "crosspoint", QString::fromLatin1(scope) }, &pairs, false));
    QCOMPARE(pairs.size(), 2);
}

void ReaderLifecycleTests::kosyncCrosspointBooks_data()
{
    QTest::addColumn<QString>("book");
    QTest::addColumn<int>("spine");
    QTest::addColumn<QString>("quote");
    // Code points in the XHTML body, including whitespace between elements.
    QTest::addColumn<int>("start");
    QTest::addColumn<int>("end");
    const auto folder = QFileInfo(fixture()).absolutePath();
    QTest::newRow("caption") << folder + "/figure-caption.epub" << 0
                             << QString("A footbridge crosses the river between the wooded banks.")
                             << 611 << 667;
    QTest::newRow("kepub-spans") << folder + "/cross-reader-progress-test.kepub.epub" << 2
                                 << QString("Marker 01.01.") << 22 << 35;
    QTest::newRow("kepub-drop-cap")
            << fixture() << 3 << QString("opinions about kerning") << 92 << 114;
}

void ReaderLifecycleTests::kosyncCrosspointBooks()
{
    QFETCH(QString, book);
    QFETCH(int, spine);
    QFETCH(QString, quote);
    QFETCH(int, start);
    QFETCH(int, end);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost close{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(book, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 15000);
    const auto digest = host.session()->syncDigest();
    QJsonObject item{ { "id", "passage" },  { "spine", spine },           { "text", quote },
                      { "color", "green" }, { "created_at", 1700000000 }, { "deleted", 0 } };
    auto incoming = crosspoint::planClippings(book, digest, {}, { item }).incoming;
    QCOMPARE(incoming.size(), 1);
    const auto mark = incoming.first();
    bool finished = false;
    QString text;
    host.session()->textRange(mark.start, mark.end, [&](TextRange range) {
        text = range.text;
        finished = true;
    });
    QTRY_VERIFY(finished);
    QCOMPARE(text.simplified(), quote);
    auto uploads = crosspoint::planClippings(book, digest, incoming, {}).uploads;
    QCOMPARE(uploads.size(), 1);
    const auto wire = uploads.first().toObject();
    QCOMPARE(wire.value("spine").toInt(-1), spine);
    QCOMPARE(wire.value("start_offset").toInt(-1), start);
    QCOMPARE(wire.value("end_offset").toInt(-1), end);
}

// Checks that a new layout during the check of an incoming passage does not skip the passage.
void ReaderLifecycleTests::kosyncCrosspointLayoutChange()
{
    const auto paths = testPaths();
    const auto path = paths.directory + "/layout.epub";
    QVERIFY(test::writeBook(paths.directory, "layout.epub", test::lookupBook()));
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QVERIFY(storage::writeJson(
            paths.syncAccount(),
            { { "schema", 1 },
              { "server", QString("http://127.0.0.1:%1").arg(server.serverPort()) },
              { "username", "reader" },
              { "key", QString(32, 'a') },
              { "device_id", "layout" },
              { "server_system", "crosspoint" },
              { "crosspoint_sync_v2", true },
              { "automatic", false } }));
    int pulls = 0;
    serveHighlight(server, pulls);
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost close{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(path, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 15000);
    auto *session = host.session();
    QTRY_VERIFY(!session->busy());
    reader::ReaderTestAccess access(host.window());
    // The worker answers the passage check only after the layout has changed.
    const auto gate = std::make_shared<QSemaphore>();
    qt::invoke(engineWorker(), [gate] { gate->acquire(); }, Qt::QueuedConnection);
    const auto release = qScopeGuard([gate] { gate->release(); });
    bool done = false;
    QString result;
    QObject owner;
    crosspoint::synchronize(
            &owner, *access.sync().syncClient(), *session, *access.marks(), *access.pins(),
            [&](QString error, kosync::AnnotationResult, QVector<crosspoint::Review>) {
                result = error;
                done = true;
            });
    QTRY_COMPARE(pulls, 2);
    // Let the storage worker compare the passages, which nothing outside reports.
    QTest::qWait(100);
    const auto layout = session->layoutRevision();
    session->resize(nativeSize - QSize(80, 80));
    QVERIFY(session->layoutRevision() != layout);
    gate->release();
    QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
    QCOMPARE(result, QString());
    QCOMPARE(access.marks()->highlights().size(), 1);
}

// Kill a reader after its first upload reaches the server but before the reply.
// Delete offline after restart, close, reopen and check that deletion reaches the same ID.
void ReaderLifecycleTests::kosyncCrosspointRestart()
{
    const auto inherited = qEnvironmentVariable("KOBALT_TEST_CROSSPOINT_RESTART");
    auto paths = testPaths();
    if (!inherited.isEmpty())
        paths.directory = inherited;
    const auto path = paths.directory + "/restart.epub";
    QTcpServer server;
    QJsonObject remote;
    bool hold = false, waiting = false;
    if (inherited.isEmpty()) {
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QVERIFY(test::writeBook(paths.directory, "restart.epub", test::lookupBook()));
        QVERIFY(storage::writeJson(
                paths.syncAccount(),
                { { "schema", 1 },
                  { "server", QString("http://127.0.0.1:%1").arg(server.serverPort()) },
                  { "username", "reader" },
                  { "key", QString(32, 'a') },
                  { "device_id", "restart" },
                  { "server_system", "crosspoint" },
                  { "crosspoint_sync_v2", true },
                  { "automatic", false } }));
        serve(server,
              [&](const QByteArray &header, const QByteArray &body, QTcpSocket *,
                  QJsonObject &answer) {
                  if (hold) {
                      waiting = true;
                      return;
                  }
                  const auto doc = header.split(' ').at(1).split('?').first().split('/').last();
                  QJsonArray rows;
                  if (header.contains("/clippings/") && !remote.isEmpty())
                      rows.append(remote);
                  QJsonObject page{ { "sync_version", 2 },
                                    { "document", QString::fromLatin1(doc) },
                                    { "cursor", int(rows.size()) },
                                    { "more", false },
                                    { "items", rows } };
                  if (header.startsWith("put ")) {
                      auto items = QJsonDocument::fromJson(body).object().value("items").toArray();
                      QCOMPARE(items.size(), 1);
                      auto item = items.first().toObject();
                      QCOMPARE(item.value("id").toString(), QString("restart"));
                      if (remote.isEmpty()) {
                          remote = item;
                          remote["deleted"] = 0;
                          return;
                      }
                      QCOMPARE(item.value("deleted").toInt(), 1);
                      remote = item;
                      page = { { "accepted", 1 } };
                  }
                  answer = page;
              });
        QProcess child;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("KOBALT_TEST_CROSSPOINT_RESTART", paths.directory);
        env.insert("TMPDIR", paths.directory);
        child.setProcessEnvironment(env);
        child.setProcessChannelMode(QProcess::ForwardedChannels);
        child.start(QCoreApplication::applicationFilePath(), { "kosyncCrosspointRestart" });
        QTRY_VERIFY_WITH_TIMEOUT(!remote.isEmpty() || child.state() == QProcess::NotRunning, 15000);
        QVERIFY(!remote.isEmpty());
        child.kill();
        QVERIFY(child.waitForFinished(5000));
        QCOMPARE(child.exitStatus(), QProcess::CrashExit);
    }
    for (int opening = 0; opening < 2; ++opening) {
        ReaderFixture host(paths, testFonts, testPlaceholder);
        CloseHost close{ host };
        QSignalSpy opened(&host, &ReaderFixture::opened);
        host.open(path, nativeSize);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 15000);
        reader::ReaderTestAccess access(host.window());
        auto *marks = access.marks();
        if (!inherited.isEmpty()) {
            QJsonObject row{ { "id", "restart" },   { "spine", 0 },
                             { "text", "world" },   { "created_at", 1700000000 },
                             { "color", "green" },  { "deleted", 0 },
                             { "start_offset", 7 }, { "end_offset", 12 } };
            auto rows = crosspoint::planClippings(path, host.session()->syncDigest(), {}, { row })
                                .incoming;
            QCOMPARE(rows.size(), 1);
            QVERIFY(marks->applySync(marks->generation(), rows));
        } else if (opening == 0) {
            QVERIFY(marks->remove("cp:restart"));
            QTRY_VERIFY(!marks->saving() && !marks->hasFailedSave());
            auto &sync = access.sync();
            auto *client = sync.syncClient();
            auto schedule = client->schedule();
            schedule.onSleepWake = schedule.onClose = schedule.onOpen = false;
            QVERIFY(client->setSchedule(schedule));
            QVERIFY(client->setMode(kosync::Mode::Automatic));
            hold = true;
            sync.deferOnPause([](const QJsonObject &) { return true; });
            QTRY_VERIFY(waiting && sync.busy());
            host.window()->sleepReader();
            host.window()->wakeReader();
            QTRY_VERIFY(!sync.busy() && !host.session()->busy());
            waiting = false;
            sync.returnFromPause();
            QTRY_VERIFY(waiting && sync.busy());
            host.shutdown();
            QTRY_VERIFY(host.idle());
            hold = false;
            QCOMPARE(remote.value("deleted").toInt(), 0);
            continue;
        }
        bool done = false;
        QString result;
        QObject owner;
        crosspoint::synchronize(
                &owner, *access.sync().syncClient(), *host.session(), *marks, *access.pins(),
                [&](QString error, kosync::AnnotationResult outcome, QVector<crosspoint::Review>) {
                    QCOMPARE(outcome, kosync::AnnotationResult::Committed);
                    result = error;
                    done = true;
                });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        QCOMPARE(result, QString());
        QVERIFY(marks->highlights().isEmpty());
        QCOMPARE(remote.value("deleted").toInt(), 1);
    }
}
