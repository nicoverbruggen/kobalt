#include "check.h"
#include "epub_fixture.h"
#include "engine_fixtures.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/column_view.h"
#include "engine/blaze/adapter/document_cache.h"
#include "engine/blaze/adapter/engine_document.h"
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <lvdocview.h>
#include <lvtinydom.h>

using namespace kobalt;

namespace kobalt {
struct ReaderLocationProbe
{
    static bool keptForResize(const EngineDocument &model) { return bool(model.resized_); }

    static Engine::FullDocument refuseBuildThread(EngineDocument &model)
    {
        return model.prepareFullDocumentWith({}, false, [](QThread *) { });
    }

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

bool writeStoredEpub(const QString &path, const test::BookFiles &files)
{
    QByteArray out, central;
    auto put16 = [](QByteArray &b, quint16 v) {
        b.append(char(v & 0xFF));
        b.append(char((v >> 8) & 0xFF));
    };
    auto put32 = [](QByteArray &b, quint32 v) {
        b.append(char(v & 0xFF));
        b.append(char((v >> 8) & 0xFF));
        b.append(char((v >> 16) & 0xFF));
        b.append(char((v >> 24) & 0xFF));
    };
    QList<QString> keys = files.keys();
    if (keys.removeOne(QStringLiteral("mimetype")))
        keys.prepend(QStringLiteral("mimetype"));
    quint16 count = 0;
    for (const auto &key : keys) {
        const QByteArray name = key.toUtf8();
        const QByteArray &data = files.value(key);
        const quint32 crc =
                lStr_crc32(0, reinterpret_cast<const lUInt8 *>(data.constData()), data.size());
        const quint32 offset = quint32(out.size());
        put32(out, 0x04034B50U);
        put16(out, 20);
        put16(out, 0);
        put16(out, 0); // stored
        put16(out, 0);
        put16(out, 0);
        put32(out, crc);
        put32(out, quint32(data.size()));
        put32(out, quint32(data.size()));
        put16(out, quint16(name.size()));
        put16(out, 0);
        out.append(name);
        out.append(data);

        put32(central, 0x02014B50U);
        put16(central, 20);
        put16(central, 20);
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put32(central, crc);
        put32(central, quint32(data.size()));
        put32(central, quint32(data.size()));
        put16(central, quint16(name.size()));
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put32(central, 0);
        put32(central, offset);
        central.append(name);
        ++count;
    }
    const quint32 cdOffset = quint32(out.size());
    out.append(central);
    put32(out, 0x06054B50U);
    put16(out, 0);
    put16(out, 0);
    put16(out, count);
    put16(out, count);
    put32(out, quint32(central.size()));
    put32(out, cdOffset);
    put16(out, 0);
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(out) == out.size();
}
} // namespace

// A page turn in a large whole book must find the book's element and layout
// records in memory. When CREngine has to drop some to stay under its limit,
// every lookup from the document root reads them back from the parsed-book
// cache, and CREngine marks that cache stale, so idle time saves it again.
static void checkStoredText()
{
    // A single output slot forces the scalar decoder, even with ample
    // input. Compare bytes consumed as well as output at every alignment.
    for (int pad = 0; pad < 16; ++pad) {
        const auto bytes = QByteArray(pad, 'x') + QByteArray("a\0b", 3)
                + "123456789é語💡abcdefgh\xed\xa0\x80\xed\xb0\x80\xff\xe2\x82";
        const auto *input = reinterpret_cast<const lUInt8 *>(bytes.constData());
        lChar32 decoded[64] = {};
        int consumed = bytes.size(), written = 64;
        Utf8ToUnicode(input, consumed, decoded, written);
        int offset = 0;
        for (int i = 0; i < written; ++i) {
            int remaining = bytes.size() - offset, one = 1;
            lChar32 scalar;
            Utf8ToUnicode(input + offset, remaining, &scalar, one);
            require(one == 1 && scalar == decoded[i], "Batched UTF-8 decode changed a character");
            offset += remaining;
        }
        require(offset == consumed && consumed == bytes.size() - 2,
                "Decoder consumed an incomplete sequence");
        const auto encoded = UnicodeToUtf8(decoded, written);
        int at = 0;
        for (int i = 0; i < written; ++i) {
            const auto one = UnicodeToUtf8(decoded + i, 1);
            require(at + one.length() <= encoded.length()
                            && !std::memcmp(encoded.c_str() + at, one.c_str(), one.length()),
                    "Batched UTF-8 encode changed a byte");
            at += one.length();
        }
        require(at == encoded.length(), "Wrong UTF-8 byte count");
    }

    // Match the original byte-string conversion, including a zero inside
    // a sequence, incomplete trailing bytes and the short-string boundary.
    for (int n : { 0, 1, 7, 8, 29, 31, 32, 33, 127, 4095, 4096, 4097 }) {
        for (const auto &tail : { QByteArray("abc"), QByteArray("é語💡"), QByteArray("a\0b", 3),
                                  QByteArray("\xf0\x9f\x92", 3), QByteArray("\xe2\0x", 3),
                                  QByteArray("\x80\xff", 2) }) {
            auto bytes = QByteArray(n, 'a') + tail;
            const int size = bytes.size();
            bytes.append("ignored");
            const auto expected = Utf8ToUnicode(lString8(bytes.constData(), size));
            const auto actual = decodeStoredText(bytes.constData(), size);
            require(actual == expected && actual.length() == expected.length()
                            && actual.c_str()[actual.length()] == 0,
                    "Stored UTF-8 conversion changed the text or read beyond its end");
        }
    }
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    checkStoredText();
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
    const QByteArray legacy = "MemTotal: 500000 kB\nMemFree: 60000 kB\nInactive(file): 110000 kB\n";
    const auto available = availableMemoryKib(legacy);
    require(available == 170000
                    && wholeBookMemoryBudget(totalMemoryKib(legacy), available).maxGrowthKib
                            == 70000,
            "Older kernels must count inactive file pages toward the book budget");
    require(availableMemoryKib("Inactive(file): 110000 kB\n") == -1,
            "Inactive file pages alone do not report available memory");
    require(availableMemoryKib(legacy + "MemAvailable: 0 kB\n") == 0,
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

        setChapterModeOverride(1);
        setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 250 * 1024, 200 * 1024 }; });
        {
            EngineDocument model(test::readerFonts());
            QString error;
            require(model.openResources(test::memoryResources(controlFiles), controlSizes,
                                        { 600, 800 }, {}, &error),
                    qPrintable(error));
            require(ReaderLocationProbe::refuseBuildThread(model) == Engine::FullDocument::None
                            && model.fullDocumentFailed() && !model.fullDocumentMemoryLimited(),
                    "A refused thread must end the build without reporting a memory measurement");
            require(model.prepareFullDocument({}) == Engine::FullDocument::None
                            && model.partOfBook() && model.go(1),
                    "A refused build must leave chapter turns usable without retrying every idle tick");
        }

        // 1. Pre-flight refusal in Hybrid mode when available memory leaves less than 5x markup.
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
            require(model.setChapterMode(false, {}, {})
                            && model.setChapterMode(true, {}, { 800, 600 }),
                    "Cannot rotate the whole book back into chapter mode");
            model.releaseRetired();
            require(ReaderLocationProbe::keptForResize(model),
                    "Idle cleanup must keep a matching whole book for rotation");
            require(model.applyAppearance(
                            appearance::Patch({ { "font_pixels", model.fontSize() + 2 } })),
                    "Cannot edit the rotated chapter");
            model.releaseRetired();
            require(!ReaderLocationProbe::keptForResize(model),
                    "A font edit must release the old whole book before the next build");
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

    // Reopening a large book from its parsed-book cache when its style storage
    // exceeds the in-memory compaction threshold must reuse the cached layout
    // rather than overwriting saved style chunks with zeroed ones and re-laying out.
    {
        class RenderContextLogProbe : public CRLog
        {
        public:
            RenderContextLogProbe() : previous_(CRLOG)
            {
                curr_level = LL_INFO;
                CRLOG = this;
            }

            ~RenderContextLogProbe() override { CRLOG = previous_; }

            int missingRootStyle = 0;
            int styleHashMismatch = 0;

        private:
            void log(const char *, const char *message, va_list) override
            {
                if (std::strstr(message, "style is not set for root node"))
                    ++missingRootStyle;
                if (std::strstr(message, "Style hash doesn't match"))
                    ++styleHashMismatch;
            }

            CRLog *previous_;
        };

        struct FactorGuard
        {
            ~FactorGuard() { setStorageMaxUncompressedSizeFactor(4.0f); }
        } factorGuard;

        // Keep the font manager initialized with reader fonts for direct LVDocView checks.
        EngineDocument fontHost(test::readerFonts());
        {
            QString hostError;
            const auto tiny = test::engineBook(false, 1, 0);
            require(fontHost.openResources(test::memoryResources(tiny), test::resourceSizes(tiny),
                                           { 600, 800 }, {}, &hostError),
                    qPrintable(hostError));
        }

        // With factor 0.1, STYLE_CACHE_UNPACKED_SPACE is ~104 KiB (trigger > ~115 KiB,
        // ~7 chunks = ~28,672 elements). 40 chapters x 1,000 paragraphs = ~40,000+ elements,
        // so reopening crosses the style storage compaction threshold in loadNodeData().
        const auto epubPath = directory.filePath("reopen-style-compaction.epub");
        require(writeStoredEpub(epubPath, largeBook(40)), "Cannot write large reopen EPUB fixture");
        const auto cacheDir = directory.filePath("reopen-style-compaction");
        DocumentCacheScope cacheScope(cacheDir);
        require(cacheScope.enabled(), "Cannot initialize document cache for reopen test");
        int savedPages = 0;
        {
            setStorageMaxUncompressedSizeFactor(0.1f);
            LVDocView view;
            view.setViewMode(DVM_PAGES);
            view.Resize(600, 800);
            QElapsedTimer timer;
            timer.start();
            require(view.LoadDocument(Utf8ToUnicode(epubPath.toUtf8().constData()).c_str()),
                    "Cannot load large reopen EPUB");
            view.Render();
            const qint64 coldMs = timer.elapsed();
            savedPages = view.getPageCount();
            require(savedPages > 100, "Reopen fixture must have many pages");
            require(view.updateCache() == CR_DONE, "Cannot save large reopen EPUB to cache");
            require(!view.getDocument()->isCacheFileStale(),
                    "Large reopen EPUB cache was not saved cleanly");
            std::printf("Large-book cold open (40k elems, factor 0.1): %lld ms, %d pages\n",
                        static_cast<long long>(coldMs), savedPages);
        }

        // Reopen with the same low factor: loadNodeData() must not overwrite saved style
        // chunks in the cache file and force a full re-layout.
        {
            setStorageMaxUncompressedSizeFactor(0.1f);
            RenderContextLogProbe probe;
            LVDocView reopened;
            reopened.setViewMode(DVM_PAGES);
            reopened.Resize(600, 800);
            QElapsedTimer timer;
            timer.start();
            require(reopened.LoadDocument(Utf8ToUnicode(epubPath.toUtf8().constData()).c_str()),
                    "Cannot reopen large EPUB from cache");
            const bool fromCache = reopened.getDocument()->isRendered();
            reopened.Render();
            const qint64 warmMs = timer.elapsed();
            std::printf("Large-book warm reopen (40k elems, factor 0.1): %lld ms, fromCache=%d, "
                        "missingRootStyle=%d, styleHashMismatch=%d\n",
                        static_cast<long long>(warmMs), fromCache ? 1 : 0, probe.missingRootStyle,
                        probe.styleHashMismatch);
            require(fromCache, "Large book did not open from cache");
            require(probe.missingRootStyle == 0 && probe.styleHashMismatch == 0,
                    "Cached reopening lost saved styles and forced a full re-layout");
            require(reopened.getPageCount() == savedPages, "Reopened page count differed");
        }
    }
    return 0;
}
