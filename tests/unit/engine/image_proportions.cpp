#include "check.h"
#include "epub_fixture.h"
#include "reader_inputs.h"
#include "engine/blaze/adapter/engine_document.h"
#include "render/blue_noise.h"
#include "render/page_content.h"
#include "render/page_refresh_regions.h"
#include "support/qt_compat.h"
#include <QBuffer>
#include <QDir>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonArray>
#include <QTemporaryDir>
#include <cstdio>

static QRect redBounds(const QImage &image)
{
    QRect bounds;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            const auto pixel = image.pixel(x, y);
            if (qRed(pixel) > 200 && qGreen(pixel) < 30 && qBlue(pixel) < 30)
                bounds = bounds.united(QRect(x, y, 1, 1));
        }
    return bounds;
}

// Check the final grayscale and color levels of scaled illustrations, with
// unchanged captions, transparent backgrounds and standalone covers.
static void checkImageDithering(QMap<QString, QByteArray> data, const QJsonObject &settings)
{
    using Document = kobalt::EngineDocument;
    using Mode = kobalt::ImageDithering;
    const auto previous = kobalt::imageDithering.load();
    const auto render = [&](Mode mode, const QByteArray &body, bool dark = false, int columns = 1) {
        kobalt::imageDithering.store(mode);
        data["c.xhtml"] =
                "<html xmlns='http://www.w3.org/1999/xhtml'><body>" + body + "</body></html>";
        auto layout = settings;
        layout["columns"] = columns;
        layout["column_spacing"] = 0;
        Document model(kobalt::test::readerFonts());
        QString error;
        require(model.openResources(kobalt::test::memoryResources(data),
                                    kobalt::test::resourceSizes(data), { 800, 1000 }, layout,
                                    &error),
                qPrintable(error));
        model.setDarkMode(dark);
        const auto page = model.image(0);
        require(!page.isNull() && kobalt::pageContent(page).placeholders.isEmpty(),
                "Missing image dithering fixture");
        const auto original = model.imageAt({}, "art.png");
        require(original.size() == QSize(64, 64) && original.pixel(0, 0) == qRgb(128, 128, 128),
                "The viewer inherited the page's scaling or dithering");
        return page;
    };
    QImage art(64, 64, QImage::Format_ARGB32);
    art.fill(qRgb(128, 128, 128));
    const auto encode = [&] {
        data["art.png"].clear();
        QBuffer output(&data["art.png"]);
        require(output.open(QIODevice::WriteOnly) && art.save(&output, "PNG"),
                "Cannot encode dithering fixture");
    };
    encode();
    const QByteArray large = "<div><img src='art.png' width='700' height='700'/></div>";
    const auto cover = render(Mode::Off, large);
    require(!kobalt::pageRefreshRegions(cover).illustration.isEmpty()
                    && render(Mode::Monochrome, large) == cover
                    && render(Mode::Color, large) == cover,
            "A standalone illustration received software dithering before display dithering");
    const QByteArray caption = "<p>Caption</p>";
    const auto equation = caption + "<div role='math'><img src='art.png'/></div>";
    require(render(Mode::Monochrome, equation) == render(Mode::Off, equation),
            "Inline formula shading changed");
    for (const bool dark : { false, true }) {
        const auto before = render(Mode::Off, large + caption, dark);
        const auto after = render(Mode::Monochrome, large + caption, dark);
        const auto content = kobalt::pageContent(after);
        require(!content.imageOnly && content.images.rectangles.size() == 1,
                "Missing caption after the large illustration");
        const auto rect = content.images.rectangles.first();
        int low = 0, high = 0;
        for (int y = 0; y < after.height(); ++y)
            for (int x = 0; x < after.width(); ++x) {
                const auto pixel = after.pixel(x, y);
                if (!rect.contains(x, y)) {
                    require(pixel == before.pixel(x, y), "Dithering changed the caption");
                    continue;
                }
                low += pixel == qRgb(119, 119, 119);
                high += pixel == qRgb(136, 136, 136);
            }
        require(low > 0 && high > 0 && low + high == rect.width() * rect.height(),
                "A leading illustration with a caption missed final-size dithering");
    }

    const QByteArray column = "<div><img src='art.png' width='320' height='750'/></div>";
    for (const int count : { 1, 2 }) {
        const auto page =
                render(Mode::Monochrome,
                       count == 1 ? large + "<img src='art.png'/>" : column + column, false, count);
        const auto regions = kobalt::pageContent(page).images.rectangles;
        require(regions.size() == 2 && kobalt::pageRefreshRegions(page).illustration.isEmpty(),
                "Two illustrations must not select display dithering");
        for (const auto &rect : regions) {
            const auto gray = qRed(page.pixel(rect.center()));
            require(gray == 119 || gray == 136, "A second image left an illustration unshaded");
        }
    }

    const QRgb bands[] = { qRgb(128, 128, 128), qRgb(128, 58, 209), qRgba(0, 0, 0, 0),
                           qRgba(128, 128, 128, 128) };
    for (int y = 0; y < art.height(); ++y)
        for (int x = 0; x < art.width(); ++x)
            art.setPixel(x, y, bands[x / 16]);
    encode();
    const auto transparent = QByteArray("<div style='background-color:#b8b8b8'>")
            + "<img src='art.png' width='700' height='700'/></div>";
    for (bool dark : { false, true }) {
        const auto plain = render(Mode::Off, transparent + caption, dark);
        const auto bounds = kobalt::pageContent(plain).images.rectangles.first();
        for (auto mode : { Mode::Monochrome, Mode::Color }) {
            const auto shaded = render(mode, transparent + caption, dark);
            for (int band = 0; band < 4; ++band) {
                const int x = bounds.left() + (2 * band + 1) * bounds.width() / 8;
                const int y = bounds.center().y();
                const auto pixel = plain.pixel(x, y);
                const auto expected = band == 2
                        ? pixel
                        : kobalt::blueNoisePixel(pixel, x, y, mode == Mode::Color);
                require(shaded.pixel(x, y) == expected,
                        "A deferred picture missed visible ink or dithered transparent paper");
            }
        }
    }
    const auto mixed = caption
            + "<div style='background-color:#b8b8b8'>"
              "<img src='art.png'/></div>";
    const auto before = render(Mode::Off, mixed);
    const auto color = render(Mode::Color, mixed);
    const auto mono = render(Mode::Monochrome, mixed);
    const auto regions = kobalt::pageContent(color).images.rectangles;
    require(regions.size() == 1 && regions.first().size() == art.size(),
            "Missing native-size dithering fixture");
    const auto start = regions.first().topLeft();
    const QRect text(0, 0, before.width(), start.y());
    require(!text.isEmpty() && color.copy(text) == before.copy(text)
                    && mono.copy(text) == before.copy(text),
            "Inline image dithering changed preceding text");
    int red = 0, green = 0, blue = 0;
    for (int y = 0; y < art.height(); ++y)
        for (int x = 0; x < art.width(); ++x) {
            const auto p = start + QPoint(x, y);
            if (x >= 32 && x < 48) {
                require(before.pixel(p) == color.pixel(p) && before.pixel(p) == mono.pixel(p),
                        "A transparent pixel changed the paper");
            } else if (x >= 16 && x < 32) {
                const auto pixel = color.pixel(p);
                require(!qIsGray(pixel) && qRed(pixel) % 17 == 0 && qGreen(pixel) % 17 == 0
                                && qBlue(pixel) % 17 == 0 && qIsGray(mono.pixel(p))
                                && qRed(mono.pixel(p)) % 17 == 0,
                        "A color illustration missed the panel's palette");
                red += qRed(pixel);
                green += qGreen(pixel);
                blue += qBlue(pixel);
            } else {
                require(mono.pixel(p) == color.pixel(p) && qRed(mono.pixel(p)) % 17 == 0,
                        "Inline image was not dithered after blending");
            }
        }
    const int count = 16 * art.height();
    require(qAbs(red - count * qRed(bands[1])) < 2 * count
                    && qAbs(green - count * qGreen(bands[1])) < 2 * count
                    && qAbs(blue - count * qBlue(bands[1])) < 2 * count,
            "Dithering shifted the average color of an inline illustration");
    // A JPEG ornament can look gray while its channels differ slightly.
    // Quantizing them independently must not force a color refresh on a text page.
    const auto ornament = QByteArray("<div><img src='art.png' width='142' height='27'/></div>");
    art.fill(qRgb(128, 129, 128));
    art.setPixel(0, 0, qRgb(128, 128, 128));
    encode();
    for (const bool dark : { false, true }) {
        for (const auto &body : { ornament + caption, caption + ornament }) {
            const auto page = render(Mode::Color, body, dark);
            require(!kobalt::pageHasColour(page)
                            && kobalt::pageRefreshRegions(page).colour.isEmpty()
                            && page == render(Mode::Monochrome, body, dark),
                    "A near-gray ornament requested a color refresh");
        }
    }
    require(kobalt::pageHasColour(render(Mode::Color, caption + large)),
            "A large illustration lost its faint tint");
    art.fill(qRgb(128, 58, 209));
    art.setPixel(0, 0, qRgb(128, 128, 128));
    encode();
    const auto icon = render(Mode::Color, caption + ornament);
    require(kobalt::pageHasColour(icon) && !kobalt::pageRefreshRegions(icon).colour.isEmpty(),
            "A small color icon lost its color refresh");
    kobalt::imageDithering.store(previous);
}

// Checks image sizes for authored proportions, caps, CSS and SVG in previews and cached reopening, and dark-mode image inversion.
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    // Square artwork deliberately differs from the authored dimensions: caps
    // must preserve the authored ratio, not restore the file's intrinsic ratio.
    QImage art(40, 40, QImage::Format_RGB32);
    art.fill(Qt::red);
    QByteArray png;
    QBuffer output(&png);
    require(output.open(QIODevice::WriteOnly) && art.save(&output, "PNG"),
            "Cannot encode proportion fixture");
    QImage cover(40, 60, QImage::Format_RGB32);
    cover.fill(Qt::red);
    QByteArray coverPng;
    QBuffer coverOutput(&coverPng);
    require(coverOutput.open(QIODevice::WriteOnly) && cover.save(&coverOutput, "PNG"),
            "Cannot encode portrait cover fixture");
    const QMap<QString, QByteArray> base{
        { "mimetype", "application/epub+zip" },
        { "META-INF/container.xml",
          "<container xmlns='urn:oasis:names:tc:opendocument:xmlns:container' version='1.0'><rootfiles><rootfile full-path='book.opf' media-type='application/oebps-package+xml'/></rootfiles></container>" },
        { "book.opf",
          "<package xmlns='http://www.idpf.org/2007/opf' version='2.0'><metadata/><manifest><item id='c' href='c.xhtml' media-type='application/xhtml+xml'/><item id='i' href='art.png' media-type='image/png'/><item id='p' href='cover.png' media-type='image/png'/><item id='s' href='art.svg' media-type='image/svg+xml'/></manifest><spine><itemref idref='c'/></spine></package>" },
        { "art.png", png },
        { "cover.png", coverPng },
        { "art.svg",
          "<svg xmlns='http://www.w3.org/2000/svg' width='40' height='40' viewBox='0 0 40 40'><rect width='40' height='40' fill='red'/></svg>" }
    };

    const struct
    {
        const char *name;
        const char *markup;
        QSize size;
        QSize viewport{ 800, 1000 };
        const char *css = "";
    } cases[]{
        { "wide report",
          "<img src='art.png' width='1251' height='350' style='max-width:95%'/>",
          { 760, 213 } },
        { "tall report",
          "<img src='art.png' width='1236' height='1012' style='max-width:95%'/>",
          { 760, 622 } },
        { "CSS width cap",
          "<img src='art.png' style='width:300px;height:100px;max-width:150px'/>",
          { 150, 50 } },
        { "CSS height cap",
          "<img src='art.png' style='width:300px;height:100px;max-height:50px'/>",
          { 150, 50 } },
        { "both, height limits",
          "<img src='art.png' width='300' height='100' style='max-width:150px;max-height:20px'/>",
          { 60, 20 } },
        { "both, width limits",
          "<img src='art.png' width='300' height='100' style='max-width:60px;max-height:50px'/>",
          { 60, 20 } },
        { "single rounding",
          "<img src='art.png' width='7' height='5' style='max-width:4px;max-height:2px'/>",
          { 3, 2 } },
        { "thin width cap",
          "<img src='art.png' width='1251' height='1' style='max-width:1px'/>",
          { 1, 1 } },
        { "thin height cap",
          "<img src='art.png' width='1' height='1251' style='max-height:1px'/>",
          { 1, 1 } },
        { "fitting attributes",
          "<img src='art.png' width='120' height='30' style='max-width:95%;max-height:100px'/>",
          { 120, 30 } },
        { "fitting CSS",
          "<img src='art.png' style='width:120px;height:30px;max-width:95%'/>",
          { 120, 30 } },
        { "auto height",
          "<img src='art.png' width='300' height='100' style='height:auto;max-width:100px'/>",
          { 100, 100 } },
        { "auto width",
          "<img src='art.png' style='height:100px;width:auto;max-height:50px'/>",
          { 50, 50 } },
        { "minimum wins",
          "<img src='art.png' width='300' height='100' style='max-width:150px;min-height:80px'/>",
          { 150, 80 } },
        { "landscape cover fill",
          "<img src='cover.png' style='width:80vw;height:90vh;object-fit:fill'/>",
          { 800, 720 },
          { 1000, 800 } },
        { "landscape cover contain",
          "<img src='cover.png' style='width:80vw;height:90vh;object-fit:contain'/>",
          { 480, 720 },
          { 1000, 800 } },
        { "contain narrow box",
          "<img src='art.png' style='width:30px;height:120px;object-fit:contain'/>",
          { 30, 30 } },
        { "contain stylesheet",
          "<img src='art.png' class='fit' style='width:120px;height:30px;object-fit:fill'/>",
          { 30, 30 },
          { 800, 1000 },
          ".fit { object-fit: contain !important; }" },
        { "contain does not inherit by default",
          "<span style='object-fit:contain'><img src='art.png' width='120' height='30'/></span>",
          { 120, 30 } },
        { "contain explicit inheritance",
          "<span style='object-fit:contain'><img src='art.png' width='120' height='30' style='object-fit:inherit'/></span>",
          { 30, 30 } },
        { "contain reset to fill",
          "<img src='art.png' class='fit' style='width:120px;height:30px;object-fit:initial'/>",
          { 120, 30 },
          { 800, 1000 },
          ".fit { object-fit: contain; }" },
        { "zero width", "<img src='art.png' width='0' height='100' style='max-height:50px'/>", {} },
        { "zero maximum", "<img src='art.png' width='300' height='100' style='max-width:0'/>", {} },
        { "background auto",
          "<div style='height:80px;background-image:url(art.png);background-repeat:no-repeat;"
          "background-size:auto'>Text</div>",
          { 40, 40 } },
        { "background zero width",
          "<div style='height:80px;background-image:url(art.png);background-repeat:no-repeat;"
          "background-size:0px auto'>Text</div>",
          {} },
        { "background zero height",
          "<div style='height:80px;background-image:url(art.png);background-repeat:no-repeat;"
          "background-size:auto 0px'>Text</div>",
          {} },
        { "background zero and length",
          "<div style='height:80px;background-image:url(art.png);background-repeat:no-repeat;"
          "background-size:0px 10px'>Text</div>",
          {} },
        { "external SVG img",
          "<img src='art.svg' width='300' height='100' style='max-width:150px'/>",
          { 50, 50 } },
        { "inline SVG none",
          "<svg xmlns='http://www.w3.org/2000/svg' width='300' height='100' viewBox='0 0 300 100' preserveAspectRatio='none' style='max-width:150px'><rect width='300' height='100' fill='red'/></svg>",
          { 150, 50 } },
        { "inline SVG CSS",
          "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 300 100' preserveAspectRatio='none' style='width:300px;height:100px;max-height:50px'><rect width='300' height='100' fill='red'/></svg>",
          { 300, 50 } },
    };

    const auto settings = kobalt::qt::object({ { "font_pixels", 40 },
                                               { "margin_pixels", 0 },
                                               { "top_margin_pixels", 0 },
                                               { "bottom_margin_pixels", 0 } });
    // A paragraph indent must not push an image outside the space reserved for its float.
    for (const auto &body :
         { QByteArray("<p style='text-indent:2em'><img style='float:left' src='art.png'/></p>"),
           QByteArray("<p style='text-indent:2em;float:left;max-width:50%'>"
                      "<span><img src='art.png'/></span>\n  </p>") }) {
        auto data = base;
        data["c.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><body>" + body
                + "<p style='text-indent:0'>Text beside the illustration.</p></body></html>";
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        QString error;
        require(model.openResources(kobalt::test::memoryResources(data),
                                    kobalt::test::resourceSizes(data), { 800, 1000 }, settings,
                                    &error),
                qPrintable(error));
        const auto bounds = redBounds(model.image(0));
        require(!bounds.isEmpty() && bounds.left() == 0, "Indent shifted a floated image");
    }
    // At 129 visible images the regions collapse to one full-page rectangle.
    for (const int count : { 1, 129 }) {
        auto data = base;
        const auto icon = QByteArray("<img src='art.png' style='width:4px;height:4px'/>");
        data["c.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><body><p>"
                + icon.repeated(count) + "</p></body></html>";
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        QString error;
        require(model.openResources(kobalt::test::memoryResources(data),
                                    kobalt::test::resourceSizes(data), { 800, 1000 }, settings,
                                    &error),
                qPrintable(error));
        const auto image = model.image(0);
        const auto content = kobalt::pageContent(image);
        require(content.placeholders.isEmpty() && content.images.rectangles.size() == 1
                        && (count == 1 || content.images.rectangles.first() == image.rect()),
                "The icon fixture did not reach the image region limit");
        require(content.imageOnly == (count == 1), "Incorrect single illustration flag");
    }
    const auto captureDirectory = qEnvironmentVariable("KOBALT_TEST_IMAGE_PROPORTIONS_CAPTURE_DIR");
    if (!captureDirectory.isEmpty())
        require(QDir().mkpath(captureDirectory),
                "Cannot create image proportion capture directory");
    // An intrinsic SVG side below one pixel truncates to zero. It supplies no
    // aspect ratio, so the automatic side must not be derived by dividing by it.
    for (const auto *side : { "width", "height" }) {
        const bool thinWidth = QByteArray(side) == "width";
        auto data = base;
        data["art.svg"] = QByteArray("<svg xmlns='http://www.w3.org/2000/svg' width='")
                + (thinWidth ? "0.4" : "40") + "' height='" + (thinWidth ? "40" : "0.4")
                + "'><rect width='40' height='40' fill='red'/></svg>";
        data["c.xhtml"] = QByteArray("<html xmlns='http://www.w3.org/1999/xhtml'><body><div>"
                                     "<img src='art.svg' style='")
                + side + ":100px'/></div><h6>Caption</h6></body></html>";
        const auto lengths = kobalt::test::resourceSizes(data);
        auto resources = kobalt::test::memoryResources(data);
        QString error;
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        require(model.openResources(resources, lengths, { 800, 1000 }, settings, &error),
                qPrintable(error));
        require(model.pages() > 0 && !model.image(0).isNull(),
                "An SVG with a zero intrinsic side did not lay out");
        const auto background = [&](const QByteArray &svg) {
            data["art.svg"] = svg;
            data["c.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><body>"
                              "<p style='background-image:url(art.svg);background-size:contain'>"
                              "Caption</p></body></html>";
            require(model.openResources(kobalt::test::memoryResources(data),
                                        kobalt::test::resourceSizes(data), { 800, 1000 }, settings,
                                        &error),
                    qPrintable(error));
            const auto page = model.image(0);
            require(!page.isNull(), "Cannot paint the SVG background fixture");
            return page;
        };
        const auto thin = background(data.value("art.svg"));
        require(redBounds(thin).isEmpty()
                        && !redBounds(background(base.value("art.svg"))).isEmpty(),
                "Only a background with two positive sides should draw");
    }
    const int originalPpi = kobalt::readingPpi.load();
    int failures = 0;
    kobalt::readingPpi.store(96);
    // XML prefixes must not change the intrinsic size or pixels of an external SVG.
    for (bool fast : { false, true }) {
        kobalt::setChapterModeOverride(fast ? 1 : 0);
        auto data = base;
        data["c.xhtml"] = "<html xmlns='http://www.w3.org/1999/xhtml'><body>"
                          "<img src='art.svg'/><p>Caption</p></body></html>";
        const auto render = [&](const QByteArray &bytes) {
            data["art.svg"] = bytes;
            kobalt::EngineDocument model(kobalt::test::readerFonts());
            QString error;
            require(model.openResources(kobalt::test::memoryResources(data),
                                        kobalt::test::resourceSizes(data), { 800, 1000 }, settings,
                                        &error),
                    qPrintable(error));
            require(model.partOfBook() == fast, "Unexpected SVG fixture reading mode");
            return model.image(0);
        };
        const auto svg = base.value("art.svg");
        const auto bare = render(svg);
        require(redBounds(bare).size() == QSize(40, 40), "Missing intrinsic SVG artwork");
        const auto dummy = render("unknown image");
        const auto longComment = "<!--" + QByteArray(300, 'x') + "-->\n";
        require(dummy != bare && render(" <!-- <svg> --> <book/>") == dummy
                        && render(longComment + "<book/>") == dummy
                        && render("\xEF\xBB\xBF<?xml version='1.0'?><book/>") == dummy,
                "Unrelated XML triggered SVG decoding");

        const QByteArray declaration = "<?xml version='1.0'?>\n<!-- generator -->\n"
                                       "<!DOCTYPE svg PUBLIC '-//W3C//DTD SVG 1.1//EN' "
                                       "'http://www.w3.org/Graphics/SVG/1.1/DTD/svg11.dtd'>\n";

        const struct
        {
            const char *name;
            QByteArray prefix;
        } prefixes[] = { { "XML declaration", "<?xml version='1.0'?>" },
                         { "UTF-8 BOM", "\xEF\xBB\xBF" },
                         { "BOM and declaration", "\xEF\xBB\xBF<?xml version='1.0'?>" },
                         { "SVG doctype", declaration },
                         { "BOM and SVG doctype", "\xEF\xBB\xBF" + declaration },
                         { "doctype at probe boundary",
                           "<!--" + QByteArray(239, 'x') + "-->\n<!DOCTYPE svg>" },
                         { "whitespace", " \t\r\n" },
                         { "comment", "<!-- illustration -->" },
                         { "long comment", longComment },
                         { "combined prefix", "\xEF\xBB\xBF \n<!-- a --><!-- b -->\t" } };

        for (const auto &fixture : prefixes) {
            const auto page = render(fixture.prefix + svg);
            if (page != bare) {
                const auto bounds = redBounds(page);
                std::fprintf(stderr, "FAIL: %s external SVG with %s has %d x %d red artwork\n",
                             fast ? "Fast" : "Accurate", fixture.name, bounds.width(),
                             bounds.height());
                ++failures;
            }
        }
    }
    kobalt::setChapterModeOverride(-1);
    for (const int ppi : { 96, 300 }) {
        kobalt::readingPpi.store(ppi);
        QTemporaryDir cache;
        require(cache.isValid(), "Cannot create image cache fixture");
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        QRect landscapeBox;
        QImage landscapeFill;
        for (const auto &fixture : cases) {
            // The full matrix uses CSS pixels directly. Repeat the reported
            // figures, zero-rounding cases and landscape cover at Kobo's reading density.
            const auto name = QByteArray(fixture.name);
            if (ppi == 300 && !name.contains("report") && !name.startsWith("thin")
                && !name.startsWith("landscape"))
                continue;
            auto data = base;
            data["c.xhtml"] = QByteArray("<html xmlns='http://www.w3.org/1999/xhtml'><head><style>")
                    + fixture.css + "</style></head><body><div>" + fixture.markup
                    + "</div><h6>Caption</h6></body></html>";
            const auto lengths = kobalt::test::resourceSizes(data);
            auto resources = kobalt::test::memoryResources(data);
            QString error;
            const bool cacheCase = name == "wide report" || name == "landscape cover contain";
            model.setDocumentCache(cacheCase ? cache.path() : QString(), name, "image-test",
                                   1024 * 1024);
            require(model.openResources(resources, lengths, fixture.viewport, settings, &error),
                    qPrintable(error));
            const auto rendered = model.image(0);
            const auto bounds = redBounds(rendered);
            if (!captureDirectory.isEmpty())
                require(rendered.save(captureDirectory + "/"
                                      + QString::fromLatin1(name).replace(' ', '-') + "-"
                                      + QString::number(ppi) + ".png"),
                        "Cannot save image proportion capture");
            const auto expected = ppi == 300 && name.startsWith("thin")
                    ? (name.contains("width") ? QSize(3, 1) : QSize(1, 3))
                    : fixture.size;
            std::fprintf(stderr, "%s at %d PPI: %d x %d\n", fixture.name, ppi, bounds.width(),
                         bounds.height());
            if (expected.isEmpty()) {
                require(bounds.isEmpty(), "Explicit zero image size became visible");
            } else {
                const int tolerance = name.contains("report") ? 1 : 0;
                if (bounds.isEmpty() || qAbs(bounds.width() - expected.width()) > tolerance
                    || qAbs(bounds.height() - expected.height()) > tolerance) {
                    std::fprintf(stderr, "FAIL: expected %d x %d (tolerance %d)\n",
                                 expected.width(), expected.height(), tolerance);
                    ++failures;
                    continue;
                }
                if (name == "landscape cover fill") {
                    landscapeBox = bounds;
                    landscapeFill = rendered;
                } else if (name == "landscape cover contain") {
                    require(landscapeBox.contains(bounds)
                                    && landscapeBox.center() == bounds.center(),
                            "The contained artwork is not centered in the image box");
                    const QRect captionArea(0, landscapeBox.bottom() + 1, rendered.width(),
                                            rendered.height() - landscapeBox.bottom() - 1);
                    require(!captionArea.isEmpty()
                                    && rendered.copy(captionArea)
                                            == landscapeFill.copy(captionArea),
                            "Object-fit moved the content after the image");
                }
                kobalt::EngineDocument preview(kobalt::test::readerFonts());
                require(preview.openPreview(model, fixture.viewport, &error), qPrintable(error));
                require(preview.image(0) == rendered, "Image proportions changed in a preview");
                if (cacheCase) {
                    require(!model.openedFromCache() && model.saveDocumentCache(),
                            "Cannot cache image proportions");
                    kobalt::EngineDocument reopened(kobalt::test::readerFonts());
                    reopened.setDocumentCache(cache.path(), name, "image-test", 1024 * 1024);
                    require(reopened.openResources(resources, lengths, fixture.viewport, settings,
                                                   &error),
                            qPrintable(error));
                    require(reopened.openedFromCache() && reopened.image(0) == rendered,
                            "Cached reopening changed image proportions");
                }
            }
        }
    }
    kobalt::readingPpi.store(96);
    checkImageDithering(base, settings);
    // Smart inversion changes image pixels only, including transparent ink and SVGs.
    for (const auto *kind :
         { "gray", "color", "accent", "dark", "transparent", "svg", "color-svg" }) {
        const QByteArray type(kind);
        auto data = base;
        QImage illustration(100, 100, QImage::Format_ARGB32);
        illustration.fill(type == "transparent"    ? qRgba(255, 0, 255, 0)
                                  : type == "dark" ? qRgb(0, 0, 0)
                                                   : qRgb(255, 255, 255));
        for (int y = 30; y < 70; ++y)
            for (int x = 30; x < 70; ++x)
                illustration.setPixel(x, y, type == "color" ? qRgb(255, 0, 0) : qRgb(60, 60, 60));
        if (type == "accent")
            illustration.setPixel(illustration.width() - 1, illustration.height() - 1,
                                  qRgb(255, 0, 0));
        QByteArray bytes;
        QBuffer encoded(&bytes);
        require(encoded.open(QIODevice::WriteOnly) && illustration.save(&encoded, "PNG"),
                "Cannot encode invert fixture");
        data["art.png"] = bytes;
        data["art.svg"] =
                R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="640" height="320" viewBox="0 0 640 320">
<rect width="640" height="320" fill="white"/>
<g stroke="#3c3c3c" stroke-width="4" fill="none">
<rect x="36" y="94" width="148" height="112" rx="8"/>
<rect x="246" y="94" width="148" height="112" rx="8"/>
<rect x="456" y="94" width="148" height="112" rx="8"/>
<path d="M184 150H234M221 138L234 150L221 162M394 150H444M431 138L444 150L431 162"/>
</g>
<g fill="#3c3c3c" font-family="sans-serif" text-anchor="middle">
<text x="320" y="48" font-size="28">How a book reaches you</text>
<text x="110" y="160" font-size="24">Author</text>
<text x="320" y="160" font-size="24">Publisher</text>
<text x="530" y="160" font-size="24">Reader</text>
<text x="320" y="270" font-size="19">An illustration printed on white paper</text>
</g></svg>)svg";
        if (type == "color-svg")
            data["art.svg"].replace("#3c3c3c", "#ff0000");
        data["c.xhtml"] =
                QByteArray("<html xmlns='http://www.w3.org/1999/xhtml'><body><img src='art.")
                + (type.endsWith("svg") ? "svg" : "png") + "'/><p>Caption</p></body></html>";
        const auto lengths = kobalt::test::resourceSizes(data);
        auto resources = kobalt::test::memoryResources(data);
        kobalt::EngineDocument model(kobalt::test::readerFonts());
        QString error;
        require(model.openResources(resources, lengths, { 800, 1000 }, {}, &error),
                qPrintable(error));
        const auto day = model.image(0);
        const auto position = model.position();
        const int pages = model.pages();
        const auto regions =
                QJsonDocument::fromJson(day.text("kobalt.image_regions").toUtf8()).array();
        require(!regions.isEmpty(), "Missing illustration region");
        const auto first = regions.first().toArray();
        const QRect region(first[0].toInt(), first[1].toInt(), first[2].toInt(), first[3].toInt());
        const auto original = day.copy(region);
        model.setDarkMode(true);
        require(model.cachedPages() == 0, "Dark mode kept stale page pixels");
        const auto night = model.image(0);
        const auto inverted = night.copy(region);
        const bool eligible = type == "gray" || type == "transparent" || type == "svg";
        require((inverted != original) == eligible, kind);
        int ink = 0, invertedInk = 0;
        for (int y = 0; y < inverted.height(); ++y)
            for (int x = 0; x < inverted.width(); ++x) {
                const auto before = original.pixel(x, y), after = inverted.pixel(x, y);
                if (qRed(before) == 60 && qGreen(before) == 60 && qBlue(before) == 60) {
                    ++ink;
                    invertedInk += after == qRgb(195, 195, 195);
                }
            }
        require(ink > 100 || type.endsWith("svg") || type == "color", "Missing illustration ink");
        require(!eligible || type == "svg" || invertedInk > 100,
                "Illustration ink was not inverted");
        if (!captureDirectory.isEmpty()) {
            require(original.save(captureDirectory + "/smart-" + kind + "-light.png")
                            && inverted.save(captureDirectory + "/smart-" + kind + "-dark.png"),
                    "Cannot capture smart inversion");
        }
        require(model.image(0) == night, "Repeated rendering changed inversion");
        kobalt::EngineDocument preview(kobalt::test::readerFonts());
        require(preview.openPreview(model, { 800, 1000 }, &error), qPrintable(error));
        require(preview.image(0) == night, "Preview lost automatic smart inversion");
        require(model.pages() == pages && model.position() == position,
                "Smart inversion changed reading position");
        model.setDarkMode(false);
        require(model.image(0) == day, "Returning to light mode changed the source illustration");
        model.setDarkMode(true);
        require(model.image(0) == night, "Returning to dark mode lost automatic inversion");
    }
    kobalt::readingPpi.store(originalPpi);
    require(failures == 0, "Constrained images lost their proportions or compatibility sizes");
    std::puts("PASS: image maximum constraints, positive rounding, CSS and SVG compatibility");
}
