#include "periodic_sync.h"
#include "hosts/kobo/common/native_wifi_power.h"
#include "support/diagnostics.h"
#include <QCoreApplication>
#include <QPointer>
#include <QThread>
#include <utility>

namespace kobalt::nickel_qt5 {
bool (*nativePeriodicSyncReady)(const void *);
static QPointer<QObject> libraryOwner;

void holdLibraryWifi(QObject *owner, std::function<bool(quintptr)> holding)
{
    // Never swallow the scheduler's connection without its preflight hook.
    if (!nativePeriodicSyncReady || !nativeConnectWirelessSilently)
        return;
    libraryOwner = owner;
    holdNativeWifiOff(owner, std::move(holding));
}
} // namespace kobalt::nickel_qt5

extern "C" __attribute__((visibility("default"))) bool
kobalt_periodic_sync_ready(const void *scheduler)
{
    using namespace kobalt::nickel_qt5;
    // startSync() reschedules on a failed check. Once
    // startSync() requests Wi-Fi, Nickel vetoes suspend until finishSync().
    if (qApp && QThread::currentThread() == qApp->thread() && libraryOwner) {
        kobalt::diagnostic("library-sync-deferred");
        return false;
    }
    return nativePeriodicSyncReady(scheduler);
}
