#include "sync/sync_coordinator.h"
#include "support/strings.h"
#include "check.h"
#include "kosync_reply.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>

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
    lateConnection(path);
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
