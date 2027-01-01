#include <cmath>
#include "support/qt_compat.h"
#include "support/strings.h"
#include "reader_session.h"
#include "reader_query.h"
#include "opening_job.h"
#include "render_layout.h"
#include "background_diagnostic.h"
#include "engine/engine_worker.h"
#include "render/page_content.h"
#include "render/preview_paint.h"
#include "settings/preferences.h"
#include "settings/typography.h"
#include "style_sample.h"
#include "engine/engine_activity.h"
#include "support/diagnostics.h"
#include <QElapsedTimer>
#include "publication/publication.h"
#include "storage/profile_database.h"
#include "storage/sleep_snapshot.h"
#include "storage/preview_store.h"
#include "support/main_thread.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include "rendering_mode.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QFontInfo>
#include <QCryptographicHash>
#include <QPointer>
#include <QRegion>
#include <QTimer>
#include <algorithm>
#include <utility>

namespace kobalt {
namespace {
// Ticks on the same scale as ReaderSession::mainProgress(), measured in a
// layout of the whole book so they match the page that the reader adopts.
// An estimate would put several chapters of one spine item on its first
// page and move them later.
QVector<double> wholeBookTicks(Engine &engine, const QString &first, const QString &after,
                               bool deferred, const std::function<bool()> &current)
{
    // The main text marks, not their resolved positions: those differ
    // between a chapter and the whole book.
    const auto range =
            QString::fromUtf8(QJsonDocument(engine.mainTextMarks).toJson(QJsonDocument::Compact));
    const int total = engine.wholeBookPageCount();
    // Each tick cuts a 4-pixel gap in the bar, so the bar's width sets how
    // many it can hold: one every 12 design pixels on average keeps two
    // thirds of the bar.
    const int maxTicks = engine.viewport().width() / qMax(1, readingPixels(12));
    // Ticks measured for this layout and these marks do not change, unless
    // an older, larger limit allowed them. While the marks wait for their
    // source, `first` and `after` are not theirs.
    QVector<double> saved;
    const bool known = engine.savedWholeBookTicks(range, &saved) && saved.size() <= maxTicks;
    if (known || total <= 0 || deferred)
        return known ? saved : QVector<double>{};
    int firstPage = 0, lastPage = total - 1;
    if (!first.isEmpty() || !after.isEmpty()) {
        const auto bounds = engine.wholeBookPages({ first, after }, current, true);
        if (!first.isEmpty() && bounds.value(0) > 0)
            firstPage = qBound(0, bounds.value(0) - 1, total - 1);
        if (!after.isEmpty() && bounds.value(1) > 0)
            lastPage = qBound(firstPage, qMax(bounds.value(0), bounds.value(1)) - 1, total - 1);
    }
    const int mainPages = lastPage - firstPage + 1;
    // The shallowest level of the contents with three chapter starts inside
    // the main text, between its first and last page, or else the level with
    // the most that the bar can hold. Some books put their chapters
    // under a part or a half-title, beside front and back matter.
    const auto chapters = engine.wholeBookChapters();
    int deepest = 0;
    for (const auto &chapter : chapters)
        deepest = qMax(deepest, chapter.depth);
    QVector<double> ticks;
    for (int depth = 0; depth <= deepest && ticks.size() < 3; ++depth) {
        QStringList positions;
        for (const auto &chapter : chapters)
            if (chapter.depth == depth && !chapter.position.isEmpty())
                positions.append(chapter.position);
        const auto pages = engine.wholeBookPages(positions, current);
        if (pages.size() != positions.size())
            return {};
        QVector<double> level;
        for (const int page : pages) {
            const int main = page - 1 - firstPage;
            // The bar's ends need no tick. Rounded as the saved record keeps
            // them, so a measured tick equals the saved one and nothing
            // repaints.
            if (page > 0 && main > 0 && main < mainPages - 1)
                level.append(std::round(pageProgressFraction(main, mainPages) * 1000000) / 1000000);
        }
        // Deeper levels than one with too many ticks would only show part of
        // the book, so the search ends there.
        if (level.size() > maxTicks)
            break;
        if (level.size() > ticks.size())
            ticks = level;
    }
    engine.rememberWholeBookTicks(ticks, range);
    return ticks;
}
} // namespace

void captureChapters(ReaderFrame &result, Engine &engine, const std::function<bool()> &current)
{
    const auto chapter = engine.chapterProgress();
    result.state["chapter_title"] = chapter.title;
    result.state["chapter_page"] = chapter.page;
    result.state["chapter_pages"] = chapter.pages;
    result.printedPages = engine.printedPages();
    result.landmarks = engine.landmarks();
    result.chapters = engine.chapters();
    result.chapterGraph = engine.chapterGraph();
    result.totalWords = engine.totalWords();
    result.contentsSelection = engine.chapterSelection(result.chapters);
    result.graphSelection = engine.chapterSelection(result.chapterGraph);
    if (engine.partOfBook()) {
        const auto bookPages = [&engine, &current](QVector<ChapterLink> &links) {
            QStringList positions;
            for (const auto &link : links)
                positions.append(link.position);
            const auto pages = engine.bookPages(positions, current);
            for (int i = 0; i < links.size(); ++i)
                links[i].page = pages.value(i, 0) > 0 ? pages[i] - 1 : -1;
        };
        bookPages(result.chapters);
        // Word counts often add weights to the same destinations. Native
        // contents can differ, so compare the positions in order first.
        const auto &contents = result.chapters;
        auto &graph = result.chapterGraph;
        if (contents.size() == graph.size()
            && std::equal(contents.cbegin(), contents.cend(), graph.cbegin(),
                          [](const ChapterLink &a, const ChapterLink &b) {
                              return a.position == b.position;
                          })) {
            for (int i = 0; i < graph.size(); ++i)
                graph[i].page = contents[i].page;
        } else {
            bookPages(graph);
        }
    }
    const auto publishPages = [&result](const Engine::RoughPages &rough) {
        result.state["rough_page"] = rough.page;
        result.state["rough_pages"] = rough.pages;
        result.state["rough_item_page"] = rough.itemPage;
        result.state["rough_item_pages"] = rough.itemPages;
        result.state["rough_pages_estimated"] = rough.pagesEstimated;
        result.state["rough_item_pages_estimated"] = rough.itemPagesEstimated;
    };
    // A compatible saved map already supplies book pages. Publishing it
    // must not start a scan for main-text boundaries before first paint.
    if (engine.mainTextScanPending()) {
        result.state["book_fraction"] = engine.bookFraction();
        result.state["slice_start"] = engine.pageStart(0);
        const auto rough = engine.roughPages();
        if (rough.pages > 0) {
            // The physical total may be exact, but the main text can exclude
            // front matter and several chapters can share one spine item.
            result.mainTextPagesEstimated = true;
            result.chapterPageCount.paging = ChapterProgress::Paging::Pending;
            publishPages(rough);
        }
        return;
    }
    auto hints = engine.mainTextHints(true);
    const auto record = engine.mainTextHintRecord();
    if (!record.isEmpty())
        result.state["main_text_hints"] = record;
    bool deferred = false;
    if (!engine.validMainTextRange(hints.first, hints.second, &deferred))
        hints.second.clear();
    QString first = hints.first, after = hints.second;
    auto marks = engine.mainTextMarks;
    for (bool start : { true, false }) {
        const auto key = start ? "start" : "end";
        auto mark = marks.value(key).toObject();
        if (mark.isEmpty())
            continue;
        if (!mark.contains("anchor")) {
            const int i = mark.value("index").toInt(-1);
            if (i < 0 || i >= result.chapters.size())
                continue;
            const auto &link = result.chapters[i];
            if (link.title != mark.value("title").toString() || link.position.isEmpty())
                continue;
            // An unloaded spine item can have one placeholder for several TOC entries.
            // Resolve the selected entry against the source before retaining its anchor.
            const auto anchor = start
                    ? engine.chapterBoundaryPosition(result.chapters, i, &deferred)
                    : engine.afterChapter(result.chapters, i, &deferred);
            if (anchor.isNull() || (start && anchor.isEmpty())) {
                marks.remove(key);
                continue;
            }
            mark["anchor"] = anchor;
            marks[key] = mark;
        }
        // An empty exclusive end explicitly includes the last spine item.
        (start ? first : after) = mark.value("anchor").toString();
    }
    // Older versions allowed crossed marks. Restore the offending side to its
    // publication default before computing words or pages, including on reopen.
    if (!engine.validMainTextRange(first, after, &deferred)) {
        if (marks.contains("end")) {
            marks.remove("end");
            after = hints.second;
        }
        if (!engine.validMainTextRange(first, after, &deferred) && marks.contains("start")) {
            marks.remove("start");
            first = hints.first;
        }
        if (!engine.validMainTextRange(first, after, &deferred))
            after.clear();
    }
    if (deferred) {
        // Keep the original marks until the necessary source fragments can be read.
        first = hints.first;
        after = hints.second;
    } else
        engine.mainTextMarks = marks;
    result.state["main_text_marks"] = engine.mainTextMarks;
    const double fraction = engine.bookFraction();
    const auto rough = fraction >= 0 ? engine.roughPages() : Engine::RoughPages{};
    const bool wholeBookReady = fraction >= 0 && engine.fullDocumentReady();
    result.mainTextPagesEstimated = false;
    QVector<int> bounds;
    if (!first.isEmpty() || !after.isEmpty()) {
        const QStringList positions{ first, after };
        // Once the chapter shows the exact whole-book page, measure its main-text
        // offset and total in the same layout.
        if (rough.pages > 0 && !rough.pagesEstimated) {
            bounds = wholeBookReady ? engine.wholeBookPages(positions, current, true)
                                    : engine.countedSpineBoundaryPages(first, after);
        }
        if (bounds.size() != positions.size() || (!first.isEmpty() && bounds[0] <= 0)
            || (!after.isEmpty() && bounds[1] <= 0)) {
            // A saved page map can know the whole total before the full layout
            // is ready to place the main-text anchors on their exact pages.
            result.mainTextPagesEstimated = fraction >= 0;
            auto chapterBounds = engine.bookPages(positions, current, true);
            for (int i = 0; i < qMin(bounds.size(), chapterBounds.size()); ++i) {
                if (bounds[i] > 0)
                    chapterBounds[i] = bounds[i];
            }
            if (!chapterBounds.isEmpty())
                bounds = std::move(chapterBounds);
        }
    }
    const int firstPage = first.isEmpty() ? -1 : bounds.value(0, -1);
    int lastPage = after.isEmpty() ? -1 : bounds.value(1, -1);
    // A short interval can round to a single estimated page. Keep its source anchors.
    if (lastPage > 0)
        lastPage = qMax(firstPage, lastPage);
    result.state["main_text_bounded"] =
            !first.isEmpty() || !after.isEmpty() || !engine.mainTextMarks.isEmpty();
    result.mainWordRange = engine.mainWordRange(first, after, current);
    // The whole book is shown at a later turn. It does this work now, on the
    // background capture that follows its preparation. Only a capture that
    // can stop for the reader does it: a turn must not walk the whole book.
    if (engine.partOfBook() && current)
        engine.prepareWholeBookText(first, after, current);
    result.state["main_text_first"] = firstPage;
    result.state["main_text_last"] = lastPage;
    result.chapterTicks = wholeBookTicks(engine, first, after, deferred, current);
    if (fraction >= 0) {
        result.chapterPageCount = engine.chapterPageCount(current);
        result.state["book_fraction"] = fraction;
        result.state["whole_book_failed"] = engine.fullDocumentFailed();
        result.state["whole_book_memory_limited"] = engine.fullDocumentMemoryLimited();
        result.state["whole_book_cached"] = engine.wholeBookCached();
        result.state["whole_book_ready"] = wholeBookReady;
        result.state["slice_start"] = engine.pageStart(0);
        publishPages(rough);
    }
}

ReaderSession::ReaderSession(EngineFontInputs fonts, QString placeholderFamily)
    : fonts_(std::move(fonts)),
      placeholderFamily_(std::move(placeholderFamily)),
      scheduler(*this, fonts_)
{
}

ReaderSession::ReaderSession(std::shared_ptr<Engine> retainedEngine, QString placeholderFamily)
    : fonts_(retainedEngine->fontInputs()),
      placeholderFamily_(std::move(placeholderFamily)),
      scheduler(*this, std::move(retainedEngine))
{
}

void ReaderSession::prepareFonts()
{
    EngineScheduler::enqueue([engine = scheduler.engine()] {
        EngineJob activity;
        QElapsedTimer timer;
        timer.start();
        engine->prepareLayoutFonts();
        diagnostic("reader-fonts-prepared", { { "elapsed_ms", double(timer.elapsed()) } });
    });
}

std::unique_ptr<ReaderSession> ReaderSession::retained()
{
    if (running || !openingResult_.ready() || !frame.error.isEmpty() || fingerprint.isEmpty())
        return {};
    // Stop background image work before queuing eviction. The existing close
    // barrier drains this job before it releases Nickel's publication service.
    retiring = true;
    scheduler.advance();
    cancelSearch();
    frame.image = {};
    frame.markup = {};
    frame.damage = {};
    frame.damageFrom = 0;
    frame.state["cached_pages"] = 0;
    frame.resources["allocated_bytes"] = 0;
    frame.resources["pending_images"] = 0;
    frame.resources["ready_images"] = 0;
    auto retained = std::unique_ptr<ReaderSession>(
            new ReaderSession(scheduler.engine(), placeholderFamily_));
    retained->frame = frame;
    retained->documentAuthor = documentAuthor;
    retained->documentCover = documentCover;
    retained->frame.turnDirection = 0;
    retained->fingerprint = fingerprint;
    retained->syncDigest_ = syncDigest_;
    retained->syncFilenameDigest_ = syncFilenameDigest_;
    retained->syncPath_ = syncPath_;
    retained->syncFilename_ = syncFilename_;
    retained->sourceTitle_ = sourceTitle_;
    retained->desired = desired;
    retained->desiredChapterMode = desiredChapterMode;
    retained->temporaryAppearance = temporaryAppearance;
    retained->originalAppearance = originalAppearance;
    retained->desiredSize = desiredSize;
    retained->screenSize = screenSize;
    retained->scheduler.borrowSource(scheduler);
    retained->identity_ = identity_;
    retained->positions_ = positions_;
    cancelSource();
    const auto engine = scheduler.engine();
    EngineScheduler::enqueue([engine] {
        EngineJob activity;
        engine->releaseRetired();
        // The next lease cannot use these documents. Free them while the
        // host returns to the library, before another open can need the worker.
        {
            DiagnosticOperation release("retained-layout-release");
            engine->dropSideDocuments();
        }
        engine->releaseImages(true);
        diagnostic("retained-images-released",
                   { { "cached_pages", engine->cachedPages() },
                     { "resource_cache", engine->resourceStats() } });
        // Keep the parsed book and its pages for the next opening. The reader
        // has closed, so this write delays no page.
        QElapsedTimer timer;
        timer.start();
        const bool saved = engine->saveDocumentCache();
        diagnostic("document-cache-save",
                   { { "saved", saved }, { "elapsed_ms", double(timer.elapsed()) } });
    });
    return retained;
}

void ReaderSession::evictDocumentCache(bool allBooks, const QString &documentCache,
                                       const QString &previews)
{
    retiring = true;
    scheduler.advance();
    cancelSearch();
    cancelSource();
    const auto engine = scheduler.engine();
    EngineScheduler::enqueue([engine, allBooks, documentCache, previews] {
        EngineJob activity;
        mainthread::blocking("document-cache-evict");
        bool removed = engine->removeDocumentCache(allBooks);
        // A book that opened without the cache has no folder of its own.
        if (allBooks && !removed && !documentCache.isEmpty()) {
            const QFileInfo folder(documentCache);
            removed = folder.isSymLink() ? QFile::remove(documentCache)
                                         : QDir(documentCache).removeRecursively();
        }
        const bool tiles = !allBooks || previews.isEmpty() || storage::removePreviewFiles(previews);
        diagnostic("document-cache-evicted",
                   { { "all_books", allBooks },
                     { "removed", removed },
                     { "previews_removed", tiles } },
                   DiagnosticSeverity::Warning);
    });
}

void ReaderSession::cancelSource()
{
    scheduler.endSource(SourceLease::End::Cancelled);
}

void ReaderSession::revokeSource()
{
    scheduler.endSource(SourceLease::End::Revoked);
}

void ReaderSession::drain(std::function<void()> finished)
{
    EngineScheduler::drain(std::move(finished));
}

void ReaderSession::open(OpenRequest request, std::function<void(OpeningResult)> finished,
                         OpeningProgress progress, std::function<void(QImage)> coverReady,
                         std::function<void()> reusing)
{
    adoptingFullDocument_ = false;
    viewportEditPending_ = false;
    openingPipeline.open(std::move(request), std::move(finished), std::move(progress),
                         std::move(coverReady), std::move(reusing));
}

appearance::Patch ReaderSession::OpeningPreview::fontEdit() const
{
    const int choice = fontChoice.load();
    if (choice > 0)
        return appearance::Patch(qt::object({ { "font_pixels", choice } }));
    if (choice < 0)
        return appearance::Patch(qt::object({ { "font_face", faces.at(-1 - choice) } }));
    return {};
}

void ReaderSession::openPreview(const ReaderSession &source, QSize size,
                                std::function<void(QString)> finished,
                                std::function<void(ReaderSession &)> firstEdit)
{
    scheduler.borrowSource(source.scheduler);
    screenSize = source.screenSize;
    positions_ = source.positions_;
    usePublisherPageNumbers = source.usePublisherPageNumbers;
    markupQueries.copyRequest(source.markupQueries);
    openingResult_ = {};
    layoutReady_ = false;
    scheduler.beginPreview();
    const auto job = scheduler.revision();
    const auto lease = scheduler.lease();
    running = true;
    turning = false;
    cancelPendingTurn();
    preview_ = true;
    const auto opening = std::make_shared<OpeningPreview>();
    opening->size = size;
    opening->faces = source.frame.fonts;
    openingPreview_ = opening;
    // A preview starts with the visible book's settings and font catalog.
    // Edits can use them while the worker opens the isolated document.
    frame.state = source.frame.state;
    frame.fonts = source.frame.fonts;
    frame.fontCatalog = source.frame.fontCatalog;
    desired = frame.state;
    desiredChapterMode = -1;
    desiredSize = size;
    if (firstEdit)
        firstEdit(*this);
    QPointer<ReaderSession> guard(this);
    const auto positions = positions_;
    const auto markup = markupQueries.request();
    const auto markupGeneration = markupQueries.generation();
    auto engine = scheduler.engine(), book = source.scheduler.engine();
    const auto latest = scheduler.frames();
    EngineScheduler::enqueue([guard, engine, book, size, finished, lease, job, positions, latest,
                              markup, markupGeneration, opening,
                              printed = usePublisherPageNumbers] {
        EngineJob activity;
        if (latest->load() != job) {
            return;
        }
        QElapsedTimer timer;
        timer.start();
        diagnostic("preview-start");
        QString error;
        ReaderFrame result;
        auto openedFont = opening->fontEdit();
        const auto open = [&] {
            if (engine->openPreview(*book, size, &error, openedFont))
                return true;
            if (openedFont.fields().isEmpty() || lease->revoked() || latest->load() != job)
                return false;
            // If the new layout cannot open at this passage, let the
            // ordinary preview open first and apply the edit afterwards.
            openedFont = {};
            error.clear();
            return engine->openPreview(*book, size, &error);
        };
        if (!lease || lease->revoked())
            result.error = strings::get("error.opening_interrupted");
        else if (!open())
            result.error = error;
        else if (latest->load() != job) {
            diagnostic("preview-end",
                       { { "elapsed_ms", double(timer.elapsed()) }, { "completed", false } },
                       false);
            return;
        } else
            result = capture(*engine, positions, false, markup, markupGeneration, printed);
        diagnostic("preview-end",
                   { { "elapsed_ms", double(timer.elapsed()) },
                     { "failed", !result.error.isEmpty() } });
        EngineScheduler::deliver([guard, result = std::move(result), finished, lease, job, size,
                                  openedFont]() mutable {
            if (!guard) {
                return;
            }
            guard->completeFrameMarkup(
                    std::move(result), job, lease,
                    [guard, finished, lease, job, size, openedFont](ReaderFrame result) mutable {
                        if (!guard || !guard->scheduler.matches(job, lease))
                            return;
                        if (!lease || lease->revoked()) {
                            result = {};
                            result.error = strings::get("error.opening_interrupted");
                        }
                        const auto requested = guard->requestedAppearance();
                        const auto opened =
                                guard->displayedAppearance().settings.edited(openedFont);
                        const bool edited = requested != opened || guard->desiredSize != size;
                        guard->openingPreview_.reset();
                        guard->running = false;
                        guard->frame = result;
                        guard->layoutReady_ =
                                !result.image.isNull() && result.state.value("pages").toInt() > 0;
                        guard->desired = result.state;
                        if (edited && guard->layoutReady_) {
                            requested.replaceIn(guard->desired);
                            guard->request(RequestKind::Reflow);
                        }
                        finished(result.error);
                        if (guard) {
                            guard->searchService.startPending();
                            guard->loadImages();
                        }
                    });
        });
    });
}

bool ReaderSession::setVerticalMargins(int margin)
{
    if (temporaryTypography())
        return false;
    if (margin < 0 || margin > readingPixels(marginLimit()))
        return false;
    if (margin != topMargin() || margin != bottomMargin()) {
        desired["top_margin_pixels"] = margin;
        desired["bottom_margin_pixels"] = margin;
        request(RequestKind::Reflow);
    }
    return true;
}

appearance::SavedInput ReaderSession::persistentAppearance() const
{
    return temporaryTypography() ? originalAppearance : appearance::SavedInput(frame.state);
}

void ReaderSession::editAppearance(const appearance::Patch &patch, QSize size)
{
    requestAppearance(requestedAppearance().edited(patch), size);
}

void ReaderSession::showFullDocument(quint64 job)
{
    if (!scheduler.current(job))
        return;
    // A layout can finish after switching to Faster. Keep its time, but
    // only Hybrid should adopt it on a turn or in Navigate.
    fullDocumentPending_ = renderingMode::countsInBackground();
    // The layout took this long. The reader may show it much later.
    if (layoutReadyMilliseconds_ < 0 && layoutClock_.isValid())
        layoutReadyMilliseconds_ = layoutClock_.elapsed();
}

void ReaderSession::setPublisherPageNumbers(bool enabled)
{
    if (usePublisherPageNumbers == enabled)
        return;
    usePublisherPageNumbers = enabled;
    if (enabled && layoutReady_ && !frame.image.isNull() && !frame.printedPages.isEmpty())
        request();
}

void ReaderSession::keepImagesAt(QStringList positions)
{
    const auto lease = scheduler.lease();
    EngineScheduler::enqueue(
            [engine = scheduler.engine(), lease, positions] {
                EngineJob activity;
                if (engine && lease && !lease->revoked())
                    engine->keepImagesAt(positions);
            },
            Qt::AutoConnection);
}

// Return history stores source positions. Their print labels survive a reflow,
// including one queued by the same settings change that enabled them.
void ReaderSession::printedPageLabels(QStringList positions,
                                      std::function<void(QHash<QString, QString>)> finished)
{
    const auto lease = scheduler.lease();
    QPointer<ReaderSession> guard(this);
    EngineScheduler::enqueue([guard, engine = scheduler.engine(), lease, positions, finished] {
        EngineJob activity;
        QHash<QString, QString> labels;
        for (const auto &position : positions) {
            if (!lease || lease->revoked())
                return;
            labels.insert(position, engine->printedPageLabel(position));
        }
        EngineScheduler::deliver([guard, lease, labels, finished] {
            if (guard && guard->scheduler.active(lease))
                finished(labels);
        });
    });
}

void ReaderSession::requestAppearance(const appearance::Requested &settings, QSize size,
                                      int chapterMode, bool stripsChanged)
{
    auto next = desired;
    if (temporaryTypography())
        appearance::copy(next, temporaryAppearance);
    else
        settings.replaceIn(next);
    const bool resized = size.isValid() && size != desiredSize;
    if (resized) {
        // A strip edit can arrive with a rotation or be superseded by a resize.
        if (stripsChanged)
            viewportEditPending_ = true;
        desiredSize = size;
    }
    const int previousMode = desiredChapterMode >= 0
            ? desiredChapterMode
            : (frame.state.contains("book_fraction") ? 1 : 0);
    if (chapterMode >= 0) {
        // Switching back from Faster to Hybrid can reuse a prepared layout.
        // A reflow below cancels the switch if the layout changes.
        fullDocumentPending_ =
                chapterMode == hybridChapterMode && frame.state.value("whole_book_ready").toBool();
    }
    // Hybrid rendering: another appearance or page size goes back to the
    // chapter, which is quick, and the whole book follows in the background.
    // The same appearance keeps what is shown. An automatic Hybrid edit
    // requests chapter mode even when the last frame is still a chapter:
    // the worker may have adopted the whole book before that frame arrives.
    // A Text preview owns a single section. Reflow it in place; it has no
    // whole-book layout to switch to or rebuild in the background.
    if (preview_)
        chapterMode = -1;
    else if (chapterMode == hybridChapterMode
             || (chapterMode < 0 && renderingMode::countsInBackground()))
        chapterMode = next != desired || resized ? 1 : -1;
    // A publisher page label refresh can start adopting the whole book in
    // the same Settings save that selects Faster. The displayed chapter
    // no longer tells us which layout the worker will return.
    const bool modeChanged = chapterMode >= 0
            && (chapterMode != previousMode
                || (chapterMode == 1 && desiredChapterMode < 0 && adoptingFullDocument_));
    if (next != desired || resized || modeChanged) {
        if (chapterMode >= 0)
            desiredChapterMode = chapterMode;
        const auto previousBionic = desired.value("bold_reading").toString("off");
        const auto nextBionic = next.value("bold_reading").toString("off");
        const auto reason = nextBionic != previousBionic
                ? (nextBionic == "off" ? RenderReason::DisableBionic : RenderReason::EnableBionic)
                : (next == desired && resized ? RenderReason::PageLayout
                                              : RenderReason::Appearance);
        // Only the chapter mode changes: Hybrid shows the whole book that its
        // build laid out.
        const auto kind =
                next == desired && !resized ? RequestKind::ModeChange : RequestKind::Reflow;
        desired = next;
        request(kind, reason);
    }
}

bool ReaderSession::style(int pixels, int spacing)
{
    return style(pixels, spacing, fontFace(), margin(), alignment());
}

bool ReaderSession::style(int pixels, int spacing, const QString &face, int margin)
{
    return style(pixels, spacing, face, margin, alignment());
}

bool ReaderSession::style(int pixels, int spacing, const QString &face, int margin,
                          const QString &alignment)
{
    if (temporaryTypography())
        return false;
    if (pixels < minimumFontPixels() || pixels > maximumFontPixels() || spacing < minimumLineSpacing
        || spacing > maximumLineSpacing || margin < 0 || margin > readingPixels(marginLimit())
        || (!face.isEmpty() && !frame.fonts.contains(face))
        || (alignment != "publisher" && alignment != "left" && alignment != "justify"
            && alignment != "center" && alignment != "right"))
        return false;
    auto next = desired;
    next["font_pixels"] = pixels;
    next["line_spacing"] = spacing;
    next["font_face"] = face;
    next["margin_pixels"] = margin;
    next["text_alignment"] = alignment;
    if (next != desired) {
        desired = next;
        request(RequestKind::Reflow);
    }
    return true;
}

void ReaderSession::setDarkMode(bool enabled)
{
    if (temporaryTypography())
        return;
    if (desired.value("dark_mode").toBool(false) == enabled)
        return;
    desired["dark_mode"] = enabled;
    request(RequestKind::Reflow);
}

bool ReaderSession::setThickness(int steps)
{
    if (temporaryTypography() || steps < 0 || steps > 12
        || desired.value("bold_reading").toString("off") != "off")
        return false;
    if (steps != thickness()) {
        desired["weight_steps"] = steps;
        request(RequestKind::Reflow);
    }
    return true;
}

bool ReaderSession::setWeight(int steps)
{
    if (temporaryTypography())
        return false;
    const auto axis = weightAxis();
    if (axis.available() ? (steps < axis.minimum || steps > axis.maximum)
                         : (steps < 0 || steps > 12))
        return false;
    if (desired.value("bold_reading").toString("off") != "off")
        return false;
    if (steps != weight()) {
        desired[axis.available() ? "font_weight" : "weight_steps"] = steps;
        request(RequestKind::Reflow);
    }
    return true;
}

bool ReaderSession::setOpticalSize(double points)
{
    const auto axis = opticalSizeAxis();
    if (temporaryTypography() || !axis.available() || !std::isfinite(points)
        || (points < axis.minimum || points > axis.maximum) || points != std::floor(points))
        return false;
    if (points != opticalSize()) {
        desired["font_optical_size"] = points;
        request(RequestKind::Reflow);
    }
    return true;
}

bool ReaderSession::setHyphenation(const QString &mode)
{
    if (temporaryTypography())
        return false;
    if (mode != "auto" && mode != "on" && mode != "off")
        return false;
    if (mode != hyphenation()) {
        desired["hyphenation"] = mode;
        request(RequestKind::Reflow);
    }
    return true;
}

bool ReaderSession::canTurn() const
{
    return navigator.canTurn();
}

bool ReaderSession::paginationPending() const
{
    return openingPipeline.paginationPending();
}

void ReaderSession::setPaginationTiming(renderingMode::Pagination timing)
{
    openingPipeline.setPaginationTiming(timing);
}

void ReaderSession::setEditingAppearance(bool editing)
{
    openingPipeline.setEditingAppearance(editing);
}

bool ReaderSession::paginationDeferred() const
{
    return openingPipeline.paginationDeferred();
}

void ReaderSession::requestPagination(bool navigate)
{
    openingPipeline.requestPagination(navigate);
}

bool ReaderSession::adoptWholeBookForNavigation()
{
    if (!fullDocumentPending_ || running || hasPendingTurn() || !navigator.canTurn()
        || !frame.state.contains("book_fraction") || !renderingMode::countsInBackground())
        return false;
    // Only the foreground render can switch layouts. An empty target keeps
    // the current passage and lets the worker check the prepared book again.
    cancelPagePreview();
    request();
    return true;
}

void ReaderSession::cancelPendingTurn()
{
    navigator.cancelPendingTurn();
}

void ReaderSession::pauseHybridTurnPreparation(bool paused)
{
    openingPipeline.pauseHybridTurnPreparation(paused);
}

bool ReaderSession::turn(int direction)
{
    return navigator.turn(direction);
}

bool ReaderSession::go(int target)
{
    return navigator.go(target);
}

bool ReaderSession::goToFraction(double fraction)
{
    return navigator.goToFraction(fraction);
}

bool ReaderSession::goTo(const QString &anchor, bool keepLayout, const QString &noteReference)
{
    return navigator.goTo(anchor, keepLayout, noteReference);
}

bool ReaderSession::goToChapter(int index)
{
    return navigator.goToChapter(index);
}

bool ReaderSession::goToNative(const QString &location, std::function<void(QString)> finished)
{
    return navigator.importPosition(location, true, std::move(finished));
}

bool ReaderSession::goToSyncedPosition(const QString &position,
                                       std::function<void(QString)> finished)
{
    return navigator.importPosition(position, false, std::move(finished));
}

void ReaderSession::describeSyncedPosition(const QString &position,
                                           std::function<void(SyncedPositionDescription)> finished)
{
    navigator.describeSyncedPosition(position, std::move(finished));
}

void ReaderSession::compareNativePosition(const QString &location,
                                          std::function<void(PositionComparison)> finished)
{
    navigator.compareNativePosition(location, std::move(finished));
}

void ReaderSession::coverImage(QSize maximumSize, std::function<void(QImage, QFileInfo)> finished,
                               QString preferredPath, bool preferEmbedded)
{
    auto engine = scheduler.engine();
    const auto lease = scheduler.lease();
    QPointer<ReaderSession> guard(this);
    EngineScheduler::enqueue(
            [engine, guard, lease, maximumSize, preferredPath, preferEmbedded, finished] {
                EngineJob activity;
                QFileInfo before(preferredPath);
                const auto bytes = before.size();
                const auto modified = before.lastModified();
                QString usedPath;
                auto image = lease && !lease->revoked()
                        ? engine->coverImage(maximumSize, preferredPath, &usedPath, preferEmbedded)
                        : QImage();
                const QFileInfo after(usedPath);
                const auto source = !usedPath.isEmpty() && before.isAbsolute() && before.isFile()
                                && bytes == after.size() && modified == after.lastModified()
                        ? before
                        : QFileInfo();
                EngineScheduler::deliver([guard, lease, image = std::move(image), source,
                                          finished]() mutable {
                    if (!guard)
                        return;
                    const bool valid = guard->scheduler.active(lease);
                    finished(valid ? std::move(image) : QImage(), valid ? source : QFileInfo());
                });
            });
}

void ReaderSession::sleepOverlay(const QStringList &directories,
                                 std::function<void(QImage)> finished)
{
    const auto lease = scheduler.lease();
    const QPointer<ReaderSession> guard(this);
    EngineScheduler::enqueue([guard, lease, directories, finished = std::move(finished)] {
        auto image = lease && !lease->revoked() ? storage::loadSleepOverlay(directories) : QImage();
        EngineScheduler::deliver([guard, lease, image = std::move(image), finished]() mutable {
            if (guard && guard->scheduler.active(lease))
                finished(std::move(image));
        });
    });
}

void ReaderSession::sleepWallpapers(const QStringList &directories, const QStringList &wanted,
                                    QSize bound,
                                    std::function<void(QStringList, QVector<QImage>)> finished)
{
    const auto lease = scheduler.lease();
    const QPointer<ReaderSession> guard(this);
    EngineScheduler::enqueue(
            [guard, lease, directories, wanted, bound, finished = std::move(finished)] {
                QStringList names;
                QVector<QImage> images;
                if (lease && !lease->revoked()) {
                    names = storage::sleepWallpapers(directories);
                    for (const auto &name : wanted)
                        images.append(storage::loadSleepWallpaper(directories, name, bound));
                }
                EngineScheduler::deliver([guard, lease, names = std::move(names),
                                          images = std::move(images), finished]() mutable {
                    if (guard && guard->scheduler.active(lease))
                        finished(std::move(names), std::move(images));
                });
            });
}

void ReaderSession::returnPage(QString position, QString noteReference,
                               std::function<void(PassagePage)> finished)
{
    const auto latest = scheduler.layouts();
    const auto layout = latest->load();
    const auto lease = scheduler.lease();
    scheduler.query<PassagePage>(
            [position, noteReference, latest, layout, lease](Engine &engine) {
                const auto current = [&] {
                    return latest->load() == layout && lease && !lease->revoked();
                };
                PassagePage result;
                if (!current())
                    return result;
                if (!noteReference.isEmpty()) {
                    const int screen = engine.continuationPage(position, noteReference);
                    if (screen >= 0) {
                        result.start = engine.pageStart(screen);
                        const int body = engine.pagesOf({ noteReference }, false, nullptr, current)
                                                 .value(0, -1);
                        const int page = engine.bookPages({ noteReference }, current).value(0);
                        if (body >= 0 && page > 0)
                            result.bookPage = page - 1 + screen - body;
                        return result;
                    }
                }
                // A jump can adopt the prepared book. A chapter's text fraction
                // can still give a different page even after counting finishes.
                int page = engine.wholeBookPages({ position }, current).value(0);
                if (page <= 0 && current())
                    page = engine.bookPages({ position }, current).value(0);
                result.bookPage = page > 0 ? page - 1 : -1;
                const int loaded =
                        engine.pagesOf({ position }, false, nullptr, current).value(0, -1);
                if (loaded >= 0)
                    result.start = engine.pageStart(loaded);
                return result;
            },
            [layout, lease](ReaderSession &owner) {
                return owner.scheduler.currentLayout(layout, lease);
            },
            std::move(finished), Stale::Skip);
}

void ReaderSession::bookmarkPages(QStringList positions, std::function<void(QVector<int>)> finished)
{
    bookmarkPageLabels(
            std::move(positions),
            [finished](BookmarkLocations result) { finished(std::move(result.bookPages)); }, false);
}

void ReaderSession::bookmarkPageLabels(QStringList positions,
                                       std::function<void(BookmarkLocations)> finished,
                                       bool wantPrinted)
{
    markupQueries.bookmarkPageLabels(std::move(positions), std::move(finished), wantPrinted);
}

void ReaderSession::bookmarkLocations(QStringList positions,
                                      std::function<void(BookmarkLocations)> finished,
                                      bool rangeEndpoints, bool sourceOrder,
                                      std::shared_ptr<std::atomic_bool> cancelled, bool wantPrinted,
                                      const QHash<int, QString> &noteReferences)
{
    markupQueries.bookmarkLocations(std::move(positions), std::move(finished), rangeEndpoints,
                                    sourceOrder, std::move(cancelled), wantPrinted, noteReferences);
}

void ReaderSession::pageSummary(int page, std::function<void(PageSummary)> finished,
                                const QString &noteReference)
{
    const bool pairedWindow =
            frame.state.contains("book_fraction") && frame.state.value("columns").toInt() == 2;
    const auto shown = page == this->page() ? frame.pageStart : QString();
    const auto latest = scheduler.layouts();
    const auto job = latest->load();
    const auto lease = scheduler.lease();
    const bool ready = layoutReady_;
    scheduler.query<PageSummary>(
            [page, job, latest, lease, ready, shown, pairedWindow, noteReference,
             printed = usePublisherPageNumbers](Engine &engine) {
                PageSummary summary;
                if (!ready || latest->load() != job || !lease || lease->revoked())
                    return summary;
                summary.start = shown.isEmpty() ? engine.pageStart(page) : shown;
                // Reflow can put a note beside body text. Only a page starting
                // inside this citation needs its reference to find it again.
                const int continuation = noteReference.isEmpty()
                        ? -1
                        : engine.continuationPage(summary.start, noteReference);
                const int local = continuation >= 0 ? continuation
                        : shown.isEmpty()           ? page
                                                    : engine.pagesOf({ shown }).value(0, -1);
                if (local < 0)
                    return PageSummary{};
                if (continuation >= 0)
                    summary.noteReference = noteReference;
                summary.excerpt = engine.pageExcerpt(local);
                const auto &body = continuation >= 0 ? noteReference : summary.start;
                if (printed)
                    summary.printedPage = engine.printedPageLabel(body);
                // Bookmark storage refuses longer titles.
                summary.chapter = storage::boundedText(engine.chapterTitle(body), 512);
                if (pairedWindow && engine.fullDocumentReady() && !summary.start.isEmpty())
                    summary.bookPage = qMax(-1, engine.bookPages({ summary.start }).value(0) - 1);
                return summary;
            },
            [job, lease](ReaderSession &session) {
                return session.scheduler.currentLayout(job, lease);
            },
            std::move(finished));
}

void ReaderSession::cancelPagePreview()
{
    scheduler.cancelPreview();
}

void ReaderSession::previewPage(int page, QSize bounds, std::function<void(QImage)> finished)
{
    previewPages({ page }, bounds, [finished](int, QImage image) { finished(std::move(image)); });
}

void ReaderSession::previewPages(const QVector<int> &requested, QSize bounds,
                                 std::function<void(int, QImage)> finished)
{
    cancelPagePreview();
    if (running || retiring || !scheduler.active() || requested.isEmpty() || requested.size() > 3
        || bounds.isEmpty() || qint64(bounds.width()) * bounds.height() > 1024 * 1024)
        return;
    for (int page : requested)
        if (page < 0 || page >= pages())
            return;
    const auto current = scheduler.previewGuard();
    const auto engine = scheduler.engine();
    const auto markup = markupQueries.request();
    const auto markupGeneration = markupQueries.generation();
    const bool dark = frame.state.value("dark_mode").toBool(false);
    QPointer<ReaderSession> guard(this);
    EngineScheduler::enqueue([engine, guard, requested, bounds, finished, current, markup,
                              markupGeneration, dark] {
        if (!current())
            return;
        EngineJob activity;
        QVector<QPair<QString, QString>> ranges;
        for (const auto &range : markup.saved)
            ranges.append(qMakePair(range.start, range.end));
        for (int page : requested) {
            if (!current())
                return;
            auto full = engine->image(page);
            if (!full.isNull() && !ranges.isEmpty()) {
                const auto geometry = engine->pageRangeRects(page, ranges);
                bool marked = false;
                for (const auto &rectangles : geometry)
                    marked = marked || !rectangles.isEmpty();
                if (marked)
                    render::paintPreviewHighlights(full, geometry, markup.saved, dark);
            }
            if (!current())
                return;
            const auto image = render::scalePagePreview(full, bounds);
            EngineScheduler::deliver([guard, page, image, finished, current, markupGeneration] {
                if (guard && current() && guard->markupGeneration() == markupGeneration)
                    finished(page, image);
            });
        }
    });
}

void ReaderSession::previewAdjacentPage(int direction, QSize bounds, QStringList bookmarkPositions,
                                        std::function<void(QImage, bool)> finished)
{
    cancelPagePreview();
    if (running || retiring || !scheduler.active() || (direction != -1 && direction != 1)
        || bounds.isEmpty() || qint64(bounds.width()) * bounds.height() > 1024 * 1024)
        return;
    const auto current = scheduler.previewGuard();
    const auto engine = scheduler.engine();
    const auto markup = markupQueries.request();
    const auto markupGeneration = markupQueries.generation();
    const bool dark = frame.state.value("dark_mode").toBool(false);
    QPointer<ReaderSession> guard(this);
    EngineScheduler::enqueue([engine, guard, direction, bounds, finished, current, markup,
                              markupGeneration, dark, bookmarkPositions,
                              adoptingFullDocument = fullDocumentPending_] {
        if (!current())
            return;
        EngineJob activity;
        BackgroundDiagnostic diagnostic("Adjacent page preview", *engine, current);
        EngineSlowdownScope slowdown(true, [&current] { return !current(); });
        QVector<QPair<QString, QString>> ranges;
        for (const auto &range : markup.saved)
            ranges.append(qMakePair(range.start, range.end));
        auto preview = engine->previewTurn(direction, ranges, current, bookmarkPositions,
                                           adoptingFullDocument);
        if (!current())
            return;
        // A page without a picture still answers, so the caller can ask for the next one.
        QImage image;
        if (!preview.image.isNull()) {
            if (!markup.saved.isEmpty())
                render::paintPreviewHighlights(preview.image, preview.ranges, markup.saved, dark);
            image = render::scalePagePreview(preview.image, bounds);
        }
        slowdown.checkpoint();
        if (!current())
            return;
        EngineScheduler::deliver([guard, image, bookmarked = preview.bookmarked, finished, current,
                                  markupGeneration] {
            if (guard && current() && guard->markupGeneration() == markupGeneration)
                finished(image, bookmarked);
        });
    });
}

namespace {
ReaderSession::AppearanceImage textPreview(const QImage &image, int cropTop, int inset)
{
    if (image.isNull() || pageNeedsTextSample(image))
        return {};
    cropTop = qBound(0, cropTop, image.height() - 1);
    if (pageTextOnly(image))
        return { image, cropTop };
    const auto illustrations = pageContent(image).images.rectangles;
    if (illustrations.isEmpty())
        return { image, cropTop };

    // Use complete rows outside illustrations, so a tall image cannot be
    // mistaken for a line of text that extends past the preview.
    QRegion rows(QRect(0, cropTop, 1, image.height() - cropTop));
    for (const auto &illustration : illustrations)
        rows -= QRect(0, illustration.top(), 1, illustration.height());
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    const auto bands = rows.rects();
#else
    const auto &bands = rows;
#endif
    const auto hasInk = [&image](int y) {
        const auto paper = image.pixel(0, y);
        for (int x = 1; x < image.width(); ++x) {
            if (image.pixel(x, y) != paper)
                return true;
        }
        return false;
    };
    for (const auto &band : bands) {
        for (int y = band.top(); y <= band.bottom(); ++y) {
            if (!hasInk(y))
                continue;
            if (band.top() == cropTop)
                return { image, cropTop };
            int end = y + 1;
            while (end <= band.bottom() && hasInk(end))
                ++end;
            return { image, qMax(band.top(), y - inset), false, end - cropTop };
        }
    }
    return {};
}
} // namespace

bool ReaderSession::appearancePage(PreviewPage kind, int cropTop, int inset,
                                   std::function<void(AppearanceImage)> finished,
                                   std::function<void()> dropped)
{
    cancelPagePreview();
    if (running || retiring || !scheduler.active())
        return false;
    const auto current = scheduler.previewGuard();
    const auto engine = scheduler.engine();
    QPointer<ReaderSession> guard(this);
    // Reports a replaced request on the main thread.
    const auto drop = [guard, dropped] {
        if (guard && dropped)
            dropped();
    };
    EngineScheduler::enqueue([engine, guard, kind, fonts = fonts_, source = image(),
                              settings = state(), cropTop, inset, finished, current, drop] {
        if (!current()) {
            EngineScheduler::deliver(drop);
            return;
        }
        EngineJob activity;
        DiagnosticOperation operation("appearance-preview-page");
        const auto render = [&]() -> AppearanceImage {
            if (kind == PreviewPage::Layout)
                return { engine->imageFromAnchor(true), cropTop };
            if (!pageNeedsTextSample(source)) {
                const bool illustrated =
                        !pageTextOnly(source) && !pageContent(source).images.rectangles.isEmpty();
                const auto body = illustrated ? source : engine->imageFromAnchor(false);
                const auto preview = textPreview(body, cropTop, inset);
                if (!preview.image.isNull())
                    return preview;
            }
            return { drawReadingTextSample(fonts, source.size(), settings), cropTop, true };
        };
        const auto result = render();
        EngineScheduler::deliver([guard, result, finished, current, drop] {
            if (guard && current())
                finished(result);
            else
                drop();
        });
    });
    return true;
}

void ReaderSession::nativePosition(std::function<void(QString, QString)> finished)
{
    navigator.nativePosition(std::move(finished));
}

void ReaderSession::intersectingRanges(const QString &start, const QString &end,
                                       QVector<QPair<QString, QString>> ranges,
                                       std::function<void(QVector<int>)> finished)
{
    markupQueries.intersectingRanges(start, end, std::move(ranges), std::move(finished));
}

void ReaderSession::annotationPageEdges(std::function<void(AnnotationPageEdges)> finished)
{
    markupQueries.annotationPageEdges(std::move(finished));
}

void ReaderSession::annotationTokenAt(QPoint point, std::function<void(AnnotationToken)> finished,
                                      const QString &boundary, bool start)
{
    markupQueries.annotationTokenAt(point, std::move(finished), boundary, start);
}

void ReaderSession::annotationRange(const QString &startTokenStart, const QString &startTokenEnd,
                                    const QString &endTokenStart, const QString &endTokenEnd,
                                    std::function<void(TextRange)> finished, bool endTokenPolicy,
                                    bool startTokenPolicy)
{
    markupQueries.annotationRange(startTokenStart, startTokenEnd, endTokenStart, endTokenEnd,
                                  std::move(finished), endTokenPolicy, startTokenPolicy);
}

void ReaderSession::textRange(const QString &start, const QString &end,
                              std::function<void(TextRange)> finished, bool withContext)
{
    markupQueries.textRange(start, end, std::move(finished), withContext);
}

void ReaderSession::imageAt(QPoint point, std::function<void(QImage)> finished,
                            const QString &resource)
{
    markupQueries.imageAt(point, std::move(finished), resource);
}

bool ReaderSession::linkDetails(const QString &source, std::function<void(LinkDetails)> finished,
                                std::function<bool()> current, LinkLookup lookup,
                                std::function<void()> dropped)
{
    return markupQueries.linkDetails(source, std::move(finished), std::move(current), lookup,
                                     std::move(dropped));
}

ReaderSession::~ReaderSession()
{
    scheduler.stop();
}

void ReaderSession::cancelSearch()
{
    searchService.cancel();
}

void ReaderSession::search(const QString &query, std::function<void(SearchBatch)> finished,
                           SearchScope scope, const QString &origin, bool details,
                           SearchOptions options)
{
    searchService.search(query, std::move(finished), scope, origin, details, options);
}

void ReaderSession::searchDetails(QVector<SearchHit> hits, SearchScope scope, const QString &origin,
                                  std::function<void(QVector<SearchHit>)> finished)
{
    searchService.resolveDetails(std::move(hits), scope, origin, std::move(finished));
}

void ReaderSession::prepareSearch()
{
    searchService.prepare();
}

void ReaderSession::completeFrameMarkup(ReaderFrame result, quint64 job,
                                        const std::shared_ptr<SourceLease> &lease,
                                        std::function<void(ReaderFrame)> finished)
{
    markupQueries.completeFrameMarkup(std::move(result), job, lease, std::move(finished));
}

quint64 ReaderSession::setMarkup(const ReaderMarkupRequest &request)
{
    return markupQueries.setMarkup(request);
}

void ReaderSession::captureMarkup(std::function<void(bool)> finished)
{
    markupQueries.captureMarkup(std::move(finished));
}

void ReaderSession::annotationGeometry(const QString &start, const QString &end,
                                       std::function<void(AnnotationGeometry)> finished)
{
    markupQueries.annotationGeometry(start, end, std::move(finished));
}

void ReaderSession::rangeRects(const QString &start, const QString &end,
                               std::function<void(QVector<QRect>)> finished)
{
    markupQueries.rangeRects(start, end, std::move(finished));
}

void ReaderSession::rangeRectGroups(QVector<QPair<QString, QString>> ranges,
                                    std::function<void(QVector<QVector<QRect>>)> finished)
{
    markupQueries.rangeRectGroups(std::move(ranges), std::move(finished));
}

void ReaderSession::setScreenSize(QSize screen)
{
    screenSize = screen;
    const int limit = readingPixels(marginLimit());
    for (const auto *key : appearance::marginKeys)
        if (desired.value(key).toInt() > limit)
            desired[key] = limit;
}

void ReaderSession::resize(QSize size)
{
    if (size == desiredSize || size.width() < 320 || size.height() < 240)
        return;
    desiredSize = size;
    // Hybrid rendering: another page size goes back to the chapter, as
    // another appearance does in requestAppearance(). Laying out the whole
    // book again would hold up the reader; it follows in the background.
    if (!preview_ && renderingMode::countsInBackground()) {
        if (!paginationDeferred())
            openingPipeline.resetPagination();
        fullDocumentPending_ = false;
        desiredChapterMode = 1;
    }
    request(RequestKind::Reflow, RenderReason::PageLayout);
}

int ReaderSession::firstMainPage() const
{
    return navigator.firstMainPage();
}

int ReaderSession::lastMainPage() const
{
    return navigator.lastMainPage();
}

double ReaderSession::mainProgress() const
{
    return navigator.mainProgress();
}

QVector<double> ReaderSession::chapterTicks() const
{
    return frame.chapterTicks;
}

int ReaderSession::mainPercent() const
{
    return navigator.mainPercent();
}

QString ReaderSession::navigationPrintedPage(int index, bool chapter)
{
    return navigator.navigationPrintedPage(index, chapter);
}

QString ReaderSession::displayPageLabel(int absolute, const QString &style) const
{
    return navigator.displayPageLabel(absolute, style);
}

QString ReaderSession::displayBookPosition(const QString &style) const
{
    return navigator.displayBookPosition(style);
}

void ReaderSession::chapterBoundaryActions(
        int index, std::function<void(QVector<ChapterBoundaryAction>)> finished)
{
    const auto links = frame.chapters;
    if (index < 0 || index >= links.size() || links[index].position.isEmpty() || !scheduler.lease())
        return;
    const auto engine = scheduler.engine();
    const auto lease = scheduler.lease();
    const auto job = scheduler.revision();
    const QPointer<ReaderSession> guard(this);
    EngineScheduler::enqueue([engine, lease, job, guard, links, index, finished] {
        if (lease->revoked())
            return;
        EngineJob activity;
        const auto original = engine->mainTextMarks;
        auto hints = engine->mainTextHints();
        bool hintsDeferred = false;
        if (!engine->validMainTextRange(hints.first, hints.second, &hintsDeferred))
            hints.second.clear();
        QVector<ChapterBoundaryAction> actions;
        for (bool start : { true, false }) {
            if (hintsDeferred)
                break;
            const auto key = start ? "start" : "end";
            for (bool reset : { false, true }) {
                bool deferred = false;
                auto marks = original;
                if (reset) {
                    if (!marks.contains(key))
                        continue;
                    marks.remove(key);
                } else {
                    const auto &link = links[index];
                    const auto entryStart =
                            engine->chapterBoundaryPosition(links, index, &deferred);
                    if (entryStart.isEmpty() || deferred)
                        continue;
                    const auto anchor =
                            start ? entryStart : engine->afterChapter(links, index, &deferred);
                    if (anchor.isNull() || deferred
                        || (!start && !engine->validMainTextRange(entryStart, anchor, &deferred)))
                        continue;
                    marks[key] = qt::object({ { "index", index },
                                              { "title", link.title },
                                              { "position", link.position },
                                              { "anchor", anchor } });
                }
                const auto anchor = [&marks](const char *side, const QString &fallback) {
                    const auto mark = marks.value(side).toObject();
                    return mark.contains("anchor") ? mark.value("anchor").toString() : fallback;
                };
                const auto first = anchor("start", hints.first);
                if (start && !reset && marks.contains("end")) {
                    const auto oldStart =
                            original.value("start").toObject().value("anchor").toString();
                    // A later start begins a new range, even inside the previous range.
                    const bool startsLater = !oldStart.isEmpty()
                            && engine->validMainTextRange(oldStart, first, &deferred);
                    const bool fits = startsLater || deferred
                            || engine->validMainTextRange(first, anchor("end", hints.second),
                                                          &deferred);
                    if (deferred)
                        continue;
                    if (startsLater || !fits)
                        marks.remove("end");
                }
                if (!engine->validMainTextRange(first, anchor("end", hints.second), &deferred))
                    continue;
                actions.append({ start, reset, [guard, job, original, marks] {
                                    if (!guard || !guard->scheduler.current(job)
                                        || guard->mainTextMarks() != original)
                                        return false;
                                    guard->applyChapterMarks(marks);
                                    return true;
                                } });
            }
        }
        EngineScheduler::deliver([guard, job, actions, finished] {
            if (guard && guard->scheduler.current(job))
                finished(actions);
        });
    });
}

void ReaderSession::applyChapterMarks(const QJsonObject &marks)
{
    frame.state["main_text_marks"] = marks;
    const auto engine = scheduler.engine();
    const auto lease = scheduler.lease();
    EngineScheduler::enqueue([engine, lease, marks] {
        if (!lease->revoked())
            engine->mainTextMarks = marks;
    });
    request();
}

void ReaderSession::retryImage(int resource)
{
    if (resource < 0 || running || retiring || navigator.hasPendingTurn())
        return;
    if (retryRevision != scheduler.revision())
        imageRetries.clear();
    retryRevision = scheduler.revision();
    if (!imageRetries.contains(resource))
        imageRetries.append(resource);
    loadImages();
}

void ReaderSession::loadImages()
{
    if (retryRevision != scheduler.revision())
        imageRetries.clear();
    if (retiring || running || navigator.hasPendingTurn() || loadingImage || !scheduler.active()
        || !openingResult_.ready()
        || (imageRetries.isEmpty() && frame.resources.value("pending_images").toInt() == 0)
        || !frame.error.isEmpty())
        return;
    // First publish the loading state. The next pass does the transfer, so
    // even a slow retry gives immediate feedback and cannot be queued twice.
    const int retry = imageRetries.isEmpty() ? -1 : imageRetries.takeFirst();
    loadingImage = true;
    const auto engine = scheduler.engine();
    const auto latest = scheduler.frames();
    const auto job = scheduler.revision();
    QPointer<ReaderSession> guard(this);
    const auto lease = scheduler.lease();
    const auto positions = positions_;
    const auto markup = markupQueries.request();
    const auto markupGeneration = markupQueries.generation();
    const bool preview = preview_;
    EngineScheduler::enqueue([guard, engine, latest, job, lease, preview, positions, markup, retry,
                              markupGeneration, printed = usePublisherPageNumbers] {
        EngineJob activity;
        ReaderFrame result;
        bool loaded = false;
        const auto current = [latest, job, lease] {
            return latest->load() == job && !lease->revoked();
        };
        if (current()) {
            const bool timing = diagnosticsActive();
            QElapsedTimer timer;
            if (timing)
                timer.start();
            loaded = retry >= 0 ? engine->retryImage(retry) : engine->loadNextImage(current);
            if (loaded && current())
                result = capture(*engine, positions, false, markup, markupGeneration, printed);
            if (loaded && timing && retry < 0)
                diagnostic("image-load-end",
                           { { "elapsed_ms", double(timer.elapsed()) },
                             { "current", current() },
                             { "failed", !engine->resourceError().isEmpty() } },
                           false);
        }
        // Every loaded image invalidates page pixels. Refill once the batch is
        // complete, after handing over the current frame, rather than redrawing
        // neighbours that the next image will immediately invalidate.
        const bool refill = loaded && !preview && result.error.isEmpty()
                && result.resources.value("pending_images").toInt() == 0 && current();
        EngineScheduler::deliver([guard, loaded, refill, result = std::move(result), job, lease,
                                  retry] {
            if (!guard) {
                return;
            }
            guard->completeFrameMarkup(
                    std::move(result), job, lease,
                    [guard, loaded, refill, job, lease, retry](ReaderFrame result) {
                        if (!guard || guard->scheduler.lease() != lease)
                            return;
                        guard->loadingImage = false;
                        if (lease->revoked())
                            return;
                        if (loaded && !guard->running && job == guard->scheduler.revision()) {
                            guard->frame = result;
                            if (guard->updated)
                                guard->updated();
                        }
                        if (guard) {
                            if (refill && guard->imageRetries.isEmpty()
                                && job == guard->scheduler.revision())
                                guard->openingPipeline.resumeIdleWork(1, job);
                            else if (loaded || retry >= 0 || job != guard->scheduler.revision())
                                guard->loadImages();
                        }
                    });
        });
    });
}

RenderProgress ReaderSession::renderProgress() const
{
    auto result = renderProgress_;
    if (result.active)
        result.elapsedMilliseconds = renderTimer.elapsed();
    return result;
}

void ReaderSession::beginRenderProgress(RenderReason reason)
{
    renderProgress_ = {};
    renderProgress_.active = true;
    renderProgress_.reason = reason;
    renderProgress_.revision = scheduler.revision();
    renderTimer.start();
    if (renderProgressChanged)
        renderProgressChanged();
}

void ReaderSession::clearRenderProgress()
{
    if (!renderProgress_.active)
        return;
    renderProgress_ = {};
    renderTimer.invalidate();
    if (renderProgressChanged)
        renderProgressChanged();
}

void ReaderSession::request(RequestKind kind, RenderReason reason)
{
    const bool appearanceChange = kind != RequestKind::Navigation;
    if (openingPreview_ && appearanceChange) {
        int choice = 0;
        if (desiredSize == openingPreview_->size) {
            const int pixels = desired.value("font_pixels").toInt();
            const auto face = desired.value("font_face").toString();
            auto changed = frame.state;
            if (pixels != frame.state.value("font_pixels").toInt() && pixels >= minimumFontPixels()
                && pixels <= maximumFontPixels()) {
                changed["font_pixels"] = pixels;
                choice = pixels;
            } else if (!face.isEmpty() && face != frame.state.value("font_face").toString()) {
                changed["font_face"] = face;
                choice = -1 - openingPreview_->faces.indexOf(face);
            }
            if (choice && !appearance::same(changed, desired))
                choice = 0;
        }
        openingPreview_->fontChoice.store(choice);
        return;
    }
    cancelPendingTurn();
    turning = false;
    if (appearanceChange) {
        fullDocumentPending_ = false;
        layoutReady_ = false;
        scheduler.invalidateLayout();
        // Hybrid's switch to the whole book keeps the layout it has timed.
        if (kind == RequestKind::Reflow) {
            layoutClock_.start();
            layoutReadyMilliseconds_ = -1;
            ++layoutStarts_;
            if (!preview_)
                scheduler.engine()->progress->reset();
        }
        searchService.interrupt();
    } else {
        cancelSearch();
    }
    scheduler.advance();
    QPointer<ReaderSession> guard(this);
    if (appearanceChange || renderProgress_.active)
        beginRenderProgress(appearanceChange ? reason : renderProgress_.reason);
    if (!guard)
        return;
    if (!running)
        dispatch();
}

// A resize can supersede an edit, so compare the displayed settings. Automatic
// landscape columns and pixel-only edits leave the grace period alone.
static bool paginationChanged(const QJsonObject &before, const QJsonObject &after)
{
    for (const auto *key : appearance::keys) {
        const QLatin1String name(key);
        if (name == "columns" && after.value("two_columns_landscape").toBool())
            continue;
        if (name != "dark_mode" && name != "weight_steps" && name != "normalize_text_colors"
            && before.value(name) != after.value(name))
            return true;
    }
    return false;
}

void ReaderSession::dispatch(bool pageTurn, std::function<void()> afterFrame)
{
    running = true;
    turning = pageTurn;
    const auto positions = positions_;
    const auto markup = markupQueries.request();
    const auto markupGeneration = markupQueries.generation();
    auto navigation = navigator.takeTarget();
    const bool keepLayout = navigation.keepLayout && !navigation.anchor.isEmpty();
    const bool swapToFull =
            !keepLayout && std::exchange(fullDocumentPending_, false) && desiredChapterMode < 0;
    if (swapToFull)
        adoptingFullDocument_ = true;
    // A ready notification is only a try. Keep it local to this job until
    // adoption succeeds, so a superseded try cannot request a full load.
    RenderLayout layout{ desired, desiredSize, desiredChapterMode, swapToFull,
                         std::move(navigation) };
    const auto job = scheduler.revision();
    auto engine = scheduler.engine();
    QPointer<ReaderSession> guard(this);
    const auto lease = scheduler.lease();
    const auto latest = scheduler.frames();
    const auto layouts = scheduler.layouts();
    const auto progress = [guard, job, lease, latest, painted = QElapsedTimer(),
                           previousStage = OpeningStage::Styles,
                           previousPercent = -1](OpeningStage stage, int percent) mutable {
        if (latest->load() != job || !lease || lease->revoked())
            return;
        percent = qBound(0, percent, 100);
        const bool changedStage = stage != previousStage;
        if (int(stage) < int(previousStage) || (!changedStage && percent <= previousPercent)) {
            return;
        }
        // Throttle on the worker before queuing GUI work. Phase boundaries and
        // completion stay immediate, as they do while opening a book.
        if (!changedStage && percent != 100 && painted.isValid() && painted.elapsed() < 200) {
            return;
        }
        previousStage = stage;
        previousPercent = percent;
        painted.start();
        EngineScheduler::deliver([guard, job, lease, stage, percent] {
            if (!guard || !guard->scheduler.matches(job, lease) || !lease || lease->revoked()
                || !guard->renderProgress_.active || guard->renderProgress_.revision != job)
                return;
            auto &current = guard->renderProgress_;
            if (current.stage == stage && current.percent == percent)
                return;
            current.stage = stage;
            current.percent = percent;
            if (guard->renderProgressChanged)
                guard->renderProgressChanged();
        });
    };
    if (diagnosticsActive())
        diagnostic("render-queued",
                   { { "render_id", double(job) }, { "delta", layout.navigation.delta } }, false);
    EngineScheduler::enqueue([guard, engine, layout = std::move(layout), job, lease, latest,
                              layouts, progress, positions, markup, markupGeneration, afterFrame,
                              printed = usePublisherPageNumbers] {
        const auto &navigation = layout.navigation;
        const int delta = navigation.delta;
        EngineJob activity;
        const bool timing = diagnosticsActive();
        QElapsedTimer timer;
        if (timing)
            timer.start();
        if (timing)
            diagnostic("render-start",
                       { { "render_id", double(job) },
                         { "page_turn", delta != 0 },
                         { "jump",
                           !navigation.anchor.isEmpty() || navigation.page >= 0
                                   || navigation.fraction >= 0 } },
                       delta == 0);
        const auto current = [latest, job, lease] {
            return latest->load() == job && lease && !lease->revoked();
        };
        EngineSlowdownScope slowdown(true, [&current] { return !current(); });
        const auto move = layout.apply(*engine, job, progress, current);
        // What the render spent before the frame: the appearance, the
        // turn or the jump. The rest is the capture of the frame.
        const double movedMs = timing ? timer.nsecsElapsed() / 1e6 : 0;
        // The panel needs far longer to draw a page than the engine does. Hand
        // the frame over first and prepare the neighbour pages after it.
        QJsonObject captureTimes;
        // Whether idle time drew the page that this render shows.
        const bool imageCached = timing && engine->cachedImageKey(engine->page()) != 0;
        auto result = capture(*engine, positions, false, markup, markupGeneration, printed,
                              timing ? &captureTimes : nullptr);
        const double capturedMs = timing ? timer.nsecsElapsed() / 1e6 - movedMs : 0;
        if (!move.error.isEmpty())
            result.error = move.error;
        if (result.error.isEmpty())
            result.turnDirection = move.turnDirection(*engine);
        if (result.turnDirection && move.oldImage
            && engine->preparedDamage(move.oldImage, result.image.cacheKey(), &result.damage))
            result.damageFrom = move.oldImage;
        slowdown.checkpoint();
        if (timing)
            diagnostic("render-end",
                       { { "render_id", double(job) },
                         { "emulated_wait_ms", slowdown.addedMilliseconds() },
                         { "page", engine->page() },
                         { "cached_pages", engine->cachedPages() },
                         { "loaded_pages", engine->pages() },
                         { "resources", result.resources },
                         { "book_fraction", engine->bookFraction() },
                         { "move_ms", movedMs },
                         { "capture_ms", capturedMs },
                         { "capture", captureTimes },
                         { "image_cached", imageCached },
                         { "damage_prepared", result.damageFrom != 0 },
                         { "elapsed_ms", double(timer.elapsed()) },
                         { "failed", !result.error.isEmpty() } },
                       result.error.isEmpty() ? DiagnosticSeverity::Activity
                                              : DiagnosticSeverity::Error);
        else if (!result.error.isEmpty())
            // Release logging records failed renders only, not every page.
            diagnostic("render-end", { { "failed", true } }, DiagnosticSeverity::Error);
        result.renderId = job;
        const bool failed = !result.error.isEmpty();
        EngineScheduler::deliver([guard, result = std::move(result), job, lease, delta, failed,
                                  afterFrame, layouts, adopted = move.adopted] {
            // Results of queries that ran before this render
            // reached the GUI before this frame and describe
            // the chapter that is still shown. Once the whole
            // book is adopted, every later result must come
            // from it. A refused switch keeps the chapter
            // layout and its results.
            if (adopted)
                layouts->fetch_add(1);
            if (!guard) {
                return;
            }
            guard->completeFrameMarkup(
                    std::move(result), job, lease,
                    [guard, job, lease, delta, failed, afterFrame](ReaderFrame result) {
                        if (!guard || guard->scheduler.lease() != lease)
                            return;
                        guard->running = false;
                        guard->turning = false;
                        if (!lease || lease->revoked()) {
                            guard->clearRenderProgress();
                            return;
                        }
                        // Do not flash intermediate layouts while newer settings wait.
                        if (job != guard->scheduler.revision()) {
                            guard->dispatch(false, afterFrame);
                            return;
                        }
                        if (!failed && !guard->preview_ && result.state.contains("book_fraction")
                            && renderingMode::countsInBackground()) {
                            if (result.turnDirection)
                                guard->openingPipeline.pageTurned();
                            else if (guard->renderProgress_.active
                                     && (guard->viewportEditPending_
                                         || paginationChanged(guard->frame.state, result.state)))
                                guard->openingPipeline.appearanceChanged();
                        }
                        guard->frame = result;
                        // Count only turns that reached the displayed frame. A chapter
                        // switch can deliver one turn with unrelated page numbers.
                        if (result.turnDirection && guard->temporaryTypography()) {
                            if (result.turnDirection > 0)
                                ++guard->benchmarkForwardTurns_;
                            else
                                ++guard->benchmarkBackwardTurns_;
                        }
                        // Explicit mode is pending intent, not the mode of
                        // completed frames. Later requests use that frame.
                        guard->desiredChapterMode = -1;
                        guard->adoptingFullDocument_ = false;
                        guard->viewportEditPending_ = false;
                        if (diagnosticsActive())
                            diagnostic("frame-ready",
                                       { { "render_id", double(job) }, { "page", guard->page() } },
                                       false);
                        // A rejected jump or appearance edit can retain a
                        // usable layout while reporting the command error.
                        guard->layoutReady_ =
                                !result.image.isNull() && result.state.value("pages").toInt() > 0;
                        // This is the latest request. Keep the values the engine
                        // resolved, including the pixel gap for the new font size.
                        guard->desired = result.state;
                        if (failed)
                            guard->cancelPendingTurn();
                        guard->clearRenderProgress();
                        if (!guard || guard->scheduler.lease() != lease)
                            return;
                        if (afterFrame && !lease->revoked()) {
                            afterFrame();
                            if (!guard || guard->scheduler.lease() != lease || guard->running
                                || guard->scheduler.revision() != job)
                                return;
                        }
                        if (guard->updated)
                            guard->updated();
                        if (guard) {
                            guard->searchService.startPending();
                        }
                        // Let the event loop compose this frame before starting the buffered
                        // turn. The callback can open controls, change layout or close first.
                        if (guard && guard->navigator.hasPendingTurn()
                            && guard->scheduler.revision() == job) {
                            QTimer::singleShot(0, guard, [guard, job, lease] {
                                if (!guard || guard->scheduler.lease() != lease
                                    || guard->scheduler.revision() != job)
                                    return;
                                const int direction = guard->navigator.takePendingTurn();
                                if (direction && guard->canTurn() && !guard->turn(direction)
                                    && guard->turnBoundary)
                                    guard->turnBoundary(direction);
                                if (guard && guard->scheduler.revision() == job)
                                    guard->openingPipeline.resumeIdleWork(0, job);
                            });
                        }
                        // Start refill after the GUI has painted this frame. Drawing and
                        // comparing future pages must not compete with the requested paint.
                        if (guard && !guard->navigator.hasPendingTurn() && !failed)
                            guard->openingPipeline.resumeIdleWork(delta, job);
                    });
        });
    });
}
} // namespace kobalt
