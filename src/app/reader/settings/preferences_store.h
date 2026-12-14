#pragma once
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include <QObject>
#include <functional>

namespace kobalt::reader {
// One per reader window. The window owns the live values and edits drafts separately.
class PreferencesStore final : public QObject
{
public:
    PreferencesStore(const storage::Paths &paths, QJsonObject &current,
                     std::function<void()> showError);

    storage::JsonRead load(const QJsonObject &bookLayout);
    void rememberLayoutBeforeInput(const storage::JsonRead &saved, const QJsonObject &state);

    static void logChanges(const QJsonObject &previous, const QJsonObject &next,
                           bool defaults = false);
    // Keep an applied change for this session even if saving it fails.
    void persistApplied(const QJsonObject &before, const QJsonObject &next);
    // A changed Settings draft completes on the GUI thread after the write.
    void saveDraft(const QJsonObject &next, const QJsonObject &state,
                   std::function<void(const QJsonObject &, bool)> done);
    // Individual choices still apply or roll back before the caller returns.
    void saveBeforeApply(const QJsonObject &next, const QJsonObject &state,
                         std::function<void(bool)> done);
    void markActivityWelcomeSeen();

    // Close waits for the GUI acknowledgement, even after the writer is idle.
    bool appliedWritesPending() const { return pending > 0; }

    // A saving handoff can overtake a submitted draft. The panel can no longer offer Retry.
    void drainDraft() { drainingDraft = true; }

    bool hasFailedDraft() const { return bool(failedDraft); }

    void retryFailedDraft();
    void abandonFailedDraft();

    bool draftLost() const { return lostDraft; }

    bool discardQueued();

private:
    void writeChange(const QJsonObject &before, const QJsonObject &next,
                     std::function<void(bool)> done);
    void changeSettled();
    void postDraft(const QJsonObject &before, const QJsonObject &next,
                   std::function<void(bool)> done, int attempt = 1);
    const QString path;
    QJsonObject &current;
    const std::function<void()> showError;
    int pending = 0;
    bool discarded = false;
    bool drainingDraft = false;
    bool lostDraft = false;
    std::function<void(bool)> failedDraft;
    storage::RecordWriter writer{ storage::RecordWriter::Delivery::All };
};
} // namespace kobalt::reader
