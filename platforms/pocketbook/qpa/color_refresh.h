#pragma once
#include <QImage>

namespace pocketbook {
inline bool containsColor(const QImage &panel, const QRect &area)
{
    const QRect rect = area.intersected(panel.rect());
    if (rect.isEmpty())
        return false;
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        const auto *pixel = panel.constScanLine(y) + 3 * rect.left();
        for (int x = 0; x < rect.width(); ++x, pixel += 3)
            if (pixel[0] != pixel[1] || pixel[1] != pixel[2])
                return true;
    }
    return false;
}

// InkView uses HQ to draw color and to clear color left on the panel.
// Inspect the physical update rectangle on both sides of the framebuffer write.
template <typename Paint>
bool paintForRefresh(QImage &panel, const QRect &rect, bool previousFrameUnknown, Paint paint)
{
    const bool rgb = panel.format() == QImage::Format_RGB888;
    const bool clearColor = rgb && (previousFrameUnknown || containsColor(panel, rect));
    paint();
    return clearColor || (rgb && containsColor(panel, rect));
}
} // namespace pocketbook
