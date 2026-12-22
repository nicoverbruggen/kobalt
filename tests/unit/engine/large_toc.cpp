#include <QDir>
#include <QFileInfo>
#include "engine/blaze/adapter/engine_document.h"
#include "engine/blaze/adapter/stop_point.h"
#include "platform/api/position_codec.h"
#include "reading/opening_job.h"
#include "book_fixtures.h"
#include "check.h"
#include "reader_inputs.h"
#include "reader_source_index_probe.h"
#include "support/qt_compat.h"
#include <QCryptographicHash>
#include <QGuiApplication>
#include <QTemporaryDir>

using namespace kobalt;

// Exercise gaps, mixed tags, backward jumps and duplicate targets in a long sibling list.
static void checkChapterPaths()
{
    auto book = test::songbook(80);
    book["songs.xhtml"].replace("<p id='song", "<hr/><p id='song");
    book["songs.xhtml"].replace("<body>", "<body><h2 id='heading'>Songs</h2>");
    auto &toc = book["toc.ncx"];
    for (int i : { 6, 8, 10 }) {
        const auto number = QByteArray::number(i);
        const auto target = "<p id='song" + number + "'>";
        book["songs.xhtml"].replace(target, "<h2 id='title" + number + "'>Title</h2>" + target);
        toc.replace("#song" + number + "'", "#title" + number + "'");
    }
    toc.replace("#song2'", "#song10'");
    toc.replace("#song4'", "#song3'");
    toc.replace("#song5'", "#heading'");
    QTemporaryDir directory;
    require(test::writeBook(directory.path(), "mixed.epub", book), "Cannot write mixed songbook");
    QFile file(directory.filePath("mixed.epub"));
    require(file.open(QIODevice::ReadOnly), "Cannot read mixed songbook");
    EngineDocument model(test::readerFonts());
    QString error;
    require(model.open(file.readAll(), QSize(600, 800), {}, &error), qPrintable(error));
    const auto links = model.chapters();
    auto *view = static_cast<LVDocView *>(
            const_cast<void *>(ReaderSourceIndexProbe::currentView(model)));
    auto *group = view->getDocument()->getToc()->getChild(0);
    require(links.size() == 80 && group && group->getChildCount() == 9, "Missing mixed entries");
    for (int i = 0; i < 10; ++i) {
        auto pointer = (i ? group->getChild(i - 1) : group)->getXPointer();
        require(!pointer.isNull()
                        && ReaderSourceIndexProbe::cre(links[i].position) == pointer.toString(),
                "Batched chapter path differs from the individual path");
    }
    if (!model.partOfBook())
        return;

    // A native graph can share all destinations or diverge only at the end.
    while (model.refinePageEstimate()) { }
    auto graph = links;
    graph.last().words = 37;
    graph.last().title = "Graph end";
    model.setChapters(links, graph);
    ReaderFrame frame;
    captureChapters(frame, model);
    require(frame.chapters.last().page > frame.chapters.first().page
                    && frame.chapterGraph.last().page == frame.chapters.last().page
                    && frame.chapterGraph.last().words == 37
                    && frame.chapterGraph.last().title == "Graph end",
            "The graph lost its own metadata or a shared page");
    graph.last().position = links.first().position;
    model.setChapters(links, graph);
    captureChapters(frame, model);
    require(frame.chapterGraph.last().page == frame.chapters.first().page
                    && frame.chapterGraph.last().page != frame.chapters.last().page,
            "The graph reused a page for a different destination");

    require(model.prepareFullDocument({}) == Engine::FullDocument::Ready
                    && model.setChapterMode(false, {}, {}),
            "Cannot adopt a songbook with native destinations");
#ifdef KOBLAZE_CANCEL_CHECK
    // Adopt immediately, without an idle turn to finish the native indexes.
    try {
        const StopCheck check([] { return false; });
        const auto whole = model.chapters();
        const auto wholeGraph = model.chapterGraph();
        require(whole.size() == links.size() && wholeGraph.size() == graph.size()
                        && wholeGraph.last().page == whole.first().page
                        && wholeGraph.last().words == 37,
                "The whole book lost native destinations or word counts");
    } catch (const KoblazeRenderCancelled &) {
        require(false, "Adoption left native indexing on the first turn");
    }
#endif
}

#ifdef KOBLAZE_CANCEL_CHECK
static void checkInterruptedIndex(EngineDocument &model, const QVector<ChapterLink> &links)
{
    const auto interrupt = [&] {
        int checks = 0;
        try {
            const StopCheck check([&] { return ++checks < 8; });
            model.chapters();
        } catch (const KoblazeRenderCancelled &) {
            return;
        }
        require(false, "A long contents pass did not check for waiting work");
    };

    auto native = links;
    native.last().title = "Native title";
    model.setChapters(native, {});
    interrupt();
    model.setChapters({}, {});
    require(model.chapters().constData() == links.constData(),
            "An interrupted native index displaced the complete EPUB index");
    model.setChapters(native, {});
    require(model.chapters() == native, "Retry lost native destinations");
    model.setChapters({}, {});
    interrupt();
    require(model.chapters() == links, "Retry accepted a partial EPUB index");
}
#endif

// Checks total TOC boundaries, hierarchy, exact titles and layout/cache refresh.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    checkChapterPaths();
    for (int count : { 1025, 1023, 1024, 9999, 10000, 10001 }) {
        QTemporaryDir directory;
        require(directory.isValid(), "Cannot create songbook directory");
        require(test::writeBook(directory.path(), "songs.epub", test::songbook(count)),
                "Cannot write songbook");
        QFile file(directory.filePath("songs.epub"));
        require(file.open(QIODevice::ReadOnly), "Cannot read songbook");
        const auto bytes = file.readAll();
        const auto key = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        EngineDocument model(test::readerFonts());
        model.setDocumentCache(directory.filePath("cache"), key, "large-toc", 128 * 1024 * 1024);
        QString error;
        require(model.open(bytes, QSize(600, 800), {}, &error), qPrintable(error));
        const int expected = qMin(count, 10000);
        if (model.partOfBook()) {
            const auto chapterLinks = model.chapters();
            require(chapterLinks.size() == expected, "Chapter layout lost song destinations");
            for (int i = 0; i < expected; ++i)
                require(chapterLinks[i].title == QString("Song %1").arg(i + 1)
                                && chapterLinks[i].depth == (i % 10 == 0 ? 0 : 1)
                                && !chapterLinks[i].position.isEmpty(),
                        "Chapter layout lost a title, destination or hierarchy");
            // A full contents list must not evict bookmarks from the source index.
            if (count == 10000) {
                while (model.refinePageEstimate()) { }
                QStringList positions;
                for (const auto &link : chapterLinks)
                    positions.append(link.position);
                const QVector<int> indices{ 0, 1, count / 2, count - 1 };
                QStringList sample;
                for (int i : indices)
                    sample.append(positions[i]);
                const auto reference = model.bookPages(sample);
                const auto usage = ReaderSourceIndexProbe::usage(model);
                const auto pages = model.bookPages(positions);
                require(pages.size() == count && pages.first() > 0, "Missing song pages");
                for (int i = 0; i < indices.size(); ++i)
                    require(pages[indices[i]] == reference.value(i),
                            "Indexed song page differs from its individual destination");
                require(ReaderSourceIndexProbe::usage(model) == usage,
                        "The contents filled the bookmark index with song destinations");

                int checks = 0;
                require(model.wordCounts([&] { return ++checks < 20; }).total == -1
                                && model.totalWords() == -1,
                        "A cancelled source scan published a partial word count");
                const auto counts = model.wordCounts();
                require(counts.total == 16 * count && counts.chapters.size() == count,
                        "The source scan lost songs across batches");
                for (int i = 0; i < count; ++i)
                    require(counts.chapters[i].firstWord == i * 16
                                    && counts.chapters[i].words == 16,
                            "Wrong source word interval after retry");
                require(model.wordCounts().cached, "Repeated source count missed its cache");
            }
            require(model.prepareFullDocument({}) == Engine::FullDocument::Ready
                            && model.setChapterMode(false, {}, {}),
                    "Cannot adopt the whole songbook for page and cache checks");
        }
        const auto links = model.chapters();
#ifdef KOBLAZE_CANCEL_CHECK
        if (count == 10000)
            checkInterruptedIndex(model, links);
#endif
        {
            // The contents index places every entry itself. The engine's own
            // pass over the same entries would place each of them again.
            auto *view = static_cast<LVDocView *>(
                    const_cast<void *>(ReaderSourceIndexProbe::currentView(model)));
            require(!view->getDocument()->getToc()->hasValidPageNumbers(
                            view->getVisiblePageNumberCount()),
                    "The engine placed the contents entries a second time");
        }
        require(links.size() == expected,
                qPrintable(QString("TOC count %1: got %2, expected %3")
                                   .arg(count)
                                   .arg(links.size())
                                   .arg(expected)));
        for (int i = 0; i < expected; ++i) {
            require(links[i].title == QString("Song %1").arg(i + 1)
                            && links[i].depth == (i % 10 == 0 ? 0 : 1) && links[i].page >= 0
                            && !links[i].position.isEmpty(),
                    "TOC lost a title, destination, hierarchy or stable order");
        }
        for (int i : { 0, 1022, qMin(1024, expected - 1), expected / 2, expected - 1 }) {
            const auto page =
                    ReaderSourceIndexProbe::pages(model, { links[i].position }, false, nullptr);
            require(page.value(0, -1) == links[i].page,
                    "Chapter page differs from the engine's linear page lookup");
            require(model.goTo(links[i].position), "Cannot jump to song");
            require(model.chapterTitle(links[i].position) == links[i].title,
                    "Wrong title at an exact song destination");
            require(model.chapterSelection(model.chapters()).current == i, "Wrong selected song");
            require(model.chapterProgress().title == links[i].title,
                    "Wrong current title, including same-page song starts");
        }
        const auto shared = model.chapters();
        require(shared.constData() == model.chapters().constData(),
                "Repeated chapter reads rebuilt the index");
        require(model.goTo(links[qMin(1024, expected - 1)].position), "Cannot select later song");
        const int page = model.page();
        require(model.go(model.turnTarget(page, -1)) && model.go(model.turnTarget(model.page(), 1)),
                "Forward/backward page navigation failed");
        require(model.chapterProgress().title == model.chapterTitle(model.position()),
                "Page navigation disagrees with source title lookup");
        require(model.goTo(links.last().position), "Cannot return to last indexed song");
        if (count > expected) {
            QString overflow;
            for (const auto &link : model.pageLinks()) {
                const auto details = model.linkDetails(link.source, false);
                if (!details.target.isEmpty() && model.comparePosition(details.target, &error) > 0)
                    overflow = details.target;
            }
            require(!overflow.isEmpty() && model.goTo(overflow),
                    "The unindexed song is no longer reachable by a page link");
            require(model.chapterTitle(overflow) == links.last().title,
                    "Truncated content should retain the last indexed title");
            require(model.goTo(links.last().position), "Cannot return from unindexed content");
        }
        bool followed = false;
        for (const auto &link : model.pageLinks()) {
            const auto details = model.linkDetails(link.source, false);
            if (details.kind != LinkKind::Passage || details.target.isEmpty())
                continue;
            require(model.goTo(details.target), "Cannot follow song link");
            require(model.chapterProgress().title == model.chapterTitle(model.position()),
                    "Page link disagrees with source title lookup");
            followed = true;
            break;
        }
        require(followed, "No reachable song link on the last indexed page");
        auto native = links;
        native[expected - 1].title = "Native last song";
        model.setChapters(native, native);
        require(model.chapterTitle(links.last().position) == "Native last song",
                "Native chapter titles stopped at the former limit");
        native.append({ "Overflow", links.last().position });
        model.setChapters(native, native);
        require(model.chapters().size() == qMin(expected + 1, 10000),
                "Native TOC did not apply the total bound");
        QVector<ChapterTarget> targets;
        for (const auto &link : native)
            targets.append({ link.title, link.position, link.depth, link.words });
        const PositionCodec identity{
            [](const Engine &, const QString &position, QString *) { return position; },
            [](const Engine &document, QString *) { return document.position(); },
            [](const QString &position) { return position; }
        };
        const auto resolved = resolveChapterTargets(model, identity, targets, targets);
        require(resolved.contents.size() == qMin(expected + 1, 10000)
                        && resolved.graph.size() == resolved.contents.size(),
                "Native target resolution did not apply the total bound");
        model.setChapters({ { "Unresolved", {} } }, {});
        require(model.chapters().size() == expected
                        && model.chapterTitle(links.last().position) == links.last().title,
                "Unresolved native TOC did not restore the engine fallback");
        QVector<ChapterLink> samePage(10000, { "Shared", {}, 0 });
        const auto lengths = chapterPageLengths(samePage, 10);
        require(lengths.size() == 10000 && lengths.first().words == 10
                        && lengths.last().words == 10,
                "Large shared-page graph changed its page lengths");
        const auto unsorted = chapterPageLengths(
                { { "a", {}, 8 }, { "b", {}, 2 }, { "c", {}, 5 }, { "d", {}, 10 } }, 12);
        require(unsorted[0].words == 2 && unsorted[1].words == 3 && unsorted[2].words == 5,
                "Unsorted TOC graph lost the nearest later page");
        const auto counts = model.wordCounts();
        require(counts.total > 0 && counts.chapters.size() == expected,
                "Word counts lost indexed songs");
        require(model.chapterGraph().size() == expected, "Graph lost songs");
        require(model.wordCounts().cached, "Large TOC word counts did not fit their cache");
        require(model.applyAppearance(appearance::Patch(qt::object({ { "font_pixels", 32 } })),
                                      QSize(700, 900)),
                "Cannot reflow songbook");
        require(model.chapters().size() == expected
                        && model.chapterTitle(links.last().position) == links.last().title,
                "Reflow lost the last indexed title");
        require(model.wordCounts().cached, "Reflow discarded source word counts");
        require(model.saveDocumentCache(), "Cannot cache songbook");
        EngineDocument reopened(test::readerFonts());
        reopened.setDocumentCache(directory.filePath("cache"), key, "large-toc", 128 * 1024 * 1024);
        // Only the whole document has a parsed-book cache.
        auto saved = model.state();
        saved["koblaze_first_spine_item"] = -1;
        require(reopened.open(bytes, QSize(700, 900), saved, &error), qPrintable(error));
        require(reopened.openedFromCache() && reopened.chapters().size() == expected
                        && reopened.chapterTitle(links.last().position) == links.last().title,
                "Cached reopening lost the last indexed title");
        require(reopened.wordCounts().cached, "Cached reopening recounted the songbook");
        // Debug mode evicts the book: its entries go, and it parses again.
        const auto cacheFiles = [&directory] {
            return QDir(directory.filePath("cache")).entryList({ "*.cr3" }, QDir::Files);
        };
        require(!cacheFiles().isEmpty(), "The songbook left no cache file");
        require(reopened.removeDocumentCache(false), "Cannot evict the songbook");
        require(cacheFiles().isEmpty(), "Eviction left a songbook cache file");
        EngineDocument evicted(test::readerFonts());
        evicted.setDocumentCache(directory.filePath("cache"), key, "large-toc", 128 * 1024 * 1024);
        require(evicted.open(bytes, QSize(700, 900), saved, &error), qPrintable(error));
        require(!evicted.openedFromCache(), "An evicted songbook opened from the cache");
        require(evicted.saveDocumentCache() && !cacheFiles().isEmpty(),
                "Cannot cache the songbook again");
        require(evicted.removeDocumentCache(true)
                        && !QFileInfo::exists(directory.filePath("cache")),
                "Clearing all caches left the cache folder");
        qInfo("PASS: %d song destinations, %d indexed entries", count, expected);
    }
}
