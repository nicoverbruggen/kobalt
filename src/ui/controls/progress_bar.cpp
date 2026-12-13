#include "progress_bar.h"
#include "icons.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/percentage_text.h"
#include <QPainter>
#include <cmath>
#include <QtMath>

namespace kobalt::ui {
ProgressBar::ProgressBar(QWidget *parent) : QWidget(parent)
{
    setFixedHeight(metrics::notice::progressHeight + 2 * metrics::control::border);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

QRect ProgressBar::fillRect(int value) const
{
    const int border = metrics::control::border;
    const QRect inside = rect().adjusted(border, border, -border, -border);
    const int filled = qMax(0, inside.width()) * value / 100;
    return QRect(layoutDirection() == Qt::RightToLeft ? inside.right() - filled + 1 : inside.left(),
                 inside.top(), filled, qMax(0, inside.height()));
}

void ProgressBar::setValue(int value)
{
    const int next = qBound(0, value, 100);
    if (percent == next) {
        return;
    }
    const QRegion changed = QRegion(fillRect(percent)).xored(QRegion(fillRect(next)));
    percent = next;
    if (!changed.isEmpty()) {
        update(changed);
    }
}

void ProgressBar::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const int border = metrics::control::border;
    painter.fillRect(rect(), palette().color(QPalette::WindowText));
    painter.fillRect(rect().adjusted(border, border, -border, -border),
                     palette().color(QPalette::Window));
    painter.fillRect(fillRect(percent), palette().color(QPalette::WindowText));
}
} // namespace kobalt::ui
