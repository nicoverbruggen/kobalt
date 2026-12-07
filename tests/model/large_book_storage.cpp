#include "check.h"
#include "epub_fixture.h"
#include "engine_fixtures.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/engine_document.h"
#include <QGuiApplication>
#include <QTemporaryDir>
#include <atomic>

using namespace kobalt;

namespace kobalt {
struct ReaderLocationProbe
{
    static ldomDocument *document(const EngineDocument &model)
    {
        return model.engine_->getDocument();
    }
};
} // namespace kobalt

namespace {
// 1,000 elements for each chapter, in short paragraphs. CREngine's own limits
// hold the layout records of about 75,000 elements in memory.
test::BookFiles largeBook(int chapters)
{
    const int paragraphs = 1000;
    auto files = test::engineBook(false, chapters, 0);
    QByteArray body;
    for (int index = 0; index < paragraphs; ++index)
        body += "<p>A short line of verse.</p>";
    for (int chapter = 1; chapter <= chapters; ++chapter) {
        const auto number = QByteArray::number(chapter);
        files["OEBPS/c" + QString::fromLatin1(number) + ".xhtml"] =
                "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Chapter " + number
                + "</title></head><body>" + body + "</body></html>";
    }
    return files;
}
} // namespace

// A page turn in a large whole book must find the book's element and layout
// records in memory. When CREngine has to drop some to stay under its limit,
// every lookup from the document root reads them back from the parsed-book
// cache, and CREngine marks that cache stale, so idle time saves it again.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    // A device with more than 400 MiB gets 4 times CREngine's own limit, a
    // smaller one 2 times.
    require(unpackedStorageFactor(448932) == 4, "A Kobo Clara BW must get factor 4");
    require(unpackedStorageFactor(400 * 1024 + 1) == 4 && unpackedStorageFactor(400 * 1024) == 2
                    && unpackedStorageFactor(250000) == 2,
            "A device with 256 MB must get factor 2");
    require(unpackedStorageFactor(-1) == 4, "Unknown memory must give factor 4");
    require(totalMemoryKib("MemTotal:         448932 kB\nMemFree:          178752 kB\n"
                           "MemAvailable:     287404 kB\n")
                    == 448932,
            "MemTotal was not read");
    require(totalMemoryKib("MemFree: 178752 kB\n") == -1 && totalMemoryKib({}) == -1,
            "A missing MemTotal must read as unknown");
    require(availableMemoryKib("MemTotal:         448932 kB\nMemFree:          178752 kB\n"
                               "MemAvailable:     287404 kB\n")
                    == 287404,
            "MemAvailable must be preferred over MemFree");
    require(availableMemoryKib("MemTotal:         448932 kB\nMemFree:          178752 kB\n")
                    == 178752,
            "MemFree must act as fallback when MemAvailable is absent");
    require(availableMemoryKib("MemTotal:         448932 kB\nMemFree:          178752 kB\n"
                               "MemAvailable:          0 kB\n")
                    == 0,
            "Zero MemAvailable must not fall back to MemFree");
    require(processRssKib("Name:\tnickel\nVmSize:\t5153268 kB\nVmRSS:\t  346592 kB\n") == 346592,
            "VmRSS must be parsed from /proc/self/status");
    require(processRssKib("Name:\tnickel\n") == -1, "Missing VmRSS must read as unknown");

    require(uncompressedMarkupBytes({ { "OEBPS/c1.xhtml", 100 },
                                      { "OEBPS/c2.xml", 50 },
                                      { "META-INF/container.xml", 7 },
                                      { "OEBPS/p1.jpg", 1000 } })
                    == 150,
            "Markup must count .xml content documents but not META-INF or images");

    const auto unknownBudget = wholeBookMemoryBudget(-1, -1);
    require(unknownBudget.maxSpineBytes == -1 && unknownBudget.maxGrowthKib == -1
                    && unknownBudget.minAvailableKib == -1
                    && wholeBookFitsBudget(100LL * 1024 * 1024, unknownBudget),
            "Unknown system memory must not impose a whole-book cap");

    // 512 MiB Kobo with 228 MiB available: reserve ~102 MiB, usable ~126 MiB, max spine ~25 MiB.
    const auto formaBudget = wholeBookMemoryBudget(512 * 1024, 228 * 1024);
    require(formaBudget.minAvailableKib == (512 * 1024) / 5
                    && formaBudget.maxGrowthKib == 228 * 1024 - formaBudget.minAvailableKib,
            "512 MiB device budget must reserve 20% headroom");
    require(wholeBookFitsBudget(10LL * 1024 * 1024, formaBudget),
            "A 10 MiB XHTML book must fit on a 512 MiB device");
    require(!wholeBookFitsBudget(72LL * 1024 * 1024, formaBudget),
            "A 72 MiB XHTML book must exceed a 512 MiB device whole-book budget");
    require(!wholeBookMemoryExceeded(formaBudget, { 512 * 1024, 180 * 1024, 300 * 1024 },
                                     250 * 1024),
            "Build within headroom and RSS growth limit must continue");
    require(wholeBookMemoryExceeded(formaBudget, { 512 * 1024, 80 * 1024, 300 * 1024 }, 250 * 1024),
            "Build must abort when MemAvailable drops below reserve");
    require(wholeBookMemoryExceeded(formaBudget, { 512 * 1024, 200 * 1024, 420 * 1024 },
                                    250 * 1024),
            "Build must abort when RSS growth exceeds usable headroom");

    // Verify Hybrid pre-flight refusal, live mid-build abort, Accurate fallback, and normal control.
    {
        struct ProviderGuard
        {
            ~ProviderGuard()
            {
                setMemorySampleProvider({});
                setChapterModeOverride(-1);
            }
        } guard;

        const auto controlFiles = largeBook(6);
        const auto controlSizes = test::resourceSizes(controlFiles);
        const qint64 controlBytes = uncompressedMarkupBytes(controlSizes);
        require(controlBytes > 100 * 1024 && controlBytes < 1024 * 1024,
                "Control book markup size must be counted accurately");

        // 1. Pre-flight refusal in Hybrid mode when available memory leaves less than 5x markup.
        setChapterModeOverride(1);
        setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 103 * 1024, 300 * 1024 }; });
        {
            EngineDocument model(test::readerFonts());
            QString error;
            require(model.openResources(test::memoryResources(controlFiles), controlSizes,
                                        { 600, 800 }, {}, &error),
                    qPrintable(error));
            require(model.partOfBook(), "Hybrid open must stay in chapter mode");
            require(model.prepareFullDocument({}) == Engine::FullDocument::None,
                    "Oversized whole-book build must be refused before starting");
            require(model.fullDocumentFailed() && model.fullDocumentMemoryLimited(),
                    "Refused whole-book build must mark memory-limited failure");
            require(!model.fullDocumentReady() && model.partOfBook() && model.go(1),
                    "Reader must stay usable in chapter mode after whole-book refusal");
        }

        // 2. Live mid-build abort when memory drops during FullBuild after passing pre-flight.
        std::atomic_int samples{ 0 };
        setMemorySampleProvider([&samples] {
            const int n = ++samples;
            // First samples (open + pre-flight + start snapshot) show plenty of headroom;
            // once the build runs, available memory drops below reserve.
            return n <= 3 ? MemorySample{ 512 * 1024, 250 * 1024, 200 * 1024 }
                          : MemorySample{ 512 * 1024, 40 * 1024, 410 * 1024 };
        });
        {
            EngineDocument model(test::readerFonts());
            QString error;
            require(model.openResources(test::memoryResources(controlFiles), controlSizes,
                                        { 600, 800 }, {}, &error),
                    qPrintable(error));
            require(model.prepareFullDocument({}) == Engine::FullDocument::None,
                    "Whole-book build must cancel cleanly when live memory crosses limit");
            require(model.fullDocumentFailed() && model.fullDocumentMemoryLimited()
                            && !model.fullDocumentReady() && model.partOfBook(),
                    "Mid-build memory abort must leave the reader in memory-limited chapter mode");
            require(model.go(1), "Reader must still turn pages after mid-build memory abort");
        }

        // 3. Accurate mode cold open falls back to chapter mode when book exceeds memory budget.
        setChapterModeOverride(0);
        setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 103 * 1024, 300 * 1024 }; });
        {
            EngineDocument model(test::readerFonts());
            QString error;
            require(model.openResources(test::memoryResources(controlFiles), controlSizes,
                                        { 600, 800 }, {}, &error),
                    qPrintable(error));
            require(model.partOfBook() && model.fullDocumentFailed()
                            && model.fullDocumentMemoryLimited(),
                    "Accurate mode must fall back to memory-limited chapter mode when book exceeds "
                    "memory budget");
            require(model.go(1), "Fallback chapter mode must remain readable");
        }

        // 3b. A retried Accurate opening keeps the memory-limited fallback. An empty
        // first spine item makes the chapter window grow and open again. Available
        // memory below the reserve leaves no room for any whole book.
        setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 96 * 1024, 300 * 1024 }; });
        {
            auto files = controlFiles;
            files["OEBPS/c1.xhtml"] = "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head>"
                                      "<title>Cover</title></head><body></body></html>";
            EngineDocument model(test::readerFonts());
            QString error;
            require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                        { 600, 800 }, {}, &error),
                    qPrintable(error));
            require(model.partOfBook() && model.fullDocumentFailed()
                            && model.fullDocumentMemoryLimited(),
                    "A widened Accurate opening must still report the memory-limited fallback");
        }

        // 3c. Page notes that need the whole book are applied to the chapters when the
        // whole book does not fit, without asking for the whole book again.
        setChapterModeOverride(1);
        {
            auto files = controlFiles;
            files["OEBPS/c1.xhtml"] =
                    "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>One</title></head>"
                    "<body><p>Read the note <a href=\"c6.xhtml#note\">1</a>.</p></body></html>";
            files["OEBPS/c6.xhtml"] =
                    "<html xmlns=\"http://www.w3.org/1999/xhtml\" "
                    "xmlns:epub=\"http://www.idpf.org/2007/ops\"><head><title>Notes</title></head>"
                    "<body><aside id=\"note\" epub:type=\"footnote\"><p>A linked note.</p>"
                    "</aside></body></html>";
            EngineDocument model(test::readerFonts());
            QString error;
            require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                        { 600, 800 }, { { "inpage_footnotes", false } }, &error),
                    qPrintable(error));
            require(model.partOfBook(), "Hybrid open with page notes off must stay in chapters");
            require(model.applyAppearance(appearance::Patch({ { "inpage_footnotes", true } })),
                    "Page notes must turn on in chapters when the whole book does not fit");
            require(model.partOfBook() && model.fullDocumentFailed()
                            && model.fullDocumentMemoryLimited(),
                    "Declined page-note switch must report the memory-limited fallback");
        }

        // 4. Normal-book control within 512 MiB device budget builds whole book cleanly.
        setChapterModeOverride(1);
        setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 250 * 1024, 200 * 1024 }; });
        {
            EngineDocument model(test::readerFonts());
            QString error;
            require(model.openResources(test::memoryResources(controlFiles), controlSizes,
                                        { 600, 800 }, {}, &error),
                    qPrintable(error));
            require(model.prepareFullDocument({}) == Engine::FullDocument::Ready,
                    "Normal book within device memory budget must build whole-book layout");
            require(!model.fullDocumentFailed() && !model.fullDocumentMemoryLimited()
                            && model.fullDocumentReady(),
                    "Normal book control must complete without marking failure");
        }
    }

    QTemporaryDir directory;
    require(directory.isValid(), "No temporary directory");
    // 120,000 elements fit on every device. 400,000 are over the limit of the
    // largest factor: the engine drops records there, but records that the
    // cache already has, so the cache must stay current as well.
    for (int chapters : { 120, 400 }) {
        const auto files = largeBook(chapters);
        EngineDocument model(test::readerFonts());
        model.setDocumentCache(directory.filePath(QString::number(chapters)), "large-book-storage",
                               "test", 512LL * 1024 * 1024);
        QString error;
        require(model.openResources(test::memoryResources(files), test::resourceSizes(files),
                                    { 600, 800 }, {}, &error),
                qPrintable(error));
        require(model.pages() > 1000, "The fixture must lay out as a long book");
        for (int step = 0; !model.saveDocumentCacheStep(20); ++step)
            require(step < 100000, "The parsed-book cache was not saved");
        auto *document = ReaderLocationProbe::document(model);
        require(!document->isCacheFileStale(), "The saved parsed-book cache must be current");

        for (int percent : { 2, 50, 95 }) {
            const int page = model.pages() * percent / 100;
            require(model.go(page), "The book did not move to the page");
            // One lookup in the move must give what a lookup of the page start gives.
            require(model.pageStart(page) == model.position(),
                    "A move must leave the position at the page top");
            require(!model.image(page).isNull(), "The page was not drawn");
            model.pageLinks();
            require(!document->isCacheFileStale(),
                    "A page turn must not make the saved parsed-book cache stale");
        }
    }
    return 0;
}
