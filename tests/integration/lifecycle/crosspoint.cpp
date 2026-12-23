#include "suite.h"
#include "fixture.h"
#include "app/reader/window/reader_p.h"
#include "reading/crosspoint.h"
#include "reading/highlight_session.h"
#include "reading/bookmark_session.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/controls/panel.h"
#include <QCheckBox>
#include <QLabel>
#include <QTcpServer>
#include <QTcpSocket>

using namespace lifecycle;

namespace kobalt::reader {
struct ReaderTestAccess
{
    explicit ReaderTestAccess(ReaderWindow *window) : reader(*static_cast<Reader *>(window)) { }

    Reader &reader;

    void hideMenu() { reader.topControls->hide(); }

    void hideSync(bool hidden)
    {
        reader.preferences[features::keys[features::Kosync]] = hidden;
        sync().applyFeaturePreference();
    }

    HighlightSession *marks() const { return reader.highlights.get(); }

    BookmarkSession *pins() const { return reader.bookmarks.get(); }

    KosyncController &sync() const { return *reader.progressSync; }
};
} // namespace kobalt::reader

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
} // namespace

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

// A manual override can point at a server that only speaks standard KOSync.
void ReaderLifecycleTests::kosyncCrosspointFallback()
{
    const auto paths = testPaths();
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto url = QString("http://127.0.0.1:%1").arg(server.serverPort());
    int calls = 0;
    serve(server,
          [&](const QByteArray &header, const QByteArray &, QTcpSocket *, QJsonObject &answer) {
              QVERIFY(header.startsWith("get /api/v1/clippings/"));
              ++calls;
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
    bool deferred = false;
    access.sync().deferOnPause([&](const QJsonObject &) { deferred = true; });
    QVERIFY(deferred);
    QTRY_VERIFY(!access.sync().busy());
    QCOMPARE(calls, 1);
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
    QTRY_VERIFY(host.window()->findChild<QPushButton *>("kosyncFallbackOk"));
    auto *warning = host.window()->findChild<QPushButton *>("kosyncFallbackOk");
    QVERIFY(warning->isVisible());
    QCOMPARE(calls, 3);
    QCOMPARE(http->uploads, 1);
    QVERIFY(client->lastSync().isValid());
    QVERIFY(!client->syncAnnotations() && option->isHidden() && !access.marks()->shadedOnly);
    QVERIFY(kosync::Client(paths.syncAccount()).fallbackPending());
    warning->click();
    kosync::Client restored(paths.syncAccount());
    QVERIFY(!restored.fallbackPending() && restored.signedIn());
    QCOMPARE(restored.serverType(), kosync::ServerType::Standard);
    const auto requests = http->requests;
    sync->click();
    QTRY_VERIFY(!access.sync().busy());
    QVERIFY(http->requests > requests);
    QCOMPARE(calls, 3);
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
    QVERIFY(test::writeBook(profile, "sample.epub", test::lookupBook()));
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
    row.style = "underline";
    QVERIFY(marks->applySync(marks->generation(), { row }));
    QTRY_VERIFY(!marks->saving() && marks->sync());
    clipping["id"] = "second";
    clipping["text"] = "rainbow";
    clipping["start_offset"] = QJsonValue::Null;
    clipping["end_offset"] = QJsonValue::Null;
    QJsonArray rows{ clipping };
    int writes = 0, reads = 0;
    bool loseReply = false, offline = false, holdPatch = false;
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
                  item["note"] = QJsonDocument::fromJson(body).object().value("note");
                  rows[0] = item;
                  if (!holdPatch)
                      answer = { { "updated", true } };
                  return;
              }
              if (pins)
                  answer = { { "sync_version", 2 },
                             { "document", QString::fromLatin1(digest) },
                             { "cursor", 0 },
                             { "more", false },
                             { "items", QJsonArray() } };
              else if (header.startsWith("get ")) {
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
    QCOMPARE(confirmation()->descriptionLabel()->text(), strings::get("crosspoint.confirm").arg(2));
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
    QCOMPARE(marks->highlights().first().style, QString("shaded"));
    for (auto *store : { &other, &excluded, &managed }) {
        QVERIFY(store->load());
        QCOMPARE(store->highlights().size(), 1);
        QCOMPARE(store->highlights().first().style,
                 store == &other ? QString("shaded") : QString("dotted"));
        QCOMPARE(store->highlights().first().color, row.color);
    }
    QVERIFY(!marks->setNote(row.id, QString(2049, QChar(0xe9))));
    auto *status = settings->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    auto run = [&] {
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening") && sync->isEnabled()
                    && !marks->saving());
        sync->click();
        QTRY_VERIFY_WITH_TIMEOUT(!access.sync().busy() && sync->isEnabled(), 15000);
        QCOMPARE(status->text(), strings::get("crosspoint.success"));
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
    QVERIFY(!marks->shadedOnly && !pins->crosspointEnabled);
    access.hideSync(false);
    QVERIFY(marks->shadedOnly && pins->crosspointEnabled);
    Bookmark pin{ row.start, "Intro", "world", QDateTime::currentDateTimeUtc(), "First", "star" };
    crosspoint::ClippingPlan outgoing;
    crosspoint::planBookmarks(outgoing, { pin }, {}, {});
    QCOMPARE(outgoing.bookmarkUploads.size(), 1);
    auto live = outgoing.bookmarkUploads.first().toObject();
    {
        auto edited = pin;
        edited.name = "Second";
        crosspoint::ClippingPlan rename;
        rename.state = outgoing.pending;
        crosspoint::planBookmarks(rename, { edited }, { live }, {});
        QCOMPARE(rename.bookmarkUploads.size(), 1);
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
    if (port) {
        QVERIFY(pins->setPin(pin.position, "Edited", "star"));
        QVERIFY(marks->setNote(row.id, "Revised"));
        QVERIFY(client->setMode(kosync::Mode::Automatic));
        bool deferred = false;
        access.sync().deferOnPause([&](const QJsonObject &) { deferred = true; });
        QVERIFY(deferred);
        access.sync().deferOnPause([](const QJsonObject &) { QFAIL("duplicate pause"); });
        QVERIFY(access.sync().busy());
        access.sync().returnFromPause();
        QTRY_VERIFY(!access.sync().busy());
        QVERIFY(status->text().isEmpty());
        readServer(false);
        QCOMPARE(remoteItem.value("note").toString(), QString("Revised"));
        QVERIFY(marks->recolor(row.id, "pink"));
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
        bool updated = false;
        client->patchNote(web, digest, remoteItem.value("id").toString(),
                          { { "note", "Web edit" }, { "revision", remoteItem.value("revision") } },
                          [&](int code, QJsonObject, QString) { updated = code == 200; });
        QTRY_VERIFY(updated);
        run();
        Highlight received;
        QVERIFY(marks->detail(row.id, &received));
        QCOMPARE(received.note, QString("Web edit"));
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
        QCOMPARE(remoteItem.value("note").toString(), QString("Web edit"));
    } else {
        QVERIFY(marks->setNote("cp:second", "Offline edit"));
        auto changed = rows.first().toObject();
        changed["note"] = "Changed elsewhere";
        changed["color"] = "pink";
        rows[0] = changed;
        run();
        Highlight received;
        QVERIFY(marks->detail("cp:second", &received));
        QCOMPARE(received.note, QString("Changed elsewhere"));
        QCOMPARE(received.color, QString("pink"));
        // Suspend after the server commits the PATCH. The return pull
        // fails offline, then a later local edit must supersede our own PATCH.
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
        QVERIFY(client->setMode(kosync::Mode::Automatic));
        QVERIFY(marks->setNote("cp:second", "Sent before pause"));
        holdPatch = true;
        access.sync().deferOnPause([](const QJsonObject &) { });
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
        QVERIFY(pins->remove(pin.position));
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
        QCOMPARE(reads, 14);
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
        access.sync().deferOnPause([](const QJsonObject &) { QFAIL("pending progress queued"); });
        QTRY_COMPARE(heldPulls, 2);
        holdPull = false;
        access.sync().returnFromPause();
        QTRY_COMPARE(status->text(), strings::get("kosync.pending"));
        auto skipped = clipping;
        skipped["id"] = "unplaced";
        skipped["text"] = "Absent from this book";
        rows.append(skipped);
        const auto before = reads;
        access.sync().deferOnPause([](const QJsonObject &) { QFAIL("pending progress queued"); });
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
        access.sync().deferOnPause([](const QJsonObject &) { QFAIL("pending progress queued"); });
        QVERIFY(access.sync().busy());
        access.sync().returnFromPause();
        QTRY_VERIFY(choice->primaryButton()->isEnabled());
        QTRY_VERIFY(!access.sync().busy());
        // Resolve the choice before a subsequent foreground retry finishes.
        access.sync().deferOnPause([](const QJsonObject &) { QFAIL("pending progress queued"); });
        access.sync().returnFromPause();
        QVERIFY(access.sync().busy());
        choice->secondaryButton()->click();
        QTRY_VERIFY(!access.sync().busy());
        QCOMPARE(status->text(), strings::get("crosspoint.result").arg(1));
        settings->show();
    }
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    option->click();
    QVERIFY(!client->syncAnnotations());
    QVERIFY(!marks->shadedOnly);
    option->click();
    QTRY_VERIFY(confirmation());
    QCOMPARE(confirmation()->descriptionLabel()->text(), strings::get("crosspoint.no_conversion"));
    confirmation()->secondaryButton()->click();
    QVERIFY(!client->syncAnnotations());
    if (!port)
        return;

    // A second device should pull only the new rows when it opens this book.
    QVERIFY(client->setSyncAnnotations(true));
    bool seeded = false;
    client->clippings(web, digest, 0, { mapped.first() },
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
    QVERIFY(imported->detail("cp:sample", &freshRow));
    QCOMPARE(freshRow.text, QString("Bonjour"));

    // Reconnect each profile explicitly after its offline edits.
    QVERIFY(otherReader.sync().syncClient()->setMode(kosync::Mode::Manual));
    const auto exchange = [&](ReaderFixture &device) {
        reader::ReaderTestAccess access(device.window());
        bool finished = false;
        QString result;
        QObject owner;
        crosspoint::synchronize(&owner, *access.sync().syncClient(), *device.session(),
                                *access.marks(), *access.pins(),
                                [&](QString error, kosync::AnnotationResult outcome) {
                                    QCOMPARE(outcome, kosync::AnnotationResult::Committed);
                                    result = error;
                                    finished = true;
                                });
        QTRY_VERIFY_WITH_TIMEOUT(finished, 10000);
        QCOMPARE(result, QString());
    };
    exchange(first);
    QVERIFY(original.marks()->detail("cp:sample", &freshRow));
    QCOMPARE(original.pins()->bookmarks().size(), 1);
    const auto position = importedPins->bookmarks().first().position;
    for (bool reverse : { false, true }) {
        const auto winner = reverse ? QString("Second wins") : QString("First wins");
        QVERIFY(original.marks()->setNote("cp:sample", reverse ? "First loses" : winner));
        QVERIFY(imported->setNote("cp:sample", reverse ? winner : "Second loses"));
        QVERIFY(original.pins()->setPin(position, reverse ? "First loses" : winner, "star"));
        QVERIFY(importedPins->setPin(position, reverse ? winner : "Second loses", "star"));
        exchange(reverse ? second : first);
        exchange(reverse ? first : second);
        for (auto *reader : { &original, &otherReader }) {
            QVERIFY(reader->marks()->detail("cp:sample", &freshRow));
            QCOMPARE(freshRow.note, winner);
            QCOMPARE(reader->pins()->bookmarks().first().name, winner);
        }
    }
    // A deletion on each reader competes with an edit on the other.
    QVERIFY(original.marks()->remove("cp:sample"));
    QVERIFY(imported->setNote("cp:sample", "Late note"));
    QVERIFY(original.pins()->setPin(position, "Late rename", "star"));
    QVERIFY(importedPins->remove(position));
    for (auto *device : { &first, &second, &first, &second })
        exchange(*device);
    for (auto *reader : { &original, &otherReader }) {
        QVERIFY(reader->marks()->highlights().isEmpty());
        QVERIFY(reader->pins()->bookmarks().isEmpty());
    }
}

// Verify published EPUB anchors with the reader engine, then export them back to the same offsets.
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
            sync.deferOnPause([](const QJsonObject &) { });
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
        crosspoint::synchronize(&owner, *access.sync().syncClient(), *host.session(), *marks,
                                *access.pins(),
                                [&](QString error, kosync::AnnotationResult outcome) {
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
