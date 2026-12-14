#pragma once
#include "../tap_trace.h"
#include <inkview.h>

namespace pocketbook {
// Qt rotates both the pixels and touch coordinates. InkView can add its own
// half turn when the task returns to the foreground. SetOrientation clears
// the framebuffer, so the caller must repaint it when this returns true.
inline bool restorePanelOrientation()
{
    const int angle = GetOrientation();
    if (angle == 0)
        return false;
    SetOrientation(0);
    pbtrace::mark("panel-orientation-reset", angle);
    return true;
}
} // namespace pocketbook
