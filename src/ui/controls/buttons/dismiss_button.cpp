#include "dismiss_button.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QPainter>
#include <QtMath>

namespace kobalt::ui {
void DismissButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto ink = labelInk(this);
    const auto paper = palette().color(QPalette::Window);
    const bool pressed = isEnabled() && isDown();
    const int side = px(44);
    const QPoint center = contentsRect().center();
    painter.fillRect(contentsRect(), pressed ? ink : paper);
    painter.fillRect(QRect(contentsRect().left(), contentsRect().top(), metrics::control::border,
                           contentsRect().height()),
                     palette().color(QPalette::Mid));
    const QRect bounds(center.x() - side / 2, center.y() - side / 2, side, side);
    controlIcon(ControlIcon::Close, pressed ? paper : ink).paint(&painter, bounds);
}
} // namespace kobalt::ui
