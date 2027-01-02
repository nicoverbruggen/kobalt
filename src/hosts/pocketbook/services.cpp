#include "network.h"
#include "services.h"
#include "page_keys.h"
#include "frame_handoff.h"
#include "tap_trace.h"
#include "platform/api/display_refresh.h"
#include "ui/panel_timing.h"
#include <QWindow>
#include "associations.h"
#include "storage/record_writer.h"
#include "support/qt_compat.h"
#include "app/reader/annotations/annotation_exporter.h"
#include "dictionaries/stardict.h"
#include "ui/controls/keyboard.h"
#include "ui/style/fonts.h"
#include <QDir>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QScreen>
#include <QNetworkInterface>
#include <QTime>
#include "frontlight.h"
#include <dlfcn.h>
#include <inkview.h>

namespace kobalt::pocketbook {
namespace {
class Presentation final : public WindowPresentation
{
public:
    void showReader(QWidget *reader, bool) override { reader->show(); }

    void pauseBackground(bool) override { }

    void resumeBackground() override { }

    void resumeAndRepaintBackground() override { }

    void acceptHandoff(QDialog &, const std::function<void()> &accept) override { accept(); }
};

} // namespace

namespace {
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
    return physicalPageKey(pageKeys(), direction);
}

QString userDictionaries(const QString &profile)
{
    return QDir::cleanPath(QDir(profile).absoluteFilePath("../dictionaries"));
}

static void configureBookOpening(ReaderIntegrations &integrations)
{
    const QString record = associationRecord();
    integrations.showNativeReaderOptions = true;
    auto current = std::make_shared<bool>(defaultForEpub(userExtensions));
    integrations.automaticBookOpening = [current] { return *current; };
    integrations.setAutomaticBookOpening = [current, record](bool enabled,
                                                             std::function<void(bool)> done) {
        static storage::RecordWriter writer(storage::RecordWriter::Delivery::All);
        writer.post(
                [record, enabled] { return setDefaultForEpub(userExtensions, record, enabled); },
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

static ReaderPanelEvents panelEvents()
{
    ReaderPanelEvents events;
    // The QPA plugin releases the hold only after submitting this opening's
    // painted frame. An older panel must not cancel or paint a newer ticket.
    events.chapterFrame = [ticket = quint64(0)](ChapterFrame frame) mutable {
        auto *root = platform::readerRefreshWindow();
        auto *handle = root ? root->windowHandle() : nullptr;
        if (!handle)
            return;
        if (frame == ChapterFrame::Opening) {
            static quint64 nextTicket = 0;
            ticket = ++nextTicket;
            handle->setProperty(handoff::requested, ticket);
        } else if (ticket && handle->property(handoff::requested).toULongLong() == ticket) {
            if (frame == ChapterFrame::Painting)
                handle->setProperty(handoff::painted, ticket);
            else
                handle->setProperty(handoff::requested, {});
        }
    };
    events.trace = [](const char *stage, int detail) { pbtrace::mark(stage, detail); };
    events.measureChapterRows = pbtrace::tracing;
    events.watchMenuPaint = [](QWidget *controls) {
        if (qEnvironmentVariableIsSet("KOBALT_PB_TAP_TRACE"))
            ui::afterNextPaint(controls, [] { pbtrace::mark("menu-painted"); });
    };
    return events;
}

bool hasSyncAddress()
{
    if (!transferWifiAddress().isEmpty())
        return true;
    // The transfer server uses IPv4, but sync can also use IPv6.
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto name = iface.name();
        if (!iface.flags().testFlag(QNetworkInterface::IsUp)
            || (iface.type() != QNetworkInterface::Wifi && !name.startsWith("wlan")
                && name != "mlan0" && name != "eth0"))
            continue;
        for (const auto &entry : iface.addressEntries()) {
            const auto ip = entry.ip();
            if (ip.protocol() == QAbstractSocket::IPv6Protocol && ip.isGlobal())
                return true;
        }
    }
    return false;
}

int wifiPowerStatus()
{
    static const auto power =
            reinterpret_cast<int (*)()>(dlsym(RTLD_DEFAULT, "GetWiFiPowerStatus"));
    return power ? power() : -1;
}

ReaderHostServices services(const QString &profile)
{
    ReaderHostServices host;
    host.hardware.deviceName = QString::fromUtf8(GetDeviceModel());
    host.hardware.brand = ReaderBrand::PocketBook;
    configureBookOpening(host.integrations);
    host.integrations.syncNetwork = network;
    host.integrations.kosyncSleepWake = true;
    host.integrations.kosyncWifiControl = true;
    host.display.panelEvents = panelEvents();
    host.display.colorDisplay = [] { return qApp->property("kobalt.colorDisplay").toBool(); };
    host.display.colorSchemes = host.display.colorDisplay();
    host.lifecycle.clock = [] { return QTime::currentTime().toString("HH:mm"); };
    host.hardware.battery = [] { return BatteryStatus{ GetBatteryPower(), IsCharging() > 0 }; };
    host.hardware.menuRadios = [] {
        // Older InkView versions lack one or both queries. Never power up a
        // radio to find out its state.
        static const auto bluetooth =
                reinterpret_cast<bt_state (*)()>(dlsym(RTLD_DEFAULT, "GetBluetoothStatus"));
        return menuRadios(wifiPowerStatus() > 0, bluetooth ? bluetooth() : BT_STATE_OFF);
    };
    host.hardware.pageButtons = [] { return pageKeys() != PageKeys::None; };
    host.hardware.buttonControls = []() -> pageButtons::Buttons {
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
    host.hardware.reverseLandscapeButtons = [] { return false; };
    host.hardware.pageButtonsRotated = [] {
        const auto *screen = QGuiApplication::primaryScreen();
        const int angle = screen->angleBetween(Qt::PortraitOrientation, screen->orientation());
        // When turned sideways, the upper/lower pair becomes left/right and
        // the left/right pair becomes upper/lower. Their order reverses on
        // opposite quarter turns.
        return angle == 180 || (pageKeys() == PageKeys::Side ? angle == 270 : angle == 90);
    };
    host.hardware.pageButtonDirection = [](QKeyEvent *key) {
        return readerPageDirection(pageKeys(), key->key());
    };
    host.display.fontFamilies = [] { return QStringList{}; };
    host.display.uiFont = [] { return ui::interfaceFont(); };
    host.lifecycle.suspended = [] {
        return QGuiApplication::applicationState() == Qt::ApplicationHidden;
    };
    host.hardware.lightAvailable = [] { return GetFrontlightState() >= 0; };
    host.hardware.light = [](QWidget *) { return frontlight(); };
    host.display.screenRefreshSupported = [] { return true; };
    host.display.animationSupport = [] { return PageAnimationSupport::Uncertain; };
    host.display.cancelAnimation = [] { };
    host.integrations.browserAvailable = [] { return false; };
    host.integrations.openBrowser = [](const QUrl &, QWidget *, BrowserMode) { return false; };
    host.integrations.keyboard = ui::makeWidgetKeyboard;
    host.display.presentation = [](QWidget *) { return std::make_unique<Presentation>(); };
    host.integrations.dictionary = [path = userDictionaries(profile)] {
        return std::make_unique<FolderDictionaries>(path);
    };
    host.integrations.annotationExporter =
            [path = QDir::cleanPath(QDir(profile).absoluteFilePath("../../exports"))](
                    QWidget *widget) { return reader::directoryAnnotationExporter(widget, path); };
    return host;
}
} // namespace kobalt::pocketbook
