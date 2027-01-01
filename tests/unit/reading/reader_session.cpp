#include "reader_inputs.h"
#include "page_checksum.h"
#include "model/native_progress.h"
#include "reading/opening_job.h"
#include "reading/reader_session.h"
#include "reading/rendering_mode.h"
#include "sync/kosync.h"
#include "app/messages/opening_message.h"
#include "publication/native_resources.h"
#include "render/page_content.h"
#include "render/preview_paint.h"
#include "publication/local_resources.h"
#include "plain_archive.h"
#include "publication/resource_server.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include "publication/zip_resource.h"
#include "support/strings.h"
#include "engine/engine_worker.h"
#include "engine/blaze/adapter/engine_document.h"
#include "engine/blaze/adapter/column_view.h"
#include <lvdocview.h>
#include "check.h"
#include <QGuiApplication>
#include <QJsonDocument>
#include <QEventLoop>
#include <QFileInfo>
#include <QDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QFile>
#include <QUrl>
#include <functional>
#include <random>
#include <utility>

using namespace kobalt;

// Access the engine only on its worker during the adoption checks.
static Engine *openedEngine = nullptr;
static std::function<void()> adoptingDocument;

namespace kobalt {
struct ReaderLocationProbe
{
    static quint64 revision(const ReaderSession &reader) { return reader.scheduler.revision(); }

    static void offer(ReaderSession &reader, quint64 job) { reader.showFullDocument(job); }

    static bool pending(const ReaderSession &reader) { return reader.fullDocumentPending_; }

    static bool timed(const ReaderSession &reader) { return reader.layoutReadyMilliseconds_ >= 0; }

    // Deliver the single-shot timeout without waiting for wall time.
    static void expirePagination(ReaderSession &reader)
    {
        auto &timer = reader.openingPipeline.graceTimer_;
        require(timer.isActive(), "Expected an armed pagination timer");
        timer.stop();
        require(QMetaObject::invokeMethod(&timer, "timeout"), "Cannot deliver the deadline");
    }

    static void checkPaginationTiming()
    {
        using renderingMode::Pagination;
        ReaderSession reader(test::readerFonts(), test::readerPlaceholder());
        auto &pipeline = reader.openingPipeline;
        auto &timer = pipeline.graceTimer_;
        const auto expire = [&] { expirePagination(reader); };
        pipeline.appearanceChanged();
        require(reader.paginationDeferred() && timer.interval() == 15000,
                "Default must wait 15 seconds after a layout change");
        reader.setEditingAppearance(true);
        require(!timer.isActive(), "A preview must stop the grace timer");
        reader.setEditingAppearance(false);
        expire();
        require(!reader.paginationDeferred(), "Default must count without a turn at the deadline");
        pipeline.appearanceChanged();
        pipeline.pageTurned();
        require(!reader.paginationDeferred() && !timer.isActive(),
                "A single turn must release Default and cancel the timer");

        reader.setPaginationTiming(Pagination::BatteryEfficient);
        pipeline.appearanceChanged();
        require(timer.interval() == 60000, "Battery Efficient must wait a minute");
        for (int i = 0; i < 3; ++i)
            pipeline.pageTurned();
        require(reader.paginationDeferred(), "Three quick turns cannot skip the minute");
        expire();
        require(!reader.paginationDeferred(), "Three turns and a minute must start the count");
        pipeline.appearanceChanged();
        pipeline.pageTurned();
        pipeline.appearanceChanged();
        expire();
        pipeline.pageTurned();
        pipeline.pageTurned();
        require(reader.paginationDeferred() && !timer.isActive(),
                "A new edit resets the turn count and the expired timer must not poll");
        pipeline.pageTurned();
        require(!reader.paginationDeferred(),
                "The third turn after the deadline must start the count");
        reader.setPaginationTiming(Pagination::Quick);
        pipeline.appearanceChanged();
        require(!reader.paginationDeferred() && !timer.isActive(),
                "Quick must start without a timer or turn");
    }

    static void checkChapterProgress()
    {
        ReaderSession reader(test::readerFonts(), test::readerPlaceholder());
        auto &state = reader.frame.state;
        state["rough_page"] = 29;
        state["rough_pages"] = 50;
        state["book_fraction"] = 29.0 / 50;
        require(reader.progressPercent() == 58 && reader.mainPercent() == 58
                        && reader.statsPercent(true) == 58 && reader.statsPercent(false) == 58,
                "Chapter progress at page 29 of 50 must be 58 percent in every view");
        state["main_text_first"] = 11;
        state["main_text_last"] = 30;
        require(reader.statsPercent(false) == 95 && reader.statsPercent(true) == 58,
                "Main text and volume percentages must use their own page ranges");
        state.remove("main_text_first");
        state.remove("main_text_last");
        state["rough_pages"] = 0;
        state["book_fraction"] = 0.375;
        require(reader.progressPercent() == 37 && reader.statsPercent(true) == 37,
                "A chapter without a page estimate must use the available fraction");
    }

    static void refusePreparedDocument(Engine &engine)
    {
        auto &model = dynamic_cast<EngineDocument &>(engine);
        require(model.fullDocumentReady(), "The session must have a prepared document");
        auto *body = model.full_->engine_->getDocument()->nodeFromXPath(U"/body");
        require(body, "The prepared document must have a body");
        while (body->getChildCount())
            body->removeLastChild();
    }
};
} // namespace kobalt

// A single size edit opens at its final passage and pixels. A later edit or
// a reversal while the open is pending must still win.
static void coldFontPreview(ReaderSession &source, ReaderSession &reference, QSize viewport)
{
    const int original = source.fontSize();
    const int target = original < maximumFontPixels() ? original + 1 : original - 1;
    const auto sourceImage = source.image();
    const auto sourcePosition = source.state().value("position");
    const auto edit = [](ReaderSession &reader, int pixels) {
        reader.editAppearance(appearance::Patch({ { "font_pixels", pixels } }));
    };
    QEventLoop ready;
    reference.updated = [&] {
        if (!reference.busy())
            ready.quit();
    };
    edit(reference, target);
    ready.exec();
    require(reference.error().isEmpty(), "The reference preview must apply the size edit");
    const auto expectedImage = reference.image();
    const auto expectedPosition = reference.state().value("position");
    const auto expectedPage = reference.page();
    edit(reference, original);
    ready.exec();
    reference.updated = {};
    for (bool revert : { false, true }) {
        ReaderSession preview(test::readerFonts(), test::readerPlaceholder());
        preview.updated = [&] {
            if (!preview.busy())
                ready.quit();
        };
        preview.openPreview(
                source, viewport,
                [&](QString error) {
                    require(error.isEmpty(), qPrintable(error));
                    if (!preview.busy())
                        ready.quit();
                },
                [&](ReaderSession &draft) { edit(draft, target); });
        if (revert)
            edit(preview, original);
        ready.exec();
        require(preview.error().isEmpty()
                        && preview.image() == (revert ? reference.image() : expectedImage)
                        && preview.state().value("position") == expectedPosition
                        && preview.page() == (revert ? reference.page() : expectedPage)
                        && preview.state().value("font_pixels").toInt()
                                == (revert ? original : target),
                "The cold font preview lost the latest size, passage, or page pixels");
        require(revert || preview.layoutStarts() == 0,
                "Opening at the requested size queued a second layout");
    }
    for (bool invalid : { false, true }) {
        ReaderSession preview(test::readerFonts(), test::readerPlaceholder());
        const int spacing = source.spacing() == maximumLineSpacing ? source.spacing() - 1
                                                                   : source.spacing() + 1;
        preview.updated = [&] {
            if (!preview.busy())
                ready.quit();
        };
        preview.openPreview(
                source, viewport,
                [&](QString error) {
                    require(error.isEmpty(), qPrintable(error));
                    if (!preview.busy())
                        ready.quit();
                },
                [&](ReaderSession &draft) {
                    edit(draft, invalid ? maximumFontPixels() + 1 : target);
                    if (!invalid)
                        draft.editAppearance(appearance::Patch({ { "line_spacing", spacing } }));
                });
        ready.exec();
        require(preview.layoutStarts() == 1, "A combined or invalid edit must use normal reflow");
        if (invalid)
            require(!preview.error().isEmpty()
                            && preview.state().value("font_pixels").toInt() == original,
                    "Opening a preview must not clamp an invalid font-size edit");
        else
            require(preview.error().isEmpty() && preview.fontSize() == target
                            && preview.spacing() == spacing,
                    "A combined opening edit must retain its other typography settings");
    }
    const auto originalFace = source.fontFace();
    const QString targetFace = originalFace == "Noto Serif" ? "IBM Plex Sans" : "Noto Serif";
    require(source.fontFaces().contains(targetFace), "A registered preview font is required");
    const auto faceEdit = [&](const QString &face) {
        return appearance::Patch({ { "font_face", face } });
    };
    reference.updated = [&] {
        if (!reference.busy())
            ready.quit();
    };
    reference.editAppearance(faceEdit(targetFace));
    ready.exec();
    const auto faceImage = reference.image();
    const auto facePosition = reference.state().value("position");
    reference.editAppearance(faceEdit(originalFace));
    ready.exec();
    reference.updated = {};
    for (bool alsoResize : { false, true }) {
        ReaderSession preview(test::readerFonts(), test::readerPlaceholder());
        preview.updated = [&] {
            if (!preview.busy())
                ready.quit();
        };
        preview.openPreview(
                source, viewport,
                [&](QString error) {
                    require(error.isEmpty(), qPrintable(error));
                    if (!preview.busy())
                        ready.quit();
                },
                [&](ReaderSession &draft) {
                    draft.editAppearance(faceEdit(targetFace));
                    if (alsoResize)
                        edit(draft, target);
                });
        ready.exec();
        require(preview.error().isEmpty() && preview.fontFace() == targetFace
                        && preview.fontSize() == (alsoResize ? target : original),
                "The cold preview lost the selected font or size");
        if (alsoResize)
            require(preview.layoutStarts() == 1, "A family and size change must use normal reflow");
        else
            require(preview.layoutStarts() == 0 && preview.image() == faceImage
                            && preview.state().value("position") == facePosition,
                    "Opening with the selected family must preserve pixels and passage");
    }
    for (const auto &face : QStringList{ QString(), QStringLiteral("Unavailable test family") }) {
        ReaderSession preview(test::readerFonts(), test::readerPlaceholder());
        preview.updated = [&] {
            if (!preview.busy())
                ready.quit();
        };
        preview.openPreview(
                source, viewport,
                [&](QString error) {
                    require(error.isEmpty(), qPrintable(error));
                    if (!preview.busy())
                        ready.quit();
                },
                [&](ReaderSession &draft) { draft.editAppearance(faceEdit(face)); });
        ready.exec();
        if (face.isEmpty())
            require(preview.error().isEmpty() && preview.fontFace().isEmpty()
                            && preview.layoutStarts() == (originalFace.isEmpty() ? 0 : 1),
                    "Publisher fonts must use the ordinary preview");
        else
            require(!preview.error().isEmpty() && preview.layoutStarts() == 1
                            && preview.state().value("font_face").toString() == originalFace,
                    "Opening a preview must not substitute an unavailable family");
    }
    require(source.image() == sourceImage && source.state().value("position") == sourcePosition
                    && source.fontSize() == original,
            "The isolated size preview changed its source");
}

// Compare the chapter frames with a separate session that always lays out the whole book.
static void hybridFontEdits(const QString &path, quint16 port)
{
    QEventLoop frame;
    ReaderSession whole(test::readerFonts(), test::readerPlaceholder());
    ReaderSession hybrid(test::readerFonts(), test::readerPlaceholder());
    ReaderSession *waiting = nullptr;
    const auto rendered = [&](ReaderSession &reader) {
        waiting = &reader;
        if (reader.busy())
            frame.exec();
        waiting = nullptr;
        require(reader.error().isEmpty(), "The requested frame must finish");
    };
    const auto open = [&](ReaderSession &reader, bool chapters) {
        renderingMode::setOverride(chapters ? 2 : 0);
        auto lease = std::make_shared<SourceLease>();
        PositionCodec codec{ [](const Engine &, const QString &anchor, QString *) {
                                return anchor;
                            },
                             [](const Engine &engine, QString *) { return engine.position(); },
                             [](const QString &anchor) { return anchor; } };
        if (chapters)
            codec.encode = [](const Engine &engine, QString *) {
                openedEngine = const_cast<Engine *>(&engine);
                return engine.position();
            };
        reader.open({ path,
                      path,
                      QSize(758, 900),
                      qt::object({ { "column_spacing_percent", 150 } }),
                      {},
                      lease,
                      nativeResourceFactory(path, port, lease),
                      codec },
                    [&](OpeningResult result) {
                        require(result.ready(), qPrintable(openingMessage(result)));
                        frame.quit();
                    });
        frame.exec();
        require(reader.state().contains("book_fraction") == chapters,
                "Reference and Hybrid sessions must open in their selected modes");
        reader.updated = [&reader, &frame, &waiting] {
            if (waiting == &reader && !reader.busy())
                frame.quit();
        };
    };
    open(whole, false);
    open(hybrid, true);
    const auto turn = [&](ReaderSession &reader) {
        require(reader.turn(1), "The fixture must have a next page");
        rendered(reader);
    };
    const auto page = [](ReaderSession &reader) {
        QEventLoop summary;
        QPair<QString, QString> result;
        reader.pageSummary(reader.page(), [&](const kobalt::PageSummary &pageInfo) {
            result = { pageInfo.start, pageInfo.excerpt };
            summary.quit();
        });
        summary.exec();
        require(!result.first.isEmpty() && !result.second.isEmpty(),
                "The page must have a source anchor and visible text");
        return result;
    };
    const auto compare = [&] {
        require(page(hybrid) == page(whole) && hybrid.image() == whole.image(),
                "Hybrid must display the same source passage and pixels as the whole book");
    };
    for (auto *reader : { &whole, &hybrid }) {
        require(reader->goToChapter(1), "Cannot start the reflows in a later chapter");
        rendered(*reader);
        turn(*reader);
    }
    compare();
    // Keep a highlight anchored to a unique heading while its layout changes.
    const auto heading = [&] {
        QEventLoop done;
        QVector<SearchHit> hits;
        bool complete = false;
        hybrid.search("Chapter 2", [&](SearchBatch batch) {
            hits += batch.hits;
            complete = batch.done;
            if (complete)
                done.quit();
        });
        if (!complete)
            done.exec();
        require(hits.size() == 1 && !hits.first().start.isEmpty() && !hits.first().end.isEmpty(),
                "The second chapter must have one searchable heading");
        return qMakePair(hits.first().start, hits.first().end);
    };
    const auto range = heading();
    ReaderMarkupRequest highlight;
    highlight.saved.append({ range.first, range.second, "blue" });
    const auto generation = hybrid.setMarkup(highlight);
    const int base = hybrid.fontSize();
    for (const int pixels : { base + 2, base + 4, base + 2 }) {
        QEventLoop parked;
        qt::invoke(
                engineWorker(),
                [&] {
                    int checks = 0;
                    require(openedEngine && !openedEngine->fullDocumentReady()
                                    && openedEngine->prepareFullDocument([&] {
                                           return ++checks <= 5;
                                       }) == Engine::FullDocument::Stopped
                                    && openedEngine->fullDocumentStarted(),
                            "Each edit must interrupt a parked whole-book build for the displayed size");
                    qt::invoke(qApp, [&] { parked.quit(); }, Qt::QueuedConnection);
                },
                Qt::QueuedConnection);
        parked.exec();
        const auto anchor = hybrid.state().value("position");
        const appearance::Patch change(qt::object({ { "font_pixels", pixels } }));
        hybrid.editAppearance(change);
        require(hybrid.busy() && !hybrid.turn(1),
                "A turn during a font edit must wait for the new frame");
        rendered(hybrid);
        whole.requestAppearance(whole.requestedAppearance().edited(change), {}, 0);
        rendered(whole);
        require(hybrid.state().contains("book_fraction") && hybrid.fontSize() == pixels
                        && whole.fontSize() == pixels && hybrid.error().isEmpty()
                        && hybrid.state().value("position") == anchor,
                "A font edit must preserve the source position in chapter mode");
        compare();
        turn(whole);
        turn(hybrid);
        compare();
    }
    require(heading() == range, "Font edits changed the chapter search anchors");
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(0);
    for (int i = 0; i < 2; ++i) {
        turn(whole);
        turn(hybrid);
        compare();
    }
    QEventLoop ready;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &ready, [&] {
        if (ReaderLocationProbe::pending(hybrid) || hybrid.wholeBookMemoryLimited())
            ready.quit();
    });
    poll.start(10);
    if (!ReaderLocationProbe::pending(hybrid))
        ready.exec();
    require(hybrid.state().contains("book_fraction"), "The chapter must stay visible until a turn");
    turn(whole);
    QStringList positions;
    for (const auto &chapter : whole.chapters())
        positions.append(chapter.position);
    const auto labels = [&](ReaderSession &reader) {
        QEventLoop lookup;
        QVector<int> result;
        reader.bookmarkPages(positions, [&](QVector<int> pages) {
            result = std::move(pages);
            lookup.quit();
        });
        lookup.exec();
        return result;
    };
    const auto exact = labels(whole), estimated = labels(hybrid);
    require(exact.size() == positions.size() && estimated.size() == exact.size(),
            "Cannot compare saved-word page numbers before the handoff");
    // A ready whole book gives chapter mode its exact pages, so the labels
    // already agree. A lookup during the handoff must still get the exact one.
    int word = 0;
    while (word < positions.size() && exact[word] < 0)
        ++word;
    require(word < positions.size(), "The fixture needs a saved position with a page");
    require(estimated == exact, "Chapter mode did not take the pages of the ready whole book");
    // The worker receives this lookup before the adopting turn. Its reply
    // cannot reach the UI until the turn has been requested.
    bool wordLookupFinished = false;
    QEventLoop lookup;
    hybrid.bookmarkPages({ positions[word] }, [&](QVector<int> pages) {
        require(pages == QVector<int>{ exact[word] },
                "My Words received a missing or stale page label during the handoff");
        wordLookupFinished = true;
        lookup.quit();
    });
    turn(hybrid);
    require(!hybrid.state().contains("book_fraction") && hybrid.page() == whole.page()
                    && hybrid.pages() == whole.pages(),
            "The final turn must adopt the whole book at the current font size");
    compare();
    if (!wordLookupFinished)
        lookup.exec();
    require(heading() == range, "Whole-book adoption changed the chapter search anchors");
    require(hybrid.goTo(range.first), "Cannot return to the highlighted heading after adoption");
    rendered(hybrid);
    const auto &markup = hybrid.markup();
    require(markup.generation == generation && markup.request == highlight
                    && markup.imageKey == hybrid.image().cacheKey() && markup.saved.size() == 1
                    && !markup.saved.first().rectangles.isEmpty(),
            "The adopted layout lost the saved highlight at the search result");

    // A style edit requested during a mode switch starts its own layout clock.
    const auto starts = hybrid.layoutStarts();
    bool edited = false;
    hybrid.renderProgressChanged = [&] {
        if (edited)
            return;
        edited = true;
        require(hybrid.layoutStarts() == starts, "Switching modes retimed the existing layout");
        require(hybrid.style(hybrid.fontSize() + 1, hybrid.spacing()),
                "Cannot edit during a mode switch");
    };
    hybrid.requestAppearance(hybrid.requestedAppearance(), {}, 1);
    hybrid.renderProgressChanged = {};
    require(edited && hybrid.layoutStarts() == starts + 1,
            "The nested edit did not start a layout");
    rendered(hybrid);

    // Let a whole-book build fail, then change the font without turning a page.
    setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 100 * 1024, 300 * 1024 }; });
    hybrid.setPaginationTiming(renderingMode::Pagination::Quick);
    hybrid.editAppearance(appearance::Patch({ { "font_pixels", hybrid.fontSize() + 2 } }));
    rendered(hybrid);
    if (!hybrid.wholeBookMemoryLimited())
        ready.exec();
    setMemorySampleProvider({});
    require(hybrid.wholeBookMemoryLimited(), "Low memory did not stop the whole-book build");
    hybrid.setPaginationTiming(renderingMode::Pagination::Default);
    hybrid.editAppearance(appearance::Patch({ { "font_pixels", hybrid.fontSize() + 2 } }));
    rendered(hybrid);
    require(!hybrid.wholeBookMemoryLimited() && hybrid.paginationPending(),
            "The previous layout's refusal must not disable the new count");
    ReaderLocationProbe::expirePagination(hybrid);
    if (!ReaderLocationProbe::pending(hybrid))
        ready.exec();
    require(hybrid.state().value("whole_book_ready").toBool(),
            "Hybrid did not retry the new layout at the deadline");
    renderingMode::setBuildQuietMilliseconds(quiet);
    renderingMode::setOverride(-1);
}

// Trevelyan's cover is one column. The whole book pairs it with the title,
// the chapter shows it alone.
static void mixedSpreadHandoff(const QDir &fixtures)
{
    const QString path =
            QStringLiteral(KOBALT_TEST_FIXTURES) + "/trevelyans-type-tester.kepub.epub";
    const QSize landscape(1072, 758), portrait(758, 1072);
    // This handoff needs separate windows for the cover and title.
    const QJsonObject settings{ { "normalize_body_font_size", false },
                                { "two_columns_landscape", true },
                                { "font_pixels", 28 } };
    QEventLoop frame;
    openedEngine = nullptr;
    const auto open = [&](ReaderSession &reader, bool hybrid, const QString &book) {
        renderingMode::setOverride(hybrid ? 2 : 0);
        auto lease = std::make_shared<SourceLease>();
        PositionCodec positions{ [](const Engine &, const QString &anchor, QString *) {
                                    return anchor;
                                },
                                 [](const Engine &engine, QString *) { return engine.position(); },
                                 [](const QString &anchor) { return anchor; } };
        if (hybrid)
            positions.encode = [](const Engine &engine, QString *) {
                openedEngine = const_cast<Engine *>(&engine);
                return engine.position();
            };
        OpenRequest request{
            book, book, landscape, {}, {}, lease, localResourceFactory(book, lease), positions
        };
        request.appearanceDefaults = settings;
        reader.open(std::move(request), [&](OpeningResult result) {
            require(result.ready(), qPrintable(openingMessage(result)));
            frame.quit();
        });
        frame.exec();
    };
    // Background counts also call updated. They must not end the wait for
    // an open, a prepared document, a preview or a different reader's turn.
    const auto rendered = [](ReaderSession &reader) {
        QEventLoop ready;
        reader.updated = [&] { ready.quit(); };
        while (reader.busy())
            ready.exec();
        reader.updated = {};
    };
    const auto prepare = [&](ReaderSession &hybrid) {
        qt::invoke(
                engineWorker(),
                [&] {
                    require(openedEngine
                                    && openedEngine->prepareFullDocument({})
                                            == Engine::FullDocument::Ready,
                            "Cannot prepare the complete two-column book");
                    qt::invoke(qApp, [&] { frame.quit(); }, Qt::QueuedConnection);
                },
                Qt::QueuedConnection);
        frame.exec();
        ReaderLocationProbe::offer(hybrid, ReaderLocationProbe::revision(hybrid));
    };
    ReaderSession whole(test::readerFonts(), test::readerPlaceholder());
    open(whole, false, path);
    const auto coverAndTitle = whole.image();
    const QString coverPosition = whole.state().value("position").toString();
    for (int direction : { 1, -1 }) {
        ReaderSession hybrid(test::readerFonts(), test::readerPlaceholder());
        open(hybrid, true, path);
        if (direction < 0) {
            require(hybrid.turn(1), "Cannot open the title before a reverse handoff");
            rendered(hybrid);
        }
        prepare(hybrid);
        const QSize bounds(536, 379);
        QImage thumbnail;
        bool bookmarked = false;
        hybrid.previewAdjacentPage(direction, bounds, { coverPosition },
                                   [&](QImage image, bool marked) {
                                       thumbnail = std::move(image);
                                       bookmarked = marked;
                                       frame.quit();
                                   });
        frame.exec();
        // The chapter shows the cover alone, the whole book shows it with the
        // title. Switching on this turn would show the cover or the title a
        // second time, so the turn stays in the chapter. Navigate shows the
        // page of that turn.
        const auto shown = hybrid.image();
        const auto layout = hybrid.layoutRevision();
        const auto trace = [&](const char *action) {
            if (!qEnvironmentVariableIsSet("KOBALT_PARITY_TRACE"))
                return;
            const QJsonObject entry{ { "action", QString::fromLatin1(action) },
                                     { "direction", direction },
                                     { "revisionChanged", hybrid.layoutRevision() != layout },
                                     { "chapter", hybrid.state().contains("book_fraction") },
                                     { "position", hybrid.state().value("position") },
                                     { "pixels", test::pageChecksum(hybrid.image()) },
                                     { "page", hybrid.bookPage() },
                                     { "pages", hybrid.bookPages() },
                                     { "estimated", hybrid.bookPagesEstimated() } };
            const auto json = QJsonDocument(entry).toJson(QJsonDocument::Compact);
            std::printf("handoff %s\n", json.constData());
        };
        trace("prepared");
        require(hybrid.turn(direction), "Cannot turn across the prepared two-column handoff");
        rendered(hybrid);
        trace("turned");
        require(hybrid.state().contains("book_fraction") && hybrid.image() != shown
                        && hybrid.turnDirection() == direction,
                "A turn with shifted column pairs must stay in the chapter");
        // The chapter layout stays, so bookmark and page lookups stay valid.
        require(hybrid.layoutRevision() == layout,
                "A refused switch to the whole book discarded the chapter's lookups");
        require(bookmarked == (direction < 0), "Navigate showed the wrong bookmark at the handoff");
        require(thumbnail == render::scalePagePreview(hybrid.image(), bounds),
                "Navigate showed another page than the turn at the handoff");
        if (direction < 0) {
            const auto cover = hybrid.image();
            ReaderLocationProbe::offer(hybrid, ReaderLocationProbe::revision(hybrid));
            require(hybrid.go(hybrid.page()), "Cannot select the chapter's cover by page number");
            rendered(hybrid);
            require(hybrid.state().contains("book_fraction") && hybrid.image() == cover
                            && hybrid.layoutRevision() == layout,
                    "A numbered jump to a one-column cover must keep the title off screen");
        }
        // A passage jump can adopt the cover and title together. A lookup that
        // ran before it answers for the chapter still shown. A lookup queued
        // behind it can carry chapter page numbers into the whole book, so it
        // is dropped and its caller asks again.
        BookmarkLocations before, during;
        int answered = 0;
        QEventLoop lookups;
        QTimer::singleShot(10000, &lookups, &QEventLoop::quit);
        const auto answer = [&](BookmarkLocations *into) {
            return [&, into](BookmarkLocations locations) {
                *into = std::move(locations);
                if (++answered == 2)
                    lookups.quit();
            };
        };
        hybrid.bookmarkLocations({ coverPosition }, answer(&before));
        ReaderLocationProbe::offer(hybrid, ReaderLocationProbe::revision(hybrid));
        require(hybrid.goTo(coverPosition), "Cannot jump to the cover");
        hybrid.bookmarkLocations({ coverPosition }, answer(&during));
        rendered(hybrid);
        if (answered < 2)
            lookups.exec();
        require(answered == 2, "A bookmark lookup across the adopting jump did not answer");
        require(before.pages.size() == 1,
                "A lookup that ran before the adopting jump lost its chapter answer");
        require(during.pages.isEmpty(), "A lookup queued behind the adopting jump was not dropped");
        require(!hybrid.state().contains("book_fraction") && hybrid.image() == coverAndTitle
                        && hybrid.chapterTitle() == whole.chapterTitle(),
                "A jump must adopt the whole book with the cover and title together");
        require(hybrid.layoutRevision() != layout,
                "Adopting the whole book kept lookups of the chapter layout");
        trace("adopted");
        require(hybrid.turn(1) && whole.turn(1), "Cannot turn beyond the mixed cover spread");
        rendered(hybrid);
        rendered(whole);
        require(hybrid.image() == whole.image(), "The turn after the handoff lost its next spread");
        // The rendering mode is global: each session resizes in its own.
        hybrid.resize(portrait);
        renderingMode::setOverride(0);
        whole.resize(portrait);
        renderingMode::setOverride(2);
        rendered(hybrid);
        rendered(whole);
        require(hybrid.image() == whole.image(),
                "Rotating after adoption lost the visible passage");
        trace("portrait");
        require(hybrid.state().contains("book_fraction"),
                "Rotating after adoption must go back to the chapter, not lay out the whole book");
        const auto portraitStart = hybrid.pageStart();
        hybrid.resize(landscape);
        rendered(hybrid);
        require(hybrid.state().value("columns").toInt() == 2,
                "Returning to landscape did not restore the chapter spread");
        hybrid.resize(portrait);
        rendered(hybrid);
        require(hybrid.pageStart() == portraitStart && hybrid.image() == whole.image(),
                "A rotation round trip after adoption moved the portrait passage");
        if (direction > 0) {
            renderingMode::setOverride(0);
            whole.resize(landscape);
            rendered(whole);
            require(whole.go(0), "Cannot restore the reference cover");
            rendered(whole);
        }
    }
    for (const auto &jump : { qMakePair(3, 2), qMakePair(4, 2), qMakePair(4, 3) }) {
        const int before = jump.first, page = jump.second;
        const auto book = fixtures.filePath(QString("column-pairs-%1.epub").arg(before));
        ReaderSession hybrid(test::readerFonts(), test::readerPlaceholder());
        open(hybrid, true, book);
        require(hybrid.goTo("/body/DocFragment[2]/body/p[1]/text().0"),
                "Cannot open the second chapter of the column-pairs book");
        rendered(hybrid);
        require(hybrid.go(page), "Cannot select the requested spread of the chapter");
        rendered(hybrid);
        const QImage requested = hybrid.image();
        const auto position = hybrid.state().value("position");
        if (page == 3) {
            ReaderSession reference(test::readerFonts(), test::readerPlaceholder());
            open(reference, false, book);
            require(reference.goTo(position.toString()),
                    "Cannot locate the spread in the whole book");
            rendered(reference);
            const QRect first(0, 0, landscape.width() / 2, landscape.height());
            require(reference.image().copy(first) == requested.copy(first)
                            && reference.image() != requested,
                    "The whole-book stylesheet must change only the second column of this spread");
            renderingMode::setOverride(2);
        }
        require(hybrid.go(0), "Cannot return to the start of the chapter");
        rendered(hybrid);
        prepare(hybrid);
        require(hybrid.go(page), "Cannot jump to the requested spread during handoff");
        rendered(hybrid);
        require(hybrid.image() == requested, "A numbered jump changed the requested column pair");
        require(hybrid.state().value("position") == position,
                "A numbered jump changed the saved passage");
        require(hybrid.state().contains("book_fraction") == (before % 2 != 0 || page == 3),
                "A numbered jump must adopt the whole book when its column pairs match");
    }
    renderingMode::setOverride(-1);
}

static void replaceSearchInCallback(ReaderSession &session)
{
    QEventLoop loop;
    bool replaced = false;
    int batches = 0, hits = 0;
    session.search("e", [&](SearchBatch first) {
        require(!replaced, "A replaced search delivered another batch");
        require(first.reset && !first.done, "Expected an unfinished first search batch");
        replaced = true;
        session.search("reader", [&, seen = 0](SearchBatch next) mutable {
            require(next.reset == (batches == 0), "Replacement search reset the wrong batch");
            ++batches;
            require(++seen == batches, "Search lost callback state between batches");
            hits += next.hits.size();
            if (next.done)
                loop.quit();
        });
    });
    loop.exec();
    require(batches > 1 && hits > 1, "Replacement search did not continue after its first batch");
}

// A link lookup that started ends in one call: the details, or a notice
// that the page changed before they arrived. The reader waits for one of
// the two after a tap on a link.
static void linkLookupEnds(const QString &path)
{
    QEventLoop loop;
    ReaderSession session(test::readerFonts(), test::readerPlaceholder());
    auto lease = std::make_shared<SourceLease>();
    session.open({ path, path, QSize(758, 900), {}, {}, lease, localResourceFactory(path, lease) },
                 [&](OpeningResult result) {
                     require(result.ready(), qPrintable(openingMessage(result)));
                     loop.quit();
                 });
    loop.exec();
    int finished = 0, dropped = 0;
    const auto lookup = [&] {
        return session.linkDetails(
                "/no/such/link",
                [&](LinkDetails) {
                    ++finished;
                    loop.quit();
                },
                {}, {}, [&] { ++dropped; });
    };
    require(lookup(), "A link lookup did not start on an idle page");
    loop.exec();
    require(finished == 1 && dropped == 0, "A link lookup on an unchanged page lost its answer");
    session.updated = [&] {
        if (!session.busy())
            loop.quit();
    };
    require(lookup() && session.turn(1), "Cannot turn the page during a link lookup");
    require(!lookup(), "A link lookup started while the page was turning");
    loop.exec();
    require(finished == 1 && dropped == 1,
            "A link lookup that a page turn overtook ended without a notice");
}

// An appearance page request that a newer preview or a page turn replaces
// reports that it was dropped, so the reader can ask again.
static void appearancePageEnds(const QString &path)
{
    QEventLoop loop;
    ReaderSession session(test::readerFonts(), test::readerPlaceholder());
    auto lease = std::make_shared<SourceLease>();
    session.open({ path, path, QSize(758, 900), {}, {}, lease, localResourceFactory(path, lease) },
                 [&](OpeningResult result) {
                     require(result.ready(), qPrintable(openingMessage(result)));
                     loop.quit();
                 });
    loop.exec();
    int finished = 0, dropped = 0;
    const auto request = [&] {
        return session.appearancePage(
                ReaderSession::PreviewPage::Text, 0, 0,
                [&](ReaderSession::AppearanceImage image) {
                    require(!image.image.isNull(), "An appearance page was empty");
                    ++finished;
                },
                [&] { ++dropped; });
    };
    // Delivers what the worker and the main thread queued before this call.
    const auto settle = [&] {
        QSemaphore done;
        qt::invoke(engineWorker(), [&done] { done.release(); }, Qt::QueuedConnection);
        while (!done.tryAcquire())
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QCoreApplication::processEvents();
    };
    require(request(), "An appearance page did not start on an idle page");
    settle();
    require(finished == 1 && dropped == 0,
            "An appearance page on an unchanged page lost its answer");
    require(request(), "A second appearance page did not start");
    session.cancelPagePreview();
    settle();
    require(finished == 1 && dropped == 1,
            "An appearance page that a newer preview replaced ended without a notice");
    session.updated = [&] {
        if (!session.busy())
            loop.quit();
    };
    require(request() && session.turn(1), "Cannot turn the page during an appearance page");
    loop.exec();
    settle();
    require(finished == 1 && dropped == 2,
            "An appearance page that a page turn overtook ended without a notice");
    require(session.turn(1) && session.busy(), "Cannot turn the page a second time");
    require(!request(), "An appearance page started while the page was turning");
    loop.exec();
    session.updated = {};
    settle();
    require(finished == 1 && dropped == 2, "A refused appearance page reported a drop");

    // Requests in the same GUI turn supersede even a result already queued for delivery.
    const QSize bounds(180, 240);
    int pages = 0, adjacent = 0;
    const auto page = [&](QImage) { ++pages; };
    const auto neighbour = [&](QImage image, bool) {
        require(!image.isNull(), "An adjacent preview was empty");
        ++adjacent;
    };
    session.previewPage(session.page(), bounds, page);
    session.previewAdjacentPage(-1, bounds, {}, neighbour);
    settle();
    require(pages == 0 && adjacent == 1, "An adjacent preview did not replace the page preview");

    session.previewAdjacentPage(-1, bounds, {}, neighbour);
    ReaderMarkupRequest markup;
    markup.draftStart = markup.draftEnd = session.pageStart();
    const auto generation = session.markupGeneration();
    require(session.setMarkup(markup) != generation, "The preview markup did not change");
    settle();
    require(adjacent == 1, "An adjacent preview returned after its markup changed");
    session.setMarkup({});

    // Even an invalid replacement cancels the previous preview before validation.
    require(request(), "An appearance page did not start after the turn");
    session.previewPage(-1, bounds, page);
    settle();
    require(pages == 0 && finished == 1 && dropped == 3,
            "An invalid page preview failed to supersede the appearance preview");

    // A neighbour without a picture still answers, so Navigate can ask for the next page.
    session.updated = [&] {
        if (!session.busy())
            loop.quit();
    };
    require(session.go(0), "Cannot return to the first page");
    loop.exec();
    session.updated = {};
    int empty = 0;
    session.previewAdjacentPage(-1, bounds, {}, [&](QImage image, bool) {
        require(image.isNull(), "The first page had a page before it");
        ++empty;
    });
    settle();
    require(empty == 1, "A neighbour without a picture gave no answer");
}

// A cover-only chapter needs its neighbour before the first turn. Preparing
// it must not change the displayed page or start whole-book pagination.
static void prepareCoverTurn(bool separateCover)
{
    const auto path = QStringLiteral(KOBALT_TEST_FIXTURES) + "/trevelyans-type-tester.kepub.epub";
    renderingMode::setOverride(2);
    ReaderSession reader(test::readerFonts(), test::readerPlaceholder());
    auto lease = std::make_shared<SourceLease>();
    OpenRequest request{
        path, path, QSize(758, 1072), {}, {}, lease, localResourceFactory(path, lease)
    };
    if (separateCover)
        request.saved["normalize_body_font_size"] = false;
    request.waitForFirstPaint = true;
    QEventLoop loop;
    reader.open(std::move(request), [&](OpeningResult result) {
        require(result.ready(), qPrintable(openingMessage(result)));
        loop.quit();
    });
    loop.exec();
    const auto cover = reader.image();
    const auto position = reader.state().value("position");
    require(!cover.isNull() && !position.toString().isEmpty()
                    && (separateCover ? reader.pages() == 1 : reader.pages() > 1),
            "Expected the cover alone or grouped with the title");
    const int expectedLoads = separateCover ? 1 : 0;
    std::atomic_int loads{ 0 };
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == "operation-start" && event.value("operation") == "chapter-load")
            ++loads;
    });
    reader.prepareFirstTurn();
    ReaderSession::drain([&] { loop.quit(); });
    loop.exec();
    require(loads == expectedLoads && reader.image() == cover
                    && reader.state().value("position") == position
                    && !reader.state().contains("main_text_hints"),
            "Keep the cover and prepare the next chapter only when it is outside the window");
    reader.updated = [&] {
        if (!reader.busy())
            loop.quit();
    };
    require(reader.turn(1), "Cannot leave the prepared cover");
    loop.exec();
    reader.updated = {};
    setDiagnosticObserver({});
    require(loads == expectedLoads && reader.image() != cover
                    && reader.state().value("position") != position,
            "First turn did not reuse the prepared chapter");
    reader.cancelSource();
    ReaderSession::drain([&] { loop.quit(); });
    loop.exec();
    renderingMode::setOverride(-1);
}

static std::pair<QImage, QJsonValue> firstPaint(const QString &path, ReaderSession &hybrid,
                                                QEventLoop &loop, bool importPosition)
{
    auto lease = std::make_shared<SourceLease>();
    OpenRequest firstOpen{
        path, path, QSize(758, 900), {}, {}, lease, localResourceFactory(path, lease)
    };
    firstOpen.waitForFirstPaint = true;
    hybrid.open(std::move(firstOpen), [&](OpeningResult result) {
        require(result.ready(), qPrintable(openingMessage(result)));
        loop.quit();
    });
    loop.exec();
    hybrid.updated = [&] {
        if (!hybrid.busy())
            loop.quit();
    };
    const auto openingPage = hybrid.image();
    const auto openingAnchor = hybrid.state().value("position");
    require(hybrid.turn(1), "Cannot leave the opening page");
    loop.exec();
    const auto before = hybrid.image();
    const auto anchor = hybrid.state().value("position");
    require(hybrid.state().contains("book_fraction") && !hybrid.state().contains("main_text_hints"),
            "A turn before first paint waited for the main text scan");
    bool syncImported = false;
    if (importPosition)
        require(hybrid.goToSyncedPosition(anchor.toString(),
                                          [&](QString error) {
                                              require(error.isEmpty(),
                                                      "Cannot import the current passage");
                                              syncImported = true;
                                          }),
                "Cannot submit a synced position before first paint");
    hybrid.readerPresented();
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start(10000);
    while (timeout.isActive() && !hybrid.state().contains("main_text_hints"))
        loop.exec();
    timeout.stop();
    require(syncImported == importPosition, "The synced position did not finish loading");
    require(!hybrid.state().value("main_text_hints").toObject().isEmpty()
                    && hybrid.state().value("position") == anchor && hybrid.image() == before,
            "The idle scan did not publish its result on the same page");
    return { openingPage, openingAnchor };
}

static void chapterNavigation(const QString &path)
{
    const auto previous = qgetenv("KOBALT_CHAPTER_PAGES");
    qputenv("KOBALT_CHAPTER_PAGES", "1");
    renderingMode::setOverride(1);
    QEventLoop loop;
    {
        ReaderSession importing(test::readerFonts(), test::readerPlaceholder());
        firstPaint(path, importing, loop, true);
        importing.cancelSource();
        ReaderSession::drain([&] { loop.quit(); });
        loop.exec();
    }
    ReaderSession hybrid(test::readerFonts(), test::readerPlaceholder());
    const auto opening = firstPaint(path, hybrid, loop, false);
    const auto &openingPage = opening.first;
    const auto &openingAnchor = opening.second;
    const auto before = hybrid.image();
    const auto anchor = hybrid.state().value("position");
    const auto chapter = hybrid.chapterTitle();
    const QString missing = QStringLiteral("/body/DocFragment[3]/body/MissingParagraph/text().0");
    QString error;
    require(hybrid.goToSyncedPosition(missing,
                                      [&](QString result) {
                                          error = result;
                                          loop.quit();
                                      }),
            "Cannot submit a saved passage in another chapter");
    loop.exec();
    require(!error.isEmpty() && hybrid.state().value("position") == anchor
                    && hybrid.image() == before && hybrid.chapterTitle() == chapter,
            "An unavailable synced passage in another chapter must leave the reading page in place");
    require(hybrid.goToChapter(2), "Cannot jump into the chapter from the refused import");
    loop.exec();
    require(hybrid.error().isEmpty() && hybrid.chapterTitle() != chapter,
            "A refused import must leave a valid jump to the same chapter usable");
    auto finishedState = hybrid.state();
    finishedState["fingerprint"] = QString::fromLatin1(hybrid.sourceHash());
    finishedState["finished_position"] = finishedState.value("position");
    auto retained = hybrid.retained();
    require(bool(retained), "Cannot retain the finished chapter");
    ReaderSession cold(test::readerFonts(), test::readerPlaceholder());
    for (auto *reader : { &cold, retained.get() }) {
        auto access = std::make_shared<SourceLease>();
        OpenRequest request{ path,
                             path,
                             QSize(758, 900),
                             finishedState,
                             {},
                             access,
                             localResourceFactory(path, access) };
        request.needPackagePath = true;
        reader->open(std::move(request), [&](OpeningResult result) {
            require(result.ready(), qPrintable(openingMessage(result)));
            require(result.packagePath == QStringLiteral("book.opf"),
                    "Both cold and retained openings supply the requested package path");
            loop.quit();
        });
        loop.exec();
        require(reader->savedStateMatched() && reader->state().contains("book_fraction"),
                "The finished state must match this chapter-mode book");
        require(reader->state().value("position") == openingAnchor
                        && reader->image() == openingPage,
                "Reopening a finished book must show the first page of the book");
    }
    auto *resumed = retained.get();
    resumed->updated = [&] {
        if (!resumed->busy())
            loop.quit();
    };
    require(resumed->goToChapter(2), "Cannot leave the opening chapter before native fallback");
    loop.exec();
    auto appearance = resumed->state();
    appearance.remove("position");
    appearance["fingerprint"] = QString::fromLatin1(resumed->sourceHash());
    auto fallback = resumed->retained();
    auto access = std::make_shared<SourceLease>();
    OpenRequest request{
        path, path, QSize(758, 900), appearance, {}, access, localResourceFactory(path, access)
    };
    request.positions = { [](const Engine &, const QString &position, QString *) {
                             return position;
                         },
                          [](const Engine &model, QString *) { return model.position(); },
                          [](const QString &) { return QString(); } };
    request.platformLocation = QStringLiteral("/unknown-chapter");
    require(bool(fallback), "Cannot retain the book before native fallback");
    bool reused = false;
    fallback->open(
            std::move(request),
            [&](OpeningResult result) {
                require(result.ready(), qPrintable(openingMessage(result)));
                loop.quit();
            },
            {}, {}, [&] { reused = true; });
    loop.exec();
    require(reused, "The fallback check must reuse the later chapter");
    require(fallback->state().value("position") == openingAnchor
                    && fallback->image() == openingPage,
            "A missing native chapter must fall back to the first page of the book");
    // Mark as unread can clear both positions while the last chapter is still in memory.
    fallback->updated = [&] {
        if (!fallback->busy())
            loop.quit();
    };
    require(fallback->goToChapter(2), "Cannot leave the first chapter before marking unread");
    loop.exec();
    auto unread = fallback->state();
    unread["book"] = path;
    unread["fingerprint"] = QString::fromLatin1(fallback->sourceHash());
    unread["nickel_progress"] = ReadingProgress{ path, "native", 1, 1, true }.json();
    require(unread.value("position") != openingAnchor
                    && resetNativeUnread(unread, { path, {}, 0, 0, true }),
            "Mark a later chapter unread");
    auto reopened = fallback->retained();
    require(bool(reopened), "Cannot retain the book before marking unread");
    access = std::make_shared<SourceLease>();
    reused = false;
    reopened->open(
            { path, path, QSize(758, 900), unread, {}, access, localResourceFactory(path, access) },
            [&](OpeningResult result) {
                require(result.ready(), qPrintable(openingMessage(result)));
                loop.quit();
            },
            {}, {}, [&] { reused = true; });
    loop.exec();
    require(reused && reopened->savedStateMatched(), "Unread check must reuse the retained book");
    require(reopened->state().value("position") == openingAnchor
                    && reopened->image() == openingPage,
            "Mark as unread reopened the retained chapter instead of the first page");
    cold.updated = [&] {
        if (!cold.busy())
            loop.quit();
    };
    const auto openingChapter = cold.chapterTitle();
    require(!cold.goTo(QString()), "An empty anchor must be rejected");
    require(cold.goTo(missing), "Cannot submit an unavailable passage");
    loop.exec();
    require(cold.error() == strings::get("error.could_not_find_that_passage")
                    && cold.state().value("position") == openingAnchor
                    && cold.image() == openingPage && cold.chapterTitle() == openingChapter,
            "An unavailable passage must preserve the displayed chapter and page");
    require(cold.goToChapter(2), "Cannot leave the opening chapter after a failed jump");
    loop.exec();
    require(cold.error().isEmpty() && cold.chapterTitle() != openingChapter,
            "A valid chapter jump must clear the passage error");
    cold.updated = {};
    // The codec sees the initial window before it resolves the anchor. A
    // matching path should already contain the second chapter's text.
    const auto columns = QFileInfo(path).dir().filePath("column-pairs-3.epub");
    ReaderSession native(test::readerFonts(), test::readerPlaceholder());
    native.prepareFonts();
    auto source = std::make_shared<SourceLease>();
    OpenRequest imported{ columns,
                          columns,
                          QSize(758, 900),
                          {},
                          "second%2Exhtml#point",
                          source,
                          localResourceFactory(columns, source) };
    imported.positions = { [](const Engine &engine, const QString &, QString *) {
                              return engine.position().contains("DocFragment[2]")
                                      ? engine.position()
                                      : QString();
                          },
                           [](const Engine &model, QString *) { return model.position(); },
                           [](const QString &location) { return location.section('#', 0, 0); } };
    QImage firstBody;
    native.open(std::move(imported), [&](OpeningResult result) {
        require(result.ready() && !result.nativePositionFallback
                        && native.state().value("position").toString().contains("DocFragment[2]"),
                "The native chapter must be loaded before resolving its exact anchor");
        firstBody = native.image();
        require(!firstBody.isNull(), "The imported chapter must have a rendered page");
        loop.quit();
    });
    loop.exec();
    auto other = native.retained();
    require(bool(other), "Cannot retain the imported book");
    auto otherSource = std::make_shared<SourceLease>();
    OpenRequest switched{
        path, path, QSize(758, 900), {}, {}, otherSource, localResourceFactory(path, otherSource)
    };
    other->open(std::move(switched), [&](OpeningResult result) {
        require(result.ready() && other->image() == openingPage && other->image() != firstBody
                        && other->state().value("position") == openingAnchor,
                "A different book inherited the native chapter or the first book's image");
        loop.quit();
    });
    loop.exec();
    renderingMode::setOverride(-1);
    if (previous.isNull())
        qunsetenv("KOBALT_CHAPTER_PAGES");
    else
        qputenv("KOBALT_CHAPTER_PAGES", previous);
}

// Background work, such as the chapter that Hybrid opens ahead, can still be
// reading when the last session closes. That read stops. The stopped read
// must not keep the retained book from opening again.
static void retainedReuseAfterStoppedRead(const QString &path)
{
    const auto previous = qgetenv("KOBALT_CHAPTER_PAGES");
    qputenv("KOBALT_CHAPTER_PAGES", "1");
    renderingMode::setOverride(1);
    QEventLoop loop;
    auto lease = std::make_shared<SourceLease>();
    std::atomic_bool armed{ false };
    QSemaphore reading, resume;
    const auto local = localResourceFactory(path, lease);
    const ResourceFactory held = [&, local](const QMap<QString, qint64> &sizes,
                                            const QString &systemFont,
                                            std::shared_ptr<std::atomic_bool> rejected) {
        auto inner = local(sizes, systemFont, std::move(rejected));
        if (!inner)
            return inner;
        auto load = [inner, &armed, &reading, &resume](const QString &name,
                                                       const ResourceCache::Sink &sink, QString *) {
            if (name.endsWith(".xhtml") && armed.exchange(false)) {
                reading.release();
                resume.acquire();
            }
            const auto bytes = inner->readBounded(name, ResourceCache::budgetBytes);
            return !bytes.isNull() && sink(bytes.constData(), bytes.size());
        };
        return std::make_shared<ResourceCache>(
                sizes.keys(),
                ResourceCache::Access{
                        std::move(load), [lease] { return lease->revoked(); }, {}, {} });
    };
    auto first = std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
    first->open({ path, path, QSize(758, 900), {}, {}, lease, held }, [&](OpeningResult result) {
        require(result.ready(), qPrintable(openingMessage(result)));
        // Hold the first chapter read after the opening.
        armed = true;
        loop.quit();
    });
    loop.exec();
    require(reading.tryAcquire(1, 30000), "Background work read no chapter after the opening");
    auto state = first->state();
    state["fingerprint"] = QString::fromLatin1(first->sourceHash());
    auto kept = first->retained();
    require(bool(kept), "Cannot retain the opened book");
    // Closing revokes the access. Revoke it here while the read waits, so the
    // read stops whatever the timing.
    lease->revoke();
    resume.release();
    first.reset();
    bool drained = false;
    ReaderSession::drain([&] {
        drained = true;
        loop.quit();
    });
    if (!drained)
        loop.exec();
    auto again = std::make_shared<SourceLease>();
    bool reused = false;
    kept->open(
            { path, path, QSize(758, 900), state, {}, again, localResourceFactory(path, again) },
            [&](OpeningResult result) {
                require(result.ready(), qPrintable(openingMessage(result)));
                loop.quit();
            },
            {}, {}, [&] { reused = true; });
    loop.exec();
    require(reused, "A read stopped by a closed session kept the retained book from opening again");
    renderingMode::setOverride(-1);
    if (previous.isNull())
        qunsetenv("KOBALT_CHAPTER_PAGES");
    else
        qputenv("KOBALT_CHAPTER_PAGES", previous);
}

static void positionImportTransitions(const QString &path, const QString &replacement)
{
    ReaderSession reader(test::readerFonts(), test::readerPlaceholder());
    QEventLoop loop;
    const PositionCodec positions{
        [](const Engine &, const QString &anchor, QString *) { return anchor; },
        [](const Engine &engine, QString *) { return engine.position(); },
        [](const QString &anchor) { return anchor; }
    };
    const auto open = [&](const QString &file) {
        auto lease = std::make_shared<SourceLease>();
        reader.open({ file,
                      file,
                      QSize(758, 900),
                      {},
                      {},
                      lease,
                      localResourceFactory(file, lease),
                      positions },
                    [&](OpeningResult result) {
                        require(result.ready(), qPrintable(openingMessage(result)));
                        loop.quit();
                    });
        loop.exec();
    };
    // Queue the competing request in the same GUI turn as the import. Its worker result
    // can arrive only after the GUI has recorded the replacement request.
    for (const bool native : { false, true }) {
        open(path);
        QString target;
        reader.pageSummary(2, [&](const kobalt::PageSummary &pageInfo) {
            require(!pageInfo.excerpt.isEmpty(), "The imported page must contain text");
            target = pageInfo.start;
            loop.quit();
        });
        loop.exec();
        require(!target.isEmpty() && target != reader.state().value("position"),
                "The import must move to another passage");
        const auto startImport = [&](std::function<void(QString)> finished) {
            require(native ? reader.goToNative(target, finished)
                           : reader.goToSyncedPosition(target, finished),
                    "The first position import must start");
        };
        bool stalePreview = false;
        const auto pageBeforeImport = reader.page();
        reader.previewPage(pageBeforeImport, QSize(180, 240), [&](QImage) { stalePreview = true; });
        startImport([&](QString error) {
            require(error.isEmpty() && reader.state().value("position") == target,
                    "Import must move the displayed position");
            loop.quit();
        });
        loop.exec();
        require(!stalePreview, "An import must cancel queued page previews just like a page turn");
        require(reader.go(pageBeforeImport), "Cannot return to the page before import");
        reader.updated = [&] {
            if (!reader.busy())
                loop.quit();
        };
        loop.exec();
        reader.updated = {};
        const int pixels = reader.fontSize() + 2;
        const auto originalImage = reader.image().cacheKey();
        int completions = 0;
        startImport([&](QString error) {
            ++completions;
            require(error.isEmpty() && reader.state().value("position") == target
                            && reader.state().value("font_pixels").toInt() == pixels
                            && !reader.busy(),
                    "Import completion must save the imported passage in the final layout");
            require(reader.turn(1), "The import callback must be able to turn the page");
        });
        reader.updated = [&] {
            if (reader.image().cacheKey() != originalImage)
                require(reader.state().value("font_pixels").toInt() == pixels,
                        "An import published a superseded layout");
            if (!reader.busy() && reader.turnDirection() == 1)
                loop.quit();
        };
        reader.editAppearance(appearance::Patch(qt::object({ { "font_pixels", pixels - 1 } })));
        reader.editAppearance(appearance::Patch(qt::object({ { "font_pixels", pixels } })));
        loop.exec();
        require(completions == 1 && reader.state().value("position") != target,
                "Reentrant navigation must finish without repeating import completion");
        reader.updated = {};
        int stale = 0;
        startImport([&](QString) { ++stale; });
        open(replacement);
        require(stale == 0 && reader.syncFilename() == QFileInfo(replacement).fileName(),
                "An old import must not complete on a replacement book");
        startImport([&](QString) { ++stale; });
        const auto before = reader.image().cacheKey();
        reader.revokeSource();
        ReaderSession::drain([&] { loop.quit(); });
        loop.exec();
        require(stale == 0 && !reader.busy() && reader.image().cacheKey() == before,
                "A revoked import must not publish or acknowledge a position");
        require(!reader.goToSyncedPosition(target, {}) && !reader.goToNative(target, {}),
                "A revoked reader must refuse new position imports");
    }
}

static ResourceFactory trackedResourceFactory(const QString &path,
                                              const std::shared_ptr<SourceLease> &lease,
                                              const std::shared_ptr<int> &owner,
                                              ResourceCache::Statistics statistics = {})
{
    return [path, lease, owner, statistics](const QMap<QString, qint64> &sizes, const QString &,
                                            std::shared_ptr<std::atomic_bool>) {
        return std::make_shared<ResourceCache>(
                sizes.keys(),
                ResourceCache::Access{ [path, owner](const QString &name,
                                                     const ResourceCache::Sink &sink, QString *) {
                                          ZipResource resource;
                                          if (!resource.open(path, name))
                                              return false;
                                          while (resource.valid() && !resource.finished()) {
                                              const auto bytes = resource.next();
                                              if (!sink(bytes.constData(), bytes.size()))
                                                  return false;
                                          }
                                          return resource.valid();
                                      },
                                       [lease] { return lease->revoked(); }, statistics,
                                       [](const QString &name) {
                                           // Match image.png in the later-images fixture.
                                           return name.endsWith(".png") ? QSize(64, 80) : QSize();
                                       } });
    };
}

// Close during neighbour work and check that the estimate queued after drain
// cannot retain the book's resources past the drain callback.
static void hybridDrainReleasesResources(const QString &path)
{
    renderingMode::setOverride(2);
    auto reader = std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
    auto lease = std::make_shared<SourceLease>();
    auto owner = std::make_shared<int>(0);
    const std::weak_ptr<int> lifetime = owner;
    std::atomic_bool neighbourStarted{ false };
    QSemaphore drainQueued;
    const auto drainObserved = std::make_shared<QSemaphore>();
    QEventLoop finished;
    bool released = false;
    auto source = trackedResourceFactory(path, lease, owner, [&] {
        if (neighbourStarted.exchange(false)) {
            // The worker has prepared the neighbour pages and is collecting
            // their statistics, before it can post the next estimate job.
            qt::invoke(
                    qApp,
                    [&] {
                        reader.reset();
                        ReaderSession::drain([&] {
                            released = lifetime.expired();
                            drainObserved->release();
                            finished.quit();
                        });
                        // Keep the worker from running the later estimate
                        // until the GUI has observed the drain callback.
                        qt::invoke(
                                engineWorker(),
                                [drainObserved] {
                                    mainthread::blocking("test-hybrid-drain-observed");
                                    require(drainObserved->tryAcquire(1, 10000),
                                            "GUI did not observe the drain");
                                },
                                Qt::QueuedConnection);
                        drainQueued.release();
                    },
                    Qt::QueuedConnection);
            mainthread::blocking("test-hybrid-drain-queued");
            require(drainQueued.tryAcquire(1, 10000), "GUI did not queue the drain");
        }
        return QJsonObject{};
    });
    owner.reset();
    reader->open({ path, path, QSize(758, 900), {}, {}, lease, std::move(source) },
                 [&](OpeningResult result) {
                     require(result.ready(), qPrintable(openingMessage(result)));
                     require(reader->state().contains("book_fraction") && !lifetime.expired(),
                             "The Hybrid session must own resources before closing");
                     neighbourStarted.store(true);
                 });
    finished.exec();
    require(released, "An estimate queued after the drain kept Hybrid resources alive");
    ReaderSession::drain([&] { finished.quit(); });
    finished.exec();
    renderingMode::setOverride(-1);
}

struct TurnPage
{
    QString start, chapter;
    QImage image;

    explicit TurnPage(const ReaderSession &reader)
        : start(reader.pageStart()), chapter(reader.chapterTitle()), image(reader.image())
    {
        require(!start.isEmpty() && !image.isNull(), "Missing reference passage or page image");
    }

    bool matches(const ReaderSession &reader) const
    {
        return start == reader.pageStart() && chapter == reader.chapterTitle()
                && image == reader.image();
    }
};

enum class PendingTurn { Keep, Replace, Cancel };

// Only the first and last directions in a burst survive. The first frame's
// callback can still replace or cancel the last direction before dispatch.
static int checkTurnBurst(ReaderSession &reader, const QVector<TurnPage> &pages, int start,
                          const QVector<int> &burst, PendingTurn action, bool adopting)
{
    const auto layout = reader.layoutRevision();
    const int first = start + burst.first();
    const int pending = action == PendingTurn::Replace ? -burst.last() : burst.last();
    const int expectedFrames = action == PendingTurn::Cancel ? 1 : 2;
    const int last = action == PendingTurn::Cancel ? first : first + pending;
    require(pages.at(start).matches(reader), "Burst started on the wrong page");
    if (adopting)
        require(reader.state().contains("book_fraction") && ReaderLocationProbe::pending(reader),
                "The first turn must start in a chapter with the whole book ready");
    QEventLoop finished;
    auto render = reader.renderId();
    int frames = 0;
    reader.updated = [&] {
        if (reader.busy() || reader.renderId() == render)
            return;
        render = reader.renderId();
        ++frames;
        require(frames <= expectedFrames && reader.error().isEmpty(),
                "Unexpected buffered turn frame");
        if (adopting) {
            require(!reader.state().contains("book_fraction"),
                    "Buffered turns must use the adopted whole book");
            require(reader.layoutRevision() == layout + 1,
                    "Buffered turns must adopt the whole book exactly once");
        }
        require(reader.turnDirection() == (frames == 1 ? burst.first() : pending),
                "Buffered turn went in the wrong direction");
        require(pages.at(frames == 1 ? first : last).matches(reader),
                "Buffered turn changed the passage, chapter or pixels");
        if (frames == 1) {
            require(reader.hasPendingTurn(), "The first frame lost the buffered direction");
            if (action == PendingTurn::Cancel)
                reader.cancelPendingTurn();
            else if (action == PendingTurn::Replace)
                require(reader.turn(pending) && !reader.busy() && reader.hasPendingTurn(),
                        "A replacement must stay buffered until the callback returns");
        }
        if (frames == expectedFrames) {
            require(!reader.hasPendingTurn(), "The last frame left a turn pending");
            finished.quit();
        }
    };
    for (int direction : burst)
        require(reader.turn(direction), "Cannot queue the turn burst");
    finished.exec();
    // Keep observing while the worker returns to the GUI so a stray turn
    // cannot pass as a successful cancellation.
    ReaderSession::drain([&] { finished.quit(); });
    finished.exec();
    reader.updated = {};
    require(!reader.busy() && !reader.hasPendingTurn() && frames == expectedFrames,
            "The turn burst did not settle on its last frame");
    return last;
}

// Replay short bursts on the three pages visited by the whole-book reference.
// The seed controls input order, including edits from the first frame callback.
static void seededTurnBursts(ReaderSession &reader, const QVector<TurnPage> &pages)
{
    constexpr unsigned seed = 17391;
    std::mt19937 random(seed);
    const auto direction = [&] { return random() % 2 ? 1 : -1; };
    int start = 2;
    for (int round = 0; round < 8; ++round) {
        // From either end, turn towards the middle so either pending direction fits.
        // From the middle, cancel the pending turn on arrival at the end.
        const int towardsMiddle = start == 0 ? 1 : -1;
        QVector<int> burst{ start == 1 ? direction() : towardsMiddle };
        const int queued = 1 + random() % 5;
        for (int i = 0; i < queued; ++i)
            burst.append(direction());
        auto action = random() % 2 ? PendingTurn::Keep : PendingTurn::Replace;
        if (start == 1 || random() % 4 == 0)
            action = PendingTurn::Cancel;
        QByteArray trace;
        for (int step : burst)
            trace += step > 0 ? '+' : '-';
        const char *edit = action == PendingTurn::Keep ? "keep"
                : action == PendingTurn::Replace       ? "replace"
                                                       : "cancel";
        std::printf("Turn seed %u, round %d: %s, %s\n", seed, round, trace.constData(), edit);
        std::fflush(stdout);
        start = checkTurnBurst(reader, pages, start, burst, action, false);
    }
}

static void cancelColdOpening(const QString &path)
{
    QEventLoop done;
    qt::invoke(
            engineWorker(),
            [&] {
                OpeningJob job;
                job.engine = createEngine(test::readerFonts());
                job.path = path;
                job.size = QSize(758, 900);
                job.lease = std::make_shared<SourceLease>();
                job.factory = localResourceFactory(path, job.lease);
                // Stop inside the first layout, after the chapter bytes have arrived.
                bool ready = false;
                job.progress = [&](OpeningStage stage, int) {
                    if (stage == OpeningStage::Pages)
                        job.lease->cancel();
                    if (stage == OpeningStage::Ready)
                        ready = true;
                };
                const auto output = runOpening(job);
                require(output.outcome.failure()
                                && output.outcome.failure()->kind == OpeningFailureKind::Cancelled,
                        "Cold layout did not report cancellation");
                require(!ready && output.frame.image.isNull() && !job.engine->pages(),
                        "Cancelled cold layout finished rendering the book");
            },
            Qt::QueuedConnection);
    ReaderSession::drain([&] { done.quit(); });
    done.exec();
}

int run(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    require(argc == 3, "Expected text and non-linear synthetic EPUBs");
    ReaderLocationProbe::checkChapterProgress();
    ReaderLocationProbe::checkPaginationTiming();
    const auto path = QFileInfo(QString::fromLocal8Bit(argv[1])).absoluteFilePath();
    const auto publisherPath = QFileInfo(QString::fromLocal8Bit(argv[2])).absoluteFilePath();
    QString servedPath = path;
    // Serve the synthetic archive with the same framing as the resource
    // adapter, so the GUI facade and engine worker both run in this check.
    QTcpServer server;
    require(server.listen(QHostAddress::LocalHost), "Could not start fixture server");
    QObject::connect(&server, &QTcpServer::newConnection, &app, [&] {
        while (server.hasPendingConnections()) {
            auto *socket = server.nextPendingConnection();
            auto request = std::make_shared<QByteArray>();
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(
                    socket, &QTcpSocket::readyRead, socket, [socket, request, &servedPath] {
                        *request += socket->readAll();
                        if (!request->contains("\r\n\r\n"))
                            return;
                        QString name;
                        for (const auto &line : request->split('\n'))
                            if (line.startsWith("filename: "))
                                name = QUrl::fromPercentEncoding(line.mid(10).trimmed());
                        ZipResource resource;
                        require(resource.open(servedPath, name), "Fixture resource was not found");
                        QByteArray bytes;
                        while (resource.valid() && !resource.finished())
                            bytes += resource.next();
                        require(resource.valid(), "Fixture resource was damaged");
                        socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: "
                                      + QByteArray::number(bytes.size())
                                      + "\r\nConnection: close\r\n\r\n" + bytes);
                        socket->disconnectFromHost();
                    });
        }
    });
    kobalt::qt::later(0, &app, [&] {
        readingPpi.store(212);
        auto session =
                std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
        auto lease = std::make_shared<SourceLease>();
        PositionCodec firstPositions{
            [](const Engine &model, const QString &, QString *) { return model.position(); },
            [](const Engine &model, QString *) { return "first:" + model.position(); },
            [](const QString &location) { return location; }
        };
        auto secondPositions = firstPositions;
        secondPositions.encode = [](const Engine &model, QString *) {
            return "second:" + model.position();
        };

        QEventLoop opened;
        QTimer timeout;
        timeout.setSingleShot(true);
        QObject::connect(&timeout, &QTimer::timeout, &opened,
                         [] { require(false, "Session check timed out"); });
        timeout.start(60000);
        cancelColdOpening(path);
        hybridDrainReleasesResources(path);
        QTemporaryDir malformed;
        require(malformed.isValid(), "Cannot create opening fixtures");
        const auto reject = [&](OpenRequest request, OpeningFailureKind kind, const char *reason,
                                bool remembered = false) {
            bool finished = false;
            session->open(std::move(request), [&](OpeningResult result) {
                require(!result.ready() && result.failure(), "Failed opening reported ready");
                const auto mismatch =
                        QString("Opening failure: expected kind %1, reason %2; got kind %3, reason %4")
                                .arg(int(kind))
                                .arg(QString::fromLatin1(reason))
                                .arg(int(result.failure()->kind))
                                .arg(QString::fromLatin1(result.failure()->reason));
                require(result.failure()->kind == kind && result.failure()->reason == reason,
                        qPrintable(mismatch));
                require(result.rememberRejection() == remembered,
                        "Opening failure changed fallback caching");
                require(!openingMessage(result).isEmpty(), "Opening failure lost its presentation");
                finished = true;
                opened.quit();
            });
            opened.exec();
            require(finished && session->image().isNull() && !session->retained(),
                    "Failed opening retained a readable session");
        };
        int factoryCalls = 0;
        ResourceFactory unavailable = [&](const QMap<QString, qint64> &, const QString &,
                                          std::shared_ptr<std::atomic_bool>) {
            ++factoryCalls;
            return std::shared_ptr<ResourceCache>{};
        };
        const auto request = [&](const QString &file, std::shared_ptr<SourceLease> access,
                                 ResourceFactory factory) {
            return OpenRequest{
                file, file, QSize(758, 900), {}, {}, std::move(access), std::move(factory)
            };
        };
        for (bool keyMode : { false, true }) {
            strings::showKeys(keyMode);
            auto cancelled = std::make_shared<SourceLease>();
            cancelled->cancel();
            cancelled->revoke();
            reject(request(path, cancelled, unavailable), OpeningFailureKind::Cancelled,
                   "error.opening_interrupted");
            auto revoked = std::make_shared<SourceLease>();
            revoked->revoke();
            revoked->cancel();
            reject(request(path, revoked, unavailable), OpeningFailureKind::Revoked,
                   "error.opening_interrupted");
            reject(request(path, std::make_shared<SourceLease>(), {}),
                   OpeningFailureKind::HostUnavailable, "error.opening_interrupted");
            reject(request(malformed.path() + QStringLiteral("/missing.epub"),
                           std::make_shared<SourceLease>(), unavailable),
                   OpeningFailureKind::Io, "error.cannot_read_the_publication");
            require(factoryCalls == 0, "Invalid source invoked a resource factory");
        }
        strings::showKeys(false);
        QFile fixtureFile(path);
        require(fixtureFile.open(QIODevice::ReadOnly), "Cannot read synthetic archive");
        const auto archiveBytes = fixtureFile.readAll();
        const int directory = archiveBytes.indexOf(QByteArray("PK\1\2", 4));
        require(directory >= 0, "Synthetic archive has no directory");
        const auto damaged = [&](QByteArray bytes, OpeningFailureKind kind, const char *reason) {
            const auto file = malformed.path() + QStringLiteral("/damaged.epub");
            {
                QFile output(file);
                require(output.open(QIODevice::WriteOnly) && output.write(bytes) == bytes.size(),
                        "Cannot write synthetic opening fixture");
            }
            reject(request(file, std::make_shared<SourceLease>(), unavailable), kind, reason);
            require(factoryCalls == 0, "Rejected archive invoked a resource factory");
        };
        auto encrypted = archiveBytes;
        encrypted[directory + 8] = char(uchar(encrypted[directory + 8]) | 1);
        damaged(encrypted, OpeningFailureKind::Protected, "error.unsupported_publication_member");
        auto invalid = archiveBytes;
        invalid[directory] = 'X';
        damaged(invalid, OpeningFailureKind::InvalidContent, "error.invalid_publication_directory");
        damaged(QByteArray(21, 'x'), OpeningFailureKind::Unsupported,
                "error.unsupported_publication_size");
        reject(request(path, std::make_shared<SourceLease>(), unavailable),
               OpeningFailureKind::HostUnavailable, "error.cannot_read_the_publication");
        require(factoryCalls == 1, "Unavailable resource factory was not called once");
        for (bool rejected : { false, true }) {
            auto access = std::make_shared<SourceLease>();
            ResourceFactory broken = [access,
                                      rejected](const QMap<QString, qint64> &sizes, const QString &,
                                                std::shared_ptr<std::atomic_bool> contentRejected) {
                return std::make_shared<ResourceCache>(
                        sizes.keys(),
                        ResourceCache::Access{
                                [contentRejected, rejected](const QString &,
                                                            const ResourceCache::Sink &,
                                                            QString *error) {
                                    contentRejected->store(rejected);
                                    *error =
                                            strings::get("error.this_publication_is_lcp_protected");
                                    return false;
                                },
                                [access] { return access->revoked(); },
                                {},
                                {} });
            };
            // Even protection wording cannot establish protection. Only the
            // validation flag distinguishes a content rejection from failed I/O.
            reject(request(path, access, broken),
                   rejected ? OpeningFailureKind::InvalidContent : OpeningFailureKind::Io,
                   "opening.resource-read", rejected);
        }
        OpeningResult ready;
        ready.rememberContentRejection();
        require(ready.ready() && !ready.failure() && !ready.rememberRejection(),
                "Ready result acquired a failure disposition");
        for (auto kind : { OpeningFailureKind::Cancelled, OpeningFailureKind::Protected,
                           OpeningFailureKind::Unsupported, OpeningFailureKind::InvalidContent,
                           OpeningFailureKind::Io, OpeningFailureKind::Revoked,
                           OpeningFailureKind::HostUnavailable }) {
            QByteArray reason("owned-opening-reason");
            const auto original =
                    OpeningResult::failed(kind, reason.constData(), "original detail");
            reason.fill('x');
            auto copy = original;
            copy.rememberContentRejection();
            require(!original.ready() && original.failure()->kind == kind
                            && !original.rememberRejection()
                            && original.failure()->reason == "owned-opening-reason"
                            && original.failure()->detail == "original detail",
                    "Mutating an opening result copy changed the original failure");
            require(copy.rememberRejection()
                            && copy.failure()->kind
                                    == (kind == OpeningFailureKind::Io
                                                ? OpeningFailureKind::InvalidContent
                                                : kind),
                    "Remembering a copied rejection changed its failure category");
            ready = copy;
            require(!ready.ready() && ready.rememberRejection()
                            && ready.failure()->kind == copy.failure()->kind,
                    "Failure assignment lost the opening result");
            copy = OpeningResult{};
            copy.rememberContentRejection();
            require(copy.ready() && !copy.failure() && !copy.rememberRejection()
                            && ready.rememberRejection(),
                    "Ready assignment retained a failure or changed another result");
        }
        {
            QTemporaryDir diagnostics;
            require(diagnostics.isValid(), "Cannot create warning diagnostics directory");
            initializeDiagnostics(diagnostics.path());
            const auto warningPath =
                    QFileInfo(path).dir().filePath("formatting-unsupported-writing.epub");
            servedPath = warningPath;
            auto warning =
                    std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
            const auto openWarning = [&](ReaderSession &reader) {
                auto access = std::make_shared<SourceLease>();
                bool finished = false;
                auto opening =
                        request(warningPath, access,
                                nativeResourceFactory(warningPath, server.serverPort(), access));
                opening.dictionariesPath = diagnostics.path() + "/dictionaries";
                require(QDir().mkpath(opening.dictionariesPath), "Create dictionary folder");
                const auto metadata = opening.dictionariesPath + "/invalid.ifo";
                const auto marker = metadata + ".kobalt-ready";
                for (const auto &file : { metadata, marker }) {
                    QFile fixture(file);
                    require(fixture.open(QIODevice::WriteOnly) && fixture.write("invalid") == 7,
                            "Write invalid dictionary fixture");
                }
                if (!reader.sourceHash().isEmpty()) {
                    opening.saved = reader.state();
                    opening.saved["fingerprint"] = QString::fromLatin1(reader.sourceHash());
                }
                reader.open(std::move(opening), [&](OpeningResult outcome) {
                    require(outcome.ready(), qPrintable(openingMessage(outcome)));
                    require(!outcome.rememberRejection(),
                            "Readable imperfect book was remembered as rejected");
                    finished = true;
                    opened.quit();
                });
                opened.exec();
                require(finished && reader.formattingWarning() && !reader.image().isNull(),
                        "Readable imperfect book lost its warning or frame");
                require(QFile::exists(metadata) && !QFile::exists(marker),
                        "Opening did not reject the stale dictionary on the worker");
            };
            openWarning(*warning);
            auto retainedWarning = warning->retained();
            require(bool(retainedWarning) && retainedWarning->formattingWarning(),
                    "Retention lost the formatting warning");
            warning->cancelSource();
            ReaderSession::drain([&] { opened.quit(); });
            opened.exec();
            warning.reset();
            openWarning(*retainedWarning);
            flushDiagnostics();
            QFile log(diagnostics.path() + "/events.jsonl");
            require(log.open(QIODevice::ReadOnly), "Cannot read formatting diagnostics");
            int warnings = 0;
            for (const auto &line : log.readAll().split('\n')) {
                const auto entry = QJsonDocument::fromJson(line).object();
                if (entry.value("event").toString() != QStringLiteral("page-formatting-warning")) {
                    continue;
                }
                require(entry.value("page").toInt(-1) >= 0
                                && !entry.value("position").toString().isEmpty(),
                        "Page warning log lost its displayed position");
                ++warnings;
            }
            require(warnings >= 2,
                    "Expected current-page diagnostics on initial and retained opening");
            retainedWarning->cancelSource();
            ReaderSession::drain([&] { opened.quit(); });
            opened.exec();
            prepareCoverTurn(false);
            prepareCoverTurn(true);
            servedPath = path;
        }
        mixedSpreadHandoff(QFileInfo(path).dir());
        chapterNavigation(path);
        retainedReuseAfterStoppedRead(path);
        linkLookupEnds(path);
        appearancePageEnds(path);
        positionImportTransitions(path, publisherPath);
        hybridFontEdits(path, server.serverPort());
        ReaderSession::drain([&] { opened.quit(); });
        opened.exec();
        // Exercise navigation and appearance changes as Hybrid adopts the whole book.
        enum class Handoff {
            Stale,
            Supersede,
            Refuse,
            Edit,
            Jump,
            Reverse,
            Replace,
            Cancel,
            Rotate,
            RetryJump,
            Faster,
            FasterDuringAdoption
        };
        for (const auto scenario :
             { Handoff::Stale, Handoff::Supersede, Handoff::Refuse, Handoff::Edit, Handoff::Jump,
               Handoff::Reverse, Handoff::Replace, Handoff::Cancel, Handoff::Rotate,
               Handoff::RetryJump, Handoff::Faster, Handoff::FasterDuringAdoption }) {
            const bool prepared = scenario != Handoff::Stale;
            const bool buffered = scenario == Handoff::Reverse || scenario == Handoff::Replace
                    || scenario == Handoff::Cancel;
            auto fast =
                    std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
            auto probePositions = firstPositions;
            probePositions.encode = [](const Engine &engine, QString *) {
                openedEngine = const_cast<Engine *>(&engine);
                if (engine.bookFraction() < 0 && adoptingDocument) {
                    const auto notify = std::exchange(adoptingDocument, {});
                    notify();
                }
                return "first:" + engine.position();
            };
            auto access = std::make_shared<SourceLease>();
            const int quiet = renderingMode::buildQuietMilliseconds();
            renderingMode::setBuildQuietMilliseconds(0);
            renderingMode::setOverride(2);
            fast->open({ path,
                         path,
                         QSize(758, 900),
                         {},
                         {},
                         access,
                         nativeResourceFactory(path, server.serverPort(), access),
                         probePositions },
                       [&](OpeningResult result) {
                           require(result.ready(), qPrintable(openingMessage(result)));
                           opened.quit();
                       });
            opened.exec();
            require(fast->state().contains("book_fraction"),
                    "The stale-ready fixture must open as a chapter");
            QEventLoop rendered;
            fast->updated = [&] {
                if (!fast->busy())
                    rendered.quit();
            };
            if (prepared) {
                // A completed appearance edit must not leave chapter mode as
                // pending intent when a later full-document frame is superseded.
                fast->requestAppearance(
                        fast->requestedAppearance().edited(appearance::Patch(
                                QJsonObject{ { "font_pixels",
                                               fast->state().value("font_pixels").toInt() + 2 } })),
                        {}, ReaderSession::hybridChapterMode);
                rendered.exec();
                if (buffered || scenario == Handoff::Jump || scenario == Handoff::RetryJump) {
                    require(fast->goToChapter(1), "Cannot open a later chapter for the page jump");
                    rendered.exec();
                }
                const auto readPage = [&](int direction) {
                    require(fast->turn(direction), "Cannot read on before the full build");
                    rendered.exec();
                };
                QVector<TurnPage> pages;
                if (buffered) {
                    // Visit both possible destinations, then return to the last
                    // page of the preceding chapter for the handoff.
                    pages.append(TurnPage(*fast));
                    readPage(1);
                    pages.append(TurnPage(*fast));
                    readPage(-1);
                    readPage(-1);
                    pages.prepend(TurnPage(*fast));
                    require(pages[0].chapter != pages[1].chapter && pages[0].image != pages[1].image
                                    && pages[1].start != pages[2].start,
                            "The handoff needs three distinct pages across a chapter boundary");
                } else {
                    for (int i = 0; i < 4; ++i)
                        readPage(1);
                }
                QEventLoop ready;
                QTimer poll;
                QObject::connect(&poll, &QTimer::timeout, &ready, [&] {
                    if (ReaderLocationProbe::pending(*fast))
                        ready.quit();
                });
                poll.start(10);
                if (!ReaderLocationProbe::pending(*fast))
                    ready.exec();
                poll.stop();
                if (scenario == Handoff::FasterDuringAdoption) {
                    require(fast->go(0), "Cannot start a jump with a prepared layout");
                    renderingMode::setOverride(1);
                    fast->requestAppearance(fast->displayedAppearance().settings, {}, 1);
                    rendered.exec();
                    require(fast->error().isEmpty() && fast->state().contains("book_fraction"),
                            "Choosing Faster must cancel an unpublished switch to the whole book");
                    require(fast->go(0), "Cannot jump within Faster");
                    const auto revision = ReaderLocationProbe::revision(*fast);
                    fast->requestAppearance(fast->displayedAppearance().settings, {}, 1);
                    require(ReaderLocationProbe::revision(*fast) == revision,
                            "Keeping Faster must not supersede a chapter jump");
                    rendered.exec();
                } else if (scenario == Handoff::Faster) {
                    renderingMode::setOverride(1);
                    fast->requestAppearance(fast->displayedAppearance().settings, {}, 1);
                    readPage(1);
                    require(fast->state().contains("book_fraction"),
                            "Choosing Faster must cancel the pending switch to the whole book");
                    // Idle estimates can report the same prepared layout again after a turn.
                    ReaderLocationProbe::offer(*fast, ReaderLocationProbe::revision(*fast));
                    readPage(1);
                    require(fast->state().contains("book_fraction"),
                            "An estimate must not switch Faster to the whole book");
                    renderingMode::setOverride(2);
                    fast->requestAppearance(fast->displayedAppearance().settings, {},
                                            ReaderSession::hybridChapterMode);
                    readPage(1);
                    require(!fast->state().contains("book_fraction"),
                            "Returning to Hybrid must allow the prepared layout on the next turn");
                } else if (scenario == Handoff::Refuse) {
                    QEventLoop damaged;
                    kobalt::qt::invoke(
                            engineWorker(),
                            [&] {
                                require(openedEngine, "The session must expose its position codec");
                                ReaderLocationProbe::refusePreparedDocument(*openedEngine);
                                kobalt::qt::invoke(
                                        qApp, [&] { damaged.quit(); }, Qt::QueuedConnection);
                            },
                            Qt::QueuedConnection);
                    damaged.exec();
                    const auto layout = fast->layoutRevision();
                    for (int turn = 0; turn < 3; ++turn) {
                        const auto before = fast->state().value("position");
                        require(fast->turn(1), "Cannot turn after refusing the prepared document");
                        rendered.exec();
                        require(fast->error().isEmpty() && fast->state().contains("book_fraction")
                                        && fast->state().value("position") != before
                                        && fast->turnDirection() == 1,
                                "Refusing the whole book must preserve the requested page turn");
                        require(fast->layoutRevision() == layout,
                                "Refusing the prepared document must keep chapter lookups valid");
                    }
                } else if (scenario == Handoff::Rotate) {
                    const auto anchor = fast->state().value("position");
                    const QSize landscape(900, 758);
                    fast->resize(landscape);
                    rendered.exec();
                    require(fast->error().isEmpty() && fast->image().size() == landscape
                                    && fast->state().value("position") == anchor
                                    && fast->state().contains("book_fraction"),
                            "Rotating with a prepared count must keep the chapter at the new viewport");
                } else if (buffered) {
                    auto action = PendingTurn::Keep;
                    if (scenario == Handoff::Cancel)
                        action = PendingTurn::Cancel;
                    else if (scenario == Handoff::Replace)
                        action = PendingTurn::Replace;
                    checkTurnBurst(*fast, pages, 0, { 1, -1 }, action, true);
                } else if (scenario == Handoff::RetryJump) {
                    const int localPage = fast->page() - 1;
                    const auto expected = fast->state().value("position");
                    require(fast->go(fast->page()) && !fast->go(localPage),
                            "A second chapter-local number must wait for the adopting frame");
                    rendered.exec();
                    require(!fast->state().contains("book_fraction")
                                    && fast->state().value("position") == expected,
                            "Refusing a second jump must preserve the requested passage");
                    const int wholePage = fast->page() - 1;
                    require(wholePage >= 0 && fast->go(wholePage),
                            "Cannot jump using the newly displayed book pagination");
                    rendered.exec();
                    require(fast->page() == wholePage,
                            "The retried page jump must reach its target");
                } else if (scenario == Handoff::Jump) {
                    const int target = fast->page() - 1;
                    QImage expectedImage;
                    QString expected;
                    fast->pageSummary(target, [&](const kobalt::PageSummary &pageInfo) {
                        expected = pageInfo.start;
                        opened.quit();
                    });
                    opened.exec();
                    fast->previewPage(target, fast->image().size(), [&](QImage image) {
                        expectedImage = image;
                        opened.quit();
                    });
                    opened.exec();
                    require(!expected.isEmpty() && !expectedImage.isNull() && fast->go(target),
                            "Cannot request the previous chapter-local page");
                    rendered.exec();
                    QString actual;
                    fast->pageSummary(fast->page(), [&](const kobalt::PageSummary &pageInfo) {
                        actual = pageInfo.start;
                        opened.quit();
                    });
                    opened.exec();
                    require(!fast->state().contains("book_fraction") && actual == expected
                                    && fast->image() == expectedImage,
                            "A page jump during adoption must resolve the chapter-local page");
                } else if (scenario == Handoff::Edit) {
                    const int pixels = fast->state().value("font_pixels").toInt() + 2;
                    const auto preparedRevision = ReaderLocationProbe::revision(*fast);
                    adoptingDocument = [&] {
                        kobalt::qt::invoke(
                                qApp,
                                [&] {
                                    require(fast->busy() && fast->state().contains("book_fraction"),
                                            "The appearance edit must race the unpublished whole-book frame");
                                    const auto fontEdit = [&](int size) {
                                        fast->editAppearance(appearance::Patch(
                                                QJsonObject{ { "font_pixels", size } }));
                                    };
                                    fontEdit(pixels - 1);
                                    fontEdit(pixels);
                                    // Deliver the earlier count after both edits but before
                                    // the worker finishes publishing its previous frame.
                                    ReaderLocationProbe::offer(*fast, preparedRevision);
                                },
                                Qt::BlockingQueuedConnection);
                    };
                    require(fast->go(0), "Cannot start adoption before the appearance edit");
                    rendered.exec();
                    require(!adoptingDocument && fast->error().isEmpty()
                                    && fast->state().value("font_pixels").toInt() == pixels
                                    && fast->state().contains("book_fraction"),
                            "An appearance edit during adoption must reflow a chapter, not the whole book");
                } else {
                    QTemporaryDir logs;
                    initializeDiagnostics(logs.path());
                    pauseDiagnostics(false);
                    auto armed = std::make_shared<std::atomic_bool>(true);
                    auto opens = std::make_shared<std::atomic_int>(0);
                    setDiagnosticObserver([&, armed, opens](const QJsonObject &event) {
                        if (event.value("event") == "operation-start"
                            && event.value("operation") == "engine-open")
                            ++*opens;
                        if (event.value("event") == "render-end"
                            && event.value("book_fraction").toDouble() < 0
                            && armed->exchange(false))
                            kobalt::qt::invoke(
                                    qApp,
                                    [&] {
                                        require(fast->goTo(fast->chapters().first().position),
                                                "Cannot supersede the adopted full frame");
                                    },
                                    Qt::QueuedConnection);
                    });
                    require(fast->go(0), "Cannot adopt the prepared full document");
                    rendered.exec();
                    setDiagnosticObserver({});
                    require(!armed->load() && !fast->state().contains("book_fraction")
                                    && opens->load() == 0,
                            "A superseded full frame reopened a chapter after an appearance edit");
                }
            } else {
                // Superseding the first frame after a stale ready notification
                // must not force a synchronous whole-book load.
                require(!fast->state().value("whole_book_ready").toBool()
                                && !ReaderLocationProbe::pending(*fast),
                        "The stale notification needs a chapter without a prepared layout");
                // If the first notification arrives in Faster, Book status still needs
                // the completion time when the reader returns to Hybrid.
                renderingMode::setOverride(1);
                ReaderLocationProbe::offer(*fast, ReaderLocationProbe::revision(*fast));
                require(ReaderLocationProbe::timed(*fast) && !ReaderLocationProbe::pending(*fast),
                        "Faster must stop the layout clock without scheduling a switch");
                renderingMode::setOverride(2);
                ReaderLocationProbe::offer(*fast, ReaderLocationProbe::revision(*fast));
                require(ReaderLocationProbe::pending(*fast),
                        "Hybrid must receive the stale notification before the jump");
                require(fast->go(0) && fast->goTo(fast->chapters().first().position),
                        "Cannot supersede the stale-ready frame");
                rendered.exec();
                require(fast->state().contains("book_fraction"),
                        "A superseded stale-ready frame loaded the whole book");
            }
            fast.reset();
            renderingMode::setOverride(-1);
            renderingMode::setBuildQuietMilliseconds(quiet);
            QEventLoop drained;
            ReaderSession::drain([&] { drained.quit(); });
            drained.exec();
        }
        lease = std::make_shared<SourceLease>();
        session->open({ path,
                        path,
                        QSize(758, 900),
                        {},
                        {},
                        lease,
                        nativeResourceFactory(path, server.serverPort(), lease),
                        firstPositions },
                      [&](OpeningResult result) {
                          require(result.ready(), qPrintable(openingMessage(result)));
                          opened.quit();
                      });
        require(!session->canTurn() && !session->turn(1), "An opening accepted a page turn");
        opened.exec();
        require(!session->image().isNull() && session->pages() > 0,
                "Session did not open a readable frame");
        require(session->syncFilenameDigest() == kosync::filenameDigest(path),
                "Opened session exposes the original filename digest");
        require(session->syncDigest().size() == 32,
                "Opened session exposes KOReader's document digest");
        {
            const auto anchor = session->state().value("position").toString();
            const auto originalFrame = session->image().cacheKey();
            session->describeSyncedPosition(anchor, [&](SyncedPositionDescription value) {
                require(value.comparison.status == PositionComparison::Status::Compared
                                && value.comparison.direction == 0,
                        "Sync preview compares the current position exactly without navigating");
                require(value.chapter == session->chapterTitle(),
                        "Sync preview resolves the same chapter as the reading header");
                opened.quit();
            });
            opened.exec();
            session->describeSyncedPosition(
                    "/not/a/real/position", [&](SyncedPositionDescription value) {
                        require(value.comparison.status == PositionComparison::Status::Failed
                                        && value.chapter.isEmpty(),
                                "An invalid remote position has no guessed chapter or direction");
                        opened.quit();
                    });
            opened.exec();
            QString later;
            session->pageSummary(session->pages() - 1, [&](const kobalt::PageSummary &pageInfo) {
                later = pageInfo.start;
                opened.quit();
            });
            opened.exec();
            session->describeSyncedPosition(later, [&](SyncedPositionDescription value) {
                require(value.comparison.status == PositionComparison::Status::Compared
                                && value.comparison.direction > 0,
                        "A later source position is identified as forward");
                opened.quit();
            });
            opened.exec();
            require(session->state().value("position").toString() == anchor
                            && session->image().cacheKey() == originalFrame,
                    "Sync previews preserve the local anchor and rendered image");
            require(session->goToSyncedPosition(later,
                                                [&](QString error) {
                                                    require(error.isEmpty(), "Open later position");
                                                    opened.quit();
                                                }),
                    "Start later position import");
            opened.exec();
            session->describeSyncedPosition(anchor, [&](SyncedPositionDescription value) {
                require(value.comparison.status == PositionComparison::Status::Compared
                                && value.comparison.direction < 0,
                        "An earlier source position is identified as backward");
                opened.quit();
            });
            opened.exec();
            require(session->goToSyncedPosition(anchor,
                                                [&](QString error) {
                                                    require(error.isEmpty(),
                                                            "Restore local anchor");
                                                    opened.quit();
                                                }),
                    "Restore after direction checks");
            opened.exec();
            bool completed = false;
            require(session->goToSyncedPosition(
                            "/not/a/real/position",
                            [&](QString error) {
                                require(!error.isEmpty()
                                                && session->state().value("position").toString()
                                                        == anchor
                                                && session->error().isEmpty(),
                                        "Invalid sync position preserves the readable frame");
                                completed = true;
                                opened.quit();
                            }),
                    "Sync import starts on the engine worker");
            opened.exec();
            require(completed, "Invalid sync position completes");
            require(session->goToSyncedPosition(anchor,
                                                [&](QString error) {
                                                    require(error.isEmpty(),
                                                            "Valid sync position imports");
                                                    opened.quit();
                                                }),
                    "Valid sync import starts");
            opened.exec();
        }
        {
            const auto displayed = session->displayedAppearance();
            for (const auto *key : appearance::keys)
                require(displayed.settings.fields().contains(key),
                        "An opened frame must expose a complete appearance snapshot");
            const auto imageKey = session->image().cacheKey();
            const int pixels = displayed.settings.fields().value("font_pixels").toInt() + 1;
            const int spacing = displayed.settings.fields().value("line_spacing").toInt() + 10;
            session->updated = [&] {
                if (!session->busy())
                    opened.quit();
            };
            session->editAppearance(appearance::Patch(qt::object({ { "font_pixels", pixels } })));
            session->editAppearance(appearance::Patch(qt::object({ { "line_spacing", spacing } })));
            require(session->requestedAppearance().fields().value("font_pixels").toInt() == pixels
                            && session->requestedAppearance().fields().value("line_spacing").toInt()
                                    == spacing,
                    "A queued partial edit lost an earlier pending request");
            QJsonObject persisted;
            session->persistentAppearance().restoreIn(persisted);
            require(session->displayedAppearance().renderId == displayed.renderId
                            && session->displayedAppearance().settings == displayed.settings
                            && session->image().cacheKey() == imageKey
                            && appearance::same(persisted, displayed.settings.fields()),
                    "An unfinished request changed displayed or checkpoint appearance");
            opened.exec();
            require(session->displayedAppearance().renderId != displayed.renderId
                            && session->displayedAppearance().settings
                                    == session->requestedAppearance()
                            && session->fontSize() == pixels && session->spacing() == spacing,
                    "A completed frame did not publish its requested appearance");
            session->requestAppearance(displayed.settings);
            opened.exec();
            require(session->displayedAppearance().settings == displayed.settings,
                    "Replacing the complete appearance did not restore the captured snapshot");
            session->updated = {};
        }
        replaceSearchInCallback(*session);
        ReaderMarkupRequest previewMarkup;
        {
            const auto rawImage = session->image();
            const auto emptyGeneration = session->markupGeneration();
            require(session->setMarkup({}) == emptyGeneration,
                    "Unchanged empty markup changed generation");
            bool completed = false, accepted = false;
            session->captureMarkup([&](bool ready) {
                completed = true;
                accepted = ready;
            });
            require(completed && accepted && session->markup().resolvedRanges == 0,
                    "Empty markup must complete without a worker job");
            require(session->image().cacheKey() == rawImage.cacheKey(),
                    "Markup capture rerendered raw pixels");
            QVector<SearchHit> hits;
            completed = false;
            session->search("reader", [&](SearchBatch batch) {
                hits += batch.hits;
                if (batch.done) {
                    completed = true;
                    opened.quit();
                }
            });
            if (!completed) {
                opened.exec();
            }
            require(hits.size() > 1, "Markup fixture needs source ranges on several pages");
            ReaderMarkupRequest request;
            request.saved.append({ hits.first().start, hits.last().end, "blue" });
            request.draftStart = hits.first().start;
            request.draftEnd = hits.last().end;
            previewMarkup = request;
            const auto generation = session->setMarkup(request);
            require(generation > emptyGeneration && session->setMarkup(request) == generation,
                    "Markup snapshot must change generation only when its content changes");
            auto invalid = request;
            invalid.draftStart = QString(4097, 'x');
            require(session->setMarkup(invalid) == generation,
                    "Oversized source anchor changed markup");
            invalid = request;
            invalid.saved.first().end.clear();
            require(session->setMarkup(invalid) == generation,
                    "A changed range with a missing endpoint replaced the saved markup");
            invalid = request;
            invalid.saved.resize(2001);
            require(session->setMarkup(invalid) == generation,
                    "Oversized saved range set changed markup");
            auto capture = [&] {
                completed = false;
                accepted = false;
                session->captureMarkup([&](bool ready) {
                    completed = true;
                    accepted = ready;
                    opened.quit();
                });
                if (!completed) {
                    opened.exec();
                }
                return accepted;
            };
            require(capture(), "Could not capture current-page markup");
            require(session->markup().request == request
                            && session->markup().generation == generation
                            && session->markup().imageKey == rawImage.cacheKey()
                            && session->markup().resolvedRanges == 2,
                    "Markup did not belong to the exact image/request or resolved ranges twice");
            require(!session->markup().saved.first().rectangles.isEmpty()
                            && !session->markup().draft.rectangles.isEmpty(),
                    "Current visible saved and draft markup must both be captured");
            const auto savedRanges = session->markup().request.saved;
            request.draftEnd = hits.first().end;
            require(session->setMarkup(request) != generation && capture()
                            && session->markup().request.draftEnd == request.draftEnd
                            && session->markup().request.saved.constData()
                                    == savedRanges.constData(),
                    "Moving a draft replaced the unchanged saved ranges");
            int callbacks = 0;
            bool staleAccepted = true, latestAccepted = false;
            session->captureMarkup([&](bool ready) {
                staleAccepted = ready;
                if (++callbacks == 2)
                    opened.quit();
            });
            request.draftEnd = previewMarkup.draftEnd;
            request.saved.first().color = "pink";
            session->setMarkup(request);
            session->captureMarkup([&](bool ready) {
                latestAccepted = ready;
                if (++callbacks == 2)
                    opened.quit();
            });
            if (callbacks != 2) {
                opened.exec();
            }
            require(!staleAccepted && latestAccepted && session->markup().request == request,
                    "An obsolete markup capture replaced the latest request or lost its completion");
            session->updated = [&] {
                if (!session->busy())
                    opened.quit();
            };
            require(session->turn(1), "Could not turn an atomically marked page");
            opened.exec();
            require(session->markup().request == request
                            && session->markup().imageKey == session->image().cacheKey()
                            && session->markup().generation == session->markupGeneration()
                            && session->markup().resolvedRanges == 2,
                    "Page-turn frame published without matching complete markup");
            require(session->go(0), "Could not restore first page after markup turn");
            opened.exec();
            ReaderMarkupRequest elsewhere;
            elsewhere.saved.append({ hits.last().start, hits.last().end, "gray" });
            session->setMarkup(elsewhere);
            require(capture() && session->markup().resolvedRanges == 0,
                    "An unmarked destination resolved off-page geometry");
            require(session->markup().saved.isEmpty(),
                    "Off-page source range fabricated visible geometry");
            auto appearance = session->state();
            session->setMarkup(request);
            auto changed = appearance;
            changed["font_pixels"] = appearance.value("font_pixels").toInt() + 4;
            session->editAppearance(kobalt::appearance::Patch(changed));
            opened.exec();
            require(session->markup().request == request
                            && session->markup().imageKey == session->image().cacheKey(),
                    "Reflow published geometry from an earlier image");
            session->setMarkup({});
            session->editAppearance(kobalt::appearance::Patch(appearance));
            opened.exec();
            require(session->markup().resolvedRanges == 0,
                    "Cleared markup queued visible geometry after reflow");
            session->updated = {};
        }
        // The comparison status must not depend on how strings are displayed.
        for (const bool keys : { false, true }) {
            strings::showKeys(keys);
            PositionComparison located;
            session->compareNativePosition("any", [&](PositionComparison result) {
                located = result;
                opened.quit();
            });
            opened.exec();
            require(located.status == PositionComparison::Status::Compared && located.direction == 0
                            && located.error.isEmpty(),
                    "A position the codec places was not compared");
            // A layout change accepted in the same GUI turn makes the reply stale.
            PositionComparison stale;
            bool staleFinished = false;
            session->compareNativePosition("any", [&](PositionComparison result) {
                stale = result;
                staleFinished = true;
                opened.quit();
            });
            require(session->style(session->fontSize() + 1, session->spacing()),
                    "Could not change the layout during a comparison");
            opened.exec();
            require(staleFinished && stale.status == PositionComparison::Status::Stale,
                    "A comparison across a layout change was not reported as stale");
            QEventLoop settled;
            session->updated = [&] {
                if (!session->busy())
                    settled.quit();
            };
            if (session->busy())
                settled.exec();
            session->updated = {};
        }
        strings::showKeys(false);
        const int smallest = quarterPointPixels(minimumQuarterPoints);
        QEventLoop rendered;
        session->updated = [&] {
            if (!session->busy())
                rendered.quit();
        };
        require(session->style(smallest, 120, QString(), 0),
                "A valid 5pt size on a 212ppi display was refused");
        rendered.exec();
        require(session->error().isEmpty() && session->fontSize() == smallest
                        && !session->image().isNull(),
                "The session did not render the selected small font");
        QVector<RenderProgress> renderReports;
        session->renderProgressChanged = [&] { renderReports.append(session->renderProgress()); };
        require(session->style(smallest + 1, 120, QString(), 0), "Cannot start progress relayout");
        const auto firstRender = session->renderProgress();
        require(firstRender.active && firstRender.reason == RenderReason::Appearance
                        && firstRender.elapsedMilliseconds >= 0,
                "Appearance request did not start its progress clock");
        require(session->style(smallest + 2, 120, QString(), 0),
                "Cannot replace progress relayout");
        const auto latestRender = session->renderProgress();
        require(latestRender.active && latestRender.revision > firstRender.revision
                        && latestRender.percent == 0,
                "A newer appearance request reused progress from the old request");
        renderReports.clear();
        rendered.exec();
        bool formatted = false;
        int overall = 0;
        for (const auto &report : renderReports) {
            if (!report.active)
                continue;
            require(report.revision == latestRender.revision && report.percent >= 0
                            && report.percent <= 100,
                    "Stale relayout progress reached the replacement job");
            require(report.overallPercent() >= overall && report.overallPercent() < 100,
                    "Relayout progress moved backwards at a phase boundary");
            overall = report.overallPercent();
            formatted |= report.stage == OpeningStage::Pages;
        }
        require(formatted && !session->renderProgress().active,
                "Completed relayout lost formatting progress or kept its progress active");
        RenderProgress pagination;
        pagination.stage = OpeningStage::Styles;
        pagination.percent = 100;
        require(pagination.overallPercent() == 10, "Styles used the pagination share");
        pagination.stage = OpeningStage::Pages;
        pagination.percent = 50;
        require(pagination.overallPercent() == 54, "Pagination has the wrong share of progress");
        auto bionicSettings = session->state();
        const auto applyBionic = [&](const QString &mode) {
            bionicSettings["bold_reading"] = mode;
            session->editAppearance(kobalt::appearance::Patch(bionicSettings));
        };
        applyBionic("bold");
        require(session->renderProgress().reason == RenderReason::EnableBionic,
                "Bionic enabling lost its relayout reason");
        applyBionic("off");
        require(session->renderProgress().reason == RenderReason::DisableBionic,
                "Disabling bionic before enabling completes reused the enabling reason");
        rendered.exec();
        applyBionic("bold");
        rendered.exec();
        applyBionic("off");
        require(session->renderProgress().reason == RenderReason::DisableBionic,
                "Bionic disabling lost its relayout reason");
        rendered.exec();
        require(session->style(smallest, 120, QString(), 0),
                "Cannot restore text after progress relayout");
        rendered.exec();
        const int maximumMargin = readingPixels(session->marginLimit());
        require(!session->style(minimumFontPixels() - 1, 120, QString(), 0)
                        && !session->style(maximumFontPixels() + 1, 120, QString(), 0)
                        && !session->style(smallest, 120, QString(), maximumMargin + 1)
                        && !session->setVerticalMargins(maximumMargin + 1),
                "Session accepted settings outside this display's limits");
        const int previousVertical = session->topMargin();
        require(session->setVerticalMargins(maximumMargin),
                "Cannot select the largest vertical margin");
        rendered.exec();
        require(session->error().isEmpty() && session->topMargin() == maximumMargin
                        && session->bottomMargin() == maximumMargin,
                "The session lost the largest vertical margin");
        require(session->setVerticalMargins(previousVertical), "Cannot restore vertical margins");
        rendered.exec();
        require(session->style(smallest, 140, QString(), maximumMargin),
                "Small text prevented later spacing and margin changes");
        rendered.exec();
        require(session->error().isEmpty() && session->spacing() == 140
                        && session->margin() == maximumMargin,
                "The session lost the later typography changes");
        // Turns must keep applied appearance, but a viewport or pending
        // settings change must still reach the worker without a menu.
        const auto appearanceBeforeTurn = session->state();
        require(session->go(1), "Could not turn after changing typography");
        require(!session->renderProgress().active,
                "An ordinary page jump started appearance progress");
        rendered.exec();
        require(session->page() == 1 && appearance::same(appearanceBeforeTurn, session->state()),
                "An ordinary turn changed appearance");
        const auto rotationAnchor = session->state().value("position");
        const auto portraitImage = session->image();
        session->resize(QSize(900, 758));
        require(session->renderProgress().active
                        && session->renderProgress().reason == RenderReason::PageLayout,
                "Viewport resize did not start layout progress");
        rendered.exec();
        require(session->error().isEmpty() && session->image().size() == QSize(900, 758),
                "A viewport change without a menu reused the old layout");
        const auto landscapeImage = session->image();
        const bool expectChapter = renderingMode::effective(renderingMode::Mode::Hybrid)
                != renderingMode::Mode::Accurate;
        for (const auto size : { QSize(758, 900), QSize(900, 758) }) {
            renderReports.clear();
            session->resize(size);
            rendered.exec();
            require(session->error().isEmpty() && session->state()["position"] == rotationAnchor,
                    "A cached session rotation lost its source position");
            // On rotation Hybrid returns to the chapter. Rebuilding its slice can
            // report Pages. Accurate reuses the whole book's alternate layout.
            const bool chapter = !session->state()["slice_start"].toString().isEmpty();
            require(chapter == expectChapter,
                    "Rotation used the wrong layout for the selected rendering mode");
            if (chapter) {
                require(session->state()["continues_after"].toBool(),
                        "Rotating the first chapter paginated to the end of the book");
            } else {
                for (const auto &report : renderReports)
                    require(!report.active || report.stage != OpeningStage::Pages,
                            "A cached Accurate rotation paginated the whole book");
            }
            require(session->image()
                            == (size.width() < size.height() ? portraitImage : landscapeImage),
                    "A cached session rotation changed page pixels");
        }
        session->editAppearance(kobalt::appearance::Patch(
                kobalt::qt::object({ { "font_face", "missing-performance-test-font" } })));
        rendered.exec();
        require(!session->error().isEmpty() && !session->renderProgress().active,
                "Rejected appearance bypassed validation or kept its progress active");
        session->renderProgressChanged = {};
        require(session->go(2), "Could not turn after rejected appearance");
        rendered.exec();
        require(session->error().isEmpty() && session->page() == 2
                        && appearance::same(appearanceBeforeTurn, session->state()),
                "Rejected settings leaked into the next turn");
        // Submit the burst before delivering any GUI completions, so the
        // active turn and its one pending slot are exercised deterministically.
        require(session->pages() > 5, "Burst fixture has too few pages");
        require(session->go(2), "Cannot reach burst starting page");
        rendered.exec();
        const auto burstStart = session->state()["position"].toString();
        QVector<int> turnFrames;
        std::function<void()> checkBurstCompletion;
        const auto recordTurn = [&] {
            if (!session->busy()) {
                turnFrames.append(session->page());
                // Check the deliberate idle gap before buffered dispatch is queued.
                if (checkBurstCompletion)
                    checkBurstCompletion();
            }
        };
        session->updated = recordTurn;
        const auto finishBurst = [&](const std::function<bool()> &completed) {
            if (!session->busy() && completed())
                return;
            QEventLoop idle;
            QTimer poll, deadline;
            poll.setInterval(10);
            deadline.setSingleShot(true);
            bool expired = false;
            checkBurstCompletion = [&] {
                if (!session->busy() && completed())
                    idle.quit();
            };
            QObject::connect(&poll, &QTimer::timeout, &idle, [&] { checkBurstCompletion(); });
            QObject::connect(&deadline, &QTimer::timeout, &idle, [&] {
                expired = true;
                idle.quit();
            });
            poll.start();
            deadline.start(10000);
            idle.exec();
            checkBurstCompletion = {};
            require(!expired,
                    "Buffered turn did not reach its expected completion within ten seconds");
        };
        require(!session->turn(0) && !session->turn(2),
                "Session accepted an invalid turn direction");
        require(session->turn(1), "First burst turn was refused");
        for (int i = 0; i < 1000; ++i)
            require(session->turn(1), "A buffered burst turn was refused");
        require(session->page() == 2 && session->busy(),
                "Burst changed the GUI frame before its completion");
        finishBurst([&] { return turnFrames.size() >= 2; });
        require(session->page() == 4 && turnFrames == QVector<int>({ 3, 4 }),
                "A burst skipped the first frame or kept more than one pending turn");
        turnFrames.clear();
        require(session->turn(1) && session->turn(1) && session->turn(-1),
                "Cannot reverse a pending turn");
        finishBurst([&] { return turnFrames.size() >= 2; });
        require(session->page() == 4 && turnFrames == QVector<int>({ 5, 4 }),
                "The latest pending direction did not replace the earlier direction");
        turnFrames.clear();
        bool cancelledFromFrame = false;
        session->updated = [&] {
            if (!session->busy()) {
                turnFrames.append(session->page());
                if (!cancelledFromFrame) {
                    cancelledFromFrame = true;
                    session->cancelPendingTurn();
                }
            }
        };
        require(session->turn(1) && session->turn(1), "Cannot queue callback cancellation turn");
        finishBurst([&] { return cancelledFromFrame && turnFrames.size() >= 1; });
        // Background work can publish the same page again. A turn that escaped
        // the cancellation would publish page 6.
        require(cancelledFromFrame && session->page() == 5 && !turnFrames.isEmpty()
                        && turnFrames.count(5) == turnFrames.size(),
                "A frame callback could not cancel the pending turn before dispatch");
        session->updated = [&] {
            if (!session->busy())
                rendered.quit();
        };
        require(session->go(1), "Cannot reach first-page boundary");
        rendered.exec();
        int boundary = 0, boundaryCalls = 0;
        session->turnBoundary = [&](int direction) {
            boundary = direction;
            ++boundaryCalls;
        };
        session->updated = {};
        require(session->turn(-1) && session->turn(-1), "Cannot buffer a first-page turn");
        finishBurst([&] { return boundaryCalls > 0; });
        require(session->page() == 0 && boundary == -1 && boundaryCalls == 1 && !session->turn(-1),
                "A buffered backward boundary moved past the first page or reported twice");
        session->updated = [&] {
            if (!session->busy())
                rendered.quit();
        };
        {
            // Hybrid can adopt the whole book between turns. Use source positions
            // from two separate turns across the same boundary in a whole book.
            ReaderSession reference(test::readerFonts(), test::readerPlaceholder());
            auto access = std::make_shared<SourceLease>();
            auto settings = session->state();
            settings["fingerprint"] = QString::fromLatin1(session->sourceHash());
            settings["koblaze_first_spine_item"] = -1;
            reference.open({ path,
                             path,
                             session->image().size(),
                             settings,
                             {},
                             access,
                             localResourceFactory(path, access) },
                           [&](OpeningResult result) {
                               require(result.ready(), qPrintable(openingMessage(result)));
                               opened.quit();
                           });
            opened.exec();
            QEventLoop frame;
            reference.updated = [&] {
                if (!reference.busy())
                    frame.quit();
            };
            require(!reference.state().contains("book_fraction") && reference.goToChapter(1),
                    "Cannot open the second chapter in the whole-book reference");
            frame.exec();
            const int nextChapterPage = reference.page();
            const auto step = [&](int direction) {
                require(reference.turn(direction), "Cannot turn across the reference boundary");
                frame.exec();
                return reference.state().value("position").toString();
            };
            step(-1);
            const auto before = step(-1);
            QVector<TurnPage> pages{ TurnPage(reference) };
            QStringList expected;
            for (int i = 0; i < 2; ++i) {
                expected.append(step(1));
                pages.append(TurnPage(reference));
            }
            require(!before.isEmpty() && before != expected.first()
                            && expected.first() != expected.last()
                            && reference.page() == nextChapterPage,
                    "Separate turns did not reach the first page of the second chapter");
            require(session->goTo(before), "Cannot position the buffered-turn fixture");
            rendered.exec();
            require(session->state().value("position") == before,
                    "Buffered and separate turns must start at the same passage");
            QStringList shown;
            boundaryCalls = 0;
            session->updated = [&] {
                if (!session->busy()) {
                    shown.append(session->state().value("position").toString());
                    // Finish on the second turn as recordTurn does above.
                    // Waiting for the poll can also collect a pagination
                    // update for the same passage in Hybrid mode.
                    if (checkBurstCompletion)
                        checkBurstCompletion();
                }
            };
            require(session->turn(1) && session->turn(1), "Cannot buffer a cross-chapter turn");
            finishBurst([&] { return shown.size() >= 2; });
            require(shown == expected && boundaryCalls == 0,
                    "Buffered turns did not display both passages across the chapter boundary");
            seededTurnBursts(*session, pages);
            require(boundaryCalls == 0,
                    "A turn inside the reference pages reported a book boundary");
            session->updated = [&] {
                if (!session->busy())
                    rendered.quit();
            };
            reference.updated = {};
        }
        require(session->goToFraction(1), "Cannot reach the end of the book");
        rendered.exec();
        require(!session->continuesAfter() && session->nextPage() == session->page(),
                "End-of-book fixture has another page");
        require(session->turn(-1), "Cannot reach the book's penultimate page");
        rendered.exec();
        session->updated = {};
        boundary = 0;
        boundaryCalls = 0;
        require(session->turn(1) && session->turn(1), "Cannot buffer a final-page turn");
        finishBurst([&] { return boundaryCalls > 0; });
        require(session->nextPage() == session->page() && boundary == 1 && boundaryCalls == 1,
                "A buffered forward boundary did not report the explicit finish request once");
        session->turnBoundary = {};
        session->updated = [&] {
            if (!session->busy())
                rendered.quit();
        };
        require(session->goTo(burstStart), "Cannot restore page after boundary tests");
        require(!session->canTurn() && !session->turn(1), "A jump accepted a pending page turn");
        rendered.exec();
        require(session->turn(1) && session->turn(1),
                "Cannot queue before settings supersede a turn");
        session->setDarkMode(!session->state().value("dark_mode").toBool());
        require(!session->canTurn() && !session->turn(1),
                "A layout change accepted a pending page turn");
        rendered.exec();
        finishBurst([&] { return session->page() == 3; });
        require(session->page() == 3, "A pending turn survived a settings request");
        session->updated = {};
        auto saved = session->state();
        saved["fingerprint"] = QString::fromLatin1(session->sourceHash());
        auto retained = session->retained();
        require(bool(retained), "Readable session did not retain its layout");
        require(retained->syncFilenameDigest() == session->syncFilenameDigest(),
                "Retaining a session preserves filename identity");
        QEventLoop drained;
        ReaderSession::drain([&] { drained.quit(); });
        drained.exec();
        require(session->image().isNull(), "A retired facade kept its page image");
        session.reset();
        ReaderSession::drain([&] { drained.quit(); });
        drained.exec();
        require(lease->revoked(), "Retiring a session kept its old source active");
        const auto previousPort = server.serverPort();
        server.close();
        require(server.listen(QHostAddress::LocalHost), "Could not create fresh endpoint");
        Q_UNUSED(previousPort);
        lease = std::make_shared<SourceLease>();
        session = std::move(retained);
        OpenRequest renamedRequest{ path,
                                    path,
                                    QSize(758, 900),
                                    saved,
                                    {},
                                    lease,
                                    nativeResourceFactory(path, server.serverPort(), lease),
                                    secondPositions };
        renamedRequest.syncFilename = "Original book.epub";
        QVector<int> retainedCapture;
        session->open(
                std::move(renamedRequest),
                [&](OpeningResult result) {
                    require(result.ready(), qPrintable(openingMessage(result)));
                    opened.quit();
                },
                [&](OpeningStage stage, int percent) {
                    if (stage == OpeningStage::Ready)
                        retainedCapture.append(percent);
                });
        opened.exec();
        require(retainedCapture == QVector<int>({ 0, 100 }),
                "A retained book must announce first-page capture before completion");
        require(session->syncFilenameDigest() == kosync::filenameDigest("Original book.epub"),
                "A materialized archive uses its supplied original filename");
        require(!session->image().isNull() && session->spacing() == 140
                        && session->margin() == maximumMargin,
                "Retained reopen through fresh access lost the readable layout");
        auto preview =
                std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
        const auto previewGeneration = session->setMarkup(previewMarkup);
        preview->openPreview(*session, QSize(758, 900), [&](QString error) {
            require(error.isEmpty(), qPrintable(error));
            opened.quit();
        });
        opened.exec();
        require(!preview->image().isNull(),
                "Reopened preview could not read through the new lease");
        require(preview->markup().request == previewMarkup
                        && preview->markup().generation == previewGeneration
                        && preview->markup().imageKey == preview->image().cacheKey(),
                "The first appearance preview frame lost the reopened book's markup");
        require(preview->cachedPages() == 1, "A settings preview rendered unused neighbour pages");
        coldFontPreview(*session, *preview, QSize(758, 900));
        preview->updated = [&] {
            if (!preview->busy())
                rendered.quit();
        };
        require(preview->setWeight(preview->weight() == 0 ? 1 : 0),
                "Could not change preview weight");
        rendered.exec();
        QEventLoop previewDrained;
        ReaderSession::drain([&] { previewDrained.quit(); });
        previewDrained.exec();
        require(preview->cachedPages() == 1,
                "Updating a settings preview rendered unused neighbours");
        preview->updated = {};
        preview->nativePosition([&](QString location, QString error) {
            require(error.isEmpty() && location.startsWith("second:"),
                    "Retained/preview facade kept its old host codec");
            opened.quit();
        });
        opened.exec();

        // A preview can outlive its window while the next opening is queued.
        // Its source must stay separate from the newly authorized reader.
        const int previousBookPages = session->bookPages();
        const auto previousImage = session->image();
        require(previousBookPages > 0 && !previousImage.isNull(),
                "Live preview has no readable book");
        auto previewSaved = session->state();
        previewSaved["fingerprint"] = QString::fromLatin1(session->sourceHash());
        const auto previewLease = lease;
        retained = session->retained();
        require(bool(retained), "A live preview prevented retaining its reader");
        session.reset();
        ReaderSession::drain([&] { drained.quit(); });
        drained.exec();
        require(previewLease->revoked(), "Retiring the preview's reader left old access active");
        lease = std::make_shared<SourceLease>();
        session = std::move(retained);
        OpenRequest unnamedRequest{ path,
                                    path,
                                    QSize(758, 900),
                                    previewSaved,
                                    {},
                                    lease,
                                    nativeResourceFactory(path, server.serverPort(), lease),
                                    secondPositions };
        unnamedRequest.syncFilename = QStringLiteral("");
        session->open(
                std::move(unnamedRequest),
                [&](OpeningResult result) {
                    require(result.ready(), qPrintable(openingMessage(result)));
                    opened.quit();
                },
                {}, {}, [] { require(false, "A held preview allowed its source to be rebound"); });
        opened.exec();
        require(session->syncFilenameDigest().isEmpty() && session->syncDigest().size() == 32,
                "A missing source name disables filename matching without affecting binary identity");
        require(session->bookPages() == previousBookPages
                        && session->state()["position"] == previewSaved["position"]
                        && session->image() == previousImage && session->error().isEmpty(),
                "Reopening with a live old preview lost the readable document");
        preview.reset();
        ReaderSession::drain([&] { drained.quit(); });
        drained.exec();
        require(!lease->revoked(), "Closing a preview revoked its parent's source");

        {
            const auto colorPath = QFileInfo(path).absolutePath() + "/later-images.epub";
            auto imageLease = std::make_shared<SourceLease>();
            auto resourceOwner = std::make_shared<int>(0);
            std::weak_ptr<int> resourceLifetime = resourceOwner;
            // Resolve the pages before the image in another session so seeking
            // the image does not warm the cache of the reader under test.
            QStringList beforeImage;
            {
                ReaderSession reference(test::readerFonts(), test::readerPlaceholder());
                auto access = std::make_shared<SourceLease>();
                reference.open({ colorPath,
                                 colorPath,
                                 QSize(758, 900),
                                 {},
                                 {},
                                 access,
                                 trackedResourceFactory(colorPath, access, resourceOwner) },
                               [&](OpeningResult result) {
                                   require(result.ready(), qPrintable(openingMessage(result)));
                                   opened.quit();
                               });
                opened.exec();
                reference.updated = [&] {
                    if (!reference.busy())
                        rendered.quit();
                };
                require(reference.chapters().size() == 3
                                && reference.goTo(reference.chapters()[1].position),
                        "Cannot find the chapter containing the deferred image");
                rendered.exec();
                beforeImage.append(reference.state()["position"].toString());
                for (int step = 1; step <= 3; ++step) {
                    require(reference.turn(-1), "The deferred image has too few preceding pages");
                    rendered.exec();
                    beforeImage.append(reference.state()["position"].toString());
                }
            }
            for (const bool image : { false, true }) {
                ReaderSession idle(test::readerFonts(), test::readerPlaceholder());
                auto access = std::make_shared<SourceLease>();
                idle.open({ colorPath,
                            colorPath,
                            QSize(758, 900),
                            {},
                            {},
                            access,
                            trackedResourceFactory(colorPath, access, resourceOwner) },
                          [&](OpeningResult result) {
                              require(result.ready(), qPrintable(openingMessage(result)));
                              opened.quit();
                          });
                opened.exec();
                idle.updated = [&] {
                    if (!idle.busy())
                        rendered.quit();
                };
                require(idle.goTo(beforeImage[image ? 0 : 3]),
                        "Cannot show the idle work test page");
                rendered.exec();
                const auto key = idle.image().cacheKey();
                const auto stats = idle.resourceStats();
                const int cached = idle.cachedPages();
                require((stats.value("pending_images").toInt() > 0) == image,
                        "The idle work test has unexpected deferred images");
                // Finish the worker job while its GUI delivery is still queued.
                QSemaphore done;
                qt::invoke(engineWorker(), [&] { done.release(); }, Qt::QueuedConnection);
                require(done.tryAcquire(1, 5000), "Idle work did not finish");
                access->revoke();
                bool delivered = false;
                idle.updated = idle.idle = [&] { delivered = true; };
                ReaderSession::drain([&] { drained.quit(); });
                drained.exec();
                require(!delivered && idle.image().cacheKey() == key
                                && idle.resourceStats() == stats && idle.cachedPages() == cached,
                        "An ended source published an idle image or neighbouring pages");
            }
            {
                ReaderSession retry(test::readerFonts(), test::readerPlaceholder());
                const auto access = std::make_shared<SourceLease>();
                const auto source = trackedResourceFactory(colorPath, access, resourceOwner);
                const auto attempts = std::make_shared<std::atomic_int>(0);
                ResourceFactory failing = [source,
                                           attempts](const QMap<QString, qint64> &sizes,
                                                     const QString &font,
                                                     std::shared_ptr<std::atomic_bool> rejected) {
                    auto cache = source(sizes, font, rejected);
                    cache->setImageLoader([attempts](const QString &, const ResourceCache::Sink &,
                                                     QString *error, QImage &pixels,
                                                     const ResourceCache::Transfer &request) {
                        const int count = ++*attempts;
                        require(request.timeoutMs == 5000 * count, "Wrong image retry deadline");
                        if (count == 1) {
                            *error = "Synthetic image timeout";
                            return false;
                        }
                        pixels = QImage(64, 80, QImage::Format_RGB32);
                        pixels.fill(Qt::red);
                        return true;
                    });
                    return cache;
                };
                retry.open({ colorPath, colorPath, QSize(758, 900), {}, {}, access, failing },
                           [&](OpeningResult result) {
                               require(result.ready(), qPrintable(openingMessage(result)));
                               opened.quit();
                           });
                opened.exec();
                QEventLoop finished;
                bool failed = false, loadingAgain = false, recovered = false;
                retry.updated = [&] {
                    if (retry.busy())
                        return;
                    const auto regions = pagePlaceholders(retry.image());
                    if (!regions.isEmpty() && regions.first().failedResource >= 0 && !failed) {
                        failed = true;
                        retry.retryImage(regions.first().failedResource);
                    } else if (failed && !regions.isEmpty() && regions.first().failedResource < 0) {
                        loadingAgain = true;
                    } else if (loadingAgain && regions.isEmpty()) {
                        recovered = true;
                        finished.quit();
                    }
                };
                require(retry.goTo(beforeImage.first()), "Cannot jump to the failed image");
                QTimer::singleShot(10000, &finished, &QEventLoop::quit);
                finished.exec();
                retry.updated = {};
                require(recovered && attempts->load() == 2 && retry.error().isEmpty()
                                && retry.resourceStats().value("image_error").toString().isEmpty(),
                        "Retry did not publish loading and then replace the failed image once");
            }
            auto images = trackedResourceFactory(colorPath, imageLease, resourceOwner);
            auto illustrated =
                    std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
            illustrated->open({ colorPath, colorPath, QSize(758, 900), {}, {}, imageLease, images },
                              [&](OpeningResult result) {
                                  require(result.ready(), qPrintable(openingMessage(result)));
                                  opened.quit();
                              });
            opened.exec();
            require(illustrated->resourceStats().value("ready_images").toInt() == 0,
                    "Neighbour image regression loaded the future image during opening");
            illustrated->updated = [&] {
                if (!illustrated->busy())
                    rendered.quit();
            };
            require(illustrated->goTo(beforeImage[2]),
                    "Cannot jump before the illustrated chapter");
            rendered.exec();
            ReaderSession::drain([&] { drained.quit(); });
            drained.exec();
            require(illustrated->resourceStats().value("ready_images").toInt() == 0,
                    "Neighbour image regression reached the image too early");
            illustrated->updated = [&] {
                if (illustrated->busy())
                    return;
                // Cancel after the frame callback returns, with the pending
                // dispatch already scheduled and idle image work postponed.
                QTimer::singleShot(0, illustrated.get(), [&] { illustrated->cancelPendingTurn(); });
                rendered.quit();
            };
            require(illustrated->turn(1) && illustrated->turn(1),
                    "Cannot buffer a turn beside the future image");
            rendered.exec();
            illustrated->updated = {};
            QEventLoop loaded;
            QTimer poll;
            QObject::connect(&poll, &QTimer::timeout, &loaded, [&] {
                const auto stats = illustrated->resourceStats();
                if (!illustrated->busy() && stats.value("pending_images").toInt() == 0
                    && stats.value("ready_images").toInt() > 0 && illustrated->cachedPages() > 1)
                    loaded.quit();
            });
            poll.start(10);
            loaded.exec();
            poll.stop();
            require(illustrated->state()["position"].toString() == beforeImage[1],
                    "Cancelled image-page turn still ran");
            require(illustrated->cachedPages() > 1,
                    "Cancelling a scheduled turn did not resume deferred images and neighbours");
            images = {};
            resourceOwner.reset();
            require(illustrated->turn(1) && illustrated->turn(1),
                    "Could not queue a burst before closing");
            illustrated.reset();
            ReaderSession::drain([&] {
                require(resourceLifetime.expired(),
                        "A queued GUI frame kept resources alive after draining the worker");
                drained.quit();
            });
            drained.exec();
        }

        saved = session->state();
        saved["fingerprint"] = QString::fromLatin1(session->sourceHash());
        retained = session->retained();
        session.reset();
        ReaderSession::drain([&] { drained.quit(); });
        drained.exec();
        require(bool(retained), "Second retained candidate missing");
        session = std::move(retained);
        lease = std::make_shared<SourceLease>();
        ResourceFactory denied = [lease](const QMap<QString, qint64> &sizes, const QString &,
                                         std::shared_ptr<std::atomic_bool>) {
            return std::make_shared<ResourceCache>(
                    sizes.keys(),
                    ResourceCache::Access{ [](const QString &, const ResourceCache::Sink &,
                                              QString *) { return false; },
                                           [lease] { return lease->revoked(); },
                                           {},
                                           {} });
        };
        bool deniedFinished = false;
        session->open({ path, path, QSize(758, 900), saved, {}, lease, denied },
                      [&](OpeningResult result) {
                          require(!result.ready(), "Denied fresh access reused retained text");
                          deniedFinished = true;
                          opened.quit();
                      });
        opened.exec();
        require(deniedFinished && session->image().isNull(),
                "Failed fresh probe published an old frame");

        // Ready progress is queued immediately before the opening completion.
        // Start another opening there, then deliver the old queued completion.
        bool replacementStarted = false, staleFinished = false, replacementFinished = false;
        lease = std::make_shared<SourceLease>();
        session->open(
                { path,
                  path,
                  QSize(758, 900),
                  {},
                  {},
                  lease,
                  nativeResourceFactory(path, server.serverPort(), lease) },
                [&](OpeningResult) { staleFinished = true; },
                [&](OpeningStage stage, int percent) {
                    if (replacementStarted || stage != OpeningStage::Ready || percent != 100)
                        return;
                    replacementStarted = true;
                    lease = std::make_shared<SourceLease>();
                    session->open({ path,
                                    path,
                                    QSize(758, 900),
                                    {},
                                    {},
                                    lease,
                                    nativeResourceFactory(path, server.serverPort(), lease) },
                                  [&](OpeningResult result) {
                                      require(result.ready(), qPrintable(openingMessage(result)));
                                      replacementFinished = true;
                                      opened.quit();
                                  });
                });
        opened.exec();
        require(replacementStarted && replacementFinished && !staleFinished
                        && !session->image().isNull(),
                "Old queued opening completion reached a newer source generation");
        for (const bool hostRevokes : { false, true }) {
            ReaderSession metadata(test::readerFonts(), test::readerPlaceholder());
            auto access = std::make_shared<SourceLease>();
            metadata.open({ path,
                            path,
                            QSize(758, 900),
                            {},
                            {},
                            access,
                            localResourceFactory(path, access),
                            firstPositions },
                          [&](OpeningResult result) {
                              require(result.ready(), qPrintable(openingMessage(result)));
                              opened.quit();
                          });
            opened.exec();
            require(metadata.go(2), "Cannot open the text for a pending selection");
            metadata.updated = [&] {
                if (!metadata.busy())
                    opened.quit();
            };
            opened.exec();
            metadata.updated = {};
            AnnotationPageEdges live;
            metadata.annotationPageEdges([&](AnnotationPageEdges edges) {
                live = edges;
                opened.quit();
            });
            opened.exec();
            require(!live.first.rectangles.isEmpty() && !live.last.end.isEmpty(),
                    "Expected selectable text on the displayed page");
            TextRange selected;
            metadata.annotationRange(live.first.start, live.first.end, live.last.start,
                                     live.last.end, [&](TextRange range) {
                                         selected = std::move(range);
                                         opened.quit();
                                     });
            opened.exec();
            require(!selected.text.isEmpty(),
                    "The live selection must resolve before cancellation");
            bool comparisonStale = false;
            metadata.compareNativePosition(live.last.end, [&](PositionComparison comparison) {
                comparisonStale = comparison.status == PositionComparison::Status::Stale;
            });
            int emptyReplies = 0;
            metadata.annotationPageEdges(
                    [&](AnnotationPageEdges edges) { emptyReplies += edges.first.text.isEmpty(); });
            metadata.annotationRange(
                    live.first.start, live.first.end, live.last.start, live.last.end,
                    [&](TextRange range) { emptyReplies += range.text.isEmpty(); });
            metadata.annotationTokenAt(
                    live.first.rectangles.first().center(),
                    [&](AnnotationToken token) { emptyReplies += token.text.isEmpty(); });
            if (hostRevokes)
                access->revoke();
            else
                metadata.cancelSource();
            ReaderSession::drain([&] { drained.quit(); });
            drained.exec();
            require(comparisonStale, "An ended source compared a native reading position");
            require(emptyReplies == 3, "An ended source returned a pending text selection");
        }
        // A source can end while the worker draws its next frame. A host may revoke
        // the lease directly, without notifying the facade first.
        enum class Pending { Font, Rotation, Turn };
        for (const bool hostRevokes : { false, true }) {
            for (const auto request : { Pending::Font, Pending::Rotation, Pending::Turn }) {
                ReaderSession cancelled(test::readerFonts(), test::readerPlaceholder());
                auto access = std::make_shared<SourceLease>();
                cancelled.open({ path,
                                 path,
                                 QSize(758, 900),
                                 {},
                                 {},
                                 access,
                                 localResourceFactory(path, access) },
                               [&](OpeningResult result) {
                                   require(result.ready(), qPrintable(openingMessage(result)));
                                   opened.quit();
                               });
                opened.exec();
                const auto shown = cancelled.image().cacheKey();
                bool published = false;
                cancelled.updated = [&] { published = true; };
                if (request == Pending::Font)
                    cancelled.editAppearance(appearance::Patch(
                            qt::object({ { "font_pixels", cancelled.fontSize() + 2 } })));
                else if (request == Pending::Rotation)
                    cancelled.resize(QSize(900, 758));
                else
                    require(cancelled.turn(1), "Cannot start the pending turn");
                require(cancelled.busy()
                                && cancelled.renderProgress().active == (request != Pending::Turn),
                        "The requested render must be in progress");
                if (hostRevokes)
                    access->revoke();
                else {
                    cancelled.cancelSource();
                    require(!cancelled.renderProgress().active,
                            "Source cancellation kept relayout progress active");
                }
                ReaderSession::drain([&] { drained.quit(); });
                drained.exec();
                require(!published && !cancelled.busy() && !cancelled.renderProgress().active
                                && cancelled.image().cacheKey() == shown,
                        "An ended source published its pending layout or left progress active");
            }
        }
        {
            QTemporaryDir logs;
            require(logs.isValid(), "Cannot create native export diagnostics");
            initializeDiagnostics(logs.path());
            QJsonObject event;
            setDiagnosticObserver([&](const QJsonObject &entry) {
                if (entry.value("event") == "native-export-end")
                    event = entry;
            });
            session->nativePosition([&](QString location, QString error) {
                require(location.isEmpty() && !error.isEmpty(),
                        "A later codec-free opening inherited platform mapping");
                opened.quit();
            });
            opened.exec();
            setDiagnosticObserver({});
            require(event.value("failed").toBool()
                            && event.value("error_code")
                                    == "error.no_supported_native_reading_position",
                    "Native export omitted its failure code");
            require(flushDiagnostics(), "Cannot flush native export diagnostics");
        }
        for (const bool keys : { false, true }) {
            strings::showKeys(keys);
            PositionComparison unplaced;
            session->compareNativePosition("any", [&](PositionComparison result) {
                unplaced = result;
                opened.quit();
            });
            opened.exec();
            require(unplaced.status == PositionComparison::Status::Failed
                            && !unplaced.error.isEmpty(),
                    "A position without a codec was not reported as failed");
        }
        strings::showKeys(false);
        {
            native::ResourceServer publisherServer;
            require(publisherServer.open(
                            publisherPath,
                            [publisherPath] { return native::openPlainArchive(publisherPath); }),
                    "Cannot serve the non-linear fixture");
            auto absolute =
                    std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
            auto absoluteLease = std::make_shared<SourceLease>();
            absolute->open(
                    { publisherPath,
                      publisherPath,
                      QSize(758, 900),
                      {},
                      {},
                      absoluteLease,
                      nativeResourceFactory(publisherPath, publisherServer.port(), absoluteLease) },
                    [&](OpeningResult result) {
                        require(result.ready(), qPrintable(openingMessage(result)));
                        opened.quit();
                    });
            opened.exec();
            SearchHit hit;
            QEventLoop found;
            absolute->search("Nonlinearspine", [&](SearchBatch batch) {
                if (!batch.hits.isEmpty()) {
                    hit = batch.hits.first();
                    found.quit();
                } else if (batch.done)
                    found.quit();
            });
            found.exec();
            require(!hit.start.isEmpty(), "Non-linear fixture has no searchable passage");
            absolute->updated = [&] {
                if (!absolute->busy())
                    opened.quit();
            };
            const bool wholeBook = !absolute->continuesAfter();
            if (wholeBook)
                require(hit.page > 0 && hit.page < absolute->pages(),
                        "Non-linear page is outside the book");
            require(absolute->goTo(hit.start), "Cannot locate the non-linear passage");
            opened.exec();
            const auto nonLinearImage = absolute->image();
            const auto chapters = absolute->chapters();
            require(!nonLinearImage.isNull() && chapters.size() == 3
                            && !chapters.last().title.isEmpty(),
                    "Cannot identify the non-linear page and its following chapter");
            require(absolute->turn(-1), "Cannot reach the page before the non-linear section");
            opened.exec();
            const QString preceding = absolute->state()["position"].toString();
            if (wholeBook)
                require(absolute->nextPage() == hit.page,
                        "Default paging skipped a non-linear section");
            require(absolute->turn(1), "Cannot turn into the non-linear section");
            opened.exec();
            require(absolute->image() == nonLinearImage,
                    "Default turn skipped a non-linear section");
            absolute->editAppearance(kobalt::appearance::Patch(
                    kobalt::qt::object({ { "hide_nonlinear_fragments", true } })));
            opened.exec();
            require(absolute->goTo(preceding),
                    "Cannot return to the page before the non-linear section");
            opened.exec();
            if (wholeBook)
                require(absolute->page() < hit.page && absolute->nextPage() > hit.page,
                        "Page turns did not expose the non-linear skip");
            require(absolute->turn(1), "Cannot turn across the non-linear section");
            opened.exec();
            require(absolute->chapterTitle() == chapters.last().title,
                    "Page turn did not skip to the next linear section");
            // Numbered jumps address the current layout. An unloaded chapter
            // has a source anchor even when its book page is still an estimate.
            require(wholeBook ? absolute->go(hit.page) : absolute->goTo(hit.start),
                    "Cannot navigate explicitly to the non-linear page");
            opened.exec();
            require(absolute->image() == nonLinearImage
                            && (!wholeBook || absolute->page() == hit.page),
                    "Absolute navigation skipped the non-linear page");
            absolute.reset();
            ReaderSession::drain([&] { drained.quit(); });
            drained.exec();
        }
        // A closed book can stay cached until the application destroys its
        // children, after aboutToQuit has stopped the engine worker.
        auto shutdownSession = session->retained();
        require(bool(shutdownSession), "Shutdown candidate did not retain its model");
        shutdownSession->setParent(&app);
        shutdownSession.release();
        lease->revoke();
        session.reset();
        ReaderSession::drain([&] { app.quit(); });
    });
    const auto result = app.exec();
    return result;
}

// Checks the reader session: opening failures, sync previews and imports, stale results, appearance progress, buffered turns, previews and non-linear pages.
int main(int argc, char **argv)
{
    const int result = run(argc, argv);
    std::puts(
            "PASS: position comparison status, session typography, retained fresh access, preview lifetime, dropped appearance pages, denied reopen, stale completion and application shutdown");
    return result;
}
