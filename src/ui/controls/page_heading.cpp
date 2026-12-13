#include "ui/controls/labels/interface_label.h"
#include "page_heading.h"
#include "support/strings.h"
#include "ui/style/private_text.h"
#include <QPainter>

namespace kobalt::ui {
void PageHeading::paintEvent(QPaintEvent *event)
{
    if (!ui::needsPrivateText(text(), font())) {
        ui::InterfaceLabel::paintEvent(event);
        return;
    }
    const auto reference = ui::renderPrivateText(strings::get("settings.title"), font());
    const auto shown = ui::renderPrivateText(text(), font());
    const auto area = contentsRect();
    const int baseline =
            area.top() + (area.height() - reference.image.height()) / 2 - reference.origin.y();
    QPainter painter(this);
    painter.setFont(font());
    painter.setPen(palette().color(QPalette::WindowText));
    ui::drawInterfaceText(
            painter,
            QRect(area.left(), baseline + shown.origin.y(), area.width(), shown.image.height()),
            text(), Qt::AlignLeft | Qt::AlignTop);
}
} // namespace kobalt::ui
