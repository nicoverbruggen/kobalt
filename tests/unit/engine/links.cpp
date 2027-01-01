#include "engine_fixtures.h"
#include "reader_inputs.h"
#include "reading/opening_job.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/reader_source.h"
#include "book_fixtures.h"
#include <QTemporaryDir>
#include "support/qt_compat.h"
#include "engine/blaze/adapter/engine_document.h"
#include <QBuffer>
#include <QFile>
#include <QGuiApplication>
#include <QMap>
#include <cstdio>
#include "check.h"
#include "epub_fixture.h"
#include "reader_source_index_probe.h"

namespace kobalt {
struct ReaderFootnoteProbe
{
    static const ColumnView *prepared(const EngineDocument &document)
    {
        return document.ahead_ ? document.ahead_->engine_.get() : nullptr;
    }

    static ColumnView &view(EngineDocument &document) { return *document.engine_; }

    static auto &container(EngineDocument &document) { return document.source_->container; }

    static auto &linkTargets(EngineDocument &document) { return document.source_->linkTargets; }
};
} // namespace kobalt

namespace {
QImage decoratedLink(const QByteArray &markup, const QByteArray &css, bool dark)
{
    const auto files = kobalt::test::epub(
            { { "c.xhtml",
                "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>p{margin:0;text-indent:0}"
                        + css + "</style></head><body><p>" + markup + "</p></body></html>" } },
            { "Link decoration" });
    const auto sizes = kobalt::test::resourceSizes(files);
    auto resources = kobalt::test::memoryResources(files);
    kobalt::EngineDocument model(kobalt::test::readerFonts());
    QString error;
    require(model.openResources(
                    resources, sizes, QSize(800, 600),
                    kobalt::qt::object({ { "font_pixels", 40 }, { "dark_mode", dark } }), &error),
            qPrintable(error));
    require(model.pageLinks().size() == 1, "Decorated link lost its hit region");
    const auto image = model.image(0);
    kobalt::EngineDocument preview(kobalt::test::readerFonts());
    require(preview.openPreview(model, QSize(800, 600), &error), qPrintable(error));
    require(preview.image(0) == image, "Link decoration changed in the appearance preview");
    return image;
}

void linksStayOnTheirPage()
{
    const auto files = kobalt::test::epub(
            { { "c.xhtml",
                "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>p{margin:0}"
                "</style></head><body><p id='start'>First page</p>"
                "<p style='page-break-before:always'><a href='#start'>Return</a></p></body></html>" } },
            { "Page boundary" });
    kobalt::EngineDocument model(kobalt::test::readerFonts());
    QString error;
    require(model.openResources(kobalt::test::memoryResources(files),
                                kobalt::test::resourceSizes(files), QSize(600, 800), {}, &error),
            qPrintable(error));
    require(model.pages() == 2, "Link fixture needs exactly two pages");
    ldomXRangeList links;
    kobalt::ReaderFootnoteProbe::view(model).getCurrentPageLinks(links);
    require(links.length() == 0, "The first page collected the next page's link");
    require(model.go(1), "Cannot reach the page with the link");
    kobalt::ReaderFootnoteProbe::view(model).getCurrentPageLinks(links);
    require(links.length() == 1, "The second page lost its link");
}

void inpageMarkup()
{
    using namespace kobalt;

    struct Case
    {
        QByteArray body;
        bool note;
    };

    const QList<Case> cases{
        { "<aside id='note' epub:type='footnote'><p>Explicit note.</p></aside>", true },
        { "<section id='note' epub:type='note'><p>Explicit note.</p></section>", true },
        { "<div id='note' epub:type='endnote'><p>Explicit note.</p></div>", true },
        { "<div id='note' epub:type='rearnote'><p>Explicit note.</p></div>", true },
        { "<aside id='note' epub:type='annotation footnote'><p>Tokenized note.</p></aside>", true },
        { "<aside id='note' role='doc-footnote'><p>Explicit note.</p></aside>", true },
        { "<aside id='note' role='doc-endnote'><p>Explicit note.</p></aside>", true },
        { "<aside id='note' role='doc-note'><p>Explicit note.</p></aside>", true },
        { "<aside id='note' role='doc-rearnote'><p>Explicit note.</p></aside>", true },
        { "<div class='_idFootnotes'><div class='_idFootnote'><p id='note'>InDesign note.</p></div><p>Group text.</p></div>",
          true },
        { "<div class='footnotes'><div class='footnote'><p><a class='label' id='note' href='#ref'>[1]</a> Labeled note.</p></div></div>",
          true },
        { "<p id='note' data-kobalt-page-note='start'>A source-supplied marker.</p>", false },
        { "<div class='footnotes'><div class='footnote'><p id='note'>An unlinked note.</p></div></div>",
          false },
        { "<p id='note'>An ordinary numeric destination.</p>", false },
        { "<section id='note' epub:type='footnotes'><p>A whole note group.</p></section>", false },
        { "<a id='note' epub:type='note' href='#ref'>Backlink.</a>", false },
        { "<div class='_idFootnotes'><a id='note' class='_idFootnote' href='#ref'>Backlink.</a></div>",
          false },
        { "<aside id='note' epub:type='footnote' style='display:none'><p>Hidden note.</p></aside>",
          false }
    };
    for (const auto &test : cases) {
        auto files = test::linkBook();
        files["OEBPS/first.xhtml"] =
                "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'><body>"
                "<p id='ref'>Read the reference <a href='#note'>1</a>.</p>"
                + test.body + "</body></html>";
        const auto sizes = kobalt::test::resourceSizes(files);
        auto resources = kobalt::test::memoryResources(files);
        EngineDocument document(test::readerFonts());
        QString error;
        require(document.openResources(resources, sizes, QSize(800, 900),
                                       { { "inpage_footnotes", true } }, &error),
                qPrintable(error));
        require((ReaderFootnoteProbe::view(document)
                         .getPageList()
                         ->operator[](0)
                         ->footnotes.length()
                 > 0) == test.note,
                test.body.constData());
    }
}

// Compare actual pixels so publisher boxes cannot leak through the footer clip.
void inpageStyling()
{
    using namespace kobalt;
    for (bool dark : { false, true }) {
        const auto render = [dark](const QByteArray &css, bool enabled, bool markup,
                                   bool withList = false) {
            auto files = test::linkBook();
            const QByteArray content = markup
                    ? "A <em>formatted</em> note with <strong>emphasis</strong> and x<sup>2</sup>."
                    : "A formatted note with emphasis and x2.";
            files["OEBPS/first.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>"
                    + css
                    + "</style></head><body><p id='ref'>Text <a href='#note'>1</a> and <a href='#second'>2</a>.</p>"
                      "<div class='footnotes'><h3>FOOTNOTES:</h3><div class='footnote'>"
                      "<p><a class='label' id='note' href='#ref'>[1]</a> "
                    + content + "</p><p>Continuation paragraph.</p>"
                    + (withList ? "<ul><li>List item.</li></ul>" : "")
                    + "<p><a class='label' id='second' href='#ref'>[2]</a> Another note.</p>"
                      "</div></div></body></html>";
            const auto sizes = kobalt::test::resourceSizes(files);
            auto resources = kobalt::test::memoryResources(files);
            EngineDocument document(test::readerFonts());
            QString error;
            require(document.openResources(
                            resources, sizes, QSize(800, 900),
                            qt::object({ { "inpage_footnotes", enabled }, { "dark_mode", dark } }),
                            &error),
                    qPrintable(error));
            if (enabled)
                require(ReaderFootnoteProbe::view(document)
                                        .getPageList()
                                        ->operator[](0)
                                        ->footnotes.length()
                                == 2,
                        "Labeled Gutenberg notes were merged or their continuation was split");
            // Gutenberg popups also include list siblings up to the next label.
            const auto links = document.pageLinks();
            require(links.size() >= 2, "Missing Gutenberg note references");
            const auto first = document.linkDetails(links[0].source);
            const auto second = document.linkDetails(links[1].source);
            require(first.kind == LinkKind::Footnote && first.html.contains("formatted")
                            && first.html.contains("Continuation paragraph.")
                            && first.html.contains("List item.") == withList
                            && !first.html.contains("Another note."),
                    "The first Gutenberg preview lost its continuation or included the next note");
            require(second.kind == LinkKind::Footnote && second.html.contains("Another note.")
                            && !second.html.contains("formatted")
                            && !second.html.contains("List item.")
                            && !second.html.contains("Continuation paragraph."),
                    "The second Gutenberg preview included the preceding note");
            return document.image(0);
        };
        const QByteArray publisher =
                ".footnotes,.footnote,.footnote p,.footnote a,.footnote em,.footnote ul,.footnote li{"
                "margin:27px!important;padding:13px!important;border:3px dashed!important;"
                "background-color:#888!important;text-indent:3em!important}";
        render({}, false, true, true);
        require(render(publisher, true, true, true) == render({}, true, true, true),
                "A Gutenberg list inherited publisher spacing outside the page note");
        const auto clean = render({}, true, true);
        require(render(publisher, true, true) == clean,
                "Publisher boxes or spacing override Kobalt page-note styling");
        require(render(publisher, false, true) != render({}, false, true),
                "Disabled page notes discarded publisher styling");
        require(render({}, true, false) != clean,
                "Page-note styling discarded inline content markup");
    }
}

// Keep the source on the next page. Only the referenced note can affect page one.
void gutenbergNoteBlocks()
{
    using namespace kobalt;
    const auto render = [](const QByteArray &first, const QByteArray &second, bool enabled = true) {
        auto files = test::linkBook();
        files["OEBPS/first.xhtml"] =
                "<html xmlns='http://www.w3.org/1999/xhtml'><body>"
                "<p id='ref'>Text <a href='#one'>1</a>.</p>"
                "<p style='page-break-before:always'>Next page</p>"
                "<div class='footnotes'><div class='footnote'>"
                "<p><a class='label' id='one' href='#ref'>[1]</a> First note.</p>"
                + first + "<p><a class='label' id='two' href='#ref'>[2]</a> Second note.</p>"
                + second + "</div></div></body></html>";
        EngineDocument document(test::readerFonts());
        QString error;
        require(document.openResources(test::memoryResources(files), test::resourceSizes(files),
                                       QSize(800, 900), { { "inpage_footnotes", enabled } },
                                       &error),
                qPrintable(error));
        return document.image(0);
    };
    for (const QByteArray &block :
         { QByteArray("<ul><li>List item.</li></ul>"), QByteArray("<ol><li>List item.</li></ol>"),
           QByteArray("<blockquote><p>List item.</p></blockquote>") }) {
        auto changed = block;
        changed.replace("List", "Test");
        const auto page = render(block, block);
        require(page != render(changed, block), "The page note omitted a Gutenberg block");
        require(page == render(block, changed),
                "The page note included a block from the next note");
        require(render(block, {}, false) == render(changed, {}, false),
                "Disabled page notes copied a Gutenberg block to the reference page");
    }
}

void chapterPageNotes()
{
    using namespace kobalt;
    // Window the opening chapter, then compare both the window and the complete
    // book using the same cross-chapter link. Empty and missing notes add no page.
    for (const QByteArray &body :
         { QByteArray("<aside id='café' epub:type='footnote'><p>Referenced note.</p></aside>"),
           QByteArray("<aside id='café' epub:type='footnote'></aside>"),
           QByteArray(
                   "<aside id='café' epub:type='footnote' style='display:none'><p>Hidden note.</p></aside>"),
           QByteArray("<aside id='elsewhere' epub:type='footnote'><p>Unlinked note.</p></aside>"),
           QByteArray("<p id='café'>Ordinary passage.</p>") }) {
        auto files = test::linkBook();
        files["OEBPS/first.xhtml"] =
                "<html xmlns='http://www.w3.org/1999/xhtml'><body><p>Read <a href='Notes/foot%20notes.xhtml#caf%C3%A9'>1</a> now.</p></body></html>";
        files["OEBPS/Notes/foot notes.xhtml"] =
                "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'><body>"
                + body + "</body></html>";
        QTemporaryDir dir;
        require(test::writeBook(dir.path(), "notes.epub", files), "Cannot write chapter notes");
        QFile file(dir.filePath("notes.epub"));
        require(file.open(QIODevice::ReadOnly), "Cannot read chapter notes");
        const auto book = file.readAll();
        QString error;
        const auto image = [&](bool window, bool enableAfterOpen) {
            EngineDocument document(test::readerFonts());
            QJsonObject settings{ { "font_pixels", 28 },
                                  { "inpage_footnotes", !enableAfterOpen },
                                  { "koblaze_first_spine_item", window ? 0 : -1 },
                                  { "koblaze_last_spine_item", window ? 0 : -1 } };
            require(document.open(book, { 600, 800 }, settings, &error), qPrintable(error));
            const auto anchor = document.position();
            if (enableAfterOpen) {
                require(!document.applyAppearance(appearance::Patch(
                                { { "inpage_footnotes", true }, { "margin_pixels", -1 } })),
                        "Enabling page notes accepted a negative margin");
                require(document.applyAppearance(
                                appearance::Patch({ { "inpage_footnotes", true } })),
                        "Cannot turn on chapter notes");
                require(document.position() == anchor, "Turning on chapter notes moved the reader");
            }
            if (window
                && (body.contains("elsewhere") || body.contains("Ordinary")
                    || body.contains("footnote'></aside>")))
                require(document.bookFraction() >= 0,
                        "An unlinked or empty note loaded the whole book");
            const bool displaysNote = body.contains("Referenced");
            require((ReaderFootnoteProbe::view(document)
                             .getPageList()
                             ->operator[](0)
                             ->footnotes.length()
                     > 0) == displaysNote,
                    "Missing or unexpected page-note text");
            return document.image(0);
        };
        const auto accurate = image(false, false);
        require(image(true, false) == accurate && image(true, true) == accurate,
                "Cold and enabled chapter notes must match the complete book");
    }
}

void interruptPageNoteCheck()
{
    using namespace kobalt;
    auto files = test::linkBook();
    files["OEBPS/first.xhtml"] =
            "<html xmlns='http://www.w3.org/1999/xhtml'><body><p>Current chapter.</p></body></html>";
    files["OEBPS/Notes/foot notes.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><body>"
            + QByteArray("<p>A longer chapter of ordinary prose.</p>").repeated(100000)
            + "</body></html>";
    QTemporaryDir dir;
    require(test::writeBook(dir.path(), "large.epub", files), "Cannot write no-note book");
    QFile file(dir.filePath("large.epub"));
    require(file.open(QIODevice::ReadOnly), "Cannot read no-note book");
    const auto book = file.readAll();
    QString error;
    const QJsonObject chapter{ { "koblaze_first_spine_item", 0 },
                               { "koblaze_last_spine_item", 0 } };
    EngineDocument document(test::readerFonts());
    require(document.open(book, { 600, 800 }, chapter, &error), qPrintable(error));
    const auto anchor = document.position();
    const auto pixels = document.image(0);
    int checks = 0;
    document.setLayoutInterrupt([&] { return ++checks == 4; });
    const appearance::Patch enable({ { "inpage_footnotes", true } });
    require(!document.applyAppearance(enable) && checks == 4, "A cancelled note scan kept running");
    require(document.position() == anchor && document.image(0) == pixels,
            "A cancelled note scan changed the visible chapter");
    document.setLayoutInterrupt({});
    require(document.applyAppearance(enable) && document.bookFraction() >= 0,
            "Retrying a note-free book must keep chapter rendering");
}

// A note character has a source location and a separate display at each citation.
void repeatedFootnotePosition()
{
    using namespace kobalt;
    auto files = test::linkBook();
    files["OEBPS/second.xhtml"].replace(
            "</body>",
            "<p>Again <a role='doc-noteref' href='Notes/foot%20notes.xhtml#long'>same note</a>.</p></body>");
    files["OEBPS/nav.xhtml"].replace("</body>",
                                     "<nav epub:type=\"page-list\"><ol>"
                                     "<li><a href=\"second.xhtml#destination\">24</a></li>"
                                     "<li><a href=\"Notes/foot%20notes.xhtml#long\">301</a></li>"
                                     "</ol></nav></body>");
    const auto resources = test::memoryResources(files);
    const auto sizes = test::resourceSizes(files);
    const auto open = [&](EngineDocument &document, const QJsonObject &settings) {
        QString error;
        require(document.openResources(resources, sizes, { 800, 900 }, settings, &error),
                qPrintable(error));
    };
    EngineDocument document(test::readerFonts());
    open(document, { { "inpage_footnotes", true }, { "font_pixels", 32 } });
    auto *pages = ReaderFootnoteProbe::view(document).getPageList();
    QMap<QString, int> continuations;
    QString firstReference;
    int second = -1;
    QStringList failures;
    for (int page = 0; page < pages->length(); ++page) {
        const auto &info = *pages->get(page);
        if (info.height || !info.footnotes.length())
            continue;
        require(document.go(page), "Cannot visit a continuation");
        const auto chapter = document.chapterProgress();
        if (chapter.title == "References" && firstReference.isEmpty())
            firstReference = document.state().value("note_reference").toString();
        if (chapter.title == "Passages" && second < 0)
            second = page;
        ++continuations[chapter.title];
        EngineDocument reopened(test::readerFonts());
        open(reopened, document.state());
        const auto restored = reopened.chapterProgress();
        if (reopened.page() != page || reopened.position() != document.position()
            || reopened.pagesOf({ reopened.position() }).value(0, -1) != page
            || restored.title != chapter.title || restored.page != chapter.page)
            failures << QString("%1 %2 reopened at %3 %4")
                                .arg(chapter.title)
                                .arg(page)
                                .arg(restored.title)
                                .arg(reopened.page());
    }
    require(continuations["References"] > 1 && continuations["Passages"] > 1,
            "Both references must have multiple continuation pages");
    require(document.go(second), "Cannot return to the second citation");
    const auto position = document.position();
    const auto saved = document.state();
    const auto reference = saved.value("note_reference").toString();
    const auto frame = capture(document, {}, false, {}, 0, true);
    const auto row = captureBookmarkLocations(document, { position }, false, false, {}, true,
                                              { { 0, reference } });
    require(row.printedPages.value(0) == "24" && document.printedPageLabel(position) == "301",
            "Distinguish the citation from its Notes source");
    require(frame.printedPage == row.printedPages.value(0) && frame.printedPosition == "24"
                    && frame.pageStart == position,
            "Label the continuation with the citing page and keep the note position");
    require(document.pageExcerpt(second).contains("Note paragraph"),
            "The bookmark excerpt must come from the visible note");
    if (document.linkDetails(reference).label != "same note")
        failures << "Missing exact link to the second citation";

    const auto chapterMatches = [&](const QString &query, const QString &citation) {
        const auto origin = searchScopePosition(position, citation);
        SearchBatch batch;
        int count = 0;
        for (int pass = 0; !batch.done; ++pass) {
            require(pass < 1000, "Current chapter search did not finish");
            batch = document.searchText(query, batch.cursor, 8, SearchScope::Chapter, origin,
                                        false);
            count += batch.hits.size();
        }
        return count;
    };
    require(chapterMatches("More destination text", reference) == 40,
            "Current chapter missed matches in Passages on a note continuation");
    require(chapterMatches("Note paragraph 25.", reference) == 0,
            "Current chapter included Notes while reading Passages");
    require(chapterMatches("Note paragraph 25.", {}) == 1,
            "Searching the same position without a citation must use Notes");

    const int spreadWidth = 2 * (800 - saved.value("margin_pixels").toInt())
            + saved.value("column_spacing").toInt();
    for (const auto size : { QSize(800, 1600), QSize(spreadWidth, 900) }) {
        EngineDocument reflowed(test::readerFonts());
        auto settings = saved;
        settings["two_columns_landscape"] = true;
        open(reflowed, settings);
        reflowed.resize(size);
        auto &view = ReaderFootnoteProbe::view(reflowed);
        const auto pointer =
                view.getDocument()->createXPointer(Utf8ToUnicode(position.toUtf8().constData()));
        auto point = pointer.toPoint();
        const auto chapter = reflowed.chapterProgress();
        const auto contents = reflowed.chapters();
        if (reflowed.position() != position || chapter.title != "Passages"
            || chapter.page != reflowed.page() - contents.at(1).page + 1
            || reflowed.chapterSelection(contents).current != 1 || !view.docToWindowPoint(point))
            failures << QString("Lost the second citation after reflow to %1x%2")
                                .arg(size.width())
                                .arg(size.height());
        if (size.width() == 800) {
            const auto &mixed = *view.getPageList()->get(reflowed.page());
            if (!mixed.height || !mixed.footnotes.length())
                failures << "Expected the saved note beside body text";
        } else if (reflowed.page() != second / 2 || point.x < size.width() / 2) {
            failures << "Expected the saved note in the second column";
        }
    }

    // The same prose also has an ordinary position in the Notes chapter.
    const auto hits = document.searchText("Note paragraph 25.", {}, 2).hits;
    require(hits.size() == 1, "Expected one source passage in Notes");
    const auto &hit = hits.first();
    const auto chapters = document.chapters();
    require(chapters.size() == 3 && chapters.last().title == "Notes", "Missing Notes chapter");
    if (!document.goToChapter(2, chapters.last().position) || document.page() <= second
        || document.page() != chapters.last().page || document.chapterProgress().title != "Notes")
        failures << "Contents missed Notes";
    if (!document.goTo(hit.start) || hit.page <= chapters.last().page || document.page() != hit.page
        || document.pagesOf({ hit.start }).value(0, -1) != hit.page
        || document.chapterProgress().title != "Notes")
        failures << "Search missed the original Notes passage";
    EngineDocument notes(test::readerFonts());
    open(notes, document.state());
    if (notes.page() != hit.page || notes.position() != hit.start
        || notes.chapterProgress().title != "Notes")
        failures << "Reopening Notes followed a citation";
    // Resolve the same character at both citations and at its source while
    // the reader is away from either continuation.
    const auto marks =
            captureBookmarkLocations(document, { hit.start, hit.start, hit.start }, false, false,
                                     {}, false, { { 0, firstReference }, { 1, reference } });
    require(marks.pages.size() == 3 && marks.pages[0] >= 0 && marks.pages[0] < marks.pages[1]
                    && marks.pages[1] < marks.pages[2] && marks.pages[2] == hit.page
                    && marks.bookPages == marks.pages,
            "Bookmarks confused repeated citations with the source note");
    if (document.continuationPage(position, reference) != second
        || !document.goTo(position, reference) || document.page() != second
        || document.chapterProgress().title != "Passages")
        failures << "Return to page missed the saved citation";
    auto legacy = saved;
    legacy.remove("note_reference");
    open(notes, legacy);
    if (notes.position() != position || notes.chapterProgress().title != "Notes")
        failures << "A legacy position without a citation missed the source passage";
    require(failures.isEmpty(), qPrintable(failures.join(", ")));
}

void footnoteContinuationProgress()
{
    using namespace kobalt;
    auto files = test::linkBook();
    // Only the referring chapter spans exactly one spine item in the estimate.
    files["OEBPS/nav.xhtml"].replace(
            "</ol>", "<li><a href='Notes/foot%20notes.xhtml#legacy'>Legacy</a></li></ol>");
    const auto resources = test::memoryResources(files);
    const auto sizes = test::resourceSizes(files);
    const auto open = [&](EngineDocument &document, const QJsonObject &settings) {
        QString error;
        require(document.openResources(resources, sizes, { 800, 900 }, settings, &error),
                qPrintable(error));
    };
    EngineDocument document(test::readerFonts());
    open(document, { { "inpage_footnotes", true }, { "font_pixels", 32 } });
    const auto reference = document.chapterProgress();
    require(reference.title == "References" && reference.pages > 2,
            "Expected a multi-page reference chapter");
    auto *pages = ReaderFootnoteProbe::view(document).getPageList();
    for (int page : { 1, 2 }) {
        const auto &info = *pages->get(page);
        require(!info.height && info.footnotes.length() && document.go(page),
                "Expected consecutive note-only pages");
        const auto chapter = document.chapterProgress();
        require(chapter.title == reference.title && chapter.pages == reference.pages
                        && chapter.page == reference.page + page,
                "A note continuation switched chapters or lost its countdown");
        const auto selection = document.chapterSelection(document.chapters());
        require(selection.current == 0 && selection.page == chapter.page,
                "Contents no longer selects the referring chapter");
        EngineDocument reopened(test::readerFonts());
        open(reopened, document.state());
        const auto restored = reopened.chapterProgress();
        require(reopened.page() == page && reopened.position() == document.position()
                        && restored.title == reference.title && restored.page == chapter.page,
                "Reopening a note lost its position or chapter progress");
    }

    // A memory-limited opening can retain a window with both the reference
    // and the note, even though they are in different files.
    auto saved = document.state();
    saved["koblaze_first_spine_item"] = 0;
    saved["koblaze_last_spine_item"] = 2;
    saved["koblaze_whole_book_declined"] = true;
    EngineDocument window(test::readerFonts());
    open(window, saved);
    require(window.partOfBook() && window.go(2), "Cannot open the note in a window");
    while (window.refinePageEstimate()) { }
    const auto estimate = window.chapterProgress();
    require(window.chapterPageCount().paging == ChapterProgress::Paging::SpineItem,
            "A continuation used the note file to decide whether the count was pending");
    require(estimate.title == reference.title && estimate.page == 3
                    && estimate.pages == reference.pages && window.roughPages().itemPage == 3,
            "The page estimate counted a continuation in the note source");
    window.setChapterSlices(25);
    window.resize({ 800, 901 });
    require(window.prepareFullDocument({}) == Engine::FullDocument::Ready,
            "Cannot prepare the full layout for note progress");
    const auto exact = window.chapterPageCount();
    require(exact.paging == ChapterProgress::Paging::Exact && exact.title == reference.title
                    && exact.page == 3,
            "The full layout counted a continuation in the note source");
}

// Exercise the engine's actual note fragments, not just a changed stylesheet.
void inpageFootnotes()
{
    using namespace kobalt;
    auto files = test::linkBook();
    files["OEBPS/first.xhtml"].replace("#short'", "#caf%C3%A9'");
    files["OEBPS/Notes/foot notes.xhtml"].replace("id='short'", "id='café'");
    files["OEBPS/first.xhtml"].replace(
            "</body>",
            "<p id='legacy-ref'>Another reference <a href='#legacy-note'>7</a>.</p>"
            "<div class='footnotes'><div class='footnote'><p>"
            "<a id='legacy-note' class='label' href='#legacy-ref'>[7]</a> Cached labeled note."
            "</p><p>Its continuation.</p><ul><li>Cached list.</li></ul></div></div></body>");
    // Keep this book small, but long enough to write a real parsed-book cache.
    files["OEBPS/Notes/foot notes.xhtml"].replace(QByteArray("Long note text. ").repeated(10000),
                                                  QByteArray("Hidden text."));
    files["OEBPS/Notes/foot notes.xhtml"].replace(
            "Second paragraph of the same note.",
            "Second paragraph of the same note. <a href='../first.xhtml#short-ref'>Return</a>");
    const auto sizes = kobalt::test::resourceSizes(files);
    auto resources = kobalt::test::memoryResources(files);
    const QSize viewport(800, 900);
    QString error;
    QTemporaryDir cache;
    require(cache.isValid(), "Cannot create note cache directory");
    const auto open = [&](EngineDocument &document, const QJsonObject &settings, bool cached) {
        if (cached)
            document.setDocumentCache(cache.path() + "/.cache", QByteArray(64, 'f'),
                                      "inpage-notes-test", 1024 * 1024);
        require(document.openResources(resources, sizes, viewport, settings, &error),
                qPrintable(error));
    };
    bool cacheWritten = false;
    for (int columns : { 1, 2 }) {
        for (bool dark : { false, true }) {
            auto settings = qt::object(
                    { { "font_pixels", 32 }, { "dark_mode", dark }, { "columns", columns } });
            EngineDocument document(test::readerFonts());
            open(document, settings, false);
            const auto original = document.image(0);
            require(ReaderFootnoteProbe::view(document)
                                    .getPageList()
                                    ->operator[](0)
                                    ->footnotes.length()
                            == 0,
                    "Default layout enabled page notes");
            const auto origin = document.position();
            require(document.applyAppearance(appearance::Patch({ { "inpage_footnotes", true } })),
                    "Cannot enable page notes");
            require(document.position() == origin, "Page notes lost the source reading position");
            require(document.image(0) != original, "Page notes did not change the rendered page");
            // A cross-chapter note can replace the chapter view with the whole book.
            auto &view = ReaderFootnoteProbe::view(document);
            const auto &first = *view.getPageList()->operator[](0);
            require(first.footnotes.length() >= 1, "Semantic EPUB notes were not paginated");
            int fragments = 0, notePages = 0;
            for (int page = 0; page < view.getPageList()->length(); ++page) {
                const auto &info = *view.getPageList()->operator[](page);
                int noteHeight = 0;
                for (int i = 0; i < info.footnotes.length(); ++i) {
                    require(info.footnotes[i].height > 0, "Empty note fragment");
                    noteHeight += info.footnotes[i].height;
                    ++fragments;
                }
                if (noteHeight) {
                    ++notePages;
                    require(info.height + noteHeight < viewport.height(),
                            "Overflowing note overlaps the main text or page boundary");
                }
                require(!document.image(page / columns).isNull(), "Cannot draw note continuation");
            }
            require(fragments > 2 && notePages > 1, "Long note did not continue across pages");
            require(document.go(0), "Cannot return to note reference");
            int noteTop =
                    viewport.height() - document.state().value("bottom_margin_pixels").toInt();
            for (int i = 0; i < first.footnotes.length(); ++i)
                noteTop -= first.footnotes[i].height;
            bool popup = false, backlink = false;
            QString noteTarget;
            for (const auto &link : document.pageLinks()) {
                const auto detail = document.linkDetails(link.source);
                if (detail.kind == LinkKind::Footnote && detail.html.contains("short")) {
                    popup = true;
                    noteTarget = detail.target;
                }
                if (detail.label == "Return" && detail.kind == LinkKind::Passage) {
                    require(document.linkDetails(link.source, true, {}, { false, true }).kind
                                    == LinkKind::Passage,
                            "Expanded detection treated a return to a note reference as a note");
                    backlink = link.rectangles.first().top() >= noteTop;
                    const auto word = document.wordAt(link.rectangles.first().center());
                    require(word.text == "Return",
                            "Displayed note text cannot be selected for Follow link");
                    require(document.rangeVisible(word.start, word.end),
                            "Displayed note selection is not considered visible");
                    require(!document.rangeRects(word.start, word.end).isEmpty(),
                            "Displayed note selection has no rectangles");
                    const auto geometry = document.annotationGeometry(word.start, word.end);
                    require(!geometry.rectangles.isEmpty() && geometry.start.visible
                                    && geometry.end.visible,
                            "Displayed note selection lost its rectangles or handles");
                    const QVector<QPair<QString, QString>> ranges{ { word.start, word.end } };
                    require(document.visibleRanges(ranges) == QVector<int>{ 0 },
                            "Displayed note highlight is filtered out");
                    const auto highlights = document.pageRangeRects(0, ranges);
                    require(highlights.size() == 1 && highlights.first() == geometry.rectangles,
                            "Saved note highlight cannot be redrawn");
                }
            }
            require(popup, "In-page notes disabled the existing popup");
            require(backlink, "Displayed note backlink has no usable hit region");
            require(document.goTo(noteTarget), "Popup Follow link cannot open the note");
            auto targetPoint =
                    view.getDocument()
                            ->createXPointer(Utf8ToUnicode(noteTarget.toUtf8().constData()))
                            .toPoint();
            require(view.docToWindowPoint(targetPoint),
                    "Popup Follow link opens an invisible note");
            require(document.goTo(origin), "Cannot return from the note to its reference");
            // Reflow and viewport layout reuse must use the new note policy.
            document.resize(QSize(1100, 700));
            document.resize(viewport);
            EngineDocument fresh(test::readerFonts());
            settings["inpage_footnotes"] = true;
            open(fresh, settings, false);
            require(document.pages() == fresh.pages() && document.image(0) == fresh.image(0),
                    "Reflow retained stale page-note layout");
            require(document.applyAppearance(appearance::Patch({ { "inpage_footnotes", false } })),
                    "Cannot disable page notes");
            settings["inpage_footnotes"] = false;
            settings["koblaze_first_spine_item"] = -1;
            EngineDocument ordinary(test::readerFonts());
            open(ordinary, settings, false);
            require(document.pages() == ordinary.pages() && document.image(0) == original,
                    "Disabling page notes did not restore ordinary pagination and pixels");
            // A parsed cache saved with either choice must reopen with the other
            // choice without reparsing, and match a fresh layout at every page.
            for (bool enabled : { false, true, false }) {
                settings["inpage_footnotes"] = enabled;
                EngineDocument cached(test::readerFonts()), uncached(test::readerFonts());
                open(cached, settings, true);
                require(cached.openedFromCache() == cacheWritten,
                        "Page-note setting changed the parsed-cache identity");
                open(uncached, settings, false);
                require(cached.pages() == uncached.pages(), "Cached note pagination is stale");
                for (int page = 0; page < cached.pages(); ++page)
                    require(cached.image(page) == uncached.image(page),
                            "Cached note pixels differ from a fresh parse");
                if (!cacheWritten || (columns == 1 && !dark && enabled)) {
                    // Simulate caches from before note markers and from the paragraph-only version.
                    auto *dom = ReaderFootnoteProbe::view(cached).getDocument();
                    dom->getProps()->setInt("kobalt.page-notes.version", cacheWritten ? 1 : 0);
                    const auto marker = dom->getAttrNameIndex("data-kobalt-page-note");
                    QVector<ldomNode *> pending{ dom->getRootNode() };
                    while (!pending.isEmpty()) {
                        auto *node = pending.takeLast();
                        if (!node->isElement())
                            continue;
                        if (node->hasAttribute(marker) && (!cacheWritten || node->isNodeName("ul")))
                            node->setAttributeValue(0, marker, U"");
                        for (int i = 0; i < node->getChildCount(); ++i)
                            pending.append(node->getChildNode(i));
                    }
                    dom->setCacheFileStale(true);
                }
                require(cached.saveDocumentCache(), "Cannot save page-note cache");
                cacheWritten = true;
            }
        }
    }
}

void footnoteGaps()
{
    using namespace kobalt;
    // The citation lands just past the middle. The note fits with it on a
    // fresh page, but moving both leaves almost half the first page empty.
    const auto files = test::epub(
            { { "c.xhtml",
                R"(<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><head><style>p{margin:0;text-indent:1em}p:first-child{text-indent:0}sup{font-size:0.7em}</style></head>
<body><p>The tide had gone out while we slept. From the attic window I could see the boats resting on their keels, their masts leaning at odd angles against the pale sky.</p>
<p>Down on the quay a man was folding a sail. He stopped to watch us cross the square, then went back to his work.</p>
<p>At noon the bell rang twice.<a epub:type="noteref" href="#n"><sup>1</sup></a></p>
<p>Clara put down her cup. “We have just enough time,” she said, and reached for the little bag she had left by the door.</p>
<p>We took the steps two at a time. At the foot of the stairs the air was cool and smelled of salt and wet rope.</p>
<p>By the time we reached the pier, the last of the passengers had gone aboard. The ferryman held out a hand for our tickets.</p>
<aside id="n" epub:type="footnote"><p>1. Two strokes announced the last ferry. A single stroke meant the crossing had been cancelled for the day. The bell hung above the ticket office until the winter the roof fell in. After that, the ferryman kept it on the boat. On misty days the sound carried all the way to the houses above the cliffs, where the families of the crew waited for news. In the years before the bridge was built, this was the only way to reach the mainland in winter. The timetable never changed.</p></aside></body></html>)" } },
            { "The crossing" });
    QTemporaryDir cache;
    require(cache.isValid(), "Cannot create footnote cache");
    QJsonObject settings{ { "inpage_footnotes", true },
                          { "font_pixels", 26 },
                          { "koblaze_first_spine_item", -1 } };
    bool written = false;
    for (bool keepWhole : { false, true, false }) {
        EngineDocument book(test::readerFonts());
        book.setDocumentCache(cache.path(), QByteArray(64, 'c'), "gaps", 1024 * 1024);
        QString error;
        require(book.openResources(test::memoryResources(files), test::resourceSizes(files),
                                   { 520, 730 }, settings, &error),
                qPrintable(error));
        require(book.openedFromCache() == written, "Footnote layout discarded the parsed book");
        const auto check = [&](bool split) {
            auto *pages = ReaderFootnoteProbe::view(book).getPageList();
            require(pages->length() >= 2 && pages->get(0)->footnotes.length() == int(split)
                            && pages->get(1)->footnotes.length() == 1,
                    "Footnote layout did not follow the Nitpick");
            if (split) {
                const auto &first = pages->get(0)->footnotes[0];
                require(first.start + first.height == pages->get(1)->footnotes[0].start,
                        "A split footnote lost or repeated text");
            }
        };
        check(!keepWhole);
        const auto original = book.image(0);
        const auto position = book.position();
        for (bool on : { !keepWhole, keepWhole }) {
            require(book.applyAppearance(appearance::Patch({ { "keep_footnotes_together", on } })),
                    "Cannot switch the footnote layout");
            check(!on);
            require(book.position() == position && (book.image(0) == original) == (on == keepWhole),
                    "Changing footnote layout lost the reading anchor or reused stale pixels");
        }
        require(book.saveDocumentCache(), "Cannot save footnote layout");
        written = true;
        settings["keep_footnotes_together"] = !keepWhole;
    }
}

void linkDecoration()
{
    for (const bool dark : { false, true }) {
        const auto render = [dark](const QByteArray &markup, const QByteArray &css) {
            return decoratedLink(markup, css, dark);
        };
        const QByteArray wrapped =
                "<a href='https://example.org'><se-span class='kobo-link'><span class='koboSpan'>Sample link</span></se-span></a>";
        const QByteArray border =
                "se-span.kobo-link{border-bottom:1px dotted currentColor!important}";
        const auto expected = render(wrapped, border + "a{ text-decoration:none }");
        const auto actual = render(wrapped, border);
        require(actual == expected,
                "Default underline duplicates the publisher's Kobo link border");
        const QByteArray ordinary = "<a href='https://example.org'>Sample link</a>";
        require(render(ordinary, {}) != render(ordinary, "a{text-decoration:none}"),
                "Ordinary links lost their default underline");
        require(render(wrapped, {})
                        != render(wrapped, "a{text-decoration:none}se-span.kobo-link{border:none}"),
                "Unstyled Kobo link wrapper lacks a visible decoration");
        const QByteArray custom =
                "se-span.kobo-link{border-bottom:3px dashed black!important;text-decoration:overline!important}";
        require(render(wrapped, custom) == render(wrapped, custom + "a{text-decoration:none}"),
                "Kobo compatibility styling changed publisher decoration");
        require(render(wrapped, border + "a{text-decoration:overline}") != expected,
                "Kobo compatibility styling overrode a publisher anchor decoration");
        const QByteArray mixed =
                "<a href='https://example.org'>Prefix <se-span class='kobo-link'>Sample link</se-span></a>";
        require(render(mixed, border) != render(mixed, border + "a{text-decoration:none}"),
                "Partially wrapped link lost the underline on its ordinary text");
    }
}

struct NoteCase
{
    const char *name;
    QByteArray reference, target;
    kobalt::LinkKind kind = kobalt::LinkKind::Footnote;
    QByteArray css = {}, toc = {}, before = {};
    QString included = {}, excluded = {};
};

kobalt::LinkDetails inspectNote(const NoteCase &test, bool dark, kobalt::LinkLookup lookup = {})
{
    static const QByteArray pixel = [] {
        QImage image(12, 12, QImage::Format_RGB32);
        image.fill(Qt::black);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        require(buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "PNG"),
                "Cannot encode reference image");
        return bytes;
    }();
    const QMap<QString, QByteArray> files{
        { "mimetype", "application/epub+zip" },
        { "pixel.png", pixel },
        { "META-INF/container.xml",
          "<container xmlns='urn:oasis:names:tc:opendocument:xmlns:container' version='1.0'><rootfiles><rootfile full-path='book.opf' media-type='application/oebps-package+xml'/></rootfiles></container>" },
        { "book.opf",
          "<package xmlns='http://www.idpf.org/2007/opf' version='3.0'><metadata><title>Note matching</title></metadata><manifest><item id='c' href='c.xhtml' media-type='application/xhtml+xml'/><item id='nav' href='nav.xhtml' media-type='application/xhtml+xml' properties='nav'/><item id='pixel' href='pixel.png' media-type='image/png'/></manifest><spine><itemref idref='c'/></spine></package>" },
        { "nav.xhtml",
          "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops'><body><nav epub:type='toc'><ol><li><a href='c.xhtml'>Chapter</a></li>"
                  + test.toc + "</ol></nav></body></html>" },
        { "c.xhtml",
          "<html xmlns='http://www.w3.org/1999/xhtml' xmlns:epub='http://www.idpf.org/2007/ops' xmlns:ops='http://www.idpf.org/2007/ops'><head><style>p{margin:0;text-indent:0}"
                  + test.css + "</style></head><body>" + test.before + test.reference + test.target
                  + "</body></html>" }
    };
    const auto sizes = kobalt::test::resourceSizes(files);
    auto resources = kobalt::test::memoryResources(files);
    kobalt::EngineDocument model(kobalt::test::readerFonts());
    QString error;
    require(model.openResources(
                    resources, sizes, QSize(1072, 1300),
                    kobalt::qt::object({ { "font_pixels", 24 }, { "dark_mode", dark } }), &error),
            qPrintable(QString(test.name) + ": " + error));
    const auto origin = model.position();
    const auto links = model.pageLinks();
    require(links.size() == 1, qPrintable(QString(test.name) + ": expected one reference"));
    const auto details = model.linkDetails(links.first().source, true, {}, lookup);
    require(links.first().kind == kobalt::LinkKind::Unresolved
                    || links.first().kind == details.kind,
            "Frame link classification differs from popup routing");
    require(!links.first().tappable("off") && !links.first().tappable("invalid"),
            "Disabled links became tappable");
    require(links.first().tappable("all"), "All-links mode omitted a visible link");
    require(links.first().tappable("footnotes")
                    == (links.first().kind == kobalt::LinkKind::Unresolved
                        || test.kind == kobalt::LinkKind::Footnote),
            "Footnote-only mode disagrees with the existing semantic detection");
    require(model.position() == origin, "Note matching changed the reading position");
    require(details.kind == test.kind,
            qPrintable(QString("%1: expected kind %2, got %3")
                               .arg(test.name)
                               .arg(int(test.kind))
                               .arg(int(details.kind))));
    if (test.kind == kobalt::LinkKind::Footnote) {
        require(details.error.isEmpty() && !details.html.isEmpty(),
                qPrintable(QString(test.name) + ": no preview"));
    }
    if (!test.included.isEmpty()) {
        require(details.html.contains(test.included),
                qPrintable(QString(test.name) + ": missing note continuation"));
    }
    if (!test.excluded.isEmpty()) {
        require(!details.html.contains(test.excluded),
                qPrintable(QString(test.name) + ": preview crossed its boundary"));
    }
    return details;
}

void linksOutsideCurrentLayout()
{
    using namespace kobalt;
    auto files = test::linkBook();
    files["OEBPS/first.xhtml"] =
            "<html xmlns='http://www.w3.org/1999/xhtml'><body><p>"
            "<a href='#caf%C3%A9'>Later</a> <a href='second.xhtml#caf%C3%A9'>1</a> "
            "<a href='#hidden'>Hidden</a> <a role='doc-noteref' href='second.xhtml#missing'>Missing</a> "
            "<a href='#absent'>Local</a> <a href='absent.xhtml#missing'>Absent</a></p>"
            + QByteArray("<p>A paragraph of the chapter for the reader to turn through.</p>")
                      .repeated(100)
            + "<p id='café'>The last passage.</p><div style='display:none'><p id='hidden'>Hidden passage.</p></div></body></html>";
    files["OEBPS/second.xhtml"].replace("id='destination'", "id='café'");
    // The spine lists a file that the archive does not contain.
    files["OEBPS/book.opf"].replace("Notes/foot%20notes.xhtml", "absent.xhtml");
    // A numeric link to a contents entry is a passage, including across a chapter window.
    files["OEBPS/nav.xhtml"].replace("second.xhtml'", "second.xhtml#caf%C3%A9'");
    QTemporaryDir directory;
    require(directory.isValid() && test::writeBook(directory.path(), "links.epub", files),
            "Cannot create the chapter link fixture");
    QFile file(directory.filePath("links.epub"));
    require(file.open(QIODevice::ReadOnly), "Cannot read the chapter link fixture");
    const auto bytes = file.readAll();
    QMap<QString, QString> destinations;
    QMap<QString, QImage> pages;
    for (int slicePages : { -1, 1, 0 }) {
        EngineDocument model(test::readerFonts());
        QString error;
        require(model.open(bytes, { 600, 800 },
                           { { "font_pixels", 28 }, { "koblaze_first_spine_item", -1 } }, &error),
                qPrintable(error));
        if (slicePages >= 0) {
            model.setChapterSlices(slicePages);
            require(model.showSpineItems(0, 0) && model.go(0), "Cannot open the chapter window");
        }
        const auto origin = model.position();
        auto *doc = ReaderFootnoteProbe::view(model).getDocument();
        require(!model.goTo("#_doc_fragment_0_ absent_printed_page"),
                "A missing printed page unexpectedly resolved");
        require(doc->findAttrValueIndex(U"_doc_fragment_0_ absent_printed_page") == lUInt32(-1),
                "A missing printed-page jump added an attribute value to the document");
        // The Later link points to a different paragraph in the same chapter.
        // On a whole-book turn its hit region must not format that paragraph.
        auto *later = doc->getNodeById(doc->findAttrValueIndex(U"_doc_fragment_0_ café"));
        if (slicePages < 0) {
            require(later && later->getRendMethod() == erm_final, "Missing linked paragraph");
            doc->getRendBlockCache().remove(later);
        }
        QString nextSource, sectionStart;
        const auto links = model.pageLinks();
        if (slicePages < 0) {
            LFormattedTextRef block;
            require(!doc->getRendBlockCache().get(later, block),
                    "Finding visible links formatted the offscreen destination");
        }
        require(links.size() == 6, "The link fixture lost a reference");
        for (const auto &link : links) {
            const auto details = model.linkDetails(link.source);
            require(model.position() == origin, "Inspecting a link moved the page");
            if (details.label == "1") {
                nextSource = link.source;
                require(details.kind == LinkKind::Passage,
                        "Contents destination was inferred as a footnote");
                require(details.chapter == "Passages", "Remote passage lost its chapter title");
            }
            if (details.label == "Missing") {
                require(link.tappable("footnotes") && !details.error.isEmpty(),
                        "A marked reference must report a missing target when selected");
                require(ReaderFootnoteProbe::view(model).getDocument()->findAttrValueIndex(
                                U"_doc_fragment_1_ missing")
                                == lUInt32(-1),
                        "Inspecting a missing passage added its ID to the document");
                sectionStart = details.sectionStart;
            } else {
                require(details.sectionStart.isEmpty(), "Unexpected section fallback");
            }
            if (details.label == "Hidden" || details.label == "Missing" || details.label == "Local"
                || details.label == "Absent") {
                require(details.kind == LinkKind::Unavailable && details.target.isEmpty(),
                        "A missing or hidden passage became navigable");
            } else {
                require((link.kind == LinkKind::Unresolved || link.kind == LinkKind::Passage)
                                && details.kind == LinkKind::Passage && model.goTo(details.target),
                        qPrintable("Cannot follow the link to " + details.label));
                if (slicePages < 0) {
                    destinations[details.label] = details.target;
                    pages[details.label] = model.image(model.page());
                } else {
                    require(destinations.value(details.label) == details.target
                                    && model.image(model.page()) == pages.value(details.label),
                            "A chapter link landed on a different page than Accurate");
                }
                require(model.goTo(origin), "Cannot return to the passage containing the link");
            }
        }
        model.setChapters({ { "Custom chapter", destinations["1"], -1, 0 } }, {});
        require(model.linkDetails(nextSource).chapter == "Custom chapter",
                "Remote passage lost the host's chapter title");
        require(!sectionStart.isEmpty() && model.goTo(sectionStart)
                        && model.image(model.page()) == pages.value("1"),
                "Missing anchor did not offer the start of the destination section");
        require(model.goTo(origin), "Cannot return from the section start");
    }
}

void nearbyNoteTargets()
{
    using namespace kobalt;
    const QByteArray longId(160, 'z');
    QByteArray notes = "<p id='first'>First</p><p id='duplicate'>Passage</p><p>"
            + QByteArray(17000, 'x')
            + "</p><aside role='doc-endnote'><p id='trigger'>Note</p>"
              "<a name='sibling'>Next</a><p id='duplicate'>Later duplicate</p><p id='"
            + longId + "'>Long</p></aside>";
    for (int i = 0; i < 700; ++i)
        notes += "<p id='row" + QByteArray::number(i) + "'>Row</p>";
    notes += "<p id='last'>Last</p>";
    const auto grouped = "<p id='early'>Early</p><p id='duplicate'>Passage</p><p>"
            + QByteArray(17000, 'x')
            + "</p><aside role='doc-endnote'><a name='middle'>Middle</a>"
              "<p id='duplicate'>Later note</p></aside><p>"
            + QByteArray(17000, 'y') + "</p><p id='late'>Late</p>";
    const auto files = test::publisherPackage(
            "en", "Shared endnotes",
            { { "text.xhtml",
                test::publisherHtml(
                        "<p><a href='notes.xhtml#first'>First</a></p>"
                        "<p style='page-break-before:always'><a href='notes.xhtml#trigger'>"
                        "Trigger</a></p><p style='page-break-before:always'>"
                        "<a href='notes.xhtml#last'>Last</a> <a href='broken.xhtml#missing'>Broken</a></p>"
                        "<p style='page-break-before:always'><a href='group.xhtml#early'>Early</a> "
                        "<a href='group.xhtml#middle'>Middle</a> <a href='group.xhtml#late'>Late</a> "
                        "<a href='group.xhtml#duplicate'>Duplicate</a> "
                        "<a href='group.xhtml#absent'>Absent</a> <a href='group.xhtml#middle'>Middle again</a></p>"
                        "<p style='page-break-before:always'><a href='broken.xhtml#partial'>Before error</a> "
                        "<a href='broken.xhtml#other'>After error</a></p>") },
              { "notes.xhtml", test::publisherHtml(notes) },
              { "broken.xhtml", test::publisherHtml("<p id='partial'>Before error</wrong>") },
              { "group.xhtml", test::publisherHtml(grouped) } },
            "<itemref idref='text.xhtml'/><itemref idref='notes.xhtml'/><itemref idref='broken.xhtml'/><itemref idref='group.xhtml'/>");
    QTemporaryDir directory;
    require(directory.isValid() && test::writeBook(directory.path(), "book.epub", files),
            "Cannot write shared note fixture");
    QFile file(directory.filePath("book.epub"));
    require(file.open(QIODevice::ReadOnly), "Cannot read shared note fixture");
    EngineDocument model(test::readerFonts());
    QString error;
    require(model.open(file.readAll(), { 900, 900 },
                       { { "koblaze_first_spine_item", 0 }, { "koblaze_last_spine_item", 0 } },
                       &error),
            qPrintable(error));
    using Target = ReaderSource::LinkTarget;
    const auto &known = ReaderFootnoteProbe::linkTargets(model);
    const auto target = [&](const QString &id) {
        return known.value("_doc_fragment_1_ " + id, Target::Unknown);
    };
    for (int page = 0; page <= 4; ++page) {
        model.go(page);
        for (const auto &link : model.pageLinks())
            require(link.kind == LinkKind::Unresolved && !link.rectangles.isEmpty(),
                    "Page capture resolved an unmarked remote link or dropped its hit region");
    }
    require(known.isEmpty(), "Page capture read the remote targets");
    require(model.go(1), "Could not reach the shared notes");
    const auto source = model.pageLinks().first().source;
    int checks = 0;
    model.setLayoutInterrupt([&] { return ++checks == 2; });
    model.linkDetails(source, false);
    model.setLayoutInterrupt({});
    require(checks >= 2 && known.isEmpty(), "An interrupted lookup cached an incomplete result");
    require(model.linkDetails(source, false).kind == LinkKind::Footnote
                    && target("duplicate") == Target::Passage
                    && target("sibling") == Target::Footnote
                    && target(QString::fromLatin1(longId)) == Target::Unknown,
            "An explicit lookup lost nearby ID semantics");
    require(model.linkDetails(source).kind == LinkKind::Footnote,
            "The selected remote note lost its preview");
    require(model.go(3), "Could not reach the links to a shared chapter");
    const auto links = model.pageLinks();
    const QVector<LinkKind> kinds{ LinkKind::Passage, LinkKind::Footnote,    LinkKind::Passage,
                                   LinkKind::Passage, LinkKind::Unavailable, LinkKind::Footnote };
    require(links.size() == kinds.size(), "Missing deferred links");
    auto &container = ReaderFootnoteProbe::container(model);
    const auto available = container;
    container = LVContainerRef();
    model.linkDetails(links[1].source, false);
    container = available;
    require(!known.contains("_doc_fragment_3_ middle"), "An unavailable chapter cached a guess");
    for (int i = 0; i < links.size(); ++i)
        require(model.linkDetails(links[i].source, false).kind == kinds[i],
                "Deferred links lost order, duplicate IDs, or target semantics");
    auto &full = ReaderFootnoteProbe::linkTargets(model);
    full.clear();
    for (int i = 0; i < ReaderSource::maxLinkTargets - 1; ++i)
        full.insert(QString::number(i), Target::Passage);
    for (int i = 0; i < links.size(); ++i)
        require(model.linkDetails(links[i].source, false).kind == kinds[i]
                        && full.size() <= ReaderSource::maxLinkTargets,
                "A target-cache rollover changed the selected link");
    require(model.go(4), "Could not reach the broken chapter links");
    const auto broken = model.pageLinks();
    require(broken.size() == 2
                    && model.linkDetails(broken.first().source, false).kind == LinkKind::Passage,
            "Malformed source lost an earlier ID");
    model.linkDetails(broken.last().source, false);
    require(!known.contains("_doc_fragment_2_ other"), "Malformed source cached an unresolved ID");
}

// A tap on an ordinary word can still lead to a note marked only by CSS.
void styledNoteLookup()
{
    using namespace kobalt;

    struct Case
    {
        QByteArray head, target, css;
        bool note;
    };

    const QByteArray sheet = "<link rel='stylesheet' type='text/css' href='notes.css'/>";
    const QByteArray body = "<div id='note'><p>Text.</p></div>";
    const Case cases[] = {
        { {}, "<div id='note' style='-cr-hint: footnote'><p>Direct.</p></div>", {}, true },
        { {}, "<div style='-cr-hint:footnote'><p id='note'>Nested.</p></div>", {}, true },
        { "<style>#note { -cr-hint:footnote; }</style>", body, {}, true },
        { sheet, body, "#note { -cr-hint:footnote; }", true },
        { sheet, body, "#note { color:black; }", false },
        { {}, "<p id='note' style='-cr-hint:footnote-ignore'>Passage.</p>", {}, false },
    };
    for (const auto &row : cases) {
        auto notes = test::publisherHtml("<p>Notes</p>" + row.target);
        notes.replace("</head>", row.head + "</head>");
        const auto files = test::publisherPackage(
                "en", "Styled targets",
                { { "text.xhtml",
                    test::publisherHtml(
                            "<p>Read <a href='notes.xhtml#note'>the commentary</a> here.</p>") },
                  { "notes.xhtml", notes },
                  { "notes.css", row.css } },
                "<itemref idref='text.xhtml'/><itemref idref='notes.xhtml'/>");
        EngineDocument model(test::readerFonts());
        QString error;
        require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                    { 900, 900 }, { { "koblaze_first_spine_item", -1 } }, &error),
                qPrintable(error));
        model.setChapterSlices(25);
        require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
        const auto links = model.pageLinks();
        require(links.size() == 1 && links.first().kind == LinkKind::Unresolved
                        && !ReaderSourceIndexProbe::lookupIncludes(model, 1),
                "Listing styled links resolved the destination");
        const auto source = links.first().source;
        const auto tap = model.linkDetails(source, true, {}, { true });
        if (!row.note && row.head == sheet)
            require(!ReaderSourceIndexProbe::lookupIncludes(model, 1),
                    "Ordinary publisher CSS forced a chapter layout");
        const auto full = model.linkDetails(source);
        require(full.kind == (row.note ? LinkKind::Footnote : LinkKind::Passage)
                        && tap.kind == full.kind && tap.html == full.html,
                ("CSS lookup mismatch: " + row.head + row.target + row.css).constData());
    }
}

// A tap on an unmarked link asks only whether it opens a note. A word that
// links into a chapter that is not loaded is answered from the link and from
// the markup of its target. Only a link that looks like a note reference
// needs its target laid out.
void noteOnlyLookup()
{
    using namespace kobalt;
    const auto files = test::publisherPackage(
            "en", "Tapped links",
            { { "text.xhtml",
                test::publisherHtml(
                        "<p>The story goes on in <a href='notes.xhtml#plain'>the second part</a>"
                        " of this book.</p>"
                        "<p>A remark has <a href='notes.xhtml#marked'>its own note</a> at the "
                        "end.</p>"
                        "<p>Read <a href='notes.xhtml#class'>more information</a>, "
                        "<a href='notes.xhtml#role'>the source</a> and "
                        "<a href='notes.xhtml#type'>the commentary</a>.</p>"
                        "<p>A claim that needs a source.<sup><a href='notes.xhtml#numbered'>1</a>"
                        "</sup> More text follows it.</p>"
                        "<p>Another claim.<a id='ref'></a><a href='notes.xhtml#star'>*</a></p>") },
              { "notes.xhtml",
                test::publisherHtml(
                        "<h1>Second part</h1><p id='plain'>The second part begins here.</p>"
                        "<aside epub:type='footnote' id='marked'><p>A marked note.</p></aside>"
                        "<aside class='extra Footnote' id='class'><p>A class note.</p></aside>"
                        "<aside role='DOC-FOOTNOTE' id='role'><p>A role note.</p></aside>"
                        "<aside epub:type='EndNote' id='type'><p>A type note.</p></aside>"
                        "<p id='numbered'>1. The source of the claim.</p>"
                        "<p id='star'><span><a href='text.xhtml#ref'><sup>*</sup></a> "
                        "A second source.</span></p>") } },
            "<itemref idref='text.xhtml'/><itemref idref='notes.xhtml'/>");
    QTemporaryDir directory;
    require(directory.isValid() && test::writeBook(directory.path(), "taps.epub", files),
            "Cannot write the tapped link fixture");
    QFile file(directory.filePath("taps.epub"));
    require(file.open(QIODevice::ReadOnly), "Cannot read the tapped link fixture");
    EngineDocument model(test::readerFonts());
    QString error;
    require(model.open(file.readAll(), { 900, 900 }, { { "koblaze_first_spine_item", -1 } },
                       &error),
            qPrintable(error));
    model.setChapterSlices(25);
    require(model.showSpineItems(0, 0, &error) && model.go(0), qPrintable(error));
    const auto links = model.pageLinks();
    require(links.size() == 7, "Missing links into the next chapter");
    for (const auto &link : links)
        require(link.kind == LinkKind::Unresolved, "The fixture needs unmarked links");
    const auto loaded = [&] { return ReaderSourceIndexProbe::lookupIncludes(model, 1); };

    const auto word = model.linkDetails(links[0].source, true, {}, { true });
    require(word.kind == LinkKind::Passage && !loaded(),
            "A tap on a word link loaded its target chapter to rule out a note");
    const auto preview = model.linkDetails(links[0].source, true, {}, { true, true });
    require(preview.kind == LinkKind::Footnote && loaded()
                    && preview.html.contains("The second part begins here."),
            "The extra footnote setting skipped an unloaded passage");
    ReaderSourceIndexProbe::discardLookup(model);
    QVector<LinkDetails> tapped{ word };
    for (int i = 1; i < links.size(); ++i) {
        const auto note = model.linkDetails(links[i].source, true, {}, { true });
        require(note.kind == LinkKind::Footnote && !note.html.isEmpty() && loaded(),
                qPrintable("A tap did not open the remote note for " + note.label));
        tapped.append(note);
        ReaderSourceIndexProbe::discardLookup(model);
    }
    require(tapped.last().html.contains("A second source."),
            "The symbol preview lost the note after its backlink");
    // The answer is the one of the full lookup.
    for (int i = 0; i < links.size(); ++i) {
        const auto full = model.linkDetails(links[i].source);
        require(tapped[i].kind == full.kind && tapped[i].html == full.html,
                "The note-only lookup disagrees with the full lookup");
    }
}

void remoteNoteSemantics()
{
    using namespace kobalt;
    const auto files = test::publisherPackage(
            "en", "Remote notes",
            { { "text.xhtml",
                test::publisherHtml(
                        "<p><a href='notes.xhtml#note'>remote</a> "
                        "<a role='doc-link' href='notes.xhtml#note'>passage override</a> "
                        "<a href='notes.xhtml#plain'>plain passage</a> "
                        "An endnote<sup><a href='notes.xhtml#endnote' id='endnote'>1</a></sup>.</p>"
                        "<p id='second'>Another passage.</p>") },
              { "middle.xhtml",
                test::publisherHtml(QByteArray("<p>Intervening chapter.</p>").repeated(1500)) },
              { "notes.xhtml",
                test::publisherHtml(
                        "<aside role='doc-footnote'><div><p id='note'>Publisher note.</p></div></aside>"
                        "<p>Example, 5, <a id='plain' href='text.xhtml#second'>12</a>, 20.</p>"
                        "<p class='endnote'><a href='text.xhtml#endnote' id='endnote'>1</a> "
                        "Publisher endnote.</p><p>More about the source.</p>"
                        "<p class='endnote'>Last paragraph. "
                        "<a role='doc-backlink' href='text.xhtml#endnote'>Return</a></p>"
                        "<p class='endnote'><a role='doc-backlink' href='text.xhtml#second'>2</a> "
                        "Next endnote.</p>") } },
            "<itemref idref='text.xhtml'/><itemref idref='middle.xhtml'/><itemref idref='notes.xhtml'/>");
    QTemporaryDir directory;
    require(directory.isValid() && test::writeBook(directory.path(), "notes.epub", files),
            "Cannot write the remote note fixture");
    QFile file(directory.filePath("notes.epub"));
    require(file.open(QIODevice::ReadOnly), "Cannot read the remote note fixture");
    const auto bytes = file.readAll();
    for (bool chapter : { false, true }) {
        EngineDocument model(test::readerFonts());
        QString error;
        require(model.open(bytes, { 900, 900 }, { { "koblaze_first_spine_item", -1 } }, &error),
                qPrintable(error));
        const ColumnView *prepared = nullptr;
        if (chapter) {
            model.setChapterSlices(2);
            require(model.showSpineItems(0, 0), "Cannot isolate the link chapter");
            model.prepareAhead();
            prepared = ReaderFootnoteProbe::prepared(model);
            require(prepared, "Fixture must prepare the intervening chapter");
        }
        if (chapter) {
            int polls = 0;
            const auto cancelled = model.linkDetails(model.pageLinks().first().source, true,
                                                     [&] { return ++polls < 4; });
            require(polls >= 4 && cancelled.target.isEmpty() && cancelled.html.isEmpty(),
                    "Opening a remote preview continued after dismissal");
        }
        // The second lookup exercises cached target semantics.
        for (int lookup = 0; lookup < 2; ++lookup) {
            const auto links = model.pageLinks();
            require(links.size() == 4, "Remote-note fixture lost a link");
            for (const auto &link : links) {
                const auto details = model.linkDetails(link.source);
                const bool endnote = details.label == "1";
                const bool note = details.label == "remote" || endnote;
                require(link.tappable("footnotes") == (note || link.kind == LinkKind::Unresolved),
                        qPrintable("Unexpected Footnotes only tap eligibility for "
                                   + details.label));
                require((details.kind == LinkKind::Footnote) == note,
                        "Link classification disagrees with its preview");
                const auto extra = model.linkDetails(link.source, true, {}, { false, true });
                if (details.label == "plain passage") {
                    require(extra.kind == LinkKind::Footnote && extra.target == details.target
                                    && extra.html.contains("Example, 5, 12, 20.")
                                    && !extra.html.contains("Publisher endnote."),
                            "An index preview must show just the entry containing the target");
                } else {
                    require(extra.kind == details.kind && extra.html == details.html,
                            "More footnotes changed an explicit link or note");
                }
                if (endnote) {
                    require(details.html.contains("Publisher endnote."),
                            "The endnote preview lost the text after its backlink");
                    require(details.html.contains("More about the source.")
                                    && details.html.contains("Last paragraph."),
                            "The endnote preview omitted a continuation paragraph");
                    require(!details.html.contains("Next endnote."),
                            "The endnote preview included the next backlink and note");
                }
            }
        }
        if (chapter)
            require(ReaderFootnoteProbe::prepared(model) == prepared && model.turnInWindow(1)
                            && &ReaderFootnoteProbe::view(model) == prepared,
                    "Preview displaced the chapter prepared for the next page turn");
    }
}

// A visible reference must stay tappable when its link ends in generated content.
void generatedFootnoteReference()
{
    using namespace kobalt;
    const auto files = test::publisherPackage(
            "en", "Generated footnote reference",
            { { "text.xhtml",
                "<html xmlns='http://www.w3.org/1999/xhtml'><head><style>"
                ".reference::before { content: '['; } .reference::after { content: ']'; }"
                "</style></head><body><p>A footnote reference"
                "<a class='reference' role='doc-noteref' href='notes.xhtml#note'>1</a>."
                "</p></body></html>" },
              { "notes.xhtml",
                test::publisherHtml(
                        "<aside role='doc-footnote' id='note'><p>A note with generated brackets on its reference.</p></aside>") } },
            "<itemref idref='text.xhtml'/><itemref idref='notes.xhtml'/>");
    const auto resources = test::memoryResources(files);
    const auto sizes = test::resourceSizes(files);
    const QSize viewport(800, 900);
    for (const bool chapter : { false, true }) {
        EngineDocument model(test::readerFonts());
        QString error;
        require(model.openResources(resources, sizes, viewport, { { "font_pixels", 32 } }, &error),
                qPrintable(error));
        if (chapter)
            require(model.showSpineItems(0, 0), "Cannot isolate the generated reference chapter");

        const auto links = model.pageLinks();
        require(links.size() == 1, "A generated closing bracket removed the footnote hit target");
        require(links.first().rectangles.size() == 1, "The footnote must have one hit rectangle");
        const auto bounds = links.first().rectangles.first();
        require(!bounds.isEmpty() && QRect(QPoint(), viewport).contains(bounds),
                "The footnote hit rectangle is outside the page");
        const auto hit = linkAtPoint(links, bounds.center(), "footnotes", 0);
        require(hit.index == 0, "The generated reference must respond in Footnotes only mode");
        const auto details = model.linkDetails(links[hit.index].source);
        require(details.kind == LinkKind::Footnote && details.html.contains("A note with"),
                "The generated reference must open the note preview");
    }
}

void noteMatching()
{
    using kobalt::LinkKind;
    const auto reference = [](const QByteArray &label, const QByteArray &attributes = {}) {
        return "<p>A passage with a reference <a " + attributes + " href='#note'>" + label
                + "</a>.</p>";
    };
    const QByteArray note = "<p id='note'>The note text.</p>";
    const QVector<NoteCase> cases{
        { "escaped UTF-8 fragment", "<p>Read <a href='#caf%C3%A9'>this passage</a>.</p>",
          "<p id='café'>The passage.</p>", LinkKind::Passage },
        { "escaped percent in fragment", "<p>Read <a href='#section%2520one'>this passage</a>.</p>",
          "<p id='section%20one'>The passage.</p>", LinkKind::Passage },
        { "numeric reference", reference("[1]"), note },
        { "three-digit reference", reference("999"), note },
        { "letter reference", reference("a"), note },
        { "letters and digits", reference("Ab12"), note },
        { "roman reference", reference("MCMXIV"), note },
        { "unicode numeric reference", reference("&#x661;"), note },
        { "four-digit reference", reference("2026"), note, LinkKind::Passage },
        { "long word", reference("notes"), note, LinkKind::Passage },
        { "punctuation only", reference("*"), note, LinkKind::Passage },
        { "plain star", reference("*"), "<p id='note'>* A note without a backlink.</p>" },
        { "plain dagger", reference("†"), "<p id='note'><span>†</span> A source.</p>" },
        { "plain double dagger", reference("‡"), "<p id='note'>‡&#160;A source.</p>" },
        { "different symbol", reference("*"), "<p id='note'>† A source.</p>", LinkKind::Passage },
        { "asterisk divider", reference("*"), "<p id='note'>***</p>", LinkKind::Passage },
        { "spaced divider", reference("*"), "<p id='note'>* * *</p>", LinkKind::Passage },
        { "empty symbol note", reference("†"), "<p id='note'>† </p>", LinkKind::Passage },
        { "symbol passage override", reference("*", "role='doc-link'"),
          "<p id='note'>* A passage.</p>", LinkKind::Passage },
        { "superscript star", reference("<sup>*</sup>"), note },
        { "superscript parent", "<p>A passage <sup><a href='#note'>annotation</a></sup>.</p>",
          note },
        { "subscript grandparent",
          "<p>A passage <sub><span><a href='#note'>annotation</a></span></sub>.</p>", note },
        { "superscript child", reference("<sup>annotation</sup>"), note },
        { "superscript image",
          reference("<sup><img src='pixel.png' width='12' height='12'/></sup>"), note },
        { "ordinary image", reference("<img src='pixel.png' width='12' height='12'/>"), note,
          LinkKind::Passage },
        { "vertical alignment", reference("annotation", "style='vertical-align:super'"), note },
        { "mixed vertical alignment", reference("<sup>annotation</sup> text"), note,
          LinkKind::Passage },
        { "paragraph image link",
          "<p>Before</p><p><a href='#note'><sup><img src='pixel.png' width='12' height='12'/>"
          "</sup></a></p><p>After</p>",
          note, LinkKind::Passage },
        { "paragraph link", "<p><a href='#note'>1</a></p>", note, LinkKind::Passage },
        { "heading target", reference("1"), "<h2 id='note'>Chapter two</h2>", LinkKind::Passage },
        { "target inside heading", reference("1"), "<h2><span id='note'>Chapter two</span></h2>",
          LinkKind::Passage },
        { "target contains heading", reference("1"),
          "<div id='note'><h2>Chapter two</h2><p>Text.</p></div>", LinkKind::Passage },
        { "toc target",
          reference("1"),
          note,
          LinkKind::Passage,
          {},
          "<li><a href='c.xhtml#note'>A nested chapter</a></li>" },
        { "nested toc target",
          reference("1"),
          note,
          LinkKind::Passage,
          {},
          "<li><a href='c.xhtml'>Part</a><ol><li><a href='c.xhtml#note'>Chapter</a></li></ol></li>" },
        { "file link", "<p>A passage <a href='c.xhtml'>1</a>.</p>", note, LinkKind::Passage },
        { "backlink", reference("1"), {}, LinkKind::Passage, {}, {}, note },
        { "explicit backward note",
          reference("annotation", "epub:type='noteref'"),
          {},
          LinkKind::Footnote,
          {},
          {},
          note },
        { "generic note", reference("annotation"),
          "<aside id='note' epub:type='note'><p>The note text.</p></aside>" },
        { "rear note", reference("annotation"),
          "<aside id='note' epub:type='rearnote'><p>The note text.</p></aside>" },
        { "endnote", reference("annotation"),
          "<aside id='note' epub:type='endnote'><p>The note text.</p></aside>" },
        { "generic note role", reference("annotation"),
          "<aside id='note' role='doc-note'><p>The note text.</p></aside>" },
        { "rear note role", reference("annotation"),
          "<aside id='note' role='doc-rearnote'><p>The note text.</p></aside>" },
        { "endnote role", reference("annotation"),
          "<aside id='note' role='doc-endnote'><p>The note text.</p></aside>" },
        { "alternate namespace", reference("annotation"),
          "<aside id='note' ops:type='sidebar ENDNOTE'><p>The note text.</p></aside>" },
        { "ancestor container",
          reference("annotation"),
          "<aside epub:type='endnote'><p id='note'>The note text.</p><p>Continuation.</p></aside>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "Continuation." },
        { "styled paragraphs inside an endnote",
          reference("1"),
          "<aside epub:type='endnote'><p class='endnote' id='note'>First.</p>"
          "<p class='endnote' id='detail'>Continuation.</p></aside><p>Outside.</p>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "Continuation.",
          "Outside." },
        { "paragraph note in a list",
          reference("1"),
          "<ol><li><p class='footnote' id='note'>First.</p><p>Continuation.</p></li>"
          "<li><p>Another note.</p></li></ol>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "Continuation.",
          "Another note." },
        { "hidden endnote paragraphs",
          reference("1"),
          "<div style='display:none'><p class='endnote' id='note'>First.</p>"
          "<p class='endnote'>Continuation.</p><p class='endnote' id='next'>Another note.</p></div>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "Continuation.",
          "Another note." },
        { "explicit paragraph boundary",
          reference("1"),
          "<p class='footnote' role='doc-footnote' id='note'>Only note.</p><p>Outside.</p>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "Only note.",
          "Outside." },
        { "explicit passage", reference("1", "epub:type='link'"),
          "<aside id='note' epub:type='footnote'><p>Text.</p></aside>", LinkKind::Passage },
        { "explicit passage role", reference("1", "role='doc-link'"), note, LinkKind::Passage },
        { "source css hint", reference("annotation", "style='-cr-hint:noteref'"), note },
        { "source css exclusion",
          reference("1", "epub:type='noteref' style='-cr-hint:noteref-ignore'"), note,
          LinkKind::Passage },
        { "target css hint", reference("annotation"),
          "<div id='note' style='-cr-hint:footnote'><p>Text.</p></div>" },
        { "target css exclusion", reference("1"),
          "<p id='note' epub:type='footnote' style='-cr-hint:footnote-ignore'>Text.</p>",
          LinkKind::Passage },
        { "source hint precedence", reference("annotation", "style='-cr-hint:noteref'"),
          "<p id='note' style='-cr-hint:footnote-ignore'>Text.</p>" },
        { "long inferred note", reference("1"), "<p id='note'>" + QByteArray(10001, 'x') + "</p>",
          LinkKind::Passage },
        { "inferred text limit", reference("1"),
          "<p id='note'>" + QByteArray(10000, 'x') + "</p>" },
        { "whitespace target", reference("1"),
          "<p id='note'>&#160;</p><p id='next'>Another note.</p>", LinkKind::Passage },
        { "inferred node limit", reference("1"),
          "<p id='note'>" + QByteArray("<span>x</span>").repeated(4096) + "</p>",
          LinkKind::Passage },
        { "long explicit note", reference("annotation", "epub:type='noteref'"),
          "<p id='note'>" + QByteArray(10001, 'x') + "</p>" },
        { "inferred continuation",
          reference("1"),
          note + "<div><p>Continuation.</p></div><p id='next'>Another note.</p>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "Continuation.",
          "Another note." },
        { "Kobo sentence markers",
          reference("1"),
          note
                  + "<p><span class='koboSpan' id='kobo.2.1'>Continuation.</span></p>"
                    "<p><span class='koboSpan' id='kobo.3.1'><a id='next'></a>Another note.</span></p>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "Continuation.",
          "Another note." },
        { "wrapped note boundary",
          reference("1"),
          note + "<div><p>Continuation.</p><p id='next'>Another note.</p></div>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "Continuation.",
          "Another note." },
        { "legacy name boundary",
          reference("1"),
          note + "<p>Continuation.</p><p><a name='next'></a>Another note.</p>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "Continuation.",
          "Another note." },
        { "page break before",
          reference("1"),
          note + "<p style='page-break-before:always'>Another note.</p>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "The note text.",
          "Another note." },
        { "page break after",
          reference("1"),
          "<p id='note' style='page-break-after:always'>The note text.</p><p>Another note.</p>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "The note text.",
          "Another note." },
        { "wrapper page break after",
          reference("1"),
          note + "<div style='page-break-after:always'><p>Continuation.</p></div><p>Another note.</p>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "Continuation.",
          "Another note." },
        { "empty anchor before note",
          reference("1"),
          "<a id='note'></a><p>The note text.</p><p id='next'>Another note.</p>",
          LinkKind::Footnote,
          {},
          {},
          {},
          "The note text.",
          "Another note." },
    };
    for (const bool dark : { false, true }) {
        for (const auto &test : cases) {
            inspectNote(test, dark);
        }
    }
    // Glossary entries can precede their references. Keep navigation exclusions.
    const QVector<NoteCase> extraCases{
        { "earlier definition",
          reference("term"),
          {},
          LinkKind::Footnote,
          {},
          {},
          note,
          "The note text.",
          "A passage with a reference" },
        { "earlier definition in a shared container",
          reference("term"),
          "</div><p>A passage after the reference.</p></div>",
          LinkKind::Footnote,
          {},
          {},
          "<div id='note'><p>The note text.</p><div>",
          "The note text.",
          "A passage" },
        { "explicit backlink",
          reference("return", "role='doc-backlink'"),
          {},
          LinkKind::Passage,
          {},
          {},
          note },
        { "chapter title", reference("chapter"), "<h2 id='note'>Title</h2>", LinkKind::Passage },
        { "contents entry",
          reference("chapter"),
          note,
          LinkKind::Passage,
          {},
          "<li><a href='c.xhtml#note'>Chapter</a></li>" },
        { "standalone link", "<p><a href='#note'>Index</a></p>", note, LinkKind::Passage },
        { "long passage", reference("section"), "<p id='note'>" + QByteArray(10001, 'a') + "</p>",
          LinkKind::Passage },
    };
    for (const auto &test : extraCases)
        inspectNote(test, false, { false, true });
}
} // namespace

// Checks link classification and note detection: explicit and inferred notes, passage overrides and missing targets.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    require(argc == 2, "Pass the synthetic links EPUB");
    generatedFootnoteReference();
    QFile file(QString::fromLocal8Bit(argv[1]));
    require(file.open(QIODevice::ReadOnly), "Cannot open link fixture");
    kobalt::EngineDocument model(kobalt::test::readerFonts());
    QString error;
    require(model.open(file.readAll(), QSize(1072, 1300),
                       kobalt::qt::object({ { "font_pixels", 32 } }), &error),
            qPrintable(error));
    const auto website = inspectNote(
            { "encoded website",
              "<p><a href='https://example.org/books/part%2Fone?title=ink%26paper'>Website</a></p>",
              {},
              kobalt::LinkKind::Website },
            false);
    require(website.target == "https://example.org/books/part%2Fone?title=ink%26paper",
            "Website link changed encoded path or query separators");
    linkDecoration();
    linksStayOnTheirPage();
    inpageMarkup();
    gutenbergNoteBlocks();
    inpageStyling();
    footnoteContinuationProgress();
    repeatedFootnotePosition();
    inpageFootnotes();
    footnoteGaps();
    chapterPageNotes();
    interruptPageNoteCheck();
    noteMatching();
    remoteNoteSemantics();
    noteOnlyLookup();
    styledNoteLookup();
    nearbyNoteTargets();
    linksOutsideCurrentLayout();
    const auto origin = model.position();
    for (const bool dark : { false, true }) {
        model.setDarkMode(dark);
        require(model.image(0).text("kobalt.animation_text_only") == "true",
                "Default link colors do not follow the monochrome page palette");
    }
    model.setDarkMode(false);
    QMap<QString, kobalt::LinkDetails> details;
    QMap<QString, QString> sources;
    const auto links = model.pageLinks();
    for (const auto &link : links) {
        require(!link.source.isEmpty() && !link.rectangles.isEmpty(),
                "Visible link lacks a source or hit region");
        for (const auto &rect : link.rectangles)
            require(QRect(0, 0, 1072, 1300).contains(rect), "Link hit region escaped the viewport");
        const auto value = model.linkDetails(link.source);
        details[value.label] = value;
        sources[value.label] = link.source;
    }
    require(details.size() == 10,
            qPrintable(QString("Expected 10 visible links, found: %1")
                               .arg(QStringList(details.keys()).join(", "))));
    using kobalt::LinkKind;
    require(details["short note"].kind == LinkKind::Footnote
                    && !details["short note"].target.isEmpty(),
            "EPUB note link did not resolve");
    const auto html = details["short note"].html;
    require(html.contains("<strong>short</strong>") && html.contains("café &amp; tea")
                    && html.contains("Second paragraph"),
            "Note lost structure, Unicode or escaped text");
    require(!html.contains("Note paragraph") && !html.contains("href="),
            "Note preview included unrelated content or active links");
    require(details["long note"].kind == LinkKind::Footnote
                    && details["long note"].html.contains("End of the long note."),
            "Long note was silently truncated");
    require(details["later passage"].kind == LinkKind::Passage
                    && details["nearby passage"].kind == LinkKind::Passage,
            "Internal passage links were misclassified");
    require(details["short note"].chapter == "Notes"
                    && details["later passage"].chapter == "Passages"
                    && details["nearby passage"].chapter == "References",
            "Link targets do not name their chapter");
    require(details["missing passage"].kind == LinkKind::Unavailable
                    && details["missing passage"].target.isEmpty()
                    && !details["missing passage"].sectionStart.isEmpty(),
            "Missing anchor should offer only the section start");
    require(details["website"].kind == LinkKind::Website
                    && details["website"].target == "https://example.org/book",
            "Website URL was changed or followed");
    require(details["unsupported link"].kind == LinkKind::Unavailable,
            "Unsupported link scheme became navigable");
    require(details["legacy note"].html.contains("A legacy note")
                    && !details["legacy note"].html.contains("hidden note"),
            "Legacy note escaped its paragraph");
    require(!details["oversized note"].error.isEmpty() && details["oversized note"].html.isEmpty(),
            "Oversized note bypassed the preview bound");
    require(details["hidden note"].kind == LinkKind::Footnote
                    && details["hidden note"].html.contains("A hidden note"),
            "Hidden note could not be previewed");
    require(model.position() == origin && model.page() == 0, "Inspecting links moved the reader");
    require(model.style(48, 140), "Cannot reflow the links fixture");
    require(model.linkDetails(sources["short note"]).target == details["short note"].target,
            "Reflow changed the note's source target");
    require(model.goTo(details["later passage"].target), "Cannot navigate to a resolved passage");
    require(model.image(model.page()).text("kobalt.animation_text_only") == "false",
            "Default link styling discarded the publisher link color");
    require(model.goTo(origin) && model.position() == origin,
            "Cannot return to the exact original source anchor");
    require(model.linkDetails("/missing/node").kind == LinkKind::None,
            "Invalid source produced a link");
    puts("PASS: page link regions, internal targets, note boundaries, preview limits, hidden notes and exact return after reflow");
}
