#pragma once
#include "battery_tracker.h"
#include <QThreadPool>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

namespace kobalt::nickel {
// One per Nickel process. The display adds the complete live session itself.
// Exclude its rows from previous sessions, even after an intermediate save.
class BatteryHistory
{
public:
    using Operation = std::function<bool()>;
    using Access = std::function<bool(const Operation &)>;
    explicit BatteryHistory(QString directory, Access access);

    // GUI thread. Elapsed time is checked only on existing awake events.
    void consider(const BatteryTracker &tracker);

    BatteryTracker::Snapshot capture(const BatteryTracker &tracker) const
    {
        return tracker.snapshot(reload ? 0 : saved.load());
    }

    // Read on the same worker as checkpoints. The reply never runs during sleep.
    void requestPrevious(BatteryHistoryReply reply);

    // Invalidate queued reads and snapshots. A later wake cannot revive an earlier job.
    void pause() { ++requests->generation; }

    void storageReleased()
    {
        pause();
        reload = true;
    }

    // Synchronous worker operations.
    bool previous(BatteryUsage &usage) { return previous(usage, requests->generation.load()); }

    bool finish(const BatteryTracker::Snapshot &snapshot,
                const std::atomic_bool *cancelled = nullptr);
    QJsonObject writeDiagnostics() const;

private:
    bool previous(BatteryUsage &usage, unsigned request);
    bool write(const BatteryTracker::Snapshot &snapshot);
    bool persist(const BatteryTracker::Snapshot &snapshot);
    const QString directory, session;
    const Access access;
    std::mutex database;

    // A reply can already be in the GUI queue when sleep cancels its read.
    // Only the generation crosses threads. The GUI owns the pending callback.
    struct Requests
    {
        std::atomic_uint generation{ 0 };
        unsigned reading = 0;
        BatteryHistoryReply reply;
    };

    const std::shared_ptr<Requests> requests = std::make_shared<Requests>();
    std::atomic_bool busy{ false }, retry{ false }, reload{ false };
    qint64 lastAttempt = -1;
    bool lastPowered = false;
    std::atomic<qint64> saved{ 0 };
    BatteryUsage totals;
    // The writer is serialized. Power events can read counters without waiting for it.
    std::atomic_int attempts{ 0 }, failed{ 0 }, slow{ 0 };
    std::atomic<qint64> lastUs{ 0 }, maxUs{ 0 }, totalUs{ 0 };
    // Destroy the pool before any data used by its worker.
    QThreadPool pool;
};
} // namespace kobalt::nickel
