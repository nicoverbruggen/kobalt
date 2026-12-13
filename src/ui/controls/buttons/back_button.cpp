#include "back_button.h"
#include "ui/controls/text.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QPainter>
#include <QtMath>
#include <QStyle>
#include <QStyleOptionButton>

namespace kobalt::ui {
QSize BackButton::sizeHint() const
{
    ensurePolished();
    // Include the custom arrow and leave room for fractional font advances.
    return QSize(metrics::navigation::labelLeft + qt::textWidth(fontMetrics(), text())
                         + metrics::navigation::labelRight + contentsMargins().right() + 2,
                 Button::sizeHint().height());
}

void BackButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    QStyleOptionButton option;
    initStyleOption(&option);
    option.text.clear();
    option.icon = QIcon();
    drawPushButton(painter, option);
    painter.setFont(font());
    painter.setRenderHint(QPainter::Antialiasing);
    const auto ink = labelInk(this);
    const QRect arrow(metrics::navigation::arrowLeft,
                      (height() - metrics::navigation::arrowSize) / 2,
                      metrics::navigation::arrowSize, metrics::navigation::arrowSize);
    controlIcon(ControlIcon::Back, ink).paint(&painter, arrow);
    // The arrow's top rounds down when the height and size differ by an odd
    // number, so center on the arrow itself, not on the button.
    const qreal center = arrow.top() + arrow.height() / 2.0;
    const int available =
            qMax(0,
                 width() - metrics::navigation::labelLeft - metrics::navigation::labelRight
                         - contentsMargins().right());
    const auto label = elideInterfaceText(text(), painter.font(), available);
    painter.setPen(ink);
    drawOpticalText(
            painter,
            QRectF(metrics::navigation::labelLeft, center - height() / 2.0, available, height()),
            label);
}
} // namespace kobalt::ui
