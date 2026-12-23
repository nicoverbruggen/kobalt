#pragma once

#include "platform/api/radio_controls.h"
#include "platform/api/sync_network.h"

namespace kobalt::pocketbook {
MenuRadioStatus menuRadios(bool wifiPowered, int bluetoothState);
std::unique_ptr<SyncNetwork> network();
int connectKnownNetwork();
} // namespace kobalt::pocketbook
