#include "native_radios.h"
#include "native_symbol.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include <QByteArray>
#include <QObject>
#include <typeinfo>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#  include <QMetaObject>
#  include <QSharedPointer>
#  include <memory>
#endif

// Firmware 4.46.23852 and 6.0.279225.
//
// Wi-Fi: Nickel's Wi-Fi switch saves the choice with
// WirelessWorkflowManager::setAirplaneMode(). Turning airplane mode on turns
// Wi-Fi off. To turn Wi-Fi on, Nickel leaves airplane mode and calls
// turnWifiOn(), as its Bluetooth path does when it needs Wi-Fi.
//
// Bluetooth: Nickel's toggle slots switch Bluetooth to the opposite of its
// current state and save the user's choice. Their bool asks Nickel to
// reconnect the known devices when Bluetooth comes on. Kobalt calls a toggle
// only when the target differs from the current state. On firmware 4 the
// slot belongs to WirelessWorkflowManager, which turns Wi-Fi on first. On
// firmware 6 it belongs to BluetoothService, which Nickel registers in its
// ServiceLocator.
namespace kobalt {
namespace {
// Nickel waits for child processes on the GUI thread while it switches a
// radio. The user asked for the switch, and the Connections sheet covers the
// reader until it ends.
template <class Change>
void switchRadio(const char *operation, Change &&change)
{
    mainthread::AllowBlocking allow("radio switch");
    mainthread::BlockingOperation wait(operation);
    change();
}

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
// Nickel creates one hardware class per device family: iMX508, iMX508Netronix,
// iMX6Netronix, AllWinner or MTK. Each defines hasBluetooth(). The class name
// in the object's type information (Itanium C++ ABI: the word before the
// virtual table's first function) finds that class's own function without
// relying on a virtual table slot. An unknown class counts as no Bluetooth.
bool deviceHasBluetooth()
{
    const auto hardware = symbol<const void *(*)()>("_ZN15HardwareFactory14sharedInstanceEv");
    const void *object = hardware ? hardware() : nullptr;
    if (!object)
        return false;
    const auto *table = *static_cast<const void *const *const *>(object);
    const auto *type = static_cast<const std::type_info *>(table[-1]);
    const QByteArray name = QByteArray("_ZNK") + type->name() + "12hasBluetoothEv";
    const auto hasBluetooth = symbol<bool (*)(const void *)>(name.constData());
    return hasBluetooth && hasBluetooth(object);
}
#else
struct ServiceLocator;

// Both functions return their pointer through a hidden result argument, as
// any function that returns a smart pointer does. The service is a QObject
// at its own address.
QSharedPointer<QObject> bluetoothService()
{
    const auto locator =
            symbol<std::shared_ptr<ServiceLocator> (*)()>("_ZN14ServiceLocator14sharedInstanceEv");
    const auto service = symbol<QSharedPointer<QObject> (*)(const ServiceLocator *)>(
            "_ZNK14ServiceLocator10getServiceI17IBluetoothServiceEEDTcldtcl7declvalIS_EE7resolveIT_"
            "EscPS2_LDnEEEv");
    if (!locator || !service)
        return {};
    const auto instance = locator();
    if (!instance)
        return {};
    auto result = service(instance.get());
    // Kobalt calls BluetoothService's own functions, not the interface's.
    if (!result || qstrcmp(result->metaObject()->className(), "BluetoothService") != 0)
        return {};
    return result;
}

bool deviceHasBluetooth()
{
    const auto current = symbol<const void *(*)()>("_ZN6Device16getCurrentDeviceEv");
    const auto hasBluetooth = symbol<bool (*)(const void *)>("_ZNK6Device12hasBluetoothEv");
    const void *device = current ? current() : nullptr;
    return device && hasBluetooth && hasBluetooth(device);
}
#endif

void report(const char *radio, bool on, const char *result)
{
    diagnostic("radio-switch",
               qt::object({ { "radio", radio }, { "on", on }, { "result", result } }));
}
} // namespace

NativeRadios nativeRadios(std::function<bool()> nickelSyncing)
{
    NativeRadios result;
    const auto workflow = symbol<QObject *(*)()>("_ZN23WirelessWorkflowManager14sharedInstanceEv");
    const auto setAirplaneMode =
            symbol<void (*)(QObject *, bool)>("_ZN23WirelessWorkflowManager15setAirplaneModeEb");
    const auto turnWifiOn =
            symbol<void (*)(QObject *)>("_ZN23WirelessWorkflowManager10turnWifiOnEv");
    const auto wireless = symbol<QObject *(*)()>("_ZN15WirelessManager14sharedInstanceEv");
    const auto wifiUp = symbol<bool (*)(QObject *)>("_ZNK15WirelessManager2upEv");
    if (!workflow || !setAirplaneMode || !turnWifiOn || !wireless || !wifiUp)
        return result;
    result.capabilities.wifi = true;
    result.setWifi = [=](bool on) {
        auto *manager = workflow();
        auto *radio = wireless();
        if (!manager || !radio) {
            report("wifi", on, "unavailable");
            return false;
        }
        if (wifiUp(radio) == on) {
            report("wifi", on, "unchanged");
            return false;
        }
        // Nickel's own switch asks before it ends its sync.
        if (!on && nickelSyncing && nickelSyncing()) {
            report("wifi", on, "nickel-sync");
            return false;
        }
        diagnostic("wifi-request", { { "source", QStringLiteral("connections") }, { "on", on } });
        switchRadio("wifi-switch", [&] {
            setAirplaneMode(manager, !on);
            if (on)
                turnWifiOn(manager);
        });
        report("wifi", on, "started");
        return true;
    };

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    const auto bluetooth = symbol<QObject *(*)()>("_ZN16BluetoothManager14sharedInstanceEv");
    const auto bluetoothUp = symbol<bool (*)(QObject *)>("_ZNK16BluetoothManager2upEv");
    const auto toggle = symbol<void (*)(QObject *, bool)>(
            "_ZN23WirelessWorkflowManager22onUserToggledBluetoothEb");
    if (!bluetooth || !bluetoothUp || !toggle || !deviceHasBluetooth())
        return result;
    result.capabilities.bluetooth = true;
    result.capabilities.bluetoothTurnsOnWifi = true;
    result.setBluetooth = [=](bool on) {
        auto *manager = workflow();
        auto *radio = bluetooth();
        if (!manager || !radio) {
            report("bluetooth", on, "unavailable");
            return false;
        }
        if (bluetoothUp(radio) == on) {
            report("bluetooth", on, "unchanged");
            return false;
        }
        switchRadio("bluetooth-switch", [&] { toggle(manager, true); });
        report("bluetooth", on, "started");
        return true;
    };
#else
    const auto bluetoothUp = symbol<bool (*)(const QObject *)>("_ZNK16BluetoothService2upEv");
    const auto toggle =
            symbol<void (*)(QObject *, bool)>("_ZN16BluetoothService22onUserToggledBluetoothEb");
    if (!bluetoothUp || !toggle || !deviceHasBluetooth())
        return result;
    result.capabilities.bluetooth = true;
    result.setBluetooth = [=](bool on) {
        const auto service = bluetoothService();
        if (!service) {
            report("bluetooth", on, "unavailable");
            return false;
        }
        if (bluetoothUp(service.data()) == on) {
            report("bluetooth", on, "unchanged");
            return false;
        }
        switchRadio("bluetooth-switch", [&] { toggle(service.data(), true); });
        report("bluetooth", on, "started");
        return true;
    };
#endif
    return result;
}
} // namespace kobalt
