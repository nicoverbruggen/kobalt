#pragma once
#include "platform/api/reader_host_services.h"

namespace kobalt {
// Nickel's own switches for Wi-Fi and Bluetooth, for the Connections sheet.
// Kobalt asks Nickel to switch a radio as Nickel's own controls do, so
// Nickel's saved settings and its coupling of the radios stay the same.
//
// The switches run on the GUI thread. Nickel waits for child processes there
// before it hands the radio to a worker, so the sheet's tap waits too. Each
// switch returns false when it starts no change.
struct NativeRadios
{
    RadioCapabilities capabilities;
    std::function<bool(bool on)> setWifi;
    std::function<bool(bool on)> setBluetooth;
};

// Resolves the switches of the running firmware. `nickelSyncing` keeps Wi-Fi
// on during Nickel's own sync, where Nickel's Wi-Fi switch asks first.
NativeRadios nativeRadios(std::function<bool()> nickelSyncing);
} // namespace kobalt
