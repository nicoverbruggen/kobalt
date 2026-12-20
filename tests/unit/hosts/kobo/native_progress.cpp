#include "hosts/kobo/common/native_progress.h"
#include "hosts/kobo/common/tolino_progress.h"
#include "check.h"
#include <QCoreApplication>
#include <functional>
#include <thread>

// Emit Nickel's signals without calling the PLT hooks. Calls inside Nickel
// can bypass those hooks, while Qt still delivers the connected signals.
class PlugWorkflowManager : public QObject
{
    Q_OBJECT
public:
    static PlugWorkflowManager *sharedInstance();
signals:
    void aboutToConnect();
    void aboutToUnplug();
    void startedProcessing();
    void doneProcessing();
public slots:

    void unplugged() { emit aboutToUnplug(); }
};

PlugWorkflowManager *PlugWorkflowManager::sharedInstance()
{
    static PlugWorkflowManager manager;
    return &manager;
}

class PlugManager : public QObject
{
    Q_OBJECT
public:
    static PlugManager *sharedInstance();
signals:
    void unplugged();
};

PlugManager *PlugManager::sharedInstance()
{
    static PlugManager manager;
    return &manager;
}

void kobalt::NativeProgress::receiveBookmark(const kobalt::Volume &) { }

struct Volume
{
};

class VolumeManager : public QObject
{
    Q_OBJECT
public:
    static VolumeManager *sharedInstance();
signals:
    void volumeChanged(Volume);
    void volumeAddedOrRemoved();
};

VolumeManager *VolumeManager::sharedInstance()
{
    static VolumeManager manager;
    return &manager;
}

class N3SyncManager : public QObject
{
    Q_OBJECT
public:
    static N3SyncManager *sharedInstance();
signals:
    void finished();
    void userProfileUpdated();
};

N3SyncManager *N3SyncManager::sharedInstance()
{
    static N3SyncManager manager;
    return &manager;
}

// A fake of the firmware adapter's read, which this test does not link. It
// returns `openingRow` and runs `duringRead` where the query would run.
namespace {
kobalt::ReadingProgress openingRow;
std::function<void()> duringRead;
} // namespace

kobalt::ReadingProgress kobalt::NativeProgress::read(QString *) const
{
    invalidatePoll();
    if (duringRead)
        duringRead();
    return openingRow;
}

namespace {
// Checks that the opening read counts as the first progress check, and that
// no Nickel change signalled during or after it is lost.
void openingRead()
{
    const kobalt::ReadingProgress row{ "opening-fixture", "chapter.xhtml#one", 1, 1, true };
    auto *sync = N3SyncManager::sharedInstance();
    {
        kobalt::NativeProgress progress(QStringLiteral("opening-fixture"));
        openingRow = row;
        require(progress.readOpening().valid, "the opening reads Nickel's row");
        require(!progress.takeChange(), "a successful opening read leaves no check pending");
        emit sync->finished();
        require(progress.takeChange(), "a sync after the opening read asks for a check");
    }
    {
        // Nickel's sync manager can signal from another thread. Qt queues
        // the signal to this thread, so it is handled after the read returns.
        kobalt::NativeProgress progress(QStringLiteral("opening-fixture"));
        int notifications = 0;
        progress.changeAvailable = [&] { ++notifications; };
        duringRead = [sync] { std::thread([sync] { emit sync->finished(); }).join(); };
        require(progress.readOpening().valid, "the opening reads Nickel's row");
        duringRead = {};
        QCoreApplication::processEvents();
        require(notifications == 1 && progress.takeChange(),
                "a sync signalled during the opening read still asks for a check");
        // The query does not run the event loop, so this cannot happen on a
        // device. The case pins the order: the change is cleared before the
        // read, so a signal handled during the read stays.
        duringRead = [sync] { emit sync->userProfileUpdated(); };
        require(progress.readOpening().valid, "the opening reads Nickel's row");
        duringRead = {};
        require(progress.takeChange(),
                "an account update during the opening read still asks for a check");
    }
    {
        kobalt::NativeProgress progress(QStringLiteral("opening-fixture"));
        openingRow = {};
        require(!progress.readOpening().valid, "a busy database fails the opening read");
        require(progress.takeChange(), "a failed opening read leaves the first check pending");
        require(!progress.readOpening().valid && !progress.takeChange(),
                "a failed read does not ask for a check that was not pending");
    }
    openingRow = {};
}
} // namespace

// Checks Tolino bookmark verification, the opening read, and that Nickel sync, account and USB signals notify the reader once a USB transition ends.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QVariantMap bookmark{ { "position", "chapter.xhtml#p:7" },
                          { "currentPosition", "2" },
                          { "lastPosition", "35" },
                          { "progress", float(2.0 / 35) },
                          { "modified", qint64(123456) },
                          { "deletedLocally", false } };
    const auto matches = [&] {
        return kobalt::tolinoBookmarkMatches(bookmark, "chapter.xhtml#p:7", 2, 35);
    };
    require(matches(), "native string page counts and float fractions round trip");
    for (const auto &field : { "position", "currentPosition", "lastPosition", "progress",
                               "modified", "deletedLocally" }) {
        const auto original = bookmark.take(field);
        require(!matches(), "partial native saves cannot pass verification");
        bookmark.insert(field, original);
    }
    bookmark["currentPosition"] = "2invalid";
    require(!matches(), "malformed page count is not a zero page");
    bookmark["currentPosition"] = 2;
    bookmark["progress"] = 0.8;
    require(!matches(), "a stale Tolino fraction cannot verify content-only progress");
    bookmark["progress"] = float(2.0 / 35);
    bookmark["deletedLocally"] = true;
    require(!matches(), "deleted native bookmark cannot verify a save");
    bookmark["deletedLocally"] = false;
    require(!kobalt::tolinoBookmarkMatches(bookmark, "chapter.xhtml#p:7", 0, 0),
            "empty pagination cannot divide by zero");
    bookmark["currentPosition"] = 35;
    bookmark["progress"] = 1.;
    require(kobalt::tolinoBookmarkMatches(bookmark, "chapter.xhtml#p:7", 35, 35),
            "finished progress uses the complete book");
    openingRead();
    auto *usb = PlugWorkflowManager::sharedInstance();
    auto *plug = PlugManager::sharedInstance();
    QObject::connect(plug, &PlugManager::unplugged, usb, &PlugWorkflowManager::unplugged);
    kobalt::NativeProgress progress(QStringLiteral("cancel-unplug-fixture"));
    require(!progress.deviceTransition(), "reading starts outside a USB transition");
    require(progress.signalsChanges(),
            "connected sync and USB signals replace the minute progress read");
    progress.takeChange();
    int notifications = 0;
    progress.changeAvailable = [&] {
        require(!progress.deviceTransition(),
                "progress notifications wait for the transition to finish");
        require(progress.takeChange(), "a notification exposes the pending progress change");
        ++notifications;
    };
    const auto changes = progress.changes();
    const auto initial = progress.recentBooksRevision();
    require(progress.signalsRecentBooks(), "Nickel can invalidate the Recent books drawer");
    auto *volumes = VolumeManager::sharedInstance();
    emit volumes->volumeChanged({});
    emit volumes->volumeAddedOrRemoved();
    require(progress.recentBooksRevision() == initial + 2 && progress.changes() == changes
                    && notifications == 0,
            "Library changes invalidate covers without polling the current book");
    emit N3SyncManager::sharedInstance() -> finished();
    emit N3SyncManager::sharedInstance() -> userProfileUpdated();
    require(notifications == 2, "sync and account signals notify the reader without polling");
    // The reading session keeps Nickel's book record until this count moves.
    require(progress.recentBooksRevision() == initial + 4,
            "sync and account changes invalidate the drawer");
    require(progress.changes() == changes + 2,
            "sync and account signals did not count as changes of Nickel's data");
    progress.changeAvailable = [&] {
        require(!progress.deviceTransition(),
                "USB notifications wait for the transition to finish");
        ++notifications;
    };

    for (int attempt = 0; attempt != 2; ++attempt) {
        // Cancel keeps the book open. Removing the charge-only cable then
        // runs Nickel's unplug slot, without a processing cycle or PLT hook.
        kobalt::NativeProgress::disconnected();
        require(!progress.deviceTransition(), "Cancel keeps page navigation available");
        progress.takeChange();
        emit plug->unplugged();
        require(progress.deviceTransition(), "unplug starts a progress transition");
        QCoreApplication::processEvents();
        require(!progress.deviceTransition(),
                "Cancel then unplug restores page navigation without a PLT hook");
        require(progress.takeChange(), "unplug makes native progress eligible for rechecking");
        require(notifications == 4 + attempt * 2,
                "charge-only disconnect and unplug notify the reader");
    }

    emit usb->aboutToConnect();
    require(progress.deviceTransition(), "confirmed connection blocks progress access");
    emit usb->startedProcessing();
    emit plug->unplugged();
    QCoreApplication::processEvents();
    kobalt::NativeProgress::disconnected();
    require(progress.deviceTransition(),
            "unplug cannot release progress during storage processing");
    require(notifications == 6, "storage processing does not notify before it finishes");
    emit usb->doneProcessing();
    require(!progress.deviceTransition(), "processing completion releases progress");
    require(notifications == 7 && progress.takeChange(),
            "processing completion notifies with a pending change");
    require(progress.recentBooksRevision() == initial + 9, "USB transitions invalidate the drawer");
    require(progress.changes() == changes + 7,
            "each notification counts as one change, also after takeChange()");
}

#include "native_progress.moc"
