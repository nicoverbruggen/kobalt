#include "brand_icon.h"
#include "icons.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/percentage_text.h"
#include <QPainter>
#include <QPainterPath>
#include <cmath>
#include <QtMath>
#include "brand_wordmark.h"

namespace kobalt::ui {
void paintBrandIcon(QPainter &painter, const QRectF &bounds, const QColor &ink)
{
    painter.save();
    painter.translate(bounds.topLeft());
    painter.scale(bounds.width() / metrics::opening::icon.width(),
                  bounds.height() / metrics::opening::icon.height());
    for (int line = 0; line < 6; ++line)
        painter.fillRect(
                QRectF(0, line * metrics::opening::iconBarPitch,
                       line == 5 ? metrics::opening::finalBarWidth : metrics::opening::icon.width(),
                       metrics::opening::iconBarHeight),
                ink);
    painter.restore();
}

void paintBrandSplash(QPainter &painter, const QPointF &center, qreal scale, const QColor &ink)
{
    static const QPainterPath wordmark = brandWordmark();
    namespace opening = metrics::opening;
    const auto text = wordmark.boundingRect();
    // The asset outlines use a 54 px font with its baseline at y=175.
    // Match the loading label's rounded font size and centered text bitmap.
    const qreal fontPixels = qMax(1, qRound(opening::brandText * scale));
    const qreal textScale = fontPixels / 54;
    const qreal descent = qCeil((text.bottom() - 175) * textScale);
    const qreal baseline = opening::brand.center().y() * scale + (fontPixels - descent) / 2;
    const qreal textTop = baseline + (text.top() - 175) * textScale;
    const qreal height = textTop + text.height() * textScale - opening::icon.top() * scale;
    painter.save();
    painter.translate(center.x(), center.y() - height / 2);
    const auto icon = opening::icon.size() * scale;
    paintBrandIcon(painter, QRectF(-icon.width() / 2, 0, icon.width(), icon.height()), ink);
    painter.translate(-text.center().x() * textScale,
                      baseline - opening::icon.top() * scale - 175 * textScale);
    painter.scale(textScale, textScale);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillPath(wordmark, ink);
    painter.restore();
}

void BrandIcon::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto size = metrics::opening::icon.size().scaled(rect().size(), Qt::KeepAspectRatio);
    paintBrandIcon(painter,
                   QRectF((width() - size.width()) / 2, (height() - size.height()) / 2,
                          size.width(), size.height()),
                   palette().color(QPalette::WindowText));
}
} // namespace kobalt::ui
