#include "engine/blaze/adapter/engine_document.h"
#include "check.h"
#include "epub_fixture.h"
#include "reader_inputs.h"
#include "support/strings.h"
#include <QBuffer>
#include <QGuiApplication>
#include <QDir>
#include <QTemporaryDir>
#include <cstdio>

namespace {
void openResources(kobalt::EngineDocument &model, const QMap<QString, QByteArray> &data,
                   QJsonObject settings, QSize size, kobalt::OpeningProgress progress = {})
{
    const auto sizes = kobalt::test::resourceSizes(data);
    auto source = kobalt::test::memoryResources(data);
    settings["font_pixels"] = 40;
    settings["line_spacing"] = 100;
    if (!settings.contains("margin_pixels"))
        settings["margin_pixels"] = 0;
    if (!settings.contains("column_spacing"))
        settings["column_spacing"] = 20;
    if (!settings.contains("top_margin_pixels"))
        settings["top_margin_pixels"] = 0;
    if (!settings.contains("bottom_margin_pixels"))
        settings["bottom_margin_pixels"] = 0;
    QString error;
    require(model.openResources(source, sizes, size, settings, &error, std::move(progress)),
            qPrintable(error));
}

void open(kobalt::EngineDocument &model, const QByteArray &body, const QByteArray &css = {},
          QJsonObject settings = {}, QSize size = { 1072, 1448 }, bool rtl = false,
          kobalt::OpeningProgress progress = {})
{
    const QMap<QString, QByteArray> data{
        { "mimetype", "application/epub+zip" },
        { "META-INF/container.xml",
          "<container xmlns='urn:oasis:names:tc:opendocument:xmlns:container' version='1.0'><rootfiles><rootfile full-path='book.opf' media-type='application/oebps-package+xml'/></rootfiles></container>" },
        { "book.opf",
          QByteArray(
                  "<package xmlns='http://www.idpf.org/2007/opf' version='3.0'><metadata><title>Columns</title></metadata><manifest><item id='c' href='c.xhtml' media-type='application/xhtml+xml'/></manifest><spine")
                  + (rtl ? " page-progression-direction='rtl'" : "")
                  + "><itemref idref='c'/></spine></package>" },
        { "c.xhtml",
          "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>p{margin:0;text-indent:0}" + css
                  + "</style></head><body>" + body + "</body></html>" }
    };
    openResources(model, data, settings, size, std::move(progress));
}

QMap<QString, QByteArray> chapterBook(int firstColumns, bool rtl)
{
    const auto html = [](const char *name, int count) {
        QByteArray body;
        for (int i = 0; i < count; ++i)
            body += "<p style='page-break-before:always'>" + QByteArray(name)
                    + QByteArray::number(i) + "<br/>"
                    + QByteArray("Amber birch cedar.<br/>").repeated(i == count - 1 ? 8 : 16)
                    + "</p>";
        return "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>p{margin:0;text-indent:0;line-height:1}</style></head><body>"
                + body + "</body></html>";
    };
    return {
        { "mimetype", "application/epub+zip" },
        { "META-INF/container.xml",
          "<container xmlns='urn:oasis:names:tc:opendocument:xmlns:container' version='1.0'><rootfiles><rootfile full-path='book.opf' media-type='application/oebps-package+xml'/></rootfiles></container>" },
        { "book.opf",
          QByteArray(
                  "<package xmlns='http://www.idpf.org/2007/opf' version='2.0'><metadata><title>Chapter columns</title></metadata><manifest><item id='a' href='a.xhtml' media-type='application/xhtml+xml'/><item id='b' href='b.xhtml' media-type='application/xhtml+xml'/><item id='toc' href='toc.ncx' media-type='application/x-dtbncx+xml'/></manifest><spine toc='toc'")
                  + (rtl ? " page-progression-direction='rtl'" : "")
                  + "><itemref idref='a'/><itemref idref='b'/></spine></package>" },
        { "toc.ncx",
          "<ncx xmlns='http://www.daisy.org/z3986/2005/ncx/' version='2005-1'><head/><docTitle><text>Chapter columns</text></docTitle><navMap><navPoint id='a' playOrder='1'><navLabel><text>Short chapter</text></navLabel><content src='a.xhtml'/></navPoint><navPoint id='b' playOrder='2'><navLabel><text>Next chapter</text></navLabel><content src='b.xhtml'/></navPoint></navMap></ncx>" },
        { "a.xhtml", html("A", firstColumns) },
        { "b.xhtml", html("B", 13) }
    };
}

void alignedChapterSpreads()
{
    for (bool rtl : { false, true }) {
        for (int firstColumns : { 1, 2, 3 }) {
            kobalt::EngineDocument reader(kobalt::test::readerFonts());
            openResources(reader, chapterBook(firstColumns, rtl),
                          { { "columns", 2 }, { "chapter_starts_spread", true } }, { 1000, 800 });
            const int next = (firstColumns + 1) / 2;
            const auto chapters = reader.chapters();
            require(chapters.size() == 2 && chapters[1].page == next,
                    "Chapter did not begin on the next available spread");
            require(reader.pages() == next + 7,
                    "Chapter alignment added the wrong number of spreads");
            require(reader.go(next - 1), "Cannot open the last spread of the first chapter");
            if (firstColumns % 2) {
                const auto image = reader.image(next - 1);
                const int trailing = rtl ? 0 : 500;
                for (int y = 0; y < image.height(); ++y)
                    for (int x = trailing; x < trailing + 500; ++x)
                        require(qRed(image.pixel(x, y)) == 255,
                                "Blank chapter column contains ink");
                require(reader.wordAt({ trailing + 40, 20 }).text.isEmpty(),
                        "Blank chapter column selected a word");
            }
            require(reader.turnTarget(next - 1, 1) == next
                            && reader.turnTarget(next, -1) == next - 1,
                    "A blank column became a page-turn target");
            require(reader.goTo(chapters[1].position) && reader.page() == next,
                    "Chapter jump missed its new spread");
            require(reader.applyAppearance(kobalt::appearance::Patch(
                            QJsonObject{ { "chapter_starts_spread", false } })),
                    "Cannot disable chapter alignment");
            require(reader.chapters()[1].page == firstColumns / 2,
                    "Disabling chapter alignment did not restore continuous spreads");
        }
    }
}

void chapterBreakInsideSpineItem()
{
    // Chapter B can follow A on the same page, start after a forced break,
    // or follow other text placed on a fresh page by an unrelated break.
    for (int layout = 0; layout < 4; ++layout) {
        auto files = chapterBook(1, false);
        files["toc.ncx"].replace("b.xhtml", "a.xhtml#part");
        const QByteArray after = layout == 2 ? " style='page-break-after:always'" : "";
        const QByteArray before = layout == 1 ? " style='page-break-before:always'" : "";
        const QByteArray bridge =
                layout == 3 ? "<p style='page-break-before:always'>Still A</p>" : "";
        files["a.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><body><p" + after
                + ">First chapter.</p>" + bridge + "<h2 id='part'" + before
                + ">Second chapter</h2><p>Its first words.</p></body></html>";
        kobalt::EngineDocument reader(kobalt::test::readerFonts());
        openResources(reader, files, { { "columns", 2 }, { "chapter_starts_spread", true } },
                      { 1000, 800 });
        const auto chapters = reader.chapters();
        const int expected = layout == 1 || layout == 2 ? 1 : 0;
        require(chapters.size() == 2 && chapters[1].page == expected,
                qPrintable(QString("Incorrect grouping at in-file chapter break %1").arg(layout)));
    }
}

void nonLinearColumns()
{
    for (bool rtl : { false, true }) {
        auto book = chapterBook(1, rtl);
        book["book.opf"].replace("<itemref idref='b'/>", "<itemref idref='b' linear='no'/>");
        kobalt::EngineDocument reader(kobalt::test::readerFonts());
        openResources(reader, book, { { "columns", 2 }, { "hide_nonlinear_fragments", true } },
                      { 1000, 800 });
        const auto chapters = reader.chapters();
        require(chapters.size() == 2 && chapters[1].page == 1 && reader.turnTarget(0, 1) == 0,
                "A hidden section must begin on its own screen after the end of linear text");
        const auto paper = reader.image(0);
        const int trailing = rtl ? 0 : 500;
        for (int y = 0; y < paper.height(); ++y)
            for (int x = trailing; x < trailing + 500; ++x)
                require(qRed(paper.pixel(x, y)) == 255,
                        "A hidden chapter painted beside linear text");
        require(reader.wordAt({ trailing + 40, 20 }).text.isEmpty(),
                "The empty column must not select hidden text");
        require(reader.goTo(chapters[1].position) && reader.page() == 1
                        && reader.turnTarget(1, 1) == 2 && reader.turnTarget(1, -1) == 0,
                "A chapter jump must allow reading the hidden section and returning to linear text");
        require(reader.applyAppearance(kobalt::appearance::Patch(
                        QJsonObject{ { "hide_nonlinear_fragments", false } })),
                "Cannot show non-linear fragments");
        require(reader.chapters()[1].page == 0 && reader.turnTarget(0, 1) == 1,
                "Showing non-linear fragments must restore the mixed first screen");
    }
}

void chapterProgress()
{
    for (bool rtl : { false, true })
        for (int firstColumns : { 2, 3, 4 }) {
            kobalt::EngineDocument model(kobalt::test::readerFonts());
            openResources(model, chapterBook(firstColumns, rtl), { { "columns", 2 } },
                          { 1000, 800 });
            const auto chapters = model.chapters();
            require(chapters.size() == 2 && chapters[1].page == firstColumns / 2,
                    "Chapter fixture lost its column boundary");
            const int firstScreens = firstColumns == 2 ? 1 : 2;
            const int nextScreen = chapters[1].page;
            for (bool supplied : { false, true }) {
                if (supplied)
                    model.setChapters(chapters, chapters);
                require(model.go(0), "Cannot open the short chapter");
                const auto anchor = model.position();
                const auto progress = model.chapterProgress();
                require(progress.title == "Short chapter" && progress.page == 1
                                && progress.pages == firstScreens,
                        "Chapter total omitted its final shared screen or included the next full screen");
                require(model.chapterSelection(model.chapters()).pages == firstScreens
                                && model.position() == anchor,
                        "Chapter selection disagreed with the total or moved the reader");
                require(model.go(nextScreen), "Cannot open the chapter boundary");
                if (firstColumns == 3) {
                    require(!model.searchPage("A2", nextScreen).hits.isEmpty()
                                    && !model.searchPage("B0", nextScreen).hits.isEmpty(),
                            "Shared screen lost one of its chapters");
                    const auto mixed = model.chapterProgress();
                    // The first column still belongs to the short chapter,
                    // regardless of where the table of contents came from.
                    require(mixed.title == "Short chapter" && mixed.page == 2 && mixed.pages == 2,
                            "Shared-screen chapter label or page count changed");
                }
                require(model.goTo(chapters[1].position), "Cannot open the next chapter");
                const auto next = model.chapterProgress();
                require(next.title == "Next chapter" && next.page == 1 && next.pages == 7,
                        "Next chapter did not retain its first shared screen");
                require(model.go(model.pages() - 1) && model.chapterProgress().page == 7
                                && model.chapterProgress().pages == 7,
                        "Last chapter lost its partial final screen");
            }
            if (firstColumns == 3) {
                // Keep the engine's text width unchanged while changing the screen
                // grouping, so cached chapter pages must include the column count.
                require(model.applyAppearance(kobalt::appearance::Patch({ { "columns", 1 } }),
                                              { 490, 800 })
                                && model.go(0),
                        "Cannot reflow to one column");
                require(model.chapters()[1].page == 3 && model.chapterProgress().pages == 3,
                        "Chapter pages stayed grouped after switching to one column");
                require(model.applyAppearance(kobalt::appearance::Patch({ { "columns", 2 } }),
                                              { 1000, 800 })
                                && model.go(0) && model.chapterProgress().pages == 2,
                        "Chapter total lost its shared screen after reflow");
            }
        }
}

void midColumnChapterProgress(bool twoColumns, bool rtl, bool startsOnNewColumn = false)
{
    auto book = chapterBook(2, rtl);
    book["toc.ncx"].replace("src='a.xhtml'", "src='b.xhtml#first'");
    book["toc.ncx"].replace("src='b.xhtml'", "src='b.xhtml#next'");
    book["b.xhtml"] =
            "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>p,h2{margin:0;text-indent:0;line-height:1}</style></head><body>"
            "<p>Front one</p><p style='page-break-before:always'>Front two</p>"
            "<p style='page-break-before:always'>Front three</p><h2 id='first'>First TOC</h2>"
            "<p>Chapter one</p><p style='page-break-before:always'>Chapter one second column</p>"
            "<p style='page-break-before:always'>Shared before</p><h2 id='next'>Last TOC</h2>"
            "<p>Shared after</p><p style='page-break-before:always'>Last column</p>"
            "</body></html>";
    if (startsOnNewColumn)
        book["b.xhtml"].replace("<h2 ", "<h2 style='page-break-before:always' ");
    const QJsonObject options{ { "two_columns_landscape", twoColumns } };
    const QSize size(1000, 800), smaller(900, 510);
    kobalt::EngineDocument whole(kobalt::test::readerFonts()), partial(kobalt::test::readerFonts());
    openResources(whole, book, options, size);
    openResources(partial, book, options, size);
    const auto paragraphPosition = [](int paragraph) {
        return QString("/body/DocFragment[2]/body/p[%1]/text().0").arg(paragraph);
    };
    const auto front = kobalt::strings::get("reader.front_matter");
    for (const auto viewport : { size, smaller }) {
        if (viewport != size)
            require(whole.applyAppearance({}, viewport) && partial.applyAppearance({}, viewport),
                    "Cannot change the chapter fixture layout");
        const auto links = whole.chapters();
        require(links.size() == 2 && whole.goTo(paragraphPosition(3)),
                "The fixture lost the first contents entry or its preceding text");
        const int frontPages = whole.page() + 1;
        require(whole.goTo(paragraphPosition(6)),
                "The fixture lost the paragraph before the final contents entry");
        const int firstPages = whole.page() - links[0].page + 1;
        const int lastPages = whole.pages() - links[1].page;
        if (!startsOnNewColumn && viewport == size)
            require(frontPages > links[0].page && firstPages > links[1].page - links[0].page,
                    "The headings must share a screen with their preceding text");
        if (startsOnNewColumn)
            require(frontPages == links[0].page && firstPages == links[1].page - links[0].page,
                    "The headings must start on a screen without preceding text");
        partial.setChapterSlices(25);
        require(partial.showSpineItems(1, 1) && partial.goTo(paragraphPosition(3)),
                "Cannot open the chapter fixture window");
        require(partial.prepareFullDocument({}) == kobalt::Engine::FullDocument::Ready,
                "Cannot prepare the chapter fixture whole layout");
        require(partial.setChapterMode(false, {}, viewport),
                "Cannot adopt the chapter fixture whole layout");
        require(partial.position() == paragraphPosition(3), "Adoption moved the reading position");
        for (const int paragraph : { 1, 3, 4, 6, 7, 8 }) {
            const auto position = paragraphPosition(paragraph);
            require(whole.goTo(position) && partial.goTo(position),
                    "The layouts did not open the same text");
            const int firstPage =
                    paragraph < 4 ? 0 : (paragraph < 7 ? links[0].page : links[1].page);
            const int total = paragraph < 4 ? frontPages : (paragraph < 7 ? firstPages : lastPages);
            const auto title =
                    paragraph < 4 ? front : (paragraph < 7 ? links[0].title : links[1].title);
            const int chapterPage = whole.page() - firstPage + 1;
            for (auto *reader : { &whole, &partial }) {
                const auto progress = reader->chapterProgress();
                require(progress.title == title && progress.pages == total
                                && progress.page == chapterPage && chapterPage <= total,
                        "The contents heading excluded a screen shared with earlier text");
            }
        }
    }
}

void chapterOpeningBeforeContentsTarget()
{
    QImage illustration(32, 32, QImage::Format_RGB32);
    illustration.fill(Qt::black);
    QByteArray image;
    QBuffer imageBuffer(&image);
    require(imageBuffer.open(QIODevice::WriteOnly) && illustration.save(&imageBuffer, "PNG"),
            "Cannot create the illustrated chapter fixture");
    const QByteArray tail = "<p class='new'>Old chapter tail.</p>";
    const QByteArray picture = "<p class='new'><img src='old.png' /></p>";
    for (const auto &earlier : { QByteArray(), tail, picture }) {
        const bool shared = !earlier.isEmpty();
        auto files = chapterBook(1, false);
        files["book.opf"].replace("version='2.0'", "version='3.0'");
        files["book.opf"].replace(
                "id='toc' href='toc.ncx' media-type='application/x-dtbncx+xml'",
                "id='nav' href='nav.xhtml' media-type='application/xhtml+xml' properties='nav'");
        files["book.opf"].replace(" toc='toc'", "");
        files["book.opf"].replace(
                "</manifest>",
                "<item id='image' href='old.png' media-type='image/png'/></manifest>");
        files["old.png"] = image;
        files["nav.xhtml"] =
                "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'>"
                "<body><nav epub:type='toc'><ol><li><a href='b.xhtml#old'>Short chapter</a></li>"
                "<li><span>Part Two</span><ol><li><a href='b.xhtml#next'>Next chapter</a></li></ol>"
                "</li></ol></nav></body></html>";
        files["b.xhtml"] =
                "<html xmlns='http://www.w3.org/1999/xhtml'><head>"
                "<style>p,h2{margin:0;text-indent:0}.new{page-break-before:always}</style>"
                "</head><body><h2 id='old'>Short chapter</h2>"
                // The line break leaves white space below the last line of the chapter.
                "<p>Old chapter text.<br/>\n</p>"
                + earlier + (shared ? "<h2>" : "<h2 class='new'>")
                + "<span>Next</span> chapter</h2>\n"
                  "<p id='next'>Opening paragraph.</p>"
                  "<p class='new'>Continuation of the story.</p></body></html>";
        if (!shared) {
            auto explicitLinks = files;
            explicitLinks["nav.xhtml"].replace("<span>Part Two</span>",
                                               "<a href='b.xhtml#part'>Part Two</a>");
            explicitLinks["b.xhtml"].replace("<span>Next</span>", "<span id='part'>Next</span>");
            explicitLinks["nav.xhtml"].replace(
                    "Next chapter</a></li>",
                    "Next chapter</a><ol><li><a href='b.xhtml#one'>I</a></li></ol></li>");
            explicitLinks["b.xhtml"].replace("Opening paragraph.</p>",
                                             "Opening paragraph.</p><p id='one'>I</p>");
            kobalt::EngineDocument reader(kobalt::test::readerFonts());
            openResources(reader, explicitLinks, { { "columns", 1 } }, { 800, 1000 });
            const auto chapters = reader.chapters();
            require(chapters.size() == 4 && chapters[1].position != chapters[2].position
                            && chapters[3].depth == 2,
                    "Both the heading and opening paragraph need explicit destinations");
            for (const int index : { 1, 2, 3 }) {
                require(reader.goToChapter(index, chapters[index].position)
                                && reader.chapterSelection(chapters).current == index,
                        "A heading's explicit destination must stay distinct from the paragraph");
            }
            require(reader.goToChapter(1, chapters[1].position), "Cannot open the group heading");
            const auto group = reader.chapterProgress();
            require(group.title == "Part Two" && group.page == 1 && group.pages == 2,
                    "A heading sharing its opening page with a child must count that chapter");
            require(reader.turnInWindow(1) && reader.chapterProgress().page == 2
                            && reader.chapterProgress().pages == group.pages,
                    "Turning past the group heading changed the chapter count");
        }
        for (const bool chapterMode : { false, true }) {
            kobalt::EngineDocument reader(kobalt::test::readerFonts());
            openResources(reader, files, { { "columns", 1 } }, { 800, 1000 });
            if (chapterMode) {
                reader.setChapterSlices(25);
                require(reader.showSpineItems(1, 1), "Cannot open the chapter window");
                require(reader.prepareFullDocument({}) == kobalt::Engine::FullDocument::Ready,
                        "Cannot prepare the whole book for the Hybrid count");
            }
            const auto chapters = reader.chapters();
            require(chapters.size() == 3 && chapters[2].page == chapters[0].page + 1
                            && chapters[1].position == chapters[2].position,
                    "The chapter opening must follow the first chapter and share its group's target");
            require(reader.go(chapters[0].page), "Cannot open the previous chapter");
            auto progress = reader.chapterProgress();
            require(progress.pages == (shared ? 2 : 1),
                    "Only a screen with earlier chapter content belongs to both chapters");
            const auto searchHeading = [&] {
                int hits = 0;
                kobalt::SearchBatch batch;
                for (int pass = 0; !batch.done; ++pass) {
                    require(pass < 100, "Chapter search did not finish");
                    batch = reader.searchText("Next", batch.cursor, 5, kobalt::SearchScope::Chapter,
                                              reader.position(), false);
                    hits += batch.hits.size();
                }
                return hits;
            };
            if (!shared) {
                require(searchHeading() == 0, "Previous chapter search must exclude the heading");
                if (!chapterMode) {
                    const auto counts = reader.wordCounts();
                    require(counts.chapters.size() == 3 && counts.chapters[0].words == 7,
                            "Word counts must continue to use the publisher's chapter targets");
                }
            }
            require(reader.turnInWindow(1) && reader.page() == chapters[2].page,
                    "Cannot turn to the chapter opening");
            progress = reader.chapterProgress();
            const auto expectedTitle = shared ? "Short chapter" : "Next chapter";
            const int expectedPage = shared ? 2 : 1;
            require(progress.title == expectedTitle && progress.page == expectedPage,
                    "The reading position should select the chapter whose content starts the page");
            auto copiedChapters = chapters;
            copiedChapters.detach();
            const auto indexed = reader.chapterSelection(chapters);
            const auto scanned = reader.chapterSelection(copiedChapters);
            require(scanned.current == indexed.current && scanned.next == indexed.next
                            && scanned.page == indexed.page && scanned.pages == indexed.pages,
                    "Chapter progress must agree for indexed and copied contents");
            if (!shared)
                require(searchHeading() == 1, "The new chapter's search must include its heading");
            if (chapterMode) {
                const auto exact = reader.chapterPageCount();
                require(exact.paging == kobalt::ChapterProgress::Paging::Exact
                                && exact.title == expectedTitle && exact.page == expectedPage,
                        "The Hybrid count must use the same chapter boundary as the chapter window");
            }
            require(reader.turnInWindow(1), "Cannot turn past the chapter opening");
            progress = reader.chapterProgress();
            require(progress.title == "Next chapter" && progress.page == 2 && progress.pages == 2,
                    "The next chapter must count from its opening screen");
            require(reader.goToChapter(2, chapters[2].position)
                            && reader.position() == chapters[2].position,
                    "The chapters list must still jump to the publisher's target");
            progress = reader.chapterProgress();
            require(progress.title == "Next chapter" && progress.page == 1 && progress.pages == 2,
                    "The chapter jump must land on the first screen of the chapter");
        }
    }
}

void partialLineBeforeChapterOpening()
{
    auto files = chapterBook(1, false);
    files["book.opf"].replace("<itemref idref='a'/>", "");
    files["toc.ncx"].replace("src='a.xhtml'", "src='b.xhtml#old'");
    files["toc.ncx"].replace("src='b.xhtml'", "src='b.xhtml#next'");
    files["b.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><head>"
                       "<style>p,h2{margin:0;text-indent:0}#old{font-size:135px}</style>"
                       "</head><body><p id='old'>M</p><h2>Next chapter</h2>"
                       "<p id='next'>Opening paragraph.</p></body></html>";

    kobalt::EngineDocument reader(kobalt::test::readerFonts());
    openResources(reader, files, { { "columns", 1 } }, { 800, 250 });
    const auto chapters = reader.chapters();
    require(chapters.size() == 2 && chapters[1].page == 1, "Expected the heading on page two");
    require(reader.go(0) && reader.turnInWindow(1), "Cannot turn to the shared page");
    const auto image = reader.image(reader.page());
    // The oversized M continues onto this page, above the heading that the
    // normal page turn chose as its first bookmark.
    require(reader.position().contains("/h2[1]/"),
            "Expected the page to start at the heading bookmark");
    bool hasInk = false;
    for (int x = 0; x < image.width() && !hasInk; ++x)
        hasInk = qGray(image.pixel(x, 0)) < 128;
    require(hasInk, "Expected ink from the previous chapter on the top edge of the page");
    const auto progress = reader.chapterProgress();
    require(progress.title == "Short chapter",
            qPrintable(QString("Expected the previous chapter on the shared page, got '%1'")
                               .arg(progress.title)));
}

// A position from the platform or a link can name only the file of a chapter,
// while its contents entry points to an element inside that file. The chapter
// must be the one that a page turn to the same page finds.
void chapterAtFileStart(bool chapterMode, bool rtl, bool vertical)
{
    QImage illustration(32, 32, QImage::Format_RGB32);
    illustration.fill(Qt::black);
    QByteArray image;
    QBuffer imageBuffer(&image);
    require(imageBuffer.open(QIODevice::WriteOnly) && illustration.save(&imageBuffer, "PNG"),
            "Cannot create the file start fixture");

    struct Opening
    {
        const char *name;
        QByteArray body;
        const char *title;
    };

    const QVector<Opening> openings{
        { "wrapper", "<div id='next'><h2>Heading</h2></div>", "Next chapter" },
        { "heading", "<h2 id='next'>Heading</h2>", "Next chapter" },
        { "empty elements", "<p> </p><p><a id='mark'></a></p><h2 id='next'>Heading</h2>",
          "Next chapter" },
        { "hidden text", "<p style='display:none'>Hidden.</p><h2 id='next'>Heading</h2>",
          "Next chapter" },
        { "picture in the chapter", "<div id='next'><img src='old.png'/><h2>Heading</h2></div>",
          "Next chapter" },
        { "earlier text", "<p>Old chapter tail.</p><h2 id='next'>Heading</h2>", "Short chapter" },
        { "earlier picture", "<p><img src='old.png'/></p><h2 id='next'>Heading</h2>",
          "Short chapter" },
        { "earlier empty page",
          "<div style='width:40px;height:40px;border:4px solid black;page-break-after:always'>"
          "</div><h2 id='next'>Heading</h2>",
          "Short chapter" },
    };
    const auto openBook = [&](kobalt::EngineDocument &reader,
                              const QMap<QString, QByteArray> &files) {
        openResources(reader, files, { { "columns", 1 } }, { 800, 1000 });
        if (!chapterMode)
            return;
        reader.setChapterSlices(25);
        require(reader.showSpineItems(1, 1), "Cannot open the file start window");
    };
    const auto bookWith = [&](const QByteArray &body) {
        auto files = chapterBook(2, rtl);
        files["book.opf"].replace(
                "</manifest>",
                "<item id='image' href='old.png' media-type='image/png'/></manifest>");
        files["old.png"] = image;
        files["toc.ncx"].replace("src='b.xhtml'", "src='b.xhtml#next'");
        files["b.xhtml"].replace("<body>", "<body>" + body);
        if (vertical)
            for (const auto *name : { "a.xhtml", "b.xhtml" })
                files[name].replace("<style>", "<style>body{writing-mode:vertical-rl}");
        return files;
    };
    for (const auto &opening : openings) {
        const auto files = bookWith(opening.body);
        // An element path with and without an offset names the same place.
        for (const auto *location : { "/body/DocFragment[2].0", "/body/DocFragment[2]" }) {
            const auto fail = [&](const char *what) {
                return QString("%1 at %2, chapter mode %3, vertical %4: %5")
                        .arg(opening.name, location)
                        .arg(chapterMode)
                        .arg(vertical)
                        .arg(what);
            };
            kobalt::EngineDocument reader(kobalt::test::readerFonts());
            openBook(reader, files);
            require(reader.goTo(location), qPrintable(fail("cannot open the file start")));
            const auto position = reader.position();
            const auto chapters = reader.chapters();
            require(chapters.size() == 2, qPrintable(fail("missing contents")));
            const auto progress = reader.chapterProgress();
            const auto selection = reader.chapterSelection(chapters);
            auto copied = chapters;
            copied.detach();
            const auto scanned = reader.chapterSelection(copied);
            require(progress.title == opening.title,
                    qPrintable(fail(qPrintable("the header shows " + progress.title))));
            require(reader.chapterTitle(position) == opening.title,
                    qPrintable(fail("a label names another chapter")));
            require(scanned.current == selection.current && scanned.next == selection.next
                            && scanned.page == selection.page && scanned.pages == selection.pages,
                    qPrintable(fail("copied contents select another chapter")));
            require(reader.position() == position,
                    qPrintable(fail("reading the chapter moved the position")));
            // A page turn puts the position at the first content of the page.
            require(reader.go(reader.page()), qPrintable(fail("cannot go to the page")));
            const auto turned = reader.chapterProgress();
            require(turned.title == progress.title && turned.page == progress.page
                            && turned.pages == progress.pages
                            && reader.chapterSelection(chapters).current == selection.current,
                    qPrintable(fail(qPrintable("a page turn shows " + turned.title))));
        }
    }

    // Selecting an entry keeps that entry, also when a nested one follows
    // without text between them. The file start belongs to the nested one.
    auto files = bookWith("<div id='group'><h2 id='next'>Heading</h2></div>");
    files["toc.ncx"].replace("src='a.xhtml'", "src='b.xhtml#group'");
    kobalt::EngineDocument reader(kobalt::test::readerFonts());
    openBook(reader, files);
    const auto chapters = reader.chapters();
    require(chapters.size() == 2 && chapters[0].position != chapters[1].position,
            "The nested entries need their own positions");
    for (const int index : { 0, 1 })
        require(reader.goToChapter(index, chapters[index].position)
                        && reader.chapterSelection(chapters).current == index,
                "Selecting an entry marked the entry after it");
    require(reader.goTo("/body/DocFragment[2]") && reader.chapterSelection(chapters).current == 1,
            "The file start must select the last entry before its first text");

    // Text before the first entry is front matter. Without such text, the
    // start of the file belongs to the entry.
    for (const bool earlier : { false, true }) {
        auto front = bookWith((earlier ? QByteArray("<p>Preface.</p>") : QByteArray())
                              + "<h2 id='next'>Heading</h2>");
        front["toc.ncx"].replace("src='a.xhtml'", "src='b.xhtml#next'");
        kobalt::EngineDocument opened(kobalt::test::readerFonts());
        openBook(opened, front);
        require(opened.goTo("/body/DocFragment[2]"), "Cannot open the front matter fixture");
        require(opened.chapterProgress().title
                        == (earlier ? kobalt::strings::get("reader.front_matter")
                                    : QString("Next chapter")),
                "Only text before the first entry is front matter");
    }
}

void chapterEstimateAtSpineStart()
{
    using Paging = kobalt::ChapterProgress::Paging;
    for (const bool precedingText : { false, true }) {
        auto files = chapterBook(2, false);
        files["toc.ncx"].replace("src='b.xhtml'", "src='b.xhtml#chapter'");
        files["b.xhtml"].replace(
                "<body>",
                precedingText ? "<body><p>Before the heading.</p><h2 id='chapter'>Heading</h2>"
                              : "<body><h2 id='chapter'>Heading</h2>");
        files["b.xhtml"].replace("<p style='page-break-before:always'>B0", "<p>B0");
        kobalt::EngineDocument reader(kobalt::test::readerFonts());
        openResources(reader, files, {}, { 800, 1000 });
        require(reader.showSpineItems(0, 1) && reader.go(0),
                "Cannot open the chapter estimate fixture");
        while (reader.refinePageEstimate()) { }
        require(reader.roughPages().pages > 0, "The fixture must have a complete page estimate");
        const auto chapters = reader.chapters();
        require(chapters.size() == 2, "The fixture must provide both chapter anchors");
        if (precedingText) {
            const int earlierPage =
                    reader.pagesOf({ "/body/DocFragment[2]/body/p[1]" }).value(0, -1);
            require(earlierPage >= 0 && earlierPage == chapters[1].page,
                    "The heading must share its first screen with preceding text");
        }
        const auto count = reader.chapterPageCount();
        require(count.paging == (precedingText ? Paging::Pending : Paging::SpineItem),
                "The chapter estimate must distinguish the first text from a later heading on the same screen");
    }
}

// A cached two-column layout keeps the hanging-punctuation allowance it was
// laid out with. Both settings give 420-pixel columns, so only the allowance
// (40 or 2 pixels) tells the two layouts apart.
void cachedColumns()
{
    const QByteArray paragraph = "<p style='text-align:justify'>"
            + QByteArray("\xe2\x80\x9c"
                         "Amber,"
                         "\xe2\x80\x9d"
                         " said birch. Cedar, dogwood, elm and fir; "
                         "\xe2\x80\x9c"
                         "quite so."
                         "\xe2\x80\x9d"
                         " ")
                      .repeated(200)
            + "</p>";
    const QSize size(1000, 800);

    struct Layout
    {
        int margin, spacing;
    };

    const Layout wide{ 40, 80 }, narrow{ 78, 4 };
    for (bool hanging : { false, true }) {
        QTemporaryDir root;
        require(root.isValid(), "Cannot create a column cache directory");
        const auto settings = [&](Layout layout) {
            return QJsonObject{ { "columns", 2 },
                                { "hanging_punctuation", hanging },
                                { "margin_pixels", layout.margin },
                                { "column_spacing", layout.spacing } };
        };
        // Returns the number of full layouts during the opening.
        const auto cached = [&](kobalt::EngineDocument &model, Layout layout) {
            model.setDocumentCache(root.path() + "/.cache", QByteArray(64, 'c'), "columns-test",
                                   1024 * 1024);
            int formats = 0;
            open(model, paragraph, {}, settings(layout), size, false,
                 [&](kobalt::OpeningStage stage, int percent) {
                     if (stage == kobalt::OpeningStage::Pages && percent == 0)
                         ++formats;
                 });
            return formats;
        };
        kobalt::EngineDocument freshWide(kobalt::test::readerFonts()),
                freshNarrow(kobalt::test::readerFonts());
        open(freshWide, paragraph, {}, settings(wide), size);
        open(freshNarrow, paragraph, {}, settings(narrow), size);
        const auto column = [](kobalt::EngineDocument &model, Layout layout) {
            return model.image(0).copy(layout.margin, 0, 420, 800);
        };
        require((column(freshWide, wide) == column(freshNarrow, narrow)) == !hanging,
                "The column fixture does not show the hanging-punctuation allowance");
        {
            kobalt::EngineDocument parsed(kobalt::test::readerFonts());
            require(cached(parsed, wide) > 0 && !parsed.openedFromCache()
                            && parsed.saveDocumentCache(),
                    "Cannot save two columns to the document cache");
        }
        kobalt::EngineDocument restored(kobalt::test::readerFonts());
        require(cached(restored, wide) == 0 && restored.openedFromCache(),
                "A cached two-column book with an unchanged allowance was laid out again");
        require(restored.pages() == freshWide.pages(), "Cached columns changed the page count");
        for (int page : { 0, restored.pages() / 2, restored.pages() - 1 })
            require(restored.image(page) == freshWide.image(page),
                    "Cached columns differ from a fresh layout");
        kobalt::EngineDocument changed(kobalt::test::readerFonts());
        const int formats = cached(changed, narrow);
        require(changed.openedFromCache() && (formats > 0) == hanging,
                "A changed allowance reused cached columns, or an unchanged one laid them out again");
        require(changed.pages() == freshNarrow.pages(), "Cached columns kept the old page count");
        for (int page : { 0, changed.pages() / 2, changed.pages() - 1 })
            require(changed.image(page) == freshNarrow.image(page),
                    "Cached columns kept stale geometry");
    }
}
} // namespace

// Checks each column against a single-column render, screen counts, gutters, selection, search, links, reading order and cache reuse with hanging punctuation.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    partialLineBeforeChapterOpening();
    alignedChapterSpreads();
    chapterBreakInsideSpineItem();
    nonLinearColumns();
    chapterProgress();
    chapterOpeningBeforeContentsTarget();
    for (bool chapterMode : { false, true }) {
        chapterAtFileStart(chapterMode, false, false);
        chapterAtFileStart(chapterMode, true, false);
        chapterAtFileStart(chapterMode, true, true);
    }
    chapterEstimateAtSpineStart();
    for (bool rtl : { false, true })
        for (bool twoColumns : { false, true })
            midColumnChapterProgress(twoColumns, rtl);
    midColumnChapterProgress(false, false, true);
    cachedColumns();
    for (bool rtl : { false, true })
        for (bool dark : { false, true })
            for (int count : { 1, 2 }) {
                kobalt::EngineDocument model(kobalt::test::readerFonts());
                const auto paragraph = QByteArray("<p>")
                        + QByteArray(
                                  "<a href='https://example.test/'>Amber</a> birch cedar dogwood elm fir. ")
                                  .repeated(100)
                        + "</p>";
                open(model, paragraph, {}, { { "columns", count }, { "dark_mode", dark } },
                     { 1000, 800 }, rtl);
                require(model.state().value("columns").toInt() == count,
                        "Column count did not reach the model");
                require(model.pages() > 1, "Column fixture needs multiple screens");
                const auto image = model.image(0);
                require(image.size() == QSize(1000, 800), "Column rendering resized the screen");
                if (count > 1) {
                    const int width = (1000 - 20 * (count - 1)) / count;
                    kobalt::EngineDocument narrow(kobalt::test::readerFonts());
                    open(narrow, paragraph, {}, { { "columns", 1 }, { "dark_mode", dark } },
                         { width, 800 }, rtl);
                    require(model.pages() == (narrow.pages() + count - 1) / count,
                            "Column screens lost logical pages");
                    for (int i = 0; i < count; ++i)
                        require(image.copy((rtl ? count - 1 - i : i) * (width + 20), 0, width, 800)
                                        == narrow.image(i),
                                "Column text differs from its native-size engine rendering");
                }
                QVector<kobalt::WordSelection> words;
                for (int column = 0; column < count; ++column) {
                    const int width = (1000 - 20 * (count - 1)) / count;
                    const int left =
                            (rtl ? count - 1 - column : column) * (width + (count > 1 ? 20 : 0));
                    kobalt::WordSelection selected;
                    for (int y = 5; y < 80 && selected.text.isEmpty(); y += 3)
                        for (int x = left + 5; x < left + width && selected.text.isEmpty(); x += 4)
                            selected = model.wordAt({ x, y });
                    require(!selected.text.isEmpty(), "A column cannot select its text");
                    require(!selected.rectangles.isEmpty(), "A column selection lost its geometry");
                    require(selected.rectangles.first().left() >= left
                                    && selected.rectangles.first().right() < left + width,
                            "Selection geometry is in the wrong column");
                    require(model.page() == 0, "Hit testing changed the reading page");
                    words.append(selected);
                }
                if (count > 1) {
                    require(words.first().start != words.last().start,
                            "Columns repeat the same text");
                    const auto geometry =
                            model.annotationGeometry(words.first().start, words.last().end);
                    require(geometry.start.visible && geometry.end.visible,
                            "Cross-column annotation lost a handle");
                    require(rtl ? geometry.start.first.x() > geometry.end.first.x()
                                : geometry.start.first.x() < geometry.end.first.x(),
                            "Cross-column handles are in the wrong order");
                    require(qGray(image.pixel((1000 - 20 * (count - 1)) / count + 10, 20))
                                    == (dark ? 0 : 255),
                            "Column gutter has the wrong paper color");
                    require(model.wordAt({ (1000 - 20 * (count - 1)) / count + 10, 20 })
                                    .text.isEmpty(),
                            "Column gutter selected text");
                }
                QVector<bool> linked(count, false);
                for (const auto &link : model.pageLinks())
                    for (const auto &rectangle : link.rectangles) {
                        const int column = rectangle.center().x() / (1000 / count);
                        if (column >= 0 && column < count)
                            linked[column] = true;
                    }
                for (bool found : linked)
                    require(found, "A column lost its links");
                QVector<bool> searched(count, false);
                const auto matches = model.searchPage("Amber", 0);
                for (const auto &hit : matches.hits) {
                    require(hit.page == 0, "Search returned a logical column as the screen number");
                    for (const auto &rectangle : model.rangeRects(hit.start, hit.end)) {
                        const int column = rectangle.center().x() / (1000 / count);
                        if (column >= 0 && column < count)
                            searched[column] = true;
                    }
                }
                for (bool found : searched)
                    require(found, "Search missed a column");
                require(model.page() == 0, "Search changed the reading page");
                const auto anchor = model.position();
                require(model.go(1) && model.page() == 1,
                        "Turning did not advance a complete screen");
                require(model.goTo(anchor) && model.page() == 0,
                        "Column position restoration changed the screen");
                require(model.go(model.pages() - 1), "Cannot open last column screen");
                require(!model.image(model.page()).isNull(),
                        "Last partial screen failed to render");
                require(!model.applyAppearance(kobalt::appearance::Patch({ { "columns", 0 } }))
                                && !model.applyAppearance(
                                        kobalt::appearance::Patch({ { "columns", 3 } })),
                        "Invalid column count was accepted");
                require(model.applyAppearance(
                                kobalt::appearance::Patch({ { "columns", count == 2 ? 1 : 2 } })),
                        "Cannot change column count");
                require(model.viewport() == QSize(1000, 800), "Column change lost screen size");
            }
    for (bool rtl : { false, true })
        for (bool dark : { false, true })
            for (bool hanging : { false, true })
                for (int count : { 2 }) {
                    const QByteArray paragraph = "<p>"
                            + QByteArray("Amber birch cedar dogwood elm fir. ").repeated(100)
                            + "</p>";
                    kobalt::EngineDocument model(kobalt::test::readerFonts());
                    open(model, paragraph, {},
                         { { "columns", count },
                           { "hanging_punctuation", hanging },
                           { "margin_pixels", 40 },
                           { "top_margin_pixels", 25 },
                           { "bottom_margin_pixels", 35 },
                           { "dark_mode", dark } },
                         { 1000, 800 }, rtl);
                    for (int gap : { 0, 20, 90 }) {
                        require(model.applyAppearance(
                                        kobalt::appearance::Patch({ { "column_spacing", gap } })),
                                "Cannot change column spacing");
                        require(model.state().value("column_spacing").toInt() == gap,
                                "Column spacing was not retained");
                        const int width = (1000 - 80 - gap * (count - 1)) / count;
                        kobalt::EngineDocument narrow(kobalt::test::readerFonts());
                        open(narrow, paragraph, {},
                             { { "hanging_punctuation", hanging },
                               { "top_margin_pixels", 25 },
                               { "bottom_margin_pixels", 35 },
                               { "dark_mode", dark } },
                             { width, 800 }, rtl);
                        const auto image = model.image(0);
                        for (int i = 0; i < count; ++i) {
                            const int left = 40 + (rtl ? count - 1 - i : i) * (width + gap);
                            require(image.copy(left, 0, width, 800) == narrow.image(i),
                                    "Screen margins or spacing changed the column text width");
                            kobalt::WordSelection word;
                            for (int y = 28; y < 75 && word.text.isEmpty(); y += 3)
                                for (int x = left + 2; x < left + width && word.text.isEmpty();
                                     x += 4)
                                    word = model.wordAt({ x, y });
                            // Hanging can include the glyph's side bearing as well as punctuation.
                            const int allowance = hanging ? qMax(1, qMin(40, gap / 2)) : 0;
                            require(!word.text.isEmpty()
                                            && word.rectangles.first().left() >= left - allowance
                                            && word.rectangles.first().right()
                                                    < left + width + allowance,
                                    "Outside margins displaced column selection geometry");
                        }
                        for (int x : { 10, 990 }) {
                            require(qGray(image.pixel(x, 60)) == (dark ? 0 : 255),
                                    "Outside margin has the wrong paper color");
                            require(model.wordAt({ x, 60 }).text.isEmpty(),
                                    "Outside margin selected a word");
                        }
                        if (gap > 0)
                            require(model.wordAt({ 40 + width + gap / 2, 60 }).text.isEmpty(),
                                    "Custom column gap selected text");
                    }
                    model.resize({ 800, 1000 });
                    require(model.state().value("columns").toInt() == 2
                                    && model.state().value("column_spacing").toInt() == 90,
                            "Portrait rotation changed the column choice or spacing");
                    model.resize({ 1000, 800 });
                    require(model.state().value("columns").toInt() == 2
                                    && model.state().value("column_spacing").toInt() == 90,
                            "Landscape rotation changed the column choice or spacing");
                    require(model.applyAppearance(
                                    kobalt::appearance::Patch({ { "margin_pixels", 60 } })),
                            "Cannot change outer margins");
                    require(model.applyAppearance(kobalt::appearance::Patch({ { "columns", 1 } })),
                            "Cannot restore one column with outer margins");
                    kobalt::EngineDocument single(kobalt::test::readerFonts());
                    open(single, paragraph, {},
                         { { "hanging_punctuation", hanging },
                           { "margin_pixels", 60 },
                           { "top_margin_pixels", 25 },
                           { "bottom_margin_pixels", 35 },
                           { "dark_mode", dark } },
                         { 1000, 800 }, rtl);
                    require(model.image(0) == single.image(0),
                            "Column settings changed single-column margins");
                    require(!model.applyAppearance(
                                    kobalt::appearance::Patch({ { "column_spacing", -1 } }))
                                    && !model.applyAppearance(kobalt::appearance::Patch(
                                            { { "column_spacing",
                                                kobalt::maximumLegacyColumnSpacingPixels()
                                                        + 1 } })),
                            "Invalid column spacing was accepted");
                }
    for (bool rtl : { false, true }) {
        kobalt::EngineDocument full(kobalt::test::readerFonts()),
                clipped(kobalt::test::readerFonts());
        const QByteArray body = "<p>" + QByteArray("A B C D E F ").repeated(100) + "</p>";
        const QJsonObject settings{ { "columns", 2 }, { "column_spacing", 0 } };
        open(full, body, {}, settings, { 160, 240 }, rtl);
        open(clipped, body, {}, settings, { 123, 240 }, rtl);
        require(clipped.image(0) == full.image(0).copy(0, 0, 123, 240),
                "A column beyond the viewport must be clipped at the screen edge");
    }
    kobalt::EngineDocument cramped(kobalt::test::readerFonts());
    open(cramped, "<p>" + QByteArray("Amber birch cedar dogwood elm fir. ").repeated(100) + "</p>",
         {}, { { "columns", 2 }, { "margin_pixels", 120 }, { "column_spacing", 120 } },
         { 320, 800 });
    const auto crampedMatches = cramped.searchPage("Amber", 0);
    require(!crampedMatches.hits.isEmpty(), "Tight viewport lost its text");
    for (const auto &hit : crampedMatches.hits)
        for (const auto &rect : cramped.rangeRects(hit.start, hit.end))
            require(rect.left() >= 80 && rect.right() < 240,
                    "Tight viewport let column text escape outer margins");
    // Both columns share the height left by the strips. With 40 px type at
    // 100%, three estimated lines need 144 px of the remaining 420 px.
    {
        const QByteArray body = "<p>" + QByteArray("Amber birch cedar. ").repeated(100) + "</p>";
        kobalt::EngineDocument phone(kobalt::test::readerFonts()),
                fitted(kobalt::test::readerFonts());
        open(phone, body, {},
             { { "two_columns_landscape", true },
               { "top_margin_pixels", 180 },
               { "bottom_margin_pixels", 180 } },
             { 720, 1300 });
        const auto portrait = phone.image(0);
        phone.resize({ 1480, 420 });
        open(fitted, body, {},
             { { "columns", 2 }, { "top_margin_pixels", 138 }, { "bottom_margin_pixels", 138 } },
             { 1480, 420 });
        require(phone.image(0) == fitted.image(0) && phone.pages() == fitted.pages(),
                "Landscape columns did not fit the margins to the remaining text height");
        phone.resize({ 720, 1300 });
        require(phone.image(0) == portrait, "Portrait did not restore both vertical margins");
    }
    const QByteArray sample = "<h2>Two columns</h2><p>"
            + QByteArray(
                      "A reader keeps the chapter ready. Changing the size of the words should preserve the passage. We can turn the page, visit another chapter, and return to the same place. ")
                      .repeated(30)
            + "</p>";
    const auto captures = qEnvironmentVariable("KOBALT_TEST_COLUMN_SPACING_CAPTURE_DIR");
    for (int margin : { 0, 48, 80 }) {
        kobalt::EngineDocument relative(kobalt::test::readerFonts());
        open(relative, sample, {},
             { { "two_columns_landscape", true },
               { "column_spacing_percent", 150 },
               { "margin_pixels", margin } },
             { 1000, 800 });
        require(relative.state().value("columns").toInt() == 2
                        && relative.state().value("column_spacing").toInt() == 60,
                "Font-relative column spacing changed with outside margins");
        if (!captures.isEmpty()) {
            require(QDir().mkpath(captures), "Cannot create spacing capture directory");
            require(relative.image(0).save(captures
                                           + QString("/font-size-margin-%1.png").arg(margin)),
                    "Cannot save text-size sample");
            kobalt::EngineDocument marginRelative(kobalt::test::readerFonts());
            open(marginRelative, sample, {},
                 { { "columns", 2 },
                   { "column_spacing", qRound(margin * 1.5) },
                   { "margin_pixels", margin } },
                 { 1000, 800 });
            require(marginRelative.image(0).save(captures
                                                 + QString("/page-margin-%1.png").arg(margin)),
                    "Cannot save margin-relative sample");
        }
        require(relative.applyAppearance(kobalt::appearance::Patch({ { "font_pixels", 60 } }))
                        && relative.state().value("column_spacing").toInt() == 90,
                "Changing text size did not update the column separator");
        const auto position = relative.position();
        relative.resize({ 800, 1000 });
        require(relative.state().value("columns").toInt() == 1
                        && relative.state().value("two_columns_landscape").toBool(),
                "Portrait did not temporarily use one column");
        relative.resize({ 1000, 800 });
        require(relative.state().value("columns").toInt() == 2
                        && relative.state().value("column_spacing").toInt() == 90,
                "Landscape did not restore two columns and the font-relative gap");
        require(relative.goTo(position), "Rotation lost the saved passage");
        require(relative.applyAppearance(
                        kobalt::appearance::Patch({ { "two_columns_landscape", false } }))
                        && relative.state().value("columns").toInt() == 1,
                "Disabling landscape columns retained the current two-column rendering");
        require(!relative.applyAppearance(
                        kobalt::appearance::Patch({ { "column_spacing_percent", 99 } }))
                        && !relative.applyAppearance(
                                kobalt::appearance::Patch({ { "column_spacing_percent", 301 } })),
                "Invalid relative column spacing was accepted");
    }
    std::puts(
            "PASS: one and two columns preserve text, geometry, chapter progress, cached layouts and screen navigation");
}
