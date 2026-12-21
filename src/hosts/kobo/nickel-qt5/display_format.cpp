#include "display_format.h"
#include "render/grayscale.h"
#include "support/diagnostics.h"
#include <QApplication>
#include <QBackingStore>
#include <QHash>
#include <QThread>
#include <QWidget>
#include <dlfcn.h>

extern "C" void *nh_dlhook(void *, const char *, void *);

namespace kobalt::nickel_qt5 {
namespace {
using BeginPaint = void (*)(QBackingStore *, const QRegion &);
using EndPaint = void (*)(QBackingStore *);
BeginPaint nextBeginPaint = nullptr;
EndPaint nextEndPaint = nullptr;
thread_local bool grayscale = false;
QHash<QBackingStore *, QRegion> painted;

void beginPaint(QBackingStore *store, const QRegion &region)
{
    nextBeginPaint(store, region);
    if (grayscale && qApp && QThread::currentThread() == qApp->thread())
        painted.insert(store, region);
}

void endPaint(QBackingStore *store)
{
    // Qt invalidates the paint device at endPaint, before the flush. A nested
    // dialog can paint another store while the first window is still painting.
    if (grayscale && qApp && QThread::currentThread() == qApp->thread()) {
        const auto region = painted.take(store);
        auto *device = region.isEmpty() ? nullptr : store->paintDevice();
        if (device && device->devType() == QInternal::Image) {
            auto &image = *static_cast<QImage *>(device);
            if (image.devicePixelRatio() == 1 && image.size() == store->size())
                for (const auto &rect : region.rects())
                    render::grayscale(image, rect);
        }
    }
    nextEndPaint(store);
}
} // namespace

bool installSystemGrayscale()
{
    static bool attempted = false;
    if (attempted)
        return nextBeginPaint && nextEndPaint;
    attempted = true;
    void *widgets = dlopen("libQt5Widgets.so.5", RTLD_LAZY | RTLD_NOLOAD);
    if (!widgets)
        return false;
    const char *begin = "_ZN13QBackingStore10beginPaintERK7QRegion";
    const char *end = "_ZN13QBackingStore8endPaintEv";
    if (dlsym(widgets, begin) && dlsym(widgets, end)) {
        nextEndPaint = reinterpret_cast<EndPaint>(
                nh_dlhook(widgets, end, reinterpret_cast<void *>(endPaint)));
        if (nextEndPaint)
            nextBeginPaint = reinterpret_cast<BeginPaint>(
                    nh_dlhook(widgets, begin, reinterpret_cast<void *>(beginPaint)));
        if (nextEndPaint && !nextBeginPaint) {
            if (nh_dlhook(widgets, end, reinterpret_cast<void *>(nextEndPaint))
                == reinterpret_cast<void *>(endPaint))
                nextEndPaint = nullptr;
            else
                diagnostic("grayscale-rollback-failed", {}, DiagnosticSeverity::Error);
        }
    }
    dlclose(widgets);
    return nextBeginPaint && nextEndPaint;
}

bool systemGrayscaleEnabled()
{
    return grayscale;
}

void setSystemGrayscale(bool enabled)
{
    if (grayscale == enabled || !nextBeginPaint || !nextEndPaint)
        return;
    grayscale = enabled;
    painted.clear();
    // In particular, repaint Nickel's Home window behind the open reader.
    for (auto *window : QApplication::topLevelWidgets())
        if (window->isVisible())
            window->update();
}
} // namespace kobalt::nickel_qt5
