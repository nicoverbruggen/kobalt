#include "sync_coordinator.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <utility>

namespace kobalt::kosync {
namespace {
QString unavailableConnection(const char *stage)
{
    const auto message = strings::get("kosync.no_connection");
    diagnostic("kosync-network-unavailable",
               qt::object({ { "stage", stage },
                            { "code", "kosync.no_connection" },
                            { "guidance", message } }));
    return message;
}
} // namespace

SyncCoordinator::SyncCoordinator(Client &client, SyncNetworkFactory network, ContextSource context,
                                 Observer observer, bool prepareNetwork, QObject *parent)
    : QObject(parent),
      client_(client),
      networkFactory_(std::move(network)),
      context_(std::move(context)),
      observer_(std::move(observer))
{
    if (prepareNetwork && networkFactory_)
        network_ = networkFactory_();
    finishingElapsed_.invalidate();
    deadline_.setParent(this);
    readerRetry_.setParent(this);
    deadline_.setObjectName("kosyncDeadline");
    deadline_.setSingleShot(true);
    readerRetry_.setSingleShot(true);
    readerRetry_.setInterval(1000);
    connect(&readerRetry_, &QTimer::timeout, this, &SyncCoordinator::resume);
    connect(&deadline_, &QTimer::timeout, this, [this] {
        // A slow but successful sign-in can leave little time for the optional
        // bookmark request. Let its own short timeout finish discovery.
        if (authenticating_ && client_.probingLogin())
            return;
        const auto code = connecting_ ? "kosync.connection_timeout"
                : readerReady_        ? "kosync.reader_timeout"
                                      : "kosync.timeout_error";
        diagnostic("kosync-deadline",
                   qt::object({ { "code", code },
                                { "guidance", strings::get(code) },
                                { "connecting", connecting_ },
                                { "request_busy", client_.busy() },
                                { "suspended", this->context().suspended },
                                { "reader_waiting", bool(readerReady_) } }));
        ++epoch_;
        if (network_)
            network_->cancel();
        if (connecting_)
            ++backgroundFailures_;
        connecting_ = authenticating_ = false;
        client_.cancel();
        complete(strings::get(code), Outcome::TimedOut);
    });
}

SyncCoordinator::~SyncCoordinator()
{
    observer_ = {};
    context_ = {};
    cancel();
}

SyncCoordinator::Context SyncCoordinator::context() const
{
    return context_ ? context_() : Context();
}

void SyncCoordinator::notify(EventKind kind, const QString &message, bool finalUpload,
                             bool interactiveConnectionFailed)
{
    if (observer_) {
        const auto observer = observer_;
        Event event;
        event.kind = kind;
        event.message = message;
        event.finalUpload = finalUpload;
        event.interactiveConnectionFailed = interactiveConnectionFailed;
        observer(event);
    }
}

bool SyncCoordinator::busy() const
{
    return discovering_ || annotationRun_ || client_.busy() || connecting_ || authenticating_
            || comparing_ || bool(readerReady_);
}

bool SyncCoordinator::connected() const
{
    return !network_ || network_->connected();
}

bool SyncCoordinator::finalPending() const
{
    return finalPhase_ != FinalPhase::Idle && finishingElapsed_.elapsed() < finishBudget;
}

bool SyncCoordinator::start(Connection connection, bool retryRead)
{
    if (busy() || finalPhase_ != FinalPhase::Idle)
        return false;
    ++epoch_;
    retryRead_ = retryRead;
    if (connection != Connection::Interactive)
        deadline_.start(10000);
    if (connection == Connection::Unavailable) {
        complete(unavailableConnection("periodic"));
        return true;
    }
    if (connection == Connection::Existing) {
        backgroundFailures_ = 0;
        exchange();
        return true;
    }
    const bool interactive = connection == Connection::Interactive;
    if (interactive)
        backgroundFailures_ = 0;
    prepareNetwork(interactive, [this, interactive] {
        if (interactive) {
            deadline_.start(10000);
            QPointer<SyncCoordinator> guard(this);
            const auto epoch = epoch_;
            notify(EventKind::InteractiveReady);
            if (!guard || epoch != epoch_)
                return;
        }
        exchange(interactive);
    });
    return true;
}

bool SyncCoordinator::login(const QString &server, const QString &username, const QString &password,
                            Client::Done done, Client::ServerDetected detected, ServerType type)
{
    if (busy() || finalPhase_ != FinalPhase::Idle)
        return false;
    ++epoch_;
    authenticating_ = true;
    prepareNetwork(true, [this, server, username, password, done, detected, type] {
        deadline_.start(10000);
        const auto epoch = epoch_;
        QPointer<SyncCoordinator> guard(this);
        Client::ServerDetected discoveryFinished;
        if (detected) {
            discoveryFinished = [this, guard, epoch, detected](const QString &label) {
                if (!guard || epoch != epoch_)
                    return;
                // Discovery requests have their own short deadlines.
                deadline_.start(10000);
                detected(label);
            };
        }
        client_.login(
                server, username, password,
                [this, guard, epoch, done](const QString &error) {
                    if (!guard || epoch != epoch_)
                        return;
                    deadline_.stop();
                    authenticating_ = false;
                    if (error.isEmpty()) {
                        ++epoch_;
                        progress_ = {};
                    }
                    if (done)
                        done(error);
                },
                std::move(discoveryFinished), type);
        if (guard && epoch == epoch_ && client_.busy())
            notify(EventKind::Status, strings::get("kosync.signing_in"));
    });
    return true;
}

void SyncCoordinator::prepareNetwork(bool interactive, Done ready)
{
    if (!network_ && networkFactory_)
        network_ = networkFactory_();
    if (!network_) {
        ready();
        return;
    }
    const auto epoch = epoch_;
    QPointer<SyncCoordinator> guard(this);
    connecting_ = true;
    if (!interactive)
        releaseWifi_ = true;
    notify(EventKind::Status, strings::get("kosync.connecting"));
    if (!guard || epoch != epoch_)
        return;
    network_->prepare(interactive, [this, guard, epoch, ready, interactive](bool connected) {
        if (!guard || epoch != epoch_ || !connecting_)
            return;
        connecting_ = false;
        if (!interactive)
            backgroundFailures_ = connected ? 0 : backgroundFailures_ + 1;
        if (!connected) {
            complete(unavailableConnection("preparation"),
                     interactive ? Outcome::InteractiveConnectionFailed : Outcome::Normal);
            return;
        }
        ready();
    });
}

void SyncCoordinator::cancel()
{
    cancel(false);
}

void SyncCoordinator::cancel(bool keepConnection)
{
    ++epoch_;
    stopAnnotations();
    // The pending position and the kind of sync that found it survive cancellation.
    if (network_)
        network_->cancel();
    if (!keepConnection)
        releaseConnection();
    discovering_ = connecting_ = authenticating_ = uploading_ = comparing_ = false;
    client_.cancel();
    deadline_.stop();
    readerRetry_.stop();
    readerReady_ = {};
    finished_ = {};
    finalPhase_ = FinalPhase::Idle;
    notify(EventKind::Cancelled);
}

void SyncCoordinator::releaseConnection()
{
    if (!std::exchange(releaseWifi_, false) || !network_)
        return;
    const auto reason = context().releaseBlockingReason;
    if (!reason) {
        network_->release();
        return;
    }
    mainthread::AllowBlocking allow(reason);
    network_->release();
}

void SyncCoordinator::complete(const QString &message, Outcome outcome)
{
    stopAnnotations();
    uploading_ = comparing_ = false;
    readerRetry_.stop();
    readerReady_ = {};
    if (context().queueSyncTime)
        client_.queueSyncTime();
    if (finalPhase_ == FinalPhase::WaitingForUpload && outcome != Outcome::TimedOut) {
        finalPhase_ = FinalPhase::Exchanging;
        exchange();
        return;
    }
    ++epoch_;
    releaseConnection();
    if (network_)
        network_->cancel();
    connecting_ = authenticating_ = false;
    deadline_.stop();
    const bool finishing = std::exchange(finalPhase_, FinalPhase::Idle) != FinalPhase::Idle;
    auto finished = std::move(finished_);
    finished_ = {};
    QPointer<SyncCoordinator> guard(this);
    const auto epoch = epoch_;
    notify(EventKind::Completed, message, finishing,
           outcome == Outcome::InteractiveConnectionFailed);
    if (guard && epoch == epoch_ && finished)
        finished();
}

void SyncCoordinator::flush(bool enabled, Done done)
{
    QPointer<SyncCoordinator> guard(this);
    // A progress read can wait for the reader to settle. Start a fresh read
    // for the final exchange, which can finish even while the reader hides.
    if (discovering_ || annotationRun_ || connecting_ || authenticating_ || comparing_
        || readerReady_ || (client_.busy() && !uploading_)) {
        cancel(true);
        if (!guard)
            return;
    }
    if (!enabled || progress_.pending()) {
        cancel();
        if (guard && done)
            done();
        return;
    }
    if (!connected()) {
        cancel();
        if (!guard)
            return;
        notify(EventKind::Status, unavailableConnection("final"));
        if (guard && done)
            done();
        return;
    }
    const auto epoch = epoch_;
    notify(EventKind::FinalStarted);
    if (!guard || epoch != epoch_)
        return;
    finishingElapsed_.start();
    finished_ = std::move(done);
    deadline_.start(finishBudget);
    // Aborting an older PUT cannot prove that the server stopped its write.
    // Let it finish before the final read/write exchange, under one budget.
    finalPhase_ = uploading_ ? FinalPhase::WaitingForUpload : FinalPhase::Exchanging;
    if (finalPhase_ == FinalPhase::Exchanging)
        exchange();
}

void SyncCoordinator::resume()
{
    if (readerReady_)
        whenReady({});
}

void SyncCoordinator::whenReady(Done ready)
{
    const auto current = context();
    if (current.readiness == Readiness::Ready) {
        readerRetry_.stop();
        if (!ready)
            ready.swap(readerReady_);
        ready();
        return;
    }
    if (current.readiness == Readiness::Hidden)
        readerRetry_.stop();
    else if (!readerRetry_.isActive())
        readerRetry_.start();
    if (ready) {
        readerReady_ = std::move(ready);
        diagnostic("kosync-reader-wait", current.waitEvidence);
        notify(EventKind::Status, strings::get("kosync.syncing"));
    }
}

void SyncCoordinator::exchange(bool interactive)
{
    const bool finalUpload = finalPhase_ == FinalPhase::Exchanging;
    const auto initial = context();
    const auto document = initial.document;
    if (document.isEmpty()) {
        complete(strings::get(client_.filenameMatching() ? "kosync.filename_unavailable"
                                                         : "kosync.unavailable"));
        return;
    }
    const auto epoch = epoch_;
    const auto snapshot = initial.local;
    const auto metadata = initial.metadata;
    QPointer<SyncCoordinator> guard(this);
    client_.pull(
            document,
            [this, guard, document, epoch, finalUpload, interactive, snapshot,
             metadata](Progress remote, const QString &error) {
                if (!guard || epoch != epoch_)
                    return;
                if (!error.isEmpty()) {
                    complete(error);
                    return;
                }
                if (finalUpload && !context().finalWriteAllowed) {
                    complete(strings::get("kosync.retry_later"));
                    return;
                }
                auto apply = [this, guard, document, epoch, finalUpload, interactive, snapshot,
                              metadata, remote] {
                    if (!guard || epoch != epoch_)
                        return;
                    const auto local = finalUpload ? snapshot : context().local;
                    const bool smart = interactive && client_.mode() == Mode::ManualSmartSync;
                    const auto action =
                            progress_.observe(remote, local.position, client_.deviceId(), smart);
                    if (action == Reconciler::Action::Compare) {
                        compare(document, metadata, local, remote);
                        return;
                    }
                    if (action == Reconciler::Action::Choose) {
                        requireProgressChoice();
                        automaticCandidate_ = !finalUpload && !interactive;
                        finishWithAnnotations(ProgressResult::PendingChoice);
                        return;
                    }
                    const bool renamed = !smart && remote.deviceId == client_.deviceId()
                            && remote.device != client_.deviceName() && !local.position.isEmpty();
                    if (action == Reconciler::Action::Current && !renamed)
                        synced();
                    else
                        upload(document, metadata, local);
                };
                if (finalUpload)
                    apply();
                else
                    whenReady(std::move(apply));
            },
            !finalUpload && retryRead_);
    if (guard && epoch == epoch_ && client_.busy())
        notify(EventKind::Status, strings::get("kosync.syncing"));
}

void SyncCoordinator::compare(const QByteArray &document, const Metadata &metadata,
                              const Progress &local, const Progress &remote)
{
    // Keep the GET, engine comparison and possible PUT under one deadline.
    // The engine can finish after cancellation or after the reader has moved.
    comparing_ = true;
    const auto epoch = epoch_;
    QPointer<SyncCoordinator> guard(this);
    auto compared = [this, guard, epoch, document, metadata, local, remote](Order order) {
        if (!guard || epoch != epoch_ || !comparing_)
            return;
        comparing_ = false;
        const auto current = context();
        if (order == Order::Stale || current.readiness != Readiness::Ready
            || current.document != document || current.local.position != local.position
            || client_.mode() != Mode::ManualSmartSync) {
            complete(strings::get("kosync.retry_later"));
            return;
        }
        if (order == Order::LocalAhead) {
            upload(document, metadata, local);
            return;
        }
        progress_.offer(remote);
        if (order == Order::Same) {
            progress_.acceptRemote(local.position);
            synced();
            return;
        }
        requireProgressChoice();
        if (order == Order::RemoteAhead)
            smartJumpFrom_ = local.position;
        finishWithAnnotations(ProgressResult::PendingChoice);
    };
    if (comparePositions)
        comparePositions(remote.position, std::move(compared));
    else
        compared(Order::Unknown);
}

void SyncCoordinator::upload(const QByteArray &document, const Metadata &metadata,
                             const Progress &local)
{
    const auto epoch = epoch_;
    QPointer<SyncCoordinator> guard(this);
    uploading_ = true;
    client_.push(document, local, metadata, [this, guard, epoch, local](const QString &error) {
        if (!guard || epoch != epoch_)
            return;
        if (!error.isEmpty()) {
            complete(error);
            return;
        }
        progress_.uploaded(local.position);
        synced();
    });
    if (guard && epoch == epoch_ && client_.busy())
        notify(EventKind::Status, strings::get("kosync.syncing"));
}

void SyncCoordinator::syncPausedAnnotations()
{
    if (!client_.syncAnnotations() || !annotations || finalPending())
        return;
    if (annotationRun_) {
        // Replace only the annotation request. Cancelling progress would also
        // invalidate the open position dialog's comparison callback.
        ++epoch_;
        stopAnnotations();
        deadline_.stop();
    }
    if (!busy())
        finishWithAnnotations(pendingProgress() ? ProgressResult::PendingChoice
                                                : ProgressResult::Deferred);
}

void SyncCoordinator::stopAnnotations()
{
    if (!annotationRun_)
        return;
    annotationRun_->setProperty("cancelled", true);
    annotationRun_->deleteLater();
    annotationRun_ = nullptr;
}

void SyncCoordinator::synced()
{
    uploading_ = false;
    if (!client_.recordSyncSuccess())
        return complete(strings::get("kosync.storage_error"));
    finishWithAnnotations(ProgressResult::Synced);
}

void SyncCoordinator::finishWithAnnotations(ProgressResult progress)
{
    if (!client_.syncAnnotations() || !annotations || finalPhase_ == FinalPhase::WaitingForUpload) {
        const auto message = strings::get(
                progress == ProgressResult::PendingChoice ? "kosync.pending" : "kosync.up_to_date");
        if (discoverServer && finalPhase_ == FinalPhase::Idle && !client_.syncAnnotations()) {
            Done finished;
            if (releaseWifi_) {
                finished = [guard = QPointer<SyncCoordinator>(this), epoch = epoch_, message] {
                    if (guard && guard->epoch_ == epoch) {
                        guard->discovering_ = false;
                        guard->complete(message);
                    }
                };
            }
            if (discoverServer(finished) && releaseWifi_) {
                // Each probe has its own timeout. A slow product page must
                // not turn a successful progress exchange into a failure.
                deadline_.stop();
                discovering_ = true;
                return;
            }
        }
        return complete(message);
    }
    if (finalPhase_ == FinalPhase::Idle)
        deadline_.start(60000);
    annotationRun_ = new QObject(this);
    annotations(annotationRun_,
                [guard = QPointer<SyncCoordinator>(this), epoch = epoch_,
                 progress](const QString &error, AnnotationResult result) {
                    if (!guard || epoch != guard->epoch_)
                        return;
                    // A pause can run annotations offline. Only switch protocols
                    // after this exchange confirmed that progress sync works.
                    if (progress == ProgressResult::Synced
                        && result == AnnotationResult::RequestFailed)
                        guard->client_.annotationRequestFailed();
                    // The reader can resolve the choice during an Android retry.
                    // Neither a resolved choice nor deferred progress confirms an upload.
                    if (progress == ProgressResult::Deferred
                        || (progress == ProgressResult::PendingChoice && !guard->pendingProgress()))
                        return guard->complete(error);
                    if (progress == ProgressResult::PendingChoice) {
                        auto message = strings::get("kosync.pending");
                        if (!error.isEmpty())
                            message += " " + error;
                        return guard->complete(message);
                    }

                    guard->complete(error.isEmpty()
                                            ? strings::get("crosspoint.success")
                                            : strings::get("crosspoint.partial").arg(error));
                });
}
} // namespace kobalt::kosync
