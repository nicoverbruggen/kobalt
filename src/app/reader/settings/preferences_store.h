#pragma once
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include <QObject>
#include <QSet>
#include <functional>

namespace kobalt::reader {
// One per reader window. The window owns the live values and edits drafts separately.
class PreferencesStore final : public QObject
{
public:
    PreferencesStore(const storage::Paths &paths, QJsonObject &current,
                     std::function<void()> showError, std::function<bool()> inSettings);

    storage::JsonRead load(const QJsonObject &bookLayout);
    void rememberLayoutBeforeInput(const storage::JsonRead &saved, const QJsonObject &state);

    static void logChanges(const QJsonObject &previous, const QJsonObject &next,
                           bool defaults = false);
    // Keep an applied change for this session even if saving it fails.
    void persistApplied(const QJsonObject &before, const QJsonObject &next);
    // A changed Settings draft completes on the GUI thread after the write.
    void saveDraft(const QJsonObject &next, const QJsonObject &state,
                   std::function<void(const QJsonObject &, bool)> done);
    void apply(const QJsonObject &next, const QJsonObject &state);
    void retryApplied();
    // Drops every change that did not reach the disk, also those that already
    // took effect. Returns the live values as they were saved.
    QJsonObject discardUnsaved();
    // Writes choices that already took effect, also while Settings is open.
    void saveApplied();

    bool hasFailedApplied() const { return failedApplied; }

    void markActivityWelcomeSeen();

    // Close waits for the GUI acknowledgement, even after the writer is idle.
    bool appliedWritesPending() const { return writing; }

    // A saving handoff can overtake a submitted draft. The panel can no longer offer Retry.
    void drainDraft();

    bool hasFailedDraft() const { return bool(failedDraft); }

    void retryFailedDraft();
    void abandonFailedDraft();

    bool draftLost() const { return lostDraft; }

    bool discardQueued();

private:
    struct Changes
    {
        QJsonObject before, after;
        QSet<QString> keys;
        void add(const QJsonObject &from, const QJsonObject &to);

        bool empty() const { return before == after; }
    };

    void queue(const QJsonObject &before, const QJsonObject &after);
    void submit();
    void post(const Changes &changes, std::function<void(bool)> done, int attempt = 1);
    // Keep a separate delta for each side of the Settings close boundary.
    Changes queued, deferred, draft, afterDraft;
    // The changes of the write that has not reported back.
    Changes submitted;
    std::function<void(bool)> draftDone;
    const QString path;
    QJsonObject &current;
    const std::function<void()> showError;
    const std::function<bool()> inSettings;
    bool writing = false, failedApplied = false;
    bool discarded = false;
    bool drainingDraft = false;
    bool lostDraft = false;
    std::function<void()> failedDraft;
    storage::RecordWriter writer{ storage::RecordWriter::Delivery::All };
};
} // namespace kobalt::reader
