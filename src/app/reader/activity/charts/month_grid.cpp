#include "month_grid.h"
#include "app/reader/activity/activity_style.h"
#include "support/percentage_text.h"
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/theme.h"
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QStringList>
#include <QTime>
#include <QtMath>
#include <array>
#include <cmath>

#include "chart_format.h"

namespace kobalt::activity_ui {
namespace chrome = ui::metrics::chrome;
namespace chapters = ui::metrics::chapters;
namespace sizes = ui::metrics::activity;

MonthGrid::MonthGrid(QWidget *parent, bool colorDisplay)
    : QWidget(parent), colorDisplay(colorDisplay)
{
    setObjectName("activityMonth");
}

void MonthGrid::setMonth(const QDate &first, const QMap<QDate, qint64> &values, const QDate &now,
                         const QDate &since)
{
    month = first;
    days = values;
    today = now;
    setAccessibleName(english().toString(month, QStringLiteral("MMMM yyyy")));
    setAccessibleDescription(since.isValid()
                                     ? dailyValues(days, qMax(month, since),
                                                   qMin(now, month.addMonths(1).addDays(-1)))
                                     : QString());
    update();
}

int MonthGrid::minimumHeight() const
{
    const int dateHeight = ui::interfaceLineHeight(ui::captionFont());
    const int timeHeight = ui::interfaceLineHeight(ui::interfaceFont(chapters::unitText));
    return headerHeight() + 6 * durationRowHeight(qMax(dateHeight, timeHeight));
}

void MonthGrid::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto colors = calendarColors(this, colorDisplay);
    const auto &ink = colors.theme.ink;
    const auto &paper = colors.theme.paper;
    const auto &note = colors.theme.secondaryInk;
    const int inner = width() - 2 * chrome::inset;
    const int head = headerHeight();
    painter.fillRect(0, 0, width(), ui::metrics::control::border, colors.theme.divider);
    for (int column = 0; column < 7; ++column)
        drawCaption(painter, QRect(chrome::inset + inner * column / 7, 0, inner / 7, head),
                    english().dayName(column + 1, QLocale::ShortFormat), Qt::AlignCenter, ink);
    const QDate first = activity::weekStart(month);
    const int rowHeight = (height() - head) / 6;
    const QFont numeral(ui::captionFont());
    const QFont value(ui::interfaceFont(chapters::unitText));
    const int dateHeight = ui::interfaceLineHeight(numeral);
    const int timeHeight = ui::interfaceLineHeight(value);
    const bool showDuration = rowHeight >= durationRowHeight(qMax(dateHeight, timeHeight));
    const bool fullLines = rowHeight >= durationRowHeight(dateHeight + timeHeight);
    const int dateInk = ui::interfaceInkBounds(QStringLiteral("0123456789"), numeral).height();
    const int timeInk = ui::interfaceInkBounds(QStringLiteral("0123456789 h min"), value).height();
    // Two lines of ink can fit even when two full font lines cannot.
    const bool tightLines =
            !fullLines && rowHeight >= durationRowHeight(dateInk + timeInk + ui::px(2));
    // Keep a gap above the bottom rule without crowding the day number in short cells.
    const int used = fullLines ? dateHeight + timeHeight
            : tightLines       ? dateInk + timeInk + ui::px(2)
                               : timeHeight;
    const int spare = rowHeight - sizes::dayGap - sizes::dayPadding - used;
    const int lift = qBound(0, spare, sizes::dayPadding / 2);
    const auto paintLabel = [&](const QRect &area, const QString &label, Qt::Alignment align,
                                const QFont &font, const QColor &color) {
        painter.setFont(font);
        painter.setPen(color);
        if (tightLines)
            ui::drawOpticalPrivateText(painter, area, label, align);
        else
            ui::drawInterfaceText(painter, area, label, align);
    };
    for (int index = 0; index < 42; ++index) {
        const auto date = first.addDays(index);
        const int row = index / 7, column = index % 7;
        QRect cell(chrome::inset + inner * column / 7, head + row * rowHeight,
                   inner * (column + 1) / 7 - inner * column / 7, rowHeight);
        cell.adjust(sizes::dayGap / 2, sizes::dayGap / 2, -sizes::dayGap / 2, -sizes::dayGap / 2);
        const bool future = date > today, other = date.month() != month.month();
        const qint64 time = future ? 0 : days.value(date);
        const int shade = future ? 0 : level(time);
        painter.fillRect(cell, colors.shades[shade]);
        if (shade < 3) {
            QPen edge(future ? colors.theme.divider : colors.theme.disabledInk,
                      ui::metrics::control::border, future ? Qt::DashLine : Qt::SolidLine);
            edge.setJoinStyle(Qt::MiterJoin);
            painter.setPen(edge);
            const int half = ui::metrics::control::border / 2;
            painter.drawRect(cell.adjusted(half, half, -half - 1, -half - 1));
        }
        const auto text = shade >= 3 ? paper : ink;
        const auto inside = cell.adjusted(sizes::dayPadding, sizes::dayPadding / 2,
                                          -sizes::dayPadding, -sizes::dayPadding / 2);
        const auto number = QString::number(date.day());
        QRect dateArea = inside;
        if (tightLines)
            dateArea.setHeight(dateInk);
        paintLabel(dateArea, number, Qt::AlignLeft | Qt::AlignTop, numeral,
                   (future || other) && shade < 3 && !(colors.colored && shade) ? note : text);
        if (shade && showDuration) {
            QRect timeArea = inside.adjusted(0, 0, 0, -lift);
            if (tightLines)
                timeArea.setTop(timeArea.bottom() - timeInk + 1);
            else if (!fullLines)
                timeArea.adjust(ui::interfaceTextWidth(number, numeral) + ui::px(4), 0, 0, 0);
            // A narrow cell, as on a phone, writes "45m" or "1h04".
            auto label = shortDuration(time);
            if (ui::interfaceTextWidth(label, value) > timeArea.width())
                label = compactDuration(time);
            if (ui::interfaceTextWidth(label, value) <= timeArea.width())
                paintLabel(timeArea, label, Qt::AlignRight | Qt::AlignBottom, value, text);
        }
        if (date == today) {
            QPen outline(ink, sizes::todayOutline);
            outline.setJoinStyle(Qt::MiterJoin);
            painter.setPen(outline);
            painter.setBrush(Qt::NoBrush);
            const int out = sizes::todayOutline / 2 + ui::px(2);
            painter.drawRect(cell.adjusted(-out, -out, out, out));
        }
    }
}

int MonthGrid::headerHeight() const
{
    return ui::interfaceLineHeight(ui::captionFont()) + 2 * sizes::dayPadding;
}

int MonthGrid::durationRowHeight(int textHeight)
{
    return qMax(ui::px(72), textHeight + sizes::dayGap + sizes::dayPadding);
}
} // namespace kobalt::activity_ui
