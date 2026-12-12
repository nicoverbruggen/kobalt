#include "page_thumbnail.h"
#include "render/bookmark_paint.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include <QPainter>

namespace kobalt::ui {
namespace scrubber = metrics::scrubber;

// Both card sizes hang the ribbon from the page border.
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
    const QSize fitted = image.size().scaled(room.size(), Qt::KeepAspectRatio);
    const QRect target(room.center() - QPoint(fitted.width() / 2, fitted.height() / 2), fitted);
    // Ordinary cards already have fitted pixels. Oversized desktop previews
    // keep the bounded master and use smooth sampling without a larger cache.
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

// Keep only the fitted side image here. PageThumbnailCache owns the promotion masters.
void PageThumbnail::setImage(const QImage &source)
{
    image = {};
    if (!source.isNull()) {
        const QSize room = rect().adjusted(scrubber::padding, scrubber::padding, -scrubber::padding,
                                           -scrubber::padding)
                                   .size();
        const QSize fitted = source.size().scaled(room, Qt::KeepAspectRatio);
        image = fitted.width() <= 1024 && fitted.height() <= 1024
                ? source.scaled(fitted, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                : source;
    }
}

void PageThumbnail::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    paintPageThumbnail(painter, rect(), image, bookmarked, palette().color(QPalette::Base),
                       palette().color(QPalette::Text));
}
} // namespace kobalt::ui
