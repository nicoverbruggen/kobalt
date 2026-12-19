#pragma once
#include "hosts/kobo/common/native_wifi_power.h"
#include <QTimer>

namespace kobalt {
struct ReaderHostServices;
enum class WifiPowerMoment;

namespace nickel_qt5 {
// An adapter notification can overtake a pending D-Bus reply. Keep the
// invalidation local to this opening or sleep request.
class WifiPowerRequest final : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    void start(NativeWifiPowerBindings api, WifiPowerMoment moment, BluetoothPower openingPower,
               std::function<bool()> sleeping, std::function<void(bool)> done);

public slots:

    void bluetoothChanged(bool on) { interrupted |= on; }

    void wake() { interrupted = true; }

private:
    bool interrupted = false;
};

// Nickel arms its sleep timer only if Wi-Fi is already up at sleep entry.
// Each later off-to-on transition gets at most one extra permission check.
class SleepWifi final : public QObject
{
    Q_OBJECT
public:
    struct Bindings
    {
        std::function<bool()> wifiUp, nickelSyncing;
        std::function<const char *()> blocker;
        std::function<void(QObject *, std::function<void(BluetoothPower)>)> bluetooth;
        std::function<void()> attempt;
    };

    SleepWifi(QObject *owner, QObject *syncManager, Bindings bindings);

public slots:
    void sleep();
    void wake();
    void wifiChanged(bool on);
    void cancel();
    void bluetoothChanged(bool on);

private slots:
    void syncFinished();

private:
    void check(bool mayDefer);
    bool ready(bool mayDefer);
    Bindings api;
    QTimer timer;
    quint64 generation = 0;
    bool asleep = false, enabled = false, waitingForSync = false;
};

void watchSleepWifi(QObject *owner);
void configureWifiPower(ReaderHostServices &services, QObject *lifecycle);
bool skipWakeReconnect(quintptr caller, quintptr verifiedReturn, BluetoothPower bluetooth,
                       const NativeWifiPowerBindings &api);
} // namespace nickel_qt5
} // namespace kobalt
