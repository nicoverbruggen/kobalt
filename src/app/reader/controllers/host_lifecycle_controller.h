#pragma once
#include "app/reader/window/save_error_view.h"
#include "app/reader_window.h"
#include "support/save_wait.h"
#include <QPointer>
#include <functional>
#include <memory>

namespace kobalt {
class AnnotationExporter;
struct BatteryStatus;
class BookmarkSession;
class HighlightSession;
struct ReaderLifecycle;

namespace storage {
class RecordWriter;
}

namespace reader {
class AnnotationController;
class DictionaryWordController;
class KosyncController;
class PreferencesStore;

// One per open book, on the GUI thread. The window owns the dialogs. Only
// this controller advances an exit or supersedes its pending saves.
class HostLifecycleController final : public QObject
{
public:
    enum class Cancellation { KeepReading, Sleep };

    struct SaveError
    {
        enum class Answer { Retry, KeepReading, Quit };
        QString detail;
        SaveErrorView::Cause cause;
        bool retried, savedLocally;
        std::function<void(Answer)> answer;
    };

    struct Writes
    {
        BookmarkSession &bookmarks;
        HighlightSession &highlights;
        PreferencesStore &preferences;
        DictionaryWordController &words;
        const AnnotationController &annotation;
        const std::unique_ptr<AnnotationExporter> &exporter;
        const std::unique_ptr<storage::RecordWriter> &report;
    };

    struct Host
    {
        ReaderLifecycle &lifecycle;
        const std::function<bool()> &nickelSyncing;
        const std::function<void(const QJsonObject &)> &deferKosync;
    };

    struct Callbacks
    {
        std::function<void()> closeImage, cancelPreviews, stopTimers;
        std::function<void()> hideForTransition, hideReader;
        std::function<void()> dismissProgressChoice, showExitSyncWait, showProgressChoice;
        std::function<void(bool)> showFinishChoice;
        std::function<void()> prepareExit;
        std::function<void(Cancellation)> exitCancelled;
        std::function<bool()> exitBlocked, dismissSaveError;
        std::function<void(SaveError)> showSaveError;
        std::function<bool()> statsUseWholeVolume;
        std::function<void()> saveExitSnapshot;
        std::function<bool()> checkpointSnapshot;
    };

    HostLifecycleController(ReaderWindow &window, ReadingBook &book, KosyncController &progressSync,
                            const QJsonObject &preferences, Writes writes, Host host,
                            Callbacks callbacks);
    void checkpoint();
    const char *prepareForStandby();
    void saveSoon();
    void updateBattery(const BatteryStatus &battery);

    void checkpointFailed() { localSaveDue = true; }

    void checkpointStarted() { localSaveDue = false; }

    bool pendingStorageSave() const;

    bool transitionSaveFailed() const { return failedTransitionSave; }

    void finishStorageSave(std::function<void(bool)> finished, bool nativeAllowed);
    void revokeNativeReading();
    void setOpeningSaveState(OpeningSaveState next);
    bool openingSaveParked() const;

    bool openingSaveActive() const { return openingSaveState != OpeningSaveState::Inactive; }

    void prepareShutdown(std::function<void()> finished, bool allowFailedSave);
    void prepareUsb(std::function<void()> finished, bool save);

    bool usbReleasing() const { return releasingForUsb; }

    bool discardingSaves() const { return closeWithoutSaving; }

    bool closing() const { return committed; }

    bool exitPending() const { return attempt.phase != Phase::Idle; }

    bool exporting() const { return attempt.phase == Phase::Saving; }

    bool progressBlocked() const { return attempt.progress != ExitProgress::Normal; }

    ActionTiming closingTiming() const { return attempt.timing; }

#ifdef KOBALT_SCENARIO_PLAYER
    void recordSleepCapture(const QElapsedTimer &timer)
    {
        attempt.timing.add("sleep_capture", timer);
    }

    void recordSleepDispatch(const QElapsedTimer &timer)
    {
        attempt.timing.add("sleep_dispatch", timer);
    }
#endif

    void requestExit();
    bool requestFinishChoice();

    bool savingForFinish() const { return finishRequest != 0 && finishRequest == closeRequest; }

    void finishExit();
    void chooseLocalOnly();
    void resolveFinishChoice(bool finished);
    void cancelExit(Cancellation reason = Cancellation::KeepReading);
    void handoff();
    // During window destruction, while the book and its writers are still alive.
    void finishWrites();

    void annotationFailed(const QString &error) { failExit(closeRequest, error); }

private:
    // An interactive exit stays pending through choices, saving and recovery.
    // A committed close also covers host handoffs without an interactive exit.
    enum class Phase { Idle, Pending, Saving, Failed };
    enum class ExitProgress { Normal, WaitingForSync, LocalOnly };

    struct ExitAttempt
    {
        Phase phase = Phase::Idle;
        ExitProgress progress = ExitProgress::Normal;
        bool finishResolved = false;
        bool checkpointSaved = false, retried = false;
        ActionTiming timing;
        QElapsedTimer stage, busySince;
    };

    quint64 beginTransition();
    void commitTransition();
    void waitForSync();
    void clearSyncWait();
    void saveAndClose(quint64 request);
    bool savingExit(quint64 request) const;
    void pauseExit(Phase next);
    void commitExit();
    void runIdleSave(bool beforeStandby);
    void prepareTransition(std::function<void()> finished, bool usb);
    void releaseUsbWrites(std::function<void()> finished);
    void releaseForUsb(std::function<void()> finished);
    void publishClosedBook();
    bool localStorageSavePending() const;
    void saveExit(quint64 request);
    void finishExitNative(quint64 request, const QString &location, const QString &error);
    void flushExit(quint64 request);
    void finishExitSaved(quint64 request);
    void saveTransition(quint64 request, const QString &location, const QString &error, bool mapped,
                        std::function<void()> finished, int failures = 0);
    void finishStorageData(std::function<void(bool)> finished, bool nativeAllowed, int failures = 0,
                           bool retriedAnnotations = false);
    void handleDisposalFailure();
    void resumeDisposalSave(int failures);
    void transitionSaveError(std::function<void()> retry, std::function<void()> discard,
                             SaveErrorView::Cause cause = SaveErrorView::Cause::Failed);
    void failExit(quint64 request, const QString &error = {},
                  SaveErrorView::Cause cause = SaveErrorView::Cause::Failed);

    ReaderWindow &window;
    ReadingBook *const book;
    ReaderSession *const session;
    KosyncController &progressSync;
    const QJsonObject &preferences;
    Writes writes;
    Host host;
    Callbacks callbacks;
    SaveWait saveWait{ this };
    OpeningSaveState openingSaveState = OpeningSaveState::Inactive;
    std::function<void(int)> retryDisposal;
    bool allowFailedTransition = false, failedTransitionSave = false;
    bool localSaveDue = false, standbyFlushQueued = false;
    bool lowBattery = false, closeWithoutSaving = false, releasingForUsb = false;
    // A host handoff can supersede an exit and can also follow its accepted close.
    bool committed = false;
    ExitAttempt attempt;
    quint64 closeRequest = 0, finishRequest = 0;
};
} // namespace reader
} // namespace kobalt
