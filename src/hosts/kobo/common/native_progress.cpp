#include "native_progress.h"
#include "native_symbol.h"
#include <dlfcn.h>
#include <utility>

namespace kobalt {
namespace {
quint64 nextConnectionId = 0;
} // namespace

QPointer<NativeProgress> NativeProgress::active;
#ifndef KOBALT_READER_HARDWARE
bool NativeProgress::failNextWrite = false;
#endif
NativeProgress::NativeProgress(QString identity, bool cloud)
    : book(std::move(identity)), koboCloud(cloud), connectionId(++nextConnectionId)
{
    active = this;
#ifndef KOBALT_READER_HARDWARE
    failNextWrite = false;
#endif
    bool usbSignalled = false, syncSignalled = false;
    const auto manager = symbol<QObject *(*)()>("_ZN19PlugWorkflowManager14sharedInstanceEv");
    if (manager) {
        auto *usb = manager();
        connect(usb, SIGNAL(aboutToConnect()), this, SLOT(beginTransition()));
        connect(usb, SIGNAL(aboutToUnplug()), this, SLOT(beginTransition()));
        connect(usb, SIGNAL(startedProcessing()), this, SLOT(beginProcessing()));
        usbSignalled = bool(connect(usb, SIGNAL(doneProcessing()), this, SLOT(endTransition())));
    }
    if (const auto plug = symbol<QObject *(*)()>("_ZN11PlugManager14sharedInstanceEv")) {
        // Nickel can call its unplug slot without passing through the PLT
        // hook. Wait for that slot to finish before clearing a charge-only
        // transition; an exported session still waits for doneProcessing.
        connect(plug(), SIGNAL(unplugged()), this, SLOT(finishUnplug()), Qt::QueuedConnection);
    }
    if (const auto sync = symbol<QObject *(*)()>("_ZN13N3SyncManager14sharedInstanceEv")) {
        const bool finished = bool(connect(sync(), SIGNAL(finished()), this, SLOT(markChanged())));
        const bool profile =
                bool(connect(sync(), SIGNAL(userProfileUpdated()), this, SLOT(markChanged())));
        syncSignalled = finished && profile;
    }
    const auto volumes = symbol<QObject *(*)()>("_ZN13VolumeManager14sharedInstanceEv");
    if (auto *manager = volumes ? volumes() : nullptr) {
        const bool changedBook = bool(
                connect(manager, SIGNAL(volumeChanged(Volume)), this, SLOT(markLibraryChanged())));
        const bool membership = bool(
                connect(manager, SIGNAL(volumeAddedOrRemoved()), this, SLOT(markLibraryChanged())));
        librarySignalled = changedBook && membership;
    }
    // Without these signals the reader falls back to reading Nickel's saved
    // position once a minute.
    signalled = usbSignalled && syncSignalled;
}

std::function<bool()> NativeProgress::syncQuery()
{
    const auto manager = symbol<QObject *(*)()>("_ZN13N3SyncManager14sharedInstanceEv");
    const auto syncing = symbol<bool (*)(const QObject *)>("_ZNK15SyncManagerBase9isSyncingEv");
    if (!manager || !syncing)
        return {};
    return [manager, syncing] {
        const auto *current = manager();
        return current && syncing(current);
    };
}

NativeProgress::~NativeProgress()
{
    if (active == this)
        active.clear();
}

void NativeProgress::disconnected()
{
    if (active)
        active->finishUnplug();
}
} // namespace kobalt
