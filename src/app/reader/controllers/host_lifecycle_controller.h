#pragma once
#include "app/reader/window/save_error_view.h"
#include "app/reader_window.h"
#include "platform/api/reader_brand.h"
#include "support/save_wait.h"
#include <QPointer>
#include <functional>
#include <memory>

namespace kobalt {
class AnnotationExporter;
class BookmarkSession;
class HighlightSession;
struct ReaderLifecycle;
class WindowPresentation;

namespace storage {
class RecordWriter;
}

namespace reader {
class DictionaryWordController;
class KosyncController;
class PreferencesStore;

// One per open book, on the GUI thread. Window events and dialogs share
// these flags with the close sequence and can interrupt it between saves.
class HostLifecycleController final : public QObject
{
public:
    enum class ExitProgress { Normal, WaitingForSync, LocalOnly };

    struct WindowState
    {
        bool &hidden, &closing, &exitPending, &exportRunning;
        const ExitProgress &exitProgress;
        const bool &lowBattery;
        const QJsonObject &preferences;
        QPointer<ui::ChoiceModal> &closeSaveError;
        ActionTiming &closingTimes;
    };

    struct Writes
    {
        BookmarkSession &bookmarks;
        HighlightSession &highlights;
        PreferencesStore &preferences;
        DictionaryWordController &words;
        const bool &annotationSaving;
        const std::unique_ptr<AnnotationExporter> &exporter;
        const std::unique_ptr<storage::RecordWriter> &report;
    };

    struct Host
    {
        ReaderLifecycle &lifecycle;
        ReaderBrand brand;
        const std::function<bool()> &nickelSyncing;
        const std::function<void(const QJsonObject &)> &deferKosync;
    };

    struct Callbacks
    {
        std::function<void()> closeImage, cancelPreviews, stopTimers;
        std::function<void()> clearExitSyncWait, showExitSyncWait, showProgressChoice;
        std::function<void()> retryExit, cancelExit, showReloadStep;
        std::function<bool()> statsUseWholeVolume;
        std::function<void()> saveExitSnapshot;
        std::function<bool()> checkpointSnapshot;
    };

    HostLifecycleController(QWidget &window, WindowPresentation &presentation, ReadingBook &book,
                            KosyncController &progressSync, WindowState state, Writes writes,
                            Host host, Callbacks callbacks);
    void checkpoint();
    const char *prepareForStandby();
    void saveSoon();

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

    void requestExit();
    void checkpointForFinish(std::function<void(bool)> done);

    bool savingForFinish() const { return finishRequest != 0 && finishRequest == closeRequest; }

    void saveAndClose();
    void handoff();
    // During window destruction, while the book and its writers are still alive.
    void finishWrites();

    void annotationFailed(const QString &error) { failExit(closeRequest, error); }

    void clearExitError();

    // Sleep and Keep reading supersede outstanding native mapping and save callbacks.
    quint64 invalidateExit() { return ++closeRequest; }

    bool currentRequest(quint64 request) const { return closeRequest == request; }

private:
    void dismissSaveError();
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

    QWidget &window;
    WindowPresentation &presentation;
    ReadingBook *const book;
    ReaderSession *const session;
    KosyncController &progressSync;
    WindowState state;
    Writes writes;
    Host host;
    Callbacks callbacks;
    SaveWait saveWait{ this };
    OpeningSaveState openingSaveState = OpeningSaveState::Inactive;
    std::function<void(int)> retryDisposal;
    bool allowFailedTransition = false, failedTransitionSave = false;
    bool localSaveDue = false, standbyFlushQueued = false;
    bool closeCheckpointSaved = false;
    bool closeSaveRetried = false, closeWithoutSaving = false, releasingForUsb = false;
    quint64 closeRequest = 0, finishRequest = 0;
    QElapsedTimer closeStage, closeBusySince;
};
} // namespace reader
} // namespace kobalt
