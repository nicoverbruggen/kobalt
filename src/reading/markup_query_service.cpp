#include "reader_query.h"
#include "opening_job.h"

namespace kobalt {
ReaderMarkupFrame captureFrameMarkup(Engine &engine, const ReaderMarkupRequest &request,
                                     quint64 generation, qint64 imageKey)
{
    ReaderMarkupFrame result;
    result.request = request;
    result.generation = generation;
    result.imageKey = imageKey;
    if (request.saved.isEmpty() && request.draftStart.isEmpty()) {
        return result;
    }
    QVector<QPair<QString, QString>> ranges;
    ranges.reserve(request.saved.size());
    for (const auto &range : request.saved) {
        ranges.append(qMakePair(range.start, range.end));
    }
    // Only intersecting source ranges reach segment or caret geometry. A book
    // with marks elsewhere keeps the unmarked destination's geometry fast path.
    const auto visible = engine.visibleRanges(ranges);
    int remaining = 65536;
    // A moving draft does not change the saved-range index. Give its geometry
    // the budget first so overlapping saved marks cannot hide the selection.
    if (!request.draftStart.isEmpty()
        && engine.rangeVisible(request.draftStart, request.draftEnd)) {
        engineActivity().checkpoint();
        ++result.resolvedRanges;
        result.draft = engine.annotationGeometry(request.draftStart, request.draftEnd);
        if (result.draft.rectangles.size() > remaining) {
            result.draft.rectangles.resize(remaining);
        }
        remaining -= result.draft.rectangles.size();
    }
    for (const int index : visible) {
        engineActivity().checkpoint();
        if (remaining <= 0) {
            break;
        }
        ++result.resolvedRanges;
        const auto &range = request.saved[index];
        auto rectangles = engine.rangeRects(range.start, range.end);
        if (rectangles.size() > remaining) {
            rectangles.resize(remaining);
        }
        remaining -= rectangles.size();
        result.saved.append({ std::move(rectangles), range.color, range.style });
    }
    return result;
}

BookmarkLocations captureBookmarkLocations(Engine &engine, const QStringList &positions,
                                           bool rangeEndpoints, bool sourceOrder,
                                           const std::function<bool()> &current, bool printed)
{
    BookmarkLocations result;
    result.pages = engine.pagesOf(positions, rangeEndpoints, sourceOrder ? &result.order : nullptr,
                                  current);
    result.bookPages = result.pages;
    if (engine.partOfBook()) {
        result.bookPages = engine.bookPages(positions, current, rangeEndpoints);
        for (int &page : result.bookPages)
            page = page > 0 ? page - 1 : -1;
    }
    for (const auto &position : positions) {
        if (current && !current())
            return {};
        result.chapters.append(engine.chapterTitle(position));
        if (printed)
            result.printedPages.append(engine.printedPageLabel(
                    position, rangeEndpoints && result.printedPages.size() % 2 == 1));
    }
    return result;
}

// Screen coordinates expire on a turn. A document range can still be valid
// while a turn is running, so those queries check their own revision instead.
template <typename Result, typename Work>
void ReaderSession::MarkupQueryService::screenQuery(Work work, std::function<void(Result)> finished,
                                                    Stale stale)
{
    const auto job = session.scheduler.revision();
    session.scheduler.query<Result>(
            std::move(work),
            [job](ReaderSession &owner) { return owner.scheduler.current(job) && !owner.running; },
            std::move(finished), stale);
}

void ReaderSession::MarkupQueryService::bookmarkPageLabels(
        QStringList positions, std::function<void(BookmarkLocations)> finished, bool rangeEndpoints,
        bool wantPrinted)
{
    const auto layout = session.layoutRevision();
    const auto lease = session.scheduler.lease();
    bookmarkLocations(
            positions,
            [this, positions, layout, lease, rangeEndpoints, wantPrinted,
             finished](BookmarkLocations result) {
                // My Words needs a label for this position even when the chapter gives
                // way to the whole book while its first lookup is queued.
                if (layout != session.layoutRevision() && session.layoutReady_
                    && session.scheduler.active(lease)) {
                    bookmarkPageLabels(positions, finished, rangeEndpoints, wantPrinted);
                    return;
                }
                finished(std::move(result));
            },
            rangeEndpoints, false, {}, wantPrinted);
}

void ReaderSession::MarkupQueryService::bookmarkLocations(
        QStringList positions, std::function<void(BookmarkLocations)> finished, bool rangeEndpoints,
        bool sourceOrder, std::shared_ptr<std::atomic_bool> cancelled, bool wantPrinted)
{
    const auto latest = session.scheduler.layouts();
    const auto job = latest->load();
    const auto lease = session.scheduler.lease();
    const bool ready = session.layoutReady_;
    session.scheduler.query<BookmarkLocations>(
            [positions, job, latest, lease, ready, rangeEndpoints, sourceOrder, cancelled,
             printed = wantPrinted && session.usePublisherPageNumbers](Engine &engine) {
                const auto current = [latest, job, lease, ready, cancelled] {
                    return ready && latest->load() == job && lease && !lease->revoked()
                            && (!cancelled || !cancelled->load());
                };
                return current() ? captureBookmarkLocations(engine, positions, rangeEndpoints,
                                                            sourceOrder, current, printed)
                                 : BookmarkLocations{};
            },
            [job, lease, cancelled](ReaderSession &owner) {
                return owner.scheduler.currentLayout(job, lease)
                        && (!cancelled || !cancelled->load());
            },
            std::move(finished));
}

void ReaderSession::MarkupQueryService::intersectingRanges(
        const QString &start, const QString &end, QVector<QPair<QString, QString>> ranges,
        std::function<void(QVector<int>)> finished)
{
    const auto latest = session.scheduler.layouts();
    const auto job = latest->load();
    const auto lease = session.scheduler.lease();
    const bool ready = session.layoutReady_;
    session.scheduler.query<QVector<int>>(
            [job, latest, lease, ready, start, end, ranges = std::move(ranges)](Engine &engine) {
                return ready && latest->load() == job && lease && !lease->revoked()
                        ? engine.intersectingRanges(start, end, ranges)
                        : QVector<int>();
            },
            [job, lease](ReaderSession &owner) {
                return owner.scheduler.currentLayout(job, lease);
            },
            std::move(finished));
}

void ReaderSession::MarkupQueryService::annotationPageEdges(
        std::function<void(AnnotationPageEdges)> finished)
{
    screenQuery<AnnotationPageEdges>([](Engine &engine) { return engine.annotationPageEdges(); },
                                     std::move(finished));
}

void ReaderSession::MarkupQueryService::annotationTokenAt(
        QPoint point, std::function<void(AnnotationToken)> finished, const QString &boundary,
        bool start)
{
    screenQuery<AnnotationToken>(
            [point, boundary, start](Engine &engine) {
                return boundary.isEmpty() ? engine.annotationTokenAt(point)
                                          : engine.annotationDragTokenAt(point, boundary, start);
            },
            std::move(finished));
}

void ReaderSession::MarkupQueryService::annotationRange(const QString &startTokenStart,
                                                        const QString &startTokenEnd,
                                                        const QString &endTokenStart,
                                                        const QString &endTokenEnd,
                                                        std::function<void(TextRange)> finished,
                                                        bool endTokenPolicy, bool startTokenPolicy)
{
    const auto job = session.scheduler.revision();
    const auto latest = session.scheduler.frames();
    // A range is a position in the document, so it stays valid while a page
    // turn runs. It needs only the same frame.
    session.scheduler.query<TextRange>(
            [job, startTokenStart, startTokenEnd, endTokenStart, endTokenEnd, endTokenPolicy,
             startTokenPolicy, latest](Engine &engine) {
                return engine.annotationRange(startTokenStart, startTokenEnd, endTokenStart,
                                              endTokenEnd, endTokenPolicy, startTokenPolicy,
                                              [latest, job] { return latest->load() == job; });
            },
            [job](ReaderSession &owner) { return owner.scheduler.current(job); },
            std::move(finished));
}

void ReaderSession::MarkupQueryService::annotationRange(const QString &start, const QString &end,
                                                        std::function<void(TextRange)> finished)
{
    const auto job = session.scheduler.revision();
    // A document range: see the token overload.
    session.scheduler.query<TextRange>(
            [start, end](Engine &engine) { return engine.annotationRange(start, end); },
            [job](ReaderSession &owner) { return owner.scheduler.current(job); },
            std::move(finished));
}

void ReaderSession::MarkupQueryService::textRange(const QString &start, const QString &end,
                                                  std::function<void(TextRange)> finished,
                                                  bool withContext)
{
    const auto latest = session.scheduler.layouts();
    const auto job = latest->load();
    const auto lease = session.scheduler.lease();
    const bool ready = session.layoutReady_;
    session.scheduler.query<TextRange>(
            [job, latest, lease, ready, start, end, withContext](Engine &engine) {
                return ready && latest->load() == job && lease && !lease->revoked()
                        ? engine.textRange(start, end, withContext)
                        : TextRange();
            },
            [job, lease](ReaderSession &owner) {
                return owner.scheduler.currentLayout(job, lease);
            },
            std::move(finished));
}

void ReaderSession::MarkupQueryService::wordAt(QPoint point,
                                               std::function<void(WordSelection)> finished)
{
    if (session.running)
        return;
    screenQuery<WordSelection>([point](Engine &engine) { return engine.wordAt(point); },
                               std::move(finished), Stale::Skip);
}

void ReaderSession::MarkupQueryService::imageAt(QPoint point, std::function<void(QImage)> finished,
                                                const QString &resource)
{
    if (session.running)
        return;
    // The worker reads the image before it lays out another size, so the image
    // stays valid when the page changes before the answer arrives.
    session.scheduler.query<QImage>(
            [point, resource](Engine &engine) { return engine.imageAt(point, resource); },
            [lease = session.scheduler.lease()](ReaderSession &owner) {
                return owner.scheduler.active(lease);
            },
            std::move(finished));
}

bool ReaderSession::MarkupQueryService::linkDetails(const QString &source,
                                                    std::function<void(LinkDetails)> finished,
                                                    std::function<bool()> current,
                                                    LinkLookup lookup,
                                                    std::function<void()> dropped)
{
    if (session.running || !session.scheduler.active())
        return false;
    auto engine = session.scheduler.engine();
    QPointer<ReaderSession> guard(&session);
    const auto job = session.scheduler.revision();
    const auto stillCurrent = [latest = session.scheduler.frames(), job,
                               lease = session.scheduler.lease(), current] {
        return latest->load() == job && !lease->revoked() && (!current || current());
    };
    EngineScheduler::enqueue([engine, guard, job, source, finished, stillCurrent, lookup, dropped] {
        EngineJob activity;
        LinkDetails result;
        const bool looked = stillCurrent();
        if (looked)
            result = engine->linkDetails(source, true, stillCurrent, lookup);
        EngineScheduler::deliver([guard, job, result, finished, stillCurrent, looked, dropped] {
            if (!guard)
                return;
            if (looked && guard->scheduler.current(job) && !guard->running && stillCurrent())
                finished(result);
            else if (dropped)
                dropped();
        });
    });
    return true;
}

void ReaderSession::MarkupQueryService::completeFrameMarkup(
        ReaderFrame &&result, quint64 job, const std::shared_ptr<SourceLease> &lease,
        std::function<void(ReaderFrame)> finished)
{
    if (!session.scheduler.matches(job, lease) || !lease || lease->revoked()
        || result.image.isNull() || !result.error.isEmpty()) {
        finished(std::move(result));
        return;
    }
    if (result.markup.request == request_) {
        result.markup.generation = generation_;
        finished(std::move(result));
        return;
    }
    if (request_.draftStart.isEmpty() && result.markup.request.saved == request_.saved) {
        result.markup.request = request_;
        result.markup.generation = generation_;
        result.markup.draft = {};
        finished(std::move(result));
        return;
    }
    // A close, edit or recolor can change markup while a page is rendering.
    // Correct only its geometry before publishing or advancing a buffered turn.
    // One pending frame and one bounded geometry job remain owned by this chain.
    const auto request = request_;
    const auto generation = generation_;
    const auto engine = session.scheduler.engine();
    const auto latest = session.scheduler.frames();
    QPointer<ReaderSession> guard(&session);
    EngineScheduler::enqueue([engine, guard, latest, result = std::move(result), request,
                              generation, job, lease, finished]() mutable {
        EngineJob activity;
        if (latest->load() == job && lease && !lease->revoked()) {
            result.markup =
                    captureFrameMarkup(*engine, request, generation, result.image.cacheKey());
        }
        EngineScheduler::deliver(
                [guard, result = std::move(result), job, lease, finished]() mutable {
                    if (guard) {
                        guard->markupQueries.completeFrameMarkup(std::move(result), job, lease,
                                                                 std::move(finished));
                    }
                });
    });
}

quint64 ReaderSession::MarkupQueryService::setMarkup(const ReaderMarkupRequest &request)
{
    if (request.saved.size() > 2000) {
        return generation_;
    }
    const auto valid = [](const QString &anchor) {
        return !anchor.isEmpty() && anchor.size() <= 4096;
    };
    // Draft moves share the already validated saved ranges.
    const bool savedChanged = request.saved != request_.saved;
    if (savedChanged) {
        for (const auto &range : request.saved) {
            if (!valid(range.start) || !valid(range.end))
                return generation_;
        }
    }
    if ((!request.draftStart.isEmpty() || !request.draftEnd.isEmpty())
        && (!valid(request.draftStart) || !valid(request.draftEnd))) {
        return generation_;
    }
    if (savedChanged || request.draftStart != request_.draftStart
        || request.draftEnd != request_.draftEnd) {
        request_ = request;
        ++generation_;
    }
    return generation_;
}

void ReaderSession::MarkupQueryService::captureMarkup(std::function<void(bool)> finished)
{
    if (session.running || session.frame.image.isNull() || !session.scheduler.active()) {
        finished(false);
        return;
    }
    const auto request = request_;
    const auto generation = generation_;
    const auto imageKey = session.frame.image.cacheKey();
    if (request.saved.isEmpty() && request.draftStart.isEmpty()) {
        session.frame.markup = {};
        session.frame.markup.request = request;
        session.frame.markup.generation = generation;
        session.frame.markup.imageKey = imageKey;
        finished(true);
        return;
    }
    const auto engine = session.scheduler.engine();
    const auto job = session.scheduler.revision();
    const auto lease = session.scheduler.lease();
    const auto latest = session.scheduler.frames();
    QPointer<ReaderSession> guard(&session);
    EngineScheduler::enqueue([engine, guard, job, lease, latest, request, generation, imageKey,
                              finished] {
        EngineJob activity;
        const bool prepared = latest->load() == job && lease && !lease->revoked();
        auto result = prepared ? captureFrameMarkup(*engine, request, generation, imageKey)
                               : ReaderMarkupFrame();
        EngineScheduler::deliver([guard, job, lease, result = std::move(result), generation,
                                  imageKey, finished, prepared]() mutable {
            if (!guard) {
                return;
            }
            const bool current = prepared && guard->scheduler.revision() == job && !guard->running
                    && guard->scheduler.active(lease) && guard->markupGeneration() == generation
                    && guard->frame.image.cacheKey() == imageKey;
            if (current) {
                guard->frame.markup = std::move(result);
            }
            finished(current);
        });
    });
}

void ReaderSession::MarkupQueryService::annotationGeometry(
        const QString &start, const QString &end, std::function<void(AnnotationGeometry)> finished)
{
    if (session.running) {
        return;
    }
    screenQuery<AnnotationGeometry>(
            [start, end](Engine &engine) { return engine.annotationGeometry(start, end); },
            std::move(finished), Stale::Skip);
}

void ReaderSession::MarkupQueryService::rangeRects(const QString &start, const QString &end,
                                                   std::function<void(QVector<QRect>)> finished)
{
    if (session.running)
        return;
    screenQuery<QVector<QRect>>(
            [start, end](Engine &engine) { return engine.rangeRects(start, end); },
            std::move(finished), Stale::Skip);
}

void ReaderSession::MarkupQueryService::rangeRects(QVector<QPair<QString, QString>> ranges,
                                                   std::function<void(QVector<QRect>)> finished)
{
    if (session.running) {
        return;
    }
    screenQuery<QVector<QRect>>(
            [ranges = std::move(ranges)](Engine &engine) {
                QVector<QRect> rectangles;
                for (const auto &range : ranges) {
                    rectangles += engine.rangeRects(range.first, range.second);
                }
                return rectangles;
            },
            std::move(finished), Stale::Skip);
}

void ReaderSession::MarkupQueryService::rangeRectGroups(
        QVector<QPair<QString, QString>> ranges,
        std::function<void(QVector<QVector<QRect>>)> finished)
{
    if (session.running) {
        return;
    }
    if (ranges.size() > 2000) {
        finished({});
        return;
    }
    screenQuery<QVector<QVector<QRect>>>(
            [ranges = std::move(ranges)](Engine &engine) {
                QVector<QVector<QRect>> groups;
                groups.reserve(ranges.size());
                int remaining = 65536;
                for (const auto &range : ranges) {
                    auto rectangles = remaining > 0 ? engine.rangeRects(range.first, range.second)
                                                    : QVector<QRect>();
                    if (rectangles.size() > remaining) {
                        rectangles.resize(remaining);
                    }
                    remaining -= rectangles.size();
                    groups.append(std::move(rectangles));
                }
                return groups;
            },
            std::move(finished), Stale::Skip);
}

} // namespace kobalt
