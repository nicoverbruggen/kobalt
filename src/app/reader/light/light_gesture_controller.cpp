#include "light_gesture_controller.h"
#include "light_swipe_notice.h"
#include "platform/api/light_controls.h"
#include "ui/input/brightness_gesture.h"
#include "ui/style/metrics.h"
#include <QCoreApplication>
#include <utility>

namespace kobalt::reader {
namespace metrics = ui::metrics;

LightGestureController::LightGestureController(QObject &receiver, LightControls &device,
                                               const QJsonObject &preferences,
                                               std::function<bool()> canShow)
    : receiver(receiver),
      light(device),
      preferences(preferences),
      brightnessHide(&receiver),
      lightFeedback(&receiver)
{
    brightnessHide.setObjectName("brightnessHideTimer");
    brightnessHide.setSingleShot(true);
    brightnessHide.setTimerType(Qt::PreciseTimer);
    brightnessHide.setInterval(metrics::lightSwipe::finalPercentageMilliseconds);
    lightFeedback.setObjectName("lightFeedbackTimer");
    lightFeedback.setSingleShot(true);
    lightFeedback.setInterval(metrics::lightSwipe::feedbackMilliseconds);
    QObject::connect(&lightFeedback, &QTimer::timeout, &lightFeedback,
                     [this, canShow = std::move(canShow)] {
                         if (lightFeedbackLevel < 0 || !notice || !canShow())
                             return;
                         notice->setLevel(gestureWarmth, lightFeedbackLevel);
                         notice->show();
                         notice->raise();
                         if (!lightGestureActive)
                             brightnessHide.start();
                     });
}

LightGestureController::~LightGestureController()
{
    detach();
}

void LightGestureController::attach(ui::LightSwipeNotice &target)
{
    notice = &target;
    QObject::connect(&brightnessHide, &QTimer::timeout, &target, &QWidget::hide);
}

void LightGestureController::detach()
{
    if (active())
        finish(false);
    lightFeedback.stop();
    brightnessHide.stop();
    lightFeedbackLevel = -1;
    if (notice)
        QObject::disconnect(&brightnessHide, nullptr, notice.data(), nullptr);
    notice.clear();
}

void LightGestureController::hideNotice()
{
    brightnessHide.stop();
    if (notice)
        notice->hide();
}

bool LightGestureController::begin(bool warmth)
{
    if (active())
        return false;
    if (warmth) {
        if (!light.initialize() || !light.hasWarmth())
            return false;
        warmthInitial = light.warmth();
        warmthAutomatic = light.automaticWarmth();
    } else {
        if (!light.beginGesture())
            return false;
        brightnessInitial = light.brightness();
    }
    const auto limits = swipeLimits::read(preferences);
    gestureLimits = warmth ? limits.warmth : limits.brightness;
    gestureStart = warmth ? warmthPercent(warmthInitial) : brightnessInitial;
    const auto &stop = warmth ? warmthStop : brightnessStop;
    // A limit changed since then no longer counts.
    if (stop.level >= 0 && stop.level == gestureStart
        && (stop.limit == gestureLimits.lowest || stop.limit == gestureLimits.highest))
        gestureStart = stop.limit;
    gestureStop = {};
    gestureWarmth = warmth;
    lightGestureActive = true;
    lightFeedback.stop();
    lightFeedbackLevel = -1;
    brightnessHide.stop();
    return true;
}

void LightGestureController::move(double moved)
{
    if (!active())
        return;
    lightMovement = moved;
    lightFeedback.stop();
    // Keep only the latest position. Deliver it before queued paints, on
    // the GUI thread required by the native light controller. Feedback
    // waits for a pause instead of requesting an e-ink flush per move.
    if (!lightCommandPending) {
        lightCommandPending = true;
        QCoreApplication::postEvent(&receiver, new QEvent(commandEventType()),
                                    Qt::HighEventPriority);
    }
}

void LightGestureController::finish(bool save)
{
    if (!active())
        return;
    // Release can arrive before the queued command. Save the final level;
    // cancellation drops it before restoring the original host state.
    if (save) {
        dispatch();
        (gestureWarmth ? warmthStop : brightnessStop) = gestureStop;
    }
    lightCommandPending = false;
    QCoreApplication::removePostedEvents(&receiver, commandEventType());
    lightGestureActive = false;
    if (!save) {
        lightFeedback.stop();
        lightFeedbackLevel = -1;
    }
    if (!gestureWarmth)
        light.finishGesture(save);
    else if (save)
        light.saveWarmth();
    else {
        // A cancelled drag restores the warmth and the automatic setting.
        light.setWarmth(warmthInitial);
        if (warmthAutomatic)
            light.setAutomaticWarmth(true);
    }
    if (save && notice && notice->isVisible())
        brightnessHide.start();
    else
        hideNotice();
}

int LightGestureController::warmthPercent(int level) const
{
    const int minimum = light.warmthMinimum(), range = light.warmthMaximum() - minimum;
    return range > 0 ? qRound(100.0 * (level - minimum) / range) : 0;
}

QEvent::Type LightGestureController::commandEventType()
{
    static const auto type = static_cast<QEvent::Type>(QEvent::registerEventType());
    return type;
}

void LightGestureController::dispatch()
{
    if (!lightCommandPending)
        return;
    lightCommandPending = false;
    const double moved = lightMovement;
    int feedback = -1;
    if (gestureWarmth) {
        // Like Nickel's slider, a manual change turns automatic warmth off.
        const int minimum = light.warmthMinimum(), range = light.warmthMaximum() - minimum;
        if (range <= 0)
            return;
        const double percent = 100.0 * (warmthInitial - minimum) / range
                + kobalt::ui::BrightnessGesture::change(moved);
        const int percentStep = light.hasFineWarmthAdjustment() ? 1 : 10;
        // The limit applies after the steps, so a swipe stops on it even
        // when the light only has steps of 10%.
        const int free = qRound(percent / percentStep) * percentStep;
        const int limited = swipeLimits::limit(gestureStart, free, gestureLimits);
        const int snapped = qBound(0, limited, 100);
        const int step = qMax(1, light.warmthStep());
        const int level = qBound(minimum, minimum + qRound(snapped * range / (100.0 * step)) * step,
                                 minimum + range);
        const int value = light.setWarmth(snapped == 100 ? minimum + range : level);
        if (value < 0)
            return;
        feedback = warmthPercent(value);
        gestureStop = (snapped == gestureLimits.lowest || snapped == gestureLimits.highest)
                ? LimitStop{ feedback, snapped }
                : LimitStop{};
    } else {
        const int free = brightnessInitial + kobalt::ui::BrightnessGesture::change(moved);
        const int limited = swipeLimits::limit(gestureStart, free, gestureLimits);
        const int target = qBound(0, limited, 100);
        const int value = light.setGestureLevel(target);
        if (value < 0)
            return;
        feedback = value;
        gestureStop = (target == gestureLimits.lowest || target == gestureLimits.highest)
                ? LimitStop{ value, target }
                : LimitStop{};
    }
    if (preferences.value("show_light_gesture_feedback").toBool(true)) {
        lightFeedbackLevel = feedback;
        lightFeedback.start();
    }
}

} // namespace kobalt::reader
