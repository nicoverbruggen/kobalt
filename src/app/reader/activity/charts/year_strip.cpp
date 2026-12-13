#include "year_strip.h"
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

YearStrip::YearStrip(QWidget *parent, bool colorDisplay)
    : QWidget(parent), colorDisplay(colorDisplay)
{
    setObjectName("activityYear");
}

int YearStrip::preferredHeight(int availableWidth) const
{
    return 7 * widthStep(availableWidth) + labelHeight() + 2 * sizes::yearPadding;
}

int YearStrip::setYear(const QMap<QDate, qint64> &values, const QDate &now, const QDate &since)
{
    if (first == since && today == now && days == values)
        return readingDays;
    days = values;
    today = now;
    first = since;
    readingDays = 0;
    setAccessibleName(now.isValid() ? QString::number(now.year()) : QString());
    QStringList entries;
    const auto startOfHistory = qMax(since, QDate(now.year(), 1, 1));
    auto it = values.lowerBound(startOfHistory);
    for (QDate start = startOfHistory; since.isValid() && start.isValid() && start <= now;) {
        const QDate last = qMin(now, QDate(start.year(), start.month(), start.daysInMonth()));
        int read = 0;
        for (; it != values.cend() && it.key() <= last; ++it)
            read += level(it.value()) > 0;
        readingDays += read;
        entries << chartValue(english().monthName(start.month()),
                              plural("activity.day_read", "activity.days_read_count", read));
        start = last.addDays(1);
    }
    if (!entries.isEmpty())
        entries.prepend(chartDates(startOfHistory, now));
    setAccessibleDescription(entries.join(QStringLiteral(". ")));
    update();
    return readingDays;
}

void YearStrip::paintEvent(QPaintEvent *)
{
    if (!today.isValid())
        return;
    QPainter painter(this);
    const auto colors = calendarColors(this, colorDisplay, true);
    const QDate start = activity::weekStart(QDate(today.year(), 1, 1));
    const int weeks = weekCount();
    const int labels = labelHeight();
    const int heightStep = (height() - labels - 2 * sizes::yearPadding) / 7;
    const int step = qMax(3, qMin(widthStep(width()), heightStep));
    const int square = qMax(2, step - sizes::yearGap);
    const int left = (width() - (weeks * step - (step - square))) / 2;
    const int top = qMax(0, (height() - labels - 7 * step) / 2);
    QRect todayCell;
    for (int week = 0; week < weeks; ++week)
        for (int weekday = 0; weekday < 7; ++weekday) {
            const auto date = start.addDays(week * 7 + weekday);
            const QRect area(left + week * step, top + weekday * step, square, square);
            const bool known = first.isValid() && date >= first && date <= today;
            const int shade = known ? level(days.value(date)) : 0;
            painter.fillRect(area, colors.shades[shade]);
            if (!shade)
                ui::paintEdges(painter, area,
                               ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge
                                       | Qt::RightEdge,
                               known ? colors.theme.disabledInk
                                     : levelColor(colors.theme.paper, colors.theme.ink, 1, false),
                               1);
            if (date == today)
                todayCell = area;
        }
    QPen outline(colors.theme.ink, ui::px(3));
    outline.setJoinStyle(Qt::MiterJoin);
    painter.setPen(outline);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(todayCell.adjusted(-ui::px(3), -ui::px(3), ui::px(3), ui::px(3)));
    for (int month = 1; month <= 12; ++month) {
        const int week = int(start.daysTo(QDate(today.year(), month, 1))) / 7;
        drawCaption(
                painter, QRect(left + week * step, top + 7 * step + ui::px(4), step * 4, labels),
                english().monthName(month, QLocale::ShortFormat).left(1),
                Qt::AlignLeft | Qt::AlignTop, colors.theme.secondaryInk, chrome::captionLabelText);
    }
}

int YearStrip::weekCount() const
{
    const int year = today.year();
    return today.isValid()
            ? int(activity::weekStart(QDate(year, 1, 1)).daysTo(QDate(year, 12, 31))) / 7 + 1
            : 53;
}

int YearStrip::widthStep(int availableWidth) const
{
    return qMax(3, (availableWidth - 2 * sizes::yearInset) / weekCount());
}

int YearStrip::labelHeight() const
{
    return ui::interfaceLineHeight(ui::captionFont(chrome::captionLabelText)) + ui::px(6);
}
} // namespace kobalt::activity_ui
