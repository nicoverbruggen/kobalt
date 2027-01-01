#include "book_fixtures.h"
#include "epub_fixture.h"
#include "reader_inputs.h"
#include "reading/search_results.h"
#include "engine/blaze/adapter/engine_document.h"
#include <QFile>
#include <QGuiApplication>
#include <QSet>
#include <QTemporaryDir>
#include <cstdio>
#include "check.h"

static void continuationSearchScopes()
{
    using namespace kobalt;
    const auto files = test::linkBook();
    EngineDocument model(test::readerFonts());
    QString error;
    require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                { 800, 900 },
                                { { "inpage_footnotes", true }, { "font_pixels", 32 } }, &error),
            qPrintable(error));
    const auto chapters = model.chapters();
    require(chapters.size() == 3 && chapters[1].title == "Passages", "Missing Passages");
    QString reference;
    for (int page = chapters[1].page - 1; page >= 0 && reference.isEmpty(); --page) {
        require(model.go(page), "Cannot visit References");
        reference = model.state().value("note_reference").toString();
    }
    require(!reference.isEmpty() && model.chapterProgress().title == "References",
            "Missing a note continuation before Passages");
    const auto position = model.position();
    const auto origin = searchScopePosition(position, reference);
    const auto scan = [&](SearchScope scope, const QString &from) {
        SearchBatch batch;
        QVector<SearchHit> hits;
        for (int pass = 0; !batch.done; ++pass) {
            require(pass < 1000, "Continuation search did not finish");
            batch = model.searchText("The destination passage", batch.cursor, 8, scope, from,
                                     false);
            hits += batch.hits;
        }
        return hits;
    };
    require(scan(SearchScope::Before, origin).isEmpty(),
            "Up to this page included the chapter after the continuation");
    const auto after = scan(SearchScope::After, origin);
    require(after.size() == 1, "After this page missed the following chapter");

    // Following a result must not move the scope of the saved search.
    require(model.goTo(after.first().start), "Cannot follow the match in Passages");
    const auto source = searchScopePosition(position, {});
    require(scan(SearchScope::After, source).isEmpty()
                    && scan(SearchScope::Before, source).size() == 1,
            "The original note in Notes should follow Passages");
    const auto details = model.searchDetails(after, SearchScope::After, origin);
    require(details.size() == 1 && details.first().text == "The destination passage",
            "Lost the continuation search excerpt after following a match");
}

// Compare all source ranges and the deferred excerpts with the fully laid-out book.
static void chapterScopes()
{
    using namespace kobalt;
    QFile book(QStringLiteral(KOBALT_TEST_FIXTURES) + "/trevelyans-type-tester.kepub.epub");
    require(book.open(QIODevice::ReadOnly), "Cannot read the Type Tester");
    const auto bytes = book.readAll();
    EngineDocument whole(test::readerFonts()), chapter(test::readerFonts());
    QString error;
    const QSize viewport{ 600, 800 };
    require(whole.open(bytes, viewport, { { "koblaze_first_spine_item", -1 } }, &error)
                    && chapter.open(bytes, viewport, {}, &error),
            qPrintable(error));
    chapter.setChapterSlices(2);
    require(chapter.showSpineItems(0, 0), "Cannot open in chapter mode");
    QString origin = whole.pageStart(whole.pages() / 2);
    require(chapter.goTo(origin), "Cannot reach the middle of the book");
    const auto scan = [&](EngineDocument &reader, SearchScope scope) {
        QVector<SearchHit> hits;
        SearchBatch batch;
        for (int pass = 0; !batch.done; ++pass) {
            require(pass < 10000, "Scoped query failed to finish");
            batch = reader.searchText("the", batch.cursor, 11, scope, origin, false);
            for (const auto &hit : batch.hits)
                require(hit.page == -1 && hit.chapter.isNull() && hit.text.isNull(),
                        "Deferred search calculated details for a hidden row");
            hits += batch.hits;
        }
        return reader.searchDetails(hits, scope, origin);
    };
    const auto compare = [&](SearchScope scope) {
        const auto shown = chapter.position();
        const auto expected = scan(whole, scope);
        const auto actual = scan(chapter, scope);
        const auto reason = QString("Scope %1 returned %2 matches, expected %3")
                                    .arg(int(scope))
                                    .arg(actual.size())
                                    .arg(expected.size());
        require(actual.size() == expected.size(), qPrintable(reason));
        for (int i = 0; i < expected.size(); ++i) {
            const auto &a = actual[i], &e = expected[i];
            require(a.start == e.start && a.end == e.end, "Scoped match anchors changed");
            require(a.before == e.before && a.text == e.text && a.after == e.after,
                    "Scoped excerpt differs from Accurate");
        }
        require(chapter.position() == shown, "Scoped search moved the reading position");
        return actual.size();
    };
    for (const auto scope :
         { SearchScope::Book, SearchScope::Chapter, SearchScope::Before, SearchScope::After }) {
        require(compare(scope) > 0, "Scope fixture must contain matches");
    }
    // Returning from a search result keeps the page where Search was opened.
    require(chapter.goTo(whole.pageStart(whole.pages() - 2)), "Cannot follow a distant result");
    compare(SearchScope::Chapter);
    compare(SearchScope::Before);
    compare(SearchScope::After);
    const int middle = whole.pages() / 2;
    const QVector<ChapterLink> sections{ { "Start", whole.pageStart(middle - 3), -1, 0 },
                                         { "End", whole.pageStart(middle + 2), -1, 0 } };
    const auto oldCount = compare(SearchScope::Chapter);
    whole.setChapters(sections, {});
    chapter.setChapters(sections, {});
    const auto firstCustom = scan(whole, SearchScope::Chapter);
    require(!firstCustom.isEmpty() && firstCustom.size() < oldCount,
            "Search retained the old chapter limits");
    require(compare(SearchScope::Chapter) > 0, "Search lost a chapter with internal boundaries");
    origin = whole.pageStart(whole.pages() - 1);
    require(compare(SearchScope::After) == 0, "Search after the last page must be empty");
}

static void chapterHitPages()
{
    using namespace kobalt;
    const QByteArray chapter = "<html xmlns='http://www.w3.org/1999/xhtml'><body>"
                               "<div><p>Here comes Alice.</p>"
            + QByteArray("<p>The rabbit crossed the garden.</p>").repeated(80)
            + "<p>There goes Alice.</p></div><div/></body></html>";
    const auto files = test::epub({ { "chapter.xhtml", chapter } });
    EngineDocument model(test::readerFonts());
    QString error;
    require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                { 600, 800 }, {}, &error),
            qPrintable(error));
    model.setChapterSlices(25);
    require(model.showSpineItems(0, 0) && model.pages() > 1, "Expected a multi-page chapter");
    while (model.refinePageEstimate()) { }

    QVector<SearchHit> hits;
    SearchBatch batch;
    for (int pass = 0; !batch.done; ++pass) {
        require(pass < 100, "Chapter search did not finish");
        batch = model.searchText("Alice", batch.cursor, 8, SearchScope::Book, {}, false);
        hits += batch.hits;
    }
    const auto details = model.searchDetails(hits, SearchScope::Book, {});
    require(details.size() == 2, "Expected matches at both ends of the chapter");
    require(details.first().page == 0 && details.last().page == model.pages() - 1,
            "An empty trailing element changed the pages of the search results");
}

// Combining marks can move across an inline element when search normalizes them.
static void reorderedMarks()
{
    using namespace kobalt;
    QTemporaryDir root;
    auto files = test::songbook(1);
    files["songs.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><body>"
                           "<p>Cat cat scat catfish c<em>at</em>! cat_ cat2 cat&#x0316;</p>"
                           "<p>A&#x0315;<em>&#x0300;</em>B</p><p>"
            + QByteArray(60, 'x') + "&#x1F4D8; needle &#x1F4D8;" + QByteArray(110, 'y')
            + "</p></body></html>";
    require(root.isValid() && test::writeBook(root.path(), "marks.epub", files),
            "Cannot create the reordered marks fixture");
    QFile file(root.filePath("marks.epub"));
    require(file.open(QIODevice::ReadOnly), "Cannot read the reordered marks fixture");
    EngineDocument model(test::readerFonts());
    QString error;
    require(model.open(file.readAll(), { 360, 700 }, {}, &error), qPrintable(error));
    const auto countCats = [&](bool whole, bool matchCase) {
        SearchCursor cursor;
        cursor.options.wholeWords = whole;
        cursor.options.matchCase = matchCase;
        int count = 0;
        for (int i = 0; i < 100; ++i) {
            const auto batch = model.searchText("cat", cursor, 1, SearchScope::Book, {}, false);
            count += batch.hits.size();
            if (batch.done)
                return count;
            cursor = batch.cursor;
        }
        return -1;
    };
    require(countCats(false, false) == 8, "Default search missed a substring");
    require(countCats(true, false) == 3, "Whole words lost inline text or matched a word part");
    require(countCats(true, true) == 2, "Combined options ignored case");
    require(countCats(false, true) == 7, "Case-sensitive search lost a substring");
    require(countCats(false, false) == 8, "Case-sensitive index survived a mode change");
    const auto singleMatch = [&](const QString &query) {
        QVector<SearchHit> hits;
        SearchCursor cursor;
        for (;;) {
            const auto batch = model.searchText(query, cursor, 8, SearchScope::Book, {}, false);
            hits += batch.hits;
            if (batch.done)
                break;
            cursor = batch.cursor;
        }
        require(hits.size() == 1, "Expected one search match");
        return hits.first();
    };
    const QString first(QChar(0x0315)), second(QChar(0x0300));
    const auto both = singleMatch(second + first);
    require(both.start == singleMatch(first).start && both.end == singleMatch(second).end,
            "Search lost the outer source offsets of reordered marks");
    const auto needle = singleMatch("needle");
    const auto book = model.searchDetails({ needle }, SearchScope::Book, {}).first();
    const auto symbol = QString::fromUtf8("📘");
    require(book.before == QString(46, 'x') + symbol + " " && book.text == "needle"
                    && book.after == " " + symbol + QString(94, 'y'),
            "Excerpt limits must count Unicode code points");
    model.setChapters({ { "Needle", needle.start, -1, 0 }, { "Following", needle.end, -1, 0 } },
                      {});
    const auto chapter =
            model.searchDetails({ needle }, SearchScope::Chapter, needle.start).first();
    require(chapter.before.isEmpty() && chapter.after.isEmpty() && chapter.text == book.text
                    && chapter.page == book.page && chapter.start == needle.start
                    && chapter.end == needle.end,
            "An excerpt crossed chapter boundaries inside a text node");
}

// Search and dictionary lookup must agree on words beside a hard line break.
static void hardBreaks()
{
    using namespace kobalt;
    const auto files = test::epub({ { "text.xhtml",
                                      "<html xmlns='http://www.w3.org/1999/xhtml'><body>"
                                      "<p>cat<br/>dog</p>"
                                      "<p>r<em>ai</em>n<span><br/></span><em>bo</em>w</p>"
                                      "<p>co<span style='display:none'><br/></span>w</p>"
                                      "</body></html>" } },
                                  { "Hard breaks" });
    EngineDocument model(test::readerFonts());
    QString error;
    require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                { 600, 800 }, {}, &error),
            qPrintable(error));
    const auto search = [&](const QString &query, bool wholeWords) {
        QVector<SearchHit> hits;
        SearchBatch batch;
        batch.cursor.options.wholeWords = wholeWords;
        for (int pass = 0; !batch.done; ++pass) {
            require(pass < 100, "Search did not advance past a hard break");
            batch = model.searchText(query, batch.cursor, 8, SearchScope::Book, {}, false);
            hits += batch.hits;
        }
        return hits;
    };
    for (const QString &query : { QStringLiteral("catdog"), QStringLiteral("rainbow") }) {
        require(search(query, false).isEmpty() && model.searchPage(query, 0).hits.isEmpty(),
                qPrintable("Search joined words across a hard break: " + query));
    }
    for (const QString &line : QStringList{ "cat dog", "rain bow", "cow" }) {
        for (const auto &word : line.split(' ')) {
            const auto hits = search(word, true);
            require(hits.size() == 1, qPrintable("Whole-word search missed " + word));
            const auto checkExcerpt = [&](const SearchHit &hit) {
                const auto excerpt = hit.before + hit.text + hit.after;
                require(excerpt == line, qPrintable("Unexpected search excerpt: " + excerpt));
            };
            checkExcerpt(model.searchDetails(hits, SearchScope::Book, {}).first());
            const auto page = model.searchPage(word, 0);
            require(page.hits.size() == 1, qPrintable("Page search missed " + word));
            checkExcerpt(page.hits.first());
            const auto rects = model.rangeRects(hits.first().start, hits.first().end);
            require(!rects.isEmpty() && model.wordAt(rects.first().center()).text == word,
                    qPrintable("Dictionary selected the wrong word for " + word));
        }
    }
}

static void expandedLetters()
{
    using namespace kobalt;
    const auto files = test::epub({ { "text.xhtml",
                                      "<html xmlns='http://www.w3.org/1999/xhtml'><body>"
                                      "<p>ß</p></body></html>" } },
                                  { "Expanded letters" });
    EngineDocument model(test::readerFonts());
    QString error;
    require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                { 600, 800 }, {}, &error),
            qPrintable(error));
    const auto count = [&](const QString &query, bool matchCase) {
        int hits = 0;
        SearchBatch batch;
        batch.cursor.options.matchCase = matchCase;
        for (int pass = 0; !batch.done; ++pass) {
            require(pass < 100, "Search did not advance past the expanded letter");
            batch = model.searchText(query, batch.cursor, 1, SearchScope::Book, {}, false);
            hits += batch.hits.size();
        }
        return hits;
    };
    require(count("ss", false) == 1 && count("ss", true) == 0,
            "Match case must preserve the difference between ß and ss");
    require(count("s", false) == 1, "The prepared search must report one letter");
    require(model.searchPage("s", 0).hits.size() == 1,
            "The two folded letters must not report the same source position twice");
}

static void resultPages()
{
    using namespace kobalt;
    SearchResults results;
    QVector<SearchHit> expected;
    // These opaque strings also cover unequal lengths, unrelated prefixes and
    // surrogate pairs whose first code unit alone belongs to the common prefix.
    const auto left = QString::fromUtf8("𐐀"), right = QString::fromUtf8("𐐁");
    for (int i = 0; i < 83; ++i) {
        const auto prefix = i < 40 ? QStringLiteral("chapter/") : QString::number(i % 3);
        expected.append({ prefix + left + QString::number(i), prefix + right, {}, {}, {}, -1 });
    }
    expected[0].start = expected[0].end;
    expected[3].printedPage = QStringLiteral("iv");
    expected[19].printedPage = QStringLiteral("");
    expected[44].before = QStringLiteral("");
    expected[45].end = QString();
    expected[46] = { "plain", "other", "before", "text", "after", 7, "chapter" };
    for (const auto size : { 1, 35, 47 })
        results.append(expected.mid(results.size(), size));
    require(results.size() == expected.size(), "Wrong number of retained search results");
    for (int first = 0; first < expected.size(); ++first) {
        const auto page = results.page(first, 19);
        require(page.size() == qMin(19, int(expected.size()) - first), "Wrong search page size");
        for (int i = 0; i < page.size(); ++i) {
            const auto &got = page[i], &want = expected[first + i];
            for (auto field :
                 { &SearchHit::start, &SearchHit::end, &SearchHit::before, &SearchHit::text,
                   &SearchHit::after, &SearchHit::chapter, &SearchHit::printedPage })
                require(got.*field == want.*field
                                && (got.*field).isNull() == (want.*field).isNull(),
                        "Reading a search results page changed a field");
            require(got.page == want.page, "Reading a search results page changed its book page");
        }
    }
    results.clear();
    require(results.isEmpty() && results.page(0, 1).isEmpty(), "Search retained cleared results");
    results.append({ expected.last() });
    require(results.page(0, 1).first().start == expected.last().start,
            "A new search reused an old position");
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    resultPages();
    continuationSearchScopes();
    chapterScopes();
    chapterHitPages();
    reorderedMarks();
    hardBreaks();
    expandedLetters();
    require(argc == 2, "Pass the synthetic dictionary EPUB");
    QFile file(QString::fromLocal8Bit(argv[1]));
    require(file.open(QIODevice::ReadOnly), "Missing fixture");
    kobalt::EngineDocument model(kobalt::test::readerFonts());
    QString error;
    // searchPage() is the page-by-page reference for the book-wide text scan.
    require(model.open(file.readAll(), { 360, 700 }, { { "koblaze_first_spine_item", -1 } },
                       &error),
            qPrintable(error));
    auto search = [&](QString query) {
        const auto origin = model.position();
        QVector<kobalt::SearchHit> hits;
        QSet<QString> starts;
        bool truncated = false;
        for (int page = 0; page < model.pages(); ++page) {
            const auto batch = model.searchPage(query, page);
            truncated |= batch.limited;
            for (const auto &hit : batch.hits) {
                require(!starts.contains(hit.start), "Duplicate boundary match");
                starts.insert(hit.start);
                require(!hit.start.isEmpty() && !hit.end.isEmpty() && hit.page == page,
                        "Invalid source anchor");
            }
            hits += batch.hits;
        }
        QVector<kobalt::SearchHit> prepared;
        kobalt::SearchCursor cursor;
        for (int turns = 0;; ++turns) {
            require(turns < 10000, "Prepared search did not finish");
            const auto batch =
                    model.searchText(query, cursor, 7, kobalt::SearchScope::Book, {}, false);
            cursor = batch.cursor;
            for (const auto &hit : batch.hits)
                require(hit.page == -1 && hit.before.isEmpty() && hit.text.isEmpty()
                                && hit.after.isEmpty(),
                        "Scan eagerly resolved result details");
            prepared += model.searchDetails(batch.hits, kobalt::SearchScope::Book, {});
            if (batch.done)
                break;
        }
        require(truncated ? prepared.size() >= hits.size() : prepared.size() == hits.size(),
                "Prepared search changed the match count");
        for (int i = 0; !truncated && i < hits.size(); ++i) {
            require(prepared[i].start == hits[i].start && prepared[i].end == hits[i].end
                            && prepared[i].page == hits[i].page,
                    "Prepared search changed source anchors");
            require(prepared[i].before == hits[i].before && prepared[i].after == hits[i].after,
                    "Prepared search changed excerpts");
        }
        require(model.position() == origin, "Search changed the reading position");
        return prepared;
    };
    for (const auto *word :
         { "rainbow", "cooperation", "extraordinary", "A𐐀word", "Reader's", "日本語", "中文" }) {
        const auto hits = search(QString::fromUtf8(word));
        if (hits.size() != 1) {
            fprintf(stderr, "%s: %d matches\n", word, int(hits.size()));
            return 1;
        }
    }
    require(search("CAFÉ").size() == 2, "Canonical or case-insensitive match failed");
    require(search("Hello").size() == 2, "Chapter search failed");
    require(search("More fixture text").size() == 80, "Page boundary match missing");
    require(search("Densemarker").size() == 600, "Dense search lost matches beyond 500");
    require(search("ffi").size() == 1, "Ligature expansion failed");
    const auto street = search(QString::fromUtf8("STRAßE"));
    require(street.size() == 1, "Case-insensitive matching failed");
    const auto capitals = search("STRASSE");
    require(capitals.size() == 1 && capitals.first().text == QStringLiteral("Straße")
                    && capitals.first().start == street.first().start
                    && capitals.first().end == street.first().end,
            "The uppercase spelling must find the same source range as Straße");
    require(search("e-mail").size() == 1, "Hyphen folding failed");
    require(search("zzzzmissing").isEmpty(), "False match");
    // Context keeps a space only where the book has one, so an excerpt can
    // join punctuation and inline markup to the match without a gap.
    const auto world = search("world");
    require(world.size() == 1, "Plain paragraph match missing");
    require(world.first().before.endsWith(", ") && world.first().after.startsWith("! "),
            "Search context lost its edge spacing");
    const auto part = search("bow");
    require(!part.isEmpty(), "Match inside a word missing");
    require(part.first().before.endsWith("rain") && part.first().after.startsWith(" and"),
            "Search context added a space inside a word");
    const auto hits = search("Chapter boundary");
    require(hits.size() == 1, "Last chapter missing");
    require(model.goTo(hits.first().start), "Search result cannot be opened");
    require(!model.rangeRects(hits.first().start, hits.first().end).isEmpty(),
            "Search match geometry missing");
    // Scope boundaries partition the book and keep excerpt context on the allowed side.
    const QString middle = search("More fixture text")[40].start;
    QString scopedQuery = "More fixture text", scopedOrigin = middle;
    const auto scoped = [&](kobalt::SearchScope scope) {
        QVector<kobalt::SearchHit> result;
        kobalt::SearchCursor cursor;
        for (int turns = 0;; ++turns) {
            require(turns < 10000, "Scoped search did not finish");
            auto batch = model.searchText(scopedQuery, cursor, 3, scope, scopedOrigin, false);
            result += model.searchDetails(batch.hits, scope, scopedOrigin);
            cursor = batch.cursor;
            if (batch.done)
                return result;
        }
    };
    const auto before = scoped(kobalt::SearchScope::Before);
    const auto after = scoped(kobalt::SearchScope::After);
    // A phrase straddling the page boundary belongs to neither scope: showing
    // the complete phrase in Before would reveal unread text.
    const auto verifyPartition = [&](const QVector<kobalt::SearchHit> &all,
                                     const QVector<kobalt::SearchHit> &before,
                                     const QVector<kobalt::SearchHit> &after,
                                     const QString &origin) {
        require(model.goTo(origin) && model.go(model.page() + 1), "Cannot open scope boundary");
        QVector<QString> expectedBefore, expectedAfter, actualBefore, actualAfter;
        for (const auto &hit : all) {
            if (model.comparePosition(hit.end, nullptr) <= 0)
                expectedBefore.append(hit.start);
            if (model.comparePosition(hit.start, nullptr) >= 0)
                expectedAfter.append(hit.start);
        }
        for (const auto &hit : before)
            actualBefore.append(hit.start);
        for (const auto &hit : after)
            actualAfter.append(hit.start);
        require(actualBefore == expectedBefore && actualAfter == expectedAfter,
                "Scoped search crossed or lost a source boundary");
    };
    verifyPartition(search(scopedQuery), before, after, scopedOrigin);
    require(!before.isEmpty() && !after.isEmpty() && before.last().page < after.first().page,
            "After scope included the displayed page");
    require(!scoped(kobalt::SearchScope::Chapter).isEmpty(), "Current chapter was empty");
    scopedQuery = "Densemarker";
    scopedOrigin = search(scopedQuery)[300].start;
    const auto denseBefore = scoped(kobalt::SearchScope::Before);
    const auto denseAfter = scoped(kobalt::SearchScope::After);
    verifyPartition(search(scopedQuery), denseBefore, denseAfter, scopedOrigin);
    require(model.go(denseBefore.last().page + 1), "Cannot open scope boundary");
    const auto boundary = model.position();
    const auto allowedAfter = model.textRange(denseBefore.last().end, boundary).text.simplified();
    const auto allowedBefore =
            model.textRange(boundary, denseAfter.first().start).text.simplified();
    require(allowedAfter.startsWith(denseBefore.last().after.trimmed()),
            "Before-scope excerpt exposed the next page");
    require(allowedBefore.endsWith(denseAfter.first().before.trimmed()),
            "After-scope excerpt crossed its boundary");
    model.resize({ 420, 700 });
    require(search("ffi").size() == 1 && search("Densemarker").size() == 600,
            "Reflow reused stale prepared text positions");
    puts("PASS: Unicode, inline markup, soft hyphens, page and chapter boundaries, exact navigation and unchanged reading position");
}
