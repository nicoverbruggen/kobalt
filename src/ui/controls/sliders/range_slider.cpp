#include "range_slider.h"
#include "ui/controls/icons.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "support/percentage_text.h"
#include <QPainter>
#include "ui/controls/buttons/button.h"
#include "ui/input/hover.h"
#include "ui/input/input.h"
#include <QStyle>
#include <QMouseEvent>
#include <QTouchEvent>
#include <QtMath>

namespace kobalt::ui {
RangeSlider::RangeSlider(QWidget *parent, int minimum, int maximum, int gap)
    : QWidget(parent),
      minimumValue(minimum),
      maximumValue(qMax(minimum, maximum)),
      minimumGap(qBound(0, gap, qMax(0, maximum - minimum))),
      lowValue(minimum),
      highValue(qMax(minimum, maximum))
{
    setAttribute(Qt::WA_AcceptTouchEvents);
    setFocusPolicy(Qt::NoFocus);
    setFixedHeight(metrics::control::sliderHeight);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize RangeSlider::sizeHint() const
{
    return { 4 * int(metrics::control::sliderInset), int(metrics::control::sliderHeight) };
}

void RangeSlider::setValues(int low, int high)
{
    active = Handle::None;
    low = qBound(minimumValue, low, maximumValue - minimumGap);
    high = qBound(low + minimumGap, high, maximumValue);
    apply(low, high);
}

void RangeSlider::apply(int low, int high)
{
    if (low == lowValue && high == highValue)
        return;
    lowValue = low;
    highValue = high;
    update();
    if (changed)
        changed(lowValue, highValue);
}

int RangeSlider::xFor(int value) const
{
    const int span = qMax(1, width() - 2 * metrics::control::sliderInset);
    return metrics::control::sliderInset
            + QStyle::sliderPositionFromValue(minimumValue, maximumValue, value, span);
}

int RangeSlider::valueAt(qreal x) const
{
    return QStyle::sliderValueFromPosition(minimumValue, maximumValue,
                                           qRound(x) - metrics::control::sliderInset,
                                           qMax(1, width() - 2 * metrics::control::sliderInset));
}

void RangeSlider::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto paper = palette().color(QPalette::Window);
    const auto ink = palette().color(QPalette::WindowText);
    painter.fillRect(rect(), paper);
    const int center = height() / 2;
    const int left = xFor(lowValue), right = xFor(highValue);
    painter.setPen(QPen(ink, metrics::control::border));
    painter.drawLine(metrics::control::sliderInset, center, width() - metrics::control::sliderInset,
                     center);
    // The filled part is the range a single swipe can reach.
    painter.fillRect(QRect(left, center - metrics::control::sliderFillHeight / 2, right - left,
                           metrics::control::sliderFillHeight),
                     ink);
    painter.setRenderHint(QPainter::Antialiasing);
    // The handle being dragged is drawn last, so it stays whole where the
    // handles overlap.
    const auto handle = [&](int x) {
        painter.setBrush(paper);
        painter.setPen(QPen(ink, metrics::control::border));
        painter.drawEllipse(QPoint(x, center), metrics::control::sliderRadius,
                            metrics::control::sliderRadius);
        painter.drawEllipse(QPoint(x, center), metrics::control::sliderInnerRadius,
                            metrics::control::sliderInnerRadius);
    };
    if (active == Handle::Low) {
        handle(right);
        handle(left);
    } else {
        handle(left);
        handle(right);
    }
}

bool RangeSlider::event(QEvent *event)
{
    // The slider draws no hover state. See Button::event.
    if (isHoverEvent(event))
        return true;
    if (event->type() == QEvent::TouchCancel) {
        cancel();
        event->accept();
        return true;
    }
    if (event->type() == QEvent::TouchBegin || event->type() == QEvent::TouchUpdate
        || event->type() == QEvent::TouchEnd) {
        const auto points = touchPositions(static_cast<QTouchEvent *>(event));
        if (points.size() != 1)
            cancel();
        else if (event->type() == QEvent::TouchBegin)
            begin(points.first().x());
        else
            moveTo(points.first().x());
        if (event->type() == QEvent::TouchEnd)
            finish();
        event->accept();
        return true;
    }
    return QWidget::event(event);
}

void RangeSlider::mousePressEvent(QMouseEvent *event)
{
    if (isPointerMouse(event) && event->button() == Qt::LeftButton)
        begin(mousePosition(event).x());
}

void RangeSlider::mouseMoveEvent(QMouseEvent *event)
{
    moveTo(mousePosition(event).x());
}

void RangeSlider::mouseReleaseEvent(QMouseEvent *event)
{
    if (!isPointerMouse(event) || event->button() != Qt::LeftButton)
        return;
    moveTo(mousePosition(event).x());
    finish();
}

void RangeSlider::hideEvent(QHideEvent *event)
{
    cancel();
    QWidget::hideEvent(event);
}

void RangeSlider::begin(qreal x)
{
    originalLow = lowValue;
    originalHigh = highValue;
    const qreal toLow = qAbs(x - xFor(lowValue)), toHigh = qAbs(x - xFor(highValue));
    if (toLow < toHigh)
        active = Handle::Low;
    else if (toHigh < toLow)
        active = Handle::High;
    else
        active = x < xFor(lowValue) ? Handle::Low : Handle::High;
    moveTo(x);
}

void RangeSlider::moveTo(qreal x)
{
    if (active == Handle::Low)
        apply(qBound(minimumValue, valueAt(x), highValue - minimumGap), highValue);
    else if (active == Handle::High)
        apply(lowValue, qBound(lowValue + minimumGap, valueAt(x), maximumValue));
}

void RangeSlider::cancel()
{
    if (active == Handle::None)
        return;
    active = Handle::None;
    apply(originalLow, originalHigh);
    update();
}

void RangeSlider::finish()
{
    if (active == Handle::None)
        return;
    active = Handle::None;
    update();
}
} // namespace kobalt::ui
