#include "book_lifecycle_controller.h"
#include "app/reader/annotations/annotation_controller.h"
#include "app/reader/dictionaries/dictionary_word_controller.h"
#include "kosync_controller.h"
#include "app/reader/settings/preferences_store.h"
#include "app/reader/settings/preference_checks.h"
#include "platform/api/reader_host_services.h"
#include "reading/bookmark_session.h"
#include "reading/highlight_session.h"
#include "reading/reader_session.h"
#include "reading/reading_book.h"
#include "storage/profile_database.h"
#include "storage/record_writer.h"
#include "settings/preferences.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "storage/reader_storage.h"
#include <QCoreApplication>
#include <QEvent>
#include <QFile>
#include <QPointer>
#include <QTimer>
#include <utility>

namespace kobalt::reader {

BookLifecycleController::BookLifecycleController(ReaderWindow &window, ExitView &view,
                                                 ReadingBook &book, KosyncController &progressSync,
                                                 const QJsonObject &preferences, Writes writes,
                                                 Host host, Callbacks callbacks)
    : QObject(&window),
      window(window),
      view(view),
      book(&book),
      session(book.session()),
      progressSync(progressSync),
      preferences(preferences),
      writes(writes),
      host(host),
      callbacks(std::move(callbacks))
{
    if (QFile::exists(book.paths().directory + "/live-state"))
        this->host.continuousStateReports = true;
}

BookLifecycleController::~BookLifecycleController() = default;

void BookLifecycleController::postReport(QJsonObject state)
{
    const auto &path = book->paths().stateReport;
    if (path.isEmpty())
        return;
    callbacks.describe(state);
    if (!reportWriter)
        reportWriter = std::make_unique<storage::RecordWriter>();
    storage::postJson(*reportWriter, path, state);
}

void BookLifecycleController::queueCheckpoint(Report report)
{
    localSaveDue = false;
    auto state = book->queueCheckpoint();
    if (report == Report::Snapshot || host.continuousStateReports)
        postReport(std::move(state));
}

void BookLifecycleController::checkpointForSleep()
{
    checkpoint();
    // A device can stay asleep until its battery runs out. Persist the last
    // sync time now. The sync that starts after this queues its own time.
    progressSync.persistSyncTime();
    flushSleepCheckpoint(writes.bookmarks, writes.highlights);
}

bool BookLifecycleController::checkpoint()
{
    // The host asks before sleep, USB or leaving the app, and needs the
    // position on storage when this returns.
    mainthread::AllowBlocking allow("host checkpoint");
    if (exitPending() || closing()) {
        book->stopReading(true);
        // The app may not return while an exit waits for a write or a Retry
        // answer. Save the passage without resolving the exit or its error.
        if (!closing() && (attempt.phase == Phase::Pending || !attempt.checkpointSaved)) {
            QJsonObject state;
            book->checkpoint(&state);
        }
        return false;
    }
    // Hosts can checkpoint before our application-state callback. Freeze the
    // clock before any save can block, so background I/O is not reading time.
    if (host.lifecycle.suspended()) {
        book->sleepReading(preferences);
        // A sleep that only checkpoints, such as while Nickel's browser covers
        // the hidden reader, must still end the host's reading session, so the
        // sleep is not counted as reading time. After a full sleep save this
        // finds nothing left to end.
        book->drainReadingSave([](NativeActivityResult) { });
    }
    localSaveDue = false;
    QJsonObject state;
    const bool saved = book->checkpoint(&state);
    if (!saved)
        callbacks.showCheckpointError();
    postReport(std::move(state));
    if (saved && host.deferKosync && host.lifecycle.suspended())
        progressSync.deferOnPause(host.deferKosync);
    return saved;
}

void BookLifecycleController::checkpointForBackground(std::function<void(bool)> done)
{
    if (host.lifecycle.suspended()) {
        window.homePositionPending = true;
        // Back has already published this page and disabled input. Physical
        // Home takes over its sync without restarting the two-second budget.
        auto back = std::exchange(pendingBack, {});
        const bool saved = checkpoint();
        if (back)
            back(false);
        else if (saved)
            publishBackgroundCheckpoint();
        done(saved);
        return;
    }
    if (exitPending() || closing() || window.asleep()) {
        done(false);
        return;
    }
    const QPointer<BookLifecycleController> guard(this);
    book->checkpointForClose(
            [this, guard, request = closeRequest, done = std::move(done)](bool saved) {
                if (!guard)
                    return;
                if (request != closeRequest || closing() || exitPending() || window.asleep()
                    || host.lifecycle.suspended()) {
                    done(false);
                    return;
                }
                if (saved) {
                    publishBackgroundCheckpoint(std::move(done));
                    return;
                }
                callbacks.showCheckpointError();
                done(false);
            });
}

void BookLifecycleController::publishBackgroundCheckpoint(std::function<void(bool)> back)
{
    publishProgress(false);
    pendingBack = std::move(back);
    progressSync.flushForClose([guard = QPointer<BookLifecycleController>(this),
                                request = closeRequest] {
        if (!guard)
            return;
        guard->progressSync.queueSyncTime();
        if (auto done = std::exchange(guard->pendingBack, {})) {
            done(request == guard->closeRequest && !guard->closing() && !guard->exitPending()
                 && !guard->window.asleep() && !guard->host.lifecycle.suspended());
        }
        // A quick return or a launch that superseded Back can finish its
        // firmware check before the upload reply.
        if (guard && !guard->window.homePositionPending && !guard->progressSync.started()
            && !guard->host.lifecycle.suspended())
            guard->progressSync.syncOnResume();
    });
}

void BookLifecycleController::publishProgress(bool final)
{
    if (!host.lifecycle.publishProgress || closeWithoutSaving
        || attempt.progress == ExitProgress::LocalOnly)
        return;
    auto publish = host.lifecycle.publishProgress;
    if (final)
        host.lifecycle.publishProgress = {};
    QString error;
    const auto location = session->savedNativePosition(&error);
    auto acknowledge = book->hostProgressAcknowledgement(final);
    // An unresolved native passage must survive a fallback to a local page.
    const auto position = acknowledge && error.isEmpty() ? location : QString();
    publish(session->bookPage(), session->bookPages(), book->finishedHere(), position,
            std::move(acknowledge));
}

void BookLifecycleController::prepareShutdown(std::function<void()> finished, bool allowFailedSave)
{
    allowFailedTransition = allowFailedSave;
    if (disposal.release && allowFailedSave) {
        // Shutdown joins the existing drain. Starting a new save here would
        // leave the original disposal callback waiting forever.
        disposal.release = [ready = std::move(finished),
                            release = std::move(disposal.release)](bool saved) {
            // Join the host's cleanup queue before release can destroy this reader.
            ready();
            release(saved);
        };
        if (disposal.parked) {
            beginTransition();
            window.setEnabled(false);
            resumeDisposalSave(saveAttempts - 1);
        }
        return;
    }
    if (closeWithoutSaving || closeOwner == CloseOwner::Window) {
        // An accepted window close already saved or explicitly waived the
        // save. Drain pending work without overwriting the host's new baseline.
        // Defer completion so the host cannot delete us inside closeEvent().
        qt::later(0, this, [this, finished] {
            if (pendingStorageSave())
                saveWait.after(
                        [this, finished] { prepareShutdown(finished, allowFailedTransition); });
            else
                finished();
        });
        return;
    }
    if (!host.lifecycle.publishProgress) {
        prepareTransition(std::move(finished), false);
        return;
    }
    prepareTransition(
            [this, finished = std::move(finished)] {
                publishProgress(true);
                finished();
            },
            false);
}

void BookLifecycleController::prepareUsb(std::function<void()> finished, bool save)
{
    // A bounded save never asks the reader to Retry.
    if (save && (closeWithoutSaving || closeOwner == CloseOwner::Window)) {
        // An accepted close may still be unwinding closeEvent. Do not retry
        // its checkpoint or destroy the window inside that event.
        qt::later(0, this, [this, finished] { prepareUsb(finished, false); });
        return;
    }
    allowFailedTransition = save;
    if (!save) {
        prepareTransition(std::move(finished), true);
        return;
    }
    // Save as an ordinary close would, but release on time even when storage
    // is slow.
    auto *deadline = new QTimer(&window);
    deadline->setObjectName("usbSaveDeadline");
    deadline->setSingleShot(true);
    deadline->setTimerType(Qt::PreciseTimer);
    const auto released = std::make_shared<bool>(false);
    const auto release = [this, finished, released, timer = QPointer<QTimer>(deadline)](bool late) {
        if (std::exchange(*released, true))
            return;
        if (timer) {
            timer->stop();
            timer->deleteLater();
        }
        if (late)
            kobalt::diagnostic("usb-save-deadline", {}, kobalt::DiagnosticSeverity::Warning);
        releaseForUsb(finished);
    };
    connect(deadline, &QTimer::timeout, this, [release] { release(true); });
    deadline->start(ReaderWindow::usbSaveMilliseconds);
    prepareTransition(
            [this, release] {
                // Give the book and reading time the full deadline. Only
                // then spend any remaining time on the account timestamp.
                if (!failedTransitionSave)
                    progressSync.queueSyncTime();
                finishUsbSave([release] { release(false); });
            },
            false);
}

void BookLifecycleController::finishUsbSave(std::function<void()> finished)
{
    if (releasingForUsb)
        return;
    if (kosync::Client::accountWritesPending()) {
        saveWait.after([this, finished] { finishUsbSave(finished); });
        return;
    }
    finished();
}

void BookLifecycleController::releaseForUsb(std::function<void()> finished)
{
    // End the remaining steps of a save that ran out of time. Its running
    // writes still finish before the files are released.
    ++closeRequest;
    releasingForUsb = closeWithoutSaving = true;
    disposal = {};
    view.dismissSaveError();
    book->releaseNative(false);
    releaseUsbWrites(std::move(finished));
}

quint64 BookLifecycleController::beginTransition()
{
    // A close error belongs to the superseded request. Leaving it open would
    // prevent disposal from offering its own retry if the local save fails.
    const auto request = ++closeRequest;
    attempt.retriedProgress = false;
    clearSyncWait();
    view.dismissSaveError();
    return request;
}

void BookLifecycleController::commitTransition()
{
    // Keep the accepted close's timing and local-only choice through handoff.
    attempt.phase = Phase::Idle;
    closeOwner = CloseOwner::Host;
    callbacks.markLifecycleHidden();
}

void BookLifecycleController::prepareTransition(std::function<void()> finished, bool usb)
{
    session->pauseHybridTurnPreparation(true);
    if (usb) {
        releasingForUsb = closeWithoutSaving = true;
        disposal = {};
    } else {
        writes.annotation.saveOpenNote();
        writes.preferences.drainDraft();
        book->retryFailedReadingSave();
    }
    callbacks.closeImage();
    const auto request = beginTransition();
    failedTransitionSave = false;
    callbacks.cancelPreviews();
    session->cancelPendingTurn();
    if (usb)
        book->releaseNative(false);
    else
        book->stopReading(true);
    commitTransition();
    progressSync.cancel();
    progressSync.dismissEditors();
    callbacks.stopTimers();
    window.setEnabled(false);
    if (usb) {
        releaseUsbWrites(std::move(finished));
        return;
    }
    auto completed = std::make_shared<bool>(false);
    const QPointer<BookLifecycleController> guard(this);
    auto complete = [this, guard, request, finished](const QString &location, const QString &error,
                                                     bool mapped) {
        if (!guard || request != closeRequest)
            return;
        saveTransition(request, location, error, mapped, finished, {});
    };
    // Bound the engine mapping wait, not required storage acknowledgements.
    // Each request has its own deadline, so a superseded request still reports
    // its timeout. The name lets tests check and run it instead of waiting.
    auto *deadline = new QTimer(&window);
    deadline->setObjectName("transitionMappingDeadline");
    deadline->setSingleShot(true);
    connect(deadline, &QTimer::timeout, this, [deadline, completed, complete] {
        deadline->deleteLater();
        if (std::exchange(*completed, true))
            return;
        kobalt::diagnostic("shutdown-save-timeout");
        complete({}, {}, false);
    });
    deadline->start(2000);
    session->nativePosition([completed, complete, timer = QPointer<QTimer>(deadline)](
                                    const QString &location, const QString &error) {
        // Once the mapping has returned, the deadline has nothing left to do.
        if (timer) {
            timer->stop();
            timer->deleteLater();
        }
        if (!std::exchange(*completed, true))
            complete(location, error, true);
    });
}

void BookLifecycleController::releaseUsbWrites(std::function<void()> finished)
{
    // A queued write owns no storage yet. Give up those writes and release Nickel
    // once active writes and any open export destination have closed.
    bool idle = book->discardQueuedWrites();
    idle &= kosync::Client::releaseAccountWrites();
    idle &= writes.bookmarks.discardQueuedWrites();
    idle &= writes.highlights.discardQueuedWrites();
    idle &= writes.preferences.discardQueued();
    idle &= writes.words.discardQueuedWrites();
    if (reportWriter)
        idle &= reportWriter->discardQueued();
    if (idle && (!writes.exporter || !writes.exporter->writing())) {
        finished();
        return;
    }
    saveWait.after([this, finished] { releaseUsbWrites(finished); });
}

BookLifecycleController::SaveStep
BookLifecycleController::prepareCheckpoint(SaveAttempt &save,
                                           const std::function<void(SaveAttempt)> &resume)
{
    // Count an annotation retry only after it fails. A successful last retry
    // still has to save the reading position, including on wake.
    const bool failed = writes.bookmarks.hasFailedSave() || writes.highlights.hasFailedSave();
    if (save.failures >= saveAttempts)
        return SaveStep::Failed;
    if (!failed)
        return SaveStep::Checkpoint;
    if (save.retryingAnnotations && ++save.failures == saveAttempts) {
        // The annotation failed, but the book can still be writable. Keep the
        // failed outcome even if the passage reaches storage before the deadline.
        failedTransitionSave = true;
        const QPointer<BookLifecycleController> guard(this);
        book->checkpointForClose([guard, request = closeRequest, resume, save](bool) {
            if (guard && request == guard->closeRequest)
                resume(save);
        });
        return SaveStep::SavingPosition;
    }
    writes.bookmarks.retryFailedSave();
    writes.highlights.retryFailedSave();
    save.retryingAnnotations = true;
    return SaveStep::RetryingAnnotations;
}

void BookLifecycleController::saveTransition(quint64 request, const QString &location,
                                             const QString &error, bool mapped,
                                             std::function<void()> finished, SaveAttempt save)
{
    if (request != closeRequest)
        return;
    const QPointer<BookLifecycleController> guard(this);
    const auto resume = [this, request, location, error, mapped, finished](SaveAttempt next) {
        saveTransition(request, location, error, mapped, finished, next);
    };
    if (pendingStorageSave()) {
        saveWait.after([resume, save] { resume(save); });
        return;
    }
    const auto again = [this, resume](SaveAttempt next) {
        auto *timer = new QTimer(&window);
        timer->setObjectName("transitionSaveRetry");
        timer->setSingleShot(true);
        timer->setTimerType(Qt::PreciseTimer);
        connect(timer, &QTimer::timeout, this, [timer, resume, next] {
            timer->deleteLater();
            resume(next);
        });
        timer->start(100);
    };
    if (writes.preferences.hasFailedDraft()) {
        failedTransitionSave = true;
        if (!allowFailedTransition && !closeWithoutSaving) {
            transitionSaveError(
                    [this, again] {
                        writes.preferences.retryFailedDraft();
                        again({});
                    },
                    [this, finished] {
                        writes.preferences.abandonFailedDraft();
                        finished();
                    },
                    SaveErrorOptions::Cause::Settings);
            return;
        }
        // A failed Settings edit must not skip the book and native checkpoints.
        writes.preferences.abandonFailedDraft();
    }
    const auto step = prepareCheckpoint(save, resume);
    if (step == SaveStep::SavingPosition)
        return;
    if (step == SaveStep::RetryingAnnotations) {
        again(save);
        return;
    }
    if (step == SaveStep::Failed) {
        failedTransitionSave = true;
        kobalt::diagnostic("shutdown-save-failed", { { "attempts", save.failures } },
                           kobalt::DiagnosticSeverity::Error);
        if (allowFailedTransition || closeWithoutSaving) {
            closeWithoutSaving = true;
            finished();
        } else
            transitionSaveError(
                    [this, again] {
                        book->retryFailedReadingSave();
                        again({});
                    },
                    finished);
        return;
    }
    const auto retry = [again, save] { again({ save.failures + 1 }); };
    book->checkpointForClose([this, guard, request, location, error, mapped, finished,
                              retry](bool saved) {
        if (!guard || request != closeRequest)
            return;
        if (!saved) {
            retry();
            return;
        }
        // As Nickel's reader does, the progress transaction ends the host's
        // reading session and saves its time. finishReading() then saves only
        // what that write did not carry.
        book->stopReading(true);
        if (mapped) {
            mainthread::AllowBlocking allow("final native progress before storage handoff");
            const auto result = book->writeNative(location, error, callbacks.statsUseWholeVolume());
            if (result.failed()) {
                retry();
                return;
            }
        }
        mainthread::AllowBlocking allow("final native progress before storage handoff");
        book->finishReading(
                [this, guard, request, finished, retry](NativeActivityResult activityResult) {
                    if (!guard || request != closeRequest)
                        return;
                    if (!activityCompleted(activityResult)) {
                        retry();
                        return;
                    }
                    book->checkpointForClose([this, guard, request, finished, retry](bool saved) {
                        if (!guard || request != closeRequest)
                            return;
                        if (!saved) {
                            retry();
                            return;
                        }
                        finished();
                    });
                });
    });
}

bool BookLifecycleController::canRequestExit() const
{
    return !closing() && openingSaveState == OpeningSaveState::Inactive && !exitPending()
            && view.exitUi() != ExitUi::SaveError;
}

bool BookLifecycleController::requestExit()
{
    if (!canRequestExit()) {
        // A second close joins the pending exit. If there is no exit to
        // join, the host must forget the destination of this request.
        if (!exitPending() && host.lifecycle.exitCancelled)
            host.lifecycle.exitCancelled();
        return false;
    }
    kobalt::diagnostic("exit-requested");
    // Before the exit is pending, because the refresh after this save would finish it.
    writes.annotation.saveOpenNote();
    if (!attempt.timing.started.isValid())
        attempt.timing.started.start();
    attempt.phase = Phase::Pending;
    session->pauseHybridTurnPreparation(true);
    QElapsedTimer stopping;
    stopping.start();
    book->stopReading(true);
    attempt.timing.add("session", stopping);
    diagnostic("exit-session-stopped", { { "elapsed_ms", double(stopping.elapsed()) } });
    return true;
}

bool BookLifecycleController::resolveFinishChoice(bool finished, bool suppress)
{
    if (closing() || window.asleep() || host.lifecycle.suspended() || book->deviceTransition()
        || session->busy())
        return false;
    if (finished)
        book->markFinished();
    if (suppress)
        book->suppressFinishPrompt();
    // Marking the book finished from a page turn requests its own exit.
    if (exitPending() || finished) {
        if (!exitPending())
            attempt.phase = Phase::Pending;
        attempt.finishResolved = true;
        session->pauseHybridTurnPreparation(true);
    }
    return true;
}

void BookLifecycleController::cancelExit(Cancellation reason)
{
    if (closing())
        return;
    if (auto back = std::exchange(pendingBack, {}))
        back(false);
    // Invalidate every continuation before dismissing a dialog can send events.
    ++closeRequest;
    const bool pending = exitPending();
    const bool waiting = attempt.progress == ExitProgress::WaitingForSync;
    attempt = {};
    if (pending && host.lifecycle.exitCancelled)
        host.lifecycle.exitCancelled();
    if (waiting)
        view.dismissProgressChoice();
    view.abandonExitActions();
    window.setEnabled(true);
    if (reason == Cancellation::KeepReading) {
        session->pauseHybridTurnPreparation(false);
        view.resumeReading();
    }
}

void BookLifecycleController::waitForSync()
{
    if (attempt.progress == ExitProgress::WaitingForSync)
        return;
    view.dismissProgressChoice();
    attempt.progress = ExitProgress::WaitingForSync;
    view.showExitSyncWait();
}

void BookLifecycleController::clearSyncWait()
{
    if (attempt.progress != ExitProgress::WaitingForSync)
        return;
    attempt.progress = ExitProgress::Normal;
    view.dismissProgressChoice();
}

void BookLifecycleController::chooseLocalOnly()
{
    if (closing() || attempt.progress != ExitProgress::WaitingForSync)
        return;
    clearSyncWait();
    attempt.progress = ExitProgress::LocalOnly;
    finishExit();
}

void BookLifecycleController::finishExit()
{
    if (attempt.phase != Phase::Pending || closing() || session->busy() || window.asleep()
        || host.lifecycle.suspended() || savingForFinish())
        return;
    if (view.exitUi() != ExitUi::Ready)
        return;
    if (attempt.progress != ExitProgress::LocalOnly) {
        if (host.nickelSyncing && !book->deviceTransition() && host.nickelSyncing()) {
            waitForSync();
            return;
        }
        clearSyncWait();
        if (!book->deviceTransition()) {
            book->observeProgress();
            if (book->pendingProgress()) {
                view.showProgressChoice();
                return;
            }
        }
        if (!attempt.finishResolved && requestFinishChoice())
            return;
    }
    if (!attempt.timing.started.isValid())
        attempt.timing.started.start();
    diagnostic("exit-save-ready", { { "elapsed_ms", double(attempt.timing.started.elapsed()) } });
    const auto request = ++closeRequest;
    attempt.phase = Phase::Saving;
    view.prepareExit();
    if (currentExitSave(request))
        saveAndClose(request);
}

void BookLifecycleController::handoff()
{
    QElapsedTimer step;
    step.start();
    publishProgress(true);
    book->releaseNative(!closeWithoutSaving && attempt.progress != ExitProgress::LocalOnly);
    attempt.timing.add("session", step);
}

void BookLifecycleController::finishWrites()
{
    if (!releasingForUsb)
        progressSync.persistSyncTime();
    if (closeWithoutSaving)
        book->discardPendingSaves();
    // The word store finishes its queued words, so a lookup just before closing is kept.
    writes.words.closeStore();
}

static constexpr int closeTimeoutMs = 7000;

bool BookLifecycleController::requestFinishChoice()
{
    if (preferenceCheckValue(preferences, PreferenceCheck::NeverAskToFinish)
        || !book->offerFinish())
        return false;
    session->cancelPendingTurn();
    // The question may stay open indefinitely. Sync the passage first, but
    // leave the reading status and native write for the reader's answer.
    const auto request = ++closeRequest;
    finishRequest = request;
    attempt.checkpointSaved = false;
    window.setEnabled(false);
    diagnostic("finish-checkpoint-start",
               { { "exit", exitPending() },
                 { "book_page", session->bookPage() + 1 },
                 { "book_pages", session->bookPages() },
                 { "estimated", session->bookPagesEstimated() } });
    const QPointer<BookLifecycleController> guard(this);
    const auto complete = [this, guard, request](bool saved, bool timedOut) {
        if (!guard || request != closeRequest || !savingForFinish())
            return;
        finishRequest = 0;
        diagnostic("finish-checkpoint-end", { { "saved", saved }, { "timed_out", timedOut } },
                   saved ? DiagnosticSeverity::Activity : DiagnosticSeverity::Warning);
        if (!saved && exitPending()) {
            failExit(request, {},
                     timedOut ? SaveErrorOptions::Cause::TimedOut
                              : SaveErrorOptions::Cause::Failed);
            return;
        }
        window.setEnabled(true);
        view.showFinishChoice(saved);
    };
    qt::later(closeTimeoutMs, this, [complete] { complete(false, true); });
    book->checkpointForClose([complete](bool saved) { complete(saved, false); });
    return true;
}

bool BookLifecycleController::currentExitSave(quint64 request) const
{
    return request == closeRequest && savingExit() && !closing() && !window.asleep();
}

void BookLifecycleController::pauseExit(Phase next)
{
    ++closeRequest;
    attempt.phase = next;
    window.setEnabled(true);
}

// Qt repaints a widget when it is disabled. The page looks the same, and on
// e-ink that extra screen update can hold up the close.
static void disableInputQuietly(QWidget &window)
{
    struct Filter : QObject
    {
        bool eventFilter(QObject *, QEvent *event) override
        {
            return event->type() == QEvent::EnabledChange;
        }
    } filter;

    qApp->installEventFilter(&filter);
    window.setEnabled(false);
}

void BookLifecycleController::saveAndClose(quint64 request)
{
    book->stopReading(true);
    writes.preferences.retryApplied();
    disableInputQuietly(window);
    attempt.stage.start();
    attempt.checkpointSaved = false;
    attempt.busySince.invalidate();
    // Invalidate this close attempt on timeout. A native write that has already
    // started still owns its completion and may have committed the reading time.
    qt::later(closeTimeoutMs, this, [this, request] {
        if (!currentExitSave(request))
            return;
        diagnostic("exit-save-timeout",
                   { { "request", double(request) },
                     { "native_time_pending", book->readingSavePending() },
                     { "local_save_pending", book->savesPending() } },
                   DiagnosticSeverity::Warning);
        failExit(request, {}, SaveErrorOptions::Cause::TimedOut);
    });
    saveExit(request);
}

void BookLifecycleController::saveExit(quint64 request)
{
    if (!currentExitSave(request))
        return;
    // Writer completion and GUI acknowledgement are different barriers. Wait
    // for both before allowing destruction or reporting a failed annotation.
    if (writes.preferences.appliedWritesPending() || writes.annotation.saving()
        || writes.bookmarks.saving() || writes.highlights.saving() || book->savesPending()
        || (writes.exporter && writes.exporter->writing())) {
        saveWait.after([this, request] { saveExit(request); });
        return;
    }
    if (writes.bookmarks.hasFailedSave() || writes.highlights.hasFailedSave()) {
        failExit(request, strings::get("annotations.change_not_saved"));
        return;
    }
    diagnostic("exit-checkpoint-start", { { "pending_wait_ms", double(attempt.stage.elapsed()) } });
    // With no native bridge the result is already known. Include it in
    // the durable checkpoint instead of rewriting just native_writeback.
    const bool local = attempt.progress == ExitProgress::Normal && !book->hasNativeProgress()
            && !book->pendingProgress() && !host.nickelSyncing;
    if (local) {
        attempt.timing.add("checkpoint", attempt.stage);
        attempt.stage.restart();
        book->writeNative({}, {}, false);
        attempt.timing.add("native", attempt.stage);
        attempt.stage.restart();
    }
    QElapsedTimer checkpointTimer;
    checkpointTimer.start();
    const QPointer<BookLifecycleController> guard(this);
    book->checkpointForClose([this, guard, request, checkpointTimer, local](bool saved) {
        if (!guard || !currentExitSave(request))
            return;
        diagnostic("exit-checkpoint-end",
                   { { "elapsed_ms", double(checkpointTimer.elapsed()) }, { "saved", saved } });
        attempt.timing.add("checkpoint", attempt.stage);
        attempt.stage.restart();
        if (!saved) {
            failExit(request);
            return;
        }
        // Save the book before reporting an unrelated preference failure.
        if (writes.preferences.hasFailedApplied()) {
            failExit(request, {}, SaveErrorOptions::Cause::Settings);
            return;
        }
        attempt.checkpointSaved = true;
        if (local || attempt.progress == ExitProgress::LocalOnly) {
            flushExit(request);
            return;
        }
        diagnostic("exit-native-queued");
        session->nativePosition([guard, request](const QString &location, const QString &error) {
            if (guard)
                guard->finishExitNative(request, location, error);
        });
    });
}

void BookLifecycleController::finishExitNative(quint64 request, const QString &location,
                                               const QString &error)
{
    if (!currentExitSave(request))
        return;
    if (host.nickelSyncing && !book->deviceTransition() && host.nickelSyncing()) {
        pauseExit(Phase::Pending);
        waitForSync();
        return;
    }
    attempt.timing.add("native", attempt.stage);
    attempt.stage.restart();
    const QPointer<BookLifecycleController> guard(this);
    // As Nickel's reader does, the progress transaction ends the host's
    // reading session and saves its time. finishReading() then saves only
    // what that write did not carry, before the reader closes.
    const auto result = [&] {
        mainthread::AllowBlocking allow("final native progress before storage handoff");
        return book->writeNative(location, error, callbacks.statsUseWholeVolume());
    }();
    attempt.timing.add("native", attempt.stage);
    attempt.stage.restart();
    // This result means no progress write began. After a book opens, Nickel's
    // idle-priority event thread writes the session's start events and can
    // hold the database for seconds while the device is busy. Retry only that
    // failure, within the sleep budget, before asking the reader, and keep the
    // GUI thread free between attempts.
    if (result.status() == NativeSaveResult::Status::BusyBeforeWrite) {
        if (!attempt.busySince.isValid())
            attempt.busySince.start();
        if (attempt.busySince.elapsed() < 2500) {
            qt::later(100, this, [this, request, location, error] {
                finishExitNative(request, location, error);
            });
            return;
        }
    }
    if (result.status() == NativeSaveResult::Status::Conflict) {
        pauseExit(Phase::Pending);
        view.showProgressChoice();
        return;
    }
    if (result.failed()) {
        failExit(request, result.message());
        return;
    }
    // Without a progress write, this ends the session in a short transaction.
    mainthread::AllowBlocking allow("final native progress before storage handoff");
    book->finishReading([this, guard, request](NativeActivityResult activityResult) {
        if (!guard || !currentExitSave(request))
            return;
        attempt.timing.add("session", attempt.stage);
        attempt.stage.restart();
        if (!activityCompleted(activityResult)) {
            failExit(request);
            return;
        }
        book->markRecent();
        // Keep the verified native baseline with the final local checkpoint.
        book->checkpointForClose([this, guard, request](bool saved) {
            if (!guard || !currentExitSave(request))
                return;
            attempt.timing.add("checkpoint", attempt.stage);
            if (!saved) {
                failExit(request);
                return;
            }
            flushExit(request);
        });
    });
}

void BookLifecycleController::flushExit(quint64 request)
{
    // The verified exit checkpoint is already durable.
    localSaveDue = false;
    postReport(book->checkpointState());
    const QPointer<BookLifecycleController> guard(this);
    progressSync.flushForClose([guard, request] {
        if (guard)
            guard->finishExitSaved(request);
    });
}

void BookLifecycleController::finishExitSaved(quint64 request)
{
    if (!currentExitSave(request))
        return;
    if (localStorageSavePending()
        || (attempt.progress != ExitProgress::LocalOnly && book->readingSavePending())) {
        saveWait.after([this, request] { finishExitSaved(request); });
        return;
    }
    commitExit();
}

void BookLifecycleController::commitExit()
{
    closeOwner = CloseOwner::Window;
    window.close();
}

void BookLifecycleController::transitionSaveError(std::function<void()> retry,
                                                  std::function<void()> discard,
                                                  SaveErrorOptions::Cause cause)
{
    auto answer = [this, request = closeRequest, cause, retry = std::move(retry),
                   discard = std::move(discard)](SaveError::Answer choice) {
        if (request != closeRequest)
            return;
        if (choice == SaveError::Answer::Retry) {
            attempt.retriedProgress = cause == SaveErrorOptions::Cause::Failed;
            retry();
        } else if (choice == SaveError::Answer::Quit) {
            closeWithoutSaving = true;
            discard();
        }
    };
    if (attempt.retriedProgress && cause == SaveErrorOptions::Cause::Failed)
        cause = SaveErrorOptions::Cause::RetryFailed;
    view.showSaveError({ {}, { cause, SaveErrorOptions::Quit::Discard }, std::move(answer) });
}

void BookLifecycleController::failExit(quint64 request, const QString &error,
                                       SaveErrorOptions::Cause cause)
{
    if (request != closeRequest || !exitPending() || attempt.phase == Phase::Failed || closing()
        || window.asleep())
        return;
    clearSyncWait();
    pauseExit(Phase::Failed);
    // Only the host's records may be skipped after a timeout.
    SaveErrorOptions options{ cause };
    if (attempt.progress != ExitProgress::LocalOnly) {
        if (cause == SaveErrorOptions::Cause::TimedOut && attempt.checkpointSaved
            && !localStorageSavePending())
            options.quit = SaveErrorOptions::Quit::CloseNow;
        else if (cause != SaveErrorOptions::Cause::TimedOut && attempt.retried) {
            options.quit = SaveErrorOptions::Quit::Discard;
            if (attempt.retriedProgress && cause == SaveErrorOptions::Cause::Failed)
                options.cause = SaveErrorOptions::Cause::RetryFailed;
        }
    }
    auto answer = [this, request = closeRequest, cause](SaveError::Answer choice) {
        if (request != closeRequest || attempt.phase != Phase::Failed || closing())
            return;
        switch (choice) {
        case SaveError::Answer::Retry:
            attempt.phase = Phase::Pending;
            attempt.retried = true;
            attempt.retriedProgress = cause == SaveErrorOptions::Cause::Failed;
            book->retryFailedReadingSave();
            writes.bookmarks.retryFailedSave();
            writes.highlights.retryFailedSave();
            finishExit();
            break;
        case SaveError::Answer::KeepReading:
            cancelExit();
            break;
        case SaveError::Answer::Quit:
            closeWithoutSaving = true;
            commitExit();
            break;
        }
    };
    view.showSaveError({ error, options, std::move(answer) });
}

bool BookLifecycleController::pendingStorageSave() const
{
    return localStorageSavePending() || book->readingSavePending();
}

bool BookLifecycleController::localStorageSavePending() const
{
    return (writes.exporter && writes.exporter->writing())
            || writes.preferences.appliedWritesPending() || book->savesPending()
            || writes.bookmarks.saving() || writes.highlights.saving() || writes.annotation.saving()
            || (reportWriter && !reportWriter->idle());
}

void BookLifecycleController::finishStorageSave(std::function<void(bool)> finished,
                                                bool nativeAllowed)
{
    session->pauseHybridTurnPreparation(true);
    disposal = { std::move(finished), nativeAllowed, false };
    callbacks.closeImage();
    if (!closeWithoutSaving)
        writes.annotation.saveOpenNote();
    beginTransition();
    commitTransition();
    if (!closeWithoutSaving)
        writes.preferences.drainDraft();
    if (nativeAllowed)
        book->stopReading(true);
    else {
        const QPointer<BookLifecycleController> guard(this);
        book->releaseNative(false);
        if (!guard)
            return;
    }
    finishStorageData({});
}

void BookLifecycleController::revokeNativeReading()
{
    session->pauseHybridTurnPreparation(true);
    beginTransition();
    commitTransition();
    book->releaseNative(false);
}

bool BookLifecycleController::openingSaveParked() const
{
    return openingSaveState == OpeningSaveState::Sleeping && disposal.parked
            && !pendingStorageSave();
}

void BookLifecycleController::setOpeningSaveState(OpeningSaveState next)
{
    const auto previous = std::exchange(openingSaveState, next);
    const bool dismissError = disposal.parked
            && (next == OpeningSaveState::Sleeping || next == OpeningSaveState::LowBatteryShutdown)
            && view.dismissSaveError();
    if (dismissError)
        window.setEnabled(false);
    // Retry dismisses the notice before its write finishes. The disabled
    // reader can still be visible when Nickel begins the next sleep.
    if (next == OpeningSaveState::Sleeping || dismissError)
        callbacks.hideReaderWindow();
    if (previous == next || !disposal.parked)
        return;
    if (previous == OpeningSaveState::Sleeping
        && (next == OpeningSaveState::Awake || next == OpeningSaveState::Required))
        resumeDisposalSave(saveAttempts - 1);
    else
        handleDisposalFailure();
}

void BookLifecycleController::resumeDisposalSave(int failures)
{
    if (!std::exchange(disposal.parked, false))
        return;
    if (!closeWithoutSaving)
        book->retryFailedReadingSave();
    finishStorageData({ failures });
}

void BookLifecycleController::handleDisposalFailure()
{
    if (allowFailedTransition || openingSaveState == OpeningSaveState::LowBatteryShutdown) {
        closeWithoutSaving = true;
        resumeDisposalSave(0);
    } else if (openingSaveState != OpeningSaveState::Sleeping) {
        // The notice records an explicit Quit before invoking this continuation.
        const auto resume = [this] { resumeDisposalSave(0); };
        transitionSaveError(resume, resume);
    }
}

void BookLifecycleController::completeDisposal(bool saved)
{
    auto completed = std::exchange(disposal, {});
    completed.release(saved);
}

void BookLifecycleController::finishStorageData(SaveAttempt save)
{
    if (!disposal.release)
        return;
    if (pendingStorageSave()) {
        saveWait.after([this, save] { finishStorageData(save); });
        return;
    }
    if (closeWithoutSaving) {
        completeDisposal(false);
        return;
    }
    writes.preferences.abandonFailedDraft();
    if (writes.preferences.draftLost())
        failedTransitionSave = true;
    const auto step =
            prepareCheckpoint(save, [this](SaveAttempt next) { finishStorageData(next); });
    if (step == SaveStep::SavingPosition)
        return;
    if (step == SaveStep::RetryingAnnotations) {
        qt::later(100, this, [this, save] { finishStorageData(save); });
        return;
    }
    if (step == SaveStep::Failed) {
        failedTransitionSave = true;
        kobalt::diagnostic("disposal-save-failed", { { "attempts", save.failures } },
                           kobalt::DiagnosticSeverity::Error);
        disposal.parked = true;
        handleDisposalFailure();
        return;
    }
    const auto retry = [this, save] {
        qt::later(100, this, [this, save] { finishStorageData({ save.failures + 1 }); });
    };
    const QPointer<BookLifecycleController> guard(this);
    book->checkpointForClose([this, guard, retry](bool saved) {
        if (!guard || !disposal.release)
            return;
        if (!saved) {
            retry();
            return;
        }
        if (!disposal.nativeAllowed) {
            completeDisposal(!writes.preferences.draftLost());
            return;
        }
        book->finishReading([guard, retry](NativeActivityResult activityResult) {
            if (!guard || !guard->disposal.release)
                return;
            if (activityCompleted(activityResult))
                guard->completeDisposal(!guard->writes.preferences.draftLost());
            else
                retry();
        });
    });
}

void BookLifecycleController::updateBattery(const BatteryStatus &battery)
{
    lowBattery = !battery.charging && !battery.fullyCharged && battery.percent >= 0
            && battery.percent <= 5;
}

// Activity triggers a due batch while the device is already awake. No save
// timer wakes it. A failed batch retains its data through the cooldown.
void BookLifecycleController::saveSoon()
{
    localSaveDue = true;
    if (!closing() && !savingExit() && !window.asleep() && !session->busy()
        && book->activitySaveDue(lowBattery ? 60000 : 300000))
        runIdleSave(false);
}

void BookLifecycleController::runIdleSave(bool beforeStandby)
{
    standbyFlushQueued = false;
    if (!localSaveDue || closing() || savingExit() || window.asleep() || session->busy()
        || book->savesPending())
        return;
    localSaveDue = false;
    book->saveReadingActivity(lowBattery || beforeStandby);
}

const char *BookLifecycleController::prepareForStandby()
{
    // Refuse only reader standby. Sleep, USB export and closing must still
    // drain their saves and let the host suspend or release the reader.
    if (host.lifecycle.readerStandbySupported
        && preferences.value(appearance::disableReaderStandbyKey).toBool(false)
        && window.isVisible() && !window.asleep() && !closing() && !savingExit()
        && !host.lifecycle.suspended())
        return "reader-standby-disabled";
    // Standby pauses Qt timers, including the check that resumes a waiting exit.
    if (attempt.progress == ExitProgress::WaitingForSync && exitPending() && !window.asleep())
        return "exit-sync";
    if (!window.asleep() && progressSync.completingNotice())
        return "sync-notice";
    // The preference writer can be idle while its GUI callback still
    // needs to submit the next edit.
    if (writes.preferences.appliedWritesPending() || (writes.exporter && writes.exporter->writing())
        || book->savesPending() || book->readingSavePending() || writes.bookmarks.saving()
        || writes.highlights.saving() || kobalt::storage::profileCheckpointPending())
        return "reader-save";
    if (lowBattery && localSaveDue && !book->activitySaveCoolingDown() && !closing()
        && !savingExit() && !window.asleep()) {
        // Never write from inside Nickel's suspend decision. Queue the save and
        // let Nickel ask again; a busy engine already keeps the device awake.
        if (!std::exchange(standbyFlushQueued, true))
            kobalt::qt::later(0, this, [this] { runIdleSave(true); });
        return "low-battery-save";
    }
    // An accepted annotation can finish its engine queries and queue its write
    // after sleepReader's checkpoint. Sync that late write before sleeping too.
    if ((lowBattery || window.asleep()) && kobalt::storage::profileCheckpointDue()) {
        kobalt::storage::requestProfileCheckpoint();
        return "profile-checkpoint";
    }
    // Every profile and settings write runs on the shared writer thread, so
    // its queue covers writers without a check above, such as saved words.
    // This comes last, so a due checkpoint is queued behind those writes.
    return kobalt::storage::writerBusy() ? "profile-writer" : nullptr;
}
} // namespace kobalt::reader
