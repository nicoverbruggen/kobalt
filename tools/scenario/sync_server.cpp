#include "sync_server.h"
#include "platform/api/reader_host_services.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <cstring>
#include <memory>

namespace kobalt::scenario {
namespace {
// The account that the check scenarios sign in with.
const char account[] = "kobalt-check";
const char password[] = "kobalt-check-password";

struct Server
{
    bool running = false;
    int uploads = 0, refused = 0;
    QJsonObject progress;
};

Server &server()
{
    static Server state;
    return state;
}

// An answer that finishes on the next pass of the event loop.
class Reply final : public QNetworkReply
{
public:
    Reply(const QNetworkRequest &request, int status, const QJsonObject &body, QObject *parent)
        : QNetworkReply(parent), bytes(QJsonDocument(body).toJson(QJsonDocument::Compact))
    {
        setRequest(request);
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        if (status == 401)
            setError(AuthenticationRequiredError, "refused");
        else if (status != 200)
            setError(ContentNotFoundError, "not found");
        open(QIODevice::ReadOnly);
        qt::later(0, this, [this] {
            if (!isFinished())
                end();
        });
    }

    void abort() override
    {
        if (isFinished())
            return;
        setError(OperationCanceledError, "cancelled");
        end();
    }

    qint64 bytesAvailable() const override
    {
        return bytes.size() - offset + QNetworkReply::bytesAvailable();
    }

protected:
    qint64 readData(char *output, qint64 maximum) override
    {
        const auto count = qMin<qint64>(maximum, bytes.size() - offset);
        if (count <= 0)
            return -1;
        std::memcpy(output, bytes.constData() + offset, size_t(count));
        offset += count;
        return count;
    }

private:
    void end()
    {
        setFinished(true);
        emit finished();
    }

    QByteArray bytes;
    qint64 offset = 0;
};

class Network final : public QNetworkAccessManager
{
protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request,
                                 QIODevice *data) override
    {
        auto &state = server();
        const auto path = request.url().path();
        const auto answer = [&](int status, const QJsonObject &body) {
            diagnostic("scenario-sync-request",
                       qt::object({ { "path", path }, { "status", status } }));
            return new Reply(request, status, body, this);
        };
        // Pages and routes that tell the server types apart do not exist here.
        const bool progress = path.startsWith("/syncs/progress");
        if (!progress && path != "/users/auth")
            return answer(404, {});
        const auto key = QCryptographicHash::hash(password, QCryptographicHash::Md5).toHex();
        if (request.rawHeader("x-auth-user") != account || request.rawHeader("x-auth-key") != key) {
            ++state.refused;
            return answer(401, qt::object({ { "message", "Unauthorized" } }));
        }
        if (!progress)
            return answer(200, qt::object({ { "authorized", "OK" } }));
        if (operation == PutOperation) {
            ++state.uploads;
            state.progress =
                    QJsonDocument::fromJson(data ? data->readAll() : QByteArray()).object();
            state.progress["timestamp"] = double(QDateTime::currentMSecsSinceEpoch() / 1000);
            return answer(200,
                          qt::object({ { "document", state.progress.value("document") },
                                       { "timestamp", state.progress.value("timestamp") } }));
        }
        const bool found = path.endsWith('/' + state.progress.value("document").toString());
        return answer(200, found ? state.progress : QJsonObject());
    }
};
} // namespace

QString controlSyncServer(const QString &action)
{
    auto &state = server();
    if (action == "start") {
        state = {};
        state.running = true;
    } else if (action == "stop") {
        state = {};
    } else if (action == "other-device") {
        if (state.progress.isEmpty())
            return "the sync server has no progress";
        state.progress["device"] = QStringLiteral("Other reader");
        state.progress["device_id"] = QStringLiteral("other-reader");
    } else {
        return "unknown sync server action " + action;
    }
    return {};
}

QJsonObject syncServerState()
{
    const auto &state = server();
    if (!state.running)
        return {};
    return qt::object({ { "uploads", state.uploads },
                        { "refused", state.refused },
                        { "percentage", state.progress.value("percentage") },
                        { "device", state.progress.value("device") } });
}

void useSyncServer(ReaderHostServices &services)
{
    if (!server().running)
        return;
    services.integrations.kosyncHttp = [] { return std::make_unique<Network>(); };
    // The server is always there, so the reader must not turn on Wi-Fi for it.
    services.integrations.syncNetwork = {};
}
} // namespace kobalt::scenario
