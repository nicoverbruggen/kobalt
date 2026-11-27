#include "engine/engine_worker.h"
#include "engine/engine_activity.h"
#include "support/main_thread.h"
#include "support/diagnostics.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QThread>

namespace kobalt {
namespace {
std::atomic<quint64> workRequests{ 0 };
std::atomic_bool runtimeSlowdown{ false };
thread_local EngineSlowdownScope *slowdownScope = nullptr;
} // namespace

void setEngineSlowdownEnabled(bool enabled)
{
    runtimeSlowdown.store(enabled);
}

bool engineSlowdownEnabled()
{
    return runtimeSlowdown.load();
}

int engineSlowdown()
{
    static const int factor = qBound(1, qgetenv("KOBALT_KOBO_EMULATION").toInt(), 100);
    return factor;
}

namespace {
// The job that runs on the worker, and the time up to which its work is
// already slowed. Used on the worker thread only.
QElapsedTimer *jobTimer = nullptr;
qint64 jobSlowedTo = 0;

void slowDown(bool all)
{
    const int factor = engineSlowdown();
    if (factor <= 1 || !jobTimer)
        return;
    const qint64 work = jobTimer->nsecsElapsed() - jobSlowedTo;
    // Short work waits for the next call. An empty job is not engine work.
    if (work < (all ? 200000 : 1000000))
        return;
    QThread::usleep(static_cast<unsigned long>(work / 1000 * (factor - 1)));
    jobSlowedTo = jobTimer->nsecsElapsed();
}

// Runs each engine job, then waits so that the job takes engineSlowdown()
// times as long. The wait keeps the worker busy, as the work does on a slow
// device: the next job, also one for a tap, starts after it.
class WorkerObject : public QObject
{
public:
    bool event(QEvent *event) override
    {
        const int factor = engineSlowdown();
        if (factor <= 1)
            return QObject::event(event);
        // A job can run another one from a nested event loop.
        if (jobTimer)
            return QObject::event(event);
        QElapsedTimer timer;
        timer.start();
        jobTimer = &timer;
        jobSlowedTo = 0;
        const bool handled = QObject::event(event);
        slowDown(true);
        jobTimer = nullptr;
        return handled;
    }
};
} // namespace

void engineSlowdownPause()
{
    if (slowdownScope)
        slowdownScope->checkpoint();
    if (jobTimer && QThread::currentThread() == engineWorkerState()->thread)
        slowDown(false);
}

EngineSlowdownScope::EngineSlowdownScope(bool enabled, std::function<bool()> cancelled)
    : cancelled(std::move(cancelled))
{
    // Direct engine tests can render on their main thread. Never delay it.
    if (!enabled || !engineSlowdownEnabled() || slowdownScope || !qApp
        || QThread::currentThread() == qApp->thread())
        return;
    owner = true;
    slowdownScope = this;
    timer.start();
}

EngineSlowdownScope::~EngineSlowdownScope()
{
    if (owner) {
        checkpoint();
        slowdownScope = nullptr;
    }
}

void EngineSlowdownScope::checkpoint()
{
    if (!owner || waiting || !engineSlowdownEnabled())
        return;
    // A cancellation callback can itself visit engineSlowdownPause().
    waiting = true;
    const qint64 start = timer.nsecsElapsed();
    const qint64 work = start - accounted;
    const qint64 until = start + work * 19;
    while (engineSlowdownEnabled() && !(cancelled && cancelled())) {
        const qint64 remaining = until - timer.nsecsElapsed();
        if (remaining <= 0)
            break;
        mainthread::blocking("engine-emulation-delay");
        QThread::usleep(static_cast<unsigned long>(qMin<qint64>(2000, (remaining + 999) / 1000)));
    }
    accounted = timer.nsecsElapsed();
    delayed += accounted - start;
    waiting = false;
}

const std::shared_ptr<EngineWorker> &engineWorkerState()
{
    static const auto state = [] {
        auto state = std::make_shared<EngineWorker>();
        auto *thread = state->thread = new QThread(qApp);
        thread->setStackSize(engineThreadStackBytes);
        auto *object = state->object = new WorkerObject;
        object->moveToThread(thread);
        QObject::connect(thread, &QThread::finished, object, &QObject::deleteLater);
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, thread, [state] {
            // Interrupt idle layout at its next checkpoint, including work parked for sleep.
            workRequests.fetch_add(1);
            state->thread->quit();
            engineActivity().pause(false);
            mainthread::AllowBlocking allow("application quits");
            mainthread::BlockingOperation operation("engine-worker-join");
            state->thread->wait();
            state->stopped.store(true);
        });
        thread->start();
        return state;
    }();
    return state;
}

namespace {
std::atomic<qint64> lastRequest{ 0 };

qint64 monotonicMilliseconds()
{
    static const QElapsedTimer clock = [] {
        QElapsedTimer timer;
        timer.start();
        return timer;
    }();
    return clock.elapsed();
}
} // namespace

QObject *engineWorker()
{
    const auto &state = engineWorkerState();
    // The worker queues its own next step through here too. That is not
    // work that waits behind it.
    if (QThread::currentThread() != state->thread) {
        workRequests.fetch_add(1);
        lastRequest.store(monotonicMilliseconds());
    }
    return state->object;
}

QObject *engineWorkerForIdle()
{
    return engineWorkerState()->object;
}

qint64 engineWorkQuietMilliseconds()
{
    return monotonicMilliseconds() - lastRequest.load();
}

quint64 engineWorkRequests()
{
    return workRequests.load();
}
} // namespace kobalt
