#pragma once
#include "hosts/standalone/canvas.h"
#include <QApplication>
#include <QMouseEvent>
#include <QTest>

namespace kobalt::test {
class Canvas final : public standalone::WidgetCanvas
{
public:
    Canvas(QWidget *surface, QSize size) : WidgetCanvas(nullptr)
    {
        surface->setFixedSize(size);
        setContent(surface);
        setSceneRect(QRectF(QPointF(), size));
    }

    void resizeEvent(QResizeEvent *event) override
    {
        WidgetCanvas::resizeEvent(event);
        fitInView(sceneRect(), Qt::KeepAspectRatio);
    }
};

inline bool clickAt(Canvas &canvas, QPoint point)
{
    QCoreApplication::processEvents();
    const auto local = canvas.mapFromScene(point);
    if (!canvas.viewport()->rect().contains(local))
        return false;
    QTest::mouseClick(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, local);
    return true;
}

inline bool click(Canvas &canvas, QWidget *widget)
{
    QCoreApplication::processEvents();
    if (!widget || !widget->isVisible() || !widget->isEnabled())
        return false;
    const auto point = widget->mapTo(canvas.content, widget->rect().center());
    const auto *receiver = canvas.content->childAt(point);
    if (receiver != widget && (!receiver || !widget->isAncestorOf(receiver)))
        return false;
    return clickAt(canvas, point);
}

inline void pointerEvent(QWidget *widget, QEvent::Type type, ulong timestamp, QPoint point)
{
    QMouseEvent event(type, point, widget->mapToGlobal(point), Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                      Qt::NoModifier);
    event.setTimestamp(timestamp);
    QApplication::sendEvent(widget, &event);
}
} // namespace kobalt::test
