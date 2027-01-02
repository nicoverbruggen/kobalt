#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include "sync/kosync.h"
#include "support/strings.h"
#include "support/diagnostics.h"
#include "check.h"
#include "kosync_reply.h"
#include "kosync_server.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QNetworkReply>
#include <QHostAddress>
#include <QSemaphore>
#include <QSslCertificate>
#include <QSslError>
#include <QSslConfiguration>
#include <QTemporaryDir>
#include <QTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUuid>
#include <cstring>
#include <limits>
#include <atomic>

using namespace kobalt;

namespace {
using Reply = test::KosyncReply;

class Network final : public QNetworkAccessManager
{
public:
    QByteArray response = "{}", payload;
    int status = 200, calls = 0, failures = 0;
    bool held = false, hostile = false;
    QNetworkReply::NetworkError transportError = QNetworkReply::ConnectionRefusedError;
    QNetworkRequest last;
    QHash<QString, QPair<int, QByteArray>> pages;
    QList<QNetworkRequest> probes;
    QList<QNetworkRequest> bookmarkProbes;
    QByteArray bookmarkPage;
    int bookmarkStatus = 404;
    QPointer<QNetworkReply> lastReply;
    Operation operation = GetOperation;

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request,
                                 QIODevice *data) override
    {
        if (request.rawHeader("Accept") == "text/html") {
            probes.push_back(request);
            const auto page = pages.value(request.url().path(), qMakePair(404, QByteArray()));
            return new Reply(request, page.second, page.first, QNetworkReply::NoError, this);
        }
        if (request.url().path().endsWith("/api/v1/bookmarks/" + QString(32, '0'))) {
            bookmarkProbes.push_back(request);
            return new Reply(request, bookmarkPage, bookmarkStatus, QNetworkReply::NoError, this);
        }
        ++calls;
        last = request;
        operation = op;
        payload = data ? data->readAll() : QByteArray();
        const auto error = failures > 0 ? (--failures, transportError) : QNetworkReply::NoError;
        auto *reply = new Reply(request, response, status, error, this, held);
        if (hostile)
            reply->hostileMetadata();
        lastReply = reply;
        return lastReply;
    }
};

void wait(kosync::Client &client, int timeout = 1000)
{
    QEventLoop loop;
    QTimer tick, deadline;
    QObject::connect(&tick, &QTimer::timeout, &loop, [&] {
        if (!client.busy())
            loop.quit();
    });
    QObject::connect(&deadline, &QTimer::timeout, &loop,
                     [] { require(false, "KOsync request timed out"); });
    tick.start(1);
    deadline.start(timeout);
    if (client.busy())
        loop.exec();
}

void save(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
            "write account fixture");
}

void drainEvents(int milliseconds = 60)
{
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

QHostInfo resolvedHost(const QString &host)
{
    QHostInfo result;
    result.setHostName(host);
    result.setAddresses({ QHostAddress::LocalHost });
    return result;
}

void lookupChecks(const QString &path)
{
    {
        QSemaphore started, release, finished;
        std::atomic<bool> stallNext{ true };
        std::atomic<int> lookups{ 0 };
        kosync::HostLookup lookup([&](const QString &host) {
            ++lookups;
            if (stallNext.exchange(false)) {
                started.release();
                release.acquire();
                finished.release();
            }
            return resolvedHost(host);
        });
        Network network;
        network.response = R"({"authorized":"OK"})";
        kosync::Client client(path, nullptr, &network, &lookup);
        int callbacks = 0;
        QString error;
        const auto done = [&](QString result) {
            error = result;
            ++callbacks;
        };
        const auto recover = [&](int previousHttpCalls, int previousLookups, bool expectError) {
            require(started.tryAcquire(1, 1000), "first DNS lookup is blocked");
            wait(client, 2500);
            require(network.calls == previousHttpCalls + 1 && lookups == previousLookups + 2,
                    "one sync call recovers through a fresh DNS lookup and sends HTTP once");
            require(error.isEmpty() != expectError, "DNS recovery preserves the HTTP result");
            release.release();
            require(finished.tryAcquire(1, 1000), "release the abandoned first lookup");
            drainEvents();
            require(network.calls == previousHttpCalls + 1,
                    "late DNS completion cannot replay HTTP");
        };
        client.login("https://fixture.invalid", "reader", "secret", done);
        recover(0, 0, false);
        require(callbacks == 1, "sign-in completes once after automatic DNS recovery");
        const QByteArray document(32, 'a');
        network.response = "{}";
        stallNext.store(true);
        client.pull(document, [&](kosync::Progress, QString result) { done(result); }, false);
        recover(1, 2, false);
        require(callbacks == 2, "manual pull recovers even when HTTP retries are disabled");
        network.response = "{\"document\":\"" + document + "\"}";
        network.failures = 1;
        stallNext.store(true);
        client.push(document, { "local", {}, {}, 0.5 }, {}, done);
        recover(2, 4, true);
        require(callbacks == 3 && network.operation == QNetworkAccessManager::PutOperation,
                "upload DNS recovery does not enable replay after an HTTP transport failure");
    }
    {
        QSemaphore started, release, finished;
        kosync::HostLookup lookup([&](const QString &host) {
            started.release();
            release.acquire();
            const auto result = resolvedHost(host);
            finished.release();
            return result;
        });
        Network network;
        kosync::Client client(path, nullptr, &network, &lookup);
        int callbacks = 0;
        client.pull(QByteArray(32, 'a'), [&](kosync::Progress, QString) { ++callbacks; }, false);
        require(started.tryAcquire(1, 1000), "first lookup started before cancellation test");
        drainEvents(1150);
        require(started.tryAcquire(1, 1000) && client.busy() && network.calls == 0,
                "second lookup starts within the same busy request before HTTP");
        client.cancel();
        require(!client.busy(), "cancellation stops the second DNS subattempt immediately");
        release.release(2);
        require(finished.tryAcquire(2, 1000), "release both cancelled DNS subattempts");
        drainEvents();
        require(callbacks == 0 && network.calls == 0,
                "neither lookup can dispatch HTTP after cancellation");
    }
    {
        QSemaphore started, release, finished;
        std::atomic<int> calls{ 0 };
        int callbacks = 0;
        const auto blocked = [&](const QString &host) {
            ++calls;
            started.release();
            release.acquire();
            const auto result = resolvedHost(host);
            finished.release();
            return result;
        };
        auto first = std::make_unique<kosync::HostLookup>(blocked);
        auto second = std::make_unique<kosync::HostLookup>(blocked);
        first->start("fixture.invalid", 1000, [&](QHostInfo) { ++callbacks; });
        second->start("fixture.invalid", 1000, [&](QHostInfo) { ++callbacks; });
        require(started.tryAcquire(2, 1000), "two independent DNS lookups can run");
        QElapsedTimer closing;
        closing.start();
        first.reset();
        second.reset();
        require(closing.elapsed() < 100, "destroying readers does not wait for blocked DNS");
        kosync::HostLookup saturated(blocked);
        bool rejected = false;
        saturated.start("fixture.invalid", 1000,
                        [&](QHostInfo result) { rejected = result.error() != QHostInfo::NoError; });
        require(!rejected && saturated.busy(), "pool saturation completes asynchronously");
        drainEvents();
        require(rejected && calls == 2,
                "cancelled running lookups still count toward the process limit");
        release.release(2);
        require(finished.tryAcquire(2, 1000), "release both cancelled resolver calls");
        drainEvents();
        require(callbacks == 0, "destroyed lookups never deliver late callbacks");
    }
    {
        QSemaphore started, release;
        std::atomic<int> calls{ 0 };
        kosync::HostLookup lookup([&](const QString &host) {
            if (++calls == 1) {
                started.release();
                release.acquire();
            }
            return resolvedHost(host);
        });
        Network network;
        network.response = R"({"authorized":"OK"})";
        auto client = std::make_unique<kosync::Client>(path, nullptr, &network, &lookup);
        int callbacks = 0;
        client->login("https://fixture.invalid/prefix", "reader", "secret",
                      [&](QString) { ++callbacks; });
        require(client->busy() && network.calls == 0, "DNS is busy before HTTP starts");
        require(started.tryAcquire(1, 1000), "first client lookup started");
        client->cancel();
        require(!client->busy(), "cancellation immediately clears the lookup phase");
        client->login("https://fixture.invalid/prefix", "reader", "secret", [&](QString error) {
            require(error.isEmpty(), "a fresh lookup can bypass the cancelled lookup");
            ++callbacks;
        });
        wait(*client);
        require(callbacks == 1 && network.calls == 1
                        && network.last.url() == QUrl("https://fixture.invalid/prefix/users/auth"),
                "fresh DNS preserves the HTTPS authority and URL prefix");
        release.release();
        drainEvents();
        require(callbacks == 1 && network.calls == 1,
                "cancelled DNS cannot start a stale HTTP request");
        client->login("https://127.0.0.1/prefix", "reader", "secret",
                      [&](QString) { ++callbacks; });
        wait(*client);
        require(calls == 2, "numeric addresses bypass DNS workers");
    }
    {
        QSemaphore started, release, finished;
        kosync::HostLookup lookup([&](const QString &host) {
            started.release();
            release.acquire();
            const auto result = resolvedHost(host);
            finished.release();
            return result;
        });
        Network network;
        auto client = std::make_unique<kosync::Client>(path, nullptr, &network, &lookup);
        int callbacks = 0;
        client->login("https://fixture.invalid", "reader", "secret", [&](QString) { ++callbacks; });
        require(started.tryAcquire(1, 1000), "client destruction test has a running resolver");
        client.reset();
        release.release();
        require(finished.tryAcquire(1, 1000), "resolver returned after client destruction");
        drainEvents();
        require(callbacks == 0 && network.calls == 0 && !lookup.busy(),
                "client destruction suppresses DNS and HTTP completion");
    }
    {
        QSemaphore started, release, finished;
        kosync::HostLookup lookup([&](const QString &host) {
            started.release();
            release.acquire();
            const auto result = resolvedHost(host);
            finished.release();
            return result;
        });
        bool timedOut = false;
        lookup.start("fixture.invalid", 40,
                     [&](QHostInfo result) { timedOut = result.error() != QHostInfo::NoError; });
        require(started.tryAcquire(1, 1000), "deadline test started resolver");
        drainEvents(100);
        require(timedOut && !lookup.busy(), "lookup deadline returns without waiting for libc");
        release.release();
        require(finished.tryAcquire(1, 1000), "release timed out resolver");
        drainEvents();
    }
}

int liveServer(const QString &server, const QString &certificate, bool crossPoint = false)
{
    const auto url = kosync::serverUrl(server);
    require(!url.isEmpty() && (url.host() == "localhost" || url.host() == "127.0.0.1"),
            "integration accounts may only be created on localhost");
    const auto certificates = QSslCertificate::fromPath(certificate);
    require(certificates.size() == 1, "load the local server certificate");
    auto ssl = QSslConfiguration::defaultConfiguration();
    auto authorities = ssl.caCertificates();
    authorities.append(certificates);
    ssl.setCaCertificates(authorities);
    QSslConfiguration::setDefaultConfiguration(ssl);

    QTemporaryDir profile;
    require(profile.isValid(), "create integration profiles");
    const auto username = "fixture-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString password = "local-fixture-password";
    QJsonObject registration;
    registration["username"] = username;
    registration["password"] = QString::fromLatin1(
            QCryptographicHash::hash(password.toUtf8(), QCryptographicHash::Md5).toHex());
    QNetworkAccessManager network;
    QNetworkRequest request(QUrl(server + "/users/create"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Accept", "application/vnd.koreader.v1+json");
    auto *reply = network.post(request, QJsonDocument(registration).toJson(QJsonDocument::Compact));
    QEventLoop registrationLoop;
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, reply, &QNetworkReply::abort);
    QObject::connect(reply, &QNetworkReply::finished, &registrationLoop, &QEventLoop::quit);
    deadline.start(10000);
    registrationLoop.exec();
    require(reply->error() == QNetworkReply::NoError
                    && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 201,
            qPrintable("register a local fixture account: " + reply->errorString()));
    reply->deleteLater();

    kosync::Client first(profile.path() + "/first.json"), second(profile.path() + "/second.json");
    first.setDefaultDeviceName("Kobo Clara BW (Kobalt)");
    require(first.setDeviceName("Kitchen Kobo"), "save local fixture device name");
    QString error;
    const auto done = [&](QString value) { error = value; };
    first.login(server, username, password, done);
    wait(first, 12000);
    require(error.isEmpty() && first.signedIn(), qPrintable("real HTTPS login: " + error));
    second.login(server, username, password, done);
    wait(second, 12000);
    require(error.isEmpty() && second.deviceId() != first.deviceId(),
            "second reader has its own device identity");
    const QByteArray document("900150983cd24fb0d6963f7d28e17f72");
    kosync::Progress received;
    const auto pulled = [&](kosync::Progress value, QString failure) {
        received = value;
        error = failure;
    };
    first.pull(document, pulled);
    wait(first, 12000);
    require(error.isEmpty() && !received.found,
            qPrintable("new account has no reading progress: " + error));
    kosync::Progress progress{ "/body/DocFragment[2]/body/p[3]/text().0", {}, {}, 0.42 };
    const auto earlier = progress;
    first.push(document, progress, {}, done);
    wait(first, 12000);
    require(error.isEmpty(), qPrintable("send reading progress: " + error));
    second.pull(document, pulled);
    wait(second, 12000);
    require(error.isEmpty() && received.found && received.position == progress.position
                    && received.percentage == progress.percentage
                    && received.deviceId == first.deviceId() && received.timestamp > 0
                    && received.device == "Kitchen Kobo",
            "second reader receives the exact position and server timestamp");
    kosync::Reconciler reconciliation;
    require(reconciliation.observe(received, progress.position, first.deviceId())
                    == kosync::Reconciler::Action::Current,
            "first reader recognizes its saved position");
    progress.position = "/body/DocFragment[5]/body/p[7]/text().0";
    progress.percentage = 0.73;
    second.push(document, progress, {}, done);
    wait(second, 12000);
    require(error.isEmpty(), "second reader advances the publication");
    first.pull(document, pulled);
    wait(first, 12000);
    require(error.isEmpty() && received.position == progress.position
                    && received.deviceId == second.deviceId(),
            "first reader observes progress from the second reader");
    require(reconciliation.observe(received, "/body/DocFragment[2]/body/p[3]/text().0",
                                   first.deviceId())
                    == kosync::Reconciler::Action::Choose,
            "real remote progress requires a choice before local overwrite");
    if (crossPoint) {
        first.push(document, earlier, {}, done, received);
        wait(first, 12000);
        require(error.isEmpty(), "CrossPoint acknowledges the standard rewind");
        second.pull(document, pulled);
        wait(second, 12000);
        require(error.isEmpty() && received.position == progress.position,
                "The standard acknowledgement did not move the book backwards");
        require(first.setServerType(kosync::ServerType::CrossPoint), "select CrossPoint");
        first.push(document, earlier, {}, done, received);
        wait(first, 12000);
        require(error.isEmpty(), "explicit CrossPoint rewind");
        second.pull(document, pulled);
        wait(second, 12000);
        require(error.isEmpty() && received.position == earlier.position
                        && received.percentage == earlier.percentage
                        && received.deviceId == first.deviceId(),
                "The other reader receives the earlier chapter");
    }
    kosync::Client rejected(profile.path() + "/rejected.json");
    rejected.login(server, username, "wrong-password", done);
    wait(rejected, 12000);
    require(!error.isEmpty() && !rejected.signedIn(), "real server rejects invalid credentials");
    return 0;
}
} // namespace

// Failure categories and guidance must survive hostile network text without disclosing it.
const kosync::HttpHeaders proxyHeaders{ { "CF-Access-Client-Id", "proxy-id" },
                                        { "CF-Access-Client-Secret", "proxy-secret" },
                                        { "X-Extra", "third-value" } };

bool hasProxyHeaders(const QNetworkRequest &request)
{
    return request.rawHeader("X-Extra") == "third-value"
            && request.rawHeader("CF-Access-Client-Id") == "proxy-id"
            && request.rawHeader("CF-Access-Client-Secret") == "proxy-secret"
            && request.attribute(QNetworkRequest::RedirectPolicyAttribute)
            == QNetworkRequest::ManualRedirectPolicy;
}

void failureChecks(const QString &path)
{
    Network network;
    network.response = R"({"authorized":"OK"})";
    kosync::Client client(path, nullptr, &network);
    QString error;
    auto done = [&](QString value) { error = value; };
    client.login("https://fixture.invalid/private-prefix", "PRIVATE-SENTINEL", "PRIVATE-SENTINEL",
                 done, {}, kosync::ServerType::Standard, kosync::Client::Login::Direct,
                 proxyHeaders);
    require(kosync::networkInUse(0),
            "an active KOSync request holds the native Wi-Fi idle correction");
    wait(client);
    require(!kosync::networkInUse(0) && kosync::networkInUse(120000),
            "a completed KOSync request starts a fresh native Wi-Fi idle window");
    require(error.isEmpty(), "diagnostic fixture signs in");
    const QByteArray document(32, 'b');
    const kosync::Progress progress{ "PRIVATE-SENTINEL", "PRIVATE-SENTINEL", "PRIVATE-SENTINEL",
                                     0.5 };
    QByteArray records;
    QJsonObject lastFailure, tlsFailure;
    setDiagnosticObserver([&](const QJsonObject &entry) {
        records += QJsonDocument(entry).toJson(QJsonDocument::Compact);
        if (entry.value("event") == "kosync-failure")
            lastFailure = entry;
        if (entry.value("event") == "kosync-tls-errors")
            tlsFailure = entry;
    });
    network.hostile = true;
    const auto check = [&](const char *code, const char *phase) {
        require(error == strings::get(code),
                "failure gives the appropriate troubleshooting message");
        require(lastFailure.value("code").toString() == code
                        && lastFailure.value("phase").toString() == phase,
                "failure logs its stable category and safe request phase");
        require(lastFailure.value("guidance").toString() == error,
                "failure log includes actionable fixed guidance");
        require(!records.contains("third-value") && !records.contains("proxy-secret")
                        && !records.contains("proxy-id") && !records.contains("PRIVATE-SENTINEL")
                        && !records.contains("private-prefix") && !records.contains(document)
                        && !records.contains(client.deviceId().toUtf8())
                        && !records.contains("fixture.invalid")
                        && !records.contains("elsewhere.invalid")
                        && !records.contains(QCryptographicHash::hash("PRIVATE-SENTINEL",
                                                                      QCryptographicHash::Md5)
                                                     .toHex()),
                "diagnostics omit credentials, hashes, paths, redirects, bodies and identities");
    };
    for (const auto &pair :
         { std::make_pair(QNetworkReply::HostNotFoundError, "kosync.dns_error"),
           std::make_pair(QNetworkReply::ConnectionRefusedError, "kosync.connection_refused"),
           std::make_pair(QNetworkReply::RemoteHostClosedError, "kosync.connection_closed"),
           std::make_pair(QNetworkReply::SslHandshakeFailedError, "kosync.tls_error"),
           std::make_pair(QNetworkReply::TimeoutError, "kosync.timeout_error"),
           std::make_pair(QNetworkReply::OperationCanceledError, "kosync.interrupted"),
           std::make_pair(QNetworkReply::UnknownNetworkError, "kosync.network_error") }) {
        network.transportError = pair.first;
        network.failures = 1;
        client.pull(
                document,
                [&](kosync::Progress value, QString failure) {
                    require(!value.found, "transport failure cannot supply progress");
                    done(failure);
                },
                false);
        wait(client);
        check(pair.second, "read-position");
    }
    for (const auto &pair :
         { std::make_pair(401, "kosync.auth_error"), std::make_pair(403, "kosync.forbidden"),
           std::make_pair(404, "kosync.route_error"), std::make_pair(405, "kosync.route_error"),
           std::make_pair(302, "kosync.redirect_error"), std::make_pair(429, "kosync.rate_limited"),
           std::make_pair(503, "kosync.server_error"), std::make_pair(204, "kosync.http_error") }) {
        network.status = pair.first;
        network.response = "PRIVATE-SENTINEL";
        // Qt reports both HTTP status and a network error for server rejection.
        network.transportError = QNetworkReply::ContentAccessDenied;
        network.failures = pair.first >= 400 ? 1 : 0;
        const int before = network.calls;
        client.push(document, progress, {}, done);
        wait(client);
        require(network.calls == before + 1,
                "HTTP failures never replay an upload or redirect credentials");
        check(pair.second, "upload-position");
    }
    network.status = 404;
    network.response = R"({"status":"not found","secret":"PRIVATE-SENTINEL"})";
    client.pull(document, [&](kosync::Progress, QString value) { done(value); });
    wait(client);
    check("kosync.route_error", "read-position");
    network.status = 200;
    for (const auto &body : { QByteArray("<html>PRIVATE-SENTINEL</html>"),
                              QByteArray(R"({"authorized":123,"secret":"PRIVATE-SENTINEL"})") }) {
        network.response = body;
        client.login("https://fixture.invalid/private-prefix", "PRIVATE-SENTINEL",
                     "PRIVATE-SENTINEL", done);
        wait(client);
        check("kosync.invalid_response", "sign-in");
    }
    network.response = R"({"authorized":"PRIVATE-SENTINEL"})";
    client.login("https://fixture.invalid/private-prefix", "PRIVATE-SENTINEL", "PRIVATE-SENTINEL",
                 done);
    wait(client);
    check("kosync.invalid_response", "sign-in");
    network.status = 401;
    network.response = QByteArray(17000, 'x') + "PRIVATE-SENTINEL";
    client.login("https://fixture.invalid/private-prefix", "PRIVATE-SENTINEL", "PRIVATE-SENTINEL",
                 done);
    wait(client);
    check("kosync.auth_error", "sign-in");
    network.status = 200;
    network.response = R"({"document":"PRIVATE-SENTINEL"})";
    client.push(document, progress, {}, done);
    wait(client);
    check("kosync.invalid_response", "upload-position");
    {
        kosync::HostLookup lookup([](const QString &) {
            QHostInfo result;
            result.setError(QHostInfo::HostNotFound);
            result.setErrorString("PRIVATE-SENTINEL");
            return result;
        });
        Network resolverNetwork;
        kosync::Client resolving(path, nullptr, &resolverNetwork, &lookup);
        resolving.pull(document, [&](kosync::Progress, QString value) { done(value); }, false);
        wait(resolving);
        check("kosync.dns_error", "read-position");
        require(resolverNetwork.calls == 0 && !lookup.timedOut(),
                "a resolver error stays distinct from a lookup deadline and sends no credentials");
    }
    network.response = QByteArray(17000, 'x') + "PRIVATE-SENTINEL";
    client.push(document, progress, {}, done);
    wait(client);
    check("kosync.response_too_large", "upload-position");
    network.response = "{}";
    network.held = true;
    client.push(document, progress, {}, done);
    QList<QSslError> certificateErrors;
    for (int i = 0; i < 40; ++i)
        certificateErrors.append(QSslError(QSslError::HostNameMismatch));
    network.lastReply->sslErrors(certificateErrors);
    require(tlsFailure.value("codes").toArray().size() == 16
                    && tlsFailure.value("omitted").toInt() == 24
                    && tlsFailure.value("phase").toString() == "upload-position",
            "TLS diagnostics retain bounded numeric codes and the safe request phase");
    const auto timers = network.lastReply->findChildren<QTimer *>();
    require(timers.size() == 1, "request has one bounded deadline timer");
    QMetaObject::invokeMethod(timers.first(), "timeout", Qt::DirectConnection);
    check("kosync.timeout_error", "upload-position");
    error = "unchanged";
    lastFailure = {};
    client.push(document, progress, {}, done);
    client.cancel();
    drainEvents();
    require(error == "unchanged" && lastFailure.isEmpty() && !client.busy(),
            "intentional cancellation has no failure callback or failure event");
    setDiagnosticObserver({});
}

void grimmoryChecks(const QString &path)
{
    Network network;
    kosync::Client client(path, nullptr, &network);
    QString error;
    auto done = [&](QString value) { error = value; };
    network.response = R"({"username":"reader"})";
    client.login("https://sync.example/api/koreader", "reader", "secret", done);
    wait(client);
    require(error.isEmpty() && client.signedIn(), "Grimmory authorizes the requested username");
    error = "unchanged";
    network.response = R"({"username":"reader","authorized":"OK"})";
    client.login("https://sync.example/api/koreader", "reader", "secret", done);
    wait(client);
    require(error.isEmpty(), "An authorization can also echo the requested username");
    kosync::Progress parsed;
    auto progress =
            QJsonDocument::fromJson(
                    R"({"document":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","progress":null,"percentage":null,"timestamp":null,"device":"Grimmory","device_id":"Grimmory"})")
                    .object();
    require(kosync::parseProgress(progress, &parsed) && !parsed.found,
            "a Grimmory row without KOSync state is absent progress");
    progress["percentage"] = 0.5;
    require(!kosync::parseProgress(progress, &parsed),
            "percentage-only remote progress must not be silently overwritten");
    progress["progress"] = "/body/DocFragment[1]/body/p[1].0";
    require(kosync::parseProgress(progress, &parsed) && parsed.found && parsed.timestamp == 0,
            "a null optional timestamp does not invalidate a usable position");
    for (const auto &body : { QByteArray(R"({"username":"another"})"),
                              QByteArray(R"({"username":"another","authorized":"OK"})"),
                              QByteArray(R"({"username":"reader","authorized":"NO"})"),
                              QByteArray(R"({"username":123})") }) {
        network.response = body;
        error.clear();
        client.login("https://sync.example/api/koreader", "reader", "secret", done);
        wait(client);
        require(!error.isEmpty(), "incorrect or contradictory authorization is rejected");
    }
    const QByteArray digest(32, 'a');
    const kosync::Progress local{ "/body/DocFragment[1]/body/p[1].0", {}, {}, 0.25 };
    network.response = R"({"status":"progress updated"})";
    client.push(digest, local, {}, done);
    wait(client);
    require(error.isEmpty(), "Grimmory acknowledges an upload without echoing its document");
    for (const auto &body : { QByteArray(R"({"status":"progress updated","document":"wrong"})"),
                              QByteArray(R"({"status":"not found"})"),
                              QByteArray(R"({"status":"progress updated","error":"failed"})") }) {
        network.response = body;
        client.push(digest, local, {}, done);
        wait(client);
        require(!error.isEmpty(), "ambiguous upload acknowledgements are rejected");
    }
}

// Checks progress reconciliation, document identity, matching modes, accounts, the schedule, responses, read retries and hostname lookups.
namespace {
void detectSavedAccounts()
{
    QTemporaryDir dir;
    require(dir.isValid(), "create an isolated account directory");

    struct Setup
    {
        const char *endpoint, *page, *html, *system, *label;
    };

    const Setup setups[] = {
        { "/books/api/koreader", "/books/", "<title>Grimmory</title>", "grimmory",
          "kosync.system_grimmory" },
        { "/books/api/v1/koreader", "/books/", "<title>BookOrbit</title>", "bookorbit",
          "kosync.system_bookorbit" },
        { "/books/kosync", "/books/kosync", "<code>cwasync.koplugin</code>", "cwa",
          "kosync.system_cwa" },
    };
    for (const auto &setup : setups) {
        const auto path = dir.filePath(setup.system);
        const QJsonObject original{ { "schema", 1 },
                                    { "server",
                                      QStringLiteral("https://books.example") + setup.endpoint },
                                    { "username", "reader" },
                                    { "key", QString(32, 'a') },
                                    { "device_id", "existing-device" },
                                    { "automatic", false } };
        require(storage::writeJson(path, original), "save an account from a previous release");
        Network http;
        http.pages.insert(setup.page, qMakePair(200, QByteArray(setup.html)));
        kosync::Client client(path, nullptr, &http);
        require(client.signedIn()
                        && client.serverSystemLabel() == strings::get("kosync.system_compatible"),
                "existing accounts are available before discovery");

        if (setup.system == QByteArray("grimmory")) {
            http.pages[setup.page].first = 503;
            QEventLoop failed;
            client.detectSavedServer(
                    [](const QString &) { require(false, "failed probe labeled"); },
                    [&] { failed.quit(); });
            QTimer::singleShot(1000, &failed, &QEventLoop::quit);
            failed.exec();
            require(http.bookmarkProbes.size() == 1, "unknown server checked for bookmarks");
            require(http.probes.size() == 1, "the initial discovery attempt ran");
            http.pages[setup.page].first = 200;
            http.probes.clear();
        }

        QEventLoop loop;
        QString label;
        QTimer::singleShot(1000, &loop, &QEventLoop::quit);
        client.detectSavedServer([&](const QString &result) {
            label = result;
            loop.quit();
        });
        client.detectSavedServer([](const QString &) { require(false, "duplicate discovery"); });
        require(!client.busy(), "saved-account detection leaves progress sync available");
        http.response = "{}";
        bool pulled = false;
        client.pull(QByteArray(32, 'b'),
                    [&](kosync::Progress, const QString &error) { pulled = error.isEmpty(); });
        loop.exec();
        wait(client);
        require(label == strings::get(setup.label) && pulled && http.calls == 1
                        && http.last.rawHeader("x-auth-key") == QByteArray(32, 'a')
                        && !http.last.hasRawHeader("Authorization"),
                "detection needs no sign-in and does not affect ongoing sync");
        require(http.probes.size() == 1 && !http.probes.front().hasRawHeader("x-auth-key")
                        && !http.probes.front().hasRawHeader("Authorization"),
                "saved-account discovery sends no credentials");

        kosync::Client reopened(path, nullptr, &http);
        auto saved = storage::readJsonFile(path).object;
        require(saved.take("server_system").toString() == setup.system && saved == original
                        && reopened.signedIn() && reopened.serverSystemLabel() == label,
                "only the detected label persists");
        reopened.detectSavedServer([](const QString &) { require(false, "known server probed"); });
        require(http.probes.size() == 1, "stored detections are reused");
    }
}

void savedServerWriteUsesCurrentAccount()
{
    QTemporaryDir dir;
    for (bool unsupported : { false, true }) {
        const auto path = dir.filePath(unsupported ? "unsupported.json" : "pending.json");
        QJsonObject account{ { "schema", 1 },
                             { "server", "https://books.example/api/koreader" },
                             { "username", "reader" },
                             { "key", QString(32, 'a') },
                             { "device_id", "existing-device" },
                             { "automatic", true } };
        require(storage::writeJson(path, account), "seed saved account");
        Network http;
        http.pages.insert("/", qMakePair(200, QByteArray("<title>Grimmory</title>")));
        kosync::Client client(path, nullptr, &http);
        QSemaphore started, release;
        storage::RecordWriter blocker;
        if (!unsupported) {
            blocker.post(
                    [&] {
                        started.release();
                        release.acquire();
                        return true;
                    },
                    {});
            started.acquire();
            require(client.recordSyncSuccess(), "record a new progress timestamp");
            client.queueSyncTime();
            require(kosync::Client::accountWritesPending() && kosync::Client::releaseAccountWrites()
                            && !kosync::Client::accountWritesPending(),
                    "USB can drop a queued timestamp without waiting for a different writer");
            // The account writer must still accept work after remount.
            client.queueSyncTime();
        }
        QEventLoop pending;
        bool found = false;
        client.detectSavedServer([&](const QString &) {
            found = true;
            pending.quit();
        });
        if (unsupported) {
            account["match_method"] = "unsupported";
            require(storage::writeJson(path, account),
                    "replace matching preference during detection");
        }
        QTimer::singleShot(1000, &pending, &QEventLoop::quit);
        pending.exec();
        if (!unsupported)
            release.release();
        kosync::Client reopened(path, nullptr, &http);
        require(found, "detect the saved server before checking persistence");
        const auto saved = storage::readJsonFile(path).object;
        if (unsupported)
            require(saved == account, "an unsupported account file is never rewritten");
        else
            require(saved.value("server_system") == "grimmory"
                            && !saved.value("last_sync").toString().isEmpty(),
                    "the optional label cannot replace a pending sync timestamp");
    }
}

void detectServerAndAuthenticate()
{
    auto headers = proxyHeaders;
    for (const auto *name :
         { "Host", "X-Auth-Key", "Authorization", "Bad Name", "cf-access-client-id", "" }) {
        headers[1].name = name;
        require(!kosync::loginError("https://sync.example", "reader", "password", headers)
                         .isEmpty(),
                "invalid names and duplicate or reserved headers are rejected");
    }
    headers[1] = { "X-Test", "invalid\r\nvalue" };
    require(!kosync::loginError("https://sync.example", "reader", "password", headers).isEmpty(),
            "reject line breaks");
    headers.resize(1);
    require(kosync::loginError("https://sync.example", "reader", "password", headers).isEmpty(),
            "one pair suffices");
    QTemporaryDir dir;
    require(dir.isValid(), "create isolated discovery profile");

    struct Setup
    {
        QString provided, endpoint, htmlPath;
        QByteArray html;
        const char *label;
        bool basic;
        int probeCount;
    };

    const Setup setups[] = {
        { "https://books.example/prefix", "/prefix/kosync", "/prefix/kosync",
          "<code>cwasync.koplugin</code>", "kosync.system_cwa", true, 1 },
        { "https://books.example/prefix/kosync/", "/prefix/kosync", "/prefix/kosync",
          "<code>cwngsync.koplugin</code>", "kosync.system_cwng", true, 1 },
        { "http://books.example/prefix/api/koreader", "/prefix/api/koreader", "/prefix/",
          "<title>Grimmory</title>", "kosync.system_grimmory", false, 1 },
        { "https://books.example/prefix", "/prefix/api/v1/koreader", "/prefix/",
          "<title>BookOrbit</title>", "kosync.system_bookorbit", false, 2 },
        { "https://books.example/prefix",
          "/prefix",
          "/prefix/",
          {},
          "crosspoint.system",
          false,
          2 },
        { "https://books.example/custom", "/custom", "/custom/kosync", "Generic setup page",
          "kosync.system_compatible", false, 2 },
        { "https://books.example/kosync", "/kosync", "/kosync", "Docs mention cwasync.koplugin",
          "kosync.system_compatible", false, 1 },
        { "https://sync.koreader.rocks:443/", {}, {}, {}, "kosync.system_koreader", false, 0 },
    };
    int index = 0;
    for (const auto &setup : setups) {
        Network network;
        network.pages.insert("/prefix", qMakePair(301, QByteArray()));
        network.pages.insert(setup.htmlPath, qMakePair(200, setup.html));
        if (QByteArray(setup.label) == "crosspoint.system") {
            network.pages[setup.htmlPath].first = 302;
            network.bookmarkPage =
                    R"({"document":"00000000000000000000000000000000","sync_version":2,"cursor":0,"items":[],"more":false})";
            network.bookmarkStatus = 200;
        }
        network.response = R"({"authorized":"OK"})";
        const auto filepath = dir.filePath(QString::number(index++));
        if (setup.basic)
            require(storage::writeJson(filepath,
                                       { { "schema", 1 },
                                         { "server", "https://books.example/legacy" },
                                         { "username", "reader" },
                                         { "key", QString(32, 'a') },
                                         { "device_id", "existing-device" },
                                         { "device_name", "Existing name" },
                                         { "automatic", true } }),
                    "seed an existing standard account");
        kosync::Client client(filepath, nullptr, &network);
        if (setup.basic)
            require(client.signedIn(), "existing standard account remains readable");
        QString error = "waiting", detected;
        client.login(
                setup.provided, "reader", "fixture:password",
                [&](const QString &result) { error = result; },
                [&](const QString &label) { detected = label; }, kosync::ServerType::Automatic,
                kosync::Client::Login::Direct, proxyHeaders);
        wait(client);
        require(hasProxyHeaders(network.last),
                "sign-in sends both headers without following redirects");
        for (const auto &request : network.probes)
            require(hasProxyHeaders(request), "HTML discovery includes proxy headers");
        for (const auto &request : network.bookmarkProbes)
            require(hasProxyHeaders(request), "CrossPoint detection includes proxy headers");
        require(error.isEmpty() && client.signedIn() && network.calls == 1
                        && network.last.url().path() == setup.endpoint + "/users/auth"
                        && client.serverSystemLabel() == strings::get(setup.label)
                        && network.probes.size() == setup.probeCount,
                "discovery connects directly to the right endpoint and identifies the sync system");
        if (setup.basic || client.serverSystemLabel() == strings::get("kosync.system_koreader"))
            require(network.bookmarkProbes.isEmpty(),
                    "no API probe for Basic or the official server");
        if (client.canSyncAnnotations()) {
            require(network.bookmarkProbes.size() == 1, "one annotation check after login");
            const auto request = network.bookmarkProbes.front();
            require(request.url().toString()
                                    == "https://books.example/prefix/api/v1/bookmarks/"
                                            + QString(32, '0') + "?cursor=0&limit=1"
                            && request.rawHeader("x-auth-key")
                                    == network.last.rawHeader("x-auth-key")
                            && request.rawHeader("x-auth-user") == "reader"
                            && request.attribute(QNetworkRequest::RedirectPolicyAttribute)
                                    == QNetworkRequest::ManualRedirectPolicy,
                    "the capability check uses the signed-in endpoint and never redirects");
        }
        if (setup.probeCount)
            require(network.probes.last().url().path() == setup.htmlPath || detected.isEmpty(),
                    "recognition came from the product page");
        for (const auto &request : network.probes)
            require(request.url().host() == network.last.url().host()
                            && !request.hasRawHeader("x-auth-user")
                            && !request.hasRawHeader("x-auth-key")
                            && !request.hasRawHeader("Authorization")
                            && request.attribute(QNetworkRequest::CookieLoadControlAttribute)
                                            .toInt()
                                    == QNetworkRequest::Manual,
                    "discovery stays on the configured host and sends no KOSync credentials");
        if (setup.basic) {
            require(storage::readJsonFile(filepath).object.value("schema").toInt() == 2
                            && client.deviceId() == "existing-device"
                            && client.deviceName() == "Existing name",
                    "Basic sign-in upgrades the account while keeping stored settings");
            const auto basic = "Basic " + QByteArray("reader:fixture:password").toBase64();
            require(network.last.rawHeader("Authorization") == basic
                            && !network.last.hasRawHeader("x-auth-key"),
                    "known Calibre-Web deployments use Basic alone");
            kosync::Client restored(filepath, nullptr, &network);
            require(restored.signedIn() && restored.serverSystemLabel() == strings::get(setup.label)
                            && restored.setMode(kosync::Mode::Manual),
                    "Basic sign-in and product survive reopening and preference saves");
            network.response = "{}";
            const QByteArray digest(32, '1');
            restored.pull(digest, [&](kosync::Progress, const QString &result) { error = result; });
            wait(restored);
            require(error.isEmpty() && hasProxyHeaders(network.last)
                            && network.last.rawHeader("Authorization") == basic,
                    "pull uses the saved Basic credential");
            network.response = "{\"document\":\"" + digest + "\"}";
            kosync::Progress progress;
            progress.position = "/body";
            restored.push(digest, progress, {}, [&](const QString &result) { error = result; });
            wait(restored);
            require(error.isEmpty() && hasProxyHeaders(network.last)
                            && network.last.rawHeader("Authorization") == basic,
                    "push uses the saved Basic credential");
            require(!QJsonDocument(restored.deferredAccount()).toJson().contains("proxy-secret")
                            && !QJsonDocument(restored.deferredAccount()).toJson().contains(basic)
                            && restored.logout(),
                    "a deferred job holds only a fingerprint and sign-out clears the credential");
            kosync::Client signedOut(filepath, nullptr, &network);
            require(!signedOut.signedIn()
                            && !storage::readJsonFile(filepath).object.contains("http_headers")
                            && storage::readJsonFile(filepath).object.value("schema").toInt() == 1,
                    "sign-out removes the Basic account and restores the standard schema");
        } else {
            require(network.last.rawHeader("x-auth-key").size() == 32
                            && !network.last.hasRawHeader("Authorization"),
                    "other setups keep standard KOSync authentication");
        }
    }

    Network network;
    network.pages.insert("/kosync", qMakePair(302, QByteArray("<code>cwasync.koplugin</code>")));
    network.response = R"({"authorized":"OK"})";
    kosync::Client generic(dir.filePath("redirect"), nullptr, &network);
    QString redirectError;
    generic.login(
            "https://books.example/kosync", "reader", "fixture",
            [&](const QString &result) { redirectError = result; }, [](const QString &) {});
    wait(generic);
    require(redirectError.isEmpty() && network.calls == 1 && network.probes.size() == 1
                    && !network.last.hasRawHeader("Authorization")
                    && generic.serverSystemLabel() == strings::get("kosync.system_compatible"),
            "a redirect body cannot select Basic or supply a new server URL");

    // Neither a branded page nor a redirected API response proves v2 support.
    network.pages.insert("/", qMakePair(200, QByteArray("<title>CrossPoint Sync</title>")));
    network.bookmarkPage =
            R"({"document":"00000000000000000000000000000000","sync_version":2,"cursor":0,"items":[],"more":false})";
    network.bookmarkStatus = 302;
    const auto loginAs = [&](kosync::ServerType type) {
        generic.login(
                "https://books.example", "reader", "fixture",
                [&](const QString &result) { redirectError = result; }, [](const QString &) {},
                type);
        wait(generic);
        require(redirectError.isEmpty(), "optional discovery does not block authentication");
    };
    loginAs(kosync::ServerType::Automatic);
    require(!generic.canSyncAnnotations(), "a redirect cannot identify CrossPoint");
    network.bookmarkStatus = 200;
    network.bookmarkPage.replace("\"sync_version\":2", "\"sync_version\":1");
    loginAs(kosync::ServerType::Automatic);
    require(!generic.canSyncAnnotations(), "legacy annotation responses are not v2");
    const auto beforeFailure = network.bookmarkProbes.size();
    network.response = "{}";
    generic.login(
            "https://books.example", "reader", "bad",
            [&](const QString &result) { redirectError = result; }, [](const QString &) {});
    wait(generic);
    require(!redirectError.isEmpty() && network.bookmarkProbes.size() == beforeFailure,
            "never send a bookmark check after failed authentication");
    network.response = R"({"authorized":"OK"})";
    const auto probes = network.probes.size() + network.bookmarkProbes.size();
    loginAs(kosync::ServerType::CrossPoint);
    require(generic.canSyncAnnotations() && generic.setSyncAnnotations(true),
            "a manual override can opt in");
    require(generic.setServerType(kosync::ServerType::Standard) && !generic.syncAnnotations(),
            "standard sync disables annotations");
    loginAs(kosync::ServerType::Standard);
    require(!generic.detectSavedServer({}) && !generic.canSyncAnnotations()
                    && network.probes.size() + network.bookmarkProbes.size() == probes,
            "neither override sends discovery requests");
    const auto pendingPath = dir.filePath("new-account");
    kosync::Client pending(pendingPath, nullptr, &network);
    network.bookmarkPage.replace("\"sync_version\":1", "\"sync_version\":2");
    pending.login(
            "https://books.example", "reader", "fixture",
            [&](const QString &result) { redirectError = result; }, [](const QString &) {},
            kosync::ServerType::Automatic, kosync::Client::Login::ReviewSettings, proxyHeaders);
    wait(pending);
    require(redirectError.isEmpty() && pending.setupPending() && pending.sendMetadata()
                    && pending.canSyncAnnotations() && !pending.automatic()
                    && !pending.syncAnnotations() && !pending.needsAnnotationOffer(),
            "CrossPoint setup waits for explicit confirmation");
    require(pending.setSetupAnnotations(false), "Save a draft opt-out");
    kosync::Client resumed(pendingPath);
    require(resumed.setupPending() && !resumed.automatic() && !resumed.setupAnnotations()
                    && resumed.mode() == kosync::Mode::Automatic,
            "an unfinished account stays paused after restart");
    require(resumed.setSendMetadata(false) && resumed.setSetupAnnotations(true)
                    && !kosync::Client(pendingPath).syncAnnotations() && resumed.finishSetup(true),
            "confirm with metadata off");
    kosync::Client confirmed(pendingPath, nullptr, &network);
    require(!confirmed.setupPending() && confirmed.automatic() && confirmed.syncAnnotations()
                    && !confirmed.sendMetadata(),
            "only confirmed choices become active");
    {
        kosync::detail::Transport channel(confirmed, &network, nullptr);
        confirmed.clippings(channel, QByteArray(32, 'b'), 0, {}, [](int, QJsonObject, QString) { });
        require(network.last.url().path().contains("/api/v1/clippings/")
                        && hasProxyHeaders(network.last),
                "the independent CrossPoint transport uses the saved proxy headers");
        channel.cancel();
    }
    auto moved = storage::readJsonFile(pendingPath).object;
    moved["server"] = "https://other.example";
    const auto movedPath = dir.filePath("moved");
    require(storage::writeJson(movedPath, moved),
            "simulate an older reader changing only the server");
    kosync::Client changed(movedPath, nullptr, &network);
    require(changed.signedIn() && changed.headers().isEmpty(),
            "a stale proxy token cannot follow an account to another server");
    require(confirmed.logout(), "Sign out before reconnecting the same account");
    confirmed.login(
            "https://books.example", "reader", "fixture",
            [&](const QString &result) { redirectError = result; }, [](const QString &) {},
            kosync::ServerType::Automatic, kosync::Client::Login::ReviewSettings);
    wait(confirmed);
    require(redirectError.isEmpty() && confirmed.setupPending() && !confirmed.sendMetadata()
                    && confirmed.setupAnnotations() && !confirmed.syncAnnotations(),
            "Signing into the same account keeps the metadata opt-out and waits for consent");
    network.calls = 0;
    network.pages.insert("/kosync", qMakePair(200, QByteArray("<code>cwasync.koplugin</code>")));
    kosync::Client client(dir.filePath("cleartext"), nullptr, &network);
    QString error;
    client.login(
            "http://books.example", "reader", "fixture",
            [&](const QString &result) { error = result; }, [](const QString &) {});
    wait(client);
    require(error == strings::get("kosync.basic_https_required") && network.calls == 0
                    && !client.signedIn(),
            "a detected Basic server never receives a credential over HTTP");

    kosync::Client cancelled(dir.filePath("cancelled"), nullptr, &network);
    bool finished = false;
    cancelled.login(
            "https://books.example", "reader", "fixture", [&](const QString &) { finished = true; },
            [](const QString &) {});
    require(cancelled.busy(), "discovery counts as an active sign-in");
    cancelled.cancel();
    QCoreApplication::processEvents();
    require(!cancelled.busy() && !finished && network.calls == 0,
            "cancelling discovery drops the authenticated request");
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 2 && QByteArray(argv[1]) == "--dummy-server") {
        test::KosyncServer server;
        server.crossPoint = true;
        server.start();
        return liveServer(server.url(), server.certificate(), server.crossPoint);
    }
    if (argc != 4 || QByteArray(argv[1]) != "--server") {
        detectServerAndAuthenticate();
        detectSavedAccounts();
        savedServerWriteUsesCurrentAccount();
    }
    if (argc == 4 && QByteArray(argv[1]) == "--server")
        return liveServer(QString::fromLocal8Bit(argv[2]), QString::fromLocal8Bit(argv[3]));
    {
        QTemporaryDir directory;
        grimmoryChecks(directory.path() + "/account.json");
    }
    {
        using Action = kosync::Reconciler::Action;
        kosync::Reconciler sync;
        require(sync.observe({}, "local", "this-device") == Action::Upload,
                "first progress may be uploaded");
        require(sync.needsSync("local"), "an unsuccessful attempt leaves progress dirty for retry");
        require(!sync.needsSync({}), "an empty position cannot trigger a reading sync");
        sync.uploaded("local");
        require(!sync.needsSync("local"), "a confirmed upload suppresses unchanged reading checks");
        require(sync.needsSync("later-local"), "a later page turn needs another exchange");
        require(sync.observe({}, "local", "this-device") == Action::Upload,
                "a server that lost its data receives progress again");
        kosync::Progress remote{ "local", "Kobalt", "this-device", 0.3, 100, true };
        require(sync.observe(remote, "local", "this-device") == Action::Current,
                "unchanged position is not uploaded");
        // Android can upload a later page on pause. The reader can then go
        // back to the original page before the next foreground exchange.
        auto resumed = sync;
        const kosync::Progress deferred{ "later", "Kobalt", "this-device", 0.4, 101, true };
        require(resumed.observe(deferred, "local", "this-device") == Action::Upload
                        && resumed.needsSync("local"),
                "A background upload invalidates the previous foreground acknowledgement");
        require(resumed.observe(deferred, "local", "this-device") == Action::Upload,
                "The foreground position remains eligible after an unsuccessful upload");
        resumed.offer(deferred);
        resumed.acceptRemote("resolved-later");
        require(resumed.observe(deferred, "resolved-later", "this-device") == Action::Current,
                "Accepting a remote position in the local layout does not echo it back");
        auto unstamped = deferred;
        unstamped.timestamp = 0;
        require(resumed.observe(unstamped, "local", "this-device") == Action::Upload,
                "A timestamp is optional when fetching this reader's progress");
        resumed.uploaded("local");
        require(!resumed.deferredBaseline().value("found").toBool(),
                "Android cannot use the superseded GET as permission to overwrite progress");
        require(resumed.observe(unstamped, "local", "this-device") == Action::Upload,
                "A repeated background upload can have the same position and no timestamp");
        require(sync.observe(remote, "new-local", "this-device") == Action::Upload,
                "a page turn makes progress dirty");
        remote = { "remote", "KOReader", "other-device", 0.4, 101, true };
        require(sync.observe(remote, "new-local", "this-device") == Action::Choose
                        && sync.pending(),
                "a different device cannot silently replace local progress");
        require(sync.observe({}, "new-local", "this-device") == Action::Choose,
                "unresolved remote progress blocks all uploads");
        sync.keepLocal();
        require(sync.observe(remote, "new-local", "this-device") == Action::Upload,
                "keeping local explicitly permits replacing the observed remote position");
        remote.timestamp = 102;
        require(sync.observe(remote, "new-local", "this-device") == Action::Choose,
                "a later remote write requires a new choice even at the same remote position");
        sync.acceptRemote("remote");
        require(!sync.needsSync("remote"),
                "accepting remote progress does not trigger an automatic echo");
        require(sync.observe(remote, "remote", "this-device") == Action::Current && !sync.pending(),
                "accepted remote position does not echo back as a new write");
        sync.uploaded("remote");
        require(sync.observe(remote, "later-local", "this-device") == Action::Upload,
                "a completed older upload does not hide a later page turn");
        require(sync.observe(remote, "earlier-local", "this-device", true) == Action::Compare,
                "smart sync checks the order again even for a previously accepted position");
        sync.offer(remote);
        sync.keepLocal();
        auto later = remote;
        ++later.timestamp;
        auto newUpdate = sync;
        require(newUpdate.observe(later, "local", "this-device", true) == Action::Compare,
                "a later write requires a fresh comparison");
        require(sync.observe(remote, "local", "this-device", true) == Action::Upload,
                "an explicit choice resolves an unknown order on the next tap");
        require(sync.observe(remote, "local", "this-device", true) == Action::Upload,
                "a failed or cancelled upload does not undo Stay here");
        sync.uploaded("local");
        require(sync.observe(remote, "local", "this-device", true) == Action::Compare,
                "a successful upload consumes the choice");
    }
    {
        // CrossPoint finds the chapter only after /body/DocFragment[N]/body/.
        const QString blaze = "/body[1]/DocFragment[2]/body[1]/div[1]/p[11]/text()[1].4";
        const QString sent = "/body/DocFragment[2]/body/div[1]/p[11]/text()[1].4";
        require(kosync::uploadPosition(blaze) == sent && kosync::uploadPosition(sent) == sent
                        && kosync::samePosition(blaze, sent),
                "an upload drops [1] from both bodies and keeps the place");
        require(kosync::uploadPosition("/body[1]/DocFragment[3]/body[1].0")
                                == "/body/DocFragment[3]/body.0"
                        && kosync::uploadPosition("/body[1]/p[1]/text().0")
                                == "/body[1]/p[1]/text().0"
                        && kosync::uploadPosition("/body[1]/DocFragment[2]/body[10]/p")
                                == "/body[1]/DocFragment[2]/body[10]/p",
                "an upload rewrites only the root and fragment bodies of an EPUB position");
        // The Android job checks that the server still holds what this device uploaded.
        kosync::Reconciler sync;
        sync.uploaded(blaze);
        require(sync.deferredBaseline().value("uploaded").toString() == sent,
                "the deferred baseline names the uploaded form");
    }
    {
        // Another device can write [1] on every first sibling for the place Kobalt sends without it.
        using Action = kosync::Reconciler::Action;
        const QString sent = "/body/DocFragment[2]/body/div/p[11]/text().4";
        const QString blaze = "/body/DocFragment[2]/body[1]/div[1]/p[11]/text()[1].4";
        require(kosync::samePosition(sent, blaze)
                        && !kosync::samePosition(sent,
                                                 "/body/DocFragment[2]/body/div/p[1]/text().4")
                        && !kosync::samePosition("/body/p[1]", "/body/p[11]"),
                "a position with [1] on first siblings names the same place, and no other");
        kosync::Reconciler sync;
        const kosync::Progress remote{ blaze, "Kobalt", "other-device", 0.5, 100, true };
        require(sync.observe(remote, sent, "this-device") == Action::Current && !sync.pending(),
                "the same place in the other form does not ask for a choice or upload");
    }
    QTemporaryDir directory;
    require(directory.isValid(), "create profile");
    initializeDiagnostics(directory.path() + "/diagnostics");
    failureChecks(directory.path() + "/failures.json");
    lookupChecks(directory.path() + "/lookup.json");
    const auto path = directory.path() + "/kosync.json";
    QBuffer small;
    small.setData("abc");
    require(small.open(QIODevice::ReadOnly) && small.seek(1), "open digest input");
    require(kosync::documentDigest(small) == "900150983cd24fb0d6963f7d28e17f72" && small.pos() == 1,
            "small-file digest matches KOReader and restores stream position");
    require(kosync::filenameDigest("/books/book.epub") == "03053ffc045564439ff7f2cabb3b58c5",
            "filename identity matches the MD5 of the exact UTF-8 basename");
    require(kosync::filenameDigest("/other/book.epub") == kosync::filenameDigest("book.epub")
                    && kosync::filenameDigest("Book.epub") != kosync::filenameDigest("book.epub")
                    && kosync::filenameDigest("book.kepub") != kosync::filenameDigest("book.epub")
                    && kosync::filenameDigest({}).isEmpty(),
            "filename matching ignores directories but preserves case and extension");
    QByteArray archive(17000, 'x');
    archive.replace(0, 1024, QByteArray(1024, 'a'));
    archive.replace(1024, 1024, QByteArray(1024, 'b'));
    archive.replace(4096, 1024, QByteArray(1024, 'c'));
    archive.replace(16384, 616, QByteArray(616, 'd'));
    QBuffer sampled(&archive);
    require(sampled.open(QIODevice::ReadOnly), "open sampled input");
    const auto expected =
            QCryptographicHash::hash(QByteArray(1024, 'a') + QByteArray(1024, 'b')
                                             + QByteArray(1024, 'c') + QByteArray(616, 'd'),
                                     QCryptographicHash::Md5)
                    .toHex();
    require(kosync::documentDigest(sampled) == expected,
            "sample offsets and partial final block match KOReader");
    archive[3000] = 'z';
    require(kosync::documentDigest(sampled) == expected,
            "unsampled bytes do not alter KOReader identity");
    for (const auto &url :
         { "http://u:p@example.com", "http://example.com?a=b", "http://example.com/#fragment",
           "https://u:p@example.com", "https://example.com?a=b", "https://example.com/#fragment",
           "https:///missing", "file:///book" })
        require(kosync::serverUrl(url).isEmpty(), "reject unsafe server URL");
    require(kosync::serverUrl(" http://127.0.0.1:8080/kosync/// ").toString()
                    == "http://127.0.0.1:8080/kosync",
            "HTTP server keeps its scheme, port and normalized prefix");
    {
        Network network;
        const auto path = directory.path() + "/encoded.json";
        const QString url = "https://sync.example/my%20books";
        kosync::Client client(path, nullptr, &network);
        network.response = R"({"authorized":"OK"})";
        client.login(url, "reader", "secret", [](QString) { });
        wait(client);
        require(client.signedIn(), "Sign in under a URL prefix containing an encoded space");
        require(network.last.url().toEncoded() == "https://sync.example/my%20books/users/auth"
                        && storage::readJson(path).value("server").toString() == url,
                "The request and the account file both use the encoded server path");
        kosync::Client reopened(path, nullptr, &network);
        require(reopened.signedIn() && reopened.server() == url,
                "An encoded server prefix survives reopening the account");
        require(reopened.recordSyncSuccess() && reopened.persistSyncTime()
                        && kosync::Client(path).lastSync().isValid(),
                "The sync timestamp is saved for the same encoded server");
        auto legacy = storage::readJson(path);
        legacy["server"] = "https://sync.example/my books";
        require(storage::writeJson(path, legacy), "Save a server as earlier clients did");
        kosync::Client previous(path, nullptr, &network);
        require(previous.signedIn() && previous.server() == url && previous.setDeviceName("Reader")
                        && storage::readJson(path).value("server").toString() == url,
                "A saved URL with a decoded space is usable and corrected on the next edit");
    }
    {
        Network http;
        const QByteArray document("900150983cd24fb0d6963f7d28e17f72");
        kosync::Client plain(directory.path() + "/http.json", nullptr, &http);
        QString failure;
        http.response = R"({"authorized":"OK"})";
        plain.login("http://127.0.0.1:8080/prefix/", "reader", "secret",
                    [&](QString error) { failure = error; });
        wait(plain);
        require(failure.isEmpty() && plain.signedIn()
                        && http.last.url() == QUrl("http://127.0.0.1:8080/prefix/users/auth"),
                "HTTP authentication preserves the explicit server URL");
        kosync::Client restored(directory.path() + "/http.json", nullptr, &http);
        require(restored.signedIn() && restored.server() == plain.server(),
                "HTTP account survives reopening");
        http.response = "{}";
        restored.pull(document, [&](kosync::Progress, QString error) { failure = error; });
        wait(restored);
        require(failure.isEmpty()
                        && http.last.url()
                                == QUrl("http://127.0.0.1:8080/prefix/syncs/progress/900150983cd24fb0d6963f7d28e17f72"),
                "HTTP progress read preserves the path prefix");
        http.response = R"({"document":"900150983cd24fb0d6963f7d28e17f72"})";
        restored.push(document, { "local", {}, {}, 0.5 }, {},
                      [&](QString error) { failure = error; });
        wait(restored);
        require(failure.isEmpty()
                        && http.last.url() == QUrl("http://127.0.0.1:8080/prefix/syncs/progress")
                        && http.operation == QNetworkAccessManager::PutOperation,
                "HTTP progress upload uses the same server");
    }
    {
        QTcpServer server;
        require(server.listen(QHostAddress::LocalHost), "listen for a real HTTP sign-in");
        QByteArray received;
        int requests = 0;
        bool redirect = false;
        QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
            auto *socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                received += socket->readAll();
                if (!received.contains("\r\n\r\n"))
                    return;
                ++requests;
                const QByteArray body = R"({"authorized":"OK"})";
                socket->write(
                        redirect
                                ? QByteArray(
                                          "HTTP/1.1 302 Found\r\nLocation: /other\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                                : QByteArray(
                                          "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: ")
                                        + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
        kosync::Client plain(directory.path() + "/http-socket.json");
        QString failure;
        const auto url = QString("http://127.0.0.1:%1/prefix").arg(server.serverPort());
        const auto done = [&](QString error) { failure = error; };
        plain.login(url, "reader", "secret", done);
        wait(plain);
        require(failure.isEmpty() && requests == 1
                        && received.startsWith("GET /prefix/users/auth HTTP/1.1\r\n"),
                "sign-in succeeds over a real HTTP socket");
        received.clear();
        redirect = true;
        plain.login(url, "reader", "secret", done, {}, kosync::ServerType::Standard,
                    kosync::Client::Login::Direct, proxyHeaders);
        wait(plain);
        require(failure == strings::get("kosync.redirect_error") && requests == 2
                        && received.toLower().contains("cf-access-client-id: proxy-id")
                        && received.toLower().contains("cf-access-client-secret: proxy-secret")
                        && plain.headers().isEmpty(),
                "HTTP redirects remain failures and are not followed");
    }
    require(kosync::serverUrl(" https://example.com/kosync/// ").toString()
                    == "https://example.com/kosync",
            "custom path prefix is normalized");
    {
        kosync::Progress parsed;
        QJsonObject invalid;
        invalid["progress"] = "/body/p[1]";
        invalid["percentage"] = 1.1;
        invalid["device"] = "reader";
        require(!kosync::parseProgress(invalid, &parsed), "out-of-range percentage is rejected");
        invalid["percentage"] = 0.5;
        require(kosync::parseProgress(invalid, &parsed),
                "older servers may omit device ID and timestamp");
        invalid["timestamp"] = -1;
        require(!kosync::parseProgress(invalid, &parsed), "negative timestamps are rejected");
    }
    Network network;
    kosync::Client client(path, nullptr, &network);
    require(!client.signedIn() && !client.busy() && client.server().isEmpty(),
            "new profile has no server and makes no request");
    {
        const auto blankPath = path + ".blank";
        kosync::Client blank(blankPath);
        require(blank.logout(), "unconfigured sign-out can be saved");
        kosync::Client reloaded(blankPath);
        require(reloaded.server().isEmpty() && !reloaded.signedIn()
                        && reloaded.storageError().isEmpty(),
                "blank signed-out account reloads without a default server");
    }
    QString error;
    int completed = 0;
    auto done = [&](QString value) {
        error = value;
        ++completed;
    };
    network.response = R"({"authorized":"OK"})";
    client.login("https://sync.example/prefix/", "reader", "pässword", done);
    wait(client);
    require(completed == 1 && error.isEmpty() && client.signedIn(),
            "successful authentication persists account");
    const auto key = QCryptographicHash::hash(QString::fromUtf8("pässword").toUtf8(),
                                              QCryptographicHash::Md5)
                             .toHex();
    require(network.last.url().toString() == "https://sync.example/prefix/users/auth"
                    && network.last.rawHeader("x-auth-user") == "reader"
                    && network.last.rawHeader("x-auth-key") == key
                    && network.last.rawHeader("Accept") == "application/vnd.koreader.v1+json",
            "auth uses KOReader headers and UTF-8 MD5");
    QFile account(path);
    require(account.open(QIODevice::ReadOnly), "read saved account");
    const auto accountBytes = account.readAll();
    account.close();
    require(!accountBytes.contains(QString::fromUtf8("pässword").toUtf8()),
            "plaintext password is not stored");
    {
        // A scenario account replaces the saved one in memory and is never written.
        kosync::overrideAccount(QJsonObject{ { "schema", 1 },
                                             { "server", "https://127.0.0.1:9" },
                                             { "username", "eval" },
                                             { "key", QString(32, 'a') },
                                             { "device_id", "eval-device" },
                                             { "automatic", true },
                                             { "sync_interval_minutes", 0 },
                                             { "wake_wifi", true } });
        kosync::Client scenario(path, nullptr, &network);
        require(scenario.signedIn() && scenario.username() == "eval"
                        && scenario.schedule().minutes == 0 && scenario.schedule().wakeWifi,
                "a scenario account is used instead of the saved one");
        require(!scenario.setMode(kosync::Mode::Manual), "a scenario account is never saved");
        require(kosync::readingIntervalMilliseconds(scenario.schedule()) == 30000,
                "a scenario account without interval_ms keeps the 30-second check for every page");
        kosync::overrideAccount(QJsonObject{ { "schema", 1 },
                                             { "server", "https://127.0.0.1:9" },
                                             { "username", "eval" },
                                             { "key", QString(32, 'a') },
                                             { "device_id", "eval-device" },
                                             { "automatic", true },
                                             { "sync_interval_minutes", 15 },
                                             { "interval_ms", 1000 } });
        kosync::Client shortened(path, nullptr, &network);
        require(kosync::readingIntervalMilliseconds(shortened.schedule()) == 1000,
                "a scenario account's interval_ms replaces the schedule's interval");
        kosync::overrideAccount({});
        require(kosync::readingIntervalMilliseconds(shortened.schedule()) == 15 * 60000,
                "without a scenario account the schedule decides the interval");
        QFile unchanged(path);
        require(unchanged.open(QIODevice::ReadOnly) && unchanged.readAll() == accountBytes,
                "the saved account is unchanged by a scenario account");
        kosync::Client saved(path, nullptr, &network);
        require(saved.username() == "reader",
                "clearing the scenario account restores the saved one");
    }
    require(!(account.permissions()
              & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther)),
            "account permissions exclude group and other users");
    kosync::Client reopened(path, nullptr, &network);
    require(reopened.signedIn() && reopened.deviceId() == client.deviceId(),
            "account and device ID survive restart");
    require(reopened.setMode(kosync::Mode::Manual) && !reopened.automatic(),
            "automatic sync can be disabled");
    require(reopened.setMode(kosync::Mode::Automatic) && !kosync::automaticPaused(),
            "automatic sync is not paused by default");
    kosync::pauseAutomatic(true);
    require(kosync::automaticPaused() && reopened.automatic(),
            "a paused run keeps the saved automatic setting");
    kosync::pauseAutomatic(false);
    require(!kosync::automaticPaused(), "automatic sync resumes after a paused run");
    require(reopened.setMode(kosync::Mode::Manual) && !reopened.automatic(),
            "automatic sync can be disabled again");
    require(reopened.mode() == kosync::Mode::Manual, "manual sync asks before moving by default");
    require(reopened.setMode(kosync::Mode::ManualSmartSync), "manual smart sync can be saved");
    require(reopened.manualExplanation(), "older accounts explain manual sync on first use");
    require(reopened.setManualExplanation(false), "manual sync explanation can be acknowledged");
    kosync::Client explained(path);
    require(!explained.manualExplanation() && explained.mode() == kosync::Mode::ManualSmartSync
                    && explained.signedIn(),
            "manual sync acknowledgment survives restart without changing sync mode or account");
    require(explained.setDeviceName("Manual reader") && explained.setMode(kosync::Mode::Automatic),
            "other account edits succeed");
    require(!kosync::Client(path).manualExplanation(),
            "account edits preserve the manual sync preference");
    {
        // The schedule is optional. Accounts without one sync every 15
        // minutes and never turn on Wi-Fi for it; invalid values use the
        // same defaults and do not block writes.
        const auto schedule = kosync::Client(path).schedule();
        require(schedule.minutes == 15 && !schedule.wakeWifi && !schedule.autoApplyForward
                        && !schedule.alwaysShowSyncButton,
                "accounts without a schedule use every 15 minutes");
        require(!explained.setSchedule({ 7, true }) && explained.schedule() == schedule,
                "an unsupported interval is refused");
        kosync::Schedule chosen{ 0, true };
        chosen.autoApplyForward = true;
        chosen.alwaysShowSyncButton = true;
        require(explained.setSchedule(chosen), "a schedule can be saved");
        const auto saved = kosync::Client(path).schedule();
        require(saved == chosen, "the schedule survives restart");
        require(explained.setDeviceName("Manual reader")
                        && kosync::Client(path).schedule() == saved,
                "account edits preserve the schedule");
        QFile stored(path);
        require(stored.open(QIODevice::ReadOnly), "fixture reads the account");
        auto object = QJsonDocument::fromJson(stored.readAll()).object();
        stored.close();
        object["sync_interval_minutes"] = 7;
        object["wake_wifi"] = "yes";
        object["auto_apply_forward"] = "yes";
        object["always_show_sync_button"] = "yes";
        object["automatic"] = false;
        object["manual_smart_sync"] = "yes";
        require(stored.open(QIODevice::WriteOnly | QIODevice::Truncate)
                        && stored.write(QJsonDocument(object).toJson()) > 0,
                "fixture writes invalid schedule values");
        stored.close();
        kosync::Client invalid(path);
        require(invalid.mode() == kosync::Mode::Manual && invalid.schedule() == kosync::Schedule{}
                        && invalid.storageError().isEmpty()
                        && invalid.setMode(kosync::Mode::Automatic),
                "invalid schedule values use the defaults and keep the account writable");
        require(invalid.setSchedule({ 15, false })
                        && kosync::Client(path).schedule() == kosync::Schedule{},
                "the default schedule can be saved again");
    }
    require(!client.lastSync().isValid(), "login alone does not count as a progress sync");
    require(client.recordSyncSuccess(), "successful progress exchange records a timestamp");
    const auto synced = client.lastSync();
    // Account edits and deferred timestamps must fit the account reader's byte limit.
    {
        const auto bounded = directory.path() + "/bounded.json";
        auto object = storage::readJson(path);
        object["extra"] = QString::fromUtf8("é");
        const auto used = QJsonDocument(object).toJson(QJsonDocument::Compact).size();
        object["extra"] = object["extra"].toString() + QString(storage::maxJsonBytes - used, 'x');
        const auto full = QJsonDocument(object).toJson(QJsonDocument::Compact);
        save(bounded, full);
        kosync::Client limited(bounded);
        require(full.size() == storage::maxJsonBytes && limited.signedIn()
                        && !limited.setDeviceName(QString(128, 'x'))
                        && storage::readJson(bounded) == object,
                "An oversized account edit must leave the account intact");
        require(limited.recordSyncSuccess() && !limited.persistSyncTime()
                        && storage::readJson(bounded) == object,
                "A timestamp must not make an account unreadable");
        object["extra"] = object["extra"].toString().chopped(64);
        save(bounded, QJsonDocument(object).toJson(QJsonDocument::Compact));
        require(limited.persistSyncTime() && kosync::Client(bounded).lastSync().isValid()
                        && storage::readJson(bounded)["extra"] == object["extra"],
                "A retried timestamp must fit in compact form and retain unknown fields");
    }
    require(!kosync::Client(path).lastSync().isValid(), "sync time stays in memory while reading");
    require(client.persistSyncTime(), "closing persists the informational timestamp");
    require(kosync::Client(path).customDeviceName() == "Manual reader"
                    && !kosync::Client(path).manualExplanation(),
            "timestamp persistence preserves settings written by another client");
    kosync::Client syncedReload(path);
    require(synced.isValid()
                    && syncedReload.lastSync().toSecsSinceEpoch() == synced.toSecsSinceEpoch(),
            "last successful sync survives restart");
    require(client.setMode(kosync::Mode::Automatic) && client.lastSync() == synced,
            "preference changes retain last sync");
    client.setDefaultDeviceName("Kobo Clara BW (Kobalt)");
    require(client.deviceName() == "Kobo Clara BW (Kobalt)",
            "accounts without an override use the detected default");
    const auto originalDeviceId = client.deviceId();
    require(client.setDeviceName(QString::fromUtf8("  Nico’s Kobo  "))
                    && client.deviceName() == QString::fromUtf8("Nico’s Kobo"),
            "custom device names preserve Unicode and trim surrounding space");
    kosync::Client renamed(path);
    require(renamed.deviceName() == QString::fromUtf8("Nico’s Kobo")
                    && renamed.deviceId() == originalDeviceId
                    && renamed.lastSync().toSecsSinceEpoch() == synced.toSecsSinceEpoch(),
            "renaming persists without changing identity or last sync");
    require(!client.setDeviceName(QString(129, 'x')) && !client.setDeviceName("bad\nname")
                    && client.deviceName() == QString::fromUtf8("Nico’s Kobo"),
            "invalid names do not replace the saved name");
    {
        const auto separate = directory.path() + "/deferred-timestamp.json";
        QFile source(path);
        require(source.open(QIODevice::ReadOnly), "read deferred account fixture");
        save(separate, source.readAll());
        kosync::Client stale(separate), current(separate);
        require(stale.recordSyncSuccess() && current.setFilenameMatching(true),
                "change matching before deferred save");
        require(!stale.persistSyncTime() && !kosync::Client(separate).lastSync().isValid(),
                "a stale timestamp cannot restore a date cleared by a matching change");
        current.logout();
        require(!stale.persistSyncTime() && !kosync::Client(separate).signedIn(),
                "a deferred date cannot recreate a removed account");
    }
    const auto digest = QByteArray("900150983cd24fb0d6963f7d28e17f72");
    kosync::Progress received;
    auto pulled = [&](kosync::Progress value, QString failure) {
        received = value;
        error = failure;
        ++completed;
    };
    const kosync::Progress local{ "/body/DocFragment[2]/body/p[3]/text().0", {}, {}, 0.42 };
    for (const auto &response :
         { std::make_pair(200, QByteArray("{}")), std::make_pair(200, QByteArray("[]")),
           std::make_pair(200, QByteArray(" \n[ \n ]\t")),
           std::make_pair(
                   200,
                   QByteArray(
                           R"({"document":"900150983cd24fb0d6963f7d28e17f72","progress":null,"percentage":null,"timestamp":null,"device":"Grimmory","device_id":"Grimmory"})")),
           std::make_pair(404, QByteArray(R"({"status":"not found"})")),
           std::make_pair(
                   404,
                   QByteArray(
                           R"({"status":404,"message":"No progress found for user and book","timestamp":"2026-11-15T12:00:00"})")) }) {
        network.status = response.first;
        network.response = response.second;
        network.failures = network.status == 404 ? 1 : 0;
        network.transportError = QNetworkReply::ContentNotFoundError;
        const int before = network.calls;
        bool uploaded = false;
        client.pull(digest, [&](kosync::Progress remote, QString failure) {
            pulled(remote, failure);
            if (!failure.isEmpty())
                return;
            kosync::Reconciler sync;
            if (sync.observe(remote, local.position, client.deviceId())
                != kosync::Reconciler::Action::Upload)
                return;
            network.status = 200;
            network.response = "{\"document\":\"" + digest + "\",\"timestamp\":124}";
            client.push(digest, local, {}, [&](QString failure) {
                uploaded = failure.isEmpty();
                done(failure);
            });
        });
        wait(client);
        require(error.isEmpty() && !received.found && uploaded && network.calls == before + 2
                        && network.operation == QNetworkAccessManager::PutOperation,
                "empty progress or the structured missing-progress 404 permits the first upload");
    }
    const auto uploadedProgress = network.payload;
    {
        Network peerNetwork;
        peerNetwork.response = R"({"authorized":"OK"})";
        kosync::Client peer(path + ".peer", nullptr, &peerNetwork);
        peer.login("https://sync.example/prefix", "reader", "secret", done);
        wait(peer);
        require(error.isEmpty() && peer.deviceId() != client.deviceId(),
                "a second reader has its own device identity");
        peerNetwork.response = uploadedProgress;
        peer.pull(digest, pulled);
        wait(peer);
        require(error.isEmpty() && received.found && received.position == local.position
                        && received.deviceId == client.deviceId(),
                "a second reader retrieves the first uploaded position unchanged");
        kosync::Reconciler sync;
        require(sync.observe(received, "different-local", peer.deviceId())
                        == kosync::Reconciler::Action::Choose,
                "progress created after a 404 still requires a remote conflict choice");
        peerNetwork.status = 404;
        peerNetwork.response = R"({"status":"not found"})";
        peer.pull(digest, pulled);
        wait(peer);
        require(error.isEmpty() && !received.found
                        && sync.observe(received, "different-local", peer.deviceId())
                                == kosync::Reconciler::Action::Choose,
                "a missing-progress response without a Qt error cannot clear a pending conflict");
    }
    network.status = 404;
    for (const auto &body :
         { QByteArray("{}"), QByteArray("[]"), QByteArray("not found"),
           QByteArray("<html>Not Found</html>"), QByteArray(R"({"error":"not found"})"),
           QByteArray(R"({"status":"Not Found"})"),
           QByteArray(R"({"status":"not found","progress":"private"})"),
           QByteArray(
                   R"({"status":404,"message":"Book not found for hash aaaa","timestamp":"2026-11-15T12:00:00"})"),
           QByteArray(
                   R"({"status":404,"message":"Resource not found.","timestamp":"2026-11-15T12:00:00"})"),
           QByteArray(
                   R"({"status":401,"message":"No progress found for user and book","timestamp":"2026-11-15T12:00:00"})"),
           QByteArray(
                   R"({"status":404,"message":"No progress found for user and book","timestamp":"2026-11-15T12:00:00","progress":"private"})"),
           QByteArray(R"({"status":"not found"})") + QByteArray(17000, ' '),
           QByteArray(R"({"status":"not found"} trailing)") }) {
        network.response = body;
        const int before = network.calls;
        client.pull(digest, pulled);
        wait(client);
        require(!error.isEmpty() && !received.found && network.calls == before + 1,
                "an unrecognized or oversized 404 remains a failed read without retries");
    }
    network.response = R"({"status":"not found"})";
    client.login("https://another.example", "reader", "secret", done);
    wait(client);
    require(!error.isEmpty(), "missing-progress JSON cannot authenticate an account");
    client.push(digest, local, {}, done);
    wait(client);
    require(!error.isEmpty(), "missing-progress JSON cannot acknowledge an upload");
    network.failures = 1;
    network.transportError = QNetworkReply::SslHandshakeFailedError;
    client.pull(digest, pulled);
    wait(client);
    require(!error.isEmpty(), "a transport failure cannot become missing progress");
    network.status = 200;
    network.response =
            R"({"progress":"/body/DocFragment[2]/body/p[3]/text().0","percentage":0.42,"device":"KOReader","device_id":"other","timestamp":123})";
    client.pull(digest, pulled);
    wait(client);
    require(error.isEmpty() && received.found && received.percentage == 0.42
                    && received.deviceId == "other",
            "KOReader progress parses without changing its XPointer");
    network.response = "{\"document\":\"" + digest + "\",\"timestamp\":124}";
    auto blaze = received;
    blaze.position = "/body[1]/DocFragment[2]/body[1]/p[3]/text()[1].0";
    client.push(digest, blaze, {}, done);
    wait(client);
    require(error.isEmpty()
                    && QJsonDocument::fromJson(network.payload)
                                    .object()
                                    .value("progress")
                                    .toString()
                            == "/body/DocFragment[2]/body/p[3]/text()[1].0",
            "an upload sends both bodies without [1]");
    {
        auto boundary = blaze;
        boundary.position = blaze.position.leftJustified(4096, 'x');
        boundary.percentage = 1;
        client.push(digest, boundary, {}, done);
        wait(client);
        const auto sent = QJsonDocument::fromJson(network.payload).object();
        require(error.isEmpty() && sent.value("percentage").toDouble() == 1
                        && sent.value("progress").toString()
                                == kosync::uploadPosition(boundary.position),
                "the longest allowed position can be uploaded at book end");
        const auto calls = network.calls;
        boundary.position += 'x';
        client.push(digest, boundary, {}, done);
        require(!error.isEmpty() && network.calls == calls,
                "position length is checked before removing the two body indices");
        error.clear();
        boundary.position = blaze.position;
        boundary.percentage = std::numeric_limits<double>::quiet_NaN();
        client.push(digest, boundary, {}, done);
        require(!error.isEmpty() && network.calls == calls,
                "non-finite progress fails before the upload starts");
    }
    client.push(digest, received, {}, done);
    wait(client);
    const auto payload = QJsonDocument::fromJson(network.payload).object();
    require(error.isEmpty() && network.operation == QNetworkAccessManager::PutOperation
                    && payload.value("progress").toString() == received.position
                    && payload.value("document").toString() == digest
                    && payload.value("device_id").toString() == client.deviceId()
                    && payload.value("percentage").toDouble() == 0.42
                    && payload.value("device").toString() == QString::fromUtf8("Nico’s Kobo"),
            "upload uses stable document and device identity with precise position");
    {
        // KOReader's "Send document metadata": off by default, and then the
        // upload has no metadata at all.
        const kosync::Metadata metadata{ "Type Tester.epub", "Trevelyan's Type Tester", {} };
        require(!client.sendMetadata() && !payload.contains("metadata"),
                "document metadata is not sent by default");
        client.push(digest, received, metadata, done);
        wait(client);
        require(error.isEmpty()
                        && !QJsonDocument::fromJson(network.payload).object().contains("metadata"),
                "metadata stays local until the user opts in");
        require(client.setSendMetadata(true) && client.sendMetadata(), "opt in to metadata");
        client.push(digest, received, metadata, done);
        wait(client);
        const auto sent =
                QJsonDocument::fromJson(network.payload).object().value("metadata").toObject();
        require(error.isEmpty() && sent.value("filename").toString() == metadata.filename
                        && sent.value("title").toString() == metadata.title
                        && !sent.contains("authors") && sent.size() == 2,
                "opted-in uploads carry KOReader's metadata object without empty fields");
        // Without a title, the file name without its extension is the title,
        // as KOReader's display title is.
        for (const QString &file :
             { QString("Untitled.Draft.epub"), QString("Untitled.Draft.Fb2.Zip") }) {
            client.push(digest, received, { file, {}, {} }, done);
            wait(client);
            const auto untitled =
                    QJsonDocument::fromJson(network.payload).object().value("metadata").toObject();
            require(error.isEmpty() && untitled.value("filename").toString() == file
                            && untitled.value("title").toString() == "Untitled.Draft",
                    "a book without a title sends its file name as the title");
        }
        client.push(digest, received, {}, done);
        wait(client);
        require(error.isEmpty()
                        && !QJsonDocument::fromJson(network.payload).object().contains("metadata"),
                "a book without any metadata sends no empty object");
        kosync::Client restarted(path, nullptr, &network);
        require(restarted.sendMetadata(), "the metadata choice survives restart");
        require(client.setSendMetadata(false) && !client.sendMetadata(), "opt out again");
        client.push(digest, received, metadata, done);
        wait(client);
        require(error.isEmpty()
                        && !QJsonDocument::fromJson(network.payload).object().contains("metadata"),
                "opting out stops sending metadata");
        QFile stored(path);
        require(stored.open(QIODevice::ReadOnly), "read the metadata choice");
        auto invalid = QJsonDocument::fromJson(stored.readAll()).object();
        stored.close();
        invalid["send_metadata"] = "yes";
        const auto invalidPath = path + ".metadata";
        save(invalidPath, QJsonDocument(invalid).toJson());
        kosync::Client fallback(invalidPath, nullptr, &network);
        require(!fallback.sendMetadata() && fallback.storageError().isEmpty()
                        && fallback.setMode(fallback.mode()),
                "an invalid metadata choice reads as off and does not block writes");
    }
    for (const auto &body :
         { QByteArray("[{}]"), QByteArray("[null]"), QByteArray("null"), QByteArray("oops"),
           QByteArray(R"({"percentage":0.5})"), QByteArray(17000, 'x') }) {
        network.response = body;
        client.pull(digest, pulled);
        wait(client);
        require(!error.isEmpty() && !received.found,
                "malformed or oversized responses cannot supply progress");
    }
    network.response = "[]";
    client.login("https://another.example", "reader", "secret", done);
    wait(client);
    require(error == strings::get("kosync.invalid_response"),
            "an empty array cannot authenticate an account");
    client.push(digest, local, {}, done);
    wait(client);
    require(error == strings::get("kosync.invalid_response"),
            "an empty array cannot acknowledge an upload");
    for (const int status : { 204, 301, 401, 404, 500, 502 }) {
        network.status = status;
        const int before = network.calls;
        client.pull(digest, pulled);
        wait(client);
        require(!error.isEmpty() && network.calls == before + 1,
                "errors do not redirect or retry credentials");
    }
    network.status = 401;
    client.login("https://another.example", "wrong", "wrong", done);
    wait(client);
    require(!error.isEmpty() && client.server() == "https://sync.example/prefix"
                    && client.username() == "reader",
            "failed replacement login retains the existing account");
    network.status = 200;
    const int beforeCancel = completed;
    client.pull(digest, pulled);
    client.cancel();
    QCoreApplication::processEvents();
    require(!client.busy() && completed == beforeCancel, "cancellation suppresses stale callbacks");
    require(client.lastSync() == synced, "failed requests and cancellation retain last sync");
    require(client.setDeviceName({}) && client.deviceName() == "Kobo Clara BW (Kobalt)",
            "clearing a name restores the platform default");
    kosync::Client resetName(path);
    resetName.setDefaultDeviceName("Kobo Clara BW (Kobalt)");
    require(resetName.customDeviceName().isEmpty() && resetName.deviceName() == client.deviceName(),
            "automatic naming survives restart");
    network.response = R"({"authorized":"OK"})";
    client.login("https://another.example", "other-reader", "test-password", done);
    wait(client);
    require(error.isEmpty() && !client.lastSync().isValid(),
            "a different account clears the old last sync");
    require(client.logout() && !client.signedIn(), "sign out clears the saved key");
    kosync::Client signedOut(path, nullptr, &network);
    require(!signedOut.signedIn(), "sign out survives restart");
    {
        const auto matchingPath = path + ".matching";
        auto legacy = QJsonDocument::fromJson(accountBytes).object();
        legacy.remove("match_method");
        legacy["extra"] = "preserve";
        save(matchingPath, QJsonDocument(legacy).toJson());
        kosync::Client matching(matchingPath, nullptr, &network);
        require(!matching.filenameMatching(), "existing profiles default to binary matching");
        const auto deviceId = matching.deviceId();
        require(matching.recordSyncSuccess() && matching.setFilenameMatching(true)
                        && matching.filenameMatching() && !matching.lastSync().isValid(),
                "switching matching method clears the old document's last-sync timestamp");
        require(matching.setDeviceName("Matching reader") && matching.setMode(kosync::Mode::Manual),
                "edit filename-mode preferences");
        kosync::Client restored(matchingPath, nullptr, &network);
        require(restored.filenameMatching() && restored.signedIn()
                        && restored.deviceId() == deviceId && restored.username() == "reader"
                        && restored.server() == "https://sync.example/prefix"
                        && restored.customDeviceName() == "Matching reader" && !restored.automatic()
                        && !restored.lastSync().isValid(),
                "matching preference survives restart and other edits without changing account identity");
        network.response = "{}";
        matching.pull(digest, pulled);
        require(!matching.setFilenameMatching(false) && matching.filenameMatching(),
                "in-flight exchanges block matching changes");
        wait(matching);
        network.response = R"({"authorized":"OK"})";
        matching.login("https://sync.example/prefix", "reader", "pässword", done);
        wait(matching);
        require(error.isEmpty() && matching.filenameMatching(),
                "authentication preserves matching preference");
        require(matching.setFilenameMatching(false) && !matching.filenameMatching(),
                "binary matching can be restored");
        QFile stored(matchingPath);
        require(stored.open(QIODevice::ReadOnly), "read matching preference");
        const auto bytes = stored.readAll();
        stored.close();
        auto unsupported = QJsonDocument::fromJson(bytes).object();
        require(unsupported.value("extra").toString() == "preserve",
                "matching edits preserve unknown optional fields");
        unsupported["match_method"] = "future";
        const auto futureBytes = QJsonDocument(unsupported).toJson();
        save(matchingPath, futureBytes);
        require(!matching.setMode(kosync::Mode::Automatic),
                "a matching method changed externally also blocks existing clients from overwriting it");
        kosync::Client invalid(matchingPath);
        require(!invalid.storageError().isEmpty() && !invalid.setFilenameMatching(true),
                "unsupported matching method blocks writes");
        require(stored.open(QIODevice::ReadOnly) && stored.readAll() == futureBytes,
                "unsupported matching preference remains untouched");
    }
    {
        Network retryNetwork;
        retryNetwork.response = R"({"authorized":"OK"})";
        retryNetwork.failures = 1;
        kosync::Client retrying(path + ".retry", nullptr, &retryNetwork);
        retrying.login("https://retry.example", "reader", "test-password", done);
        wait(retrying, 3000);
        require(error.isEmpty() && retrying.signedIn() && retryNetwork.calls == 2,
                "login recovers from a transient connection failure without re-entering credentials");
        require(retrying.recordSyncSuccess(), "record a baseline before retry checks");
        const auto lastSuccess = retrying.lastSync();
        retryNetwork.response = "{}";
        retryNetwork.failures = 10;
        int before = retryNetwork.calls;
        retrying.pull(digest, pulled);
        wait(retrying, 8000);
        require(!error.isEmpty() && retryNetwork.calls == before + 4
                        && retrying.lastSync() == lastSuccess,
                "persistent offline failures stop after bounded read retries without advancing last sync");
        retryNetwork.failures = 1;
        retryNetwork.transportError = QNetworkReply::SslHandshakeFailedError;
        before = retryNetwork.calls;
        retrying.pull(digest, pulled);
        wait(retrying);
        require(!error.isEmpty() && retryNetwork.calls == before + 1,
                "TLS failures are not retried");
        retryNetwork.failures = 0;
        for (const int status : { 401, 404, 500 }) {
            retryNetwork.status = status;
            before = retryNetwork.calls;
            retrying.pull(digest, pulled);
            wait(retrying);
            require(!error.isEmpty() && retryNetwork.calls == before + 1,
                    "HTTP failures are not retried");
        }
        retryNetwork.status = 200;
        retryNetwork.transportError = QNetworkReply::ConnectionRefusedError;
        retryNetwork.failures = 1;
        before = retryNetwork.calls;
        retrying.push(digest, { "local", {}, {}, 0.5 }, {}, done);
        wait(retrying);
        require(!error.isEmpty() && retryNetwork.calls == before + 1,
                "uploads are never retried after an ambiguous transport failure");
        retryNetwork.failures = 1;
        before = retryNetwork.calls;
        retrying.pull(digest, pulled, false);
        wait(retrying);
        require(!error.isEmpty() && retryNetwork.calls == before + 1,
                "background and final reads can opt out of retries");
        retryNetwork.failures = 1;
        before = retryNetwork.calls;
        int replies = 0;
        retrying.pull(digest, [&](kosync::Progress, QString) { ++replies; });
        QEventLoop firstFailure;
        QTimer::singleShot(10, &firstFailure, &QEventLoop::quit);
        firstFailure.exec();
        require(!retryNetwork.lastReply || retryNetwork.lastReply->isFinished(),
                "the first transport failure was delivered before cancellation");
        require(retrying.busy() && !retrying.setFilenameMatching(true),
                "pending retry remains busy and blocks identity changes");
        retrying.cancel();
        require(!retrying.busy(), "cancel clears a scheduled retry immediately");
        QEventLoop cancelled;
        QTimer::singleShot(700, &cancelled, &QEventLoop::quit);
        cancelled.exec();
        require(replies == 0 && retryNetwork.calls == before + 1,
                "cancel suppresses the delayed request and its callback");
        retryNetwork.failures = 0;
        retrying.pull(digest, [&](kosync::Progress, QString failure) {
            require(failure.isEmpty(), "retry cancellation permits a fresh sync");
            ++replies;
        });
        wait(retrying);
        require(replies == 1, "a later sync finishes exactly once");
    }
    save(path, R"({"schema":99,"private":"preserve"})");
    require(!reopened.setMode(kosync::Mode::Automatic),
            "newer account schema blocks writes even after client construction");
    const bool explanation = reopened.manualExplanation();
    require(!reopened.setManualExplanation(!explanation)
                    && reopened.manualExplanation() == explanation,
            "a rejected preference write preserves the explanation in memory");
    kosync::Client future(path, nullptr, &network);
    require(!future.signedIn() && !future.logout(), "unsupported saved account is not overwritten");
    return 0;
}
