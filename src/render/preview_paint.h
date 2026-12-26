#pragma once
#include "model/reader_markup_range.h"
#include <QRect>
#include <QVector>

class QImage;

namespace kobalt::render {
QImage scalePagePreview(const QImage &page, QSize bounds);

// Geometry follows the saved range order. Paint at page size before scaling the preview.
void paintPreviewHighlights(QImage &image, const QVector<QVector<QRect>> &geometry,
                            const QVector<ReaderMarkupRange> &saved, bool dark);

// Keep the preview canvas steady while changing the sliders. Clear the partial
// bottom line and clip paragraph gaps to the remaining text.
void clearPartialLine(QImage &crop, int visibleHeight, QVector<QRect> &gaps);
} // namespace kobalt::render
