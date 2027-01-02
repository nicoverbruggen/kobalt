#pragma once
#include "kosync_position.h"
#include "kosync_progress.h"
#include "kosync_schedule.h"
#include "kosync_transport.h"
#include <QDateTime>
#include <functional>

namespace kobalt::kosync {
enum class AnnotationChoice { Unset, Off, On };
enum class AnnotationResult { Failed, RequestFailed, Committed };
QUrl serverUrl(const QString &text);
QString loginError(const QString &server, const QString &username, const QString &password,
                   const HttpHeaders &headers = {});
// Pauses automatic syncs for the whole process, so a performance run never
// reaches the network. The saved setting and manual syncs are unchanged.
void pauseAutomatic(bool paused);
bool automaticPaused();
// For the scenario player: clients created afterwards use this account
// instead of the saved one and never write it. An empty object restores the
// saved account. Call on the GUI thread.
void overrideAccount(const QJsonObject &account);
// The time between two automatic syncs while reading. A scenario account can
// shorten it with `interval_ms`, so a check does not wait 30 seconds for each
// sync; a saved account always uses its schedule.
int readingIntervalMilliseconds(const Schedule &schedule);

// One reader owns one client. Requests are bounded, cancellable and never redirect credentials.
class Client : public QObject
{
public:
    explicit Client(QString accountPath, QObject *parent = nullptr,
                    QNetworkAccessManager *network = nullptr, HostLookup *lookup = nullptr);
    ~Client() override;

    bool signedIn() const { return !key_.isEmpty(); }

    bool busy() const { return transport_.busy(); }

    bool probingLogin() const { return transport_.probingLogin(); }

    Mode mode() const { return mode_; }

    bool automatic() const { return !setup_.pending && mode_ == Mode::Automatic; }

    bool setupPending() const { return setup_.pending; }

    bool setupAnnotations() const { return setup_.pending && setup_.annotations; }

    bool setSetupAnnotations(bool enabled);
    bool finishSetup(bool annotations);

    QString server() const { return server_.toString(QUrl::EncodeSpaces); }

    const HttpHeaders &headers() const { return headers_; }

    QString username() const { return username_; }

    QString serverSystemLabel() const;

    ServerType serverType() const { return serverType_; }

    bool setServerType(ServerType type);
    void annotationRequestFailed();

    bool fallbackPending() const { return fallbackPending_; }

    void acknowledgeFallback();

    bool basicAuth() const { return key_.startsWith("Basic "); }

    QString deviceId() const { return deviceId_; }

    QString deviceName() const { return deviceName_.isEmpty() ? defaultDeviceName_ : deviceName_; }

    QString customDeviceName() const { return deviceName_; }

    QString defaultDeviceName() const { return defaultDeviceName_; }

    void setDefaultDeviceName(const QString &name);
    bool setDeviceName(const QString &name);

    bool filenameMatching() const { return filenameMatching_; }

    bool setFilenameMatching(bool enabled);

    // Off unless the user turns it on. Uploads then carry the book's metadata.
    bool sendMetadata() const { return sendMetadata_; }

    bool setSendMetadata(bool enabled);

    QString storageError() const { return storageError_; }

    using Done = std::function<void(QString error)>;
    using ServerDetected = std::function<void(const QString &label)>;
    enum class Login { Direct, ReviewSettings };
    void login(const QString &server, const QString &username, const QString &password, Done done,
               ServerDetected detected = {}, ServerType type = ServerType::Automatic,
               Login login = Login::Direct, const HttpHeaders &headers = {});
    // Returns true if a probe started. A completed probe calls finished even
    // when the server is unknown. Cancellation discards both callbacks.
    bool detectSavedServer(ServerDetected detected, std::function<void()> finished = {});
    bool setMode(Mode mode);

    Schedule schedule() const { return schedule_; }

    bool setSchedule(const Schedule &schedule);

    bool manualExplanation() const { return manualExplanation_; }

    bool setManualExplanation(bool enabled);
    bool logout();

    QDateTime lastSync() const;

    bool recordSyncSuccess();
    // Sleep and closing checkpoint the informational timestamp without
    // rewriting credentials. Writes nothing when no sync succeeded since.
    bool persistSyncTime();
    // Queues the same write on the account writer thread and does not wait,
    // for a sync that ends while the reader sleeps. The time stays unconfirmed
    // until the next persistSyncTime(), which then only reads the file.
    void queueSyncTime();
    // Account writes share one writer across readers. USB export must wait
    // for a running write, but can abandon a pending timestamp or label.
    static bool accountWritesPending();
    static bool releaseAccountWrites();
    QJsonObject deferredAccount() const;
    void cancel();
    void patchNote(detail::Transport &, const QByteArray &, const QString &, const QJsonObject &,
                   detail::Transport::Response);

    bool usesCrossPoint() const
    {
        return signedIn() && serverSystem_ == "crosspoint" && !basicAuth();
    }

    bool canSyncAnnotations() const { return usesCrossPoint(); }

    bool syncAnnotations() const
    {
        return !setup_.pending && canSyncAnnotations() && annotationChoice_ == AnnotationChoice::On;
    }

    bool needsAnnotationOffer() const
    {
        return !setup_.pending && canSyncAnnotations()
                && annotationChoice_ == AnnotationChoice::Unset;
    }

    void annotationOfferShown();

    bool setSyncAnnotations(bool enabled);
    // Independent transport so a clipping transfer cannot cancel a progress request.
    void clippings(detail::Transport &channel, const QByteArray &document, qint64 cursor,
                   const QJsonArray &uploads, detail::Transport::Response done,
                   bool bookmarks = false);
    void pull(const QByteArray &document, std::function<void(Progress, QString)> done,
              bool retryTransient = true);
    void push(const QByteArray &document, const Progress &progress, const Metadata &metadata,
              Done done, const Progress &remote = {});

private:
    void queueServerSystem();
    void loginAt(const QUrl &server, const QString &system, const QString &username,
                 const QString &password, Done done, ServerType type, bool probe, Login login,
                 const HttpHeaders &headers);
    std::function<bool()> syncTimeWrite() const;
    bool save(const QUrl &server, const QString &username, const QByteArray &key, Mode mode,
              const QDateTime &lastSync, const QString &deviceName, bool filenameMatching,
              bool sendMetadata, bool manualExplanation, const Schedule &schedule,
              const QString &system, ServerType type, const HttpHeaders *newHeaders = nullptr);
    ServerType serverType_ = ServerType::Automatic;

    struct Setup
    {
        bool pending = false;
        bool annotations = true;
        bool metadataChosen = false;
    } setup_;

    bool fallbackPending_ = false;
    QString accountPath_, username_, deviceId_, storageError_, serverSystem_;
    QString deviceName_, defaultDeviceName_ = QStringLiteral("Kobalt");
    QUrl server_;
    HttpHeaders headers_;
    QDateTime lastSync_;
    bool syncTimeDirty_ = false;
    QByteArray key_;
    Mode mode_ = Mode::Automatic;
    bool writable_ = true;
    bool filenameMatching_ = false;
    bool sendMetadata_ = false;
    AnnotationChoice annotationChoice_ = AnnotationChoice::Unset;
    bool manualExplanation_ = true;
    Schedule schedule_;
    detail::Transport transport_;
};
} // namespace kobalt::kosync
