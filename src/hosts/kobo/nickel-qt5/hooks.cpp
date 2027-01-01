#include "../common/uninstall_marker.h"
#include "private_functions.h"
#include "bluetooth_veto.h"
#include "hooks.h"
#include "periodic_sync.h"
#include "hosts/kobo/common/nickelfix.h"
#include "hosts/kobo/nickel-fixes/wifi-idle/wifi_idle.h"
#include "hosts/kobo/nickel-fixes/wifi-idle/wifi_idle_log.h"
#include "hosts/kobo/common/native_event_history.h"
#include "hosts/kobo/common/native_tile_cover.h"
#include "touch_rotation.h"
#include "hosts/kobo/common/book_menu.h"
#include "refresh.h"
#include "hosts/kobo/display/page_animation.h"
#include "hosts/kobo/common/native_lifecycle.h"
#include "hosts/kobo/common/standby_input.h"
#include "hosts/kobo/common/standby_diagnostics.h"
#include "hosts/kobo/common/native_authorization.h"
#include "hosts/kobo/common/native_light.h"
#include "hosts/kobo/common/native_dictionary.h"
#include "hosts/kobo/common/native_keyboard.h"
#include "hosts/kobo/common/native_wifi_power.h"
#include <NickelHook.h>
#include <QCryptographicHash>
#include <QFile>

extern "C" void *nh_dlhook(void *, const char *, void *);

namespace kobalt::nickel_qt5 {
void (*nativeShowReader)(void *, const void *, const void *, void *, const void *);
void (*nativeFinishInitialization)(void *);
bool (*nativeHomeKeyFilter)(void *, QObject *, QKeyEvent *);
void (*nativeContinueUsing)(void *), (*nativeUnplugged)(void *);

// Adapters check their exported functions separately. The shared build only
// needs the unexported orientation singleton, matched by its code signature.
bool firmwareSupported()
{
    return nickel_qt5::orientationService();
}
} // namespace kobalt::nickel_qt5

using namespace kobalt::nickel_qt5;

static int initializeReaderHooks()
{
    const int result = initializeReader();
    if (!result && kobalt::nativePowerCategory)
        kobalt::bluetoothCategoryCaller =
                kobalt::resolveStandbyCaller("_ZN16BluetoothManagerD0Ev", bluetoothVetoCaller);
    if (result || kobalt::nickelFixInstalled())
        return result;
    auto *nickel = dlopen("libnickel.so.1.0.0", RTLD_LAZY | RTLD_NOLOAD);
    if (nickel) {
        auto &next = kobalt::nickel::nativeWirelessIdlePredicate;
        next = reinterpret_cast<decltype(kobalt::nickel::nativeWirelessIdlePredicate)>(
                nh_dlhook(nickel, "_ZNK16WirelessWatchdog27shouldAttemptToKillWirelessEv",
                          reinterpret_cast<void *>(kobalt_wireless_idle_predicate)));
#ifndef KOBALT_WIFI_IDLE_FIX_DISABLED
        if (!next && !dlsym(nickel, "_ZNK16WirelessWatchdog27shouldAttemptToKillWirelessEv"))
            kobalt::nickel::installInlineIdle();
#endif
        dlclose(nickel);
    }
    return result;
}

static nh_hook readerHooks[] = {
#ifdef KOBALT_WIFI_IDLE_DIAGNOSTICS
    { .sym = "_ZN15WirelessManager3offEv",
      .sym_new = "kobalt_wifi_idle_off",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nickel::nativeWifiIdleOff),
      .desc = "Observe physical Wi-Fi shutdown in diagnostic comparisons",
      .optional = true },
#endif
    { .sym = "_ZN5Event12setExtraDataE4QMapI7QString8QVariantE",
      .sym_new = "kobalt_event_set_extra_data",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeEventSetExtraData),
      .desc = "Retain recent whole sessions in native page history",
      .optional = true },
    { .sym = "_ZN10PixmapView8setImageERK6QImageRK7QString",
      .sym_new = "kobalt_tile_set_image",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeTileSetImage),
      .desc = "Reuse native tile covers during opening",
      .optional = true },
    { .sym = "_ZN16VolumePixmapView10setContentERK6VolumeRK7QString",
      .sym_new = "kobalt_tile_set_content",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeTileSetContent),
      .desc = "Reuse native tile covers during opening",
      .optional = true },
    { .sym = "_ZN13BookCoverView13onImageLoadedERK7QString",
      .sym_new = "kobalt_tile_image_loaded",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeTileImageLoaded),
      .desc = "Reuse native tile covers during opening",
      .optional = true },
    { .sym = "_ZN16VolumePixmapView16loadDefaultCoverEv",
      .sym_new = "kobalt_tile_default_cover",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeTileDefaultCover),
      .desc = "Reuse native tile covers during opening",
      .optional = true },
    { .sym = "_ZN10VirtualKey11repaintFastEb",
      .sym_new = "kobalt_keyboard_repaint",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeKeyboardRepaint),
      .desc = "Theme Kobalt keyboard key repaints",
      .optional = true },
    { .sym = "read",
      .sym_new = "kobalt_touch_read",
      .lib = "/usr/local/Kobo/generic/libkevdevtouch.so",
      .out = nh_symoutptr(kobalt::nativeTouchRead),
      .desc = "Track touch acquisition and cancel reader standby on late input",
      .optional = true },
    { .sym = "write",
      .sym_new = "kobalt_power_write",
      .lib = "libQt5Core.so.5",
      .out = nh_symoutptr(kobalt::nativePowerWrite),
      .desc = "Count suspend writes and trace power writes in detailed diagnostics",
      .optional = true },
    { .sym = "_ZN17HomePageKeyFilter6filterEP7QObjectP9QKeyEvent",
      .sym_new = "kobalt_home_key_filter",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(nativeHomeKeyFilter),
      .desc = "Save and close Kobalt before Home navigation",
      .optional = true },
    { .sym = "_ZNK21QEvdevTouchScreenData13mapFromDeviceERK6QPoint",
      .sym_new = "kobalt_touch_map_from_device",
      .lib = "/usr/local/Kobo/generic/libkevdevtouch.so",
      .out = nh_symoutptr(kobalt::nickel_qt5::nativeMapFromDevice),
      .desc = "Scope the device touch orientation transform",
      .optional = true },
    { .sym = "_ZNK10QTransform3mapERK6QPoint",
      .sym_new = "kobalt_touch_transform",
      .lib = "/usr/local/Kobo/generic/libkevdevtouch.so",
      .out = nh_symoutptr(kobalt::nickel_qt5::nativeTouchTransform),
      .desc = "Correct Clara touch rotation while Kobalt owns the screen",
      .optional = true },
    { .sym = "_ZN16ActionProxyMixin17setupBookListMenuEP28AbstractNickelMenuControllerRK6VolumeP15NickelTouchMenuRK7QStringS9_RK3Tab",
      .sym_new = "kobalt_book_menu",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeBookMenu),
      .desc = "Track the library book menu",
      .optional = true },
    { .sym = "_ZN22N3PowerWorkflowManager6rebootEv",
      .sym_new = "kobalt_reboot",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeReboot),
      .desc = "Save and release Kobalt before Nickel reboots",
      .optional = false },
    { .sym = "_ZN22N3PowerWorkflowManager8powerOffEb",
      .sym_new = "kobalt_power_off",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativePowerOff),
      .desc = "Save and release Kobalt before Nickel powers off",
      .optional = false },
    { .sym = "_ZN22N3PowerWorkflowManager13hideSleepViewEv",
      .sym_new = "kobalt_hide_sleep_view",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeHideSleepView),
      .desc = "Keep the sleep frame until Kobalt completes authorized resume",
      .optional = false },
    { .sym = "_ZN27SubscriptionWorkflowManager13maybeExitBookERK6Volume",
      .sym_new = "kobalt_authorization_exit_book",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeMaybeExitBook),
      .desc = "Apply Nickel subscription closure to the active Kobalt book",
      .optional = false },
    { .sym = "_ZN13VolumeManager13volumeRemovedERK6Volume",
      .sym_new = "kobalt_authorization_volume_removed",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeVolumeRemoved),
      .desc = "Release Kobalt content when Nickel removes its book",
      .optional = false },
    { .sym = "_ZN19AccountSignOutMixin7signOutEv",
      .sym_new = "kobalt_authorization_sign_out",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeAccountSignOut),
      .desc = "Release Kobalt content before confirmed native sign-out",
      .optional = false },
    { .sym = "_ZN18Nickel3Application20finishInitializationEv",
      .sym_new = "kobalt_finish_initialization",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(nativeFinishInitialization),
      .desc = "Wait for native initialization before creating Kobalt controllers",
      .optional = false },
    { .sym = "_ZN22N3PowerWorkflowManager13showSleepViewEv",
      .sym_new = "kobalt_show_sleep_view",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeShowSleepView),
      .desc = "Keep Kobalt visible until Nickel installs its sleep view",
      .optional = false },
    { .sym = "_ZN12PowerManager13suspendDeviceERK7QString",
      .sym_new = "kobalt_suspend_device",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeSuspendDevice),
      .desc = "Trace native standby calls when diagnostics are enabled",
      .optional = true },
    { .sym = "_ZN12PowerManager22suspendDeviceWithAlarmERK7QString",
      .sym_new = "kobalt_suspend_device_with_alarm",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeSuspendDeviceWithAlarm),
      .desc = "Trace native alarm standby calls when diagnostics are enabled",
      .optional = true },
    { .sym = "_ZN6IOUtil12stringToFileERK7QStringS2_",
      .sym_new = "kobalt_power_string_to_file",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativePowerStringToFile),
      .desc = "Defer reader standby if input arrives during preparation",
      .optional = true },
    { .sym = "_Z12powermanagerv",
      .sym_new = "kobalt_power_category",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativePowerCategory),
      .desc = "Identify standby vetoes without enabling firmware logging",
      .optional = true },
    { .sym = "_ZN12PowerManager10canSuspendEv",
      .sym_new = "kobalt_can_suspend",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeCanSuspend),
      .desc = "Wait for Kobalt work to park before suspension",
      .optional = false },
    { .sym = "_ZN19PlugWorkflowManager18onCancelAndConnectEv",
      .sym_new = "kobalt_usb_workflow",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeUsbWorkflow),
      .desc = "Save Kobalt progress before the USB workflow starts",
      .optional = false },
    { .sym = "_ZN19PlugWorkflowManager14aboutToConnectEv",
      .sym_new = "kobalt_usb_about_to_connect",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeAboutUsbConnect),
      .desc = "Prepare Kobalt for confirmed USB connection",
      .optional = false },
    { .sym = "_ZN11PlugManager16goGoGadgetDeviceEv",
      .sym_new = "kobalt_usb_connect",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeUsbConnect),
      .desc = "Release Kobalt storage before USB connection",
      .optional = false },
    { .sym = "_ZN19PlugWorkflowManager15onContinueUsingEv",
      .sym_new = "kobalt_continue_using",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(nativeContinueUsing),
      .desc = "Track the end of a declined USB connection",
      .optional = false },
    { .sym = "_ZN19PlugWorkflowManager9unpluggedEv",
      .sym_new = "kobalt_unplugged",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(nativeUnplugged),
      .desc = "Track the end of USB connection and processing",
      .optional = false },
    { .sym = "_ZNK21PeriodicSyncScheduler18preconditionsCheckEv",
      .sym_new = "kobalt_periodic_sync_ready",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(nativePeriodicSyncReady),
      .desc = "Defer scheduled sync before the Library holds Wi-Fi off",
      .optional = true },
    { .sym = "_ZN23WirelessWorkflowManager23connectWirelessSilentlyEv",
      .sym_new = "kobalt_connect_wireless_silently",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::nativeConnectWirelessSilently),
      .desc = "Keep Nickel's background connections off for the Wi-Fi power saver and Kobalt Library",
      .optional = true },
#ifndef KOBALT_READER_HARDWARE
    { .sym = "_ZN11ReadingViewC1EP7QWidget",
      .sym_new = "kobalt_dictionary_reading_view",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::dictionaryTestNextReadingView),
      .desc = "Count native reading views during dictionary tests",
      .optional = true },
    { .sym = "_ZN13CustomWebViewC1EP7QWidget",
      .sym_new = "kobalt_dictionary_web_view",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::dictionaryTestNextWebView),
      .desc = "Count native web views during dictionary tests",
      .optional = true },
    { .sym = "ioctl",
      .sym_new = "kobalt_light_test_ioctl",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(kobalt::lightTestIoctl),
      .desc = "Test native brightness against simulated light hardware",
      .optional = true },
#endif
    { .sym = "_ZN13QBackingStore5flushERK7QRegionP7QWindowRK6QPointRK5QListI5QPairI5QRectyEE",
      .sym_new = "kobalt_reader_flush",
      .lib = "libQt5Widgets.so.5",
      .out = nh_symoutptr(kobalt::platform::nativeFlush),
      .desc = "Submit completed Kobalt paints together",
      .optional = true },
    { .sym = "_ZN13QBackingStore5flushERK7QRegionP7QWindowRK6QPointRK5QListI5QPairI5QRectjEE",
      .sym_new = "kobalt_reader_flush32",
      .lib = "libQt5Widgets.so.5",
      .out = nh_symoutptr(kobalt::platform::nativeFlush32),
      .desc = "Submit completed Kobalt paints on older firmware",
      .optional = true },
    { .sym = "_ZN24AbstractReadingViewMixin10showReaderERK6VolumeRK7QVectorI10ContentKeyEP25AbstractLibraryControllerIS0_ERK8Bookmark",
      .sym_new = "kobalt_show_reader",
      .lib = "libnickel.so.1.0.0",
      .out = nh_symoutptr(nativeShowReader),
      .desc = "Open supported publications without creating the native reading view",
      .optional = false },
    { 0 },
};
#ifdef KOBALT_READER_HARDWARE
static nh_info info = { .name = "Kobalt",
                        .desc = "Native CREngine reader",
                        .uninstall_flag = KOBALT_CONFIG_DIR "/uninstall-now",
                        .uninstall_xflag = KOBALT_CONFIG_DIR "/" KOBALT_UNINSTALL_MARKER,
                        .failsafe_delay = 3 };
NickelHook(.init = initializeReaderHooks, .info = &info, .hook = readerHooks,
           .uninstall = uninstallReader);
#else
static nh_info info = { .name = "Kobalt",
                        .desc = "Native CREngine reader experiment",
                        .failsafe_delay = 3 };
NickelHook(.init = initializeReaderHooks, .info = &info, .hook = readerHooks);
#endif
