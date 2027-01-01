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
#include <atomic>
#include <memory>
#include <utility>

namespace kobalt {
class ReaderSession;
class BookmarkSession;
class HighlightSession;

// Wait for queued annotation writes before folding the profile into its main file.
void flushSleepCheckpoint(BookmarkSession &bookmarks, HighlightSession &highlights);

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
                ReadingHistory::UtcClock utc = {}, ReadingTimer::Clock readingClock = {},
                QByteArray filenameFingerprint = {});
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
    bool checkpointReadingHistory();
    bool activitySaveDue(int intervalMilliseconds = 300000) const;
    bool activitySaveCoolingDown() const;
    void saveReadingActivity(bool durable = false);
    void rememberAppearance();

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
    void loadTodayReading();
    void reloadTodayReading();
    // All books today, including this opening's unsaved time.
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

    void acceptHostProgress(const ReadingProgress &row);
    void acknowledge(const ReadingProgress &shown, bool moved, bool importFailed = false);
    void markNativeReading();
    void requestBookmark();
    NativeSaveResult writeNative(const QString &location, const QString &mappingError,
                                 bool wholeVolume = false);
    NativeSaveResult nativeSaveResult() const;

    // A synchronous checkpoint supersedes queued work and waits for a running
    // write so an older position cannot replace it.
    bool checkpoint(QJsonObject *snapshot);
    // Returns the current snapshot even if persistence is deferred or unchanged.
    // Background write failures reach onCheckpointFailed.
    QJsonObject queueCheckpoint();
    // Save the final immutable snapshot and acknowledge history without blocking
    // the GUI. A false result retains the book's state for another attempt.
    void checkpointForClose(std::function<void(bool)> done);
    std::function<void(const ReadingProgress &)> hostProgressAcknowledgement(bool final) const;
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
    void finishNativeReading(quint64 generation, NativeActivityResult result);
    quint64 nativeFinishGeneration = 0;
    QVector<std::function<void(NativeActivityResult)>> nativeFinishCallbacks;
    QJsonObject persistedCheckpoint(const QJsonObject &state) const;
    ReadingActivity readingActivity() const;
    std::unique_ptr<ReaderSession> session_;
    QString statePath, identity_, sourceKey_;
    storage::Paths paths_;
    QByteArray digest;
    QString checkpointFingerprint;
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
    // Other openings on this local date, loaded off the GUI thread.
    // The current opening is counted from memory to avoid checkpoint races.
    std::shared_ptr<std::atomic<qint64>> todayReading;
    QString todayReadingDate;
    NativeSaveResult nativeWriteback;
    QJsonObject nativeFailure;
    QString acceptedFinishedAnchor;
    QJsonObject layoutPreferences_;
    // Keep extra fields from the supported record loaded at opening. Reader
    // fields are regenerated at each checkpoint.
    QJsonObject preservedState;
    QJsonArray imageViews;
    quint64 positionSaveEpoch = 1;
    std::function<void(const QString &, quint64)> positionSaved;
    std::function<void()> checkpointFailed;

    // The GUI thread owns all queues and retry state. Workers receive snapshots.
    // Completions use the book's lifetime guard before accessing these members.
    class Persistence
    {
    public:
        explicit Persistence(ReadingBook &book) : source(book) { }

        void initialize();
        void closeWriters();
        bool discardQueuedWrites();
        bool savesPending() const;
        bool activitySaveCoolingDown() const;
        bool activitySaveDue(int intervalMilliseconds) const;
        void saveReadingActivity(bool durable);
        void rememberAppearance();
        void retryAppearanceSave();
        // Stopping and closing can require a synchronous speed save.
        void saveSpeed();
        void saveDictionaryChoice(const QString &id, std::function<void(bool)> done);
        bool checkpoint(QJsonObject *snapshot, bool background, quint64 epoch);
        void checkpointForClose(std::function<void(bool)> done, quint64 epoch);

    private:
        struct ActivitySave;
        struct CloseCheckpoint;
        static QJsonObject withoutAppearance(QJsonObject record);
        void writeActivity(std::shared_ptr<ActivitySave> save, int attempt);
        void finishActivity(const std::shared_ptr<ActivitySave> &save, int attempt, bool ok);
        void writeAppearance(int attempt);
        void finishAppearance(const QJsonObject &appearance, quint64 generation, int attempt,
                              bool ok);
        void appearanceCheckpointSaved(const QJsonObject &state);
        void resumeDeferredCheckpoints();
        quint64 beginCheckpoint();
        void recordSavedCheckpoint(const QJsonObject &checkpoint, quint64 epoch);
        void finishBackgroundCheckpoint(quint64 request, quint64 epoch, bool saved);
        void finishCloseCheckpoint(const CloseCheckpoint &save, bool saved,
                                   std::function<void(bool)> done);

        ReadingBook &source;
        // A writer holds one waiting write. Separate writers keep one kind
        // of record from replacing another, such as a speed save replacing a position.
        std::unique_ptr<storage::RecordWriter> writer, speedWriter, dictionaryWriter;
        std::unique_ptr<storage::RecordWriter> activityWriter, appearanceWriter;

        QElapsedTimer activitySaved, activityFailed;
        bool activityPending = false;
        quint64 activityGeneration = 0;

        // Only the profile writer touches the baseline after initialization.
        // Its next job can run before the GUI gets the last completion.
        struct LayoutWriter
        {
            enum class Save { Background, Checkpoint };
            QJsonObject margins;
            bool save(const QString &path, const QJsonObject &memory, Save kind);
        };

        std::shared_ptr<LayoutWriter> layoutWriter;
        QJsonObject rememberedAppearance;
        bool appearanceDirty = false, appearancePending = false;
        QElapsedTimer appearanceFailed;
        quint64 appearanceGeneration = 0;

        // Only a successful completion of the latest request establishes
        // the saved checkpoint. A newer write can supersede an older reply.
        QJsonObject savedCheckpoint, pendingCheckpoint;
        quint64 checkpointRequest = 0;
        bool closeCheckpointPending = false;
        quint64 deferredCheckpointEpoch = 0;
        QVector<std::function<void(bool)>> deferredCloses;
        SaveWait saveWait;
    };

    Persistence persistence{ *this };
    std::shared_ptr<ReadingBook *> alive = std::make_shared<ReadingBook *>(this);
    QString dictionaryChoice_;
    QString textPreset_;
};
} // namespace kobalt
