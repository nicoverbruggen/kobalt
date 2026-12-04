#include "frontlight.h"
#include <dlfcn.h>
#include <inkview.h>

namespace kobalt::pocketbook {
namespace {
class Frontlight final : public LightControls
{
public:
    bool initialize() override { return GetFrontlightState() >= 0 || GetFrontlightEnabled() == 0; }

    bool hasAutomaticBrightness() const override
    {
        return brightnessSupported && brightnessAuto && setBrightnessAuto
                && brightnessSupported() > 0;
    }

    bool hasSystemBrightness() const override { return hasAutomaticBrightness(); }

    bool automaticBrightness() const override
    {
        return hasAutomaticBrightness() && brightnessAuto() > 0;
    }

    bool setAutomaticBrightness(bool enabled) override
    {
        if (!hasAutomaticBrightness())
            return false;
        if (enabled && !GetFrontlightEnabled())
            SetFrontlightEnabled(1);
        setBrightnessAuto(enabled);
        return automaticBrightness() == enabled;
    }

    bool hasWarmth() const override { return GetFrontlightColor() >= 0; }

    int warmth() const override { return GetFrontlightColor(); }

    int warmthMinimum() const override { return 0; }

    int warmthMaximum() const override { return 100; }

    int warmthStep() const override { return 1; }

    bool hasFineWarmthAdjustment() const override { return hasWarmth(); }

    bool hasAutomaticWarmth() const override { return hasWarmth() && warmthAuto && setWarmthAuto; }

    bool automaticWarmth() const override { return hasAutomaticWarmth() && warmthAuto() > 0; }

    bool setAutomaticWarmth(bool enabled) override
    {
        if (!hasAutomaticWarmth())
            return false;
        setWarmthAuto(enabled);
        return automaticWarmth() == enabled;
    }

    int setWarmth(int value) override
    {
        if (!hasWarmth())
            return -1;
        if (automaticWarmth() && !setAutomaticWarmth(false))
            return -1;
        SetFrontlightColor(qBound(0, value, 100));
        return warmth();
    }

    bool saveWarmth() override { return hasWarmth(); }

    int brightness() const override { return GetFrontlightEnabled() ? GetFrontlightState() : 0; }

    bool beginGesture() override
    {
        if (!initialize() || gesturing())
            return false;
        originallyEnabled = GetFrontlightEnabled() > 0;
        original = qMax(0, GetFrontlightState());
        level = originallyEnabled ? original : 0;
        adjusted = false;
        disabledSchedule = false;
        return true;
    }

    bool gesturing() const override { return original >= 0; }

    int setGestureLevel(int value) override
    {
        if (!gesturing())
            return -1;
        if (automaticBrightness()) {
            if (!setAutomaticBrightness(false))
                return -1;
            disabledSchedule = true;
        }
        level = qBound(0, value, 100);
        SetFrontlightStateEx(level, 1);
        adjusted = true;
        return level;
    }

    void finishGesture(bool save) override
    {
        if (!gesturing())
            return;
        if (adjusted) {
            const int chosen = save ? level : original;
            SetFrontlightStateEx(chosen, save ? 0 : 1);
            if (!save && disabledSchedule)
                setAutomaticBrightness(true);
            SetFrontlightEnabled(save ? chosen > 0 : originallyEnabled);
        }
        original = -1;
    }

private:
    using Query = int (*)();
    using Set = void (*)(int);
    const Query brightnessSupported =
            reinterpret_cast<Query>(dlsym(RTLD_DEFAULT, "hw_is_frontlight_auto_supported"));
    const Query brightnessAuto =
            reinterpret_cast<Query>(dlsym(RTLD_DEFAULT, "hw_is_frontlight_auto"));
    const Set setBrightnessAuto =
            reinterpret_cast<Set>(dlsym(RTLD_DEFAULT, "hw_set_frontlight_auto_enabled"));
    const Query warmthAuto =
            reinterpret_cast<Query>(dlsym(RTLD_DEFAULT, "hw_is_frontlight_color_auto"));
    const Set setWarmthAuto =
            reinterpret_cast<Set>(dlsym(RTLD_DEFAULT, "hw_set_frontlight_color_auto_enabled"));
    int original = -1, level = 0;
    bool originallyEnabled = false, adjusted = false, disabledSchedule = false;
};
} // namespace

std::unique_ptr<LightControls> frontlight()
{
    return std::make_unique<Frontlight>();
}
} // namespace kobalt::pocketbook
