#include "zen_geometry.h"
#include "navigation_zen.h"
#include "navigation.h"
#include "support/percentage_text.h"
#include "support/strings.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/theme.h"
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QStringList>
#include <QVariant>
#include <QtMath>

namespace kobalt::reader::zenGeometry {
namespace chrome = ui::metrics::chrome;

// The bottom group's whole shape, out to its rule: `rect` with rounded top
// corners. Nothing of the group paints outside it.
QPainterPath zenOutline(const QRectF &rect)
{
    const qreal radius = chrome::zenCorner;
    QPainterPath path;
    path.addRoundedRect(rect.adjusted(0, 0, 0, radius), radius, radius);
    QPainterPath bounds;
    bounds.addRect(rect);
    return path.intersected(bounds);
}

// A rule along three sides of `rect`, open at `open`, with rounded corners
// on the closed side.
QPainterPath openFrame(const QRectF &rect, qreal radius, Qt::Edge open)
{
    QPainterPath path;
    const qreal d = 2 * radius;
    if (open == Qt::BottomEdge) {
        path.moveTo(rect.bottomLeft());
        path.lineTo(rect.left(), rect.top() + radius);
        path.arcTo(rect.left(), rect.top(), d, d, 180, -90);
        path.lineTo(rect.right() - radius, rect.top());
        path.arcTo(rect.right() - d, rect.top(), d, d, 90, -90);
        path.lineTo(rect.bottomRight());
    } else {
        path.moveTo(rect.topLeft());
        path.lineTo(rect.left(), rect.bottom() - radius);
        path.arcTo(rect.left(), rect.bottom() - d, d, d, 180, 90);
        path.lineTo(rect.right() - radius, rect.bottom());
        path.arcTo(rect.right() - d, rect.bottom() - d, d, d, 270, 90);
        path.lineTo(rect.topRight());
    }
    return path;
}

// A widget mask with rounded corners. Zen mode's groups lie over the page,
// and the mask keeps their paper and cells inside the rounded rule. A mask
// has no partial pixels, so it follows a curve a little outside the rule's:
// the rule's smoothed outer edge then blends into paper instead of being cut
// off in steps.
QRegion roundedMask(const QRect &rect, bool top)
{
    const qreal grow = 2, radius = chrome::zenCorner + grow;
    QPainterPath path;
    path.addRoundedRect(
            QRectF(rect).adjusted(-grow, top ? -grow : -radius, grow, top ? radius : grow), radius,
            radius);
    QPainterPath bounds;
    bounds.addRect(rect);
    return QRegion(path.intersected(bounds).toFillPolygon().toPolygon());
}

// Paper over the square corners outside a rounded frame, so a pressed or
// selected cell keeps the rounded shape.
void paintCornerMasks(QPainter &painter, const QRectF &rect, qreal radius, bool top,
                      const QColor &paper)
{
    QPainterPath rounded;
    rounded.addRoundedRect(rect.adjusted(0, top ? 0 : -radius, 0, top ? radius : 0), radius,
                           radius);
    const qreal y = top ? rect.top() : rect.bottom() - radius;
    for (const qreal x : { rect.left(), rect.right() - radius }) {
        QPainterPath corner;
        corner.addRect(QRectF(x, y, radius, radius));
        painter.fillPath(corner.subtracted(rounded), paper);
    }
}
} // namespace kobalt::reader::zenGeometry
