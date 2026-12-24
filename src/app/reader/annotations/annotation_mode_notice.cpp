#include "annotation_mode_notice.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/icons.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/percentage_text.h"
#include <QPainter>
#include <QResizeEvent>
#include <cmath>
#include <QtMath>

namespace kobalt::ui {
AnnotationModeNotice::AnnotationModeNotice(QWidget *parent)
    : Panel(parent, Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge | Qt::BottomEdge)
{
    setEdgeWidth(metrics::chrome::heavyRule);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    state = new InterfaceLabel(this);
    state->setObjectName("annotationModeState");
    caption = new InterfaceLabel(strings::get("annotations.mode").toUpper(), this);
    caption->setObjectName("annotationModeCaption");
    setTreeLook(state, looks::font(metrics::lightSwipe::percentText));
    setTreeLook(caption, looks::font(metrics::chrome::descriptionText).captionInk());
    setModeEnabled(false);
}

void AnnotationModeNotice::setModeEnabled(bool enabled)
{
    modeEnabled = enabled;
    state->setText(strings::get(enabled ? "common.on" : "common.off"));
    setAccessibleName(strings::get("annotations.mode") + ": " + state->text());
    update();
}

void AnnotationModeNotice::centerIn(const QSize &viewport)
{
    const int w = qMin(int(metrics::lightSwipe::width),
                       qMax(1, viewport.width() - 2 * int(metrics::spacing::section)));
    const int h = qMin(int(metrics::lightSwipe::height), viewport.height());
    setGeometry((viewport.width() - w) / 2, (viewport.height() - h) / 2, w, h);
}

void AnnotationModeNotice::resizeEvent(QResizeEvent *event)
{
    Panel::resizeEvent(event);
    const int x =
            metrics::lightSwipe::inset + metrics::lightSwipe::iconWidth + metrics::lightSwipe::gap;
    const int top = (height()
                     - int(metrics::lightSwipe::percentText + metrics::lightSwipe::captionGap
                           + metrics::lightSwipe::captionText))
            / 2;
    const int w = qMax(0, width() - x - int(metrics::lightSwipe::inset));
    state->setGeometry(x, top, w, metrics::lightSwipe::percentText);
    // In larger interface text, the caption needs part of the right margin.
    caption->setGeometry(x,
                         top + metrics::lightSwipe::percentText + metrics::lightSwipe::captionGap,
                         qMax(0, width() - x - int(metrics::spacing::section)),
                         metrics::lightSwipe::captionText);
}

void AnnotationModeNotice::paintEvent(QPaintEvent *event)
{
    Panel::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const int side = metrics::lightSwipe::iconWidth;
    const QRect icon(metrics::lightSwipe::inset, (height() - side) / 2, side, side);
    const auto ink = palette().color(QPalette::WindowText);
    paintOpeningIcon(painter, ControlIcon::Annotate, icon, ink);
    if (!modeEnabled) {
        const auto slash = QLineF(icon.topLeft() + QPoint(px(8), px(8)),
                                  icon.bottomRight() - QPoint(px(8), px(8)));
        painter.setPen(
                QPen(palette().color(QPalette::Window), px(14), Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(slash);
        painter.setPen(QPen(ink, px(6), Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(slash);
    }
}
} // namespace kobalt::ui
