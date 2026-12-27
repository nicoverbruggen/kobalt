#pragma once
#include "app/reader/save_error.h"
#include "app/reader_window.h"
#include "support/save_wait.h"
#include <QObject>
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
class BookLifecycleController final : public QObject
{
public:
    enum class Cancellation { KeepReading, Sleep };

    struct SaveError
    {
        enum class Answer { Retry, KeepReading, Quit };
        QString detail;
        SaveErrorOptions options;
        std::function<void(Answer)> answer;
    };

    // An edit can finish after an exit request. A save error requires a response first.
    enum class ExitUi { Ready, EditingOrChoosing, SaveError };

    // The window owns these controls for the lifetime of the controller.
    class ExitView
    {
    public:
        virtual ExitUi exitUi() const = 0;
        virtual void dismissProgressChoice() = 0;
        virtual void showExitSyncWait() = 0;
        virtual void showProgressChoice() = 0;
        virtual void showFinishChoice(bool saved) = 0;
        virtual void showSaveError(SaveError error) = 0;
        virtual bool dismissSaveError() = 0;
        virtual void prepareExit() = 0;
        virtual void abandonExitActions() = 0;
        virtual void resumeReading() = 0;

    protected:
        ~ExitView() = default;
    };

    struct Writes
    {
        BookmarkSession &bookmarks;
        HighlightSession &highlights;
        PreferencesStore &preferences;
        DictionaryWordController &words;
        AnnotationController &annotation;
        const std::unique_ptr<AnnotationExporter> &exporter;
    };

    struct Host
    {
        ReaderLifecycle &lifecycle;
        bool continuousStateReports;
        const std::function<bool()> &nickelSyncing;
        const std::function<bool(const QJsonObject &)> &deferKosync;
    };

    struct Callbacks
    {
        std::function<void()> closeImage, cancelPreviews, stopTimers;
        std::function<void()> markLifecycleHidden, hideReaderWindow;
        std::function<bool()> statsUseWholeVolume;
        std::function<void(QJsonObject &)> describe;
        std::function<void()> showCheckpointError;
    };

    ~BookLifecycleController() override;
    BookLifecycleController(ReaderWindow &window, ExitView &view, ReadingBook &book,
                            KosyncController &progressSync, const QJsonObject &preferences,
                            Writes writes, Host host, Callbacks callbacks);
    enum class Report { IfEnabled, Snapshot };
    void queueCheckpoint(Report report = Report::IfEnabled);
    bool checkpoint();
    void checkpointForBackground(std::function<void(bool)> done);
    void checkpointForSleep();
    const char *prepareForStandby();
    void saveSoon();
    void updateBattery(const BatteryStatus &battery);

    void checkpointFailed() { localSaveDue = true; }

    bool pendingStorageSave() const;

    bool transitionSaveFailed() const { return failedTransitionSave; }

    void finishStorageSave(std::function<void(bool)> finished, bool nativeAllowed);
    void revokeNativeReading();
    void setOpeningSaveState(OpeningSaveState next);
    bool openingSaveParked() const;

    bool hostOwnsClose() const
    {
        return closeOwner == CloseOwner::Host || openingSaveState != OpeningSaveState::Inactive;
    }

    void prepareShutdown(std::function<void()> finished, bool allowFailedSave);
    void prepareUsb(std::function<void()> finished, bool save);

    bool usbReleasing() const { return releasingForUsb; }

    bool discardingSaves() const { return closeWithoutSaving; }

    bool closing() const { return closeOwner != CloseOwner::None; }

    bool exitPending() const { return attempt.phase != Phase::Idle; }

    bool savingExit() const { return attempt.phase == Phase::Saving; }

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

    bool canRequestExit() const;
    bool requestExit();
    bool requestFinishChoice();

    bool savingForFinish() const { return finishRequest != 0 && finishRequest == closeRequest; }

    void finishExit();
    void chooseLocalOnly();
    bool resolveFinishChoice(bool finished, bool suppress);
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
        bool retriedProgress = false;
        ActionTiming timing;
        QElapsedTimer stage, busySince;
    };

    quint64 beginTransition();
    void commitTransition();
    void waitForSync();
    void clearSyncWait();
    void saveAndClose(quint64 request);
    bool currentExitSave(quint64 request) const;
    void pauseExit(Phase next);
    void commitExit();
    void runIdleSave(bool beforeStandby);
    void prepareTransition(std::function<void()> finished, bool usb);
    void releaseUsbWrites(std::function<void()> finished);
    void finishUsbSave(std::function<void()> finished);
    void releaseForUsb(std::function<void()> finished);
    void publishBackgroundCheckpoint(std::function<void(bool)> back = {});
    void publishProgress(bool final);
    void postReport(QJsonObject state);
    bool localStorageSavePending() const;
    void saveExit(quint64 request);
    void finishExitNative(quint64 request, const QString &location, const QString &error);
    void flushExit(quint64 request);
    void finishExitSaved(quint64 request);

    struct SaveAttempt
    {
        int failures = 0;
        bool retryingAnnotations = false;
    };

    static constexpr int saveAttempts = 3;
    enum class SaveStep { Checkpoint, RetryingAnnotations, SavingPosition, Failed };
    SaveStep prepareCheckpoint(SaveAttempt &save, const std::function<void(SaveAttempt)> &resume);
    void saveTransition(quint64 request, const QString &location, const QString &error, bool mapped,
                        std::function<void()> finished, SaveAttempt save);
    void finishStorageData(SaveAttempt save);
    void completeDisposal(bool saved);
    void handleDisposalFailure();
    void resumeDisposalSave(int failures);
    void transitionSaveError(std::function<void()> retry, std::function<void()> discard,
                             SaveErrorOptions::Cause cause = SaveErrorOptions::Cause::Failed);
    void failExit(quint64 request, const QString &error = {},
                  SaveErrorOptions::Cause cause = SaveErrorOptions::Cause::Failed);

    ReaderWindow &window;
    ExitView &view;
    ReadingBook *const book;
    ReaderSession *const session;
    KosyncController &progressSync;
    const QJsonObject &preferences;
    Writes writes;
    Host host;
    Callbacks callbacks;
    std::unique_ptr<storage::RecordWriter> reportWriter;
    SaveWait saveWait{ this };
    OpeningSaveState openingSaveState = OpeningSaveState::Inactive;

    struct Disposal
    {
        std::function<void(bool)> release;
        bool nativeAllowed = false;
        bool parked = false;
    };

    Disposal disposal;
    bool allowFailedTransition = false, failedTransitionSave = false;
    bool localSaveDue = false, standbyFlushQueued = false;
    bool lowBattery = false, closeWithoutSaving = false, releasingForUsb = false;
    // Only an accepted interactive exit may return a retained session through closeEvent.
    enum class CloseOwner { None, Window, Host };
    CloseOwner closeOwner = CloseOwner::None;
    ExitAttempt attempt;
    quint64 closeRequest = 0, finishRequest = 0;
    std::function<void(bool)> pendingBack;
};
} // namespace reader
} // namespace kobalt
