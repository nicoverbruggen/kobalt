#include "platforms/pocketbook/network.h"
#include <inkview.h>
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

namespace {
bool online = false;
int prompts = 0, disconnects = 0;
int (*answer)(int) = nullptr;

void require(bool ok, const char *why)
{
    if (!ok)
        qFatal("%s", why);
}
} // namespace

int QueryNetwork()
{
    return online ? NET_CONNECTED : 0;
}

NET_STATE GetNetState()
{
    return online ? CONNECTED : NET_STATE_UNKNOWN;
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
    bool reportedFailure = false;
    dictionary->prepare(true, [&](bool ok) { reportedFailure = !ok; });
    answer(NET_OK);
    app.processEvents();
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
