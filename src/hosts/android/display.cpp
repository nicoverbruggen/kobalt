#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include <QWidget>
#include <QVariant>

namespace kobalt::platform {
void prepareImagePaint(QWidget *, QPainter &, ImageSurface) { }

// The canvas attaches these requests to the Surface before painting and flushing.
void requestRefresh(QWidget *widget, RefreshIntent intent)
{
    if (!widget)
        return;
    // Reader maintenance runs again before the proxy's queued canvas paint.
    // A call without a text request must not cancel that pending frame's request.
    // prepareRefreshFrame consumes it when the Surface accepts the metadata.
    if (intent == RefreshIntent::ReadingText
        && widget->palette().color(QPalette::Window).lightness() > 127)
        widget->window()->setProperty("boox_text_frame", true);
    if (intent == RefreshIntent::CleanPage) {
        requestScreenCleanup(widget->window());
        widget->update();
    }
}

void setReaderRefreshWindow(QWidget *) { }

QWidget *readerRefreshWindow()
{
    return nullptr;
}
} // namespace kobalt::platform
