#include "reader_session.h"
#include "support/document_title.h"
#include "background_diagnostic.h"
#include "opening_job.h"
#include "publication/book_provider.h"
#include "reader_query.h"
#include "rendering_mode.h"
#include "engine/engine_activity.h"
#include "engine/engine_worker.h"
#include "engine/chapter_cache.h"
#include "storage/reader_storage.h"
#include "render/page_content.h"
#include "settings/typography.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "sync/kosync.h"
#include <QFileInfo>
#include <algorithm>
#include <utility>

namespace kobalt {
namespace {
// Counts one neighbour job from the moment it is queued until it ends.
class NeighbourJob
{
public:
    explicit NeighbourJob(std::shared_ptr<std::atomic_int> count) : count(std::move(count))
    {
        ++*this->count;
    }

    ~NeighbourJob() { --*count; }

    NeighbourJob(const NeighbourJob &) = delete;
    NeighbourJob &operator=(const NeighbourJob &) = delete;

private:
    std::shared_ptr<std::atomic_int> count;
};

// Draws the pages beside the current one, so the next turn finds its image in
// the cache. `direction` is the turn that led here; the page further that way
// is the likelier next one and goes first. Stops when `current` reports a newer
// request, because that request's page matters more than a page nobody asked for.
void prepareNeighbours(Engine &engine, int direction, const std::function<bool()> &current)
{
    BackgroundDiagnostic diagnostic("Neighbour pages and chapters", engine, current);
    EngineSlowdownScope slowdown(true, [&current] { return current && !current(); });
    const auto pages = [&] {
        for (const int step : { direction < 0 ? -1 : 1, direction < 0 ? 1 : -1 }) {
            if (current && !current())
                return;
            engineActivity().checkpoint();
            const int target = engine.turnTarget(engine.page(), step);
            if (target == engine.page())
                continue;
            engine.image(target);
            engine.prepareDamage(engine.page(), target);
        }
    };
    // Prepare the next turn first. Only chapter layout can advance to
    // another slice and drop those pages while preparing the next part.
    pages();
    if ((current && !current()) || !engine.partOfBook())
        return;
    engine.prepareAhead(current);
    pages();
}

void capturePageCoordinates(QJsonObject &state, Engine &engine)
{
    state["page"] = engine.page();
    state["pages"] = engine.pages();
    state["next_page"] = engine.turnTarget(engine.page(), 1);
    state["continues_before"] = engine.continuesBefore();
    state["continues_after"] = engine.continuesAfter();
    if (engine.partOfBook())
        state["slice_start"] = engine.pageStart(0);
}

} // namespace

// `neighbours` is false when the caller hands the frame to the screen first
// and prepares the neighbour pages afterwards.
ReaderFrame capture(Engine &engine, const PositionCodec &positions, bool neighbours,
                    const ReaderMarkupRequest &markup, quint64 markupGeneration, bool printed,
                    QJsonObject *times)
{
    engineActivity().checkpoint();
    QElapsedTimer step;
    step.start();
    const auto took = [&](const char *name) {
        if (times)
            (*times)[QLatin1String(name)] = step.nsecsElapsed() / 1e6;
        step.start();
    };
    ReaderFrame result;
    result.image = engine.image(engine.page());
    result.formattingWarning = pageFormattingWarning(result.image);
    took("image_ms");
    result.markup = captureFrameMarkup(engine, markup, markupGeneration, result.image.cacheKey());
    took("markup_ms");
    result.links = engine.pageLinks();
    took("links_ms");
    result.state = engine.state();
    took("state_ms");
    result.nativePosition = engine.platformPosition(positions, &result.nativePositionError);
    took("position_ms");
    captureChapters(result, engine);
    took("chapters_ms");
    QString citation;
    const bool showLabels = printed && !result.printedPages.isEmpty();
    result.pageStart = engine.pageStart(engine.page(), showLabels ? &citation : nullptr);
    if (showLabels) {
        const auto &label = citation.isEmpty() ? result.pageStart : citation;
        result.printedPage = engine.printedPageLabel(label);
        const auto position = result.state.value("note_reference")
                                      .toString(result.state.value("position").toString());
        result.printedPosition =
                position == label ? result.printedPage : engine.printedPageLabel(position);
    }
    took("page_start_ms");
    capturePageCoordinates(result.state, engine);
    if (result.formattingWarning)
        diagnostic("page-formatting-warning",
                   { { "page", engine.page() }, { "position", result.state.value("position") } });

    // The header can show it. The engine measured it while it loaded.
    if (const qint64 loadMs = engine.chapterLoadMilliseconds(); loadMs >= 0)
        result.state["chapter_load_ms"] = double(loadMs);
    result.state["text_font_face"] = engine.textFontFace();
    result.state["embedded_font_count"] = engine.embeddedFontCount();
    result.title = engine.title();
    result.fonts = engine.fontFaces();
    result.fontCatalog = engine.fontCatalog();
    engineActivity().checkpoint();
    if (neighbours) {
        prepareNeighbours(engine, 1, {});
        capturePageCoordinates(result.state, engine);
        engineActivity().checkpoint();
    }
    result.state["cached_pages"] = engine.cachedPages();
    result.resources = engine.resourceStats();
    // The resource cache remembers a failed read across turns. A usable page
    // can still refresh, even if an earlier read failed on a different page.
    const auto problem = engine.resourceError();
    if (!problem.isEmpty()) {
        if (result.image.isNull() || engine.pages() <= 0 || engine.resourcesCancelled())
            result.error = problem;
        else
            result.resourceWarning = problem;
    }
    return result;
}

void ReaderSession::inspectFile(const BookProvider &provider, BookRequest request,
                                std::shared_ptr<SourceLease> lease,
                                std::function<void(std::shared_ptr<const InspectedSource>)> done)
{
    request.lease = lease;
    EngineScheduler::enqueue(
            [provider, request = std::move(request), lease, done = std::move(done)]() mutable {
                EngineJob activity;
                if (lease->revoked())
                    return;
                auto source = std::make_shared<InspectedSource>();
                source->leaseGeneration = lease->generation();
                source->providerCacheKey = provider.cacheKey();
                source->allowDocumentCache = provider.allowsDiskCache();
                if (provider.id == "fb2" && source->allowDocumentCache
                    && !request.cacheDirectory.isEmpty()) {
                    if (QFileInfo(request.cacheDirectory).isSymLink()
                        || (request.migrateKoboCache
                            && !storage::prepareDocumentCache(
                                    { QFileInfo(request.cacheDirectory).absolutePath() },
                                    [&lease] { return lease->revoked(); })))
                        request.cacheDirectory.clear();
                    else
                        request.chapterCache = chapterCacheFile;
                }
                auto endpoint = provider.open(request, source.get(), nullptr);
                if (request.chapterCache && !source->providerCacheKey.isEmpty())
                    source->chapterCacheDirectory = request.cacheDirectory;
                if (endpoint)
                    source->resources = endpoint->resources(lease);
                if (!lease->revoked())
                    done(std::move(source));
            });
}

void ReaderSession::BookOpeningPipeline::open(OpenRequest request,
                                              std::function<void(OpeningResult)> finished,
                                              OpeningProgress progress,
                                              std::function<void(QImage)> coverReady,
                                              std::function<void()> reusing)
{
    resetPagination();
    session.fullDocumentPending_ = false;
    session.syncDigest_.clear();
    session.syncPath_ = request.path;
    session.syncFilename_ =
            QFileInfo(request.syncFilename.isNull() ? request.path : request.syncFilename)
                    .fileName();
    session.syncFilenameDigest_ = kosync::filenameDigest(session.syncFilename_);
    session.sourceTitle_.clear();
    session.scheduler.beginOpening(request.lease);
    session.waitingForFirstPaint = request.waitForFirstPaint;
    session.positions_ = request.positions;
    const auto positions = session.positions_;
    const auto markup = session.markupQueries.request();
    const auto markupGeneration = session.markupQueries.generation();
    const auto lease = session.scheduler.lease();
    const auto path = std::move(request.path), identity = std::move(request.identity);
    const auto size = request.size;
    const bool restartAtStart = request.restartAtStart, keepPosition = request.keepPosition;
    session.reloadOpening = keepPosition;
    auto saved = std::move(request.saved);
    session.temporaryAppearance = request.temporaryAppearance;
    auto original = request.originalAppearance;
    appearance::migrateLineSpacing(original);
    session.originalAppearance = appearance::SavedInput(original);
    session.benchmarkForwardTurns_ = session.benchmarkBackwardTurns_ = 0;
    const auto pinnedAppearance = session.temporaryAppearance;
    const auto appearanceDefaults = std::move(request.appearanceDefaults);
    const auto nativeLocation = std::move(request.platformLocation);
    const auto documentCachePath = std::move(request.documentCachePath);
    const auto userStyleSheetPath = std::move(request.userStyleSheetPath);
    const auto factory = std::move(request.resources);
    session.running = true;
    session.retiring = false;
    session.loadingImage = false;
    session.imageRetries.clear();
    session.preview_ = false;
    session.openingPreview_.reset();
    session.desiredChapterMode = -1;
    session.desiredSize = size;
    session.navigator.clearTarget();
    session.turning = false;
    session.cancelPendingTurn();
    QPointer<ReaderSession> guard(&session);
    auto engine = session.scheduler.engine();
    // A failed open may still have inspected this archive and recorded its
    // fingerprint. It is not a retained readable document, even on this facade.
    const auto retainedHash = session.openingResult_.ready() && session.frame.error.isEmpty()
                    && session.identity_ == identity
            ? session.fingerprint
            : QByteArray();
    const auto retainedSettings = session.frame.state;
    session.frame.formattingWarning = false;
    const auto systemFont = session.placeholderFamily_;
    const auto job = session.scheduler.revision();
    const auto notifyReuse = [guard, lease, job, reusing] {
        if (reusing)
            EngineScheduler::deliver([guard, lease, job, reusing] {
                if (guard && guard->scheduler.revision() == job && lease && !lease->revoked())
                    reusing();
            });
    };
    auto report = [guard, progress, lease, job](OpeningStage stage, int percent) {
        if (!progress)
            return;
        EngineScheduler::deliver([guard, progress, stage, percent, lease, job] {
            if (guard && guard->scheduler.revision() == job && lease && !lease->revoked())
                progress(stage, percent);
        });
    };
    OpeningJob opening;
    opening.engine = engine;
    opening.path = path;
    opening.inspected = std::move(request.inspected);
    opening.size = size;
    opening.saved = std::move(saved);
    opening.nativeLocation = nativeLocation;
    opening.exactHostPassage = std::move(request.exactHostPassage);
    opening.needPackagePath = request.needPackagePath;
    opening.localFallbackPosition = std::move(request.localFallbackPosition);
    opening.lease = lease;
    opening.factory = factory;
    opening.positions = positions;
    opening.systemFont = systemFont;
    opening.documentCachePath = documentCachePath;
    opening.migrateKoboDocumentCache = request.migrateKoboDocumentCache;
    opening.userStyleSheetPath = userStyleSheetPath;
    opening.customPinsPath = request.customPinsPath;
    opening.dictionariesPath = request.dictionariesPath;
    opening.captureThumbnail = request.captureThumbnail;
    opening.waitForFirstPaint = request.waitForFirstPaint;
    opening.pinnedAppearance = pinnedAppearance;
    opening.appearanceDefaults = appearanceDefaults;
    opening.restartAtStart = restartAtStart;
    opening.keepPosition = keepPosition;
    opening.markup = markup;
    opening.markupGeneration = markupGeneration;
    opening.printed = session.usePublisherPageNumbers;
    opening.retainedHash = retainedHash;
    opening.retainedSettings = retainedSettings;
    opening.progress = report;
    opening.notifyReuse = notifyReuse;
    if (coverReady)
        opening.coverReady = [guard, lease, job, coverReady](QImage image) {
            EngineScheduler::deliver(
                    [guard, lease, job, coverReady, image = std::move(image)]() mutable {
                        if (guard && guard->scheduler.revision() == job && !lease->revoked())
                            coverReady(std::move(image));
                    });
        };
    EngineScheduler::enqueue([guard, opening = std::move(opening), identity, finished, lease,
                              job]() mutable {
        EngineJob activity;
        auto output = runOpening(opening);
        EngineScheduler::deliver([guard, result = std::move(output.frame), outcome = output.outcome,
                                  digest = output.digest, syncDigest = output.syncDigest, identity,
                                  savedMatches = output.savedMatches, finished, lease, job,
                                  customPins = std::move(output.customPins)]() mutable {
            if (!guard) {
                return;
            }
            guard->completeFrameMarkup(
                    std::move(result), job, lease,
                    [guard, outcome, digest, syncDigest, identity, savedMatches, finished, lease,
                     job, customPins](ReaderFrame result) mutable {
                        if (!guard || !guard->scheduler.matches(job, lease))
                            return;
                        if (!lease || lease->revoked()) {
                            result = {};
                            outcome = OpeningResult::failed(
                                    lease && lease->end() == SourceLease::End::Revoked
                                            ? OpeningFailureKind::Revoked
                                            : OpeningFailureKind::Cancelled,
                                    strings::key("error.opening_interrupted"));
                        }
                        // Android private copies have hashed names. Prefer the original
                        // filename for standalone documents without embedded titles.
                        if (outcome.ready()) {
                            const auto *provider =
                                    BookProviders::builtIn().resolve({ guard->syncPath_ });
                            if (provider && provider->input == BookProvider::Input::Document
                                && (provider->id != "fb2" || result.title.isEmpty()))
                                guard->sourceTitle_ = documentTitle(guard->syncFilename_);
                        }
                        guard->documentAuthor = result.author;
                        guard->documentCover = result.cover;
                        guard->running = false;
                        guard->frame = result;
                        guard->openingResult_ = outcome;
                        guard->layoutReady_ = outcome.ready();
                        guard->customPins_ = outcome.ready() ? customPins : storage::CustomPins();
                        guard->desired = result.state;
                        guard->fingerprint = digest;
                        guard->syncDigest_ = outcome.ready() ? syncDigest : QByteArray();
                        if (!outcome.ready()) {
                            guard->syncFilenameDigest_.clear();
                            guard->syncFilename_.clear();
                        }
                        guard->savedMatched = savedMatches;
                        guard->identity_ = identity;
                        finished(outcome);
                        if (guard) {
                            guard->searchService.startPending();
                            // Let opening callbacks build the window and queue
                            // its presentation work before idle rendering.
                            guard->openingPipeline.resumeIdleWork(1, job);
                        }
                    });
        });
    });
}

bool ReaderSession::BookOpeningPipeline::paginationPending() const
{
    return renderingMode::countsInBackground() && !session.preview_ && !session.retiring
            && session.openingResult_.ready() && session.frame.state.contains("book_fraction")
            && !session.frame.state.value("whole_book_ready").toBool()
            && !session.frame.state.value("whole_book_failed").toBool();
}

ReaderSession::BookOpeningPipeline::BookOpeningPipeline(ReaderSession &owner) : session(owner)
{
    graceTimer_.setSingleShot(true);
    graceTimer_.setTimerType(Qt::PreciseTimer);
    QObject::connect(&graceTimer_, &QTimer::timeout, &session, [this] {
        remainingMs_ = 0;
        updateGracePeriod();
        if (!paginationDeferred() && paginationPending() && session.scheduler.active()) {
            resumeIdleWork(0, session.scheduler.revision());
            if (session.updated)
                session.updated();
        }
    });
}

void ReaderSession::BookOpeningPipeline::resetPagination()
{
    graceTimer_.stop();
    turns_ = 0;
    background_->build = Build::CachedOnly;
}

void ReaderSession::BookOpeningPipeline::appearanceChanged()
{
    resetPagination();
    background_->build = Build::Deferred;
    remainingMs_ = timing_ == renderingMode::Pagination::BatteryEfficient ? 60000 : 15000;
    updateGracePeriod();
}

void ReaderSession::BookOpeningPipeline::setPaginationTiming(renderingMode::Pagination timing)
{
    if (timing_ == timing)
        return;
    timing_ = timing;
    if (background_->build == Build::Deferred) {
        appearanceChanged();
        if (!paginationDeferred())
            resumeIdleWork(0, session.scheduler.revision());
    }
}

void ReaderSession::BookOpeningPipeline::setEditingAppearance(bool editing)
{
    if (background_->editing.exchange(editing) == editing)
        return;
    if (editing) {
        if (graceTimer_.isActive()) {
            remainingMs_ = graceTimer_.remainingTime();
            graceTimer_.stop();
        }
        return;
    }
    updateGracePeriod();
    if (!paginationDeferred() && paginationPending())
        resumeIdleWork(0, session.scheduler.revision());
}

bool ReaderSession::BookOpeningPipeline::paginationDeferred() const
{
    return background_->editing || background_->build == Build::Deferred;
}

void ReaderSession::BookOpeningPipeline::pageTurned()
{
    ++turns_;
    if (turns_ == 3 && background_->build == Build::CachedOnly)
        background_->build = Build::WhenQuiet;
    updateGracePeriod();
}

void ReaderSession::BookOpeningPipeline::updateGracePeriod()
{
    if (background_->build != Build::Deferred || background_->editing)
        return;
    using renderingMode::Pagination;
    const bool ready = timing_ == Pagination::Quick
            || (timing_ == Pagination::Default ? turns_ > 0 || !remainingMs_
                                               : turns_ >= 3 && !remainingMs_);
    if (ready) {
        graceTimer_.stop();
        // A timeout already waited for the reader. A turn still gets the usual
        // quiet interval before the worker opens the book.
        background_->build =
                timing_ == Pagination::Quick || !remainingMs_ ? Build::Immediate : Build::WhenQuiet;
    } else if (remainingMs_ > 0 && !graceTimer_.isActive()) {
        graceTimer_.start(remainingMs_);
    }
}

void ReaderSession::BookOpeningPipeline::requestPagination(bool navigate)
{
    if (!paginationPending() || background_->editing)
        return;
    if (background_->build == Build::Deferred) {
        if (!navigate || timing_ == renderingMode::Pagination::BatteryEfficient)
            return;
        graceTimer_.stop();
    } else if (background_->build != Build::CachedOnly) {
        return;
    }
    background_->build = navigate ? Build::Immediate : Build::WhenQuiet;
    // The initial estimate may already have finished and left the worker idle.
    resumeIdleWork(0, session.scheduler.revision());
}

void ReaderSession::BookOpeningPipeline::pauseHybridTurnPreparation(bool paused)
{
    if (paused == pausedForExit_)
        return;
    pausedForExit_ = paused;
    // Invalidate queued scans and retries as well as a running layout. A
    // cancelled exit starts a fresh generation for the same reading position.
    if (paused)
        ++background_->paginationGeneration;
    else
        resumeIdleWork(0, session.scheduler.revision());
}

void ReaderSession::BookOpeningPipeline::prepareFirstTurn()
{
    // On a cover, an immediate tap can interrupt the next chapter's layout
    // and force the turn to start that same layout again. Give it the first
    // paint interval. Only the normal post-paint job may start pagination.
    if (!session.waitingForFirstPaint || pausedForExit_ || session.running || session.retiring
        || session.preview_ || !session.openingResult_.ready() || preparingNeighbours()
        || session.pages() != 1 || !session.continuesAfter()
        || session.frame.state.value("continues_before").toBool())
        return;
    const auto job = session.scheduler.revision();
    const auto lease = session.scheduler.lease();
    if (!lease || lease->revoked())
        return;
    EngineScheduler::enqueue([engine = session.scheduler.engine(),
                              latest = session.scheduler.frames(), job, lease,
                              pending = std::make_shared<NeighbourJob>(neighbourJobs)] {
        EngineJob activity;
        const auto current = [latest, job, lease] {
            return latest->load() == job && !lease->revoked();
        };
        if (current())
            engine->prepareAhead(current);
    });
}

void ReaderSession::readerPresented()
{
    if (!waitingForFirstPaint)
        return;
    waitingForFirstPaint = false;
    openingPipeline.resumeIdleWork(1, scheduler.revision());
}

void ReaderSession::BookOpeningPipeline::resumeIdleWork(int direction, quint64 job)
{
    if (session.running || session.navigator.hasPendingTurn() || session.retiring
        || !session.scheduler.current(job) || !session.frame.error.isEmpty())
        return;
    session.loadImages();
    if (pausedForExit_ || session.waitingForFirstPaint || session.loadingImage || session.preview_
        || !session.openingResult_.ready())
        return;
    const auto engine = session.scheduler.engine();
    const auto latest = session.scheduler.frames();
    const auto lease = session.scheduler.lease();
    const auto neighbours = std::make_shared<NeighbourJob>(neighbourJobs);
    // Two idle jobs can request pagination for the same frame. The newer
    // request takes over from any queued retry of the older one.
    const auto generation = ++background_->paginationGeneration;
    // A turn can interrupt publication after the engine has finished counting.
    // Retry until the displayed frame has received the count.
    background_->wordsPending = session.frame.totalWords < 0;
    QPointer<ReaderSession> guard(&session);
    EngineScheduler::enqueue([engine, latest, direction, job, guard, lease, neighbours,
                              background = background_, generation] {
        EngineJob activity;
        const bool timing = diagnosticsActive();
        QElapsedTimer timer;
        if (timing)
            timer.start();
        const std::function<bool()> current = [latest, job, lease] {
            return latest->load() == job && !lease->revoked();
        };
        prepareNeighbours(*engine, direction, current);
        if (timing)
            diagnostic("neighbours-end",
                       { { "elapsed_ms", double(timer.elapsed()) }, { "completed", current() } },
                       false);
        // Drawing a neighbour can discover deferred images. Publish them now
        // so they load before that page is requested.
        const auto resources = engine->resourceStats();
        const auto cachedPages = engine->cachedPages();
        // Keep the job active until the GUI receives the new slice coordinates.
        QJsonObject coordinates;
        capturePageCoordinates(coordinates, *engine);
        EngineScheduler::deliver(
                [guard, resources, cachedPages, coordinates, job, lease, neighbours] {
                    if (!guard || guard->scheduler.lease() != lease || guard->running
                        || !guard->scheduler.current(job))
                        return;
                    for (auto it = coordinates.begin(); it != coordinates.end(); ++it)
                        guard->frame.state[it.key()] = it.value();
                    guard->frame.resources = resources;
                    guard->frame.state["cached_pages"] = cachedPages;
                    guard->loadImages();
                    if (guard->idle && !guard->running && !guard->loadingImage)
                        guard->idle();
                });
        // The page estimate and the build of the whole book are not
        // neighbour work: they run after this job has ended, so
        // that the reader does not count as preparing pages for as
        // long as they take.
        // This continuation can land behind a drain marker after
        // the reader closes. Only an active job should own the engine.
        const std::weak_ptr<Engine> weakEngine = engine;
        const quint64 queued = engineWorkRequests();
        const auto paginationCurrent = [current, background, generation] {
            return current() && background->paginationGeneration.load() == generation;
        };
        EngineScheduler::enqueue([background, weakEngine, paginationCurrent, guard, job, lease,
                                  queued] {
            const auto engine = weakEngine.lock();
            if (!engine || !paginationCurrent())
                return;
            EngineJob activity;
            // After the neighbour pages: the documents that
            // the last turn replaced.
            engine->releaseRetired();
            refinePageEstimate(engine, paginationCurrent, guard, job, lease, queued, background);
        });
    });
}

// Capture the chapter and book labels on the engine worker. The GUI can apply
// them without changing the displayed page.
bool ReaderSession::BookOpeningPipeline::publishPageEstimate(
        Engine &engine, const std::function<bool()> &wanted, QPointer<ReaderSession> guard,
        quint64 job, const std::shared_ptr<SourceLease> &lease)
{
    if (engine.totalWords() < 0) {
        DiagnosticOperation words("page-estimate-words", [&wanted] { return !wanted(); });
        QElapsedTimer counting;
        counting.start();
        const auto counts = engine.wordCounts(wanted);
        if (counts.total >= 0 || !engine.partOfBook())
            diagnostic("chapter-count",
                       { { "ready", counts.total >= 0 },
                         { "chapters", counts.chapters.size() },
                         { "cache_hit", counts.cached },
                         { "milliseconds", counting.nsecsElapsed() / 1e6 } });
    }
    if (!wanted())
        return false;
    ReaderFrame estimate;
    {
        DiagnosticOperation chapters("page-estimate-chapters", [&wanted] { return !wanted(); });
        captureChapters(estimate, engine, wanted);
    }
    if (!wanted())
        return false;
    if (engine.partOfBook()) {
        const auto state = engine.state();
        estimate.state["page_estimate"] = state.value("page_estimate");
        estimate.state["whole_body_font"] = state.value("whole_body_font");
        estimate.state["whole_book_failed"] = engine.fullDocumentFailed();
        estimate.state["whole_book_memory_limited"] = engine.fullDocumentMemoryLimited();
        estimate.state["whole_book_cached"] = engine.wholeBookCached();
    }
    EngineScheduler::deliver([guard, job, lease, estimate] {
        if (!guard || guard->running || !guard->scheduler.matches(job, lease) || !lease
            || lease->revoked())
            return;
        auto &frame = guard->frame;
        const bool wasCounting = guard->paginationPending();
        const bool wasMemoryLimited = guard->wholeBookMemoryLimited();
        const bool newBookPages = frame.state.value("columns").toInt() == 2
                && estimate.state.value("whole_book_ready").toBool()
                && !frame.state.value("whole_book_ready").toBool();
        const int shownCounts = [&frame] {
            if (frame.state.value("rough_pages").toInt() <= 0
                || frame.state.value("rough_item_pages").toInt() <= 0)
                return 0;
            return frame.state.value("rough_pages_estimated").toBool()
                            || frame.state.value("rough_item_pages_estimated").toBool()
                    ? 1
                    : 2;
        }();
        // Most rounds of a long measurement change nothing that the
        // reader shows. Those do not refresh it. The record of the
        // estimate goes with the next save.
        // Ticks come once, from the prepared whole book: show them then.
        const bool wordsChanged = frame.totalWords != estimate.totalWords
                || frame.mainWordRange != estimate.mainWordRange;
        const bool newTicks = frame.chapterTicks != estimate.chapterTicks;
        const bool newChapterPaging =
                frame.chapterPageCount.paging != estimate.chapterPageCount.paging;
        const bool mainPagePrecisionChanged =
                frame.mainTextPagesEstimated != estimate.mainTextPagesEstimated;
        const bool chaptersChanged = frame.chapters != estimate.chapters;
        const bool imagesChanged = chaptersChanged
                && frame.chapters.size() == estimate.chapters.size()
                && !std::equal(frame.chapters.cbegin(), frame.chapters.cend(),
                               estimate.chapters.cbegin(),
                               [](const ChapterLink &a, const ChapterLink &b) {
                                   return a.labelImage == b.labelImage;
                               });
        bool changed = mainPagePrecisionChanged || chaptersChanged || newTicks || newChapterPaging
                || frame.chapterGraph != estimate.chapterGraph || wordsChanged
                || frame.contentsSelection != estimate.contentsSelection
                || frame.graphSelection != estimate.graphSelection;
        for (auto it = estimate.state.begin(); it != estimate.state.end(); ++it) {
            changed = changed
                    || (it.key() != QLatin1String("page_estimate")
                        && it.key() != QLatin1String("whole_body_font")
                        && frame.state.value(it.key()) != it.value());
            frame.state[it.key()] = it.value();
        }
        frame.chapters = estimate.chapters;
        frame.chapterTicks = estimate.chapterTicks;
        frame.chapterPageCount = estimate.chapterPageCount;
        frame.chapterGraph = estimate.chapterGraph;
        frame.totalWords = estimate.totalWords;
        frame.mainWordRange = estimate.mainWordRange;
        frame.mainTextPagesEstimated = estimate.mainTextPagesEstimated;
        frame.contentsSelection = estimate.contentsSelection;
        frame.graphSelection = estimate.graphSelection;
        // Refresh for the first count, the exact count, or new spread labels.
        // Intermediate estimates wait for the next page turn.
        const auto counts = [](const QJsonObject &state) {
            if (state.value("rough_pages").toInt() <= 0
                || state.value("rough_item_pages").toInt() <= 0)
                return 0;
            return state.value("rough_pages_estimated").toBool()
                            || state.value("rough_item_pages_estimated").toBool()
                    ? 1
                    : 2;
        };
        const int after = counts(frame.state);
        const bool step = after > shownCounts;
        if (estimate.state.value("whole_book_ready").toBool())
            guard->showFullDocument(job);
        // Saved locations can move to another spread even if both totals are the same.
        if (changed
            && (wordsChanged || imagesChanged || shownCounts == 0 || step || newBookPages
                || newTicks || newChapterPaging || mainPagePrecisionChanged
                || wasCounting != guard->paginationPending()
                || wasMemoryLimited != guard->wholeBookMemoryLimited())
            && guard->updated)
            guard->updated();
    });
    return true;
}

// Publish background estimates without drawing the page again.
void ReaderSession::BookOpeningPipeline::refinePageEstimate(
        std::shared_ptr<Engine> engine, const std::function<bool()> &current,
        QPointer<ReaderSession> guard, quint64 job, const std::shared_ptr<SourceLease> &lease,
        quint64 requests, const std::shared_ptr<BackgroundWork> &background)
{
    const std::function<bool()> wanted = [current, requests] {
        return current() && engineWorkRequests() == requests;
    };
    // A new engine request can be a preview of this same book, so it does
    // not necessarily change the session revision. Resume behind that work.
    const auto resumeAfterWork = [background, engine, current, guard, job, lease] {
        EngineScheduler::deliver([background, engine, current, guard, job, lease] {
            if (!guard || !current() || !lease || lease->revoked())
                return;
            const quint64 queued = engineWorkRequests();
            EngineScheduler::enqueueIdle([background, engine, current, guard, job, lease, queued] {
                if (!current() || !lease || lease->revoked())
                    return;
                EngineJob activity;
                refinePageEstimate(engine, current, guard, job, lease, queued, background);
            });
        });
    };
    if (!engine->prepareChapterImages(wanted)) {
        if (current())
            resumeAfterWork();
        return;
    }
    if (engine->mainTextScanPending()) {
        if (!engine->prepareMainTextHints(wanted)) {
            if (current())
                resumeAfterWork();
            return;
        }
        // Keep the completed scan in the next checkpoint, even if a close
        // interrupts pagination before it can publish the chapter counts.
        const auto record = engine->mainTextHintRecord();
        if (!record.isEmpty()) {
            EngineScheduler::deliver([guard, job, lease, record] {
                if (guard && guard->scheduler.matches(job, lease) && lease && !lease->revoked())
                    guard->frame.state["main_text_hints"] = record;
            });
        }
    }
    enum class Publish { Done, Gone, Interrupted };
    const auto publish = [&]() -> Publish {
        if (publishPageEstimate(*engine, wanted, guard, job, lease))
            return Publish::Done;
        return current() ? Publish::Interrupted : Publish::Gone;
    };
    const auto saveCache = [&] {
        static constexpr int cacheStepMilliseconds = 20;
        while (wanted()) {
            engineActivity().checkpoint();
            if (engine->saveDocumentCacheStep(cacheStepMilliseconds))
                return;
        }
        if (current())
            resumeAfterWork();
    };
    if (engine->bookFraction() < 0) {
        // Whole-book layout has no estimate loop. Publish its counts before
        // writing the parsed book so the next opening can reuse them.
        if (background->wordsPending) {
            const auto result = publish();
            if (result == Publish::Interrupted)
                resumeAfterWork();
            if (result != Publish::Done)
                return;
        }
        saveCache();
        return;
    }
    BackgroundDiagnostic diagnostic("Page estimates", *engine, wanted);
    const auto measure = [&] {
        bool left = false;
        for (int step = 0; step < 32 && wanted(); ++step) {
            engineActivity().checkpoint();
            left = engine->refinePageEstimate(wanted);
            if (!left)
                break;
        }
        return left;
    };
    // Hybrid rendering: the whole book is built beside the chapter. A page
    // turn stops the try, and the next quiet moment starts again. Before
    // the user reads, only a book that is in the parsed-book cache is
    // worth the work: it needs no parsing. It comes before the measuring:
    // it has the real pages. Without a cache file the try ends at once.
    const auto build = background->build.load();
    const bool deferred = build == Build::Deferred || background->editing;
    const bool reading = build == Build::WhenQuiet || build == Build::Immediate;
    // The page estimate does not wait for the whole book: a build from the
    // cache goes first only once the estimate has every spine item.
    const bool cacheFirst = !deferred && !reading && renderingMode::countsInBackground()
            && engine->progress->estimateComplete();
    bool more = cacheFirst ? false : measure();
    if (!current())
        return;
    if (!wanted()) {
        resumeAfterWork();
        return;
    }
    // The start of a build reads and parses the package of the book before
    // it reaches its first chapter. It waits for a quiet moment, so that it
    // does not meet a page turn. A build that has started goes on in every
    // idle moment: it pauses within milliseconds.
    const qint64 quiet = renderingMode::buildQuietMilliseconds() - engineWorkQuietMilliseconds();
    const bool wait = !deferred && build == Build::WhenQuiet && quiet > 0
            && renderingMode::countsInBackground() && !engine->fullDocumentStarted();
    // The round that finishes the count is shown before the build starts.
    // So are the counts that an earlier session saved, before a build from
    // the parsed-book cache. A started build returns before the publication
    // below, and can take minutes.
    bool published = false;
    if (!more && !engine->fullDocumentStarted()) {
        switch (publish()) {
        case Publish::Gone:
            return;
        case Publish::Interrupted:
            resumeAfterWork();
            return;
        case Publish::Done:
            published = true;
            break;
        }
    }
    if (!more && !deferred && !wait && renderingMode::countsInBackground()) {
        BackgroundDiagnostic diagnostic("Full document", *engine, current);
        // The build can run for minutes. It parks as soon as anyone queues
        // work for the engine, not only for a page turn, and goes on after
        // that work.
        const bool hadFailed = engine->fullDocumentFailed();
        const bool hadMemoryLimited = engine->fullDocumentMemoryLimited();
        const auto full = engine->prepareFullDocument(
                [&] { return wanted() && !background->editing; }, !reading);
        if (!current())
            return;
        if (full == Engine::FullDocument::None
            && (engine->fullDocumentFailed() != hadFailed
                || engine->fullDocumentMemoryLimited() != hadMemoryLimited))
            published = false;
        if (full == Engine::FullDocument::Stopped) {
            // Go on after the work that parked the build. That work is
            // announced a moment before it is queued, so queueing the next
            // step from here could put it in front. The main thread queues
            // it instead: it gets to this only after the code that
            // announced the work has queued it.
            if (!background->editing)
                resumeAfterWork();
            return;
        }
        if (full == Engine::FullDocument::Ready) {
            // The whole book has its pages: the page fields can show the
            // exact count before the next turn adopts the whole book.
            const auto publication = publish();
            if (publication == Publish::Interrupted)
                resumeAfterWork();
            if (publication != Publish::Done)
                return;
            // The turn that shows the whole book would draw its page and
            // find its place in the contents. Idle time does that now, in
            // steps that stop when other work waits. The turn does the rest.
            if (wanted()) {
                BackgroundDiagnostic diagnostic("Whole-book turn", *engine, wanted);
                EngineSlowdownScope slowdown(true, [&] { return !wanted(); });
                engineActivity().checkpoint();
                engine->prepareFullDocumentTurn(wanted);
            }
            // Closing before the next turn also releases the completed
            // layout. Give it the same idle save as an adopted book.
            saveCache();
            return;
        }
    }
    if (cacheFirst) {
        more = measure();
        // The counts may have changed since the publication before the build.
        published = false;
        if (!current())
            return;
        if (!wanted()) {
            resumeAfterWork();
            return;
        }
    }
    if (!published) {
        switch (publish()) {
        case Publish::Gone:
            return;
        case Publish::Interrupted:
            resumeAfterWork();
            return;
        case Publish::Done:
            break;
        }
    }
    if (!more && wait) {
        EngineScheduler::deliver([background, engine, current, guard, job, lease, quiet] {
            if (!guard || !current() || !lease || lease->revoked())
                return;
            kobalt::qt::later(int(quiet) + 1, guard.data(),
                              [background, engine, current, guard, job, lease] {
                                  if (!guard || !current() || !lease || lease->revoked())
                                      return;
                                  const quint64 queued = engineWorkRequests();
                                  EngineScheduler::enqueueIdle(
                                          [background, engine, current, guard, job, lease, queued] {
                                              if (!current() || !lease || lease->revoked())
                                                  return;
                                              EngineJob activity;
                                              refinePageEstimate(engine, current, guard, job, lease,
                                                                 queued, background);
                                          });
                              });
        });
    }
    if (more) {
        const quint64 queued = engineWorkRequests();
        EngineScheduler::enqueue([background, engine, current, guard, job, lease, queued] {
            if (!current() || !lease || lease->revoked())
                return;
            EngineJob activity;
            refinePageEstimate(engine, current, guard, job, lease, queued, background);
        });
    }
}
} // namespace kobalt
