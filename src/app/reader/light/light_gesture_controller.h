#pragma once
#include "reading/swipe_limits.h"
#include <QEvent>
#include <QPointer>
#include <QTimer>
#include <functional>

namespace kobalt {
class LightControls;

namespace ui {
class LightSwipeNotice;
}
} // namespace kobalt

namespace kobalt::reader {
class LightGestureController final
{
public:
    LightGestureController(QObject &receiver, LightControls &device, const QJsonObject &preferences,
                           std::function<bool()> canShow);
    ~LightGestureController();
    void attach(ui::LightSwipeNotice &notice);
    void detach();
    bool begin(bool warmth);
    void move(double moved);
    void dispatch();
    void finish(bool save);
    void hideNotice();

    bool active() const { return lightGestureActive; }

    static QEvent::Type commandEventType();

private:
    int warmthPercent(int level) const;
    QObject &receiver;
    LightControls &light;
    const QJsonObject &preferences;
    QPointer<ui::LightSwipeNotice> notice;
    QTimer brightnessHide;
    QTimer lightFeedback;
    double lightMovement = 0;
    int lightFeedbackLevel = -1;
    bool lightCommandPending = false, lightGestureActive = false;
    int brightnessInitial = 0, warmthInitial = 0;
    // The saved limits of the light that the current edge swipe changes.
    kobalt::swipeLimits::Range gestureLimits;

    // Where the last swipe that a limit stopped ended, per light, and that
    // limit. A light with coarse levels rounds the limit to a level on either
    // side of it. A swipe that starts on that level counts as starting at the
    // limit, so it can still go past it.
    struct LimitStop
    {
        int level = -1, limit = -1;
    };

    LimitStop brightnessStop, warmthStop, gestureStop;
    // The level the limit rule takes as the start of the current swipe.
    int gestureStart = 0;
    bool gestureWarmth = false, warmthAutomatic = false;
};
} // namespace kobalt::reader
