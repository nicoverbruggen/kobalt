#pragma once

#include "platform/api/radio_controls.h"
#include "platform/api/sync_network.h"
#include <QString>
#include <QHostAddress>

namespace kobalt::pocketbook {
// Negative when the firmware cannot report power separately from connectivity.
int wifiPowerStatus();
bool hasSyncAddress();
MenuRadioStatus menuRadios(bool wifiPowered, int bluetoothState);
std::unique_ptr<SyncNetwork> network();

// Only a bounded final exchange may hold the CPU behind the lock screen.
inline bool syncNeedsCpu(bool finalPending, bool asleep, bool active, bool backOrOpening)
{
    return finalPending || (!asleep && active && backOrOpening);
}

// Releasing the handle cancels just this caller's wait for the firmware picker.
using WifiRequest = std::shared_ptr<std::function<void(bool)>>;
WifiRequest requestWifi(std::function<void(bool)> finished);
bool transferInterface(const QString &name, bool wireless, bool up, bool running,
                       const QHostAddress &ip);
QString transferWifiAddress();
void requestBookScan(const QString &directory);
} // namespace kobalt::pocketbook
