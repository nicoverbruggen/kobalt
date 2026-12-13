#pragma once
#include <QWidget>
#include <functional>

class QLabel;

namespace kobalt::ui {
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
} // namespace kobalt::ui
