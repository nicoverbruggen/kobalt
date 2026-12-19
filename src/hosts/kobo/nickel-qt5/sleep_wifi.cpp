#include "sleep_wifi.h"
#include "wifi_override.h"
#include "hosts/kobo/common/native_lifecycle.h"
#include "hosts/kobo/common/native_symbol.h"
#include "hosts/kobo/common/native_sync_network.h"
#include "hosts/kobo/common/native_ui.h"
#include "hosts/kobo/common/reader_host_services.h"
#include "hosts/kobo/common/update_wifi.h"
#include "hosts/kobo/nickel-fixes/wifi-idle/nickelfix/sync/code_signature.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "sync/kosync.h"
#include <QFileInfo>
#include <QPointer>
#include <QSettings>
#include <memory>
#include <utility>

namespace kobalt::nickel_qt5 {
namespace {
void retained(const char *reason)
{
    diagnostic("wifi-retained", { { "scope", "sleep" }, { "reason", reason } });
}

WifiOverride &wifiOverride()
{
    static WifiOverride setting(NativeLifecycle::stockStorageGeneration, [] {
        const auto path = QStringLiteral("/mnt/onboard/.kobo/Kobo/Kobo eReader.conf");
        if (!QFileInfo(path).isReadable())
            return true;
        QSettings settings(path, QSettings::IniFormat);
        return settings.value("DeveloperSettings/ForceWifiOn", false).toBool()
                || settings.status() != QSettings::NoError;
    });
    return setting;
}

quintptr wakeReconnectReturn()
{
    // On the 4.38, 4.45 and 4.46 builds in power-mechanisms.md the wake callback
    // follows qt_metacast. Verify the surrounding calls and the hooked import
    // before using the return address. Other layouts keep Nickel's reconnect.
    const auto anchor = symbol<void *>("_ZN18Nickel3Application11qt_metacastEPKc");
    if (!anchor || !nativeConnectWirelessSilently)
        return 0;
    const auto memory = nfx::ModuleMemory::containing(anchor);
    const auto pc = (reinterpret_cast<quintptr>(anchor) & ~quintptr(1)) + 0x76;
    const auto workflow = symbol<quintptr>("_ZN23WirelessWorkflowManager14sharedInstanceEv");
    if (!memory.contains(pc - 8, 22, nfx::Read | nfx::Execute)
        || !nfx::callsSymbol(memory, pc - 8, workflow)
        || !nfx::callsSymbol(memory, pc - 4,
                             reinterpret_cast<quintptr>(&kobalt_connect_wireless_silently))
        || !nfx::callsSymbol(memory, pc, symbol<quintptr>("_ZN13StylusManager14sharedInstanceEv"))
        || !nfx::callsSymbol(memory, pc + 6,
                             symbol<quintptr>("_ZN13StylusManager22enableStylusTipWarningEb"))
        || !nfx::callsSymbol(memory, pc + 10, workflow))
        return 0;
    return pc;
}
} // namespace

bool skipWakeReconnect(quintptr caller, quintptr verifiedReturn, BluetoothPower bluetooth,
                       const NativeWifiPowerBindings &api)
{
    // The Thumb link register can include the instruction set bit.
    return verifiedReturn && (caller & ~quintptr(1)) == verifiedReturn
            && bluetooth == BluetoothPower::Off && !UpdateWifiUse::active() && !api.wifiOn()
            && !api.busy();
}

void WifiPowerRequest::start(NativeWifiPowerBindings api, WifiPowerMoment moment,
                             BluetoothPower openingPower, std::function<bool()> sleeping,
                             std::function<void(bool)> done)
{
    const bool sleep = moment == WifiPowerMoment::Sleep;
    // Never wait for D-Bus on the way to the first interactive page.
    // Unknown keeps Wi-Fi on. Sleep still makes its own fresh query.
    if (!sleep) {
        api.bluetooth = [openingPower](QObject *, std::function<void(BluetoothPower)> answer) {
            answer(openingPower);
        };
    }
    api.busy = [this, busy = api.busy, sleep, sleeping] {
        return interrupted || (sleep && !sleeping()) || busy();
    };
    const auto *reason = sleep ? "wifi-off at sleep" : "wifi-off before reader input";
    saveNativeWifiPower(this, api, reason, [this, done](bool off) {
        deleteLater();
        done(off);
    });
}

void configureWifiPower(ReaderHostServices &services, QObject *lifecycle)
{
    if (NativeLifecycle::onboardSettingsAvailable())
        wifiOverride().refresh();
    // This workflow does not check the developer override on firmware 4.
    services.integrations.syncNetwork = [syncing = services.integrations.nickelSyncing] {
        if (NativeLifecycle::onboardSettingsAvailable())
            wifiOverride().refresh();
        return std::make_unique<NativeSyncNetwork>(syncing, [] {
            return NativeLifecycle::onboardSettingsAvailable() && !wifiOverride().keepOn();
        });
    };
    if (services.hardware.brand != ReaderBrand::Kobo || !services.integrations.nickelSyncing)
        return;
    const auto wireless = symbol<QObject *(*)()>("_ZN15WirelessManager14sharedInstanceEv");
    const auto up = symbol<bool (*)(QObject *)>("_ZNK15WirelessManager2upEv");
    const auto workflow = symbol<QObject *(*)()>("_ZN23WirelessWorkflowManager14sharedInstanceEv");
    const auto connecting =
            symbol<bool (*)(QObject *)>("_ZNK23WirelessWorkflowManager12isConnectingEv");
    const auto turnOff = symbol<void (*)(QObject *)>("_ZN23WirelessWorkflowManager11turnWifiOffEv");
    const auto bluetooth = symbol<QObject *(*)()>("_ZN16BluetoothManager14sharedInstanceEv");
    const auto powerManager =
            symbol<QObject *(*)()>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
    if (!wireless || !up || !workflow || !connecting || !turnOff || !bluetooth || !powerManager)
        return;
    QPointer<QObject> radio = wireless(), manager = workflow();
    QPointer<QObject> adapter = bluetooth(), power = powerManager();
    if (!radio || !manager || !adapter || !power)
        return;

    NativeWifiPowerBindings api;
    api.wifiOn = [radio, up] { return radio && up(radio); };
    api.busy = [radio, manager, connecting, syncing = services.integrations.nickelSyncing] {
        return !radio || !manager || !NativeLifecycle::onboardSettingsAvailable()
                || connecting(manager) || NativeSyncNetwork::preparing() || syncing()
                || kosync::networkInUse(0) || wifiOverride().keepOn();
    };
    api.bluetooth = queryNativeBluetoothPower;
    api.turnOff = [manager, turnOff] { turnOff(manager); };
    const QPointer<QObject> observer(lifecycle);
    services.hardware.turnOffWifi = [api, adapter, power,
                                     observer](QObject *context, WifiPowerMoment moment,
                                               std::function<void(bool)> done) {
        auto *request = new WifiPowerRequest(context);
        if (!adapter || !power
            || !QObject::connect(adapter, SIGNAL(adapterPowered(bool)), request,
                                 SLOT(bluetoothChanged(bool)))
            || !QObject::connect(power, SIGNAL(resumingFromSleep()), request, SLOT(wake()))) {
            delete request;
            done(false);
            return;
        }
        request->start(
                api, moment,
                moment == WifiPowerMoment::Opening ? observedBluetoothPower(observer)
                                                   : BluetoothPower::Unknown,
                [] {
                    // The native sleep flag can lag the synchronous aboutToSleep callback.
                    return NativeLifecycle::sleepSaveAllowed() || NativeLifecycle::deviceSleeping();
                },
                std::move(done));
    };

    static const auto wake = wakeReconnectReturn();
    if (wake) {
        services.hardware.holdWifiOff = [api](QObject *owner, std::function<bool()> holding) {
            holdNativeWifiOff(owner, [owner, holding, api](quintptr caller) {
                if ((caller & ~quintptr(1)) != wake)
                    return false;
                const bool eligible = holding() && !NativeLifecycle::deviceSleeping()
                        && !NativeLifecycle::pinScreenActive();
                const auto bluetooth = observedBluetoothPower(owner);
                const bool held = eligible && skipWakeReconnect(caller, wake, bluetooth, api);
                diagnostic("wake-reconnect",
                           { { "eligible", eligible },
                             { "bluetooth", int(bluetooth) },
                             { "held", held } },
                           false);
                return held;
            });
        };
    }
}

SleepWifi::SleepWifi(QObject *owner, QObject *syncManager, Bindings bindings)
    : QObject(owner), api(std::move(bindings)), timer(this)
{
    timer.setSingleShot(true);
    timer.setTimerType(Qt::PreciseTimer);
    connect(&timer, &QTimer::timeout, this, [this] { check(true); });
    // Let Nickel finish updating isSyncing() before checking the radio again.
    connect(syncManager, SIGNAL(finished()), this, SLOT(syncFinished()), Qt::QueuedConnection);
}

void SleepWifi::cancel()
{
    timer.stop();
    waitingForSync = false;
    ++generation;
}

void SleepWifi::sleep()
{
    cancel();
    asleep = true;
    if (NativeLifecycle::onboardSettingsAvailable())
        wifiOverride().refresh();
    // WirelessManager::on sets up() before the initial scan emits wifiEnabled.
    // A scan already in flight belongs to Nickel's own sleep timer.
    enabled = api.wifiUp();
}

void SleepWifi::wake()
{
    asleep = false;
    cancel();
}

void SleepWifi::wifiChanged(bool on)
{
    if (!asleep || enabled == on)
        return;
    enabled = on;
    cancel();
    if (on) {
        timer.start(20000);
        diagnostic("sleep-wifi-scheduled");
    }
}

void SleepWifi::bluetoothChanged(bool on)
{
    // Discard a pending off reply. A timer that hasn't fired yet can still
    // ask for the current state when its 20 seconds are up.
    if (on) {
        waitingForSync = false;
        ++generation;
    }
}

void SleepWifi::syncFinished()
{
    // Only the activation that missed its deadline earns a retry. Consume it
    // before querying Bluetooth so duplicate signals cannot start another.
    if (std::exchange(waitingForSync, false))
        check(false);
}

bool SleepWifi::ready(bool mayDefer)
{
    if (!asleep || !enabled || !api.wifiUp())
        return false;
    if (UpdateWifiUse::active()) {
        retained("ota");
        return false;
    }
    if (api.nickelSyncing()) {
        waitingForSync = mayDefer;
        retained("nickel-sync");
        return false;
    }
    if (const char *reason = api.blocker()) {
        retained(reason);
        return false;
    }
    return true;
}

void SleepWifi::check(bool mayDefer)
{
    if (!ready(mayDefer))
        return;
    const auto request = generation;
    QPointer<SleepWifi> guard(this);
    api.bluetooth(this, [guard, request, mayDefer](BluetoothPower power) {
        if (!guard || guard->generation != request || !guard->ready(mayDefer))
            return;
        if (power != BluetoothPower::Off) {
            retained(power == BluetoothPower::On ? "bluetooth-on" : "bluetooth-unknown");
            return;
        }
        // The native callback emits aboutToKillWifiOnSleep and owns any
        // retry after a veto. It can synchronously cancel this request.
        const auto attempt = guard->api.attempt;
        attempt();
    });
}

void watchSleepWifi(QObject *owner)
{
    if (nickel::readerBrand() != ReaderBrand::Kobo)
        return;
    const auto powerManager =
            symbol<QObject *(*)()>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
    const auto visible =
            symbol<bool (*)(QObject *)>("_ZNK22N3PowerWorkflowManager16sleepViewVisibleEv");
    const auto attempt =
            symbol<void (*)(QObject *)>("_ZN22N3PowerWorkflowManager13attemptToKillEv");
    const auto wireless = symbol<QObject *(*)()>("_ZN15WirelessManager14sharedInstanceEv");
    const auto up = symbol<bool (*)(QObject *)>("_ZNK15WirelessManager2upEv");
    const auto workflow = symbol<QObject *(*)()>("_ZN23WirelessWorkflowManager14sharedInstanceEv");
    const auto connecting =
            symbol<bool (*)(QObject *)>("_ZNK23WirelessWorkflowManager12isConnectingEv");
    const auto sync = symbol<QObject *(*)()>("_ZN13N3SyncManager14sharedInstanceEv");
    const auto syncing = symbol<bool (*)(QObject *)>("_ZNK15SyncManagerBase9isSyncingEv");
    const auto bluetooth = symbol<QObject *(*)()>("_ZN16BluetoothManager14sharedInstanceEv");
    if (!powerManager || !visible || !attempt || !wireless || !up || !workflow || !connecting
        || !sync || !syncing || !bluetooth)
        return;
    QPointer<QObject> power = powerManager(), radio = wireless(), manager = workflow();
    QPointer<QObject> syncManager = sync(), adapter = bluetooth();
    if (!power || !radio || !manager || !syncManager || !adapter)
        return;

    SleepWifi::Bindings api;
    api.wifiUp = [radio, up] { return radio && up(radio); };
    api.nickelSyncing = [syncManager, syncing] { return syncManager && syncing(syncManager); };
    api.blocker = [=]() -> const char * {
        if (!power || !manager || !syncManager || !adapter
            || !NativeLifecycle::onboardSettingsAvailable() || !NativeLifecycle::deviceSleeping()
            || !visible(power))
            return "sleep-unavailable";
        if (connecting(manager) || NativeSyncNetwork::preparing())
            return "connecting";
        if (kosync::networkInUse(0))
            return "kosync";
        return nullptr;
    };
    api.bluetooth = queryNativeBluetoothPower;
    api.attempt = [power, attempt] {
        // Unlike the idle watchdog, the sleep callback on 4.46.23836 does
        // not check the developer override before requesting shutdown.
        mainthread::AllowBlocking allow("wifi-off at sleep");
        if (wifiOverride().keepOn()) {
            retained("developer-settings");
            return;
        }
        diagnostic("sleep-wifi-check");
        mainthread::BlockingOperation wait("nickel-sleep-wifi");
        attempt(power);
    };
    if (NativeLifecycle::onboardSettingsAvailable())
        wifiOverride().refresh();
    auto *watch = new SleepWifi(owner, syncManager, std::move(api));
    if (!QObject::connect(power, SIGNAL(aboutToSleep()), watch, SLOT(sleep()))
        || !QObject::connect(power, SIGNAL(resumingFromSleep()), watch, SLOT(wake()))
        || !QObject::connect(power, SIGNAL(aboutToKillWifiOnSleep(PermissionRequest *)), watch,
                             SLOT(cancel()))
        || !QObject::connect(radio, SIGNAL(wifiEnabled(bool)), watch, SLOT(wifiChanged(bool)))
        || !QObject::connect(adapter, SIGNAL(adapterPowered(bool)), watch,
                             SLOT(bluetoothChanged(bool))))
        delete watch;
}
} // namespace kobalt::nickel_qt5
