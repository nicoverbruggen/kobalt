#pragma once
#include "platform/api/reader_host_services.h"
#include <QGraphicsProxyWidget>
#include <QGraphicsView>

namespace kobalt::android {
// Android reports the keyboard in window coordinates. The reader draws in
// physical pixels inside a viewport inset from the system bars.
inline QRect keyboardBounds(QWidget *window, const QRectF &bounds)
{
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
