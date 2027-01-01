#include "bookmark_tray.h"
#include "storage/bookmark_store.h"
#include "ui/controls/buttons/cell_button.h"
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
#include <QMap>
#include <QPushButton>

namespace kobalt::reader {
namespace metrics = ui::metrics;

BookmarkTray::BookmarkTray(QWidget *parent) : ui::Panel(parent)
{
    setObjectName("pinnedBookmarks");
    ui::setLook(this, ui::Look().transparent());
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    hide();
    for (int i = 0; i < BookmarkStore::maxPins; ++i) {
        auto *button = new ui::CellButton(ui::ControlIcon::Star, this,
                                          qRound(1.2 * int(metrics::chrome::cellIcon)));
        button->setCircular(true);
        button->setObjectName(QString("pinnedBookmark%1").arg(i));
        pins.append(button);
    }
}

void BookmarkTray::clearBook()
{
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    for (auto *button : pins) {
        button->hide();
        button->setDown(false);
        button->setEnabled(true);
        button->setGlyph(ui::ControlIcon::Star);
        button->setGlyphMask({});
        button->setAccessibleName({});
        button->setToolTip({});
        button->setProperty("bookmark_position", {});
        button->setProperty("bookmark_note_reference", {});
    }
}

void BookmarkTray::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (testAttribute(Qt::WA_OpaquePaintEvent)) {
        painter.fillRect(rect(), ui::themeColors(this).paper);
        ui::paintEdges(painter, rect(), ui::Edges(Qt::LeftEdge),
                       palette().color(QPalette::WindowText), metrics::control::border);
    }
    painter.setRenderHint(QPainter::Antialiasing);
    const int padding = ui::px(12);
    QMap<int, QVector<QRect>> columns;
    for (auto *button : findChildren<QPushButton *>(QString(), Qt::FindDirectChildrenOnly))
        if (!button->isHidden())
            columns[button->x()].append(button->geometry());
    for (const auto &buttons : columns) {
        QRect content;
        for (const auto &button : buttons)
            content |= button;
        const qreal inset = int(metrics::control::border) / 2.0;
        const auto bounds = QRectF(content.adjusted(-padding, -2 * padding, padding, 2 * padding))
                                    .adjusted(inset, inset, -inset, -inset);
        painter.setPen(QPen(palette().color(QPalette::WindowText), metrics::control::border));
        painter.setBrush(ui::themeColors(this).paper);
        painter.drawRoundedRect(bounds, bounds.width() / 2, bounds.width() / 2);
        painter.setPen(QPen(ui::dividerColor(this), metrics::control::border));
        const qreal dividerInset = bounds.width() / 4;
        for (int row = 1; row < buttons.size(); ++row) {
            const qreal y = (buttons[row - 1].bottom() + 1 + buttons[row].top()) / 2.0;
            painter.drawLine(QPointF(bounds.left() + dividerInset, y),
                             QPointF(bounds.right() - dividerInset, y));
        }
    }
}
} // namespace kobalt::reader
