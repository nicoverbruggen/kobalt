#include "check.h"
#include "open_descriptor.h"
#include "zip_fixture.h"
#include "publication/book_provider.h"
#include "publication/local_resources.h"
#include "publication/publication.h"
#include "support/strings.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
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
    require(!registry.resolve({ "title.txt" }) && !registry.resolve({ "title.mdown" })
                    && !registry.resolve({ "title.mkd" })
                    && !registry.resolve({ path, {}, "application/pdf" })
                    && !registry.resolve({ path, {}, {}, BookAccess::Native }),
            "unknown, different media type and native-only requests stay unsupported");
    require(!epub->open(request, nullptr, nullptr), "recognized but missing file fails to open");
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
                                 QByteArray("\xff\xfe"), QByteArray(10 * 1024 * 1024 + 1, 'a') }) {
        save(invalid);
        require(!markdown->open(note, nullptr, nullptr), "invalid Markdown was accepted");
    }
    save("\xef\xbb\xbf# Hi");
    BookInspection inspected;
    auto endpoint = markdown->open(note, &inspected, nullptr);
    require(endpoint && endpoint->active() && !endpoint->port(), "open a short UTF-8 note");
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
    require(markdown->open(note, &changed, nullptr)
                    && changed.publication.fingerprint() != inspected.publication.fingerprint(),
            "a same-length Markdown change kept the old cache key");
    access->revoke();
    require(noteResources->fresh()->readBounded("note.MaRkDoWn", 4).isEmpty(),
            "a revoked Markdown source still returned its text");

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
            require(cache->readBounded("chapter.xhtml", ResourceCache::budgetBytes)
                                    == files["chapter.xhtml"]
                            && !rejected->load(),
                    "Recoverable chapter HTML was rejected as package XML");
            require(cache->size("empty.bin") == 0, "Empty resource failed");
            lease->revoke();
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
        require(QFile::rename(path, path + ".original"), "move inspected file");
        require(QFile::copy(path + ".original", path), "replace with identical bytes");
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
