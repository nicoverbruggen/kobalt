#include "activity_page.h"
#include "activity_style.h"
#include "stats_cell.h"
#include "support/strings.h"
#include "ui/controls/rows/list_header.h"
#include "ui/style/theme.h"
#include <QPainter>

namespace kobalt {
// Show minutes under an hour. For longer durations, include minutes in the unit.
void ActivityPage::setDuration(StatsCell *cell, qint64 milliseconds, const QString &detail)
{
    const qint64 minutes = qMax<qint64>(0, (milliseconds + 30000) / activity_ui::minute);
    if (minutes < 60)
        cell->set(QString::number(minutes), strings::get("stats.minutes"), detail);
    else if (minutes % 60 == 0 || minutes >= 100 * 60)
        cell->set(QString::number(minutes / 60), strings::get("activity.hours_unit"), detail);
    else
        cell->set(QString::number(minutes / 60),
                  strings::get("activity.hours_minutes_unit").arg(minutes % 60), detail);
}

// A shaded band with a caption on each side, as in Settings.
ui::ListHeader *ActivityPage::band(const QString &name)
{
    auto *header = new ui::ListHeader(this);
    header->setObjectName(name);
    header->setShaded(true);
    header->setTopDivider(true);
    header->setFixedHeight(ui::metrics::list::headerHeight);
    return header;
}

void ActivityPage::setBand(ui::ListHeader *header, const QString &left, const QString &right)
{
    header->setCaptions(left.toUpper(), right.toUpper());
}

// Places cells in rows of `columns` from `origin`, each `height` tall.
int ActivityPage::placeCells(const QVector<StatsCell *> &cells, int top, int width, int columns,
                             int origin, int height)
{
    const int border = ui::metrics::control::border;
    for (int index = 0; index < cells.size(); ++index) {
        const int row = index / columns, column = index % columns;
        const int left = width * column / columns + (column ? border : 0);
        cells[index]->setGeometry(origin + left, top + row * height + (row ? border : 0),
                                  width * (column + 1) / columns - left,
                                  height - (row ? border : 0));
    }
    return top + (int(cells.size()) + columns - 1) / columns * height;
}

void ActivityPage::paintVerticalRule(QPainter &painter, int x, int top, int bottom) const
{
    painter.fillRect(x, top, ui::metrics::control::border, bottom - top,
                     palette().color(QPalette::Mid));
}

// The rules between cells: one under each row and one between columns.
void ActivityPage::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const int border = ui::metrics::control::border;
    for (int index = 0; index < cells.size(); ++index) {
        const auto area = cells[index]->geometry();
        if (!cells[index]->isVisible())
            continue;
        if (index % columns)
            painter.fillRect(area.left() - border, area.top(), border, area.height(),
                             palette().color(QPalette::Mid));
        if (index >= columns)
            painter.fillRect(area.left(), area.top() - border, area.width(), border,
                             ui::dividerColor(this));
    }
}
} // namespace kobalt
