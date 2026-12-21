#include "reader_coordinator.h"
#include "library_session.h"
#include "library_tab.h"
#include "storage/reader_storage.h"
#include "native_lifecycle.h"
#include "native_recent.h"
#include "native_progress.h"
#include "nickel_database.h"
#include "recent_volumes.h"
#include "reader_host_services.h"
#include "app/reader_window.h"
#include "library/book_metadata.h"
#include "support/qt_compat.h"
#include <QApplication>
#include <QElapsedTimer>

namespace kobalt::nickel {
namespace {
using Books = QVector<ReaderWindow::RecentBook>;

struct Offer
{
    QString stamp;
    RecentReader reader = RecentReader::Kobalt;
};

struct Result
{
    Books books;
    QHash<QString, BookRequest> nativeRequests;
    QHash<QString, Offer> offered;
};

struct Drawer
{
    quint64 request = 0;
    bool checking = false;
    ReaderWindow::RecentBooksReady waiting;
    std::shared_ptr<const Result> cached;
    quint64 revision = 0;
    int capacity = 0;
    QElapsedTimer age;
    QHash<QString, Offer> offered;
};

// Run only on the profile writer. Reads of Nickel's database use a separate
// read-only connection and finish before any Kobalt state is written.
bool loadBooks(const QString &directory, const QString &current, const QString &target,
               const QString &remove, const QString &stamp, int capacity, Result &result,
               bool allowNative = false, const RememberedBooks &remembered = {})
{
    const auto name = QStringLiteral("nickel-recent-books");
    constexpr int limit = 256 * 1024;
    const auto saved = storage::readRecord(directory, name, {}, limit);
    if (saved.status != storage::ReadStatus::Ok && saved.status != storage::ReadStatus::Missing)
        return false;
    auto state = saved.object;
    if (state.contains("dismissed") && !state.value("dismissed").isObject())
        return false;
    auto dismissed = state.value("dismissed").toObject();
    const auto before = dismissed;
    if (!remove.isEmpty()) {
        dismissed.insert(remove, stamp);
    } else {
        const auto volumes = recentVolumes(NickelDatabase().connection(), current, dismissed,
                                           capacity, target, allowNative, remembered);
        for (const auto &volume : volumes) {
            if (!volume.nativeRequest.identity.isEmpty())
                result.nativeRequests.insert(volume.id, volume.nativeRequest);
            QImage cover;
            if (target.isEmpty() && !volume.cover.isEmpty()
                && QFileInfo(volume.cover).size() <= 128 * 1024)
                cover = library::readShelfCover(volume.cover);
            result.books.append({ volume.id, volume.title, cover });
            result.offered.insert(volume.id, Offer{ volume.stamp });
        }
    }
    if (dismissed == before)
        return true;
    state.insert("schema", 1);
    state.insert("dismissed", dismissed);
    return storage::writeRecord(directory, name, {}, state, limit);
}
} // namespace

void ReaderCoordinator::enableLibraryOpening()
{
    library->canOpenLockedBook = [](const QString &id) {
        return canOpenRecentVolume(id, RecentReader::Nickel);
    };
    library->openNativeBook = [this](const QString &identity, LibraryOpening opening) {
        const auto storage = NativeLifecycle::stockStorageGeneration();
        if (!storage || !library || updating || busy || lifecycle->blocked() || lifecycle->draining
            || NativeLifecycle::suspended() || !available() || !bindings_.enabled()
            || !canOpenRecentVolume(identity, opening.reader))
            return false;
        // A book chosen while the previous reader drains must wait for that
        // reader and the Library scanner to release the profile. Recheck the
        // volume after the handoff, before Nickel can authorize it.
        library->finish([this, session = library, identity, opening, storage] {
            if (!session || session != library || lifecycle->blocked())
                return;
            // The Store must go before Nickel authorizes the book. Keep only
            // its last frame and the full-screen page, including any prepared
            // reader already parented there.
            if (libraryPage && libraryPage->holdForSwitch()) {
                session->setParent(nullptr);
                readerPage = std::move(libraryPage);
            }
            connect(
                    session.data(), &QObject::destroyed, this,
                    [this, identity, opening, storage, epoch = generation] {
                        // A newer transition owns the page and its cleanup.
                        if (epoch != generation)
                            return;
                        if (!updating && idle() && !lifecycle->blocked()
                            && !NativeLifecycle::suspended()
                            && NativeLifecycle::stockStorageGeneration() == storage) {
                            if (recentAction)
                                recentAction->deleteLater();
                            if (opening.reader == RecentReader::Nickel)
                                releaseReaderPage();
                            if (!openRecentVolume(identity, this, recentAction, opening))
                                openLibrary();
                        }
                        // A native prompt can defer authorization. Keep the
                        // frame only when begin() accepted the opening.
                        if (!busy && !run.reader)
                            releaseReaderPage();
                    },
                    Qt::QueuedConnection);
            closeLibrary();
        });
        return true;
    };
}

void ReaderCoordinator::enableRecentBooks(const QString &directory,
                                          QPointer<NativeProgress> progress)
{
    recentTarget.clear();
    if (!recentOpeningAvailable())
        return;
    const auto reader = run.reader;
    const QPointer<ReaderCoordinator> guard(this);
    const auto drawer = std::make_shared<Drawer>();
    const auto current = run.identity;
    const auto storage = NativeLifecycle::stockStorageGeneration();
    const auto active = [guard, reader, storage, progress] {
        return guard && progress && !progress->deviceTransition() && reader
                && guard->run.reader == reader && !guard->busy && guard->recentTarget.isEmpty()
                && !guard->homeNavigation.pending() && !guard->lifecycle->blocked()
                && !guard->lifecycle->draining && !NativeLifecycle::suspended()
                && NativeLifecycle::stockStorageGeneration() == storage
                && reader->recentBooksEnabled() && !reader->asleep() && reader->canReload();
    };
    reader->cancelRecentBooks = [drawer] {
        ++drawer->request;
        drawer->waiting = {};
        drawer->offered.clear();
        drawer->checking = false;
    };
    reader->removeRecentBook = [=](const QString &id) {
        if (!active() || drawer->checking || !drawer->offered.contains(id))
            return;
        drawer->cached.reset();
        const auto stamp = drawer->offered.take(id).stamp;
        guard->recentWriter.post(
                [=] {
                    Result unused;
                    return NativeLifecycle::stockStorageGeneration() == storage
                            && loadBooks(directory, current, {}, id, stamp, 0, unused);
                },
                {});
    };
    const auto check = [=](const QString &target, int capacity,
                           ReaderWindow::RecentBooksReady ready) {
        const auto revision = progress->recentBooksRevision();
        if (target.isEmpty()) {
            if (drawer->waiting && drawer->capacity == capacity && drawer->revision == revision) {
                drawer->waiting = std::move(ready);
                return;
            }
            // Without all of Nickel's signals, limit reuse to the normal progress poll interval.
            if (drawer->cached && drawer->capacity == capacity && drawer->revision == revision
                && (progress->signalsRecentBooks() || !drawer->age.hasExpired(60000))) {
                const auto cached = drawer->cached;
                drawer->offered = cached->offered;
                ready(cached->books);
                return;
            }
            drawer->cached.reset();
            drawer->waiting = std::move(ready);
            drawer->revision = revision;
            drawer->capacity = capacity;
        }
        const auto request = ++drawer->request;
        const auto result = std::make_shared<Result>();
        const bool allowNative = readerBrand() == ReaderBrand::Kobo;
        const auto remembered = rememberedBooks();
        guard->recentWriter.post(
                [=] {
                    return NativeLifecycle::stockStorageGeneration() == storage
                            && loadBooks(directory, current, target, {}, {}, capacity, *result,
                                         allowNative, remembered);
                },
                [=](bool ok) {
                    qt::invoke(
                            qApp,
                            [=] {
                                if (request != drawer->request)
                                    return;
                                drawer->checking = false;
                                auto reply = std::exchange(drawer->waiting, {});
                                if (!active())
                                    return;
                                if (target.isEmpty()) {
                                    // Match providers on the GUI thread. Nickel alone authorizes
                                    // a protected title when the reader actually opens it.
                                    for (auto &book : result->books) {
                                        const auto it = result->nativeRequests.constFind(book.key);
                                        if (it != result->nativeRequests.cend()
                                            && !bookProviders().resolve(it.value())) {
                                            book.opensInNickel = true;
                                            result->offered[book.key].reader = RecentReader::Nickel;
                                        }
                                    }
                                    if (ok && !result->books.isEmpty()
                                        && revision == progress->recentBooksRevision()) {
                                        drawer->cached = result;
                                        drawer->age.start();
                                    }
                                    drawer->offered = result->offered;
                                    reply(result->books);
                                    return;
                                }
                                const auto destination = drawer->offered.value(target).reader;
                                if (!ok || !result->offered.contains(target)
                                    || !canOpenRecentVolume(target, destination)) {
                                    drawer->cached.reset();
                                    if (reader->recentBookUnavailable)
                                        reader->recentBookUnavailable();
                                    return;
                                }
                                // The normal close owns progress, sync and any save prompt.
                                guard->recentTarget = target;
                                guard->recentReader = destination;
                                reader->close();
                            },
                            Qt::QueuedConnection);
                });
    };
    reader->recentBooks = [=](int capacity, ReaderWindow::RecentBooksReady ready) {
        // A lookup without a reply prepares the row. It must never replace a
        // request from the drawer or clear the choices already on screen.
        if (!ready) {
            if (drawer->waiting || !drawer->offered.isEmpty())
                return;
            ready = [](const auto &) { };
        }
        if (!active() || drawer->checking) {
            ready({});
            return;
        }
        drawer->offered.clear();
        check({}, capacity, ready);
    };
    reader->openRecentBook = [=](const QString &target) {
        if (!active() || drawer->checking || !drawer->offered.contains(target))
            return false;
        guard->recentTap = takeOpeningTap();
        if (!guard->recentTap.press.isValid())
            guard->recentTap.press.start();
        if (!guard->recentTap.release.isValid())
            guard->recentTap.release.start();
        drawer->checking = true;
        check(target, 1, {});
        return true;
    };
}

void ReaderCoordinator::finishRecentOpening()
{
    const auto target = std::exchange(recentTarget, {});
    if (target.isEmpty() || NativeLifecycle::suspended() || lifecycle->blocked()
        || lifecycle->draining || busy || run.reader || updating) {
        if (!busy)
            hideLoading();
        return;
    }
    // Keep Nickel's action alive through asynchronous authorization.
    if (recentAction)
        recentAction->deleteLater();
    // The old reader has closed. Cancel now uses its Back destination.
    LibraryOpening next{ libraryTab::requested() };
    next.tap = recentTap;
    next.reader = recentReader;
    // Give Nickel its page back before it presents a prompt or its own reader.
    if (recentReader == RecentReader::Nickel)
        releaseReaderPage();
    if (!openRecentVolume(target, this, recentAction, next) && next.fromLibrary)
        openLibrary();
    // A native prompt can defer or refuse authorization. Release the old
    // page unless begin() has taken ownership of the switch.
    if (!busy)
        hideLoading();
}
} // namespace kobalt::nickel
