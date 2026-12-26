#pragma once
#include <QInputEvent>
#include <QTimer>

namespace kobalt::ui {

class HoldTimer : public QTimer
{
public:
    void start(const QInputEvent *event)
    {
        pressedAt = quint32(event->timestamp());
        sourceTimeOnly = false;
        QTimer::start();
    }

    // Cancels the timeout, because a blocked GUI can run it before a queued
    // release. finish() still reports a long hold from source time.
    void stopTimeout()
    {
        sourceTimeOnly = sourceTimeOnly || isActive();
        QTimer::stop();
    }

    void stop()
    {
        sourceTimeOnly = false;
        QTimer::stop();
    }

    // Both ends must use the source clock. Zero means the event has no
    // timestamp. Unsigned subtraction permits a wrap, but not a backwards jump.
    int sourceDuration(const QInputEvent *event) const
    {
        const quint32 releasedAt = quint32(event->timestamp());
        const quint32 elapsed = releasedAt - pressedAt;
        return pressedAt && releasedAt && elapsed < 0x80000000u ? int(elapsed) : -1;
    }

    bool beforeThreshold(const QInputEvent *event) const
    {
        const int elapsed = sourceDuration(event);
        return elapsed >= 0 && elapsed < interval();
    }

    bool finish(const QInputEvent *event)
    {
        // Source timestamps keep a queued release from turning a real hold into
        // a tap when painting blocks the GUI. Subtraction permits clock wrap.
        const bool due = (isActive() || sourceTimeOnly) && sourceDuration(event) >= interval();
        stop();
        return due;
    }

private:
    quint32 pressedAt = 0;
    bool sourceTimeOnly = false;
};

} // namespace kobalt::ui
