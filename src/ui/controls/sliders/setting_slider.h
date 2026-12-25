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

    // Chooses the value after a plus (1) or minus (-1) press on sliders whose
    // steps vary. Without it, a press moves by singleStep().
    std::function<int(int value, int direction)> stepped;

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

    // On a linear slider, snap drags independently of the step buttons.
    void setDragStep(int step) { dragStep = step; }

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
    int dragStep = 0;
    QStringList markerLabels;
    MarkerMode markerMode = MarkerMode::Positions;
    int positionForValue(int value) const;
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
