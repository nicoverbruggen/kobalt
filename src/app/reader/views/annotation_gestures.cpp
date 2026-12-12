#include "annotation_gestures.h"
#include "ui/input/input.h"
#include "ui/style/metrics.h"
#include <QTouchEvent>

namespace kobalt {
namespace metrics = ui::metrics;

static bool annotationCenter(QRect body, QPointF point)
{
    return QRectF(body.left() + body.width() / 3., body.top() + body.height() / 3.,
                  body.width() / 3., body.height() / 3.)
            .contains(point);
}

AnnotationToggleGesture::Result
AnnotationToggleGesture::touch(const QTouchEvent *event, QRect body,
                               const std::function<void()> &cancelHold)
{
    const auto contacts = ui::touchContacts(event);
    if (event->type() == QEvent::TouchBegin) {
        touchClock.start();
        touchOrigins.clear();
        multipleTouch = false;
        annotationTouch = true;
    }
    int active = 0;
    for (const auto &contact : contacts) {
        if (!touchOrigins.contains(contact.id)) {
            if (touchClock.elapsed() > 150 || !annotationCenter(body, contact.position)) {
                annotationTouch = false;
            }
            if (touchOrigins.size() < 3) {
                touchOrigins.insert(contact.id, contact.position);
            }
        }
        if ((contact.position - touchOrigins.value(contact.id)).manhattanLength()
            > metrics::lookup::moveTolerance) {
            annotationTouch = false;
        }
        if (!contact.released) {
            ++active;
        }
    }
    if (touchOrigins.size() > 1 && !multipleTouch) {
        multipleTouch = true;
        if (active != 2) {
            annotationTouch = false;
        }
        cancelHold();
    }
    if (touchOrigins.size() > 2 || touchClock.elapsed() > 350) {
        annotationTouch = false;
    }
    // A first contact alone is still eligible when the second arrives shortly after it.
    if (!multipleTouch && touchOrigins.size() == 1 && event->type() == QEvent::TouchBegin) {
        annotationTouch = annotationCenter(body, contacts.first().position);
    }
    if (!multipleTouch) {
        return Result::Pass;
    }
    if (event->type() == QEvent::TouchEnd || active == 0) {
        const bool request = annotationTouch;
        cancelTouch();
        return request ? Result::Toggle : Result::Consume;
    }
    return Result::Consume;
}

void AnnotationToggleGesture::cancelTouch()
{
    multipleTouch = annotationTouch = false;
    touchOrigins.clear();
}

void AnnotationToggleGesture::pressRight(Qt::MouseButtons buttons)
{
    rightPressed = buttons == Qt::RightButton;
    rightMoved = false;
}

void AnnotationToggleGesture::moveRight(Qt::MouseButtons buttons, QPointF delta)
{
    rightMoved |=
            buttons != Qt::RightButton || delta.manhattanLength() > metrics::lookup::moveTolerance;
}

bool AnnotationToggleGesture::releaseRight(Qt::MouseButtons buttons, QPointF delta)
{
    const bool request = rightPressed && !rightMoved && buttons == Qt::NoButton
            && delta.manhattanLength() <= metrics::lookup::moveTolerance;
    cancelRight();
    return request;
}
} // namespace kobalt
