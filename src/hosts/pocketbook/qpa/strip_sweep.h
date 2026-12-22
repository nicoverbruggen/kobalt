#pragma once
#include "model/page_turn_animation.h"
#include <QRect>
#include <QTransform>

namespace pocketbook {
// The strips of one page turn, in panel coordinates.
struct StripSweep
{
    // InkView widens each update to multiples of 4 pixels. Strips that end
    // between those multiples would overlap, and the display driver would have
    // to refresh the shared pixels again.
    static constexpr int alignment = 8;

    QRect area;
    int direction = 0;
    int submitted = 0;
    bool vertical = false;

    // A positive direction starts at the right edge of the page the reader sees.
    // On a rotated panel that edge can be any side.
    static StripSweep across(const QRect &logical, int direction, const QTransform &toPanel)
    {
        const int x = qRound(toPanel.m11());
        const int y = qRound(toPanel.m12());
        return { toPanel.mapRect(logical), direction * (x + y), 0, x == 0 };
    }

    int count() const { return kobalt::pageTurn::sweepBandCount(area.size()); }

    QRect next()
    {
        const int band = direction > 0 ? count() - 1 - submitted : submitted;
        ++submitted;
        const int from = edge(band);
        const int size = edge(band + 1) - from;
        return vertical ? QRect(area.left(), from, area.width(), size)
                        : QRect(from, area.top(), size, area.height());
    }

private:
    int edge(int band) const
    {
        const int start = vertical ? area.top() : area.left();
        const int length = vertical ? area.height() : area.width();
        const int position = start + length * band / count();
        if (band == 0 || band == count())
            return position;
        return (position + alignment / 2) / alignment * alignment;
    }
};
} // namespace pocketbook
