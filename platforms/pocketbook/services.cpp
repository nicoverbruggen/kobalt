#include "network.h"
#include "services.h"
#include "associations.h"
#include "storage/record_writer.h"
#include "support/qt_compat.h"
#include "app/reader/views/annotation_exporter.h"
#include "dictionaries/stardict.h"
#include "ui/controls/keyboard.h"
#include "ui/style/fonts.h"
#include <QDir>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QScreen>
#include <QTime>
#include "frontlight.h"
#include <inkview.h>

namespace kobalt::pocketbook {
namespace {
class Presentation final : public WindowPresentation
{
public:
    bool supportsSleepScreen() const override { return true; }

    void showReader(QWidget *reader, bool) override { reader->show(); }

    void pauseBackground(bool) override { }

    void resumeBackground() override { }

    void resumeAndRepaintBackground() override { }

    void acceptHandoff(QDialog &, const std::function<void()> &accept) override { accept(); }
};

} // namespace

namespace {
enum class PageKeys { Unknown, None, Side, Bottom };

PageKeys pageKeys()
{
    static const auto layout = [] {
        QByteArray model = QByteArray(GetDeviceModel()).simplified().toUpper();
        if (model.endsWith(')'))
            model = model.mid(model.lastIndexOf('(') + 1).chopped(1);
        if (model.startsWith("POCKETBOOK "))
            model.remove(0, 11);
        if (model.startsWith("PB"))
            model.remove(0, 2);
        if (model == "619")
            return PageKeys::None;
        if (model == "700" || model == "700K3" || model == "710")
            return PageKeys::Side;
        if (model == "629" || model == "634" || model == "634K3" || model == "743G"
            || model == "743K3")
            return PageKeys::Bottom;
        return PageKeys::Unknown;
    }();
    return layout;
}
} // namespace

int physicalPageKey(int direction)
{
    return (direction > 0) == (pageKeys() == PageKeys::Side) ? Qt::Key_F23 : Qt::Key_F24;
}

QString userDictionaries(const QString &profile)
{
    return QDir::cleanPath(QDir(profile).absoluteFilePath("../dictionaries"));
}

ReaderHostServices services(const QString &profile)
{
    ReaderHostServices host;
    host.deviceName = QString::fromUtf8(GetDeviceModel());
    host.brand = ReaderBrand::PocketBook;
    const QString record =
            QStringLiteral("/mnt/ext1/applications/kobalt/installation/associations.json");
    const QString extensions = QStringLiteral("/mnt/ext1/system/config/extensions.cfg");
    host.showNativeReaderOptions = QFileInfo::exists(record);
    if (host.showNativeReaderOptions) {
        auto current = std::make_shared<bool>(defaultForEpub(extensions));
        host.automaticBookOpening = [current] { return *current; };
        host.setAutomaticBookOpening = [current, extensions,
                                        record](bool enabled, std::function<void(bool)> done) {
            static storage::RecordWriter writer(storage::RecordWriter::Delivery::All);
            writer.post([extensions, record,
                         enabled] { return setDefaultForEpub(extensions, record, enabled); },
                        [current, enabled, done = std::move(done)](bool saved) {
                            qt::invoke(
                                    qApp,
                                    [current, enabled, saved, done] {
                                        if (saved)
                                            *current = enabled;
                                        done(saved);
                                    },
                                    Qt::QueuedConnection);
                        });
        };
    }
    host.sleepOverlayDirectories = { QDir(profile).absoluteFilePath("../../screensaver") };
    host.sleepWallpaperDirectories = { QDir(profile).absoluteFilePath("../../wallpapers") };
    host.syncNetwork = network;
    host.kosyncSleepWake = true;
    host.kosyncWifiControl = true;
    host.colorDisplay = [] { return qApp->property("kobalt.colorDisplay").toBool(); };
    host.colorSchemes = host.colorDisplay();
    host.clock = [] { return QTime::currentTime().toString("HH:mm"); };
    host.battery = [] { return BatteryStatus{ GetBatteryPower(), IsCharging() > 0 }; };
    host.pageButtons = [] { return pageKeys() != PageKeys::None; };
    host.buttonControls = []() -> pageButtons::Buttons {
        switch (pageKeys()) {
        case PageKeys::Side:
            return { { "page_upper", "buttons.upper_page", Qt::Key_F23, 1 },
                     { "page_lower", "buttons.lower_page", Qt::Key_F24, -1 } };
        case PageKeys::Bottom:
            return { { "page_left", "buttons.left_page", Qt::Key_F23, -1 },
                     { "page_right", "buttons.right_page", Qt::Key_F24, 1 } };
        default:
            return {};
        }
    };
    host.reverseLandscapeButtons = [] { return false; };
    host.pageButtonsRotated = [] {
        const auto *screen = QGuiApplication::primaryScreen();
        const int angle = screen->angleBetween(Qt::PortraitOrientation, screen->orientation());
        // When turned sideways, the upper/lower pair becomes left/right and
        // the left/right pair becomes upper/lower. Their order reverses on
        // opposite quarter turns.
        return angle == 180 || (pageKeys() == PageKeys::Side ? angle == 270 : angle == 90);
    };
    host.pageButtonDirection = [](QKeyEvent *key) {
        switch (key->key()) {
        case Qt::Key_PageDown:
            return 1;
        case Qt::Key_PageUp:
            return -1;
        case Qt::Key_F23:
        case Qt::Key_F24:
            return key->key() == physicalPageKey(1) ? 1 : -1;
        default:
            return 0;
        }
    };
    host.fontFamilies = [] { return QStringList{}; };
    host.uiFont = [] { return ui::interfaceFont(); };
    host.suspended = [] { return QGuiApplication::applicationState() == Qt::ApplicationHidden; };
    host.lightAvailable = [] { return GetFrontlightState() >= 0; };
    host.light = [](QWidget *) { return frontlight(); };
    host.screenRefreshSupported = [] { return true; };
    host.animationSupport = [] { return PageAnimationSupport::Unavailable; };
    host.cancelAnimation = [] { };
    host.browserAvailable = [] { return false; };
    host.openBrowser = [](const QUrl &, QWidget *, BrowserMode) { return false; };
    host.keyboard = ui::makeWidgetKeyboard;
    host.presentation = [](QWidget *) { return std::make_unique<Presentation>(); };
    host.dictionary = [path = userDictionaries(profile)] {
        return std::make_unique<FolderDictionaries>(path);
    };
    host.annotationExporter =
            [path = QDir::cleanPath(QDir(profile).absoluteFilePath("../../exports"))](
                    QWidget *widget) { return reader::directoryAnnotationExporter(widget, path); };
    return host;
}
} // namespace kobalt::pocketbook
