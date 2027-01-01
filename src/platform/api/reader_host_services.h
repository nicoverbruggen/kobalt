#pragma once
#include "reader_update.h"
#include "battery_usage.h"
#include "page_animation_support.h"
#include "reader_panel_events.h"
#include "reader_brand.h"
#include "annotation_export.h"
#include "model/native_progress.h"
#include "model/sleep_settings.h"
#include "page_buttons.h"
#include "radio_controls.h"
#include "dictionary_service.h"
#include "keyboard_controller.h"
#include "sync_network.h"
#include "light_controls.h"
#include "safe_area.h"
#include "window_presentation.h"
#include <QDateTime>
#include <QFont>
#include <QJsonObject>
#include <QSize>
#include <QStringList>
#include <QUrl>
#include <functional>
#include <memory>
class QKeyEvent;
class QNetworkAccessManager;
class QLineEdit;
class QWidget;
class QObject;

namespace kobalt {
namespace reader {
struct PreparedControls;
}

enum class BrowserMode { Modal, FullScreen };

struct BatteryStatus
{
    int percent = -1;
    bool charging = false;
    bool fullyCharged = false;
};

// Desktop builds can pretend to be one of these hosts.
enum class SimulatedRadios { None, Kobo4, Kobo4WithoutBluetooth, Kobo6 };

// A notice in the reader's usual notice card. `name` is the card's object
// name; its message and button add `Message` and `Confirm`.
struct ReaderNotice
{
    QString title, message, name;
    // With `accepted`, the notice has a second button with this label. It
    // closes the notice and then calls `accepted`.
    QString action = {};
    std::function<void()> accepted = {};
};

enum class ProgressSimulation { NewPosition, Duplicate, OlderPosition, Finished, SaveFailure };

// Optional host development facilities. Omitted callbacks leave progress
// simulation disabled; report flags do not affect lifecycle checkpoints.
struct ReaderDevelopment
{
#ifdef KOBALT_SCENARIO_PLAYER
    // The host can reset the override while a reader is open. It never changes preferences.
    struct SleepOverride
    {
        bool active = false;
        sleep::Mode mode = sleep::Mode::Stock;
    };

    std::shared_ptr<const SleepOverride> sleepOverride;

    const sleep::Mode *sleepMode() const
    {
        return sleepOverride && sleepOverride->active ? &sleepOverride->mode : nullptr;
    }
#endif
    bool continuousStateReports = false, detailedStateReports = false;
    std::function<BatteryReport()> batteryReport;
    // Reply on the GUI thread. Sleep and USB can discard the request.
    BatteryHistoryReader batteryHistory;
    // Available on compatible BOOX hosts. Called after confirmation and saving pending changes.
    std::function<void()> applyBooxRefresh;
    QString progressDescription;
    std::function<bool(const QString &identity)> progressAvailable;
    std::function<bool(ProgressSimulation, const ReadingProgress &)> simulateProgress;
    // Optional radio simulation for the Debug tab. All four are supplied
    // together. Slow changes keep each switch busy for longer.
    std::function<SimulatedRadios()> simulatedRadios;
    std::function<void(SimulatedRadios)> simulateRadios;
    std::function<bool()> slowRadioChanges;
    std::function<void(bool)> setSlowRadioChanges;
};

struct ReaderDisplay
{
    std::shared_ptr<reader::PreparedControls> preparedControls;
    // Application hosts return to their Library; Kobo uses the default exit label.
    QString backButtonLabel;
    // Desktop-only presentation preferences; fixtures retain device chrome.
    bool desktopUi = false;
    // Narrow phone form factor, resolved from native bounds and reader density.
    bool phoneLayout = false;
    // Optional: the cutout, system-bar and corner bands of a reader of this
    // size. The reader asks again on resize or refreshHostPresentation().
    std::function<SafeArea(QSize)> safeArea;
    // Missing capability means monochrome; independent of theme and animation preferences.
    std::function<bool()> colorDisplay;
    bool colorSchemes = false;
    // Optional host capability. Covers the native interface as well as the reader.
    std::function<void(bool)> setSystemGrayscale;
    // Optional desktop query. Device previews retain simulated status chrome.
    std::function<bool()> devicePreview;
    bool systemRotation = false;
    // The host rotates the book inside a fixed portrait surface.
    bool rotatesReaderCanvas = false;
    std::function<QStringList()> fontFamilies;
    std::function<QFont()> uiFont;
    std::function<PageAnimationSupport()> animationSupport;
    std::function<bool()> screenRefreshSupported, strongPageTurnRefreshSupported;
    // Minutes to keep the reading page awake. Zero restores the system timeout.
    std::function<void(int)> setReadingTimeout;

    bool canScheduleScreenRefresh() const
    {
        return screenRefreshSupported && screenRefreshSupported();
    }

    bool canUseStrongPageTurnRefresh() const
    {
        return strongPageTurnRefreshSupported && strongPageTurnRefreshSupported();
    }

    // The reader paints page turns on hosts with software animation.
    bool softwarePageAnimations = false;
    std::function<bool()> einkRefreshPreview;
    // Optional: the platform's text size setting, where 1 is standard. The
    // reader applies it when a book opens and the Library when it is shown.
    // On Kobo it is Nickel's Large Print scale, which the coordinator also
    // applies to books opened from Nickel.
    std::function<qreal()> textScale;
    std::function<void()> cancelAnimation;
    PresentationFactory presentation;

    // Optional: the widget that the host shows the reader in. The reader is
    // then built as its child, and never changes its parent. A reader that
    // moves into another parent after it is built has every widget's style
    // sheets worked out again. Without it, the reader is a window of its own.
    QWidget *parent = nullptr;
    // The window flags of a reader without a parent. They are set as it is
    // built: changing them later works out every widget's style sheets again.
    Qt::WindowFlags windowFlags = Qt::Window | Qt::FramelessWindowHint;
    ReaderPanelEvents panelEvents;
};

struct ReaderHardware
{
    // Human-readable model used for the default sync device name.
    QString deviceName;
    ReaderBrand brand = ReaderBrand::Other;
    // A secondary pointer click can open annotation mode on desktop hosts.
    bool rightClickAnnotations = false;
    std::function<BatteryStatus()> battery;
    // Read-only hosts without radio notifications can sample the status strip
    // on the same occasions as the battery, without a separate polling timer.
    std::function<MenuRadioStatus()> menuRadios;
    // Optional native notifications. The subscription ends with context.
    std::function<void(QObject *context, std::function<void()> changed)> observeBattery;
    // Optional on unsupported hosts. The host owns the subscription under
    // context and reports cached state without blocking the reader thread.
    std::function<void(QObject *context, std::function<void(BluetoothStatus)> changed)>
            observeBluetooth;
    std::function<void(QObject *context, std::function<void(WifiStatus)> changed)> observeWifi;
    // Optional: switches for the Connections sheet. `radios` is asked again
    // each time Settings opens. A switch returns false when it does not start
    // a change, for example while Nickel syncs. Otherwise observeWifi and
    // observeBluetooth report when the change has happened.
    std::function<RadioCapabilities()> radios;
    std::function<bool(bool on)> setWifi;
    std::function<bool(bool on)> setBluetooth;

    RadioControls radioControls() const
    {
        RadioControls controls;
        controls.capabilities = radios;
        controls.setWifi = setWifi;
        controls.setBluetooth = setBluetooth;
        return controls;
    }

    // Report consumed key activity to the host. The host identifies remote
    // input and retains its own radio inactivity policy.
    std::function<void(QObject *context, QKeyEvent *event)> remoteKeyActivity;
    // Optional physical controls. Empty means there are no mappable buttons.
    std::function<pageButtons::Buttons()> buttonControls;
    // Optional. True when the current rotation puts the physically lower
    // page button on top. Saved button actions follow the held position.
    std::function<bool()> pageButtonsRotated;
    std::function<bool()> pageButtons, reverseLandscapeButtons;
    std::function<int(QKeyEvent *)> pageButtonDirection;
    std::function<bool()> lightAvailable;
    std::function<std::unique_ptr<LightControls>(QWidget *)> light;
    // At sleep only. The host leaves Wi-Fi alone unless it is still asleep,
    // Wi-Fi is on, Bluetooth is known to be off and the host's own sync is idle, then
    // calls done with whether it turned Wi-Fi off. Deleting the context drops
    // the request.
    std::function<void(QObject *context, std::function<void(bool)> done)> turnOffWifi;
    // Optional: the host can skip its automatic reconnect after wake when
    // the current or returning reader agrees. Call `holding` on the GUI thread. Other
    // connection requests pass through. Deleting the owner ends the hold.
    std::function<void(QObject *owner, std::function<bool()> holding)> holdWifiOff;
};

struct ReaderLifecycle
{
    std::function<void(bool visible, bool pageVisible)> readerVisible;
    std::function<void(const QString &, bool)> sleepPrivacyChanged;
    // The host asks flushBeforeStandby before suspending an active reader,
    // or previews a device that does.
    bool readerStandbySupported = false;
    // Optional host-resolved high-resolution cover. The reader decodes it on
    // its worker and falls back to the publication cover if it is unusable.
    QString coverImagePath;
    bool preferEmbeddedSleepCover = false;
    // Optional host paths for user-supplied sleep PNGs.
    QStringList sleepOverlayDirectories;
    // Optional host paths for user-supplied sleep wallpapers.
    QStringList sleepWallpaperDirectories;
    bool showStockSleepScreen = true;
    // Optional live native preferences for the stock sleep-screen preview.
    std::function<sleep::NativePreview()> nativeSleepPreview;
    std::function<QString()> clock;
    // Optional monotonic milliseconds for interval checks; tests replace it.
    // Kobo supplies a clock that includes suspended time, so the intervals
    // count real time while Nickel keeps the device in standby. -1 means the
    // clock failed.
    std::function<qint64()> monotonicMilliseconds;
    // Optional monotonic milliseconds at which page-turn input arrives, for the
    // filter that drops duplicate turns. Tests replace it to move past the
    // filter window without waiting. Hosts leave it empty: the reader then
    // uses its own monotonic timer.
    std::function<qint64()> inputMilliseconds;
    // Optional local wall clock for the minute tick, displayed time and the
    // dates of new bookmarks and annotations. Tests replace it to advance
    // through minute, date and time zone changes, and screenshots fix it.
    std::function<QDateTime()> localDateTime;
    // Optional UTC milliseconds that decide today's date in Activity; tests
    // replace it so captures keep their dates.
    std::function<qint64()> activityMilliseconds;
    std::function<bool()> suspended;
    // Forget a pending destination such as Home when the reader stays open.
    std::function<void()> exitCancelled;
    // Publish after a background checkpoint or a final close. Acknowledge the
    // committed native row on the profile writer, even if the window is gone.
    using Acknowledge = std::function<void(const ReadingProgress &)>;
    std::function<void(int page, int pages, bool finished, const QString &position, Acknowledge)>
            publishProgress;
    // Optional notice the reader shows once its first page has painted, for
    // example after profile preparation reset unusable saved data.
    ReaderNotice startupNotice;
    // A trial build must finish acceptance before running its first update check.
    std::function<void(std::function<void()> accepted)> firstPagePainted;
};

struct ReaderIntegrations
{
    // Empty means export is unsupported. The host owns destination policy and IO.
    AnnotationExporterFactory annotationExporter;
    bool showNativeReaderOptions = true;
    bool downloadableDictionaries = true;
    // Optional host reader-selection preference. Both callbacks are supplied
    // together; a successful write affects future book openings.
    std::function<bool()> automaticBookOpening;
    std::function<void(bool, std::function<void(bool)>)> setAutomaticBookOpening;
    // Optional Library entry and reader Back destination. Read the current
    // applied choice without I/O, independently of how the book was opened.
    // Both callbacks are supplied together. The setter saves in the background
    // and reports the result on the main thread.
    std::function<bool()> showKobaltLibrary;
    std::function<void(bool, std::function<void(bool)>)> setShowKobaltLibrary;
    std::function<std::unique_ptr<DictionaryService>()> dictionary;
    KeyboardFactory keyboard;
    // Optional on hosts whose operating system already supplies connectivity.
    std::function<bool()> nickelSyncing;
    SyncNetworkFactory syncNetwork;
    // Try the regular download route (including USB), then offer Wi-Fi after a connection failure.
    SyncNetworkFactory dictionaryWifiFallback;
    // After a successful pause checkpoint, return true if the host accepted the job.
    // A rejection lets a later checkpoint in the same pause try again.
    std::function<bool(const QJsonObject &)> deferKosync;
    // Optional HTTP access for KOSync requests; tests replace it. Hosts leave
    // it empty, and the KOSync client then uses its own.
    std::function<std::unique_ptr<QNetworkAccessManager>()> kosyncHttp;
    // Automatic KOsync moments the host supports: a device sleep and wake
    // lifecycle, and a sync while reading that may turn on Wi-Fi.
    bool kosyncSleepWake = false, kosyncWifiControl = false;
    std::function<bool()> browserAvailable;
    std::function<bool(const QUrl &, QWidget *, BrowserMode)> openBrowser;
    QStringList providerIds;
    CheckForUpdate checkForUpdate;
    bool otaTrial = false;
    std::function<bool()> updateWifiConnected;
};

// The host builds these services and moves them into one reader window.
// Queries stay live across sleep and capability changes. Factories return
// independently owned controllers. complete() checks the required callbacks.
struct ReaderHostServices
{
    ReaderDisplay display;
    ReaderHardware hardware;
    ReaderLifecycle lifecycle;
    ReaderIntegrations integrations;
    ReaderDevelopment diagnostics;

    bool complete() const
    {
        return bool(integrations.automaticBookOpening) == bool(integrations.setAutomaticBookOpening)
                && bool(integrations.showKobaltLibrary) == bool(integrations.setShowKobaltLibrary)
                && lifecycle.clock && hardware.battery && hardware.pageButtons
                && hardware.reverseLandscapeButtons && hardware.pageButtonDirection
                && display.fontFamilies && display.uiFont && lifecycle.suspended
                && hardware.lightAvailable && display.animationSupport && display.cancelAnimation
                && hardware.light && integrations.dictionary && integrations.keyboard
                && display.presentation && integrations.browserAvailable
                && integrations.openBrowser;
    }
};
} // namespace kobalt
