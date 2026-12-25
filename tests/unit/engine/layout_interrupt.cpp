#include "check.h"
#include "epub_fixture.h"
#include "engine_fixtures.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/engine_document.h"
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <cstdio>
#include <initializer_list>
#include <random>
#include <lvtextfm.h>
#if __has_include(<koblaze.h>)
#  include <koblaze.h>
#endif

using namespace kobalt;

namespace kobalt {
struct ReaderLocationProbe
{
    static ColumnView &view(EngineDocument &model) { return *model.engine_; }
};
} // namespace kobalt

namespace {
void open(EngineDocument &model, const test::BookFiles &files, bool notes = false)
{
    const auto sizes = kobalt::test::resourceSizes(files);
    auto source = kobalt::test::memoryResources(files);
    QString error;
    QJsonObject settings{ { "font_pixels", 28 }, { "line_spacing_version", 1 } };
    if (notes)
        settings["inpage_footnotes"] = true;
    require(model.openResources(source, sizes, { 600, 800 }, settings, &error), qPrintable(error));
}

// A note that cannot fit below the last line needs a page of its own.
void checkDelayedFinalFootnote()
{
    LVRendPageList pages;
    LVRendPageContext splitter(&pages, 100, 10);
    const lString32 note(U"note");
    splitter.enterFootNote(note);
    splitter.AddLine(0, 20, 0);
    splitter.leaveFootNote();

    splitter.AddLine(20, 95, 0);
    splitter.addLink(note);
    splitter.Finalize();

    require(pages.length() == 2 && pages[0]->footnotes.empty() && pages[1]->height == 0
                    && pages[1]->footnotes.length() == 1 && pages[1]->footnotes[0].start == 0
                    && pages[1]->footnotes[0].height == 20,
            "The final page must contain the deferred footnote");
}

void checkFullPageTableFootnote()
{
    EngineDocument fontHost(test::readerFonts());
    require(fontHost.initializeFonts(), "Cannot initialize fonts for the full-page table");
    auto files = test::engineBook(false, 2, 0);
    files["OEBPS/c1.xhtml"] = test::publisherHtml(
            "<table data-kobalt-fullpage='1'><tr><td>Source <a href='c2.xhtml#note'>1</a>.</td></tr></table>");
    files["OEBPS/c2.xhtml"] = test::publisherHtml(
            "<p>After the table.</p><aside id='note' style='-cr-hint:footnote-inpage'><p>A short note.</p></aside>"
            + QByteArray("<p>Another paragraph follows the table to fill the scroll view.</p>")
                      .repeated(35));
    open(fontHost, files, true);
    const auto resources = ReaderLocationProbe::view(fontHost).getDocument()->getContainer();
    LVDocView view;
    view.setShowCover(false);
    view.setViewMode(DVM_PAGES, 1);
    view.Resize(420, 600);
    require(view.LoadDocument(LVCreateMemoryStream(), false, resources),
            "Cannot open the table fixture");
    view.checkRender();
    int fragments = 0;
    auto *pages = view.getPageList();
    for (int page = 0; page < pages->length(); ++page)
        fragments += pages->get(page)->footnotes.length();
    require(fragments == 1, "An expanded single-column table must keep its printed footnote");
}

QStringList pageStarts(const EngineDocument &model)
{
    QStringList starts;
    for (int page = 0; page < model.pages(); ++page)
        starts.append(model.pageStart(page));
    return starts;
}

bool setFont(EngineDocument &model, int pixels)
{
    return model.applyAppearance(appearance::Patch(QJsonObject{ { "font_pixels", pixels } }));
}

#if __has_include(<koblaze.h>)
void pageSplitterTrial()
{
    const QByteArray expected = qgetenv("KOBALT_PAGE_SPLITTER_EXPECT");
    if (expected.isEmpty())
        return;
    require(expected == "baseline" || expected == "fixed", "Unknown splitter trial expectation");
    const bool fixed = expected == "fixed";

    struct TestLine
    {
        int start;
        int end;
        int flags;
        int writingMode = -1;
    };

    struct ExpectedPage
    {
        int start;
        int end;
        int writingMode;
    };

    auto check = [&](std::initializer_list<TestLine> input, int mode,
                     std::initializer_list<ExpectedPage> output, bool mixed = false) {
        LVRendPageList pages;
        LVRendPageContext splitter(&pages, 120, 0);
        splitter.setVerticalSplitPageHeight(100);
        if (mixed)
            splitter.setCurrentWritingMode(css_wm_horizontal_tb);
        splitter.setCurrentWritingMode(mode);
        for (const auto &line : input) {
            if (line.writingMode >= 0)
                splitter.setCurrentWritingMode(line.writingMode);
            splitter.AddLine(line.start, line.end, line.flags);
        }
        splitter.Finalize();
        require(pages.length() == static_cast<int>(output.size()),
                "Splitter trial changed page count");
        int i = 0;
        for (const auto &page : output) {
            require(pages[i]->start == page.start && pages[i]->height == page.end - page.start
                            && pages[i]->writing_mode == page.writingMode && pages[i]->flow == 0
                            && (pages[i]->flags
                                & (RN_PAGE_TYPE_NORMAL | RN_PAGE_ENDS_AT_FORCED_BREAK))
                                    == RN_PAGE_TYPE_NORMAL,
                    "Splitter trial changed the expected page geometry, mode, flags, or flow");
            ++i;
        }
    };
    const int rl = css_wm_vertical_rl;
    const int lr = css_wm_vertical_lr;
    check({ { 0, 60, RN_SPLIT_AFTER_AVOID }, { 60, 110, 0 } }, rl,
          { { 0, 60, rl }, { 60, 110, fixed ? rl : 0 } }, true);
    check({ { 0, 250, 0 } }, lr,
          { { 0, 100, lr }, { 100, 200, fixed ? lr : 0 }, { 200, 250, fixed ? lr : 0 } });
    check({ { 0, 60, RN_SPLIT_AFTER_AVOID }, { 60, 110, RN_SPLIT_DISCARD_AT_START } }, rl,
          { { 0, 60, rl } });
    check({ { 0, 250, RN_SPLIT_DISCARD_AT_START } }, rl, {});

    // The second discarded margin gives an empty page a mode. The next flush
    // emits no page, so the intact line must replace that stale mode.
    check({ { 0, 60, RN_SPLIT_AFTER_AVOID },
            { 60, 110, RN_SPLIT_AFTER_AVOID | RN_SPLIT_DISCARD_AT_START },
            { 111, 211, RN_SPLIT_AFTER_AVOID | RN_SPLIT_DISCARD_AT_START },
            { 212, 312, RN_SPLIT_BEFORE_ALWAYS, lr } },
          rl, { { 0, 60, rl }, { 211, 312, fixed ? lr : rl } });

    // Lay out a note through two IDs, link it twice, and link a second note from it.
    // The comparator checks the ordered fragments, including pages with only footnotes.
    {
        LVRendPageList pages;
        LVRendPageContext splitter(&pages, 100, 10);
        splitter.setCurrentWritingMode(rl);
        splitter.AddLine(0, 80, 0);
        splitter.addLink(lString32(U"main"));
        splitter.addLink(lString32(U"alias"));
        const lString32 nested(U"nested");
        lString32Collection ids;
        ids.add(lString32(U"main"));
        ids.add(lString32(U"alias"));
        splitter.enterFootNote(ids, false);
        splitter.AddLine(80, 120, RN_LINE_IS_RTL);
        splitter.addLink(nested);
        splitter.AddLine(120, 160, 0);
        splitter.AddLine(160, 200, 0);
        splitter.leaveFootNote();
        splitter.enterFootNote(nested);
        splitter.AddLine(200, 230, 0);
        splitter.leaveFootNote();
        splitter.AddLine(230, 270, 0);
        splitter.Finalize();
        int fragmentCount = 0;
        for (int i = 0; i < pages.length(); ++i)
            fragmentCount += pages[i]->footnotes.length();
        require(fragmentCount > 1, "Splitter trial did not produce continued or nested footnotes");
    }

    // Compare geometry, flags, flows and footnotes across baseline and candidate.
    // Writing mode has its own assertions above because this fix changes it.
    uint64_t geometry = 0;
    const auto mix = [&](uint32_t value) { geometry = geometry * 1099511628211ULL + value; };
    std::mt19937 random(3021210);
    for (int trial = 0; trial < 500; ++trial) {
        LVRendPageList pages;
        LVRendPageContext splitter(&pages, 110, 10);
        splitter.setVerticalSplitPageHeight(77);
        int y = 0;
        for (int i = 0; i < 40; ++i) {
            int flags = random() % 4 == 0 ? RN_SPLIT_AFTER_AVOID : 0;
            if (random() % 5 == 0)
                flags |= RN_SPLIT_BEFORE_ALWAYS;
            if (random() % 7 == 0)
                flags |= RN_SPLIT_DISCARD_AT_START;
            if (random() % 4 == 0)
                flags |= RN_LINE_IS_RTL | RN_LINE_PARAGRAPH_PROTECTION | RN_LINE_JUSTIFIABLE_TEXT;
            if (i % 13 == 0) {
                splitter.newFlow(i % 2 != 0);
                splitter.setCurrentWritingMode(i % 2 != 0 ? lr : css_wm_horizontal_tb);
                flags |= RN_SPLIT_BEFORE_ALWAYS;
            }
            const int start = y - static_cast<int>(random() % 8);
            y += 8 + static_cast<int>(random() % (i % 13 == 3 ? 200 : 40));
            splitter.AddLine(start, y, flags);
        }
        splitter.Finalize();
        mix(pages.length());
        for (int i = 0; i < pages.length(); ++i) {
            mix(pages[i]->start);
            mix(pages[i]->height);
            mix(pages[i]->flags);
            mix(pages[i]->flow);
            mix(pages[i]->footnotes.length());
        }
    }
    std::printf("Page splitter trial geometry %016llx\n",
                static_cast<unsigned long long>(geometry));
}

void rejectedPageList()
{
    LVRendPageList pages;
    pages.add(new LVRendPageInfo(0, 100, 0));
    pages.add(new LVRendPageInfo(100, 100, 1));
    pages[1]->justificationPrefix = 101;
    SerialBuf saved(128);
    require(pages.serialize(saved), "Cannot save test page list");
    SerialBuf input(saved.buf(), saved.pos());
    LVRendPageList restored;
    require(!restored.deserialize(input) && restored.empty(),
            "A rejected page record left a partial page list");
    pages[1]->justificationPrefix = 0;
    saved.reset();
    require(pages.serialize(saved), "Cannot save the corrected page list");
    SerialBuf incomplete(saved.buf(), saved.pos() / 2);
    require(!restored.deserialize(incomplete) && restored.empty(),
            "An incomplete list restored pages");
    SerialBuf complete(saved.buf(), saved.pos());
    require(restored.deserialize(complete) && restored.length() == 2 && restored[1]->start == 100,
            "A valid page list failed to restore after a rejected list");
}

// A stop after the page split must discard the unfinished layout before another render.
// A layout stopped inside a paragraph must release the text formatter's shared buffers.
void stoppedParagraphReleasesBuffers()
{
    auto files = test::engineBook(false, 2, 2);
    files["OEBPS/c1.xhtml"] = test::publisherHtml(
            "<p>Opening paragraph.</p><p>Before the box <span style='display:inline-block'>"
            "<span>Box</span><div>Inner one.</div><div>Inner two.</div></span> after the box.</p>"
            + QByteArray("<p>A closing paragraph of the chapter.</p>").repeated(20));
    EngineDocument model(test::readerFonts());
    open(model, files);
    require(!koblazeTextBuffersInUse(), "A finished layout left the text buffers in use");
    // Stop at the first check that arrives while a formatter holds the buffers.
    bool stopped = false;
    model.setLayoutInterrupt([&] { return stopped = stopped || koblazeTextBuffersInUse(); });
    require(!setFont(model, 36) && model.layoutInterrupted() && stopped,
            "The layout did not stop inside a paragraph");
    require(!koblazeTextBuffersInUse(), "A stopped layout left the text buffers in use");
    model.setLayoutInterrupt({});
    require(model.resumeLayout() && !koblazeTextBuffersInUse(),
            "The layout did not finish after the stop");
}

void cancelledPageSplit()
{
    EngineDocument reader(test::readerFonts());
    open(reader, test::engineBook(false, 2, 120));
    auto &view = ReaderLocationProbe::view(reader);
    view.setFontSize(40);
    LVRendPageList pages;
    koblazeSetCancelCheck([](void *p) { return static_cast<LVRendPageList *>(p)->length() > 1; },
                          &pages);
    bool stopped = false;
    try {
        view.Render(0, 0, &pages);
    } catch (const KoblazeRenderCancelled &) {
        stopped = true;
    }
    koblazeSetCancelCheck(nullptr, nullptr);
    require(stopped, "The render did not stop after splitting the pages");
    require(pages.length() == 0 && !view.getDocument()->koblazeSaveLayout(),
            "A stopped render kept the split pages or accepted an unfinished layout");
    view.Render();
    const int count = view.getPageList()->length();
    require(count > 1 && view.koblazeSaveLayout() && view.koblazeRestoreLayout()
                    && view.getPageList()->length() == count,
            "The retry did not produce a restorable page list");
}

// A style pass can stop with a fragment stylesheet active after the old page geometry was saved.
void cancelledStylesDiscardSavedLayout()
{
    EngineDocument reader(test::readerFonts());
    open(reader, test::engineBook(false, 2, 120));
    auto &view = ReaderLocationProbe::view(reader);
    require(view.koblazeSaveLayout(), "Cannot save the layout before a style change");

    struct StopDuringStyles : LVDocViewCallback
    {
        bool entered = false;

        void OnNodeStylesUpdateProgress(int) override { entered = true; }
    } callback;

    auto *previous = view.getCallback();
    view.setCallback(&callback);
    view.setFontSize(40);
    koblazeSetCancelCheck([](void *p) { return static_cast<StopDuringStyles *>(p)->entered; },
                          &callback);
    bool stopped = false;
    try {
        view.Render();
    } catch (const KoblazeRenderCancelled &) {
        stopped = true;
    }
    koblazeSetCancelCheck(nullptr, nullptr);
    view.setCallback(previous);
    require(stopped, "The layout did not stop inside the style pass");
    require(!view.koblazeRestoreLayout(), "Restored old geometry onto partially updated styles");
    require(!view.getDocument()->getStyleSheet()->pop(),
            "The stopped style pass left a stylesheet pushed");
}
#endif

void interruptedViewportChange()
{
    QByteArray body;
    for (int i = 0; i < 60; ++i)
        body += "<p style='page-break-before:always'>Passage " + QByteArray::number(i) + ". "
                + QByteArray("The chapter continues. ").repeated(20) + "</p>";
    const auto files = test::publisherPackage("en", "Viewport changes",
                                              { { "chapter.xhtml", test::publisherHtml(body) } },
                                              "<itemref idref=\"chapter.xhtml\"/>");
    EngineDocument model(test::readerFonts()), reference(test::readerFonts());
    for (auto *reader : { &model, &reference }) {
        open(*reader, files);
        reader->setChapterSlices(3);
        require(reader->showSpineItems(0, 0) && reader->go(0), "Cannot open the sliced chapter");
        // With a single spine item, continuesBefore() can only mean a later slice.
        while (!reader->continuesBefore())
            require(reader->turnInWindow(1), "Cannot reach a later slice");
        require(reader->turnInWindow(1), "Cannot go beyond the slice boundary");
    }
    const auto compare = [&] {
        const auto start = reference.pageStart(reference.page());
        require(!start.isEmpty() && model.pageStart(model.page()) == start
                        && model.position() == reference.position(),
                "The interrupted viewport change selected different text");
        const auto image = reference.image(reference.page());
        require(!image.isNull() && model.image(model.page()) == image,
                "The interrupted viewport change painted a different page");
    };
    compare();
    const auto anchor = reference.position();
    const QSize narrow(460, 720), original(600, 800);
    // Stop at every point where the layout asks, up to the last one.
    int stops = 0;
    for (int stopAfter = 1;; ++stopAfter) {
        require(reference.applyAppearance({}, narrow), "Cannot resize the reference reader");
        int checks = 0;
        model.setLayoutInterrupt([&] { return ++checks == stopAfter; });
        const bool complete = model.applyAppearance({}, narrow);
        model.setLayoutInterrupt({});
        if (complete) {
            require(checks < stopAfter && !model.layoutInterrupted(),
                    "Resizing a later slice did not stop when requested");
        } else {
            ++stops;
            require(model.layoutInterrupted() && checks == stopAfter,
                    "Resizing a later slice must stop when requested");
            require(model.resumeLayout() && !model.layoutInterrupted()
                            && model.position() == anchor,
                    "Resuming the viewport change lost the saved position");
        }
        compare();
        require(reference.applyAppearance({}, original) && model.applyAppearance({}, original)
                        && model.position() == anchor,
                "Returning to the original viewport lost the saved position");
        compare();
        if (complete)
            break;
    }
    require(stops > 4, "The viewport change must have several points to stop at");
    for (const int direction : { 1, -1 }) {
        for (int i = 0; i < 8; ++i) {
            require(reference.turnInWindow(direction) && model.turnInWindow(direction),
                    "Cannot retrace pages after the viewport change");
            compare();
        }
    }
}
} // namespace

// A layout that is stopped must leave the book usable: the next layout gives
// the same pages as a layout that was never stopped, for the new settings
// and for the settings of the last complete layout.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    checkDelayedFinalFootnote();
    checkFullPageTableFootnote();
#if __has_include(<koblaze.h>)
    // A layout destructor can reach a second cancellation check while the first unwinds.
    int cancellationChecks = 0;
    koblazeSetCancelCheck(
            [](void *context) {
                ++*static_cast<int *>(context);
                return true;
            },
            &cancellationChecks);
    try {
        struct CheckOnUnwind
        {
            ~CheckOnUnwind() { koblazeCheckCancel(); }
        } check;

        koblazeCheckCancel();
        require(false, "The first check did not cancel layout");
    } catch (const KoblazeRenderCancelled &) {
        require(cancellationChecks == 1, "Layout asked to cancel again while unwinding");
    }
    koblazeSetCancelCheck(nullptr, nullptr);
    interruptedViewportChange();
    cancelledStylesDiscardSavedLayout();
    pageSplitterTrial();
    rejectedPageList();
    cancelledPageSplit();
    stoppedParagraphReleasesBuffers();
    EngineDocument model(test::readerFonts());
    open(model, test::engineBook(false, 8, 120));
    require(model.go(model.pages() / 2), "Cannot go to the middle of the book");
    const auto position = model.position();
    const auto small = pageStarts(model);
    require(setFont(model, 36), "Cannot lay out with the large font");
    const auto large = pageStarts(model);
    require(large != small && model.position() == position, "The font change must make new pages");
    require(setFont(model, 28) && pageStarts(model) == small, "The first layout must come back");

    int polls = 0;
    model.setLayoutInterrupt([&polls] {
        ++polls;
        return false;
    });
    require(setFont(model, 36) && !model.layoutInterrupted(),
            "A layout that is not stopped must finish");
    const int blocks = polls;
    require(blocks > 100, "The engine must ask after each block of text");
    require(setFont(model, 28), "Cannot go back to the small font");

    for (const int stopAfter : { 1, 7, blocks / 3, blocks - 2 }) {
        polls = 0;
        QElapsedTimer timer;
        qint64 latency = -1;
        model.setLayoutInterrupt([&] {
            if (++polls < stopAfter)
                return false;
            timer.start();
            return true;
        });
        require(!setFont(model, 36) && model.layoutInterrupted(),
                "The layout must stop when asked");
        latency = timer.nsecsElapsed() / 1000;
        require(polls == stopAfter, "The layout must stop at the block where it was asked");
        // A second stop while the layout runs again.
        polls = 0;
        require(!model.resumeLayout() && model.layoutInterrupted(),
                "A resumed layout can stop again");
        model.setLayoutInterrupt({});
        require(model.resumeLayout() && !model.layoutInterrupted(),
                "The layout must finish when not stopped");
        require(pageStarts(model) == large,
                "A stopped layout changed the pages of the next layout");
        require(model.position() == position, "A stopped layout lost the reading position");
        // The settings of the last complete layout must not reuse the stopped one.
        require(setFont(model, 28) && pageStarts(model) == small,
                "The earlier layout came back changed after a stopped layout");
        std::printf("stopped after block %d of %d: returned in %lld microseconds\n", stopAfter,
                    blocks, (long long)latency);
    }
    std::printf("PASS: a stopped layout leaves the book and the next layout intact\n");
#else
    std::printf("SKIP: stock CREngine cannot stop a layout\n");
#endif
    return 0;
}
