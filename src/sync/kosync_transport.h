#pragma once
#include "kosync_lookup.h"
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
        return !reply_.isNull() || (!probeReply_.isNull() && !checkingSavedServer_)
                || retryTimer_.isActive() || (lookup_ && lookup_->busy());
    }

    void cancel();
    using Response = std::function<void(int, QJsonObject, QString)>;
    void request(const QByteArray &method, const QString &path, const QUrl &server,
                 const QString &username, const QByteArray &key, const QJsonObject &body,
                 Response done, bool retryTransient = true);

    using Discovery = std::function<void(const QUrl &, const QString &system)>;
    void discoverServer(const QUrl &server, Discovery done);
    // A saved-account probe can run alongside a progress request.
    void discoverSavedServer(const QUrl &server, std::function<void(const QString &)> done);
    void cancelProbe();

private:
    void observeNetworkState();
    void probeServer(const QUrl &page, std::function<void(QByteArray)> done);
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
