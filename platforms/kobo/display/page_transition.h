#pragma once
#include "page_animation.h"
#include "platform/api/reader_refresh.h"
#include <QBackingStore>
#include <QImage>
#include <QRegion>
#include <QWidget>

namespace kobalt {
inline bool pageNeedsFullUpdate(const QWidget *reader, bool color)
{
    const auto content = platform::pageRefreshContent(reader);
    const auto &regions = color ? content.colourRepairs : content.monoRepairs;
    return regions.intersects(reader->rect()) || (color && content.containsColour);
}

// Turns with large pictures or colour skip the sweep and refresh the whole
// screen once with the ordinary full-mode policy, as Nickel turns, without a
// flash. Both pages contribute regions, so leaving an illustration redraws it
// too. Only a failed sweep falls back to the `repair` cleanup.
template <class Submit>
bool submitPageTransition(QBackingStore *store, QWidget *reader, int direction, bool dark,
                          quint64 ordinary, quint64 repair, Submit submit)
{
    if (!direction || !pageAnimationsEnabled(pageAnimationSupport(), dark))
        return false;
    const QRect screen = reader->rect();
    if (pageNeedsFullUpdate(reader, pageAnimationPanel() == AnimationPanel::Color)) {
        submit(QRegion(screen), ordinary);
        return true;
    }
    auto *device = store->paintDevice();
    if (!device || device->devType() != QInternal::Image) {
        return false;
    }
    auto *pixels = static_cast<QImage *>(device);
    if (pixels->size() != screen.size()
        || (pixels->format() != QImage::Format_RGB32 && pixels->format() != QImage::Format_ARGB32
            && pixels->format() != QImage::Format_ARGB32_Premultiplied
            && pixels->format() != QImage::Format_RGBX8888
            && pixels->format() != QImage::Format_RGBA8888
            && pixels->format() != QImage::Format_RGBA8888_Premultiplied)) {
        return false;
    }
    armPageAnimation(direction, screen, dark);
    submit(QRegion(screen), ordinary);
    const bool swept = pageAnimationSucceeded();
    const bool failed = pageAnimationResult() == PageAnimationResult::Fallback;
    cancelPageAnimation();
    if (!swept && failed)
        submit(QRegion(screen), repair);
    return true;
}
} // namespace kobalt
