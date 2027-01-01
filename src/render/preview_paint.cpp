#include "preview_paint.h"
#include "highlight_paint.h"
#include <QImage>
#include <QPainter>
#include <QRegion>

namespace kobalt::render {
void paintPreviewHighlights(QImage &image, const QVector<QVector<QRect>> &geometry,
                            const QVector<ReaderMarkupRange> &saved, bool dark)
{
    // Later marks own any overlap, including the space above an underline.
    const bool vertical = verticalHighlights(image);
    QPainter painter(&image);
    QRegion covered;
    for (int index = geometry.size() - 1; index >= 0; --index) {
        QRegion region;
        for (const auto &rect : geometry[index])
            region += rect;
        paintHighlightMark(painter, geometry[index], region - covered,
                           highlightTint(saved[index].color), saved[index].style, dark, vertical);
        covered += region;
    }
}

void clearPartialLine(QImage &crop, int visibleHeight, QVector<QRect> &gaps)
{
    QPainter painter(&crop);
    painter.fillRect(QRect(0, visibleHeight, crop.width(), crop.height() - visibleHeight),
                     QColor::fromRgb(crop.pixel(0, 0)));
    QVector<QRect> visibleGaps;
    for (const auto &gap : gaps) {
        const auto clipped = gap.intersected(QRect(0, 0, crop.width(), visibleHeight));
        if (!clipped.isEmpty())
            visibleGaps.append(clipped);
    }
    gaps = visibleGaps;
}
} // namespace kobalt::render
