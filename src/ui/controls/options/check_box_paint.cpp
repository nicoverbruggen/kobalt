#include "check_box_paint.h"
#include "ui/controls/icons.h"
#include "ui/style/metrics.h"
#include "ui/style/fonts.h"
#include "ui/style/qt_font.h"
#include "support/strings.h"
#include "ui/style/private_text.h"
#include <QPainter>
#include <QtMath>

namespace kobalt::ui {
void paintCheckBox(QPainter &painter, const QRect &box, bool checked, const QColor &ink,
                   const QColor &paper)
{
    // The tick is drawn for a 48 pixel box and scales with it.
    const qreal unit = box.width() / qreal(px(48));
    const int edge = metrics::control::border;
    painter.setPen(QPen(ink, edge));
    painter.setBrush(checked ? ink : paper);
    const qreal inset = edge / 2.0;
    painter.drawRect(QRectF(box).adjusted(inset, inset, -inset, -inset));
    if (!checked)
        return;
    painter.setPen(QPen(paper, px(4) * unit, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    QPolygonF check;
    check << QPointF(box.left() + px(11) * unit, box.top() + px(24) * unit)
          << QPointF(box.left() + px(21) * unit, box.top() + px(34) * unit)
          << QPointF(box.left() + px(37) * unit, box.top() + px(14) * unit);
    painter.drawPolyline(check);
}
} // namespace kobalt::ui
