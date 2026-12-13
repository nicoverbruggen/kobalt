#include "battery_indicator.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/icons.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/percentage_text.h"
#include <QPainter>
#include <cmath>
#include <QtMath>

namespace kobalt::ui {
BatteryIndicator::BatteryIndicator(QWidget *parent) : InterfaceLabel(parent)
{
    setFixedSize(metrics::panel::batteryWidth, metrics::panel::statusHeight);
    setContentsMargins(0, 0, metrics::panel::batteryTextInset, 0);
    setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    setStatus(-1, false);
}

void BatteryIndicator::setStatus(int value, bool pluggedIn)
{
    value = value >= 0 && value <= 100 ? value : -1;
    if (percent == value && charging == pluggedIn)
        return;
    percent = value;
    charging = pluggedIn;
    setText(percent < 0 ? strings::get("components.battery_unknown")
                        : strings::percentage(percent));
    setAccessibleName(percent < 0
                              ? strings::get("components.battery_level_unavailable")
                              : strings::get("components.battery_percent")
                                        .arg(percent)
                                        .arg(charging ? strings::get("components.charging") : ""));
    update();
}

void paintBattery(QPainter &painter, const QRectF &body, int percent, bool charging,
                  const QColor &ink, const QColor &paper)
{
    // The menu's battery is the reference size; smaller ones scale its parts.
    const qreal scale = body.height() / int(metrics::panel::batteryBodyHeight);
    const auto part = [scale](int pixels) { return px(pixels) * scale; };
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(ink, metrics::panel::batteryStroke));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(body);
    painter.fillRect(QRectF(body.right() + part(2), body.center().y() - part(4), part(3), part(8)),
                     ink);
    auto fill = body.adjusted(part(4), part(4), -part(4), -part(4));
    fill.setWidth(qRound(fill.width() * qMax(0, percent) / 100.0));
    painter.fillRect(fill, ink);
    if (charging)
        paintBatteryBolt(painter, body.center(), scale, ink, paper);
    painter.restore();
}

void paintBatteryBolt(QPainter &painter, const QPointF &center, qreal scale, const QColor &ink,
                      const QColor &paper)
{
    const QPolygonF bolt(
            QVector<QPointF>{ center + QPointF(2, -9) * scale, center + QPointF(-5, 1) * scale,
                              center + QPointF(0, 1) * scale, center + QPointF(-2, 9) * scale,
                              center + QPointF(5, -1) * scale, center + QPointF(0, -1) * scale });
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(paper, 2 * scale));
    painter.setBrush(ink);
    painter.drawPolygon(bolt);
    painter.restore();
}

qreal batteryWidth(qreal bodyHeight)
{
    const qreal scale = bodyHeight / int(metrics::panel::batteryBodyHeight);
    return (int(metrics::panel::batteryBodyWidth) + px(5)) * scale;
}

QFont batteryTextFont(QFont font, qreal bodyHeight, int weight)
{
    const auto sample = renderPrivateText(strings::localizedPercent(100), font, weight).image;
    int first = sample.height(), last = -1;
    for (int y = 0; y < sample.height(); ++y) {
        const auto *pixels = reinterpret_cast<const QRgb *>(sample.constScanLine(y));
        for (int x = 0; x < sample.width(); ++x)
            if (qAlpha(pixels[x]) > 128) {
                first = qMin(first, y);
                last = y;
                break;
            }
    }
    if (last >= first)
        font.setPixelSize(qMax(1, qRound(font.pixelSize() * bodyHeight / (last - first + 1))));
    return font;
}

void BatteryIndicator::paintEvent(QPaintEvent *event)
{
    const bool privateText = needsPrivateText(text(), font());
    if (!privateText)
        InterfaceLabel::paintEvent(event);
    QPainter painter(this);
    if (privateText) {
        painter.setFont(font());
        painter.setPen(labelInk(this));
        // Align the visible digits with the icon, rather than the padded font line.
        drawOpticalPrivateText(painter, contentsRect(), text(), alignment());
    }
    const QRectF body(width() - metrics::panel::batteryIconSize + 1,
                      (height() - metrics::panel::batteryBodyHeight) / 2.0,
                      metrics::panel::batteryBodyWidth, metrics::panel::batteryBodyHeight);
    paintBattery(painter, body, percent, charging, palette().color(QPalette::WindowText),
                 palette().color(QPalette::Window));
}
} // namespace kobalt::ui
