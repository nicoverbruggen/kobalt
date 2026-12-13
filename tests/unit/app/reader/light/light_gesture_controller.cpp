#include "app/reader/light/light_gesture_controller.h"
#include "platform/api/light_controls.h"
#include "check.h"

namespace {
class TestLight final : public kobalt::LightControls
{
public:
    bool available = true, automatic = true, swiping = false;
    int warm = 30, level = 50, writes = 0, saves = 0;

    bool initialize() override { return available; }

    bool hasWarmth() const override { return available; }

    int warmth() const override { return warm; }

    int warmthMinimum() const override { return 0; }

    int warmthMaximum() const override { return 100; }

    int warmthStep() const override { return 10; }

    bool automaticWarmth() const override { return automatic; }

    int setWarmth(int value) override
    {
        if (!available)
            return -1;
        automatic = false;
        return warm = value;
    }

    bool saveWarmth() override
    {
        ++saves;
        return true;
    }

    bool setAutomaticWarmth(bool on) override
    {
        automatic = on;
        return true;
    }

    bool beginGesture() override { return swiping = available; }

    int setGestureLevel(int value) override
    {
        if (!available)
            return -1;
        ++writes;
        return level = value;
    }

    void finishGesture(bool save) override
    {
        swiping = false;
        if (save)
            ++saves;
    }

    int brightness() const override { return level; }

    bool gesturing() const override { return swiping; }
};
} // namespace

void checkLightGestures()
{
    QObject receiver;
    TestLight light;
    QJsonObject preferences;
    kobalt::reader::LightGestureController gestures(receiver, light, preferences,
                                                    [] { return false; });
    require(gestures.begin(false), "Cannot start brightness gesture");
    gestures.move(.1);
    gestures.move(.2);
    require(light.writes == 0, "Motion bypassed the posted command");
    gestures.finish(true);
    gestures.dispatch();
    require(!gestures.active() && light.level == 80 && light.writes == 1 && light.saves == 1,
            "Release must apply the last movement exactly once");
    require(gestures.begin(true), "Cannot start warmth gesture");
    gestures.move(.2);
    gestures.dispatch();
    require(!light.automatic, "Manual warmth left automatic mode enabled");
    gestures.detach();
    require(light.warm == 30 && light.automatic && light.saves == 1,
            "Detach lost automatic warmth or saved a cancelled gesture");
    require(gestures.begin(false), "Cannot resume after cancellation");
    gestures.move(.3);
    gestures.finish(false);
    gestures.dispatch();
    require(light.writes == 1 && !light.swiping, "Cancelled movement reached the device");
    require(gestures.begin(false), "Cannot test brightness device loss");
    gestures.move(-.2);
    light.available = false;
    gestures.dispatch();
    gestures.finish(false);
    require(!gestures.active() && !light.swiping && light.level == 80 && light.saves == 1,
            "Device loss left a pending movement or saved a failed write");
    require(!gestures.begin(true) && !gestures.begin(false),
            "Unavailable device accepted a gesture");
    light.available = true;
    preferences["brightness_swipe_highest"] = 85;
    require(gestures.begin(false), "Cannot test a brightness stop");
    gestures.move(.1);
    gestures.finish(true);
    require(light.level == 85, "The swipe passed its stop");
    preferences["brightness_swipe_highest"] = 90;
    require(gestures.begin(false), "Cannot test an updated brightness stop");
    gestures.move(.1);
    gestures.finish(true);
    require(light.level == 90, "A remembered stop bypassed a changed limit");
}
