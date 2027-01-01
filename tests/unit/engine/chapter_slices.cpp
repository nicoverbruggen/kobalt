#include "check.h"
#include "epub_fixture.h"
#include "engine_fixtures.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/engine_document.h"
#include "page_checksum.h"
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <climits>
#include <cstdio>
#include <utility>
#include <koblaze.h>

using namespace kobalt;

namespace kobalt {
struct ReaderLocationProbe
{
    static bool replacing(const EngineDocument &model) { return model.replacingSlice_; }

    static int end(const EngineDocument &model) { return model.sliceEnd_; }

    static int first(const EngineDocument &model) { return model.sliceFirst_; }

    static bool initialSlice(EngineDocument &model)
    {
        return model.layoutSlice(0, 2000) && model.go(1);
    }

    static void useCandidate(EngineDocument &model, size_t bytes)
    {
        model.sliceCandidateBytes_ = bytes;
    }

    static size_t smallestCandidate(EngineDocument &model)
    {
        size_t low = 1, high = 1024 * 1024;
        auto &view = *model.engine_;
        require(view.koblazeSaveLayout(high), "Cannot admit private slice geometry");
        view.getDocument()->koblazeDropSavedLayout();
        while (low < high) {
            const auto middle = low + (high - low) / 2;
            if (view.koblazeSaveLayout(middle)) {
                view.getDocument()->koblazeDropSavedLayout();
                high = middle;
            } else {
                low = middle + 1;
            }
        }
        return low;
    }

    static bool grow(EngineDocument &model, const std::function<bool()> &current)
    {
        return model.replaceSlice(current, [&] {
            model.sliceMoved_ = 0;
            return model.layoutSlice(0, 0, 1);
        });
    }

    static int trimPageBuffer(EngineDocument &model)
    {
        struct PageBuffer : lxmlDocBase
        {
            static auto member() { return &PageBuffer::_pagesData; }
        };

        auto &pages = model.engine_->getDocument()->*PageBuffer::member();
        SerialBuf exact(pages.pos());
        exact << pages;
        require(!exact.error() && exact.pos() > 0, "Missing serialized page list");
        pages.swap(exact);
        return pages.pos();
    }

    static ldomNode *styleTarget(EngineDocument &model)
    {
        auto *doc = model.engine_->getDocument();
        return doc->getNodeById(doc->findAttrValueIndex(U"_doc_fragment_0_ writer"));
    }

    static bool reachStyleTarget(EngineDocument &model, const std::function<bool()> &current)
    {
        return model.replaceSlice(current, [&] {
            model.sliceMoved_ = 0;
            return model.layoutSlice(0, 5000);
        });
    }

    static void refuseWrongPage(EngineDocument &model)
    {
        // A valid page number is insufficient evidence of the same passage.
        bool laidOut = false;
        const auto accepted = model.replaceSlice([] { return true; },
                                                 [&] {
                                                     model.sliceMoved_ = 1;
                                                     laidOut = model.layoutSlice(0, 0, 1);
                                                     return laidOut;
                                                 });
        require(laidOut && !accepted, "Preparation accepted a different visible page");
    }

    static void dropSnapshot(EngineDocument &model)
    {
        model.engine_->getDocument()->koblazeDropSavedLayout();
    }

    static void refuseSnapshot(EngineDocument &model)
    {
        // A pending render cannot supply a snapshot. Check admission
        // directly, since even querying page() can finish that render.
        model.engine_->requestRender();
        bool ran = false;
        const bool accepted = model.replaceSlice([] { return true; },
                                                 [&] {
                                                     ran = true;
                                                     return false;
                                                 });
        require(!ran && !accepted, "A refused snapshot started synchronous preparation");
    }
};
} // namespace kobalt

namespace {
// The paragraphs of test::engineBook() all have the same length, so the page
// height decides how often a page starts a paragraph and a slice can end.
// Fixed margins keep the slice sizes below independent of the default.
const QJsonObject settings{ { "font_pixels", 28 },
                            { "line_spacing_version", 1 },
                            { "top_margin_pixels", 24 },
                            { "bottom_margin_pixels", 24 } };

void open(EngineDocument &model, const test::BookFiles &files, QSize viewport = { 600, 800 },
          int columns = 1, const QJsonObject &extra = {})
{
    const auto sizes = kobalt::test::resourceSizes(files);
    auto source = kobalt::test::memoryResources(files);
    QString error;
    auto options = settings;
    options["columns"] = columns;
    for (auto it = extra.begin(); it != extra.end(); ++it)
        options[it.key()] = it.value();
    require(model.openResources(source, sizes, viewport, options, &error), qPrintable(error));
}

// Each page as its start and a checksum of its image.
QString pageRecord(EngineDocument &model)
{
    const QImage image = model.image(model.page());
    return model.pageStart(model.page()) + ' ' + test::pageChecksum(image);
}

// Chapter mode must give the pages of the whole book, pixel for pixel.
void requireWholeBookPages(const test::BookFiles &files, int slicePages, const char *what,
                           QSize viewport = { 600, 800 }, int columns = 1,
                           const QJsonObject &extra = {})
{
    EngineDocument model(test::readerFonts());
    open(model, files, viewport, columns, extra);
    QStringList whole;
    for (int page = 0; page < model.pages(); ++page) {
        require(model.go(page), "Cannot go to a page of the whole book");
        whole.append(pageRecord(model));
    }
    // Chapter mode opens at the position of the whole book.
    require(model.go(0), "Cannot go back to the first page");
    model.setChapterSlices(slicePages);
    QString error;
    require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
    QStringList chapters{ pageRecord(model) };
    while (model.turnInWindow(1) && chapters.size() <= 2 * whole.size())
        chapters.append(pageRecord(model));
    int differs = 0;
    while (differs < qMin(whole.size(), chapters.size()) && whole[differs] == chapters[differs])
        ++differs;
    if (differs < whole.size() || chapters.size() != whole.size())
        std::printf("%s: page %d of %d differs (%d in chapter mode)\n", what, differs + 1,
                    int(whole.size()), int(chapters.size()));
    require(chapters == whole, what);
}

test::BookFiles styledBook(const QByteArray &css, const QByteArray &body,
                           test::BookFiles files = {}, const QByteArray &spine = {})
{
    auto text = test::publisherHtml(body);
    text.replace("</head>", "<link rel=\"stylesheet\" href=\"style.css\"/></head>");
    files["text.xhtml"] = text;
    files["style.css"] = css;
    return test::publisherPackage("en", "Slices", files, "<itemref idref=\"text.xhtml\"/>" + spine);
}

// A page can paint identically while a saved position, link or selection has moved.
QJsonObject checkpoint(EngineDocument &model)
{
    const auto anchor = model.position();
    const auto start = model.pageStart(model.page());
    const auto pixels = test::pageChecksum(model.image(model.page()));
    const auto links = model.pageLinks();
    require(!links.isEmpty(), "Missing link near the slice boundary");
    const auto &link = links.at(links.size() / 2);
    require(!link.rectangles.isEmpty(), "Missing link geometry");
    const auto target = model.linkDetails(link.source, false).target;
    const auto word = model.wordAt(link.rectangles.first().center());
    require(!target.isEmpty() && !word.text.isEmpty() && !word.rectangles.isEmpty(),
            "The link must resolve and select a word");
    const auto rects = [](const QVector<QRect> &boxes) {
        QJsonArray result;
        for (const auto &box : boxes)
            result.append(QJsonArray{ box.x(), box.y(), box.width(), box.height() });
        return result;
    };
    const bool chapter = model.partOfBook();
    const auto rough = model.roughPages();
    const int page = chapter ? rough.page : model.page() + 1;
    const int pages = chapter ? rough.pages : model.pages();
    const auto fraction = chapter ? model.bookFraction() : double(page) / pages;
    return { { "position", anchor },
             { "start", start },
             { "pixels", pixels },
             { "excerpt", model.pageExcerpt(model.page()) },
             { "link", link.source },
             { "target", target },
             { "hit", rects(link.rectangles) },
             { "word", word.text },
             { "from", word.start },
             { "to", word.end },
             { "selection", rects(word.rectangles) },
             { "fraction", fraction },
             { "progress",
               QJsonArray{ page, pages, rough.itemPage, rough.itemPages,
                           chapter && rough.pagesEstimated,
                           chapter && rough.itemPagesEstimated } } };
}

void compareCheckpoint(const QJsonObject &expected, const QJsonObject &actual, const char *step)
{
    for (auto it = expected.begin(); it != expected.end(); ++it) {
        if (it.value() == actual.value(it.key()))
            continue;
        const auto values = QJsonDocument(QJsonArray{ it.value(), actual.value(it.key()) });
        std::fprintf(stderr, "%s: %s [expected, actual] %s\n", step, qPrintable(it.key()),
                     values.toJson(QJsonDocument::Compact).constData());
        require(false, "Slice preparation changed the reader");
    }
}

// Retry a small real layout at each successive stop check. Keeping the same
// reader also tests that a cancellation does not poison the next attempt.
void stopDuringPreparation(size_t budget)
{
    const auto files = styledBook({},
                                  "<h1 id='start'>Title</h1>"
                                          + QByteArray("<p>Before <a href='#start'>light</a> "
                                                       "after the rain on a clear day. </p>")
                                                    .repeated(105));
    EngineDocument model(test::readerFonts());
    open(model, files);
    model.setChapterSlices(1);
    require(model.showSpineItems(0, 0) && model.go(1), "Cannot show the first slice");
    const auto word = checkpoint(model).value("from").toString();
    require(model.goTo(word), "Cannot save the selected word");
    const auto before = checkpoint(model);
    const int end = ReaderLocationProbe::end(model);
    const auto slotsBefore = ldomDocument::koblazeFreeDocumentSlots();
    if (budget) {
        // Even with room for all rectangles, the longer page list can
        // outgrow the borrowed buffer. Only a foreground retry can grow it.
        EngineDocument tight(test::readerFonts());
        open(tight, files);
        tight.setChapterSlices(1);
        require(tight.showSpineItems(0, 0) && tight.go(1) && tight.goTo(word),
                "Cannot show the saved word in a tight page buffer");
        ReaderLocationProbe::useCandidate(tight, budget);
        const auto capacity = ReaderLocationProbe::trimPageBuffer(tight);
        require(!ReaderLocationProbe::grow(tight, [] { return true; })
                        && ReaderLocationProbe::end(tight) == end,
                "Speculative work grew the serialized page buffer");
        compareCheckpoint(before, checkpoint(tight), "page buffer exhausted");
        require(ReaderLocationProbe::grow(tight, {})
                        && ReaderLocationProbe::trimPageBuffer(tight) > capacity
                        && tight.position() == word,
                "Foreground layout did not recover from page buffer exhaustion");
        const auto minimum = ReaderLocationProbe::smallestCandidate(model);
        for (auto bytes : { minimum - 1, minimum }) {
            ReaderLocationProbe::useCandidate(model, bytes);
            bool started = false;
            require(!ReaderLocationProbe::grow(model,
                                               [&] {
                                                   started = started
                                                           || ReaderLocationProbe::replacing(model);
                                                   return true;
                                               }),
                    "An undersized candidate was accepted");
            require(started == (bytes == minimum) && ReaderLocationProbe::end(model) == end,
                    "Admission failure and exhaustion must be separate paths");
            compareCheckpoint(before, checkpoint(model), "private geometry exhausted");
        }
    }
    ReaderLocationProbe::useCandidate(model, budget);
    ReaderLocationProbe::refuseWrongPage(model);
    compareCheckpoint(before, checkpoint(model), "incorrect slice offset");
    for (int stop = 1;; ++stop) {
        int checks = 0;
        const auto idle = [&] {
            if (!ReaderLocationProbe::replacing(model))
                return true;
            require(ldomDocument::koblazeFreeDocumentSlots() == slotsBefore,
                    "Slice preparation consumed a document slot");
            return ++checks < stop;
        };
        if (ReaderLocationProbe::grow(model, idle)) {
            require(checks < stop && stop > 5 && ReaderLocationProbe::end(model) > end
                            && model.position() == word,
                    "The uninterrupted retry must grow the slice at the saved word");
            break;
        }
        require(checks >= stop && ReaderLocationProbe::end(model) == end
                        && !model.layoutInterrupted(),
                "A cancelled retry failed to restore the previous slice");
        compareCheckpoint(before, checkpoint(model), "interrupted retry");
    }
}

const QByteArray plate("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"400\" height=\"700\">"
                       "<rect width=\"400\" height=\"700\" fill=\"#888\"/></svg>");

// Place the writer beyond the initial layout, then stop as soon as its
// style changes. Private geometry must decline the same write entirely.
void interruptedStyleWrite(const QByteArray &css, const QByteArray &block,
                           const test::BookFiles &resources = {})
{
    const QByteArray paragraph = "<p>A <a href='#start'>light</a> in the house across the "
                                 "street and an open window.</p>";
    const auto files = styledBook(css,
                                  "<h1 id='start'>Title</h1>" + paragraph.repeated(60) + block
                                          + paragraph.repeated(60),
                                  resources);
    EngineDocument model(test::readerFonts()), control(test::readerFonts());
    for (auto *reader : { &model, &control }) {
        open(*reader, files);
        reader->setChapterSlices(1);
        require(reader->showSpineItems(0, 0) && ReaderLocationProbe::initialSlice(*reader),
                "Cannot show the slice before the style change");
    }
    const auto before = checkpoint(control);
    auto *node = ReaderLocationProbe::styleTarget(model);
    require(node && !node->getStyle().isNull(), "Missing styled element beyond the slice");
    const auto original = node->getStyle();
    bool changed = false;
    require(!ReaderLocationProbe::reachStyleTarget(model,
                                                   [&] {
                                                       changed = changed
                                                               || node->getStyle().get()
                                                                       != original.get();
                                                       return !changed;
                                                   })
                    && changed,
            "The dense layout must reach and interrupt a style replacement");
    require(node->getStyle().get() == original.get(), "A cancelled layout left a changed style");
    compareCheckpoint(before, checkpoint(model), "style change cancelled");

    ReaderLocationProbe::useCandidate(model, 1024 * 1024);
    bool started = false;
    require(!ReaderLocationProbe::reachStyleTarget(
                    model,
                    [&] {
                        started = started || ReaderLocationProbe::replacing(model);
                        return true;
                    })
                    && started,
            "The private layout must defer the style write");
    require(node->getStyle().get() == original.get(), "A rejected layout changed a style");
    compareCheckpoint(before, checkpoint(model), "style change deferred");
    require(ReaderLocationProbe::reachStyleTarget(model, {})
                    && ReaderLocationProbe::reachStyleTarget(control, {}),
            "The block must remain available to a foreground layout");
    require(model.pages() == control.pages(), "A deferred style change affected pagination");
    for (int page = 0; page < model.pages(); ++page)
        require(model.pageStart(page) == control.pageStart(page)
                        && model.image(page) == control.image(page),
                "A deferred style change affected the subsequent layout");
}

// Going back consumes a recorded slice start. It must still be there
// after cancellation, including when a second attempt stops as well.
void previousSliceContinuity(size_t budget)
{
    const auto files = styledBook("p { margin: .25em 0 }",
                                  "<h1 id='start'>Title</h1>"
                                          + QByteArray("<p>The <a href='#start'>light</a> fell "
                                                       "across the page and the table.</p>")
                                                    .repeated(260));
    EngineDocument model(test::readerFonts()), control(test::readerFonts());
    for (auto *reader : { &model, &control }) {
        open(*reader, files);
        reader->setChapterSlices(3);
        require(reader->showSpineItems(0, 0) && reader->go(0), "Cannot show the first slice");
        while (!ReaderLocationProbe::first(*reader))
            require(reader->turnInWindow(1), "Cannot turn into the second slice");
        require(reader->go(1) && reader->turnInWindow(-1) && reader->page() == 0,
                "Cannot return to the start of the second slice");
    }
    ReaderLocationProbe::useCandidate(model, budget);
    const int first = ReaderLocationProbe::first(model);
    const auto before = checkpoint(control);
    for (int stop : { 3, 10 }) {
        int checks = 0;
        model.prepareAhead([&] {
            if (ReaderLocationProbe::replacing(model))
                ++checks;
            return checks < stop;
        });
        require(checks >= stop && ReaderLocationProbe::first(model) == first,
                "Cancelling backward preparation lost the slice start");
        compareCheckpoint(before, checkpoint(model), "interrupted backward preparation");
    }
    model.prepareAhead([] { return true; });
    require(ReaderLocationProbe::first(model) < first, "Cannot retry backward preparation");
    compareCheckpoint(before, checkpoint(model), "accepted backward preparation");
    for (int direction : { -1, 1, 1 }) {
        require(model.turnInWindow(direction) && control.turnInWindow(direction),
                "Cannot retrace the previous slice");
        compareCheckpoint(checkpoint(control), checkpoint(model), "retracing the previous slice");
    }
}

// Keep a bookmark inside the page, where comparing the first word alone misses a jump.
void preparationContinuity(bool record, size_t budget)
{
    QByteArray body = "<h1 id='start'>Chapter One</h1>";
    for (int i = 0; i < 300; ++i)
        body += "<p>Paragraph " + QByteArray::number(i)
                + ". On a clear afternoon the <a href='#start'>light</a> spilled through the "
                  "windows and across the book on the table.</p>";
    const auto files = styledBook("a { color: black; text-decoration: none; }", body);
    const QJsonObject style{ { "font_pixels", 46 },          { "line_spacing", 150 },
                             { "margin_pixels", 48 },        { "top_margin_pixels", 21 },
                             { "bottom_margin_pixels", 21 }, { "font_face", "Libron" } };
    const auto write = [budget](const char *name, const QJsonObject &trace) {
        const auto json = QJsonDocument(trace).toJson(QJsonDocument::Compact);
        std::printf("%s %s %s\n", budget ? "private" : "snapshot", name, json.constData());
    };
    enum class Attempt { None, Finish, Stop, Late, Refuse, Lost };
    const auto run = [&](Attempt attempt, const char *name) {
        EngineDocument model(test::readerFonts());
        open(model, files, { 1072, 1352 }, 1, style);
        model.setChapterSlices(25);
        require(model.showSpineItems(0, 0) && model.pages() > 2 && model.go(model.pages() - 1),
                "Cannot open the last complete page");
        const auto position = checkpoint(model).value("from").toString();
        require(!position.isEmpty() && model.goTo(position) && model.position() == position
                        && position != model.pageStart(model.page()),
                "The saved word must be inside the page");
        const int end = ReaderLocationProbe::end(model);
        const auto before = checkpoint(model);
        ReaderLocationProbe::useCandidate(model, budget);
        if (attempt == Attempt::Refuse) {
            ReaderLocationProbe::refuseSnapshot(model);
        } else if (attempt != Attempt::None) {
            const auto prepare = [&] {
                int checks = 0;
                bool stopped = false;
                model.prepareAhead([&] {
                    if (stopped || !ReaderLocationProbe::replacing(model))
                        return !stopped;
                    ++checks;
                    if (attempt == Attempt::Late)
                        stopped = model.position() != position;
                    else if (attempt != Attempt::Finish && checks == 10) {
                        if (attempt == Attempt::Lost)
                            ReaderLocationProbe::dropSnapshot(model);
                        stopped = true;
                    }
                    return !stopped;
                });
                if (attempt == Attempt::Finish)
                    require(checks && ReaderLocationProbe::end(model) > end,
                            "Preparation did not advance the slice");
                else
                    require(stopped && ReaderLocationProbe::end(model) == end,
                            "Cancellation did not restore the slice");
            };
            prepare();
            if (!record && attempt == Attempt::Stop) {
                compareCheckpoint(before, checkpoint(model), "first interruption");
                prepare();
            }
        }
        const auto prepared = checkpoint(model);
        require(model.turnInWindow(-1), "Cannot reverse across the prepared page");
        const auto back = checkpoint(model);
        require(model.turnInWindow(1), "Cannot return to the prepared page");
        const auto returned = checkpoint(model);
        require(model.turnInWindow(1), "Cannot advance after preparing the slice");
        const auto next = checkpoint(model);
        require(model.goTo(position) && model.applyAppearance({}, { 1352, 1072 })
                        && model.position() == position,
                "Rotation moved the saved word");
        const auto landscape = checkpoint(model);
        require(model.applyAppearance(appearance::Patch(QJsonObject{ { "font_pixels", 41 } }))
                        && model.position() == position,
                "Appearance change moved the saved word");
        const auto reflow = checkpoint(model);
        require(model.applyAppearance(appearance::Patch(QJsonObject{ { "font_pixels", 46 } }),
                                      { 1072, 1352 })
                        && model.position() == position,
                "Returning to the original viewport moved the saved word");
        const QJsonObject trace{ { "before", before }, { "prepared", prepared },
                                 { "back", back },     { "returned", returned },
                                 { "next", next },     { "landscape", landscape },
                                 { "reflow", reflow }, { "portrait", checkpoint(model) } };
        if (record)
            write(name, trace);
        return trace;
    };
    const auto control = run(Attempt::None, "control");
    // Capture older engines even if they lose the anchor. The normal
    // regression test below independently enforces the intended behavior.
    if (record) {
        run(Attempt::Finish, "finished");
        run(Attempt::Stop, "cancelled");
        const auto position = control["before"].toObject()["position"].toString();
        auto options = style;
        options["position"] = position;
        options["koblaze_first_spine_item"] = 0;
        EngineDocument cold(test::readerFonts());
        cold.setChapterSlices(25);
        open(cold, files, { 1072, 1352 }, 1, options);
        require(cold.partOfBook() && cold.position() == position && !cold.openedFromCache(),
                "Cold opening did not restore the saved word");
        ReaderLocationProbe::useCandidate(cold, budget);
        const auto opened = checkpoint(cold);
        while (cold.refinePageEstimate()) { }
        const auto measured = checkpoint(cold);
        require(cold.prepareFullDocument({}) == Engine::FullDocument::Ready,
                "Cannot prepare the whole book from the restored chapter");
        const auto ready = checkpoint(cold);
        require(cold.setChapterMode(false, {}, {}) && !cold.partOfBook(),
                "Cannot adopt the prepared whole book");
        write("handoff",
              { { "cold", opened },
                { "measured", measured },
                { "ready", ready },
                { "adopted", checkpoint(cold) } });
        return;
    }
    const auto check = [&](Attempt attempt, const char *name) {
        const auto actual = run(attempt, name);
        for (auto it = control.begin(); it != control.end(); ++it)
            compareCheckpoint(it.value().toObject(), actual.value(it.key()).toObject(),
                              qPrintable(QString::fromLatin1(name) + ' ' + it.key()));
    };
    check(Attempt::Finish, "finished");
    check(Attempt::Stop, "cancelled");
    check(Attempt::Late, "after relocation");
    check(Attempt::Refuse, "snapshot refused");
    check(Attempt::Lost, "snapshot lost");
}

// Sentences of varied length, so that page breaks fall in many places.
QByteArray prose(int seed, int sentences)
{
    static const QByteArray words[] = { "reader",   "chapter", "keeps", "the",  "page",
                                        "turning",  "quietly", "while", "a",    "lantern",
                                        "flickers", "beside",  "old",   "town", "walls" };
    QByteArray text;
    for (int sentence = 0; sentence < sentences; ++sentence) {
        const int length = 4 + (seed * 7 + sentence * 5) % 13;
        for (int word = 0; word < length; ++word)
            text += words[(seed * 3 + sentence * 11 + word * 7) % 15]
                    + QByteArray(word + 1 < length ? " " : ". ");
    }
    return text;
}

void fontChangeContinuity()
{
    QByteArray body;
    for (int i = 0; i < 80; ++i)
        body += "<p>" + prose(i, 4) + "</p>";
    const auto files = styledBook("p { hyphens: none }", body);
    enum class Mode { Whole, Sliced, Hybrid, Spread };
    for (auto mode : { Mode::Whole, Mode::Sliced, Mode::Hybrid, Mode::Spread }) {
        EngineDocument model(test::readerFonts());
        const bool spread = mode == Mode::Spread;
        open(model, files, spread ? QSize(1200, 800) : QSize(600, 800), spread ? 2 : 1);
        if (mode == Mode::Sliced) {
            model.setChapterSlices(8);
            require(model.showSpineItems(0, 0), "Cannot open the chapter");
        }
        // A previous reflow put text above the last turn's anchor.
        require(model.go(4)
                        && model.applyAppearance({}, spread ? QSize(1220, 740) : QSize(620, 740)),
                "Cannot reflow the test page");
        const auto word = model.annotationPageEdges().first;
        const auto original = pageRecord(model);
        require(!word.text.isEmpty() && !word.rectangles.isEmpty()
                        && word.start != model.position(),
                "The old turn must be inside the displayed page");
        EngineDocument preview(test::readerFonts());
        QString error;
        require(preview.openPreview(model, model.viewport(), &error), qPrintable(error));
        for (int pixels : { 42, 26, 36, 28 }) {
            const appearance::Patch edit(QJsonObject{ { "font_pixels", pixels } });
            require(preview.applyAppearance(edit) && preview.position() == word.start,
                    "The preview lost the opening word");
            const bool switchMode = mode == Mode::Hybrid && pixels == 42;
            require(switchMode ? model.setChapterMode(true, edit, {}) : model.applyAppearance(edit),
                    "Cannot resize the font");
            require(model.position() == word.start
                            && !model.rangeRects(word.start, word.end).isEmpty(),
                    "Changing the font size hid the original opening word");
        }
        require(pageRecord(model) == original, "Restoring the font moved the page");
    }
}

// One layout reaches a place far in a long spine item. The pages there, and
// the pages before and after it, are those of the whole book, with and
// without the work that idle time does ahead. The page counts of the parts
// that were read stay exact when the slices overlap.
void farPlaces(const char *what, const QByteArray &css, const QByteArray &body, int slicePages)
{
    const auto files = styledBook(css, body);
    const QSize viewport(420, 560);
    EngineDocument whole(test::readerFonts());
    open(whole, files, viewport);
    // The turns revisit the same pages. After each settings change we need
    // only the current page and the next one from the new layout.
    QVector<QString> pages(whole.pages());
    const auto check = [&](EngineDocument &model, int page, const char *step) {
        require(whole.go(page), "Cannot go to a page of the whole book");
        if (pages[page].isEmpty())
            pages[page] = pageRecord(whole);
        const bool same = pageRecord(model) == pages[page];
        if (!same)
            std::printf("%s, %s: page %d of %d differs\n", what, step, page + 1, int(pages.size()));
        require(same, "A far place in a slice shows another page than the whole book");
    };
    // `ahead`: 0 for no work ahead, 1 for all of it, 2 for work that stops.
    for (int ahead = 0; ahead < 3; ++ahead) {
        EngineDocument model(test::readerFonts());
        open(model, files, viewport);
        model.setChapterSlices(slicePages);
        require(model.showSpineItems(0, 0), "Cannot open the long spine item");
        int step = 0;
        const auto prepare = [&] {
            if (ahead == 1) {
                model.prepareAhead();
            } else if (ahead == 2) {
                const int limit = (++step * 7) % 45;
                int checks = 0;
                model.prepareAhead([&] { return ++checks <= limit; });
            }
        };
        for (const double fraction : { 0.7, 0.2, 0.95, 0.5 }) {
            int page = int(pages.size() * fraction);
            require(whole.go(page), "Cannot go to the far page of the whole book");
            require(model.goTo(whole.pageStart(page)), "A far place has no page in its slice");
            check(model, page, "jump");
            // One layout reaches the place, so it is far in its slice.
            require(fraction != 0.7 || model.page() > 2 * slicePages,
                    "A far place got a chain of short slices");
            for (int turn = 0; turn < 3 * slicePages && page + 1 < pages.size(); ++turn) {
                prepare();
                check(model, page, "work ahead");
                require(model.turnInWindow(1), "A slice ends before its spine item");
                check(model, ++page, "forward");
            }
            for (int turn = 0; turn < 6 * slicePages && page > 0; ++turn) {
                prepare();
                check(model, page, "work before");
                require(model.turnInWindow(-1), "A slice starts after its spine item");
                check(model, --page, "backward");
            }
        }
        // Read all of it, turn back over a few slices, and read on. Every
        // page then has its real number.
        require(model.go(0) && model.goTo(whole.pageStart(0)), "Cannot go back to the start");
        for (int page = 0; page + 1 < pages.size(); ++page) {
            prepare();
            require(model.turnInWindow(1), "Reading on stopped inside the spine item");
        }
        for (int direction : { -1, 1 }) {
            for (int turn = 0; turn < qMin(5 * slicePages, int(pages.size()) - 1); ++turn) {
                prepare();
                require(model.turnInWindow(direction), "Cannot turn over the read slices");
                const auto rough = model.roughPages();
                const int page = direction < 0
                        ? int(pages.size()) - 2 - turn
                        : int(pages.size()) + turn - qMin(5 * slicePages, int(pages.size()) - 1);
                if (rough.page != page + 1 || rough.pages != pages.size() || rough.pagesEstimated)
                    std::printf("%s: page %d of %d is shown as %d of %d\n", what, page + 1,
                                int(pages.size()), rough.page, rough.pages);
                require(rough.page == page + 1 && rough.pages == pages.size()
                                && !rough.pagesEstimated,
                        "A spine item that was read lost its real page numbers");
            }
        }
    }
    // A change of settings far in the spine item keeps the place.
    EngineDocument model(test::readerFonts());
    open(model, files, viewport);
    model.setChapterSlices(slicePages);
    require(model.showSpineItems(0, 0), "Cannot open the long spine item");
    require(whole.go(int(pages.size() * 0.6)) && model.goTo(whole.pageStart(whole.page())),
            "Cannot go to the place of the settings change");
    for (const auto &change :
         { QJsonObject{ { "font_pixels", 34 } }, QJsonObject{ { "margin_pixels", 50 } },
           QJsonObject{ { "line_spacing", 170 } } }) {
        require(whole.applyAppearance(appearance::Patch(change))
                        && model.applyAppearance(appearance::Patch(change)),
                "Cannot change the settings far in a spine item");
        const int page = whole.page();
        pages = QVector<QString>(whole.pages());
        check(model, page, "settings");
        require(model.turnInWindow(1), "Cannot read on after the change");
        check(model, page + 1, "forward after settings");
        require(model.turnInWindow(-1), "Cannot turn back after the change");
        check(model, page, "backward after settings");
    }
}

// Reads every page forward and back by turns, with and without work ahead,
// and turns once from a jump to every page. Each page shown has to be the page
// that the whole book shows after the same turns, also with hidden sections.
void sameTurns(const char *what, const QByteArray &css, const QByteArray &body, QSize viewport,
               int columns = 1, const QJsonObject &extra = {}, const test::BookFiles &images = {})
{
    const auto files = styledBook(css, body, images);
    EngineDocument whole(test::readerFonts());
    open(whole, files, viewport, columns, extra);
    require(whole.go(0), "Cannot go to the first page");
    QStringList pages{ pageRecord(whole) }, starts{ whole.pageStart(whole.page()) };
    for (int next; (next = whole.turnTarget(whole.page(), 1)) != whole.page();) {
        require(whole.go(next), "Cannot turn a page of the whole book");
        pages.append(pageRecord(whole));
        starts.append(whole.pageStart(next));
    }
    require(pages.size() > 4, "The book is too short for slices");
    for (const int slicePages : { 1, 2, 3, 6 }) {
        const auto check = [&](EngineDocument &model, int page, const char *step) {
            const auto shown = pageRecord(model);
            if (shown != pages.value(page))
                std::printf("%s, slices of %d, %s: page %d of %d shows page %d\n", what, slicePages,
                            step, page + 1, int(pages.size()), int(pages.indexOf(shown)) + 1);
            require(shown == pages.value(page), "A turn in slices shows another page");
            // A page count that is not an estimate has to be the real one.
            // Hidden pages have numbers too, and are not in `pages`.
            const auto rough = model.roughPages();
            if (extra.contains("hide_nonlinear_fragments") || rough.pagesEstimated)
                return;
            if (rough.page != page + 1 || rough.pages != pages.size())
                std::printf("%s, slices of %d, %s: page %d of %d is shown as %d of %d\n", what,
                            slicePages, step, page + 1, int(pages.size()), rough.page, rough.pages);
            require(rough.page == page + 1 && rough.pages == pages.size(),
                    "An exact page number in slices is wrong");
        };
        for (const bool ahead : { false, true }) {
            EngineDocument model(test::readerFonts());
            open(model, files, viewport, columns, extra);
            model.setChapterSlices(slicePages);
            require(model.showSpineItems(0, 0) && model.goTo(starts[0]), "Cannot open the book");
            const auto turn = [&](int &page, int direction, const char *step) {
                if (ahead) {
                    model.prepareAhead();
                    check(model, page, "work ahead");
                }
                require(model.turnInWindow(direction), "A turn stopped inside the spine item");
                check(model, page += direction, step);
            };
            int page = 0;
            while (page + 1 < pages.size())
                turn(page, 1, "forward");
            while (page > 0)
                turn(page, -1, "backward");
            for (int from = 0; from < pages.size(); ++from) {
                for (const int direction : { 1, -1 }) {
                    page = from;
                    require(model.goTo(starts[from]), "Cannot jump to a page");
                    check(model, page, "jump");
                    if (page + direction >= 0 && page + direction < pages.size())
                        turn(page, direction, "turn after a jump");
                }
            }
        }
    }
}

// Compare turns and jumps across slice boundaries with the whole book.
void sameTurns()
{
    const auto paragraphs = [](int seed, int count) {
        QByteArray text;
        for (int i = 0; i < count; ++i)
            text += "<p>" + prose(seed + i, 3 + (seed + i) % 4) + "</p>";
        return text;
    };
    // A turn that skips a hidden section can land on the last page of the
    // layout, which stops where the layout stops.
    const QJsonObject hide{ { "hide_nonlinear_fragments", true } };
    for (const int before : { 5, 7, 8, 10 }) {
        const auto body = paragraphs(before, before) + "<div class=\"n\">" + paragraphs(1, 2)
                + "</div>" + paragraphs(3, 9) + "<div class=\"n\">" + paragraphs(5, 1) + "</div>"
                + paragraphs(4, 6);
        sameTurns("hidden sections", ".n { -cr-hint: non-linear }", body, { 600, 800 }, 1, hide);
        sameTurns("hidden sections in columns",
                  ".n { -cr-hint: non-linear } p { margin: 1em 0; widows: 3; orphans: 3 }", body,
                  { 1072, 758 }, 2, hide);
    }
    // Reduced from random books. "[seed,n]" stands for n sentences.
    const auto book = [](QByteArray text) {
        for (int at; (at = text.indexOf('[')) >= 0;) {
            const int end = text.indexOf(']', at);
            const auto numbers = text.mid(at + 1, end - at - 1).split(',');
            text.replace(at, end - at + 1, prose(numbers[0].toInt(), numbers[1].toInt()));
        }
        return text;
    };
    const test::BookFiles images{
        { "plate.svg",
          "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"400\" height=\"700\">"
          "<rect width=\"400\" height=\"700\" fill=\"#888\"/></svg>" }
    };
    // The page of an image has no text of its own, so it starts at the same
    // character as the page after it. The page counts must not lose it.
    sameTurns("an image page at the end of a slice", "p { margin: .5em 0 }",
              book("<blockquote><p>[68,49]</p></blockquote><blockquote><p>[72,6]</p></blockquote>"
                   "<p>[73,68]</p>"
                   "<div style='border:2px solid;padding:30px;margin:21px 0'><p>[75,9]</p>"
                   "<p>[1075,1]</p></div><p>[76,1]</p><p>[77,2]</p>"
                   "<div style='border:4px solid;padding:5px;margin:31px 0'><p>[79,4]</p>"
                   "<p>[1079,5]</p></div><p>[80,4]</p>"
                   "<div style='border:2px solid;padding:28px;margin:22px 0'><p>[81,6]</p>"
                   "<p>[1081,3]</p></div><div><img src='plate.svg' alt='' style='height:437px'/>"
                   "</div><div style='border:5px solid;padding:29px;margin:9px 0'><p>[83,7]</p>"
                   "<p>[1083,2]</p></div><p>[84,33]</p><p>[86,9]</p>"),
              { 600, 800 }, 1, { { "font_pixels", 23 }, { "line_spacing", 100 } }, images);
    // The layout has to go on after a heading at the end of the last page.
    sameTurns("a heading at the end of a slice",
              "p { margin: 1.3em 0; text-indent: 1em } body { writing-mode: vertical-rl }",
              book("<p>[45,30]</p><h2>[48,1]</h2><p>[50,9]</p><p>[51,9]</p>"
                   "<div><img src='plate.svg' alt='' style='height:586px'/></div><p>[55,6]</p>"
                   "<p>[56,1]</p><p>[57,9]</p><p>[58,9]</p><h2>[59,1]</h2><p>[61,8]</p>"
                   "<p>[62,9]</p><p>[63,2]</p><h2>[64,1]</h2><p>[65,6]</p><p>[66,3]</p>"
                   "<h2>[67,1]</h2><p>[69,7]</p><h2>[70,1]</h2><p>[71,46]</p><p>[72,9]</p>"
                   "<h2>[74,1]</h2><p>[75,9]</p><p>[77,8]</p>"),
              { 600, 800 }, 1, {}, images);
    // In vertical text the length of a box comes from everything in it.
    sameTurns("a box in vertical text", "p { margin: 0 } body { writing-mode: vertical-rl }",
              book("<h2>[39,1]</h2><p>[40,1]</p><p>[45,8]</p><p>[55,61]</p>"
                   "<div style='border:3px solid;padding:36px;margin:26px 0'><p>[56,3]</p>"
                   "<p>[1056,1]</p></div>"),
              { 600, 800 }, 1, { { "font_pixels", 64 } });
    // A float moves the end of a slice to a page before the place that the
    // slice was laid out for.
    for (const int between : { 4, 7, 9 }) {
        QByteArray body = paragraphs(between, 2);
        for (int i = 0; i < 4; ++i)
            body += "<div class=\"f\">" + prose(i, 9) + "</div>" + paragraphs(i, between);
        sameTurns("floats",
                  ".f { float: right; width: 45%; border: 1px solid } p { margin: .4em 0 }", body,
                  { 600, 800 });
    }
}

void farPlaces()
{
    // Paragraphs of one height: no page starts a paragraph for a long time.
    QByteArray regular = "<h1>Chapter One</h1>";
    for (int i = 0; i < 260; ++i)
        regular += "<p>Paragraph " + QByteArray::number(i) + ". " + prose(3, 4) + "</p>";
    farPlaces("regular paragraphs", "p { margin: 0 }", regular, 4);
    // Headings that stay with the text after them, rules and notes between.
    QByteArray varied;
    for (int i = 0; i < 230; ++i) {
        if (i % 9 == 0)
            varied += "<h2>Part " + QByteArray::number(i) + "</h2><h3>In which it goes on</h3>";
        if (i % 13 == 5)
            varied += "<hr/><blockquote><p>" + prose(i, 2) + "</p></blockquote>";
        varied += "<p>" + prose(i, 2 + i % 5) + "</p>";
    }
    farPlaces("headings and rules",
              "h2, h3 { page-break-after: avoid } p { margin: 0.4em 0 } hr { margin: 1em 20% }",
              varied, 4);
    // A table and a paragraph that are each longer than several slices.
    QByteArray blocks = "<p>" + prose(1, 300) + "</p><table>";
    for (int i = 0; i < 120; ++i)
        blocks += "<tr><td>" + prose(i, 2) + "</td><td>" + prose(i + 1, 1) + "</td></tr>";
    blocks += "</table>";
    for (int i = 0; i < 60; ++i)
        blocks += "<p>" + prose(i, 3 + i % 4) + "</p>";
    farPlaces("long blocks", "td { vertical-align: top }", blocks, 4);
}

// A slice can start on a page with only line breaks. Its position is then not
// the one that the page has in another slice. Work ahead that lays out the
// slice before it must still find the page on the screen.
void startOnEmptyPage(const QByteArray &css, const QByteArray &empty, const QByteArray &next)
{
    for (int before = 12; before < 24; ++before) {
        QByteArray body;
        for (int part = 0; part < 3; ++part) {
            for (int i = 0; i < before; ++i)
                body += "<p>" + prose(i + part, 5) + "</p>";
            auto after = next;
            body += empty + after.replace("%1", prose(part, 1));
        }
        const auto files = styledBook(css, body, { { "plate.svg", plate } });
        EngineDocument whole(test::readerFonts()), model(test::readerFonts());
        open(whole, files);
        QStringList pages;
        for (int page = 0; page < whole.pages(); ++page)
            pages.append(test::pageChecksum(whole.image(page)));
        open(model, files);
        model.setChapterSlices(2);
        require(model.showSpineItems(0, 0) && model.go(0), "Cannot open the book");
        int page = 0;
        const auto check = [&](const char *step) {
            const auto shown = test::pageChecksum(model.image(model.page()));
            if (shown != pages[page])
                std::printf("an empty page, %d, %s: page %d of %d shows page %d\n", before, step,
                            page + 1, int(pages.size()), int(pages.indexOf(shown)) + 1);
            require(shown == pages[page], "Another page shows after an empty page");
        };
        for (const int direction : { 1, -1 }) {
            while (page + direction >= 0 && page + direction < pages.size()) {
                model.prepareAhead();
                check("work ahead");
                require(model.turnInWindow(direction), "A turn stopped in the chapter");
                page += direction;
                check("turn");
            }
        }
    }
}

void startOnEmptyPage()
{
    startOnEmptyPage("h2 { page-break-before: always } p { margin: 1em 0 } div { height: 4em }",
                     "<div>\n<br/>\n<br/>\n<br/>\n<br/>\n</div>", "<h2>%1</h2>");
    // The page of the image has the same text before it as the paragraph after
    // it, which starts with white space that is not shown.
    startOnEmptyPage("div, .n { page-break-before: always } p { margin: 1em 0 }",
                     "<div><img src=\"plate.svg\" alt=\"\"/></div>", "<p class=\"n\">\n%1</p>");
}

// Until the whole book is counted, the page numbers come from an estimate that
// can differ much from the real pages. A turn still moves the number by one,
// also into another slice. Work ahead and opening the book again keep it.
void steadyNumbers(const char *what, const QByteArray &css, const QByteArray &body)
{
    auto files = styledBook(
            css, body,
            { { "next.xhtml", test::publisherHtml(prose(3, 900)) }, { "plate.svg", plate } },
            "<itemref idref=\"next.xhtml\"/>");
    setChapterModeOverride(1);
    qputenv("KOBALT_CHAPTER_PAGES", "4");
    const auto restore = qScopeGuard([] {
        setChapterModeOverride(-1);
        qunsetenv("KOBALT_CHAPTER_PAGES");
    });
    for (const bool ahead : { false, true }) {
        EngineDocument model(test::readerFonts());
        open(model, files);
        while (model.refinePageEstimate()) { }
        auto rough = model.roughPages();
        require(rough.page == 1 && rough.pagesEstimated, "The book starts with a counted page");
        const auto check = [&](EngineDocument &document, int page, const char *step) {
            const auto now = document.roughPages();
            if (now.page != page || now.itemPage != page || !now.pagesEstimated)
                std::printf("%s, %s: page %d is shown as %d of %d, in the chapter %d of %d\n", what,
                            step, page, now.page, now.pages, now.itemPage, now.itemPages);
            require(now.page == page && now.itemPage == page && now.pagesEstimated,
                    "An estimated page number does not follow the turns");
        };
        QStringList starts{ model.pageStart(model.page()) };
        int page = 1;
        const auto turn = [&](int direction, const char *step) {
            if (ahead) {
                model.prepareAhead();
                check(model, page, "work ahead");
            } else {
                model.previewTurn(direction, {});
                check(model, page, "preview");
            }
            require(model.turnInWindow(direction), "A turn stopped in the chapter");
            check(model, page += direction, step);
        };
        while (page < 50) {
            turn(1, "forward");
            starts.append(model.pageStart(model.page()));
        }
        for (int i = 0; i < 9; ++i)
            turn(-1, "backward");
        while (page > 1)
            turn(-1, "backward");
        // Open the book again at places in later slices. After a jump the
        // number comes from the estimate, and need not be the real page. The
        // way to the place decides in which slice it is.
        for (int to = 20; !ahead && to < starts.size(); to += 3) {
            for (const auto &from : { starts.last(), starts.first() }) {
                require(model.goTo(from), "Cannot jump in the chapter");
                model.roughPages();
                require(model.goTo(starts[to]), "Cannot jump back");
                page = model.roughPages().page;
                const auto state = model.state();
                EngineDocument again(test::readerFonts());
                open(again, files, { 600, 800 }, 1, state);
                require(again.pageStart(again.page()) == starts[to],
                        "The book opens at another page");
                while (again.refinePageEstimate()) { }
                check(again, page, "opened again");
                require(again.turnInWindow(1), "A turn stopped in the chapter");
                check(again, page + 1, "forward after opening again");
                // This setting lays the chapter out again and keeps its pages.
                require(model.applyAppearance(
                                appearance::Patch({ { "normalize_text_colors", to % 2 > 0 } })),
                        "Cannot change the text colors");
                require(model.pageStart(model.page()) == starts[to], "The page moved");
                check(model, page, "another text color");
            }
        }
    }
}

// A chapter that is laid out in idle time gives its pages to the count of the
// book, also when it takes more than one slice.
void countPreviousChapter()
{
    QByteArray body;
    for (int i = 0; i < 120; ++i)
        body += "<p>" + prose(i, 3 + i % 5) + "</p>";
    const auto files =
            styledBook("", body, { { "next.xhtml", test::publisherHtml(prose(3, 900)) } },
                       "<itemref idref=\"next.xhtml\"/>");
    EngineDocument one(test::readerFonts()), model(test::readerFonts());
    open(one, files);
    one.setChapterSlices(100000);
    require(one.showSpineItems(0, 0), "Cannot open the chapter");
    open(model, files);
    model.setChapterSlices(4);
    require(model.showSpineItems(1, 1) && model.go(0), "Cannot open the next chapter");
    while (model.turnInWindow(1)) { }
    require(model.showSpineItems(1, 1) && model.go(0), "Cannot go back to the start");
    while (model.refinePageEstimate()) { }
    model.prepareAhead();
    require(model.turnInWindow(-1), "Cannot turn back into the chapter");
    const auto rough = model.roughPages();
    require(!rough.pagesEstimated && rough.page == one.pages(),
            qPrintable(QString("A chapter laid out ahead is not counted: %1 of %2, not %3")
                               .arg(rough.page)
                               .arg(rough.pages)
                               .arg(one.pages())));
}

// One paragraph holds the whole chapter. The slice hides its last pages, and
// later shows them without a new layout. A place on them then has its page.
void findRevealedPages()
{
    int hidden = 0;
    for (int sentences = 60; sentences <= 160; sentences += 20) {
        const auto files = styledBook("", "<p>" + prose(2, sentences) + "</p>");
        EngineDocument one(test::readerFonts()), model(test::readerFonts());
        open(one, files);
        const auto place = one.pageStart(one.pages() - 1);
        open(model, files);
        model.setChapterSlices(4);
        require(model.showSpineItems(0, 0) && model.go(0), "Cannot open the chapter");
        const bool was = model.pagesOf({ place }).value(0) < 0;
        hidden += was;
        while (model.turnInWindow(1)) { }
        require(model.pageStart(model.page()) == place
                        && model.pagesOf({ place }).value(0) == model.page(),
                "A place on a revealed page has no page");
    }
    require(hidden > 0, "No slice hides its last pages");
}

void steadyNumbers()
{
    // Every page starts inside a paragraph.
    QByteArray regular, mixed;
    for (int i = 0; i < 260; ++i)
        regular += "<p>" + prose(5, 4) + "</p>";
    for (int i = 0; i < 160; ++i)
        mixed += (i % 9 ? "" : "<h2>" + prose(i, 1) + "</h2>") + "<p>" + prose(i, 3 + i % 5)
                + "</p>";
    steadyNumbers("regular paragraphs", "p { margin: 0 30% }", regular);
    // White space that is not shown can start a paragraph.
    steadyNumbers("white space", "p { margin: 3em 25% } h2 { margin: 2em 0 }",
                  QByteArray(mixed).replace("<p>", "<p>\n"));
    steadyNumbers("headings", "p { margin: 3em 25% } h2 { margin: 2em 0 }", mixed);
    // A slice can end after a page without text. That page has the same text
    // before it as the first page of the next slice.
    QByteArray plates;
    for (int i = 0; i < 160; ++i)
        plates += "<p>" + prose(i, 3 + i % 5) + "</p>"
                + (i % 3 ? "" : "<div><img src=\"plate.svg\" alt=\"\"/></div>");
    steadyNumbers("pages without text",
                  "p { margin: 1em 25% } div, div + p { page-break-before: always }", plates);
}

// Work ahead prepares the slice before after a turn back. A jump ends that:
// near the end of a slice the next one is due, as for a reader who never
// turned back.
void jumpAfterTurnBack()
{
    // Every page starts inside a paragraph, so the slice grows.
    const auto files = styledBook("p { margin: 0 30% }",
                                  QByteArray("<p>" + prose(5, 4) + "</p>").repeated(260));
    for (const bool byPosition : { false, true }) {
        QStringList prepared;
        for (const bool turnBack : { false, true }) {
            EngineDocument model(test::readerFonts());
            open(model, files);
            model.setChapterSlices(4);
            require(model.showSpineItems(0, 0) && model.go(0), "Cannot open the chapter");
            const int last = model.pages() - 1;
            if (turnBack)
                require(model.turnInWindow(1) && model.turnInWindow(-1), "Cannot turn back");
            require(byPosition ? model.goTo(model.pageStart(last)) : model.go(last),
                    "Cannot jump in the slice");
            const auto before = model.pageStart(0) + ' ' + QString::number(model.pages());
            const auto page = pageRecord(model);
            model.prepareAhead([] { return true; });
            require(pageRecord(model) == page, "Work ahead moved the page");
            prepared.append(model.pageStart(0) + ' ' + QString::number(model.pages()));
            require(prepared.last() != before, "Work ahead did not prepare the next slice");
        }
        require(prepared[0] == prepared[1], "A turn back still counts after a jump");
    }
}

// In Großstadt, "ss" matches both ß and ßs. The two ranges start at the
// same character, even when they arrive in different batches.
void overlappingSearchHits()
{
    const auto filler = QByteArray("<p>One more line of text.</p>").repeated(500);
    const auto files = styledBook("", "<p>STRASSE</p>" + filler + "<p>Großstadt</p>" + filler);
    EngineDocument model(test::readerFonts());
    open(model, files);
    const auto ranges = [&](int maximum) {
        QVector<SearchHit> hits;
        SearchBatch batch;
        for (int call = 0; !batch.done && call < 100; ++call) {
            batch = model.searchText("ss", batch.cursor, maximum, SearchScope::Book, {}, false);
            hits += batch.hits;
            if (maximum == 1 && hits.size() >= 2 && !batch.hits.isEmpty()) {
                model.searchDetails({ hits.first() }, SearchScope::Book, {});
                // Replay after each overlapping hit. After the longer one,
                // neither range may appear again.
                batch.cursor.block = batch.cursor.offset = 0;
                batch.cursor.previousStart.clear();
                batch.cursor.previousEnd.clear();
            }
        }
        require(batch.done, "Search did not finish");
        QVector<QPair<QString, QString>> result;
        for (const auto &hit : hits)
            result.append(qMakePair(hit.start, hit.end));
        return result;
    };
    const auto expected = ranges(20);
    require(expected.size() == 3 && expected[1].first == expected[2].first
                    && expected[1].second != expected[2].second,
            "The whole book must have two overlapping hits after the first hit");
    model.setChapterSlices(4);
    require(model.showSpineItems(0, 0) && model.goToFraction(1), "Cannot open the last slice");
    for (const int maximum : { 1, 20 })
        require(ranges(maximum) == expected, "Chapter search lost an overlapping match");
}

// The details of some results can lay out another slice between two batches of
// a search. The next batch still goes on where the search was.
void searchBetweenDetails()
{
    QByteArray body;
    for (int i = 0; i < 400; ++i)
        body += "<p>" + prose(i, 3 + i % 5) + "</p>";
    const auto files = styledBook("p { margin:0 }", body);
    const auto starts = [](const QVector<SearchHit> &hits) {
        QStringList result;
        for (const auto &hit : hits)
            result.append(hit.start);
        return result;
    };
    EngineDocument whole(test::readerFonts());
    open(whole, files);
    // One call stops after a few milliseconds, also without a slice.
    QVector<SearchHit> all;
    SearchBatch part;
    do {
        part = whole.searchText("lantern", part.cursor, 512, SearchScope::Book, {}, false);
        all += part.hits;
    } while (!part.done);
    const auto expected = starts(all);
    require(expected.size() > 400, "The fixture needs more search results");
    for (const bool visible : { true, false }) {
        for (const int maximum : { 7, 40 }) {
            EngineDocument model(test::readerFonts());
            open(model, files);
            model.setChapterSlices(25);
            QString error;
            require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
            QVector<SearchHit> hits;
            SearchBatch batch;
            do {
                batch = model.searchText("lantern", batch.cursor, maximum, SearchScope::Book, {},
                                         false);
                hits += batch.hits;
                // The rows on screen are from this batch or an earlier one.
                const auto rows = visible ? batch.hits.mid(0, 8) : hits.mid(hits.size() / 2, 1);
                if (!batch.done && !batch.hits.isEmpty())
                    model.searchDetails(rows, SearchScope::Book, {});
            } while (!batch.done && hits.size() <= 2 * expected.size());
            require(starts(hits) == expected,
                    "The details of a result made the search repeat or skip others");
        }
    }
    // Other work can stop a search at any result, also at one that the slice only
    // lays out for the next one. The details then move the layout.
    int stopped = 0;
    for (const int row : { 2, 3, 5 }) {
        EngineDocument model(test::readerFonts());
        open(model, files);
        model.setChapterSlices(4);
        require(model.showSpineItems(0, 0) && model.go(0), "Cannot open the chapter");
        QVector<SearchHit> hits;
        SearchBatch batch;
        int detailed = 0;
        for (int call = 0; !batch.done && hits.size() <= 2 * expected.size(); ++call) {
            int checks = call % 2 ? 4 + call % 29 : INT_MAX;
            batch = model.searchText("lantern", batch.cursor, 40, SearchScope::Book, {}, false,
                                     [&checks] { return --checks > 0; });
            hits += batch.hits;
            stopped += checks <= 0;
            // Only after new results, so that a slow machine gets further.
            if (!batch.done && checks <= 0 && hits.size() > detailed) {
                detailed = hits.size();
                model.searchDetails(hits.mid(hits.size() / row, 1), SearchScope::Book, {});
            }
        }
        if (starts(hits) != expected)
            std::printf("details of row 1/%d: %d results of %d\n", row, int(hits.size()),
                        int(expected.size()));
        require(starts(hits) == expected, "A search that stops often repeats or skips results");
    }
    require(stopped > 20, "The search did not stop");
}

// The first layout of a book that opens far in a chapter lays out much text,
// and uses the fast shaping for it.
void shapingOfFirstLayout()
{
    QByteArray body;
    for (int i = 0; i < 700; ++i)
        body += "<p>" + prose(i, 3 + i % 5) + "</p>";
    const auto files = styledBook("p { margin: 0 }", body);
    setChapterModeOverride(1);
    qputenv("KOBALT_CHAPTER_PAGES", "4");
    const auto restore = qScopeGuard([] {
        setChapterModeOverride(-1);
        qunsetenv("KOBALT_CHAPTER_PAGES");
    });
    auto state = settings;
    for (const bool far : { false, true }) {
        EngineDocument model(test::readerFonts());
        bool fast = false;
        QString error;
        // The opening asks during its layouts whether it has to stop.
        require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                    { 600, 800 }, state, &error, {}, nullptr, {}, {},
                                    [&] {
                                        fast |= koblazeWordWidths();
                                        return false;
                                    }),
                qPrintable(error));
        require(fast == far, "The first layout of a slice uses the wrong shaping");
        require(model.goToFraction(0.9), "Cannot go to the end of the chapter");
        state = model.state();
    }
}
} // namespace

// Check layout, search and navigation across slices of long chapters.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
#if __has_include(<koblaze.h>)
    const auto group = app.arguments().value(1);
    require(argc == 1
                    || (argc == 2
                        && (group == "layout" || group == "turns" || group == "continuity"
                            || group == "trace")),
            "Expected layout, turns, continuity, trace or no argument");
    if (group == "trace") {
        for (size_t budget : { 0, 1024 * 1024 })
            preparationContinuity(true, budget);
        return 0;
    }
    if (argc == 1 || group == "turns") {
        startOnEmptyPage();
        sameTurns();
        if (group == "turns")
            return 0;
    }

    if (argc == 1 || group == "continuity") {
        fontChangeContinuity();
        interruptedStyleWrite(
                "table { border-collapse: collapse; border: solid } td { border: solid }",
                "<table id='writer'><tr><td>First</td><td>Last</td></tr></table>");
        interruptedStyleWrite(".side { float: left; width: 25%; margin-left: -1em }",
                              "<p id='writer' class='side'>Beside the text</p>");
        interruptedStyleWrite("img { display: block; width: 30% }",
                              "<img id='writer' src='plate.svg' alt=''/>",
                              { { "plate.svg", plate } });
        for (size_t budget : { 0, 1024 * 1024 }) {
            stopDuringPreparation(budget);
            previousSliceContinuity(budget);
            preparationContinuity(false, budget);
        }
        if (group == "continuity")
            return 0;
    }
    farPlaces();
    steadyNumbers();
    jumpAfterTurnBack();
    shapingOfFirstLayout();
    overlappingSearchHits();
    searchBetweenDetails();
    countPreviousChapter();
    findRevealedPages();
    {
        // Both of the first two layout limits fall inside the same long
        // paragraph. Turning without time to prepare must still advance.
        const auto paragraph = QByteArray("<p>") + QByteArray("word ").repeated(740) + "</p>";
        requireWholeBookPages(styledBook("", paragraph.repeated(3)), 1,
                              "A turn while growing the same paragraph went back to page one",
                              { 420, 540 }, 1, { { "font_pixels", 38 } });
    }
    {
        // With this page height each new page starts partway through a paragraph.
        QByteArray body = "<h1>Chapter One</h1>";
        for (int i = 0; i < 800; ++i)
            body += "<p>Paragraph " + QByteArray::number(i)
                    + ". On a clear afternoon the light spilled through the windows and across "
                      "the book on the table.</p>";
        body.replace("<p>Paragraph 675.", "<p id='print675'>Paragraph 675.");
        const auto files = styledBook("", body);
        const QSize viewport(1072, 1352);
        const QJsonObject options{ { "font_pixels", 46 },          { "line_spacing", 150 },
                                   { "margin_pixels", 48 },        { "top_margin_pixels", 21 },
                                   { "bottom_margin_pixels", 21 }, { "font_face", "Libron" } };
        EngineDocument model(test::readerFonts());
        open(model, files, viewport, 1, options);
        EngineDocument whole(test::readerFonts());
        open(whole, files, viewport, 1, options);
        const int total = whole.pages();
        const auto late = whole.pageStart(total - 2);
        model.setChapterSlices(25);
        require(model.showSpineItems(0, 0) && model.go(0), "Cannot open the long chapter");
        const int initial = model.pages();
        require(initial > 1 && initial < total / 2, "Opening laid out the entire long chapter");
        const auto first = pageRecord(model);
        SearchBatch batch;
        int hits = 0;
        do {
            batch = model.searchText("Paragraph", batch.cursor, 100, SearchScope::Book, {}, false);
            hits += batch.hits.size();
        } while (!batch.done && hits <= 800);
        require(hits == 800 && batch.done, "Growing a slice skipped or repeated search results");
        require(model.go(initial - 1), "Cannot reach last complete page");
        const auto previous = pageRecord(model);
        int checks = 0;
        model.prepareAhead([&] { return ++checks < 10; });
        require(checks >= 10 && model.pages() == initial && pageRecord(model) == previous,
                "Stopping a growing layout changed the displayed page or visible count");
        require(whole.go(initial) && model.turnInWindow(1)
                        && pageRecord(model) == pageRecord(whole),
                "The first turn after stopping a growing layout landed on the wrong page");
        require(model.turnInWindow(-1) && pageRecord(model) == previous,
                "Growing a slice changed the previous page");
        const QString marker = QStringLiteral("#_doc_fragment_0_ print675");
        require(whole.goTo(marker) && model.goTo(marker) && model.position() == whole.position()
                        && pageRecord(model) == pageRecord(whole),
                "A printed page beyond the initial layout landed on the wrong page");
        require(model.showSpineItems(0, 0) && model.go(0), "Cannot reopen the long chapter");
        require(model.goTo(late) && model.pageStart(model.page()) == late,
                "A saved position beyond the initial layout was lost");
        require(model.go(0) && pageRecord(model) == first, "Growing a slice changed page one");
        requireWholeBookPages(files, 25, "Growing a slice changed the chapter", viewport, 1,
                              options);
    }
    {
        // A forced page break above a negative margin still starts a page, at the
        // start of a chapter and inside one.
        const auto book = [](const QByteArray &top) {
            const auto css = "h1, h2 { margin:" + top
                    + " 0 1em } h2 { page-break-before:always } p { margin:0 }";
            const auto body = [](int chapter) {
                return "<h1>Part</h1><p>" + prose(chapter, 40) + "</p><h2>Section</h2><p>"
                        + prose(chapter + 5, 40) + "</p>";
            };
            test::BookFiles files;
            QByteArray spine;
            for (int i = 1; i < 4; ++i) {
                const auto name = "part" + QByteArray::number(i) + ".xhtml";
                auto text = test::publisherHtml(body(i));
                text.replace("</head>", "<link rel=\"stylesheet\" href=\"style.css\"/></head>");
                files[QString::fromLatin1(name)] = text;
                spine += "<itemref idref=\"" + name + "\"/>";
            }
            return styledBook(css, body(0), files, spine);
        };
        const auto records = [](const test::BookFiles &files) {
            EngineDocument model(test::readerFonts());
            open(model, files);
            QStringList pages;
            for (int page = 0; page < model.pages(); ++page) {
                require(model.go(page), "Cannot go to a page of the heading book");
                pages.append(pageRecord(model));
            }
            return pages;
        };
        const auto negative = book("-0.5em");
        require(records(negative) == records(book("0")),
                "A negative margin moved a chapter across its page break");
        requireWholeBookPages(negative, 3, "A negative margin moved a chapter's pages");
    }
    {
        // A box without text starts on the page that its forced page break
        // asks for. The page after it has no blank page before it.
        const QByteArray css = "p { margin:1em 0 } .plate { height:200px; background:#f00; "
                               "page-break-before:always }";
        for (const QByteArray &plate :
             { QByteArray("<div class=\"plate\"></div>"), QByteArray("<p class=\"plate\"></p>"),
               QByteArray("<div class=\"plate\" style=\"page-break-after:always\"></div>") }) {
            EngineDocument model(test::readerFonts());
            open(model,
                 styledBook(css,
                            "<p>" + prose(1, 5) + "</p>" + plate + "<p>" + prose(2, 5) + "</p>"));
            QVector<int> shown;
            for (int page = 0; page < model.pages(); ++page) {
                const auto image = model.image(page).convertToFormat(QImage::Format_RGB32);
                int y = 0;
                while (y < image.height()
                       && image.pixelColor(image.width() / 2, y) != QColor(255, 0, 0))
                    ++y;
                if (y < image.height())
                    shown.append(page);
            }
            require(shown == QVector<int>({ 1 }), "A box did not start a page at its page break");
            QByteArray body;
            for (int i = 0; i < 60; ++i)
                body += "<p>" + prose(i, 3 + i % 5) + "</p>" + (i % 3 ? QByteArray() : plate);
            requireWholeBookPages(styledBook(css, body), 4, "A page showed twice after a box");
        }
    }
    {
        // A box taller than its text can still reach onto a page whose first
        // text is the paragraph after it. A slice cannot start there.
        QByteArray body;
        for (int i = 0; i < 60; ++i) {
            const auto text = "<p>" + prose(i, 5) + "</p>";
            body += i % 5 ? text : "<div class='note'>" + text + "</div>";
        }
        requireWholeBookPages(styledBook(".note { height:20em }", body), 3,
                              "A slice started beside the empty part of a tall box");
    }
    {
        const auto files = styledBook(
                "p { margin:0; text-indent:0 } .float { float:left; width:6em; height:5em }",
                "<p class='float'>Sidebar</p><p>Passage beside the note.</p>");
        EngineDocument book(test::readerFonts());
        open(book, files);
        book.image(0);
        const auto side = book.searchPage("Sidebar", 0).hits;
        const auto passage = book.searchPage("Passage", 0).hits;
        require(side.size() == 1 && passage.size() == 1, "Both words must be on the first page");
        const auto left = book.rangeRects(side.first().start, side.first().end);
        const auto right = book.rangeRects(passage.first().start, passage.first().end);
        require(!left.isEmpty() && !right.isEmpty(), "Both words must have text rectangles");
        require(left.first().top() < right.first().bottom()
                        && right.first().top() < left.first().bottom()
                        && left.first().right() < right.first().left(),
                "Reformatting the paragraph for display must keep its text beside the float");
    }
    {
        // A short spine item is one slice that starts at its first
        // character. The position of the next spine item, as its contents
        // entry gives it, also has no text before it, but it is not in that
        // slice.
        const auto files = test::engineBook(false, 2, 2);
        EngineDocument model(test::readerFonts());
        open(model, files);
        const auto chapters = model.chapters();
        require(chapters.size() == 2, "The fixture needs two chapters");
        const auto first = model.pageStart(0), next = chapters[1].position;
        model.setChapterSlices(6);
        QString error;
        require(model.showSpineItems(1, 1, &error), qPrintable(error));
        require(model.goTo(next), "Cannot go to the second spine item");
        require(!model.previewTurn(-1, {}, {}, { next }).bookmarked,
                "The preview of the page before marked the start of the next spine item");
        require(model.turnInWindow(-1) && model.spineItemOf(model.position()) == 0,
                "Cannot turn back to the first spine item");
        require(model.pagesOf({ first, next }) == QVector<int>({ 0, -1 }),
                "The start of the next spine item has a page in the slice before it");
    }
    {
        // A slice ends before the last pages of its layout. Until the next
        // slice is laid out, those pages show its start, and the text on
        // them is on those pages.
        QByteArray body;
        for (int part = 0; part < 80; ++part)
            body += "<p>" + prose(part, 2 + part % 5) + "</p>";
        EngineDocument model(test::readerFonts());
        open(model, styledBook({}, body));
        model.setChapterSlices(1);
        QString error;
        require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
        for (int turn = 0; turn < 40 && model.spineItemOf(model.position()) == 0; ++turn) {
            require(model.pagesOf({ model.pageStart(model.page()) })
                            == QVector<int>({ model.page() }),
                    "A shown page of a slice has no page for its own start");
            // The last block of the layout runs past the end of the slice.
            for (const auto &hit : model.searchPage("the", model.page()).hits)
                require(model.pagesOf({ hit.start }) == QVector<int>({ model.page() }),
                        "Text on a shown page of a slice has no page");
            if (!model.turnInWindow(1))
                break;
        }
    }
    {
        // Small spine items share a window. The spine item after the window
        // has no page in it either.
        const auto files = test::engineBook(false, 3, 2);
        EngineDocument model(test::readerFonts());
        open(model, files);
        const auto chapters = model.chapters();
        require(chapters.size() == 3, "The fixture needs three chapters");
        model.setChapterSlices(6);
        QString error;
        require(model.showSpineItems(0, 1, &error), qPrintable(error));
        const auto pages =
                model.pagesOf({ chapters[0].position, chapters[1].position, chapters[2].position });
        require(pages.value(0) == 0 && pages.value(1) > 0 && pages.value(2) == -1,
                "The start of the spine item after the window has a page in it");
        const auto shown = model.chapters();
        require(shown.size() == 3 && shown[0].page == pages[0] && shown[1].page == pages[1]
                        && shown[2].page == -1,
                "The contents entry after the window has a page in it");
        // A window that starts inside a chapter counts its pages from the
        // window start, not from the entry before the window.
        model.setChapters({ { "One", chapters[0].position, -1, 0 },
                            { "Three", chapters[2].position, -1, 0 } },
                          {});
        require(model.showSpineItems(1, 1, &error) && model.go(0), qPrintable(error));
        const auto selection = model.chapterSelection(model.chapters());
        require(selection.current == 0 && selection.page == 1 && selection.pages == model.pages(),
                "A chapter that starts before the window counts a page too many");
    }
    {
        QByteArray body = "<div class='column'>";
        for (int i = 0; i < 100; ++i)
            body += "<p>" + prose(i, 2) + "</p>";
        const auto files =
                styledBook(".column {display:flex;flex-direction:column}", body + "</div>");
        EngineDocument column(test::readerFonts());
        open(column, files);
        const int wholePages = column.pages();
        require(wholePages > 8, "The flex column must span several slices");
        column.setChapterSlices(2);
        QString error;
        require(column.showSpineItems(0, 0, &error), qPrintable(error));
        require(column.continuesAfter() && column.pages() < wholePages,
                "A plain flex column laid out the entire chapter in its first slice");
        requireWholeBookPages(files, 2, "Slicing a plain flex column changed its pages");
    }
    {
        // Gutenberg books start most paragraphs with a line break. The
        // layout leaves it out at the start of the line, so the page names
        // the first word after it. Such a page still starts the block, and
        // a slice must end there.
        const QList<QPair<QByteArray, QByteArray>> leads{
            { "<p>", "\n" },
            { "<p>", "\n \t \n" },
            { "<p>", "<span style='display:none'>7</span>\n" },
            { "<p>", "\n<a id='a%1'></a>\n" },
            { "<p dir='rtl'>", "\n" },
            { "<li>", "\n" },
        };
        for (const auto &[tag, lead] : leads) {
            QByteArray body = tag == "<li>" ? "<ol>" : "";
            const QByteArray close = tag == "<li>" ? "</li>\n" : "</p>\n";
            for (int i = 0; i < 100; ++i)
                body += tag + QByteArray(lead).replace("%1", QByteArray::number(i)) + prose(i, 3)
                        + close;
            if (tag == "<li>")
                body += "</ol>";
            const auto files = styledBook("p, li { margin:0 }", body);
            EngineDocument model(test::readerFonts());
            open(model, files);
            const int wholePages = model.pages();
            model.setChapterSlices(2);
            QString error;
            require(model.showSpineItems(0, 0, &error), qPrintable(error));
            require(model.continuesAfter() && model.pages() < wholePages / 2,
                    "A paragraph with a leading space never ended a slice");
            requireWholeBookPages(files, 2, "A slice after a leading space changed the pages");
        }
        // Where white space is kept, a leading line break is a line of its
        // own. A page after that line does not start the block.
        for (const QByteArray style : { "white-space:pre-wrap", "white-space:pre-line" }) {
            QByteArray body;
            for (int i = 0; i < 100; ++i)
                body += "<p>\n" + prose(i, 3) + "</p>\n";
            requireWholeBookPages(styledBook("p { margin:0; " + style + " }", body), 2,
                                  "A slice cut after a kept line break");
        }
    }
    const int slicePages = 6;
    EngineDocument model(test::readerFonts());
    open(model, test::engineBook(false, 3, 500));
    QStringList whole;
    QVector<int> wholeItems;
    for (int page = 0; page < model.pages(); ++page) {
        whole.append(model.pageStart(page));
        wholeItems.append(model.spineItemOf(whole.last()));
    }
    const int longest = int(std::count(wholeItems.cbegin(), wholeItems.cend(), 1));
    require(longest > 6 * slicePages, "The fixture needs a spine item of many slices");

    model.setChapterSlices(slicePages);
    QString error;
    require(model.showSpineItems(0, 0, &error), qPrintable(error));
    require(model.pages() <= 3 * slicePages, "The first slice has too many pages");
    require(model.continuesAfter() && !model.continuesBefore(),
            "The book continues after the first slice");

    // Read forward. Positions must never go back, every layout stays small,
    // and the whole text is passed.
    require(model.go(0), "Cannot go to the first page");
    QStringList forward{ model.pageStart(model.page()) };
    int largest = model.pages();
    while (model.turnInWindow(1)) {
        forward.append(model.pageStart(model.page()));
        largest = qMax(largest, model.pages());
    }
    require(largest <= 3 * slicePages, "A slice has too many pages");
    require(forward.first() == whole.first(), "Reading must start at the start of the book");
    require(forward.size() >= whole.size(), "Slices cannot need fewer pages than the whole book");
    require(forward.size() <= whole.size() + whole.size() / slicePages + 6,
            "Slices added more than one short page each");
    require(model.spineItemOf(model.position()) == 2 && !model.continuesAfter(),
            "Reading forward must end in the last spine item");

    // The reader prepares the next slice after it shows a page. The pages
    // must be the same with that step, whenever it runs.
    require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
    QStringList prepared{ model.pageStart(model.page()) };
    for (int turn = 0;; ++turn) {
        if (turn % 3)
            model.prepareAhead();
        if (!model.turnInWindow(1))
            break;
        prepared.append(model.pageStart(model.page()));
    }
    require(prepared == forward, "Preparing the next slice ahead changed the pages");

    // In the last slice of a spine item the reader also opens the next
    // spine item ahead. The pages must be the same when it does so after
    // every page.
    require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
    QStringList ahead{ model.pageStart(model.page()) };
    for (;;) {
        model.prepareAhead();
        if (!model.turnInWindow(1))
            break;
        ahead.append(model.pageStart(model.page()));
    }
    require(ahead == forward, "Opening the next spine item ahead changed the pages");

    // The work ahead stops when other work waits. Stop it after every
    // number of checks: the document on screen must stay intact, and the
    // pages after it must be the same as without any work ahead.
    int stopped = 0;
    const auto fromEndOfFirst = [&](bool stops) {
        require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
        while (model.spineItemOf(model.position()) == 0)
            require(model.turnInWindow(1), "The first spine item has no end");
        require(model.turnInWindow(-1) && model.spineItemOf(model.position()) == 0,
                "Cannot go back to the end of the first spine item");
        const auto lastPage = model.pageStart(model.page());
        // Many stops early in the load: a stop there must not use up one
        // of the few document slots of the engine each time.
        for (int early = 0; stops && early < 60; ++early) {
            int checks = 0;
            model.prepareAhead([&] { return ++checks <= early % 12; });
            ++stopped;
            require(model.pageStart(model.page()) == lastPage,
                    "Stopped work ahead changed the page on screen");
        }
        bool finished = false;
        for (int limit = 1; stops && limit < 200000 && !finished; limit += 1 + limit / 3) {
            int checks = 0;
            bool asked = false;
            model.prepareAhead([&] {
                asked = asked || ++checks > limit;
                return !asked;
            });
            asked ? ++stopped : finished = true;
            require(model.pageStart(model.page()) == lastPage
                            && model.spineItemOf(model.position()) == 0,
                    "Stopped work ahead changed the page on screen");
        }
        require(!stops || finished, "The work ahead never finished");
        QStringList pages{ lastPage };
        while (model.turnInWindow(1))
            pages.append(model.pageStart(model.page()));
        return pages;
    };
    const auto withoutStops = fromEndOfFirst(false);
    require(fromEndOfFirst(true) == withoutStops, "Stopped work ahead changed the pages after it");
    require(stopped > 5, "The work ahead did not stop");
    std::printf("work ahead: stopped %d times before it finished\n", stopped);

    // The layout of the next slice ahead stops too, and the slice on screen
    // comes back. Stop it after a different number of checks at every page:
    // the page on screen stays, and all pages are the same as without stops.
    require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
    QStringList stopping{ model.pageStart(model.page()) };
    int sliceStops = 0;
    for (int turn = 0;; ++turn) {
        const auto shown = model.pageStart(model.page());
        const int limit = (turn * 7) % 45;
        int checks = 0;
        bool asked = false;
        model.prepareAhead([&] {
            asked = asked || ++checks > limit;
            return !asked;
        });
        sliceStops += asked;
        require(model.pageStart(model.page()) == shown,
                "Stopped work ahead changed the page on screen");
        if (!model.turnInWindow(1))
            break;
        stopping.append(model.pageStart(model.page()));
    }
    require(stopping == forward, "Stopped layouts of the next slice changed the pages");
    require(sliceStops > 20, "The work ahead was not stopped");
    std::printf("work ahead: %d stops while reading the book\n", sliceStops);

    // A spine item that was opened ahead has the settings of that moment.
    // After a change of settings it must not be shown.
    const auto afterFontChange = [&](bool prepare) {
        require(model.applyAppearance(appearance::Patch(QJsonObject{ { "font_pixels", 28 } })),
                "Cannot set the font size");
        require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
        while (model.spineItemOf(model.position()) == 0)
            require(model.turnInWindow(1), "The first spine item has no end");
        require(model.turnInWindow(-1) && model.spineItemOf(model.position()) == 0,
                "Cannot go back to the end of the first spine item");
        if (prepare)
            model.prepareAhead();
        require(model.applyAppearance(appearance::Patch(QJsonObject{ { "font_pixels", 36 } })),
                "Cannot change the font size");
        QStringList pages;
        for (int turn = 0; turn < 8 && model.turnInWindow(1); ++turn)
            pages.append(model.pageStart(model.page()));
        return pages;
    };
    const auto plainPages = afterFontChange(false);
    require(plainPages.size() == 8 && afterFontChange(true) == plainPages,
            "A spine item opened ahead was shown with old settings");
    require(model.applyAppearance(appearance::Patch(QJsonObject{ { "font_pixels", 28 } })),
            "Cannot set the font size back");
    require(model.showSpineItems(2, 2, &error), qPrintable(error));
    while (model.turnInWindow(1)) { }

    // Read backward to the first page. A spine item that is entered from
    // its end has no recorded slices, so its pages can differ from the
    // forward ones, but the whole text is passed again.
    QStringList backward{ model.pageStart(model.page()) };
    int item = model.spineItemOf(model.position());
    QString sliceStart = model.pageStart(0);
    int largestBackward = 0;
    while (model.turnInWindow(-1)) {
        backward.prepend(model.pageStart(model.page()));
        // One layout reaches the end of a spine item from its start. From
        // there, each turn into the slice before lays out only some pages.
        const int previous = std::exchange(item, model.spineItemOf(model.position()));
        if (std::exchange(sliceStart, model.pageStart(0)) != sliceStart && previous == item)
            largestBackward = qMax(largestBackward, model.pages());
    }
    std::printf("reading backward: largest slice %d pages\n", largestBackward);
    require(largestBackward > 0 && largestBackward <= 3 * slicePages,
            "A slice has too many pages going backward");
    require(backward.first() == whole.first(),
            "Reading backward must end at the start of the book");
    require(backward.size() >= whole.size()
                    && backward.size() <= whole.size() + whole.size() / slicePages + 6,
            "Reading backward passed too few or too many pages");

    // Going back over slices that were just read shows the same pages.
    require(model.go(0), "Cannot go to the first page");
    QStringList there{ model.pageStart(model.page()) };
    for (int turn = 0; turn < 4 * slicePages && model.turnInWindow(1); ++turn)
        there.append(model.pageStart(model.page()));
    QStringList back{ model.pageStart(model.page()) };
    for (int turn = 1; turn < there.size() && model.turnInWindow(-1); ++turn) {
        back.prepend(model.pageStart(model.page()));
        require(model.pages() <= 3 * slicePages, "Going back laid out more than a slice");
    }
    require(back == there, "Going back over slices that were just read gave other pages");

    // A slice ends where a page starts a block, so the join adds no short
    // page: the pages of the first spine item are those of the whole book.
    QStringList first;
    for (const auto &start : forward)
        if (model.goTo(start) && model.spineItemOf(model.position()) == 0)
            first.append(start);
    QStringList wholeFirst;
    for (int page = 0; page < whole.size(); ++page)
        if (wholeItems[page] == 0)
            wholeFirst.append(whole[page]);
    std::printf("first spine item: %d pages whole, %d pages in slices\n", int(wholeFirst.size()),
                int(first.size()));
    require(first.size() <= wholeFirst.size() + 2, "The joins between slices added short pages");

    // Every page start of the whole book is reachable and is on a page of
    // its own slice.
    for (int page = 0; page < whole.size(); page += 7) {
        require(model.goTo(whole[page]), "A position in the book is not reachable");
        require(model.spineItemOf(model.position()) == wholeItems[page],
                "A jump landed in another spine item");
        require(model.pages() <= 3 * slicePages, "A jump laid out more than a slice");
        QString compareError;
        require(model.comparePosition(model.pageStart(model.page()), &compareError) <= 0,
                "The page of a position starts after the position");
    }

    {
        QByteArray body;
        const auto words = QByteArray("The evening air was clear and cool. ").repeated(8);
        for (int section = 0; section < 120; ++section) {
            body += "<h2>Section " + QByteArray::number(section)
                    + "</h2>"
                      "<table style='width:95%'><tr><td rowspan='2'>Side</td><td>"
                    + words + "</td></tr><tr><td>Caption</td></tr></table>";
        }
        for (int columns : { 1, 2 })
            requireWholeBookPages(styledBook({}, body), 25,
                                  "A resumed slice repeated the heading's leading space",
                                  { 900, 650 }, columns);
    }

    // A font change keeps the position and stays in slices.
    const auto position = whole[whole.size() / 2];
    require(model.goTo(position), "Cannot go to the middle of the book");
    require(model.applyAppearance(appearance::Patch(QJsonObject{ { "font_pixels", 36 } })),
            "Cannot change the font size in a slice");
    require(model.position() == position && model.pages() <= 3 * slicePages,
            "A font change in a slice lost the position or laid out too much");

    // Publisher Fonts must find the embedded face even in later slices.
    {
        const auto readFont = [](const QString &path) {
            QFile font(test::readerAssets().file(path));
            require(font.open(QIODevice::ReadOnly), "Cannot read the embedded font fixture");
            return font.readAll();
        };
        const auto bitter = readFont("fonts/ebook-supplemental/NV_Bitter-Regular.ttf");
        const auto ancizar = readFont("fonts/ebook-core/NV_Ancizar_Serif-Regular.ttf");
        const QByteArray fontRule = "@font-face{font-family:Letter;src:url(letter.ttf)}";
        QByteArray body;
        for (int part = 0; part < 6; ++part)
            body += "<h2>Part " + QByteArray::number(part + 1) + "</h2><p class=\"first\">"
                    + prose(part, 6) + "</p><p>" + prose(part + 9, 9) + "</p>";
        requireWholeBookPages(
                styledBook(
                        fontRule
                                + "p.first::first-letter{font-family:Letter;font-size:3em;line-height:0}",
                        body, { { "letter.ttf", bitter } }),
                3, "A book font of ::first-letter changed the pages of chapter mode", { 600, 800 },
                1, { { "font_face", "" } });

        // Only the drop cap uses the embedded font. With Amaron selected,
        // it should look as if the book itself specified Amaron throughout.
        const auto render = [&](const QString &face, const QByteArray &font,
                                const QByteArray &rule) {
            EngineDocument reader(test::readerFonts());
            open(reader,
                 styledBook(fontRule + rule, "<p>Across the valley the sun rose.</p>",
                            { { "letter.ttf", font } }),
                 { 600, 800 }, 1, { { "font_face", face }, { "beautifier_initials", false } });
            require(reader.state()["font_face"].toString() == face, "Unexpected reading font");
            const auto page = reader.image(0);
            reader.setChapterSlices(3);
            QString error;
            require(reader.showSpineItems(0, 0, &error) && reader.go(0), qPrintable(error));
            require(!page.isNull() && reader.image(0) == page, "Drop cap differs in chapter mode");
            return page;
        };
        const QByteArray drop = "p::first-letter{initial-letter:3;margin-right:.4rem;";
        const auto embedded = drop + "font-family:Letter}";
        require(render("", bitter, embedded) != render("", ancizar, embedded),
                "Publisher Fonts ignored the embedded drop cap");
        const auto chosen = render("Amaron", bitter, embedded);
        const auto amaron = "p{font-family:Amaron}" + drop + "font-family:Amaron}";
        require(chosen == render("Amaron", ancizar, embedded)
                        && chosen == render("", bitter, amaron),
                "The drop cap ignored the selected reading font");
        require(chosen != render("Amaron", bitter, {}), "The reading font removed the drop cap");
    }
    // A heading keeps with the next block, here a rule without text. When a
    // slice starts at the paragraph after the rule, the rule is laid out with
    // the heading before the slice, as in the whole spine item. Without it,
    // the first page of the slice started lower and repeated a line.
    {
        QByteArray body;
        for (int part = 0; part < 40; ++part)
            body += "<p>" + prose(part, 2 + part % 4) + "</p><h2>Heading</h2><hr/>";
        requireWholeBookPages(styledBook("h2{page-break-after:avoid}", body), 1,
                              "A rule after a heading changed the first page of a slice",
                              { 600, 495 });
    }
    // A spine item that opens with padding taller than the space left
    // before its heading gets a page of only that padding. Laid out alone,
    // it has the pages it has in the whole book: with that page, as CSS
    // keeps it, and without it under the book normalization rule.
    int padded = 0;
    for (const bool skip : { false, true }) {
        const auto files = test::publisherPackage(
                "en", "Blank start",
                { { "one.xhtml", test::publisherHtml("<p>First chapter text.</p>") },
                  { "two.xhtml",
                    test::publisherHtml("<div style='padding-top:270px'></div>"
                                        "<h1 style='page-break-before:avoid'>Title</h1>"
                                        "<p>After the title.</p>") } },
                "<itemref idref='one.xhtml'/><itemref idref='two.xhtml'/>");
        const QJsonObject rule{ { "normalize_blank_pages", skip } };
        EngineDocument whole(test::readerFonts()), chapter(test::readerFonts());
        open(whole, files, { 600, 300 }, 1, rule);
        open(chapter, files, { 600, 300 }, 1, rule);
        chapter.setChapterSlices(25);
        QString error;
        require(chapter.showSpineItems(1, 1, &error) && chapter.go(0), qPrintable(error));
        QStringList expected;
        for (int page = 0; page < whole.pages(); ++page) {
            require(whole.go(page), "Cannot go to a page of the whole book");
            if (whole.spineItemOf(whole.position()) == 1)
                expected.append(pageRecord(whole));
        }
        QStringList actual;
        for (int page = 0; page < chapter.pages(); ++page) {
            require(chapter.go(page), "Cannot go to a page of the chapter");
            actual.append(pageRecord(chapter));
        }
        require(actual == expected,
                "Padding at the start of a spine item laid out alone changed its pages");
        if (!skip)
            padded = actual.size();
        require(!skip || actual.size() < padded,
                "The normalization rule kept the pages of only padding");
    }
    // The last text of a table is in its last cell, but the first cell of
    // the row wraps lower. A slice must not start at the paragraph after the
    // table on a page that shows the end of that cell.
    {
        QByteArray body;
        for (int part = 0; part < 40; ++part)
            body += "<p>" + prose(part, 2 + part % 4) + "</p><table><tr><td>" + prose(part + 1, 1)
                    + "</td><td>Cell</td></tr></table>";
        requireWholeBookPages(styledBook({}, body), 1,
                              "A slice started on a page with the end of a table row",
                              { 600, 200 });
    }
    // A heading avoids a page break after it. At these sizes the layout of
    // a slice ends a few characters into a heading of three lines. The
    // whole spine item moves its last two lines to the next page with the
    // paragraph after it. Without that paragraph, the slice moved the whole
    // heading, and the page before it lost the heading's first line.
    {
        QByteArray body;
        for (int part = 0; part < 40; ++part)
            body += "<p>" + prose(part, 2 + part % 4)
                    + "</p><h2>A practical catalogue of the troublemakers in the ledger</h2>";
        for (const QSize viewport : { QSize(600, 300), QSize(600, 310), QSize(500, 340) })
            requireWholeBookPages(styledBook({}, body), 1,
                                  "A slice that ends in a heading changed the page before it",
                                  viewport);
    }
    // A block without text before the first block of a slice, here a rule
    // drawn by ::before, belongs to the slice before. A slice must not
    // start on a page that shows it.
    {
        QByteArray body;
        for (int entry = 0; entry < 40; ++entry) {
            body += "<blockquote class=\"entry\">";
            for (int paragraph = 0; paragraph < 1 + entry % 3; ++paragraph)
                body += "<p>" + prose(entry * 3 + paragraph, 3 + (entry + paragraph) % 5) + "</p>";
            body += "</blockquote>";
        }
        requireWholeBookPages(
                styledBook("blockquote{margin:0}p{margin:0;text-indent:1em}"
                           ".entry+.entry::before{border-top:1px solid;content:\"\";display:block;"
                           "height:0;margin:1.5em auto;width:25%}",
                           body),
                2, "A rule before a slice changed the pages of chapter mode");
    }
    // A table adds its lines to the pages without the flow: the page break
    // after it depends on the block before the table. A slice that starts
    // after a table must get the same break.
    {
        QByteArray body;
        for (int scene = 0; scene < 8; ++scene) {
            body += "<section><h3>Scene " + QByteArray::number(scene + 1)
                    + "</h3><p class=\"direction\">" + prose(scene, 2) + "</p><table>";
            for (int row = 0; row < 6 + scene % 4; ++row)
                body += "<tr><td>SPEAKER</td><td><p>" + prose(scene * 10 + row, 2 + row % 3)
                        + "</p></td></tr>";
            body += "</table></section>";
        }
        requireWholeBookPages(
                styledBook("section{margin-top:2em}h3{margin-top:3em;page-break-after:avoid}"
                           "p{margin:0}p.direction{margin:1em auto;width:75%}"
                           "table{border-collapse:collapse;margin:1em auto;width:100%}"
                           "td{padding:.5em;vertical-align:top}",
                           body),
                2, "A slice after a table changed the pages of chapter mode");
    }
    // A paragraph with the other writing direction is one box on the page. A
    // heading before it can end a slice, and keeps the box with it.
    {
        QByteArray body;
        for (int part = 0; part < 40; ++part)
            body += "<p>" + prose(part, 2 + part % 4)
                    + "</p><h2>A practical catalogue of the troublemakers in the ledger</h2>"
                      "<p class=\"v\">Note "
                    + QByteArray::number(part) + "</p>";
        requireWholeBookPages(
                styledBook("body{writing-mode:horizontal-tb}.v{writing-mode:vertical-rl}", body), 1,
                "A vertical paragraph after a heading changed the pages of chapter mode",
                { 600, 360 });
    }
    // Without a writing mode on the chapter, its direction follows from all of
    // its text. A slice with only vertical text must not change it.
    {
        QByteArray body;
        for (int paragraph = 0; paragraph < 30; ++paragraph)
            body += "<p>" + prose(paragraph, 3 + paragraph % 4) + "</p>";
        for (int paragraph = 0; paragraph < 250; ++paragraph)
            body += "<p class=\"v\">Beside the old lantern " + QByteArray::number(paragraph)
                    + "</p>";
        requireWholeBookPages(
                styledBook("p{margin:0}.v{writing-mode:vertical-rl}", body), 2,
                "A slice with only vertical text changed the direction of its chapter");
    }
    // A page can start a little below the top of the last line of the
    // paragraph before. Its start then names the next paragraph, but the
    // page shows that line: a slice must not start there.
    {
        QByteArray body;
        for (int paragraph = 0; paragraph < 120; ++paragraph)
            body += "<p>" + prose(paragraph, 1 + paragraph % 6) + "</p>";
        requireWholeBookPages(
                styledBook("p{display:block;text-indent:0.2em;padding:0.1em;margin:0}", body), 2,
                "A line above the page start changed the pages of chapter mode");
    }
    // The DOM position counts every character in the body, including text
    // rendered in a separate float flow and text hidden by publisher CSS.
    for (const auto &style : { QByteArray(".aside{float:left;width:5em;border:1px solid}"),
                               QByteArray(".aside{display:none}") }) {
        QByteArray body;
        for (int group = 0; group < 8; ++group) {
            body += "<div><h2>Group " + QByteArray::number(group) + "</h2><p class='aside'>"
                    + prose(group, 4) + "</p>";
            for (int i = 0; i < 6; ++i)
                body += "<p>" + prose(group + i, 5) + "</p>";
            body += "</div>";
        }
        requireWholeBookPages(styledBook(style, body), 2,
                              "Float and hidden text must preserve chapter slice offsets");
    }
    // A floating drop cap can start above the first regular line of text.
    {
        QByteArray body;
        const QByteArray sentence =
                "The reader returns to the same passage after a change of type and page width. ";
        for (int group = 0; group < 10; ++group) {
            body += "<section><h2>Entry " + QByteArray::number(group) + "</h2>";
            for (int i = 0; i < 6; ++i)
                body += "<p>Section " + QByteArray::number(i) + ". " + sentence.repeated(2 + i % 5)
                        + "</p>";
            body += "</section>";
        }
        requireWholeBookPages(styledBook("p:first-letter{float:left;font-size:2em}", body), 4,
                              "A floating drop cap at the page start changed the next slice");
    }
    // A last spine item without content adds no page to the whole book. As
    // the last unit of chapter mode it must not add one, nor show the pages
    // before it again.
    requireWholeBookPages(styledBook("p{margin:0}", "<p>" + prose(1, 30) + "</p>",
                                     { { "empty.xhtml", test::publisherHtml({}) } },
                                     "<itemref idref=\"empty.xhtml\"/>"),
                          2, "An empty last spine item changed the pages of chapter mode");
    // A hidden navigation document with white space around it gives, alone,
    // a window with one page without height. As the last unit it adds no
    // page either.
    {
        auto files =
                styledBook("p{margin:0}", "<p>" + prose(2, 30) + "</p>",
                           { { "nav.xhtml",
                               test::publisherHtml(
                                       "\n<nav epub:type=\"toc\" hidden=\"\"><ol>"
                                       "<li><a href=\"text.xhtml\">Text</a></li></ol></nav>\n") } },
                           "<itemref idref=\"nav.xhtml\"/>");
        files["book.opf"].replace("href=\"nav.xhtml\"", "href=\"nav.xhtml\" properties=\"nav\"");
        requireWholeBookPages(files, 2, "A hidden last spine item added a page in chapter mode");
    }
    // A contents entry can point to an id in a spine item that chapter mode
    // has not loaded. The entry and the entries below it must stay in the
    // list, and a jump to it must find the place of the whole book.
    {
        const auto chapter = [](const QByteArray &id, int seed) {
            return test::publisherHtml("<p>" + prose(seed, 20) + "</p><h1 id=\"" + id + "\">" + id
                                       + "</h1><p>" + prose(seed + 1, 20) + "</p>");
        };
        auto files = styledBook(
                "p{margin:0}", "<p>" + prose(3, 30) + "</p>",
                { { "two.xhtml", chapter("two", 4) },
                  { "three.xhtml", chapter("three", 6) },
                  { "nav.xhtml",
                    test::publisherHtml("<nav epub:type=\"toc\"><ol>"
                                        "<li><a href=\"text.xhtml\">Text</a></li>"
                                        "<li><a href=\"two.xhtml#two\">Two</a><ol>"
                                        "<li><a href=\"three.xhtml#three\">Three</a></li>"
                                        "</ol></li></ol></nav>") } },
                "<itemref idref=\"two.xhtml\"/><itemref idref=\"three.xhtml\"/>");
        files["book.opf"].replace("href=\"nav.xhtml\"", "href=\"nav.xhtml\" properties=\"nav\"");
        EngineDocument model(test::readerFonts());
        open(model, files);
        const auto whole = model.chapters();
        require(whole.size() == 3 && whole[2].depth == 1,
                "The fixture needs a nested contents list");
        model.setChapterSlices(2);
        QString error;
        require(model.showSpineItems(0, 0, &error), qPrintable(error));
        const auto listed = model.chapters();
        require(listed.size() == whole.size(), "Chapter mode lost contents entries");
        for (int i = 0; i < whole.size(); ++i)
            require(listed[i].title == whole[i].title && listed[i].depth == whole[i].depth
                            && !listed[i].position.isEmpty(),
                    "Chapter mode changed a contents entry");
        // The id is in the middle of its spine item: the jump must land on
        // the page of the id, as in the whole book, not on the first page.
        require(listed[2].position != whole[2].position,
                "The fixture needs an entry without its text");
        require(model.goToChapter(2, listed[2].position),
                "Cannot go to a contents entry of chapter mode");
        require(model.chapters()[2].position == whole[2].position,
                "A loaded contents entry must point to its id");
        const auto landed = model.pageStart(model.page());
        EngineDocument reference(test::readerFonts());
        open(reference, files);
        require(reference.goTo(whole[2].position)
                        && reference.pageStart(reference.page()) == landed,
                "A contents entry of chapter mode must open the page of its id");
        require(model.goTo(listed[2].position) && model.pageStart(model.page()) != landed,
                "The fixture needs an id after the first page of its spine item");
    }
    // The current contents entry must not depend on the loaded text. Entries
    // before the slice, after it and in other spine items keep their order.
    {
        const auto part = [](const QByteArray &name, int first, int count) {
            QByteArray body;
            for (int i = first; i < first + count; ++i) {
                body += "<h2 id=\"" + name + QByteArray::number(i) + "\">" + name
                        + QByteArray::number(i) + "</h2>";
                for (int paragraph = 0; paragraph < 40; ++paragraph)
                    body += "<p>" + prose(i + paragraph, 2 + paragraph % 5) + "</p>";
            }
            return body;
        };
        QByteArray toc = "<nav epub:type=\"toc\"><ol>";
        const auto entries = [&toc](const QByteArray &file, const QByteArray &name, int count) {
            for (int i = 0; i < count; ++i)
                toc += "<li><a href=\"" + file + "#" + name + QByteArray::number(i) + "\">" + name
                        + QByteArray::number(i) + "</a></li>";
        };
        entries("text.xhtml", "one", 6);
        toc += "<li><a href=\"text.xhtml#hidden\">Hidden</a></li>";
        entries("two.xhtml", "two", 6);
        entries("three.xhtml", "three", 3);
        const auto hidden = "<div style=\"display:none\"><h2 id=\"hidden\">Hidden</h2></div>";
        auto files = styledBook("p{margin:0}", part("one", 0, 3) + hidden + part("one", 3, 3),
                                { { "two.xhtml", test::publisherHtml(part("two", 0, 6)) },
                                  { "three.xhtml", test::publisherHtml(part("three", 0, 3)) },
                                  { "nav.xhtml", test::publisherHtml(toc + "</ol></nav>") } },
                                "<itemref idref=\"two.xhtml\"/><itemref idref=\"three.xhtml\"/>");
        files["book.opf"].replace("href=\"nav.xhtml\"", "href=\"nav.xhtml\" properties=\"nav\"");
        EngineDocument whole(test::readerFonts());
        open(whole, files);
        EngineDocument model(test::readerFonts());
        open(model, files);
        model.setChapterSlices(2);
        QString error;
        require(model.showSpineItems(0, 0, &error), qPrintable(error));
        const auto exact = whole.chapters();
        require(exact.size() == 16, "The fixture needs 16 contents entries");
        int wrong = 0, laterSlices = 0, filled = 0;
        for (int page = 0; page < whole.pages(); ++page) {
            const auto position = whole.pageStart(page);
            require(whole.go(page) && model.goTo(position), "Cannot reach a page in chapter mode");
            const auto expected = whole.chapterSelection(exact);
            const auto shown = model.chapterSelection(model.chapters());
            laterSlices += model.pagesOf({ exact[expected.current].position }).value(0) < 0;
            const auto title = whole.chapterProgress().title;
            require(shown.page >= 1 && shown.page <= shown.pages,
                    "Chapter mode placed the page outside its chapter");
            // A chapter that starts before the slice and ends after it fills the layout.
            const auto loaded = model.chapters();
            if (shown.current >= 0 && shown.next >= 0 && loaded[shown.current].page < 0
                && loaded[shown.next].page < 0) {
                ++filled;
                require(shown.pages == model.pages(),
                        "A chapter that ends in a later slice lost its pages");
            }
            if (shown.current != expected.current || shown.next != expected.next
                || model.chapterProgress().title != title) {
                ++wrong;
                std::printf("page %d: entry %d (next %d) instead of %d (next %d), title %s instead "
                            "of %s\n",
                            page, shown.current, shown.next, expected.current, expected.next,
                            qPrintable(model.chapterProgress().title), qPrintable(title));
            }
        }
        require(laterSlices > 0 && filled > 0,
                "The fixture needs a chapter that starts before its slice");
        require(wrong == 0, "Chapter mode marked another contents entry as current");

        // Words are counted while the later spine items have no text. Chapters
        // that share one keep their own lengths and their place in the graph.
        EngineDocument counted(test::readerFonts());
        open(counted, files);
        counted.setChapterSlices(2);
        require(counted.showSpineItems(0, 0, &error), qPrintable(error));
        while (counted.refinePageEstimate()) { }
        const auto words = counted.wordCounts().chapters, wholeWords = whole.wordCounts().chapters;
        require(words.size() == exact.size() && wholeWords.size() == exact.size(),
                "Chapter mode did not count the words of every chapter");
        for (int i = 0; i < words.size(); ++i) {
            // Source counts include hidden text.
            if (exact[i].title == "Hidden")
                continue;
            if (words[i].words != wholeWords[i].words)
                std::printf("entry %d: %d words instead of %d\n", i, int(words[i].words),
                            int(wholeWords[i].words));
            require(words[i].words == wholeWords[i].words,
                    "Chapter mode counted the words of another chapter");
        }
        for (int page = 0; page < whole.pages(); page += 5) {
            require(whole.go(page) && counted.goTo(whole.pageStart(page)),
                    "Cannot reach a page after counting words");
            const auto graph = counted.chapterGraph();
            const auto expected = whole.chapterSelection(exact);
            const auto shown = counted.chapterSelection(graph);
            require(shown.current == expected.current && shown.next == expected.next,
                    "The chapter graph marked another chapter as current");
            require(graph[shown.current].words == words[shown.current].words,
                    "The chapter graph lost its word counts");
        }
    }
    {
        // The last file finishes the previous chapter before its only TOC destination.
        auto files = styledBook(
                {}, "<p>First chapter</p>",
                { { "end.xhtml",
                    test::publisherHtml("<p>Two more words</p><h2 id='license'>License</h2>"
                                        "<p>Terms apply</p>") },
                  { "nav.xhtml",
                    test::publisherHtml("<nav epub:type='toc'><ol>"
                                        "<li><a href='text.xhtml'>Text</a></li>"
                                        "<li><a href='end.xhtml#license'>License</a></li>"
                                        "</ol></nav>") } },
                "<itemref idref=\"end.xhtml\"/>");
        files["book.opf"].replace("href=\"nav.xhtml\"", "href=\"nav.xhtml\" properties=\"nav\"");
        EngineDocument model(test::readerFonts());
        open(model, files);
        model.setChapterSlices(2);
        QString error;
        require(model.showSpineItems(0, 0, &error), qPrintable(error));
        while (model.refinePageEstimate()) { }
        const auto counts = model.wordCounts();
        require(counts.total == 8 && counts.chapters.size() == 2 && counts.chapters[0].words == 5
                        && counts.chapters[1].firstWord == 5 && counts.chapters[1].words == 3,
                "A lone chapter anchor in an unloaded file counted from the file start");
    }
    {
        // Several chapters can share a spine item that has no text to count.
        auto files = styledBook(
                {}, "<p>" + prose(1, 30) + "</p>",
                { { "plates.xhtml",
                    test::publisherHtml("<div id=\"a\"><hr/></div><div id=\"b\"><hr/></div>") },
                  { "nav.xhtml",
                    test::publisherHtml("<nav epub:type=\"toc\"><ol>"
                                        "<li><a href=\"text.xhtml\">Text</a></li>"
                                        "<li><a href=\"plates.xhtml#a\">A</a></li>"
                                        "<li><a href=\"plates.xhtml#b\">B</a></li>"
                                        "</ol></nav>") } },
                "<itemref idref=\"plates.xhtml\"/>");
        files["book.opf"].replace("href=\"nav.xhtml\"", "href=\"nav.xhtml\" properties=\"nav\"");
        EngineDocument model(test::readerFonts());
        open(model, files);
        model.setChapterSlices(2);
        QString error;
        require(model.showSpineItems(0, 0, &error), qPrintable(error));
        while (model.refinePageEstimate()) { }
        const auto counts = model.wordCounts();
        require(counts.chapters.size() == 3 && counts.chapters[0].words == counts.total
                        && counts.total > 0,
                "Chapters without text left the book without word counts");
    }

    {
        // Every place that the whole book can open must open in slices too, on
        // the same page. A slice can start exactly at the target, and a book
        // can put its id on almost any element.
        QByteArray toc = "<nav epub:type=\"toc\"><ol>";
        const auto part = [&toc](const QByteArray &file, const QByteArray &name) {
            static const QByteArray forms[] = {
                "<h2 id=\"$\">$</h2>",
                "<div id=\"$\">\n<h2>\n$</h2></div>",
                "<a id=\"$\"></a><h2>$</h2>",
                "<div id=\"$\"></div><h2>$</h2>",
                "<p id=\"$\"></p><h2>$</h2>",
                "<div><hr id=\"$\"/></div><h2>$</h2>",
                "<div><a id=\"$\"></a></div><div><h2>$</h2></div>",
                "<div id=\"$\"><div style=\"display:none\">Hidden</div><h2>$</h2></div>",
                "<p>Text before.<span id=\"$\"></span></p><h2>$</h2>",
                "<h2><span id=\"$\">$</span></h2>",
                "<h2><a id=\"$\"></a>$</h2>",
                "<div><div><section id=\"$\"><div><h2>$</h2></div></section></div></div>",
                "<hr id=\"$\"/><h2>$</h2>",
                "<div id=\"$\"><hr/><h2>$</h2></div>",
                "<ul id=\"$\"><li>$</li><li>Second</li></ul>",
                "<ul><li>First</li><li id=\"$\">$</li></ul>",
                "<table><tr><td>First</td><td id=\"$\">$</td></tr></table>",
                "<p class=\"float\" id=\"$\">$</p>",
                "<p>Text before <span id=\"$\">$</span> and after.</p>",
                "<div style=\"display:none\"><h2 id=\"$\">$</h2></div>",
            };
            QByteArray body;
            int count = 0;
            for (int round = 0; round < 2; ++round) {
                for (auto form : forms) {
                    const auto id = name + QByteArray::number(count);
                    body += form.replace("$", id);
                    toc += "<li><a href=\"" + file + "#" + id + "\">" + id + "</a></li>";
                    for (int paragraph = 0; paragraph < 6 + count * 7 % 13; ++paragraph)
                        body += "<p>" + prose(count + paragraph, 2 + paragraph % 5) + "</p>";
                    ++count;
                }
            }
            return body;
        };
        const auto one = part("text.xhtml", "one"), two = part("two.xhtml", "two");
        // A float in a slice hides the pages after its end, so test both.
        const QByteArray breaks = "h2{page-break-before:always}",
                         floats = ".float{float:left;width:6em}";
        for (const QByteArray &css : { breaks, breaks + floats, QByteArray(), floats }) {
            auto files = styledBook("p{margin:0}" + css, one,
                                    { { "two.xhtml", test::publisherHtml(two) },
                                      { "nav.xhtml", test::publisherHtml(toc + "</ol></nav>") } },
                                    "<itemref idref=\"two.xhtml\"/>");
            files["two.xhtml"].replace("</head>",
                                       "<link rel=\"stylesheet\" href=\"style.css\"/></head>");
            files["book.opf"].replace("href=\"nav.xhtml\"",
                                      "href=\"nav.xhtml\" properties=\"nav\"");
            EngineDocument whole(test::readerFonts());
            open(whole, files);
            const auto exact = whole.chapters();
            require(exact.size() == 80, "The fixture needs 80 contents entries");
            QStringList expected;
            for (const auto &entry : exact)
                expected.append(whole.goTo(entry.position) ? pageRecord(whole) : QString());
            int failed = 0, sliceStarts = 0;
            for (const int pages : { 1, 3, 5 }) {
                EngineDocument model(test::readerFonts());
                open(model, files);
                model.setChapterSlices(pages);
                QString error;
                require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
                // Each jump goes to the other spine item.
                for (int step = 0; step < exact.size(); ++step) {
                    const int i = step / 2 + (step % 2 ? 0 : 40);
                    const bool moved = model.goToChapter(i, model.chapters()[i].position);
                    const auto shown = pageRecord(model);
                    if (moved == expected[i].isEmpty() || (moved && shown != expected[i])) {
                        ++failed;
                        std::printf("slices of %d pages: the jump to %s %s\n", pages,
                                    qPrintable(exact[i].title),
                                    moved ? "opened another page" : "failed");
                    }
                    // Hidden text has no page. The position must still be the
                    // page on screen, or the wrong chapter shows as current.
                    require(moved || model.position() == model.pageStart(model.page()),
                            "A failed jump left the position away from the page");
                    sliceStarts += moved && model.page() == 0 && i % 40 > 0;
                }
            }
            require(failed == 0, "A jump to another spine item missed its place");
            require(sliceStarts > 0, "The fixture needs a target at the start of a slice");
        }
    }

    std::printf(
            "PASS: slices of %d pages; %d pages whole, %d pages in slices, largest layout %d pages\n",
            slicePages, int(whole.size()), int(forward.size()), largest);
#else
    std::printf("SKIP: stock CREngine lays out a whole spine item\n");
#endif
    return 0;
}
