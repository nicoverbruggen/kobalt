#include "kosync.h"
#include <QJsonArray>
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QCryptographicHash>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QJsonDocument>
#include <QUuid>
#include <atomic>
#include <utility>
#ifdef Q_OS_ANDROID
#  include "platform/api/background_sync.h"
#endif

namespace kobalt::kosync {
namespace {
std::atomic_bool paused{ false };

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

void pauseAutomatic(bool value)
{
    paused = value;
}

bool automaticPaused()
{
    return paused;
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
} // namespace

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
bool validHeaders(const HttpHeaders &headers)
{
    static const QRegularExpression name(R"(\A[!#$%&'*+.^_`|~0-9A-Za-z-]{1,128}\z)");
    static const QRegularExpression reserved(
            R"(\A(accept|authorization|connection|content-length|content-type|cookie|expect|host|proxy-.*|te|trailer|transfer-encoding|upgrade|x-auth-user|x-auth-key)\z)",
            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression value(R"(\A[ -~]{1,4096}\z)");
    QSet<QString> seen;
    for (const auto &header : headers) {
        const auto key = header.name.toLower();
        if (seen.contains(key) || !name.match(header.name).hasMatch()
            || reserved.match(header.name).hasMatch() || !value.match(header.value).hasMatch()
            || header.value.trimmed().isEmpty())
            return false;
        seen.insert(key);
    }
    return true;
}

bool readHeaders(const QJsonValue &saved, const QUrl &server, HttpHeaders &headers)
{
    if (saved.isUndefined())
        return true;
    // Older versions can change the server while preserving unknown fields.
    const auto object = saved.toObject();
    if (!object.value("server").isString())
        return false;
    if (serverUrl(object.value("server").toString()) != server)
        return true;
    const auto pairs = object.value("pairs").toArray();
    if (!object.value("pairs").isArray())
        return false;
    for (int i = 0; i < pairs.size(); ++i) {
        const auto pair = pairs.at(i).toObject();
        if (!pair.value("name").isString() || !pair.value("value").isString())
            return false;
        headers.append(HttpHeader{ pair.value("name").toString(), pair.value("value").toString() });
    }
    return validHeaders(headers);
}

QString savedServerText(const QJsonObject &account)
{
    // Older clients saved QUrl's display form, which decodes spaces in paths.
    return account.value("server").toString().replace(' ', QStringLiteral("%20"));
}

bool officialServer(const QUrl &url)
{
    return url.scheme() == "https" && url.host() == "sync.koreader.rocks" && url.port(443) == 443
            && url.path().isEmpty();
}

QString systemLabel(const QString &system)
{
    if (system == "crosspoint")
        return strings::get("crosspoint.system");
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
                          : detail::hexDigest(key))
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
    if (serverType_ == ServerType::Standard)
        return strings::get("kosync.standard");
    const auto label = systemLabel(serverType_ == ServerType::Automatic && officialServer(server_)
                                           ? QStringLiteral("koreader")
                                           : serverSystem_);
    return label.isEmpty() && signedIn() ? strings::get("kosync.system_compatible") : label;
}

QDateTime Client::lastSync() const
{
#ifdef Q_OS_ANDROID
    const QString identity =
            server() + QChar(0) + username_ + QChar(0) + deviceId_ + QChar(0)
            + QString::fromLatin1(
                    QCryptographicHash::hash(key_, QCryptographicHash::Sha256).toHex());
    const auto stamp = platform::backgroundSyncTimestamp(identity);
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
              { "automatic", automatic() },
              { "match_method", filenameMatching_ ? "filename" : "binary" },
              { "send_metadata", sendMetadata_ } });
    return qt::object({ { "account_path", accountPath_ }, { "account", account } });
}

Client::Client(QString accountPath, QObject *parent, QNetworkAccessManager *network,
               HostLookup *lookup)
    : QObject(parent), accountPath_(std::move(accountPath)), transport_(*this, network, lookup)
{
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
    const auto url = serverUrl(savedServerText(object));
    const auto key = object.value("key").toString().toLatin1();
    HttpHeaders headers;
    if (read.status != storage::ReadStatus::Ok || !validAccount(object, url, key)
        || !readHeaders(object.value("http_headers"), url, headers)) {
        writable_ = false;
        storageError_ = message("kosync.storage_error");
        return;
    }
    server_ = url;
    if (!key.isEmpty())
        headers_ = headers;
    transport_.setHeaders(server_, headers_);
    username_ = object.value("username").toString();
    key_ = key;
    serverSystem_ = object.value("server_system").toString();
    if (!basicAuth()) {
        const auto type = object.value("server_type").toString();
        if (type == "crosspoint") {
            serverType_ = ServerType::CrossPoint;
            serverSystem_ = type;
        } else if (type == "kosync") {
            serverType_ = ServerType::Standard;
            fallbackPending_ = signedIn() && object.value("crosspoint_fallback").toBool();
            serverSystem_.clear();
        }
    }
    deviceId_ = object.value("device_id").toString();
    if (!object.value("automatic").toBool())
        mode_ = object.value("manual_smart_sync").toBool(false) ? Mode::ManualSmartSync
                                                                : Mode::Manual;
    setup_.pending = signedIn() && object.value("setup_pending").toBool();
    if (setup_.pending && object.value("setup_automatic").toBool())
        mode_ = Mode::Automatic;
    manualExplanation_ = object.value("manual_explanation").toBool(true);
    lastSync_ = QDateTime::fromString(object.value("last_sync").toString(), Qt::ISODate);
    deviceName_ = object.value("device_name").toString().trimmed();
    filenameMatching_ = object.value("match_method").toString() == "filename";
    // Optional, and off when missing or invalid. It does not block writes.
    setup_.annotations = object.value("setup_annotations").toBool(true);
    setup_.metadataChosen = object.value("send_metadata").isBool();
    sendMetadata_ = object.value("send_metadata").toBool(setup_.pending && canSyncAnnotations());
    const auto choice = object.value("crosspoint_sync_v2");
    if (canSyncAnnotations() && choice.isBool())
        annotationChoice_ = choice.toBool() ? AnnotationChoice::On : AnnotationChoice::Off;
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
    schedule_.alwaysShowSyncButton = object.value("always_show_sync_button").toBool(false);
}

Client::~Client() = default;

void Client::cancel()
{
    transport_.cancel();
    transport_.setHeaders(server_, headers_);
}

namespace {
bool writeAccountFile(const QString &path, const QJsonObject &object)
{
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (bytes.size() > storage::maxJsonBytes)
        return false;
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
    Mode mode;
    bool filenameMatching, sendMetadata, manualExplanation;
    QDateTime lastSync;
    Schedule schedule;
    QString system;
    AnnotationChoice annotationChoice;
    ServerType type;
    bool setupPending, setupAnnotations, metadataChosen;
    HttpHeaders headers;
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
    if (account.type != ServerType::Standard || account.key.isEmpty()
        || object.value("username").toString() != account.username
        || serverUrl(savedServerText(object)) != account.server)
        object.remove("crosspoint_fallback");
    object["schema"] = accountSchema(account.key);
    object["server"] = account.server.toString(QUrl::EncodeSpaces);
    object["username"] = account.username;
    if (account.headers.isEmpty()) {
        object.remove("http_headers");
    } else {
        QJsonArray pairs;
        for (const auto &header : account.headers)
            pairs.append(qt::object({ { "name", header.name }, { "value", header.value } }));
        object["http_headers"] =
                qt::object({ { "server", object.value("server") }, { "pairs", pairs } });
    }
    object["key"] = QString::fromLatin1(account.key);
    if (account.type == ServerType::Automatic)
        object.remove("server_type");
    else
        object["server_type"] = account.type == ServerType::Standard ? QStringLiteral("kosync")
                                                                     : QStringLiteral("crosspoint");
    if (account.system.isEmpty())
        object.remove("server_system");
    else
        object["server_system"] = account.system;
    object["device_id"] = account.deviceId;
    // Older readers and Android background jobs also see an inactive account.
    object["automatic"] = !account.setupPending && account.mode == Mode::Automatic;
    if (account.setupPending) {
        object["setup_pending"] = true;
        object["setup_automatic"] = account.mode == Mode::Automatic;
        object["setup_annotations"] = account.setupAnnotations;
    } else {
        object.remove("setup_pending");
        object.remove("setup_automatic");
        object.remove("setup_annotations");
    }
    object["manual_smart_sync"] = account.mode == Mode::ManualSmartSync;
    object["manual_explanation"] = account.manualExplanation;
    object["match_method"] =
            account.filenameMatching ? QStringLiteral("filename") : QStringLiteral("binary");
    if (account.setupPending && !account.metadataChosen)
        object.remove("send_metadata");
    else
        object["send_metadata"] = account.sendMetadata;
    object.remove("crosspoint_annotations");
    if (account.annotationChoice != AnnotationChoice::Unset)
        object["crosspoint_sync_v2"] = account.annotationChoice == AnnotationChoice::On;
    else
        object.remove("crosspoint_sync_v2");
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
    object["always_show_sync_button"] = account.schedule.alwaysShowSyncButton;
    if (account.lastSync.isValid())
        object["last_sync"] = account.lastSync.toUTC().toString(Qt::ISODate);
    else
        object.remove("last_sync");
    return writeAccountFile(path, object);
}
} // namespace

bool Client::save(const QUrl &server, const QString &username, const QByteArray &key, Mode mode,
                  const QDateTime &lastSync, const QString &deviceName, bool filenameMatching,
                  bool sendMetadata, bool manualExplanation, const Schedule &schedule,
                  const QString &system, ServerType type, const HttpHeaders *newHeaders)
{
    if (!writable_)
        return false;
    // Known exception: sign-in and account settings wait for their write, so
    // the page can show a storage error and keep the previous values.
    mainthread::AllowBlocking allow("kosync account settings");
    const Account account{ server,
                           username,
                           deviceId_,
                           deviceName,
                           key,
                           mode,
                           filenameMatching,
                           sendMetadata,
                           manualExplanation,
                           lastSync,
                           schedule,
                           system,
                           !setup_.pending && system == "crosspoint" && !key.isEmpty()
                                           && server == server_ && username == username_
                                   ? annotationChoice_
                                   : AnnotationChoice::Unset,
                           type,
                           setup_.pending && !key.isEmpty(),
                           setup_.annotations,
                           setup_.metadataChosen,
                           key.isEmpty()        ? HttpHeaders{}
                                   : newHeaders ? *newHeaders
                                                : headers_ };
    if (!accountWriter().writeNow(
                [path = accountPath_, account] { return writeAccount(path, account); })) {
        storageError_ = message("kosync.storage_error");
        return false;
    }
    if (type != ServerType::Standard || key.isEmpty() || server != server_ || username != username_)
        fallbackPending_ = false;
    server_ = server;
    headers_ = account.headers;
    transport_.setHeaders(server_, headers_);
    username_ = username;
    key_ = key;
    serverSystem_ = system;
    serverType_ = type;
    mode_ = mode;
    manualExplanation_ = manualExplanation;
    lastSync_ = lastSync;
    syncTimeDirty_ = false;
    deviceName_ = deviceName;
    filenameMatching_ = filenameMatching;
    sendMetadata_ = sendMetadata;
    setup_.pending = account.setupPending;
    setup_.metadataChosen = !account.setupPending || account.metadataChosen;
    annotationChoice_ = account.annotationChoice;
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
    return save(server_, username_, key_, mode_, lastSync_, name.trimmed(), filenameMatching_,
                sendMetadata_, manualExplanation_, schedule_, serverSystem_, serverType_);
}

bool Client::setServerType(ServerType type)
{
    if (type == serverType_)
        return true;
    if (busy() || basicAuth())
        return false;
    transport_.cancelProbe();
    return save(server_, username_, key_, mode_, lastSync_, deviceName_, filenameMatching_,
                setup_.pending && !setup_.metadataChosen ? type == ServerType::CrossPoint
                                                         : sendMetadata_,
                manualExplanation_, schedule_,
                type == ServerType::CrossPoint ? QStringLiteral("crosspoint") : QString(), type);
}

bool Client::setFilenameMatching(bool enabled)
{
    if (busy())
        return false;
    if (enabled == filenameMatching_)
        return true;
    return save(server_, username_, key_, mode_, {}, deviceName_, enabled, sendMetadata_,
                manualExplanation_, schedule_, serverSystem_, serverType_);
}

bool Client::setSendMetadata(bool enabled)
{
    if (enabled == sendMetadata_)
        return true;
    const bool previous = setup_.metadataChosen;
    setup_.metadataChosen = true;
    if (save(server_, username_, key_, mode_, lastSync_, deviceName_, filenameMatching_, enabled,
             manualExplanation_, schedule_, serverSystem_, serverType_))
        return true;
    setup_.metadataChosen = previous;
    return false;
}

bool Client::setMode(Mode mode)
{
    return save(server_, username_, key_, mode, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, manualExplanation_, schedule_, serverSystem_, serverType_);
}

bool Client::setSchedule(const Schedule &schedule)
{
    if (!validScheduleMinutes(schedule.minutes))
        return false;
    return save(server_, username_, key_, mode_, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, manualExplanation_, schedule, serverSystem_, serverType_);
}

bool Client::setManualExplanation(bool enabled)
{
    return save(server_, username_, key_, mode_, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, enabled, schedule_, serverSystem_, serverType_);
}

bool Client::logout()
{
    cancel();
    return save(server_, username_, {}, Mode::Manual, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, manualExplanation_, schedule_, serverSystem_, serverType_);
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
            || savedServerText(object) != server.toString(QUrl::EncodeSpaces)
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
        object["server"] = server.toString(QUrl::EncodeSpaces);
        object["last_sync"] = stamp.toUTC().toString(Qt::ISODate);
        return writeAccountFile(path, object);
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

bool Client::accountWritesPending()
{
    return !accountWriter().idle();
}

bool Client::releaseAccountWrites()
{
    return accountWriter().discardPending();
}

QString loginError(const QString &server, const QString &username, const QString &password,
                   const HttpHeaders &headers)
{
    if (serverUrl(server).isEmpty())
        return message("kosync.invalid_server");
    if (username.trimmed().isEmpty() || username.contains('\r') || username.contains('\n')
        || username.contains(QChar::Null) || username.size() > 256)
        return message("kosync.invalid_username");
    if (!validHeaders(headers))
        return message("kosync.invalid_headers");
    if (password.isEmpty())
        return message("kosync.missing_password");
    return {};
}

void Client::login(const QString &server, const QString &username, const QString &password,
                   Done done, ServerDetected detected, ServerType type, Login login,
                   const HttpHeaders &headers)
{
    const auto error = loginError(server, username, password, headers);
    if (!error.isEmpty()) {
        done(error);
        return;
    }
    if (busy()) {
        done(message("kosync.busy"));
        return;
    }
    transport_.cancelProbe();
    const auto url = serverUrl(server);
    transport_.setHeaders(url, headers);
    done = [this, callback = std::move(done)](const QString &error) {
        transport_.setHeaders(server_, headers_);
        callback(error);
    };
    if (type != ServerType::Automatic || officialServer(url) || !detected) {
        const auto system = type == ServerType::CrossPoint ? QStringLiteral("crosspoint")
                : type == ServerType::Automatic && officialServer(url) ? QStringLiteral("koreader")
                                                                       : QString();
        if (detected)
            detected(systemLabel(system));
        loginAt(url, system, username, password, std::move(done), type, false, login, headers);
        return;
    }

    transport_.discoverServer(url,
                              [this, username, password, done, detected, login,
                               headers](const QUrl &resolved, const QString &system) {
                                  detected(systemLabel(system));
                                  loginAt(resolved, system, username, password, done,
                                          ServerType::Automatic, system.isEmpty(), login, headers);
                              });
}

bool Client::detectSavedServer(ServerDetected detected, std::function<void()> finished)
{
    if (!signedIn() || !writable_ || serverType_ != ServerType::Automatic || officialServer(server_)
        || !serverSystem_.isEmpty())
        return false;
    return transport_.discoverSavedServer(server_, username_, key_,
                                          [this, detected, finished](const QString &system) {
                                              if (!system.isEmpty()) {
                                                  serverSystem_ = system;
                                                  if (setup_.pending && !setup_.metadataChosen)
                                                      sendMetadata_ = canSyncAnnotations();
                                                  queueServerSystem();
                                                  if (detected)
                                                      detected(serverSystemLabel());
                                              }
                                              if (finished)
                                                  finished();
                                          });
}

void Client::annotationRequestFailed()
{
    if (serverType_ != ServerType::CrossPoint || !syncAnnotations())
        return;
    // Progress already used the same account. Keep its credentials and
    // schedule, and defer the warning if the reader is going to sleep.
    serverType_ = ServerType::Standard;
    serverSystem_.clear();
    annotationChoice_ = AnnotationChoice::Unset;
    fallbackPending_ = true;
    if (writable_)
        queueServerSystem();
}

void Client::acknowledgeFallback()
{
    if (!fallbackPending_)
        return;
    fallbackPending_ = false;
    if (writable_)
        queueServerSystem();
}

void Client::queueServerSystem()
{
    // Preserve concurrent preference saves. Discovery must never change credentials.
    accountWriter().tryPost([path = accountPath_, server = server_, username = username_,
                             key = key_, device = deviceId_, system = serverSystem_,
                             type = serverType_, warning = fallbackPending_,
                             offered = annotationChoice_ == AnnotationChoice::Off] {
        const auto read = storage::readJsonFile(path);
        auto object = read.object;
        const auto savedServer = serverUrl(savedServerText(object));
        if (read.status != storage::ReadStatus::Ok || savedServer != server
            || !validAccount(object, savedServer, key)
            || object.value("username").toString() != username
            || object.value("key").toString().toLatin1() != key
            || object.value("device_id").toString() != device)
            return true;
        const auto savedType = object.value("server_type").toString();
        if (type == ServerType::Standard) {
            if (warning && savedType == "crosspoint") {
                object["server_type"] = QStringLiteral("kosync");
                object.remove("server_system");
                object.remove("crosspoint_sync_v2");
                object["crosspoint_fallback"] = true;
            } else if (!warning && savedType == "kosync") {
                object.remove("crosspoint_fallback");
            } else {
                return true;
            }
            return writeAccountFile(path, object);
        }
        if (savedType == "kosync")
            return true;
        const auto saved = object.value("server_system").toString();
        if (!saved.isEmpty() && (saved != system || !offered))
            return true;
        object["server_system"] = system;
        if (offered && !object.value("crosspoint_sync_v2").isBool())
            object["crosspoint_sync_v2"] = false;
        return writeAccountFile(path, object);
    });
}

void Client::loginAt(const QUrl &url, const QString &system, const QString &username,
                     const QString &password, Done done, ServerType type, bool probe, Login login,
                     const HttpHeaders &headers)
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
    transport_.request("GET", "/users/auth", url, username, key, {},
                       [this, url, system, username, key, done, type, probe, login,
                        headers](int status, QJsonObject object, QString error) {
                           // KOReader accepts HTTP 200 here. Grimmory names the user
                           // instead of returning the reference server's authorized field.
                           const auto user = object.value("username");
                           const bool authorized = object.contains("authorized")
                                   ? object.value("authorized").toString() == "OK"
                                           && (user.isUndefined() || user.toString() == username)
                                   : object.size() == 1 && user.toString() == username;
                           if (error.isEmpty() && (status != 200 || !authorized))
                               error = detail::failure("kosync.invalid_response", "sign-in",
                                                       qt::object({ { "stage", "authorization" },
                                                                    { "http_status", status } }));
                           if (!error.isEmpty())
                               return done(error);
                           const auto finish = [this, url, username, key, type, done, login,
                                                headers](const QString &product) {
                               const auto previous = setup_;
                               const bool same = url == server_ && username == username_;
                               setup_ = {};
                               setup_.pending = login == Login::ReviewSettings;
                               if (same) {
                                   setup_.metadataChosen = previous.metadataChosen;
                                   setup_.annotations = previous.pending
                                           ? previous.annotations
                                           : annotationChoice_ != AnnotationChoice::Off;
                               }
                               const bool metadata = setup_.pending && !setup_.metadataChosen
                                       ? product == "crosspoint"
                                       : sendMetadata_;
                               const bool saved =
                                       save(url, username, key, Mode::Automatic,
                                            same ? lastSync_ : QDateTime{}, deviceName_,
                                            filenameMatching_, metadata, manualExplanation_,
                                            schedule_, product, type, &headers);
                               if (!saved)
                                   setup_ = previous;
                               done(saved ? QString() : message("kosync.storage_error"));
                           };
                           if (probe)
                               transport_.probeCrosspoint(url, username, key, finish);
                           else
                               finish(system);
                       });
}

bool Client::setSetupAnnotations(bool enabled)
{
    if (!setup_.pending || !canSyncAnnotations())
        return false;
    const bool previous = setup_.annotations;
    setup_.annotations = enabled;
    if (save(server_, username_, key_, mode_, lastSync_, deviceName_, filenameMatching_,
             sendMetadata_, manualExplanation_, schedule_, serverSystem_, serverType_))
        return true;
    setup_.annotations = previous;
    return false;
}

bool Client::finishSetup(bool annotations)
{
    if (!setup_.pending || (annotations && !canSyncAnnotations()))
        return false;
    const auto previous = annotationChoice_;
    setup_.pending = false;
    annotationChoice_ = annotations ? AnnotationChoice::On : AnnotationChoice::Off;
    if (save(server_, username_, key_, mode_, lastSync_, deviceName_, filenameMatching_,
             sendMetadata_, manualExplanation_, schedule_, serverSystem_, serverType_))
        return true;
    annotationChoice_ = previous;
    setup_.pending = true;
    return false;
}

void Client::annotationOfferShown()
{
    if (!needsAnnotationOffer())
        return;
    annotationChoice_ = AnnotationChoice::Off;
    if (writable_)
        queueServerSystem();
}

bool Client::setSyncAnnotations(bool enabled)
{
    if (!canSyncAnnotations())
        return false;
    const auto choice = enabled ? AnnotationChoice::On : AnnotationChoice::Off;
    if (choice == annotationChoice_)
        return true;
    const auto previous = annotationChoice_;
    annotationChoice_ = choice;
    if (save(server_, username_, key_, mode_, lastSync_, deviceName_, filenameMatching_,
             sendMetadata_, manualExplanation_, schedule_, serverSystem_, serverType_))
        return true;
    annotationChoice_ = previous;
    return false;
}

void Client::patchNote(detail::Transport &channel, const QByteArray &doc, const QString &id,
                       const QJsonObject &body, detail::Transport::Response done)
{
    if (!syncAnnotations() || !detail::hexDigest(doc) || id == "." || id == ".." || id.isEmpty()
        || QUrl::toPercentEncoding(id) != id.toLatin1())
        return done(0, {}, strings::get("kosync.invalid_response"));
    channel.setHeaders(server_, headers_);
    channel.request("PATCH", "/api/v1/clippings/" + QString::fromLatin1(doc) + "/" + id, server_,
                    username_, key_, body, std::move(done), false);
}

void Client::clippings(detail::Transport &channel, const QByteArray &document, qint64 cursor,
                       const QJsonArray &uploads, detail::Transport::Response done, bool bookmarks)
{
    if (!syncAnnotations() || !detail::hexDigest(document)) {
        done(0, {}, strings::get("crosspoint.account"));
        return;
    }
    auto path = (bookmarks ? "/api/v1/bookmarks/" : "/api/v1/clippings/")
            + QString::fromLatin1(document);
    if (uploads.isEmpty())
        path += QString("?cursor=%1&limit=8").arg(cursor);
    channel.setHeaders(server_, headers_);
    channel.request(uploads.isEmpty() ? "GET" : "PUT", path, server_, username_, key_,
                    uploads.isEmpty() ? QJsonObject() : qt::object({ { "items", uploads } }),
                    std::move(done), false);
}

void Client::pull(const QByteArray &document, std::function<void(Progress, QString)> done,
                  bool retryTransient)
{
    if (!signedIn() || !detail::hexDigest(document)) {
        done({}, message("kosync.unavailable"));
        return;
    }
    transport_.request(
            "GET", "/syncs/progress/" + QString::fromLatin1(document), server_, username_, key_, {},
            [done](int, QJsonObject object, QString error) {
                Progress progress;
                if (error.isEmpty() && !parseProgress(object, &progress)) {
                    diagnostic("kosync-response-invalid", qt::object({ { "stage", "progress" } }));
                    error = detail::failure("kosync.invalid_response", "read-position",
                                            qt::object({ { "stage", "progress" } }));
                }
                done(progress, error);
            },
            retryTransient);
}

void Client::push(const QByteArray &document, const Progress &progress, const Metadata &metadata,
                  Done done, const Progress &remote)
{
    if (!signedIn() || !detail::hexDigest(document) || !detail::validUpload(progress)) {
        done(message("kosync.unavailable"));
        return;
    }
    const auto object = detail::encodeProgress(document, progress, deviceName(), deviceId_,
                                               sendMetadata_ ? &metadata : nullptr);
    // CrossPoint acknowledges earlier KOSync positions without storing them.
    // Replace only after reconciliation selected local over a known position.
    const bool replace =
            usesCrossPoint() && remote.found && !samePosition(remote.position, progress.position);
    if (diagnosticsActive())
        diagnostic("kosync-position-sending",
                   { { "crosspoint_replace", replace },
                     { "fraction", object.value("percentage").toDouble() },
                     { "same_position",
                       samePosition(object.value("progress").toString(), progress.position) } },
                   false);
    transport_.request(
            "PUT", replace ? "/api/v1/progress" : "/syncs/progress", server_, username_, key_,
            object, [done, document](int status, QJsonObject response, QString error) {
                const bool acknowledged = detail::acknowledgesProgress(response, document);
                if (error.isEmpty() && (status != 200 || !acknowledged))
                    error = detail::failure("kosync.invalid_response", "upload-position",
                                            qt::object({ { "stage", "upload-acknowledgement" },
                                                         { "http_status", status } }));
                done(error);
            });
}
} // namespace kobalt::kosync
