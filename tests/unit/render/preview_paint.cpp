#include "render/preview_paint.h"
#include "check.h"
#include <QImage>

using namespace kobalt;

// Check overlapping thumbnail marks in both themes and partial lines in Styling samples.
int main()
{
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
