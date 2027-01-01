#include "hosts/pocketbook/network.h"
#include <inkview.h>
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

namespace {
bool online = false;
int networkFlags = 0, signalQuality = -1;
NET_STATE networkState = NET_STATE_UNKNOWN;
int prompts = 0, disconnects = 0;
int (*answer)(int) = nullptr;

void require(bool ok, const char *why)
{
    if (!ok)
        qFatal("%s", why);
}
} // namespace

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

int NetDisconnectAsync(int (*)(int))
{
    ++disconnects;
    return 0;
}

int NetConnectSilent(const char *)
{
    online = true;
    return NET_OK;
}

// A cancelled prompt cannot start a download, and silent work must leave an existing radio alone.
int main(int argc, char **argv)
{
    if (argc == 2 && QByteArray(argv[1]) == "--connect-known-network")
        return kobalt::pocketbook::connectKnownNetwork();
    QCoreApplication app(argc, argv);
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
    called = false;
    sync->prepare(false, [&](bool ok) { called = ok; });
    dictionary->prepare(false, [&](bool ok) {
        other = ok;
        wait.quit();
    });
    require(!called && !other, "Silent connection blocked the caller");
    QTimer::singleShot(5000, &wait, &QEventLoop::quit);
    wait.exec();
    sync->release();
    dictionary->release();
    require(called && other && prompts == 2 && !disconnects,
            "Silent callers must share the result without prompting or changing unknown radio state");
}
