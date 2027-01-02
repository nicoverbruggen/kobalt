#include "network.h"
#include "support/main_thread.h"
#include "support/diagnostics.h"
#include <utility>
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QFile>
#include <QDir>
#ifdef Q_OS_LINUX
#  include <net/if.h>
#  include <netinet/in.h>
#  include <sys/ioctl.h>
#  include <sys/socket.h>
#  include <unistd.h>
#endif
#include <QNetworkInterface>
#include <QThread>
#include <QTimer>
#include <inkview.h>

namespace kobalt::pocketbook {
namespace {
using Completion = std::function<void(bool)>;

// InkView accepts one process-wide callback without a context argument.
QList<std::weak_ptr<Completion>> promptWaiters;
bool promptOpen = false;
quint64 manualRequests = 0;
QElapsedTimer disconnectStarted;

// InkView can keep reporting the old link until the asynchronous disconnect
// completes. Bound the guard in case the firmware loses its callback.
bool disconnectPending()
{
    return disconnectStarted.isValid() && !disconnectStarted.hasExpired(10000);
}

bool connected();

int promptFinished(int status)
{
    QTimer::singleShot(0, QCoreApplication::instance(), [status] {
        promptOpen = false;
        const auto requests = std::exchange(promptWaiters, {});
        for (const auto &request : requests)
            if (const auto done = request.lock())
                (*done)(status == NET_OK);
    });
    return 0;
}

bool connected()
{
    if (disconnectPending())
        return false;
    const int state = QueryNetwork();
    // InkView can retain NET_CONNECTED while the interface loses its address.
    const bool linked = state >= 0 && (state & NET_CONNECTED) != 0;
    const bool trace = diagnosticsActive();
    const bool addressed = (linked || trace) && hasSyncAddress();
    if (trace)
        diagnostic("pocketbook-sync-network",
                   { { "flags", state },
                     { "net_state", int(GetNetState()) },
                     { "wifi_power", wifiPowerStatus() },
                     { "manager", NetMgrStatus() },
                     { "flight_mode", IsFlightModeEnabled() },
                     { "has_address", addressed },
                     { "stale_link", linked && !addressed } },
                   false);
    return linked && addressed;
}

// A powered interface can be up before DHCP gives it a usable connection.
bool radioWasOff()
{
    if (GetNetState() != DISCONNECTED || NetMgrStatus() <= 0 || IsFlightModeEnabled())
        return false;
    const int power = wifiPowerStatus();
    if (power >= 0)
        return power == 0;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        if ((iface.type() == QNetworkInterface::Wifi || iface.name().startsWith("wlan"))
            && iface.flags().testFlag(QNetworkInterface::IsUp))
            return false;
    }
    return true;
}

int disconnectFinished(int status)
{
    QTimer::singleShot(0, QCoreApplication::instance(), [status] {
        disconnectStarted.invalidate();
        diagnostic("pocketbook-sync-disconnect-finished",
                   { { "inkview_result", status },
                     { "wifi_power", wifiPowerStatus() },
                     { "flags", QueryNetwork() },
                     { "net_state", int(GetNetState()) },
                     { "manager", NetMgrStatus() } },
                   false);
    });
    return 0;
}

struct SilentAttempt
{
    bool ownsRadio = false, restored = false;
    bool running = true;
    int users = 0;
    QList<std::weak_ptr<Completion>> waiters;
    quint64 manualAtStart = manualRequests;

    void restore()
    {
        if (users || running || restored)
            return;
        restored = true;
        const bool manual = manualAtStart != manualRequests;
        const bool disconnect = ownsRadio && !manual;
        diagnostic("pocketbook-sync-release",
                   { { "owned", ownsRadio }, { "manual", manual }, { "disconnect", disconnect } },
                   false);
        if (disconnect) {
            disconnectStarted.start();
            const int result = NetDisconnectAsync(disconnectFinished);
            if (result < 0)
                disconnectStarted.invalidate();
            diagnostic("pocketbook-sync-disconnect", { { "request_result", result } }, false);
        }
    }
};

std::weak_ptr<SilentAttempt> activeSilent;

// The picker and silent connection use the same firmware network manager.
void startPicker()
{
    promptWaiters.removeIf([](const auto &request) { return request.expired(); });
    if (promptOpen || promptWaiters.isEmpty())
        return;
    if (auto state = activeSilent.lock(); state && state->running)
        return;
    ++manualRequests;
    promptOpen = true;
    NetConnectAsync(promptFinished);
}

class SilentConnection final : public QThread
{
public:
    int result = 0;

private:
    void run() override
    {
        mainthread::blocking("PocketBook silent connection");
        result = NetConnectSilent(nullptr);
    }
};

class Network final : public SyncNetwork
{
public:
    ~Network() override
    {
        cancel();
        release();
    }

    bool connected() const override { return pocketbook::connected(); }

    void prepare(bool interactive, Completion finished) override
    {
        cancel();
        if (disconnectPending()) {
            // Home and sleep have one preparation attempt. Wait within that
            // attempt, and never open a picker while the radio is going down.
            pending = std::make_shared<Completion>(std::move(finished));
            QTimer::singleShot(100, QCoreApplication::instance(),
                               [this, interactive, waiting = std::weak_ptr<Completion>(pending)] {
                                   if (auto done = waiting.lock())
                                       prepare(interactive, std::move(*done));
                               });
            return;
        }
        auto shared = activeSilent.lock();
        if (shared && shared->restored)
            shared.reset();
        if (!interactive && shared) {
            if (attempt != shared) {
                release();
                attempt = shared;
                ++attempt->users;
            }
            if (shared->running) {
                pending = std::make_shared<Completion>(std::move(finished));
                shared->waiters.append(pending);
                return;
            }
        }
        if (connected()) {
            if (interactive)
                ++manualRequests;
            finished(true);
            return;
        }
        if (interactive) {
            pending = requestWifi([finished = std::move(finished)](bool ok) {
                finished(ok && pocketbook::connected());
            });
            return;
        }
        const int manager = NetMgrStatus();
        const bool flight = IsFlightModeEnabled();
        if (flight || manager <= 0 || promptOpen) {
            diagnostic("pocketbook-silent-connect",
                       { { "success", false },
                         { "manager", manager },
                         { "flight_mode", flight },
                         { "stage",
                           flight                 ? "flight-mode"
                                   : manager <= 0 ? "manager-off"
                                                  : "picker" } },
                       false);
            finished(false);
            return;
        }
        pending = std::make_shared<Completion>(std::move(finished));
        // A wake retry must not disconnect the radio between attempts.
        if (shared) {
            attempt->running = true;
        } else {
            attempt = std::make_shared<SilentAttempt>();
            attempt->ownsRadio = radioWasOff();
            attempt->users = 1;
            activeSilent = attempt;
        }
        attempt->waiters.append(pending);
        // InkView needs the running application's network context. Only the
        // blocking call leaves the UI thread. The sync deadline drops waiters
        // without terminating firmware code or starting a competing call.
        auto *worker = new SilentConnection;
        QElapsedTimer elapsed;
        elapsed.start();
        diagnostic("pocketbook-silent-start",
                   { { "manager", manager },
                     { "flight_mode", flight },
                     { "owned", attempt->ownsRadio } },
                   false);
        auto finish = [worker, state = attempt, elapsed](bool online) {
            worker->deleteLater();
            state->running = false;
            const bool ok = worker->result == NET_OK && online;
            diagnostic("pocketbook-silent-connect",
                       { { "success", ok },
                         { "inkview_result", worker->result },
                         { "stage", worker->result == NET_OK && !online ? "no-link" : "connect" },
                         { "manager", NetMgrStatus() },
                         { "flight_mode", IsFlightModeEnabled() },
                         { "last_network_error", GetLastNetConnectionError() },
                         { "elapsed_ms", elapsed.elapsed() },
                         { "flags", QueryNetwork() } },
                       false);
            promptWaiters.removeIf([](const auto &request) { return request.expired(); });
            if (!promptWaiters.isEmpty()) {
                if (online) {
                    ++manualRequests;
                    promptOpen = true;
                    promptFinished(NET_OK);
                } else
                    startPicker();
            }
            const auto callbacks = std::exchange(state->waiters, {});
            for (const auto &waiting : callbacks)
                if (auto done = waiting.lock())
                    (*done)(ok);
            state->restore();
        };
        QObject::connect(
                worker, &QThread::finished, worker,
                [worker, finish] {
                    const bool online = pocketbook::connected();
                    if (online || worker->result != NET_OK)
                        return finish(online);
                    // DHCP can lag InkView. Share this wait with all callers and
                    // leave the coordinator's original deadline in force.
                    auto *poll = new QTimer(worker);
                    QObject::connect(poll, &QTimer::timeout, worker,
                                     [poll, finish, remaining = 10]() mutable {
                                         const bool ready = pocketbook::connected();
                                         if (ready || --remaining == 0) {
                                             poll->stop();
                                             finish(ready);
                                         }
                                     });
                    poll->start(200);
                },
                Qt::QueuedConnection);
        QTimer::singleShot(10000, worker, [worker] {
            if (worker->isRunning())
                diagnostic("pocketbook-silent-pending", {}, false);
        });
        worker->start();
    }

    void cancel() override { pending.reset(); }

    void release() override
    {
        if (auto state = std::exchange(attempt, {})) {
            --state->users;
            state->restore();
        }
    }

private:
    std::shared_ptr<Completion> pending;
    std::shared_ptr<SilentAttempt> attempt;
};
} // namespace

WifiRequest requestWifi(std::function<void(bool)> finished)
{
    auto request = std::make_shared<Completion>(std::move(finished));
    promptWaiters.append(request);
    startPicker();
    // A silent call has no cancellation API. Bound only the wait behind
    // that call, never the time the user spends in the firmware picker.
    if (!promptOpen) {
        QTimer::singleShot(10000, QCoreApplication::instance(),
                           [waiting = std::weak_ptr<Completion>(request)] {
                               if (promptOpen)
                                   return;
                               if (auto done = waiting.lock()) {
                                   const auto removed = promptWaiters.removeIf(
                                           [&](const auto &item) { return item.lock() == done; });
                                   if (removed)
                                       (*done)(false);
                               }
                           });
    }
    return request;
}

bool transferInterface(const QString &name, bool wireless, bool up, bool running,
                       const QHostAddress &ip)
{
    // PocketBook firmware also uses eth0 for Wi-Fi. Only accept that alias
    // and wireless devices, never an arbitrary USB or tunnel address.
    const bool wifi = wireless || name.startsWith("wlan") || name == "mlan0" || name == "eth0";
    return wifi && up && running && ip.protocol() == QAbstractSocket::IPv4Protocol && ip.isGlobal();
}

QString transferWifiAddress()
{
    // QueryNetwork describes the firmware's network session. A working
    // local link can already have an address without NET_WIFIREADY.
#ifdef Q_OS_LINUX
    // Ask the kernel directly on readers whose Qt interface list is incomplete.
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        const QDir devices("/sys/class/net");
        auto names = devices.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        names.append({ "wlan0", "mlan0", "eth0" });
        names.removeDuplicates();
        QString address;
        for (const auto &name : names) {
            const auto bytes = name.toLatin1();
            if (bytes.size() >= IFNAMSIZ)
                continue;
            ifreq request{};
            qstrncpy(request.ifr_name, bytes.constData(), IFNAMSIZ);
            if (ioctl(fd, SIOCGIFFLAGS, &request) < 0)
                continue;
            const auto flags = request.ifr_flags;
            if (ioctl(fd, SIOCGIFADDR, &request) < 0)
                continue;
            const QHostAddress ip(&request.ifr_addr);
            const bool wireless =
                    devices.exists(name + "/wireless") || devices.exists(name + "/phy80211");
            if (transferInterface(name, wireless, flags & IFF_UP,
                                  (flags & IFF_RUNNING) || GetNetState() == CONNECTED, ip)) {
                address = ip.toString();
                break;
            }
        }
        ::close(fd);
        if (!address.isEmpty())
            return address;
    }
#endif
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        for (const auto &entry : iface.addressEntries()) {
            if (transferInterface(iface.name(), iface.type() == QNetworkInterface::Wifi,
                                  iface.flags().testFlag(QNetworkInterface::IsUp),
                                  iface.flags().testFlag(QNetworkInterface::IsRunning), entry.ip()))
                return entry.ip().toString();
        }
    }
    return {};
}

void requestBookScan(const QString &directory)
{
    // PocketBook's own download clients address the running scanner,
    // which interprets this particular open request as a folder scan.
    const int task = FindTaskByAppName(SYSTEMSCANNER);
    if (task < 0)
        return;
    auto request = QByteArray("-scan:") + QFile::encodeName(directory);
    SendRequestToNoWait(task, REQ_OPENBOOK, request.data(), int(request.size()), 0);
}

MenuRadioStatus menuRadios(bool wifiPowered, int bluetoothState)
{
    const int network = QueryNetwork();
    const bool online = network >= 0 && (network & NET_WIFIREADY) != 0;
    const bool enabled = online || wifiPowered || GetNetState() == CONNECTING;
    // InkView can report zero even on a working connection. Keep at least
    // one arc visible instead of drawing just a dot.
    const int quality = online ? GetNetSignalQuality() : -1;
    const int bars = quality >= 0 && quality <= 5 ? qMax(1, (quality * 4 + 2) / 5) : -1;
    const bool linked =
            bluetoothState == BT_STATE_CONNECTED || bluetoothState == BT_STATE_TRANSFERRING;
    const bool bluetooth =
            linked || bluetoothState == BT_STATE_READY || bluetoothState == BT_STATE_SUSPENDED;
    return { { enabled, online, bars }, { bluetooth, linked } };
}

std::unique_ptr<SyncNetwork> network()
{
    return std::make_unique<Network>();
}
} // namespace kobalt::pocketbook
