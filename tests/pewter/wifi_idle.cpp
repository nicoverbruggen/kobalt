#include "hosts/kobo/nickel-fixes/wifi-idle/wifi_idle.h"
#include "hosts/kobo/nickel-fixes/wifi-idle/nickelfix/connectivity/heartbeat_scope.h"
#include "hosts/kobo/common/nickelfix.h"
#include "hosts/kobo/common/standby_input.h"
#include "hosts/kobo/common/update_wifi.h"
#include "hosts/kobo/nickel-qt5/sleep_wifi.h"
#include "platform/api/reader_host_services.h"
#include "support/main_thread.h"
#include <QCoreApplication>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTimeLine>
#include <QTimerEvent>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <utility>
#include <dlfcn.h>

using namespace kobalt;
using namespace kobalt::nickel;

static void check(bool value, const char *message)
{
    if (!value) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

// The production archive includes display hooks. This test never installs them.
extern "C" void *nh_dlhook(void *, const char *, void *)
{
    check(false, "the Wi-Fi idle test attempted to install a loader hook");
    return nullptr;
}

// Independent fake watchdog: it models observed eligibility and permission
// effects, without firmware code, native memory layouts or wall-clock waits.
struct WirelessWatchdog : QObject
{
    qint64 now = 1000000, wifiActivity = now, bluetoothActivity = now;
    bool wifi = true, connecting = false, syncing = false;
    bool forceWifi = false, permission = true;
    int queries = 0, attempts = 0, shutdowns = 0;
    std::function<void(BluetoothPower)> answer;
    WifiIdleCorrection *fix;

    bool shouldAttemptToKillWireless() const;
    void onBatteryLevel(int);

    WirelessWatchdog()
    {
        WifiIdleBindings api;
        api.clock = [this] { return now; };
        api.predicate = [this](bool ignoreBluetooth) {
            return wifi && !forceWifi && now - wifiActivity >= 120000
                    && (ignoreBluetooth || now - bluetoothActivity >= 900000);
        };
        api.idleState = [this](WifiIdleState &state) {
            state.wifiMs = now - wifiActivity;
            state.bluetoothMs = now - bluetoothActivity;
            if (connecting)
                state.blocker = QStringLiteral("connecting");
            else if (syncing)
                state.blocker = QStringLiteral("nickel-sync");
            return wifi;
        };
        api.query = [this](QObject *, std::function<void(BluetoothPower)> done) {
            ++queries;
            answer = std::move(done);
        };
        api.retry = [this] { onBatteryLevel(0); };
        fix = new WifiIdleCorrection(this, std::move(api));
    }

    void reply(BluetoothPower power)
    {
        auto done = std::move(answer);
        check(bool(done), "query must be pending");
        done(power);
    }
};

bool WirelessWatchdog::shouldAttemptToKillWireless() const
{
    return wifi && !forceWifi && now - wifiActivity >= 120000 && now - bluetoothActivity >= 900000;
}

void WirelessWatchdog::onBatteryLevel(int)
{
    if (!fix->evaluate())
        return;
    ++attempts;
    if (permission) {
        ++shutdowns;
        wifi = false;
    }
}

static void interruptedShutdown()
{
    using nickel_qt5::WifiPowerRequest;
    QObject owner;
    std::function<void(BluetoothPower)> reply;
    NativeWifiPowerBindings api;
    api.wifiOn = [] { return true; };
    api.busy = [] { return false; };
    api.bluetooth = [&](QObject *, std::function<void(BluetoothPower)> answer) {
        reply = std::move(answer);
    };
    api.turnOff = [] { check(false, "interrupted request shut Wi-Fi off"); };
    int replies = 0;
    const auto done = [&](bool off) {
        check(!off, "interrupted request reported shutdown");
        ++replies;
    };
    bool asleep = false;
    const auto sleeping = [&] { return asleep; };
    auto *request = new WifiPowerRequest(&owner);
    request->bluetoothChanged(true);
    request->start(api, WifiPowerMoment::Opening, BluetoothPower::Off, sleeping, done);
    check(!reply && replies == 1, "adapter power-on must invalidate an off snapshot");
    asleep = true;
    request = new WifiPowerRequest(&owner);
    request->start(api, WifiPowerMoment::Sleep, BluetoothPower::Off, sleeping, done);
    check(bool(reply), "sleep needs a fresh Bluetooth query");
    request->bluetoothChanged(true);
    std::exchange(reply, {})(BluetoothPower::Off);
    check(replies == 2, "stale Bluetooth replies must still complete the request");
    request = new WifiPowerRequest(&owner);
    request->start(api, WifiPowerMoment::Sleep, BluetoothPower::Unknown, sleeping, done);
    request->wake();
    std::exchange(reply, {})(BluetoothPower::Off);
    check(replies == 3, "native resume must invalidate the outstanding sleep request");
    asleep = false;
    request = new WifiPowerRequest(&owner);
    request->start(api, WifiPowerMoment::Sleep, BluetoothPower::Unknown, sleeping, done);
    check(!reply && replies == 4, "a final sync finishing behind the PIN must skip shutdown");
}

static void openingPower()
{
    QObject owner;
    mainthread::Interaction reading([] { return true; });
    int waits = 0;
    mainthread::setViolationHandler([&](const char *name) {
        check(QByteArray(name) == "wifi-off", "unexpected interactive wait");
        ++waits;
    });
    bool busy = false, wifi = true;
    NativeWifiPowerBindings api;
    api.wifiOn = [&] { return wifi; };
    api.busy = [&] { return busy; };
    api.bluetooth = [](QObject *, std::function<void(BluetoothPower)>) {
        check(false, "opening must not wait for Bluetooth");
    };
    api.turnOff = [&] { wifi = false; };
    const auto open = [&](BluetoothPower power, bool expected) {
        auto *request = new nickel_qt5::WifiPowerRequest(&owner);
        int replies = 0;
        request->start(api, WifiPowerMoment::Opening, power, {}, [&](bool off) {
            ++replies;
            check(off == expected, "wrong decision for observed Bluetooth state");
        });
        check(replies == 1, "the opening decision must finish synchronously");
    };
    open(BluetoothPower::Unknown, false);
    open(BluetoothPower::On, false);
    busy = true;
    open(BluetoothPower::Off, false);
    check(wifi, "busy Wi-Fi must stay up");
    busy = false;
    open(BluetoothPower::Off, true);
    check(!wifi && waits == 1, "the visible reader must report Nickel's shutdown wait");
    open(BluetoothPower::Off, false);
    check(waits == 1, "a radio already off must not block the reader");
    mainthread::setViolationHandler({});
}

static void wakeReconnect()
{
    bool up = false, busy = false;
    NativeWifiPowerBindings api;
    api.wifiOn = [&] { return up; };
    api.busy = [&] { return busy; };
    using nickel_qt5::skipWakeReconnect;
    const auto off = BluetoothPower::Off;
    check(!skipWakeReconnect(0, 0, off, api), "unknown firmware must allow silent requests");
    check(!skipWakeReconnect(0x201, 0x100, off, api), "scheduled sync must pass through");
    check(skipWakeReconnect(0x101, 0x100, off, api), "verified Thumb wake must stay offline");
    check(skipWakeReconnect(0x100, 0x100, off, api), "normalized wake address must match");
    {
        UpdateWifiUse update;
        check(!skipWakeReconnect(0x101, 0x100, off, api), "keep the updater connected");
    }
    check(skipWakeReconnect(0x101, 0x100, off, api), "finished update left a Wi-Fi veto");
    for (auto power : { BluetoothPower::On, BluetoothPower::Unknown })
        check(!skipWakeReconnect(0x101, 0x100, power, api), "Bluetooth must be known off");
    up = true;
    check(!skipWakeReconnect(0x101, 0x100, off, api), "leave an enabled radio alone");
    up = false;
    busy = true;
    check(!skipWakeReconnect(0x101, 0x100, off, api), "a sync or override needs Wi-Fi");
}

// Deliver the one-shot timer event without making the test sleep for 20 seconds.
static void lateSleepWifi()
{
    using nickel_qt5::SleepWifi;
    bool up = false, syncing = false;
    const char *blocker = nullptr;
    int queries = 0, attempts = 0;
    std::function<void(BluetoothPower)> reply;
    SleepWifi::Bindings api;
    api.wifiUp = [&] { return up; };
    api.nickelSyncing = [&] { return syncing; };
    api.blocker = [&] { return blocker; };
    api.bluetooth = [&](QObject *, std::function<void(BluetoothPower)> answer) {
        ++queries;
        reply = std::move(answer);
    };
    // Simulate a permission veto. Wi-Fi stays up and Nickel owns its retry.
    api.attempt = [&] { ++attempts; };
    // QTimeLine has Nickel's finished() signal. Emit it without running a timer.
    QTimeLine sync;
    SleepWifi watch(nullptr, &sync, api);
    const auto finish = [&] {
        check(QMetaObject::invokeMethod(&sync, "finished"), "missing sync finish signal");
        QCoreApplication::sendPostedEvents(&watch, QEvent::MetaCall);
    };
    auto *timer = watch.findChild<QTimer *>();
    check(timer && timer->isSingleShot(), "sleep fallback needs a single-shot timer");
    const auto enable = [&] {
        up = true;
        watch.wifiChanged(true);
    };
    const auto disable = [&] {
        up = false;
        watch.wifiChanged(false);
    };
    const auto expire = [&] {
        check(timer->isActive() && timer->interval() == 20000, "wrong sleep Wi-Fi grace period");
        QTimerEvent event(timer->timerId());
        QCoreApplication::sendEvent(timer, &event);
        check(!timer->isActive(), "sleep fallback must not poll");
    };
    enable();
    check(!timer->isActive(), "ordinary reading must not schedule a sleep check");
    watch.sleep();
    enable();
    check(!timer->isActive(), "Nickel owns a connection already starting at sleep entry");
    watch.wake();
    disable();
    watch.sleep();
    enable();
    watch.wake();
    check(!timer->isActive(), "wake must cancel the pending timer");
    watch.sleep();
    disable();
    enable();
    disable();
    check(!timer->isActive(), "radio off must cancel the pending timer");
    enable();
    watch.cancel();
    check(!timer->isActive(), "Nickel's own permission check supersedes the fallback");
    disable();
    enable();
    syncing = true;
    expire();
    check(queries == 0, "sync must prevent even the Bluetooth query");
    QMetaObject::invokeMethod(&sync, "finished");
    syncing = false;
    finish();
    check(queries == 1 && !timer->isActive(), "sync completion must retry once without polling");
    reply(BluetoothPower::Off);
    finish();
    check(attempts == 1 && queries == 1, "Nickel owns any retry after its permission check");
    attempts = 0;
    for (int change = 0; change < 7; ++change) {
        disable();
        watch.sleep();
        enable();
        syncing = true;
        expire();
        syncing = false;
        if (change == 0)
            watch.wake();
        if (change == 1)
            disable();
        if (change == 2)
            watch.cancel();
        if (change == 3)
            watch.bluetoothChanged(true);
        if (change == 4)
            watch.sleep();
        if (change == 5)
            blocker = "connecting";
        if (change == 6)
            syncing = true;
        finish();
        syncing = false;
        blocker = nullptr;
        finish();
        check(queries == 1, "a cancelled or blocked retry must not run again");
    }
    disable();
    enable();
    expire();
    syncing = true;
    reply(BluetoothPower::Off);
    syncing = false;
    finish();
    check(queries == 3 && !attempts, "retry must get fresh Bluetooth state after a late sync");
    {
        UpdateWifiUse update;
        reply(BluetoothPower::Off);
        check(!attempts, "an update during the retry must keep Wi-Fi on");
    }
    for (auto power : { BluetoothPower::On, BluetoothPower::Unknown }) {
        disable();
        enable();
        expire();
        reply(power);
        check(attempts == 0, "Bluetooth on or unknown must preserve Wi-Fi");
    }
    for (int change = 0; change < 6; ++change) {
        disable();
        watch.sleep();
        enable();
        expire();
        auto late = std::move(reply);
        check(bool(late), "a late activation needs a Bluetooth check");
        if (change == 0)
            watch.wake();
        if (change == 1)
            disable();
        if (change == 2)
            watch.bluetoothChanged(true);
        if (change == 3)
            blocker = "kosync";
        if (change == 4)
            watch.cancel();
        if (change == 5) {
            watch.wake();
            watch.sleep();
        }
        late(BluetoothPower::Off);
        check(attempts == 0, "stale Bluetooth answer reached the sleep permission check");
        blocker = nullptr;
    }
    disable();
    enable();
    expire();
    reply(BluetoothPower::Off);
    enable();
    check(attempts == 1 && up && !timer->isActive(),
          "a native veto must not cause another Kobalt retry");
}

int main(int argc, char **argv)
{
    QTemporaryDir logs;
    QCoreApplication app(argc, argv);
    check(logs.isValid(), "cannot create diagnostic profile");
    setDiagnosticFileWrites(false);
    initializeDiagnostics(logs.path(), false);
    QList<QJsonObject> idleEvents, retainedEvents, waits;
    setDiagnosticObserver([&](const QJsonObject &event) {
        const auto name = event.value("event").toString();
        if (name == "wifi-idle")
            idleEvents.append(event);
        if (name == "wifi-retained")
            retainedEvents.append(event);
        if (name == "main-thread-wait" && event.value("operation").toString() == "nickel-wifi-idle")
            waits.append(event);
    });
    {
        QObject watchdog, unrelated;
        qint64 heartbeat = 123;
        {
            nfx::HeartbeatScope scope(&watchdog, reinterpret_cast<char *>(&heartbeat), 0);
            nfx::HeartbeatScope::beforeAttempt(&unrelated);
            check(heartbeat == 0, "an unrelated shutdown must not consume the retry");
            nfx::HeartbeatScope::beforeAttempt(&watchdog);
            check(heartbeat == 123, "permission observers must see the real heartbeat");
            heartbeat = 456;
        }
        check(heartbeat == 456, "a callback heartbeat must survive scope exit");
        {
            nfx::HeartbeatScope scope(&watchdog, reinterpret_cast<char *>(&heartbeat), 0);
        }
        check(heartbeat == 456, "a forceWifiOn veto must restore the timestamp on return");
        {
            nfx::HeartbeatScope scope(&watchdog, reinterpret_cast<char *>(&heartbeat), 0);
            heartbeat = 789;
        }
        check(heartbeat == 789, "a newer heartbeat before shutdown must not be overwritten");
    }
    {
        QTemporaryFile plugin;
        check(plugin.open(), "cannot create plugin fixture");
        const auto path = QFile::encodeName(plugin.fileName());
        check(nickelFixInstalled(path.constData()),
              "installed plugin must own the fixes before loading");
        check(plugin.remove(), "cannot remove plugin fixture");
        check(!nickelFixInstalled(path.constData()),
              "removed plugin must leave the fixes to Kobalt");
    }
    {
        const auto stock = reinterpret_cast<bool (*)(QObject *)>(
                dlsym(RTLD_DEFAULT, "_ZNK16WirelessWatchdog27shouldAttemptToKillWirelessEv"));
        check(stock != nullptr, "the real hook symbol must resolve in pewter");
        check(dlsym(RTLD_DEFAULT, "_ZN16WirelessWatchdog14onBatteryLevelEi") != nullptr,
              "the native battery retry symbol must resolve in pewter");
        nativeWirelessIdlePredicate = stock;
        WirelessWatchdog w;
        w.now += 120000;
        check(!kobalt_wireless_idle_predicate(&w) && w.queries == 0,
              "an unverified firmware predicate must pass through without touching native layout");
        nativeWirelessIdlePredicate = nullptr;
    }
    {
        WirelessWatchdog w;
        w.now += 119999;
        check(!w.fix->evaluate() && w.queries == 0, "recent Wi-Fi must retain its idle interval");
        ++w.now;
        check(!w.fix->evaluate() && w.queries == 1,
              "stock Bluetooth gate must query at Wi-Fi expiry");
        w.fix->evaluate();
        check(w.queries == 1, "overlapping battery updates must share the pending query");
        w.reply(BluetoothPower::Off);
        check(w.shutdowns == 1 && w.bluetoothActivity == 1000000,
              "confirmed Bluetooth-off must retry without changing the real Bluetooth history");
        w.wifi = true;
        w.wifiActivity = w.now;
        w.fix->radioChanged();
        check(!w.fix->evaluate() && w.queries == 1, "manual enable starts a fresh Wi-Fi interval");
    }
    {
        WirelessWatchdog w;
        w.wifiActivity -= 120000; // Nickel's expired startup sentinel.
        check(!w.fix->evaluate() && w.queries == 0,
              "a newly observed radio must get a complete idle window");
        w.now += 120000;
        w.fix->evaluate();
        w.fix->radioChanged();
        w.reply(BluetoothPower::Off);
        check(w.attempts == 0,
              "reconnect must invalidate an old answer and restart the idle window");
    }
    {
        WirelessWatchdog w;
        idleEvents.clear();
        retainedEvents.clear();
        w.now += 120000;
        w.syncing = true;
        w.fix->evaluate();
        w.now += 30000;
        w.fix->evaluate();
        check(idleEvents.size() == 1 && retainedEvents.size() == 1
                      && idleEvents.first().value("wifi_idle_ms").toDouble() == 120000
                      && retainedEvents.first().value("reason").toString() == "nickel-sync",
              "unchanged sync must log one idle decision and one blocker");
        w.syncing = false;
        for (int i = 0; i < 3; ++i) {
            w.fix->evaluate();
            w.reply(BluetoothPower::On);
        }
        check(idleEvents.size() == 2 && idleEvents.last().value("correction_eligible").toBool()
                      && retainedEvents.size() == 2
                      && retainedEvents.last().value("reason").toString() == "bluetooth-on",
              "repeated Bluetooth answers must log the new reason only once");
        w.fix->evaluate();
        w.fix->invalidate();
        w.reply(BluetoothPower::Unknown);
        check(retainedEvents.size() == 2, "stale replies must not report a new blocker");
    }
    {
        WirelessWatchdog w;
        w.now += 120000;
        static qint64 touchClock = 10000;
        const auto originalClock = standbyInputClock;
        standbyInputClock = [] { return touchClock; };
        mainthread::Interaction reading([] { return true; });
        int reported = 0;
        mainthread::setViolationHandler([&](const char *operation) {
            check(QByteArray(operation) == "nickel-wifi-idle", "unexpected main-thread wait");
            ++reported;
        });
        waits.clear();
        retainedEvents.clear();
        noteStandbyTouch();
        touchClock += 999;
        check(!w.fix->evaluate() && w.queries == 0 && retainedEvents.size() == 1
                      && retainedEvents.first().value("reason").toString() == "recent-touch",
              "touch must defer the correction while reading");
        ++touchClock;
        check(!w.fix->evaluate() && w.queries == 1,
              "an idle reader can check Bluetooth after one second");
        noteStandbyTouch();
        w.reply(BluetoothPower::Off);
        check(w.attempts == 0 && reported == 0 && waits.isEmpty(),
              "a touch during the Bluetooth query must prevent a blocking retry");
        touchClock += 1000;
        w.fix->evaluate();
        w.reply(BluetoothPower::Off);
        check(w.shutdowns == 1 && reported == 1 && waits.size() == 1
                      && waits.first().value("elapsed_ms").toDouble(-1) >= 0,
              "the next quiet check must retry once and measure the native wait");
        mainthread::setViolationHandler({});
        standbyInputClock = originalClock;
    }
    for (auto power : { BluetoothPower::On, BluetoothPower::Unknown }) {
        WirelessWatchdog w;
        w.now += 120000;
        w.fix->evaluate();
        w.reply(power);
        check(w.attempts == 0 && w.wifi, "Bluetooth on or unavailable must retain stock behavior");
    }
    for (int change = 0; change < 6; ++change) {
        WirelessWatchdog w;
        w.now += 120000;
        w.fix->evaluate();
        if (change == 0)
            w.wifiActivity = w.now; // Real network reply activity.
        if (change == 1)
            w.connecting = true; // Reconnect or DHCP.
        if (change == 2)
            w.syncing = true; // Sync started during the query.
        if (change == 3)
            w.fix->invalidate(); // Bluetooth or sleep/wake transition.
        if (change == 4)
            w.wifi = false; // Manual off during the query.
        if (change == 5)
            w.forceWifi = true;
        w.reply(BluetoothPower::Off);
        check(w.attempts == 0, "a changed state must cancel the correction");
    }
    {
        WirelessWatchdog w;
        w.now += 120000;
        w.permission = false;
        w.fix->evaluate();
        w.reply(BluetoothPower::Off);
        check(w.attempts == 1 && w.shutdowns == 0 && w.wifi,
              "the stock permission veto must still prevent shutdown");
    }
    {
        WirelessWatchdog w;
        w.now += 900000;
        check(w.fix->evaluate() && w.queries == 0,
              "an eligible stock watchdog needs no correction");
    }
    {
        auto w = std::unique_ptr<WirelessWatchdog>(new WirelessWatchdog);
        w->now += 120000;
        w->fix->evaluate();
        auto late = std::move(w->answer);
        w.reset();
        late(BluetoothPower::Off);
    }
    {
        WirelessWatchdog w;
        w.now += 120000;
        w.fix->evaluate();
        {
            UpdateWifiUse update;
            w.reply(BluetoothPower::Off);
            w.fix->evaluate();
            check(w.wifi && !w.attempts && w.queries == 1,
                  "a queued update must block pending and new idle retries");
        }
        w.fix->evaluate();
        w.reply(BluetoothPower::Off);
        check(!w.wifi && w.attempts == 1, "idle correction resumes after the update");
    }
    interruptedShutdown();
    openingPower();
    wakeReconnect();
    lateSleepWifi();
    setDiagnosticObserver({});
    std::puts("Wi-Fi idle correction checks passed");
}
