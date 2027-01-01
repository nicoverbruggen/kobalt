#include "render/preview_paint.h"
#include "render/highlight_paint.h"
#include "check.h"
#include <QImage>

using namespace kobalt;

// Compare the vector lanes and the last few pixels of each row with Qt's area filter.
static void checkPageScaling()
{
    for (auto format : { QImage::Format_RGB32, QImage::Format_RGBX8888 }) {
        for (int width = 8; width <= 19; ++width) {
            QImage page(width, width + 5, format);
            for (int y = 0; y < page.height(); ++y)
                for (int x = 0; x < page.width(); ++x)
                    page.setPixel(x, y, qRgb(x * 71, y * 93, (x + y) * 119));
            const auto original = page.copy();
            for (int w = (width + 1) / 2; w <= width; ++w) {
                const QSize bounds(w, page.height());
                const auto scaled = render::scalePagePreview(page, bounds);
                const auto expected =
                        page.scaled(bounds, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                require(scaled.size() == expected.size(), "Preview proportions changed");
                for (int y = 0; y < scaled.height(); ++y) {
                    for (int x = 0; x < scaled.width(); ++x) {
                        const auto a = scaled.pixel(x, y), b = expected.pixel(x, y);
                        require(qAlpha(a) == 255 && qAbs(qRed(a) - qRed(b)) <= 3
                                        && qAbs(qGreen(a) - qGreen(b)) <= 3
                                        && qAbs(qBlue(a) - qBlue(b)) <= 3,
                                "Preview lost coverage or mixed color channels");
                    }
                }
            }
            require(page == original, "Generating a thumbnail changed the reading page");
        }
    }
}

// Check Navigate scaling and overlapping marks in both themes, plus partial lines in Styling.
int main()
{
    checkPageScaling();
    require(render::scalePagePreview({}, { 20, 20 }).isNull(), "An empty preview gained pixels");
    const QVector<ReaderMarkupRange> marks{ { "a", "c", "yellow", "shaded" },
                                            { "b", "d", "gray", "underline" } };
    const QVector<QVector<QRect>> geometry{ { QRect(0, 0, 4, 4) }, { QRect(2, 1, 4, 3) } };
    for (bool dark : { false, true }) {
        QImage page(6, 5, QImage::Format_RGB32);
        const auto paper = dark ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
        const auto ink = dark ? qRgb(255, 255, 255) : qRgb(0, 0, 0);
        const auto tint = dark ? qRgb(70, 67, 47) : qRgb(232, 223, 155);
        page.fill(paper);
        render::paintPreviewHighlights(page, geometry, marks, dark);
        require(page.pixel(1, 1) == tint, "The preview lost the earlier mark's tint");
        require(page.pixel(2, 1) == paper, "An older mark showed through a later underline");
        require(page.pixel(2, 3) == ink && page.pixel(5, 3) == ink,
                "The preview lost part of the underline");
        require(page.pixel(2, 4) == paper, "The underline extended below the range");
        // A column's length must not thicken its stroke. Dots stay aligned to page Y.
        for (const auto *style : { "underline", "dotted" }) {
            QImage column(28, 104, QImage::Format_RGB32);
            column.fill(paper);
            render::setVerticalHighlights(column, true);
            const QRect passage(4, 5, 18, 90);
            render::paintPreviewHighlights(column, { { passage } }, { { "a", "b", "gray", style } },
                                           dark);
            for (int y = 0; y < column.height(); ++y) {
                const bool marked = y >= passage.top() && y <= passage.bottom()
                        && (style == QStringLiteral("underline") || y % 3 == 0);
                require(column.pixel(passage.right(), y) == (marked ? ink : paper)
                                && column.pixel(passage.right() - 1, y) == paper,
                        "A preview misplaced a vertical underline");
            }
        }
        const auto preview = render::scalePagePreview(page, { 4, 6 });
        require(preview.size() == QSize(4, 3) && preview.pixel(0, 0) == tint,
                "The preview lost its proportions or highlight color");
        require(preview.pixel(2, 2) != ink && preview.pixel(2, 2) != paper,
                "The preview must smooth the underline into the paper");
        require(render::scalePagePreview(page, { 2, 2 })
                        == page.scaled(2, 2, Qt::KeepAspectRatio, Qt::SmoothTransformation),
                "Small previews must retain the area filter");
    }

    QImage crop(6, 5, QImage::Format_RGB32);
    const auto paper = qRgb(238, 233, 220);
    const auto ink = qRgb(30, 30, 30);
    crop.fill(paper);
    crop.setPixel(1, 2, ink);
    crop.setPixel(1, 3, ink);
    QVector<QRect> gaps{ QRect(1, 1, 3, 3), QRect(1, 4, 3, 1) };
    render::clearPartialLine(crop, 3, gaps);
    require(crop.size() == QSize(6, 5) && crop.pixel(1, 2) == ink && crop.pixel(1, 3) == paper,
            "Clearing a partial line changed the sample size, paper or last complete line");
    require(gaps.size() == 1 && gaps.first() == QRect(1, 1, 3, 2),
            "A paragraph gap extended into the cleared area");
}
