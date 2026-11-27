#pragma once
#include <atomic>
#include <memory>
#include <functional>
#include <QElapsedTimer>

class QObject;
class QThread;

namespace kobalt {
// The stack of every thread that lays out a book: the engine worker and the
// whole-book build. Layout and drawing call themselves once per nested element.
// The platform default differs: 524 KiB for a secondary thread on macOS, the
// process stack limit on Linux. Stack pages cost memory only once they are used.
constexpr unsigned engineThreadStackBytes = 8 * 1024 * 1024;

// Shared queue for reader sessions and their coordinate probes. Separate
// documents must not access CREngine's global fonts and caches concurrently.
QObject *engineWorker();
// Counts the times another thread asked for the worker, which it does to
// queue work. Long idle work on the worker reads it: a new value means
// that work waits behind it, such as a lookup, a sleep cover or a close.
quint64 engineWorkRequests();
// The milliseconds since another thread last asked for the worker: how long
// nobody has wanted anything from the engine.
qint64 engineWorkQuietMilliseconds();
// The worker for a step of idle work that continues after a wait. It does
// not count as a request and does not end the quiet time.
QObject *engineWorkerForIdle();

// For judging speed on a desktop: KOBALT_KOBO_EMULATION=20 in the environment
// makes every engine job take 20 times as long, which is about the speed of
// a Kobo. The engine does the work, then the worker waits for the rest of
// the time. One without the variable.
int engineSlowdown();
// Inside an engine job: waits for the work done since the last call, so that
// long work is slowed evenly and a stop request is seen as late as on the
// device, not later. Does nothing outside a job or without a slowdown.
void engineSlowdownPause();

// Desktop test control. Only explicitly scoped rendering work is delayed.
void setEngineSlowdownEnabled(bool enabled);
bool engineSlowdownEnabled();

class EngineSlowdownScope
{
public:
    explicit EngineSlowdownScope(bool enabled = true, std::function<bool()> cancelled = {});
    ~EngineSlowdownScope();
    EngineSlowdownScope(const EngineSlowdownScope &) = delete;
    EngineSlowdownScope &operator=(const EngineSlowdownScope &) = delete;
    void checkpoint();

    double addedMilliseconds() const { return delayed / 1e6; }

private:
    QElapsedTimer timer;
    std::function<bool()> cancelled;
    qint64 accounted = 0, delayed = 0;
    bool owner = false, waiting = false;
};

struct EngineWorker
{
    QThread *thread = nullptr;
    QObject *object = nullptr;
    std::atomic_bool stopped{ false };
};

// One worker serializes CREngine's process-global font state across closing
// sessions and new openings. The state outlives the worker so retained
// documents can still be released during application destruction.
const std::shared_ptr<EngineWorker> &engineWorkerState();
} // namespace kobalt
