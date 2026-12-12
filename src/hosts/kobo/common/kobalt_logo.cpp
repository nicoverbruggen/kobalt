#include "kobalt_logo.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include <QFontMetrics>
#include <QPainter>

namespace kobalt {
namespace standalone {
// One bar thickness, one step between bars and whole widths, so no edge
// falls between pixels. In the SVG the bars are 58.5 wide, the last 42.3, on a 63-high mark.
void drawBars(QPainter &painter, const QRect &area, int stroke, const QColor &ink)
{
    const int step = qMax(stroke + 1, qRound((area.height() - stroke) / 5.0));
    const int height = 5 * step + stroke;
    const int width = qRound(height * 58.5 / 63.0);
    const int lastWidth = qRound(width * 42.3 / 58.5);
    const int left = area.left() + (area.width() - width) / 2;
    const int top = area.top() + (area.height() - height) / 2;
    for (int bar = 0; bar < 6; ++bar)
        painter.fillRect(QRect(left, top + bar * step, bar == 5 ? lastWidth : width, stroke), ink);
}

QImage logo(int markHeight, const QColor &ink, LogoSpacing spacing)
{
    // About shows the mark 112 high over a 72-pixel wordmark.
    const auto font = ui::brandFont(qRound(markHeight * 72.0 / 112.0));
    const QFontMetrics metrics(font);
    const auto word = strings::get("app.wordmark");
    const QRect text = metrics.tightBoundingRect(word);
    const int markWidth = qRound(markHeight * 58.5 / 63.0);
    int gap = qRound(markHeight * 0.22);
    if (spacing == LogoSpacing::Loading) {
        // The loading screen centres the wordmark optically in its own box
        // under the mark: by its font size and ink descent, as
        // ui::paintBrandSplash does. The wordmark has the same size relative
        // to the mark.
        namespace opening = ui::metrics::opening;
        const qreal scale = markHeight / opening::icon.height();
        const qreal baseline = (opening::brand.center().y() - opening::icon.top()) * scale
                + (font.pixelSize() - text.bottom()) / 2.0;
        gap = qRound(baseline) + text.top() - markHeight;
    }
    const int width = qMax(markWidth, text.width()) + 2;
    QImage image(width, markHeight + gap + text.height() + 1, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    drawBars(painter, QRect(0, 0, width, markHeight), qRound(markHeight * 6.5 / 63.0), ink);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(font);
    painter.setPen(ink);
    painter.drawText(
            QPoint((width - text.width()) / 2 - text.left(), markHeight + gap - text.top()), word);
    return image;
}
} // namespace standalone
} // namespace kobalt
