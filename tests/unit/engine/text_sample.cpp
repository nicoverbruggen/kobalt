#include "check.h"
#include "reader_inputs.h"
#include "engine/engine.h"
#include "reading/style_sample.h"
#include "settings/text_presets.h"
#include <QElapsedTimer>
#include <QEventLoop>
#include <QGuiApplication>
#include <QTimer>
#include <cstdio>

using namespace kobalt;

namespace {
TextSampleRequest request(const QString &face)
{
    TextSampleRequest sample;
    sample.face = face;
    sample.pixels = 46;
    sample.lineSpacing = 150;
    sample.alignment = QStringLiteral("justify");
    sample.canvas = QSize(680, 480);
    sample.margin = 32;
    setTextSampleText(sample);
    require(!sample.heading.isEmpty() && !sample.paragraphs.isEmpty(),
            "The Styling sample must give the text");
    return sample;
}

bool hasInk(const QImage &image)
{
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (qGray(image.pixel(x, y)) < 128)
                return true;
    return false;
}

StyleSample renderTracking(const StyleSampleRequest &request)
{
    QEventLoop loop;
    StyleSample result;
    renderStyleSample(test::readerFonts(), request, &loop, [&](StyleSample sample) {
        result = std::move(sample);
        loop.quit();
    });
    loop.exec();
    require(result.valid(), "Tracking sample did not render");
    return result;
}

void trackingCrops()
{
    StyleSampleRequest request;
    request.key = "justification_tracking";
    request.values = { 0, 5, 15 };
    request.settings = { { "font_pixels", 40 }, { "text_alignment", "justify" } };
    request.page = { 640, 800 };
    request.crop = { 560, 250 };
    request.thumbnail = { 120, 150 };
    const auto withPages = renderTracking(request);
    request.thumbnail = {};
    const auto cropped = renderTracking(request);
    require(cropped.spreads.isEmpty() && cropped.crops.size() == request.values.size(),
            "A crop-only request should keep one crop per option");
    require(cropped.crops == withPages.crops && cropped.differs == withPages.differs,
            "Leaving out thumbnails changed the tracking preview");
}

// Every line in the crop keeps its rule, also when Move down puts it close to
// the next line.
void ruledCrops()
{
    StyleSampleRequest request;
    request.key = "ruled_lines";
    request.values = { "off", "solid" };
    request.settings = { { "font_pixels", 46 },           { "line_spacing", 130 },
                         { "line_spacing_version", 1 },   { "margin_pixels", 40 },
                         { "top_margin_pixels", 0 },      { "bottom_margin_pixels", 0 },
                         { "ruled_lines_shade", "black" } };
    request.page = { 900, 1200 };
    request.crop = { 900, 3 * 60 + 30 };
    request.firstPageOnly = true;
    for (int offset = 0; offset <= 3; ++offset) {
        request.settings["ruled_lines_offset"] = offset;
        const auto crops = renderTracking(request).crops;
        const auto &plain = crops[0], &ruled = crops[1];
        int rules = 0;
        bool inside = false;
        for (int y = 0; y < ruled.height(); ++y) {
            int changed = 0;
            for (int x = 0; x < ruled.width(); ++x)
                changed += plain.pixel(x, y) != ruled.pixel(x, y);
            const bool rule = changed > ruled.width() / 4;
            rules += rule && !inside;
            inside = rule;
        }
        require(rules == 3, "Each line in a ruled preview must have its rule");
    }
}

// Text preset tiles are drawn with the engine's fonts and no sample document.
// Each example's face draws, the gallery canvas breaks words with the
// hyphenation patterns, and the time of the first draw of a face, which
// loads it, is reported apart from a draw with the face loaded.
void examplesDraw()
{
    const auto engine = createEngine(test::readerFonts());
    for (const auto &preset : textpresets::examples()) {
        const auto face = preset.fontFace;
        auto sample = request(face);
        QElapsedTimer timer;
        timer.start();
        const auto first = engine->drawTextSample(sample);
        const double loading = timer.nsecsElapsed() / 1e6;
        timer.restart();
        const auto again = engine->drawTextSample(sample);
        const double drawing = timer.nsecsElapsed() / 1e6;
        require(!first.isNull() && first.size() == sample.canvas, "A preset sample must draw");
        require(hasInk(first), "A preset sample must show text");
        require(again == first, "A preset sample must draw the same pixels again");
        std::printf("%s: first draw %.1f ms, loaded %.1f ms\n", qPrintable(face), loading, drawing);
        require(engine->pages() == 0, "A sample must not open a document");
    }
    // The gallery can crop the lower lines on short screens. Check that the
    // first few body lines differ at the size of the bundled Kobalt preset.
    auto sample = request(QStringLiteral("Libron"));
    sample.alignment = QStringLiteral("left");
    const auto plain = engine->drawTextSample(sample);
    sample.hyphenate = true;
    const auto hyphenated = engine->drawTextSample(sample);
    require(!plain.isNull() && !hyphenated.isNull(), "Gallery samples must draw");
    const QRect visible(0, 0, sample.canvas.width(), 240);
    require(plain.copy(visible) != hyphenated.copy(visible),
            "Hyphenation must change line breaks near the top of a gallery sample");
}
} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    examplesDraw();
    trackingCrops();
    ruledCrops();
    std::printf("PASS: text preset samples without a document\n");
    QTimer::singleShot(0, &app, &QCoreApplication::quit);
    return app.exec();
}
