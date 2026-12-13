#pragma once
#include "ui/style/theme.h"
#include "ui/controls/labels/interface_label.h"
#include <QFont>
#include <QLabel>

namespace kobalt::ui {
// Draws a battery whose body fills `body`; the terminal sits outside it. A
// negative percent draws an empty battery. Insets scale with the body height.
void paintBattery(QPainter &painter, const QRectF &body, int percent, bool charging,
                  const QColor &ink, const QColor &paper);
// Draws the charging bolt upright around center, at the scale of a body
// `scale` times the reference battery's height.
void paintBatteryBolt(QPainter &painter, const QPointF &center, qreal scale, const QColor &ink,
                      const QColor &paper);
// The width of the battery drawn for a body of this height, terminal included.
qreal batteryWidth(qreal bodyHeight);
// Fit a fixed percentage sample to the icon's body, independent of its value.
QFont batteryTextFont(QFont font, qreal bodyHeight, int weight = -1);

class BatteryIndicator : public InterfaceLabel
{
public:
    explicit BatteryIndicator(QWidget *parent);
    void setStatus(int percent, bool charging);

    // The charge in percent, or a negative value while it is unknown.
    int level() const { return percent; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    int percent = -2;
    bool charging = false;
};
} // namespace kobalt::ui
