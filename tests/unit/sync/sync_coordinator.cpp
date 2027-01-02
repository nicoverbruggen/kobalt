#include "sync/sync_coordinator.h"
#include "support/strings.h"
#include "support/diagnostics.h"
#include "check.h"
#include "kosync_reply.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
#include <utility>

using namespace kobalt;
using Coordinator = kosync::SyncCoordinator;

namespace {
void await(const std::function<bool()> &condition)
{
    if (condition())
        return;
    QEventLoop loop;
    QTimer poll, deadline;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (condition())
            loop.quit();
    });
    QObject::connect(&deadline, &QTimer::timeout, &loop,
                     [] { require(false, "Coordinator did not reach the expected state"); });
    poll.start(1);
    deadline.start(3000);
    loop.exec();
}

class Http final : public QNetworkAccessManager
{
public:
    QVector<QPointer<test::KosyncReply>> replies;
    QVector<QJsonObject> uploads;
    bool crossPoint = false;
    QByteArray readBody = "{}";

    void finish(int request)
    {
        await([&] { return replies.size() > request; });
        require(bool(replies[request]), "Held reply was destroyed before completion");
        replies[request]->finish();
    }

protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request,
                                 QIODevice *data) override
    {
        QByteArray response = request.url().path().endsWith("/users/auth")
                ? QByteArray(R"({"authorized":"OK"})")
                : readBody;
        if (operation == PutOperation) {
            const auto upload = QJsonDocument::fromJson(data->readAll()).object();
            uploads.append(upload);
            if (crossPoint) {
                // Both endpoints acknowledge a rewind, but only the explicit write stores it.
                const bool first = readBody == "{}";
                const auto previous = QJsonDocument::fromJson(readBody).object();
                const bool explicitWrite = request.url().path() == "/api/v1/progress";
                require(!first || request.url().path() == "/syncs/progress",
                        "First upload should preserve normal device sync");
                if (explicitWrite
                    || upload.value("percentage").toDouble()
                            >= previous.value("percentage").toDouble())
                    readBody = QJsonDocument(upload).toJson();
            }
            response = QJsonDocument(QJsonObject{ { "document", upload.value("document") } })
                               .toJson(QJsonDocument::Compact);
        }
        auto *reply =
                new test::KosyncReply(request, response, 200, QNetworkReply::NoError, this, true);
        replies.append(reply);
        return reply;
    }
};

struct RadioState
{
    std::function<void(bool)> answer;
    bool connected = false;
    int prepared = 0, cancelled = 0, released = 0;
};

class Radio final : public SyncNetwork
{
public:
    explicit Radio(std::shared_ptr<RadioState> state) : state(std::move(state)) { }

    bool connected() const override { return state->connected; }

    void prepare(bool, std::function<void(bool)> done) override
    {
        ++state->prepared;
        state->answer = std::move(done);
    }

    // Keep the answer to exercise a host completion already queued at cancellation.
    void cancel() override { ++state->cancelled; }

    void release() override { ++state->released; }

private:
    std::shared_ptr<RadioState> state;
};

Coordinator::Context context()
{
    Coordinator::Context result;
    result.document = QByteArray(32, 'b');
    result.local.position = "chapter-one";
    result.local.percentage = .2;
    return result;
}

void annotationDeadline(const QString &path, QJsonObject account)
{
    account["server_type"] = QStringLiteral("crosspoint");
    account["crosspoint_sync_v2"] = true;
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(account).toJson()) > 0,
            "write CrossPoint account");
    file.close();
    Http http;
    kosync::Client client(path, nullptr, &http);
    Coordinator owner(client, {}, context, {}, false);
    // The local annotation snapshot is still pending. No API request failed.
    owner.annotations = [](QObject *, auto) { };
    require(owner.start(Coordinator::Connection::Existing, false), "progress starts");
    http.finish(0);
    http.finish(1);
    auto *deadline = owner.findChild<QTimer *>("kosyncDeadline");
    require(deadline && deadline->interval() == 60000 && owner.busy(), "annotation deadline");
    deadline->stop();
    QMetaObject::invokeMethod(deadline, "timeout", Qt::DirectConnection);
    require(!owner.busy() && client.syncAnnotations() && !client.fallbackPending(),
            "local annotation timeout disabled CrossPoint");
}

void discoveryKeepsAuthenticationBudget(const QString &path)
{
    Http http;
    kosync::Client client(path, nullptr, &http);
    Coordinator owner(client, {}, {}, {}, false);
    bool signedIn = false;
    require(owner.login(
                    "https://server.test", "fixture", "password",
                    [&](const QString &error) { signedIn = error.isEmpty(); },
                    [](const QString &) {}),
            "start sign-in with discovery");
    http.finish(0);
    auto *deadline = owner.findChild<QTimer *>("kosyncDeadline");
    require(deadline && deadline->isActive(), "discovery has a deadline");
    // Stand in for time already spent discovering the server.
    deadline->start(1000);
    http.finish(1);
    require(http.replies.size() == 3 && deadline->interval() == 10000,
            "authentication gets its complete budget after discovery");
    http.finish(2);
    require(!signedIn && http.replies.size() == 4, "check annotations after authentication");
    QMetaObject::invokeMethod(deadline, "timeout", Qt::DirectConnection);
    http.finish(3);
    require(signedIn && !owner.busy(), "authentication completes after discovery");
}

void smartSync(const QString &path, QJsonObject account)
{
    account["automatic"] = false;
    account["manual_smart_sync"] = true;
    kosync::overrideAccount(account);
    Http http;
    http.readBody =
            R"({"progress":"another-place","percentage":0.1,"device":"Other","device_id":"other","timestamp":1})";
    kosync::Client client(path, nullptr, &http);
    auto current = context();
    Coordinator owner(client, {}, [&] { return current; }, {}, false);
    Coordinator::Compared finish;
    owner.comparePositions = [&](const QString &, Coordinator::Compared done) {
        finish = std::move(done);
    };
    const auto start = [&] {
        finish = {};
        const int request = http.replies.size();
        require(owner.start(Coordinator::Connection::Interactive, false), "smart sync starts");
        http.finish(request);
        require(owner.busy() && finish && http.uploads.isEmpty(),
                "the request stays active during comparison");
    };
    start();
    auto cancelled = finish;
    owner.cancel();
    start();
    cancelled(Coordinator::Order::LocalAhead);
    require(owner.busy() && http.uploads.isEmpty(), "a late comparison cannot upload");
    current.local.position = "another-chapter";
    finish(Coordinator::Order::LocalAhead);
    require(!owner.busy() && !owner.pendingProgress() && http.uploads.isEmpty(),
            "a position change invalidates the comparison");
    start();
    finish(Coordinator::Order::Same);
    require(!owner.busy() && !owner.pendingProgress() && http.uploads.isEmpty()
                    && !owner.needsSync(current.local.position),
            "different paths to the same position do not trigger a write or a jump");

    // Pick up where another reader stopped, read on, then tap sync again.
    current.local.position = "chapter-3";
    http.readBody =
            R"({"progress":"chapter-5","percentage":0.5,"device":"Other","device_id":"other","timestamp":2})";
    start();
    finish(Coordinator::Order::RemoteAhead);
    require(owner.smartJumpFrom("chapter-3") && !owner.smartJumpFrom("chapter-6")
                    && owner.candidate().position == "chapter-5" && http.uploads.isEmpty(),
            "a smart jump is valid only from the position compared");
    current.local.position = owner.candidate().position;
    owner.acceptRemote(current.local.position);
    current.local.position = "chapter-6";
    start();
    finish(Coordinator::Order::LocalAhead);
    require(http.uploads.size() == 1 && http.uploads.first().value("progress") == "chapter-6",
            "the next tap sends the later chapter in the same exchange");
    http.finish(http.replies.size() - 1);
    require(!owner.busy() && !owner.pendingProgress() && !owner.needsSync("chapter-6"),
            "the completed upload becomes the new baseline");
}

void wakeConnection(const QString &path)
{
    Http http;
    kosync::Client client(path, nullptr, &http);
    const auto radio = std::make_shared<RadioState>();
    int offline = 0;
    Coordinator owner(
            client, [radio] { return std::make_unique<Radio>(radio); }, context,
            [&](const Coordinator::Event &event) { offline += event.wakeNetworkUnavailable; },
            true);
    auto *retry = owner.findChild<QTimer *>("kosyncWakeRetry");
    auto *deadline = owner.findChild<QTimer *>("kosyncDeadline");
    require(retry && deadline, "Wake timers available");
    const auto fire = [](QTimer *timer) {
        timer->stop();
        QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
    };
    owner.start(Coordinator::Connection::Wake, true);
    const auto budget = deadline->id();
    for (int delay : { 500, 1500, 3000 }) {
        std::exchange(radio->answer, {})(false);
        require(owner.busy() && retry->isActive() && retry->interval() == delay
                        && radio->released == 0 && !owner.backgroundFailures(),
                "A transient wake failure must keep the original attempt alive");
        fire(retry);
        require(deadline->id() == budget, "Retry restarted the deadline");
    }
    std::exchange(radio->answer, {})(false);
    require(!owner.busy() && !retry->isActive() && radio->prepared == 4 && offline == 1
                    && owner.backgroundFailures() == 1 && radio->released == 1,
            "Wake exhaustion must count once and release Wi-Fi");
    owner.start(Coordinator::Connection::Wake, true);
    std::exchange(radio->answer, {})(false);
    fire(deadline);
    require(!retry->isActive() && !owner.busy() && offline == 2, "Wake deadline stops retry");
    owner.start(Coordinator::Connection::Wake, true);
    std::exchange(radio->answer, {})(false);
    owner.flush(true, {});
    require(!retry->isActive() && !owner.busy() && offline == 2 && http.replies.isEmpty(),
            "Returning to sleep cancels recovery");
    owner.start(Coordinator::Connection::Background, true);
    std::exchange(radio->answer, {})(false);
    require(!retry->isActive() && !owner.busy() && offline == 2,
            "Ordinary preparation stays single shot");

    const int released = radio->released;
    owner.start(Coordinator::Connection::Wake, true);
    fire(deadline);
    radio->connected = true;
    std::exchange(radio->answer, {})(true);
    require(!owner.busy() && radio->released == released && http.replies.isEmpty(),
            "Late wake success stays available without restarting the timed-out request");
    owner.start(Coordinator::Connection::Existing, true);
    owner.finishWakeRecovery();
    http.finish(0);
    require(radio->released == released, "Recovery must retain the radio through upload");
    http.finish(1);
    require(radio->released == released + 1, "Release after recovery");
    radio->connected = false;
    owner.start(Coordinator::Connection::Wake, true);
    fire(deadline);
    owner.finishWakeRecovery();
    require(radio->released == released + 2, "Release after the last offline check");
}

void backwardProgress(const QString &path, bool crossPoint)
{
    Http http;
    http.crossPoint = crossPoint;
    kosync::Client client(path, nullptr, &http);
    auto current = context();
    current.local.position = "half-way";
    current.local.percentage = .5;
    Coordinator owner(client, {}, [&] { return current; }, {}, false);
    initializeDiagnostics(path + ".diagnostics", true);
    pauseDiagnostics(false);
    QJsonObject read, sent;
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == "kosync-position-read")
            read = event;
        if (event.value("event") == "kosync-position-sending")
            sent = event;
    });
    owner.start(Coordinator::Connection::Existing, false);
    http.finish(0);
    http.finish(1);
    http.readBody = QJsonDocument(http.uploads.first()).toJson();
    current.local.position = "earlier-chapter";
    current.local.percentage = .25;
    owner.flush(true, {});
    http.finish(2);
    require(read.value("matches_previous_position").toBool()
                    && read.value("remote_fraction").toDouble() == .5
                    && read.value("local_fraction").toDouble() == .25
                    && read.value("decision") == "upload",
            "A backward move must upload even if the server still has 50 percent");
    require(http.uploads.size() == 2
                    && http.uploads.last().value("progress") == current.local.position
                    && http.uploads.last().value("percentage").toDouble() == .25
                    && sent.value("fraction").toDouble() == .25
                    && sent.value("same_position").toBool(),
            "Trace the position and fraction actually sent");
    http.finish(3);
    // The standard fixture deliberately keeps its stale record despite acknowledging the PUT.
    owner.start(Coordinator::Connection::Existing, false);
    http.finish(4);
    require(read.value("same_document").toBool()
                    && read.value("matches_previous_position") == QJsonValue(crossPoint)
                    && read.value("remote_fraction").toDouble() == (crossPoint ? .25 : .5)
                    && sent.value("crosspoint_replace") == QJsonValue(crossPoint)
                    && read.value("previous_upload_fraction").toDouble() == .25,
            "Detect the previous position on the next read after acknowledgement");
    const auto trace = QJsonDocument(read).toJson() + QJsonDocument(sent).toJson();
    require(!trace.contains(current.document) && !trace.contains("earlier-chapter")
                    && !trace.contains("half-way") && !trace.contains("fixture-device"),
            "Progress diagnostics must exclude identifiers and raw positions");
    owner.cancel();
    setDiagnosticObserver({});
    pauseDiagnostics(true);
}

void finalConnection(const QString &path)
{
    Http http;
    kosync::Client client(path, nullptr, &http);
    auto radio = std::make_shared<RadioState>();
    Coordinator owner(
            client, [radio] { return std::make_unique<Radio>(radio); }, context, {}, true);
    auto *deadline = owner.findChild<QTimer *>("kosyncDeadline");
    int done = 0;
    auto finish = [&] { ++done; };
    owner.flush(true, finish);
    owner.flush(false, finish, Coordinator::FinalNetwork::Reconnect);
    require(done == 2 && !radio->prepared && !owner.finalPending(),
            "Do not reconnect by default or when disabled");

    owner.flush(true, finish, Coordinator::FinalNetwork::Reconnect);
    require(owner.finalPending() && deadline->interval() == 10000 && radio->prepared == 1,
            "Offline final sync must include connection time in its deadline");
    auto late = std::exchange(radio->answer, {});
    deadline->stop();
    QMetaObject::invokeMethod(deadline, "timeout", Qt::DirectConnection);
    late(true);
    require(done == 3 && !owner.finalPending() && radio->released == 1 && http.replies.isEmpty(),
            "Late final connection should neither upload nor finish twice");

    owner.flush(true, finish, Coordinator::FinalNetwork::Reconnect);
    auto budget = deadline->id();
    radio->connected = true;
    std::exchange(radio->answer, {})(true);
    http.finish(0);
    require(deadline->id() == budget && radio->released == 1 && owner.finalPending(),
            "One deadline and radio lease cover the read and upload");
    http.finish(1);
    require(done == 4 && radio->released == 2 && !owner.finalPending() && http.uploads.size() == 1,
            "Successful final upload releases Wi-Fi once");

    owner.flush(true, finish, Coordinator::FinalNetwork::Reconnect);
    require(deadline->interval() == 2000 && radio->prepared == 2,
            "Already online retains short budget");
    owner.cancel();
    require(radio->released == 2 && done == 4, "Never release existing Wi-Fi");
}

void lateConnection(const QString &path)
{
    Http http;
    kosync::Client client(path, nullptr, &http);
    const auto radio = std::make_shared<RadioState>();
    int events = 0;
    auto owner = std::make_unique<Coordinator>(
            client, [radio] { return std::make_unique<Radio>(radio); }, context,
            [&](const Coordinator::Event &) { ++events; }, true);
    owner->start(Coordinator::Connection::Background, true);
    require(radio->prepared == 1 && owner->busy(), "Connection did not belong to the attempt");
    const auto first = radio->answer;
    require(!owner->start(Coordinator::Connection::Existing, false)
                    && !owner->login("https://127.0.0.1:9", "fixture", "fixture", {})
                    && radio->prepared == 1 && http.replies.isEmpty(),
            "A second operation replaced an attempt waiting for its connection");
    owner->cancel();
    const int cancelledEvents = events;
    first(true);
    require(!owner->busy() && http.replies.isEmpty() && events == cancelledEvents
                    && radio->released == 1,
            "A connection answer after cancellation resumed the old attempt");
    owner->start(Coordinator::Connection::Background, true);
    const auto second = radio->answer;
    owner.reset();
    const int destroyedEvents = events;
    second(true);
    require(http.replies.isEmpty() && events == destroyedEvents && radio->released == 2,
            "A connection answer outlived its coordinator");
}

void waitingRead(const QString &path, Coordinator::Readiness readiness, bool notifyReady = true)
{
    Http http;
    kosync::Client client(path, nullptr, &http);
    auto current = context();
    int completed = 0;
    Coordinator owner(
            client, {}, [&] { return current; },
            [&](const Coordinator::Event &event) {
                if (event.kind == Coordinator::EventKind::Completed)
                    ++completed;
            },
            false);
    owner.start(Coordinator::Connection::Existing, false);
    current.readiness = readiness;
    http.finish(0);
    require(owner.busy() && http.uploads.isEmpty(), "Unsettled reader accepted a fetched position");
    for (const auto *timer : owner.findChildren<QTimer *>()) {
        if (!timer->isActive())
            continue;
        require(timer->isSingleShot(), "Waiting for the reader left a repeating timer running");
        if (timer->objectName() != "kosyncDeadline") {
            require(readiness != Coordinator::Readiness::Hidden,
                    "Hidden reader kept a readiness timer");
            require(timer->interval() >= 1000, "Busy reader kept a fast readiness timer");
        }
    }
    current.local.position = "chapter-two";
    current.local.percentage = .6;
    current.readiness = Coordinator::Readiness::Ready;
    if (notifyReady) {
        owner.resume();
        require(http.uploads.size() == 1,
                "Reader readiness notification did not resume the upload");
    } else {
        await([&] { return http.uploads.size() == 1; });
    }
    require(http.uploads[0].value("progress") == "chapter-two" && http.replies.size() == 2,
            "A retained read repeated HTTP or uploaded the old local position");
    http.finish(1);
    require(completed == 1 && !owner.busy() && !owner.needsSync("chapter-two"),
            "Settled reading state did not complete its retained exchange");
}

// The reader's book details reach the upload only when the account opts in.
void documentMetadata(const QString &path, const QJsonObject &account)
{
    const auto upload = [&](bool optedIn) {
        auto opted = account;
        if (optedIn)
            opted["send_metadata"] = true;
        kosync::overrideAccount(opted);
        Http http;
        kosync::Client client(path, nullptr, &http);
        require(client.sendMetadata() == optedIn, "The account's metadata choice was not read");
        auto current = context();
        current.metadata = { "book.epub", "A Title", "An Author" };
        Coordinator owner(
                client, {}, [&] { return current; }, [](const Coordinator::Event &) {}, false);
        owner.start(Coordinator::Connection::Existing, false);
        http.finish(0);
        await([&] { return http.uploads.size() == 1; });
        http.finish(1);
        await([&] { return !owner.busy(); });
        return http.uploads.first();
    };
    require(!upload(false).contains("metadata"), "Document metadata was sent without opting in");
    const auto sent = upload(true).value("metadata").toObject();
    require(sent.value("filename") == "book.epub" && sent.value("title") == "A Title"
                    && sent.value("authors") == "An Author",
            "The reader's document metadata did not reach the upload");
    kosync::overrideAccount(account);
}

void observerLifetime(const QString &path)
{
    Http http;
    kosync::Client client(path, nullptr, &http);
    const auto radio = std::make_shared<RadioState>();
    std::unique_ptr<Coordinator> owner;
    owner = std::make_unique<Coordinator>(
            client, [radio] { return std::make_unique<Radio>(radio); }, context,
            [&](const Coordinator::Event &event) {
                if (event.kind == Coordinator::EventKind::Status)
                    owner->cancel();
            },
            true);
    require(owner->start(Coordinator::Connection::Background, true), "Attempt was not accepted");
    require(radio->prepared == 0 && http.replies.isEmpty() && !owner->busy(),
            "Cancellation from a status observer still prepared the connection");
    owner.reset();

    int events = 0;
    owner = std::make_unique<Coordinator>(
            client, SyncNetworkFactory{}, context, [&](const Coordinator::Event &) { ++events; },
            false);
    owner->start(Coordinator::Connection::Existing, false);
    await([&] { return http.replies.size() == 1; });
    const auto pending = http.replies[0];
    const int before = events;
    owner.reset();
    require(!client.busy() && pending->isFinished() && events == before,
            "Destroying a coordinator left its HTTP request or observer active");

    for (const bool destroy : { false, true }) {
        owner = std::make_unique<Coordinator>(
                client, SyncNetworkFactory{}, context,
                [&](const Coordinator::Event &event) {
                    if (event.kind == Coordinator::EventKind::Completed) {
                        if (destroy)
                            owner.reset();
                        else
                            owner->cancel();
                    }
                },
                false);
        const int first = http.replies.size();
        int finished = 0;
        owner->flush(true, [&] { ++finished; });
        http.finish(first);
        await([&] { return http.replies.size() == first + 2; });
        http.finish(first + 1);
        require((destroy ? !owner : !owner->busy()) && finished == 0 && !client.busy(),
                "Final completion called back after its observer cancelled or destroyed it");
        owner.reset();
    }
}

enum class OlderUpload { Complete, Timeout, Cancel };

void finalUpload(const QString &path, OlderUpload action)
{
    Http http;
    kosync::Client client(path, nullptr, &http);
    const auto radio = std::make_shared<RadioState>();
    auto current = context();
    QVector<Coordinator::Event> completions;
    Coordinator owner(
            client, [radio] { return std::make_unique<Radio>(radio); }, [&] { return current; },
            [&](const Coordinator::Event &event) {
                if (event.kind == Coordinator::EventKind::Completed)
                    completions.append(event);
            },
            true);
    owner.start(Coordinator::Connection::Background, true);
    radio->connected = true;
    radio->answer(true);
    await([&] { return http.replies.size() == 1; });
    const auto originalRead = http.replies[0];
    radio->answer(true);
    require(http.replies.size() == 1 && !originalRead->isFinished(),
            "A repeated connection answer replaced the active read");
    http.finish(0);
    await([&] { return http.uploads.size() == 1; });
    const auto oldUpload = http.replies[1];
    current.local.position = "last-position";
    current.local.percentage = .9;
    current.readiness = Coordinator::Readiness::Hidden;
    current.queueSyncTime = true;
    int done = 0;
    owner.flush(true, [&] { ++done; });
    auto *deadline = owner.findChild<QTimer *>("kosyncDeadline");
    require(deadline && deadline->isActive() && deadline->interval() == 2000 && owner.finalPending()
                    && !oldUpload->isFinished() && http.replies.size() == 2 && done == 0
                    && radio->released == 0,
            "Final handoff aborted or overlapped the older upload");
    if (action == OlderUpload::Cancel) {
        owner.cancel();
        require(!deadline->isActive() && !owner.finalPending() && !owner.busy()
                        && oldUpload->isFinished() && radio->released == 1
                        && http.replies.size() == 2 && done == 0 && completions.isEmpty(),
                "Cancelled handoff started a final exchange or notified completion");
        return;
    }
    if (action == OlderUpload::Timeout) {
        deadline->stop();
        QMetaObject::invokeMethod(deadline, "timeout", Qt::DirectConnection);
        require(done == 1 && !owner.finalPending() && !owner.busy() && http.replies.size() == 2
                        && oldUpload->isFinished() && radio->released == 1,
                "Final deadline failed to cancel the old upload and release its connection");
        require(completions.size() == 1 && completions[0].finalUpload
                        && completions[0].message == strings::get("kosync.timeout_error"),
                "Final deadline lost its outcome");
        return;
    }
    http.finish(1);
    await([&] { return http.replies.size() == 3; });
    require(done == 0 && completions.isEmpty() && radio->released == 0,
            "Older upload completed the final handoff too early");
    http.finish(2);
    await([&] { return http.uploads.size() == 2; });
    require(http.uploads[1].value("progress") == "last-position",
            "Final upload did not use the handoff position");
    http.finish(3);
    require(done == 1 && !owner.busy() && !owner.finalPending() && radio->released == 1
                    && completions.size() == 1 && completions[0].finalUpload
                    && !owner.needsSync("last-position"),
            "Final handoff did not complete exactly once");
}

void finalDuringRead(const QString &path)
{
    Http http;
    kosync::Client client(path, nullptr, &http);
    auto current = context();
    const auto radio = std::make_shared<RadioState>();
    Coordinator owner(
            client, [radio] { return std::make_unique<Radio>(radio); }, [&] { return current; }, {},
            true);
    owner.start(Coordinator::Connection::Background, true);
    radio->connected = true;
    radio->answer(true);
    await([&] { return http.replies.size() == 1; });
    const auto oldRead = http.replies[0];
    current.local.position = "last-position";
    current.readiness = Coordinator::Readiness::Hidden;
    int done = 0;
    owner.flush(true, [&] { ++done; });

    require(oldRead->isFinished() && http.replies.size() == 2 && radio->released == 0,
            "Final sync waited for an older read while the reader was hiding");
    http.finish(1);
    require(http.uploads.size() == 1 && http.uploads[0].value("progress") == "last-position"
                    && done == 0,
            "Final sync did not upload the handoff position");
    http.finish(2);
    require(done == 1 && !owner.busy() && !owner.finalPending() && radio->released == 1,
            "Final sync did not finish and release its connection");
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    require(directory.isValid(), "Coordinator fixture directory unavailable");
    const QJsonObject account{ { "schema", 1 },
                               { "server", "https://127.0.0.1:9" },
                               { "username", "fixture" },
                               { "key", QString(32, 'a') },
                               { "device_id", "fixture-device" },
                               { "automatic", true } };
    kosync::overrideAccount(account);
    const auto path = directory.filePath("account.json");
    backwardProgress(path, false);
    auto crossPoint = account;
    crossPoint["server_system"] = "crosspoint";
    crossPoint["crosspoint_sync_v2"] = false;
    kosync::overrideAccount(crossPoint);
    backwardProgress(path, true);
    kosync::overrideAccount(account);
    lateConnection(path);
    finalConnection(path);
    wakeConnection(path);
    waitingRead(path, Coordinator::Readiness::Hidden);
    waitingRead(path, Coordinator::Readiness::Waiting);
    waitingRead(path, Coordinator::Readiness::Waiting, false);
    documentMetadata(path, account);
    observerLifetime(path);
    finalUpload(path, OlderUpload::Complete);
    finalUpload(path, OlderUpload::Timeout);
    finalUpload(path, OlderUpload::Cancel);
    finalDuringRead(path);
    smartSync(path, account);
    kosync::overrideAccount({});
    annotationDeadline(path, account);
    discoveryKeepsAuthenticationBudget(directory.filePath("discovery.json"));
    std::puts(
            "PASS: book-scoped sync attempts own late replies, readiness and final upload handoffs");
}
