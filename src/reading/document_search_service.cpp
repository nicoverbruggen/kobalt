#include "reader_query.h"
#include "support/diagnostics.h"
#include <QPointer>
#include <utility>

namespace kobalt {
void ReaderSession::DocumentSearchService::interrupt()
{
    if (cancelled_) {
        cancelled_->store(true);
    }
    cancelled_.reset();
}

void ReaderSession::DocumentSearchService::cancel()
{
    request_ = {};
    interrupt();
}

void ReaderSession::DocumentSearchService::search(const QString &query,
                                                  std::function<void(SearchBatch)> finished,
                                                  SearchScope scope, const QString &origin,
                                                  bool details, SearchOptions options)
{
    cancel();
    if (query.size() > 256 || !finished)
        return;
    auto text = query.trimmed();
    if (text.isEmpty())
        return;
    request_ = { std::move(text), origin, scope, details, options, std::move(finished) };
    startPending();
}

void ReaderSession::DocumentSearchService::startPending()
{
    if (session.running || cancelled_ || !request_) {
        return;
    }
    if (session.retiring || !session.scheduler.active() || !session.frame.error.isEmpty()) {
        cancel();
        return;
    }
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    SearchCursor cursor;
    cursor.options = request_.options;
    cursor.useWholeBook = session.frame.state.value("whole_book_ready").toBool();
    // Each run starts with a fresh callback. Batches pass its mutable state forward.
    searchNext(cursor, 0, session.scheduler.revision(), cancelled_, request_.finished, true);
}

void ReaderSession::DocumentSearchService::resolveDetails(
        QVector<SearchHit> hits, SearchScope scope, const QString &origin,
        std::function<void(QVector<SearchHit>)> finished)
{
    if (session.running || session.retiring || !session.scheduler.active())
        return;
    const auto engine = session.scheduler.engine();
    const auto lease = session.scheduler.lease();
    const auto job = session.scheduler.revision();
    const auto latest = session.scheduler.frames();
    QPointer<ReaderSession> guard(&session);
    EngineScheduler::enqueue([engine, lease, job, latest, guard, hits, scope, origin, finished,
                              printed = session.usePublisherPageNumbers] {
        if (lease->revoked() || latest->load() != job)
            return;
        EngineJob activity;
        if (lease->revoked() || latest->load() != job)
            return;
        DiagnosticOperation timing("search-resolve-excerpts");
        auto result = engine->searchDetails(hits, scope, origin);
        if (printed)
            for (auto &hit : result)
                hit.printedPage = engine->printedPageLabel(hit.start);
        EngineScheduler::deliver([guard, lease, job, result, finished] {
            if (guard && guard->scheduler.lease() == lease && !lease->revoked()
                && guard->scheduler.revision() == job && !guard->running)
                finished(result);
        });
    });
}

void ReaderSession::DocumentSearchService::prepare()
{
    if (session.running || cancelled_ || request_ || session.retiring
        || !session.scheduler.active())
        return;
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    prepareNext(session.scheduler.revision(), cancelled_);
}

void ReaderSession::DocumentSearchService::prepareNext(quint64 job,
                                                       std::shared_ptr<std::atomic_bool> cancelled)
{
    const auto engine = session.scheduler.engine();
    const auto lease = session.scheduler.lease();
    QPointer<ReaderSession> guard(&session);
    EngineScheduler::enqueue([engine, lease, guard, job, cancelled] {
        if (cancelled->load() || !lease || lease->revoked())
            return;
        EngineJob activity;
        if (cancelled->load() || lease->revoked())
            return;
        const bool done = engine->prepareSearch();
        EngineScheduler::deliver([guard, lease, job, cancelled, done] {
            if (!guard || cancelled->load() || lease->revoked()
                || !guard->scheduler.matches(job, lease) || guard->running)
                return;
            if (done)
                guard->searchService.cancelled_.reset();
            else
                guard->searchService.prepareNext(job, cancelled);
        });
    });
}

void ReaderSession::DocumentSearchService::searchNext(SearchCursor cursor, int count, quint64 job,
                                                      std::shared_ptr<std::atomic_bool> cancelled,
                                                      std::function<void(SearchBatch)> finished,
                                                      bool reset)
{
    const auto engine = session.scheduler.engine();
    const auto lease = session.scheduler.lease();
    QPointer<ReaderSession> guard(&session);
    EngineScheduler::enqueue([engine, guard, cursor, count, job, cancelled, reset, lease,
                              query = request_.query, scope = request_.scope,
                              origin = request_.origin, details = request_.withDetails,
                              finished = std::move(finished)]() mutable {
        if (cancelled->load() || !lease || lease->revoked())
            return;
        EngineJob activity;
        if (cancelled->load() || lease->revoked())
            return;
        auto result = engine->searchText(
                query, cursor, count ? (details ? 32 : 512) : 1, scope, origin, details,
                [cancelled, lease] { return !cancelled->load() && !lease->revoked(); });
        result.reset = reset;
        EngineScheduler::deliver([guard, count, job, cancelled, result, lease,
                                  finished = std::move(finished)]() mutable {
            if (!guard || cancelled->load() || lease->revoked()
                || !guard->scheduler.matches(job, lease) || guard->running)
                return;
            // Keep the UI subscription after completion so reflow can replace
            // its anchors and details. Eager callers remain one-shot searches.
            auto &service = guard->searchService;
            if (result.done && service.request_.withDetails) {
                service.request_ = {};
                service.cancelled_.reset();
            }
            finished(result);
            // The callback can replace the query or destroy the session.
            if (guard && !cancelled->load() && !lease->revoked() && !result.done
                && guard->searchService.cancelled_ == cancelled
                && guard->scheduler.revision() == job && !guard->running)
                guard->searchService.searchNext(result.cursor, count + result.hits.size(), job,
                                                cancelled, std::move(finished), false);
        });
    });
}
} // namespace kobalt
