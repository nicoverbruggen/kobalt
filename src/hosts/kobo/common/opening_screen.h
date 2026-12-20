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

// Return the time left before painting. Check again at the deadline because
// layout can start while the timer is running. Never extend a stalled layout
// more than once.
inline int openingScreenDelay(OpeningScreen screen, OpeningStage stage, qint64 sinceHandoff,
                              qint64 sincePress)
{
    return openingScreenDelay(screen == OpeningScreen::Splash, stage >= OpeningStage::Pages,
                              sinceHandoff, sincePress);
}
} // namespace kobalt
