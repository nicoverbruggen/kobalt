#include "activity_overview.h"
#include "ui/controls/panel.h"
#include "app/reader/activity/activity_view.h"
#include "app/reader/activity/activity_calendar.h"
#include "app/reader/activity/charts/week_bars.h"
#include "app/reader/activity/charts/hour_bars.h"
#include "app/reader/activity/charts/badges.h"
#include "app/reader/activity/charts/book_chart.h"
#include "app/reader/activity/activity_page.h"
#include "app/reader/activity/activity_style.h"
#include "app/reader/activity/stats_cell.h"
#include "platform/api/display_refresh.h"
#include "support/percentage_text.h"
#include "support/strings.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include <QUrl>
#include <QDateTime>
#include <QLocale>
#include <QMap>
#include <QPainter>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QSet>
#include <algorithm>
#include "activity_page_layout.h"

namespace kobalt {
namespace chrome = ui::metrics::chrome;
namespace chapters = ui::metrics::chapters;
namespace sizes = ui::metrics::activity;

using activity_ui::Badges;
using activity_ui::BookChart;
using activity_ui::day;
using activity_ui::drawCaption;
using activity_ui::drawText;
using activity_ui::duration;
using activity_ui::english;
using activity_ui::hour;
using activity_ui::HourBars;
using activity_ui::levelColor;
using activity_ui::minute;
using activity_ui::plural;
using activity_ui::WeekBars;

using activity_ui::authorCaption;
using activity_ui::clock;
using activity_ui::drawFigure;
using activity_ui::prepareRows;
using activity_ui::rowHeight;

ActivityOverview::ActivityOverview(QWidget *parent) : ActivityPage(parent)
{
    setObjectName("activityOverview");
    todayCell = new StatsCell(this, "activityToday", strings::get("activity.today"));
    streakCell = new StatsCell(this, "activityStreak", strings::get("activity.streak"));
    weekBand = band("activityWeekBand");
    week = new WeekBars(this);
    totalBand = band("activityTotalBand");
    const char *const names[] = { "Reading", "Finished", "Sessions", "Days", "Words", "Books" };
    const char *const titles[] = { "activity.reading",     "activity.finished",
                                   "activity.sessions",    "activity.days_read",
                                   "activity.saved_words", "activity.books" };
    for (int index = 0; index < 6; ++index)
        totals.append(new StatsCell(this, QString("activity") + names[index],
                                    strings::get(titles[index])));
}

void ActivityOverview::setSummary(const activity::Summary &summary, const ActivityRecords &)
{
    setDuration(todayCell, summary.todayMilliseconds,
                summary.todaySessions ? plural("activity.session_count", "activity.sessions_count",
                                               summary.todaySessions)
                                + QStringLiteral(" · ")
                                + plural("activity.book_count", "activity.books_count",
                                         summary.todayBooks)
                                      : strings::get("activity.no_reading_today"));
    streakCell->set(QString::number(summary.current.days),
                    summary.current.days == 1 ? strings::get("activity.day")
                                              : strings::get("activity.days"),
                    summary.longest.days > summary.current.days
                            ? plural("activity.best_streak_one", "activity.best_streak",
                                     summary.longest.days)
                            : summary.current.days ? strings::get("activity.best_yet")
                                                   : QString());
    setBand(weekBand, strings::get("activity.this_week"), duration(summary.weekMilliseconds));
    week->setWeek(summary.week, summary.today.dayOfWeek() - 1);
    setBand(totalBand, strings::get("activity.all_time"),
            summary.since.isValid() ? strings::get("activity.since").arg(day(summary.since, true))
                                    : QString());
    const qint64 hours = summary.totalMilliseconds / hour;
    if (hours >= 10)
        totals[0]->set(QString::number(hours), strings::get("activity.hours"),
                       summary.daysSince ? strings::get("activity.per_day")
                                                   .arg(duration(summary.totalMilliseconds
                                                                 / summary.daysSince))
                                         : QString());
    else
        setDuration(totals[0], summary.totalMilliseconds,
                    summary.daysSince
                            ? strings::get("activity.per_day")
                                      .arg(duration(summary.totalMilliseconds / summary.daysSince))
                            : QString());
    totals[1]->set(QString::number(summary.finished),
                   summary.finished == 1 ? strings::get("activity.book")
                                         : strings::get("activity.books_unit"),
                   strings::get("activity.in_progress").arg(summary.inProgress));
    totals[2]->set(QString::number(summary.sessions), QString(),
                   summary.sessions
                           ? strings::get("activity.average").arg(duration(summary.averageSession))
                           : QString());
    totals[3]->set(QString::number(summary.daysRead), QString(),
                   summary.daysSince
                           ? plural("activity.of_days_one", "activity.of_days", summary.daysSince)
                           : QString());
    totals[4]->set(QString::number(summary.words), QString(),
                   strings::get("activity.this_week_count").arg(summary.wordsThisWeek));
    totals[5]->set(QString::number(summary.books), QString(),
                   strings::get("activity.this_month_count").arg(summary.booksThisMonth));
    arrange();
}

void ActivityOverview::resizeEvent(QResizeEvent *)
{
    arrange();
}

int ActivityOverview::wideColumns() const
{
    for (const auto *cell : totals)
        if (ui::interfaceTextWidth(cell->caption->text().toUpper(), cell->caption->font())
                    + 2 * chrome::inset
            > width() / 6)
            return 3;
    return 6;
}

void ActivityOverview::arrange()
{
    const int header = ui::metrics::list::headerHeight;
    const int border = ui::metrics::control::border;
    cells = totals;
    // Landscape: today and the streak in a column beside the week, and
    // all six totals in one row, or in two when their captions do not fit.
    if (wideLayout()) {
        columns = wideColumns();
        const int upper = height() - header - 6 / columns * chapters::cellHeight;
        if (columns == 3) {
            // Too little height to stack today and the streak: they take a
            // quarter each beside the week, and keep their detail lines.
            const int quarter = width() / 4;
            todayCell->setGeometry(0, 0, quarter, upper);
            streakCell->setGeometry(quarter + border, 0, quarter - border, upper);
            weekBand->setGeometry(2 * quarter + border, 0, width() - 2 * quarter - border, header);
            week->setGeometry(2 * quarter + border, header, width() - 2 * quarter - border,
                              upper - header);
            totalBand->setGeometry(0, upper, width(), header);
            placeCells(totals, upper + header, width(), columns);
            update();
            return;
        }
        const int left = width() / 3;
        todayCell->setGeometry(0, 0, left, upper / 2);
        streakCell->setGeometry(0, upper / 2 + border, left, upper - upper / 2 - border);
        weekBand->setGeometry(left + border, 0, width() - left - border, header);
        week->setGeometry(left + border, header, width() - left - border, upper - header);
        totalBand->setGeometry(0, upper, width(), header);
        placeCells(totals, upper + header, width(), columns);
        update();
        return;
    }
    columns = 3;
    const int fixed = 2 * chapters::cellHeight + 2 * header + chapters::cellHeight;
    const int chart = qMax(ui::px(160), height() - fixed);
    todayCell->setGeometry(0, 0, width() / 2, chapters::cellHeight);
    streakCell->setGeometry(width() / 2 + border, 0, width() - width() / 2 - border,
                            chapters::cellHeight);
    weekBand->setGeometry(0, chapters::cellHeight, width(), header);
    week->setGeometry(0, chapters::cellHeight + header, width(), chart);
    totalBand->setGeometry(0, chapters::cellHeight + header + chart, width(), header);
    placeCells(totals, chapters::cellHeight + 2 * header + chart, width(), columns);
    update();
}

void ActivityOverview::paintEvent(QPaintEvent *event)
{
    ActivityPage::paintEvent(event);
    QPainter painter(this);
    if (wideLayout()) {
        const int upper = height() - ui::metrics::list::headerHeight
                - 6 / wideColumns() * chapters::cellHeight;
        if (wideColumns() == 3) {
            paintVerticalRule(painter, width() / 4, 0, upper);
            paintVerticalRule(painter, width() / 4 * 2, 0, upper);
            return;
        }
        paintVerticalRule(painter, width() / 3, 0, upper);
        painter.fillRect(0, upper / 2, width() / 3, ui::metrics::control::border,
                         ui::dividerColor(this));
    } else {
        paintVerticalRule(painter, width() / 2, 0, chapters::cellHeight);
    }
}
} // namespace kobalt
