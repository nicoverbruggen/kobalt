#include "menu_session_label.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/controls/icons.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/controls/text.h"
#include "ui/controls/labels/interface_label.h"
#include "support/strings.h"
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionButton>

namespace kobalt::reader {
namespace metrics = ui::metrics;

void MenuSessionLabel::setCountingPages(bool counting, bool useScreens)
{
    const auto name = counting
            ? strings::get(useScreens ? "reader.counting_screens" : "reader.counting_pages")
            : QString();
    if (accessibleName() != name)
        setAccessibleName(name);
    if (countingPages != counting) {
        countingPages = counting;
        update();
    }
}

void MenuSessionLabel::paintEvent(QPaintEvent *event)
{
    if (!countingPages) {
        // A radio icon or rotation can change the space between the clock
        // and battery without changing the reading time.
        if (sizeHint().width() <= width())
            InterfaceLabel::paintEvent(event);
        return;
    }
    QPainter painter(this);
    const QRect bounds = contentsRect();
    const int side = metrics::panel::bluetoothIconSize;
    // Align the hourglass ink with the clock digits beside it.
    const qreal top = bounds.top() + (bounds.height() - side) / 2. + ui::px(1);
    ui::paintOpeningIcon(painter, ui::ControlIcon::Hourglass,
                         QRectF(bounds.left(), top, side, side),
                         palette().color(QPalette::WindowText));
}
} // namespace kobalt::reader
