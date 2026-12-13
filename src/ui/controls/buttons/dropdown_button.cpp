#include "dropdown_button.h"
#include "ui/controls/text.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QPainter>
#include <QtMath>

namespace kobalt::ui {
DropdownButton::DropdownButton(QWidget *parent) : Button(parent)
{
    setLook(this,
            Look().fixedHeight(metrics::choices::fontButtonHeight - 2 * metrics::control::padding));
}

void DropdownButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto paper = palette().color(QPalette::Window);
    const auto ink = labelInk(this);
    painter.fillRect(rect(), isEnabled() && isDown() ? palette().color(QPalette::Midlight) : paper);
    paintEdges(painter, rect(), Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
               palette().color(isEnabled() ? QPalette::WindowText : QPalette::Midlight));
    painter.setPen(ink);
    painter.setFont(labelFont());
    const QRect label(metrics::choices::fontButtonLeft, 0,
                      qMax(0, width() - int(metrics::choices::fontButtonWidthReserve)), height());
    // Profile labels center their visible ink, not the font's full line box.
    if (opticalLabel())
        drawOpticalText(painter, label, text(), false, sampleAppearance());
    else if (forward)
        drawOpticalText(painter, label, text());
    else
        drawInterfaceText(painter, label, elideInterfaceText(text(), painter.font(), label.width()),
                          Qt::AlignLeft | Qt::AlignVCenter);
    const int size = metrics::choices::fontArrowSize;
    const auto arrow = forward                  ? forwardIcon
            : property("opens_upward").toBool() ? ControlIcon::Up
                                                : ControlIcon::Down;
    controlIcon(arrow, ink)
            .paint(&painter,
                   QRect(width() - metrics::choices::fontArrowRight - size / 2,
                         (height() - size) / 2, size, size));
}
} // namespace kobalt::ui
