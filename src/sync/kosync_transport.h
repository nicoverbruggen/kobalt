#pragma once
#include "kosync_lookup.h"
#include "http_headers.h"
#include <QJsonObject>
#include <QElapsedTimer>
#include <QTimer>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QUrl>
#include <functional>

class QNetworkReply;

namespace kobalt::kosync {
// GUI thread only. Includes DNS, retries, transfers and recent completions.
// Native idle handling must not remove a connection that KOSync is using.
bool networkInUse(int idleMilliseconds);

namespace detail {
QString failure(const char *code, const char *phase, QJsonObject fields = {});

// The client is the Qt connection context and owns this transport. Injected
// network and lookup objects must outlive the client.
class Transport final
{
public:
    Transport(QObject &context, QNetworkAccessManager *network, HostLookup *lookup);
    ~Transport();

    bool busy() const
    {
        return !reply_.isNull() || probingLogin() || retryTimer_.isActive()
                || (lookup_ && lookup_->busy());
    }

    bool probingLogin() const { return !probeReply_.isNull() && !checkingSavedServer_; }

    void setHeaders(const QUrl &server, const HttpHeaders &headers);
    void cancel();
    using Response = std::function<void(int, QJsonObject, QString)>;
    void request(const QByteArray &method, const QString &path, const QUrl &server,
                 const QString &username, const QByteArray &key, const QJsonObject &body,
                 Response done, bool retryTransient = true);

    using Discovery = std::function<void(const QUrl &, const QString &system)>;
    void discoverServer(const QUrl &server, Discovery done);
    // A saved-account probe can run alongside a progress request.
    bool discoverSavedServer(const QUrl &server, const QString &username, const QByteArray &key,
                             std::function<void(const QString &)> done);
    void probeCrosspoint(const QUrl &server, const QString &username, const QByteArray &key,
                         std::function<void(const QString &)> done);
    void cancelProbe();

private:
    void applyHeaders(QNetworkRequest &request) const;
    QUrl headerServer_;
    HttpHeaders headers_;
    void observeNetworkState();
    void probeServer(const QUrl &page, std::function<void(QByteArray)> done,
                     const QString &username = {}, const QByteArray &key = {});
    void requestAttempt(const QByteArray &method, const QString &path, const QUrl &server,
                        const QString &username, const QByteArray &key, const QJsonObject &body,
                        Response done, int attempt, int lookupAttempt = 0);
    void sendRequest(const QByteArray &method, const QString &path, const QUrl &server,
                     const QString &username, const QByteArray &key, const QJsonObject &body,
                     Response done, int attempt);
    bool retryRequest(const QByteArray &method, const QString &path, const QUrl &server,
                      const QString &username, const QByteArray &key, const QJsonObject &body,
                      Response done, int attempt);

    QObject &context_;
    QTimer retryTimer_;
    QElapsedTimer requestElapsed_;
    QNetworkAccessManager ownedNetwork_;
    QNetworkAccessManager *network_;
    QPointer<QNetworkReply> reply_, probeReply_;
    bool checkingSavedServer_ = false;
    HostLookup ownedLookup_;
    HostLookup *lookup_;
};
} // namespace detail
} // namespace kobalt::kosync
