#pragma once
#include "kosync.h"
#include "platform/api/sync_network.h"
#include <memory>

namespace kobalt::kosync {
// One opened book owns one coordinator. The client must outlive it. Account
// editing stays with the owner; all request and connection lifetimes live here.
class SyncCoordinator final : public QObject
{
public:
    enum class Readiness { Ready, Waiting, Hidden };

    struct Context
    {
        QByteArray document;
        Progress local;
        // Sent only when the account has Send document metadata on.
        Metadata metadata;
        Readiness readiness = Readiness::Ready;
        bool finalWriteAllowed = true;
        bool queueSyncTime = false;
        bool suspended = false;
        // Diagnostic evidence only; no control flow depends on its fields.
        QJsonObject waitEvidence;
        // Non-null only at an owner-declared boundary where input cannot arrive.
        const char *releaseBlockingReason = nullptr;
    };
    enum class Connection { Existing, Background, Wake, Interactive, Unavailable };
    enum class EventKind { Status, InteractiveReady, Cancelled, FinalStarted, Completed };

    struct Event
    {
        EventKind kind;
        QString message;
        bool finalUpload = false, interactiveConnectionFailed = false;
        bool wakeNetworkUnavailable = false;
    };

    using Done = std::function<void()>;
    // A synchronous snapshot. It must not reenter or destroy the coordinator.
    using ContextSource = std::function<Context()>;
    using Observer = std::function<void(const Event &)>;

    SyncCoordinator(Client &client, SyncNetworkFactory network, ContextSource context,
                    Observer observer, bool prepareNetwork, QObject *parent = nullptr);
    ~SyncCoordinator() override;

    using AnnotationDone = std::function<void(QString, AnnotationResult)>;
    std::function<void(QObject *, AnnotationDone)> annotations;
    // After progress sync, keep temporary Wi-Fi until a started probe finishes.
    std::function<bool(Done)> discoverServer;
    bool busy() const;
    bool connected() const;
    void finishWakeRecovery();
    bool finalPending() const;

    bool preparingWake() const { return wakeAttempt_ >= 0; }

    int backgroundFailures() const { return backgroundFailures_; }

    void resetBackgroundFailures() { backgroundFailures_ = 0; }

    enum class Order { LocalAhead, RemoteAhead, Same, Unknown, Stale };
    using Compared = std::function<void(Order)>;
    std::function<void(const QString &, Compared)> comparePositions;

    // False means another attempt still owns the request or connection.
    bool start(Connection connection, bool retryRead);
    bool login(const QString &server, const QString &username, const QString &password,
               Client::Done done, Client::ServerDetected detected = {},
               ServerType type = ServerType::Automatic, const HttpHeaders &headers = {});
    enum class FinalNetwork { Existing, Reconnect };
    // An older upload finishes before the final read/write exchange starts.
    // The same deadline covers that wait and the exchange. Cancel drops done.
    void flush(bool enabled, Done done, FinalNetwork network = FinalNetwork::Existing);
    void cancel();
    // Resume a response waiting for visible, settled reading state. Hidden
    // owners call this on return; there is no readiness polling while hidden.
    void resume();

    // Android WorkManager owns progress while the reader still owns the book.
    void syncPausedAnnotations();

    bool pendingProgress() const { return progress_.pending(); }

    bool needsSync(const QString &position) const { return progress_.needsSync(position); }

    Progress candidate() const { return progress_.candidate(); }

    bool automaticCandidate() const { return progress_.pending() && automaticCandidate_; }

    bool smartJumpFrom(const QString &position) const
    {
        return progress_.pending() && !position.isEmpty() && smartJumpFrom_ == position;
    }

    void requireProgressChoice()
    {
        automaticCandidate_ = false;
        smartJumpFrom_.clear();
    }

    QJsonObject deferredBaseline() const { return progress_.deferredBaseline(); }

    void keepLocal() { progress_.keepLocal(); }

    void acceptRemote(const QString &position) { progress_.acceptRemote(position); }

    void resetProgress() { progress_ = {}; }

private:
    enum class FinalPhase { Idle, WaitingForUpload, Exchanging };
    enum class Outcome { Normal, InteractiveConnectionFailed, TimedOut };

    bool reconnectFinal_ = false;
    void startFinalExchange();
    Client &client_;
    SyncNetworkFactory networkFactory_;
    std::unique_ptr<SyncNetwork> network_;
    ContextSource context_;
    Observer observer_;
    QObject *annotationRun_ = nullptr;
    void stopAnnotations();
    QTimer deadline_, readerRetry_, wakeRetry_;
    QElapsedTimer finishingElapsed_;
    Reconciler progress_;
    // Compare the next normal read against the acknowledged write in memory.
    QByteArray diagnosticDocument_;
    Progress diagnosticUpload_;
    Done readerReady_, finished_;
    quint64 epoch_ = 0;
    FinalPhase finalPhase_ = FinalPhase::Idle;
    int wakeAttempt_ = -1;
    bool connecting_ = false, authenticating_ = false, uploading_ = false;
    bool discovering_ = false, releaseWifi_ = false, retryRead_ = false;
    bool automaticCandidate_ = false, comparing_ = false;
    QString smartJumpFrom_;
    int backgroundFailures_ = 0;

    Context context() const;
    void notify(EventKind kind, const QString &message = {}, bool finalUpload = false,
                bool interactiveConnectionFailed = false, bool wakeNetworkUnavailable = false);
    void prepareNetwork(bool interactive, Done ready);
    void exchange(bool interactive = false);
    void compare(const QByteArray &document, const Metadata &metadata, const Progress &local,
                 const Progress &remote);
    void upload(const QByteArray &document, const Metadata &metadata, const Progress &local,
                const Progress &remote);
    void synced();
    enum class ProgressResult { Synced, PendingChoice, Deferred };
    void finishWithAnnotations(ProgressResult progress);
    void whenReady(Done ready);
    void complete(const QString &message, Outcome outcome = Outcome::Normal);
    void cancel(bool keepConnection);
    void releaseConnection();
};
} // namespace kobalt::kosync
