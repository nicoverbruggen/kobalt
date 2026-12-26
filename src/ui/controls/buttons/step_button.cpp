#include "button.h"
#include "step_button.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QPainter>
#include <QtMath>

namespace kobalt::ui {
StepButton::StepButton(ControlIcon icon, QWidget *parent, Frame frame)
    : kobalt::ui::Button(parent),
      frame(frame),
      normal(controlIcon(icon)),
      pressed(controlIcon(icon, Qt::white))
{
    // Look sizes are applied during polish, after setFixedSize(). Keep both
    // constraints identical so a label-only row cannot flatten the button.
    setLook(this,
            Look().widths(metrics::control::stepSize, metrics::control::stepSize)
                    .fixedHeight(metrics::control::stepSize)
                    .padded(0)
                    .unedged());
    setFixedSize(metrics::control::stepSize, metrics::control::stepSize);
}

bool StepButton::hitButton(const QPoint &point) const
{
    return rect().contains(point);
}

void StepButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QPen border(palette().color(isEnabled() ? QPalette::WindowText : QPalette::Midlight),
                metrics::control::border);
    if (frame == Joined)
        border.setJoinStyle(Qt::MiterJoin);
    painter.setPen(border);
    painter.setBrush(
            palette().color(isEnabled() && isDown() ? QPalette::WindowText : QPalette::Window));
    const qreal inset = int(metrics::control::border) / 2.0;
    painter.drawRect(QRectF(rect()).adjusted(inset, inset, -inset, -inset));
    const auto glyph =
            rect().adjusted(metrics::control::stepIconInset, metrics::control::stepIconInset,
                            -metrics::control::stepIconInset, -metrics::control::stepIconInset);
    if (!isEnabled()) {
        paintTintedIcon(painter, normal, glyph, labelInk(this));
        return;
    }
    ((isDown() != (palette().color(QPalette::Window) == Qt::black)) ? pressed : normal)
            .paint(&painter, glyph, Qt::AlignCenter, QIcon::Normal);
}
} // namespace kobalt::ui
