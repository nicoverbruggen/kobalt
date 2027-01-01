#include "network.h"
#include "support/main_thread.h"
#include <utility>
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
#include <QProcess>
#include <QTimer>
#include <inkview.h>

namespace kobalt::pocketbook {
namespace {
using Completion = std::function<void(bool)>;

// InkView accepts one process-wide callback without a context argument.
QList<std::weak_ptr<Completion>> promptWaiters;
bool promptOpen = false;
quint64 manualRequests = 0;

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
    const int state = QueryNetwork();
    return state >= 0 && (state & NET_CONNECTED) != 0;
}

// A powered interface can be up before DHCP gives it a usable connection.
bool radioWasOff()
{
    if (GetNetState() != DISCONNECTED)
        return false;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        if ((iface.type() == QNetworkInterface::Wifi || iface.name().startsWith("wlan"))
            && iface.flags().testFlag(QNetworkInterface::IsUp))
            return false;
    }
    return true;
}

struct SilentAttempt
{
    bool ownsRadio = false;
    bool running = true;
    int users = 0;
    QList<std::weak_ptr<Completion>> waiters;
    quint64 manualAtStart = manualRequests;

    void restore()
    {
        if (users == 0 && !running && std::exchange(ownsRadio, false)
            && manualAtStart == manualRequests)
            NetDisconnectAsync([](int) { return 0; });
    }
};

std::weak_ptr<SilentAttempt> activeSilent;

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
        auto shared = activeSilent.lock();
        if (!interactive && shared && (shared->running || connected())) {
            if (attempt != shared) {
                release();
                attempt = shared;
                ++attempt->users;
            }
            if (shared->running) {
                pending = std::make_shared<Completion>(std::move(finished));
                shared->waiters.append(pending);
            } else {
                finished(true);
            }
            return;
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
        pending = std::make_shared<Completion>(std::move(finished));
        release();
        attempt = std::make_shared<SilentAttempt>();
        attempt->ownsRadio = radioWasOff();
        attempt->users = 1;
        activeSilent = attempt;
        attempt->waiters.append(pending);
        auto *child = new QProcess(QCoreApplication::instance());
        auto finish = [child, state = attempt](bool ok) {
            if (!std::exchange(state->running, false))
                return;
            child->deleteLater();
            const auto callbacks = std::exchange(state->waiters, {});
            for (const auto &waiting : callbacks)
                if (auto done = waiting.lock())
                    (*done)(ok);
            state->restore();
        };
        QObject::connect(child, &QProcess::errorOccurred, child,
                         [finish](QProcess::ProcessError error) {
                             if (error == QProcess::FailedToStart)
                                 finish(false);
                         });
        QObject::connect(child, &QProcess::finished, child,
                         [finish](int code, QProcess::ExitStatus exit) {
                             finish(code == 0 && exit == QProcess::NormalExit);
                         });
        // NetConnectSilent can wait on the firmware. Give it its own process
        // so an unavailable access point cannot hold the UI or profile writer.
        child->start(QCoreApplication::applicationFilePath(), { "--connect-known-network" });
        QTimer::singleShot(30000, child, [child] {
            if (child->state() != QProcess::NotRunning)
                child->kill();
        });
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
    ++manualRequests;
    auto request = std::make_shared<Completion>(std::move(finished));
    promptWaiters.append(request);
    if (!std::exchange(promptOpen, true))
        NetConnectAsync(promptFinished);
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

int connectKnownNetwork()
{
    mainthread::blocking("PocketBook silent connection helper");
    return NetConnectSilent(nullptr) == NET_OK && connected() ? 0 : 1;
}
} // namespace kobalt::pocketbook
