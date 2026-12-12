#pragma once
#include <QLine>
#include <QRegion>
#include <array>

namespace kobalt {
struct AnnotationGeometry;
struct AnnotationPageEdges;

// Geometry and hit tests use page body coordinates, excluding the header.
class AnnotationHandles
{
public:
    struct Handle
    {
        QPoint center, target;
        QLine bar;
        bool visible = false;
        Qt::ArrowType arrow = Qt::NoArrow;
        int radiusReduction = 0;

        int tapRadius() const;
    };

    struct Hit
    {
        int boundary = -1;
        QPoint offset;
        bool endTap = false;
    };

    const Handle &operator[](int index) const { return handles[index]; }

    QRegion layout(const AnnotationGeometry &geometry, Qt::ArrowType endArrow, QSize body,
                   bool enabled, int pressed);
    QRect rect(int index, int pressed) const;
    int radius(int index, int pressed) const;
    // Popup exclusions use widget coordinates.
    QRegion region(int radius, int top) const;
    Hit hit(QPoint point) const;

private:
    std::array<Handle, 2> handles;
    QRect paintRect(int index, int pressed) const;
};

int annotationDragPageDirection(const AnnotationPageEdges &edges, QPoint point, int pageWidth);
} // namespace kobalt
