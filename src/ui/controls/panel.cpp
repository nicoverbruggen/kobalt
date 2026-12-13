#include "panel.h"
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
Panel::Panel(QWidget *parent, Edges separators) : QFrame(parent), separators(separators)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void Panel::paintEvent(QPaintEvent *event)
{
    // Opaque widgets skip Qt's background fill. Paint our paper in the same
    // pass as the controls, without repainting the book underneath.
    {
        QPainter painter(this);
        painter.fillRect(rect(),
                         fill == QPalette::Midlight ? sectionColor(this) : palette().color(fill));
    }
    QFrame::paintEvent(event);
    QPainter painter(this);
    paintEdges(painter, rect(), separators,
               palette().color(softEdges ? QPalette::Mid : QPalette::WindowText),
               edgeWidth > 0 ? edgeWidth : int(metrics::control::border));
    paintEdges(painter, rect(), dividers, dividerColor(this), metrics::control::border);
}
} // namespace kobalt::ui
