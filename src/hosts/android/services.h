#pragma once
#include "platform/api/reader_host_services.h"
#include <QGraphicsProxyWidget>
#include <QGraphicsView>

namespace kobalt::android {
// Android reports keyboard pixels. The viewport origin and the proxy transform
// use logical window coordinates, even when the reader draws in physical pixels.
inline QRect keyboardBounds(QWidget *window, const QRectF &pixels, qreal ratio)
{
    const QRectF bounds(pixels.topLeft() / ratio, pixels.size() / ratio);
    auto *proxy = window->graphicsProxyWidget();
    if (bounds.isEmpty() || !proxy || !proxy->scene())
        return bounds.toAlignedRect();
    const auto views = proxy->scene()->views();
    if (views.isEmpty())
        return bounds.toAlignedRect();
    auto *view = views.first();
    auto *viewport = view->viewport();
    const auto origin = viewport->mapTo(view->window(), QPoint());
    const auto transform = proxy->deviceTransform(view->viewportTransform());
    return transform.inverted().mapRect(bounds.translated(-origin)).toAlignedRect();
}

ReaderHostServices readerHostServices();
} // namespace kobalt::android
