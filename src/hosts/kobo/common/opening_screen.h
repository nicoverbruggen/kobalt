#pragma once
#include "engine/types.h"
#include "reading/opening_timing.h"
#include "native_tile_cover.h"
#include "settings/rendering_preference.h"

namespace kobalt {
inline OpeningScreen openingScreen(renderingMode::Mode mode, bool allowCover)
{
    if (mode != renderingMode::Mode::Accurate)
        return OpeningScreen::Splash;
    return allowCover ? OpeningScreen::Cover : OpeningScreen::Progress;
}

// Recheck when the timer fires. A logo refresh can delay a page that is
// already being laid out. Keep the progress deadline even on a retained book.
inline int openingScreenDelay(OpeningScreen screen, OpeningStage stage, qint64 sinceHandoff,
                              qint64 sinceRelease, bool retained = false)
{
    if (screen != OpeningScreen::Splash)
        return openingScreenDelay(false, false, sinceHandoff, sinceRelease);
    if (retained || stage >= OpeningStage::Styles)
        return openingProgressDelay(sinceRelease);
    return int(qMax<qint64>(0, 350 - sinceRelease));
}
} // namespace kobalt
