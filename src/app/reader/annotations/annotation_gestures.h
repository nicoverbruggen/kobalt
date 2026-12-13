#pragma once
#include "annotation_hit_test.h"
#include <QElapsedTimer>
#include <QHash>
#include <functional>
#include <utility>

class QTouchEvent;

namespace kobalt {
class AnnotationSelectionGesture
{
public:
    // The drag target is larger than the dot. Until movement, nearby words
    // must still accept taps. Keep the original offset as the handle moves.
    void press(AnnotationHandles::Hit hit = {}) { pressed = hit; }

    int boundary() const { return pressed.boundary; }

    bool canStartDrag(bool moved, bool consumed) const
    {
        return pressed.boundary >= 0 && !dragging && !consumed && moved;
    }

    QPoint target(QPoint point) const { return point - pressed.offset; }

    void setDragging(bool active) { dragging = active; }

    bool active() const { return dragging; }

    bool finishDrag() { return std::exchange(dragging, false); }

    bool endTapped(bool moved) const { return !moved && pressed.endTap; }

private:
    AnnotationHandles::Hit pressed;
    bool dragging = false;
};

class AnnotationToggleGesture
{
public:
    enum class Result { Pass, Consume, Toggle };
    Result touch(const QTouchEvent *event, QRect body, const std::function<void()> &cancelHold);
    void cancelTouch();
    void pressRight(Qt::MouseButtons buttons);

    bool trackingRight() const { return rightPressed; }

    void moveRight(Qt::MouseButtons buttons, QPointF delta);
    bool releaseRight(Qt::MouseButtons buttons, QPointF delta);

    void cancelRight() { rightPressed = false; }

private:
    QElapsedTimer touchClock;
    QHash<int, QPointF> touchOrigins;
    bool multipleTouch = false, annotationTouch = false, rightPressed = false, rightMoved = false;
};
} // namespace kobalt
