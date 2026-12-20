#pragma once
#include <QtGlobal>

namespace kobalt {
// A fast open needs no intermediate refresh. Allow a short extension once
// layout starts, but keep the slow opening deadline relative to the tap.
inline int openingScreenDelay(bool splash, bool layingOut, qint64 sinceHandoff, qint64 sincePress)
{
    if (!splash)
        return int(qMax<qint64>(0, 700 - sinceHandoff));
    const int deadline = layingOut ? 1350 : 1000;
    return int(qMax<qint64>(0, deadline - sincePress));
}

inline int openingProgressDelay(qint64 sincePress)
{
    return int(qMax<qint64>(0, 3000 - sincePress));
}
} // namespace kobalt
