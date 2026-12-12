#pragma once
#include "engine/engine.h"
#include "support/diagnostics.h"
#include <QElapsedTimer>
#include <atomic>
#include <functional>

namespace kobalt {
// One span for cancellable idle work, including early returns. Only diagnostic
// counters are sampled here; no storage or GUI access occurs on the engine worker.
class BackgroundDiagnostic
{
public:
    BackgroundDiagnostic(const char *work, Engine &engine, const std::function<bool()> &current)
        : work(work), engine(engine), current(current)
    {
        if (!diagnosticsActive())
            return;
        static std::atomic<quint64> sequence{ 0 };
        id = ++sequence;
        timer.start();
        diagnostic("engine-work-start",
                   { { "work", QString::fromLatin1(work) }, { "work_id", double(id) } }, false);
    }

    ~BackgroundDiagnostic()
    {
        if (!id)
            return;
        diagnostic("engine-work-end",
                   { { "work", QString::fromLatin1(work) },
                     { "work_id", double(id) },
                     { "elapsed_ms", timer.nsecsElapsed() / 1e6 },
                     { "completed", !current || current() },
                     { "cached_pages", engine.cachedPages() },
                     { "book_fraction", engine.bookFraction() },
                     { "loaded_pages", engine.pages() },
                     { "resources", engine.resourceStats() } },
                   false);
    }

private:
    const char *work;
    Engine &engine;
    const std::function<bool()> current;
    quint64 id = 0;
    QElapsedTimer timer;
};
} // namespace kobalt
