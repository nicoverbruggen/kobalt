#include "suite.h"
#include "fixture.h"
#include "app/reader/window/reader_p.h"
#include "reading/crosspoint.h"
#include "reading/highlight_session.h"
#include "reading/bookmark_session.h"
#include "ui/dialogs/choice_modal.h"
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
    row.style = "underline";
    QVERIFY(marks->applySync(marks->generation(), { row }));
    QTRY_VERIFY(!marks->saving() && marks->sync());
    clipping["id"] = "second";
    clipping["text"] = "rainbow";
    clipping["start_offset"] = QJsonValue::Null;
    clipping["end_offset"] = QJsonValue::Null;
    QJsonArray rows{ clipping };
    int writes = 0, reads = 0;
    connect(&server, &QTcpServer::newConnection, this, [&] {
        auto *socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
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
            QVERIFY(header.contains("x-auth-user: reader"));
            QVERIFY(header.contains("x-auth-key: " + QByteArray(32, 'a')));
            const bool pins = header.contains("/prefix/api/v1/bookmarks/" + digest);
            QVERIFY(pins || header.contains("/prefix/api/v1/clippings/" + digest));
            QJsonObject answer;
            if (pins)
                answer = { { "sync_version", 2 },
                           { "document", QString::fromLatin1(digest) },
                           { "cursor", 0 },
                           { "more", false },
                           { "items", QJsonArray() } };
            else if (header.startsWith("get ")) {
                const bool first = header.contains("?cursor=0&limit=8");
                QVERIFY(first || header.contains("?cursor=1&limit=8"));
                ++reads;
                const QJsonArray tombstone{ QJsonObject{ { "id", "deleted" }, { "deleted", 1 } } };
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
                answer = { { "accepted", 1 } };
            }
            const auto bytes = QJsonDocument(answer).toJson();
            socket->write(
                    "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                    + QByteArray::number(bytes.size()) + "\r\n\r\n" + bytes);
            socket->disconnectFromHost();
        });
    });
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    auto *client = access.sync().syncClient();
    QVERIFY(client && !client->syncAnnotations());
    auto *settings = openSettings(host, "settingsKosync");
    QVERIFY(settings);
    auto *sync = settings->findChild<QPushButton *>("kosyncNow");
    QVERIFY(sync && sync->isEnabled());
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
    auto *option = settings->findChild<QCheckBox *>("kosyncAnnotations");
    QVERIFY(option && !option->isChecked());
    const auto confirmation = [&] {
        return dynamic_cast<ui::ChoiceModal *>(
                host.window()->findChild<QWidget *>("kosyncAnnotationsDialog"));
    };
    option->click();
    QTRY_VERIFY(confirmation());
    QCOMPARE(confirmation()->descriptionLabel()->text(), strings::get("crosspoint.confirm").arg(2));
    host.window()->findChild<QPushButton *>("kosyncAnnotationsCancel")->click();
    QVERIFY(!client->syncAnnotations());
    QCOMPARE(marks->highlights().first().style, QString("underline"));
    QTRY_VERIFY(!host.window()->findChild<QPushButton *>("kosyncAnnotationsCancel"));
    option->click();
    QTRY_VERIFY(host.window()->findChild<QPushButton *>("kosyncAnnotationsConfirm"));
    host.window()->findChild<QPushButton *>("kosyncAnnotationsConfirm")->click();
    QTRY_VERIFY(client->syncAnnotations());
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
        QTRY_VERIFY_WITH_TIMEOUT(sync->isEnabled(), 15000);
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
        changed["deleted"] = 1;
        rows[0] = changed;
        run();
        QCOMPARE(marks->highlights().size(), 1);
    }
    if (port)
        QVERIFY(pins->remove(pin.position));
    QVERIFY(marks->remove(row.id));
    run();
    run();
    QCOMPARE(marks->highlights().size(), 0);
    QVERIFY(pins->bookmarks().isEmpty());
    if (port) {
        readServer(false);
        QCOMPARE(remoteItem.value("deleted").toInt(), 1);
        readServer(true);
        QCOMPARE(remoteItem.value("deleted").toInt(), 1);
    } else {
        QCOMPARE(reads, 10);
        QCOMPARE(writes, 2);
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
        QTRY_VERIFY(sync->isEnabled() && !marks->saving());
        marks->changed = original;
        run();
        QCOMPARE(rows.last().toObject().value("deleted").toInt(), 1);
        QVERIFY(marks->highlights().isEmpty());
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
}
