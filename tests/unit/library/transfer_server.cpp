#include "library/transfer_server.h"
#include "library/book_metadata.h"
#include "publication/whole_book_memory.h"
#include "support/main_thread.h"
#include "check.h"
#include "../publication/zip_fixture.h"
#include <QCoreApplication>
#include <QBuffer>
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
          port(QUrl(state.url).port())
    {
        require(host.startsWith("127.0.0.1:") && token.size() == 32 && state.code.size() == 4,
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
} // namespace

// Exercise a real loopback session, including server refusal, publish and USB-style cancellation.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    require(argc == 2, "Expected a test EPUB");
    const auto book = readFile(QString::fromLocal8Bit(argv[1]));
    QTemporaryDir directory;
    require(directory.isValid(), "Could not allocate transfer directory");
    const auto folder = QDir(directory.path()).canonicalPath() + "/Books/Kobalt";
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
    require(!probe.listen(QHostAddress::LocalHost, 8080),
            "Preferred port was available but unused");
    TransferStatus other;
    TransferServer fallback;
    fallback.changed = [&](const TransferStatus &next) { other = next; };
    fallback.start("127.0.0.1", directory.path() + "/Other");
    until([&] { return other.stopped || !other.url.isEmpty(); });
    require(!other.failed && QUrl(other.url).port() > 0 && QUrl(other.url).port() != 8080
                    && other.qrUrl.startsWith(other.url + "/#"),
            "Busy port did not select a working address");
    fallback.stop();
    until([&] { return other.stopped; });

    const auto page = client.send("GET / HTTP/1.1\r\nHost: " + client.host + "\r\n\r\n", 200);
    require(page.contains("<h1>Transfer Books</h1>") && !page.contains(client.token),
            "Public page missing or includes credential");
    require(page.contains("pattern=\"[0-9]{4}\"") && page.contains("maxlength=\"4\""),
            "Browser must accept four-digit PINs, including leading zeroes");
    QStringList expected{ ".kepub.epub" };
    for (const auto &suffix : kobalt::BookProviders::builtIn().extensions())
        expected.append('.' + suffix);
    auto allowed = localBookExtensions();
    require(page.contains("data-extensions=\"" + allowed.join(',').toUtf8() + "\"")
                    && page.contains("accept=\"" + allowed.join(',').toUtf8() + ",.zip,")
                    && page.contains("application/epub+zip") && page.contains("application/zip"),
            "Browser picker hints must not broaden the receiver's allowlist");
    require(page.contains("EPUB, KEPUB and more") && !page.contains("available memory"),
            "The upload page should give a short format summary");
    expected.sort();
    allowed.sort();
    require(expected == allowed, "Review the transfer allowlist when built-in book formats change");
    client.send("GET / HTTP/1.1\r\nHost: other\r\n\r\n", 403);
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

    QTcpSocket partial;
    client.open(partial, request + book.left(12));
    until([&] { return state.receiving == name; });
    client.send(client.upload("second.epub", 2), 409);
    partial.abort();
    until([&] { return state.receiving.isEmpty(); });
    require(files(folder).size() == 2 && files(staging).isEmpty(),
            "Disconnect left a partial file");

    client.open(partial, request + book.left(12));
    until([&] { return state.receiving == name; });
    server.stop();
    until([&] { return state.stopped; });
    require(state.received == 2 && state.bytes == book.size() * 2 && files(folder).size() == 2
                    && files(staging).isEmpty(),
            "Stopping during transfer did not preserve the completed batch");
    state = {};
    server.start("127.0.0.1", folder);
    until([&] { return !state.url.isEmpty(); });
    const Client next(state);
    require(next.token != client.token, "New session reused credentials");
    next.send(next.headers("pair", client.auth()) + "\r\n", 403);
    for (int i = 0; i < 4; ++i)
        next.send(next.headers("pair", "X-Kobalt-Code: invalid\r\n\r\n"), i == 3 ? 429 : 403);
    next.send(next.headers("pair", next.auth()) + "\r\n", 200);
    const auto upload = [&](const QByteArray &filename, const QByteArray &data) {
        return next.send(next.upload(filename, data.size()) + data, 201);
    };
    upload("notes.TXT", "Привіт");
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
    for (int i = 0; i < 10; ++i) {
        state = {};
        server.start("127.0.0.1", folder);
        server.stop();
        until([&] { return state.stopped; });
    }
}
