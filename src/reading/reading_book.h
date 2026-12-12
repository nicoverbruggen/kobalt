#pragma once
#include <QDate>
#include <QMap>
#include "reading_pace.h"
#include "reading_speed.h"
#include "reading_progress.h"
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include "reading_bridge.h"
#include "reading_timer.h"
#include "storage/reading_history.h"
#include "support/save_wait.h"
#include <QElapsedTimer>
#include <QJsonObject>
#include <QJsonArray>
#include <memory>
#include <utility>

namespace kobalt {
class ReaderSession;

// Owns the open engine facade and its local/native progress. The window decides
// when to present a conflict; this object decides which progress may be saved.
// Like Nickel, a book opens as reading: it is saved as finished only after it
// is finished again or a finished position from sync is accepted.
class ReadingBook
{
public:
    ReadingBook(std::unique_ptr<ReaderSession> session, QString statePath, storage::Paths paths,
                QString identity, QByteArray digest, std::unique_ptr<ReadingBridge> bridge,
                ReadingProgress baseline, ReadingProgress diskBaseline, QString sourceKey = {},
                ReadingHistory::UtcClock utc = {}, ReadingTimer::Clock readingClock = {});
    ~ReadingBook();

    bool discardQueuedWrites();

    void discardPendingSaves() { discardSaves = true; }

    ReaderSession *session() const { return session_.get(); }

    const QString &identity() const { return identity_; }

    const storage::Paths &paths() const { return paths_; }

    const QByteArray &fingerprint() const { return digest; }

    // The host's key for the opened file, such as an Android document URI.
    // Empty when the identity already names the file.
    const QString &sourceKey() const { return sourceKey_; }

    bool deviceTransition() const;
    bool canWriteNative() const;

    bool hasNativeProgress() const { return bool(bridge); }

    bool usesNativeCloudSync() const { return nativeSync.enabled; }

    const NativeSyncPolicy &nativeSyncPolicy() const { return nativeSync; }

    // Revocation abandons native work but keeps local data available to save.
    void releaseNative(bool save = true);
    void setReadingMenuPaused(bool paused);
    void observeReading(bool learnPace = true);

    // Once a minute while the reader is visible and awake.
    void minuteTick()
    {
        if (bridge && !released)
            bridge->minuteTick();
    }

    // After the final native write at close.
    void markRecent()
    {
        if (bridge && !released && bridge->writable())
            bridge->markRecent();
    }

    void stopReading(bool background = false, bool nativeAllowed = true);
    void sleepReading(const QJsonObject &preferences);
    void finishReading(std::function<void(NativeActivityResult)> done);
    // Drain native writes without completing the local session retained by sleep.
    void drainReadingSave(std::function<void(NativeActivityResult)> done);
    bool readingSavePending() const;
    void retryFailedReadingSave(std::function<void(NativeActivityResult)> done = {},
                                ReadingSaveRetry mode = ReadingSaveRetry::Explicit);
    bool checkpointReadingHistory(bool background = false);
    bool activitySaveDue(int intervalMilliseconds = 300000) const;
    bool activitySaveCoolingDown() const;
    void saveReadingActivity(bool durable = false);
    void rememberAppearance();
    void retryAppearanceSave();

    bool tracksReadingHistory() const { return bool(history); }

    bool usesLocalPace() const { return bool(speed); }

    void pauseLocalPace()
    {
        if (speed) {
            speed->pause();
        }
    }

    // Active time for this opening, excluding sleep and hidden reader time.
    qint64 readingMilliseconds() const;
    QString readingDay() const;
    QString readingOpeningId() const;
    qint64 readingDayMilliseconds();
    // This opening's reading per local date, including time not saved yet.
    QMap<QDate, qint64> readingDays();

    qint64 sessionReadingMilliseconds() const { return readingMilliseconds() - sessionBaseline; }

    // Page turns in this session. A new session after sleep starts again at zero.
    int sessionPageTurns() const { return pageTurns; }

    void countPageTurn() { ++pageTurns; }

    bool readingActive() const { return activeReading.isValid(); }

    ReadingEstimates estimates(bool wholeVolume = false) const;

    void onEstimatesChanged(std::function<void()> changed)
    {
        if (bridge) {
            bridge->estimatesChanged = std::move(changed);
        }
    }

    // Session fallback for native bridges without a reading estimate.
    ReadingPace &pace() { return pace_; }

    bool offerFinish() const;
    void markFinished();
    // True while the reader stays on the position the user marked as finished.
    bool finishedHere() const;

    bool hideBookOnSleepScreen() const { return hideBookOnSleepScreen_; }

    // Memory only. The caller queues the existing book checkpoint.
    void setHideBookOnSleepScreen(bool hide) { hideBookOnSleepScreen_ = hide; }

    bool memoryLimitWarningDismissed() const { return memoryLimitWarningDismissed_; }

    void dismissMemoryLimitWarning() { memoryLimitWarningDismissed_ = true; }

    // This book's own sleep-screen positions, a `sleep_positions` object.
    // They override the global ones, like the privacy choice survive Mark as
    // unread, and are saved with the next checkpoint.
    QJsonObject sleepPositions() const { return sleepPositions_; }

    void setSleepPositions(const QJsonObject &positions) { sleepPositions_ = positions; }

    void suppressFinishPrompt() { finishPromptSuppressed = true; }

    void pollProgress();

    // Makes the next check read, for a bridge without change signals. A
    // signalled bridge reads only after a signal or a failed read.
    void invalidateProgress() { progressPoll.invalidate(); }

    ReadingProgress readProgress() const;
    void observeProgress();

    bool pendingProgress() const { return reconciliation.pending(); }

    ReadingProgress candidate() const { return reconciliation.candidate(); }

    void acknowledge(const ReadingProgress &shown, bool moved, bool importFailed = false);
    void markNativeReading();
    NativeSaveResult writeNative(const QString &location, const QString &mappingError,
                                 bool wholeVolume = false);
    NativeSaveResult nativeSaveResult() const;

    // A background checkpoint is queued on the book's writer thread and
    // returns at once; a failure is reported through onCheckpointFailed. A
    // synchronous checkpoint first drops a queued one and waits for a running
    // one, so an older position cannot replace it.
    bool checkpoint(QJsonObject *snapshot, bool background = false);
    // Save the final immutable snapshot and acknowledge history without blocking
    // the GUI. A false result retains the book's state for another attempt.
    void checkpointForClose(std::function<void(bool)> done);
    QJsonObject checkpointState() const;
    bool savesPending() const;

    // A reply belongs to the wake cycle in which its save was requested.
    quint64 advancePositionSaveEpoch() { return ++positionSaveEpoch; }

    void onPositionSaved(std::function<void(const QString &, quint64)> saved)
    {
        positionSaved = std::move(saved);
    }

    // Called after a failed background checkpoint, which is already logged.
    // The reader does not notify the user; tests observe failures here.
    void onCheckpointFailed(std::function<void()> failed) { checkpointFailed = std::move(failed); }

    const QJsonObject &layoutPreferences() const { return layoutPreferences_; }

    const QString &dictionaryChoice() const { return dictionaryChoice_; }

    // The text preset last applied to this book, or empty. Memory only; the
    // next checkpoint saves it.
    const QString &textPreset() const { return textPreset_; }

    void setTextPreset(const QString &id) { textPreset_ = id; }

    void saveDictionaryChoice(const QString &id, std::function<void(bool)> done);
    QJsonObject imageView(const QString &id) const;
    // Memory only. The caller can queue the existing background checkpoint.
    bool rememberImageView(const QString &id, const QJsonObject &view);

private:
    bool canFinish() const;
    bool finishPromptSuppressed = false;
    bool unresolvedNativeImport = false;
    bool hideBookOnSleepScreen_ = false;
    bool memoryLimitWarningDismissed_ = false;
    QJsonObject sleepPositions_;
    struct ActivitySave;
    void writeActivity(std::shared_ptr<ActivitySave>, int attempt);
    void resumeDeferredCheckpoints();
    bool checkpoint(QJsonObject *snapshot, bool background, quint64 epoch);
    void checkpointForClose(std::function<void(bool)> done, quint64 epoch);
    QElapsedTimer activitySaved, activityFailed;
    bool activityPending = false;
    quint64 deferredCheckpointEpoch = 0, positionSaveEpoch = 1;
    QVector<std::function<void(bool)>> deferredCloses;
    quint64 activityGeneration = 0;
    std::unique_ptr<storage::RecordWriter> activityWriter, appearanceWriter;

    // After construction only the profile writer updates this baseline. Its next
    // job can start before the GUI receives the previous save's completion.
    struct LayoutWriter
    {
        enum class Save { Background, Checkpoint };
        QJsonObject margins;
        bool save(const QString &path, const QJsonObject &layout, Save kind);
    };

    std::shared_ptr<LayoutWriter> layoutWriter;
    QJsonObject rememberedAppearance;
    bool appearanceDirty = false, appearancePending = false;
    QElapsedTimer appearanceFailed;
    quint64 appearanceGeneration = 0;
    void writeAppearance(int attempt);
    void appearanceCheckpointSaved(const QJsonObject &state);
    void finishNativeReading(quint64 generation, NativeActivityResult result);
    quint64 nativeFinishGeneration = 0;
    QVector<std::function<void(NativeActivityResult)>> nativeFinishCallbacks;
    QJsonObject persistedCheckpoint(const QJsonObject &state) const;
    struct CloseCheckpoint;
    void finishCloseCheckpoint(const CloseCheckpoint &save, bool saved,
                               std::function<void(bool)> done);
    bool closeCheckpointPending = false;
    ReadingActivity readingActivity() const;
    // Writes a changed reading speed and waits for it. Reading saves it with
    // the activity; this covers stopping and closing.
    void saveSpeed();
    std::unique_ptr<ReaderSession> session_;
    QString statePath, identity_, sourceKey_;
    storage::Paths paths_;
    QByteArray digest;
    std::unique_ptr<ReadingBridge> bridge;
    const NativeSyncPolicy nativeSync;
    bool released = false, openingStatusAttempted = false, discardSaves = false;
    ReadingProgress baseline;
    ProgressReconciler reconciliation;
    QElapsedTimer progressPoll;
    bool progressRetry = false;
    int progressRetries = 0;
    ReadingTimer activeReading;
    bool readingMenuPaused = false;
    bool sleepingReading = false;
    ReadingHistory::UtcClock utc;
    qint64 sleepingAt = 0, sleepingTimeout = 0, sessionBaseline = 0;
    int pageTurns = 0;
    qint64 completedReadingMilliseconds = 0;
    ReadingPace pace_;
    std::unique_ptr<ReadingSpeed> speed;
    std::unique_ptr<ReadingHistory> history;
    NativeSaveResult nativeWriteback;
    QJsonObject nativeFailure;
    QString acceptedFinishedAnchor;
    // The last checkpoint that reached storage. An identical one is not written again.
    QJsonObject savedCheckpoint, layoutPreferences_;
    // Keep extra fields from the supported record loaded at opening. Reader
    // fields are regenerated at each checkpoint.
    QJsonObject preservedState;
    QJsonArray imageViews;
    // The background checkpoint that has not reported back yet.
    QJsonObject pendingCheckpoint;
    quint64 checkpointRequest = 0;
    quint64 beginCheckpoint();
    void recordSavedCheckpoint(const QJsonObject &checkpoint, quint64 epoch);
    std::function<void(const QString &, quint64)> positionSaved;
    std::function<void()> checkpointFailed;
    void finishBackgroundCheckpoint(quint64 request, quint64 epoch, bool saved);
    // A writer holds one waiting write, so each record has its own: a speed
    // record must not replace a waiting position. The destructor resets both
    // after their last writes have finished.
    std::unique_ptr<storage::RecordWriter> writer, speedWriter, dictionaryWriter;
    std::shared_ptr<ReadingBook *> alive = std::make_shared<ReadingBook *>(this);
    // Waits for the reading history's write when a close checkpoint ends.
    SaveWait saveWait;
    QString dictionaryChoice_;
    QString textPreset_;
};
} // namespace kobalt
