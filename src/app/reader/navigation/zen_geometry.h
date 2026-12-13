#pragma once
#include <QPainterPath>
#include <QRegion>
#include <QPainter>

namespace kobalt::reader::zenGeometry {
QPainterPath zenOutline(const QRectF &rect);
QPainterPath openFrame(const QRectF &rect, qreal radius, Qt::Edge open);
QRegion roundedMask(const QRect &rect, bool top);
void paintCornerMasks(QPainter &painter, const QRectF &rect, qreal radius, bool top,
                      const QColor &paper);
} // namespace kobalt::reader::zenGeometry
