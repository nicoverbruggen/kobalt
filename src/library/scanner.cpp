#include "scanner.h"
#include "publication/book_provider.h"
#if QT_VERSION >= QT_VERSION_CHECK(5, 4, 0)
#  include <QStorageInfo>
#endif
#include "support/qt_compat.h"
#include "book_metadata.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>
#include "support/main_thread.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <QUuid>
#include <cerrno>
#include <dirent.h>

namespace kobalt::library {
static_assert(sizeof(dirent::d_ino) >= 8, "Library scans require 64-bit directory entries");

namespace {
// QThread::create arrived in Qt 5.10; firmware 4 has Qt 5.2.
class FunctionThread final : public QThread
{
public:
    explicit FunctionThread(std::function<void()> body) : body(std::move(body)) { }

protected:
    void run() override { body(); }

private:
    std::function<void()> body;
};

// A device error looks the same as a broken book. Only a file that can be read to
// its end is remembered as unreadable, so the next scan tries the others again.
bool readsToEnd(Source &source, const Entry &entry, const std::atomic<bool> &cancelled)
{
    if (cancelled.load())
        return false;
    const auto device = source.open(entry);
    if (!device)
        return false;
    QByteArray block(64 * 1024, Qt::Uninitialized);
    qint64 total = 0;
    for (qint64 count = 1; count > 0; total += count) {
        count = device->read(block.data(), block.size());
        if (count < 0 || cancelled.load())
            return false;
    }
    return total >= entry.size;
}
} // namespace

bool isBookName(const QString &name)
{
    return !name.startsWith('.') && BookProviders::builtIn().resolve({ name });
}

QString saveCover(const QString &directory, const QImage &cover)
{
    if (cover.isNull())
        return {};
    // Qt 5.2 has no QUuid::WithoutBraces.
    const auto name = QUuid::createUuid().toString().mid(1, 36) + ".png";
    QSaveFile file(directory + '/' + name);
    return file.open(QIODevice::WriteOnly) && cover.save(&file, "PNG") && file.commit() ? name
                                                                                        : QString();
}

bool Source::canRead(const Book &book)
{
    const QFileInfo file(book.key);
    return file.isAbsolute() && !book.key.startsWith(':') && file.isFile() && file.isReadable();
}

bool LocalSource::available(const QString &folder) const
{
    if (options.removableRoot.isEmpty() || folder != options.removableRoot)
        return true;
#if QT_VERSION >= QT_VERSION_CHECK(5, 4, 0)
    return QStorageInfo(folder).rootPath() == folder;
#else
    // Kobo firmware 4 has Qt 5.2 and does not configure a removable root.
    return false;
#endif
}

bool LocalSource::list(const Folder &folder, QVector<Entry> &files,
                       const std::atomic<bool> &cancelled)
{
    const QFileInfo root(folder.key);
    if (!root.isDir() || !root.isReadable() || !available(folder.key))
        return false;
    // QDir::entryInfoList cannot distinguish an empty folder from a failed read.
    // The scanner may remove missing books only after a complete listing.
    bool complete = true;
    QStringList pending{ root.absoluteFilePath() };
    while (!pending.isEmpty() && !cancelled.load()) {
        const QDir directory(pending.takeLast());
        const auto close = [](DIR *dir) { ::closedir(dir); };
        const std::unique_ptr<DIR, decltype(close)> stream(
                ::opendir(QFile::encodeName(directory.path()).constData()), close);
        if (!stream) {
            complete = false;
            continue;
        }
        QStringList names;
        while (!cancelled.load()) {
            errno = 0;
            const auto *entry = ::readdir(stream.get());
            if (!entry) {
                if (errno)
                    complete = false;
                break;
            }
            if (entry->d_name[0] != '.')
                names.append(QFile::decodeName(entry->d_name));
        }
        names.sort();
        for (const auto &name : names) {
            if (cancelled.load())
                return false;
            const QFileInfo info(directory, name);
            if (info.isSymLink())
                continue;
            if (!info.exists()) {
                complete = false;
                continue;
            }
            const auto path = info.absoluteFilePath();
            if (info.isDir()) {
                pending.append(path);
                continue;
            }
            if (!info.isFile() || !info.isReadable() || !isBookName(name)
                || (options.excluded && options.excluded(path)))
                continue;
            files.append({ path, folder.key, info.fileName(), info.size(),
                           info.lastModified().toMSecsSinceEpoch() });
        }
    }
    return complete && !cancelled.load() && available(folder.key);
}

std::unique_ptr<QIODevice> LocalSource::open(const Entry &entry)
{
    auto file = std::make_unique<QFile>(entry.key);
    if (!file->open(QIODevice::ReadOnly))
        return {};
    return file;
}

Scanner::Scanner(std::shared_ptr<Source> source, QString coverDirectory, QObject *parent)
    : QObject(parent), source(std::move(source)), covers(std::move(coverDirectory))
{
}

Scanner::~Scanner()
{
    selected = {};
    listed = {};
    read = {};
    finished = {};
    finish();
}

void Scanner::finish()
{
    if (!worker)
        return;
    cancelled->store(true);
    mainthread::blocking("library-scan-finish");
    worker->wait();
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
}

namespace {
enum class FolderChoice { Root, Preferred, Unavailable };

struct InspectedBook
{
    QString key;
    BookMetadata metadata;
};

// Look for a book the Library can actually display. Keep the same folder
// key in both modes so a change of scope preserves the stored book record.
FolderChoice listPreferred(Source &source, const Index &index, const Folder &root,
                           const QString &preferred, QVector<Entry> &files,
                           const std::atomic<bool> &cancelled, InspectedBook &inspected,
                           bool &complete)
{
    // Do not follow a link at any level of the otherwise hidden path.
    auto path = preferred;
    while (path.startsWith(root.key + '/')) {
        const QFileInfo part(path);
        if (part.isSymLink() || !part.isDir())
            return FolderChoice::Root;
        if (!part.isReadable())
            return FolderChoice::Unavailable;
        path = part.absolutePath();
    }
    if (path != root.key)
        return FolderChoice::Unavailable;
    complete = source.list({ preferred, {} }, files, cancelled);
    bool found = false;
    bool deferred = false;
    for (auto &file : files) {
        if (cancelled.load())
            return FolderChoice::Unavailable;
        file.folder = root.key;
        if (found)
            continue;
        const auto known = index.books.constFind(file.key);
        if (known != index.books.constEnd() && known->size == file.size
            && known->modified == file.modified && !known->needsMetadata()) {
            found = !known->hidden;
            continue;
        }
        auto device = source.open(file);
        if (device) {
            inspected.metadata = readBookMetadata(*device, file.name, coverSize, &cancelled);
            if (inspected.metadata.result == BookMetadata::Result::Deferred)
                deferred = true;
            found = inspected.metadata.result == BookMetadata::Result::Ok;
            if (found)
                inspected.key = file.key;
        }
    }
    // An incomplete listing or deferred inspection cannot rule out a private shelf.
    if (found)
        return FolderChoice::Preferred;
    return complete && !deferred ? FolderChoice::Root : FolderChoice::Unavailable;
}

bool hasPreferredBooks(const Index &index, const QString &preferred)
{
    const auto prefix = preferred + '/';
    for (const auto &book : index.books)
        if (!book.hidden && book.key.startsWith(prefix))
            return true;
    return false;
}
} // namespace

void Scanner::start(const Index &index, QVector<Folder> folders, QStringList singles,
                    QString preferred, bool useCache)
{
    if (worker)
        return;
    cancelled = std::make_shared<std::atomic<bool>>(false);
    QPointer<Scanner> guard(this);
    auto stop = cancelled;
    auto access = source;
    const auto hostBooks = catalogue;
    const auto directory = covers;
    worker = new FunctionThread([=] {
        QDir().mkpath(directory);
        const auto deliver = [guard](std::function<void(Scanner &)> call) {
            qt::invoke(guard.data(), [guard, call] {
                if (guard)
                    call(*guard);
            });
        };
        InspectedBook inspected;
        const auto readEntry = [&](Source &reader, const Entry &entry) {
            Book book;
            book.key = entry.key;
            book.folder = entry.folder;
            book.name = entry.name;
            book.size = entry.size;
            book.modified = entry.modified;
            BookMetadata metadata;
            if (entry.key == inspected.key) {
                // Reuse the metadata and cover that selected the folder.
                metadata = std::move(inspected.metadata);
            } else {
                auto device = reader.open(entry);
                if (!device)
                    return;
                metadata = readBookMetadata(*device, entry.name, coverSize, stop.get());
            }
            // Transient memory pressure must not hide a book until its file changes.
            if (metadata.result == BookMetadata::Result::Deferred)
                return;
            book.hidden = metadata.result != BookMetadata::Result::Ok;
            if (book.hidden
                && (entry.folder.isEmpty() || !reader.available(entry.folder)
                    || !readsToEnd(reader, entry, *stop)))
                return;
            book.title = metadata.title;
            book.author = metadata.author;
            book.information = metadata.information;
            book.series = metadata.series;
            book.seriesIndex = metadata.seriesIndex;
            book.metadata = metadataVersion;
            mainthread::blocking("library-scan-cover");
            book.cover = saveCover(directory, metadata.cover);
            deliver([book](Scanner &scanner) {
                if (scanner.read)
                    scanner.read(book);
            });
        };
        LocalSource local;
        for (const auto &key : singles) {
            if (stop->load())
                return;
            const QFileInfo file(key);
            const auto name = index.books.value(key).name;
            readEntry(local,
                      { key,
                        {},
                        name.isEmpty() ? file.fileName() : name,
                        file.size(),
                        file.lastModified().toMSecsSinceEpoch() });
        }
        for (const auto &folder : folders) {
            if (stop->load())
                return;
            QVector<Entry> files;
            QString scope;
            bool complete = true;
            bool switchingToRoot = false;
            const auto selectFolder = [&] {
                // A private shelf must not reveal books from the device catalogue.
                const auto books =
                        scope.isEmpty() && hostBooks ? hostBooks(*stop) : QVector<HostBook>();
                if (*stop)
                    return;
                deliver([scope, books](Scanner &scanner) {
                    if (scanner.selected)
                        scanner.selected(scope, books);
                });
            };
            if (!preferred.isEmpty()) {
                const auto choice = listPreferred(*access, index, folder, preferred, files, *stop,
                                                  inspected, complete);
                if (stop->load() || choice == FolderChoice::Unavailable)
                    return;
                if (choice == FolderChoice::Preferred)
                    scope = preferred;
                else {
                    files.clear();
                    const QFileInfo root(folder.key);
                    if (!root.isDir() || !root.isReadable() || !access->available(folder.key))
                        return;
                    switchingToRoot = hasPreferredBooks(index, preferred);
                }
                // Publish a known shelf before a slow walk of the drive. When
                // leaving isolation, require a successful listing first.
                if (!switchingToRoot) {
                    selectFolder();
                    if (scope.isEmpty() && useCache)
                        continue;
                }
            }
            if (scope.isEmpty())
                complete = access->list(folder, files, *stop);
            if (stop->load())
                return;
            if (!complete && (switchingToRoot || files.isEmpty() || !access->available(folder.key)))
                continue;
            if (switchingToRoot)
                selectFolder();
            const auto plan = index.plan(folder.key, files, scope);
            if (stop->load())
                return;
            const auto removed = complete ? plan.removed : QStringList();
            const auto key = folder.key;
            deliver([key, removed](Scanner &scanner) {
                if (scanner.listed)
                    scanner.listed(key, removed);
            });
            for (const auto &entry : plan.read) {
                if (stop->load())
                    return;
                readEntry(*access, entry);
            }
        }
    });
    connect(worker, &QThread::finished, this, [this] {
        worker->deleteLater();
        worker = nullptr;
        cancelled.reset();
        if (finished)
            finished();
    });
    worker->start(QThread::LowPriority);
}
} // namespace kobalt::library
