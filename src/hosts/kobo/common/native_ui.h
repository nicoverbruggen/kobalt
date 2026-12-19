#pragma once
#include "native_symbol.h"
#include <QTime>
#include <QVariantMap>
#include <QString>
#include <QStringList>
#include <functional>

class QUrl;
class QFont;
class QWidget;
class QKeyEvent;
class QObject;
class QJsonObject;

namespace kobalt {
namespace nickel {
// The volume Nickel selects for its power view from its in-memory library.
QVariantMap nativePowerBook();
} // namespace nickel
enum class BrowserMode;
// Firmware 5.18 owns these widgets and preferences. A firmware 4 adapter can
// replace this implementation without changing the reader's control layouts.
bool nativeReaderBrowserAvailable();
bool nativeReaderOpenBrowser(const QUrl &url, QWidget *reader, BrowserMode mode);
QString nativeReaderClock();
QString nativeReaderTime(QTime time);
// GUI thread only, after firmwareSupported() accepts Nickel. No native widgets are created.
QStringList nativeReaderFontFamilies();

struct NativeBatteryStatus
{
    int percent = -1;
    bool charging = false;
    bool fullyCharged = false;
};

// Nickel resolves both caches for the same volume, excluding its generic covers.
enum class NativeCoverSize { Sleep, Grid };
// The volume is borrowed only for this GUI-thread call.
QString nativeReaderCoverPath(const void *volume, NativeCoverSize size = NativeCoverSize::Sleep);
bool nativeReaderSleepScreenAvailable();
// GUI thread only, after firmwareSupported() accepts Nickel.
NativeBatteryStatus nativeReaderBattery();
void observeNativeBattery(QObject *context, std::function<void()> changed);
// Observe power state and connected devices without synchronous native
// D-Bus getters.
struct BluetoothStatus;
void observeNativeBluetooth(QObject *context, std::function<void(BluetoothStatus)> changed);
// Start the power-only observer or invalidate its snapshot after wake.
void refreshNativeBluetoothPower(QObject *context);
enum class BluetoothPower;
BluetoothPower observedBluetoothPower(QObject *context);
// Asks the Bluetooth stack once whether the adapter is powered. The answer
// arrives on the GUI thread. No Bluetooth stack on the bus counts as off.
void queryNativeBluetoothPower(QObject *context, std::function<void(BluetoothPower)> answer);
struct WifiStatus;
void observeNativeWifi(QObject *context, std::function<void(WifiStatus)> changed);
// Cover Home as well as an open book. The snapshot only reads cached signal values.
std::function<void(QJsonObject &)> observeWifiDiagnostics(QObject *context);
// Report accepted remote page keys; retain Nickel's idle timeout for other input.
void reportNativeBluetoothActivity(QObject *context, QKeyEvent *event);
bool nativeReaderHasPageButtons();
bool nativeReaderReverseLandscapeButtons();

// In Landscape, these panels put the portrait bottom bezel on the left.
inline bool nativeLandscapeBezelOnLeft()
{
    static const auto current = symbol<const void *(*)()>("_ZN6Device16getCurrentDeviceEv");
    static const auto colour = symbol<bool (*)(const void *)>("_ZNK6Device9isSpaKoboEv");
    static const auto bw = symbol<bool (*)(const void *)>("_ZNK6Device11isSpaKoboBWEv");
    const auto *device = current ? current() : nullptr;
    return device && ((colour && colour(device)) || (bw && bw(device)));
}

int nativePageButtonDirection(QKeyEvent *event);
// True when the current rotation puts the physically lower page button on top.
bool nativePageButtonsRotated();
// Nickel's Reading setting that swaps the page buttons. It is read from
// Nickel's settings file once and kept, so a page-button press does no file
// IO. Nickel's settings cannot change while a book is open in Kobalt; a new
// book, and anything that changes the setting itself, forgets the kept value.
bool nativeInvertedPageButtons();
void forgetNativeInvertedPageButtons();
// GUI thread only. Use the firmware font alias used by native navigation and clock controls.
QFont nativeReaderUiFont();
} // namespace kobalt
