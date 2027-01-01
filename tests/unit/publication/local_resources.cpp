#include "check.h"
#include "open_descriptor.h"
#include "zip_fixture.h"
#include "publication/book_provider.h"
#include "publication/local_resources.h"
#include "publication/publication.h"
#include "publication/whole_book_memory.h"
#include "support/strings.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QtEndian>

#include <thread>

using namespace kobalt;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    require(directory.isValid(), "temporary directory");
    const auto path = directory.path() + "/book#part?name%20.kepub.epub";
    QMap<QString, QByteArray> files{ { "mimetype", "application/epub+zip" },
                                     { "META-INF/container.xml", "<container/>" },
                                     { "book.opf", "<package/>" },
                                     { "chapter.xhtml", "<html><body><p>Recoverable HTML" },
                                     { "empty.bin", {} },
                                     { "data.bin",
                                       QByteArray(3 * ResourceCache::blockBytes + 9, 'a') } };
    auto write = [&](bool compressed = false, bool badCrc = false) {
        QFile file(path);
        const auto bytes = test::zipFixture::zip(
                files, badCrc ? QStringLiteral("data.bin") : QString(), compressed);
        require(file.open(QIODevice::WriteOnly | QIODevice::Truncate)
                        && file.write(bytes) == bytes.size(),
                "write EPUB");
    };
    auto sizes = [&] {
        QMap<QString, qint64> result;
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            result[it.key()] = it.value().size();
        }
        return result;
    };
    const auto &registry = BookProviders::builtIn();
    const BookRequest request{ path, "book" };
    const auto *epub = registry.resolve(request);
    require(epub && epub->id == "epub" && registry.resolve({ "title.EPUB3" }) == epub
                    && registry.resolve({ "no-extension", "id", "application/x-kobo-epub+zip" })
                            == epub,
            "resolve EPUB by extension or media type");
    require(!registry.resolve({ "title.zip" }) && !registry.resolve({ "title.mdown" })
                    && !registry.resolve({ "title.mkd" })
                    && !registry.resolve({ path, {}, "application/pdf" })
                    && !registry.resolve({ path, {}, {}, BookAccess::Native }),
            "unknown, different media type and native-only requests stay unsupported");
    require(!epub->open(request, nullptr, nullptr), "recognized but missing file fails to open");
    const BookRequest fiction{ directory.filePath("Книга.Fb2.ZIP") };
    const auto *fb2 = registry.resolve(fiction);
    require(fb2 && fb2 == registry.resolve({ "plain.FB2" }) && !registry.resolve({ "other.zip" })
                    && !registry.resolve({ fiction.path, {}, {}, BookAccess::Native }),
            "FB2 must match local books and compound suffixes only");
    const QByteArray xml =
            "<FictionBook><description><title-info><author><nickname>Автор</nickname>"
            "</author><book-title>Книга</book-title><sequence name=' ' number='42'/><sequence name='  Цикл  ' number='3'/>"
            "</title-info></description><body><section><p>Текст</p></section></body></FictionBook>";
    auto inspect = [&](const QByteArray &data, const QString &name) {
        QBuffer source;
        source.setData(data);
        require(source.open(QIODevice::ReadOnly), "Open FB2 buffer");
        return fb2->preview(source, name, QSize(120, 160));
    };
    const auto zipped = test::zipFixture::zip(
            { { "книги/текст.FB2", xml }, { "__MACOSX/книги/._текст.FB2", "metadata" } }, {}, true);
    const auto preview = inspect(zipped, fiction.path);
    require(preview.result == BookPreview::Result::Ok && preview.title == "Книга"
                    && preview.author == "Автор" && preview.series == "Цикл"
                    && preview.seriesIndex == 3,
            "FB2.ZIP metadata");
    require(inspect(zipped, "renamed.fb2.zip").fingerprint == preview.fingerprint
                    && inspect(xml, "renamed.fb2").fingerprint == preview.fingerprint,
            "The same FictionBook changed identity with its outer filename");
    {
        auto large = xml;
        large.insert(large.indexOf("<body>"), "<!--" + QByteArray(10 * 1024 * 1024, 'x') + "-->");
        const auto compressed = test::zipFixture::zip({ { "large.fb2", large } }, {}, true);
        constexpr qint64 total = 512 * 1024;
        setMemorySampleProvider([] { return MemorySample{ total, total / 5 + 80 * 1024 }; });
        require(inspect(large, "large.fb2").result == BookPreview::Result::Ok
                        && inspect(compressed, fiction.path).result == BookPreview::Result::Ok,
                "A book above 10 MiB fits the whole-book budget");
        setMemorySampleProvider([] { return MemorySample{ total, total / 5 + 512 }; });
        require(compressed.size() < documentByteBudget()
                        && inspect(large, "large.fb2").result == BookPreview::Result::Deferred
                        && inspect(compressed, fiction.path).result
                                == BookPreview::Result::Deferred,
                "Check the uncompressed book against current memory");
        setMemorySampleProvider([] { return MemorySample{ total, total / 5 + 7 }; });
        require(documentByteBudget() == 1024, "Reserve space for source, generated markup and DOM");
        QBuffer note;
        note.setData(QByteArray(1025, 'x'));
        require(note.open(QIODevice::ReadOnly)
                        && registry.resolve({ "note.txt" })->preview(note, "note.txt", {}).result
                                == BookPreview::Result::Deferred
                        && note.pos() == 0,
                "Check memory before reading TXT");
        const BookRequest txt{ directory.filePath("budget.txt") };
        const auto *provider = registry.resolve(txt);
        QFile file(txt.path);
        require(provider && file.open(QIODevice::WriteOnly) && file.write(note.data()) == 1025,
                "Write the over-budget document");
        file.close();
        BookInspection inspection;
        inspection.providerCacheKey = "test-provider";
        QString error;
        require(!provider->open(txt, &inspection, &error) && !error.isEmpty()
                        && inspection.result.failure()
                        && inspection.result.failure()->reason
                                == "error.publication_exceeds_the_memory_limit"
                        && !inspection.result.rememberRejection(),
                "A memory refusal is retryable");
        require(file.resize(1024) && provider->open(txt, &inspection, &error) && error.isEmpty()
                        && inspection.result.ready()
                        && inspection.providerCacheKey == "test-provider",
                "A new inspection at the exact limit must clear the previous refusal");
        const auto expanded = QByteArray("<?xml version='1.0' encoding='windows-1251'?>")
                + "<FictionBook><body><section><p>" + QByteArray(700, '\xca')
                + "</p></section></body></FictionBook>";
        require(inspect(expanded, "expanded.fb2").result == BookPreview::Result::Deferred,
                "Check normalized UTF-8 bytes against the budget");
        setMemorySampleProvider({});
    }
    {
        ResourceCache::Access access;
        access.format = ResourceCache::Format::PlainText;
        access.document = QByteArray(ResourceCache::budgetBytes + 1, 'a');
        access.document.back() = 'z';
        ResourceCache large({ "large.txt" }, std::move(access));
        char last = 0;
        require(large.size("large.txt") == ResourceCache::budgetBytes + 1
                        && large.read("large.txt", ResourceCache::budgetBytes, &last, 1) == 1
                        && last == 'z' && large.readOptional("large.txt", 1024).isEmpty(),
                "The EPUB resource cache must not cap an inspected document");
    }
    {
        const auto cp =
                QByteArray(
                        "<?xml version='1.0' encoding='windows-1251'?><FictionBook><body><section><p>")
                + QByteArray(480000, char(0xca))
                + "</p><p>after</p></section></body></FictionBook>";
        const auto normalized =
                QByteArray("<?xml version='1.0' encoding='UTF-8'?><FictionBook><body><section><p>")
                + QByteArray("К").repeated(480000)
                + "</p><p>after</p></section></body></FictionBook>";
        setMemorySampleProvider([] { return MemorySample{ 500000, 104096 }; });
        BookRequest request{ directory.filePath("legacy.fb2.zip") };
        request.cacheDirectory = directory.path();
        auto archive = test::zipFixture::zip({ { "legacy.fb2", cp } }, {}, true);
        QFile file(request.path);
        require(file.open(QIODevice::WriteOnly) && file.write(archive) == archive.size(),
                "Write legacy book");
        file.close();
        BookInspection inspection;
        auto endpoint = fb2->open(request, &inspection, nullptr);
        require(endpoint
                        && inspection.publication.fingerprint()
                                == Publication::document("legacy.fb2.zip", normalized)
                                           .fingerprint(),
                "Preserve normalized Windows-1251 identity");
        auto lease = std::make_shared<SourceLease>();
        auto cache = endpoint->resources(lease)({}, {}, {});
        int pages = 0;
        for (auto name : inspection.publication.names()) {
            if (!name.endsWith(".xhtml"))
                continue;
            const auto part = cache->readBounded(name, 128 * 1024);
            require(part.contains("ККК"), "Long FictionBook paragraph lost Cyrillic text");
            ++pages;
        }
        const QString root = "/FictionBook[1]/body[1]/section[1]/";
        const auto late = cache->mapPosition(root + "p[1]/text()[1].479999");
        const auto after = cache->mapPosition(root + "p[2]/text()[1].1");
        require(late.contains(QString("DocFragment[%1]").arg(pages)) && !late.endsWith(".479999")
                        && after.endsWith("/p[2]/text()[1].1"),
                "Map offsets and paragraphs after a continuation");
        const auto words = QByteArray("<FictionBook><body><section><p>")
                + QByteArray("деревья ").repeated(60000) + "</p></section></body></FictionBook>";
        archive = test::zipFixture::zip({ { "words.fb2", words } }, {}, true);
        require(file.open(QIODevice::WriteOnly) && file.write(archive) == archive.size(),
                "Write a long paragraph with word boundaries");
        file.close();
        endpoint = fb2->open(request, &inspection, nullptr);
        require(bool(endpoint), "Convert a long paragraph with word boundaries");
        cache = endpoint->resources(lease)({}, {}, {});
        int count = 0;
        for (auto name : inspection.publication.names())
            if (name.endsWith(".xhtml"))
                count += cache->readBounded(name, 128 * 1024).count("деревья");
        require(count == 60000, "Paragraph continuations must preserve whole words");
        const auto cdata = QByteArray("<FictionBook><body><p><![CDATA[") + QByteArray(600000, 'a')
                + "]]></p></body></FictionBook>";
        require(inspect(cdata, "text.fb2").result == BookPreview::Result::Ok, "Stream long CDATA");
        require(pages > 10
                        && cache->statistics().value("peak_bytes").toDouble()
                                <= documentByteBudget(),
                "Chapter cache must evict under low memory");
        lease->revoke();
        require(cache->size("book.opf") == -1
                        && cache->failure() == ResourceCache::Failure::Cancelled,
                "Revoked FictionBook source");
        request.lease = lease;
        require(!fb2->open(request, nullptr, nullptr), "Cancelled inspection");
        const auto damaged = test::zipFixture::zip({ { "legacy.fb2", cp } }, "legacy.fb2", true);
        require(inspect(damaged, request.path).result == BookPreview::Result::Unreadable,
                "Check final ZIP CRC after streaming");
        setMemorySampleProvider({});
    }
    QFile fb2Archive(fiction.path);
    require(fb2Archive.open(QIODevice::WriteOnly) && fb2Archive.write(zipped) == zipped.size(),
            "Write FB2.ZIP");
    fb2Archive.close();
    BookInspection inspectedBook;
    auto localFiction = fiction;
    localFiction.documentInspected = [](const QByteArray &, const BookRequest::LegacyDigest &) { };
    auto opened = fb2->open(localFiction, &inspectedBook, nullptr);
    require(inspectedBook.filenameFingerprint.size() == 64
                    && inspectedBook.filenameFingerprint != preview.fingerprint,
            "Compressed FictionBook has a separate basename key");
    require(opened && inspectedBook.publication.fingerprint() == preview.fingerprint,
            "ZIP identity");
    auto bookResources = opened->resources(std::make_shared<SourceLease>())({}, {}, {});
    require(bookResources->format() == ResourceCache::Format::FictionBook
                    && bookResources->readBounded("Книга.Fb2.ZIP", 1024) == xml,
            "Uncompressed FB2 source");
    for (const auto &bad : { xml, test::zipFixture::zip({ { "file.txt", xml } }),
                             test::zipFixture::zip({ { "1.fb2", xml }, { "2.fb2", xml } }),
                             test::zipFixture::zip({ { "1.fb2", xml } }, "1.fb2") })
        require(inspect(bad, fiction.path).result == BookPreview::Result::Unreadable,
                "Invalid archive");
    for (const auto *bad :
         { "<html/>", "<FictionBook/>", "<FictionBook><body/></FictionBook>", "<FictionBook><body>",
           "<!DOCTYPE FictionBook><FictionBook><body/></FictionBook>" })
        require(inspect(bad, "bad.fb2").result == BookPreview::Result::Unreadable,
                "Invalid FictionBook");
    require(inspect("<FictionBook><body><section><p>\xff</p></section></body></FictionBook>",
                    "invalid.fb2")
                            .result
                    == BookPreview::Result::Unreadable,
            "Reject invalid UTF-8 FictionBook");
    const auto legacy = inspect(
            "<?xml version='1.0' encoding='windows-1251'?><FictionBook>"
            "<description><title-info><book-title>\xca\xed\xe8\xe3\xe0</book-title></title-info></description>"
            "<body><section><p>1</p></section></body></FictionBook>",
            "legacy.fb2");
    require(legacy.title == "Книга", "Declared Windows-1251 title");
    {
        const BookRequest pages{ directory.filePath("Travel notes.txt") };
        const auto *text = registry.resolve(pages);
        require(text, "Resolve TXT");
        const QByteArray body = "Morning train.\fEvening sea.";
        QFile file(pages.path);
        require(file.open(QIODevice::WriteOnly) && file.write(body) == body.size(), "Write TXT");
        file.close();
        require(file.open(QIODevice::ReadOnly), "Read TXT");
        const auto preview = text->preview(file, pages.path, {});
        BookInspection inspection;
        auto opened = text->open(pages, &inspection, nullptr);
        require(opened && preview.result == BookPreview::Result::Ok
                        && preview.fingerprint == inspection.publication.fingerprint(),
                "Preview and opening disagree about TXT page breaks");
        auto lease = std::make_shared<SourceLease>();
        auto data = opened->resources(lease)(inspection.publication.sizes(), {}, {});
        require(data
                        && data->readBounded("Travel notes.txt", 128)
                                == "Morning train.\nEvening sea.",
                "TXT page break joined the surrounding text");
    }
    const BookRequest note{ directory.filePath("note.MaRkDoWn") };
    const auto *markdown = registry.resolve(note);
    require(markdown && markdown->id == "markdown" && registry.resolve({ "note.MD" }) == markdown
                    && registry.extensions().contains("markdown")
                    && registry.extensions().contains("md")
                    && !registry.resolve({ note.path, {}, "application/pdf" })
                    && !registry.resolve({ note.path, {}, {}, BookAccess::Native }),
            "Markdown must match only local files by suffix");
    const auto save = [&](const QByteArray &text) {
        QFile file(note.path);
        require(file.open(QIODevice::WriteOnly) && file.write(text) == text.size(),
                "write Markdown");
    };
    for (const auto &invalid : { QByteArray(), QByteArray(" \r\n"), QByteArray("a\0b", 3),
                                 QByteArray("a\fb"), QByteArray("\xff\xfe") }) {
        save(invalid);
        require(!markdown->open(note, nullptr, nullptr), "invalid Markdown was accepted");
    }
    save(QByteArray(10 * 1024 * 1024 + 1, 'a'));
    setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 192 * 1024 }; });
    require(bool(markdown->open(note, nullptr, nullptr)), "Markdown above 10 MiB fits the budget");
    setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 110 * 1024 }; });
    QFile largeNote(note.path);
    require(largeNote.open(QIODevice::ReadOnly)
                    && markdown->preview(largeNote, note.path, {}).result
                            == BookPreview::Result::Deferred
                    && largeNote.pos() == 0 && !markdown->open(note, nullptr, nullptr),
            "Check the Markdown budget before reading or opening");
    largeNote.close();
    setMemorySampleProvider({});
    save("\xef\xbb\xbf# Hi");
    BookInspection inspected;
    auto endpoint = markdown->open(note, &inspected, nullptr);
    require(endpoint && endpoint->active() && !endpoint->port(), "open a short UTF-8 note");
    require(Publication::document("new.md", "# Hi").fingerprint()
                            == inspected.publication.fingerprint()
                    && Publication::document("new.txt", "# Hi").fingerprint()
                            != inspected.publication.fingerprint(),
            "Use the document format and normalized bytes, independent of the basename");
    auto access = std::make_shared<SourceLease>();
    auto factory = endpoint->resources(access);
    endpoint.reset();
    auto noteResources = factory(inspected.publication.sizes(), {}, {});
    require(noteResources && noteResources->format() == ResourceCache::Format::Markdown
                    && noteResources->fresh()->format() == ResourceCache::Format::Markdown
                    && noteResources->readBounded("note.MaRkDoWn", 4) == "# Hi"
                    && !noteResources->contains("../other.md")
                    && !noteResources->contains("https://example.org/image.png"),
            "a Markdown provider supplies only its named document");
    save("# Ho");
    BookInspection changed;
    auto replacement = markdown->open(note, &changed, nullptr);
    require(replacement && changed.publication.fingerprint() != inspected.publication.fingerprint(),
            "a same-length Markdown change kept the old cache key");
    auto changedResources = replacement->resources(access)({}, {}, {});
    require(!noteResources->rebind(*changedResources)
                    && noteResources->rebind(*noteResources->fresh()),
            "Only identical standalone bytes may rebind a retained document");
    access->revoke();
    require(noteResources->fresh()->readBounded("note.MaRkDoWn", 4).isEmpty(),
            "a revoked Markdown source still returned its text");

    {
        QRandomGenerator random(42);
        QByteArray text(2 * ResourceCache::blockBytes, Qt::Uninitialized);
        for (auto &c : text)
            c = char('a' + random.bounded(26));
        QBuffer input;
        input.setData(test::zipFixture::zip({ { "large.xhtml", text } }, {}, true));
        ZipResource large;
        require(input.size() > ResourceCache::blockBytes && input.open(QIODevice::ReadOnly)
                        && large.open(input, "large.xhtml"),
                "Open a chapter spanning multiple compressed input blocks");
        QByteArray decoded;
        while (large.valid() && !large.finished())
            decoded += large.next();
        require(large.valid() && decoded == text && large.packedPayload().isEmpty(),
                "Never offer a partial input buffer for chapter reuse");
    }

    // Once inspected, reading the first member must not visit the directory again.
    class Archive : public QBuffer
    {
    public:
        qint64 limit = 0;

        qint64 readData(char *data, qint64 length) override
        {
            if (limit && pos() + length > limit)
                return -1;
            return QBuffer::readData(data, length);
        }
    } archive;

    archive.setData(test::zipFixture::zip(files));
    require(archive.open(QIODevice::ReadOnly | QIODevice::Unbuffered), "open test archive");
    ZipResourceIndex index;
    Publication publication;
    require(publication.inspect(archive, nullptr, nullptr, &index), "inspect test archive");
    archive.limit = archive.size() - 22;
    ZipResource stream;
    require(stream.open(archive, "mimetype", index) && stream.next() == files["mimetype"]
                    && stream.finished() && stream.valid(),
            "first resource reread the archive trailer");
    auto rejected = std::make_shared<std::atomic_bool>(false);
    // Linux FAT can assign a new inode after the last descriptor closes.
    write();
    {
        auto source = epub->open(request, nullptr, nullptr);
        require(bool(source), "open publication for descriptor check");
        auto cache = source->resources(std::make_shared<SourceLease>())(sizes(), {}, rejected);
        source.reset();
        const int fd = test::openDescriptor(path);
        require(fd >= 0, "resource cache lost the inspected inode between reads");
        require(test::closeOnExec(fd), "Do not pass the publication to a child process");
        cache.reset();
        struct stat current{};
        require(::fstat(fd, &current) == -1, "closed publication retained its descriptor");
    }
    for (bool compressed : { false, true }) {
        write(compressed);
        ZipResource chapter;
        require(chapter.open(path, "chapter.xhtml") && chapter.packedPayload().isEmpty()
                        && chapter.next() == files["chapter.xhtml"] && chapter.finished(),
                "Only a completed chapter can supply a validated payload");
        auto payload = chapter.packedPayload();
        require(payload.isEmpty() == !compressed, "Only retain compressed chapter input");
        if (compressed) {
            auto independent = localResourceFactory(path, std::make_shared<SourceLease>())(
                    sizes(), {}, rejected);
            independent->retainForPagination();
            require(independent->size("chapter.xhtml") == files["chapter.xhtml"].size()
                            && independent->forPagination()->statistics()["allocated_bytes"].toInt()
                                    == 0,
                    "An uninspected archive offered chapter bytes for reuse");
            require(chapter.open(path, "chapter.xhtml") && chapter.samePayload(payload),
                    "Identical compressed bytes failed verification");
            payload[0] = char(payload.at(0) ^ 1);
            require(!chapter.samePayload(payload) && chapter.next() == files["chapter.xhtml"],
                    "Payload verification accepted a difference or consumed the stream");
        }
        BookInspection inspection;
        auto source = epub->open(request, &inspection, nullptr);
        require(inspection.path == path && inspection.publication.sizes() == sizes(),
                "inspection belongs to the selected source");
        require(source && source->active() && source->port() == 0,
                "Local publication created a network endpoint");
        auto lease = std::make_shared<SourceLease>();
        auto reopened = epub->open(request, &inspection, nullptr);
        require(reopened && !inspection.index.empty(), "reuse the opening's checked directory");
        auto factory = reopened->resources(lease);
        std::thread worker([&] {
            auto cache = factory(sizes(), "sans-serif", rejected);
            {
                ResourceCache::ReadBatch batch;
                require(cache->readOptional("mimetype", 100, &batch) == files["mimetype"]
                                && batch.archive.isOpen(),
                        "A batch did not open the archive");
                const int handle = batch.archive.handle();
                require(cache->readOptional("book.opf", 100, &batch) == files["book.opf"]
                                && batch.archive.handle() == handle,
                        "A second member could not use the same archive");
            }
            require(cache->readBounded("data.bin", ResourceCache::budgetBytes) == files["data.bin"],
                    "Block read differs");
            const auto requests = cache->statistics()["requests"].toInt();
            require(cache->readBounded("data.bin", ResourceCache::budgetBytes) == files["data.bin"]
                            && cache->statistics()["requests"].toInt() == requests,
                    "Cached bytes were read again");
            cache->retainForPagination();
            require(cache->readBounded("chapter.xhtml", ResourceCache::budgetBytes)
                                    == files["chapter.xhtml"]
                            && !rejected->load(),
                    "Recoverable chapter HTML was rejected as package XML");
            require(cache->size("empty.bin") == 0, "Empty resource failed");
            auto pages = cache->forPagination();
            auto revoked = cache->forPagination();
            require(cache->fresh()->statistics()["allocated_bytes"].toInt() == 0,
                    "A fresh opening inherited chapter bytes");
            const auto before = pages->statistics()["requests"].toInt();
            require(pages->readBounded("chapter.xhtml", 1024) == files["chapter.xhtml"]
                            && pages->statistics()["requests"].toInt() == before + 1
                            && pages->statistics()["loads"].toInt() == (compressed ? 0 : 1),
                    "Only verified deflated chapters can skip the second decode");
            lease->revoke();
            require(revoked->size("chapter.xhtml") < 0
                            && revoked->failure() == ResourceCache::Failure::Cancelled,
                    "Pagination reused a revoked chapter");
            require(cache->readBounded("data.bin", ResourceCache::budgetBytes).isNull()
                            && cache->failure() == ResourceCache::Failure::Cancelled,
                    "Revocation allowed cached bytes to be read");
        });
        worker.join();
        auto batchCache =
                reopened->resources(std::make_shared<SourceLease>())(sizes(), {}, rejected);
        ResourceCache::ReadBatch batch;
        require(batchCache->readOptional("mimetype", 100, &batch) == files["mimetype"],
                "Cannot start a scan before replacement");
        batchCache->retainForPagination();
        require(batchCache->size("chapter.xhtml") == files["chapter.xhtml"].size(),
                "Read chapter before replacement");
        auto pages = batchCache->forPagination();
        auto detached = batchCache->forPagination();
        batchCache->releaseBytes();
        require(detached->readBounded("chapter.xhtml", 1024) == files["chapter.xhtml"]
                        && detached->statistics()["loads"].toInt() == (compressed ? 0 : 1),
                "Releasing the estimate cache invalidated the pagination snapshot");
        require(QFile::rename(path, path + ".original"), "move inspected file");
        require(QFile::copy(path + ".original", path), "replace with identical bytes");
        require(pages->size("chapter.xhtml") < 0,
                "Pagination reused a chapter from a replaced archive");
        require(batchCache->readOptional("book.opf", 100, &batch).isNull(),
                "A batch accepted an archive replaced during the scan");
        require(!epub->open(request, &inspection, nullptr), "accepted a replaced archive");
        require(!stream.open(path, "mimetype", inspection.index),
                "reindexed a replacement after publication inspection");
        require(QFile::remove(path + ".original"), "remove original test file");
    }
    write();
    {
        // Moving the parent leaves the open file's change time untouched.
        QDir root(directory.path());
        const auto nested = root.filePath("shelf/book.epub");
        require(root.mkdir("shelf") && QFile::copy(path, nested), "Create nested EPUB");
        auto source = epub->open({ nested, "nested" }, nullptr, nullptr);
        require(bool(source), "Inspect nested EPUB");
        auto cache = source->resources(std::make_shared<SourceLease>())(sizes(), {}, rejected);
        ResourceCache::ReadBatch batch;
        require(cache->readOptional("mimetype", 100, &batch) == files["mimetype"],
                "Open nested archive");
        require(root.rename("shelf", "previous") && root.mkdir("shelf")
                        && QFile::copy(path, nested),
                "Replace parent with an identical book");
        require(cache->readOptional("book.opf", 100, &batch).isNull(),
                "Batch kept reading a book under a renamed parent");
    }
    {
        auto lease = std::make_shared<SourceLease>();
        lease->cancel();
        auto cache = localResourceFactory(path, lease)(sizes(), {}, rejected);
        require(cache->size("data.bin") < 0
                        && cache->failure() == ResourceCache::Failure::Cancelled,
                "Cancelled opening read the archive");
    }
    {
        auto cache =
                localResourceFactory(path, std::make_shared<SourceLease>())(sizes(), {}, rejected);
        require(cache->readBounded("data.bin", 100).isNull()
                        && cache->failure() == ResourceCache::Failure::Limit,
                "Local reads bypassed inspection limits");
        cache->retryAfterFailure();
        require(cache->size("data.bin") == files["data.bin"].size(),
                "A bounded inspection prevented a normal read");
        cache->releaseBytes();
        files["data.bin"].fill('b');
        write();
        require(cache->size("data.bin") < 0 && cache->failure() == ResourceCache::Failure::Changed,
                "Changed resource bytes were reused");
        cache->retryAfterFailure();
        require(cache->failure() == ResourceCache::Failure::Changed && !cache->error().isEmpty(),
                "Retry cleared changed local bytes");
        auto renewed =
                localResourceFactory(path, std::make_shared<SourceLease>())(sizes(), {}, rejected);
        require(renewed->readBounded("data.bin", ResourceCache::budgetBytes) == files["data.bin"],
                "New lease kept old bytes");
    }
    for (bool compressed : { false, true }) {
        // The fingerprint of a member read from the archive is the CRC-32
        // of the archive directory. A loader without an archive gets the
        // same fingerprint from the bytes, so the two can be compared.
        write(compressed);
        auto archive =
                localResourceFactory(path, std::make_shared<SourceLease>())(sizes(), {}, rejected);
        require(archive->readBounded("data.bin", ResourceCache::budgetBytes) == files["data.bin"],
                "Cannot read the member for its fingerprint");
        const auto bytesOnly = [&](QByteArray bytes) {
            ResourceCache cache(
                    sizes().keys(),
                    [bytes](const QString &, const ResourceCache::Sink &sink, QString *) {
                        return sink(bytes.constData(), bytes.size());
                    },
                    std::make_shared<std::atomic_bool>(false));
            require(cache.readBounded("data.bin", ResourceCache::budgetBytes) == bytes,
                    "Cannot read the bytes for their fingerprint");
            return archive->fresh()->rebind(cache);
        };
        auto other = files["data.bin"];
        other[0] = other[0] == 'x' ? 'y' : 'x';
        require(bytesOnly(files["data.bin"]) && !bytesOnly(other),
                "The archive CRC-32 and the CRC-32 of the same bytes are not one fingerprint");
    }
    for (bool compressed : { false, true }) {
        write(compressed, true);
        auto cache =
                localResourceFactory(path, std::make_shared<SourceLease>())(sizes(), {}, rejected);
        require(cache->size("data.bin") < 0 && cache->failure() == ResourceCache::Failure::Transfer,
                "Invalid resource CRC was accepted");
        ResourceCache::ReadBatch batch;
        require(cache->fresh()
                        ->readOptional("data.bin", ResourceCache::budgetBytes, &batch)
                        .isNull(),
                "A batch accepted an invalid resource CRC");
    }
    strings::showKeys(false);
    const auto xmlError = strings::get("error.publication_package_xml_is_invalid");
    require(xmlError != QStringLiteral("error.publication_package_xml_is_invalid"),
            "Malformed package XML has no display message");
    for (const auto &xml :
         { QByteArray(), QByteArray("<package>"), QByteArray("<package><broken></package>") }) {
        files["book.opf"] = xml;
        write();
        rejected->store(false);
        auto cache =
                localResourceFactory(path, std::make_shared<SourceLease>())(sizes(), {}, rejected);
        require(cache->size("book.opf") < 0 && rejected->load(),
                "Malformed package XML was accepted");
        require(cache->error() == xmlError, "Malformed package XML lost its display message");
    }
    files["book.opf"] = "<package/>";
    {
        QByteArray png = QByteArray::fromHex("89504e470d0a1a0a0000000d49484452");
        auto dimension = [&](quint32 value) {
            value = qToBigEndian(value);
            png.append(reinterpret_cast<const char *>(&value), 4);
        };
        dimension(64);
        dimension(80);
        png.resize(300 * 1024);
        files["image.png"] = png;
        write();
        auto cache =
                localResourceFactory(path, std::make_shared<SourceLease>())(sizes(), {}, rejected);
        require(cache->deferredImageSize("image.png") == QSize(64, 80)
                        && cache->statistics()["allocated_bytes"].toDouble() == 0,
                "Image dimension probe filled the source cache");
        const auto huge = qToBigEndian(quint32(8000));
        png.replace(16, 4, reinterpret_cast<const char *>(&huge), 4);
        png.replace(20, 4, reinterpret_cast<const char *>(&huge), 4);
        files["image.png"] = png;
        write();
        cache = localResourceFactory(path, std::make_shared<SourceLease>())(sizes(), {}, rejected);
        require(cache->readBounded("image.png", ResourceCache::budgetBytes).startsWith("<svg"),
                "Oversized bitmap escaped the pixel limit");
        auto oversized = sizes();
        oversized["image.png"] = ResourceCache::budgetBytes + 1;
        cache = localResourceFactory("/missing.epub",
                                     std::make_shared<SourceLease>())(oversized, {}, rejected);
        require(cache->readBounded("image.png", ResourceCache::budgetBytes).startsWith("<svg"),
                "Oversized image source was read instead of replaced");
    }
    files["META-INF/license.lcpl"] = "{}";
    write();
    require(!native::openLocalPublication(path), "Local backend accepted a protected publication");
    std::puts(
            "PASS: local worker reads, stored and deflated CRCs, cache reuse, limits, image probes, cancellation and revocation");
}
