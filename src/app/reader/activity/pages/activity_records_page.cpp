#include "activity_records_page.h"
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

class ActivityRecordsPage::RecordRow final : public QWidget
{
public:
    explicit RecordRow(QWidget *parent) : QWidget(parent) { }

    void setRecord(const QString &name, const QString &detail, qint64 milliseconds,
                   const QString &count = {}, const QString &unit = {})
    {
        title = name;
        caption = detail;
        time = milliseconds;
        number = count;
        units = unit;
        setAccessibleName(title);
        QStringList description;
        if (!number.isEmpty())
            description << number + QLatin1Char(' ') + units;
        else if (time > 0)
            description << duration(time);
        if (!caption.isEmpty())
            description << caption;
        setAccessibleDescription(description.join(QStringLiteral(" · ")));
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto ink = ui::labelInk(this);
        painter.fillRect(0, height() - ui::metrics::control::border, width(),
                         ui::metrics::control::border, ui::dividerColor(this));
        const QFont name(ui::interfaceFont(chrome::labelText)), small(ui::captionFont());
        const int nameHeight = ui::interfaceLineHeight(name);
        const int captionHeight = ui::interfaceLineHeight(small);
        const int top = (height() - nameHeight - ui::px(4) - captionHeight) / 2;
        const int right = width() - chrome::inset;
        const int pixels = sizes::figureText * 7 / 10;
        const QFont figure(ui::brandFont(pixels)), unit(ui::interfaceFont(chapters::unitText));
        const int baseline = top + ui::interfaceLineAscent(name) + ui::px(10);
        int figureWidth = 0;
        if (!number.isEmpty()) {
            const int unitWidth = ui::interfaceTextWidth(units, unit);
            const int numberWidth = ui::interfaceTextWidth(number, figure);
            figureWidth = numberWidth + chapters::unitGap + unitWidth;
            drawText(painter,
                     QRect(right - figureWidth, baseline - ui::interfaceLineAscent(figure),
                           numberWidth + 2, ui::interfaceLineHeight(figure)),
                     number, Qt::AlignLeft | Qt::AlignTop, figure, ink);
            drawText(painter,
                     QRect(right - unitWidth, baseline - ui::interfaceLineAscent(unit),
                           unitWidth + 2, ui::interfaceLineHeight(unit)),
                     units, Qt::AlignLeft | Qt::AlignTop, unit, ink);
        } else if (time > 0) {
            figureWidth = drawFigure(&painter, right, baseline, time, pixels, ink);
        }
        const int textWidth = right - figureWidth - 2 * chrome::inset;
        drawText(painter, QRect(chrome::inset, top, textWidth, nameHeight), title,
                 Qt::AlignLeft | Qt::AlignTop, name, ink);
        drawCaption(painter,
                    QRect(chrome::inset, top + nameHeight + ui::px(4), textWidth, captionHeight),
                    ui::elideInterfaceText(caption.toUpper(), small, textWidth),
                    Qt::AlignLeft | Qt::AlignTop, ui::noteColor(this));
    }

private:
    QString title, caption, number, units;
    qint64 time = 0;
};

namespace {
// For Records: per kind, the last milestone reached and the next one, or the
// first two while none is reached.
QVector<activity::Milestone> milestonePicks(const QVector<activity::Milestone> &all)
{
    QVector<activity::Milestone> picks;
    for (const auto kind :
         { activity::Milestone::Kind::Books, activity::Milestone::Kind::Hours,
           activity::Milestone::Kind::Streak, activity::Milestone::Kind::DaysRead }) {
        QVector<activity::Milestone> ladder;
        for (const auto &milestone : all)
            if (milestone.kind == kind)
                ladder.append(milestone);
        int next = 0;
        while (next < ladder.size() && ladder[next].reached())
            ++next;
        const int first = qBound(0, next - 1, qMax(0, int(ladder.size()) - 2));
        for (int index = first; index < qMin(int(ladder.size()), first + 2); ++index)
            picks.append(ladder[index]);
    }
    return picks;
}
} // namespace

ActivityRecordsPage::ActivityRecordsPage(QWidget *parent) : ActivityPage(parent)
{
    setObjectName("activityRecords");
    hoursBand = band("activityHoursBand");
    hours = new HourBars(this);
    recordsBand = band("activityRecordsBand");
    for (int index = 0; index < 3; ++index)
        records.append(new RecordRow(this));
    milestonesBand = band("activityMilestonesBand");
    badges = new Badges(this);
    all = new LinkRow(this, "activityAllMilestones", strings::get("activity.all_milestones"));
    connect(all, &QPushButton::clicked, this, [this] {
        if (allRequested)
            allRequested();
    });
}

void ActivityRecordsPage::setSummary(const activity::Summary &summary, const ActivityRecords &)
{
    int peak = -1;
    qint64 best = 0;
    for (int index = 0; index < 24; ++index) {
        const qint64 pair = summary.hours[index] + summary.hours[(index + 1) % 24];
        if (pair > best) {
            best = pair;
            peak = index;
        }
    }
    hours->setHours(summary.hours, peak);
    hoursDetail = peak >= 0 ? strings::get("activity.mostly")
                                      .arg(QString("%1:00").arg(peak, 2, 10, QChar('0')))
                                      .arg(QString("%1:00").arg((peak + 2) % 24, 2, 10, QChar('0')))
                            : QString();
    fitHoursBand();
    setBand(recordsBand, strings::get("activity.records"));
    records[0]->setRecord(strings::get("activity.longest_session"),
                          // A hidden book's title stays out of the record.
                          !summary.longestSession ? QString()
                                  : summary.longestSessionTitle.isEmpty()
                                  ? day(summary.longestSessionDate)
                                  : summary.longestSessionTitle + QStringLiteral(" · ")
                                          + day(summary.longestSessionDate),
                          summary.longestSession);
    records[1]->setRecord(
            strings::get("activity.most_in_day"),
            summary.bestDay ? english().toString(summary.bestDayDate, QStringLiteral("ddd d MMM"))
                            + QStringLiteral(" · ")
                            + plural("activity.book_count", "activity.books_count",
                                     summary.bestDayBooks)
                            : QString(),
            summary.bestDay);
    records[2]->setRecord(strings::get("activity.longest_streak"),
                          summary.longest.days ? day(summary.longest.first) + QStringLiteral(" – ")
                                          + day(summary.longest.last)
                                               : QString(),
                          0, QString::number(summary.longest.days),
                          summary.longest.days == 1 ? strings::get("activity.day")
                                                    : strings::get("activity.days"));
    int reached = 0;
    for (const auto &milestone : summary.milestones)
        reached += milestone.reached();
    setBand(milestonesBand, strings::get("activity.milestones"));
    all->setCaption(
            strings::get("activity.reached_of").arg(reached).arg(summary.milestones.size()));
    picks = milestonePicks(summary.milestones);
    arrange();
}

void ActivityRecordsPage::resizeEvent(QResizeEvent *)
{
    arrange();
}

void ActivityRecordsPage::fitHoursBand()
{
    const auto title = strings::get("activity.when_you_read");
    const int room = hoursBand->width() - 2 * ui::metrics::list::inset - ui::metrics::list::gap;
    const bool fits = ui::interfaceTextWidth(title.toUpper(), hoursBand->leftLabel()->font())
                    + ui::interfaceTextWidth(hoursDetail.toUpper(), hoursBand->rightLabel()->font())
            <= room;
    setBand(hoursBand, title, fits ? hoursDetail : QString());
}

int ActivityRecordsPage::recordHeight() const
{
    return rowHeight(sizes::sessionHeight,
                     ui::interfaceLineHeight(ui::interfaceFont(chrome::labelText)) + ui::px(4)
                             + ui::interfaceLineHeight(ui::captionFont()));
}

void ActivityRecordsPage::arrange()
{
    const int header = ui::metrics::list::headerHeight;
    const int row = recordHeight();
    const int border = ui::metrics::control::border;
    // Landscape: the hours beside the records, and the milestones in one row.
    const int link = chapters::activityHeight;
    if (wideLayout()) {
        // A short landscape screen, such as a phone's, keeps the three
        // records whole: the milestones give way to their link.
        const bool badgesShown = height() - header - ui::px(220) - link >= header + 3 * row;
        const int badgeHeight = badgesShown ? int(ui::px(220)) : 0;
        const int upper = height() - (badgesShown ? header + badgeHeight : 0) - link;
        const int half = width() / 2;
        hoursBand->setGeometry(0, 0, half, header);
        fitHoursBand();
        hours->setGeometry(0, header, half, upper - header);
        recordsBand->setGeometry(half + border, 0, width() - half - border, header);
        for (int index = 0; index < records.size(); ++index)
            records[index]->setGeometry(half + border, header + index * row,
                                        width() - half - border, row);
        milestonesBand->setGeometry(0, upper, width(), header);
        badges->setGeometry(0, upper + header, width(), badgeHeight);
        milestonesBand->setVisible(badgesShown);
        badges->setVisible(badgesShown);
        badges->setMilestones(picks, qMax(1, int(picks.size())), true);
        all->setGeometry(0, height() - link, width(), link);
        update();
        return;
    }
    const int badgeHeight = ui::px(400);
    badges->setMilestones(picks, qMax(1, (int(picks.size()) + 1) / 2), true);
    const int chart = qMax(ui::px(150), height() - 3 * header - 3 * row - badgeHeight - link);
    int y = 0;
    hoursBand->setGeometry(0, y, width(), header);
    fitHoursBand();
    y += header;
    hours->setGeometry(0, y, width(), chart);
    y += chart;
    recordsBand->setGeometry(0, y, width(), header);
    y += header;
    for (auto *record : records) {
        record->setGeometry(0, y, width(), row);
        y += row;
    }
    milestonesBand->setGeometry(0, y, width(), header);
    y += header;
    badges->setGeometry(0, y, width(), qMax(ui::px(120), height() - y - link));
    milestonesBand->show();
    badges->show();
    all->setGeometry(0, height() - link, width(), link);
    update();
}

void ActivityRecordsPage::paintEvent(QPaintEvent *event)
{
    ActivityPage::paintEvent(event);
    if (!wideLayout())
        return;
    QPainter painter(this);
    // The rule ends where the milestones band starts, or above the link
    // when the milestones gave way.
    paintVerticalRule(painter, width() / 2, 0,
                      milestonesBand->isVisibleTo(this) ? milestonesBand->y() : all->y());
}
} // namespace kobalt
