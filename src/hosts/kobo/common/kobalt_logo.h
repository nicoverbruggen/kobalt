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
// The space between the mark and the wordmark.
enum class LogoSpacing {
    // As on the About page.
    About,
    // As on the loading screen, further apart.
    Loading,
};
// Kobalt's logo: the mark over the wordmark, on a transparent image. The
// wordmark needs Kobalt's interface fonts.
QImage logo(int markHeight, const QColor &ink, LogoSpacing spacing = LogoSpacing::About);
} // namespace standalone
} // namespace kobalt
