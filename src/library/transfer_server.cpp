#include "transfer_server.h"
#include "book_metadata.h"
#include "library_store.h"
#include "transfer_endpoint.h"
#include "transfer_page.h"
#include "transfer_zip.h"
#include "publication/fiction_book.h"
#include "transfer_hostname.h"
#include "publication/whole_book_memory.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <QJsonObject>
#include <QMap>
#include <QNetworkProxy>
#include <QPointer>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryFile>
#include <QThread>
#include <QUrl>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <dirent.h>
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

// Pull the transfer artwork and fonts into hosts linking the static library.
static void initializeTransferAssets()
{
    Q_INIT_RESOURCE(transfer_assets);
}

namespace kobalt::library {
TransferCatalog transferCatalog(const Store &store, const QString &directory)
{
    TransferCatalog catalog;
    const auto &books = store.index().books;
    const auto prefix = directory + '/';
    for (auto it = books.lowerBound(prefix); it != books.cend() && it.key().startsWith(prefix);
         ++it) {
        const auto name = it.key().mid(prefix.size());
        if (bookExtensionStart(name) <= 0)
            continue;
        TransferCatalog::Entry entry;
        entry.title = it->title;
        entry.author = it->author;
        entry.size = it->size;
        entry.modified = it->modified;
        entry.hidden = it->hidden || it->unavailable;
        if (!it->cover.contains('/') && !it->cover.contains('\\')
            && (it->cover.endsWith(".png") || it->cover.startsWith("host:")))
            entry.cover = store.coverPath(it->cover);
        catalog.entries.insert(it.key(), entry);
    }
    return catalog;
}

namespace {
constexpr int maxHeader = 16 * 1024;
constexpr int blockSize = 64 * 1024;
constexpr qint64 maxBook = 200000000;
constexpr int idleTimeout = 10 * 60 * 1000;

QByteArray uploadPage()
{
    return QByteArray(transferPage)
            .replace("@EXTENSIONS@", localBookExtensions().join(',').toUtf8())
            .replace("@LIMIT@", QByteArray::number(maxBook));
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

// Open the chosen folder component by component. A download never creates
// directories, follows a link or accepts a path from the browser.
struct Descriptor
{
    explicit Descriptor(int value) : fd(value) { }

    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;

    ~Descriptor()
    {
        if (fd >= 0)
            ::close(fd);
    }

    int fd;
};

struct CloseFolder
{
    void operator()(DIR *folder) const { ::closedir(folder); }
};

using Folder = std::unique_ptr<DIR, CloseFolder>;

Folder openFolder(const QString &path, const QString &mount)
{
    if (!QDir::isAbsolutePath(path) || path == "/" || path != QDir::cleanPath(path)
        || !mounted(path, mount))
        return {};
    constexpr int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
    Descriptor current(::open("/", flags));
    for (const auto &part : path.split('/', qt::skipEmptyParts)) {
        if (current.fd < 0)
            return {};
        Descriptor next(::openat(current.fd, QFile::encodeName(part).constData(), flags));
        std::swap(current.fd, next.fd);
    }
    if (current.fd < 0)
        return {};
    Folder folder(::fdopendir(current.fd));
    if (folder)
        current.fd = -1; // closedir owns the descriptor until the request is released.
    return folder;
}

bool bookAttributes(DIR *folder, const QString &name, struct stat &info)
{
    if (!folder || name.isEmpty() || bookName(QUrl::toPercentEncoding(name)) != name)
        return false;
    const auto stem = name.left(bookExtensionStart(name)).toLower();
    if (stem.endsWith(".part") || stem.endsWith(".tmp") || stem.endsWith(".crdownload")
        || stem.endsWith(".partial") || stem.startsWith("~"))
        return false;
    const auto native = QFile::encodeName(name);
    if (QFile::decodeName(native) != name)
        return false;
    return ::fstatat(::dirfd(folder), native.constData(), &info, AT_SYMLINK_NOFOLLOW) == 0
            && S_ISREG(info.st_mode) && info.st_nlink == 1 && info.st_size > 0;
}

bool openRegularFile(DIR *folder, const QString &name, QFile &file)
{
    const auto native = QFile::encodeName(name);
    Descriptor owner(::openat(::dirfd(folder), native.constData(),
                              O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat info;
    if (owner.fd < 0 || ::fstat(owner.fd, &info) || !S_ISREG(info.st_mode) || info.st_nlink != 1
        || info.st_size <= 0
        || !file.open(owner.fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle))
        return false;
    owner.fd = -1; // QFile closes it on completion, disconnect or worker shutdown.
    return true;
}

QImage indexedCover(const QString &path)
{
    if (path.isEmpty())
        return {};
    const QFileInfo cached(path);
    auto parent = openFolder(cached.absolutePath(), {});
    QFile file;
    if (!parent || !openRegularFile(parent.get(), cached.fileName(), file)
        || file.size() > 2 * 1024 * 1024)
        return {};
    QImageReader reader(&file);
    const auto size = reader.size();
    if (size.isEmpty() || size.width() > 1024 || size.height() > 1024)
        return {};
    return reader.read();
}

// The same UTF-8, control and whitespace rules as standalone document import,
// checked before sending any bytes, without buffering a complete book.
struct TransferText
{
    bool active = false, plain = false, first = true, content = false;
    QByteArray tail;

    bool accept(const QByteArray &block, bool last)
    {
        QByteArray bytes = tail + block;
        tail.clear();
        if (first && bytes.startsWith("\xef\xbb\xbf"))
            bytes.remove(0, 3);
        first = false;
        if (!last && !bytes.isEmpty()) {
            int start = int(bytes.size()) - 1;
            while (start > 0 && (uchar(bytes.at(start)) & 0xc0) == 0x80)
                --start;
            if (bytes.size() - start > 4)
                return false;
            tail = bytes.mid(start);
            bytes.truncate(start);
        }
        for (const char c : bytes)
            if (uchar(c) < 32 && c != '\n' && c != '\r' && c != '\t' && !(plain && c == '\f'))
                return false;
        // A BOM inside a block is content, even on a block boundary.
        bytes.prepend(' ');
        const auto decoded = QString::fromUtf8(bytes);
        content = content || !decoded.trimmed().isEmpty();
        return decoded.toUtf8() == bytes && (!last || content);
    }
};

using Headers = QMap<QByteArray, QByteArray>;

struct Session
{
    Session(QString folder, QString mount, const std::atomic_bool &cancel, TransferCatalog index,
            std::function<void(const TransferStatus &)> callback)
        : directory(std::move(folder)),
          requiredMount(std::move(mount)),
          cancelled(cancel),
          catalog(std::move(index)),
          notify(std::move(callback))
    {
    }

    const QString directory, requiredMount;
    const std::atomic_bool &cancelled;

    struct Item
    {
        QString path, name, title, author;
        qint64 size = 0, modified = 0;
        int books = 0;
        bool folder = false, thumbnail = false;
    };

    // Only the worker touches this snapshot. Requests share a single incremental walk.
    QString root, current;
    QStringList pending;
    Folder listing;
    QMap<QString, Item> items;
    bool complete = false;
    bool refreshOnBrowse = false;

    void invalidate()
    {
        complete = false;
        refreshOnBrowse = false;
        listing.reset();
        pending.clear();
        root.clear();
        items.clear();
    }

    QString rootLabel() const
    {
        return root == directory ? QStringLiteral("Kobalt") : QStringLiteral("Books");
    }

    std::unique_ptr<transfer::ZipPlan> pendingZip;
    QTimer ticketExpiry;
    QByteArray ticket, archiveResult;
    bool archiveBusy = false;

    TransferCatalog catalog;
    std::function<void(const TransferStatus &)> notify;
    TransferStatus status;
    QByteArray token;
    QTimer idle;
    QElapsedTimer pinWindow;
    int attempts = 0;
    int clients = 0;
    QSet<QTcpSocket *> watchers;

    void announceEnd()
    {
        // The worker is leaving its event loop. Hand the last line to the
        // network stack now, without waiting for the peer or a timer.
        for (auto *socket : watchers) {
            if (socket->state() != QAbstractSocket::ConnectedState)
                continue;
            socket->write("ended\n");
            socket->flush();
            socket->disconnectFromHost();
        }
    }

    bool terminating = false;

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
        connect(socket, &QTcpSocket::bytesWritten, this, [this] { scheduleSend(); });
        if (socket->bytesAvailable())
            read();
    }

    ~Request() override
    {
        session.watchers.remove(socket);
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
    QFile download;
    bool sendQueued = false;
    bool collecting = false, finalSent = false;
    QByteArray selection;
    std::unique_ptr<transfer::ZipPlan> archive;
    int member = 0, central = 0;
    TransferText text;

    bool allowed() const
    {
        return !session.cancelled.load() && mounted(session.directory, session.requiredMount);
    }

    // Stat only. The listing and image routes must never read a book.
    bool describe(DIR *folder, const QString &path, const QString &name,
                  TransferCatalog::Entry &book) const
    {
        struct stat info;
        if (!bookAttributes(folder, name, info))
            return false;
        book.size = info.st_size;
        book.modified = QFileInfo(path).lastModified().toMSecsSinceEpoch();
        const auto &entries = session.catalog.entries;
        const auto found = entries.constFind(path);
        if (found != entries.cend() && found->hidden)
            return false;
        if (found != entries.cend() && found->size == book.size && found->modified == book.modified)
            book = *found;
        if (!book.hidden && session.catalog.lookup)
            session.catalog.lookup(path, book);
        return !book.hidden;
    }

    void scanEntry()
    {
        auto &walk = session;
        if (walk.root.isEmpty()) {
            const auto &books = walk.catalog.booksDirectory;
            walk.root = walk.directory;
            if (!books.isEmpty() && walk.directory == books + "/Kobalt"
                && openFolder(books, walk.requiredMount))
                walk.root = books;
            walk.pending.append(QString());
        }
        if (!walk.listing) {
            if (walk.pending.isEmpty()) {
                walk.complete = true;
                return;
            }
            walk.current = walk.pending.takeLast();
            walk.listing = openFolder(
                    walk.root + (walk.current.isEmpty() ? QString() : "/" + walk.current),
                    walk.requiredMount);
            return;
        }
        auto *dir = walk.listing.get();
        const auto *entry = ::readdir(dir);
        if (!entry) {
            walk.listing.reset();
            return;
        }
        const QByteArray raw(entry->d_name);
        const auto name = QFile::decodeName(raw);
        if (raw.startsWith('.') || QFile::encodeName(name) != raw || name.contains('\\'))
            return;
        indexEntry(dir, walk.current, name);
    }

    void indexEntry(DIR *dir, const QString &parentPath, const QString &name)
    {
        auto &walk = session;
        Session::Item item;
        item.name = name;
        item.path = parentPath.isEmpty() ? name : parentPath + '/' + name;
        if (walk.items.contains(item.path))
            return;
        struct stat info;
        if (::fstatat(::dirfd(dir), QFile::encodeName(name).constData(), &info,
                      AT_SYMLINK_NOFOLLOW))
            return;
        if (S_ISDIR(info.st_mode)) {
            item.folder = true;
            item.modified = qint64(info.st_mtime) * 1000;
            walk.pending.append(item.path);
        } else {
            TransferCatalog::Entry book;
            if (!describe(dir, walk.root + '/' + item.path, name, book))
                return;
            item.title = book.title.left(512);
            item.author = book.author.left(512);
            item.size = book.size;
            item.modified = book.modified;
            item.thumbnail = !book.cover.isEmpty() || bool(walk.catalog.cachedCover);
            for (auto parent = parentPath; !parent.isEmpty(); parent = parent.section('/', 0, -2))
                ++walk.items[parent].books;
        }
        walk.items.insert(item.path, item);
    }

    void listBooks(const QJsonObject &query)
    {
        if (!allowed() || socket->state() != QAbstractSocket::ConnectedState)
            return socket->abort();
        if (session.refreshOnBrowse)
            session.invalidate();
        // Yield between batches, even on a large library with slow metadata lookups.
        QElapsedTimer slice;
        slice.start();
        for (int i = 0;
             i < 32 && !session.complete && !session.cancelled.load() && slice.elapsed() < 8; ++i)
            scanEntry();
        if (!session.complete) {
            deadline.start(30000);
            qt::later(0, this, [this, query] { listBooks(query); });
            return;
        }
        const bool all = query["scope"].toString() == "all";
        auto path = all ? QString() : query["path"].toString();
        const auto &items = session.items;
        if (!items.value(path).folder)
            path.clear();
        const auto term = query["q"].toString().trimmed();
        const auto sort = query["sort"].toString();
        const bool desc = query["desc"].toInt() == 1;
        using Item = Session::Item;
        QVector<const Item *> matches;
        int books = 0;
        bool hasFolders = false;
        for (const auto &item : items) {
            if (!item.folder)
                ++books;
            if (all ? item.folder : item.path.section('/', 0, -2) != path)
                continue;
            hasFolders |= item.folder;
            if (term.isEmpty() || item.name.contains(term, Qt::CaseInsensitive)
                || item.title.contains(term, Qt::CaseInsensitive)
                || item.author.contains(term, Qt::CaseInsensitive))
                matches.append(&item);
        }
        std::sort(matches.begin(), matches.end(), [&](const Item *a, const Item *b) {
            if (a->folder != b->folder)
                return a->folder;
            if (desc)
                std::swap(a, b);
            if (sort == "size" && a->size != b->size)
                return a->size < b->size;
            if (sort == "date" && a->modified != b->modified)
                return a->modified < b->modified;
            const int order = a->name.compare(b->name, Qt::CaseInsensitive);
            return order ? order < 0 : a->path < b->path;
        });
        int limit = query["limit"].toInt();
        if (limit != 25 && limit != 100)
            limit = 50;
        const int total = matches.size(), pages = qMax(1, (total + limit - 1) / limit);
        const int page = qBound(1, query["page"].toInt(), pages);
        QJsonArray rows;
        for (int i = (page - 1) * limit; i < qMin(total, page * limit); ++i) {
            const auto &item = *matches[i];
            QJsonObject row;
            row["path"] = item.path;
            row["name"] = item.name;
            row["modified"] = double(item.modified);
            if (item.folder) {
                row["folder"] = true;
                row["count"] = item.books;
            } else {
                row["title"] = item.title;
                row["author"] = item.author;
                row["format"] = item.name.mid(bookExtensionStart(item.name) + 1).toUpper();
                row["size"] = double(item.size);
                row["thumbnail"] = item.thumbnail;
            }
            rows.append(row);
        }
        QJsonObject data;
        data["items"] = rows;
        data["path"] = path;
        data["books"] = books;
        data["total"] = total;
        data["page"] = page;
        data["pages"] = pages;
        data["root"] = session.rootLabel();
        data["hasFolders"] = hasFolders;
        reply("200 OK", QJsonDocument(data).toJson(QJsonDocument::Compact));
    }

    // Native browser downloads cannot set Authorization. A paired POST chooses
    // the files, then a short-lived, single-use URL streams only that selection.
    void prepareArchive()
    {
        if (!allowed() || !session.complete)
            return reply("409 Conflict", "Refresh the folder and try again.");
        if (session.archiveBusy || session.pendingZip)
            return reply("409 Conflict", "Another ZIP download is in progress.");
        const auto folders = QJsonDocument::fromJson(selection).array();
        QSet<QString> paths;
        QString parent;
        for (const auto &value : folders) {
            const auto path = value.toString();
            const auto directory = path.section('/', 0, -2);
            if (!value.isString() || paths.contains(path)
                || (!path.isEmpty() && !session.items.value(path).folder)
                || (path.isEmpty() && folders.size() != 1)
                || (!paths.isEmpty() && parent != directory))
                return reply("400 Bad Request", "Choose folders from the same directory.");
            paths.insert(path);
            parent = directory;
        }
        if (paths.isEmpty())
            return reply("400 Bad Request", "Select at least one folder.");
        auto plan = std::make_unique<transfer::ZipPlan>();
        plan->root = session.root;
        const bool root = paths.contains(QString());
        plan->label = !root && paths.size() == 1 ? paths.constBegin()->section('/', -1)
                                                 : session.rootLabel();
        if (root)
            plan->prefix = plan->label + '/';
        else if (!parent.isEmpty())
            plan->strip = int(parent.size()) + 1;
        // Never keep iterators into the live index: an upload may invalidate it.
        const auto &items = session.items;
        for (const auto &item : items) {
            if (session.cancelled.load())
                return socket->abort();
            if (item.folder)
                continue;
            const auto slash = item.path.indexOf('/', plan->strip);
            if (!root && (slash < 0 || !paths.contains(item.path.left(slash))))
                continue;
            if (!plan->append({ item.path, item.size, item.modified }))
                return reply("400 Bad Request", "A book path is too long to archive.");
        }
        if (plan->entries.isEmpty())
            return reply("404 Not Found", "No books in these folders.");
        QFile random("/dev/urandom");
        if (!random.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
            return reply("503 Service Unavailable", "Cannot start the download.");
        const auto ticket = random.read(16).toHex();
        if (ticket.size() != 32)
            return reply("503 Service Unavailable", "Cannot start the download.");
        session.ticket = ticket;
        session.archiveResult = "pending";
        session.pendingZip = std::move(plan);
        session.ticketExpiry.start(30000);
        session.idle.start();
        reply("200 OK", ticket);
    }

    void startArchive(const QByteArray &request)
    {
        if (!session.pendingZip || request != "GET /folder.zip?" + session.ticket + " HTTP/1.1"
            || !allowed())
            return reply("403 Forbidden", "Start a new download from the paired browser.");
        session.ticketExpiry.stop();
        archive = std::move(session.pendingZip);
        session.archiveBusy = true;
        answered = true;
        socket->write("HTTP/1.1 200 OK\r\nCache-Control: no-store\r\n"
                      "Referrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n"
                      "Connection: close\r\nContent-Type: application/zip\r\n"
                      "Content-Disposition: attachment; filename*=UTF-8''"
                      + QUrl::toPercentEncoding(archive->label) + ".zip\r\nContent-Length: "
                      + QByteArray::number(archive->length()) + "\r\n\r\n");
        deadline.start(30000);
        scheduleSend();
    }

    bool openMember(const transfer::ZipEntry &entry)
    {
        const auto path = archive->root + '/' + entry.path;
        const auto name = entry.path.section('/', -1);
        auto folder = openFolder(path.left(path.size() - name.size() - 1), session.requiredMount);
        TransferCatalog::Entry book;
        if (!describe(folder.get(), path, name, book) || book.size != entry.size
            || book.modified != entry.modified || !openRegularFile(folder.get(), name, download)
            || download.size() != book.size)
            return false;
        const auto *provider = BookProviders::builtIn().resolve({ name });
        if (!provider)
            return false;
        text = {};
        if (provider->id == "txt" || provider->id == "markdown") {
            text.active = true;
            text.plain = provider->id == "txt";
            return book.size <= documentByteBudget();
        }
        if (provider->id == "fb2")
            return validateFictionBook(download, name, &session.cancelled) && download.seek(0);
        return provider->isLocalEpub()
                && inspectTransferBook(download, name, &session.cancelled)
                == BookPreview::Result::Ok
                && download.seek(0);
    }

    void failMember(const QString &path)
    {
        session.archiveResult = "Could not read " + path.toUtf8() + ". ZIP download stopped.";
        // Let the next browse rebuild the snapshot. Other requests may still
        // be serving copies from the existing snapshot.
        session.refreshOnBrowse = true;
        socket->abort();
    }

    // One record or one payload block per event-loop turn. An unavailable
    // member fails the entire transfer: never finish a silently shortened ZIP.
    void sendArchive()
    {
        QByteArray bytes;
        if (member < archive->entries.size()) {
            auto &entry = archive->entries[member];
            const bool opening = !download.isOpen();
            if (opening && !openMember(entry))
                return failMember(entry.path);
            if (text.active) {
                const auto block = download.read(blockSize);
                if (download.pos() > entry.size)
                    return failMember(entry.path);
                const bool last = download.pos() == entry.size;
                if (block.isEmpty() || !text.accept(block, last))
                    return failMember(entry.path);
                if (!last) {
                    session.idle.start();
                    deadline.start(30000);
                    return scheduleSend();
                }
                if (!download.seek(0))
                    return failMember(entry.path);
            }
            if (opening || text.active) {
                text.active = false;
                remaining = entry.size;
                bytes = entry.header(archive->name(entry), false);
            } else if (remaining) {
                bytes = download.read(qMin<qint64>(remaining, blockSize));
                remaining -= bytes.size();
                if (bytes.isEmpty())
                    return failMember(entry.path);
                entry.crc = crc32(entry.crc, reinterpret_cast<const Bytef *>(bytes.constData()),
                                  uInt(bytes.size()));
            } else {
                struct stat info;
                if (::fstat(download.handle(), &info) || info.st_size != entry.size
                    || info.st_nlink != 1 || qint64(info.st_mtime) != entry.modified / 1000)
                    return failMember(entry.path);
                download.close();
                bytes = entry.descriptor();
                ++member;
            }
        } else if (central < archive->entries.size()) {
            const auto &entry = archive->entries.at(central++);
            bytes = entry.header(archive->name(entry), true);
        } else if (!finalSent) {
            bytes = archive->end();
            finalSent = true;
        } else {
            session.archiveResult = "sent";
            socket->disconnectFromHost();
            return;
        }
        if (!allowed() || socket->write(bytes) != bytes.size())
            return socket->abort();
        session.idle.start();
        deadline.start(30000);
        scheduleSend();
    }

    void scheduleSend()
    {
        if (sendQueued || (!archive && !download.isOpen()) || socket->bytesToWrite() > 0
            || socket->state() != QAbstractSocket::ConnectedState)
            return;
        sendQueued = true;
        qt::invoke(
                this,
                [this] {
                    sendQueued = false;
                    if (socket->state() != QAbstractSocket::ConnectedState)
                        return;
                    if (!allowed())
                        return socket->abort();
                    if (archive)
                        return sendArchive();
                    if (download.isOpen()) {
                        const auto bytes = download.read(qMin<qint64>(remaining, blockSize));
                        if (bytes.isEmpty() || !allowed() || socket->write(bytes) != bytes.size())
                            return socket->abort();
                        remaining -= bytes.size();
                        session.idle.start();
                        if (!remaining) {
                            download.close();
                            socket->disconnectFromHost();
                            return;
                        }
                    }
                    deadline.start(30000);
                    scheduleSend();
                },
                Qt::QueuedConnection);
    }

    void serveBook(bool list, bool thumbnail, const QByteArray &encoded)
    {
        if (!allowed())
            return reply("403 Forbidden", "Transfer unavailable.");
        const QByteArray response = "HTTP/1.1 200 OK\r\nCache-Control: no-store\r\n"
                                    "X-Content-Type-Options: nosniff\r\nConnection: close\r\n";
        if (list) {
            answered = true;
            session.idle.start();
            return listBooks(
                    QJsonDocument::fromJson(QByteArray::fromPercentEncoding(encoded)).object());
        } else {
            // Only paths discovered by this session are eligible. Reopen every
            // component without following links and recheck the book on access.
            const auto relative = QUrl::fromPercentEncoding(encoded);
            const auto item = session.items.value(relative);
            if (item.folder || item.name.isEmpty())
                return reply("404 Not Found", "This book is unavailable.");
            const auto name = item.name;
            const auto path = session.root + '/' + item.path;
            auto folder =
                    openFolder(path.left(path.size() - name.size() - 1), session.requiredMount);
            TransferCatalog::Entry book;
            if (!describe(folder.get(), path, name, book) || book.size != item.size
                || book.modified != item.modified) {
                session.refreshOnBrowse = true;
                return reply("404 Not Found", "This book is unavailable.");
            }
            if (thumbnail) {
                auto image = indexedCover(book.cover);
                if (image.isNull() && session.catalog.cachedCover)
                    image = session.catalog.cachedCover(path, book.size, book.modified);
                QByteArray png;
                QBuffer output(&png);
                if (image.isNull() || !output.open(QIODevice::WriteOnly)
                    || !image.save(&output, "PNG") || !allowed())
                    return reply("404 Not Found", "No cached cover.");
                answered = true;
                socket->write(response + "Content-Type: image/png\r\nContent-Length: "
                              + QByteArray::number(png.size()) + "\r\n\r\n");
                socket->write(png);
                socket->disconnectFromHost();
                return;
            }
            // Only a deliberate Save copy opens and validates the actual file.
            if (!openRegularFile(folder.get(), name, download) || download.size() != book.size
                || inspectTransferBook(download, name, &session.cancelled)
                        != BookPreview::Result::Ok
                || !download.seek(0) || !allowed()) {
                download.close();
                return reply("404 Not Found", "This book is unavailable.");
            }
            remaining = download.size();
            socket->write(response
                          + "Content-Type: application/octet-stream\r\n"
                            "Content-Disposition: attachment; filename*=UTF-8''"
                          + QUrl::toPercentEncoding(name)
                          + "\r\nContent-Length: " + QByteArray::number(remaining) + "\r\n\r\n");
        }
        answered = true;
        session.idle.start();
        deadline.start(30000);
        scheduleSend();
    }

    void release()
    {
        if (archive) {
            archive.reset();
            download.close();
            session.archiveBusy = false;
            if (session.archiveResult == "pending")
                session.archiveResult = "ZIP download interrupted.";
        }
        if (!file && replay.isEmpty())
            return;
        replay.clear();
        mainthread::blocking("transfer-close");
        file.reset();
        auto &active = session.status.uploadActive;
        if (active && !active->exchange(false))
            session.terminating = true;
        active.reset();
        session.status.receiving.clear();
        session.notify(session.status);
    }

    void reply(const QByteArray &result, const QByteArray &body, const char *type = "text/plain")
    {
        answered = true;
        release();
        deadline.start(10000);
        socket->write(
                "HTTP/1.1 " + result + "\r\nContent-Length: " + QByteArray::number(body.size())
                + "\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
                  "Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; "
                  "style-src 'unsafe-inline'; img-src 'self' blob:; font-src 'self'; connect-src 'self'; frame-ancestors 'none'; "
                  "base-uri 'none'; form-action 'none'\r\n"
                  "X-Content-Type-Options: nosniff\r\nConnection: close\r\nContent-Type: "
                + type + "; charset=utf-8\r\n\r\n");
        socket->write(body);
        socket->disconnectFromHost();
    }

    void watchStatus()
    {
        if (session.watchers.size() >= 8)
            return reply("503 Service Unavailable", "Too many open tabs.");
        answered = true;
        deadline.stop();
        session.watchers.insert(socket);
        socket->write(
                "HTTP/1.1 200 OK\r\nCache-Control: no-store\r\n"
                "Content-Type: text/plain; charset=utf-8\r\nX-Content-Type-Options: nosniff\r\n"
                "Connection: close\r\n\r\nconnected\n");
        auto *pulse = new QTimer(this);
        connect(pulse, &QTimer::timeout, this, [this] {
            if (socket->bytesToWrite() > 0)
                return socket->abort();
            socket->write("connected\n");
        });
        pulse->start(3000);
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
        const auto host = headers.value("host").toLower();
        const auto origin = headers.value("origin").toLower();
        const auto *source = headers.contains("origin") ? &origin : nullptr;
        if (!transfer::matches(session.status.url, host, source)
            && !transfer::matches(session.status.localUrl, host, source))
            return reply("403 Forbidden", "Use the address shown on your reader.");
        if (headers.contains("transfer-encoding"))
            return reply("400 Bad Request", "A file size is required.");
        if (first == "GET / HTTP/1.1")
            return reply("200 OK", uploadPage(), "text/html");
        if (first.startsWith("GET /transfer/")) {
            // Only serve the embedded browser bundle. Never open a client-supplied path.
            const QDir bundle(QStringLiteral(":/transfer"));
            for (const auto &name : bundle.entryList(QDir::Files)) {
                if (first != "GET /transfer/" + name.toLatin1() + " HTTP/1.1")
                    continue;
                QFile asset(bundle.filePath(name));
                if (asset.open(QIODevice::ReadOnly))
                    return reply("200 OK", asset.readAll(),
                                 name.endsWith(".svg") ? "image/svg+xml" : "font/ttf");
            }
            return reply("404 Not Found", "Not found.");
        }
        if (first.startsWith("GET /folder.zip?"))
            return startArchive(first);
        const bool prepare = first == "POST /archive HTTP/1.1";
        const bool progress = first == "POST /archive-status HTTP/1.1";
        const bool pair = first == "POST /pair HTTP/1.1";
        const bool heartbeat = first == "POST /status HTTP/1.1";
        const bool list = first == "POST /books HTTP/1.1";
        const bool save = first == "POST /download HTTP/1.1";
        const bool thumbnail = first == "POST /thumbnail HTTP/1.1";
        if (!prepare && !progress && !pair && !heartbeat && !list && !save && !thumbnail
            && first != "POST /upload HTTP/1.1")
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
        if (progress) {
            if (session.ticket.isEmpty() || headers.value("x-kobalt-name") != session.ticket)
                return reply("404 Not Found", "Check the download in your browser.");
            return reply("200 OK", session.archiveResult);
        }
        if (prepare) {
            remaining = headers.value("content-length").toLongLong();
            if (remaining <= 0 || remaining > 256 * 1024)
                return reply("400 Bad Request", "Choose fewer folders.");
            collecting = true;
            return;
        }
        // A browser left open must not extend the ten-minute session.
        if (heartbeat && headers.value("x-kobalt-watch") == "1")
            return watchStatus();
        if (heartbeat)
            return reply("200 OK", "connected");
        if (list || save || thumbnail)
            return serveBook(list, thumbnail, headers.value("x-kobalt-name"));
        if (session.terminating || !session.status.receiving.isEmpty())
            return reply("409 Conflict", "Another book is transferring. Try again shortly.");
        bool ok = false;
        const auto length = headers.value("content-length");
        remaining = length.toLongLong(&ok);
        if (!ok || remaining <= 0 || QByteArray::number(remaining) != length)
            return reply("400 Bad Request", "Choose a nonempty book.");
        if (remaining > maxBook)
            return reply("413 Content Too Large",
                         "Choose a book of " + QByteArray::number(maxBook / 1000000)
                                 + " MB or less.");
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
        session.status.uploadActive = std::make_shared<std::atomic_bool>(true);
        session.status.receiving = name;
        session.notify(session.status);
        deadline.start(30000);
        session.idle.start();
    }

    void receive(const QByteArray &block)
    {
        if (block.isEmpty() || block.size() > remaining)
            return reply("400 Bad Request", "Unexpected upload size.");
        if (collecting) {
            selection += block;
            remaining -= block.size();
            if (!remaining)
                prepareArchive();
            return;
        }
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
        // Preserve the rest of the snapshot for other paired browsers.
        if (session.complete) {
            const bool publicFolder = session.root != session.directory;
            const auto parent = publicFolder ? QStringLiteral("Kobalt") : QString();
            auto folder = openFolder(session.directory, session.requiredMount);
            if (folder && (!publicFolder || session.items.value(parent).folder))
                indexEntry(folder.get(), parent, saved);
            else
                session.invalidate();
        } else if (!session.root.isEmpty()) {
            session.invalidate();
        }
        ++session.status.received;
        session.status.bytes += fileBytes;
        reply("201 Created", saved.toUtf8());
    }

    void read()
    {
        while (!answered && !session.cancelled.load() && socket->bytesAvailable() > 0) {
            if (collecting || file || !replay.isEmpty()) {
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
    if (!listener.listen(address, 80) && !listener.listen(address, 8080)
        && !listener.listen(address, 0))
        return false;
    status.url = transfer::url(address.toString(), listener.serverPort());
    status.qrUrl = status.url + "/#" + QString::fromLatin1(token);
    QObject::connect(&listener, &QTcpServer::newConnection, &listener, [this, &listener] {
        while (auto *client = listener.nextPendingConnection()) {
            if (clients - watchers.size() < 8 && !cancelled.load()) {
                new Request(*this, client, &listener);
            } else {
                client->abort();
                client->deleteLater();
            }
        }
    });
    ticketExpiry.setSingleShot(true);
    QObject::connect(&ticketExpiry, &QTimer::timeout, &listener, [this] {
        pendingZip.reset();
        archiveResult = "The download link expired. Try again.";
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
    std::atomic_bool cancelled{ false }, endedByUser{ false };
    TransferStatus result;
    TransferCatalog catalog;

private:
    const QString address, directory, requiredMount;

    void run() override
    {
        Session session{ directory, requiredMount, cancelled, std::move(catalog),
                         [this](const TransferStatus &status) {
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
                    transfer::Hostname hostname;
                    const QHostAddress ip(address);
                    if ((ip.toIPv4Address() >> 24) != 127 && !cancelled.load()) {
                        hostname.start(ip.toIPv4Address(), [&](bool published) {
                            const auto url = published
                                    ? transfer::url(QStringLiteral("kobalt.local"),
                                                    listener.serverPort())
                                    : QString();
                            if (session.status.localUrl != url && !cancelled.load()) {
                                session.status.localUrl = url;
                                session.notify(session.status);
                            }
                        });
                    }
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
                    if (endedByUser.load() || session.status.expired)
                        session.announceEnd();
                } else {
                    session.status.failed = true;
                }
            }
        }
        session.status.localUrl.clear();
        result = session.status;
        result.stopped = true;
    }
};

TransferServer::TransferServer(QObject *parent) : QObject(parent)
{
    static const bool initialized = (initializeTransferAssets(), true);
    Q_UNUSED(initialized);
}

TransferServer::~TransferServer()
{
    stop();
}

void TransferServer::start(const QString &ipv4, const QString &directory,
                           const QString &requiredMount, TransferCatalog catalog)
{
    if (worker)
        return;
    worker = new Worker(this, ipv4, directory, requiredMount);
    worker->catalog = std::move(catalog);
    connect(worker, &QThread::finished, this, [this] {
        const auto result = worker->result;
        worker = nullptr;
        if (changed)
            changed(result);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
}

void TransferServer::stop(StopReason reason)
{
    if (!worker)
        return;
    if (reason == StopReason::EndedByUser)
        worker->endedByUser.store(true);
    worker->cancelled.store(true);
    worker->quit();
}
} // namespace kobalt::library
