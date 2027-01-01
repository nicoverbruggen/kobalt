#include "reader_inputs.h"
#include "engine_fixtures.h"
#include "book_fixtures.h"
#include "column_pairs_book.h"
#include "reading/highlight_session.h"
#include "reading/rendering_mode.h"
#include "publication/local_resources.h"
#include "annotation_session_checks.h"
#include "storage/profile_database.h"
#include "check.h"
#include "reading/bookmark_session.h"
#include "reading/reader_session.h"
#include "app/messages/opening_message.h"
#include "publication/native_resources.h"
#include "plain_archive.h"
#include "publication/resource_server.h"
#include "support/qt_compat.h"
#include "support/diagnostics.h"
#include <QEventLoop>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QTimer>
#include <QMap>
#include <QSet>
#include <QFile>
#include <QDir>
#include <cstdio>

using namespace kobalt;

namespace {
void waitUntil(const std::function<bool()> &ready,
               const char *message = "BookmarkSession check timed out")
{
    if (ready())
        return;
    QEventLoop loop;
    QTimer poll, timeout;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (ready())
            loop.quit();
    });
    QObject::connect(&timeout, &QTimer::timeout, &loop, [message] { require(false, message); });
    poll.start(1);
    timeout.start(60000);
    loop.exec();
}

void drain(ReaderSession &model)
{
    // The engine worker runs jobs in order. Once this reply arrives, every
    // earlier reply has been delivered.
    bool done = false;
    model.pageSummary(model.page(), [&](const kobalt::PageSummary &) { done = true; });
    waitUntil([&] { return done; });
}

QByteArray read(const QString &path)
{
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "Cannot read bookmark fixture");
    return file.readAll();
}

void bookmarkLayoutKeyInputs(const QJsonObject &state, int pages, QSize area)
{
    BookmarkLayoutKeyCache cache;
    auto frame = state;
    // Start with a whole-book key even when the input is a chapter frame.
    frame.remove("book_fraction");
    const auto key = [&] {
        const auto result = cache.key(pages, frame, area);
        require(result == bookmarkLayoutKey(pages, frame, area),
                "Cached bookmark key differs from the serialized frame");
        return result;
    };
    const auto whole = key();
    // Holding the first QString keeps its storage alive. Serializing the same
    // JSON again gives equal text in a different allocation.
    require(key().constData() == whole.constData(), "Repeated bookmark lookup serialized again");
    frame["slice_start"] = "/chapter/one";
    frame["rough_pages"] = 120;
    frame["position"] = "/chapter/one/paragraph";
    require(key().constData() == whole.constData(),
            "Whole-book bookmark key was rebuilt for unrelated frame fields");
    frame["book_fraction"] = 0.1;
    const auto slice = key();
    require(slice != whole, "Switching to a partial layout reused the whole-book key");
    frame["book_fraction"] = 0.2;
    frame["rough_page"] = 24;
    require(key().constData() == slice.constData(),
            "Moving inside a bookmark slice serialized its layout again");
    frame["slice_start"] = "/chapter/two";
    const auto chapter = key();
    require(chapter != slice, "A different chapter slice reused the bookmark key");
    frame["rough_pages"] = 121;
    const auto estimate = key();
    require(estimate != chapter, "A new whole-book estimate reused the bookmark key");
    ++pages;
    const auto repaged = key();
    require(repaged != estimate, "A new slice page count reused the bookmark key");
    area.rwidth() += 1;
    const auto wider = key();
    require(wider != repaged, "A wider page reused the bookmark key");
    area.rheight() += 1;
    require(key() != wider, "A taller page reused the bookmark key");
    frame.remove("book_fraction");
    const auto resizedWhole = key();
    frame["top_margin_pixels"] = state.value("top_margin_pixels").toInt() + 1;
    require(key() != resizedWhole, "A new margin reused the bookmark key at the same page count");
}

void twoColumnAnnotationPages()
{
    QTemporaryDir directory;
    require(directory.isValid()
                    && test::writeBook(directory.path(), "pairs.epub", test::columnPairsBook(3, 8)),
            "Cannot write two-column annotation book");
    const auto path = directory.filePath("pairs.epub");
    const auto identity = QUrl::fromLocalFile(path).toString();
    const QSize landscape(1072, 758);
    const auto open = [&](ReaderSession &reader, QJsonObject saved) {
        auto lease = std::make_shared<SourceLease>();
        OpenRequest request{
            identity, path, landscape, saved, {}, lease, localResourceFactory(path, lease)
        };
        // Hybrid can group short chapters to measure body text. This test needs
        // separate chapter windows before the whole-book spread map arrives.
        request.appearanceDefaults = { { "two_columns_landscape", true },
                                       { "font_pixels", 28 },
                                       { "normalize_body_font_size", false } };
        bool ready = false;
        reader.open(std::move(request), [&](OpeningResult result) {
            require(result.ready(), "Cannot open two-column annotation book");
            ready = true;
        });
        waitUntil([&] { return ready && !reader.busy() && !reader.preparingNeighbours(); });
    };
    ReaderSession reader(test::readerFonts(), test::readerPlaceholder());
    open(reader, {});
    require(reader.state().value("columns").toInt() == 2
                    && !reader.state().contains("book_fraction"),
            "Annotation fixture needs whole-book two-column pagination");
    const auto root = directory.filePath("annotations");
    const auto fingerprint = reader.sourceHash();
    const QString chapter = "/body/DocFragment[2]/body/";
    const auto start = chapter + "p[1]/text().0", end = chapter + "p[4]/text().0",
               last = chapter + "p[7]/text().0";
    {
        BookmarkStore bookmark(root, identity, fingerprint, reader.title());
        HighlightStore highlight(root, identity, fingerprint, reader.title());
        require(bookmark.load() && highlight.load(), "Cannot load new annotation stores");
        const auto now = QDateTime::currentDateTimeUtc();
        bookmark.setBookmarks(
                { { start, "Second", "Second 0", now }, { last, "Second", "Second 6", now } });
        highlight.setHighlights(
                { { "paired", start, end, "Second 0 through Second 2", "Second", now } });
        require(bookmark.save() && highlight.save(), "Cannot save two-column annotations");
    }

    int layoutChecks = 0;
    const auto layout = [&] {
        ++layoutChecks;
        return bookmarkLayoutKey(reader.pages(), reader.state(), landscape);
    };
    BookmarkSession bookmarks(reader, layout, root, identity, fingerprint, reader.title());
    HighlightSession highlights(reader, layout, root, identity, fingerprint, reader.title());
    waitUntil([&] { return bookmarks.sync() && highlights.sync(); });
    require(bookmarks.bookmarks().size() == 2 && bookmarks.bookmarks().first().position == start
                    && bookmarks.bookmarks().last().position == last
                    && highlights.highlights().size() == 1
                    && highlights.highlights().first().start == start
                    && highlights.highlights().first().end == end,
            "Reopened annotation sessions lost their source anchors");
    // Three First columns precede Second. Numbered from zero, Second 0 is
    // on spread 1, Second 2 is on spread 2 and Second 3 starts spread 3.
    require(bookmarks.marked(1) && bookmarks.bookPage(0) == 1 && bookmarks.bookPage(1) == 4,
            "A saved right-column bookmark names the wrong book spread");
    layoutChecks = 0;
    const auto whole = bookmarks.locations();
    require(whole.pages == QVector<int>({ 1, 4 }) && whole.bookPages == whole.pages
                    && layoutChecks == 1,
            "The bookmark list lost its spread numbers or checked the layout per row");
    require(highlights.page(0) == 1 && highlights.endPage(0) == 2
                    && highlights.locations().bookPages == (QVector<int>{ 1, 2 }),
            "The highlight list counted its exclusive end on the next spread");

    // The left column on spread 2 still belongs to First. Second starts on its right.
    {
        const auto mergeRoot = directory.filePath("shared-spread");
        BookmarkStore seed(mergeRoot, identity, fingerprint, reader.title());
        const QString paragraph = "/body/DocFragment[1]/body/p[3]/text().";
        const auto now = QDateTime::fromString("2026-09-20T10:00:00Z", Qt::ISODate);
        require(seed.load(), "Cannot load shared-spread fixture");
        Bookmark later{ paragraph + "1", "First", "First 2", now };
        Bookmark older{ paragraph + "7", "First", "A short column", now.addSecs(-60) };
        later.localId = "later";
        older.localId = "older";
        seed.setBookmarks({ later, older });
        require(seed.save(), "Cannot save bookmarks from First's final column");

        // Notes belong to highlights. Two passages on the merged page keep their own text.
        Highlight first{ "one", paragraph + "0", paragraph + "5", "First", "First", now };
        Highlight second{ "two", paragraph + "6", paragraph + "7", "2", "First", now };
        first.note = "First line\nSecond line";
        second.note = "Another note\n\nNew paragraph";
        HighlightStore notes(mergeRoot, identity, fingerprint, reader.title());
        require(notes.load(), "Cannot load shared-spread notes");
        notes.setHighlights({ first, second });
        require(notes.save(), "Cannot save shared-spread notes");
        BookmarkSession merged(reader, layout, mergeRoot, identity, fingerprint, reader.title());
        waitUntil([&] { return merged.sync() && merged.bookmarks().size() == 1; });
        require(merged.bookPage(0) == 1, "Merged bookmark must remain on the shared spread");
        merged.flush();
        BookmarkStore reopened(mergeRoot, identity, fingerprint, reader.title());
        require(reopened.load() && reopened.bookmarks().size() == 1,
                "Cannot reload the merged shared-spread bookmark");
        const auto &replacement = reopened.bookmarks().first();
        require(replacement.position == "/body[1]/DocFragment[1]/body[1]/p[3]/text()[1].0"
                        && replacement.excerpt.startsWith("First 2")
                        && replacement.chapter == "First",
                qPrintable(QString("Merged bookmark at %1 starts with %2 and names chapter %3")
                                   .arg(replacement.position, replacement.excerpt,
                                        replacement.chapter)));
        require(replacement.localId == older.localId && replacement.created == older.created,
                "The merged bookmark lost its oldest identity");
        HighlightStore restored(mergeRoot, identity, fingerprint, reader.title());
        require(restored.load() && restored.highlights().size() == 2,
                "Merging bookmarks changed the number of notes");
        for (const auto &note : restored.highlights()) {
            const auto &original = note.id == first.id ? first : second;
            require(note.id == original.id && note.start == original.start
                            && note.end == original.end && note.note == original.note,
                    "Merging bookmarks changed a note or its passage");
        }
    }

    // Keep the Second chapter's pairs on screen while the whole book is prepared.
    renderingMode::setOverride(2);
    QJsonObject saved{ { "fingerprint", QString::fromLatin1(fingerprint) } };
    {
        // Read First so its actual two spreads are part of the saved chapter estimate.
        ReaderSession first(test::readerFonts(), test::readerPlaceholder());
        open(first, saved);
        require(first.pages() == 2, "First must occupy two chapter spreads");
        waitUntil([&] { return first.state().value("rough_pages").toInt() > 0; },
                  "Missing first chapter estimate");
        saved["page_estimate"] = first.state().value("page_estimate");
    }
    saved["position"] = last;
    ReaderSession hybrid(test::readerFonts(), test::readerPlaceholder());
    open(hybrid, saved);
    require(hybrid.state().contains("book_fraction") && hybrid.page() == 3 && hybrid.pages() == 4,
            "Hybrid must show Second as four chapter-local spreads");
    BookmarkLayoutKeyCache cache;
    const auto hybridLayout = [&] { return cache.key(hybrid.pages(), hybrid.state(), landscape); };
    BookmarkSession marks(hybrid, hybridLayout, root, identity, fingerprint, hybrid.title());
    HighlightSession ranges(hybrid, hybridLayout, root, identity, fingerprint, hybrid.title());
    waitUntil([&] {
        return hybrid.state().value("rough_pages").toInt() > 0 && marks.sync() && ranges.sync();
    });
    const auto estimatedKey = hybridLayout();
    const int estimatedTotal = hybrid.bookPages();
    const auto estimated = marks.locations();
    require(estimated.pages == QVector<int>({ 0, 3 })
                    && estimated.bookPages == QVector<int>({ 2, hybrid.bookPage() }),
            "The bookmark list mixed up the chapter spreads and their estimates");
    require(marks.bookPage(0) == 2 && ranges.locations().bookPages.first() == 2,
            qPrintable(QString("Estimated Second 0 bookmark %1, highlight %2, total %3")
                               .arg(marks.bookPage(0))
                               .arg(ranges.locations().bookPages.value(0))
                               .arg(estimatedTotal)));
    // Search can find the passage before Hybrid has a whole-book page map.
    bool done = false;
    int hits = 0;
    hybrid.search(
            "Second 6",
            [&](SearchBatch batch) {
                hits += batch.hits.size();
                done = batch.done;
            },
            SearchScope::Book, hybrid.state().value("position").toString(), false);
    waitUntil([&] { return done; }, "Cannot finish search in the two-column book");
    require(hits > 0 && hybrid.paginationPending(), "Search must find hits before pagination");
    hybrid.cancelSearch();
    hybrid.requestPagination();
    waitUntil([&] { return hybrid.state().value("whole_book_ready").toBool(); },
              "Background pagination did not publish the whole-book pages");
    require(hybrid.chapters().size() == 2 && hybrid.chapters().last().page == 1,
            "Dismissing search kept the estimated first spread in Contents");
    require(hybrid.bookPages() == estimatedTotal && hybridLayout() != estimatedKey,
            "Preparing an equal-sized whole book must invalidate annotation page labels");
    const auto pending = marks.locations();
    require(pending.pages.isEmpty() && pending.bookPages.isEmpty(),
            "The bookmark list showed stale pages while waiting for the whole-book map");
    waitUntil([&] { return marks.sync() && ranges.sync(); });
    require(hybrid.page() == 3 && marks.marked(3) && marks.bookPage(0) == 1
                    && marks.bookPage(1) == 4,
            "A saved bookmark kept a chapter estimate or used the current spread's progress label");
    const auto prepared = marks.locations();
    require(prepared.pages == estimated.pages && prepared.bookPages == QVector<int>({ 1, 4 }),
            "The bookmark list kept the estimate after the two-column map arrived");
    require(ranges.page(0) == 0 && ranges.endPage(0) == 1
                    && ranges.locations().bookPages == (QVector<int>{ 1, 2 }),
            "Preparing the whole book changed the highlight's local spread or left its book label stale");
    require(marks.toggle(3) == BookmarkSession::Toggle::Removed
                    && marks.toggle(3) == BookmarkSession::Toggle::Adding,
            "Cannot replace the current bookmark");
    waitUntil([&] { return marks.bookmarks().size() == 2; });
    require(marks.bookPage(1) == 4,
            "A new bookmark used the progress label of the last chapter spread");
    marks.flush();

    // Second 6 and 7 share a chapter spread but sit on separate whole-book spreads.
    auto together = marks.bookmarks();
    auto right = together.last();
    right.localId.clear(); // A second bookmark, not a move of the original.
    right.position = chapter + "p[8]/text().0";
    together.append(right);
    const auto mergeRoot = directory.filePath("merge");
    BookmarkStore seed(mergeRoot, identity, fingerprint, hybrid.title());
    require(seed.load(), "Cannot load bookmark merge fixture");
    seed.setBookmarks(together);
    require(seed.save(), "Cannot seed both columns of a chapter spread");
    BookmarkSession merged(hybrid, hybridLayout, mergeRoot, identity, fingerprint, hybrid.title());
    waitUntil([&] { return merged.sync() && merged.bookmarks().size() == 2; });
    const int index = merged.pages().indexOf(3);
    require(index >= 0 && merged.bookPage(index) == 4,
            "Merged bookmark inherited the right column's book page");
    merged.flush();
    renderingMode::setOverride(0);
}

// A tap on the bookmark corner right after a turn can be answered after
// idle time laid out the next slice. The page then has another index in a
// new layout but shows the same text, and the bookmark must still be added.
void bookmarkAcrossSliceSwitch()
{
    QTemporaryDir directory;
    require(directory.isValid(), "Cannot create slice switch bookmark fixture");
    QByteArray body;
    for (int i = 0; i < 400; ++i)
        body += "<p>Paragraph " + QByteArray::number(i) + ". "
                + QByteArray("The evening air was clear and cool. ").repeated(1 + i % 7) + "</p>";
    const auto files = test::publisherPackage("en", "Slice switch",
                                              { { "one.xhtml", test::publisherHtml(body) } },
                                              "<itemref idref='one.xhtml'/>");
    require(test::writeBook(directory.path(), "long.epub", files),
            "Cannot write slice switch bookmark fixture");
    const QString path = directory.path() + "/long.epub";
    const QString identity = QUrl::fromLocalFile(path).toString();
    renderingMode::setOverride(1);
    ReaderSession reader(test::readerFonts(), test::readerPlaceholder());
    auto lease = std::make_shared<SourceLease>();
    bool ready = false;
    reader.open({ identity, path, { 600, 800 }, {}, {}, lease, localResourceFactory(path, lease) },
                [&](OpeningResult result) {
                    require(result.ready(), "Cannot open slice switch bookmark fixture");
                    ready = true;
                });
    waitUntil([&] { return ready && !reader.busy() && !reader.preparingNeighbours(); });
    QTemporaryDir annotations;
    const auto layout = [&] {
        return bookmarkLayoutKey(reader.pages(), reader.state(), { 600, 800 });
    };
    BookmarkSession bookmarks(reader, layout, annotations.path(), identity, reader.sourceHash(),
                              reader.title());
    int added = 0;
    QJsonValue tapped, answered;
    bookmarks.added = [&] {
        ++added;
        answered = reader.state().value("slice_start");
    };
    // A mark on the first page of the first slice. After a switch, its old
    // page index is the index of the new page on screen.
    waitUntil([&] { return bookmarks.sync(); });
    require(bookmarks.toggle(0) == BookmarkSession::Toggle::Adding,
            "Cannot add the first bookmark");
    waitUntil([&] { return added == 1; });
    int switched = 0;
    for (int turn = 0; turn < 40; ++turn) {
        // Queue a marker after any bookmark lookup, before the reader queues
        // neighbour preparation. Tap from its reply so the worker prepares
        // the slice before answering, but the GUI still shows the old slice.
        const auto previous = reader.renderId();
        bool queued = false;
        reader.updated = [&] {
            if (queued || reader.busy() || reader.renderId() == previous)
                return;
            queued = true;
            bookmarks.sync();
            reader.pageSummary(reader.page(), [&](const kobalt::PageSummary &) {
                require(bookmarks.resolved(), "The turn did not resolve bookmark pages");
                tapped = reader.state().value("slice_start");
                require(bookmarks.toggle(reader.page()) == BookmarkSession::Toggle::Adding,
                        "Cannot add a bookmark");
            });
        };
        require(reader.turn(1), "Cannot turn through the slice switch fixture");
        waitUntil([&] { return added == turn + 2; },
                  "A bookmark tap was lost when the next slice was laid out");
        reader.updated = {};
        switched += answered != tapped;
        waitUntil([&] { return !reader.preparingNeighbours() && bookmarks.sync(); });
        require(bookmarks.toggle(reader.page()) == BookmarkSession::Toggle::Removed,
                "Cannot remove the bookmark");
        waitUntil([&] { return bookmarks.bookmarks().size() == 1; });
    }
    require(switched > 0, "The fixture did not lay out a slice during a tap");
    const auto first = bookmarks.locations();
    require(first.pages == QVector<int>({ -1 }) && first.bookPages == QVector<int>({ 0 }),
            "An off-slice bookmark lost its whole-book label or marked a local page");
    bookmarks.flush();
    renderingMode::setOverride(0);
}

void bookmarkAfterPreparation()
{
    QTemporaryDir directory;
    require(directory.isValid(), "Cannot create prepared bookmark fixture");
    QByteArray body;
    for (int i = 0; i < 230; ++i) {
        body += "<p style='page-break-before:always'>Bookmark page " + QByteArray::number(i) + ". "
                + QByteArray("The evening air was clear and cool. ").repeated(i < 30 ? 6 : 1)
                + "</p>";
    }
    const auto files = test::publisherPackage("en", "Bookmarks",
                                              { { "one.xhtml", test::publisherHtml(body) } },
                                              "<itemref idref='one.xhtml'/>");
    require(test::writeBook(directory.path(), "long.epub", files),
            "Cannot write prepared bookmark fixture");
    const QString path = directory.path() + "/long.epub";
    const QString identity = QUrl::fromLocalFile(path).toString();
    const auto open = [&](ReaderSession &reader) {
        auto lease = std::make_shared<SourceLease>();
        bool ready = false;
        reader.open(
                { identity, path, { 600, 800 }, {}, {}, lease, localResourceFactory(path, lease) },
                [&](OpeningResult result) {
                    require(result.ready(), "Cannot open prepared bookmark fixture");
                    ready = true;
                });
        waitUntil([&] { return ready && !reader.busy() && !reader.preparingNeighbours(); });
    };
    QString shown, later;
    {
        renderingMode::setOverride(0);
        ReaderSession whole(test::readerFonts(), test::readerPlaceholder());
        open(whole);
        const auto start = [&](int page) {
            QString position;
            bool done = false;
            whole.pageSummary(page, [&](const kobalt::PageSummary &pageInfo) {
                position = pageInfo.start;
                done = true;
            });
            waitUntil([&] { return done; });
            require(!position.isEmpty(), "Missing reference bookmark position");
            return position;
        };
        shown = start(56);
        later = start(112);
    }
    const int quietMilliseconds = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(60000);
    for (int mode : { 1, 2 }) {
        renderingMode::setOverride(mode);
        ReaderSession reader(test::readerFonts(), test::readerPlaceholder());
        open(reader);
        for (int turn = 0; turn < 56; ++turn) {
            require(reader.turn(1), "Cannot reach prepared bookmark page");
            waitUntil([&] { return !reader.busy() && !reader.preparingNeighbours(); });
        }
        require(reader.state().value("position").toString() == shown,
                "Prepared bookmark test reached the wrong passage");
        QTemporaryDir annotations;
        const auto fingerprint = reader.sourceHash();
        {
            BookmarkStore seed(annotations.path(), identity, fingerprint, reader.title());
            require(seed.load(), "Cannot load bookmark seed");
            seed.setBookmarks(
                    { { later, "Later", "Keep this mark", QDateTime::currentDateTimeUtc() } });
            require(seed.save(), "Cannot save bookmark seed");
        }
        const auto layout = [&] {
            return bookmarkLayoutKey(reader.pages(), reader.state(), { 600, 800 });
        };
        BookmarkSession bookmarks(reader, layout, annotations.path(), identity, fingerprint,
                                  reader.title());
        waitUntil([&] { return bookmarks.sync(); });
        require(!bookmarks.marked(reader.page()), "Later bookmark marked the displayed page");
        require(bookmarks.toggle(reader.page()) == BookmarkSession::Toggle::Adding,
                "Adding a bookmark removed an existing bookmark");
        waitUntil([&] { return bookmarks.bookmarks().size() == 2; });
        bookmarks.flush();
        {
            BookmarkStore reopened(annotations.path(), identity, fingerprint, reader.title());
            require(reopened.load(), "Cannot reopen prepared bookmarks");
            QSet<QString> positions;
            for (const auto &mark : reopened.bookmarks())
                positions.insert(mark.position);
            const QSet<QString> expected{ shown, later };
            require(positions == expected,
                    "Prepared bookmark saved the wrong passage or lost the later mark");
        }
        waitUntil([&] { return bookmarks.sync(); });
        require(bookmarks.toggle(reader.page()) == BookmarkSession::Toggle::Removed,
                "Cannot remove the displayed bookmark");
        bookmarks.flush();
        BookmarkStore reopened(annotations.path(), identity, fingerprint, reader.title());
        require(reopened.load() && reopened.bookmarks().size() == 1
                        && reopened.bookmarks().first().position == later,
                "Removing the displayed bookmark removed the later mark");
    }
    renderingMode::setBuildQuietMilliseconds(quietMilliseconds);
    renderingMode::setOverride(0);
}

// Adds a bookmark on the first page of a generated book and reopens the list.
Bookmark reopenedBookmark(const QByteArray &body, const QByteArray &chapter)
{
    QTemporaryDir directory, annotations;
    require(directory.isValid() && annotations.isValid(), "Cannot create bookmark text fixture");
    auto files = test::columnPairsBook(1, 1);
    files["first.xhtml"] = test::publisherHtml(body);
    files["toc.ncx"].replace("<text>First</text>", "<text>" + chapter + "</text>");
    require(test::writeBook(directory.path(), "text.epub", files),
            "Cannot write bookmark text fixture");
    const auto path = directory.filePath("text.epub");
    const auto identity = QUrl::fromLocalFile(path).toString();
    ReaderSession reader(test::readerFonts(), test::readerPlaceholder());
    auto lease = std::make_shared<SourceLease>();
    bool ready = false;
    OpenRequest request{
        identity, path, { 600, 800 }, {}, {}, lease, localResourceFactory(path, lease)
    };
    request.appearanceDefaults = { { "font_pixels", 16 } };
    reader.open(std::move(request), [&](OpeningResult result) {
        require(result.ready(), "Cannot open bookmark text fixture");
        ready = true;
    });
    waitUntil([&] { return ready && !reader.busy() && !reader.preparingNeighbours(); });
    const auto layout = [&] {
        return bookmarkLayoutKey(reader.pages(), reader.state(), { 600, 800 });
    };
    BookmarkSession bookmarks(reader, layout, annotations.path(), identity, reader.sourceHash(),
                              reader.title());
    waitUntil([&] { return bookmarks.sync(); });
    require(bookmarks.toggle(reader.page()) == BookmarkSession::Toggle::Adding,
            "Cannot add the text bookmark");
    drain(reader);
    bookmarks.flush();
    BookmarkStore reopened(annotations.path(), identity, reader.sourceHash(), reader.title());
    require(reopened.load(), "A saved text bookmark stopped the list from loading");
    require(reopened.bookmarks().size() == 1, "The text bookmark is missing after reopening");
    return reopened.bookmarks().first();
}

void bookmarkTextLimits()
{
    // An emoji takes two UTF-16 units. With and without the letter, one of the
    // excerpts reaches its limit in the middle of an emoji.
    for (const QByteArray start : { "", "A" }) {
        const auto cut = reopenedBookmark(
                "<p>" + start + QByteArray("\xf0\x9f\x98\x80").repeated(150) + "</p>", "First");
        require(cut.excerpt.size() > 190 && QString::fromUtf8(cut.excerpt.toUtf8()) == cut.excerpt
                        && !cut.excerpt.contains(QChar::ReplacementCharacter)
                        && !cut.excerpt.endsWith(QLatin1Char('?')),
                "The excerpt kept half an emoji");
    }
    // Storage accepts chapter titles up to 512 characters.
    const auto titled = reopenedBookmark("<p>Text</p>", QByteArray("Title ").repeated(100));
    require(titled.chapter == QStringLiteral("Title ").repeated(100).left(512),
            "The bookmark lost its long chapter title");
}
} // namespace

// Checks bookmark editing, merging, reflow and reopening on the JSON and SQLite backends, including failed writes.
int main(int argc, char **argv)
{
    const bool sqlite = argc == 3 && QByteArray(argv[2]) == "--sqlite";
    qputenv("KOBALT_ANNOTATIONS_SQLITE", sqlite ? "1" : "0");
    QGuiApplication app(argc, argv);
    require(argc == 2 || sqlite, "Expected a synthetic EPUB and optional SQLite variant");
    BookmarkChapterTitles titles({ { "Forward reference", {}, 8 },
                                   { "First", {}, 2 },
                                   { "Section", {}, 5 },
                                   { "Subsection", {}, 5 },
                                   { "Unresolved", {}, -1 },
                                   { "Last", {}, 10 } });
    require(titles.title(-1, "Stored") == "Stored" && titles.title(12, {}) == "Last"
                    && titles.title(9, {}) == "Subsection" && titles.title(5, {}) == "Subsection"
                    && titles.title(4, {}) == "First" && titles.title(1, "Stored") == "Stored",
            "Bookmark titles must follow contents order and retain the stored title without a match");
    const auto path = QString::fromLocal8Bit(argv[1]);
    native::ResourceServer server;
    require(server.open(path, [path] { return native::openPlainArchive(path); }),
            "Cannot open synthetic publication");
    QTemporaryDir annotations;
    require(annotations.isValid(), "Cannot create annotation directory");
    // Run inside the event loop, so quitting stops the engine worker as the
    // application does.
    qt::later(0, &app, [&] {
        const auto requested = renderingMode::effective(renderingMode::Mode::Hybrid);
        bookmarkAcrossSliceSwitch();
        bookmarkAfterPreparation();
        bookmarkTextLimits();
        if (sqlite)
            twoColumnAnnotationPages();
        // The fixtures above select their own modes. Restore the mode chosen by CTest.
        renderingMode::setOverride(-1);
        auto owned =
                std::make_unique<ReaderSession>(test::readerFonts(), test::readerPlaceholder());
        auto &model = *owned;
        auto lease = std::make_shared<SourceLease>();
        bool ready = false;
        model.open({ "file:///bookmark-session.epub",
                     path,
                     QSize(758, 900),
                     {},
                     {},
                     lease,
                     nativeResourceFactory(path, server.port(), lease) },
                   [&](const OpeningResult &result) {
                       require(result.ready(), qPrintable(openingMessage(result)));
                       ready = true;
                   });
        waitUntil([&] { return ready && !model.busy(); });
        require(model.state().contains("book_fraction")
                                == (requested != renderingMode::Mode::Accurate)
                        && renderingMode::countsInBackground()
                                == (requested == renderingMode::Mode::Hybrid),
                "Bookmark session did not open in the requested rendering mode");
        // Use the largest supported size so the later reflow can merge bookmarks.
        require(model.style(maximumFontPixels(), 120),
                "Cannot set the initial bookmark fixture size");
        waitUntil([&] { return !model.busy(); });
        require(model.pages() > 4, "The synthetic book is too short");
        const QSize pageArea(758, 900);
        const auto originalState = model.state();
        const auto originalKey = bookmarkLayoutKey(model.pages(), originalState, pageArea);
        bookmarkLayoutKeyInputs(originalState, model.pages(), pageArea);
        {
            QTemporaryDir emptyRoot;
            require(emptyRoot.isValid(), "Cannot create immediate-bookmark fixture");
            BookmarkSession empty(
                    model,
                    [&] { return bookmarkLayoutKey(model.pages(), model.state(), pageArea); },
                    emptyRoot.path(), "immediate-bookmark", model.sourceHash(), model.title());
            require(empty.available() && empty.writable(),
                    "Immediate bookmark storage is unavailable");
            require(empty.sync() && empty.resolved(),
                    "An empty bookmark list deferred its ready layout");
            bool added = false;
            empty.added = [&] { added = true; };
            require(empty.toggle(model.page()) == BookmarkSession::Toggle::Adding,
                    "The first bookmark after resolving an empty layout was refused");
            waitUntil([&] { return added; });
        }
        for (const auto *field :
             { "top_margin_pixels", "bottom_margin_pixels", "weight_steps", "bold_reading" }) {
            auto changed = originalState;
            changed[field] = QByteArray(field) == "bold_reading"
                    ? QJsonValue(QStringLiteral("bold"))
                    : QJsonValue(40);
            require(bookmarkLayoutKey(model.pages(), changed, pageArea) != originalKey,
                    "A pagination setting reused the bookmark layout key");
        }
        require(bookmarkLayoutKey(model.pages(), originalState, QSize(758, 899)) != originalKey,
                "A viewport height change reused the bookmark layout key");
        QTemporaryDir diagnostics;
        require(diagnostics.isValid(), "Cannot create bookmark diagnostics folder");
        initializeDiagnostics(diagnostics.path());
        {
            QTemporaryDir root;
            const QString identity = "duplicate-bookmarks";
            const auto position = model.state().value("position").toString();
            BookmarkStore seed(root.path(), identity, model.sourceHash(), model.title());
            const Bookmark first{ position, "Chapter", "First", QDateTime::currentDateTimeUtc() };
            const Bookmark second{ position, "Chapter", "Second", first.created };
            seed.setBookmarks({ first, second });
            require(seed.save(), "Cannot seed duplicate bookmarks");
            BookmarkSession marks(
                    model, [&] { return originalKey; }, root.path(), identity, model.sourceHash(),
                    model.title());
            marks.syncPolicy.syncBookmarks = true;
            waitUntil([&] { return marks.sync(); });
            require(marks.bookmarks().size() == 2, "Duplicate bookmarks were merged");
            const auto kept = marks.bookmarks().first();
            const auto id = marks.bookmarks().last().localId;
            require(!id.isEmpty() && !kept.localId.isEmpty() && id != kept.localId,
                    "Duplicate bookmarks have no distinct edit targets");
            require(marks.setPin(id, "Glossary", "star") && marks.bookmarks().first() == kept
                            && marks.bookmarks().last().pinned(),
                    "Pin edited the wrong duplicate");
            require(marks.setPin(id, {}, {}) && !marks.bookmarks().last().pinned()
                            && marks.bookmarks().last().name == "Glossary",
                    "Unpin lost the selected bookmark name");
            require(marks.remove(id) && marks.bookmarks().size() == 1
                            && marks.bookmarks().first().localId == kept.localId
                            && !marks.remove(id) && !marks.setPin(id, "Stale", "star"),
                    "Removal or a stale action changed another bookmark at the same position");
            waitUntil([&] { return !marks.saving(); });
            require(seed.load() && seed.bookmarks() == QVector<Bookmark>{ kept },
                    "Wrong duplicate survived on disk");
        }
        if (sqlite) {
            QTemporaryDir root;
            const QString identity = "sqlite-bookmark-import";
            const auto position = model.state().value("position").toString();
            BookmarkStore seed(root.path(), identity, model.sourceHash(), model.title());
            const Bookmark local{ position, "Chapter", "Local", QDateTime::currentDateTimeUtc() };
            const Bookmark remote{ "/body/p[2]/text().0", "Chapter", "Remote", local.created };
            seed.setBookmarks({ local });
            require(seed.save(), "Cannot seed bookmark import fixture");
            BookmarkSession marks(
                    model, [] { return QStringLiteral("import"); }, root.path(), identity,
                    model.sourceHash(), model.title());
            const AnnotationBook book{ root.path(), identity, model.title(),
                                       BookmarkStore::bookKey(identity, model.sourceHash()),
                                       model.sourceHash() };
            const AnnotationPairings changes{
                { "crosspoint", QString(64, '1') },
                { { "bremote", QJsonObject{ { "position", remote.position } } } }
            };
            for (bool retry : { false, true }) {
                {
                    SqliteSessionWriteFailure blocked(root.path(), 0);
                    require(marks.applySync({ marks.bookmarks().first(), remote }, changes),
                            "Cannot start bookmark import");
                    waitUntil([&] { return !marks.saving(); });
                    require(marks.hasFailedSave() && marks.bookmarks().size() == 1,
                            "Failed bookmark import did not roll back");
                }
                if (retry)
                    require(marks.retryFailedSave(), "Cannot retry bookmark import");
                else
                    require(marks.setPin(marks.bookmarks().first().localId, "Local", "star"),
                            "Cannot edit after failed bookmark import");
                waitUntil([&] { return !marks.saving(); });
                QJsonObject state;
                require(!marks.hasFailedSave() && marks.bookmarks().contains(remote) == retry
                                && AnnotationDatabase::exchangeState(book, changes.scope, &state,
                                                                     false)
                                && state == (retry ? changes.rows : QJsonObject{}),
                        "Bookmark pairing committed without its imported row or was lost on retry");
            }
        }
        if (sqlite) {
            QTemporaryDir damagedRoot;
            const QString identity = "sqlite-damaged-book";
            const auto position = model.state().value("position").toString();
            BookmarkStore seed(damagedRoot.path(), identity, model.sourceHash(), model.title());
            seed.setBookmarks(
                    { { position, "Chapter", "Saved passage", QDateTime::currentDateTimeUtc() } });
            require(seed.save(), "Cannot seed malformed SQLite bookmark");
            require(storage::profileTransaction(
                            damagedRoot.path(),
                            [](QSqlDatabase &db) {
                                QSqlQuery query(db);
                                return query.exec("UPDATE entries SET start='' WHERE kind=0");
                            }),
                    "Cannot damage SQLite bookmark");
            {
                BookmarkSession damaged(
                        model, [&] { return originalKey; }, damagedRoot.path(), identity,
                        model.sourceHash(), model.title());
                require(damaged.available() && !damaged.writable() && !damaged.error().isEmpty(),
                        "Malformed SQLite bookmark remained writable");
                int failures = 0;
                damaged.failed = [&] { ++failures; };
                require(!damaged.sync()
                                && damaged.toggle(model.page()) == BookmarkSession::Toggle::Refused
                                && failures == 1,
                        "Malformed SQLite bookmark accepted an edit");
                require(storage::profileTransaction(
                                damagedRoot.path(),
                                [](QSqlDatabase &db) {
                                    QSqlQuery query(db);
                                    return query.exec("SELECT start FROM entries WHERE kind=0")
                                            && query.next() && query.value(0).toString().isEmpty();
                                }),
                        "Failed load removed the damaged SQLite row");
            }
            require(storage::profileTransaction(
                            damagedRoot.path(),
                            [&](QSqlDatabase &db) {
                                QSqlQuery query(db);
                                query.prepare("UPDATE entries SET start=? WHERE kind=0");
                                query.addBindValue(position);
                                return query.exec();
                            }),
                    "Cannot repair SQLite bookmark fixture");
            BookmarkSession repaired(
                    model, [&] { return originalKey; }, damagedRoot.path(), identity,
                    model.sourceHash(), model.title());
            require(repaired.writable() && repaired.bookmarks().size() == 1
                            && repaired.bookmarks().first().position == position,
                    "Reopened SQLite session did not recover after repair");
        }
        for (const auto &original : { QByteArray("damaged but recoverable"),
                                      QByteArray(BookmarkStore::maxFileBytes + 1, 'x') }) {
            if (sqlite)
                continue; // These are damaged legacy JSON files.
            QTemporaryDir failedRoot;
            BookmarkStore store(failedRoot.path(), "file:///private-book.epub", model.sourceHash(),
                                model.title());
            require(QDir().mkpath(store.folder()), "Cannot create failed-load folder");
            const auto path = store.folder() + "/bookmarks.json";
            QFile file(path);
            require(file.open(QIODevice::WriteOnly) && file.write(original) == original.size(),
                    "Cannot write failed-load fixture");
            file.close();
            BookmarkSession failedLoad(
                    model, [] { return QStringLiteral("failed-load"); }, failedRoot.path(),
                    "file:///private-book.epub", model.sourceHash(), model.title());
            int failed = 0, added = 0;
            failedLoad.failed = [&] { ++failed; };
            failedLoad.added = [&] { ++added; };
            require(failedLoad.available() && !failedLoad.writable()
                            && !failedLoad.error().isEmpty(),
                    "Failed load has no usable error state");
            require(!failedLoad.sync()
                            && failedLoad.toggle(model.page()) == BookmarkSession::Toggle::Refused,
                    "A failed load accepted an edit");
            drain(model);
            require(failed == 1 && added == 0 && failedLoad.bookmarks().isEmpty()
                            && read(path) == original,
                    "Editing after a failed load changed the saved bytes or announced success");
            flushDiagnostics();
            const auto events = read(diagnostics.path() + "/events.jsonl");
            require(!events.contains(failedRoot.path().toUtf8())
                            && !events.contains("private-book.epub")
                            && !events.contains("/bookmarks.json"),
                    "Bookmark load diagnostics disclosed a private path");
        }
        // Obstruct each output after loading. Adds, removals and automatic
        // merges must leave both the current list and saved list unchanged.
        const QStringList outputs =
                sqlite ? QStringList{ "database" } : QStringList{ "bookmarks.json", "book.json" };
        for (const auto &blockedName : outputs) {
            QTemporaryDir failedRoot;
            const auto position = model.state().value("position").toString();
            BookmarkStore store(failedRoot.path(), "file:///private-book.epub", model.sourceHash(),
                                model.title());
            const QVector<Bookmark> original{
                { position, "Chapter", "First words",
                  QDateTime::fromString("2026-09-20T10:00:00Z", Qt::ISODate).toUTC() }
            };
            store.setBookmarks(original);
            require(store.save(), "Cannot save failure fixture");
            const auto marksPath = store.folder() + "/bookmarks.json";
            const auto originalBytes = sqlite ? QByteArray() : read(marksPath);
            const auto blockedPath = store.folder() + '/' + blockedName;
            BookmarkSession failedSave(
                    model, [] { return QStringLiteral("failed-save"); }, failedRoot.path(),
                    "file:///private-book.epub", model.sourceHash(), model.title());
            waitUntil([&] { return failedSave.sync(); });
            const auto originalPages = failedSave.pages();
            std::unique_ptr<SqliteSessionWriteFailure> blocked;
            if (sqlite)
                blocked = std::make_unique<SqliteSessionWriteFailure>(failedRoot.path(), 0);
            else
                require(QFile::rename(blockedPath, blockedPath + ".saved")
                                && QDir().mkdir(blockedPath),
                        "Cannot obstruct bookmark save");
            int failed = 0, added = 0;
            failedSave.failed = [&] { ++failed; };
            failedSave.added = [&] { ++added; };
            // Edits show at once. A failed save returns to the saved list.
            require(failedSave.remove(failedSave.bookmarks().first().localId)
                            && failedSave.bookmarks().isEmpty(),
                    "A removal did not show at once");
            waitUntil([&] { return failed == 1; });
            require(failedSave.bookmarks() == original && failedSave.pages() == originalPages,
                    "A failed removal kept its change in memory");
            require(failedSave.toggle(model.page()) == BookmarkSession::Toggle::Removed,
                    "Cannot start toggle removal");
            waitUntil([&] { return failed == 2; });
            require(failedSave.bookmarks() == original && failedSave.pages() == originalPages,
                    "A failed toggle removal kept its change in memory");
            require(model.go(1), "Cannot turn for failed-add fixture");
            waitUntil([&] { return !model.busy(); });
            require(failedSave.toggle(model.page()) == BookmarkSession::Toggle::Adding,
                    "Cannot start failed add");
            waitUntil([&] { return failed == 3; });
            require(added == 1 && failedSave.bookmarks() == original
                            && failedSave.pages() == originalPages && !failedSave.error().isEmpty(),
                    "A failed add kept its change in memory or hid the error");
            if (sqlite)
                blocked.reset();
            else {
                require(QDir().rmdir(blockedPath)
                                && QFile::rename(blockedPath + ".saved", blockedPath),
                        "Cannot restore bookmark output");
                require(read(marksPath) == originalBytes,
                        "A failed edit changed persisted bookmarks");
            }
            BookmarkStore persisted(failedRoot.path(), "file:///private-book.epub",
                                    model.sourceHash(), model.title());
            require(persisted.load() && persisted.bookmarks() == original,
                    "Failed edits changed persisted bookmark records");
            require(failedSave.toggle(model.page()) == BookmarkSession::Toggle::Adding,
                    "Cannot retry failed add");
            waitUntil([&] { return added == 2 && !failedSave.saving(); });
            require(failedSave.error().isEmpty() && failedSave.bookmarks().size() == 2,
                    "A successful retry kept the save error");
            flushDiagnostics();
            const auto events = read(diagnostics.path() + "/events.jsonl");
            require(!events.contains(failedRoot.path().toUtf8())
                            && !events.contains("/bookmarks.json")
                            && !events.contains("private-book.epub"),
                    "Bookmark save diagnostics disclosed a private path");
            require(model.go(0), "Cannot return after failed-save checks");
            waitUntil([&] { return !model.busy(); });
        }
        {
            QTemporaryDir failedRoot;
            const auto position = model.state().value("position").toString();
            BookmarkStore store(failedRoot.path(), "file:///merge.epub", model.sourceHash(),
                                model.title());
            const QVector<Bookmark> original{
                { position, "Chapter", "First",
                  QDateTime::fromString("2026-09-20T10:00:00Z", Qt::ISODate).toUTC() },
                { position, "Chapter", "Second",
                  QDateTime::fromString("2026-09-20T10:00:00Z", Qt::ISODate).toUTC() }
            };
            store.setBookmarks(original);
            require(store.save(), "Cannot save failed-merge fixture");
            const auto path = store.folder() + "/bookmarks.json";
            const auto originalBytes = sqlite ? QByteArray() : read(path);
            BookmarkSession failedMerge(
                    model, [] { return QStringLiteral("failed-merge"); }, failedRoot.path(),
                    "file:///merge.epub", model.sourceHash(), model.title());
            std::unique_ptr<SqliteSessionWriteFailure> blocked;
            if (sqlite)
                blocked = std::make_unique<SqliteSessionWriteFailure>(failedRoot.path(), 0);
            else
                require(QFile::rename(path, path + ".saved") && QDir().mkdir(path),
                        "Cannot obstruct merged bookmarks");
            int failed = 0;
            failedMerge.failed = [&] { ++failed; };
            require(!failedMerge.sync(), "A merge reused unresolved pages");
            waitUntil([&] { return failed == 1; });
            require(failedMerge.sync() && failedMerge.bookmarks() == original
                            && failedMerge.pages() == QVector<int>({ 0, 0 }),
                    "A failed merge changed the list or lost its page pairing");
            const auto restored = failedMerge.locations();
            require(restored.pages == failedMerge.pages()
                            && restored.bookPages
                                    == QVector<int>(
                                            { failedMerge.bookPage(0), failedMerge.bookPage(1) }),
                    "A failed merge lost one of the bookmark list entries");
            drain(model);
            require(failed == 1, "A failed merge kept retrying without another edit");
            if (sqlite)
                blocked.reset();
            else
                require(QDir().rmdir(path) && QFile::rename(path + ".saved", path)
                                && read(path) == originalBytes,
                        "A failed merge changed persisted bookmarks");
            BookmarkStore persisted(failedRoot.path(), "file:///merge.epub", model.sourceHash(),
                                    model.title());
            require(persisted.load() && persisted.bookmarks() == original,
                    "Failed merge changed persisted bookmark records");
        }

        // The window's layout key. Changing it asks the session to look pages up
        // again; the engine layout itself stays the same.
        QString layout = originalKey;
        auto session = std::make_unique<BookmarkSession>(
                model, [&] { return layout; }, annotations.path(), "file:///bookmark-session.epub",
                model.sourceHash(), model.title());
        require(session->available(), "A sideloaded book has no bookmark folder");
        int changed = 0, added = 0;
        session->changed = [&] { ++changed; };
        session->added = [&] { ++added; };
        const auto resolve = [&] { waitUntil([&] { return session->sync(); }); };
        resolve();
        for (int page : { 1, 3 }) {
            require(model.go(page), "Cannot turn to a bookmark page");
            waitUntil([&] { return !model.busy(); });
            const int before = added;
            require(session->toggle(page) == BookmarkSession::Toggle::Adding,
                    "Adding a bookmark was refused");
            waitUntil([&] { return added > before; });
        }
        require(session->bookmarks().size() == 2 && session->marked(1) && session->marked(3),
                "Two bookmarks were not added");
        layout = "navigation-during-lookup";
        const int beforeLookup = changed;
        require(!session->sync() && !session->sync(),
                "A new bookmark layout resolved synchronously");
        require(session->toggle(model.page()) == BookmarkSession::Toggle::Refused
                        && session->bookmarks().size() == 2,
                "A tap changed bookmarks before their pages were known");
        require(model.go(2), "Cannot turn during bookmark lookup");
        waitUntil([&] { return !model.busy(); });
        drain(model);
        require(session->resolved() && session->resolvedPages() == QVector<int>({ 1, 3 })
                        && changed == beforeLookup + 1,
                "A page turn discarded or repeated an otherwise valid bookmark lookup");

        // Two taps on one page before the engine answers add one bookmark.
        require(model.go(2), "Cannot turn to page 2");
        waitUntil([&] { return !model.busy(); });
        const int beforeDouble = added;
        require(session->toggle(2) == BookmarkSession::Toggle::Adding
                        && session->toggle(2) == BookmarkSession::Toggle::Adding,
                "A second tap during an add was refused or removed");
        drain(model);
        require(added == beforeDouble + 1 && session->bookmarks().size() == 3
                        && session->pages().count(2) == 1,
                "Two taps added two bookmarks on one page");
        require(session->toggle(2) == BookmarkSession::Toggle::Removed
                        && session->bookmarks().size() == 2,
                "Cannot remove the page 2 bookmark");

        // A bookmark removed while pages are looked up for a new layout must not
        // be matched to the old reply. Both happen in one GUI turn.
        auto changedState = originalState;
        changedState["top_margin_pixels"] = model.topMargin() + 1;
        layout = bookmarkLayoutKey(model.pages(), changedState, pageArea);
        const auto removed = session->bookmarks().first();
        require(!session->sync(), "A new layout reused old pages");
        require(session->remove(removed.localId), "The bookmark was not removed");
        drain(model);
        resolve();
        require(session->bookmarks().size() == 1 && session->pages().size() == 1,
                "Pages and bookmarks lost their pairing");
        require(!session->marked(1) && session->marked(3),
                "An old reply marked the removed bookmark's page");
        require(session->pageOf(removed.position) == -1 && session->page(0) == 3,
                "The remaining bookmark lost its page");

        // Bookmarks that come to share a page merge. Removing one of them while
        // the merge waits for the engine must not stop the others merging.
        require(session->remove(session->bookmarks().first().localId),
                "Cannot clear the earlier bookmark");
        // The middle of the opening slice fits on page zero after reflow.
        // Use the last five pages of that slice to keep page zero free for the add.
        const int first =
                model.state().contains("book_fraction") ? model.pages() - 5 : model.pages() / 2;
        for (int page = first; page < first + 5; ++page) {
            require(model.go(page), "Cannot turn to a bookmark page");
            waitUntil([&] { return !model.busy(); });
            const int before = added;
            require(session->toggle(page) == BookmarkSession::Toggle::Adding,
                    "Adding a bookmark was refused");
            waitUntil([&] { return added > before; });
        }
        require(session->bookmarks().size() == 5, "Five bookmarks were not added");
        // The smallest text fits several of those pages on one. Five pages then
        // span at most two, so one page holds at least three bookmarks.
        // Page 0 has no bookmark. The merge below adds one there too.
        require(model.go(0), "Cannot return to the first page");
        waitUntil([&] { return !model.busy(); });
        const auto beforeBeautifier = session->bookmarks();
        for (bool enabled : { true, false }) {
            model.editAppearance(appearance::Patch({ { "beautifier_initials", enabled },
                                                     { "beautifier_spacing", enabled },
                                                     { "beautifier_indent", enabled } }));
            waitUntil([&] { return !model.busy(); });
            for (const auto *key :
                 { "beautifier_initials", "beautifier_spacing", "beautifier_indent" })
                require(model.state().value(key) == QJsonValue(enabled),
                        "Cannot toggle beautifier with bookmarks");
            waitUntil([&] {
                session->sync();
                return session->resolved();
            });
            require(session->bookmarks().size() == beforeBeautifier.size(),
                    "Beautifier lost bookmarks");
            for (int i = 0; i < beforeBeautifier.size(); ++i)
                require(session->bookmarks()[i].position == beforeBeautifier[i].position
                                && session->page(i) >= 0,
                        "Beautifier changed a bookmark anchor");
        }
        const int pagesBefore = model.pages();
        BookmarkLayoutKeyCache reflowCache;
        const auto beforeReflow = reflowCache.key(model.pages(), model.state(), pageArea);
        const auto revision = model.layoutRevision();
        require(model.style(minimumFontPixels(), 100), "Cannot change the text size");
        waitUntil([&] { return !model.busy(); });
        const auto afterReflow = reflowCache.key(model.pages(), model.state(), pageArea);
        require(model.layoutRevision() != revision && afterReflow != beforeReflow
                        && afterReflow == bookmarkLayoutKey(model.pages(), model.state(), pageArea),
                "Text size reflow kept a stale bookmark layout key");
        require(model.pages() < pagesBefore / 3,
                "The smallest size does not merge enough bookmark pages");
        {
            QTemporaryDir cancelledAnnotations;
            require(cancelledAnnotations.isValid(), "Cannot create cancelled merge annotations");
            BookmarkStore store(cancelledAnnotations.path(), "file:///bookmark-session.epub",
                                model.sourceHash(), model.title());
            store.setBookmarks(session->bookmarks());
            require(store.save(), "Cannot save bookmarks for the cancelled merge");
            BookmarkSession cancelled(
                    model, [&] { return QStringLiteral("smallest"); }, cancelledAnnotations.path(),
                    "file:///bookmark-session.epub", model.sourceHash(), model.title());
            bool turnedDuringMerge = false;
            cancelled.changed = [&] {
                if (turnedDuringMerge || !cancelled.resolved())
                    return;
                QSet<int> pages;
                for (int page : cancelled.pages())
                    pages.insert(page);
                require(pages.size() < cancelled.pages().size(),
                        "The cancelled merge needs bookmarks sharing a page");
                // Merge summaries are queued before this callback. A page turn
                // must keep them valid because their source layout is unchanged.
                turnedDuringMerge = true;
                require(model.go(1), "Cannot turn during the bookmark merge");
            };
            require(!cancelled.sync(), "The cancelled merge reused known pages");
            waitUntil([&] { return turnedDuringMerge && !model.busy(); });
            drain(model);
            require(cancelled.resolved(),
                    "A page turn forced another bookmark lookup after merging");
            QSet<int> seen;
            for (int page : cancelled.pages()) {
                require(page >= 0 && !seen.contains(page), "A page turn left bookmarks unmerged");
                seen.insert(page);
            }
            require(cancelled.bookmarks().size() == cancelled.pages().size(),
                    "Merge lost bookmark page pairing");
        }
        require(model.go(0), "Cannot return after the cancelled bookmark merge");
        waitUntil([&] { return !model.busy(); });
        layout = "smallest";
        bool removedDuringMerge = false, addingDuringMerge = false;
        // Known pages must pair with the list whenever an add finishes.
        session->added = [&] {
            ++added;
            require(session->pages().isEmpty()
                            || session->bookmarks().size() == session->pages().size(),
                    "An add finished with pages that do not pair with the list");
            require(!session->resolved() || !session->pages().isEmpty(), "Known pages are missing");
        };
        session->changed = [&] {
            ++changed;
            if (removedDuringMerge || !session->resolved())
                return;
            // The lookup has finished and the merge is waiting for the engine.
            // Remove one of the shared bookmarks, and start an add that the
            // engine answers after the merge.
            QMap<int, int> counts;
            for (int page : session->pages())
                ++counts[page];
            for (int i = 0; i < session->pages().size(); ++i) {
                if (counts.value(session->pages()[i]) < 3)
                    continue;
                require(session->remove(session->bookmarks()[i].localId),
                        "Cannot remove a bookmark during the merge");
                removedDuringMerge = true;
                break;
            }
            require(removedDuringMerge, "No page holds three bookmarks at the smallest size");
            require(model.page() == 0 && !session->marked(0),
                    "The first page is not free for an add");
            addingDuringMerge = session->toggle(0) == BookmarkSession::Toggle::Adding;
        };
        resolve();
        require(removedDuringMerge && addingDuringMerge,
                "The lookup did not finish before the merge");
        drain(model);
        resolve();
        drain(model);
        resolve();
        QSet<int> seen;
        for (int page : session->pages()) {
            require(page >= 0 && !seen.contains(page), "Bookmarks on one page were left unmerged");
            seen.insert(page);
        }
        require(session->bookmarks().size() == session->pages().size()
                        && session->bookmarks().size() <= 3,
                "The merge lost or kept bookmarks");
        require(session->marked(0), "The add during the merge was lost");
        session->changed = [&] { ++changed; };
        session->added = [&] { ++added; };

        // A session destroyed while its lookup is pending drops the reply.
        session->flush();
        const auto beforeClose = session->bookmarks();
        layout = "third";
        require(!session->sync(), "A new layout reused old pages");
        session.reset();
        drain(model);
        if (sqlite) {
            storage::closeProfile();
            auto reopened = std::make_unique<BookmarkSession>(
                    model, [&] { return layout; }, annotations.path(),
                    "file:///bookmark-session.epub", model.sourceHash(), model.title());
            require(reopened->bookmarks().size() == beforeClose.size(),
                    "Closing SQLite lost bookmarks");
            for (int i = 0; i < beforeClose.size(); ++i)
                require(bookmarkJson(reopened->bookmarks()[i]) == bookmarkJson(beforeClose[i]),
                        "Reopening SQLite changed a bookmark");
            waitUntil([&] { return reopened->sync(); });
            require(!reopened->bookmarks().isEmpty()
                            && reopened->remove(reopened->bookmarks().first().localId),
                    "Cannot edit before closing SQLite bookmark session");
            const auto expected = reopened->bookmarks();
            reopened.reset(); // Do not wait for the async save's GUI reply.
            storage::closeProfile();
            BookmarkStore verified(annotations.path(), "file:///bookmark-session.epub",
                                   model.sourceHash(), model.title());
            require(verified.load() && verified.bookmarks() == expected,
                    "Closing SQLite dropped the last bookmark edit");
        }

        lease->revoke();
        owned.reset();
        ReaderSession::drain([&] { app.quit(); });
    });
    const int result = app.exec();
    std::puts(
            "PASS: bookmark pages follow list changes, merges survive removals, and pending replies outlive no session");
    if (result || sqlite)
        return result;
    return sqliteSessionVariant(path);
}
