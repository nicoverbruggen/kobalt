#pragma once
#include <QEvent>

namespace kobalt::ui {
inline bool isHoverEvent(const QEvent *event)
{
    return event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverLeave
            || event->type() == QEvent::HoverMove;
}
} // namespace kobalt::ui
