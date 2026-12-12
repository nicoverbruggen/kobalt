#pragma once
#include "reader_session.h"
#include "engine/engine_activity.h"
#include "engine/engine_worker.h"
#include "support/qt_compat.h"
#include <QCoreApplication>
#include <utility>

namespace kobalt {
// The engine worker captures geometry for the frame being drawn or repaired.
ReaderMarkupFrame captureFrameMarkup(Engine &engine, const ReaderMarkupRequest &request,
                                     quint64 generation, qint64 imageKey);

template <typename Work>
void ReaderSession::EngineScheduler::enqueue(Work &&work, Qt::ConnectionType type)
{
    qt::invoke(engineWorker(), std::forward<Work>(work), type);
}

template <typename Work>
void ReaderSession::EngineScheduler::enqueueIdle(Work &&work)
{
    qt::invoke(engineWorkerForIdle(), std::forward<Work>(work), Qt::QueuedConnection);
}

template <typename Finished>
void ReaderSession::EngineScheduler::deliver(Finished &&finished)
{
    qt::invoke(qApp, std::forward<Finished>(finished), Qt::QueuedConnection);
}

// The engine thread runs `work`, then `finished` gets the result on the GUI
// thread while the session exists. `current` decides there whether the answer
// still applies. A stale answer becomes an empty result, or with Stale::Skip
// `finished` is not called.
template <typename Result, typename Work, typename Current, typename Finished>
void ReaderSession::EngineScheduler::query(Work work, Current current, Finished finished,
                                           Stale stale)
{
    auto engine = engine_;
    QPointer<ReaderSession> guard(&session);
    EngineScheduler::enqueue([engine, guard, work = std::move(work), current = std::move(current),
                              finished = std::move(finished), stale] {
        EngineJob activity;
        Result result = work(*engine);
        EngineScheduler::deliver([guard, result = std::move(result), current, finished, stale] {
            if (!guard)
                return;
            if (current(*guard))
                finished(result);
            else if (stale == Stale::Empty)
                finished(Result{});
        });
    });
}
} // namespace kobalt
