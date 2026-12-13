#include "annotation_hit_test.h"
#include "engine/types.h"
#include "ui/style/metrics.h"

namespace kobalt {
namespace metrics = ui::metrics;

int AnnotationHandles::Handle::tapRadius() const
{
    return arrow == Qt::NoArrow ? int(metrics::selection::handleRadius)
                                : int(metrics::selection::handlePressedRadius);
}

QRect AnnotationHandles::rect(int index, int pressed) const
{
    const auto &handle = handles[index];
    if (!handle.visible)
        return {};
    // A held handle is drawn larger, so its repaint covers that size.
    const int extent = radius(index, pressed);
    return QRect(handle.center - QPoint(extent, extent), QSize(2 * extent + 1, 2 * extent + 1));
}

int AnnotationHandles::radius(int index, int pressed) const
{
    const auto &handle = handles[index];
    const int extent =
            index == pressed ? int(metrics::selection::handlePressedRadius) : handle.tapRadius();
    return extent - handle.radiusReduction;
}

QRect AnnotationHandles::paintRect(int index, int pressed) const
{
    const auto &handle = handles[index];
    if (!handle.visible)
        return {};
    const int padding = ui::px(4);
    const auto bar = QRect(handle.bar.p1(), handle.bar.p2())
                             .normalized()
                             .adjusted(-padding, -padding, padding, padding);
    return rect(index, pressed).united(bar);
}

QRegion AnnotationHandles::region(int radius, int top) const
{
    QRegion region;
    for (const auto &handle : handles) {
        if (handle.visible) {
            const QPoint center = handle.center + QPoint(0, top);
            const int extent = handle.arrow == Qt::NoArrow
                    ? radius
                    : qMax(radius, int(metrics::selection::handlePressedRadius));
            region += QRegion(
                    QRect(center - QPoint(extent, extent), QSize(2 * extent + 1, 2 * extent + 1)),
                    QRegion::Ellipse);
        }
    }
    return region;
}

QRegion AnnotationHandles::layout(const AnnotationGeometry &geometry, Qt::ArrowType endArrow,
                                  QSize body, bool enabled, int pressed)
{
    QRegion dirty;
    for (int i = 0; i < 2; ++i) {
        const auto &edge = i == 0 ? geometry.start : geometry.end;
        auto &handle = handles[i];
        Handle next;
        next.visible = enabled && edge.visible && !geometry.rectangles.isEmpty();
        if (next.visible) {
            next.arrow = i == 1 ? endArrow : Qt::NoArrow;
            const auto corner = i == 0 ? edge.first : edge.last;
            const auto span = (i == 0 ? edge.last : edge.first) - corner;
            const int length = span.manhattanLength();
            const auto inward = span / qMax(1, length);
            next.center = corner - inward * ui::px(6);
            next.bar = QLine(edge.first, edge.last);
            // Use the size of the text edge, including in vertical writing.
            next.radiusReduction = qBound(0, (ui::px(55) - length) / 4, ui::px(4));
            const int extent = next.tapRadius();
            next.center.setX(
                    qBound(extent, next.center.x(), qMax(extent, body.width() - extent - 1)));
            next.center.setY(
                    qBound(extent, next.center.y(), qMax(extent, body.height() - extent - 1)));
            next.target = (edge.first + edge.last) / 2 - edge.outward * ui::px(4);
        }
        if (handle.visible == next.visible && handle.center == next.center
            && handle.target == next.target && handle.bar == next.bar && handle.arrow == next.arrow
            && handle.radiusReduction == next.radiusReduction)
            continue;
        dirty += paintRect(i, pressed);
        handle = next;
        dirty += paintRect(i, pressed);
    }
    return dirty;
}

AnnotationHandles::Hit AnnotationHandles::hit(QPoint point) const
{
    Hit hit;
    qreal distance =
            qreal(metrics::selection::handleHitRadius) * int(metrics::selection::handleHitRadius);
    for (int i = 0; i < 2; ++i) {
        const auto &handle = handles[i];
        const QPoint delta = point - handle.center;
        const qreal squared = QPoint::dotProduct(delta, delta);
        if (handle.visible && squared <= distance) {
            hit.boundary = i;
            distance = squared;
        }
    }
    if (hit.boundary >= 0) {
        const auto &handle = handles[hit.boundary];
        hit.offset = point - handle.target;
        const int radius = handle.tapRadius();
        hit.endTap = hit.boundary == 1 && distance <= radius * radius;
    }
    return hit;
}

int annotationDragPageDirection(const AnnotationPageEdges &edges, QPoint point, int pageWidth)
{
    if (edges.first.text.isEmpty() || edges.last.text.isEmpty())
        return 0;
    const auto before = [&](const SelectionEndpoint &edge, const AnnotationToken &token,
                            bool start) {
        if (!edge.visible || token.rectangles.isEmpty())
            return false;
        const auto rect = start ? token.rectangles.first() : token.rectangles.last();
        const int tolerance = ui::px(8);
        if (edges.columns > 1
            && ((point.x() < pageWidth / 2) != (rect.center().x() < pageWidth / 2)))
            return false;
        if (edges.vertical) {
            // Vertical lines progress in the direction between the terminal words.
            const int flow = edges.last.rectangles.last().center().x()
                            >= edges.first.rectangles.first().center().x()
                    ? 1
                    : -1;
            if ((point.x() - rect.center().x()) * flow * (start ? -1 : 1)
                > rect.width() / 2 + tolerance)
                return true;
        } else if (start ? point.y() < rect.top() - tolerance
                         : point.y() > rect.bottom() + tolerance) {
            return true;
        }
        const QPoint middle = (edge.first + edge.last) / 2;
        const bool onLine = edges.vertical ? point.x() >= rect.left() && point.x() <= rect.right()
                                           : point.y() >= rect.top() && point.y() <= rect.bottom();
        return onLine && QPoint::dotProduct(point - middle, edge.outward) > tolerance;
    };
    if (before(edges.start, edges.first, true))
        return -1;
    if (before(edges.end, edges.last, false))
        return 1;
    return 0;
}

} // namespace kobalt
