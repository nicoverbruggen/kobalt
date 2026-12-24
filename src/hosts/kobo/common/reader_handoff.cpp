#include "reader_coordinator.h"
#include "native_lifecycle.h"
#include "reader_environment.h"
#include "app/reader_window.h"
#include "engine/engine_activity.h"
#include "home_sleep_screen.h"
#include "native_authorization.h"
#include "native_progress.h"
#include "native_publication.h"
#include "platform/api/reader_orientation.h"
#include "publication/native_resources.h"
#include "publication/source_lease.h"
#include "reading/reader_session.h"
#include "storage/profile_database.h"
#include "support/diagnostics.h"
#include <QDialog>
#include <QFile>
#include <utility>

namespace kobalt::nickel {
void ReaderCoordinator::drainReadingJobs(std::function<void()> finished)
{
    kobalt::ReaderSession::drain(std::move(finished));
}

void ReaderCoordinator::disposeForTransition(std::function<void()> finished, bool nativeAllowed,
                                             bool usb)
{
    recentTarget.clear();
    environment_.cancelOpeningFontWait();
    // Release font mappings before the engine drain that precedes USB export.
    preparedSession.reset();
    cancelPreload();
    authorization->end();
    if (run.fallbackAlert) {
        // The card's own handler would open the Library behind this transition.
        ++generation;
        run.fallbackAlert->reject();
        run.fallbackAlert.clear();
        busy = false;
    }
    cleanupCallbacks.append(std::move(finished));
    if (lifecycle->draining) {
        if (usb && !disposingForUsb && run.reader) {
            disposingForUsb = true;
            saveBeforeUsb = false;
            finishDisposal(busy ? "cancelled" : "closed", false);
        }
        return;
    }
    disposingForUsb = usb;
    saveBeforeUsb = usb && !busy;
    lifecycle->draining = true;
    if (run.reader && !usb && !lifecycle->storageBlocked() && !lifecycle->shuttingDown()) {
        const bool asleep = lifecycle->sleepRequested() || NativeLifecycle::deviceSleeping();
        // A revoked reader can already be waiting for Retry when sleep starts.
        const bool revoked = !busy && !nativeAllowed;
        if (revoked || (busy && nativeAllowed && asleep)) {
            heldSave = run.reader;
            if (asleep)
                heldSave->setOpeningSaveState(OpeningSaveState::Sleeping);
        }
    }
    const QString finalStatus = busy ? "cancelled" : "closed";
    ++generation;
    if (run.sourceLease)
        run.sourceLease->cancel();
    kobalt::engineActivity().pause(false);
    // The page of a reader that was never shown is empty, and the save below
    // can outlast the opening view. The page goes first, so that Nickel
    // shows its own view at once, as it did before the reader had a page.
    if (busy && readerPage)
        releaseReaderPage();
    hideLoading();
    finishDisposal(finalStatus, nativeAllowed);
}

void ReaderCoordinator::finishDisposal(const QString &finalStatus, bool nativeAllowed)
{
    if (run.reader) {
        const QPointer<ReaderCoordinator> guard(this);
        const auto reader = run.reader;
        const bool usb = disposingForUsb;
        const auto released = [guard, reader, finalStatus, nativeAllowed, usb](bool saved) {
            if (!guard || !reader || guard->run.reader != reader || guard->disposingForUsb != usb
                || (!usb && !NativeLifecycle::nativeSessionSaveAllowed()))
                return;
            // Reader completion means every in-flight write has ended, even
            // when the bounded save job failed. Do not renew its budget here.
#ifdef KOBALT_PACKAGE_READER
            if (guard->updating && !saved)
                guard->updateSaveFailed = true;
#endif
            if (!saved && !usb)
                kobalt::diagnostic("reader-disposed-unsaved", {},
                                   kobalt::DiagnosticSeverity::Error);
            if (reader == guard->heldSave)
                guard->heldSave.clear();
            guard->run.openingDiagnostics = std::move(reader->openingDiagnostics);
            guard->releaseReaderPage();
            delete reader.data();
            if (guard)
                guard->finishDisposal(finalStatus, nativeAllowed);
        };
        if (usb)
            reader->prepareUsb([released] { released(false); }, saveBeforeUsb);
        else
            reader->finishStorageSave(released, nativeAllowed);
        return;
    }
    run.cpus.release();
    homeSleep->setOpeningBook({}, {});
    run.session.reset();
    run.nativeProgress.reset();
    run.opening.reset();
    run.orientation.reset();
    busy = false;
    // The publication must outlive requests already using its native server.
    // Deleting sessions invalidates their GUI callbacks before draining.
    drainReadingJobs([this, finalStatus] {
        run.nativePublication.reset();
        run.sourceLease.reset();
        QFile::remove(activePath);
        status(finalStatus);
        run.openingDiagnostics.reset();
        kobalt::releaseResourceConnections([this] {
            disposingForUsb = saveBeforeUsb = false;
            lifecycle->draining = false;
            if (lifecycle->blocked() && !lifecycle->storageBlocked())
                kobalt::engineActivity().pause(true);
            // The reader and its savers are gone; leave one closed file.
            kobalt::storage::closeProfile();
            profileForSwitch = false;
            // USB must not export storage with the history ownership file open.
            // Reacquire and recover on the next opening after this drain.
            historyProfile.reset();
            const auto callbacks = std::exchange(cleanupCallbacks, {});
            for (const auto &callback : callbacks)
                callback();
            if (!lifecycle->blocked() && !lifecycle->draining) {
                kobalt::engineActivity().pause(false);
                authorization->setBlocked(false);
                timer.start();
            }
        });
    });
}

void ReaderCoordinator::release(bool endAuthorization)
{
    run.cpus.release();
    recentTarget.clear();
    environment_.cancelOpeningFontWait();
    cancelPreload();
    if (endAuthorization)
        authorization->end();
    ++generation;
    if (run.fallbackAlert) {
        run.fallbackAlert->reject();
        run.fallbackAlert.clear();
    }
    if (run.sourceLease)
        run.sourceLease->cancel();
    hideLoading();
    homeSleep->setOpeningBook({}, {});
    run.session.reset();
    run.nativeProgress.reset();
    run.nativePublication.reset();
    run.opening.reset();
    run.orientation.reset();
    run.sourceLease.reset();
    busy = false;
    QFile::remove(activePath);
    if (std::exchange(profileForSwitch, false))
        kobalt::storage::closeProfileAfterBook();
}
} // namespace kobalt::nickel
