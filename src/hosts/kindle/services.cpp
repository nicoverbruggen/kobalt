#include "services.h"
#include "device.h"
#include "network.h"
#include "dictionary.h"
#include "dictionaries/stardict.h"
#include "ui/style/fonts.h"
#include "ui/controls/keyboard.h"
#include "support/strings.h"
#include <QKeyEvent>
#include <QDir>
#include <QGuiApplication>
#include <QApplication>
#include <QWindow>
#include <QScreen>
#include <QTime>
#include <QWidget>

namespace kobalt::kindle {
namespace {
bool hasPageButtons()
{
    return qApp && qApp->property("kobalt.pageButtons").toBool();
}

class Presentation final : public WindowPresentation
{
public:
    explicit Presentation(std::shared_ptr<Device> device) : device(std::move(device)) { }

    // The host window owns page keys. Show the reader inside its canvas on wake.
    void showReader(QWidget *reader, bool) override { reader->show(); }

    void pauseBackground(bool) override { }

    void resumeBackground() override { }

    void resumeAndRepaintBackground() override { }

    bool supportsSleepScreen() const override { return true; }

    bool presentSleepScreen(QImage frame, Qt::ScreenOrientation orientation, bool = false) override
    {
        sleepRotation = QGuiApplication::primaryScreen()->angleBetween(Qt::PortraitOrientation,
                                                                       orientation);
        return updateSleepScreen(std::move(frame), {});
    }

    bool updateSleepScreen(QImage frame, const QRect &) override
    {
        if (frame.isNull())
            return false;
        if (sleepRotation)
            frame = frame.transformed(QTransform().rotate(sleepRotation));
        device->setSleepFrame(std::move(frame));
        return true;
    }

    void clearSleepScreen() override { device->setSleepFrame({}); }

    void acceptHandoff(QDialog &, const std::function<void()> &accept) override { accept(); }

private:
    std::shared_ptr<Device> device;
    int sleepRotation = 0;
};
} // namespace

int pageButtonDirection(int key)
{
    switch (key) {
    case Qt::Key_F23:
    case Qt::Key_F24:
        if (!hasPageButtons())
            return 0;
        return key == Qt::Key_F23 ? 1 : -1;
    case Qt::Key_VolumeDown:
    case Qt::Key_PageDown:
        return 1;
    case Qt::Key_VolumeUp:
    case Qt::Key_PageUp:
        return -1;
    default:
        return 0;
    }
}

QString userDictionaries(const QString &config)
{
    return QDir::cleanPath(QDir(config).absoluteFilePath("../dictionaries"));
}

ReaderHostServices readerServices(std::shared_ptr<Device> device, const QString &config)
{
    ReaderHostServices result;
    result.hardware.deviceName = QStringLiteral("Kindle");
    result.lifecycle.showStockSleepScreen = false;
    result.display.colorDisplay = [] {
        const auto profile = qgetenv("KOBALT_KINDLE_DISPLAY_PROFILE");
        return profile == "colorsoft300" || profile == "scribecolor300";
    };
    result.integrations.browserAvailable = [] { return false; };
    result.integrations.openBrowser = [](const QUrl &url, QWidget *, BrowserMode) {
        Q_UNUSED(url);
        return false;
    };
    result.lifecycle.clock = [] { return QTime::currentTime().toString("HH:mm"); };
    result.hardware.battery = [device] { return device->state().battery; };
    result.hardware.observeBattery = [device](QObject *context, std::function<void()> changed) {
        QObject::connect(device.get(), &Device::batteryChanged, context, std::move(changed));
    };
    result.hardware.observeWifi = [device](QObject *context,
                                           std::function<void(WifiStatus)> changed) {
        changed(device->state().wifi);
        QObject::connect(device.get(), &Device::wifiChanged, context,
                         [device, changed] { changed(device->state().wifi); });
    };
    // The Kindle reports only a connected device, so Bluetooth counts as on
    // while one is connected.
    result.hardware.observeBluetooth = [device](QObject *context,
                                                std::function<void(BluetoothStatus)> changed) {
        const auto status = [device] {
            const bool connected = device->state().bluetoothConnected;
            return BluetoothStatus{ connected, connected };
        };
        changed(status());
        QObject::connect(device.get(), &Device::bluetoothChanged, context,
                         [status, changed] { changed(status()); });
    };
    result.hardware.pageButtons = hasPageButtons;
    result.hardware.buttonControls = [] {
        return hasPageButtons() ? pageButtons::paging() : pageButtons::Buttons{};
    };
    result.hardware.reverseLandscapeButtons = [] { return false; };
    result.hardware.pageButtonDirection = [](QKeyEvent *event) {
        return pageButtonDirection(event->key());
    };
    result.display.fontFamilies = [] { return QStringList{}; };
    result.display.uiFont = [] { return ui::interfaceFont(); };
    result.lifecycle.suspended = [device] { return device->state().sleeping; };
    result.hardware.lightAvailable = [device] { return device->state().hasLight(); };
    result.display.rotatesReaderCanvas = true;
    result.lifecycle.readerStandbySupported = true;
    result.integrations.kosyncSleepWake = true;
    result.integrations.kosyncWifiControl = true;
    auto networks = networkFactories(deviceCommands());
    result.integrations.syncNetwork = std::move(networks.sync);
    result.integrations.dictionaryWifiFallback = std::move(networks.dictionary);
    result.display.screenRefreshSupported = [] { return true; };
    result.integrations.downloadableDictionaries = true;
    result.display.animationSupport = [] {
        return qApp && qApp->property("kobalt.swipeAvailable").toBool()
                ? PageAnimationSupport::Supported
                : PageAnimationSupport::Unavailable;
    };
    result.display.cancelAnimation = [] {
        for (auto *surface : QApplication::topLevelWidgets()) {
            if (surface->objectName() == QStringLiteral("kindleWindow")
                && surface->windowHandle()) {
                auto *window = surface->windowHandle();
                window->setProperty("kobalt.pageTurnDirection", 0);
                window->setProperty("kobalt.cancelAnimation",
                                    !window->property("kobalt.cancelAnimation").toBool());
            }
        }
    };
    result.hardware.light = [device](QWidget *) { return makeLight(device); };
    result.integrations.dictionary = [path = userDictionaries(config)] {
        auto native = installedDictionaries(QStringLiteral("/mnt/us/documents/dictionaries"),
                                            qEnvironmentVariable("KOBALT_KINDLE_HOME")
                                                    + "/data/kindle-dictionaries",
                                            qgetenv("KOBALT_KINDLE_DICTIONARY_DEFAULTS"));
        return std::make_unique<FolderDictionaries>(path, std::move(native));
    };
    result.integrations.keyboard = ui::makeWidgetKeyboard;
    result.display.presentation = [device](QWidget *) {
        return std::make_unique<Presentation>(device);
    };
    return result;
}
} // namespace kobalt::kindle
