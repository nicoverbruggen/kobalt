#include "reader_query.h"
#include <QThread>

namespace kobalt {
namespace {
struct DocumentDeleter
{
    void operator()(Engine *value) const
    {
        EngineJob job;
        delete value;
    }
};

} // namespace

ReaderSession::EngineScheduler::EngineScheduler(ReaderSession &owner, const EngineFontInputs &fonts)
    : session(owner)
{
    const auto worker = engineWorkerState();
    engine_ = std::shared_ptr<Engine>(createEngine(fonts).release(), [worker](Engine *value) {
        // Session owners live on the GUI thread; queued jobs own the other
        // references. After the GUI has joined the worker, it can destroy a
        // retained document directly without touching either deleted Qt object.
        // While the worker runs, release stays on that thread. Owning the
        // queued value also releases it if shutdown discards the pending call.
        if (worker->stopped.load() || QThread::currentThread() == worker->thread) {
            DocumentDeleter{}(value);
            return;
        }
        auto release = std::make_shared<std::unique_ptr<Engine, DocumentDeleter>>(value);
        kobalt::qt::invoke(worker->object, [release] { release->reset(); }, Qt::QueuedConnection);
    });
}

ReaderSession::EngineScheduler::EngineScheduler(ReaderSession &owner,
                                                std::shared_ptr<Engine> retained)
    : session(owner), engine_(std::move(retained))
{
}

void ReaderSession::EngineScheduler::stop()
{
    invalidateLayout();
    cancelPreview();
    session.renderProgressChanged = {};
    cancelOwnedSource();
    frames_->fetch_add(1);
    session.cancelSearch();
}

void ReaderSession::EngineScheduler::drain(std::function<void()> finished)
{
    enqueue([finished] { deliver(finished); });
}

void ReaderSession::EngineScheduler::cancelOwnedSource()
{
    if (ownsLease_)
        endSource(SourceLease::End::Cancelled);
}

void ReaderSession::EngineScheduler::borrowSource(const EngineScheduler &source)
{
    cancelOwnedSource();
    ownsLease_ = false;
    lease_ = source.lease_;
}

void ReaderSession::EngineScheduler::endSource(SourceLease::End reason)
{
    session.layoutReady_ = false;
    invalidateLayout();
    session.cancelSearch();
    cancelPreview();
    session.cancelPendingTurn();
    if (lease_) {
        if (reason == SourceLease::End::Revoked)
            lease_->revoke();
        else
            lease_->cancel();
    }
    session.clearRenderProgress();
}

quint64 ReaderSession::EngineScheduler::advance()
{
    ++revision_;
    frames_->store(revision_);
    return revision_;
}

void ReaderSession::EngineScheduler::beginOpening(const std::shared_ptr<SourceLease> &source)
{
    cancelOwnedSource();
    ++revision_;
    session.layoutReady_ = false;
    invalidateLayout();
    session.layoutClock_.start();
    session.layoutReadyMilliseconds_ = -1;
    ++session.layoutStarts_;
    // A preview session shares the engine's progress with the reader.
    if (!session.preview_)
        engine_->progress->reset();
    frames_->store(revision_);
    session.cancelSearch();
    lease_ = source;
    ownsLease_ = true;
}

void ReaderSession::EngineScheduler::beginPreview()
{
    ++revision_;
    invalidateLayout();
    frames_->store(revision_);
}
} // namespace kobalt
