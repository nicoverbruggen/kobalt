#pragma once

#include "platform/api/radio_controls.h"
#include "platform/api/sync_network.h"
#include <QString>
#include <QHostAddress>

namespace kobalt::pocketbook {
MenuRadioStatus menuRadios(bool wifiPowered, int bluetoothState);
std::unique_ptr<SyncNetwork> network();
int connectKnownNetwork();
// Releasing the handle cancels just this caller's wait for the firmware picker.
using WifiRequest = std::shared_ptr<std::function<void(bool)>>;
WifiRequest requestWifi(std::function<void(bool)> finished);
bool transferInterface(const QString &name, bool wireless, bool up, bool running,
                       const QHostAddress &ip);
QString transferWifiAddress();
void requestBookScan(const QString &directory);
} // namespace kobalt::pocketbook
