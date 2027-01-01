#include "transfer_server.h"
#include "book_metadata.h"
#include "transfer_page.h"
#include "publication/whole_book_memory.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QMap>
#include <QNetworkProxy>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryFile>
#include <QThread>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <sys/statvfs.h>
#if defined(__linux__)
#  include <sys/syscall.h>
#endif
#include <unistd.h>
#include <utility>
#include <zlib.h>

namespace kobalt::library {
namespace {
constexpr int maxHeader = 16 * 1024;
constexpr int blockSize = 64 * 1024;
constexpr qint64 maxBook = 200000000;
constexpr int idleTimeout = 10 * 60 * 1000;

QByteArray uploadPage()
{
    return QByteArray(transferPage)
            .replace("@EXTENSIONS@", localBookExtensions().join(',').toUtf8());
}

QString bookName(const QByteArray &encoded)
{
    const auto bytes = QByteArray::fromPercentEncoding(encoded);
    const auto name = QString::fromUtf8(bytes);
    if (bytes.size() > 240 || name.toUtf8() != bytes || name != name.trimmed()
        || name.startsWith('.') || name.endsWith(".txt.epub", Qt::CaseInsensitive)
        || bookExtensionStart(name) <= 0)
        return {};
    for (const auto c : name) {
        if (c.category() == QChar::Other_Control || QStringLiteral("/\\:*?\"<>|").contains(c))
            return {};
    }
    return name;
}

// The destination comes from the host, never from a browser. Do not follow
// symlinks left in a user-writable books directory.
bool mounted(const QString &path, const QString &root)
{
    if (root.isEmpty())
        return true;
    struct stat volume, parent;
    const auto target = QFile::encodeName(root);
    return path.startsWith(root + '/') && ::lstat(target.constData(), &volume) == 0
            && S_ISDIR(volume.st_mode) && ::stat((target + "/..").constData(), &parent) == 0
            && volume.st_dev != parent.st_dev && ::access(target.constData(), W_OK) == 0;
}

bool prepareDirectory(const QString &path, const QString &root)
{
    if (!QDir::isAbsolutePath(path) || QDir::cleanPath(path) != path || path == "/"
        || !mounted(path, root))
        return false;
    mainthread::blocking("transfer-directory");
    QString current = root;
    for (const auto &part : path.mid(root.size()).split('/', qt::skipEmptyParts)) {
        current += '/' + part;
        const QFileInfo entry(current);
        if (entry.isSymLink()
            || (!entry.isDir() && (part.startsWith('.') || !QDir().mkdir(current))))
            return false;
    }
    return true;
}

bool spaceAvailable(int file, qint64 length)
{
    struct statvfs space;
    if (::fstatvfs(file, &space) || !space.f_frsize || (space.f_flag & ST_RDONLY))
        return false;
    const quint64 required = length + 4 * 1024 * 1024;
    return required / space.f_frsize + 1 <= space.f_bavail;
}

// Prefer atomic no-replace. On older kernels without renameat2, reserve an
// unused name even on FAT (no hard links, case insensitive).
// The staged book and its destination share a filesystem, so no copy fallback.
QString publish(QTemporaryFile &file, const QString &directory, const QString &name,
                const std::atomic_bool &cancelled)
{
    mainthread::blocking("transfer-publish");
    const auto source = QFile::encodeName(file.fileName());
    file.close();
    if (file.error() != QFileDevice::NoError)
        return {};
    const int split = bookExtensionStart(name);
    for (int i = 1; i <= 9999; ++i) {
        if (cancelled.load())
            return {};
        const auto candidate =
                i == 1 ? name : name.left(split) + QString(" (%1)").arg(i) + name.mid(split);
        const auto target = QFile::encodeName(directory + '/' + candidate);
#if defined(SYS_renameat2)
        constexpr unsigned noReplace = 1;
        if (cancelled.load())
            return {};
        if (::syscall(SYS_renameat2, AT_FDCWD, source.constData(), AT_FDCWD, target.constData(),
                      noReplace)
            == 0) {
            file.setAutoRemove(false);
            return candidate;
        }
        if (errno == EEXIST)
            continue;
        if (errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP)
            return {};
#endif
        struct Reservation
        {
            int fd;

            ~Reservation()
            {
                if (fd >= 0)
                    ::close(fd);
            }
        } reservation{ ::open(target.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600) };

        if (reservation.fd < 0) {
            if (errno == EEXIST)
                continue;
            return {};
        }
        if (cancelled.load() || ::rename(source.constData(), target.constData())) {
            ::unlink(target.constData());
            return {};
        }
        file.setAutoRemove(false);
        return candidate;
    }
    return {};
}

using Headers = QMap<QByteArray, QByteArray>;

struct Session
{
    Session(QString folder, QString mount, const std::atomic_bool &cancel,
            std::function<void(const TransferStatus &)> callback)
        : directory(std::move(folder)),
          requiredMount(std::move(mount)),
          cancelled(cancel),
          notify(std::move(callback))
    {
    }

    const QString directory, requiredMount;
    const std::atomic_bool &cancelled;
    std::function<void(const TransferStatus &)> notify;
    TransferStatus status;
    QByteArray token;
    QTimer idle;
    QElapsedTimer pinWindow;
    int attempts = 0;
    int clients = 0;

    struct Receipt
    {
        QString name, saved;
        qint64 size;
    };

    QMap<QByteArray, Receipt> receipts;
    QMultiMap<quint32, QString> completed;

    // A checksum only selects candidates. Confirm every byte against the
    // file still on disk, including when a book was renamed by the sender.
    QString duplicate(QFile &incoming, quint32 crc, qint64 size) const
    {
        for (const auto &name : completed.values(crc)) {
            if (cancelled.load())
                break;
            const QFileInfo info(directory + '/' + name);
            if (info.isSymLink() || !info.isFile() || info.size() != size)
                continue;
            QFile previous(info.filePath());
            if (!previous.open(QIODevice::ReadOnly) || !incoming.seek(0))
                continue;
            qint64 left = size;
            while (left && !cancelled.load()) {
                const auto count = qMin<qint64>(left, blockSize);
                const auto bytes = previous.read(count);
                if (bytes.size() != count || incoming.read(count) != bytes)
                    break;
                left -= count;
            }
            if (!left)
                return name;
        }
        return {};
    }

    // One worker owns this staging folder. Never sweep the user's books directory.
    bool cleaned = false;

    bool prepareStaging(const QString &path)
    {
        if (!prepareDirectory(directory, requiredMount))
            return false;
        const QFileInfo entry(path);
        if (entry.isSymLink() || (!entry.isDir() && !QDir().mkdir(path)))
            return false;
        if (!cleaned) {
            QDirIterator entries(path, { QStringLiteral("upload-??????.part") },
                                 QDir::Files | QDir::Hidden | QDir::NoSymLinks
                                         | QDir::CaseSensitive);
            while (!cancelled.load() && entries.hasNext())
                QFile::remove(entries.next());
            cleaned = true;
        }
        return !cancelled.load();
    }

    bool pair(const QByteArray &code)
    {
        if (!pinWindow.isValid() || pinWindow.elapsed() >= 60000) {
            attempts = 0;
            pinWindow.start();
        }
        if (attempts >= 5)
            return false;
        ++attempts;
        return code == status.code.toLatin1();
    }

    bool listen(QTcpServer &listener, const QString &ipv4);
};

// A single HTTP/1.1 request per socket. The worker's event loop owns every
// connection and the sole in-progress upload, including its temporary file.
class Request final : public QObject
{
public:
    Request(Session &session, QTcpSocket *client, QObject *parent)
        : QObject(parent), session(session), socket(client)
    {
        ++session.clients;
        socket->setParent(this);
        socket->setReadBufferSize(blockSize);
        deadline.setSingleShot(true);
        deadline.start(10000);
        connect(&deadline, &QTimer::timeout, this, [this] { socket->abort(); });
        connect(socket, &QTcpSocket::disconnected, this, [this] {
            release();
            deleteLater();
        });
        connect(socket, &QTcpSocket::readyRead, this, [this] { read(); });
        if (socket->bytesAvailable())
            read();
    }

    ~Request() override
    {
        --session.clients;
        release();
    }

private:
    Session &session;
    QTcpSocket *socket;
    QTimer deadline;
    QByteArray header, uploadId;
    QString replay;
    std::unique_ptr<QTemporaryFile> file;
    qint64 remaining = 0, fileBytes = 0, sinceSpaceCheck = 0;
    quint32 crc = 0;
    bool answered = false;

    void release()
    {
        if (!file && replay.isEmpty())
            return;
        replay.clear();
        mainthread::blocking("transfer-close");
        file.reset();
        session.status.receiving.clear();
        session.notify(session.status);
    }

    void reply(const QByteArray &result, const QByteArray &body, bool html = false)
    {
        answered = true;
        release();
        deadline.start(10000);
        socket->write("HTTP/1.1 " + result
                      + "\r\nContent-Length: " + QByteArray::number(body.size())
                      + "\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
                        "Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; "
                        "style-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; "
                        "base-uri 'none'; form-action 'none'\r\n"
                        "X-Content-Type-Options: nosniff\r\nConnection: close\r\nContent-Type: "
                      + (html ? "text/html" : "text/plain") + "; charset=utf-8\r\n\r\n");
        socket->write(body);
        socket->disconnectFromHost();
    }

    void begin(const QByteArray &raw)
    {
        const auto lines = raw.split('\n');
        const auto first = lines.first().trimmed();
        Headers headers;
        for (int i = 1; i < lines.size(); ++i) {
            const auto &line = lines.at(i);
            const int colon = int(line.indexOf(':'));
            const auto key = line.left(colon).toLower();
            if (colon < 1 || key.trimmed() != key || headers.contains(key))
                return reply("400 Bad Request", "Invalid request.");
            headers.insert(key, line.mid(colon + 1).trimmed());
        }
        const auto host = session.status.url.toLatin1().mid(7);
        if (headers.value("host") != host
            || (headers.contains("origin")
                && headers.value("origin") != session.status.url.toLatin1()))
            return reply("403 Forbidden", "Use the address shown on your reader.");
        if (headers.contains("transfer-encoding"))
            return reply("400 Bad Request", "A file size is required.");
        if (first == "GET / HTTP/1.1")
            return reply("200 OK", uploadPage(), true);
        const bool pair = first == "POST /pair HTTP/1.1";
        const bool heartbeat = first == "POST /status HTTP/1.1";
        if (!pair && !heartbeat && first != "POST /upload HTTP/1.1")
            return reply("404 Not Found", "Not found.");
        const bool paired = headers.value("authorization") == "Bearer " + session.token;
        if (pair && !paired && !session.pair(headers.value("x-kobalt-code"))) {
            if (session.attempts >= 5)
                return reply("429 Too Many Requests", "Wait a minute before trying another PIN.");
            return reply("403 Forbidden", "Check the PIN on your reader.");
        }
        if (pair) {
            session.idle.start();
            return reply("200 OK", session.token);
        }
        if (!paired)
            return reply("403 Forbidden", "Open the current link on your reader.");
        // A browser left open must not extend the ten-minute session.
        if (heartbeat)
            return reply("200 OK", "connected");
        if (!session.status.receiving.isEmpty())
            return reply("409 Conflict", "Another book is transferring. Try again shortly.");
        bool ok = false;
        const auto length = headers.value("content-length");
        remaining = length.toLongLong(&ok);
        if (!ok || remaining <= 0 || QByteArray::number(remaining) != length)
            return reply("400 Bad Request", "Choose a nonempty book.");
        if (remaining > maxBook)
            return reply("413 Content Too Large", "Choose a book of 200 MB or less.");
        const auto name = bookName(headers.value("x-kobalt-name"));
        if (name.isEmpty())
            return reply("400 Bad Request", "Choose a supported book with a valid file name.");
        uploadId = headers.value("x-kobalt-upload");
        if (!uploadId.isEmpty()) {
            if (uploadId.size() != 32 || QByteArray::fromHex(uploadId).toHex() != uploadId)
                return reply("400 Bad Request", "Invalid upload identifier.");
            const auto prior = session.receipts.constFind(uploadId);
            if (prior != session.receipts.cend()) {
                if (prior->name != name || prior->size != remaining)
                    return reply("409 Conflict", "Upload details changed.");
                replay = prior->saved;
            } else if (session.receipts.size() >= 4096) {
                return reply("409 Conflict", "Start a new transfer on your reader.");
            }
        }
        if (replay.isEmpty()) {
            // Only standalone documents need to fit entirely in memory.
            const auto *provider = BookProviders::builtIn().resolve({ name });
            if (provider && provider->input == BookProvider::Input::Document
                && provider->id != "fb2" && remaining > documentByteBudget())
                return reply("413 Content Too Large",
                             "This document exceeds the reader's available memory.");
            const auto staging = session.directory + "/.kobalt-transfer";
            if (!session.prepareStaging(staging))
                return reply("500 Internal Server Error", "Cannot open the books folder.");
            file.reset(new QTemporaryFile(staging + "/upload-XXXXXX.part"));
            if (!file->open())
                return reply("500 Internal Server Error", "Cannot create a temporary file.");
            if (!spaceAvailable(file->handle(), remaining))
                return reply("507 Insufficient Storage", "Check free space on your reader.");
        }
        if (headers.value("expect").toLower() == "100-continue")
            socket->write("HTTP/1.1 100 Continue\r\n\r\n");
        session.status.receiving = name;
        session.notify(session.status);
        deadline.start(30000);
        session.idle.start();
    }

    void receive(const QByteArray &block)
    {
        if (block.isEmpty() || block.size() > remaining)
            return reply("400 Bad Request", "Unexpected upload size.");
        session.idle.start();
        deadline.start(30000);
        remaining -= block.size();
        // Drain a retried body before closing so the browser receives the reply.
        if (!replay.isEmpty()) {
            if (!remaining)
                reply("201 Created", replay.toUtf8());
            return;
        }
        mainthread::blocking("transfer-write");
        if (file->write(block) != block.size())
            return reply("507 Insufficient Storage", "Could not save this book.");
        crc = crc32(crc, reinterpret_cast<const Bytef *>(block.constData()), uInt(block.size()));
        sinceSpaceCheck += block.size();
        if (sinceSpaceCheck >= 4 * 1024 * 1024) {
            sinceSpaceCheck = 0;
            if (!spaceAvailable(file->handle(), remaining))
                return reply("507 Insufficient Storage", "Check free space on your reader.");
        }
        if (remaining)
            return;
        if (!file->flush() || ::fsync(file->handle()) || !file->seek(0))
            return reply("507 Insufficient Storage", "Could not save this book.");
        const auto result =
                inspectTransferBook(*file, session.status.receiving, &session.cancelled);
        if (session.cancelled.load())
            return;
        if (result == BookPreview::Result::Deferred)
            return reply("413 Content Too Large",
                         "This document exceeds the reader's available memory.");
        if (result != BookPreview::Result::Ok)
            return reply("422 Unprocessable Content",
                         "Choose a readable, DRM-free book in the selected format.");
        if (!mounted(session.directory, session.requiredMount))
            return reply("507 Insufficient Storage", "Storage is no longer available.");
        const auto match = session.duplicate(*file, crc, fileBytes);
        if (!match.isEmpty())
            return reply("200 OK", match.toUtf8());
        const auto saved =
                publish(*file, session.directory, session.status.receiving, session.cancelled);
        if (saved.isEmpty())
            return reply("500 Internal Server Error",
                         "Could not save this book. Try another name.");
        if (!uploadId.isEmpty())
            session.receipts.insert(uploadId,
                                    Session::Receipt{ session.status.receiving, saved, fileBytes });
        session.completed.insert(crc, saved);
        ++session.status.received;
        session.status.bytes += fileBytes;
        reply("201 Created", saved.toUtf8());
    }

    void read()
    {
        while (!answered && !session.cancelled.load() && socket->bytesAvailable() > 0) {
            if (file || !replay.isEmpty()) {
                receive(socket->read(blockSize));
                continue;
            }
            header += socket->read(maxHeader - header.size());
            const int split = int(header.indexOf("\r\n\r\n"));
            if (split < 0) {
                if (header.size() == maxHeader)
                    reply("431 Request Header Fields Too Large", "Request too large.");
                return;
            }
            begin(header.left(split));
            if (answered)
                return;
            fileBytes = remaining;
            if (header.size() > split + 4)
                receive(header.mid(split + 4));
            header.clear();
        }
    }
};

bool Session::listen(QTcpServer &listener, const QString &ipv4)
{
    const QHostAddress address(ipv4);
    if (address.protocol() != QAbstractSocket::IPv4Protocol || !address.toIPv4Address()
        || !mounted(directory, requiredMount))
        return false;
    QFile random("/dev/urandom");
    if (!random.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
        return false;
    const auto bytes = random.read(20);
    if (bytes.size() != 20)
        return false;
    token = bytes.left(16).toHex();
    const auto pin = bytes.right(4).toHex().toUInt(nullptr, 16) % 10000;
    status.code = QString("%1").arg(pin, 4, 10, QLatin1Char('0'));
    listener.setProxy(QNetworkProxy::NoProxy);
    listener.setMaxPendingConnections(8);
    if (!listener.listen(address, 8080)
        && (listener.serverError() != QAbstractSocket::AddressInUseError
            || !listener.listen(address, 0)))
        return false;
    status.url = QString("http://%1:%2").arg(address.toString()).arg(listener.serverPort());
    status.qrUrl = status.url + "/#" + QString::fromLatin1(token);
    QObject::connect(&listener, &QTcpServer::newConnection, &listener, [this, &listener] {
        while (auto *client = listener.nextPendingConnection()) {
            if (clients < 8 && !cancelled.load()) {
                new Request(*this, client, &listener);
            } else {
                client->abort();
                client->deleteLater();
            }
        }
    });
    idle.setSingleShot(true);
    QObject::connect(&idle, &QTimer::timeout, &listener, [this] {
        status.expired = true;
        QThread::currentThread()->quit();
    });
    idle.start(idleTimeout);
    notify(status);
    return true;
}
} // namespace

class TransferServer::Worker final : public QThread
{
public:
    Worker(TransferServer *owner, QString address, QString directory, QString mount)
        : owner(owner),
          address(std::move(address)),
          directory(std::move(directory)),
          requiredMount(std::move(mount))
    {
    }

    // Only read the GUI owner's guarded pointer in GUI-thread callbacks.
    QPointer<TransferServer> owner;
    std::atomic_bool cancelled{ false };
    TransferStatus result;

private:
    const QString address, directory, requiredMount;

    void run() override
    {
        Session session{ directory, requiredMount, cancelled, [this](const TransferStatus &status) {
                            qt::invoke(
                                    this,
                                    [this, status] {
                                        if (owner && !cancelled.load() && owner->changed)
                                            owner->changed(status);
                                    },
                                    Qt::QueuedConnection);
                        } };
        {
            QTcpServer listener;
            if (!cancelled.load()) {
                if (session.listen(listener, address)) {
                    // Qt 5 can forget quit() called before exec(). Check once
                    // on its first turn as well as asking a running loop to exit.
                    qt::invoke(
                            &listener,
                            [this] {
                                if (cancelled.load())
                                    quit();
                            },
                            Qt::QueuedConnection);
                    exec();
                } else {
                    session.status.failed = true;
                }
            }
        }
        result = session.status;
        result.stopped = true;
    }
};

TransferServer::TransferServer(QObject *parent) : QObject(parent) { }

TransferServer::~TransferServer()
{
    stop();
}

void TransferServer::start(const QString &ipv4, const QString &directory,
                           const QString &requiredMount)
{
    if (worker)
        return;
    worker = new Worker(this, ipv4, directory, requiredMount);
    connect(worker, &QThread::finished, this, [this] {
        const auto result = worker->result;
        worker = nullptr;
        if (changed)
            changed(result);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
}

void TransferServer::stop()
{
    if (!worker)
        return;
    worker->cancelled.store(true);
    worker->quit();
}
} // namespace kobalt::library
