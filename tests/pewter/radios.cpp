#include "hosts/kobo/common/book_transfer_power.h"
#include <QEvent>
#include <QPointer>
#include <QTimer>
#include "hosts/kobo/common/native_bluetooth_dbus.h"
#include "hosts/kobo/common/native_radios.h"
#include "hosts/kobo/common/native_wifi_power.h"
#include "support/main_thread.h"
#include <QCoreApplication>
#include <QObject>
#include <QStringList>
#include <cstdio>
#include <cstdlib>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#  include "hosts/kobo/nickel-qt6/periodic_sync.h"
#  include <QSharedPointer>
#  include <memory>
namespace adapter = kobalt::nickel_qt6;
#else
#  include "hosts/kobo/nickel-qt5/periodic_sync.h"
namespace adapter = kobalt::nickel_qt5;
#endif

// Fake Nickel radio classes under the names and signatures that
// native_radios.cpp resolves. Each fake records its calls and keeps the radio
// state that the adapter reads. The executable exports them (ENABLE_EXPORTS).
namespace {
QStringList calls;
bool wifi = false, bluetooth = false, hasBluetooth = true;
} // namespace

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
// Nickel 6 toggles Bluetooth alone. Only the Qt6 test runs moc: Qt 5.2's moc
// cannot read the C++17 nested namespaces in Kobalt's headers.
class BluetoothService : public QObject
{
    Q_OBJECT
public:
    bool up() const;
    void onUserToggledBluetooth(bool reconnect);
};

bool BluetoothService::up() const
{
    return bluetooth;
}

void BluetoothService::onUserToggledBluetooth(bool reconnect)
{
    calls << QStringLiteral("BluetoothService::onUserToggledBluetooth(%1)").arg(int(reconnect));
    bluetooth = !bluetooth;
}

// Another IBluetoothService, which the adapter must not call.
class OtherService : public QObject
{
    Q_OBJECT
};
#endif

class WirelessWorkflowManager : public QObject
{
public:
    static WirelessWorkflowManager *sharedInstance();
    void setAirplaneMode(bool on);
    void turnWifiOn();
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    void onUserToggledBluetooth(bool reconnect);
#endif
};

WirelessWorkflowManager *WirelessWorkflowManager::sharedInstance()
{
    static WirelessWorkflowManager instance;
    return &instance;
}

void WirelessWorkflowManager::setAirplaneMode(bool on)
{
    calls << QStringLiteral("setAirplaneMode(%1)").arg(int(on));
    if (on)
        wifi = false;
}

void WirelessWorkflowManager::turnWifiOn()
{
    calls << QStringLiteral("turnWifiOn");
    wifi = true;
}

class WirelessManager : public QObject
{
public:
    static WirelessManager *sharedInstance();
    bool up() const;
};

WirelessManager *WirelessManager::sharedInstance()
{
    static WirelessManager instance;
    return &instance;
}

bool WirelessManager::up() const
{
    return wifi;
}

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
// Nickel 4 toggles: Bluetooth on also turns Wi-Fi on.
void WirelessWorkflowManager::onUserToggledBluetooth(bool reconnect)
{
    calls << QStringLiteral("WirelessWorkflowManager::onUserToggledBluetooth(%1)")
                     .arg(int(reconnect));
    bluetooth = !bluetooth;
    if (bluetooth)
        wifi = true;
}

class BluetoothManager : public QObject
{
public:
    static BluetoothManager *sharedInstance();
    bool up() const;
};

BluetoothManager *BluetoothManager::sharedInstance()
{
    static BluetoothManager instance;
    return &instance;
}

bool BluetoothManager::up() const
{
    return bluetooth;
}

// The adapter finds the hardware class's own hasBluetooth() by its type name.
class HardwareInterface
{
public:
    virtual ~HardwareInterface() = default;

    virtual int unused() const { return 0; }
};

class iMX6Netronix : public HardwareInterface
{
public:
    bool hasBluetooth() const;
};

bool iMX6Netronix::hasBluetooth() const
{
    return ::hasBluetooth;
}

// A hardware class without its own hasBluetooth().
class UnknownHardware : public HardwareInterface
{
};

namespace {
bool unknownHardware = false;
}

class HardwareFactory
{
public:
    static HardwareInterface *sharedInstance();
};

HardwareInterface *HardwareFactory::sharedInstance()
{
    static iMX6Netronix known;
    static UnknownHardware unknown;
    return unknownHardware ? static_cast<HardwareInterface *>(&unknown) : &known;
}
#else
class Device
{
public:
    static Device *getCurrentDevice();
    bool hasBluetooth() const;
};

Device *Device::getCurrentDevice()
{
    static Device device;
    return &device;
}

bool Device::hasBluetooth() const
{
    return ::hasBluetooth;
}

namespace {
enum class Registered { Nickel, Other, None } registered = Registered::Nickel;
}

class ServiceLocator
{
public:
    static std::shared_ptr<ServiceLocator> sharedInstance();
};

std::shared_ptr<ServiceLocator> ServiceLocator::sharedInstance()
{
    static const auto instance = std::make_shared<ServiceLocator>();
    return instance;
}

// ServiceLocator::getService<IBluetoothService>(), whose mangled name C++
// cannot spell outside Nickel's template.
QSharedPointer<QObject> bluetoothServiceOf(const ServiceLocator *) __asm__(
        "_ZNK14ServiceLocator10getServiceI17IBluetoothServiceEEDTcldtcl7declvalIS_EE7resolveIT_"
        "EscPS2_LDnEEEv");

QSharedPointer<QObject> bluetoothServiceOf(const ServiceLocator *)
{
    static const QSharedPointer<QObject> nickel(new BluetoothService);
    static const QSharedPointer<QObject> other(new OtherService);
    switch (registered) {
    case Registered::Nickel:
        return nickel;
    case Registered::Other:
        return other;
    case Registered::None:
        break;
    }
    return {};
}
#endif

using namespace kobalt;

namespace {
void check(bool value, const char *message, int line)
{
    if (!value) {
        std::fprintf(stderr, "radios.cpp:%d: %s\n", line, message);
        std::fprintf(stderr, "calls: %s\n", qPrintable(calls.join(QStringLiteral(", "))));
        std::_Exit(1);
    }
}

#define require(value, message) check(static_cast<bool>(value), message, __LINE__)

bool syncing = false;

void periodicSync()
{
    nativeConnectWirelessSilently = [](void *) { };
    const auto hold = [](quintptr) { return true; };
    QObject reader;
    adapter::holdLibraryWifi(&reader, hold);
    require(!nativeWifiHeldOff(1), "without preflight the Library must allow silent connections");
    adapter::nativePeriodicSyncReady = [](const void *scheduler) { return scheduler != nullptr; };
    holdNativeWifiOff(&reader, hold);
    require(kobalt_periodic_sync_ready(&reader), "a reader hold must not affect periodic sync");
    require(!kobalt_periodic_sync_ready(nullptr), "Nickel can decline the scheduled sync");
    {
        QObject library;
        adapter::holdLibraryWifi(&library, hold);
        require(nativeWifiHeldOff(1), "the Library holds background Wi-Fi off");
        require(!kobalt_periodic_sync_ready(&reader),
                "defer before the scheduler starts waiting and blocks suspend");
    }
    require(!nativeWifiHeldOff(1) && kobalt_periodic_sync_ready(&reader),
            "leaving the Library restores both native decisions");
    adapter::nativePeriodicSyncReady = nullptr;
    nativeConnectWirelessSilently = nullptr;
}

NativeRadios radios()
{
    return nativeRadios([] { return syncing; });
}

void reset(bool wifiOn, bool bluetoothOn)
{
    calls.clear();
    wifi = wifiOn;
    bluetooth = bluetoothOn;
    syncing = false;
}

void wifiSwitch()
{
    const auto adapter = radios();
    require(adapter.capabilities.wifi && adapter.setWifi, "Wi-Fi resolves");

    reset(false, false);
    require(adapter.setWifi(true), "Wi-Fi on starts");
    require(calls == QStringList({ "setAirplaneMode(0)", "turnWifiOn" }),
            "Wi-Fi on leaves airplane mode and turns Wi-Fi on");
    require(wifi, "Wi-Fi is on");

    reset(true, false);
    require(adapter.setWifi(false), "Wi-Fi off starts");
    require(calls == QStringList({ "setAirplaneMode(1)" }), "Wi-Fi off enters airplane mode");
    require(!wifi, "Wi-Fi is off");

    reset(true, false);
    require(!adapter.setWifi(true), "Wi-Fi already on starts nothing");
    require(calls.isEmpty(), "Wi-Fi already on calls nothing");

    reset(true, false);
    syncing = true;
    require(!adapter.setWifi(false), "Nickel's sync keeps Wi-Fi on");
    require(calls.isEmpty(), "Nickel's sync calls nothing");
    syncing = false;
}

void bluetoothSwitch()
{
    auto adapter = radios();
    require(adapter.capabilities.bluetooth && adapter.setBluetooth, "Bluetooth resolves");
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    const QString toggle = QStringLiteral("WirelessWorkflowManager::onUserToggledBluetooth(1)");
    require(adapter.capabilities.bluetoothTurnsOnWifi, "firmware 4 links the radios");
#else
    const QString toggle = QStringLiteral("BluetoothService::onUserToggledBluetooth(1)");
    require(!adapter.capabilities.bluetoothTurnsOnWifi, "firmware 6 keeps the radios apart");
#endif

    reset(false, false);
    require(adapter.setBluetooth(true), "Bluetooth on starts");
    require(calls == QStringList({ toggle }), "Bluetooth on toggles once and reconnects");
    require(bluetooth, "Bluetooth is on");
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    require(wifi, "firmware 4 turns Wi-Fi on with Bluetooth");
#else
    require(!wifi, "firmware 6 leaves Wi-Fi off");
#endif

    reset(true, true);
    require(adapter.setBluetooth(false), "Bluetooth off starts");
    require(calls == QStringList({ toggle }), "Bluetooth off toggles once");
    require(!bluetooth && wifi, "Bluetooth off leaves Wi-Fi on");

    reset(false, true);
    require(!adapter.setBluetooth(true), "Bluetooth already on starts nothing");
    require(calls.isEmpty(), "Bluetooth already on calls nothing");

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    for (const auto service : { Registered::Other, Registered::None }) {
        registered = service;
        reset(false, false);
        require(!adapter.setBluetooth(true), "only Nickel's BluetoothService is switched");
        require(calls.isEmpty(), "another service is not called");
    }
    registered = Registered::Nickel;
#endif
}

// Reading Bluetooth state must leave the first service start to Nickel.
void passiveBluetoothQueries()
{
    for (const auto &service :
         { QStringLiteral("com.kobo.mtk.bluedroid"), QStringLiteral("org.bluez") }) {
        require(!bluetoothPowerRequest(service).autoStartService(), "power query is passive");
        require(!bluetoothDevicesRequest(service).autoStartService(), "device query is passive");
    }
    const auto powerForError = [](const QString &name) {
        const QDBusError error(QDBusMessage::createError(name, QStringLiteral("test")));
        return adapterPower(QDBusPendingCall::fromError(error));
    };
    require(powerForError(QStringLiteral("org.freedesktop.DBus.Error.NameHasNoOwner"))
                    == BluetoothPower::Off,
            "a stopped Bluetooth service counts as off");
    require(powerForError(QStringLiteral("org.freedesktop.DBus.Error.NoReply"))
                    == BluetoothPower::Unknown,
            "a timeout cannot confirm that Bluetooth is off");
    require(powerForError(QStringLiteral("org.bluez.Error.Failed")) == BluetoothPower::Unknown,
            "other service errors cannot confirm that Bluetooth is off");
}

void withoutBluetooth()
{
    hasBluetooth = false;
    auto adapter = radios();
    require(adapter.capabilities.wifi, "Wi-Fi stays without Bluetooth");
    require(!adapter.capabilities.bluetooth && !adapter.setBluetooth,
            "a device without Bluetooth has no Bluetooth switch");
    hasBluetooth = true;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    unknownHardware = true;
    adapter = radios();
    require(!adapter.capabilities.bluetooth, "unknown hardware counts as no Bluetooth");
    unknownHardware = false;
#endif
}
} // namespace

// The Library hold reaches the display code. Pewter never installs hooks.
extern "C" void *nh_dlhook(void *, const char *, void *)
{
    require(false, "the radio test attempted to install a loader hook");
    return nullptr;
}

class TimeEvent
{
public:
    static int eventType();
};

int TimeEvent::eventType()
{
    return QEvent::User + 32;
}

class PowerManager : public QObject
{
public:
    static PowerManager *sharedInstance();
    void updateLastUsed();
    bool filter(QObject *, QEvent *);
};

PowerManager *PowerManager::sharedInstance()
{
    static PowerManager instance;
    return &instance;
}

void PowerManager::updateLastUsed()
{
    calls << "activity";
}

bool PowerManager::filter(QObject *, QEvent *event)
{
    if (event->type() == TimeEvent::eventType())
        calls << "activity";
    return false;
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
class WifiWatchdog : public QObject
#else
class WirelessWatchdog : public QObject
#endif
{
public:
    static QObject *sharedInstance();
    void updateLastActivityToNow();
    bool filter(QObject *, QEvent *);
};

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
using TransferWatchdog = WifiWatchdog;
#else
using TransferWatchdog = WirelessWatchdog;
#endif

QObject *TransferWatchdog::sharedInstance()
{
    static TransferWatchdog instance;
    return &instance;
}

void TransferWatchdog::updateLastActivityToNow()
{
    calls << "network";
}

bool TransferWatchdog::filter(QObject *, QEvent *event)
{
    if (event->type() == QEvent::NetworkReplyUpdated)
        calls << "network";
    return false;
}

void transferPower()
{
    QPointer<QTimer> timer;
    {
        QObject session;
        calls.clear();
        nickel::protectBookTransfer(&session);
        const auto expected = QStringList() << "network" << "activity";
        require(calls == expected, "notify both idle clocks immediately");
        timer = session.findChild<QTimer *>();
        require(timer && timer->isActive() && timer->interval() < 60000,
                "renew before auto sleep and wireless idle");
        calls.clear();
        QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
        require(calls == expected, "renew a waiting transfer");
    }
    require(!timer, "closing transfers leaves no power timer");
    calls.clear();
}

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    // The switches run while the reader takes input, behind the sheet. With
    // KOBALT_STRICT_MAIN_THREAD=1 a wait outside an AllowBlocking scope aborts.
    mainthread::Interaction screen([] { return true; });
    transferPower();
    periodicSync();
    wifiSwitch();
    bluetoothSwitch();
    passiveBluetoothQueries();
    withoutBluetooth();
    std::puts("radios: ok");
    return 0;
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#  include "radios.moc"
#endif
