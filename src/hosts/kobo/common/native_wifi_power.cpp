#include "native_wifi_power.h"
#include "browser_handoff.h"
#include "native_sync_network.h"
#include "update_wifi.h"
#include "platform/api/reader_host_services.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include <QApplication>
#include <QPointer>
#include <QThread>
#include <QWidget>
#include <memory>
#include <utility>

namespace kobalt {
void saveNativeWifiPower(QObject *context, const NativeWifiPowerBindings &bindings,
                         WifiPowerMoment moment, std::function<void(bool)> done)
{
    if (!bindings.valid() || UpdateWifiUse::active() || !bindings.wifiOn() || bindings.busy()) {
        done(false);
        return;
    }
    QPointer<QObject> guard(context);
    auto answered = std::make_shared<bool>(false);
    const auto answer = [guard, bindings, moment, done, answered](BluetoothPower power) {
        if (!guard || std::exchange(*answered, true))
            return;
        // Wi-Fi or Nickel's sync may have changed while the query ran.
        if (power != BluetoothPower::Off || UpdateWifiUse::active() || !bindings.wifiOn()
            || bindings.busy()) {
            diagnostic("wifi-power-saver-kept", qt::object({ { "bluetooth", int(power) } }));
            done(false);
            return;
        }
        const auto turnOff = [&] {
            mainthread::BlockingOperation wait("wifi-off");
            bindings.turnOff();
        };
        if (moment == WifiPowerMoment::Sleep) {
            mainthread::AllowBlocking allow("wifi-off at sleep");
            turnOff();
        } else {
            // Nickel waits for child processes here. A quiet reader can
            // still receive a tap, so report the wait as interactive.
            turnOff();
        }
        // Nickel can notify listeners synchronously during shutdown.
        if (guard)
            done(true);
    };
    bindings.bluetooth(context, answer);
    // Opening has a synchronous snapshot. Only pending queries need a deadline.
    if (guard && !*answered)
        qt::later(nativeWifiPowerDeadlineMs, context,
                  [answer] { answer(BluetoothPower::Unknown); });
}

void (*nativeConnectWirelessSilently)(void *);

namespace {
QPointer<QObject> holdOwner;
std::function<bool(quintptr)> holdDecision;
} // namespace

void holdNativeWifiOff(QObject *owner, std::function<bool(quintptr)> holding)
{
    holdOwner = owner;
    holdDecision = std::move(holding);
}

bool nativeWifiHeldOff(quintptr caller)
{
    if (!holdOwner || !holdDecision || NativeSyncNetwork::preparing())
        return false;
    // Nickel's browser connects for the page it opens over the reader.
    if (BrowserHandoff::activeFor(qobject_cast<QWidget *>(holdOwner.data())))
        return false;
    return holdDecision(caller);
}
} // namespace kobalt

// Capture the caller here. Scheduled sync, the store and the wake routine
// all use the same silent connection entry point.
extern "C" __attribute__((visibility("default"))) void
kobalt_connect_wireless_silently(void *workflow)
{
    using namespace kobalt;
    const auto caller = reinterpret_cast<quintptr>(__builtin_return_address(0));
    if (qApp && QThread::currentThread() == qApp->thread() && nativeWifiHeldOff(caller)) {
        diagnostic("wifi-power-saver",
                   qt::object({ { "moment", "nickel-connection" }, { "held", true } }));
        return;
    }
    diagnostic("wifi-request", { { "source", QStringLiteral("nickel-silent") } });
    nativeConnectWirelessSilently(workflow);
}
