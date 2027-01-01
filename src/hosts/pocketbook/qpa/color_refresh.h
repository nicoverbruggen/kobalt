#pragma once
#include "render/page_refresh_regions.h"
#include <QImage>
#include <QVarLengthArray>

namespace pocketbook {
inline bool containsColor(const QImage &panel, const QRect &area)
{
    const QRect rect = area.intersected(panel.rect());
    if (rect.isEmpty())
        return false;
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        const auto *pixel = panel.constScanLine(y) + 3 * rect.left();
        for (int x = 0; x < rect.width(); ++x, pixel += 3)
            if (kobalt::hasVisibleColor(qRgb(pixel[0], pixel[1], pixel[2])))
                return true;
    }
    return false;
}

struct RefreshBand
{
    QRect area;
    bool hq;
};

// Keep colored reading controls out of the body's waveform decision. The host
// supplies the body only on partial page turns. All coordinates are physical.
template <typename Paint>
QVarLengthArray<RefreshBand, 3> paintForRefresh(QImage &panel, const QRect &rect,
                                                bool previousFrameUnknown, const QRect &body,
                                                bool sideways, Paint paint)
{
    const bool rgb = panel.format() == QImage::Format_RGB888;
    QVarLengthArray<RefreshBand, 3> bands;
    auto add = [&](const QRect &area) {
        if (!area.isEmpty())
            bands.append(RefreshBand{
                    area, rgb && (previousFrameUnknown || containsColor(panel, area)) });
    };
    if (rgb && !previousFrameUnknown && !body.isEmpty()) {
        // InkView expands updates to four-pixel boundaries. Give shared rows
        // to the controls so consecutive submissions cannot overlap.
        const int start = sideways ? rect.left() : rect.top();
        const int end = start + (sideways ? rect.width() : rect.height());
        const int first = qBound(start, ((sideways ? body.left() : body.top()) + 3) & ~3, end);
        const int last = qBound(first, ((sideways ? body.right() : body.bottom()) + 1) & ~3, end);
        auto slice = [&](int from, int to) {
            add(sideways ? QRect(from, rect.y(), to - from, rect.height())
                         : QRect(rect.x(), from, rect.width(), to - from));
        };
        slice(start, first);
        slice(first, last);
        slice(last, end);
    } else {
        add(rect);
    }
    paint();
    // Drawing and erasing color both need HQ. Merge adjacent equal modes so
    // ordinary text turns still submit once and can use the strip animation.
    int count = 0;
    for (auto band : bands) {
        if (rgb && !band.hq)
            band.hq = containsColor(panel, band.area);
        if (count && bands[count - 1].hq == band.hq)
            bands[count - 1].area |= band.area;
        else
            bands[count++] = band;
    }
    bands.resize(count);
    return bands;
}
} // namespace pocketbook
