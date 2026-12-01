#include "simulated_radios.h"
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QTimer>
#include <QVector>
#include <functional>
#include <memory>
#include <utility>

namespace kobalt {
namespace {
// One radio change takes this long, or the slow time when the Debug tab asks
// for it. Real radios take a few seconds; the short time keeps tests quick.
constexpr int changeMs = 1000, slowChangeMs = 3000;

struct Radios
{
    SimulatedRadios host = SimulatedRadios::None;
    bool slow = false;
    bool wifi = true, bluetooth = false;
    // Context-owned subscriptions, as on a real host.
    QVector<QPair<QPointer<QObject>, std::function<void(WifiStatus)>>> wifiListeners;
    QVector<QPair<QPointer<QObject>, std::function<void(BluetoothStatus)>>> bluetoothListeners;
    // Parent of pending changes. Choosing another host drops them.
    std::unique_ptr<QObject> pending = std::make_unique<QObject>();

    bool hasBluetooth() const
    {
        return host == SimulatedRadios::Kobo4 || host == SimulatedRadios::Kobo6;
    }

    RadioCapabilities capabilities() const
    {
        RadioCapabilities result;
        result.wifi = host != SimulatedRadios::None;
        result.bluetooth = hasBluetooth();
        result.bluetoothTurnsOnWifi = host == SimulatedRadios::Kobo4;
        return result;
    }

    // Without radio control the host reports both radios off, which hides
    // the status bar indicators as on a host without radios.
    WifiStatus wifiStatus() const
    {
        WifiStatus status;
        if (host == SimulatedRadios::None || !wifi)
            return status;
        status.enabled = status.connected = true;
        status.strength = 4;
        return status;
    }

    // No simulated device connects, so Bluetooth shows on without a device.
    BluetoothStatus bluetoothStatus() const
    {
        BluetoothStatus status;
        status.enabled = hasBluetooth() && bluetooth;
        return status;
    }

    void publish()
    {
        const auto status = wifiStatus();
        for (const auto &listener : wifiListeners)
            if (listener.first)
                listener.second(status);
        const auto bluetoothState = bluetoothStatus();
        for (const auto &listener : bluetoothListeners)
            if (listener.first)
                listener.second(bluetoothState);
    }

    // Applies `change` after one change time, unless the host changes first.
    void later(int steps, std::function<void()> change)
    {
        QTimer::singleShot((slow ? slowChangeMs : changeMs) * steps, pending.get(),
                           [this, change = std::move(change)] {
                               change();
                               publish();
                           });
    }
};
} // namespace

void addSimulatedRadios(ReaderHostServices &services)
{
    auto radios = std::make_shared<Radios>();
    services.observeWifi = [radios](QObject *context, std::function<void(WifiStatus)> changed) {
        changed(radios->wifiStatus());
        radios->wifiListeners.append({ context, std::move(changed) });
    };
    services.observeBluetooth = [radios](QObject *context,
                                         std::function<void(BluetoothStatus)> changed) {
        changed(radios->bluetoothStatus());
        radios->bluetoothListeners.append({ context, std::move(changed) });
    };
    services.radios = [radios] { return radios->capabilities(); };
    services.setWifi = [radios](bool on) {
        if (radios->host == SimulatedRadios::None)
            return false;
        radios->later(1, [radios, on] { radios->wifi = on; });
        return true;
    };
    // Kobo firmware 4 turns Wi-Fi on first, then Bluetooth.
    services.setBluetooth = [radios](bool on) {
        if (!radios->hasBluetooth())
            return false;
        if (on && !radios->wifi && radios->host == SimulatedRadios::Kobo4) {
            radios->later(1, [radios] { radios->wifi = true; });
            radios->later(2, [radios] { radios->bluetooth = true; });
            return true;
        }
        radios->later(1, [radios, on] { radios->bluetooth = on; });
        return true;
    };
    services.development.simulatedRadios = [radios] { return radios->host; };
    services.development.simulateRadios = [radios](SimulatedRadios host) {
        if (radios->host == host)
            return;
        radios->host = host;
        radios->pending = std::make_unique<QObject>();
        radios->publish();
    };
    services.development.slowRadioChanges = [radios] { return radios->slow; };
    services.development.setSlowRadioChanges = [radios](bool slow) { radios->slow = slow; };
}
} // namespace kobalt
