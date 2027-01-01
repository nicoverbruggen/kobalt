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
#include <lvrend.h>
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
void checkDelayedFinalFootnote(bool nextFragment)
{
    LVRendPageList pages;
    LVRendPageContext splitter(&pages, 100, 10);
    const lString32 note(U"note");
    splitter.enterFootNote(note);
    splitter.AddLine(0, 20, 0);
    splitter.leaveFootNote();

    splitter.AddLine(20, 95, 0);
    splitter.addLink(note);
    if (nextFragment) {
        splitter.newFragment();
        splitter.AddLine(95, 100, RN_SPLIT_DISCARD_AT_START);
        splitter.AddLine(100, 110, RN_LINE_JUSTIFIABLE_TEXT);
    }
    splitter.Finalize();

    require(pages.length() == (nextFragment ? 3 : 2) && pages[0]->footnotes.empty()
                    && pages[1]->start == 95 && pages[1]->height == 0
                    && pages[1]->footnotes.length() == 1 && pages[1]->footnotes[0].start == 0
                    && pages[1]->footnotes[0].height == 20,
            "The deferred footnote must stay in the fragment with its reference");
    if (nextFragment)
        require(pages[2]->start == 100 && pages[2]->footnotes.empty(),
                "The next fragment must start without the previous note or margin");
}

void checkReplacedPages()
{
    LVRendPageList pages;
    pages.add(new LVRendPageInfo(0, 100, 0));
    pages.add(new LVRendPageInfo(100, 0, 1));
    pages[1]->footnotes.add(LVPageFootNoteInfo(50, 20));
    pages.add(new LVRendPageInfo(100, 80, 2));
    pages[2]->footnotes.add(LVPageFootNoteInfo(140, 20));

    LVRendPageList replacement;
    replacement.add(new LVRendPageInfo(0, 70, 0));
    pages.replacePages(0, 100, &replacement, -30, false);
    require(pages.length() == 2 && pages[1]->index == 1 && pages[1]->start == 70
                    && pages[1]->footnotes.length() == 1 && pages[1]->footnotes[0].start == 110,
            "Replacing a fragment must remove its notes page and shift later notes");

    replacement.add(new LVRendPageInfo(70, 40, 0));
    pages.replacePages(70, 75, &replacement, -35, true);
    require(pages.length() == 2 && pages[1]->height == 40 && pages[1]->footnotes.empty(),
            "A collapsed final margin must not leave a trailing page");
}

void checkFittingFootnotes()
{
    const lString32 note(U"note");
    for (const auto mode : { css_wm_horizontal_tb, css_wm_vertical_rl }) {
        for (const int preceding : { 40, 50, 60, 90 }) {
            LVRendPageList pages;
            LVRendPageContext splitter(&pages, 100, 10);
            splitter.setCurrentWritingMode(mode);
            splitter.AddLine(0, preceding, 0);
            // These last two lines must travel together. The citation on the
            // second line refers to the same note twice.
            splitter.AddLine(preceding, preceding + 10,
                             RN_SPLIT_AFTER_AVOID | RN_LINE_WIDOW_PROTECTION
                                     | RN_LINE_JUSTIFIABLE_TEXT | RN_LINE_PARAGRAPH_PROTECTION);
            splitter.AddLine(preceding + 10, preceding + 20, 0);
            splitter.addLink(note);
            splitter.addLink(note);
            splitter.enterFootNote(note);
            for (int y = 120; y < 150; y += 10)
                splitter.AddLine(y, y + 10, y == 120 ? RN_SPLIT_BEFORE_ALWAYS : 0);
            splitter.leaveFootNote();
            splitter.Finalize();
            const int page = preceding == 40 ? 0 : 1;
            require(pages.length() > page && pages[0]->height == (page ? preceding : 60)
                            && (!page || (pages[0]->footnotes.empty() && pages[1]->height == 20))
                            && pages[page]->footnotes.length() == 1
                            && pages[page]->footnotes[0].start == 120
                            && pages[page]->footnotes[0].height == 30,
                    "A fitting footnote split or left its protected citation behind");
            if (preceding == 90)
                require(pages[0]->flags & RN_PAGE_PARAGRAPH_PROTECTION_GAP,
                        "A reference suppressed the widow protection gap");
        }
    }
    // The first note fits by itself. A second reference needs room too.
    // With one reference, a paragraph margin must not turn four lines into five.
    for (bool twoNotes : { false, true }) {
        LVRendPageList pages;
        LVRendPageContext splitter(&pages, 100, 10);
        const lString32 other(U"other");
        const int before = twoNotes ? 30 : 40;
        splitter.AddLine(0, before, 0);
        splitter.AddLine(before, before + 10, 0);
        splitter.addLink(note);
        if (twoNotes)
            splitter.addLink(other);
        splitter.enterFootNote(note);
        for (int y = 100; y < 150; y += 10) {
            int flags = y == 100 ? RN_SPLIT_BEFORE_ALWAYS : 0;
            if (!twoNotes && y == 120)
                flags |= RN_LINE_WHITESPACE;
            splitter.AddLine(y, y + 10, flags);
        }
        splitter.leaveFootNote();
        if (twoNotes) {
            splitter.enterFootNote(other);
            splitter.AddLine(150, 160, RN_SPLIT_BEFORE_ALWAYS);
            splitter.AddLine(160, 170, 0);
            splitter.leaveFootNote();
        }
        splitter.Finalize();
        require(pages.length() >= 2 && pages[0]->height == before && pages[0]->footnotes.empty()
                        && pages[1]->height == 10
                        && pages[1]->footnotes.length() == (twoNotes ? 2 : 1)
                        && pages[1]->footnotes[0].height == 50,
                "The citation lost a second note or split a short multi-paragraph note");
    }
}

void checkLongFootnotes()
{
    const lString32 note(U"long");
    // Both pages have room for two note lines. Only a gap above 33%
    // permits a split when the whole note would fit with its citation.
    for (const int preceding : { 66, 67 }) {
        LVRendPageList pages;
        LVRendPageContext splitter(&pages, 100, 10);
        splitter.AddLine(0, preceding, 0);
        splitter.AddLine(preceding, preceding + 10, 0);
        splitter.addLink(note);
        splitter.enterFootNote(note);
        for (int y = 100; y < 130; y += 6)
            splitter.AddLine(y, y + 6, y == 100 ? RN_SPLIT_BEFORE_ALWAYS : 0);
        splitter.leaveFootNote();
        splitter.Finalize();
        const bool split = preceding == 66;
        require(pages.length() >= 2 && pages[0]->footnotes.length() == int(split)
                        && pages[1]->footnotes.length() == 1
                        && pages[1]->footnotes[0].height == (split ? 18 : 30),
                "The default footnote gap threshold changed");
    }

    // The note alone fits one page. With the citation it is too tall.
    // Start beside the reference and leave two lines for the next page.
    {
        LVRendPageList pages;
        LVRendPageContext splitter(&pages, 100, 10);
        splitter.AddLine(0, 10, 0);
        splitter.addLink(note);
        splitter.enterFootNote(note);
        for (int y = 10; y < 100; y += 10)
            splitter.AddLine(y, y + 10, y == 10 ? RN_SPLIT_BEFORE_ALWAYS : 0);
        splitter.leaveFootNote();
        splitter.Finalize();
        require(pages.length() >= 2 && pages[0]->footnotes.length() == 1
                        && pages[0]->footnotes[0].height == 70 && pages[1]->footnotes.length() == 1
                        && pages[1]->footnotes[0].start == 80
                        && pages[1]->footnotes[0].height == 20,
                "A near-page note left its citation or a single line behind");
    }
    for (const int lineHeight : { 10, 230 }) {
        LVRendPageList pages;
        LVRendPageContext splitter(&pages, 100, 10);
        splitter.AddLine(0, 20, 0);
        splitter.addLink(note);
        splitter.enterFootNote(note);
        // Seven lines fit below the reference. The remaining eleven need
        // two pages, so the first continuation must leave two for the last.
        const int length = lineHeight == 10 ? 180 : 230;
        for (int y = 20; y < 20 + length; y += lineHeight)
            splitter.AddLine(y, y + lineHeight, y == 20 ? RN_SPLIT_BEFORE_ALWAYS : 0);
        splitter.leaveFootNote();
        splitter.Finalize();
        int next = 20;
        for (int i = 0; i < pages.length(); ++i) {
            const auto &notes = pages[i]->footnotes;
            if (notes.length() == 0)
                continue;
            require(notes.length() == 1 && notes[0].start == next && notes[0].height <= 100
                            && notes[0].height >= 20,
                    "Long note lost its place, overflowed or left a single line");
            next += notes[0].height;
        }
        require(next == 20 + length, "Incomplete long note");
    }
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

// A batch boundary must never decide a break, a note or an empty page.
void pageSplitBatches()
{
    enum class Input { Empty, Blank, Linked, Forced, Mixed };
    for (auto input : { Input::Empty, Input::Blank, Input::Linked, Input::Forced, Input::Mixed }) {
        int records = 0;
        const auto split = [&](int first, int step = 0) {
            LVRendPageList pages;
            LVRendPageContext splitter(&pages, 100, 10);
            splitter.koblazeDropBlankPages(true);
            splitter.setCurrentWritingMode(css_wm_horizontal_tb);
            records = 0;
            const auto line = [&](int start, int end, int flags) {
                splitter.AddLine(start, end, flags);
                ++records;
            };
            const lString32 note(U"note");
            if (input == Input::Blank) {
                line(0, 60, RN_LINE_WHITESPACE | RN_SPLIT_AFTER_ALWAYS);
                line(60, 120, RN_LINE_WHITESPACE);
            } else if (input != Input::Empty) {
                const int text = RN_LINE_JUSTIFIABLE_TEXT;
                const int force = input == Input::Forced ? RN_SPLIT_BEFORE_ALWAYS : 0;
                line(0, 20, text);
                line(24, 44, text | RN_SPLIT_AFTER_ALWAYS);
                line(47, 67, text | RN_SPLIT_BEFORE_AVOID);
                line(72, 92, text | RN_SPLIT_AFTER_ALWAYS);
                line(87, 108, text);
                splitter.newFlow(true);
                if (input == Input::Mixed) {
                    splitter.setVerticalSplitPageHeight(80);
                    splitter.setCurrentWritingMode(css_wm_vertical_rl);
                }
                line(110, 150, text | force | RN_LINE_IS_RTL);
                splitter.addLink(note);
                line(150, 178, text | RN_SPLIT_AFTER_AVOID);
                line(178, 215, text);
                splitter.newFlow(false);
                splitter.setCurrentWritingMode(css_wm_horizontal_tb);
                line(215, 260, text | force);
                line(260, 440, 0);
                splitter.enterFootNote(note);
                line(440, 464, 0);
                line(466, 486, 0);
                splitter.leaveFootNote();
            }
            koblazeSetPageSplitBatch(first, step);
            splitter.Finalize();
            koblazeSetPageSplitBatch(-1);
            if (input == Input::Empty || input == Input::Blank)
                require(pages.length() == (input == Input::Blank ? 1 : 0),
                        "Empty input and skipped pages have different final flushes");
            else {
                bool linked = false;
                for (int i = 0; i < pages.length(); ++i)
                    linked = linked || !pages[i]->footnotes.empty();
                require(linked && pages.hasNonLinearFlows(), "Missing note or nonlinear flow");
            }
            for (int i = 0; i < pages.length(); ++i)
                require(pages[i]->index == i, "An unfinished page kept a stale index");
            // Includes flags, flow, writing mode, column shift, spacing and note fragments.
            SerialBuf bytes(1024);
            require(pages.serialize(bytes), "Cannot serialize the split pages");
            return QByteArray(reinterpret_cast<const char *>(bytes.buf()), bytes.pos());
        };
        const auto expected = split(-1);
        for (int i = 0; i <= records; ++i)
            require(split(i) == expected, "A batch boundary changed the pages");
        require(split(0, 1) == expected, "Single-record batches changed the pages");
    }

    const auto files = test::engineBook(false, 2, 20);
    EngineDocument expected(test::readerFonts()), actual(test::readerFonts());
    open(expected, files);
    koblazeSetPageSplitBatch(0, 1);
    open(actual, files);
    koblazeSetPageSplitBatch(-1);
    require(pageStarts(actual) == pageStarts(expected), "Batched page starts differ");
    for (int page = 0; page < actual.pages(); ++page)
        require(actual.image(page) == expected.image(page), "Batched page pixels differ");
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
    koblazeSetPageSplitBatch(0, 1);
    try {
        view.Render(0, 0, &pages);
    } catch (const KoblazeRenderCancelled &) {
        stopped = true;
    }
    koblazeSetPageSplitBatch(-1);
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

// A slice can replace the same node's style more than once, for example
// when resolving a percentage width or retrying the first block's margin.
void restoreLayoutStyles()
{
    EngineDocument reader(test::readerFonts());
    open(reader, test::engineBook(false, 1, 30));
    auto &view = ReaderLocationProbe::view(reader);
    auto *node = view.getDocument()->getRootNode();
    const auto original = node->getStyle();
    require(!original.isNull() && view.koblazeSaveLayout(), "Cannot save the styled page");
    for (int width : { 41, 73 }) {
        css_style_ref_t changed(new css_style_rec_t);
        copystyle(node->getStyle(), changed);
        changed->width = css_length_t(css_val_px, width * 256);
        node->setStyle(changed);
        require(node->getStyle()->width.value == width * 256, "The new width was ignored");
    }
    require(view.koblazeRestoreLayout() && node->getStyle().get() == original.get(),
            "The cancelled layout left its width on the displayed tree");

    // Two previously unstyled elements must return to having no style.
    // A null reference cannot be interned like an ordinary style record.
    const auto tag = view.getDocument()->getElementNameIndex("span");
    auto *one = node->insertChildElement(tag);
    auto *two = node->insertChildElement(tag);
    require(one->getStyle().isNull() && two->getStyle().isNull() && view.koblazeSaveLayout(),
            "Cannot save elements without a style");
    auto assigned = original;
    one->setStyle(assigned);
    two->setStyle(assigned);
    require(view.koblazeRestoreLayout() && one->getStyle().isNull() && two->getStyle().isNull(),
            "A cancelled layout left a new style on an unstyled node");
}

void privateSliceWrites()
{
    EngineDocument reader(test::readerFonts());
    open(reader, test::engineBook(false, 1, 120));
    reader.setChapterSlices(1);
    require(reader.showSpineItems(0, 0) && reader.go(0), "Cannot display a slice");
    auto &view = ReaderLocationProbe::view(reader);
    auto *doc = view.getDocument();
    auto *root = doc->getRootNode();
    constexpr size_t budget = 1024 * 1024;
    for (bool persistent : { true, false }) {
        auto *node = persistent ? root->persist() : root->modify();
        const auto method = node->getRendMethod();
        const int width = RenderRectAccessor(node).getWidth();
        require(method != erm_invisible && width > 0 && view.koblazeSaveLayout(budget),
                "The displayed root needs a rectangle and a rendering method");
        node->clearRenderData();
        require(!RenderRectAccessor(node).getWidth(), "A cleared rectangle reappeared");
        {
            RenderRectAccessor delayed(node);
            delayed.setWidth(71);
            delayed.push();
            delayed.setWidth(97);
        }
        require(RenderRectAccessor(node).getWidth() == 97, "A delayed rectangle write was lost");
        node->setRendMethod(erm_invisible);
        require(node->getRendMethod() == erm_invisible && !RenderRectAccessor(node).getWidth(),
                "A hidden block kept its old geometry");
        node->setRendMethod(method);
        require(!RenderRectAccessor(node).getWidth(), "An excluded rectangle resurfaced");
        node->clearRenderDataRecursive();
        require(view.koblazeRestoreLayout() && node->getRendMethod() == method
                        && RenderRectAccessor(node).getWidth() == width,
                "A private clear or rendering method escaped after cancellation");
    }

    const auto style = root->getStyle();
    require(view.koblazeSaveLayout(budget), "Cannot start a private layout");
    css_style_ref_t changed(new css_style_rec_t);
    copystyle(style, changed);
    changed->width = css_length_t(css_val_px, 71 * 256);
    root->setStyle(changed);
    require(doc->koblazeLayoutRejected() && !doc->koblazeAcceptLayout()
                    && root->getStyle().get() == style.get() && view.koblazeRestoreLayout(),
            "A style replacement must defer private layout without changing the displayed tree");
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
    checkDelayedFinalFootnote(false);
    checkDelayedFinalFootnote(true);
    checkReplacedPages();
    checkFittingFootnotes();
    checkLongFootnotes();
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
    restoreLayoutStyles();
    privateSliceWrites();
    cancelledStylesDiscardSavedLayout();
    pageSplitterTrial();
    rejectedPageList();
    pageSplitBatches();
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
