#include "check.h"
#include "epub_fixture.h"
#include "engine_fixtures.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/engine_document.h"
#include "engine/blaze/crengine/qimagescale/qimagescale_p.h"
#include "publication/resource_cache.h"
#include <QBuffer>
#include <QGuiApplication>
#include <QImageReader>
#include <QPainter>
#include <QTemporaryDir>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>

using namespace kobalt;

namespace {
QImage plate(int width, int height, bool alpha)
{
    QImage image(width, height, alpha ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    image.fill(alpha ? Qt::transparent : Qt::white);
    QPainter painter(&image);
    QLinearGradient gradient(0, 0, width, height);
    gradient.setColorAt(0, QColor(20, 40, 160, alpha ? 200 : 255));
    gradient.setColorAt(1, QColor(240, 200, 40, alpha ? 120 : 255));
    painter.fillRect(QRect(width / 10, height / 10, width * 8 / 10, height * 8 / 10), gradient);
    for (int i = 0; i < 40; ++i) {
        painter.setPen(QPen(QColor((i * 53) % 256, (i * 97) % 256, (i * 31) % 256), 1 + i % 7));
        painter.drawLine(i * width / 40, 0, width - i * width / 40, height);
    }
    return image;
}

void checkRowScaler(int sw, int sh, int dw, int dh)
{
    QImage source = plate(sw, sh, true);
    CRe::SmoothRowScaler scaler(sw, sh, dw, dh);
    for (int y = 0; y < sh; ++y)
        scaler.addRow(y, reinterpret_cast<const unsigned int *>(source.constScanLine(y)));
    std::unique_ptr<unsigned char, decltype(&std::free)> reference(
            CRe::qSmoothScaleImage(source.bits(), sw, sh, false, dw, dh), std::free);
    require(reference && scaler.result()
                    && std::memcmp(scaler.result(), reference.get(), size_t(dw) * dh * 4) == 0,
            "The streamed image differs from the full area filter");
}

void checkTransparentEdges()
{
    // Inverted alpha. Each pair of rows has a half-opaque red stroke on
    // transparent white beside solid black, which needs the full opacity sum.
    unsigned int pixels[16] = {};
    for (int y = 0; y < 4; ++y) {
        pixels[y * 4] = 0x7fff0000;
        pixels[y * 4 + 1] = 0xffffffff;
    }
    std::unique_ptr<unsigned char, decltype(&std::free)> scaled(
            CRe::qSmoothScaleImage(reinterpret_cast<unsigned char *>(pixels), 4, 4, false, 2, 2),
            std::free);
    const auto *out = reinterpret_cast<const unsigned int *>(scaled.get());
    require(out && out[0] == 0xbfff0000 && out[1] == 0,
            "Downscaling changed edge color or opacity");
}

QByteArray encoded(const QImage &image, const char *format)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    require(image.save(&buffer, format, 90), "Cannot encode a test image");
    return bytes;
}

// Like the publication's resources: images are deferred until a draw asks
// for their pixels.
std::shared_ptr<ResourceCache> deferredResources(const test::BookFiles &files)
{
    return std::make_shared<ResourceCache>(
            files.keys(),
            ResourceCache::Access{
                    [files](const QString &name, const ResourceCache::Sink &sink, QString *) {
                        const auto bytes = files.value(name);
                        return sink(bytes.constData(), bytes.size());
                    },
                    {},
                    {},
                    [files](const QString &name) {
                        if (!name.endsWith(".jpg") && !name.endsWith(".png"))
                            return QSize();
                        auto bytes = files.value(name);
                        QBuffer buffer(&bytes);
                        buffer.open(QIODevice::ReadOnly);
                        return QImageReader(&buffer).size();
                    } });
}

qint64 statistic(const ResourceCache &resources, const char *name)
{
    return qint64(resources.statistics().value(QLatin1String(name)).toDouble());
}

ResourceCache::DecodedPixels pixels(int count, quint32 value)
{
    return std::make_shared<const std::vector<quint32>>(size_t(count), value);
}

// A low-memory retry gives up the pixels, but the next draw still knows which
// plates to invert. Another layout can still own the same pixels.
void checkDecodedPurge()
{
    ResourceCache resources({ "ink", "photo" }, ResourceCache::Loader{},
                            std::make_shared<std::atomic_bool>(false));
    resources.keepInversionVerdict("ink", true);
    resources.keepInversionVerdict("photo", false);
    resources.setPreferredDecodedImages({ "ink" });
    const auto ink = pixels(128, 1);
    const qint64 bytes = (128 + 64) * 4;
    for (qint64 request : { qint64(-1), bytes, bytes + 1 }) {
        resources.keepDecodedImage("ink", QSize(16, 8), ink);
        resources.keepDecodedImage("photo", QSize(8, 8), pixels(64, 2));
        auto other = resources.fresh();
        other->keepDecodedImages(resources);
        ResourceCache::GrowthPause pause(resources);
        require(resources.purgeDecoded(0) == 0 && resources.decodedBytes() == bytes,
                "A zero-byte purge dropped pixels");
        require(resources.purgeDecoded(request) == bytes && resources.decodedBytes() == 0
                        && statistic(resources, "decoded_images") == 0
                        && resources.purgeDecoded(-1) == 0,
                "A full purge did not release exactly the cached bytes");
        require(resources.inversionVerdict("ink") == 1 && resources.inversionVerdict("photo") == 0
                        && resources.preferredDecodedImages().contains("ink"),
                "A purge forgot a dark-mode decision or bookmark");
        resources.keepDecodedImage("ink", QSize(16, 8), ink);
        require(resources.decodedBytes() == 0 && other->decodedBytes() == bytes
                        && other->decodedImage("ink", QSize(16, 8)) == ink,
                "A purge ended a build pause or cleared another layout's pixels");
    }
    resources.keepDecodedImage("ink", QSize(16, 8), ink);
    resources.setDecodedMemoryLimit(0);
    require(resources.decodedBytes() == 0 && resources.inversionVerdict("ink") == 1,
            "A zero memory limit must drop pixels but keep the inversion decision");
    resources.clearDecoded();
    require(resources.inversionVerdict("ink") == -1, "A retired layout kept an image decision");
}
} // namespace

// A page that leaves the page cache draws its images from their decoded
// pixels, with the same result as a decode.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    checkDecodedPurge();
    checkTransparentEdges();
    checkRowScaler(3, 3, 2, 2);
    checkRowScaler(37, 34, 36, 17);
    checkRowScaler(121, 33, 17, 18);
    checkRowScaler(37, 35, 37, 17);
    checkRowScaler(1600, 2560, 806, 1288);

    // The store keeps the most recently drawn images within its budget.
    {
        ResourceCache resources({ "a.png" }, ResourceCache::Loader{},
                                std::make_shared<std::atomic_bool>(false));
        resources.setDecodedBudget(3 * 100 * 4);
        resources.keepDecodedImage("a", QSize(10, 10), pixels(100, 1));
        resources.keepDecodedImage("b", QSize(10, 10), pixels(100, 2));
        resources.keepDecodedImage("c", QSize(10, 10), pixels(100, 3));
        require(resources.decodedImage("a", QSize(10, 10)), "A kept image was not found");
        require(!resources.decodedImage("a", QSize(10, 11)),
                "An image drawn at another size matched");
        // "a" was drawn last, so "b" is the oldest.
        resources.keepDecodedImage("d", QSize(10, 10), pixels(100, 4));
        require(!resources.decodedImage("b", QSize(10, 10))
                        && resources.decodedImage("a", QSize(10, 10))
                        && resources.decodedImage("c", QSize(10, 10))
                        && resources.decodedImage("d", QSize(10, 10)),
                "The budget dropped another image than the oldest");
        require(statistic(resources, "decoded_bytes") == 3 * 100 * 4,
                "Decoded bytes were not counted");
        resources.keepDecodedImage("huge", QSize(40, 40), pixels(1600, 5));
        require(!resources.decodedImage("huge", QSize(40, 40))
                        && statistic(resources, "decoded_images") == 3,
                "An image larger than the budget replaced the others");
        resources.setDecodedBudget(100 * 4);
        require(statistic(resources, "decoded_images") == 1, "A smaller budget kept too much");
        resources.releaseBytes();
        require(statistic(resources, "decoded_images") == 0
                        && statistic(resources, "decoded_bytes") == 0,
                "Released bytes kept decoded images");
        // An image kept at an old size goes first, then the least recently
        // drawn. Images on bookmarked pages go last.
        resources.setDecodedBudget(3 * 100 * 4);
        resources.setPreferredDecodedImages({ "marked" });
        resources.keepDecodedImage("marked", QSize(10, 10), pixels(100, 1));
        resources.keepDecodedImage("a", QSize(10, 10), pixels(100, 2));
        resources.keepDecodedImage("a", QSize(10, 9), pixels(90, 3));
        resources.keepDecodedImage("b", QSize(10, 10), pixels(100, 4));
        require(!resources.decodedImage("a", QSize(10, 10))
                        && resources.decodedImage("a", QSize(10, 9))
                        && resources.decodedImage("marked", QSize(10, 10)),
                "An image at its old size was not dropped first");
        resources.keepDecodedImage("c", QSize(10, 10), pixels(100, 5));
        require(resources.decodedImage("marked", QSize(10, 10))
                        && !resources.decodedImage("b", QSize(10, 10)),
                "A bookmarked image was dropped before an older one");
        // An old size goes first also for a bookmarked image, and the old
        // size of an image being kept again counts as old.
        resources.keepDecodedImage("marked", QSize(10, 8), pixels(80, 7));
        require(!resources.decodedImage("marked", QSize(10, 10))
                        && resources.decodedImage("marked", QSize(10, 8))
                        && resources.decodedImage("c", QSize(10, 10)),
                "A bookmarked image's old size outlived a current image");
        resources.keepDecodedImage("marked", QSize(10, 10), pixels(100, 1));
        // Free memory can lower the limit below the budget, and raise it again.
        resources.setDecodedMemoryLimit(100 * 4);
        require(statistic(resources, "decoded_images") == 1
                        && resources.decodedImage("marked", QSize(10, 10)),
                "A memory limit kept too much, or dropped the bookmarked image");
        resources.setDecodedMemoryLimit(-1);
        resources.keepDecodedImage("d", QSize(10, 10), pixels(100, 6));
        require(statistic(resources, "decoded_images") == 2, "No limit did not restore the budget");
        // A new layout keeps the images and the preference. The old layout
        // keeps them too until it is retired, so a failed switch loses none.
        auto fresh = resources.fresh();
        fresh->keepDecodedImages(resources);
        require(fresh->preferredDecodedImages().contains("marked")
                        && statistic(*fresh, "decoded_images") == 2
                        && statistic(resources, "decoded_images") == 2,
                "A new layout lost the bookmarked images, or took them from the old one");

        // An image of another spine item goes before the ones of the spine
        // item that the reader is in, even when those are older.
        {
            ResourceCache ranked({ "a.png" }, ResourceCache::Loader{},
                                 std::make_shared<std::atomic_bool>(false));
            ranked.setDecodedBudget(3 * 100 * 4);
            ranked.setCurrentDecodedChapter("one.xhtml");
            ranked.keepDecodedImage("a", QSize(10, 10), pixels(100, 1), "one.xhtml");
            ranked.keepDecodedImage("b", QSize(10, 10), pixels(100, 2), "two.xhtml");
            ranked.keepDecodedImage("c", QSize(10, 10), pixels(100, 3), "one.xhtml");
            require(statistic(ranked, "decoded_elsewhere") == 1,
                    "The other spine item was not counted");
            ranked.keepDecodedImage("d", QSize(10, 10), pixels(100, 4), "one.xhtml");
            require(!ranked.decodedImage("b", QSize(10, 10))
                            && ranked.decodedImage("a", QSize(10, 10)),
                    "An image of the current spine item went before one of another");
            ranked.setCurrentDecodedChapter("two.xhtml");
            ranked.keepDecodedImage("e", QSize(10, 10), pixels(100, 5), "two.xhtml");
            require(ranked.decodedImage("e", QSize(10, 10))
                            && statistic(ranked, "decoded_images") == 3
                            && statistic(ranked, "decoded_elsewhere") == 2,
                    "The ranking did not follow the reader to another spine item");
        }

        // A purge frees images in eviction order, as far as asked.
        resources.setDecodedMemoryLimit(-1);
        resources.setPreferredDecodedImages({ "marked" });
        resources.keepDecodedImage("p", QSize(10, 10), pixels(100, 8));
        resources.keepDecodedImage("q", QSize(10, 10), pixels(100, 9));
        const auto before = statistic(resources, "decoded_images");
        require(resources.purgeDecoded(1) == 100 * 4
                        && statistic(resources, "decoded_images") == before - 1
                        && resources.decodedImage("marked", QSize(10, 10)),
                "A purge freed more than asked, or a bookmarked image first");
        // While a whole-book build runs, draws keep no new images but still
        // use the kept ones.
        {
            auto paused = resources.fresh();
            paused->keepDecodedImages(resources);
            const auto kept = statistic(*paused, "decoded_images");
            {
                // A build that started on the old layout pauses the new one.
                ResourceCache::GrowthPause pause(resources);
                paused->keepDecodedImage("new", QSize(10, 10), pixels(100, 10));
                require(!paused->decodedImage("new", QSize(10, 10))
                                && paused->decodedImage("marked", QSize(10, 10))
                                && statistic(*paused, "decoded_images") == kept,
                        "A paused cache kept a new image, or lost a kept one");
            }
            paused->keepDecodedImage("new", QSize(10, 10), pixels(100, 10));
            require(paused->decodedImage("new", QSize(10, 10)),
                    "The cache did not keep images again after the build");
        }
        require(resources.purgeDecoded(-1) > 0 && statistic(resources, "decoded_images") == 0,
                "A full purge kept images");

        resources.setDecodedBudget(0);
        resources.keepDecodedImage("a", QSize(10, 10), pixels(100, 1));
        require(!resources.keepsDecodedImages() && !resources.decodedImage("a", QSize(10, 10)),
                "A budget of 0 kept an image");
    }

    // A JPEG larger than the page decodes at a reduced size and goes through
    // the row scaler. A PNG with alpha is scaled after its decode.
    test::BookFiles files;
    files["mimetype"] = "application/epub+zip";
    files["META-INF/container.xml"] =
            "<container version='1.0' xmlns='urn:oasis:names:tc:opendocument:xmlns:container'>"
            "<rootfiles><rootfile full-path='OPS/book.opf' "
            "media-type='application/oebps-package+xml'/></rootfiles></container>";
    files["OPS/book.opf"] =
            "<package xmlns='http://www.idpf.org/2007/opf' version='2.0'><metadata/><manifest>"
            "<item id='c' href='chapter.xhtml' media-type='application/xhtml+xml'/>"
            "<item id='j' href='big.jpg' media-type='image/jpeg'/>"
            "<item id='p' href='big.png' media-type='image/png'/></manifest>"
            "<spine><itemref idref='c'/></spine></package>";
    files["OPS/chapter.xhtml"] =
            "<html xmlns='http://www.w3.org/1999/xhtml'><body><p>Text before the plates.</p>"
            "<div style='page-break-before:always'><img src='big.jpg' style='width:100%'/></div>"
            "<div style='page-break-before:always'><img src='big.png' style='width:80%'/></div>"
            "<p style='page-break-before:always'>Text after the plates.</p></body></html>";
    files["OPS/big.jpg"] = encoded(plate(1600, 2400, false), "JPG");
    files["OPS/big.png"] = encoded(plate(900, 1300, true), "PNG");
    const auto sizes = test::resourceSizes(files);
    const QSize page(600, 800);

    const auto open = [&](const std::shared_ptr<ResourceCache> &resources,
                          EngineDocument &document) {
        QString error;
        require(document.openResources(resources, sizes, page, {}, &error), qPrintable(error));
        require(resources->loadImage("OPS/big.jpg") && resources->loadImage("OPS/big.png"),
                "The plates did not load");
    };

    // The same diagram on transparent white and transparent black must match.
    const auto diagram = [&](QRgb paper) {
        QImage lines(960, 600, QImage::Format_Indexed8);
        lines.setColorTable({ paper, qRgb(0, 0, 0) });
        lines.fill(0);
        for (int x = 80; x < 880; ++x) {
            lines.setPixel(x, 500, 1);
            lines.setPixel(x, 500 - (x - 80) / 2, 1);
        }
        for (int y = 100; y <= 500; ++y)
            lines.setPixel(879, y, 1);
        auto book = files;
        book["OPS/chapter.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><body>"
                                    "<img src='big.png' style='width:480px'/></body></html>";
        book["OPS/big.png"] = encoded(lines, "PNG");
        require(book["OPS/big.png"].contains("tRNS"), "Missing palette transparency");
        auto resources = deferredResources(book);
        resources->setDecodedBudget(4 * 960 * 600);
        EngineDocument model(test::readerFonts());
        QString error;
        require(model.openResources(resources, test::resourceSizes(book), page, {}, &error),
                qPrintable(error));
        require(resources->loadImage("OPS/big.png"), "Diagram did not load");
        const auto first = model.image(0);
        EngineDocument replay(test::readerFonts());
        require(replay.openResources(resources, test::resourceSizes(book), page, {}, &error),
                qPrintable(error));
        require(first == replay.image(0) && statistic(*resources, "decoded_hits") > 0,
                "Diagram changed on cached replay");
        return first;
    };
    require(diagram(qRgba(0, 0, 0, 0)) == diagram(qRgba(255, 255, 255, 0)),
            "Transparent white weakened the diagram lines");
    auto uncachedResources = deferredResources(files);
    uncachedResources->setDecodedBudget(0);
    EngineDocument uncached(test::readerFonts());
    open(uncachedResources, uncached);

    {
        QTemporaryDir directory;
        require(directory.isValid(), "Cannot create a document cache");
        auto resources = deferredResources(files);
        EngineDocument book(test::readerFonts());
        open(resources, book);
        book.setDocumentCache(directory.path(), QByteArray(64, 'a'), "test", 100000);
        require(book.goTo(book.pageStart(1)) && book.page() == 1, "Cannot reach the JPEG");
        const auto shown = book.image(1);
        book.image(0);
        setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 250 * 1024, 100 * 1024 }; });
        book.releaseImages(true);
        require(book.cachedPages() == 1 && statistic(*resources, "decoded_bytes") == 0
                        && statistic(*resources, "ready_images") == 0,
                "The idle book kept neighbours or source images");
        require(book.rebindResources(deferredResources(files), sizes)
                        && book.image(1).cacheKey() == shown.cacheKey(),
                "Fresh access lost the finished page");
        book.setDarkMode(true);
        require(book.image(1).cacheKey() != shown.cacheKey(),
                "Changed appearance reused old pixels");
        book.releaseImages(true);
        require(!book.cachedPages(), "A deferred placeholder survived close");
        require(resources->loadImage("OPS/big.jpg"), "Cannot load the JPEG again");
        book.image(1);
        setMemorySampleProvider([] { return MemorySample{ 512 * 1024, 32 * 1024, 100 * 1024 }; });
        book.releaseImages(true);
        require(!book.cachedPages(), "The idle book kept a page under memory pressure");
        setMemorySampleProvider({});
    }

    auto cachedResources = deferredResources(files);
    EngineDocument cached(test::readerFonts());
    open(cachedResources, cached);

    require(cached.pages() == uncached.pages() && cached.pages() >= 4,
            "The plate book needs a page for each plate");
    QVector<QImage> expected;
    for (int index = 0; index < uncached.pages(); ++index)
        expected.append(uncached.image(index).copy());
    require(statistic(*uncachedResources, "decoded_images") == 0,
            "A budget of 0 kept decoded images");

    for (int index = 0; index < cached.pages(); ++index)
        require(cached.image(index) == expected[index],
                "A plate drawn through the decoded cache differs from a decode");
    require(statistic(*cachedResources, "decoded_images") == 2,
            "Both plates must be kept at their drawn size");
    const auto misses = statistic(*cachedResources, "decoded_misses");
    const auto hits = statistic(*cachedResources, "decoded_hits");

    // Another document of the same book, as after a switch between chapters
    // and the whole book, has none of these pages. It draws both plates
    // from the kept pixels.
    EngineDocument again(test::readerFonts());
    QString error;
    require(again.openResources(cachedResources, sizes, page, {}, &error), qPrintable(error));
    for (int index = 0; index < again.pages(); ++index)
        require(again.image(index) == expected[index],
                "A plate drawn again from kept pixels differs from a decode");
    require(statistic(*cachedResources, "decoded_hits") >= hits + 2
                    && statistic(*cachedResources, "decoded_misses") == misses,
            "Drawing a plate again decoded it again");

    // A new layout reads the book through new resources, which keep the
    // decoded images. Its plates draw at once, before their bytes load.
    auto handedOver = cachedResources->fresh();
    handedOver->keepDecodedImages(*cachedResources);
    require(statistic(*handedOver, "decoded_images") == 2, "The decoded images were not kept");
    EngineDocument next(test::readerFonts());
    require(next.openResources(handedOver, sizes, page, {}, &error), qPrintable(error));
    for (int index = 0; index < next.pages(); ++index)
        require(next.image(index) == expected[index],
                "A new layout drew a plate differently from its kept pixels");
    require(statistic(*handedOver, "decoded_misses") == 0
                    && statistic(*handedOver, "ready_images") == 0
                    && statistic(*handedOver, "pending_images") == 0,
            "A new layout loaded a plate whose pixels it kept");

    // Each plate is found on its own page, and text pages have none.
    QSet<QString> found;
    int jpegPage = -1;
    for (int index = 0; index < next.pages(); ++index) {
        const auto names = next.imagesOnPages({ index });
        require(names.size() <= 1, "A page listed images of another page");
        if (names.contains("OPS/big.jpg"))
            jpegPage = index;
        found += names;
    }
    require(found == QSet<QString>({ "OPS/big.jpg", "OPS/big.png" }),
            "The images on the pages were not found");
    // A bookmark on the JPEG plate's page prefers that plate.
    require(jpegPage >= 0 && next.go(jpegPage - next.page()), "Cannot go to the JPEG plate");
    next.keepImagesAt({ next.position() });
    require(handedOver->preferredDecodedImages() == QSet<QString>({ "OPS/big.jpg" }),
            "A bookmark did not prefer the image on its page");
    next.keepImagesAt({});
    require(handedOver->preferredDecodedImages().isEmpty(),
            "Removing the bookmarks kept their images preferred");

    // Two columns: pagesOf() numbers screens, and a screen holds the text
    // column and the JPEG plate's column.
    EngineDocument spread(test::readerFonts());
    auto spreadResources = cachedResources->fresh();
    require(spread.openResources(spreadResources, sizes, QSize(1200, 800), { { "columns", 2 } },
                                 &error),
            qPrintable(error));
    require(spread.imagesOnPages({ 0 }).contains("OPS/big.jpg"),
            "The first screen of two columns did not list the plate in its second column");
    spread.keepImagesAt({ spread.position() });
    require(spreadResources->preferredDecodedImages().contains("OPS/big.jpg"),
            "A bookmark on a two-column screen did not prefer its plate");

    // Each kept image knows its spine item. While the reader is in the
    // first, the plate of the second counts as elsewhere, and the other way
    // round.
    {
        auto chapters = files;
        chapters["OPS/book.opf"] =
                "<package xmlns='http://www.idpf.org/2007/opf' version='2.0'><metadata/><manifest>"
                "<item id='c1' href='one.xhtml' media-type='application/xhtml+xml'/>"
                "<item id='c2' href='two.xhtml' media-type='application/xhtml+xml'/>"
                "<item id='j' href='big.jpg' media-type='image/jpeg'/>"
                "<item id='p' href='big.png' media-type='image/png'/></manifest>"
                "<spine><itemref idref='c1'/><itemref idref='c2'/></spine></package>";
        chapters.remove("OPS/chapter.xhtml");
        chapters["OPS/one.xhtml"] =
                "<html xmlns='http://www.w3.org/1999/xhtml'><body><p>One.</p>"
                "<div style='page-break-before:always'><img src='big.jpg' style='width:100%'/></div>"
                "</body></html>";
        chapters["OPS/two.xhtml"] =
                "<html xmlns='http://www.w3.org/1999/xhtml'><body><p>Two.</p>"
                "<div style='page-break-before:always'><img src='big.png' style='width:80%'/></div>"
                "</body></html>";
        const auto chapterSizes = test::resourceSizes(chapters);
        auto chapterResources = deferredResources(chapters);
        EngineDocument book(test::readerFonts());
        require(book.openResources(chapterResources, chapterSizes, page, {}, &error),
                qPrintable(error));
        require(chapterResources->loadImage("OPS/big.jpg")
                        && chapterResources->loadImage("OPS/big.png"),
                "The chapter plates did not load");
        for (int index = 0; index < book.pages(); ++index)
            book.image(index);
        require(statistic(*chapterResources, "decoded_images") == 2
                        && statistic(*chapterResources, "decoded_elsewhere") == 1,
                "The second chapter's plate was not ranked as elsewhere");
        require(book.go(book.pages() - 1 - book.page()), "Cannot go to the second chapter");
        book.image(0);
        // With room for one image, the cache keeps the second chapter's
        // plate, where the reader now is.
        chapterResources->setDecodedBudget(statistic(*chapterResources, "decoded_bytes") - 1);
        require(statistic(*chapterResources, "decoded_images") == 1
                        && statistic(*chapterResources, "decoded_elsewhere") == 0,
                "The ranking did not move with the reader");
    }

    // Dark mode inverts a neutral illustration on white paper. Its kept
    // pixels are inverted at the drawn size, and a new layout knows the
    // verdict without the image's bytes.
    {
        QImage neutral(900, 1300, QImage::Format_RGB32);
        neutral.fill(Qt::white);
        QPainter painter(&neutral);
        for (int i = 0; i < 30; ++i) {
            const int gray = 40 + (i * 37) % 160;
            painter.setPen(QPen(QColor(gray, gray, gray), 2 + i % 5));
            painter.drawEllipse(QPoint(450, 650), 40 + i * 12, 30 + i * 15);
        }
        painter.end();
        auto darkFiles = files;
        darkFiles["OPS/big.png"] = encoded(neutral, "PNG");
        const auto darkSizes = test::resourceSizes(darkFiles);
        const QJsonObject dark{ { "dark_mode", true } };
        const auto darkOpen = [&](const std::shared_ptr<ResourceCache> &resources,
                                  EngineDocument &document, bool load) {
            require(document.openResources(resources, darkSizes, page, dark, &error),
                    qPrintable(error));
            if (load)
                require(resources->loadImage("OPS/big.jpg") && resources->loadImage("OPS/big.png"),
                        "The plates did not load");
        };
        auto plainResources = deferredResources(darkFiles);
        plainResources->setDecodedBudget(0);
        EngineDocument plain(test::readerFonts());
        darkOpen(plainResources, plain, true);
        auto keptResources = deferredResources(darkFiles);
        EngineDocument first(test::readerFonts());
        darkOpen(keptResources, first, true);
        QVector<QImage> drawn;
        for (int index = 0; index < first.pages(); ++index)
            drawn.append(first.image(index).copy());
        require(keptResources->inversionVerdict("OPS/big.png") == 1,
                "The neutral plate was not inverted in dark mode");
        // Inverting after the scale rounds in another order than inverting
        // before it: up to two levels of 255, below what e-ink shows.
        for (int index = 0; index < plain.pages(); ++index) {
            const auto reference = plain.image(index);
            int worst = 0;
            for (int y = 0; y < reference.height(); ++y)
                for (int x = 0; x < reference.width(); ++x) {
                    const QRgb a = reference.pixel(x, y), b = drawn[index].pixel(x, y);
                    worst = std::max({ worst, std::abs(qRed(a) - qRed(b)),
                                       std::abs(qGreen(a) - qGreen(b)),
                                       std::abs(qBlue(a) - qBlue(b)) });
                }
            require(worst <= 2,
                    "A kept dark-mode plate differs from a decode by more than two levels");
        }
        const auto darkHits = statistic(*keptResources, "decoded_hits");
        EngineDocument second(test::readerFonts());
        darkOpen(keptResources, second, false);
        for (int index = 0; index < second.pages(); ++index)
            require(second.image(index) == drawn[index],
                    "A dark-mode plate drawn again from kept pixels changed");
        require(statistic(*keptResources, "decoded_hits") >= darkHits + 2,
                "Dark mode decoded an inverted plate again");
        auto newLayout = keptResources->fresh();
        newLayout->keepDecodedImages(*keptResources);
        EngineDocument third(test::readerFonts());
        darkOpen(newLayout, third, false);
        for (int index = 0; index < third.pages(); ++index)
            require(third.image(index) == drawn[index],
                    "A new layout drew a dark-mode plate differently before its bytes loaded");
        require(statistic(*newLayout, "decoded_misses") == 0
                        && statistic(*newLayout, "ready_images") == 0,
                "A new layout decoded a plate whose pixels and verdict it kept");
    }

    // The whole book comes first. Kept images count as free memory, and as
    // many go as the book needs.
    {
        struct ProviderGuard
        {
            ~ProviderGuard()
            {
                setMemorySampleProvider({});
                setChapterModeOverride(-1);
            }
        } guard;

        setChapterModeOverride(1);
        const qint64 total = 512 * 1024;
        const qint64 reserve = total / 5;
        std::atomic<qint64> available{ 400 * 1024 };
        std::atomic_int samples{ 0 };
        std::atomic_int tightAfter{ -1 };
        setMemorySampleProvider([&] {
            const int n = ++samples;
            const int limit = tightAfter.load();
            return MemorySample{ total, limit >= 0 && n > limit ? 40 * 1024 : available.load(),
                                 200 * 1024 };
        });
        const auto fill = [&](const std::shared_ptr<ResourceCache> &resources,
                              EngineDocument &document) {
            require(document.openResources(resources, sizes, page, {}, &error), qPrintable(error));
            require(document.partOfBook(), "The plate book must open in chapters");
            require(resources->loadImage("OPS/big.jpg") && resources->loadImage("OPS/big.png"),
                    "The plates did not load");
            for (int index = 0; index < document.pages(); ++index)
                document.image(index);
            require(statistic(*resources, "decoded_images") == 2, "The plates were not kept");
        };

        // Without the kept images there is no room; with one of them freed
        // there is. The build purges that one and goes ahead.
        auto tightResources = deferredResources(files);
        EngineDocument tight(test::readerFonts());
        fill(tightResources, tight);
        available = reserve;
        require(tight.prepareFullDocument({}) == Engine::FullDocument::Ready,
                "Kept images stopped the whole book from being built");
        require(statistic(*tightResources, "decoded_images") == 1,
                "The build purged more images than it needed, or none");

        // A build that runs out of memory while images are kept drops them
        // and tries once more.
        available = 400 * 1024;
        auto retryResources = deferredResources(files);
        EngineDocument retry(test::readerFonts());
        fill(retryResources, retry);
        samples = 0;
        tightAfter = 2;
        require(retry.prepareFullDocument({}) == Engine::FullDocument::Stopped
                        && !retry.fullDocumentFailed(),
                "A build short of memory did not give way to kept images");
        require(statistic(*retryResources, "decoded_images") == 0,
                "The retry did not drop the kept images");
        tightAfter = -1;
        require(retry.prepareFullDocument({}) == Engine::FullDocument::Ready,
                "The retry after dropping images did not build the whole book");

        // Kept images take a quarter of the spare memory, their own bytes
        // counted as spare. As they lower MemAvailable, the limit does not
        // climb: with room for three times both plates, one plate fits.
        auto measure = deferredResources(files);
        EngineDocument measured(test::readerFonts());
        fill(measure, measured);
        const qint64 both = statistic(*measure, "decoded_bytes");
        std::shared_ptr<ResourceCache> watched = deferredResources(files);
        const qint64 base = reserve + 3 * both / 1024;
        setMemorySampleProvider([&] {
            return MemorySample{ total, base - watched->decodedBytes() / 1024, 200 * 1024 };
        });
        EngineDocument limited(test::readerFonts());
        require(limited.openResources(watched, sizes, page, {}, &error), qPrintable(error));
        require(watched->loadImage("OPS/big.jpg") && watched->loadImage("OPS/big.png"),
                "The plates did not load");
        for (int index = 0; index < limited.pages(); ++index)
            limited.image(index);
        require(statistic(*watched, "decoded_images") == 1
                        && statistic(*watched, "decoded_bytes") <= 3 * both / 4,
                "Kept images took more than a quarter of the spare memory");

        // The layout that a new one replaced lets go of its images once the
        // new one is shown, so a purge there frees their memory.
        setMemorySampleProvider([&] { return MemorySample{ total, 400 * 1024, 200 * 1024 }; });
        auto replacedResources = deferredResources(files);
        EngineDocument relaid(test::readerFonts());
        fill(replacedResources, relaid);
        require(relaid.setChapterMode(true, appearance::Patch({ { "font_pixels", 40 } }), page, {},
                                      {}),
                "The new font size was not laid out");
        require(statistic(*replacedResources, "decoded_images") == 0,
                "A replaced layout kept its decoded images");
    }

    std::puts("PASS: decoded image cache");
    return 0;
}
