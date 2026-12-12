#pragma once
#include "settings/page_refresh.h"

namespace kobalt {
// turnsSinceFlash counts this turn. chapterStart is a forward turn onto the
// first page of a chapter.
inline bool refreshOnTurn(ScreenRefresh mode, int turnsSinceFlash, bool chapterStart)
{
    switch (mode) {
    case ScreenRefresh::Smart:
        return chapterStart && turnsSinceFlash >= smartRefreshTurns;
    case ScreenRefresh::EveryPage:
        return turnsSinceFlash >= 1;
    case ScreenRefresh::Chapter:
        return chapterStart;
    case ScreenRefresh::Pages6:
        return turnsSinceFlash >= 6;
    case ScreenRefresh::Pages10:
        return turnsSinceFlash >= 10;
    case ScreenRefresh::Pages20:
        return turnsSinceFlash >= 20;
    case ScreenRefresh::Manual:
        return false;
    }
    return false;
}

// Only completed turns count. Any requested screen cleanup starts a new
// interval, including a cleanup requested by the UI between turns.
class RefreshCadence
{
public:
    bool pageTurn(ScreenRefresh mode, bool chapterStart)
    {
        return refreshOnTurn(mode, ++turnsSinceCleanup, chapterStart);
    }

    void requestedCleanup() { turnsSinceCleanup = 0; }

private:
    int turnsSinceCleanup = 0;
};
} // namespace kobalt
