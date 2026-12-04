#include "platforms/pocketbook/frontlight.h"
#include <inkview.h>

namespace {
int level = 35, warmth = 24;
bool enabled = true, autoBrightness = true, autoWarmth = true;
} // namespace

int GetFrontlightState()
{
    return level;
}

int GetFrontlightEnabled()
{
    return enabled;
}

int GetFrontlightColor()
{
    return warmth;
}

void SetFrontlightEnabled(int value)
{
    enabled = value;
}

void SetFrontlightStateEx(int value, int)
{
    level = value;
}

void SetFrontlightColor(int value)
{
    warmth = value;
}

extern "C" {
Q_DECL_EXPORT int hw_is_frontlight_auto_supported()
{
    return 1;
}

Q_DECL_EXPORT int hw_is_frontlight_auto()
{
    return autoBrightness;
}

Q_DECL_EXPORT int hw_is_frontlight_color_auto()
{
    return autoWarmth;
}

Q_DECL_EXPORT void hw_set_frontlight_auto_enabled(int value)
{
    autoBrightness = value;
}

Q_DECL_EXPORT void hw_set_frontlight_color_auto_enabled(int value)
{
    autoWarmth = value;
}
}

// Moving one slider must leave the other firmware schedule alone.
int main()
{
    auto light = kobalt::pocketbook::frontlight();
    if (!light->automaticBrightness() || !light->automaticWarmth())
        qFatal("Expected both firmware schedules");
    if (!light->beginGesture() || light->setGestureLevel(73) != 73 || autoBrightness || !autoWarmth)
        qFatal("Manual brightness should disable only its schedule");
    light->finishGesture(false);
    if (level != 35 || !autoBrightness || !autoWarmth)
        qFatal("Cancelled brightness should restore the level and schedule");
    if (light->setWarmth(68) != 68 || autoWarmth || !autoBrightness)
        qFatal("Manual warmth should disable only its schedule");
    if (!light->beginGesture() || light->setGestureLevel(42) != 42)
        qFatal("Brightness gesture failed");
    light->finishGesture(true);
    if (level != 42 || autoBrightness || autoWarmth || warmth != 68)
        qFatal("Committed manual levels and schedules should persist");
    enabled = false;
    autoBrightness = true;
    if (!light->beginGesture() || light->setGestureLevel(10) != 10)
        qFatal("Could not adjust a disabled frontlight");
    light->finishGesture(false);
    if (enabled || level != 42 || !autoBrightness || autoWarmth)
        qFatal("Cancellation should preserve the disabled lamp and its stored level");
    return 0;
}
