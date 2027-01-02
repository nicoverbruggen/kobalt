#include "hosts/pocketbook/network.h"
#include <inkview.h>
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <QThread>
#include <QSemaphore>
#include <atomic>

namespace {
std::atomic_bool online{ false };
int networkFlags = 0, signalQuality = -1;
NET_STATE networkState = NET_STATE_UNKNOWN;
int prompts = 0, disconnects = 0;
int (*answer)(int) = nullptr;
bool delayDisconnect = false;
int (*disconnected)(int) = nullptr;

void require(bool ok, const char *why)
{
    if (!ok)
        qFatal("%s", why);
}
} // namespace

static int wifiPower = 0;
static bool addressed = true;

bool kobalt::pocketbook::hasSyncAddress()
{
    return online && addressed;
}

int kobalt::pocketbook::wifiPowerStatus()
{
    return wifiPower;
}

static int scanner = -1;
static QByteArray request;

int FindTaskByAppName(const char *app)
{
    require(QByteArray(app) == "/ebrmain/bin/scanner.app", "Expected stock Library scanner");
    return scanner;
}

int SendRequestToNoWait(int task, int type, void *data, int length, int output)
{
    require(task == 42 && type == 84 && !output, "Unexpected scan destination or request");
    request = QByteArray(static_cast<const char *>(data), length);
    return 0;
}

int QueryNetwork()
{
    return online ? NET_WIFIREADY : networkFlags;
}

int GetNetSignalQuality()
{
    return signalQuality;
}

NET_STATE GetNetState()
{
    return online ? CONNECTED : networkState;
}

int NetConnectAsync(int (*callback)(int))
{
    ++prompts;
    answer = callback;
    return 0;
}

int NetDisconnectAsync(int (*finished)(int))
{
    ++disconnects;
    if (delayDisconnect) {
        disconnected = finished;
        return 0;
    }
    online = false;
    finished(NET_OK);
    return 0;
}

static bool flightMode = false, managerEnabled = true;
static std::atomic_int silentCalls{ 0 };
static QSemaphore firmware;
static int silentResult = NET_OK;

int NetMgrStatus()
{
    return managerEnabled;
}

bool IsFlightModeEnabled()
{
    return flightMode;
}

int GetLastNetConnectionError()
{
    return NET_OK;
}

int NetConnectSilent(const char *)
{
    require(QThread::currentThread() != QCoreApplication::instance()->thread(),
            "Blocking firmware call on UI thread");
    ++silentCalls;
    require(firmware.tryAcquire(1, 3000), "UI could not release the firmware worker");
    online = silentResult == NET_OK;
    return silentResult;
}

// A cancelled prompt cannot start a download, and silent work must leave an existing radio alone.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    auto guarded = kobalt::pocketbook::network();
    bool refused = false;
    flightMode = true;
    guarded->prepare(false, [&](bool ok) { refused = !ok; });
    require(refused && !silentCalls, "Respect flight mode");
    refused = flightMode = managerEnabled = false;
    guarded->prepare(false, [&](bool ok) { refused = !ok; });
    require(refused && !silentCalls, "Leave disabled Wi-Fi off");
    managerEnabled = true;
    using kobalt::pocketbook::syncNeedsCpu;
    require(syncNeedsCpu(true, true, false, false) && syncNeedsCpu(true, false, false, false),
            "Final sleep and Home exchanges hold the CPU while hidden");
    require(!syncNeedsCpu(false, true, true, true) && !syncNeedsCpu(false, false, false, true)
                    && syncNeedsCpu(false, false, true, true),
            "Only foreground opening and Back can keep the CPU after the final deadline");
    using kobalt::pocketbook::menuRadios;
    using kobalt::pocketbook::requestBookScan;
    using kobalt::pocketbook::transferInterface;
    const QString folder = QStringLiteral("/mnt/ext1/books/Kobalt");
    requestBookScan(folder);
    require(request.isEmpty(), "Do not broadcast to a missing scanner");
    scanner = 42;
    requestBookScan(folder);
    require(request == "-scan:/mnt/ext1/books/Kobalt", "Request one targeted folder scan");
    const QHostAddress local("192.168.1.23");
    require(transferInterface("eth0", false, true, true, local)
                    && transferInterface("wlan0", false, true, true, local)
                    && transferInterface("mlan0", false, true, true, local)
                    && transferInterface("wifi0", true, true, true, local),
            "A local Wi-Fi address works even before InkView reports NET_WIFIREADY");
    require(!transferInterface("usb0", false, true, true, local)
                    && !transferInterface("wlan0", true, false, true, local)
                    && !transferInterface("wlan0", true, true, false, local)
                    && !transferInterface("wlan0", true, true, true, QHostAddress::LocalHost)
                    && !transferInterface("wlan0", true, true, true, QHostAddress::AnyIPv4)
                    && !transferInterface("wlan0", true, true, true, QHostAddress("fd00::1")),
            "Do not listen on USB, inactive links, loopback, wildcard or IPv6 addresses");
    networkFlags = -1;
    auto radios = menuRadios(false, BT_STATE_ERROR);
    require(!radios.wifi.enabled && !radios.bluetooth.enabled, "Unknown radios must stay hidden");
    networkFlags = 0;
    radios = menuRadios(true, BT_STATE_READY);
    require(radios.wifi.enabled && !radios.wifi.connected && radios.bluetooth.enabled
                    && !radios.bluetooth.connected,
            "Powered radios without a link must be dimmed");
    networkState = CONNECTING;
    radios = menuRadios(false, BT_STATE_SUSPENDED);
    require(radios.wifi.enabled && !radios.wifi.connected && radios.bluetooth.enabled
                    && !radios.bluetooth.connected,
            "Connecting Wi-Fi and suspended Bluetooth must not look connected");
    networkState = NET_STATE_UNKNOWN;
    networkFlags = NET_WIFIREADY;
    radios = menuRadios(false, BT_STATE_CONNECTED);
    require(radios.wifi.enabled && radios.wifi.connected && radios.wifi.strength == -1
                    && radios.bluetooth.enabled && radios.bluetooth.connected,
            "Connected radios must remain visible without power or signal reports");
    signalQuality = 5;
    radios = menuRadios(true, BT_STATE_TRANSFERRING);
    require(radios.wifi.strength == 4 && radios.bluetooth.connected, "Full signal and active link");
    signalQuality = 0;
    radios = menuRadios(true, BT_STATE_OFF);
    require(radios.wifi.strength == 1 && !radios.bluetooth.enabled,
            "Weak signal and Bluetooth off");
    networkFlags = 0;
    require(!menuRadios(false, BT_STATE_OFF).wifi.enabled && !prompts && !disconnects,
            "Reading status must leave both radios alone");

    auto sync = kobalt::pocketbook::network();
    auto dictionary = kobalt::pocketbook::network();
    bool called = false;
    sync->prepare(true, [](bool) { qFatal("Cancelled connection delivered a result"); });
    dictionary->prepare(true, [&](bool ok) { called = ok; });
    require(prompts == 1 && answer, "Two callers should share one firmware prompt");
    sync->cancel();
    online = true;
    answer(NET_OK);
    app.processEvents();
    require(called, "The remaining caller did not receive the prompt result");

    online = false;
    bool pickerSucceeded = false;
    auto transfer = kobalt::pocketbook::requestWifi([&](bool ok) { pickerSucceeded = ok; });
    auto cancelled =
            kobalt::pocketbook::requestWifi([](bool) { qFatal("Cancelled transfer restarted"); });
    cancelled.reset();
    bool reportedFailure = false;
    dictionary->prepare(true, [&](bool ok) { reportedFailure = !ok; });
    answer(NET_OK);
    app.processEvents();
    require(pickerSucceeded && prompts == 2,
            "Transfer must be able to check for a LAN address without the sync status flag");
    require(reportedFailure, "A firmware success code alone does not establish a connection");
    online = true;
    called = false;
    sync->prepare(false, [&](bool ok) { called = ok; });
    sync->release();
    require(called && !disconnects, "Pre-existing Wi-Fi must stay on");

    online = false;
    QEventLoop wait;
    bool other = false;
    // Only the UI event loop can let the blocking firmware call return.
    silentResult = -1;
    bool failed = false;
    sync->prepare(false, [&](bool ok) {
        require(QThread::currentThread() == app.thread(), "Completion must run on UI thread");
        failed = !ok;
        wait.quit();
    });
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(&watchdog, &QTimer::timeout, &wait, &QEventLoop::quit);
    watchdog.start(5000);
    QTimer::singleShot(0, &wait, [] { firmware.release(); });
    wait.exec();
    require(failed && silentCalls == 1 && !disconnects, "Failed wake must not power down");
    silentResult = NET_OK;
    called = false;
    sync->prepare(false, [&](bool ok) { called = ok; });
    dictionary->prepare(false, [&](bool ok) {
        other = ok;
        wait.quit();
    });
    require(!called && !other, "Silent connection blocked the caller");
    auto abandoned = kobalt::pocketbook::network();
    abandoned->prepare(false, [](bool) { qFatal("Destroyed client received a result"); });
    abandoned.reset();
    firmware.release();
    watchdog.start(5000);
    wait.exec();
    sync->release();
    dictionary->release();
    require(called && other && silentCalls == 2 && prompts == 2 && !disconnects,
            "Silent callers must share the result without prompting or changing unknown radio state");

    online = false;
    silentResult = -1;
    sync->prepare(false, [](bool) { qFatal("Cancelled silent result was delivered"); });
    sync->cancel();
    sync->release();
    dictionary->prepare(true, [&](bool ok) {
        other = ok;
        wait.quit();
    });
    require(prompts == 2, "Picker must not race the silent call");
    QTimer picker;
    QObject::connect(&picker, &QTimer::timeout, &wait, [&] {
        if (prompts == 3) {
            picker.stop();
            online = true;
            answer(NET_OK);
        }
    });
    other = false;
    picker.start(5);
    firmware.release();
    watchdog.start(5000);
    wait.exec();
    require(other && prompts == 3 && silentCalls == 3, "Manual takeover after a failed connection");

    online = false;
    silentResult = NET_OK;
    sync->prepare(false, [](bool) { qFatal("Superseded connection delivered a result"); });
    sync->cancel();
    sync->release();
    other = false;
    dictionary->prepare(true, [&](bool ok) {
        other = ok;
        wait.quit();
    });
    auto dropped = kobalt::pocketbook::requestWifi([](bool) { qFatal("Stale picker callback"); });
    dropped.reset();
    firmware.release();
    watchdog.start(5000);
    wait.exec();
    require(other && prompts == 3 && silentCalls == 4,
            "Manual takeover should reuse the successful silent connection");

    // With no pre-existing radio, only the last owner should disconnect.
    networkState = DISCONNECTED;
    online = false;
    called = other = false;
    sync->prepare(false, [&](bool ok) { called = ok; });
    dictionary->prepare(false, [&](bool ok) {
        other = ok;
        wait.quit();
    });
    firmware.release();
    watchdog.start(5000);
    wait.exec();
    require(called && other && !disconnects, "Wi-Fi is needed until both callers finish");
    sync->release();
    require(online && !disconnects, "First release cut off the second caller");
    dictionary->release();
    dictionary->release();
    require(!online && disconnects == 1, "Restore Wi-Fi exactly once");
    app.processEvents();

    wifiPower = 1;
    called = false;
    sync->prepare(false, [&](bool ok) {
        called = ok;
        wait.quit();
    });
    firmware.release();
    watchdog.start(5000);
    wait.exec();
    sync->release();
    require(called && online && disconnects == 1,
            "A powered but unassociated radio belongs to the user");

    // A user taking over a radio started by sync keeps it.
    wifiPower = 0;
    online = false;
    called = false;
    sync->prepare(false, [&](bool ok) {
        called = ok;
        wait.quit();
    });
    firmware.release();
    watchdog.start(5000);
    wait.exec();
    require(called, "Silent reconnection after release");
    dictionary->prepare(true, [](bool ok) { require(ok, "Reuse connected radio"); });
    sync->release();
    require(online && disconnects == 1, "Leave manually claimed Wi-Fi connected");

    // The coordinator can time out while the firmware is still connecting.
    online = false;
    sync->prepare(false, [](bool) { qFatal("Late connection restarted a cancelled sync"); });
    sync->cancel();
    sync->release();
    dictionary->prepare(true, [](bool) { qFatal("Cancelled manual handoff"); });
    dictionary->cancel();
    require(disconnects == 1, "Do not interrupt a blocking firmware call");
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &wait, [&] {
        if (disconnects > 1)
            wait.quit();
    });
    poll.start(5);
    firmware.release();
    watchdog.start(5000);
    wait.exec();
    require(!online && disconnects == 2, "A late connection must restore Wi-Fi after timeout");
    poll.stop();
    app.processEvents();

    // InkView still reports CONNECTED after the address has been lost.
    online = true;
    addressed = false;
    require(!sync->connected(), "A stale link cannot use the two-second online path");
    const int before = silentCalls;
    called = false;
    sync->prepare(false, [&](bool ok) {
        require(addressed, "Do not send HTTP before DHCP completes");
        called = ok;
        wait.quit();
    });
    firmware.release();
    QTimer::singleShot(300, &wait, [] { addressed = true; });
    watchdog.start(5000);
    wait.exec();
    require(called && silentCalls == before + 1 && sync->connected(),
            "Recover a stale link once the address returns");
    sync->release();
    require(disconnects == 2, "Do not claim a stale but pre-existing link");
    app.processEvents();

    online = false;
    delayDisconnect = true;
    sync->prepare(false, [&](bool ok) {
        require(ok, "Connect before sleep");
        wait.quit();
    });
    firmware.release();
    watchdog.start(5000);
    wait.exec();
    sync->release();
    require(disconnected && online && !sync->connected(), "Hide the departing link from wake");
    const int priorPrompts = prompts;
    dictionary->prepare(true, [](bool) { qFatal("Cancelled picker ran after disconnect"); });
    dictionary->cancel();
    called = false;
    sync->prepare(false, [&](bool ok) {
        require(ok, "Final preparation must not fail during disconnect");
        called = true;
        wait.quit();
    });
    require(!called && prompts == priorPrompts, "Wait for disconnect before reusing Wi-Fi");
    online = false;
    disconnected(NET_OK);
    firmware.release();
    watchdog.start(5000);
    wait.exec();
    require(called && sync->connected(), "One Home preparation spans disconnection");
    sync->release();
    called = false;
    sync->prepare(true, [&](bool ok) {
        called = ok;
        wait.quit();
    });
    require(prompts == priorPrompts, "Delay the picker during disconnect");
    online = false;
    disconnected(NET_OK);
    QTimer::singleShot(250, &wait, [&] {
        require(prompts == priorPrompts + 1, "Start one picker after disconnect");
        online = true;
        answer(NET_OK);
    });
    watchdog.start(5000);
    wait.exec();
    require(called, "Manual preparation resumes after disconnect");
    sync->release();
    app.processEvents();
}
