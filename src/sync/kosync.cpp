#include "kosync.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include <fcntl.h>
#include <unistd.h>
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include "support/strings.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSslError>
#include <QHostAddress>
#include <QJsonArray>
#include "support/diagnostics.h"
#include <QTimer>
#include <QSet>
#include <QUuid>
#include <atomic>
#include <cmath>
#include <memory>
#include <utility>
#ifdef Q_OS_ANDROID
#  include <QJniObject>
#  include <QCoreApplication>
#  include <QtCore/qnativeinterface.h>
#endif

namespace kobalt::kosync {
namespace {
std::atomic_bool paused{ false };

struct NetworkUse
{
    QSet<const Client *> clients;
    QElapsedTimer activity;

    NetworkUse() { activity.invalidate(); }
};

NetworkUse &networkUse()
{
    static NetworkUse use;
    return use;
}
} // namespace

bool networkInUse(int idleMilliseconds)
{
    const auto &use = networkUse();
    for (const auto *client : use.clients) {
        if (client->busy())
            return true;
    }
    return use.activity.isValid() && use.activity.elapsed() < idleMilliseconds;
}

void pauseAutomatic(bool value)
{
    paused = value;
}

bool automaticPaused()
{
    return paused;
}

namespace {
QJsonObject &accountOverride()
{
    static QJsonObject account;
    return account;
}
} // namespace

void overrideAccount(const QJsonObject &account)
{
    accountOverride() = account;
}

int readingIntervalMilliseconds(const Schedule &schedule)
{
    const int interval = accountOverride().value("interval_ms").toInt();
    return interval > 0 ? interval : scheduleIntervalMilliseconds(schedule);
}

namespace {
QString message(const char *key)
{
    return strings::get(key);
}

// Every client writes the account through this one writer, so a client that
// opens later reads the account only after earlier writes finished. Never
// destroyed: a queued write can outlive its client.
storage::RecordWriter &accountWriter()
{
    // Label and timestamp updates own different fields. Keep both pending writes.
    static auto *writer = new storage::RecordWriter(storage::RecordWriter::Delivery::All);
    return *writer;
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

QString failure(const char *code, const char *phase, QJsonObject fields = {})
{
    fields["phase"] = QString::fromLatin1(phase);
    fields["code"] = QString::fromLatin1(code);
    // Fixed, translated guidance is safe even when the server returns hostile text.
    fields["guidance"] = message(code);
    diagnostic("kosync-failure", fields, DiagnosticSeverity::Warning);
    return message(code);
}

bool validDeviceName(const QString &name)
{
    if (name.size() > 128)
        return false;
    for (const auto ch : name)
        if (ch.category() == QChar::Other_Control)
            return false;
    return true;
}

bool validMatching(const QJsonObject &object)
{
    if (!object.contains("match_method"))
        return true;
    const auto method = object.value("match_method").toString();
    return method == "binary" || method == "filename";
}

bool hexDigest(const QByteArray &value)
{
    if (value.size() != 32)
        return false;
    for (const char ch : value)
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')))
            return false;
    return true;
}
} // namespace

QByteArray documentDigest(QIODevice &file)
{
    if (!file.isOpen() || file.isSequential())
        return {};
    const auto original = file.pos();
    QCryptographicHash hash(QCryptographicHash::Md5);
    bool ok = true;
    for (int sample = 0; sample < 12; ++sample) {
        // Lua's negative bit shift for the first sample places it at byte zero.
        const qint64 offset = sample == 0 ? 0 : qint64(1024) << (2 * (sample - 1));
        if (offset >= file.size())
            break;
        if (!file.seek(offset)) {
            ok = false;
            break;
        }
        const auto bytes = file.read(1024);
        if (bytes.isEmpty()) {
            ok = false;
            break;
        }
        hash.addData(bytes);
    }
    if (!file.seek(original))
        ok = false;
    return ok ? hash.result().toHex() : QByteArray();
}

QByteArray filenameDigest(const QString &path)
{
    const auto name = QFileInfo(path).fileName();
    return name.isEmpty()
            ? QByteArray()
            : QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Md5).toHex();
}

QUrl serverUrl(const QString &text)
{
    QUrl url(text.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http")
        || url.host().isEmpty() || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment())
        return {};
    auto path = url.path();
    while (path.endsWith('/'))
        path.chop(1);
    url.setPath(path);
    return url;
}

namespace {
bool officialServer(const QUrl &url)
{
    return url.scheme() == "https" && url.host() == "sync.koreader.rocks" && url.port(443) == 443
            && url.path().isEmpty();
}

QString systemLabel(const QString &system)
{
    if (system == "koreader")
        return strings::get("kosync.system_koreader");
    if (system == "cwa")
        return strings::get("kosync.system_cwa");
    if (system == "cwng")
        return strings::get("kosync.system_cwng");
    if (system == "grimmory")
        return strings::get("kosync.system_grimmory");
    if (system == "bookorbit")
        return strings::get("kosync.system_bookorbit");
    return {};
}

bool basicSystem(const QString &system)
{
    return system == "cwa" || system == "cwng";
}

int accountSchema(const QByteArray &key)
{
    return key.startsWith("Basic ") ? storage::basicSyncAccountSchema : 1;
}

bool validBasicKey(const QUrl &url, const QString &username, const QByteArray &key)
{
    if (url.scheme() != "https" || username.contains(':') || key.size() > 8192)
        return false;
    const auto encoded = key.mid(6);
    const auto decoded = QByteArray::fromBase64(encoded);
    const auto user = username.toUtf8() + ':';
    return decoded.toBase64() == encoded && decoded.startsWith(user) && decoded.size() > user.size()
            && !decoded.contains('\r') && !decoded.contains('\n') && !decoded.contains('\0');
}

bool validAccount(const QJsonObject &object, const QUrl &url, const QByteArray &key)
{
    if (object.value("schema").toDouble() != accountSchema(key)
        || (!object.value("server").toString().isEmpty() && url.isEmpty())
        || !object.value("server").isString() || !object.value("username").isString()
        || !object.value("key").isString()
        || (!key.isEmpty()
            && (!(key.startsWith("Basic ")
                          ? validBasicKey(url, object.value("username").toString(), key)
                          : hexDigest(key))
                || url.isEmpty() || object.value("username").toString().trimmed().isEmpty()))
        || object.value("device_id").toString().isEmpty() || !object.value("automatic").isBool()
        || (object.contains("device_name")
            && (!object.value("device_name").isString()
                || !validDeviceName(object.value("device_name").toString())))
        || !validMatching(object))
        return false;
    return true;
}
} // namespace

QString Client::serverSystemLabel() const
{
    const auto label =
            systemLabel(officialServer(server_) ? QStringLiteral("koreader") : serverSystem_);
    return label.isEmpty() && signedIn() ? strings::get("kosync.system_compatible") : label;
}

bool parseProgress(const QJsonObject &object, Progress *progress)
{
    *progress = {};
    if (object.isEmpty())
        return true;
    const auto position = object.value("progress"), percent = object.value("percentage");
    const auto timestamp = object.value("timestamp");
    // Grimmory can have a book-progress row before it has any KOSync state.
    // A percentage or timestamp means there is remote state we must not replace.
    if (position.isNull() && percent.isNull() && timestamp.isNull()
        && hexDigest(object.value("document").toString().toLatin1())
        && object.value("device").isString() && object.value("device_id").isString())
        return true;
    if (!position.isString() || position.toString().isEmpty() || position.toString().size() > 4096
        || !percent.isDouble() || !std::isfinite(percent.toDouble()) || percent.toDouble() < 0
        || percent.toDouble() > 1 || !object.value("device").isString()
        || (!object.value("device_id").isUndefined() && !object.value("device_id").isString())
        || (!timestamp.isUndefined() && !timestamp.isNull()
            && (!timestamp.isDouble() || !std::isfinite(timestamp.toDouble())
                || timestamp.toDouble() < 0 || timestamp.toDouble() > 1e12)))
        return false;
    progress->position = position.toString();
    progress->percentage = percent.toDouble();
    progress->device = object.value("device").toString();
    progress->deviceId = object.value("device_id").toString();
    progress->timestamp = qint64(timestamp.toDouble());
    progress->found = true;
    return true;
}

QString uploadPosition(const QString &position)
{
    static const QRegularExpression body(
            QStringLiteral("^/body\\[1\\]/DocFragment(\\[\\d+\\])/body\\[1\\](?=[/.]|$)"));
    return QString(position).replace(body, QStringLiteral("/body/DocFragment\\1/body"));
}

bool samePosition(const QString &a, const QString &b)
{
    if (a == b)
        return true;
    static const QString first = QStringLiteral("[1]");
    return QString(a).remove(first) == QString(b).remove(first);
}

Reconciler::Action Reconciler::observe(const Progress &remote, const QString &position,
                                       const QString &deviceId)
{
    if (pending())
        return Action::Choose;
    const bool changed = remote.found
            && (!observed_.found || remote.position != observed_.position
                || remote.deviceId != observed_.deviceId
                || remote.timestamp != observed_.timestamp);
    observed_ = remote;
    if (changed && remote.deviceId != deviceId && !samePosition(remote.position, position)) {
        pending_ = remote;
        return Action::Choose;
    }
    if (!remote.found)
        uploaded_.clear();
    else if (samePosition(remote.position, position))
        uploaded_ = position;
    return position.isEmpty() || position == uploaded_ ? Action::Current : Action::Upload;
}

QJsonObject Reconciler::deferredBaseline() const
{
    return qt::object({ { "found", observed_.found },
                        { "position", observed_.position },
                        { "device_id", observed_.deviceId },
                        { "timestamp", double(observed_.timestamp) },
                        // The Android job compares this with what the server holds.
                        { "uploaded", uploadPosition(uploaded_) },
                        { "pending", pending() } });
}

QDateTime Client::lastSync() const
{
#ifdef Q_OS_ANDROID
    const QString identity =
            server() + QChar(0) + username_ + QChar(0) + deviceId_ + QChar(0)
            + QString::fromLatin1(
                    QCryptographicHash::hash(key_, QCryptographicHash::Sha256).toHex());
    const auto stamp = QJniObject::callStaticMethod<jlong>(
            "org/kobalt/android/KosyncWork", "lastSync",
            "(Landroid/content/Context;Ljava/lang/String;)J",
            QNativeInterface::QAndroidApplication::context().object(),
            QJniObject::fromString(identity).object<jstring>());
    if (stamp > 0 && (!lastSync_.isValid() || stamp > lastSync_.toMSecsSinceEpoch()))
        return QDateTime::fromMSecsSinceEpoch(stamp).toUTC();
#endif
    return lastSync_;
}

QJsonObject Client::deferredAccount() const
{
    // Informational last_sync writes do not revoke queued progress. Account
    // identity and policy edits do. Never copy the authentication key to jobs.
    const auto account = qt::object(
            { { "server", server() },
              { "username", username_ },
              { "device_id", deviceId_ },
              { "device_name", deviceName_ },
              { "key_sha256",
                QString::fromLatin1(
                        QCryptographicHash::hash(key_, QCryptographicHash::Sha256).toHex()) },
              { "automatic", automatic_ },
              { "match_method", filenameMatching_ ? "filename" : "binary" },
              { "send_metadata", sendMetadata_ } });
    return qt::object({ { "account_path", accountPath_ }, { "account", account } });
}

Client::Client(QString accountPath, QObject *parent, QNetworkAccessManager *network,
               HostLookup *lookup)
    : QObject(parent),
      accountPath_(std::move(accountPath)),
      network_(network ? network : &ownedNetwork_),
      lookup_(lookup)
{
    networkUse().clients.insert(this);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    if (!lookup_ && !network)
        lookup_ = &ownedLookup_;
#endif
    retryTimer_.setSingleShot(true);
    observeNetworkState();
    deviceId_ = QUuid::createUuid().toString();
    // Read after any account write that another client queued.
    accountWriter().flush();
    const bool overridden = !accountOverride().isEmpty();
    const auto read = overridden ? storage::JsonRead{ accountOverride(), storage::ReadStatus::Ok }
                                 : storage::readJsonFile(accountPath_);
    if (read.status == storage::ReadStatus::Missing)
        return;
    // A scenario account lives in memory only.
    if (overridden)
        writable_ = false;
    const auto &object = read.object;
    const auto url = serverUrl(object.value("server").toString());
    const auto key = object.value("key").toString().toLatin1();
    if (read.status != storage::ReadStatus::Ok || !validAccount(object, url, key)) {
        writable_ = false;
        storageError_ = message("kosync.storage_error");
        return;
    }
    server_ = url;
    username_ = object.value("username").toString();
    key_ = key;
    serverSystem_ = object.value("server_system").toString();
    deviceId_ = object.value("device_id").toString();
    automatic_ = object.value("automatic").toBool();
    manualExplanation_ = object.value("manual_explanation").toBool(true);
    lastSync_ = QDateTime::fromString(object.value("last_sync").toString(), Qt::ISODate);
    deviceName_ = object.value("device_name").toString().trimmed();
    filenameMatching_ = object.value("match_method").toString() == "filename";
    // Optional, and off when missing or invalid. It does not block writes.
    sendMetadata_ = object.value("send_metadata").toBool(false);
    // The schedule fields are optional. Invalid values use the defaults and
    // do not block writes, because they only tune background syncs.
    const auto minutes = object.value("sync_interval_minutes");
    if (minutes.isDouble() && minutes.toDouble() == double(minutes.toInt())
        && validScheduleMinutes(minutes.toInt()))
        schedule_.minutes = minutes.toInt();
    schedule_.wakeWifi = object.value("wake_wifi").toBool(false);
    schedule_.onOpen = object.value("sync_on_open").toBool(true);
    schedule_.onSleepWake = object.value("sync_on_sleep_wake").toBool(true);
    schedule_.onClose = object.value("sync_on_close").toBool(true);
    schedule_.autoApplyForward = object.value("auto_apply_forward").toBool(false);
}

void Client::observeNetworkState()
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0) && !defined(QT_NO_BEARERMANAGEMENT)
    connect(network_, &QNetworkAccessManager::networkAccessibleChanged, this,
            [](QNetworkAccessManager::NetworkAccessibility value) {
                diagnostic("kosync-qt-network-state", qt::object({ { "accessible", int(value) } }));
            });
#endif
}

Client::~Client()
{
    cancel();
    networkUse().clients.remove(this);
}

void Client::cancel()
{
    if (busy())
        networkUse().activity.start();
    if (lookup_)
        lookup_->cancel();
    retryTimer_.stop();
    disconnect(&retryTimer_, nullptr, this, nullptr);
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
    disconnect(reply, nullptr, this, nullptr);
    reply->abort();
    // A cancelled TLS handshake can hold later requests in Qt's connection
    // pool. This client owns its transport, so drop that pool when cancelling.
    network_->clearAccessCache();
    reply->deleteLater();
}

void Client::cancelProbe()
{
    const bool loginProbe = !checkingSavedServer_;
    checkingSavedServer_ = false;
    if (!probeReply_)
        return;
    auto *reply = probeReply_.data();
    probeReply_ = nullptr;
    disconnect(reply, nullptr, this, nullptr);
    reply->abort();
    if (loginProbe)
        network_->clearAccessCache();
    reply->deleteLater();
}

namespace {
bool writeAccountFile(const QString &path, const QByteArray &bytes)
{
    // Kobo profiles live on FAT, which cannot enforce Unix owner permissions.
    // Private desktop and Android profiles apply them when supported.
    return storage::writeFileAtomically(path, bytes, "kosync-account-write",
                                        QFile::ReadOwner | QFile::WriteOwner);
}

struct Account
{
    QUrl server;
    QString username, deviceId, deviceName;
    QByteArray key;
    bool automatic, filenameMatching, sendMetadata, manualExplanation;
    QDateTime lastSync;
    Schedule schedule;
    QString system;
};

// Runs on the writer thread. Fields the client does not know are kept.
bool writeAccount(const QString &path, const Account &account)
{
    const auto previous = storage::readJsonFile(path);
    if (previous.status != storage::ReadStatus::Missing
        && (previous.status != storage::ReadStatus::Ok
            || previous.object.value("schema").toDouble()
                    != accountSchema(previous.object.value("key").toString().toLatin1())
            || !validMatching(previous.object)))
        return false;
    auto object = previous.object;
    object["schema"] = accountSchema(account.key);
    object["server"] = account.server.toString();
    object["username"] = account.username;
    object["key"] = QString::fromLatin1(account.key);
    if (account.system.isEmpty())
        object.remove("server_system");
    else
        object["server_system"] = account.system;
    object["device_id"] = account.deviceId;
    object["automatic"] = account.automatic;
    object["manual_explanation"] = account.manualExplanation;
    object["match_method"] =
            account.filenameMatching ? QStringLiteral("filename") : QStringLiteral("binary");
    object["send_metadata"] = account.sendMetadata;
    if (account.deviceName.isEmpty())
        object.remove("device_name");
    else
        object["device_name"] = account.deviceName;
    object["sync_interval_minutes"] = account.schedule.minutes;
    object["wake_wifi"] = account.schedule.wakeWifi;
    object["sync_on_open"] = account.schedule.onOpen;
    object["sync_on_sleep_wake"] = account.schedule.onSleepWake;
    object["sync_on_close"] = account.schedule.onClose;
    object["auto_apply_forward"] = account.schedule.autoApplyForward;
    if (account.lastSync.isValid())
        object["last_sync"] = account.lastSync.toUTC().toString(Qt::ISODate);
    else
        object.remove("last_sync");
    return writeAccountFile(path, QJsonDocument(object).toJson(QJsonDocument::Compact));
}
} // namespace

bool Client::save(const QUrl &server, const QString &username, const QByteArray &key,
                  bool automatic, const QDateTime &lastSync, const QString &deviceName,
                  bool filenameMatching, bool sendMetadata, bool manualExplanation,
                  const Schedule &schedule, const QString &system)
{
    if (!writable_)
        return false;
    // Known exception: sign-in and account settings wait for their write, so
    // the page can show a storage error and keep the previous values.
    mainthread::AllowBlocking allow("kosync account settings");
    const Account account{ server,           username,     deviceId_,
                           deviceName,       key,          automatic,
                           filenameMatching, sendMetadata, manualExplanation,
                           lastSync,         schedule,     system };
    if (!accountWriter().writeNow(
                [path = accountPath_, account] { return writeAccount(path, account); })) {
        storageError_ = message("kosync.storage_error");
        return false;
    }
    server_ = server;
    username_ = username;
    key_ = key;
    serverSystem_ = system;
    automatic_ = automatic;
    manualExplanation_ = manualExplanation;
    lastSync_ = lastSync;
    syncTimeDirty_ = false;
    deviceName_ = deviceName;
    filenameMatching_ = filenameMatching;
    sendMetadata_ = sendMetadata;
    schedule_ = schedule;
    storageError_.clear();
    return true;
}

void Client::setDefaultDeviceName(const QString &name)
{
    defaultDeviceName_ = validDeviceName(name) && !name.trimmed().isEmpty()
            ? name.trimmed()
            : QStringLiteral("Kobalt");
}

bool Client::setDeviceName(const QString &name)
{
    if (!validDeviceName(name))
        return false;
    return save(server_, username_, key_, automatic_, lastSync_, name.trimmed(), filenameMatching_,
                sendMetadata_, manualExplanation_, schedule_, serverSystem_);
}

bool Client::setFilenameMatching(bool enabled)
{
    if (busy())
        return false;
    if (enabled == filenameMatching_)
        return true;
    return save(server_, username_, key_, automatic_, {}, deviceName_, enabled, sendMetadata_,
                manualExplanation_, schedule_, serverSystem_);
}

bool Client::setSendMetadata(bool enabled)
{
    if (enabled == sendMetadata_)
        return true;
    return save(server_, username_, key_, automatic_, lastSync_, deviceName_, filenameMatching_,
                enabled, manualExplanation_, schedule_, serverSystem_);
}

bool Client::setAutomatic(bool enabled)
{
    return save(server_, username_, key_, enabled, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, manualExplanation_, schedule_, serverSystem_);
}

bool Client::setSchedule(const Schedule &schedule)
{
    if (!validScheduleMinutes(schedule.minutes))
        return false;
    return save(server_, username_, key_, automatic_, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, manualExplanation_, schedule, serverSystem_);
}

bool Client::setManualExplanation(bool enabled)
{
    return save(server_, username_, key_, automatic_, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, enabled, schedule_, serverSystem_);
}

bool Client::logout()
{
    cancel();
    return save(server_, username_, {}, false, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, manualExplanation_, schedule_, serverSystem_);
}

bool Client::recordSyncSuccess()
{
    if (!signedIn() || !writable_)
        return false;
    lastSync_ = QDateTime::currentDateTimeUtc();
    syncTimeDirty_ = true;
    return true;
}

std::function<bool()> Client::syncTimeWrite() const
{
    return [path = accountPath_, server = server_, username = username_, key = key_,
            device = deviceId_, stamp = lastSync_, filenameMatching = filenameMatching_] {
        const auto read = storage::readJsonFile(path);
        if (read.status != storage::ReadStatus::Ok)
            return false;
        auto object = read.object;
        // Another client may have changed or removed the account. Never
        // restore old credentials or overwrite its settings just for a date.
        if (object.value("schema").toDouble() != accountSchema(key)
            || object.value("server").toString() != server.toString()
            || object.value("username").toString() != username
            || object.value("key").toString().toLatin1() != key
            || object.value("device_id").toString() != device
            || object.value("match_method").toString("binary")
                    != (filenameMatching ? "filename" : "binary"))
            return false;
        const auto existing =
                QDateTime::fromString(object.value("last_sync").toString(), Qt::ISODate);
        if (existing.isValid() && existing >= stamp)
            return true;
        object["last_sync"] = stamp.toUTC().toString(Qt::ISODate);
        return writeAccountFile(path, QJsonDocument(object).toJson());
    };
}

bool Client::persistSyncTime()
{
    if (!syncTimeDirty_)
        return true;
    const bool saved = accountWriter().writeNow(syncTimeWrite());
    if (saved)
        syncTimeDirty_ = false;
    else
        diagnostic("kosync-sync-time-unsaved", {}, DiagnosticSeverity::Warning);
    return saved;
}

void Client::queueSyncTime()
{
    if (!syncTimeDirty_)
        return;
    accountWriter().post(syncTimeWrite(), [](bool saved) {
        if (!saved)
            diagnostic("kosync-sync-time-unsaved", {}, DiagnosticSeverity::Warning);
    });
}

void Client::request(const QByteArray &method, const QString &path, const QUrl &server,
                     const QString &username, const QByteArray &key, const QJsonObject &body,
                     Response done, bool retryTransient)
{
    if (busy()) {
        done(0, {}, message("kosync.busy"));
        return;
    }
#ifdef Q_OS_ANDROID
    // The worker owns its complete GET/PUT exchange. Never block the GUI
    // thread behind it. Keep this lease through chained response callbacks.
    if (!QJniObject::callStaticMethod<jboolean>("org/kobalt/android/KosyncWork", "beginNative")) {
        done(0, {}, message("kosync.busy"));
        return;
    }
    auto lease = std::shared_ptr<bool>(new bool(true), [](bool *held) {
        if (*held)
            QJniObject::callStaticMethod<void>("org/kobalt/android/KosyncWork", "endNative");
        delete held;
    });
    done = [lease, callback = std::move(done)](int status, QJsonObject body, QString error) {
        callback(status, std::move(body), std::move(error));
        // A finished reply may await deleteLater while Qt is suspended.
        // Chained requests have already acquired their own lease.
        if (std::exchange(*lease, false))
            QJniObject::callStaticMethod<void>("org/kobalt/android/KosyncWork", "endNative");
    };
#endif
    networkUse().activity.start();
    requestElapsed_.start();
    requestAttempt(method, path, server, username, key, body, std::move(done),
                   retryTransient ? 0 : 3);
}

void Client::requestAttempt(const QByteArray &method, const QString &path, const QUrl &server,
                            const QString &username, const QByteArray &key, const QJsonObject &body,
                            Response done, int attempt, int lookupAttempt)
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

bool Client::retryRequest(const QByteArray &method, const QString &path, const QUrl &server,
                          const QString &username, const QByteArray &key, const QJsonObject &body,
                          Response done, int attempt)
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
    disconnect(&retryTimer_, nullptr, this, nullptr);
    connect(&retryTimer_, &QTimer::timeout, this,
            [this, method, path, server, username, key, body, done, attempt] {
                disconnect(&retryTimer_, nullptr, this, nullptr);
                requestAttempt(method, path, server, username, key, body, done, attempt + 1);
            });
    retryTimer_.start(delays[attempt]);
    return true;
}

void Client::sendRequest(const QByteArray &method, const QString &path, const QUrl &server,
                         const QString &username, const QByteArray &key, const QJsonObject &body,
                         Response done, int attempt)
{
    if (requestElapsed_.elapsed() >= 10000) {
        done(0, {}, failure("kosync.timeout_error", requestPhase(path, method)));
        return;
    }
    QUrl url = server;
    url.setPath(server.path() + path);
    QNetworkRequest request(url);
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
    auto *reply = method == "GET"
            ? network_->get(request)
            : network_->put(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    reply_ = reply;
    diagnostic("kosync-request-started",
               qt::object({ { "phase", requestPhase(path, method) },
                            { "method", QString::fromLatin1(method) },
                            { "attempt", attempt } }));
    connect(reply, &QNetworkReply::encrypted, this, [path, method] {
        diagnostic("kosync-tls-connected", qt::object({ { "phase", requestPhase(path, method) } }));
    });
    connect(reply, &QNetworkReply::sslErrors, this, [path, method](const QList<QSslError> &errors) {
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
    connect(timeout, &QTimer::timeout, reply, [reply, timedOut] {
        *timedOut = true;
        reply->abort();
    });
    timeout->start(qMax(1, 10000 - int(requestElapsed_.elapsed())));
    reply->setReadBufferSize(storage::maxJsonBytes + 1);
    auto bytes = std::make_shared<QByteArray>();
    auto drain = [reply, bytes] {
        bytes->append(reply->read(storage::maxJsonBytes + 1 - bytes->size()));
        if (bytes->size() > storage::maxJsonBytes)
            reply->abort();
    };
    connect(reply, &QNetworkReply::readyRead, this, drain);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, bytes, drain, done, method, path, server, username, key, body, attempt,
             timedOut, timeout] {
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
                if (!*timedOut && bytes->size() <= storage::maxJsonBytes && status == 0
                    && transientNetworkError(reply->error())
                    && retryRequest(method, path, server, username, key, body, done, attempt))
                    return;
                // Some compatible servers return this exact JSON object for a book
                // without progress. Other 404s can mean a wrong route and must not
                // permit an upload. Qt reports an HTTP 404 as ContentNotFoundError.
                if (method == "GET" && path.startsWith("/syncs/progress/") && status == 404
                    && !*timedOut && bytes->size() <= storage::maxJsonBytes
                    && (reply->error() == QNetworkReply::NoError
                        || reply->error() == QNetworkReply::ContentNotFoundError)) {
                    QJsonParseError error;
                    const auto document = QJsonDocument::fromJson(*bytes, &error);
                    const auto object = document.object();
                    const bool missing =
                            object.size() == 1 && object.value("status").toString() == "not found";
                    // Grimmory distinguishes an existing book without progress
                    // from a missing book or route. Only the former permits a PUT.
                    const bool grimmoryMissing = object.size() == 3
                            && object.value("status").isDouble()
                            && object.value("status").toDouble() == 404
                            && object.value("message").toString()
                                    == "No progress found for user and book"
                            && object.value("timestamp").isString()
                            && !object.value("timestamp").toString().isEmpty();
                    if (error.error == QJsonParseError::NoError && document.isObject()
                        && (missing || grimmoryMissing)) {
                        done(status, {}, {});
                        return;
                    }
                }
                if (reply->error() != QNetworkReply::NoError || status != 200
                    || bytes->size() > storage::maxJsonBytes) {
                    // Qt opens sockets on its own thread, so errno here says nothing.
                    // A transport failure checks whether descriptors ran out now.
                    if (status == 0) {
                        const int probe = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
                        if (probe >= 0)
                            ::close(probe);
                        else
                            reportDescriptorExhaustion("kosync-request");
                    }
                    const auto code = status >= 300                 ? httpFailure(status)
                            : bytes->size() > storage::maxJsonBytes ? "kosync.response_too_large"
                            : *timedOut                             ? "kosync.timeout_error"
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

QString loginError(const QString &server, const QString &username, const QString &password)
{
    if (serverUrl(server).isEmpty())
        return message("kosync.invalid_server");
    if (username.trimmed().isEmpty() || username.contains('\r') || username.contains('\n')
        || username.contains(QChar::Null) || username.size() > 256)
        return message("kosync.invalid_username");
    if (password.isEmpty())
        return message("kosync.missing_password");
    return {};
}

void Client::login(const QString &server, const QString &username, const QString &password,
                   Done done, ServerDetected detected)
{
    const auto error = loginError(server, username, password);
    if (!error.isEmpty()) {
        done(error);
        return;
    }
    if (busy()) {
        done(message("kosync.busy"));
        return;
    }
    cancelProbe();
    const auto url = serverUrl(server);
    if (officialServer(url) || !detected) {
        const auto system = officialServer(url) ? QStringLiteral("koreader") : QString();
        if (detected)
            detected(systemLabel(system));
        loginAt(url, system, username, password, std::move(done));
        return;
    }

    discoverServer(url,
                   [this, username, password, done, detected](const QUrl &resolved,
                                                              const QString &system) {
                       detected(systemLabel(system));
                       loginAt(resolved, system, username, password, done);
                   });
}

void Client::detectSavedServer(ServerDetected detected)
{
    if (!signedIn() || !writable_ || officialServer(server_) || !serverSystem_.isEmpty()
        || probeReply_)
        return;
    checkingSavedServer_ = true;
    discoverServer(server_, [this, detected](const QUrl &, const QString &system) {
        checkingSavedServer_ = false;
        if (system.isEmpty())
            return;
        serverSystem_ = system;
        queueServerSystem();
        if (detected)
            detected(serverSystemLabel());
    });
}

void Client::queueServerSystem()
{
    // The probe only adds a label. Keep concurrent preference saves and never
    // change the saved endpoint or credential based on a public page.
    accountWriter().tryPost([path = accountPath_, server = server_, username = username_,
                             key = key_, device = deviceId_, system = serverSystem_] {
        const auto read = storage::readJsonFile(path);
        auto object = read.object;
        const auto savedServer = serverUrl(object.value("server").toString());
        if (read.status != storage::ReadStatus::Ok || savedServer != server
            || !validAccount(object, savedServer, key)
            || object.value("username").toString() != username
            || object.value("key").toString().toLatin1() != key
            || object.value("device_id").toString() != device
            || !object.value("server_system").toString().isEmpty())
            return true;
        object["server_system"] = system;
        const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
        return bytes.size() <= storage::maxJsonBytes && writeAccountFile(path, bytes);
    });
}

void Client::discoverServer(const QUrl &url, Discovery finish)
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
            static const QRegularExpression title("<title>\\s*(Grimmory|BookOrbit)\\s*</title>",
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

void Client::probeServer(const QUrl &page, std::function<void(QByteArray)> done)
{
    // All probes are constructed from the entered URL. Keep authentication,
    // cookies and redirects out of discovery, including cached credentials.
    QNetworkRequest request(page);
    request.setRawHeader("Accept", "text/html");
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
    connect(reply, &QNetworkReply::readyRead, this, [reply, bytes, read] {
        read();
        if (bytes->size() > maxPageBytes)
            reply->abort();
    });
    auto *timeout = new QTimer(reply);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, reply, [reply] { reply->abort(); });
    timeout->start(1500);
    connect(reply, &QNetworkReply::finished, this, [this, reply, bytes, read, timeout, done] {
        if (probeReply_ != reply)
            return;
        timeout->stop();
        read();
        probeReply_ = nullptr;
        reply->deleteLater();
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        done(reply->error() == QNetworkReply::NoError && status == 200
                             && bytes->size() <= maxPageBytes
                     ? *bytes
                     : QByteArray());
    });
}

void Client::loginAt(const QUrl &url, const QString &system, const QString &username,
                     const QString &password, Done done)
{
    QByteArray key;
    if (basicSystem(system)) {
        if (url.scheme() != "https") {
            done(message("kosync.basic_https_required"));
            return;
        }
        key = "Basic " + (username.toUtf8() + ':' + password.toUtf8()).toBase64();
        if (!validBasicKey(url, username, key)) {
            done(message("kosync.basic_invalid_credentials"));
            return;
        }
    } else {
        key = QCryptographicHash::hash(password.toUtf8(), QCryptographicHash::Md5).toHex();
    }
    request("GET", "/users/auth", url, username, key, {},
            [this, url, system, username, key, done](int status, QJsonObject object,
                                                     QString error) {
                // KOReader accepts HTTP 200 here. Grimmory names the user
                // instead of returning the reference server's authorized field.
                const bool authorized = object.value("authorized").toString() == "OK"
                        || (object.size() == 1 && object.value("username").isString()
                            && object.value("username").toString() == username);
                if (error.isEmpty() && (status != 200 || !authorized))
                    error = failure("kosync.invalid_response", "sign-in",
                                    qt::object({ { "stage", "authorization" },
                                                 { "http_status", status } }));
                if (error.isEmpty()
                    && !save(url, username, key, true,
                             url == server_ && username == username_ ? lastSync_ : QDateTime{},
                             deviceName_, filenameMatching_, sendMetadata_, manualExplanation_,
                             schedule_, system))
                    error = message("kosync.storage_error");
                done(error);
            });
}

void Client::pull(const QByteArray &document, std::function<void(Progress, QString)> done,
                  bool retryTransient)
{
    if (!signedIn() || !hexDigest(document)) {
        done({}, message("kosync.unavailable"));
        return;
    }
    request(
            "GET", "/syncs/progress/" + QString::fromLatin1(document), server_, username_, key_, {},
            [done](int, QJsonObject object, QString error) {
                Progress progress;
                if (error.isEmpty() && !parseProgress(object, &progress)) {
                    diagnostic("kosync-response-invalid", qt::object({ { "stage", "progress" } }));
                    error = failure("kosync.invalid_response", "read-position",
                                    qt::object({ { "stage", "progress" } }));
                }
                done(progress, error);
            },
            retryTransient);
}

void Client::push(const QByteArray &document, const Progress &progress, const Metadata &metadata,
                  Done done)
{
    if (!signedIn() || !hexDigest(document) || progress.position.isEmpty()
        || progress.position.size() > 4096 || !std::isfinite(progress.percentage)
        || progress.percentage < 0 || progress.percentage > 1) {
        done(message("kosync.unavailable"));
        return;
    }
    QJsonObject object;
    object["document"] = QString::fromLatin1(document);
    object["progress"] = uploadPosition(progress.position);
    object["percentage"] = progress.percentage;
    object["device"] = deviceName();
    object["device_id"] = deviceId_;
    // The same object as KOReader's "Send document metadata". Missing values
    // are left out, as KOReader leaves out nil fields, and so is an empty object.
    if (sendMetadata_) {
        QJsonObject fields;
        if (!metadata.filename.isEmpty())
            fields["filename"] = metadata.filename;
        // KOReader sends its display title: the book's title, or the file
        // name without its extension when the book has none.
        const auto title = metadata.title.isEmpty() && !metadata.filename.isEmpty()
                ? QFileInfo(metadata.filename).completeBaseName()
                : metadata.title;
        if (!title.isEmpty())
            fields["title"] = title;
        if (!metadata.authors.isEmpty())
            fields["authors"] = metadata.authors;
        if (!fields.isEmpty())
            object["metadata"] = fields;
    }
    request("PUT", "/syncs/progress", server_, username_, key_, object,
            [done, document](int status, QJsonObject response, QString error) {
                // Grimmory confirms the write with a status message. If a
                // document is present, it must still match the uploaded digest.
                const bool acknowledged = response.contains("document")
                        ? response.value("document").toString().toLatin1() == document
                        : response.size() == 1
                                && response.value("status").toString() == "progress updated";
                if (error.isEmpty() && (status != 200 || !acknowledged))
                    error = failure("kosync.invalid_response", "upload-position",
                                    qt::object({ { "stage", "upload-acknowledgement" },
                                                 { "http_status", status } }));
                done(error);
            });
}
} // namespace kobalt::kosync
