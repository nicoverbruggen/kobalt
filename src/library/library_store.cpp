#include "library_store.h"
#include "support/document_title.h"
#include "support/qt_compat.h"
#include "book_metadata.h"
#include "publication/local_resources.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include <QDateTime>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QRunnable>
#include <QThreadPool>
#include <utility>

namespace kobalt::library {
namespace {
qint64 now()
{
    return QDateTime::currentMSecsSinceEpoch();
}

// Scanning the local file can finish before or after the device catalogue.
// Only apply a direction when the catalogue uses the publisher's text.
void fillCatalogueMetadata(Book &host, const Book &local)
{
    host.added = local.added;
    if (host.title.isEmpty())
        host.title = local.title;
    if (host.author.isEmpty())
        host.author = local.author;
    if (host.series.isEmpty()) {
        host.series = local.series;
        host.seriesIndex = local.seriesIndex;
    }
    host.information = local.information;
    if (host.author != local.author)
        host.information.remove("authorText");
    if (host.title != local.title)
        host.information.remove("titleDirection");
}

// A host alias belongs only to the current catalogue. Never interpret a
// missing alias as a file name in Kobalt's own cover cache.
QString coverFile(const QString &name, const QString &directory,
                  const QHash<QString, QString> &hostCovers)
{
    if (name.startsWith(QLatin1String("host:")))
        return hostCovers.value(name);
    return name.isEmpty() ? QString() : directory + '/' + name;
}

// Qt 5.2 requires a QRunnable even for a single operation.
class RecentTask final : public QRunnable
{
public:
    explicit RecentTask(std::function<void()> work) : work(std::move(work)) { }

    void run() override { work(); }

private:
    std::function<void()> work;
};

class RecentCheck final : public QRunnable
{
public:
    Index snapshot;
    std::shared_ptr<Source> source;
    QString current, target, covers;
    int capacity = 0;
    Store::Checked done;
    QPointer<Store> owner;
    QHash<QString, QString> hostCovers;
    std::shared_ptr<std::atomic_bool> cancelled;

    void run() override
    {
        if (*cancelled)
            return;
        Store::CheckedBooks keys;
        QMap<QString, qint64> missing;
        bool cacheable = true;
        const auto readable = [this, &missing, &cacheable](const Book &book) {
            if (*cancelled)
                return false;
            // A provider grant can change without an index revision, including
            // when a missing grant made room for an older local book.
            const bool local = !book.key.startsWith("content:", Qt::CaseInsensitive)
                    && QDir::isAbsolutePath(book.key);
            if (!local)
                cacheable = false;
            if (source->canRead(book))
                return true;
            // Do not forget a provider document just because its grant expired.
            if (local && !QFileInfo(book.key).exists())
                missing.insert(book.key, book.opened);
            return false;
        };
        if (target.isEmpty()) {
            const auto books = snapshot.recentBooks(current, capacity, readable);
            for (const auto *book : books) {
                if (*cancelled)
                    return;
                const auto path = coverFile(book->cover, covers, hostCovers);
                keys.append(qMakePair(book->key, path.isEmpty() ? QImage() : readShelfCover(path)));
            }
        } else {
            const auto *book = snapshot.recentBook(target);
            if (book && readable(*book))
                keys.append(qMakePair(target, QImage()));
        }
        qt::invoke(
                QCoreApplication::instance(),
                [callback = done, keys, stop = cancelled, shelf = owner, missing, cacheable] {
                    if (*stop || !shelf)
                        return;
                    for (auto it = missing.cbegin(); it != missing.cend(); ++it) {
                        const auto &books = shelf->index().books;
                        const auto book = books.constFind(it.key());
                        if (book != books.cend() && book->opened == it.value())
                            shelf->removeFromRecent(it.key());
                    }
                    callback(keys, cacheable);
                },
                Qt::QueuedConnection);
    }
};
} // namespace

Store::Store(QString directory, std::shared_ptr<Source> source, QObject *parent)
    : QObject(parent),
      directory(directory),
      coverDirectory(directory + "/library-covers"),
      scanner(std::move(source), coverDirectory),
      saving(this)
{
    recentChecks.setMaxThreadCount(1);
    ready = data.loadDatabase(directory);
    if (!ready)
        diagnostic("library-storage-unavailable", {}, kobalt::DiagnosticSeverity::Warning);
    saving.setSingleShot(true);
    saving.setInterval(500);
    connect(&saving, &QTimer::timeout, this, &Store::queueSave);
    scanner.selected = [this](const QString &scope, const QVector<Scanner::HostBook> &host) {
        folderSelected = true;
        fixed->restrictedFolder = scope;
        fixed->books.clear();
        fixed->recentOnly.clear();
        hostCovers.clear();
        const auto &books = data.books;
        for (const auto &book : books)
            if (!book.hidden && inScope(book.key))
                fixed->books.insert(book.key, book);
        for (const auto &entry : host) {
            auto book = entry.book;
            if (book.nativeId.isEmpty() || !inScope(book.key))
                continue;
            const bool systemOnly = entry.supported && !entry.supported();
            if (systemOnly) {
                fixed->books.remove(book.key);
                if (!entry.allowSystemReader || !book.opened)
                    continue;
            }
            const auto dismissed = data.settings.dismissedRecent.value(book.key);
            if (dismissed > 0 && book.opened > dismissed) {
                restoreRecent(book.key);
                saving.start();
            }
            const auto local = fixed->books.constFind(book.key);
            if (local != fixed->books.cend()) {
                book.cover = local->cover;
                fillCatalogueMetadata(book, *local);
            }
            if (!entry.coverPath.isEmpty()) {
                book.cover = QStringLiteral("host:") + book.nativeId;
                hostCovers.insert(book.cover, entry.coverPath);
            }
            auto &entries = systemOnly ? fixed->recentOnly : fixed->books;
            entries.insert(book.key, book);
        }
        if (changed)
            changed(Change::Books);
    };
    scanner.listed = [this](const QString &folder, const QStringList &removed) {
        if (removedFolders.contains(folder))
            return;
        for (const auto &key : removed) {
            if (!editedBooks.contains(key)) {
                // The host can still list a book that left the local scan.
                if (!fixed || fixed->books.value(key).nativeId.isEmpty()) {
                    if (fixed)
                        fixed->books.remove(key);
                    restoreRecent(key);
                }
                dirtyBooks.insert(key, ++revision);
                retireCover(data.removeBook(key));
            }
        }
        if (!removed.isEmpty())
            touch();
    };
    scanner.read = [this](const Book &found) {
        auto book = found;
        const auto known = data.books.constFind(book.key);
        if (editedBooks.contains(book.key) || removedFolders.contains(book.folder)) {
            if (!book.cover.isEmpty()) {
                retireCover(book.cover);
                saving.start();
            }
            return;
        }
        auto change = Change::Scan;
        if (known != data.books.constEnd()) {
            // A changed file keeps its place in the library and its progress.
            // A visibility change can remove a row or restore an earlier sleep-screen selection.
            if (known->hidden != book.hidden && (book.hidden || known->opened > 0))
                change = Change::Books;
            retireCover(known->cover);
            book.added = known->added;
            book.opened = known->opened;
            book.percent = known->percent;
            book.finished = known->finished;
            book.mark = known->mark;
        } else {
            book.added = now();
            const auto prior = pendingOpens.take(book.key);
            if (prior.opened) {
                restoreRecent(book.key);
                book.opened = prior.opened;
                book.percent = prior.percent;
                book.finished = prior.finished;
                change = Change::Books;
            }
        }
        data.books.insert(book.key, book);
        readCount += !book.hidden;
        touchBook(book.key, change);
    };
    scanner.finished = [this] {
        if (std::exchange(rescan, false))
            scan();
        else if (changed)
            changed(Change::Scan);
    };
}

Store::~Store()
{
    mainthread::AllowBlocking allow("library save"); // The Library is closing.
    changed = {};
    scanner.finished = {};
    finishScan();
    queueSave();
    if (!writer.idle())
        writer.flush();
}

QString Store::coverPath(const QString &name) const
{
    return coverFile(name, coverDirectory, hostCovers);
}

void Store::setRecentSource(RecentSource source)
{
    cancelRecentBooks();
    native = std::move(source);
    offered = {};
    ++revision;
}

void Store::checkRecentBooks(const QString &currentKey, const QString &target, int capacity,
                             Checked done)
{
    cancelRecentBooks();
    cancelled = std::make_shared<std::atomic_bool>(false);
    if (native.load) {
        recentChecks.start(
                new RecentTask([load = native.load, currentKey, target, capacity, stop = cancelled,
                                owner = QPointer<Store>(this), done = std::move(done)] {
                    if (*stop)
                        return;
                    Index result;
                    const auto checked = load(result, currentKey, target, capacity, *stop);
                    qt::invoke(
                            QCoreApplication::instance(),
                            [owner, result, checked, stop, done, target] {
                                if (!owner || *stop)
                                    return;
                                if (target.isEmpty())
                                    owner->offered = result;
                                done(checked, true);
                            },
                            Qt::QueuedConnection);
                }));
        return;
    }
    auto *check = new RecentCheck;
    check->cancelled = cancelled;
    check->owner = this;
    check->source = scanner.bookSource();
    check->snapshot = index();
    check->covers = coverDirectory;
    check->hostCovers = hostCovers;
    check->current = currentKey;
    check->target = target;
    check->capacity = capacity;
    check->done = std::move(done);
    recentChecks.start(check);
}

void Store::cancelRecentBooks()
{
    if (cancelled)
        *cancelled = true;
}

bool Store::scanning() const
{
    return scanner.running();
}

void Store::setFixedFolder(const Folder &root, const QString &preferred)
{
    hostCovers.clear();
    fixed = std::make_unique<Index>();
    fixed->folders = { root };
    fixed->settings = data.settings;
    // Start empty, even with a cached global catalogue. The worker must
    // decide which books can be shown before the first frame lists any.
    preferredFolder = QDir::cleanPath(preferred);
    folderSelected = false;
    fixed->restrictedFolder = preferredFolder;
}

bool Store::inScope(const QString &key) const
{
    if (!fixed)
        return true;
    if (!fixed->restrictedFolder.isEmpty())
        return key.startsWith(fixed->restrictedFolder + '/');
    return key.startsWith(fixed->folders.first().key + '/')
            && !key.startsWith(preferredFolder + '/');
}

void Store::scan(bool onOpen)
{
    if (!ready)
        return;
    if (scanner.running()) {
        // A folder added during a scan is listed by the next one.
        rescan = true;
        return;
    }
    editedBooks.clear();
    removedFolders.clear();
    readCount = 0;
    if (fixed) {
        folderSelected = false;
        const auto &root = fixed->folders.first();
        const bool known = data.hasFolder(root.key);
        const bool retireShelf = fixed->restrictedFolder.isEmpty();
        if (retireShelf) {
            // A rescan can switch to a private collection. Retire global
            // rows and actions while the worker checks the preferred folder.
            fixed->books.clear();
            fixed->recentOnly.clear();
            hostCovers.clear();
            fixed->restrictedFolder = preferredFolder;
        }
        if (!known) {
            data.addFolder(root);
            folderRevision = ++revision;
            saving.start();
        }
        scanner.start(data, fixed->folders, {}, preferredFolder,
                      onOpen && known && !data.settings.checkAtStart);
        if (changed)
            changed(retireShelf ? Change::Books : Change::Scan);
        return;
    }
    bool marked = false;
    QStringList outdated;
    for (auto &book : data.books) {
        const bool unavailable = book.folder.isEmpty() && !QFileInfo(book.key).isFile();
        marked = marked || book.unavailable != unavailable;
        book.unavailable = unavailable;
        if (book.folder.isEmpty() && !unavailable && book.needsMetadata())
            outdated.append(book.key);
    }
    if (marked && changed)
        changed(Change::Books);
    if (data.folders.isEmpty() && outdated.isEmpty())
        return;
    scanner.start(data, data.folders, outdated);
    if (changed)
        changed(Change::Scan);
}

void Store::addFolder(const Folder &folder)
{
    addFolders({ folder });
}

void Store::addFolders(const QVector<Folder> &folders)
{
    if (!ready || folders.isEmpty())
        return;
    for (const auto &folder : folders)
        data.addFolder(folder);
    folderRevision = ++revision;
    touch();
    scan();
}

void Store::removeFolder(const QString &key)
{
    if (!ready)
        return;
    if (scanning())
        removedFolders.insert(key);
    QStringList changed;
    for (const auto &cover : data.removeFolder(key, &changed))
        retireCover(cover);
    folderRevision = ++revision;
    for (const auto &book : changed) {
        if (!data.books.contains(book))
            restoreRecent(book);
        dirtyBooks.insert(book, revision);
    }
    touch();
}

bool Store::addBook(const QString &path, const QString &sourceName,
                    const std::function<bool()> &accept, BookInspection *failure)
{
    if (failure)
        *failure = {};
    if (!ready)
        return false;
    const QFileInfo info(path);
    const auto key = info.absoluteFilePath();
    if (!inScope(key))
        return false;
    QFile file(key);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    // A private copy can have a hashed name. Keep the source title without
    // changing which provider opens the copy.
    const auto title = documentTitle(sourceName);
    const auto name = title.isEmpty() ? info.fileName() : title + '.' + bookSuffix(path);
    const auto metadata = readBookMetadata(file, name, coverSize, nullptr, failure);
    if (metadata.result != BookMetadata::Result::Ok || (accept && !accept()))
        return false;
    // A file below a library folder already belongs to it.
    auto book = data.books.value(key);
    const bool known = !book.key.isEmpty();
    book.key = key;
    book.name = name;
    book.size = info.size();
    book.modified = info.lastModified().toMSecsSinceEpoch();
    book.title = metadata.title;
    book.author = metadata.author;
    book.information = metadata.information;
    book.series = metadata.series;
    book.seriesIndex = metadata.seriesIndex;
    book.metadata = metadataVersion;
    book.hidden = false;
    book.unavailable = false;
    if (!known)
        book.added = now();
    if (scanning())
        editedBooks.insert(key);
    retireCover(book.cover);
    {
        // Save the thumbnail for the Library entry when a host adds a book.
        mainthread::AllowBlocking allow("library opening");
        mainthread::BlockingOperation write("library-add-cover");
        QDir().mkpath(coverDirectory);
        book.cover = saveCover(coverDirectory, metadata.cover);
    }
    data.books.insert(key, book);
    if (coverAdded && !book.cover.isEmpty())
        coverAdded(book, metadata.cover);
    touchBook(key);
    return true;
}

bool Store::canEdit(const QString &key) const
{
    // A rescan can retire the shelf or hand a book to the host while the
    // user has a menu open. Never edit the hidden local copy in either case.
    if (!fixed)
        return true;
    const auto book = fixed->books.constFind(key);
    return book != fixed->books.cend() && book->nativeId.isEmpty();
}

void Store::removeBook(const QString &key)
{
    if (!ready || !canEdit(key))
        return;
    if (scanning())
        editedBooks.insert(key);
    restoreRecent(key);
    retireCover(data.removeBook(key));
    touchBook(key);
}

void Store::setMark(const QString &key, Book::Mark mark)
{
    if (!canEdit(key) || !data.books.contains(key))
        return;
    auto &book = data.books[key];
    book.mark = mark;
    if (mark == Book::Mark::Unread) {
        book.percent = 0;
        book.finished = false;
        book.opened = 0;
    }
    touchBook(key);
}

void Store::removeFromRecent(const QString &key)
{
    if (native.load) {
        if (native.dismiss && offered.books.contains(key)) {
            const auto book = offered.books.take(key);
            ++revision;
            recentChecks.start(new RecentTask([dismiss = native.dismiss, book] { dismiss(book); }));
        }
        return;
    }
    const auto *it = index().recentBook(key);
    if (!it)
        return;
    const auto opened = it->nativeId.isEmpty() ? 0 : it->opened;
    data.dismissRecent(key, opened);
    if (fixed)
        fixed->settings.dismissedRecent = data.settings.dismissedRecent;
    settingsRevision = ++revision;
    saving.start();
}

void Store::restoreRecent(const QString &key)
{
    if (data.settings.dismissedRecent.remove(key)) {
        if (fixed)
            fixed->settings.dismissedRecent.remove(key);
        settingsRevision = ++revision;
    }
}

void Store::setOpened(const QString &key)
{
    if (!data.books.contains(key)) {
        if (fixed) {
            auto &pending = pendingOpens[key];
            pending.opened = now();
            pending.finished = false;
        }
        return;
    }
    auto &book = data.books[key];
    restoreRecent(key);
    book.opened = now();
    book.unavailable = false;
    book.mark = Book::Mark::None;
    book.finished = false;
    touchBook(key);
}

void Store::setProgress(const QString &key, int percent, bool finished)
{
    if (!data.books.contains(key)) {
        auto pending = pendingOpens.find(key);
        if (pending != pendingOpens.end()) {
            pending->percent = qBound(0, percent, 100);
            pending->finished = finished;
        }
        return;
    }
    auto &book = data.books[key];
    book.percent = qBound(0, percent, 100);
    book.finished = finished;
    touchBook(key);
}

void Store::setSettings(const Settings &settings)
{
    const auto dismissed = data.settings.dismissedRecent;
    data.settings = settings;
    data.settings.dismissedRecent = dismissed;
    if (fixed)
        fixed->settings = data.settings;
    settingsRevision = ++revision;
    touch(Change::Settings);
}

void Store::finishScan()
{
    // A queued rescan would start a new scan once this one ends.
    rescan = false;
    if (cancelled) {
        cancelRecentBooks();
        mainthread::blocking("library-recent-checks-finish");
        recentChecks.waitForDone();
        cancelled.reset();
    }
    scanner.finish();
}

void Store::save()
{
    saving.stop();
    queueSave();
    // Explicit saves return after the current index reaches storage.
    mainthread::AllowBlocking allow("library save");
    writer.flush();
}

void Store::profileReset()
{
    // Initialize the new catalogue before sending incremental saves. Keep
    // the books, folders and preferences that this Library still knows.
    Index empty;
    ready = (ready ? empty : data).loadDatabase(directory);
    if (!ready)
        return;
    ++revision;
    for (auto book = data.books.cbegin(); book != data.books.cend(); ++book)
        dirtyBooks.insert(book.key(), revision);
    folderRevision = settingsRevision = revision;
    touch();
    scan();
}

void Store::retireCover(const QString &name)
{
    if (!name.isEmpty() && QFileInfo(name).fileName() == name)
        obsoleteCovers.insert(name, ++revision);
}

void Store::queueSave()
{
    if (!ready)
        return;
    const auto persisted = savedRevision.load();
    CatalogueChanges changes;
    for (auto it = dirtyBooks.begin(); it != dirtyBooks.end();) {
        if (it.value() <= persisted) {
            it = dirtyBooks.erase(it);
            continue;
        }
        const auto book = data.books.constFind(it.key());
        if (book == data.books.constEnd())
            changes.removedBooks.append(it.key());
        else
            changes.books.insert(it.key(), *book);
        ++it;
    }
    changes.foldersChanged = folderRevision > persisted;
    changes.settingsChanged = settingsRevision > persisted;
    if (changes.foldersChanged)
        changes.folders = data.folders;
    if (changes.settingsChanged)
        changes.settings = data.settings;
    if (persisted == revision && obsoleteCovers.isEmpty())
        return;
    // Cover retirement alone needs to check references across the catalogue.
    const auto books = obsoleteCovers.isEmpty() ? QMap<QString, Book>() : data.books;
    const bool queued =
            writer.tryPost([this, directory = directory, changes = std::move(changes),
                            version = revision, guard = QPointer<Store>(this), books,
                            covers = obsoleteCovers, coverDirectory = coverDirectory]() mutable {
                const bool ok = savedRevision.load() >= version || changes.saveDatabase(directory);
                if (ok)
                    savedRevision.store(version);
                else
                    diagnostic("library-save-failed", {}, kobalt::DiagnosticSeverity::Error);
                if (ok && !covers.isEmpty()) {
                    auto unused = covers;
                    for (const auto &book : books)
                        unused.remove(book.cover);
                    mainthread::blocking("library-cover-cleanup");
                    for (auto it = unused.constBegin(); it != unused.constEnd(); ++it) {
                        const QString path = coverDirectory + '/' + it.key();
                        if (!QFile::remove(path) && QFile::exists(path))
                            covers.remove(it.key());
                    }
                    // A shared cover comes up for cleanup again when another book drops it.
                    qt::invoke(guard.data(), [guard, covers] {
                        if (!guard)
                            return;
                        for (auto it = covers.constBegin(); it != covers.constEnd(); ++it) {
                            if (guard->obsoleteCovers.value(it.key()) == it.value())
                                guard->obsoleteCovers.remove(it.key());
                        }
                    });
                }
                return ok;
            });
    if (!queued)
        diagnostic("library-save-failed", {}, kobalt::DiagnosticSeverity::Error);
}

void Store::touchBook(const QString &key, Change change)
{
    if (fixed) {
        const auto book = data.books.constFind(key);
        const auto host = fixed->books.find(key);
        if (host != fixed->books.end() && !host->nativeId.isEmpty()) {
            // Metadata can arrive after the host row. Keep its opening route
            // and progress, even when the file reader cannot parse the book.
            if (book != data.books.constEnd() && !book->hidden) {
                if (!host->cover.startsWith(QLatin1String("host:")))
                    host->cover = book->cover;
                fillCatalogueMetadata(*host, *book);
            }
        } else if (book != data.books.constEnd() && !book->hidden && inScope(key))
            fixed->books.insert(key, *book);
        else
            fixed->books.remove(key);
    }
    dirtyBooks.insert(key, ++revision);
    touch(change);
}

void Store::touch(Change change)
{
    saving.start();
    if (changed)
        changed(change);
}

SavedProgress savedProgress(const QJsonObject &state)
{
    return { qBound(0, state.value("percent").toInt(), 100),
             !state.value("finished_position").toString().isEmpty() };
}
} // namespace kobalt::library
