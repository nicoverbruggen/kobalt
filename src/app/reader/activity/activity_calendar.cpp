#include "ui/controls/rows/list_header.h"
#include "activity_calendar.h"
#include "app/reader/activity/charts/month_grid.h"
#include "app/reader/activity/charts/shade_legend.h"
#include "app/reader/activity/charts/year_strip.h"
#include "activity_style.h"
#include "stats_cell.h"
#include "support/strings.h"
#include "ui/controls/paging.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include <QLocale>
#include <QPainter>

namespace kobalt {
namespace chrome = ui::metrics::chrome;
using activity_ui::day;
using activity_ui::english;
using activity_ui::MonthGrid;
using activity_ui::plural;
using activity_ui::ShadeLegend;
using activity_ui::YearStrip;

ActivityCalendar::ActivityCalendar(QWidget *parent, bool colorDisplay) : ActivityPage(parent)
{
    setObjectName("activityCalendar");
    months = new ui::PagerBar(this, "activityMonths");
    months->setTopDivider(false);
    months->counter->setCentering(ui::InterfaceLabel::Centering::Line);
    ui::setTreeLook(months->counter, ui::looks::font(ui::metrics::text::small, true).transparent());
    months->onTurn(this, [this](int direction) { step(direction); });
    streak = new StatsCell(this, "activityCurrentStreak", strings::get("activity.streak"), true);
    longest = new StatsCell(this, "activityLongest", strings::get("activity.longest"), true);
    month = new StatsCell(this, "activityMonthTotal", strings::get("activity.this_month"), true);
    grid = new MonthGrid(this, colorDisplay);
    legend = new ShadeLegend(this, colorDisplay);
    yearBand = band("activityYearBand");
    year = new YearStrip(this, colorDisplay);
    cells = { streak, longest, month };
}

void ActivityCalendar::reset()
{
    summary = {};
    shown = {};
    grid->setMonth({}, {}, {}, {});
    year->setYear({}, {}, {});
}

void ActivityCalendar::setSummary(const activity::Summary &value, const ActivityRecords &)
{
    summary = value;
    // A reload, such as after hiding a book, keeps the month in view while
    // it is still between the first month with reading and this one.
    const QDate thisMonth(summary.today.year(), summary.today.month(), 1);
    if (!shown.isValid() || shown > thisMonth || shown < firstMonth())
        shown = thisMonth;
    streak->set(QString::number(summary.current.days),
                summary.current.days == 1 ? strings::get("activity.day")
                                          : strings::get("activity.days"),
                summary.current.days
                        ? strings::get("activity.since").arg(day(summary.current.first))
                        : QString());
    longest->set(QString::number(summary.longest.days),
                 summary.longest.days == 1 ? strings::get("activity.day")
                                           : strings::get("activity.days"),
                 summary.longest.days ? day(summary.longest.first) + QStringLiteral(" – ")
                                 + day(summary.longest.last)
                                      : QString());
    const int read = year->setYear(summary.days, summary.today, summary.since);
    setBand(yearBand, QString::number(summary.today.year()),
            plural("activity.day_read", "activity.days_read_count", read));
    showMonth();
    arrange();
}

QDate ActivityCalendar::firstMonth() const
{
    const auto since = summary.since.isValid() ? summary.since : summary.today;
    return QDate(since.year(), since.month(), 1);
}

int ActivityCalendar::monthIndex(const QDate &date) const
{
    return (date.year() - firstMonth().year()) * 12 + date.month() - firstMonth().month();
}

void ActivityCalendar::step(int direction)
{
    const auto next = shown.addMonths(direction);
    if (next < firstMonth() || next > QDate(summary.today.year(), summary.today.month(), 1))
        return;
    shown = next;
    showMonth();
}

void ActivityCalendar::showMonth()
{
    qint64 total = 0;
    int read = 0, days = 0;
    for (auto date = shown; date.month() == shown.month() && date <= summary.today;
         date = date.addDays(1)) {
        ++days;
        total += summary.days.value(date);
        read += summary.days.value(date) >= activity::readingDayMinimum;
    }
    const bool thisMonth =
            shown.year() == summary.today.year() && shown.month() == summary.today.month();
    month->caption->setText(thisMonth ? strings::get("activity.this_month")
                                      : english().monthName(shown.month()));
    setDuration(month, total,
                strings::get(days == 1 ? "activity.days_of_one" : "activity.days_of")
                        .arg(read)
                        .arg(days));
    grid->setMonth(shown, summary.days, summary.today, summary.since);
    months->setPage(monthIndex(shown), monthIndex(summary.today) + 1,
                    english().toString(shown, QStringLiteral("MMMM yyyy")), false, {}, true);
}

void ActivityCalendar::arrange()
{
    const int pager = chrome::actionHeight;
    const int legendHeight = ui::px(52);
    // Landscape: the month on the left and the figures stacked on the right.
    if (wideLayout()) {
        const int left = width() * 2 / 3;
        columns = 1;
        months->setGeometry(0, 0, left, pager);
        placeCells(cells, 0, width() - left - ui::metrics::control::border, 1,
                   left + ui::metrics::control::border, height() / 3);
        yearBand->hide();
        year->hide();
        grid->setGeometry(0, pager + ui::metrics::control::border, left,
                          height() - pager - ui::metrics::control::border - legendHeight);
        legend->setGeometry(0, height() - legendHeight, left, legendHeight);
        update();
        return;
    }
    columns = 3;
    // The pager keeps its own height; the rule under it sits below.
    months->setGeometry(0, 0, width(), pager);
    const int cellsBottom = placeCells(cells, pager + ui::metrics::control::border, width(),
                                       columns, 0, StatsCell::compactHeight());
    const int header = ui::metrics::list::headerHeight;
    const int preferredYearHeight = year->preferredHeight(width());
    const int yearRoom = height() - cellsBottom - legendHeight - header - grid->minimumHeight();
    const int yearHeight = qMin(preferredYearHeight, yearRoom);
    const bool showYear = yearHeight >= qMin(preferredYearHeight, ui::px(150));
    yearBand->setVisible(showYear);
    year->setVisible(showYear);
    const int gridHeight =
            height() - cellsBottom - legendHeight - (showYear ? header + yearHeight : 0);
    grid->setGeometry(0, cellsBottom, width(), gridHeight);
    legend->setGeometry(0, cellsBottom + gridHeight, width(), legendHeight);
    yearBand->setGeometry(0, cellsBottom + gridHeight + legendHeight, width(), header);
    if (showYear)
        year->setGeometry(0, cellsBottom + gridHeight + legendHeight + header, width(), yearHeight);
    update();
}

void ActivityCalendar::paintEvent(QPaintEvent *event)
{
    ActivityPage::paintEvent(event);
    QPainter painter(this);
    const bool wide = wideLayout();
    painter.fillRect(0, chrome::actionHeight, wide ? width() * 2 / 3 : width(),
                     ui::metrics::control::border, ui::dividerColor(this));
    if (wide)
        paintVerticalRule(painter, width() * 2 / 3, 0, height());
}
} // namespace kobalt
