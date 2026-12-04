#pragma once

#include <QCoreApplication>
#include <QEvent>
#include <QRect>
#include <QVariant>

// The QPA plugin and executable share the event type through the application.
// A diagnostic launcher enables tracing. All calls run on the GUI thread.
namespace pbtrace {
struct Event final : QEvent
{
    Event(Type type, const char *stage, int detail, QRect bounds)
        : QEvent(type), stage(stage), detail(detail), bounds(bounds)
    {
    }

    const char *stage;
    int detail;
    QRect bounds;
};

inline bool tracing()
{
    static const bool enabled = qEnvironmentVariableIsSet("KOBALT_PB_TAP_TRACE");
    return enabled;
}

inline void mark(const char *stage, int detail = 0, QRect bounds = {})
{
    if (!tracing())
        return;
    auto *app = QCoreApplication::instance();
    const int type = app ? app->property("kobalt.tapTraceType").toInt() : 0;
    if (type) {
        Event event(static_cast<QEvent::Type>(type), stage, detail, bounds);
        QCoreApplication::sendEvent(app, &event);
    }
}
} // namespace pbtrace
