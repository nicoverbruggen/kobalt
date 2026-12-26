#include "preset_hold_timer.h"
#include "app/reader/settings/text_preset_style.h"
#include <QAbstractButton>
#include <QEvent>
#include <QWidget>
#include <utility>

namespace kobalt::reader {
using presetStyle::holdMilliseconds;

HoldTimer::HoldTimer(QWidget *owner, std::function<void()> held) : QObject(owner)
{
    timer.setSingleShot(true);
    timer.setInterval(holdMilliseconds);
    connect(&timer, &QTimer::timeout, this, [this, held = std::move(held)] {
        fired = true;
        held();
    });
    owner->installEventFilter(this);
}

bool HoldTimer::eventFilter(QObject *, QEvent *event)
{
    switch (event->type()) {
    case QEvent::MouseButtonPress:
        fired = false;
        timer.start();
        break;
    case QEvent::MouseButtonRelease:
        timer.stop();
        // A long press already acted; the release must not also click.
        if (fired) {
            fired = false;
            if (auto *button = qobject_cast<QAbstractButton *>(parent()))
                button->setDown(false);
            return true;
        }
        break;
    case QEvent::TouchCancel:
    case QEvent::UngrabMouse:
    case QEvent::Hide:
        timer.stop();
        break;
    default:
        break;
    }
    return false;
}
} // namespace kobalt::reader
