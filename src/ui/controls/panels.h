#pragma once
#include "ui/style/theme.h"
#include "text.h"
#include <QFrame>
#include <QFont>
#include <QLabel>

namespace kobalt::ui {
void paintBrandIcon(QPainter &painter, const QRectF &bounds, const QColor &ink);

// Center the symbol and outlined wordmark as one group, without loading fonts.
void paintBrandSplash(QPainter &painter, const QPointF &center, qreal scale, const QColor &ink);

class BrandIcon final : public QWidget
{
public:
    explicit BrandIcon(QWidget *parent) : QWidget(parent) { }

protected:
    void paintEvent(QPaintEvent *) override;
};

// A percentage bar. Value changes queue only the changed fill for painting.
class ProgressBar final : public QWidget
{
public:
    explicit ProgressBar(QWidget *parent);

    int value() const { return percent; }

    void setValue(int value);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    int percent = 0;
    QRect fillRect(int value) const;
};

class Panel : public QFrame
{
public:
    explicit Panel(QWidget *parent = nullptr, Edges separators = {});

    void setEdges(Edges edges)
    {
        separators = edges;
        update();
    }

    void setEdgeWidth(int value)
    {
        edgeWidth = value;
        update();
    }

    void setSoftEdges(bool value)
    {
        softEdges = value;
        update();
    }

    // Density-scaled rules in the divider color, drawn after the separators.
    void setDividers(Edges edges)
    {
        dividers = edges;
        update();
    }

    // The palette role of the panel's paper. The theme sets the palette on
    // every widget, so a style sheet background would not last.
    void setFill(QPalette::ColorRole role)
    {
        fill = role;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Edges separators, dividers;
    bool softEdges = false;
    QPalette::ColorRole fill = QPalette::Window;
    int edgeWidth = 0; // Zero follows the current density; positive values are explicit widths.
};

class LightSwipeNotice final : public Panel
{
public:
    explicit LightSwipeNotice(QWidget *parent);
    void setLevel(bool warmth, int percentage);
    void centerIn(const QSize &viewport);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QLabel *percentage, *caption;
    int level = 0;
    bool warm = false;
};

class AnnotationModeNotice final : public Panel
{
public:
    explicit AnnotationModeNotice(QWidget *parent);
    void setModeEnabled(bool enabled);
    void centerIn(const QSize &viewport);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QLabel *state, *caption;
    bool modeEnabled = false;
};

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

class BluetoothIndicator final : public QWidget
{
public:
    explicit BluetoothIndicator(QWidget *parent);

    // The radio is on, whether or not a device is connected.
    bool active() const { return enabled; }

    // Returns whether anything changed.
    bool setStatus(bool enabled, bool connected);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    bool enabled = false, connected = false;
};

class WifiIndicator final : public QWidget
{
public:
    explicit WifiIndicator(QWidget *parent);

    // The radio is on, whether or not it has a network.
    bool active() const { return enabled; }

    bool setStatus(bool enabled, bool connected, int strength);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    bool enabled = false, connected = false;
    int strength = -1;
};
} // namespace kobalt::ui
