#pragma once

#include <QColor>
#include <QImage>
#include <QRect>

class QPainter;

namespace kobalt {
namespace standalone {
// Draws the six bars of assets/kobalt.svg in `area`, centered, with bars
// `stroke` pixels thick, all on whole pixels so every edge is crisp.
void drawBars(QPainter &painter, const QRect &area, int stroke, const QColor &ink);
// Kobalt's logo as on its About page: the mark over the wordmark, on a
// transparent image. The wordmark needs Kobalt's interface fonts.
QImage logo(int markHeight, const QColor &ink);
} // namespace standalone
} // namespace kobalt
