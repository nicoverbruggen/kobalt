#include "kosync_transport.h"
#include <QBuffer>
#include "kosync_progress.h"
#include "storage/reader_storage.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSet>
#include <QSslError>
#include <fcntl.h>
#include <unistd.h>
#include <memory>
#include <utility>
#ifdef Q_OS_ANDROID
#  include "platform/api/background_sync.h"
#endif

namespace kobalt::kosync {
namespace {
struct NetworkUse
{
    QSet<const detail::Transport *> transports;
    QElapsedTimer activity;

    NetworkUse() { activity.invalidate(); }
};

NetworkUse &networkUse()
{
    static NetworkUse use;
    return use;
}

bool transientNetworkError(QNetworkReply::NetworkError error)
{
    switch (error) {
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::HostNotFoundError:
    case QNetworkReply::TimeoutError:
    case QNetworkReply::TemporaryNetworkFailureError:
    case QNetworkReply::NetworkSessionFailedError:
        return true;
    default:
        return false;
    }
}

// These labels come only from our request contract, never from a URL or a reply.
const char *requestPhase(const QString &path, const QByteArray &method)
{
    return path == "/users/auth" ? "sign-in"
            : method == "GET"    ? "read-position"
                                 : "upload-position";
}

const char *transportFailure(QNetworkReply::NetworkError error)
{
    switch (error) {
    case QNetworkReply::HostNotFoundError:
        return "kosync.dns_error";
    case QNetworkReply::ConnectionRefusedError:
        return "kosync.connection_refused";
    case QNetworkReply::RemoteHostClosedError:
        return "kosync.connection_closed";
    case QNetworkReply::SslHandshakeFailedError:
        return "kosync.tls_error";
    case QNetworkReply::TimeoutError:
        return "kosync.timeout_error";
    case QNetworkReply::OperationCanceledError:
        return "kosync.interrupted";
    default:
        return "kosync.network_error";
    }
}

const char *httpFailure(int status)
{
    if (status == 401)
        return "kosync.auth_error";
    if (status == 403)
        return "kosync.forbidden";
    if (status >= 300 && status < 400)
        return "kosync.redirect_error";
    if (status == 404 || status == 405)
        return "kosync.route_error";
    if (status == 429)
        return "kosync.rate_limited";
    if (status >= 500)
        return "kosync.server_error";
    return "kosync.http_error";
}
} // namespace

bool networkInUse(int idleMilliseconds)
{
    const auto &use = networkUse();
    for (const auto *transport : use.transports) {
        if (transport->busy())
            return true;
    }
    return use.activity.isValid() && use.activity.elapsed() < idleMilliseconds;
}

namespace detail {
QString failure(const char *code, const char *phase, QJsonObject fields)
{
    fields["phase"] = QString::fromLatin1(phase);
    fields["code"] = QString::fromLatin1(code);
    // Fixed, translated guidance is safe even when the server returns hostile text.
    fields["guidance"] = strings::get(code);
    diagnostic("kosync-failure", fields, DiagnosticSeverity::Warning);
    return strings::get(code);
}

Transport::Transport(QObject &context, QNetworkAccessManager *network, HostLookup *lookup)
    : context_(context), network_(network ? network : &ownedNetwork_), lookup_(lookup)
{
    networkUse().transports.insert(this);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    if (!lookup_ && !network)
        lookup_ = &ownedLookup_;
#endif
    retryTimer_.setSingleShot(true);
    observeNetworkState();
}

void Transport::observeNetworkState()
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0) && !defined(QT_NO_BEARERMANAGEMENT)
    QObject::connect(network_, &QNetworkAccessManager::networkAccessibleChanged, &context_,
                     [](QNetworkAccessManager::NetworkAccessibility value) {
                         diagnostic("kosync-qt-network-state",
                                    qt::object({ { "accessible", int(value) } }));
                     });
#endif
}

Transport::~Transport()
{
    cancel();
    networkUse().transports.remove(this);
}

void Transport::cancel()
{
    if (busy())
        networkUse().activity.start();
    if (lookup_)
        lookup_->cancel();
    retryTimer_.stop();
    QObject::disconnect(&retryTimer_, nullptr, &context_, nullptr);
    cancelProbe();
    if (!reply_)
        return;
    auto *reply = reply_.data();
    auto fields = qt::object(
            { { "elapsed_ms", double(requestElapsed_.elapsed()) },
              { "network_error", int(reply->error()) },
              { "finished", reply->isFinished() },
              { "http_status", reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() },
              { "encrypted",
                reply->attribute(QNetworkRequest::ConnectionEncryptedAttribute).toBool() } });
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0) && !defined(QT_NO_BEARERMANAGEMENT)
    fields["qt_network_accessible"] = int(network_->networkAccessible());
#endif
    diagnostic("kosync-request-cancelled", fields);
    reply_ = nullptr;
    QObject::disconnect(reply, nullptr, &context_, nullptr);
    reply->abort();
    // A cancelled TLS handshake can hold later requests in Qt's connection
    // pool. This client owns its transport, so drop that pool when cancelling.
    network_->clearAccessCache();
    reply->deleteLater();
}

void Transport::cancelProbe()
{
    const bool loginProbe = !checkingSavedServer_;
    checkingSavedServer_ = false;
    if (!probeReply_)
        return;
    auto *reply = probeReply_.data();
    probeReply_ = nullptr;
    QObject::disconnect(reply, nullptr, &context_, nullptr);
    reply->abort();
    if (loginProbe)
        network_->clearAccessCache();
    reply->deleteLater();
}

void Transport::setHeaders(const QUrl &server, const HttpHeaders &headers)
{
    headerServer_ = server;
    headers_ = headers;
}

void Transport::applyHeaders(QNetworkRequest &request) const
{
    const auto url = request.url();
    if (url.scheme() != headerServer_.scheme() || url.authority() != headerServer_.authority())
        return;
    for (const auto &header : headers_) {
        if (!header.name.isEmpty())
            request.setRawHeader(header.name.toLatin1(), header.value.toLatin1());
    }
}

void Transport::request(const QByteArray &method, const QString &path, const QUrl &server,
                        const QString &username, const QByteArray &key, const QJsonObject &body,
                        Response done, bool retryTransient)
{
    if (busy()) {
        done(0, {}, strings::get("kosync.busy"));
        return;
    }
#ifdef Q_OS_ANDROID
    // WorkManager only reads and writes progress. Annotation requests use
    // independent endpoints and must not prevent a queued progress upload.
    if (!path.startsWith("/api/v1/clippings/") && !path.startsWith("/api/v1/bookmarks/")) {
        // The worker owns its complete GET/PUT exchange. Never block the GUI
        // thread behind it. Keep this lease through chained response callbacks.
        if (!platform::beginForegroundSync()) {
            done(0, {}, strings::get("kosync.busy"));
            return;
        }
        auto lease = std::shared_ptr<bool>(new bool(true), [](bool *held) {
            if (*held)
                platform::endForegroundSync();
            delete held;
        });
        done = [lease, callback = std::move(done)](int status, QJsonObject body, QString error) {
            callback(status, std::move(body), std::move(error));
            // A finished reply may await deleteLater while Qt is suspended.
            // Chained requests have already acquired their own lease.
            if (std::exchange(*lease, false))
                platform::endForegroundSync();
        };
    }
#endif
    networkUse().activity.start();
    requestElapsed_.start();
    requestAttempt(method, path, server, username, key, body, std::move(done),
                   retryTransient ? 0 : 3);
}

void Transport::requestAttempt(const QByteArray &method, const QString &path, const QUrl &server,
                               const QString &username, const QByteArray &key,
                               const QJsonObject &body, Response done, int attempt,
                               int lookupAttempt)
{
    if (requestElapsed_.elapsed() >= 10000) {
        done(0, {}, failure("kosync.timeout_error", requestPhase(path, method)));
        return;
    }
    if (!lookup_ || !QHostAddress(server.host()).isNull()) {
        sendRequest(method, path, server, username, key, body, std::move(done), attempt);
        return;
    }
    const int remaining = qMax(1, 10000 - int(requestElapsed_.elapsed()));
    // A lookup begun during Wi-Fi reconnection can outlive the connection
    // change. Leave time for one fresh lookup before any HTTP is sent.
    const int lookupBudget = lookupAttempt == 0 ? qMin(1000, remaining) : remaining;
    diagnostic("kosync-lookup-started",
               qt::object({ { "phase", requestPhase(path, method) },
                            { "attempt", attempt },
                            { "lookup_attempt", lookupAttempt } }));
    lookup_->start(
            server.host(), lookupBudget,
            [this, method, path, server, username, key, body, done, attempt,
             lookupAttempt](QHostInfo result) {
                diagnostic("kosync-lookup-finished",
                           qt::object({ { "phase", requestPhase(path, method) },
                                        { "error", int(result.error()) },
                                        { "elapsed_ms", double(requestElapsed_.elapsed()) },
                                        { "attempt", attempt },
                                        { "lookup_attempt", lookupAttempt },
                                        { "timed_out", lookup_->timedOut() } }));
                if (result.error() != QHostInfo::NoError || result.addresses().isEmpty()) {
                    // This is safe for manual reads and uploads too: no HTTP
                    // request has started, and the overall deadline is unchanged.
                    if (lookupAttempt == 0 && requestElapsed_.elapsed() < 10000) {
                        requestAttempt(method, path, server, username, key, body, done, attempt, 1);
                        return;
                    }
                    if (!retryRequest(method, path, server, username, key, body, done, attempt))
                        done(0, {},
                             failure(lookup_->timedOut() ? "kosync.timeout_error"
                                                         : "kosync.dns_error",
                                     requestPhase(path, method),
                                     qt::object({ { "lookup_error", int(result.error()) },
                                                  { "lookup_attempt", lookupAttempt },
                                                  { "elapsed_ms",
                                                    double(requestElapsed_.elapsed()) } })));
                    return;
                }
                // fromName fills Qt's ordinary hostname cache. Keep the URL intact
                // so HTTP authority, TLS SNI and certificate checks remain intact.
                sendRequest(method, path, server, username, key, body, done, attempt);
            });
}

bool Transport::retryRequest(const QByteArray &method, const QString &path, const QUrl &server,
                             const QString &username, const QByteArray &key,
                             const QJsonObject &body, Response done, int attempt)
{
    static const int delays[] = { 500, 1500, 3000 };
    if (method != "GET" || attempt >= 3 || requestElapsed_.elapsed() + delays[attempt] >= 10000)
        return false;
    diagnostic("kosync-retry-scheduled",
               qt::object({ { "phase", requestPhase(path, method) },
                            { "attempt", attempt },
                            { "delay_ms", delays[attempt] },
                            { "elapsed_ms", double(requestElapsed_.elapsed()) } }));
    network_->clearAccessCache();
    QObject::disconnect(&retryTimer_, nullptr, &context_, nullptr);
    QObject::connect(&retryTimer_, &QTimer::timeout, &context_,
                     [this, method, path, server, username, key, body, done, attempt] {
                         QObject::disconnect(&retryTimer_, nullptr, &context_, nullptr);
                         requestAttempt(method, path, server, username, key, body, done,
                                        attempt + 1);
                     });
    retryTimer_.start(delays[attempt]);
    return true;
}

void Transport::sendRequest(const QByteArray &method, const QString &path, const QUrl &server,
                            const QString &username, const QByteArray &key, const QJsonObject &body,
                            Response done, int attempt)
{
    if (requestElapsed_.elapsed() >= 10000) {
        done(0, {}, failure("kosync.timeout_error", requestPhase(path, method)));
        return;
    }
    QUrl url = server;
    url.setPath(server.path() + path.section('?', 0, 0));
    if (path.contains('?'))
        url.setQuery(path.section('?', 1));
    QNetworkRequest request(url);
    applyHeaders(request);
    request.setRawHeader("Accept", "application/vnd.koreader.v1+json");
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    if (key.startsWith("Basic ")) {
        request.setRawHeader("Authorization", key);
    } else {
        request.setRawHeader("x-auth-user", username.toUtf8());
        request.setRawHeader("x-auth-key", key);
    }
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
#endif
    QNetworkReply *reply;
    if (method == "PATCH") {
        auto *buffer = new QBuffer;
        buffer->setData(QJsonDocument(body).toJson(QJsonDocument::Compact));
        buffer->open(QIODevice::ReadOnly);
        reply = network_->sendCustomRequest(request, method, buffer);
        buffer->setParent(reply);
    } else if (method == "GET")
        reply = network_->get(request);
    else
        reply = network_->put(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    reply_ = reply;
    diagnostic("kosync-request-started",
               qt::object({ { "phase", requestPhase(path, method) },
                            { "method", QString::fromLatin1(method) },
                            { "attempt", attempt } }));
    QObject::connect(reply, &QNetworkReply::encrypted, &context_, [path, method] {
        diagnostic("kosync-tls-connected", qt::object({ { "phase", requestPhase(path, method) } }));
    });
    QObject::connect(reply, &QNetworkReply::sslErrors, &context_,
                     [path, method](const QList<QSslError> &errors) {
                         QJsonArray codes;
                         for (const auto &error : errors) {
                             if (codes.size() == 16)
                                 break;
                             codes.append(int(error.error()));
                         }
                         diagnostic("kosync-tls-errors",
                                    qt::object({ { "phase", requestPhase(path, method) },
                                                 { "codes", codes },
                                                 { "omitted", errors.size() - codes.size() } }),
                                    kobalt::DiagnosticSeverity::Error);
                     });
    auto *timeout = new QTimer(reply);
    timeout->setSingleShot(true);
    auto timedOut = std::make_shared<bool>(false);
    QObject::connect(timeout, &QTimer::timeout, reply, [reply, timedOut] {
        *timedOut = true;
        reply->abort();
    });
    timeout->start(qMax(1, 10000 - int(requestElapsed_.elapsed())));
    // Full clipping pages include notes and color. Limit all other requests as before.
    const qint64 limit = path.startsWith("/api/v1/") ? 512 * 1024 : storage::maxJsonBytes;
    reply->setReadBufferSize(limit + 1);
    auto bytes = std::make_shared<QByteArray>();
    auto drain = [reply, bytes, limit] {
        bytes->append(reply->read(limit + 1 - bytes->size()));
        if (bytes->size() > limit)
            reply->abort();
    };
    QObject::connect(reply, &QNetworkReply::readyRead, &context_, drain);
    QObject::connect(
            reply, &QNetworkReply::finished, &context_,
            [this, reply, bytes, drain, done, method, path, server, username, key, body, attempt,
             timedOut, timeout, limit] {
                if (reply_ != reply)
                    return;
                timeout->stop();
                drain();
                reply_ = nullptr;
                networkUse().activity.start();
                reply->deleteLater();
                const int status =
                        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                {
                    auto fields =
                            qt::object({ { "network_error", int(reply->error()) },
                                         { "http_status", status },
                                         { "phase", requestPhase(path, method) },
                                         { "method", QString::fromLatin1(method) },
                                         { "attempt", attempt },
                                         { "elapsed_ms", double(requestElapsed_.elapsed()) } });
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0) && !defined(QT_NO_BEARERMANAGEMENT)
                    fields["qt_network_accessible"] = int(network_->networkAccessible());
#endif
                    // Keep URLs, authentication, response bodies and book IDs out of diagnostics.
                    diagnostic("kosync-request-finished", fields);
                }
                // Retry only reads whose transport failed. A PUT may already have reached
                // the server; authentication, TLS and HTTP failures need an explicit fix.
                if (!*timedOut && bytes->size() <= limit && status == 0
                    && transientNetworkError(reply->error())
                    && retryRequest(method, path, server, username, key, body, done, attempt))
                    return;
                // Only a known missing-progress response permits an upload.
                // Qt reports an HTTP 404 as ContentNotFoundError.
                if (method == "GET" && path.startsWith("/syncs/progress/") && status == 404
                    && !*timedOut && bytes->size() <= limit
                    && (reply->error() == QNetworkReply::NoError
                        || reply->error() == QNetworkReply::ContentNotFoundError)) {
                    QJsonParseError error;
                    const auto document = QJsonDocument::fromJson(*bytes, &error);
                    if (error.error == QJsonParseError::NoError && document.isObject()
                        && missingProgress(document.object())) {
                        done(status, {}, {});
                        return;
                    }
                }
                if (reply->error() != QNetworkReply::NoError || status != 200
                    || bytes->size() > limit) {
                    // Qt opens sockets on its own thread, so errno here says nothing.
                    // A transport failure checks whether descriptors ran out now.
                    if (status == 0) {
                        const int probe = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
                        if (probe >= 0)
                            ::close(probe);
                        else
                            reportDescriptorExhaustion("kosync-request");
                    }
                    const auto code = status >= 300 ? httpFailure(status)
                            : bytes->size() > limit ? "kosync.response_too_large"
                            : *timedOut             ? "kosync.timeout_error"
                            : reply->error() != QNetworkReply::NoError
                            ? transportFailure(reply->error())
                            : httpFailure(status);
                    done(status, {},
                         failure(code, requestPhase(path, method),
                                 qt::object(
                                         { { "network_error", int(reply->error()) },
                                           { "http_status", status },
                                           { "attempt", attempt },
                                           { "elapsed_ms", double(requestElapsed_.elapsed()) } })));
                    return;
                }
                QJsonParseError error;
                const auto document = QJsonDocument::fromJson(*bytes, &error);
                // Some servers encode absent progress as [] instead of {}.
                if (method == "GET" && path.startsWith("/syncs/progress/") && document.isArray()
                    && document.array().isEmpty()) {
                    done(status, {}, {});
                    return;
                }
                if (error.error != QJsonParseError::NoError || !document.isObject()) {
                    diagnostic("kosync-response-invalid",
                               qt::object({ { "stage", "json" },
                                            { "parse_error", int(error.error) } }));
                    done(status, {},
                         failure("kosync.invalid_response", requestPhase(path, method),
                                 qt::object({ { "stage", "json" },
                                              { "parse_error", int(error.error) },
                                              { "http_status", status } })));
                    return;
                }
                done(status, document.object(), {});
            });
}

bool Transport::discoverSavedServer(const QUrl &server, const QString &username,
                                    const QByteArray &key,
                                    std::function<void(const QString &)> done)
{
    if (probeReply_)
        return false;
    checkingSavedServer_ = true;
    const auto finish = [this, done](const QString &system) {
        checkingSavedServer_ = false;
        done(system);
    };
    discoverServer(server,
                   [this, server, username, key, finish](const QUrl &, const QString &system) {
                       if (!system.isEmpty() || key.startsWith("Basic "))
                           return finish(system);
                       probeCrosspoint(server, username, key, finish);
                   });
    return true;
}

void Transport::probeCrosspoint(const QUrl &server, const QString &username, const QByteArray &key,
                                std::function<void(const QString &)> done)
{
    // An empty bookmark page still reports the protocol version. Never send
    // a real book ID or use a URL supplied by the landing page.
    const QString document(32, '0');
    auto url = server;
    url.setPath(server.path() + "/api/v1/bookmarks/" + document);
    url.setQuery(QStringLiteral("cursor=0&limit=1"));
    probeServer(
            url,
            [document, done](const QByteArray &bytes) {
                const auto page = QJsonDocument::fromJson(bytes).object();
                const double cursor = page.value("cursor").toDouble(-1);
                const auto items = page.value("items");
                const bool v2 = page.value("sync_version").toInt() == 2
                        && page.value("document").toString() == document && cursor >= 0
                        && cursor <= 9007199254740991.0 && cursor == qint64(cursor)
                        && page.value("more").isBool() && items.isArray()
                        && items.toArray().size() <= 1;
                done(v2 ? QStringLiteral("crosspoint") : QString());
            },
            username, key);
}

void Transport::discoverServer(const QUrl &url, Discovery finish)
{
    auto base = url;
    const auto path = url.path();
    const auto grimmoryPath = QStringLiteral("/api/koreader");
    const auto bookorbitPath = QStringLiteral("/api/v1/koreader");
    const auto calibrePath = QStringLiteral("/kosync");
    for (const auto &suffix : { grimmoryPath, bookorbitPath, calibrePath }) {
        if (path.endsWith(suffix)) {
            base.setPath(path.left(path.size() - suffix.size()));
            break;
        }
    }
    auto calibrePage = base;
    calibrePage.setPath(base.path() + calibrePath);
    const auto libraryPage = [this, url, base, bookorbitPath, grimmoryPath, finish] {
        auto page = base;
        page.setPath(base.path() + '/');
        probeServer(page, [url, base, bookorbitPath, grimmoryPath, finish](const QByteArray &html) {
            static const QRegularExpression title(
                    "<title>\\s*(Grimmory|BookOrbit)(?:\\s*:[^<]*)?\\s*</title>",
                    QRegularExpression::CaseInsensitiveOption);
            const auto brand = title.match(QString::fromUtf8(html)).captured(1).toLower();
            if (brand.isEmpty()) {
                finish(url, {});
                return;
            }
            auto resolved = base;
            resolved.setPath(base.path() + (brand == "grimmory" ? grimmoryPath : bookorbitPath));
            finish(resolved == url || base == url ? resolved : url,
                   resolved == url || base == url ? brand : QString());
        });
    };
    if (path.endsWith(grimmoryPath) || path.endsWith(bookorbitPath)) {
        libraryPage();
        return;
    }
    probeServer(calibrePage, [url, calibrePage, finish, libraryPage](const QByteArray &html) {
        const bool cwa = html.contains("<code>cwasync.koplugin</code>");
        const bool cwng = html.contains("<code>cwngsync.koplugin</code>");
        if (cwa != cwng)
            finish(calibrePage, cwng ? QStringLiteral("cwng") : QStringLiteral("cwa"));
        else if (url == calibrePage)
            finish(url, {});
        else
            libraryPage();
    });
}

void Transport::probeServer(const QUrl &page, std::function<void(QByteArray)> done,
                            const QString &username, const QByteArray &key)
{
    // Both probes get proxy headers. Only the bookmark API gets KOSync credentials.
    // Neither probe follows redirects or reuses cookies or cached credentials.
    QNetworkRequest request(page);
    applyHeaders(request);
    request.setRawHeader("Accept", key.isEmpty() ? "text/html" : "application/json");
    if (!key.isEmpty()) {
        request.setRawHeader("x-auth-user", username.toUtf8());
        request.setRawHeader("x-auth-key", key);
    }
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::ManualRedirectPolicy);
#endif
    auto *reply = network_->get(request);
    probeReply_ = reply;
    constexpr int maxPageBytes = 128 * 1024;
    auto bytes = std::make_shared<QByteArray>();
    reply->setReadBufferSize(maxPageBytes + 1);
    const auto read = [reply, bytes] {
        if (reply->isOpen())
            bytes->append(reply->read(maxPageBytes + 1 - bytes->size()));
    };
    QObject::connect(reply, &QNetworkReply::readyRead, &context_, [reply, bytes, read] {
        read();
        if (bytes->size() > maxPageBytes)
            reply->abort();
    });
    auto *timeout = new QTimer(reply);
    timeout->setSingleShot(true);
    QObject::connect(timeout, &QTimer::timeout, reply, [reply] { reply->abort(); });
    timeout->start(1500);
    QObject::connect(reply, &QNetworkReply::finished, &context_,
                     [this, reply, bytes, read, timeout, done] {
                         if (probeReply_ != reply)
                             return;
                         timeout->stop();
                         read();
                         probeReply_ = nullptr;
                         reply->deleteLater();
                         const auto status =
                                 reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                         done(reply->error() == QNetworkReply::NoError && status == 200
                                              && bytes->size() <= maxPageBytes
                                      ? *bytes
                                      : QByteArray());
                     });
}
} // namespace detail
} // namespace kobalt::kosync
