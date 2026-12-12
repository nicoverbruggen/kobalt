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

    // Keep an applied change for this session even if saving it fails.
    void persistApplied(const QJsonObject &before, const QJsonObject &next);
    // The caller applies the draft only on success. Completion runs before this call returns.
    void saveBeforeApply(const QJsonObject &next, const QJsonObject &state,
                         std::function<void(bool)> done);
    void markActivityWelcomeSeen();

    // Close waits for the GUI acknowledgement, even after the writer is idle.
    bool appliedWritesPending() const { return pending > 0; }

    bool discardQueued() { return writer.discardQueued(); }

private:
    const QString path;
    QJsonObject &current;
    const std::function<void()> showError;
    int pending = 0;
    storage::RecordWriter writer{ storage::RecordWriter::Delivery::All };
};
} // namespace kobalt::reader
