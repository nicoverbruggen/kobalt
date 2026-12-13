#include "ui/style/private_text.h"
#include "button_feedback.h"
#include "ui/style/widget_theme.h"
#include "platform/api/display_refresh.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "support/strings.h"
#include "ui/controls/paging.h"

namespace kobalt::ui {
ButtonFeedback::ButtonFeedback(QWidget *parent) : ModalOverlay(parent), hideTimer(this)
{
    setInputBarrier(false);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    label = card()->message({}, "buttonFeedbackText");
    setTreeLook(label, looks::font(metrics::chrome::labelText));
    hideTimer.setSingleShot(true);
    hideTimer.setInterval(1500);
    connect(&hideTimer, &QTimer::timeout, this, &QWidget::hide);
    hide();
}

void ButtonFeedback::showFor(QWidget *button, const QString &text, const Placement &placement)
{
    if (!button || !button->isVisible())
        return;
    target = button;
    this->placement = placement;
    label->setText(text);
    setGeometry(parentWidget()->rect());
    reposition();
    show();
    raise();
    hideTimer.start();
}

void ButtonFeedback::reposition()
{
    if (!target)
        return;
    const auto margins = card()->rows()->contentsMargins();
    const int wanted =
            interfaceTextWidth(label->text(), label->font()) + margins.left() + margins.right();
    card()->fitToWidth(qMin<int>(wanted, width() - 2 * metrics::notice::sideClearance));
    const QRect area = placement.area.isEmpty() ? target->rect() : placement.area;
    QRect bounds(mapFromParent(target->mapTo(parentWidget(), area.topLeft())), area.size());
    // Overlap the bar with the card's border as well as its triangle.
    const int overlap = qMin(px(24), bounds.height() / 4);
    if (placement.side != AnchorSide::Left)
        bounds.adjust(0, overlap, 0, -overlap);
    anchorTo(bounds, placement.side, placement.sideOffset);
}

void ButtonFeedback::hideEvent(QHideEvent *event)
{
    hideTimer.stop();
    ModalOverlay::hideEvent(event);
}
} // namespace kobalt::ui
