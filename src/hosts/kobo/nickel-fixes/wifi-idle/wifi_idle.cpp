// Stock Nickel Wi-Fi idle correction, firmware 4 / Qt 5 only.
//
// Verified on libnickel from 4.45.23697, 4.46.23836 and 4.46.23852: WirelessWatchdog's
// shouldAttemptToKillWireless() rejects shutdown while either its 120-second
// Wi-Fi timestamp or its 900-second Bluetooth timestamp is recent, before
// checking whether either radio is up. BluetoothHeartbeat's constructor posts
// a heartbeat even when Bluetooth is off. Wi-Fi can therefore wait 15 minutes.
// On Libra 2 firmware 4.38.23852 both checks are inside onBatteryLevel().
// Its verified adapter restores the heartbeat before the shutdown permission check.
// Qt 6 firmware 6.0.279225 has separate WifiWatchdog and BluetoothWatchdog.
//
// After an asynchronous, confirmed Bluetooth-off answer, retry Nickel's own
// battery callback. For that predicate call only, expire the Bluetooth time
// and restore it before Nickel requests shutdown permission. Keep its Wi-Fi
// timestamp, forceWifiOn setting, permission vetoes and shutdown path intact.
// Never call radio-off here. Nickel's network activity still resets its timer.
// Ordinary Qt requests do not emit Nickel's activity event, so KOSync reports
// its own active/recent use. Defer the retry for a second after touch because
// Nickel's shutdown routine waits for child processes on the GUI thread.
//
// Applicability: Qt5 build, GUI thread, exact verified predicate fingerprint,
// required symbols, connected Wi-Fi, no connection setup or active sync.
// Unknown Bluetooth state and changed radio/power state keep stock behavior.
// A new radio or resume gets at least 120 seconds before this correction.
// The fingerprint gates the two ARM32 timestamp offsets below. Other builds
// pass through until inspected. This does not measure radio power or battery
// savings, change Wi-Fi policy, or correct any sleep-drain issue.
#include "wifi_idle.h"
#include "wifi_idle_log.h"
#include "nickelfix/connectivity/heartbeat_scope.h"
#include "sync/kosync.h"
#include "hosts/kobo/common/native_symbol.h"
#include "hosts/kobo/common/native_ui.h"
#include "hosts/kobo/common/native_sync_network.h"
#include "hosts/kobo/common/standby_input.h"
#include "hosts/kobo/common/update_wifi.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QElapsedTimer>
#include <QPointer>
#include <QThread>
#include "support/main_thread.h"
#include "support/diagnostics.h"
#include <cstring>
#include <utility>

thread_local nfx::HeartbeatScope *nfx::HeartbeatScope::current_ = nullptr;

namespace kobalt::nickel {
void (*nativeAttempt)(QObject *);
bool (*nativeWirelessIdlePredicate)(QObject *);
constexpr qint64 wifiIdleMs = 120000;
constexpr qint64 bluetoothIdleMs = 900000;

bool WifiIdleState::eligible() const
{
    return blocker.isEmpty() && wifiMs >= wifiIdleMs && bluetoothMs >= 0
            && bluetoothMs < bluetoothIdleMs;
}

WifiIdleCorrection::WifiIdleCorrection(QObject *watchdog, WifiIdleBindings api)
    : QObject(watchdog), bindings(std::move(api)), radioChangedAt(bindings.clock())
{
}

void WifiIdleCorrection::invalidate()
{
    ++generation;
}

void WifiIdleCorrection::radioChanged()
{
    invalidate();
    radioChangedAt = bindings.clock();
    havePrevious = false;
    lastRetention.clear();
}

void WifiIdleCorrection::retained(const QString &reason)
{
    if (reason == lastRetention)
        return;
    lastRetention = reason;
    diagnostic("wifi-retained", { { "scope", "idle-correction" }, { "reason", reason } });
}

bool WifiIdleCorrection::mayCorrect()
{
    // Nickel seeds the Wi-Fi time as already expired. Do not turn a newly
    // enabled or reconnected radio off before it has had a full idle window.
    if (bindings.clock() - radioChangedAt < wifiIdleMs)
        return false;
    WifiIdleState state;
    if (!bindings.idleState(state))
        return false;
    // A visible reader can be idle. Check again after the Bluetooth reply
    // so a tap during the query defers the retry to another battery update.
    if (UpdateWifiUse::active())
        state.blocker = QStringLiteral("ota");
    else if (state.blocker.isEmpty() && !standbyTouchQuiet())
        state.blocker = QStringLiteral("recent-touch");
    // Log threshold crossings and changes of blocker, never the ticking ages alone.
    if (!havePrevious || previous.blocker != state.blocker
        || (previous.wifiMs >= wifiIdleMs) != (state.wifiMs >= wifiIdleMs)
        || (previous.bluetoothMs >= bluetoothIdleMs) != (state.bluetoothMs >= bluetoothIdleMs)
        || (previous.bluetoothMs < 0) != (state.bluetoothMs < 0)) {
        previous = state;
        havePrevious = true;
        lastRetention.clear();
        diagnostic("wifi-idle",
                   { { "wifi_idle_ms", double(state.wifiMs) },
                     { "bluetooth_idle_ms", double(state.bluetoothMs) },
                     { "correction_eligible", state.eligible() } });
        if (!state.blocker.isEmpty())
            retained(state.blocker);
        else if (state.wifiMs < 0 || state.bluetoothMs < 0)
            retained(QStringLiteral("clock-changed"));
        else if (state.wifiMs < wifiIdleMs)
            retained(QStringLiteral("wifi-recent"));
    }
    return state.eligible();
}

bool WifiIdleCorrection::evaluate()
{
    if (retrying)
        return bindings.predicate(mayCorrect());
    const bool result = bindings.predicate(false);
    if (result || pending || !mayCorrect())
        return result;
    pending = true;
    const auto request = generation;
    QPointer<WifiIdleCorrection> guard(this);
    bindings.query(this, [guard, request](BluetoothPower power) {
        if (!guard)
            return;
        guard->pending = false;
        if (request != guard->generation)
            return;
        if (power != BluetoothPower::Off) {
            guard->retained(power == BluetoothPower::On ? QStringLiteral("bluetooth-on")
                                                        : QStringLiteral("bluetooth-unknown"));
            return;
        }
        if (!guard->mayCorrect())
            return;
        guard->lastRetention.clear();
        guard->retrying = true;
        const auto retry = guard->bindings.retry;
        {
            // Both firmware paths can wait for DHCP cleanup. Include Nickel's
            // permission check in the measurement, even when it vetoes shutdown.
            mainthread::BlockingOperation wait("nickel-wifi-idle");
            retry();
        }
        if (guard)
            guard->retrying = false;
    });
    return result;
}

namespace {
constexpr int wifiTimestampOffset = 8;
constexpr int bluetoothTimestampOffset = 16;

qint64 timestamp(QObject *watchdog, int offset)
{
    qint64 value;
    std::memcpy(&value, reinterpret_cast<const char *>(watchdog) + offset, sizeof(value));
    return value;
}

bool verifiedPredicate()
{
    // This function has no text relocations. The verified builds have the
    // same layout. Hash 208 bytes including the literal pool. Clear the Thumb bit.
    const auto address = reinterpret_cast<quintptr>(nativeWirelessIdlePredicate) & ~quintptr(1);
    // A previous mod may own the import. Only inspect Nickel's own export.
    void *library = dlopen("libnickel.so.1.0.0", RTLD_LAZY | RTLD_NOLOAD);
    if (!library)
        return false;
    const auto stock = reinterpret_cast<decltype(nativeWirelessIdlePredicate)>(
            dlsym(library, "_ZNK16WirelessWatchdog27shouldAttemptToKillWirelessEv"));
    dlclose(library);
    if (!address || nativeWirelessIdlePredicate != stock)
        return false;
    const auto code = QByteArray::fromRawData(reinterpret_cast<const char *>(address), 208);
    const auto hash = QCryptographicHash::hash(code, QCryptographicHash::Sha256).toHex();
    return hash == "7089b2642cd4731ff8774cc71b3d2d407b4fa74fbd3aefc28db89ed0526aa94b"
            || hash == "60c86de90d8f587f4433d2906b62809711b71ba9c53922c050874496891dd1ca";
}

bool predicate(QObject *watchdog, bool ignoreBluetooth)
{
    if (!ignoreBluetooth)
        return nativeWirelessIdlePredicate(watchdog);
    auto *field = reinterpret_cast<char *>(watchdog) + bluetoothTimestampOffset;
    const qint64 saved = timestamp(watchdog, bluetoothTimestampOffset);
    const qint64 expired = QDateTime::currentMSecsSinceEpoch() - bluetoothIdleMs;

    struct Restore
    {
        char *field;
        qint64 value;

        ~Restore() { std::memcpy(field, &value, sizeof(value)); }
    } restore{ field, saved };

    std::memcpy(field, &expired, sizeof(expired));
    // Only the eligibility call sees the expired time. In particular, all
    // shutdown callbacks run after Restore has put the real timestamp back.
    return nativeWirelessIdlePredicate(watchdog);
}

[[maybe_unused]] WifiIdleCorrection *correction(QObject *watchdog,
                                                void (*inlineSlot)(QObject *, int) = nullptr)
{
    if (auto *existing =
                watchdog->findChild<WifiIdleCorrection *>(QString(), Qt::FindDirectChildrenOnly))
        return existing;
    const auto wireless = symbol<QObject *(*)()>("_ZN15WirelessManager14sharedInstanceEv");
    const auto up = symbol<bool (*)(QObject *)>("_ZNK15WirelessManager2upEv");
    const auto workflow = symbol<QObject *(*)()>("_ZN23WirelessWorkflowManager14sharedInstanceEv");
    const auto connecting =
            symbol<bool (*)(QObject *)>("_ZNK23WirelessWorkflowManager12isConnectingEv");
    const auto sync = symbol<QObject *(*)()>("_ZN13N3SyncManager14sharedInstanceEv");
    const auto syncing = symbol<bool (*)(QObject *)>("_ZNK15SyncManagerBase9isSyncingEv");
    const auto battery =
            symbol<void (*)(QObject *, int)>("_ZN16WirelessWatchdog14onBatteryLevelEi");
    if (!wireless || !up || !workflow || !connecting || !sync || !syncing || !battery)
        return nullptr;
    QPointer<QObject> radio = wireless(), manager = workflow(), syncManager = sync();
    if (!radio || !manager || !syncManager)
        return nullptr;
    WifiIdleBindings api;
    api.clock = [] {
        QElapsedTimer clock;
        clock.start();
        return clock.msecsSinceReference();
    };
    api.predicate = [watchdog, inlineSlot](bool ignore) {
        return !inlineSlot && predicate(watchdog, ignore);
    };
    api.idleState = [watchdog, radio, manager, syncManager, up, connecting,
                     syncing](WifiIdleState &state) {
        if (!radio || !manager || !syncManager || !up(radio))
            return false;
        const auto now = QDateTime::currentMSecsSinceEpoch();
        state.wifiMs = now - timestamp(watchdog, wifiTimestampOffset);
        state.bluetoothMs = now - timestamp(watchdog, bluetoothTimestampOffset);
        if (connecting(manager))
            state.blocker = QStringLiteral("connecting");
        else if (syncing(syncManager))
            state.blocker = QStringLiteral("nickel-sync");
        else if (NativeSyncNetwork::preparing())
            state.blocker = QStringLiteral("connection-preparing");
        else if (kosync::networkInUse(wifiIdleMs))
            state.blocker = QStringLiteral("kosync-recent");
        return true;
    };
    api.query = queryNativeBluetoothPower;
    api.retry = [watchdog, battery, inlineSlot] {
        if (inlineSlot) {
            // The older slot checks both timestamps before it asks permission.
            // Restore the real heartbeat before any permission handler runs.
            nfx::HeartbeatScope heartbeat(
                    watchdog, reinterpret_cast<char *>(watchdog) + bluetoothTimestampOffset,
                    QDateTime::currentMSecsSinceEpoch() - bluetoothIdleMs);
            inlineSlot(watchdog, 0);
            return;
        }
        battery(watchdog, 0);
    };
    auto *fix = new WifiIdleCorrection(watchdog, std::move(api));
    QObject::connect(radio, SIGNAL(wifiEnabled(bool)), fix, SLOT(radioChanged()));
    QObject::connect(radio, SIGNAL(networkConnected()), fix, SLOT(radioChanged()));
    QObject::connect(radio, SIGNAL(networkDisconnected()), fix, SLOT(radioChanged()));
    const auto bluetooth = symbol<QObject *(*)()>("_ZN16BluetoothManager14sharedInstanceEv");
    if (bluetooth && bluetooth())
        QObject::connect(bluetooth(), SIGNAL(adapterPowered(bool)), fix, SLOT(invalidate()));
    const auto power = symbol<QObject *(*)()>("_ZN12PowerManager14sharedInstanceEv");
    if (power && power()) {
        QObject::connect(power(), SIGNAL(aboutToSuspend(PermissionRequest *)), fix,
                         SLOT(invalidate()));
        QObject::connect(power(), SIGNAL(resumed()), fix, SLOT(radioChanged()));
    }
    return fix;
}
} // namespace

void evaluateInlineIdle(QObject *watchdog, int level, void (*slot)(QObject *, int))
{
    auto *app = QCoreApplication::instance();
    if (!watchdog || !app || QThread::currentThread() != app->thread()
        || watchdog->thread() != app->thread()) {
        slot(watchdog, level);
        return;
    }
    QPointer<WifiIdleCorrection> fix = correction(watchdog, slot);
    slot(watchdog, level);
    if (fix)
        fix->evaluate();
}
} // namespace kobalt::nickel

extern "C" void kobalt_wifi_attempt(QObject *watchdog)
{
    nfx::HeartbeatScope::beforeAttempt(watchdog);
    kobalt::nickel::nativeAttempt(watchdog);
}

extern "C" bool kobalt_wireless_idle_predicate(QObject *watchdog)
{
    using namespace kobalt::nickel;
    if (!nativeWirelessIdlePredicate)
        return false;
    static const bool verified = verifiedPredicate();
    auto *app = QCoreApplication::instance();
    if (!watchdog || !app || QThread::currentThread() != app->thread()
        || watchdog->thread() != app->thread())
        return nativeWirelessIdlePredicate(watchdog);
#ifdef KOBALT_WIFI_IDLE_DIAGNOSTICS
    startWifiIdleLog(watchdog, verified, [watchdog] {
        QJsonObject fields;
        if (verified) {
            fields[QStringLiteral("wifi_idle_ms")] = double(
                    QDateTime::currentMSecsSinceEpoch() - timestamp(watchdog, wifiTimestampOffset));
            fields[QStringLiteral("bluetooth_idle_ms")] =
                    double(QDateTime::currentMSecsSinceEpoch()
                           - timestamp(watchdog, bluetoothTimestampOffset));
        }
        fields[QStringLiteral("kobalt_interactive")] = kobalt::mainthread::interactive();
        fields[QStringLiteral("kosync_network_in_use")] = kobalt::kosync::networkInUse(wifiIdleMs);
        fields[QStringLiteral("connection_preparing")] = kobalt::NativeSyncNetwork::preparing();
        const auto sync = kobalt::symbol<QObject *(*)()>("_ZN13N3SyncManager14sharedInstanceEv");
        const auto syncing =
                kobalt::symbol<bool (*)(QObject *)>("_ZNK15SyncManagerBase9isSyncingEv");
        fields[QStringLiteral("native_syncing")] =
                sync && syncing && sync() ? int(syncing(sync())) : -1;
        const auto workflow =
                kobalt::symbol<QObject *(*)()>("_ZN23WirelessWorkflowManager14sharedInstanceEv");
        const auto connecting = kobalt::symbol<bool (*)(QObject *)>(
                "_ZNK23WirelessWorkflowManager12isConnectingEv");
        fields[QStringLiteral("native_connecting")] =
                workflow && connecting && workflow() ? int(connecting(workflow())) : -1;
        const auto instance =
                kobalt::symbol<QObject *(*)()>("_ZN15WirelessManager14sharedInstanceEv");
        const auto up = kobalt::symbol<bool (*)(QObject *)>("_ZNK15WirelessManager2upEv");
        fields[QStringLiteral("native_up")] =
                instance && up && instance() ? int(up(instance())) : -1;
        return fields;
    });
#endif
    if (!verified)
        return nativeWirelessIdlePredicate(watchdog);
#ifdef KOBALT_WIFI_IDLE_FIX_DISABLED
    return nativeWirelessIdlePredicate(watchdog);
#else
    auto *fix = correction(watchdog);
    return fix ? fix->evaluate() : nativeWirelessIdlePredicate(watchdog);
#endif
}
