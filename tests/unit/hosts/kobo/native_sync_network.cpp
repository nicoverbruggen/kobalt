#include "hosts/kobo/common/native_sync_network.h"
#include "hosts/kobo/common/book_transfer_session.h"
#include "hosts/kobo/common/book_transfer_power.h"
#include "hosts/kobo/common/native_network_state.h"
#include "app/library/transfer_dialog.h"
#include "hosts/kobo/common/native_wifi_power.h"
#include "hosts/kobo/nickel-qt5/wifi_override.h"
#include "storage/record_writer.h"
#include "hosts/kobo/common/update_wifi.h"
#include "support/main_thread.h"
#include "support/diagnostics.h"
#include "hosts/kobo/common/window_presentation.h"
#include "hosts/kobo/common/native_ui.h"
#include "hosts/kobo/common/native_dialog_overlay.h"
#include "platform/api/reader_host_services.h"
#include "platform/api/reader_root.h"
#include "check.h"
#include <QApplication>
#include <QDialog>
#include <QPushButton>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTimer>
#include <QWindow>
#include <QLabel>
#include <limits>
#include <atomic>
#include <thread>
#include <vector>

class Workflow final : public QObject
{
    Q_OBJECT
signals:
    void internetIsAccessible();
    void internetPartiallyAccessible();
    void connectingFailed();
    void connectionCancelled();
};

class MainWindowView final : public QWidget
{
    Q_OBJECT
};

class ConfirmationDialog final : public QWidget
{
    Q_OBJECT
public:
    using QWidget::QWidget;
};

class ProgressDialog final : public QWidget
{
    Q_OBJECT
public:
    using QWidget::QWidget;
};

class WirelessStatus final : public QObject
{
    Q_OBJECT
signals:
    void wifiEnabled(bool);
    void networkConnected();
    void networkDisconnected();
    void linkQualityForConnectedNetwork(double);
};

static WirelessStatus *wirelessStatus = nullptr;
static bool radioUp = false;

namespace kobalt::nickel {
void protectBookTransfer(QObject *) { }
} // namespace kobalt::nickel

extern "C" QObject *_ZN15WirelessManager14sharedInstanceEv()
{
    return wirelessStatus;
}

extern "C" bool _ZNK15WirelessManager2upEv(QObject *)
{
    return radioUp;
}

static void bookTransfers()
{
    using namespace kobalt;
    using nickel::BookTransferSession;
    require(!nickel::usableLocalAddress(QHostAddress::AnyIPv4)
                    && !nickel::usableLocalAddress(QHostAddress::LocalHost)
                    && !nickel::usableLocalAddress(QHostAddress("169.254.2.3"))
                    && !nickel::usableLocalAddress(QHostAddress("fe80::a"))
                    && nickel::usableLocalAddress(QHostAddress("192.168.43.5")),
            "The transfer address must be a usable LAN IPv4 address");
    WirelessStatus wireless;
    wirelessStatus = &wireless;
    require(nickel::transferWifiAddress().isEmpty(), "A disabled radio cannot serve books");
    wirelessStatus = nullptr;

    QWidget host;
    host.resize(1000, 1400);
    host.show();
    int scans = 0, refreshes = 0, releases = 0;
    std::function<void()> complete;
    QPointer<QObject> pending;
    auto scan = [&](QObject *context, std::function<void()> done) {
        ++scans;
        pending = context;
        complete = std::move(done);
        return true;
    };
    auto refresh = [&] { ++refreshes; };
    auto *view = new library::TransferDialog(&host, false);
    auto *session = new BookTransferSession(view, scan, refresh, &host);
    view->show();
    require(view->done && view->hidden, "Kobo must handle both Done and a hidden transfer screen");
    const auto finish = view->done;
    finish();
    require(session->holdsStandby() && !scans, "Done must wait for file closure");
    library::TransferStatus stopped;
    stopped.received = 3;
    stopped.stopped = true;
    session->statusChanged(stopped);
    require(session->holdsStandby() && pending && scans == 1 && !refreshes,
            "One Nickel import must precede the Library refresh for the entire batch");
    session->sleep();
    session->wake();
    require(pending && scans == 1, "Wake must preserve an accepted scan");
    host.hide();
    require(pending, "Covering the page for import must not cancel the pending refresh");
    host.show();
    complete();
    require(!pending && !session->holdsStandby() && refreshes == 1 && view->isHidden(),
            "Nickel completion must refresh once, close the screen and release standby");

    view = new library::TransferDialog(&host, true);
    session = new BookTransferSession(view, {}, refresh, &host);
    view->show();
    stopped.expired = true;
    session->statusChanged(stopped);
    require(!session->holdsStandby() && !view->isHidden(),
            "Expiry must release the radio and standby while retaining the summary");
    const auto acknowledge = view->done;
    acknowledge();
    require(scans == 1 && refreshes == 2 && view->isHidden(),
            "Private transfers must refresh only Kobalt");

    view = new library::TransferDialog(&host, false);
    session = new BookTransferSession(view, scan, refresh, &host);
    view->show();
    session->interrupt([&] { ++releases; });
    session->interrupt([&] { ++releases; });
    require(view->isHidden() && !releases && session->holdsStandby(),
            "A storage handoff must hide the code and wait for the worker");
    session->statusChanged(stopped);
    require(releases == 2 && scans == 1 && refreshes == 2 && !session->holdsStandby(),
            "USB and shutdown must share the drain without importing released storage");

    view = new library::TransferDialog(&host, false);
    session = new BookTransferSession(view, scan, refresh, &host);
    view->show();
    session->statusChanged(stopped);
    const auto requestImport = view->done;
    requestImport();
    require(pending && scans == 2, "A second batch must own a new import");
    session->interrupt([&] { ++releases; });
    require(!pending && releases == 3 && !session->holdsStandby() && refreshes == 2,
            "A handoff during import must retire its callback");

    view = new library::TransferDialog(&host, false);
    int attempts = 0;
    QEventLoop retry;
    session = new BookTransferSession(
            view,
            [&](QObject *context, std::function<void()> done) {
                if (++attempts <= 2)
                    return false;
                pending = context;
                complete = std::move(done);
                retry.quit();
                return true;
            },
            refresh, &host);
    view->show();
    const auto requestBusy = view->done;
    requestBusy();
    session->sleep();
    session->statusChanged(stopped);
    require(!attempts && !session->holdsStandby(), "Defer Done until wake after worker closure");
    session->wake();
    require(attempts == 1, "Wake lost the pending Done action");
    session->sleep();
    require(!session->holdsStandby(), "A refused scan cannot hold standby during sleep");
    session->wake();
    require(attempts == 2, "Wake must resume a refused request");
    require(session->holdsStandby() && refreshes == 2, "A busy import must wait for Nickel");
    QTimer::singleShot(5000, &retry, &QEventLoop::quit);
    retry.exec();
    require(attempts == 3 && pending, "A refused scan must retry until accepted");
    session->sleep();
    complete();
    require(!pending && refreshes == 2 && view->isHidden(), "Do not refresh a sleeping shelf");
    session->wake();
    require(refreshes == 3 && view->isHidden() && attempts == 3,
            "Wake must deliver the completed import once without another scan");

    // Let the real worker start. The initial observer reports a disabled
    // radio, as if it disappeared between the menu tap and opening the port.
    QTemporaryDir directory;
    view = new library::TransferDialog(&host, false);
    session = new BookTransferSession(view, scan, refresh, &host);
    view->show();
    wirelessStatus = &wireless;
    session->start("127.0.0.1", directory.path(), {});
    require(UpdateWifiUse::active(), "Wi-Fi cleanup must respect an active transfer");
    QEventLoop stoppedLoop;
    session->interrupt([&] { stoppedLoop.quit(); });
    QTimer::singleShot(5000, &stoppedLoop, &QEventLoop::quit);
    stoppedLoop.exec();
    require(!UpdateWifiUse::active() && scans == 2 && refreshes == 3,
            "An interrupted listener must release Wi-Fi without scanning");
    wirelessStatus = nullptr;

    view = new library::TransferDialog(&host, true);
    session = new BookTransferSession(view, {}, refresh, &host);
    view->show();
    session->sleep();
    session->wake();
    require(view->isHidden() && session->holdsStandby(),
            "A fast wake must not reveal credentials while the worker is stopping");
    stopped.expired = false;
    session->statusChanged(stopped);
    require(view->isVisible() && !session->holdsStandby() && refreshes == 3,
            "Wake should offer only the completed batch, without restarting transfers");
    const auto afterSleep = view->done;
    afterSleep();
    require(refreshes == 4 && view->isHidden(), "Done should refresh a batch interrupted by sleep");

    view = new library::TransferDialog(&host, false);
    session = new BookTransferSession(view, scan, refresh, &host);
    view->show();
    session->sleep();
    stopped.received = 0;
    session->statusChanged(stopped);
    session->wake();
    require(view->isHidden() && !session->holdsStandby() && scans == 2,
            "Wake should not restore an empty session or run a scan");
}

static void wifiNotifications()
{
    WirelessStatus wireless;
    wirelessStatus = &wireless;
    std::vector<kobalt::WifiStatus> states;
    require(!kobalt::diagnosticsActive(), "Wi-Fi test must use normal logging");
    {
        QObject context;
        const auto snapshot = kobalt::observeWifiDiagnostics(&context);
        kobalt::observeNativeWifi(&context,
                                  [&](kobalt::WifiStatus state) { states.push_back(state); });
        require(states.size() == 1 && !states.back().enabled,
                "the Wi-Fi subscription reports initial radio state");
        radioUp = true;
        emit wireless.wifiEnabled(true);
        emit wireless.networkConnected();
        require(states.back().enabled && states.back().connected && states.back().strength == -1,
                "a connection without a quality report must not invent full signal strength");
        emit wireless.linkQualityForConnectedNetwork(0.8);
        require(states.back().strength == 3,
                "native normalized link quality maps to four signal levels");
        for (int i = 0; i < 319; ++i)
            emit wireless.linkQualityForConnectedNetwork(1.0);
        QJsonObject fields;
        snapshot(fields);
        require(states.back().strength == 4 && fields.value("wifi_connected").toBool(),
                "quality changes must reach the indicator while the snapshot stays connected");
        emit wireless.networkDisconnected();
        emit wireless.networkDisconnected();
        const auto before = states.size();
        emit wireless.linkQualityForConnectedNetwork(std::numeric_limits<double>::quiet_NaN());
        require(states.size() == before, "invalid link-quality reports do not alter the indicator");
        radioUp = false;
        emit wireless.wifiEnabled(false);
        require(!states.back().enabled && !states.back().connected && states.back().strength == -1,
                "radio shutdown clears connection and signal strength");
    }
    const auto before = states.size();
    emit wireless.networkConnected();
    QFile log(kobalt::diagnosticLogPath());
    require(kobalt::flushDiagnostics() && log.open(QIODevice::ReadOnly), "Missing release log");
    std::vector<QJsonObject> changes;
    while (!log.atEnd()) {
        const auto event = QJsonDocument::fromJson(log.readLine()).object();
        require(event.value("event") != "kosync-wifi-status", "Signal reports flooded the log");
        if (event.value("event") == "wifi-state")
            changes.push_back(event);
    }
    require(changes.size() == 5 && !changes[0].value("wifi_enabled").toBool(true)
                    && changes[1].value("wifi_connected").isNull()
                    && changes[2].value("wifi_connected").toBool()
                    && !changes[3].value("wifi_connected").toBool(true)
                    && !changes[4].value("wifi_enabled").toBool(true),
            "Release log must record only startup, enable, connect, disconnect and radio off");
    require(states.size() == before, "the Wi-Fi subscription ends with the reader context");
    wirelessStatus = nullptr;
}

static void wifiManagerLifetime()
{
    std::vector<kobalt::WifiStatus> states;
    QObject liveContext;
    {
        WirelessStatus manager;
        wirelessStatus = &manager;
        kobalt::observeNativeWifi(&liveContext,
                                  [&](kobalt::WifiStatus state) { states.push_back(state); });
        emit manager.wifiEnabled(true);
        require(states.size() == 2 && states.back().enabled, "Wi-Fi is on before manager loss");
    }
    require(states.size() == 3 && !states.back().enabled && !states.back().connected
                    && states.back().strength == -1,
            "losing the Wi-Fi manager clears the indicator while Qt is running");

    // Nickel can destroy its manager before the reader during Qt shutdown.
    // The manager and the observer's context are deleted in creation order.
    wirelessStatus = new WirelessStatus;
    wirelessStatus->setParent(qApp);
    kobalt::observeNativeWifi(new QObject(qApp), [](kobalt::WifiStatus) {
        require(!QCoreApplication::closingDown(), "Wi-Fi shutdown must not update reader widgets");
    });
    wirelessStatus = nullptr;
}

static void nativePrompt()
{
    MainWindowView nickel;
    nickel.setStyleSheet("QLabel { font-size: 17px; color: #135724; }");
    nickel.resize(600, 800);
    nickel.show();
    QDialog reader(&nickel);
    reader.setStyleSheet(
            "QWidget { background: black; color: white; font-family: monospace; } QLabel { font-size: 42px; }");
    reader.resize(600, 800);
    reader.show();
    auto presentation = kobalt::nickel::makeWindowPresentation(&reader, false);
    reader.hide();
    reader.show();
    QApplication::processEvents();
    require(reader.parentWidget() == &nickel,
            "the reader dialog must never be promoted into itself");
    presentation->pauseBackground();
    ConfirmationDialog prompt(&nickel, Qt::Widget);
    prompt.setGeometry(50, 100, 400, 200);
    QPushButton allow("Enable Wi-Fi", &prompt);
    QLabel explanation("Native styling", &prompt);
    prompt.ensurePolished();
    explanation.ensurePolished();
    const auto nativeFont = explanation.font();
    const auto nativePalette = explanation.palette();
    const auto nativeFlags = prompt.windowFlags();
    const auto nativePropagation = prompt.testAttribute(Qt::WA_WindowPropagation);
    Workflow workflow;
    bool connecting = false;
    int replies = 0;
    kobalt::NativeSyncNetworkBindings bindings;
    bindings.workflow = &workflow;
    bindings.ready = [] { return false; };
    bindings.disabled = [] { return true; };
    bindings.connecting = [&] { return connecting; };
    bindings.inputPending = [] { return kobalt::nickel::NativeDialogOverlay::inputPending(); };
    bindings.request = [&](bool) { prompt.show(); };
    bindings.cancel = [&] {
        connecting = false;
        prompt.hide();
        emit workflow.connectionCancelled();
    };
    kobalt::NativeSyncNetwork::Clock::time_point now{};
    kobalt::NativeSyncNetwork network(bindings, [&] { return now; });
    network.prepare(true, [&](bool) { ++replies; });
    QApplication::processEvents();
    require(explanation.font() == nativeFont && explanation.palette() == nativePalette,
            "promoting a native dialog must preserve Nickel fonts and colors instead of inheriting reader styles");
    reader.setStyleSheet(
            "QWidget { background: white; color: black; } QLabel { font-size: 31px; }");
    QApplication::processEvents();
    require(explanation.font() == nativeFont && explanation.palette() == nativePalette,
            "reader theme changes must not restyle an open native dialog");
    require(prompt.parentWidget() == &nickel && prompt.isWindow() && prompt.isVisible()
                    && prompt.windowHandle()->transientParent() == reader.windowHandle(),
            "the native Wi-Fi permission prompt must appear above the reader");
    require(prompt.updatesEnabled(),
            "the native prompt must paint outside Nickel's paused backing store");
    require(explanation.updatesEnabled() && allow.updatesEnabled(),
            "native dialog children must remain able to paint");
    require(kobalt::nickel::NativeDialogOverlay::activeFor(&reader),
            "native input must block reader shortcuts");
    now += std::chrono::seconds(11);
    emit workflow.internetPartiallyAccessible();
    require(replies == 0 && prompt.isVisible(),
            "a native permission prompt must not time out while the user is answering");
    network.cancel();
    QApplication::processEvents();
    require(prompt.parentWidget() == &nickel && !prompt.isVisible() && replies == 0,
            "cancelling sync restores the native prompt without completing a stale wait");
    require(prompt.windowFlags() == nativeFlags
                    && prompt.testAttribute(Qt::WA_WindowPropagation) == nativePropagation
                    && explanation.font() == nativeFont && explanation.palette() == nativePalette,
            "closing the overlay restores native window flags and leaves Nickel styling intact");
    require(!kobalt::nickel::NativeDialogOverlay::activeFor(&reader),
            "closing the prompt releases reader input");
    QDialog bluetooth(&nickel, Qt::Widget);
    bluetooth.setGeometry(20, 50, 300, 150);
    bluetooth.show();
    QApplication::processEvents();
    require(bluetooth.parentWidget() == &nickel && bluetooth.isWindow()
                    && bluetooth.windowHandle()->transientParent() == reader.windowHandle(),
            "other native modal dialogs also appear above Kobalt");
    auto *error = new ConfirmationDialog(&nickel, Qt::Widget);
    error->show();
    QApplication::processEvents();
    delete error;
    require(kobalt::nickel::NativeDialogOverlay::activeFor(&reader),
            "a nested dialog does not release another modal's guard");
    ProgressDialog progress(&nickel);
    progress.show();
    QApplication::processEvents();
    require(progress.parentWidget() == &nickel && progress.isWindow()
                    && progress.windowHandle()->transientParent() == reader.windowHandle(),
            "native progress widgets need the same presentation as confirmation dialogs");
    progress.hide();
    QDialog password(&nickel, Qt::Widget);
    QLineEdit input(&password);
    password.show();
    QApplication::processEvents();
    require(password.parentWidget() == &nickel && password.isWindow()
                    && kobalt::nickel::NativeDialogOverlay::inputPending(),
            "native password entry remains above the reader and counts as user interaction");
    password.hide();
    QDialog browser(&nickel, Qt::Widget);
    browser.setObjectName("N3Dialog");
    QWidget browserView(&browser);
    browserView.setObjectName("N3BrowserView");
    browser.show();
    QApplication::processEvents();
    require(browser.parentWidget() == &nickel,
            "the native browser keeps its separate handoff workflow");
    browser.hide();
    reader.hide();
    require(bluetooth.parentWidget() == &nickel && !bluetooth.isVisible()
                    && !kobalt::nickel::NativeDialogOverlay::activeFor(&reader),
            "sleeping or closing the reader restores all native modal ownership");
}

// The power saver turns Wi-Fi off only while it is on, Nickel is not
// syncing and Bluetooth is known to be off, and it checks again after the
// asynchronous Bluetooth answer.
static void wifiPowerSaver()
{
    using kobalt::BluetoothPower;
    bool wifi = true, syncing = false;
    int queries = 0, turnedOff = 0, violations = 0;
    std::function<void(BluetoothPower)> answer;
    kobalt::NativeWifiPowerBindings bindings;
    bindings.wifiOn = [&] { return wifi; };
    bindings.busy = [&] { return syncing; };
    bindings.bluetooth = [&](QObject *, std::function<void(BluetoothPower)> reply) {
        ++queries;
        answer = std::move(reply);
    };
    bindings.turnOff = [&] {
        require(!kobalt::mainthread::interactive(), "Sleep must declare the Wi-Fi wait");
        ++turnedOff;
        wifi = false;
    };
    kobalt::mainthread::setViolationHandler([&](const char *) { ++violations; });
    kobalt::mainthread::Interaction reader([] { return true; });
    QObject context;
    int replies = 0;
    bool result = true;
    QEventLoop bluetoothWait;
    const auto save = [&] {
        kobalt::saveNativeWifiPower(&context, bindings, [&](bool value) {
            ++replies;
            result = value;
            bluetoothWait.quit();
        });
    };
    wifi = false;
    save();
    require(replies == 1 && !result && queries == 0,
            "Wi-Fi that is already off needs no Bluetooth query");
    wifi = true;
    syncing = true;
    save();
    require(replies == 2 && !result && queries == 0, "Nickel's sync keeps Wi-Fi on");
    syncing = false;
    for (const auto power : { BluetoothPower::On, BluetoothPower::Unknown }) {
        save();
        answer(power);
        require(!result && turnedOff == 0, "Bluetooth that is on or unknown keeps Wi-Fi on");
    }
    save();
    syncing = true;
    answer(BluetoothPower::Off);
    require(!result && turnedOff == 0, "a sync that starts during the query keeps Wi-Fi on");
    syncing = false;
    save();
    require(replies == 5 && queries == 4, "the saver waits for the Bluetooth answer");
    answer(BluetoothPower::Off);
    require(replies == 6 && result && turnedOff == 1 && !wifi,
            "Bluetooth off turns Wi-Fi off once");
    require(violations == 0, "Sleep must not report an interactive wait");
    // A Bluetooth stack that never answers must time out.
    wifi = true;
    save();
    require(replies == 6, "the Bluetooth query waits for an answer");
    QTimer::singleShot(5000, &bluetoothWait, &QEventLoop::quit);
    bluetoothWait.exec();
    require(replies == 7 && !result && turnedOff == 1,
            "an unanswered Bluetooth query keeps Wi-Fi on after the deadline");
    answer(BluetoothPower::Off);
    require(replies == 7 && turnedOff == 1, "a late Bluetooth answer is ignored");
    save();
    {
        kobalt::UpdateWifiUse check;
        {
            kobalt::UpdateWifiUse download;
            answer(BluetoothPower::Off);
            require(!result && wifi, "an OTA starting during the Bluetooth query keeps Wi-Fi on");
        }
        const auto before = queries;
        save();
        require(queries == before && !result, "overlapping updates keep the saver inactive");
    }
    require(!kobalt::UpdateWifiUse::active(), "the last update releases Wi-Fi");
    auto *request = new QObject;
    bindings.turnOff = [&] {
        require(!kobalt::mainthread::interactive(), "Sleep must still declare the wait");
        delete request;
    };
    kobalt::saveNativeWifiPower(request, bindings, [&](bool) { ++replies; });
    answer(BluetoothPower::Off);
    require(replies == 9, "shutdown that deletes the request must not call its completion");
    require(violations == 0, "Sleep must not report an interactive wait");
    kobalt::mainthread::setViolationHandler({});
}

static int nickelConnections = 0;

static void countNickelConnection(void *)
{
    ++nickelConnections;
}

// Nickel's own background connections, such as the one after every wake, pass
// through the hook. The reader's hold skips them, except while Kobalt waits
// for a connection of its own or Nickel's browser is open over the reader.
static void wifiHold()
{
    QStringList sources;
    kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event").toString() == "wifi-request")
            sources.append(event.value("source").toString());
    });
    kobalt::nativeConnectWirelessSilently = countNickelConnection;
    kobalt_connect_wireless_silently(nullptr);
    require(nickelConnections == 1, "without a reader Nickel connects as usual");
    bool holding = true;
    auto *reader = new QWidget;
    quintptr request = 0;
    kobalt::holdNativeWifiOff(reader, [&](quintptr caller) {
        request = caller;
        return holding;
    });
    kobalt_connect_wireless_silently(nullptr);
    require(nickelConnections == 1 && request != 0,
            "the hook passes the caller to the reader before skipping a connection");
    holding = false;
    kobalt_connect_wireless_silently(nullptr);
    require(nickelConnections == 2, "a reader that does not hold Wi-Fi off lets Nickel connect");
    holding = true;
    Workflow workflow;
    bool connecting = false;
    kobalt::NativeSyncNetworkBindings bindings;
    bindings.workflow = &workflow;
    bindings.ready = [] { return false; };
    bindings.disabled = [] { return false; };
    bindings.connecting = [&] { return connecting; };
    bindings.request = [&](bool) { connecting = true; };
    bindings.cancel = [&] { connecting = false; };
    {
        kobalt::NativeSyncNetwork network(bindings);
        network.prepare(true, [](bool) { });
        require(kobalt::NativeSyncNetwork::preparing(), "a running request counts as preparing");
        kobalt::setDiagnosticObserver({});
        require(sources == QStringList({ "nickel-silent", "nickel-silent", "kosync" }),
                "Only actual connection requests should be attributed to Nickel and KOSync");
        kobalt_connect_wireless_silently(nullptr);
        require(nickelConnections == 3,
                "Nickel's dialogs may connect while Kobalt waits for a connection");
        network.cancel();
        require(!kobalt::NativeSyncNetwork::preparing(), "a cancelled request no longer counts");
        network.prepare(false, [](bool) { });
    }
    require(!kobalt::NativeSyncNetwork::preparing(), "a destroyed controller no longer counts");
    kobalt_connect_wireless_silently(nullptr);
    require(nickelConnections == 3, "the hold returns when Kobalt's request ends");
    kobalt::platform::NativeBrowser::setActive(reader, true);
    kobalt_connect_wireless_silently(nullptr);
    require(nickelConnections == 4, "Nickel's browser over the reader may connect");
    kobalt::platform::NativeBrowser::setActive(reader, false);
    std::thread worker([] { kobalt_connect_wireless_silently(nullptr); });
    worker.join();
    require(nickelConnections == 5,
            "a call from another thread is passed on without asking the reader");
    delete reader;
    kobalt_connect_wireless_silently(nullptr);
    require(nickelConnections == 6 && !kobalt::nativeWifiHeldOff(request),
            "a deleted reader ends the hold");
}

// Checks the Kobo connection controller, Wi-Fi release, signal levels, the power saver, the hold on Nickel's background connections and native prompts above the reader, with fake native calls.
int main(int argc, char **argv)
{
    QTemporaryDir logs;
    QApplication app(argc, argv);
    require(logs.isValid(), "Cannot create temporary diagnostics directory");
    kobalt::initializeDiagnostics(logs.path(), false);
    wifiNotifications();
    bookTransfers();
    wifiManagerLifetime();
    {
        std::atomic<int> reads{ 0 };
        std::atomic<quint64> generation{ 1 };
        bool overrideOn = false;
        kobalt::nickel_qt5::WifiOverride setting(
                [&] { return generation.load(); },
                [&] {
                    ++reads;
                    require(kobalt::storage::onWriterThread(),
                            "Wi-Fi decisions must not read settings on the GUI thread");
                    return overrideOn;
                });
        require(setting.keepOn() && reads == 0, "Unknown Wi-Fi preference must keep the radio on");
        const auto refresh = [&] {
            setting.refresh();
            require(kobalt::storage::drainWriterThread(), "Drain the Wi-Fi settings read");
        };
        refresh();
        require(!setting.keepOn() && !setting.keepOn() && reads == 1,
                "Reuse the worker result on wake and sync release");
        generation = 0;
        require(setting.keepOn(), "USB handoff retires the setting");
        generation = 2;
        require(setting.keepOn(), "Remount must not reuse a previous generation");
        overrideOn = true;
        refresh();
        require(setting.keepOn() && reads == 2, "ForceWifiOn vetoes shutdown after refresh");
    }
    wifiPowerSaver();
    wifiHold();
    nativePrompt();
    Workflow workflow;
    bool ready = true, disabled = false, connecting = false, interactive = false;
    int requests = 0, cancelled = 0, replies = 0;
    bool result = false;
    kobalt::NativeSyncNetworkBindings bindings;
    bindings.workflow = &workflow;
    bindings.ready = [&] { return ready; };
    bindings.disabled = [&] { return disabled; };
    bindings.nickelSyncing = [] { return false; };
    bindings.connecting = [&] { return connecting; };
    bindings.request = [&](bool showUi) {
        ++requests;
        interactive = showUi;
        connecting = true;
    };
    bindings.cancel = [&] {
        ++cancelled;
        connecting = false;
        emit workflow.connectionCancelled();
    };
    auto done = [&](bool connected) {
        ++replies;
        result = connected;
    };
    kobalt::NativeSyncNetwork::Clock::time_point now{};
    int idleProbes = 0;
    auto observer = bindings;
    observer.ready = [&] {
        ++idleProbes;
        return ready;
    };
    kobalt::NativeSyncNetwork idle(observer);
    kobalt::NativeSyncNetwork network(bindings, [&] { return now; });
    network.prepare(false, done);
    require(replies == 1 && result && requests == 0,
            "reuse an available connection without touching the radio");
    ready = false;
    disabled = true;
    network.prepare(false, done);
    require(replies == 2 && !result && requests == 0,
            "automatic reconnect respects explicitly disabled Wi-Fi");
    network.prepare(true, done);
    require(requests == 1 && interactive && replies == 2,
            "manual sync starts the native interactive workflow and waits");
    ready = true;
    connecting = false;
    emit workflow.internetPartiallyAccessible();
    require(replies == 3 && result,
            "a usable connection can proceed when internet access is partial");
    emit workflow.internetIsAccessible();
    require(replies == 3, "duplicate readiness notifications do not start another exchange");
    ready = false;
    disabled = false;
    network.prepare(false, done);
    require(requests == 2 && !interactive, "automatic opening uses silent reconnect");
    connecting = false;
    emit workflow.connectingFailed();
    require(replies == 4 && !result, "native connection failure completes the wait once");
    network.prepare(true, done);
    network.cancel();
    require(cancelled == 1 && replies == 4,
            "cancel stops an owned native workflow without completing a stale wait");
    ready = true;
    emit workflow.internetIsAccessible();
    require(replies == 4, "late connection success after cancellation is ignored");
    network.prepare(false, done);
    require(replies == 5 && result, "a fresh attempt works after cancellation");
    ready = false;
    connecting = true;
    const int before = requests;
    network.prepare(true, done);
    require(requests == before, "join an existing workflow instead of starting another one");
    network.cancel();
    require(cancelled == 1,
            "cancelling this waiter does not cancel another native caller's workflow");
    connecting = false;
    {
        kobalt::NativeSyncNetwork pending(bindings);
        pending.prepare(false, done);
    }
    require(cancelled == 2 && replies == 5,
            "destruction releases an owned wait and suppresses its callback");
    {
        // Only a silent connection this controller started is turned off again.
        const int savedReplies = replies, savedRequests = requests;
        int turnedOff = 0;
        auto releasing = bindings;
        releasing.turnOff = [&] {
            ++turnedOff;
            ready = false;
        };
        kobalt::NativeSyncNetwork owned(releasing);
        ready = true;
        owned.prepare(false, done);
        owned.release();
        require(turnedOff == 0, "a connection that was already up stays on");
        ready = false;
        owned.prepare(false, done);
        ready = true;
        connecting = false;
        emit workflow.internetIsAccessible();
        require(result, "a silent background connection completes");
        owned.release();
        require(turnedOff == 1 && !ready, "release turns off the Wi-Fi this controller turned on");
        owned.release();
        require(turnedOff == 1, "release turns Wi-Fi off once");
        owned.prepare(true, done);
        ready = true;
        connecting = false;
        emit workflow.internetIsAccessible();
        owned.release();
        require(turnedOff == 1, "a connection the user asked for stays on");
        ready = false;
        owned.prepare(false, done);
        ready = true;
        connecting = false;
        emit workflow.internetIsAccessible();
        {
            kobalt::UpdateWifiUse update;
            owned.release();
        }
        owned.release();
        require(turnedOff == 1 && ready, "a shared OTA connection outlives KOSync release");
        ready = false;
        kobalt::NativeSyncNetwork without(bindings);
        without.prepare(false, done);
        ready = true;
        connecting = false;
        emit workflow.internetIsAccessible();
        without.release();
        require(result, "without the native turn-off call, release leaves Wi-Fi to Nickel");
        ready = false;
        connecting = false;
        replies = savedReplies;
        requests = savedRequests;
    }
    {
        // With the radio state known, Wi-Fi is Kobalt's to turn off only when
        // its silent request found the radio off, whether the connection
        // came up or not.
        const int savedReplies = replies, savedRequests = requests, savedCancelled = cancelled;
        bool radio = true;
        int turnedOff = 0;
        auto releasing = bindings;
        releasing.radioOn = [&] { return radio; };
        releasing.turnOff = [&] {
            ++turnedOff;
            radio = ready = false;
        };
        kobalt::NativeSyncNetwork radioNetwork(releasing);
        ready = false;
        connecting = false;
        radioNetwork.prepare(false, done);
        ready = true;
        connecting = false;
        emit workflow.internetIsAccessible();
        require(result, "a silent request can connect a radio that is already on");
        radioNetwork.release();
        require(turnedOff == 0,
                "a radio that was already on stays on when Kobalt's request connects it");
        radio = ready = false;
        radioNetwork.prepare(false, done);
        radio = true;
        radioNetwork.cancel();
        radioNetwork.release();
        require(turnedOff == 1 && !radio,
                "a cancelled silent request turns off the radio it turned on");
        radioNetwork.prepare(false, done);
        radio = true;
        connecting = false;
        emit workflow.connectingFailed();
        require(!result, "a silent request can fail with the radio on");
        radioNetwork.release();
        require(turnedOff == 2 && !radio,
                "a failed silent request turns off the radio it turned on");
        const int beforeRelease = cancelled;
        radioNetwork.prepare(false, done);
        radio = true;
        radioNetwork.release();
        require(turnedOff == 3 && cancelled == beforeRelease + 1,
                "release stops a silent request that is still running before it turns the radio off");
        // Nickel can still be powering the radio for a running request.
        radioNetwork.prepare(false, done);
        radioNetwork.release();
        require(turnedOff == 4,
                "release turns off a radio that a running request may still bring up");
        radioNetwork.prepare(true, done);
        radio = ready = true;
        connecting = false;
        emit workflow.internetIsAccessible();
        radioNetwork.release();
        require(turnedOff == 4 && radio, "an interactive request leaves the radio on");
        radio = ready = false;
        radioNetwork.prepare(false, done);
        radioNetwork.cancel();
        radioNetwork.release();
        require(turnedOff == 5, "Skip can cancel before release while the radio is starting");
        const int beforeSharing = cancelled;
        radioNetwork.prepare(false, done);
        kobalt::NativeSyncNetwork update(bindings);
        update.prepare(true, done);
        radioNetwork.cancel();
        radioNetwork.release();
        require(turnedOff == 5 && cancelled == beforeSharing && connecting,
                "an update waiting for the same connection survives cancellation");
        ready = radio = true;
        connecting = false;
        emit workflow.internetIsAccessible();
        require(result && !kobalt::NativeSyncNetwork::preparing(), "the update connects");
        bool syncing = false;
        releasing.nickelSyncing = [&] { return syncing; };
        kobalt::NativeSyncNetwork shared(releasing);
        ready = radio = false;
        shared.prepare(false, done);
        ready = radio = true;
        connecting = false;
        emit workflow.internetIsAccessible();
        syncing = true;
        shared.release();
        syncing = false;
        shared.release();
        require(turnedOff == 5 && radio, "Nickel's sync takes over the connection");
        releasing.mayTurnOff = [] { return false; };
        kobalt::NativeSyncNetwork forced(releasing);
        ready = radio = false;
        forced.prepare(false, done);
        ready = radio = true;
        connecting = false;
        emit workflow.internetIsAccessible();
        forced.release();
        require(turnedOff == 5 && radio, "release respects a shutdown veto after connecting");
        releasing.mayTurnOff = {};
        releasing.nickelSyncing = {};
        kobalt::NativeSyncNetwork unknown(releasing);
        ready = radio = false;
        unknown.prepare(false, done);
        ready = radio = true;
        connecting = false;
        emit workflow.internetIsAccessible();
        unknown.release();
        require(turnedOff == 5 && radio, "a missing sync query leaves shutdown to Nickel");
        ready = connecting = false;
        replies = savedReplies;
        requests = savedRequests;
        cancelled = savedCancelled;
    }
    kobalt::NativeSyncNetwork unavailable(kobalt::NativeSyncNetworkBindings{});
    unavailable.prepare(true, done);
    require(replies == 6 && !result, "unsupported native APIs fail without a connection attempt");
    now += std::chrono::minutes(1);
    network.prepare(false, done);
    now += std::chrono::milliseconds(9999);
    emit workflow.internetPartiallyAccessible();
    require(replies == 6 && connecting, "a stalled connection gets the full ten seconds");
    now += std::chrono::milliseconds(1);
    emit workflow.internetPartiallyAccessible();
    require(replies == 7 && !result && cancelled == 3,
            "a stalled native workflow is cancelled at the bounded deadline");
    require(!connecting, "the deadline leaves no owned connection workflow running");
    network.prepare(false, done);
    ready = true;
    connecting = false;
    emit workflow.connectingFailed();
    require(replies == 8 && result,
            "a failed native internet probe does not reject an available LAN connection");
    ready = false;
    network.prepare(true, done);
    ready = true;
    connecting = false;
    emit workflow.connectionCancelled();
    require(replies == 9 && !result,
            "explicit native cancellation wins even if an address became available");
    require(idleProbes == 0 && !kobalt::NativeSyncNetwork::preparing(),
            "a shared workflow must not probe idle controllers or leave a pending request");
}

#include "native_sync_network.moc"
