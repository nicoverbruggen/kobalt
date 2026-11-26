#include "book_fixtures.h"
#include "check.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/engine_document.h"
#include "engine/blaze/adapter/document_cache.h"
#include "support/qt_compat.h"
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include <lvtinydom.h>
#include <lvfntman.h>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <cstdio>
#include <cstring>
#include <functional>
#include <utility>

static QByteArray hash(const QImage &image)
{
    return QCryptographicHash::hash(
            QByteArray::fromRawData(reinterpret_cast<const char *>(image.constBits()),
                                    image.bytesPerLine() * image.height()),
            QCryptographicHash::Sha256);
}

// Work between two build steps must not replace or close the parked cache.
static void parkedCache()
{
    QTemporaryDir root;
    require(root.isValid(), "Cannot create the parked cache fixture");
    kobalt::DocumentCacheScope owner(root.path() + "/owner");
    require(owner.enabled(), "Cannot open the build cache");
    ldomDocCache::koblazeSuspend(true);
    {
        kobalt::DocumentCacheScope other(root.path() + "/other");
        require(!other.enabled(), "Another document replaced the parked cache");
        require(!ldomDocCache::close() && !ldomDocCache::clear(),
                "Another document changed the parked cache");
    }
    ldomDocCache::koblazeSuspend(false);
    require(ldomDocCache::enabled(), "The parked cache was closed");
    lString32 path;
    auto stream = ldomDocCache::createNew(U"parked-book", 1, 0, 1024 * 1024, path);
    require(!stream.isNull()
                    && QString::fromUtf8(UnicodeToUtf8(path).c_str())
                               .startsWith(root.path() + "/owner/"),
            "The resumed build writes to another document's cache");
    require(path.endsWith(U"/parked-book.00000001.0.cr3"), "The cache filename format changed");
}

// Observe the actual node stage of the finite adapter save without sleeping
// or depending on how much a host can write before its timer expires.
class NodeSaveTrace : public CRLog
{
public:
    explicit NodeSaveTrace(std::function<void()> onFirstBlock)
        : onFirstBlock_(std::move(onFirstBlock)), previous_(CRLOG)
    {
        curr_level = LL_TRACE;
        CRLOG = this;
    }

    ~NodeSaveTrace() override { CRLOG = previous_; }

    int nodeSteps = 0;

private:
    void log(const char *, const char *message, va_list) override
    {
        if (std::strcmp(message, "ldomDocument::saveChanges() - node data") == 0
            && ++nodeSteps == 1)
            onFirstBlock_();
    }

    std::function<void()> onFirstBlock_;
    CRLog *previous_;
};

static void nodeSaveYields()
{
    QTemporaryDir root;
    require(root.isValid(), "Cannot create the node save fixture");
    // Each song contributes several element and text nodes. The fixture
    // spans multiple 4096-node blocks of both kinds.
    require(kobalt::test::writeBook(root.path(), "nodes.epub", kobalt::test::songbook(2000)),
            "Cannot create the multi-block EPUB");
    QFile epub(root.filePath("nodes.epub"));
    require(epub.open(QIODevice::ReadOnly), "Cannot read the multi-block EPUB");
    const auto bytes = epub.readAll();
    const auto cache = root.filePath("cache");
    const auto open = [&](kobalt::EngineDocument &document) {
        QString error;
        document.setDocumentCache(cache, QByteArray(64, 'b'), "node-save-test", bytes.size());
        require(document.open(bytes, QSize(1072, 1328), {}, &error), qPrintable(error));
    };

    QByteArray savedPage;
    int pages = 0;
    {
        kobalt::EngineDocument document(kobalt::test::readerFonts());
        open(document);
        pages = document.pages();
        require(!document.openedFromCache() && pages > 1, "Expected a cold multi-page document");
        bool finished = false;
        bool turned = false;
        QObject foreground;
        NodeSaveTrace trace([&] {
            require(kobalt::qt::invoke(
                            &foreground,
                            [&] {
                                require(!finished, "The node save passed the queued page turn");
                                turned = document.go(pages - 1);
                            },
                            Qt::QueuedConnection),
                    "Cannot queue a foreground page turn");
        });
        for (int step = 0; !finished && step < 100; ++step) {
            // A generous finite budget isolates the guaranteed node-block
            // yield from timeouts in the other save stages.
            finished = document.saveDocumentCacheStep(10000);
            QCoreApplication::sendPostedEvents(&foreground, QEvent::MetaCall);
        }
        require(finished && turned && trace.nodeSteps >= 4,
                "The finite save did not resume across multiple node blocks");
        require(document.page() == pages - 1, "The queued turn did not move to the last page");
        savedPage = hash(document.image(pages - 1));
    }

    kobalt::EngineDocument restored(kobalt::test::readerFonts());
    open(restored);
    require(restored.openedFromCache() && restored.pages() == pages,
            "The resumed node save did not reopen from the cache");
    require(restored.go(pages - 1) && hash(restored.image(pages - 1)) == savedPage,
            "The resumed cache changed the final page");
}

// Kobo extracts wrapped system fonts to a private directory on each start.
static void temporaryFontCopies(const QByteArray &book)
{
    using namespace kobalt;
    const auto original = test::readerFonts();
    require(!original.sources.bundled.isEmpty(), "Missing a reading font");
    const auto path = original.sources.bundled.first();
    const auto name = QDir(test::readerAssets().file("fonts")).relativeFilePath(path);
    QFile font(path);
    require(font.open(QIODevice::ReadOnly), "Cannot read font for the cache test");
    const auto bytes = font.readAll();
    QTemporaryDir cache;
    require(cache.isValid(), "Cannot create font cache test directory");
    const auto open = [&](FontCopies &copies, const QByteArray &content, bool cold) {
        auto inputs = original;
        inputs.sources.bundled[0] = copies.file(name, content);
        require(!inputs.sources.bundled.first().isEmpty(), "Cannot copy the reading font");
        inputs.contentAddressedFontDirectory = copies.directory();
        EngineDocument model(inputs);
        model.setDocumentCache(cache.path(), QByteArray(64, 'a'), "copy-font-test", 1024 * 1024);
        QString error;
        require(model.open(book, { 1072, 1328 }, {}, &error), qPrintable(error));
        require(model.openedFromCache() != cold && model.saveDocumentCache(),
                "Unexpected document cache state with copied fonts");
        return fontMan->GetFontListHash(-1);
    };
    FontCopies first, second;
    require(first.directory() != second.directory(), "Test needs two different font directories");
    const auto firstHash = open(first, bytes, true);
    const auto files = QDir(cache.path()).entryList({ "*.cr3" }, QDir::Files);
    require(files.size() == 1, "Cannot find the font cache test document");
    const auto cacheFile = cache.filePath(files.first());
    QFile saved(cacheFile);
    const auto oldTime = QDateTime::fromSecsSinceEpoch(946684800);
    require(saved.open(QIODevice::ReadWrite)
                    && saved.setFileTime(oldTime, QFileDevice::FileModificationTime),
            "Cannot set the cached layout timestamp");
    saved.close();
    require(open(second, bytes, false) == firstHash
                    && QFileInfo(cacheFile).lastModified() == oldTime,
            "Identical font bytes in another temporary directory invalidated the layout");
    require(open(second, bytes + 'x', false) != firstHash,
            "Replacing the bytes kept the same font list hash");
    require(QFileInfo(cacheFile).lastModified() != oldTime,
            "Replacing the font did not rewrite the document cache");
}

// Run the writer with the previous engine and the checker with its replacement.
// The checker requires a real cache hit, then compares it with a fresh parse.
static void checkCompatibility(const QByteArray &bytes, const QString &root, bool write)
{
    QString variableFamily;
    for (const auto &font : kobalt::discoverReadingFonts(kobalt::test::readerFonts().sources))
        if (font.opticalSizeAxis.available()) {
            variableFamily = font.family;
            break;
        }
    require(!variableFamily.isEmpty(), "Missing compatibility variable-font fixture");
    const auto fingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    const QByteArray policy(KOBALT_LAYOUT_POLICY);
    for (int scene = 0; scene < 5; ++scene) {
        const auto directory = root + "/" + QString::number(scene) + "/.cache";
        require(QDir().mkpath(QFileInfo(directory).absolutePath()),
                "Cannot create compatibility cache root");
        const QSize viewport(1072, 1328);
        auto settings = kobalt::qt::object(
                { { "text_alignment", "left" }, { "bold_reading", scene == 1 ? "bold" : "off" } });
        if (scene == 2 || scene == 3) {
            settings["font_face"] = variableFamily;
            settings["font_optical_size"] = scene == 2 ? 12 : 36;
        }
        const QByteArray css =
                scene == 4 ? QByteArray("body{writing-mode:vertical-rl}") : QByteArray();
        QString error;
        const auto prepare = [&](kobalt::EngineDocument &document, bool cached) {
            document.setUserStyleSheet(css);
            if (cached)
                document.setDocumentCache(directory, fingerprint, policy, 1024 * 1024);
            require(document.open(bytes, viewport, settings, &error), qPrintable(error));
        };
        if (write) {
            kobalt::EngineDocument document(kobalt::test::readerFonts());
            prepare(document, true);
            require(!document.openedFromCache(), "Compatibility writer requires an empty cache");
            require(document.saveDocumentCache(), "Cannot write compatibility cache");
        } else {
            const auto before = QDir(directory).entryList({ "*.cr3" }, QDir::Files);
            require(before.size() == 1, "Missing previous-engine compatibility cache");
            {
                kobalt::EngineDocument cached(kobalt::test::readerFonts()),
                        fresh(kobalt::test::readerFonts());
                prepare(cached, true);
                require(cached.openedFromCache(),
                        "The upgraded engine discarded the previous cache");
                prepare(fresh, false);
                require(cached.pages() == fresh.pages() && cached.title() == fresh.title(),
                        "Previous-engine cache changed page count or title");
                for (int page = 0; page < fresh.pages(); ++page) {
                    require(fresh.go(page) && cached.go(page), "Cannot select compatibility page");
                    const auto freshImage = fresh.image(page), cachedImage = cached.image(page);
                    require(hash(freshImage) == hash(cachedImage),
                            "Previous-engine cached page differs from a fresh upgraded parse");
                }
                const int middle = fresh.pages() / 2;
                require(cached.goTo(fresh.pageStart(middle)) && cached.page() == middle,
                        "Previous-engine cache changed a reading anchor");
                const auto a = cached.chapters(), b = fresh.chapters();
                require(a.size() == b.size(), "Previous-engine cache lost chapters");
                for (int i = 0; i < a.size(); ++i)
                    require(a[i].title == b[i].title && a[i].page == b[i].page
                                    && a[i].position == b[i].position,
                            "Previous-engine cache changed a chapter anchor");
                require(cached.saveDocumentCache(), "Cannot save the upgraded cached layout");
            }
            require(QDir(directory).entryList({ "*.cr3" }, QDir::Files) == before,
                    "A compatible update replaced the parsed-book cache identity");
            const auto path = directory + "/" + before.first();
            const auto oldTime = QDateTime::fromSecsSinceEpoch(946684800);
            QFile file(path);
            require(file.open(QIODevice::ReadWrite)
                            && file.setFileTime(oldTime, QFileDevice::FileModificationTime),
                    "Cannot set compatibility cache timestamp");
            file.close();
            kobalt::EngineDocument reopened(kobalt::test::readerFonts());
            prepare(reopened, true);
            require(reopened.openedFromCache() && reopened.saveDocumentCache(),
                    "Cannot reopen the upgraded cache");
            require(QFileInfo(path).lastModified() == oldTime,
                    "The upgraded cache rebuilt its layout on every reopening");
        }
    }
    puts(write ? "PASS: previous-engine caches written"
               : "PASS: previous-engine cache reuse, pixels, anchors and stable reopening");
}

// Checks parsed and cached pixel equality, chapters, typography changes, Bionic modes, fingerprints and cache policies.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const bool compatibility = argc == 4
            && (QByteArray(argv[1]) == "--write-compatibility"
                || QByteArray(argv[1]) == "--check-compatibility");
    require(argc == 2 || compatibility,
            "Pass the document-cache EPUB fixture or compatibility mode");
    QFile file(QString::fromLocal8Bit(argv[compatibility ? 2 : 1]));
    require(file.open(QIODevice::ReadOnly), "Cannot read document-cache fixture");
    const auto bytes = file.readAll();
    if (compatibility) {
        checkCompatibility(bytes, QString::fromLocal8Bit(argv[3]),
                           QByteArray(argv[1]) == "--write-compatibility");
        return 0;
    }
    QString error;
    temporaryFontCopies(bytes);
    parkedCache();
    nodeSaveYields();
    {
        // A book saved to the document cache opens without parsing. It must
        // match a parsed book, including Kobalt's prose markers, and a changed
        // fingerprint or policy must parse again.
        QTemporaryDir cacheRoot;
        require(cacheRoot.isValid(), "Cannot create a document cache directory");
        const kobalt::storage::Paths paths{ cacheRoot.path() };
        const auto cacheDirectory = paths.documentCache();
        const auto prepare = [&] {
            bool ready = false;
            kobalt::storage::runOnWriterThread([&] {
                ready = kobalt::storage::prepareDocumentCache(paths, [] { return false; });
            });
            require(ready, "Cannot prepare the Kobo document cache");
        };
        prepare();
        const QByteArray fingerprint(64, 'a'), policy("document-cache-test");
        require(kobalt::documentCacheChecksum(policy, 1)
                        != kobalt::documentCacheChecksum(policy, 1, 16),
                "A cache created before landmark and printed-page parsing still matches");
        require(kobalt::documentCacheChecksum(policy, 1)
                        != kobalt::documentCacheChecksum(policy, 1, 17),
                "A cache created before the raw style and script parsing fix still matches");
        require(kobalt::documentCacheChecksum(policy, 1)
                        != kobalt::documentCacheChecksum(policy, 1, 18),
                "A cache created before object-fit was stored still matches");
        require(kobalt::documentCacheChecksum(policy, 1)
                        != kobalt::documentCacheChecksum(policy, 1, 19),
                "A cache created before the custom spacing markers still matches");
        require(kobalt::documentCacheChecksum(policy, 1)
                        == kobalt::documentCacheChecksum(policy, 1, 20),
                "The document cache did not use its declared format version");
        require(kobalt::documentCacheChecksum(policy, 1, 16)
                        != kobalt::documentCacheChecksum(policy, 1, 15),
                "An incompatible cache format reused the document cache identity");
        require(kobalt::documentCacheChecksum(policy, 1)
                        != kobalt::documentCacheChecksum(policy, 2),
                "An incompatible DOM reused the document cache identity");
        // CREngine leaves books under 30 kB out of its cache.
        const qint64 cachedBytes = 1024 * 1024;
        const auto settings =
                kobalt::qt::object({ { "text_alignment", "left" }, { "bold_reading", "off" } });
        const auto opened = [&](kobalt::EngineDocument &target, const QByteArray &key,
                                const QByteArray &rules, const QJsonObject &saved) {
            target.setDocumentCache(cacheDirectory, key, rules, cachedBytes);
            require(target.open(bytes, QSize(1072, 1328), saved, &error), qPrintable(error));
        };
        {
            kobalt::EngineDocument uncached(kobalt::test::readerFonts());
            require(uncached.open(bytes, QSize(1072, 1328), {}, &error), qPrintable(error));
            require(!uncached.openedFromCache() && !uncached.saveDocumentCache(),
                    "A book without a cache directory used the cache");
        }
        kobalt::EngineDocument parsed(kobalt::test::readerFonts());
        opened(parsed, fingerprint, policy, settings);
        require(!parsed.openedFromCache(), "An empty cache restored a book");
        require(parsed.saveDocumentCache(), "Cannot save a parsed book to the document cache");
        prepare();
        kobalt::EngineDocument restored(kobalt::test::readerFonts());
        opened(restored, fingerprint, policy, settings);
        require(restored.openedFromCache(), "A saved book was parsed again");
        const auto cacheFiles = QDir(cacheDirectory).entryList({ "*.cr3" }, QDir::Files);
        require(cacheFiles.size() == 1, "A cold save did not create exactly one document cache");
        const auto cachePath = cacheDirectory + "/" + cacheFiles.first();
        const auto oldTime = QDateTime::fromSecsSinceEpoch(946684800);
        {
            QFile cacheFile(cachePath);
            require(cacheFile.open(QIODevice::ReadWrite)
                            && cacheFile.setFileTime(oldTime, QFileDevice::FileModificationTime),
                    "Cannot set the document cache timestamp");
        }
        require(restored.saveDocumentCache() && restored.saveDocumentCache(),
                "Cannot save an unchanged document cache");
        require(QFileInfo(cachePath).lastModified() == oldTime,
                "An unchanged document cache was rewritten");
        require(restored.pages() == parsed.pages() && restored.title() == parsed.title(),
                "A restored book changed its pages or title");
        for (int i = 0; i < parsed.pages(); ++i)
            require(parsed.go(i) && restored.go(i)
                            && hash(parsed.image(i)) == hash(restored.image(i)),
                    "A restored page differs from the parsed page");
        const auto parsedChapters = parsed.chapters(), restoredChapters = restored.chapters();
        require(parsedChapters.size() == restoredChapters.size(), "A restored book lost chapters");
        for (int i = 0; i < parsedChapters.size(); ++i)
            require(parsedChapters[i].title == restoredChapters[i].title
                            && parsedChapters[i].page == restoredChapters[i].page
                            && parsedChapters[i].position == restoredChapters[i].position,
                    "A restored chapter moved");
        const int middle = parsed.pages() / 2;
        require(restored.goTo(parsed.pageStart(middle)) && restored.page() == middle,
                "A parsed position did not resolve in the restored book");
        const auto prefixSettings =
                kobalt::qt::object({ { "text_alignment", "left" }, { "bold_reading", "bold" } });
        kobalt::EngineDocument emphasized(kobalt::test::readerFonts()),
                emphasizedAgain(kobalt::test::readerFonts()),
                plainAgain(kobalt::test::readerFonts());
        opened(emphasized, fingerprint, policy, prefixSettings);
        require(!emphasized.openedFromCache(), "Bionic reading reused cached normal pagination");
        const auto prefixImage = hash(emphasized.image(0));
        require(emphasized.saveDocumentCache(), "Cannot cache Bionic reading");
        opened(emphasizedAgain, fingerprint, policy, prefixSettings);
        require(emphasizedAgain.openedFromCache() && hash(emphasizedAgain.image(0)) == prefixImage,
                "Cached Bionic reading changed its rendering");
        require(emphasizedAgain.applyAppearance(kobalt::appearance::Patch(settings))
                        && emphasizedAgain.saveDocumentCache(),
                "Cannot cache a book after disabling Bionic reading");
        opened(plainAgain, fingerprint, policy, settings);
        require(plainAgain.openedFromCache(),
                "A mode change saved the wrong document cache identity");
        require(hash(plainAgain.image(0)) == hash(parsed.image(0)),
                "A mode change saved different cached pages");
        // A different typography reuses the parsed book but lays it out again.
        const auto larger =
                kobalt::qt::object({ { "text_alignment", "left" }, { "font_pixels", 44 } });
        kobalt::EngineDocument parsedLarger(kobalt::test::readerFonts()),
                restoredLarger(kobalt::test::readerFonts());
        parsedLarger.setDocumentCache({}, {}, {}, 0);
        require(parsedLarger.open(bytes, QSize(1072, 1328), larger, &error), qPrintable(error));
        opened(restoredLarger, fingerprint, policy, larger);
        require(restoredLarger.openedFromCache() && restoredLarger.pages() == parsedLarger.pages(),
                "Cached book did not lay out new typography");
        for (int i = 0; i < parsedLarger.pages(); i += 3)
            require(parsedLarger.go(i) && restoredLarger.go(i)
                            && hash(parsedLarger.image(i)) == hash(restoredLarger.image(i)),
                    "A cached book drew different pages with new typography");
        require(restoredLarger.saveDocumentCache(),
                "Cannot save changed typography to the existing cache");
        kobalt::EngineDocument largerAgain(kobalt::test::readerFonts());
        opened(largerAgain, fingerprint, policy, larger);
        require(largerAgain.openedFromCache() && largerAgain.pages() == parsedLarger.pages(),
                "Changed typography was not saved in the document cache");
        for (int i = 0; i < parsedLarger.pages(); i += 3)
            require(largerAgain.go(i) && hash(largerAgain.image(i)) == hash(parsedLarger.image(i)),
                    "A saved typography change restored different pages");
        kobalt::EngineDocument otherPolicy(kobalt::test::readerFonts()),
                otherBook(kobalt::test::readerFonts());
        opened(otherBook, QByteArray(64, 'b'), policy, settings);
        require(!otherBook.openedFromCache(), "Another fingerprint reused a parsed book");
        require(otherBook.saveDocumentCache(), "Cannot cache another book");
        const auto oldEntries = QDir(cacheDirectory).entryList({ "*.cr3" }, QDir::Files);
        require(oldEntries.size() == 2, "Cache retained superseded reading modes");
        {
            kobalt::DocumentCacheScope cache(cacheDirectory);
            require(cache.enabled(), "Cannot initialize cache cleanup check");
            require(!ldomDocCache::removeObsolete(
                            Utf8ToUnicode(lString8(fingerprint.constData())),
                            Utf8ToUnicode(lString8(
                                    (cacheDirectory + "/" + oldEntries.first() + ".missing")
                                            .toUtf8()
                                            .constData()))),
                    "Cache cleanup accepted a missing replacement");
        }
        require(QDir(cacheDirectory).entryList({ "*.cr3" }, QDir::Files) == oldEntries,
                "A missing replacement removed old caches");
        opened(otherPolicy, fingerprint, "changed-policy", settings);
        require(!otherPolicy.openedFromCache(), "A changed cache policy reused a parsed book");
        require(otherPolicy.saveDocumentCache(), "Cannot save the changed cache policy");
        const auto newEntries = QDir(cacheDirectory).entryList({ "*.cr3" }, QDir::Files);
        require(newEntries.size() == 2 && newEntries != oldEntries,
                "Saving a new cache retained the old policy or removed another book");
        opened(otherPolicy, fingerprint, "changed-policy", settings);
        opened(otherBook, QByteArray(64, 'b'), policy, settings);
        require(otherPolicy.openedFromCache() && otherBook.openedFromCache(),
                "Cache cleanup lost the replacement, another book or their index entries");
    }
    QTemporaryDir compatibilityRoot;
    require(compatibilityRoot.isValid(), "Cannot create the cache compatibility fixture");
    checkCompatibility(bytes, compatibilityRoot.path(), true);
    checkCompatibility(bytes, compatibilityRoot.path(), false);
    puts("PASS: document-cache pixels, chapters, typography, Bionic modes, fingerprints and obsolete entries");
}
