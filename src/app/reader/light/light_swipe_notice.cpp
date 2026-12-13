#include "light_swipe_notice.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/icons.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/percentage_text.h"
#include <QPainter>
#include <QResizeEvent>
#include <QPainterPath>
#include <cmath>
#include <QtMath>

namespace kobalt::ui {
LightSwipeNotice::LightSwipeNotice(QWidget *parent)
    : Panel(parent, Edges(Qt::LeftEdge) | Qt::TopEdge | Qt::RightEdge | Qt::BottomEdge)
{
    setEdgeWidth(metrics::chrome::heavyRule);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    percentage = new ui::InterfaceLabel(this);
    percentage->setObjectName("lightSwipeValue");
    caption = new ui::InterfaceLabel(this);
    caption->setObjectName("lightSwipeCaption");
    setTreeLook(percentage, looks::font(metrics::lightSwipe::percentText));
    setTreeLook(caption, looks::font(metrics::lightSwipe::captionText).inked(Tone::SwipeCaption));
    auto font = interfaceFont(metrics::lightSwipe::captionText);
    font.setLetterSpacing(QFont::AbsoluteSpacing, px(2));
    caption->setFont(font);
    setLevel(false, 0);
}

void LightSwipeNotice::setLevel(bool warmth, int value)
{
    const int next = qBound(0, value, 100);
    const bool changed = warm != warmth || level != next;
    warm = warmth;
    level = next;
    percentage->setText(strings::localizedPercent(level));
    caption->setText(
            (warm ? strings::get("light_panel.warmth") : strings::get("light_panel.brightness"))
                    .toUpper());
    setAccessibleName((warm ? strings::get("reader.warmth") : strings::get("reader.brightness"))
                              .arg(strings::percentArgument(level)));
    if (changed)
        update();
}

void LightSwipeNotice::centerIn(const QSize &viewport)
{
    const int cardWidth = qMin(int(metrics::lightSwipe::width),
                               qMax(1, viewport.width() - 2 * int(metrics::spacing::section)));
    const int cardHeight = qMin(int(metrics::lightSwipe::height), viewport.height());
    setGeometry((viewport.width() - cardWidth) / 2, (viewport.height() - cardHeight) / 2, cardWidth,
                cardHeight);
}

void LightSwipeNotice::resizeEvent(QResizeEvent *event)
{
    Panel::resizeEvent(event);
    const int x =
            metrics::lightSwipe::inset + metrics::lightSwipe::iconWidth + metrics::lightSwipe::gap;
    const int top = (height()
                     - int(metrics::lightSwipe::percentText + metrics::lightSwipe::captionGap
                           + metrics::lightSwipe::captionText))
            / 2;
    percentage->setGeometry(x, top, qMax(0, width() - x - int(metrics::lightSwipe::inset)),
                            metrics::lightSwipe::percentText);
    caption->setGeometry(x,
                         top + metrics::lightSwipe::percentText + metrics::lightSwipe::captionGap,
                         qMax(0, width() - x - int(metrics::lightSwipe::inset)),
                         metrics::lightSwipe::captionText);
}

void LightSwipeNotice::paintEvent(QPaintEvent *event)
{
    Panel::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal side = warm ? 64. : 72.;
    const qreal scale = qMin(qreal(metrics::lightSwipe::iconWidth) / side,
                             qreal(metrics::lightSwipe::iconHeight) / side);
    painter.translate(metrics::lightSwipe::inset
                              + (metrics::lightSwipe::iconWidth - side * scale) / 2.,
                      (height() - side * scale) / 2.);
    painter.scale(scale, scale);
    if (!warm)
        painter.translate(4, 6);
    const QColor ink = palette().color(QPalette::WindowText);
    painter.setPen(QPen(ink, 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    auto line = [&](qreal x, qreal y, qreal dx, qreal dy) {
        painter.drawLine(QPointF(x, y), QPointF(x + dx, y + dy));
    };
    if (warm) {
        painter.drawEllipse(QPointF(32, 32), 12, 12);
        for (int i = 0; i < 8; ++i) {
            const qreal angle = i * 3.141592653589793 / 4, x = 32 + 19 * std::cos(angle),
                        y = 32 + 19 * std::sin(angle);
            if (level == 0) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(ink);
                painter.drawEllipse(QPointF(x, y), 1.25, 1.25);
            } else {
                painter.setPen(QPen(ink, level >= 80 ? 3.5 : 2.5, Qt::SolidLine, Qt::RoundCap));
                painter.setBrush(Qt::NoBrush);
                line(x, y, 8. * level / 100 * std::cos(angle), 8. * level / 100 * std::sin(angle));
            }
        }
    } else {
        QPainterPath bulb;
        bulb.moveTo(23, 43);
        bulb.cubicTo(23, 36, 14, 33, 14, 23);
        bulb.arcTo(QRectF(14, 5, 36, 36), 180, -180);
        bulb.cubicTo(50, 33, 41, 36, 41, 43);
        bulb.closeSubpath();
        painter.drawPath(bulb);
        painter.save();
        painter.setClipPath(bulb);
        painter.fillRect(QRectF(12, 43 - 38. * level / 100, 40, 38. * level / 100), ink);
        painter.restore();
        line(24, 48, 16, 0);
        line(25, 53, 14, 0);
        line(28, 58, 8, 0);
        if (level >= 30) {
            line(8, 25, -5, 0);
            line(56, 25, 5, 0);
        }
        if (level >= 50) {
            line(8, 7, 3, 3);
            line(56, 7, -3, 3);
        }
        if (level >= 80)
            line(32, -4, 0, 3);
    }
}
} // namespace kobalt::ui
