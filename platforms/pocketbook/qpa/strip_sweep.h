#pragma once
#include "reading/page_turn_animation.h"
#include <QRect>

namespace pocketbook {
struct StripSweep
{
    QRect area;
    int direction = 0;
    int submitted = 0;

    int count() const { return kobalt::pageTurn::sweepBandCount(area.size()); }

    QRect next()
    {
        const int column = direction > 0 ? count() - 1 - submitted : submitted;
        ++submitted;
        const int left = area.width() * column / count();
        const int end = area.width() * (column + 1) / count();
        return { area.left() + left, area.top(), end - left, area.height() };
    }
};
} // namespace pocketbook
