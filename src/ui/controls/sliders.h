#pragma once
#include <QSlider>
#include <QVBoxLayout>
#include <QVector>
#include <QStringList>
#include <functional>

class QLabel;

namespace kobalt::ui {
class SettingSlider : public QSlider
{
public:
    SettingSlider(QWidget *parent, int minimum, int maximum, int step = 1);
    std::function<void(int)> committed;
    // Runs before a drag or a plus or minus press changes the value.
    std::function<void()> adjusting;

    bool interacting() const { return tracking; }
    enum class MarkerMode { Positions, Stops, Checkpoints };

    // The parts of the row that sliderRow() builds around this slider: the
    // label that shows the value, and the minus and plus buttons. They are
    // null and empty for a slider without such a row.
    QLabel *valueLabel() const { return rowValue; }

    const QVector<QWidget *> &stepButtons() const { return rowSteps; }

    void setRowParts(QLabel *value, QWidget *less, QWidget *more)
    {
        rowValue = value;
        rowSteps = { less, more };
    }

    void setDotMarkers(bool enabled)
    {
        dotMarkers = enabled;
        update();
    }

    // A fixed position marker on the same rail, without pointer or keyboard input.
    void setReadOnlyIndicator(bool enabled)
    {
        cancel();
        readOnlyIndicator = enabled;
        update();
    }

    // Stops are evenly spaced and snap pointer gestures. Buttons retain singleStep().
    void setMarkers(const QVector<int> &values, MarkerMode mode = MarkerMode::Positions);

    // Extra Stops-mode targets use the existing rail positions without drawing marks or labels.
    void setAdditionalStops(const QVector<int> &values) { additionalStops = values; }

    // Checkpoints use equal spacing but allow values between the marks.
    void setMarkerLabels(const QStringList &labels);
    void nudge(int steps);

protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    bool tracking = false;
    bool dotMarkers = false;
    bool readOnlyIndicator = false;
    QLabel *rowValue = nullptr;
    QVector<QWidget *> rowSteps;
    int original = 0;
    QVector<int> markers;
    QVector<int> additionalStops;
    QStringList markerLabels;
    MarkerMode markerMode = MarkerMode::Positions;
    int positionForValue(int value) const;
    void moveTo(qreal x);
    void cancel();
    void finish();
};

// A full-range rail with a draggable viewport. Presentation updates never emit
// moved; pointer input reports the first visible value while preserving the span.
class RangeOverview final : public QWidget
{
public:
    explicit RangeOverview(QWidget *parent);
    void setRange(int count, int first, int last, int current);
    QRect windowBounds() const;
    std::function<void(int)> moved;

protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    int count = 1, first = 0, last = 0, current = 0;
    int original = 0;
    qreal grab = 0;
    bool tracking = false;
    QRect trackBounds() const;
    qreal valueAt(qreal x) const;
    int xAt(int value) const;
    void begin(qreal x);
    void move(qreal x);
    void cancel();
};

// A rail with two handles that set a low and a high value, drawn like
// SettingSlider. The part of the rail between the handles is filled. The
// handles cannot cross: each stops `minimumGap` before the other. A press
// moves the nearer handle; where the handles meet, the side of the press
// decides, so the left half takes the low handle.
class RangeSlider final : public QWidget
{
public:
    RangeSlider(QWidget *parent, int minimum, int maximum, int minimumGap = 1);

    int low() const { return lowValue; }

    int high() const { return highValue; }

    int minimum() const { return minimumValue; }

    int maximum() const { return maximumValue; }

    int gap() const { return minimumGap; }

    // Clamps both values to the range and to the gap.
    void setValues(int low, int high);
    // Runs on every change, during a drag too.
    std::function<void(int low, int high)> changed;

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    enum class Handle { None, Low, High };
    int minimumValue, maximumValue, minimumGap;
    int lowValue, highValue;
    int originalLow = 0, originalHigh = 0;
    Handle active = Handle::None;
    int xFor(int value) const;
    int valueAt(qreal x) const;
    void apply(int low, int high);
    void begin(qreal x);
    void moveTo(qreal x);
    void cancel();
    void finish();
};

SettingSlider *sliderRow(QWidget *parent, QVBoxLayout *rows, const char *name,
                         const char *labelName, const QString &label, const char *lessName,
                         const char *moreName, int minimum, int maximum, int step,
                         std::function<void(int)> apply, const QString &prefix = {},
                         const QString &suffix = {}, const QStringList &markerLabels = {});
} // namespace kobalt::ui
