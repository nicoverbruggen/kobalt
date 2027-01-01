#include "library/transfer_server.h"
#include "library/transfer_zip.h"
#include "publication/zip_resource.h"
#include "library/transfer_endpoint.h"
#include "library/transfer_hostname.h"
#include "library/book_metadata.h"
#include "library/library_store.h"
#include "publication/publication.h"
#include "storage/bookmark_store.h"
#include "storage/reader_storage.h"
#include "publication/whole_book_memory.h"
#include "support/main_thread.h"
#include "check.h"
#include "../publication/zip_fixture.h"
#include <QCoreApplication>
#include <QBuffer>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QNetworkProxy>
#include <QTcpSocket>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <atomic>
#include <unistd.h>

using namespace kobalt::library;

namespace {
template <class Predicate>
void until(Predicate condition)
{
    QElapsedTimer clock;
    clock.start();
    while (!condition() && clock.elapsed() < 5000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    require(condition(), "Timed out waiting for the transfer worker");
}

struct Client
{
    QByteArray host, token;
    quint16 port;

    explicit Client(const TransferStatus &state)
        : host(QUrl(state.url).authority().toUtf8()),
          token(QUrl(state.qrUrl).fragment().toUtf8()),
          port(QUrl(state.url).port(80))
    {
        require(host
                                == (port == 80 ? QByteArray("127.0.0.1")
                                               : "127.0.0.1:" + QByteArray::number(port))
                        && state.qrUrl == state.url + "/#" + QString::fromLatin1(token)
                        && token.size() == 32 && state.code.size() == 4,
                "Invalid manual address or QR credential");
    }

    void open(QTcpSocket &socket, const QByteArray &request) const
    {
        socket.setProxy(QNetworkProxy::NoProxy);
        socket.connectToHost(QHostAddress::LocalHost, port);
        require(socket.waitForConnected(3000), "Could not connect to transfer server");
        require(socket.write(request) == request.size(), "Could not queue transfer request");
        while (socket.bytesToWrite())
            require(socket.waitForBytesWritten(3000), "Could not send transfer request");
    }

    QByteArray send(const QByteArray &bytes, int expected) const
    {
        QTcpSocket socket;
        open(socket, bytes);
        QByteArray response;
        while (socket.state() == QAbstractSocket::ConnectedState) {
            socket.waitForReadyRead(5000);
            response += socket.readAll();
            require(socket.error() != QAbstractSocket::SocketTimeoutError, "No server response");
        }
        require(response.startsWith("HTTP/1.1 " + QByteArray::number(expected) + ' '),
                response.constData());
        require(response.contains("\r\nCache-Control: no-store\r\n"), "Response may be cached");
        return response.mid(response.indexOf("\r\n\r\n") + 4);
    }

    QByteArray headers(const QByteArray &path, const QByteArray &extra = {}) const
    {
        return "POST /" + path + " HTTP/1.1\r\nHost: " + host + "\r\n" + extra;
    }

    QByteArray auth() const { return "Authorization: Bearer " + token + "\r\n"; }

    QByteArray upload(const QByteArray &name, int size) const
    {
        return headers("upload", auth()) + "X-Kobalt-Name: " + name
                + "\r\nContent-Length: " + QByteArray::number(size) + "\r\n\r\n";
    }
};

void transferAddresses()
{
    using namespace transfer;
    const auto alias = url("kobalt.local", 80);
    const auto fallback = url("kobalt.local", 8080);
    const QByteArray pinOrigin = "http://kobalt.local";
    const QByteArray explicitPort = pinOrigin + ":80";
    const QByteArray alternate = pinOrigin + ":8080";
    require(alias == "http://kobalt.local" && matches(alias, "kobalt.local:80", &pinOrigin)
                    && matches(alias, "kobalt.local", &explicitPort)
                    && matches(fallback, "kobalt.local:8080", &alternate),
            "Use the same canonical HTTP authority for Host and Origin");
    require(!matches({}, "kobalt.local", nullptr)
                    && !matches(alias, "kobalt.local.example", nullptr)
                    && !matches(alias, "kobalt.local", &alternate)
                    && !matches(fallback, "kobalt.local", &pinOrigin)
                    && !matches(url("192.168.1.3", 80), "192.168.1.3", &pinOrigin),
            "Only the advertised host and port may pair, including on port 80");
}

void transferHostname()
{
    using namespace transfer::mdns;
    constexpr quint32 local = 0xc0a80103;
    const auto question = QByteArray::fromHex("000000000001000000000000"
                                              "064b4f42414c54056c6f63616c00"
                                              "00010001");
    require(inspect(question, local, false) == Action::Ignore
                    && inspect(question, local, true) == Action::Answer,
            "Answer case-insensitive A queries only after probing");
    auto direct = question;
    direct[direct.size() - 2] = char(0x80);
    require(inspect(direct, local, true) == Action::Unicast,
            "Recognize a request for a unicast response");
    const auto proposed = probe(local);
    require(proposed
                    == QByteArray::fromHex("000000000001000000010000"
                                           "066b6f62616c74056c6f63616c00"
                                           "00ff0001"
                                           "c00c00010001000000780004c0a80103"),
            "Probe for all types with the proposed address in the authority section");
    require(inspect(proposed, local, false) == Action::Ignore
                    && inspect(proposed, local - 1, false) == Action::Conflict
                    && inspect(proposed, local + 1, false) == Action::Ignore
                    && inspect(proposed, local - 1, true) == Action::Defend,
            "Break ties between simultaneous probes and defend an established address");
    const auto defense = inspect(proposed, local - 1, true);
    require(replyDelay(defense, 0) == 250 && replyDelay(defense, 240) == 10
                    && replyDelay(defense, 250) == 0 && replyDelay(Action::Answer, 250) == 750,
            "A defense brings the scheduled announcement forward before the third probe");
    const auto active = announcement(local);
    const auto goodbye = announcement(local, true);
    require(active
                            == QByteArray::fromHex("000084000000000100000000"
                                                   "066b6f62616c74056c6f63616c00"
                                                   "00018001000000780004c0a80103")
                    && goodbye
                            == QByteArray::fromHex("000084000000000100000000"
                                                   "066b6f62616c74056c6f63616c00"
                                                   "00018001000000000004c0a80103"),
            "Publish only the selected A record and withdraw it with zero lifetime");
    require(inspect(active, local, true) == Action::Ignore
                    && inspect(active, local, false) == Action::Conflict
                    && inspect(active, local + 1, true) == Action::Conflict
                    && inspect(goodbye, local + 1, false) == Action::Ignore,
            "Respect preexisting ownership and stop on a conflicting live answer");
    auto ipv6 = active.left(26);
    ipv6 += QByteArray::fromHex("001c8001000000780010fe800000000000000000000000000001");
    require(inspect(ipv6, local, true) == Action::Conflict,
            "Yield to an IPv6 owner of the same host name");
    auto known = proposed;
    known[7] = 1;
    known[9] = 0;
    require(inspect(known, local, true) == Action::Ignore,
            "Suppress replies when the requester already knows the address");
    auto legacy = question;
    legacy[0] = 1;
    legacy[1] = 2;
    require(legacyAnswer(legacy, local)
                    == QByteArray::fromHex("010284000001000100000000"
                                           "064b4f42414c54056c6f63616c00"
                                           "00010001"
                                           "066b6f62616c74056c6f63616c00"
                                           "000100010000000a0004c0a80103"),
            "Echo the one-shot query with a ten-second answer and no cache flush");
    auto both = legacy;
    both[5] = 2;
    both += QByteArray::fromHex("c00c001c0001");
    require(inspect(both, local, true) == Action::Answer
                    && legacyAnswer(both, local)
                            == QByteArray::fromHex("010284000002000100000000"
                                                   "064b4f42414c54056c6f63616c00"
                                                   "00010001c00c001c0001"
                                                   "066b6f62616c74056c6f63616c00"
                                                   "000100010000000a0004c0a80103"),
            "Preserve both questions in a compressed one-shot A and AAAA lookup");
    require(legacyAnswer(both.chopped(1), local).isEmpty(), "Never echo an incomplete question");
    auto other = question;
    other[13] = 'X';
    require(inspect(other, local, true) == Action::Ignore
                    && inspect(proposed.chopped(1), local, true) == Action::Ignore,
            "Ignore unrelated names and incomplete packets");
}

QByteArray readFile(const QString &path)
{
    QFile book(path);
    require(book.open(QIODevice::ReadOnly), "Could not read the book");
    return book.readAll();
}

QStringList files(const QString &folder)
{
    return QDir(folder).entryList(QDir::Files | QDir::Hidden, QDir::Name);
}

void checkCollision(const QString &directory)
{
    using namespace kobalt;
    const auto folder = directory + "/Books";
    const auto path = folder + "/Journey.txt";
    const auto numbered = folder + "/Journey (2).txt";
    const auto identity = "file://" + path;
    const auto otherIdentity = "file://" + numbered;
    const QByteArray original = "A canal at dawn.\n\nThe original reading passage.";
    const QByteArray revised = "A mountain at dusk.\n\nThe replacement reading passage.";
    require(QDir().mkpath(folder), "Create the collision fixture");
    QFile seed(path);
    require(seed.open(QIODevice::WriteOnly) && seed.write(original) == original.size(),
            "Seed an existing Library book");
    seed.close();

    const storage::Paths paths{ directory + "/profile" };
    require(QDir().mkpath(paths.directory), "Create a disposable reader profile");
    Store library(paths.directory, std::make_shared<LocalSource>());
    library.addFolder({ folder, "Books" });
    until([&] { return !library.scanning(); });
    require(library.index().visibleCount() == 1 && library.index().books.contains(path),
            "The original book is on the shelf before receiving a new one");
    const auto fingerprint = Publication::document("Journey.txt", original).fingerprint();
    const QString position = "/body/p[2]/text().0";
    require(storage::writeBookState(paths, identity,
                                    { { "book", identity },
                                      { "position", position },
                                      { "fingerprint", QString::fromLatin1(fingerprint) } }),
            "Seed the original book's position");
    BookmarkStore bookmark(paths.annotations(), identity, fingerprint, "Journey", paths.database());
    bookmark.setBookmarks({ { position, "Journey", "The original reading passage.",
                              QDateTime::currentDateTimeUtc() } });
    require(bookmark.save() && bookmark.load() && bookmark.bookmarks().size() == 1,
            "Seed the original book's bookmark");
    const auto savedMark = bookmark.bookmarks().first();

    TransferStatus state;
    TransferServer server;
    server.changed = [&](const auto &current) { state = current; };
    server.start("127.0.0.1", folder);
    until([&] { return state.stopped || !state.url.isEmpty(); });
    require(!state.failed, "Start the collision transfer");
    const Client client(state);
    require(client.send(client.upload("Journey.txt", revised.size()) + revised, 201)
                    == "Journey (2).txt",
            "A distinct file with the same name must be numbered");
    const auto listed = QJsonDocument::fromJson(
                                client.send(client.headers("books", client.auth()) + "\r\n", 200))
                                .object()["items"]
                                .toArray();
    QStringList names;
    for (const auto &entry : listed)
        names.append(entry.toObject()["name"].toString());
    names.sort();
    require((names == QStringList{ "Journey (2).txt", "Journey.txt" }),
            "Transfer listing exposes both editions");
    const auto download = [&](const QByteArray &name) {
        return client.send(client.headers("download", client.auth()) + "X-Kobalt-Name: " + name
                                   + "\r\n\r\n",
                           200);
    };
    require(download("Journey.txt") == original && download("Journey%20%282%29.txt") == revised,
            "Downloads preserve the exact bytes of both editions");
    server.stop();
    until([&] { return state.stopped; });

    library.scan();
    until([&] { return !library.scanning(); });
    const auto &books = library.index().books;
    require(library.index().visibleCount() == 2 && books.contains(path) && books.contains(numbered),
            "Rescan exposes both editions with distinct paths");
    const auto originalOnShelf = readFile(books.value(path).key);
    const auto revisedOnShelf = readFile(books.value(numbered).key);
    const auto originalKey = Publication::document("Journey.txt", originalOnShelf).fingerprint();
    const auto numberedKey = Publication::document("Journey (2).txt", revisedOnShelf).fingerprint();
    require(originalOnShelf == original && revisedOnShelf == revised && originalKey == fingerprint
                    && originalKey != numberedKey
                    && storage::readOpeningBookState(paths, identity, originalKey)
                                    .object.value("position")
                                    .toString()
                            == position
                    && storage::readOpeningBookState(paths, otherIdentity, numberedKey).status
                            == storage::ReadStatus::Missing,
            "The original path and position survive and the numbered copy has no checkpoint");
    BookmarkStore originalMarks(paths.annotations(), identity, originalKey, "Journey",
                                paths.database());
    BookmarkStore numberedMarks(paths.annotations(), otherIdentity, numberedKey, "Journey (2)",
                                paths.database());
    require(originalMarks.load() && originalMarks.bookmarks().size() == 1
                    && originalMarks.bookmarks().first() == savedMark
                    && originalMarks.bookmarks().first().localId == savedMark.localId
                    && numberedMarks.load() && numberedMarks.bookmarks().isEmpty(),
            "The original bookmark and ID stay associated with the original book");
}
} // namespace

// Exercise a real loopback session, including server refusal, publish and USB-style cancellation.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    transfer::ZipPlan wide;
    require(wide.append({ "wide.epub", 0xffffffffLL, 0 }) && wide.append({ "small.txt", 1, 0 })
                    && wide.entries.first().descriptor().size() == 24
                    && wide.entries.last().extraSize(true) == 12
                    && wide.end().startsWith("PK\006\006") && wide.end().size() == 98,
            "ZIP64 sizes, offsets and end records without allocating giant files");
    transfer::ZipPlan many;
    many.entries.resize(65535);
    require(many.end().startsWith("PK\006\006"), "ZIP64 record count boundary");
    transferAddresses();
    transferHostname();
    require(argc == 2, "Expected a test EPUB");
    const auto book = readFile(QString::fromLocal8Bit(argv[1]));
    QTemporaryDir directory;
    require(directory.isValid(), "Could not allocate transfer directory");
    const auto folder = QDir(directory.path()).canonicalPath() + "/Books/Kobalt";
    checkCollision(QDir(directory.path()).canonicalPath() + "/collision");
    kobalt::mainthread::Interaction active([] { return true; });
    TransferStatus state;
    TransferServer server;
    server.changed = [&](const TransferStatus &current) {
        require(QThread::currentThread() == app.thread(), "Transfer notification on wrong thread");
        state = current;
    };
    server.start("0.0.0.0", folder);
    until([&] { return state.stopped; });
    require(state.failed, "Unspecified address allowed");
    state = {};
    server.start("127.0.0.1", folder, directory.path() + "/Books");
    until([&] { return state.stopped; });
    require(state.failed && !QFileInfo::exists(folder), "Missing mount was created or accepted");
    state = {};
    server.start("127.0.0.1", folder);
    until([&] { return !state.url.isEmpty(); });
    const Client client(state);
    QTcpServer probe;
    probe.setProxy(QNetworkProxy::NoProxy);
    require(!probe.listen(QHostAddress::LocalHost, 80), "Available HTTP port was skipped");
    const bool reserved = probe.listen(QHostAddress::LocalHost, 8080);
    require(!reserved || client.port == 80, "Available secondary port was skipped");
    require(state.localUrl.isEmpty(), "Loopback must not publish a LAN name");
    TransferStatus other;
    TransferServer fallback;
    fallback.changed = [&](const TransferStatus &next) { other = next; };
    fallback.start("127.0.0.1", directory.path() + "/Other");
    until([&] { return other.stopped || !other.url.isEmpty(); });
    require(!other.failed && QUrl(other.url).port() > 0 && QUrl(other.url).port() != 8080
                    && QUrl(other.url).port() != 80 && other.qrUrl.startsWith(other.url + "/#"),
            "Busy port did not select a working address");
    const Client spare(other);
    spare.send(spare.headers("pair", "Origin: " + other.url.toLatin1() + "\r\n" + spare.auth())
                       + "\r\n",
               200);
    fallback.stop();
    until([&] { return other.stopped; });
    if (reserved) {
        probe.close();
        other = {};
        fallback.start("127.0.0.1", directory.path() + "/Other");
        until([&] { return other.stopped || !other.url.isEmpty(); });
        require(!other.failed && QUrl(other.url).port() == 8080,
                "Use port 8080 when only the default port is busy");
        fallback.stop();
        until([&] { return other.stopped; });
    }

    const auto page = client.send("GET / HTTP/1.1\r\nHost: " + client.host + "\r\n\r\n", 200);
    require(page.contains("Connect to Kobalt") && page.contains("Wi-Fi Transfer")
                    && !page.contains(client.token),
            "Public page missing or includes credential");
    require(page.contains("pattern=\"[0-9]{4}\"") && page.contains("maxlength=\"4\""),
            "Browser must accept four-digit PINs, including leading zeroes");
    require(page.size() < 64 * 1024 && page.contains("Session has ended")
                    && page.contains("Download books") && page.contains("Show covers")
                    && page.count("id=\"code\"") == 1 && page.contains("one-time-code"),
            "Keep the pairing page small and use one editable PIN field");
    const auto asset = [&](const QByteArray &name, int expectedStatus) {
        return client.send("GET /transfer/" + name + " HTTP/1.1\r\nHost: " + client.host
                                   + "\r\n\r\n",
                           expectedStatus);
    };
    require(asset("kobalt-stacked-horizontal-bare.svg", 200).contains("<svg"),
            "Missing bundled Kobalt logo");
    for (const auto *name : { "IBMPlexSans-Regular.ttf", "IBMPlexSans-Medium.ttf",
                              "IBMPlexMono-Medium.ttf", "InstrumentSerif-Regular.ttf" })
        require(page.contains(QByteArray("/transfer/") + name)
                        && asset(name, 200).startsWith(QByteArray::fromHex("00010000")),
                "Missing bundled transfer typeface");
    asset("unknown.ttf", 404);
    QStringList expected{ ".kepub.epub" };
    for (const auto &suffix : kobalt::BookProviders::builtIn().extensions())
        expected.append('.' + suffix);
    auto allowed = localBookExtensions();
    require(page.contains("data-extensions=\"" + allowed.join(',').toUtf8() + "\"")
                    && page.contains("accept=\"" + allowed.join(',').toUtf8() + ",.zip,")
                    && page.contains("application/epub+zip") && page.contains("application/zip"),
            "Browser picker hints must not broaden the receiver's allowlist");
    require(page.contains("data-limit=\"200000000\"") && page.contains("files.dataset.limit"),
            "Report the receiver limit to the browser");
    expected.sort();
    allowed.sort();
    require(expected == allowed, "Review the transfer allowlist when built-in book formats change");
    client.send("GET / HTTP/1.1\r\nHost: other\r\n\r\n", 403);
    client.send("GET / HTTP/1.1\r\nHost: kobalt.local\r\n\r\n", 403);
    client.send(client.headers("pair", "Origin: " + state.url.toLatin1() + "\r\n" + client.auth())
                        + "\r\n",
                200);
    client.send(client.headers("pair", "Origin: http://other\r\n" + client.auth()) + "\r\n", 403);
    client.send(client.headers("pair", "X-Kobalt-Code: invalid\r\n\r\n"), 403);
    require(client.send(
                    client.headers("pair", "X-Kobalt-Code: " + state.code.toLatin1() + "\r\n\r\n"),
                    200)
                    == client.token,
            "Manual pairing did not match QR link");
    require(client.send(client.headers("pair", client.auth()) + "\r\n", 200) == client.token,
            "QR pairing failed");
    client.send(client.headers("status") + "\r\n", 403);
    require(client.send(client.headers("status", client.auth()) + "\r\n", 200) == "connected",
            "A paired browser could not check the session");
    require(page.contains("IntersectionObserver") && page.contains("Send books to Kobalt")
                    && page.contains("Search this folder"),
            "Browser must offer lazy covers, search and copies");
    require(page.contains("Your e-reader has disconnected.") && page.contains("Reconnecting"),
            "Missing browser connection feedback");
    client.send(client.headers("upload") + "\r\n", 403);
    client.send(client.upload("a.epub", 200000001), 413);
    kobalt::setMemorySampleProvider([] { return kobalt::MemorySample{ 500000, 100007 }; });
    require(client.send(client.upload("large.markdown", 1025), 413).contains("memory"),
            "Reject Markdown above the live budget before requesting its body");
    kobalt::setMemorySampleProvider({});
    client.send(client.upload("a.epub", 0), 400);
    client.send(client.upload("..%2Foutside.epub", 1), 400);
    client.send(client.upload("%00.epub", 1), 400);
    client.send(client.upload("converted.txt.epub", 1), 400);
    client.send(client.upload("a.pdf", 1), 400);
    client.send(client.upload("a.zip", 1), 400);
    client.send(client.upload("a.fb2.zip.exe", 1), 400);
    const auto staging = folder + "/.kobalt-transfer";
    require(QDir().mkpath(staging), "Could not create staging fixture");
    QFile orphan(staging + "/upload-aB59cp.part");
    QFile unrelated(folder + "/.kobalt-transfer-backup.part");
    require(orphan.open(QIODevice::WriteOnly) && unrelated.open(QIODevice::WriteOnly),
            "Could not create interrupted upload");
    orphan.close();
    unrelated.close();
    client.send(client.upload("a.epub", 4) + "oops", 422);
    require(!orphan.exists() && unrelated.remove(), "Recovery must only remove staged uploads");
    client.send(client.upload("a.fb2", 4) + "oops", 422);
    client.send(client.upload("a.fb2.zip", book.size()) + book, 422);
    client.send(client.upload("a.txt", book.size()) + book, 422);
    const auto legacy = QByteArray("<?xml version='1.0' encoding='windows-1251'?>")
            + "<FictionBook><body><section><p>" + QByteArray(700, '\xca')
            + "</p></section></body></FictionBook>";
    const auto zipped = kobalt::test::zipFixture::zip(
            { { "book.fb2",
                QByteArray("<FictionBook><body><section><p>") + QByteArray(2048, 'a')
                        + "</p></section></body></FictionBook>" } },
            {}, true);
    kobalt::setMemorySampleProvider([] { return kobalt::MemorySample{ 500000, 100007 }; });
    require(client.send(client.upload("a.fb2", legacy.size()) + legacy, 413).contains("memory")
                    && client.send(client.upload("a.fb2.zip", zipped.size()) + zipped, 413)
                               .contains("memory"),
            "Expanded documents must report memory pressure instead of invalid content");
    kobalt::setMemorySampleProvider({});
    require(files(folder).isEmpty() && files(staging).isEmpty(),
            "Rejected upload left a file behind");

    const auto name = QString::fromUtf8("Téster one.kepub.epub");
    const auto request = client.upload(QUrl::toPercentEncoding(name), book.size());
    auto identified = request;
    identified.replace("X-Kobalt-Name:",
                       "X-Kobalt-Upload: 0123456789abcdef0123456789abcdef\r\nX-Kobalt-Name:");
    require(client.send(identified + book, 201) == name.toUtf8(), "Name did not survive upload");
    require(client.send(identified + book, 201) == name.toUtf8() && files(folder).size() == 1,
            "Retry after a lost response must return the original receipt");
    until([&] { return state.received == 1; });
    require(state.bytes == book.size() && state.receiving.isEmpty(), "Incorrect transfer state");
    require(client.send(request + book, 200) == name.toUtf8(), "Repeat was not skipped");
    require(client.send(client.upload("renamed.epub", book.size()) + book, 200) == name.toUtf8()
                    && files(folder).size() == 1 && files(staging).isEmpty(),
            "Renaming a book should not create a second copy");
    // Change the ZIP modification time without changing the file size.
    auto revised = book;
    revised[10] = char(book.at(10) ^ 1);
    const auto second = QString::fromUtf8("Téster one (2).kepub.epub");
    require(client.send(request + revised, 201) == second.toUtf8(), "Revision was not renamed");
    until([&] { return state.received == 2; });
    require(readFile(folder + '/' + name) == book && readFile(folder + '/' + second) == revised,
            "A revision must not replace the original");

    const auto watch = [](const Client &peer, QTcpSocket &socket) {
        peer.open(socket, peer.headers("status", peer.auth()) + "X-Kobalt-Watch: 1\r\n\r\n");
        QByteArray start;
        until([&] {
            start += socket.readAll();
            return start.contains("\r\n\r\nconnected\n");
        });
        require(start.startsWith("HTTP/1.1 200") && start.contains("Cache-Control: no-store"),
                "Invalid heartbeat stream");
    };
    client.send(client.headers("status", "X-Kobalt-Watch: 1\r\n\r\n"), 403);
    QTcpSocket tab, otherTab;
    watch(client, tab);
    watch(client, otherTab);
    QTcpSocket partial;
    client.open(partial, request + book.left(12));
    until([&] { return state.receiving == name; });
    client.send(client.upload("second.epub", 2), 409);
    const auto previousUpload = state.uploadActive;
    partial.abort();
    until([&] { return state.receiving.isEmpty(); });
    require(files(folder).size() == 2 && files(staging).isEmpty(),
            "Disconnect left a partial file");

    client.open(partial, request + book.left(12));
    until([&] { return state.receiving == name; });
    require(previousUpload && !previousUpload->exchange(false) && state.uploadActive
                    && state.uploadActive->exchange(false),
            "Only the current upload can be terminated");
    server.stop(TransferServer::StopReason::EndedByUser);
    until([&] {
        return state.stopped && tab.state() == QAbstractSocket::UnconnectedState
                && otherTab.state() == QAbstractSocket::UnconnectedState;
    });
    require(tab.readAll().endsWith("ended\n") && otherTab.readAll().endsWith("ended\n"),
            "Notify all paired tabs when terminating an upload");
    require(state.received == 2 && state.bytes == book.size() * 2 && files(folder).size() == 2
                    && files(staging).isEmpty(),
            "Stopping during transfer did not preserve the completed batch");
    // A previous session's books and existing files are in scope. The
    // browser must not cause a metadata scan or generate missing previews.
    const auto write = [&](const QString &fileName, const QByteArray &data) {
        QFile file(folder + '/' + fileName);
        require(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(),
                "Cannot prepare transfer folder");
    };
    require(QDir(folder).mkdir("shelf"), "Create a nested shelf");
    write("shelf/other.txt", "Nested");
    write(".hidden.txt", "Hidden");
    write("incomplete.part.txt", "Partial");
    write("partial.epub.part", "Partial");
    write("settings.json", "{}");
    const QByteArray earlier(190000, 'w');
    write("earlier.txt", earlier);
    require(QFile::link(folder + "/earlier.txt", folder + "/shortcut.txt"), "Create link");
    const QString cover = directory.path() + "/cover.png";
    QImage cached(8, 12, QImage::Format_RGB32);
    cached.fill(Qt::black);
    require(cached.save(cover), "Prepare cached thumbnail");
    TransferCatalog catalog;
    TransferCatalog::Entry entry;
    const QFileInfo original(folder + '/' + name);
    entry.title = "An indexed book";
    entry.author = "Author";
    entry.cover = cover;
    entry.size = original.size();
    entry.modified = original.lastModified().toMSecsSinceEpoch();
    catalog.entries.insert(original.filePath(), entry);
    catalog.entries.insert(folder + "/earlier.txt", entry); // stale metadata
    std::atomic_int lookups{ 0 };
    catalog.lookup = [&](const QString &path, TransferCatalog::Entry &metadata) {
        ++lookups;
        if (path == folder + "/earlier.txt")
            metadata.author = "Indexed by device";
    };
    std::atomic_int cacheReads{ 0 };
    catalog.cachedCover = [&](const QString &, qint64, qint64) {
        ++cacheReads;
        return QImage();
    };
    state = {};
    server.start("127.0.0.1", folder, {}, catalog);
    until([&] { return !state.url.isEmpty(); });
    const Client next(state);
    require(next.token != client.token, "New session reused credentials");
    next.send(next.headers("pair", client.auth()) + "\r\n", 403);
    for (int i = 0; i < 4; ++i)
        next.send(next.headers("pair", "X-Kobalt-Code: invalid\r\n\r\n"), i == 3 ? 429 : 403);
    next.send(next.headers("pair", next.auth()) + "\r\n", 200);
    const auto get = [&](const QByteArray &route, const QString &file, int status) {
        return next.send(next.headers(route, next.auth())
                                 + "X-Kobalt-Name: " + QUrl::toPercentEncoding(file) + "\r\n\r\n",
                         status);
    };
    for (const auto *route : { "books", "thumbnail", "download" })
        next.send(next.headers(route) + "\r\n", 403);
    require(!lookups.load(), "Private metadata requires permission and pairing");
    const auto browse = [&](const QString &query) {
        return QJsonDocument::fromJson(get("books", query, 200)).object();
    };
    const auto rows = browse({})["items"].toArray();
    require(rows.size() == 4 && rows.first().toObject()["name"] == "shelf" && !cacheReads.load(),
            "List folders first without reading covers");
    const auto scanned = lookups.load();
    require(browse(R"({"path":"shelf"})")["total"] == 1
                    && browse(R"({"scope":"all","q":"other"})")["total"] == 1
                    && browse(R"({"q":"other"})")["total"] == 0 && scanned == lookups.load(),
            "Search the selected scope without rescanning");
    require(get("download", "shelf/other.txt", 200) == "Nested", "Nested book copy");
    bool indexed = false, plain = false;
    for (const auto &value : rows) {
        const auto row = value.toObject();
        if (row.value("name") == name)
            indexed = row.value("title") == entry.title && row.value("author") == entry.author
                    && row.value("format") == "KEPUB.EPUB";
        if (row.value("name") == "earlier.txt")
            plain = row.value("title").toString().isEmpty()
                    && row.value("author") == "Indexed by device"
                    && row.value("size").toInt() == earlier.size();
    }
    require(indexed && plain, "Use cached metadata only for the matching file");
    require(!QImage::fromData(get("thumbnail", name, 200), "PNG").isNull() && !cacheReads.load(),
            "Use the existing Library thumbnail first");
    get("thumbnail", "earlier.txt", 404);
    require(cacheReads.load() == 1, "A cache miss should fall back to a format icon");
    const auto before = lookups.load();
    for (const auto *outside :
         { "../earlier.txt", "shelf/../earlier.txt", ".hidden.txt", "shortcut.txt", "settings.json",
           "partial.epub.part", "incomplete.part.txt" }) {
        get("download", outside, 404);
        get("thumbnail", outside, 404);
    }
    require(cacheReads.load() == 1 && lookups.load() == before,
            "Do not query caches outside the selected folder");
    require(get("download", name, 200) == book && get("download", "earlier.txt", 200) == earlier,
            "Download the complete, unchanged original");
    require(state.received == 0 && readFile(folder + "/earlier.txt") == earlier,
            "Downloads must not trigger an import or change the book");
    const QByteArray updated = "Revised text for individual download";
    write("earlier.txt", updated);
    get("download", "earlier.txt", 404);
    browse({});
    require(get("download", "earlier.txt", 200) == updated,
            "Browsing after a stale download should expose the changed book");
    const auto upload = [&](const QByteArray &filename, const QByteArray &data) {
        return next.send(next.upload(filename, data.size()) + data, 201);
    };
    const auto beforeUpload = lookups.load();
    upload("notes.TXT", "Привіт");
    require(browse(R"({"q":"notes.TXT"})")["total"] == 1 && lookups.load() == beforeUpload + 1,
            "Published uploads refresh the snapshot");
    upload("read.md", "# Heading");
    upload("read.markdown", "# Another heading");
    const QByteArray fb2 =
            "<FictionBook><body><section><p>Книга</p></section></body></FictionBook>";
    kobalt::setMemorySampleProvider([] { return kobalt::MemorySample{ 500000, 104096 }; });
    const auto longBook = QByteArray("<FictionBook><body><section>")
            + QByteArray("<p>Глава</p>").repeated(40000) + "</section></body></FictionBook>";
    QBuffer cancelledSource;
    cancelledSource.setData(longBook);
    const std::atomic_bool cancelled{ true };
    require(cancelledSource.open(QIODevice::ReadOnly)
                    && inspectTransferBook(cancelledSource, "long.fb2", &cancelled)
                            != kobalt::BookPreview::Result::Ok
                    && cancelledSource.pos() == 0,
            "Cancelled upload must stop before reading the book");
    upload("long.fb2", longBook);
    upload("long.fb2.zip", kobalt::test::zipFixture::zip({ { "long.fb2", longBook } }, {}, true));
    kobalt::setMemorySampleProvider({});
    upload("book.fb2", fb2);
    upload("book.FB2.Zip", kobalt::test::zipFixture::zip({ { "book.fb2", fb2 } }, {}, true));
    const auto revision = kobalt::test::zipFixture::zip({ { "revision.fb2", fb2 } });
    require(upload("book.FB2.Zip", revision) == "book (2).FB2.Zip"
                    && readFile(folder + "/book (2).FB2.Zip") == revision,
            "FB2 ZIP collision split the compound extension");
    server.stop();
    until([&] { return state.stopped; });
    state = {};
    server.start("127.0.0.1", folder);
    until([&] { return !state.url.isEmpty(); });
    const Client fresh(state);
    fresh.send(fresh.headers("books", next.auth()) + "\r\n", 403);
    fresh.send(fresh.headers("books", fresh.auth()) + "\r\n", 200);
    QTcpSocket interrupted;
    watch(fresh, interrupted);
    server.stop();
    until([&] {
        return state.stopped && interrupted.state() == QAbstractSocket::UnconnectedState;
    });
    require(!interrupted.readAll().contains("ended"), "Network loss is not an intentional end");
    require(QDir(folder).mkdir("Empty"), "Create empty folder");
    require(QDir(folder).mkpath("Alpha/inside") && QDir(folder).mkdir("Beta")
                    && QDir(folder).mkdir("Slow"),
            "Create archive fixtures");
    write("Alpha/inside/Read.txt", "Inside");
    write("Beta/Read.txt", "Sibling");
    for (int i = 0; i < 48; ++i)
        write(QString("Slow/%1.txt").arg(i), earlier);
    for (int i = 0; i < 3000; ++i)
        write(QString("shelf/%1.txt").arg(i), "Book");
    state = {};
    catalog.booksDirectory = folder;
    server.start("127.0.0.1", folder + "/Kobalt", {}, catalog);
    until([&] { return !state.url.isEmpty(); });
    const Client large(state);
    const auto pageOf = [&](const QString &query) {
        return QJsonDocument::fromJson(
                       large.send(large.headers("books", large.auth()) + "X-Kobalt-Name: "
                                          + QUrl::toPercentEncoding(query) + "\r\n\r\n",
                                  200))
                .object();
    };
    QTcpSocket scanning;
    large.open(scanning, large.headers("books", large.auth()) + "\r\n");
    large.send(large.headers("status", large.auth()) + "\r\n", 200);
    const auto firstPage = pageOf(R"({"path":"shelf"})");
    require(firstPage["root"] == "Books" && firstPage["pages"] == 61
                    && firstPage["items"].toArray().size() == 50,
            "Public Books pagination");
    const auto indexedCount = lookups.load();
    require(pageOf(R"({"path":"shelf","limit":25,"page":121})")["items"].toArray().size() == 1
                    && pageOf(R"({"scope":"all","sort":"size","desc":1,"limit":100})")["items"]
                                    .toArray()
                                    .size()
                            == 100
                    && indexedCount == lookups.load(),
            "Changing pages must reuse the snapshot");
    require(pageOf(R"({"page":2})")["hasFolders"].toBool() && !firstPage["hasFolders"].toBool()
                    && page.contains("Download folder (.zip)") && page.contains("Select folders"),
            "Folder actions reflect the directory, independent of the page");
    const auto prepare = [&](const QByteArray &paths, int status = 200) {
        return large.send(large.headers("archive", large.auth()) + "Content-Length: "
                                  + QByteArray::number(paths.size()) + "\r\n\r\n" + paths,
                          status);
    };
    const auto fetch = [&](const QByteArray &ticket) {
        return "GET /folder.zip?" + ticket + " HTTP/1.1\r\nHost: " + large.host + "\r\n\r\n";
    };
    large.send(large.headers("archive") + "\r\n", 403);
    large.send(fetch(large.token), 403);
    prepare(R"(["shelf","shelf"])", 400);
    prepare(R"(["","shelf"])", 400);
    prepare(R"(["../shelf"])", 400);
    prepare(R"(["earlier.txt"])", 400);
    prepare(R"(["Empty"])", 404);
    const auto ticket = prepare(R"(["shelf"])");
    require(ticket.size() == 32 && ticket != large.token, "One-time archive link");
    const auto archive = large.send(fetch(ticket), 200);
    require(archive.startsWith("PK\003\004") && archive.contains("shelf/other.txt")
                    && archive.contains("Nested") && !archive.contains("earlier.txt")
                    && archive.count("PK\001\002") == 3001
                    && archive.right(22).startsWith("PK\005\006"),
            "Stream all selected books across pages");
    large.send(fetch(ticket), 403);
    const auto statusOf = [&](const QByteArray &key) {
        return large.send(large.headers("archive-status", large.auth()) + "X-Kobalt-Name: " + key
                                  + "\r\n\r\n",
                          200);
    };
    require(statusOf(ticket) == "sent", "Finish the native download");
    prepare(R"(["shelf","Alpha/inside"])", 400);
    const auto selected = prepare(R"(["Alpha","Beta"])");
    prepare(R"(["shelf"])", 409);
    const auto pairZip = large.send(fetch(selected), 200);
    require(pairZip.contains("Alpha/inside/Read.txt") && pairZip.contains("Beta/Read.txt")
                    && pairZip.count("PK\001\002") == 2,
            "Sibling selection preserves nested paths");
    QBuffer zipBuffer;
    zipBuffer.setData(pairZip);
    kobalt::ZipResource member;
    require(zipBuffer.open(QIODevice::ReadOnly)
                    && member.open(zipBuffer, "Alpha/inside/Read.txt", 1024)
                    && member.next() == "Inside" && member.finished() && member.valid(),
            "Verify STORE payload and CRC");
    const auto rootZip = large.send(fetch(prepare(R"([""])")), 200);
    require(rootZip.contains("Books/shelf/other.txt") && rootZip.contains("Books/earlier.txt")
                    && !rootZip.contains("Books/.hidden.txt")
                    && !rootZip.contains("Books/shortcut.txt")
                    && !rootZip.contains("Books/incomplete.part.txt")
                    && rootZip.right(22).startsWith("PK\005\006"),
            "Root archive must include all eligible books and no hidden or partial files");
    require(lookups.load() == indexedCount + 3001 + 2 + firstPage["books"].toInt(),
            "Only recheck selected books without another catalogue scan");
    const auto failed = prepare(R"(["Beta"])");
    const QByteArray changed = "Changed since listing";
    write("Beta/Read.txt", changed);
    require(!large.send(fetch(failed), 200).contains("PK\005\006")
                    && statusOf(failed).contains("Beta/Read.txt"),
            "Report a changed file instead of completing a partial archive");
    const auto refreshed = pageOf(R"({"path":"Beta"})")["items"].toArray();
    require(refreshed.size() == 1 && refreshed.first().toObject()["size"].toInt() == changed.size(),
            "Browsing after a failed archive must refresh the changed file");
    const auto recovered = prepare(R"(["Beta"])");
    const auto recoveredZip = large.send(fetch(recovered), 200);
    require(recoveredZip.contains(changed) && recoveredZip.right(22).startsWith("PK\005\006")
                    && statusOf(recovered) == "sent",
            "The same session can archive the changed file after refreshing");
    if (::geteuid() != 0) {
        QFile unreadable(folder + "/Beta/Read.txt");
        const auto permissions = unreadable.permissions();
        const auto missingAccess = prepare(R"(["Beta"])");
        require(unreadable.setPermissions({}) && !unreadable.open(QIODevice::ReadOnly),
                "Remove access to a queued book");
        require(!large.send(fetch(missingAccess), 200).contains("PK\005\006")
                        && statusOf(missingAccess).contains("Beta/Read.txt"),
                "Report an unreadable book instead of completing a partial archive");
        require(unreadable.setPermissions(permissions), "Restore access to the queued book");
        const auto retry = prepare(R"(["Beta"])");
        const auto restored = large.send(fetch(retry), 200);
        require(restored.contains(changed) && restored.right(22).startsWith("PK\005\006")
                        && statusOf(retry) == "sent",
                "The same session can archive the book after access is restored");
    }
    QTcpSocket blocked;
    blocked.setReadBufferSize(1);
    const auto slow = prepare(R"(["Slow"])");
    large.open(blocked, fetch(slow));
    require(blocked.waitForReadyRead(3000), "Stream starts before reading entire library");
    prepare(R"(["Alpha"])", 409);
    large.send(large.headers("status", large.auth()) + "\r\n", 200);
    // The first upload creates Books/Kobalt and invalidates the live snapshot.
    large.send(large.upload("new.txt", 3) + "New", 201);
    write("Beta/Invalid.txt", QByteArray(65535, 'a') + QByteArray::fromHex("edfefe"));
    blocked.setReadBufferSize(0);
    QByteArray duringUpload;
    while (blocked.state() == QAbstractSocket::ConnectedState) {
        blocked.waitForReadyRead(5000);
        duringUpload += blocked.readAll();
        require(blocked.error() != QAbstractSocket::SocketTimeoutError, "Archive stalled");
    }
    require(duringUpload.count("PK\001\002") == 48
                    && duringUpload.right(22).startsWith("PK\005\006") && statusOf(slow) == "sent",
            "A new upload must not invalidate an active archive");
    require(pageOf(R"({"path":"Kobalt"})")["total"] == 1, "Refresh after snapshot invalidation");
    const auto invalid = prepare(R"(["Beta"])");
    require(!large.send(fetch(invalid), 200).contains("Beta/Invalid.txt")
                    && statusOf(invalid).contains("Beta/Invalid.txt"),
            "Do not expose a malformed document before validation finishes");
    blocked.setReadBufferSize(1);
    const auto cancelledZip = prepare(R"(["Slow"])");
    large.open(blocked, fetch(cancelledZip));
    require(blocked.waitForReadyRead(3000), "Start cancellable archive");
    blocked.abort();
    until([&] { return statusOf(cancelledZip) != "pending"; });
    const auto interruptedZip = prepare(R"(["Slow"])");
    large.open(blocked, fetch(interruptedZip));
    require(blocked.waitForReadyRead(3000), "Release the slot on client disconnect");
    QTcpSocket idleTab;
    watch(large, idleTab);
    server.stop(TransferServer::StopReason::EndedByUser);
    until([&] { return state.stopped && idleTab.state() == QAbstractSocket::UnconnectedState; });
    require(idleTab.readAll().endsWith("ended\n"), "Idle session end must notify the browser");
    // A private transfer must stay inside its selected shelf even when a
    // public session on the same reader previously used the wider Books root.
    const auto privateShelf = directory.path() + "/.adds/kobalt/books";
    require(QDir().mkpath(privateShelf), "Create an independent private shelf");
    const QByteArray privatePassage = "A passage in the private shelf.";
    QFile privateBook(privateShelf + "/Private sentinel.txt");
    require(privateBook.open(QIODevice::WriteOnly)
                    && privateBook.write(privatePassage) == privatePassage.size(),
            "Seed an independent private passage");
    privateBook.close();
    const auto beforePrivate = lookups.load();
    state = {};
    server.start("127.0.0.1", privateShelf);
    until([&] { return state.stopped || !state.url.isEmpty(); });
    require(!state.failed, "Start private transfer");
    const Client privateClient(state);
    const auto privatePage =
            QJsonDocument::fromJson(
                    privateClient.send(
                            privateClient.headers("books", privateClient.auth()) + "\r\n", 200))
                    .object();
    const auto privateItems = privatePage["items"].toArray();
    require(privateItems.size() == 1
                    && privateItems.first().toObject()["name"] == "Private sentinel.txt",
            "The private listing exposes only its selected shelf");
    const auto privateTicket =
            privateClient.send(privateClient.headers("archive", privateClient.auth())
                                       + "Content-Length: 4\r\n\r\n[\"\"]",
                               200);
    const auto privateZip =
            privateClient.send("GET /folder.zip?" + privateTicket
                                       + " HTTP/1.1\r\nHost: " + privateClient.host + "\r\n\r\n",
                               200);
    QBuffer privateBuffer;
    privateBuffer.setData(privateZip);
    kobalt::ZipResource privateMember;
    require(privateBuffer.open(QIODevice::ReadOnly)
                    && privateMember.open(privateBuffer, "Kobalt/Private sentinel.txt", 1024)
                    && privateMember.next() == privatePassage && privateMember.finished()
                    && privateMember.valid() && privateZip.count("PK\001\002") == 1
                    && lookups.load() == beforePrivate,
            "The private ZIP contains only its book and skips public metadata lookup");
    server.stop();
    until([&] { return state.stopped; });
    for (int i = 0; i < 10; ++i) {
        state = {};
        server.start("127.0.0.1", folder);
        server.stop();
        until([&] { return state.stopped; });
    }
}
