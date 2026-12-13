#pragma once
#include <functional>

class QLabel;
#include "setting_slider.h"

namespace kobalt::ui {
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
} // namespace kobalt::ui
