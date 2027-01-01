#include "reader_query.h"
#include "opening_job.h"
#include "header_footer.h"
#include "support/diagnostics.h"
#include "support/percentage_text.h"

namespace kobalt {

NavigationTarget ReaderSession::DocumentNavigator::takeTarget()
{
    return std::exchange(target_, {});
}

NavigationTarget::Handoff NavigationTarget::prepareHandoff(Engine &engine) const
{
    Handoff handoff;
    handoff.swap = true;
    if (delta)
        handoff.spread = engine.preparedSpreadTurn(delta, &handoff.swap);
    // Page numbers address the displayed chapter. Check the requested
    // spread while its column pair is still known.
    if (page >= 0) {
        handoff.numbered = true;
        handoff.swap = engine.go(page) && engine.prepareMatchingSpread();
    }
    return handoff;
}

bool NavigationTarget::apply(Engine &engine, const Handoff &handoff, int turned,
                             bool appearanceChanged, QString &error) const
{
    if (!anchor.isEmpty()
        && !(chapter >= 0 ? engine.goToChapter(chapter, anchor)
                          : engine.goTo(anchor, noteReference)))
        error = strings::get("error.could_not_find_that_passage");
    else if (page >= 0 && !handoff.numbered)
        engine.go(page);
    else if (fraction >= 0)
        engine.goToFraction(fraction);
    else if (handoff.swap && handoff.spread >= 0)
        return engine.go(handoff.spread);
    else if (delta) {
        if (appearanceChanged)
            turned = engine.turnTarget(engine.page(), delta);
        // A chapter window can need text that has no layout yet.
        if (turned == engine.page() || engine.partOfBook())
            return engine.turnInWindow(delta);
        engine.go(turned);
    }
    return false;
}

int ReaderSession::DocumentNavigator::takePendingTurn()
{
    return std::exchange(pendingTurn, 0);
}

bool ReaderSession::DocumentNavigator::canTurn() const
{
    return !session.retiring && !session.preview_ && session.openingResult_.ready()
            && session.scheduler.active() && session.pages() > 0
            && (!session.running || session.turning);
}

void ReaderSession::DocumentNavigator::cancelPendingTurn()
{
    pendingTurn = 0;
}

bool ReaderSession::DocumentNavigator::turn(int direction)
{
    if ((direction != -1 && direction != 1) || !canTurn())
        return false;
    if (session.running || pendingTurn) {
        if (pendingTurn != direction)
            diagnostic("page-turn-buffered",
                       { { "direction", direction }, { "replaced", pendingTurn != 0 } }, false);
        pendingTurn = direction;
        return true;
    }
    // An engine with the text of only some spine items continues past its
    // first and last page.
    if ((direction < 0 && session.page() == 0
         && !session.frame.state.value("continues_before").toBool())
        || (direction > 0 && session.nextPage() == session.page()
            && !session.frame.state.value("continues_after").toBool()))
        return false;
    clearTarget();
    target_.delta = direction;
    session.cancelSearch();
    session.scheduler.advance();
    session.dispatch(true);
    return true;
}

bool ReaderSession::DocumentNavigator::go(int target)
{
    // The worker may already have left the slice whose numbers are on screen.
    if (session.running && session.frame.state.contains("book_fraction"))
        return false;
    if (target < 0 || target >= session.pages())
        return false;
    clearTarget();
    target_.page = target;
    session.request();
    return true;
}

bool ReaderSession::DocumentNavigator::goToFraction(double fraction)
{
    if (!(fraction >= 0 && fraction <= 1))
        return false;
    clearTarget();
    target_.fraction = fraction;
    session.request();
    return true;
}

bool ReaderSession::DocumentNavigator::goTo(const QString &anchor, bool keepLayout,
                                            const QString &noteReference)
{
    if (anchor.isEmpty())
        return false;
    clearTarget();
    target_.keepLayout = keepLayout;
    target_.anchor = anchor;
    target_.noteReference = noteReference;
    session.request();
    return true;
}

bool ReaderSession::DocumentNavigator::goToChapter(int index)
{
    const auto list = session.chapters();
    if (index < 0 || index >= list.size() || list[index].position.isEmpty())
        return false;
    clearTarget();
    target_.anchor = list[index].position;
    target_.chapter = index;
    session.request();
    return true;
}

bool ReaderSession::DocumentNavigator::importPosition(const QString &location, bool native,
                                                      std::function<void(QString)> finished)
{
    if (session.running || session.retiring || !session.scheduler.active() || !session.layoutReady_)
        return false;
    cancelPendingTurn();
    session.cancelSearch();
    session.running = true;
    const auto job = session.scheduler.advance();
    auto engine = session.scheduler.engine();
    const auto positions = session.positions_;
    const auto markup = session.markupQueries.request();
    const auto markupGeneration = session.markupQueries.generation();
    QPointer<ReaderSession> guard(&session);
    const auto lease = session.scheduler.lease();
    EngineScheduler::enqueue([guard, engine, location, native, finished, job, lease, positions,
                              markup, markupGeneration, printed = session.usePublisherPageNumbers] {
        EngineJob activity;
        diagnostic("native-import-start");
        QString error;
        if (native) {
            // A codec can reject a passage without supplying an error message.
            if (!engine->goToPlatform(positions, location, &error) && error.isEmpty())
                error = strings::get("error.could_not_find_that_passage");
        } else if (!engine->goTo(location))
            error = strings::get("kosync.position_error");
        auto result = capture(*engine, positions, true, markup, markupGeneration, printed);
        diagnostic("native-import-end", { { "failed", !error.isEmpty() } });
        EngineScheduler::deliver([guard, result, error, finished, job, lease] {
            if (!guard) {
                return;
            }
            guard->completeFrameMarkup(
                    std::move(result), job, lease,
                    [guard, error, finished, job, lease](ReaderFrame result) {
                        if (!guard || guard->scheduler.lease() != lease)
                            return;
                        guard->running = false;
                        if (lease->revoked())
                            return;
                        if (job != guard->scheduler.revision()) {
                            // The owner saves the displayed position in finished().
                            // Wait for the requested layout before acknowledging it.
                            const auto position = result.state.value("position");
                            guard->dispatch(false, [guard, position, error, finished] {
                                if (error.isEmpty()
                                    && guard->frame.state.value("position") != position)
                                    finished(strings::get("error.could_not_find_that_passage"));
                                else
                                    finished(error);
                            });
                            return;
                        }
                        guard->frame = result;
                        finished(error);
                        if (!guard || guard->scheduler.lease() != lease || lease->revoked()
                            || guard->running || guard->scheduler.revision() != job)
                            return;
                        if (guard->updated)
                            guard->updated();
                        if (guard)
                            guard->searchService.startPending();
                        if (guard)
                            guard->openingPipeline.resumeIdleWork(0, job);
                    });
        });
    });
    return true;
}

void ReaderSession::DocumentNavigator::describeSyncedPosition(
        const QString &position, std::function<void(SyncedPositionDescription)> finished)
{
    const auto engine = session.scheduler.engine();
    const auto lease = session.scheduler.lease();
    const auto job = session.scheduler.revision();
    const bool ready = session.layoutReady_;
    QPointer<ReaderSession> guard(&session);
    EngineScheduler::enqueue([engine, guard, position, lease, job, ready, finished,
                              printed = session.usePublisherPageNumbers] {
        EngineJob activity;
        SyncedPositionDescription result;
        if (ready && lease && !lease->revoked()) {
            result.comparison.direction = engine->describePosition(
                    position, &result.chapter, &result.page, &result.comparison.error,
                    [lease] { return !lease->revoked(); });
            if (result.comparison.error.isEmpty()) {
                result.comparison.status = PositionComparison::Status::Compared;
                if (printed)
                    result.printedPage = engine->printedPageLabel(position);
            }
        }
        EngineScheduler::deliver([guard, lease, job, result, finished]() mutable {
            if (!guard)
                return;
            if (guard->scheduler.revision() != job || guard->running
                || guard->scheduler.lease() != lease || !lease || lease->revoked()) {
                result = {};
                result.comparison.status = PositionComparison::Status::Stale;
            }
            finished(std::move(result));
        });
    });
}

void ReaderSession::DocumentNavigator::compareNativePosition(
        const QString &location, std::function<void(PositionComparison)> finished)
{
    auto engine = session.scheduler.engine();
    const auto positions = session.positions_;
    QPointer<ReaderSession> guard(&session);
    const auto job = session.scheduler.revision();
    EngineScheduler::enqueue([engine, guard, location, finished, job, positions] {
        EngineJob activity;
        QString error;
        const int direction = engine->comparePlatformPosition(positions, location, &error);
        EngineScheduler::deliver([guard, direction, error, finished, job] {
            if (!guard)
                return;
            PositionComparison result;
            if (!guard->scheduler.current(job) || guard->running)
                result.status = PositionComparison::Status::Stale;
            else if (!error.isEmpty())
                result.error = error;
            else {
                result.status = PositionComparison::Status::Compared;
                result.direction = direction;
            }
            finished(result);
        });
    });
}

void ReaderSession::DocumentNavigator::nativePosition(
        std::function<void(QString, QString)> finished)
{
    const auto positions = session.positions_;
    const auto lease = session.scheduler.lease();
    session.scheduler.query<QPair<QString, QString>>(
            [positions](Engine &engine) {
                diagnostic("native-export-start");
                QString error;
                const auto location = engine.platformPosition(positions, &error);
                diagnostic("native-export-end",
                           { { "failed", !error.isEmpty() },
                             { "error_code", diagnosticErrorCode(error) } });
                return qMakePair(location, error);
            },
            // Reads positions from the book in memory, so a withdrawn source
            // lease does not change the answer. Only another book does.
            [lease](ReaderSession &current) { return current.scheduler.lease() == lease; },
            [finished = std::move(finished)](const QPair<QString, QString> &result) {
                finished(result.first, result.second);
            },
            Stale::Skip);
}

double ReaderSession::DocumentNavigator::progressFraction() const
{
    const auto fraction = session.frame.state.value("book_fraction");
    return fraction.isDouble() ? qBound(0.0, fraction.toDouble(), 1.0)
                               : pageProgressFraction(session.page(), session.pages());
}

int ReaderSession::DocumentNavigator::progressPercent() const
{
    const auto fraction = session.frame.state.value("book_fraction");
    if (fraction.isDouble()) {
        // When the estimate has page counts, keep exact percentages such as 29/50.
        if (session.bookPages() > 0 && session.bookPage() >= 0)
            return pageProgressPercent(session.bookPage(), session.bookPages());
        return qBound(0, int(fraction.toDouble() * 100), 100);
    }
    return pageProgressPercent(session.page(), session.pages());
}

int ReaderSession::DocumentNavigator::firstMainPage() const
{
    return qBound(0, session.frame.state.value("main_text_first").toInt() - 1,
                  qMax(0, session.bookPages() - 1));
}

int ReaderSession::DocumentNavigator::lastMainPage() const
{
    const int last = session.frame.state.value("main_text_last").toInt();
    return last > 0 ? qBound(firstMainPage(), last - 1, qMax(0, session.bookPages() - 1))
                    : session.bookPages() - 1;
}

int ReaderSession::DocumentNavigator::mainPages() const
{
    return qMax(0, lastMainPage() - firstMainPage() + 1);
}

int ReaderSession::DocumentNavigator::mainPage() const
{
    return session.bookPage() - firstMainPage();
}

double ReaderSession::DocumentNavigator::mainProgress() const
{
    if (firstMainPage() == 0 && lastMainPage() == session.bookPages() - 1)
        return progressFraction();
    return mainPage() < 0 ? 0 : pageProgressFraction(mainPage(), mainPages());
}

int ReaderSession::DocumentNavigator::mainPercent() const
{
    if (firstMainPage() == 0 && lastMainPage() == session.bookPages() - 1)
        return progressPercent();
    return mainPage() < 0 ? 0 : pageProgressPercent(mainPage(), mainPages());
}

int ReaderSession::DocumentNavigator::statsPercentTenths(bool wholeVolume) const
{
    if (!wholeVolume && mainPages() != session.bookPages())
        return mainPage() < 0 ? 0 : pageProgressTenths(mainPage(), mainPages());
    if (session.bookPages() > 0 && session.bookPage() >= 0)
        return pageProgressTenths(session.bookPage(), session.bookPages());
    return qBound(0, int(progressFraction() * 1000), 1000);
}

int ReaderSession::DocumentNavigator::statsPercent(bool wholeVolume) const
{
    if (!wholeVolume && mainPages() != session.bookPages())
        return mainPercent();
    return session.bookPages() > 0 ? pageProgressPercent(session.bookPage(), session.bookPages())
                                   : progressPercent();
}

// Resolve only the rows and scrubber positions the interface asks to display.
QString ReaderSession::DocumentNavigator::navigationPrintedPage(int index, bool chapter)
{
    if (index < 0 || session.frame.printedPages.isEmpty() || !session.layoutReady_ || session.busy()
        || !session.scheduler.lease())
        return {};
    const auto layout = session.layoutRevision();
    const bool window = session.frame.state.contains("book_fraction");
    if (layout != printedLayout_ || window != printedWindow_) {
        printedScreenLabels_.clear();
        printedChapterLabels_.clear();
        printedLayout_ = layout;
        printedWindow_ = window;
    }
    if (!chapter && window)
        return {};
    if (!chapter && index == session.page())
        return session.frame.printedPage;
    auto &labels = chapter ? printedChapterLabels_ : printedScreenLabels_;
    const auto found = labels.constFind(index);
    if (found != labels.constEnd())
        return found.value();
    labels.insert(index, {});
    QPointer<ReaderSession> guard(&session);
    const auto engine = session.scheduler.engine();
    const auto lease = session.scheduler.lease();
    const auto latest = session.scheduler.layouts();
    EngineScheduler::enqueue([guard, engine, lease, latest, layout, window, chapter, index] {
        EngineJob activity;
        if (lease->revoked() || latest->load() != layout || engine->partOfBook() != window)
            return;
        QString position;
        if (chapter) {
            const auto links = engine->chapters();
            if (index < links.size())
                position = engine->chapterBoundaryPosition(links, index);
        } else {
            QString citation;
            position = engine->pageStart(index, &citation);
            if (!citation.isEmpty())
                position = citation;
        }
        bool deferred = position.isEmpty();
        const auto label = engine->printedPageLabel(position, false, &deferred);
        EngineScheduler::deliver([guard, lease, layout, window, chapter, index, label, deferred] {
            if (!guard || guard->scheduler.lease() != lease || lease->revoked()
                || guard->layoutRevision() != layout || guard->navigator.printedLayout_ != layout
                || guard->navigator.printedWindow_ != window)
                return;
            auto &labels = chapter ? guard->navigator.printedChapterLabels_
                                   : guard->navigator.printedScreenLabels_;
            if (deferred)
                labels.remove(index);
            else
                labels.insert(index, label);
            if (!label.isEmpty() && guard->printedLabelsChanged)
                guard->printedLabelsChanged();
        });
    });
    return {};
}

QString ReaderSession::DocumentNavigator::displayPageLabel(int absolute, const QString &style) const
{
    return bookPageLabel(absolute, firstMainPage(), lastMainPage(), style);
}

QString ReaderSession::DocumentNavigator::displayBookPosition(const QString &style) const
{
    if (session.bookPages() <= 0)
        return strings::percentage(mainPercent());
    const auto label = displayPageLabel(session.bookPage(), style);
    if (mainPage() < 0 || mainPage() >= mainPages())
        return screenLabel(label, session.publisherPagesEnabled());
    return strings::get(session.publisherPagesEnabled() ? "stats.screen_of" : "stats.page_of")
            .arg(label)
            .arg(headerfooter::pageTotal(mainPages(), session.mainPagesEstimated()));
}

} // namespace kobalt
