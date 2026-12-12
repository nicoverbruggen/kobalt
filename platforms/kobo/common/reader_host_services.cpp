#include "app/reader/views/annotation_exporter.h"
#include "clocks.h"
#include <QKeyEvent>
#include "reader_host_services.h"
#include "native_dictionary.h"
#include "native_font_scale.h"
#include "dictionaries/stardict.h"
#include "native_keyboard.h"
#include "native_sync_network.h"
#include "native_lifecycle.h"
#include "native_light.h"
#include "native_progress.h"
#include "native_radios.h"
#include "native_ui.h"
#include "native_wifi_power.h"
#include "platforms/kobo/display/page_animation.h"
#include "window_presentation.h"
#include <QPointer>
#include <QSettings>
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#  include "../nickel-qt5/refresh.h"
#else
#  include "../nickel-qt6/refresh.h"
#endif
#ifndef KOBALT_READER_HARDWARE
#  include <QDateTime>
#  include "support/qt_compat.h"
#  include "support/strings.h"
#endif
#include <dlfcn.h>
#include <utility>

namespace kobalt::nickel {
namespace {
// The Wi-Fi power saver ships in beta 7. Until then Kobo offers neither the
// setting nor its Wi-Fi control, and the saved choice is kept as it is.
constexpr bool wifiPowerSaverReleased = false;

NativeWifiPowerBindings wifiPowerBindings(const std::function<bool()> &nickelSyncing)
{
    const auto wireless = reinterpret_cast<QObject *(*)()>(
            dlsym(RTLD_DEFAULT, "_ZN15WirelessManager14sharedInstanceEv"));
    const auto up = reinterpret_cast<bool (*)(QObject *)>(
            dlsym(RTLD_DEFAULT, "_ZNK15WirelessManager2upEv"));
    const auto workflow = reinterpret_cast<QObject *(*)()>(
            dlsym(RTLD_DEFAULT, "_ZN23WirelessWorkflowManager14sharedInstanceEv"));
    // Nickel's own off path, used by its idle timeout and the Wi-Fi toggle.
    // It honors the developer setting that keeps Wi-Fi on.
    const auto turnOff = reinterpret_cast<void (*)(QObject *)>(
            dlsym(RTLD_DEFAULT, "_ZN23WirelessWorkflowManager11turnWifiOffEv"));
    if (!wireless || !up || !workflow || !turnOff || !nickelSyncing)
        return {};
    NativeWifiPowerBindings result;
    result.wifiOn = [wireless, up] {
        auto *manager = wireless();
        return manager && up(manager);
    };
    result.nickelSyncing = nickelSyncing;
    result.bluetooth = queryNativeBluetoothPower;
    result.turnOff = [workflow, turnOff] {
        if (auto *manager = workflow())
            turnOff(manager);
    };
    return result;
}

const void *currentDevice()
{
    const auto current = reinterpret_cast<const void *(*)()>(
            dlsym(RTLD_DEFAULT, "_ZN6Device16getCurrentDeviceEv"));
    return current ? current() : nullptr;
}

struct DeviceModel
{
    const char *predicate;
    const char *name;
    ReaderBrand brand = ReaderBrand::Kobo;
};

const DeviceModel *deviceModel(const void *device)
{
    if (!device)
        return nullptr;

    // Prefer the specific variants before their shared hardware families.
    static const DeviceModel models[] = {
        { "_ZNK6Device11isSpaKoboBWEv", "Kobo Clara BW" },
        { "_ZNK6Device13isSpaTolinoBWEv", "tolino shine", ReaderBrand::Tolino },
        { "_ZNK6Device17isSpaTolinoColourEv", "tolino shine color", ReaderBrand::Tolino },
        { "_ZNK6Device13isMonzaTolinoEv", "tolino vision color", ReaderBrand::Tolino },
        { "_ZNK6Device9isSpaKoboEv", "Kobo Clara Colour" },
        { "_ZNK6Device11isMonzaKoboEv", "Kobo Libra Colour" },
        { "_ZNK6Device8isCondorEv", "Kobo Elipsa 2E" },
        { "_ZNK6Device11isGoldfinchEv", "Kobo Clara 2E" },
        { "_ZNK6Device4isIoEv", "Kobo Libra 2" },
        { "_ZNK6Device8isCadmusEv", "Kobo Sage" },
        { "_ZNK6Device6isNovaEv", "Kobo Clara HD" },
        { "_ZNK6Device6isLunaEv", "Kobo Nia" },
        { "_ZNK6Device6isSnowEv", "Kobo Aura H2O Edition 2" },
        { "_ZNK6Device6isStarEv", "Kobo Aura Edition 2" },
        { "_ZNK6Device6isPikaEv", "Kobo Touch 2.0" },
    };

    for (const auto &model : models) {
        const auto matches =
                reinterpret_cast<bool (*)(const void *)>(dlsym(RTLD_DEFAULT, model.predicate));
        if (matches && matches(device))
            return &model;
    }
    return nullptr;
}

ReaderBrand deviceBrand(const void *device, const DeviceModel *model)
{
    const auto isTolino =
            reinterpret_cast<bool (*)(const void *)>(dlsym(RTLD_DEFAULT, "_ZNK6Device8isTolinoEv"));
    if (device && isTolino)
        return isTolino(device) ? ReaderBrand::Tolino : ReaderBrand::Kobo;
    return model ? model->brand : ReaderBrand::Other;
}

class Light final : public LightControls
{
public:
    explicit Light(QWidget *anchor) : adapter(new NativeLight(anchor)) { }

    ~Light() override { delete adapter.data(); }

    bool initialize() override { return adapter && adapter->initialize(); }

    bool hasAutomaticBrightness() const override
    {
        return adapter && adapter->hasAutomaticBrightness();
    }

    bool automaticBrightness() const override { return adapter && adapter->automaticBrightness(); }

    bool setAutomaticBrightness(bool enabled) override
    {
        return adapter && adapter->setAutomaticBrightness(enabled);
    }

    bool hasWarmth() const override { return adapter && adapter->hasWarmth(); }

    int warmth() const override { return adapter ? adapter->warmth() : 0; }

    int warmthMinimum() const override { return adapter ? adapter->warmthMinimum() : 0; }

    int warmthMaximum() const override { return adapter ? adapter->warmthMaximum() : 0; }

    int warmthStep() const override { return adapter ? adapter->warmthStep() : 1; }

    bool automaticWarmth() const override { return adapter && adapter->automaticWarmth(); }

    int setWarmth(int value) override { return adapter ? adapter->setWarmth(value) : 0; }

    bool saveWarmth() override { return adapter && adapter->saveWarmth(); }

    bool setAutomaticWarmth(bool enabled) override
    {
        return adapter && adapter->setAutomaticWarmth(enabled);
    }

    bool beginGesture() override { return adapter && adapter->beginGesture(); }

    int setGestureLevel(int percent) override
    {
        return adapter ? adapter->setGestureLevel(percent) : 0;
    }

    void finishGesture(bool save) override
    {
        if (adapter)
            adapter->finishGesture(save);
    }

    int brightness() const override { return adapter ? adapter->brightness() : 0; }

    bool gesturing() const override { return adapter && adapter->gesturing(); }

private:
    // NativeLight is also parented to its anchor. The guarded pointer permits
    // either destruction order without transferring a native handle to the UI.
    QPointer<NativeLight> adapter;
};

class Dictionary final : public DictionaryService
{
public:
    QVector<DictionaryChoice> choices() const override { return adapter.choices(); }

    void setLanguage(const QString &language) override { adapter.setLanguage(language); }

    bool select(const QString &book, const QString &id, QString *error) override
    {
        return adapter.select(book, id, error);
    }

    DictionaryResult lookup(const QString &book, const QString &word) override
    {
        return adapter.lookup(book, word);
    }

private:
    NativeDictionary adapter;
};

class Keyboard final : public KeyboardController
{
public:
    Keyboard(QWidget *parent, QWidget *editor) : adapter(new NativeKeyboard(parent, editor))
    {
        adapter->submitted = [this] {
            const auto callback = submitted;
            if (callback)
                callback();
        };
    }

    ~Keyboard() override
    {
        if (adapter)
            adapter->submitted = {};
        delete adapter.data();
    }

    bool show() override { return adapter && adapter->show(); }

    void hide() override
    {
        if (adapter)
            adapter->hide();
    }

    void place() override
    {
        if (adapter)
            adapter->place();
    }

    void setSubmitText(const QString &text) override
    {
        if (adapter)
            adapter->setSubmitText(text);
    }

private:
    QPointer<NativeKeyboard> adapter;
};

} // namespace

ReaderBrand readerBrand()
{
    const auto *device = currentDevice();
    return deviceBrand(device, deviceModel(device));
}

ReaderHostServices readerHostServices()
{
    ReaderHostServices result;
    result.readerStandbySupported = true;
    result.annotationExporter = [](QWidget *reader) {
        return reader::directoryAnnotationExporter(
                reader, QStringLiteral("/mnt/onboard/Kobalt/Annotations"),
                platform::writeLocalExport, QStringLiteral("/mnt/onboard"));
    };

    result.sleepOverlayDirectories = QStringList{
        QStringLiteral(KOBALT_CONFIG_DIR "/screensaver"),
        QStringLiteral("/mnt/onboard/.adds/screensaver"),
    };
    result.sleepWallpaperDirectories =
            QStringList{ QStringLiteral(KOBALT_CONFIG_DIR "/wallpapers") };
    result.nativeSleepPreview = nativeSleepPreview;
    const auto *device = currentDevice();
    const auto *model = deviceModel(device);
    result.deviceName = model ? QString::fromLatin1(model->name) : QStringLiteral("Kobo");
    result.brand = deviceBrand(device, model);
    // Tolino can cache the first reading page as the full-size book cover.
    result.preferEmbeddedSleepCover = result.brand == ReaderBrand::Tolino;
    result.colorDisplay = [] { return pageAnimationPanel() == AnimationPanel::Color; };
    result.downloadableDictionaries = false;
    result.browserAvailable = nativeReaderBrowserAvailable;
    result.openBrowser = nativeReaderOpenBrowser;
    result.clock = nativeReaderClock;
    // Nickel suspends the device between interactions. Count KOSync's
    // intervals in real time, including that standby, as the reading
    // duration does.
    result.monotonicMilliseconds = nickel::bootTimeClock();
    result.battery = [] {
        const auto status = nativeReaderBattery();
        return BatteryStatus{ status.percent, status.charging, status.fullyCharged };
    };
    result.observeBattery = observeNativeBattery;
    result.observeBluetooth = observeNativeBluetooth;
    result.observeWifi = observeNativeWifi;
    result.remoteKeyActivity = reportNativeBluetoothActivity;
    result.pageButtons = nativeReaderHasPageButtons;
    result.buttonControls = [] {
        if (!nativeReaderHasPageButtons())
            return pageButtons::Buttons{};
        return pageButtons::paging();
    };
    result.reverseLandscapeButtons = nativeReaderReverseLandscapeButtons;
    result.pageButtonDirection = nativePageButtonDirection;
    result.pageButtonsRotated = nativePageButtonsRotated;
    result.fontFamilies = nativeReaderFontFamilies;
    result.uiFont = nativeReaderUiFont;
    // Large Print Mode. A book opened from Nickel gets it from the
    // coordinator; the Library and its books read it here.
    result.textScale = nativeFontScale;
    result.suspended = NativeLifecycle::suspended;
    result.lightAvailable = NativeLight::available;
    result.animationSupport = pageAnimationSupport;
    if (platform::nativeFlush
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        || platform::nativeFlush32
#endif
    ) {
        result.screenRefreshSupported = [] { return true; };
        result.strongPageTurnRefreshSupported = strongPageTurnRefreshSupported;
    }
    result.cancelAnimation = cancelPageAnimation;
    result.light = [](QWidget *anchor) { return std::make_unique<Light>(anchor); };
    result.dictionary = [] {
        return std::make_unique<FolderDictionaries>(
                QStringLiteral(KOBALT_CONFIG_DIR "/dictionaries"), std::make_unique<Dictionary>());
    };
    result.keyboard = [](QWidget *parent, QWidget *editor) {
        return std::make_unique<Keyboard>(parent, editor);
    };
    result.syncNetwork = [] { return std::make_unique<NativeSyncNetwork>(); };
    result.kosyncSleepWake = result.kosyncWifiControl = true;
    // The hook is optional. Without it Nickel's background requests pass.
    if (wifiPowerSaverReleased && nativeConnectWirelessSilently)
        result.holdWifiOff = holdNativeWifiOff;
    result.nickelSyncing = NativeProgress::syncQuery();
    if (auto radios = nativeRadios(result.nickelSyncing); radios.capabilities.wifi) {
        result.radios = [capabilities = radios.capabilities] { return capabilities; };
        result.setWifi = std::move(radios.setWifi);
        result.setBluetooth = std::move(radios.setBluetooth);
    }
    if (const auto bindings = wifiPowerBindings(result.nickelSyncing);
        wifiPowerSaverReleased && bindings.valid())
        result.turnOffWifi = [bindings](QObject *context, const char *reason,
                                        std::function<void(bool)> done) {
            saveNativeWifiPower(context, bindings, reason, std::move(done));
        };
    result.presentation = [](QWidget *reader) {
        return makeWindowPresentation(reader, nativeReaderSleepScreenAvailable());
    };
#ifndef KOBALT_READER_HARDWARE
    result.development.continuousStateReports = true;
    result.development.detailedStateReports = true;
    result.development.progressDescription = strings::get(
            "reader.simulate_nickel_progress_these_controls_change_only_the_synthetic");
    result.development.progressAvailable = [](const QString &identity) {
        return identity == QStringLiteral("file:///mnt/onboard/progress-integration.kepub.epub");
    };
    result.development.simulateProgress = [](ProgressSimulation kind,
                                             const ReadingProgress &current) {
        QJsonObject command =
                qt::object({ { "book", current.book }, { "action", "fail-next-save" } });
        if (kind != ProgressSimulation::SaveFailure) {
            const bool duplicate = kind == ProgressSimulation::Duplicate;
            const bool stale = kind == ProgressSimulation::OlderPosition;
            const QString next = current.location.startsWith("OEBPS/c2.xhtml")
                    ? "OEBPS/c3.xhtml#kobo.9.1:9"
                    : "OEBPS/c2.xhtml#kobo.8.1:7";
            const qint64 stamp = duplicate ? current.modified
                    : stale
                    ? current.modified - 1000
                    : qMax(current.modified, QDateTime::currentMSecsSinceEpoch() / 1000 * 1000)
                            + 1000;
            command["action"] = QStringLiteral("persist");
            command["location"] = duplicate ? current.location : next;
            command["modified"] = QString::number(stamp);
            command["status"] = kind == ProgressSimulation::Finished ? 2
                    : duplicate                                      ? current.status
                                                                     : 1;
        }
        return NativeProgress::testAction(command).value("ok").toBool();
    };
#endif
    return result;
}
} // namespace kobalt::nickel

namespace kobalt {
namespace {
int invertedPageButtons = -1;
} // namespace

bool nativeInvertedPageButtons()
{
    if (invertedPageButtons < 0) {
        QSettings settings("/mnt/onboard/.kobo/Kobo/Kobo eReader.conf", QSettings::IniFormat);
        invertedPageButtons =
                settings.value("Reading/invertPageTurnButtons", false).toBool() ? 1 : 0;
    }
    return invertedPageButtons == 1;
}

void forgetNativeInvertedPageButtons()
{
    invertedPageButtons = -1;
}
} // namespace kobalt
