#include "activity_book_page.h"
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

class ActivityBookPage::BookHeading final : public QWidget
{
public:
    // Its lines with room above and below; it grows with the text size.
    static int preferredHeight()
    {
        const int caption = ui::interfaceLineHeight(ui::captionFont());
        const int block = ui::interfaceLineHeight(ui::interfaceFont(ui::metrics::text::heading))
                + ui::px(8) + caption + ui::px(20) + caption;
        return qMax(int(ui::px(190)), block + 2 * ui::px(24));
    }

    explicit BookHeading(QWidget *parent) : QWidget(parent)
    {
        setObjectName("activityBookHeading");
    }

    void setBook(const QString &name, const QString &by, int value, bool done)
    {
        title = name;
        author = authorCaption(by);
        percent = value;
        finished = done;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto ink = ui::labelInk(this);
        const QFont name(ui::interfaceFont(ui::metrics::text::heading)), caption(ui::captionFont());
        const int inner = width() - 2 * chrome::inset;
        const int nameHeight = ui::interfaceLineHeight(name);
        const int captionHeight = ui::interfaceLineHeight(caption);
        int y = (height() - nameHeight - ui::px(8) - captionHeight - ui::px(20) - captionHeight)
                / 2;
        drawText(painter, QRect(chrome::inset, y, inner, nameHeight),
                 ui::elideInterfaceText(title, name, inner), Qt::AlignLeft | Qt::AlignTop, name,
                 ink);
        y += nameHeight + ui::px(8);
        drawCaption(painter, QRect(chrome::inset, y, inner, captionHeight),
                    ui::elideInterfaceText(author, caption, inner), Qt::AlignLeft | Qt::AlignTop,
                    ui::noteColor(this));
        y += captionHeight + ui::px(20);
        if (finished) {
            drawCaption(painter, QRect(chrome::inset, y, inner, captionHeight),
                        strings::get("activity.finished_mark"), Qt::AlignLeft | Qt::AlignTop, ink);
            return;
        }
        if (percent < 0)
            return;
        const int bar = qMin(inner - ui::px(120), ui::px(520));
        const QRect track(chrome::inset, y + (captionHeight - sizes::progressHeight) / 2, bar,
                          sizes::progressHeight);
        painter.fillRect(track.adjusted(0, 0, -(track.width() * (100 - percent) / 100), 0), ink);
        ui::paintEdges(painter, track,
                       ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge, ink);
        drawCaption(painter, QRect(chrome::inset + bar + ui::px(16), y, ui::px(120), captionHeight),
                    strings::percentage(percent), Qt::AlignLeft | Qt::AlignTop, ink);
    }

private:
    QString title, author;
    int percent = -1;
    bool finished = false;
};

class ActivityBookPage::SessionRow final : public QWidget
{
public:
    explicit SessionRow(QWidget *parent) : QWidget(parent) { }

    static int preferredHeight()
    {
        return rowHeight(sizes::sessionHeight,
                         ui::interfaceLineHeight(ui::interfaceFont(chrome::labelText)) + ui::px(4)
                                 + ui::interfaceLineHeight(ui::captionFont()));
    }

    void setSession(const QString &when, const QString &range, qint64 milliseconds)
    {
        start = when;
        detail = range;
        length = duration(milliseconds);
        setAccessibleName(start);
        setAccessibleDescription(detail.isEmpty() ? length
                                                  : length + QStringLiteral(" · ") + detail);
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto ink = ui::labelInk(this);
        painter.fillRect(0, height() - ui::metrics::control::border, width(),
                         ui::metrics::control::border, ui::dividerColor(this));
        const QFont name(ui::interfaceFont(chrome::labelText)), caption(ui::captionFont());
        const int nameHeight = ui::interfaceLineHeight(name);
        const int captionHeight = detail.isEmpty() ? 0 : ui::interfaceLineHeight(caption);
        const int top =
                (height() - nameHeight - (captionHeight ? ui::px(4) + captionHeight : 0)) / 2;
        const int lengthWidth = ui::interfaceTextWidth(length, name) + 2;
        drawText(painter, QRect(width() - chrome::inset - lengthWidth, 0, lengthWidth, height()),
                 length, Qt::AlignRight | Qt::AlignVCenter, name, ink);
        drawText(painter,
                 QRect(chrome::inset, top, width() - 3 * chrome::inset - lengthWidth, nameHeight),
                 start, Qt::AlignLeft | Qt::AlignTop, name, ink);
        if (captionHeight)
            drawCaption(painter,
                        QRect(chrome::inset, top + nameHeight + ui::px(4), width(), captionHeight),
                        detail, Qt::AlignLeft | Qt::AlignTop, ui::noteColor(this));
    }

private:
    QString start, detail, length;
};

ActivityBookPage::ActivityBookPage(QWidget *parent) : ActivityPage(parent)
{
    setObjectName("activityBookPage");
    heading = new BookHeading(this);
    timeCell = new StatsCell(this, "activityBookTime", strings::get("activity.time_read"));
    sessionsCell = new StatsCell(this, "activityBookSessions", strings::get("activity.sessions"));
    lastCell = new StatsCell(this, "activityBookLast", strings::get("activity.to_finish"));
    cells = { timeCell, sessionsCell, lastCell };
    chartBand = band("activityChartBand");
    chart = new BookChart(this);
    sessionsBand = band("activitySessionsBand");
    pager = new ui::PagerBar(this, "activitySessions");
    pager->onTurn(this, [this](int direction) { showSessions(pager->turnTarget(direction)); });
}

void ActivityBookPage::forget()
{
    book.clear();
}

void ActivityBookPage::reset()
{
    book.clear();
    total = {};
    sessions.clear();
    days.clear();
    extras = {};
    chart->setDays({}, {});
    page = 0;
}

void ActivityBookPage::setBook(const QString &key, const ActivityRecords &records, const QDate &now,
                               const ActivityOpenBook &open)
{
    // A reload of the same book keeps the page of sessions in view.
    const bool same = key == book;
    book = key;
    today = now;
    total = activity::bookTotal(records, key, now);
    sessions = activity::bookSessions(records, key, now);
    days = activity::bookDays(records, key, now);
    extras = open.book == key ? open : ActivityOpenBook{};
    const int percent = extras.percent >= 0 ? extras.percent : total.percent;
    heading->setBook(total.title, total.author, percent, total.finished);
    setDuration(timeCell, total.milliseconds,
                total.first ? strings::get("activity.started")
                                      .arg(day(activity::localDate(total.first), true))
                            : QString());
    sessionsCell->set(QString::number(total.sessions), QString(),
                      total.sessions ? strings::get("activity.average")
                                               .arg(duration(total.milliseconds / total.sessions))
                                     : QString());
    const bool showRemaining = !total.finished && extras.remainingMilliseconds > 0;
    const QDate finish = showRemaining
            ? activity::bookFinishDate(activity::bookDays(records, key, now, true), now,
                                       extras.percent, extras.remainingMilliseconds)
            : QDate();
    if (showRemaining) {
        lastCell->caption->setText(strings::get("activity.to_finish"));
        const qint64 minutes = qMax<qint64>(1, (extras.remainingMilliseconds + 30000) / minute);
        // Estimates carry "≈" in the detail, as in Stats, so a narrow cell
        // keeps the figure's unit.
        lastCell->set(minutes >= 60 ? QString::number(minutes / 60) : QString::number(minutes),
                      minutes >= 60 ? strings::get("activity.hours_unit")
                                    : strings::get("stats.minutes"),
                      finish.isValid() ? strings::get("activity.around")
                                                 .arg(day(finish, finish.year() != today.year()))
                                       : strings::get("activity.estimate"));
    } else {
        lastCell->caption->setText(strings::get("activity.last_read"));
        const auto last = total.last ? activity::localDate(total.last) : QDate();
        lastCell->set(last.isValid() ? QString::number(last.day()) : QString(),
                      last.isValid() ? english().monthName(last.month(), QLocale::ShortFormat)
                                     : QString(),
                      last.isValid() && last.year() != today.year() ? QString::number(last.year())
                              : last == today                       ? strings::get("activity.today")
                                                                    : QString());
    }
    QVector<QPair<QDate, int>> progress;
    if (!extras.ranges.isEmpty()) {
        QMap<QDate, int> ends;
        // Sessions are newest first; the last one of each day sets its end.
        for (int index = sessions.size() - 1; index >= 0; --index)
            if (extras.ranges.contains(sessions[index].started))
                ends[activity::localDate(sessions[index].started)] =
                        extras.ranges.value(sessions[index].started).second;
        for (auto it = ends.cbegin(); it != ends.cend(); ++it)
            progress.append({ it.key(), it.value() });
    }
    const auto hint = showRemaining && !finish.isValid()
            ? strings::get("activity.finish_needs_reading")
            : QString();
    if (!progress.isEmpty()) {
        setBand(chartBand, strings::get("activity.progress"));
        chart->setProgress(progress, today, finish, hint);
    } else {
        setBand(chartBand, strings::get("activity.time_per_day"));
        chart->setDays(days, today, hint);
    }
    setBand(sessionsBand, strings::get("activity.sessions"), QString::number(sessions.size()));
    arrange();
    showSessions(same ? page : 0);
}

void ActivityBookPage::resizeEvent(QResizeEvent *)
{
    arrange();
    showSessions(page);
}

int ActivityBookPage::perPage() const
{
    return qMax(1, (height() - chrome::actionHeight - rowsTop) / SessionRow::preferredHeight());
}

void ActivityBookPage::arrange()
{
    const int header = ui::metrics::list::headerHeight;
    const int border = ui::metrics::control::border;
    const int headingHeight = BookHeading::preferredHeight();
    // Landscape: the book, its figures and sessions on the left, the chart
    // on the right.
    const bool landscape = wideLayout();
    listWidth = landscape ? width() / 2 : width();
    heading->setGeometry(0, 0, listWidth, headingHeight);
    int cellsBottom = placeCells(cells, landscape ? headingHeight : headingHeight + border,
                                 listWidth, columns);
    if (landscape) {
        const int right = listWidth + border, rightWidth = width() - right;
        // A short landscape screen, such as a phone's, moves the figures
        // above the chart, so the sessions keep room for two rows.
        const bool figuresRight = height() - chrome::actionHeight - cellsBottom - header
                < 2 * SessionRow::preferredHeight();
        int chartTop = 0;
        if (figuresRight) {
            chartTop = placeCells(cells, 0, rightWidth, columns, right);
            cellsBottom = headingHeight;
        }
        chartBand->setGeometry(right, chartTop, rightWidth, header);
        chart->setGeometry(right, chartTop + header, rightWidth, height() - chartTop - header);
        sessionsBand->setGeometry(0, cellsBottom, listWidth, header);
        rowsTop = cellsBottom + header;
    } else {
        const int rest = height() - cellsBottom - 2 * header - chrome::actionHeight;
        const int chartHeight = qBound(qMax(int(ui::px(150)), BookChart::minimumHeight()),
                                       rest - 3 * SessionRow::preferredHeight(), ui::px(340));
        chartBand->setGeometry(0, cellsBottom, width(), header);
        chart->setGeometry(0, cellsBottom + header, width(), chartHeight);
        sessionsBand->setGeometry(0, cellsBottom + header + chartHeight, width(), header);
        rowsTop = cellsBottom + 2 * header + chartHeight;
    }
    pager->setGeometry(0, height() - chrome::actionHeight, listWidth, chrome::actionHeight);
    update();
}

void ActivityBookPage::paintEvent(QPaintEvent *event)
{
    ActivityPage::paintEvent(event);
    QPainter painter(this);
    if (wideLayout()) {
        paintVerticalRule(painter, listWidth, 0, height());
    } else {
        const int border = ui::metrics::control::border;
        painter.fillRect(0, timeCell->y() - border, width(), border, ui::dividerColor(this));
    }
}

void ActivityBookPage::showSessions(int target)
{
    const int count = perPage();
    const int pages = qMax(1, (int(sessions.size()) + count - 1) / count);
    page = qBound(0, target, pages - 1);
    int used = 0;
    for (int index = page * count; index < qMin(int(sessions.size()), (page + 1) * count);
         ++index) {
        if (used == rows.size())
            rows.append(new SessionRow(this));
        const auto &session = sessions[index];
        const auto date = activity::localDate(session.started);
        const auto when = date == today
                ? strings::get("activity.today_at").arg(clock(session.started))
                : date == today.addDays(-1)
                ? strings::get("activity.yesterday_at").arg(clock(session.started))
                : english().toString(date, QStringLiteral("ddd d MMM")) + QStringLiteral(", ")
                        + clock(session.started);
        QString range;
        if (extras.ranges.contains(session.started)) {
            const auto value = extras.ranges.value(session.started);
            // A session that stayed on one page shows that place once.
            range = value.first == value.second ? strings::percentage(value.second)
                                                : strings::get("activity.range")
                                                          .arg(strings::percentage(value.first),
                                                               strings::percentage(value.second));
        }
        auto *row = rows[used++];
        row->setSession(when, range, session.milliseconds);
        row->setGeometry(0, rowsTop + (used - 1) * SessionRow::preferredHeight(), listWidth,
                         SessionRow::preferredHeight());
        row->show();
    }
    for (int index = used; index < rows.size(); ++index)
        rows[index]->hide();
    pager->setPage(page, pages);
    prepareRows(this);
}
} // namespace kobalt
