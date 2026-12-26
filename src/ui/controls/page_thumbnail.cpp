#include "page_thumbnail.h"
#include "render/bookmark_paint.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include <QPainter>

namespace kobalt::ui {
namespace scrubber = metrics::scrubber;

// All three cards hang the ribbon from the page border.
void paintPageThumbnail(QPainter &painter, const QRect &card, const QImage &image, bool bookmarked,
                        const QColor &paper, const QColor &ink)
{
    painter.fillRect(card, paper);
    paintEdges(painter, card, Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
               ink);
    if (image.isNull()) {
        return;
    }
    const QRect room = card.adjusted(scrubber::padding, scrubber::padding, -scrubber::padding,
                                     -scrubber::padding);
    // Fitting the page twice can lose a pixel to rounding. Leave that
    // pixel as padding instead of resampling the whole page to fill it.
    const auto gap = room.size() - image.size();
    const auto fitted =
            gap.width() >= 0 && gap.width() <= 1 && gap.height() >= 0 && gap.height() <= 1
            ? image.size()
            : image.size().scaled(room.size(), Qt::KeepAspectRatio);
    const QRect target(room.center() - QPoint(fitted.width() / 2, fitted.height() / 2), fitted);
    // Only oversized cards need to enlarge a bounded preview.
    painter.setRenderHint(QPainter::SmoothPixmapTransform, target.size() != image.size());
    painter.drawImage(target, image);
    if (bookmarked) {
        const qreal width = fitted.width() * .036;
        render::paintBookmarkRibbon(painter,
                                    QRectF(target.right() - fitted.width() * .03 - width,
                                           card.top(), width, fitted.height() * .045),
                                    ink);
    }
}

void PageThumbnail::setCardGeometry(const QRect &bounds)
{
    // In landscape the whole page can fit with space left before the screen edge.
    auto area = bounds;
    if (arrow == ControlIcon::Previous)
        area.setLeft(qMin(0, bounds.left()));
    else
        area.setRight(qMax(parentWidget()->width() - 1, bounds.right()));
    card = bounds.translated(-area.topLeft());
    setGeometry(area);
}

bool PageThumbnail::containsPoint(QPoint parentPoint) const
{
    const auto point = parentPoint - pos();
    if (!rect().contains(point))
        return false;
    if (card.contains(point))
        return true;
    // Leave the empty space between a landscape page and its tab inactive.
    const int inset = arrow == ControlIcon::Previous ? point.x() : width() - 1 - point.x();
    return !image.isNull() && inset < px(92) && qAbs(point.y() - height() / 2) <= px(53);
}

void PageThumbnail::setImage(const QImage &source)
{
    image = source;
}

void PageThumbnail::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto paper = palette().color(QPalette::Base);
    const auto ink = palette().color(QPalette::Text);
    paintPageThumbnail(painter, card, image, bookmarked, paper, ink);
    if (image.isNull())
        return;

    const bool left = arrow == ControlIcon::Previous;
    const auto visible = geometry().intersected(parentWidget()->rect()).translated(-pos());
    const qreal scale =
            qMin(qreal(px(100)) / 100, qMin(visible.width() / 100., visible.height() / 122.));
    if (scale <= 0)
        return;

    // Draw the outer end beyond the screen so the tab is open at the bezel.
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(left ? visible.left() : visible.right() + 1, height() / 2.);
    painter.scale(scale, scale);
    const QRectF tab(left ? -65.5 : -91.5, -53, 157, 106);
    painter.setBrush(paper);
    painter.setPen(QPen(paper, 14));
    painter.drawRoundedRect(tab, 53, 53);
    painter.setPen(QPen(ink, 3));
    painter.drawRoundedRect(tab, 53, 53);
    controlIcon(arrow, ink).paint(&painter, QRect(left ? 6 : -68, -31, 62, 62));
}
} // namespace kobalt::ui
