#include "check_cell_button.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QPainter>
#include <QtMath>

namespace kobalt::ui {
CheckCellButton::CheckCellButton(ControlIcon icon, QWidget *parent) : CellButton(icon, parent)
{
    setCheckable(true);
    setGrayPress(true);
}

void CheckCellButton::paintEvent(QPaintEvent *)
{
    paintCell(false, -px(6));
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto colors = themeColors(this);
    const QColor paper =
            isEnabled() && isDown() ? colors.pressedPaper : palette().color(QPalette::Window);
    const auto ink = labelInk(this);
    const int size = px(28);
    const int inset = px(12);
    const QRect badge(width() - inset - size, height() - inset - size, size, size);
    // Clear the icon beneath the badge.
    painter.fillRect(badge.adjusted(-px(4), -px(4), px(4), px(4)), paper);
    const qreal stroke = px(3);
    painter.setPen(QPen(ink, stroke, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    painter.setBrush(isChecked() ? ink : paper);
    painter.drawRect(QRectF(badge).adjusted(stroke / 2, stroke / 2, -stroke / 2, -stroke / 2));
    if (isChecked()) {
        painter.setPen(QPen(paper, px(5), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        const auto point = [&badge](qreal x, qreal y) {
            return QPointF(badge.left() + x * badge.width(), badge.top() + y * badge.height());
        };
        painter.drawPolyline(QPolygonF({ point(.22, .52), point(.43, .73), point(.79, .30) }));
    }
}
} // namespace kobalt::ui
