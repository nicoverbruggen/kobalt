#include "preset_hold_timer.h"

#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/controls/icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/scale.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

#include "app/reader/settings/text_preset_style.h"

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = metrics::chrome;

using presetStyle::actionsHeight;
using presetStyle::cardHeight;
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
    case QEvent::Hide:
        timer.stop();
        break;
    default:
        break;
    }
    return false;
}
} // namespace kobalt::reader
