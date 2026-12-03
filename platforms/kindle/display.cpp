#include "platform/api/display_refresh.h"
#include "platform/api/loopback.h"
#include <QApplication>
#include <QWidget>
#include <QWindow>
#include <cerrno>

namespace kobalt::platform {
void requestRefresh(QWidget *, RefreshIntent intent)
{
    if (intent != RefreshIntent::CleanPage && intent != RefreshIntent::Cover)
        return;
    // The visible canvas owns the native window; reader widgets are embedded
    // in a graphics proxy. The Kindle QPA consumes this at its next flush.
    for (auto *surface : QApplication::topLevelWidgets()) {
        if (surface->objectName() == QStringLiteral("kindleWindow") && surface->windowHandle()) {
            surface->windowHandle()->setProperty("kobalt.fullRefresh", true);
            surface->update();
            break;
        }
    }
}

void setReaderRefreshWindow(QWidget *) { }

QWidget *readerRefreshWindow()
{
    return nullptr;
}

bool configureLoopback(int *error)
{
    if (error)
        *error = ENOTSUP;
    return false;
}
} // namespace kobalt::platform
