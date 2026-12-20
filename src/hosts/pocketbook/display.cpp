#include "platform/api/display_refresh.h"
#include <QPointer>
#include <QWidget>
#include <QWindow>

namespace kobalt::platform {
void prepareImagePaint(QWidget *, QPainter &, ImageSurface) { }

namespace {
QPointer<QWidget> root;
}

void setReaderRefreshWindow(QWidget *widget)
{
    root = widget;
}

QWidget *readerRefreshWindow()
{
    return root.data();
}

void requestRefresh(QWidget *, RefreshIntent intent)
{
    if (intent == RefreshIntent::CleanPage && root && root->windowHandle()) {
        root->windowHandle()->setProperty("kobalt.fullRefresh", true);
        root->update();
    }
}
} // namespace kobalt::platform
