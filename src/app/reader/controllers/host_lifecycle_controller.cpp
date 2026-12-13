#include "host_lifecycle_controller.h"
#include "app/reader/dictionaries/dictionary_word_controller.h"
#include "kosync_controller.h"
#include "app/reader/settings/preferences_store.h"
#include "platform/api/display_refresh.h"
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
#include <QPushButton>
#include <QTimer>
#include <utility>

namespace kobalt::reader {
using kobalt::platform::textRefresh;

HostLifecycleController::HostLifecycleController(QWidget &window, WindowPresentation &presentation,
                                                 ReadingBook &book, KosyncController &progressSync,
                                                 WindowState state, Writes writes, Host host,
                                                 Callbacks callbacks)
    : QObject(&window),
      window(window),
      presentation(presentation),
      book(&book),
      session(book.session()),
      progressSync(progressSync),
      state(state),
      writes(writes),
      host(host),
      callbacks(std::move(callbacks))
{
}

void HostLifecycleController::checkpoint()
{
    // The host asks before sleep, USB or leaving the app, and needs the
    // position on storage when this returns. Android and desktop also ask
    // once a book opens, a known exception while the first page is shown.
    mainthread::AllowBlocking allow("host checkpoint");
    if (state.exitPending || state.exportRunning || state.closing) {
        book->stopReading(true);
        return;
    }
    // Hosts can checkpoint before our application-state callback. Freeze the
    // clock before any save can block, so background I/O is not reading time.
    if (host.lifecycle.suspended()) {
        book->sleepReading(state.preferences);
        // A sleep that only checkpoints, such as while Nickel's browser covers
        // the hidden reader, must still end the host's reading session, so the
        // sleep is not counted as reading time. After a full sleep save this
        // finds nothing left to end.
        book->drainReadingSave([](NativeActivityResult) { });
    }
    const bool saved = callbacks.checkpointSnapshot();
    if (saved && host.deferKosync && host.lifecycle.suspended())
        progressSync.deferOnPause(host.deferKosync);
}

void HostLifecycleController::publishClosedBook()
{
    if (!host.lifecycle.bookClosed || closeWithoutSaving
        || state.exitProgress == ExitProgress::LocalOnly)
        return;
    auto publish = std::exchange(host.lifecycle.bookClosed, {});
    QString error;
    const auto location = session->savedNativePosition(&error);
    publish(session->bookPage(), session->bookPages(), book->finishedHere(),
            error.isEmpty() ? location : QString());
}

void HostLifecycleController::prepareShutdown(std::function<void()> finished, bool allowFailedSave)
{
    allowFailedTransition = allowFailedSave;
    if (closeWithoutSaving) {
        // Hosts also call this while retiring an accepted reader close. The
        // explicit quit waives failed saves, but already queued work must drain.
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
    if (!host.lifecycle.bookClosed) {
        prepareTransition(std::move(finished), false);
        return;
    }
    prepareTransition(
            [this, finished = std::move(finished)] {
                publishClosedBook();
                finished();
            },
            false);
}

void HostLifecycleController::prepareUsb(std::function<void()> finished, bool save)
{
    // A bounded save never asks the reader to Retry.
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
    prepareTransition([release] { release(false); }, false);
}

void HostLifecycleController::releaseForUsb(std::function<void()> finished)
{
    // End the remaining steps of a save that ran out of time. Its running
    // writes still finish before the files are released.
    ++closeRequest;
    releasingForUsb = closeWithoutSaving = true;
    retryDisposal = {};
    dismissSaveError();
    book->releaseNative(false);
    releaseUsbWrites(std::move(finished));
}

void HostLifecycleController::prepareTransition(std::function<void()> finished, bool usb)
{
    session->pauseHybridTurnPreparation(true);
    if (usb) {
        releasingForUsb = closeWithoutSaving = true;
        retryDisposal = {};
    } else {
        writes.preferences.drainDraft();
        book->retryFailedReadingSave();
    }
    callbacks.closeImage();
    callbacks.clearExitSyncWait();
    const auto request = ++closeRequest;
    failedTransitionSave = false;
    dismissSaveError();
    callbacks.cancelPreviews();
    session->cancelPendingTurn();
    if (usb)
        book->releaseNative(false);
    else
        book->stopReading(true);
    state.hidden = true;
    state.exitPending = state.exportRunning = false;
    state.closing = true;
    progressSync.cancel();
    progressSync.dismissEditors();
    callbacks.stopTimers();
    window.setEnabled(false);
    if (usb) {
        releaseUsbWrites(std::move(finished));
        return;
    }
    auto completed = std::make_shared<bool>(false);
    const QPointer<HostLifecycleController> guard(this);
    auto complete = [this, guard, request, finished](const QString &location, const QString &error,
                                                     bool mapped) {
        if (!guard || request != closeRequest)
            return;
        saveTransition(request, location, error, mapped, finished);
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

void HostLifecycleController::releaseUsbWrites(std::function<void()> finished)
{
    // A queued write owns no storage yet. Give up those writes and release Nickel
    // once active writes and any open export destination have closed.
    bool idle = book->discardQueuedWrites();
    idle &= writes.bookmarks.discardQueuedWrites();
    idle &= writes.highlights.discardQueuedWrites();
    idle &= writes.preferences.discardQueued();
    idle &= writes.words.discardQueuedWrites();
    if (writes.report)
        idle &= writes.report->discardQueued();
    if (idle && (!writes.exporter || !writes.exporter->writing())) {
        finished();
        return;
    }
    saveWait.after([this, finished] { releaseUsbWrites(finished); });
}

void HostLifecycleController::saveTransition(quint64 request, const QString &location,
                                             const QString &error, bool mapped,
                                             std::function<void()> finished, int failures)
{
    if (request != closeRequest)
        return;
    const QPointer<HostLifecycleController> guard(this);
    const auto again = [this, request, location, error, mapped, finished](int failures) {
        auto *timer = new QTimer(&window);
        timer->setObjectName("transitionSaveRetry");
        timer->setSingleShot(true);
        timer->setTimerType(Qt::PreciseTimer);
        connect(timer, &QTimer::timeout, this,
                [this, timer, request, location, error, mapped, finished, failures] {
                    timer->deleteLater();
                    saveTransition(request, location, error, mapped, finished, failures);
                });
        timer->start(100);
    };
    // Waiting for an active operation does not spend or renew its retry budget.
    if (pendingStorageSave()) {
        saveWait.after([this, request, location, error, mapped, finished, failures] {
            saveTransition(request, location, error, mapped, finished, failures);
        });
        return;
    }
    if (writes.preferences.hasFailedDraft()) {
        failedTransitionSave = true;
        if (!allowFailedTransition && !closeWithoutSaving) {
            transitionSaveError(
                    [this, again] {
                        writes.preferences.retryFailedDraft();
                        again(0);
                    },
                    [this, finished] {
                        writes.preferences.abandonFailedDraft();
                        finished();
                    },
                    SaveErrorView::Cause::Settings);
            return;
        }
        // A failed Settings edit must not skip the book and native checkpoints.
        writes.preferences.abandonFailedDraft();
    }
    if (failures >= 3) {
        failedTransitionSave = true;
        kobalt::diagnostic("shutdown-save-failed", { { "attempts", failures } },
                           kobalt::DiagnosticSeverity::Error);
        if (allowFailedTransition || closeWithoutSaving) {
            closeWithoutSaving = true;
            finished();
        } else
            transitionSaveError(
                    [this, again] {
                        book->retryFailedReadingSave();
                        again(0);
                    },
                    finished);
        return;
    }
    const auto retry = [again, failures] { again(failures + 1); };
    if (writes.bookmarks.hasFailedSave() || writes.highlights.hasFailedSave()) {
        writes.bookmarks.retryFailedSave();
        writes.highlights.retryFailedSave();
        retry();
        return;
    }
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

void HostLifecycleController::requestExit()
{
    kobalt::diagnostic("exit-requested");
    if (!state.closingTimes.started.isValid())
        state.closingTimes.started.start();
    state.exitPending = true;
    session->pauseHybridTurnPreparation(true);
    QElapsedTimer stopping;
    stopping.start();
    book->stopReading(true);
    state.closingTimes.add("session", stopping);
    diagnostic("exit-session-stopped", { { "elapsed_ms", double(stopping.elapsed()) } });
}

void HostLifecycleController::handoff()
{
    QElapsedTimer step;
    step.start();
    publishClosedBook();
    book->releaseNative(!closeWithoutSaving && state.exitProgress != ExitProgress::LocalOnly);
    state.closingTimes.add("session", step);
}

void HostLifecycleController::finishWrites()
{
    if (!releasingForUsb)
        progressSync.persistSyncTime();
    if (closeWithoutSaving)
        book->discardPendingSaves();
    // The word store finishes its queued words, so a lookup just before closing is kept.
    writes.words.closeStore();
}

static constexpr int closeTimeoutMs = 7000;

void HostLifecycleController::checkpointForFinish(std::function<void(bool)> done)
{
    // The question may stay open indefinitely. Sync the passage first, but
    // leave the reading status and native write for the reader's answer.
    const auto request = ++closeRequest;
    finishRequest = request;
    closeCheckpointSaved = false;
    window.setEnabled(false);
    diagnostic("finish-checkpoint-start",
               { { "exit", state.exitPending },
                 { "book_page", session->bookPage() + 1 },
                 { "book_pages", session->bookPages() },
                 { "estimated", session->bookPagesEstimated() } });
    const QPointer<HostLifecycleController> guard(this);
    const auto complete = [this, guard, request, done](bool saved, bool timedOut) {
        if (!guard || request != closeRequest || !savingForFinish())
            return;
        finishRequest = 0;
        diagnostic("finish-checkpoint-end", { { "saved", saved }, { "timed_out", timedOut } },
                   saved ? DiagnosticSeverity::Activity : DiagnosticSeverity::Warning);
        if (!saved && state.exitPending) {
            failExit(request, {},
                     timedOut ? SaveErrorView::Cause::TimedOut : SaveErrorView::Cause::Failed);
            return;
        }
        window.setEnabled(true);
        done(saved);
    };
    qt::later(closeTimeoutMs, this, [complete] { complete(false, true); });
    book->checkpointForClose([complete](bool saved) { complete(saved, false); });
}

void HostLifecycleController::saveAndClose()
{
    book->stopReading(true);
    window.setEnabled(false);
    closeStage.start();
    closeCheckpointSaved = false;
    closeBusySince.invalidate();
    const auto request = ++closeRequest;
    // Invalidate this close attempt on timeout. A native write that has already
    // started still owns its completion and may have committed the reading time.
    qt::later(closeTimeoutMs, this, [this, request] {
        if (request != closeRequest || !state.exportRunning || state.closing || state.hidden)
            return;
        diagnostic("exit-save-timeout",
                   { { "request", double(request) },
                     { "native_time_pending", book->readingSavePending() },
                     { "local_save_pending", book->savesPending() } },
                   DiagnosticSeverity::Warning);
        failExit(request, {}, SaveErrorView::Cause::TimedOut);
    });
    saveExit(request);
}

void HostLifecycleController::saveExit(quint64 request)
{
    if (request != closeRequest || !state.exportRunning || state.hidden)
        return;
    // Writer completion and GUI acknowledgement are different barriers. Wait
    // for both before allowing destruction or reporting a failed annotation.
    if (writes.preferences.appliedWritesPending() || writes.annotationSaving
        || writes.bookmarks.saving() || writes.highlights.saving() || book->savesPending()
        || (writes.exporter && writes.exporter->writing())) {
        saveWait.after([this, request] { saveExit(request); });
        return;
    }
    if (writes.bookmarks.hasFailedSave() || writes.highlights.hasFailedSave()) {
        failExit(request, strings::get("annotations.change_not_saved"));
        return;
    }
    diagnostic("exit-checkpoint-start", { { "pending_wait_ms", double(closeStage.elapsed()) } });
    QElapsedTimer checkpointTimer;
    checkpointTimer.start();
    const QPointer<HostLifecycleController> guard(this);
    book->checkpointForClose([this, guard, request, checkpointTimer](bool saved) {
        if (!guard || request != closeRequest || !state.exportRunning || state.hidden)
            return;
        diagnostic("exit-checkpoint-end",
                   { { "elapsed_ms", double(checkpointTimer.elapsed()) }, { "saved", saved } });
        state.closingTimes.add("checkpoint", closeStage);
        closeStage.restart();
        if (!saved) {
            failExit(request);
            return;
        }
        closeCheckpointSaved = true;
        if (state.exitProgress == ExitProgress::LocalOnly) {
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

void HostLifecycleController::finishExitNative(quint64 request, const QString &location,
                                               const QString &error)
{
    if (request != closeRequest || !state.exportRunning || state.hidden)
        return;
    if (host.nickelSyncing && !book->deviceTransition() && host.nickelSyncing()) {
        ++closeRequest;
        state.exportRunning = false;
        window.setEnabled(true);
        callbacks.showExitSyncWait();
        return;
    }
    state.closingTimes.add("native", closeStage);
    closeStage.restart();
    const QPointer<HostLifecycleController> guard(this);
    // As Nickel's reader does, the progress transaction ends the host's
    // reading session and saves its time. finishReading() then saves only
    // what that write did not carry, before the reader closes.
    const auto result = [&] {
        mainthread::AllowBlocking allow("final native progress before storage handoff");
        return book->writeNative(location, error, callbacks.statsUseWholeVolume());
    }();
    state.closingTimes.add("native", closeStage);
    closeStage.restart();
    // This result means no progress write began. After a book opens, Nickel's
    // idle-priority event thread writes the session's start events and can
    // hold the database for seconds while the device is busy. Retry only that
    // failure, within the sleep budget, before asking the reader, and keep the
    // GUI thread free between attempts.
    if (result.status() == NativeSaveResult::Status::BusyBeforeWrite) {
        if (!closeBusySince.isValid())
            closeBusySince.start();
        if (closeBusySince.elapsed() < 2500) {
            qt::later(100, this, [this, request, location, error] {
                finishExitNative(request, location, error);
            });
            return;
        }
    }
    if (result.status() == NativeSaveResult::Status::Conflict) {
        state.exportRunning = false;
        ++closeRequest;
        window.setEnabled(true);
        callbacks.showProgressChoice();
        return;
    }
    if (result.failed()) {
        failExit(request, result.message());
        return;
    }
    // Without a progress write, this ends the session in a short transaction.
    mainthread::AllowBlocking allow("final native progress before storage handoff");
    book->finishReading([this, guard, request](NativeActivityResult activityResult) {
        if (!guard || request != closeRequest || !state.exportRunning || state.hidden)
            return;
        state.closingTimes.add("session", closeStage);
        closeStage.restart();
        if (!activityCompleted(activityResult)) {
            failExit(request);
            return;
        }
        book->markRecent();
        // Keep the verified native baseline with the final local checkpoint.
        book->checkpointForClose([this, guard, request](bool saved) {
            if (!guard || request != closeRequest || !state.exportRunning || state.hidden)
                return;
            state.closingTimes.add("checkpoint", closeStage);
            if (!saved) {
                failExit(request);
                return;
            }
            flushExit(request);
        });
    });
}

void HostLifecycleController::flushExit(quint64 request)
{
    callbacks.saveExitSnapshot();
    const QPointer<HostLifecycleController> guard(this);
    progressSync.flushForClose([guard, request] {
        if (guard)
            guard->finishExitSaved(request);
    });
}

void HostLifecycleController::finishExitSaved(quint64 request)
{
    if (request != closeRequest || !state.exportRunning || state.hidden)
        return;
    if (localStorageSavePending()
        || (state.exitProgress != ExitProgress::LocalOnly && book->readingSavePending())) {
        saveWait.after([this, request] { finishExitSaved(request); });
        return;
    }
    state.closing = true;
    window.close();
}

void HostLifecycleController::transitionSaveError(std::function<void()> retry,
                                                  std::function<void()> discard,
                                                  SaveErrorView::Cause cause)
{
    if (state.closeSaveError)
        return;
    window.setEnabled(true);
    auto *notice = new SaveErrorView(&window, {}, true, cause);
    state.closeSaveError = notice;
    notice->secondaryButton()->hide();
    notice->setGeometry(window.rect());
    const auto request = closeRequest;
    const auto dismiss = [this, notice] {
        notice->hide();
        notice->deleteLater();
        state.closeSaveError.clear();
        window.setEnabled(false);
    };
    connect(notice->primaryButton(), &QPushButton::clicked, this,
            [this, notice, request, dismiss, retry] {
                if (request != closeRequest || state.closeSaveError != notice)
                    return;
                dismiss();
                retry();
            });
    connect(notice->quitButton(), &QPushButton::clicked, this,
            [this, notice, request, dismiss, discard] {
                if (request != closeRequest || state.closeSaveError != notice)
                    return;
                closeWithoutSaving = true;
                dismiss();
                discard();
            });
    presentation.showReader(&window, false);
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
    for (auto *widget : notice->findChildren<QWidget *>())
        textRefresh(widget);
}

void HostLifecycleController::failExit(quint64 request, const QString &error,
                                       SaveErrorView::Cause cause)
{
    if (request != closeRequest || state.hidden)
        return;
    callbacks.clearExitSyncWait();
    ++closeRequest;
    state.exportRunning = false;
    window.setEnabled(true);
    if (state.closeSaveError)
        return;
    // The reader can close once Kobalt has saved the place in the book.
    const bool savedLocally = state.exitProgress != ExitProgress::LocalOnly
            && cause == SaveErrorView::Cause::TimedOut && closeCheckpointSaved
            && !localStorageSavePending();
    const auto nativeBrand = book->hasNativeProgress() ? host.brand : ReaderBrand::Other;
    auto *notice =
            new SaveErrorView(&window, error,
                              state.exitProgress != ExitProgress::LocalOnly && closeSaveRetried
                                      && cause == SaveErrorView::Cause::Failed,
                              cause, savedLocally, nativeBrand);
    state.closeSaveError = notice;
    notice->setObjectName("closeSaveError");
    notice->setGeometry(window.rect());
    const auto dismiss = [this, notice] {
        notice->hide();
        notice->deleteLater();
        state.closeSaveError.clear();
    };
    connect(notice->primaryButton(), &QPushButton::clicked, this, [this, dismiss] {
        dismiss();
        closeSaveRetried = true;
        book->retryFailedReadingSave();
        writes.bookmarks.retryFailedSave();
        writes.highlights.retryFailedSave();
        callbacks.retryExit();
    });
    connect(notice->secondaryButton(), &QPushButton::clicked, this, [this, dismiss] {
        dismiss();
        callbacks.cancelExit();
    });
    if (notice->quitButton())
        connect(notice->quitButton(), &QPushButton::clicked, this, [this, dismiss] {
            dismiss();
            ++closeRequest;
            state.exportRunning = false;
            closeWithoutSaving = true;
            state.closing = true;
            window.close();
        });
    notice->dismissed = [guard = QPointer<HostLifecycleController>(this), dismiss] {
        if (!guard)
            return;
        dismiss();
        guard->callbacks.cancelExit();
    };
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
    for (auto *widget : notice->findChildren<QWidget *>())
        textRefresh(widget);
    callbacks.showReloadStep();
}

void HostLifecycleController::dismissSaveError()
{
    if (!state.closeSaveError)
        return;
    state.closeSaveError->hide();
    state.closeSaveError->deleteLater();
    state.closeSaveError.clear();
}

void HostLifecycleController::clearExitError()
{
    dismissSaveError();
    closeSaveRetried = false;
}

bool HostLifecycleController::pendingStorageSave() const
{
    return localStorageSavePending() || book->readingSavePending();
}

bool HostLifecycleController::localStorageSavePending() const
{
    return (writes.exporter && writes.exporter->writing())
            || writes.preferences.appliedWritesPending() || book->savesPending()
            || writes.bookmarks.saving() || writes.highlights.saving() || writes.annotationSaving
            || (writes.report && !writes.report->idle());
}

void HostLifecycleController::finishStorageSave(std::function<void(bool)> finished,
                                                bool nativeAllowed)
{
    session->pauseHybridTurnPreparation(true);
    callbacks.closeImage();
    ++closeRequest;
    state.exitPending = state.exportRunning = false;
    state.closing = state.hidden = true;
    if (!closeWithoutSaving)
        writes.preferences.drainDraft();
    if (nativeAllowed)
        book->stopReading(true);
    else {
        const QPointer<HostLifecycleController> guard(this);
        book->releaseNative(false);
        if (!guard)
            return;
    }
    finishStorageData(std::move(finished), nativeAllowed);
}

void HostLifecycleController::revokeNativeReading()
{
    session->pauseHybridTurnPreparation(true);
    ++closeRequest;
    state.exitPending = state.exportRunning = false;
    state.closing = state.hidden = true;
    book->releaseNative(false);
}

static constexpr int disposalSaveAttempts = 3;

bool HostLifecycleController::openingSaveParked() const
{
    return openingSaveState == OpeningSaveState::Sleeping && retryDisposal && !pendingStorageSave();
}

void HostLifecycleController::setOpeningSaveState(OpeningSaveState next)
{
    const auto previous = std::exchange(openingSaveState, next);
    const bool dismissError = retryDisposal && state.closeSaveError
            && (next == OpeningSaveState::Sleeping || next == OpeningSaveState::LowBatteryShutdown);
    if (dismissError) {
        dismissSaveError();
        window.setEnabled(false);
    }
    // Retry dismisses the notice before its write finishes. The disabled
    // reader can still be visible when Nickel begins the next sleep.
    if (next == OpeningSaveState::Sleeping || dismissError)
        presentation.hideReader(&window);
    if (previous == next || !retryDisposal)
        return;
    if (previous == OpeningSaveState::Sleeping
        && (next == OpeningSaveState::Awake || next == OpeningSaveState::Required))
        resumeDisposalSave(disposalSaveAttempts - 1);
    else
        handleDisposalFailure();
}

void HostLifecycleController::resumeDisposalSave(int failures)
{
    auto retry = std::exchange(retryDisposal, {});
    if (retry)
        retry(failures);
}

void HostLifecycleController::handleDisposalFailure()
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

void HostLifecycleController::finishStorageData(std::function<void(bool)> finished,
                                                bool nativeAllowed, int failures,
                                                bool retriedAnnotations)
{
    if (releasingForUsb)
        return;
    if (pendingStorageSave()) {
        saveWait.after([this, finished, nativeAllowed, failures, retriedAnnotations] {
            finishStorageData(finished, nativeAllowed, failures, retriedAnnotations);
        });
        return;
    }
    if (closeWithoutSaving) {
        finished(false);
        return;
    }
    writes.preferences.abandonFailedDraft();
    if (writes.preferences.draftLost())
        failedTransitionSave = true;
    const bool annotationsFailed =
            writes.bookmarks.hasFailedSave() || writes.highlights.hasFailedSave();
    if (retriedAnnotations && annotationsFailed)
        ++failures;
    if (failures >= disposalSaveAttempts) {
        failedTransitionSave = true;
        kobalt::diagnostic("disposal-save-failed", { { "attempts", failures } },
                           kobalt::DiagnosticSeverity::Error);
        retryDisposal = [this, finished, nativeAllowed](int failures) {
            if (!closeWithoutSaving)
                book->retryFailedReadingSave();
            finishStorageData(finished, nativeAllowed, failures);
        };
        handleDisposalFailure();
        return;
    }
    const auto retry = [this, finished, nativeAllowed, failures] {
        kobalt::qt::later(100, this, [this, finished, nativeAllowed, failures] {
            finishStorageData(finished, nativeAllowed, failures + 1);
        });
    };
    if (annotationsFailed) {
        writes.bookmarks.retryFailedSave();
        writes.highlights.retryFailedSave();
        // A repaired annotation still needs the checkpoint and native finish
        // from this attempt, including the single retry after wake.
        qt::later(100, this, [this, finished, nativeAllowed, failures] {
            finishStorageData(finished, nativeAllowed, failures, true);
        });
        return;
    }
    const QPointer<HostLifecycleController> guard(this);
    book->checkpointForClose([this, guard, finished, nativeAllowed, retry](bool saved) {
        if (!guard || guard->releasingForUsb)
            return;
        if (!saved) {
            retry();
            return;
        }
        if (!nativeAllowed) {
            finished(!guard->writes.preferences.draftLost());
            return;
        }
        book->finishReading([guard, finished, retry](NativeActivityResult activityResult) {
            if (!guard || guard->releasingForUsb)
                return;
            if (activityCompleted(activityResult))
                finished(!guard->writes.preferences.draftLost());
            else
                retry();
        });
    });
}

// Activity triggers a due batch while the device is already awake. No save
// timer wakes it. A failed batch retains its data through the cooldown.
void HostLifecycleController::saveSoon()
{
    localSaveDue = true;
    if (!state.closing && !state.exportRunning && !state.hidden && !session->busy()
        && book->activitySaveDue(state.lowBattery ? 60000 : 300000))
        runIdleSave(false);
}

void HostLifecycleController::runIdleSave(bool beforeStandby)
{
    standbyFlushQueued = false;
    if (!localSaveDue || state.closing || state.exportRunning || state.hidden || session->busy()
        || book->savesPending())
        return;
    localSaveDue = false;
    book->saveReadingActivity(state.lowBattery || beforeStandby);
}

const char *HostLifecycleController::prepareForStandby()
{
    // Refuse only reader standby. Sleep, USB export and closing must still
    // drain their saves and let the host suspend or release the reader.
    if (host.lifecycle.readerStandbySupported
        && state.preferences.value(appearance::disableReaderStandbyKey).toBool(false)
        && window.isVisible() && !state.hidden && !state.closing && !state.exportRunning
        && !host.lifecycle.suspended())
        return "reader-standby-disabled";
    // Standby pauses Qt timers, including the check that resumes a waiting exit.
    if (state.exitProgress == ExitProgress::WaitingForSync && state.exitPending && !state.hidden)
        return "exit-sync";
    if (!state.hidden && progressSync.completingNotice())
        return "sync-notice";
    // Let background saves finish their storage syncs before standby.
    if ((writes.exporter && writes.exporter->writing()) || book->savesPending()
        || book->readingSavePending() || writes.bookmarks.saving() || writes.highlights.saving()
        || kobalt::storage::profileCheckpointPending())
        return "reader-save";
    if (state.lowBattery && localSaveDue && !book->activitySaveCoolingDown() && !state.closing
        && !state.exportRunning && !state.hidden) {
        // Never write from inside Nickel's suspend decision. Queue the save and
        // let Nickel ask again; a busy engine already keeps the device awake.
        if (!std::exchange(standbyFlushQueued, true))
            kobalt::qt::later(0, this, [this] { runIdleSave(true); });
        return "low-battery-save";
    }
    // An accepted annotation can finish its engine queries and queue its write
    // after sleepReader's checkpoint. Sync that late write before sleeping too.
    if ((state.lowBattery || state.hidden) && kobalt::storage::profileCheckpointDue()) {
        kobalt::storage::requestProfileCheckpoint();
        return "profile-checkpoint";
    }
    // Every profile and settings write runs on the shared writer thread, so
    // its queue covers writers without a check above, such as saved words.
    // This comes last, so a due checkpoint is queued behind those writes.
    return kobalt::storage::writerBusy() ? "profile-writer" : nullptr;
}
} // namespace kobalt::reader
