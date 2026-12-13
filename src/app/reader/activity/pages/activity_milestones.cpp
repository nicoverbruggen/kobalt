#include "activity_milestones.h"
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

ActivityMilestones::ActivityMilestones(QWidget *parent) : ActivityPage(parent)
{
    // Not "…MilestonesPage": the pager names its counter that.
    setObjectName("activityMilestonesScreen");
    const char *const names[] = { "Books", "Hours", "Streak", "Days" };
    for (int kind = 0; kind < 4; ++kind) {
        bands.append(band(QString("activity%1MilestonesBand").arg(names[kind])));
        ladders.append(new Badges(this, QString("activity%1Milestones").arg(names[kind])));
        auto *phrase = new ui::InterfaceLabel(this);
        phrase->setObjectName(QString("activity%1MilestonesPhrase").arg(names[kind]));
        phrase->setWordWrap(true);
        phrase->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        ui::setTreeLook(phrase, ui::looks::font(chapters::unitText).transparent().captionInk());
        phrases.append(phrase);
    }
    pager = new ui::PagerBar(this, "activityMilestones");
    pager->onTurn(this, [this](int direction) {
        page = pager->turnTarget(direction);
        arrange();
    });
}

void ActivityMilestones::resetPage()
{
    page = 0;
}

void ActivityMilestones::setMilestones(const QVector<activity::Milestone> &all,
                                       const activity::Streak &current,
                                       const activity::Streak &longest)
{
    currentStreak = current;
    longestStreak = longest;
    const char *const titles[] = { "activity.milestones_books", "activity.milestones_hours",
                                   "activity.milestones_streak", "activity.milestones_days" };
    for (int kind = 0; kind < 4; ++kind) {
        QVector<activity::Milestone> ladder;
        int reached = 0;
        for (const auto &milestone : all)
            if (int(milestone.kind) == kind) {
                ladder.append(milestone);
                reached += milestone.reached();
            }
        setBand(bands[kind], strings::get(titles[kind]),
                strings::get("activity.reached_of").arg(reached).arg(ladder.size()));
        ladders[kind]->setAccessibleName(strings::get(titles[kind]));
        ladders[kind]->setMilestones(ladder, qMax(1, int(ladder.size())), false);
        counts[kind] = ladder.size();
        columnWidths[kind] = Badges::columnWidth(ladder);
        phrases[kind]->setText(phrase(ladder));
    }
    arrange();
}

void ActivityMilestones::resizeEvent(QResizeEvent *)
{
    arrange();
}

QString ActivityMilestones::phrase(const QVector<activity::Milestone> &ladder) const
{
    if (ladder.isEmpty())
        return {};
    const int value = ladder.first().value;
    int next = -1;
    for (const auto &milestone : ladder)
        if (!milestone.reached()) {
            next = milestone.target;
            break;
        }
    using Kind = activity::Milestone::Kind;
    const auto kind = ladder.first().kind;
    const char *const keys[][3] = {
        { "activity.phrase_books_none", "activity.phrase_books_one", "activity.phrase_books" },
        { "activity.phrase_hours_none", "activity.phrase_hours_one", "activity.phrase_hours" },
        { "activity.phrase_streak_none", "activity.phrase_streak_one", "activity.phrase_streak" },
        { "activity.phrase_days_none", "activity.phrase_days_one", "activity.phrase_days" },
    };
    const auto *row = keys[kind == Kind::Books            ? 0
                                   : kind == Kind::Hours  ? 1
                                   : kind == Kind::Streak ? 2
                                                          : 3];
    auto standing = value <= 0 ? strings::get(row[0])
            : value == 1       ? strings::get(row[1])
                               : strings::get(row[2]).arg(value);
    // Streaks keep to the streak itself: the longest one while it is still
    // going, otherwise when it ended and what the current one is.
    if (kind == Kind::Streak && value > 0) {
        if (currentStreak.days && currentStreak.first == longestStreak.first)
            return value == 1 ? strings::get("activity.phrase_streak_ongoing_one")
                              : strings::get("activity.phrase_streak_ongoing").arg(value);
        const auto ended = (value == 1 ? strings::get("activity.phrase_streak_ended_one")
                                       : strings::get("activity.phrase_streak_ended").arg(value))
                                   .arg(day(longestStreak.last));
        return ended + ' '
                + (currentStreak.days == 0 ? strings::get("activity.phrase_current_none")
                           : currentStreak.days == 1
                           ? strings::get("activity.phrase_current_one")
                           : strings::get("activity.phrase_current").arg(currentStreak.days));
    }
    return next < 0
            ? standing + ' ' + strings::get("activity.phrase_all")
            : standing + ' ' + strings::get("activity.phrase_next").arg(next - value).arg(next);
}

int ActivityMilestones::kindHeight(int kind, int width) const
{
    const int columns = qMax(1, qMin(qMax(1, counts[kind]), width / columnWidths[kind]));
    const int rows = (qMax(1, counts[kind]) + columns - 1) / columns;
    return ui::metrics::list::headerHeight + sizes::milestoneTop + rows * sizes::milestoneRow
            + (rows - 1) * sizes::milestoneRowGap + sizes::milestoneGap
            + phrases[kind]->heightForWidth(width - 2 * chrome::inset) + sizes::milestoneBottom;
}

void ActivityMilestones::arrange()
{
    const int header = ui::metrics::list::headerHeight;
    const bool wide = wideLayout();
    const int columns = wide ? 2 : 1;
    const int border = ui::metrics::control::border;
    const int columnWidth = width() / columns;
    // All four kinds when they fit, otherwise fewer to a page with the
    // pager, as on a phone.
    const auto fits = [&](int perPage) {
        for (int first = 0; first < 4; first += perPage) {
            int total = 0;
            for (int row = first; row < qMin(4, first + perPage); row += columns) {
                int tallest = 0;
                for (int kind = row; kind < qMin(4, qMin(first + perPage, row + columns)); ++kind)
                    tallest = qMax(tallest, kindHeight(kind, columnWidth));
                total += tallest;
            }
            if (total > height() - (perPage < 4 ? int(chrome::actionHeight) : 0))
                return false;
        }
        return true;
    };
    int perPage = 4;
    while (perPage > columns && !fits(perPage))
        perPage /= 2;
    const int pages = 4 / perPage;
    page = qBound(0, page, pages - 1);
    const int pagerHeight = pages > 1 ? int(chrome::actionHeight) : 0;
    const int rows = qMax(1, perPage / columns);
    // Each row of kinds takes the height its tallest kind needs, from the
    // top; spare height stays at the bottom.
    QVector<int> rowTops(rows + 1, 0);
    for (int row = 0; row < rows; ++row) {
        int tallest = 0;
        for (int column = 0; column < columns; ++column) {
            const int kind = page * perPage + row * columns + column;
            if (kind < 4)
                tallest = qMax(tallest, kindHeight(kind, columnWidth));
        }
        rowTops[row + 1] = rowTops[row] + tallest;
    }
    const int room = height() - pagerHeight;
    if (rowTops[rows] > room)
        for (int row = 1; row <= rows; ++row)
            rowTops[row] = room * row / rows;
    for (int kind = 0; kind < 4; ++kind) {
        const bool shown = kind / perPage == page;
        if (!shown) {
            bands[kind]->hide();
            ladders[kind]->hide();
            phrases[kind]->hide();
            continue;
        }
        const int slot = kind % perPage;
        const int column = slot % columns, row = slot / columns;
        const int left = width() * column / columns + (column ? border : 0);
        const int right = width() * (column + 1) / columns;
        const int top = rowTops[row];
        const int bottom = rowTops[row + 1];
        bands[kind]->setGeometry(left, top, right - left, header);
        const int textWidth = right - left - 2 * chrome::inset;
        const int phraseHeight = phrases[kind]->heightForWidth(textWidth);
        // Room above the shapes, between their captions and the line, and
        // before the next band.
        const int bottomGap = sizes::milestoneBottom;
        ladders[kind]->setGeometry(left, top + header + sizes::milestoneTop, right - left,
                                   bottom - top - header - sizes::milestoneTop - phraseHeight
                                           - sizes::milestoneGap - bottomGap);
        phrases[kind]->setGeometry(left + chrome::inset, bottom - phraseHeight - bottomGap,
                                   textWidth, phraseHeight);
        bands[kind]->show();
        ladders[kind]->show();
        phrases[kind]->show();
    }
    pager->setGeometry(0, height() - chrome::actionHeight, width(), chrome::actionHeight);
    pager->setPage(page, pages);
    update();
}

void ActivityMilestones::paintEvent(QPaintEvent *event)
{
    ActivityPage::paintEvent(event);
    if (!wideLayout())
        return;
    QPainter painter(this);
    paintVerticalRule(painter, width() / 2, 0,
                      height() - (pager->isVisible() ? int(chrome::actionHeight) : 0));
}
} // namespace kobalt
