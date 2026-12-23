#pragma once
#include <functional>

namespace kobalt {
struct WifiStatus
{
    bool enabled = false;
    bool connected = false;
    // Nickel reports four signal levels. -1 means no quality report yet.
    int strength = -1;
};

struct BluetoothStatus
{
    bool enabled = false;
    // At least one device, such as a page turner, is connected.
    bool connected = false;
};

struct MenuRadioStatus
{
    WifiStatus wifi;
    BluetoothStatus bluetooth;
};

// The radios that the Connections sheet can switch on this host.
struct RadioCapabilities
{
    bool wifi = false;
    bool bluetooth = false;
    // Kobo firmware 4 turns Wi-Fi on before Bluetooth, as Nickel's own
    // Bluetooth switch does. Turning Wi-Fi off leaves Bluetooth on.
    bool bluetoothTurnsOnWifi = false;
};

// The host can change which radios it supports while the reader is open.
struct RadioControls
{
    std::function<RadioCapabilities()> capabilities;
    std::function<bool(bool on)> setWifi;
    std::function<bool(bool on)> setBluetooth;
};
} // namespace kobalt
