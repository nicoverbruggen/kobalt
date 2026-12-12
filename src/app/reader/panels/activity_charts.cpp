#include "activity_charts.h"
#include "activity_style.h"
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

namespace kobalt::activity_ui {
namespace chrome = ui::metrics::chrome;
namespace chapters = ui::metrics::chapters;
namespace sizes = ui::metrics::activity;

namespace {
QString chartValue(const QString &label, const QString &value)
{
    return strings::get("activity.chart_value").arg(label, value);
}

QString chartDuration(qint64 milliseconds)
{
    return milliseconds > 0 && milliseconds < minute ? strings::get("activity.under_minute")
                                                     : duration(milliseconds);
}

QString chartDates(QDate first, QDate last)
{
    return first == last ? day(first)
                         : strings::get("activity.chart_dates").arg(day(first), day(last));
}

// Consecutive days with the same reading time need only one entry.
QString dailyValues(const QMap<QDate, qint64> &days, QDate first, QDate last)
{
    QStringList entries;
    while (first.isValid() && first <= last) {
        const auto time = days.value(first);
        auto end = first;
        while (end < last && days.value(end.addDays(1)) == time)
            end = end.addDays(1);
        entries << chartValue(chartDates(first, end), chartDuration(time));
        first = end.addDays(1);
    }
    return entries.join(QStringLiteral(". "));
}

// A short form for small places, such as a bar or a calendar day: "38 min" or "1 h 04".
QString shortDuration(qint64 milliseconds)
{
    const qint64 minutes = qMax<qint64>(0, (milliseconds + 30000) / minute);
    return minutes < 60 ? strings::get("stats.duration_minutes").arg(minutes)
                        : strings::get("activity.duration_short")
                                  .arg(minutes / 60)
                                  .arg(minutes % 60, 2, 10, QChar('0'));
}

// The shortest form, for a label that does not fit otherwise: "45m" or "1h04".
QString compactDuration(qint64 milliseconds)
{
    const qint64 minutes = (milliseconds + 30000) / minute;
    return minutes < 60 ? strings::get("activity.duration_compact_minutes").arg(minutes)
                        : strings::get("activity.duration_compact_hours")
                                  .arg(minutes / 60)
                                  .arg(minutes % 60, 2, 10, QChar('0'));
}

// Five steps that e-ink shows apart: nothing, under half an hour, under an
// hour, under two hours, and more.
int level(qint64 milliseconds)
{
    if (milliseconds < activity::readingDayMinimum)
        return 0;
    return milliseconds < 30 * minute ? 1
            : milliseconds < hour     ? 2
            : milliseconds < 2 * hour ? 3
                                      : 4;
}

struct CalendarColors
{
    const ui::ThemeColors &theme;
    std::array<QColor, 5> shades;
    bool colored;
};

CalendarColors calendarColors(const QWidget *widget, bool colorDisplay, bool strong = false)
{
    const auto accent = colorDisplay ? ui::tabIconColor(widget) : ui::IconColor::Monochrome;
    const bool colored = accent != ui::IconColor::Monochrome;
    const auto &theme = colored ? ui::themeColors(widget) : ui::themeColors(ui::darkTheme(widget));
    const auto &paper = theme.paper;
    const auto &ink = theme.ink;
    if (colored) {
        const auto swatch = ui::tabIconSwatch(ui::ControlIcon::Calendar, ink, accent);
        // Keep paper-colored text readable on the two levels with the most reading.
        const auto dayInk = mix(ink, swatch, .60);
        return { theme,
                 { paper, mix(paper, dayInk, .12), mix(paper, dayInk, .32), mix(paper, dayInk, .80),
                   dayInk },
                 true };
    }
    std::array<QColor, 5> shades{ paper };
    for (int shade = 1; shade < int(shades.size()); ++shade)
        shades[shade] = levelColor(paper, ink, shade, strong);
    return { theme, shades, false };
}

// A milestone's shape tells its kind apart: a book for finished books, a
// circle for hours, a hexagon for streaks and a rounded square for reading
// days. Reached ones are filled; ones ahead are dashed.
QPainterPath milestoneShape(activity::Milestone::Kind kind, const QRectF &area)
{
    using Kind = activity::Milestone::Kind;
    QPainterPath path;
    const qreal side = qMin(area.width(), area.height());
    const QRectF square(area.center().x() - side / 2, area.center().y() - side / 2, side, side);
    switch (kind) {
    case Kind::Books: {
        const QRectF book(square.center().x() - side * .38, square.top(), side * .76, side);
        path.addRoundedRect(book, side * .06, side * .06);
        break;
    }
    case Kind::Hours:
        path.addEllipse(square);
        break;
    case Kind::Streak: {
        QPolygonF hexagon;
        for (int corner = 0; corner < 6; ++corner) {
            const qreal angle = M_PI / 3 * corner - M_PI / 2;
            hexagon << square.center()
                            + QPointF(std::cos(angle) * side / 2, std::sin(angle) * side / 2);
        }
        hexagon << hexagon.first();
        path.addPolygon(hexagon);
        break;
    }
    case Kind::DaysRead:
        path.addRoundedRect(square.adjusted(side * .05, side * .05, -side * .05, -side * .05),
                            side * .18, side * .18);
        break;
    }
    return path;
}

QString milestoneName(const activity::Milestone &milestone)
{
    using Kind = activity::Milestone::Kind;
    switch (milestone.kind) {
    case Kind::Books:
        return milestone.target == 1 ? strings::get("activity.milestone_first_book")
                                     : strings::get("activity.milestone_books");
    case Kind::Hours:
        return strings::get("activity.milestone_hours");
    case Kind::Streak:
        return strings::get("activity.milestone_streak");
    case Kind::DaysRead:
        return strings::get("activity.milestone_days_read");
    }
    return {};
}
} // namespace

WeekBars::WeekBars(QWidget *parent) : QWidget(parent)
{
    setObjectName("activityWeek");
}

void WeekBars::setWeek(const QVector<qint64> &values, int todayIndex)
{
    week = values;
    today = todayIndex;
    setAccessibleName(strings::get("activity.this_week"));
    QStringList entries;
    for (int i = 0; i < week.size(); ++i)
        if (week[i] >= 0)
            entries << chartValue(english().dayName(i + 1, QLocale::ShortFormat),
                                  chartDuration(week[i]));
    setAccessibleDescription(entries.join(QStringLiteral(". ")));
    update();
}

void WeekBars::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto ink = ui::labelInk(this);
    const auto paper = palette().color(QPalette::Window);
    const auto note = ui::noteColor(this);
    if (week.size() != 7)
        return;
    const auto accent = ui::accentColor(this, ui::ControlIcon::Graph, ink);
    const QFont value(ui::interfaceFont(chapters::unitText));
    const QFont label(ui::captionFont());
    const int valueHeight = ui::interfaceLineHeight(value) + sizes::valueGap;
    const int labelHeight = ui::interfaceLineHeight(label) + sizes::labelGap;
    const int top = chrome::blockTop + valueHeight;
    const int base = height() - chrome::blockTop - labelHeight;
    const int room = qMax(1, base - top);
    const int columnWidth = (width() - 2 * chrome::inset) / 7;
    const int barWidth = qMin<int>(sizes::maximumBarWidth, columnWidth - sizes::barGap / 2);
    qint64 maximum = 1;
    for (const qint64 day : week)
        maximum = qMax(maximum, day);
    for (int index = 0; index < 7; ++index) {
        const int center = chrome::inset + columnWidth * index + columnWidth / 2;
        const int left = center - barWidth / 2;
        // Today keeps its day name in a narrow column; the underline
        // still marks it.
        const auto dayName = english().dayName(index + 1, QLocale::ShortFormat);
        const QString name = index == today
                        && ui::interfaceTextWidth(strings::get("activity.today").toUpper(), label)
                                <= columnWidth - ui::px(4)
                ? strings::get("activity.today")
                : dayName;
        const QRect labelArea(center - columnWidth / 2, base + sizes::labelGap, columnWidth,
                              ui::interfaceLineHeight(label));
        drawCaption(painter, labelArea, name, Qt::AlignHCenter | Qt::AlignTop,
                    week[index] < 0 ? note : ink);
        if (index == today) {
            const int textWidth = ui::interfaceTextWidth(name.toUpper(), label);
            painter.fillRect(center - textWidth / 2, labelArea.top() + labelArea.height(),
                             textWidth, ui::metrics::control::border, ink);
        }
        if (week[index] < 0) {
            QPen dash(ui::dividerColor(this), ui::metrics::control::border, Qt::DashLine);
            painter.setPen(dash);
            painter.drawLine(left, base - 1, left + barWidth, base - 1);
            continue;
        }
        const int barHeight = week[index] >= activity::readingDayMinimum
                ? qMax(int(chapters::minimumBarHeight / 2),
                       int(room * double(week[index]) / double(maximum)))
                : 0;
        const QRect bar(left, base - barHeight, barWidth, barHeight);
        if (barHeight) {
            if (index == today)
                painter.fillRect(bar, accent);
            else {
                painter.fillRect(bar, paper);
                ui::paintEdges(painter, bar,
                               ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge
                                       | Qt::RightEdge,
                               accent, chapters::outline);
            }
        } else {
            painter.fillRect(left, base - ui::metrics::control::border, barWidth,
                             ui::metrics::control::border, ink);
        }
        // A narrow column, as beside today and the streak at a large text
        // size, writes the time in its shortest form.
        QString time;
        if (week[index] >= activity::readingDayMinimum) {
            time = shortDuration(week[index]);
            if (ui::interfaceTextWidth(time, value) > columnWidth - ui::px(4))
                time = compactDuration(week[index]);
        }
        drawText(painter,
                 QRect(center - columnWidth / 2, bar.top() - valueHeight, columnWidth,
                       ui::interfaceLineHeight(value)),
                 time, Qt::AlignHCenter | Qt::AlignTop, value, ink);
    }
}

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
            QRect timeArea = inside;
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

ShadeLegend::ShadeLegend(QWidget *parent, bool colorDisplay)
    : QWidget(parent), colorDisplay(colorDisplay)
{
    setObjectName("activityLegend");
}

void ShadeLegend::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto colors = calendarColors(this, colorDisplay);
    const auto &ink = colors.theme.ink;
    const QFont caption(ui::captionFont());
    const auto less = strings::get("activity.less").toUpper();
    int x = chrome::inset;
    drawCaption(painter, QRect(x, 0, width(), height()), less, Qt::AlignLeft | Qt::AlignVCenter,
                ink);
    x += ui::interfaceTextWidth(less, caption) + sizes::dayPadding;
    const int side = sizes::legendSwatch;
    for (int shade = 0; shade < 5; ++shade) {
        const QRect swatch(x, (height() - side) / 2, side, side);
        painter.fillRect(swatch, colors.shades[shade]);
        if (shade < 3)
            ui::paintEdges(painter, swatch,
                           ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                           colors.theme.disabledInk);
        x += side + ui::px(8);
    }
    drawCaption(painter, QRect(x + ui::px(4), 0, width(), height()), strings::get("activity.more"),
                Qt::AlignLeft | Qt::AlignVCenter, ink);
}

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

HourBars::HourBars(QWidget *parent) : QWidget(parent)
{
    setObjectName("activityHours");
}

void HourBars::setHours(const QVector<qint64> &values, int peak)
{
    hours = values;
    busiest = peak;
    setAccessibleName(strings::get("activity.when_you_read"));
    QStringList entries;
    for (int i = 0; i < hours.size(); ++i)
        if (hours[i] > 0)
            entries << chartValue(QTime(i, 0).toString(QStringLiteral("HH:mm")),
                                  chartDuration(hours[i]));
    if (hours.size() == 24 && entries.isEmpty())
        entries << duration(0);
    setAccessibleDescription(entries.join(QStringLiteral(". ")));
    update();
}

void HourBars::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto ink = ui::labelInk(this);
    const auto paper = palette().color(QPalette::Window);
    if (hours.size() != 24)
        return;
    const auto accent = ui::accentColor(this, ui::ControlIcon::Graph, ink);
    const QFont caption(ui::captionFont());
    const int labels = ui::interfaceLineHeight(caption) + sizes::labelGap;
    const int base = height() - chrome::blockTop - labels;
    const int room = qMax(1, base - chrome::blockTop);
    const int inner = width() - 2 * chrome::inset;
    const int step = inner / 24;
    const int bar = qMax(2, step - ui::px(6));
    const int left = chrome::inset + (inner - 24 * step) / 2;
    qint64 maximum = 1;
    for (const qint64 value : hours)
        maximum = qMax(maximum, value);
    for (int index = 0; index < 24; ++index) {
        const int x = left + index * step;
        const int barHeight = hours[index]
                ? qMax(ui::px(4), int(room * double(hours[index]) / double(maximum)))
                : 0;
        const QRect area(x, base - barHeight, bar, barHeight);
        if (!barHeight) {
            QPen dash(ui::dividerColor(this), ui::metrics::control::border, Qt::DashLine);
            painter.setPen(dash);
            painter.drawLine(x, base - 1, x + bar, base - 1);
        } else if (busiest >= 0 && (index == busiest || index == (busiest + 1) % 24)) {
            painter.fillRect(area, accent);
        } else {
            painter.fillRect(area, paper);
            ui::paintEdges(painter, area,
                           ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                           accent, chapters::outline);
        }
    }
    for (int index = 0; index <= 24; index += 6) {
        const int x = left + index * step - (index == 24 ? ui::px(6) : 0);
        const auto text = QString("%1:00").arg(index, 2, 10, QChar('0'));
        const int textWidth = ui::interfaceTextWidth(text, caption);
        const int textLeft = qBound(chrome::inset / 2, x - textWidth / 2,
                                    width() - chrome::inset / 2 - textWidth);
        drawCaption(painter, QRect(textLeft, base + sizes::labelGap, textWidth + 2, labels), text,
                    Qt::AlignLeft | Qt::AlignTop, ink);
    }
}

int Badges::columnWidth(const QVector<activity::Milestone> &milestones)
{
    const QFont caption(ui::captionFont(chrome::captionLabelText + ui::px(2)));
    int widest = 0;
    for (const auto &milestone : milestones)
        widest = qMax(widest,
                      ui::interfaceTextWidth(strings::get("activity.progress_of")
                                                     .arg(qMin(milestone.value, milestone.target))
                                                     .arg(milestone.target),
                                             caption));
    return qMax(int(ui::px(150)), widest + ui::px(16));
}

Badges::Badges(QWidget *parent, const QString &name) : QWidget(parent)
{
    setObjectName(name);
    setAccessibleName(strings::get("activity.milestones"));
}

void Badges::setMilestones(const QVector<activity::Milestone> &values, int columnCount, bool names)
{
    columns = columnCount;
    if (milestones.constData() == values.constData() && named == names) {
        update();
        return;
    }
    milestones = values;
    named = names;
    QStringList entries;
    for (const auto &m : milestones) {
        const auto progress =
                strings::get("activity.progress_of").arg(qMin(m.value, m.target)).arg(m.target);
        entries << (named ? chartValue(milestoneName(m), progress) : progress);
    }
    setAccessibleDescription(entries.join(QStringLiteral(". ")));
    update();
}

void Badges::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto ink = ui::labelInk(this);
    const auto paper = palette().color(QPalette::Window);
    const auto note = ui::noteColor(this);
    const int count = milestones.size();
    if (!count || columns <= 0)
        return;
    const auto badgeInk = mix(ink, ui::accentColor(this, ui::ControlIcon::Crown, ink), .60);
    // A ladder wraps before its captions would touch.
    const int columns = qMax(1, qMin(this->columns, width() / columnWidth(milestones)));
    const int rows = (count + columns - 1) / columns;
    // Wrapped rows keep a gap between them, so captions never crowd the
    // shapes below.
    const int rowGap = rows > 1 ? int(sizes::milestoneRowGap) : 0;
    const int cellWidth = width() / columns, cellHeight = (height() - (rows - 1) * rowGap) / rows;
    const QFont caption(ui::captionFont(chrome::captionLabelText + ui::px(2)));
    const int captionHeight = ui::interfaceLineHeight(caption);
    const int lines = named ? 2 : 1;
    const int shape = qMax(ui::px(40),
                           qMin<int>(sizes::badgeSize,
                                     qMin(cellWidth - ui::px(16),
                                          cellHeight - lines * captionHeight - ui::px(24))));
    for (int index = 0; index < count; ++index) {
        const auto &milestone = milestones[index];
        const int column = index % columns, row = index / columns;
        const int top = row * (cellHeight + rowGap)
                + (cellHeight - shape - ui::px(10) - lines * captionHeight) / 2;
        const QRectF area(column * cellWidth + (cellWidth - shape) / 2.0, top, shape, shape);
        const bool reached = milestone.reached();
        const auto path =
                milestoneShape(milestone.kind,
                               area.adjusted(sizes::badgeRule / 2.0, sizes::badgeRule / 2.0,
                                             -sizes::badgeRule / 2.0, -sizes::badgeRule / 2.0));
        if (reached) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(badgeInk);
        } else {
            painter.setPen(QPen(ui::dividerColor(this), sizes::badgeRule, Qt::DashLine));
            painter.setBrush(Qt::NoBrush);
        }
        painter.drawPath(path);
        // The book's spine.
        if (milestone.kind == activity::Milestone::Kind::Books) {
            const qreal x = area.center().x() - shape * .26;
            painter.setPen(
                    QPen(reached ? paper : ui::dividerColor(this), ui::metrics::control::border));
            painter.drawLine(QPointF(x, area.top() + shape * .08),
                             QPointF(x, area.bottom() - shape * .08));
        }
        // The number's ink sits in the middle of the shape; a book's is
        // between its spine and its right edge.
        const auto number = QString::number(milestone.target);
        // Longer numbers get smaller; a book is narrower than the others.
        const bool book = milestone.kind == activity::Milestone::Kind::Books;
        painter.setFont(ui::brandFont(number.size() > 3                   ? shape * 2 / 5
                                              : number.size() > 2 && book ? shape * 2 / 5
                                                                          : shape / 2));
        painter.setPen(reached ? paper : note);
        const qreal shift = book ? shape * .06 : 0;
        ui::drawOpticalText(painter, area.translated(shift, 0), number, true);
        QRect label(column * cellWidth, int(area.bottom()) + ui::px(10), cellWidth, captionHeight);
        painter.setFont(caption);
        painter.setPen(reached ? ink : note);
        if (named) {
            ui::drawInterfaceText(painter, label,
                                  ui::elideInterfaceText(milestoneName(milestone).toUpper(),
                                                         caption, cellWidth - ui::px(8)),
                                  Qt::AlignHCenter | Qt::AlignTop);
            label.translate(0, captionHeight);
        }
        // Reached ones show their progress too, as "1 / 1".
        ui::drawInterfaceText(painter, label,
                              strings::get("activity.progress_of")
                                      .arg(qMin(milestone.value, milestone.target))
                                      .arg(milestone.target),
                              Qt::AlignHCenter | Qt::AlignTop);
    }
}

int BookChart::minimumHeight()
{
    return 2 * chrome::blockTop + 2 * ui::interfaceLineHeight(ui::captionFont()) + sizes::labelGap
            + ui::px(110);
}

BookChart::BookChart(QWidget *parent) : QWidget(parent)
{
    setObjectName("activityBookChart");
}

void BookChart::setProgress(const QVector<QPair<QDate, int>> &values, const QDate &now,
                            const QDate &finish, const QString &hint)
{
    points = values;
    days.clear();
    today = now;
    end = finish;
    forecastHint = hint;
    setAccessibleName(strings::get("activity.progress"));
    QStringList entries;
    if (!points.isEmpty()) {
        const auto &first = points.first();
        if (first.first != today)
            entries << chartValue(day(first.first), strings::percentage(first.second));
        entries << chartValue(day(today), strings::percentage(points.last().second));
        if (finish > today)
            entries << strings::get("activity.projected_finish").arg(day(finish, true));
    }
    if (!forecastHint.isEmpty())
        entries << forecastHint;
    setAccessibleDescription(entries.join(QStringLiteral(". ")));
    update();
}

void BookChart::setDays(const QMap<QDate, qint64> &values, const QDate &now, const QString &hint)
{
    points.clear();
    days = values;
    today = now;
    forecastHint = hint;
    setAccessibleName(strings::get("activity.time_per_day"));
    QStringList entries;
    if (!days.isEmpty())
        entries << dailyValues(days, qMax(days.firstKey(), days.lastKey().addDays(-29)),
                               days.lastKey());
    if (!forecastHint.isEmpty())
        entries << forecastHint;
    setAccessibleDescription(entries.join(QStringLiteral(". ")));
    update();
}

void BookChart::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (!points.isEmpty())
        paintProgress(painter);
    else
        paintDays(painter);
}

int BookChart::paintForecastCaption(QPainter &painter, const QString &text, int bottom) const
{
    if (text.isEmpty())
        return bottom;
    const auto font = ui::brandFont(chrome::labelText, true);
    const int gap = ui::px(6);
    const int textWidth = qMax<int>(1, width() - 2 * chrome::inset - ui::px(24) - sizes::dotRadius);
    const int textHeight = ui::wrappedInterfaceTextHeight(text, font, textWidth);
    bottom = qMax(bottom, textHeight + gap);
    painter.setFont(font);
    painter.setPen(ui::labelInk(this));
    ui::drawWrappedInterfaceText(
            painter, QRect(chrome::inset, bottom - textHeight - gap, textWidth, textHeight), text,
            Qt::AlignRight | Qt::AlignTop);
    return bottom;
}

void BookChart::paintProgress(QPainter &painter)
{
    painter.setRenderHint(QPainter::Antialiasing);
    const auto ink = ui::labelInk(this);
    const auto accent = ui::accentColor(this, ui::ControlIcon::Graph, ink);
    const QFont caption(ui::captionFont());
    const int captionHeight = ui::interfaceLineHeight(caption);
    // The percent column grows with the text, so "100%" keeps its digits.
    const int axis =
            qMax<int>(sizes::chartInset,
                      ui::interfaceTextWidth(strings::percentage(100), caption) + ui::px(12));
    const bool ahead = end.isValid() && end > today;
    const auto forecastCaption = ahead ? strings::get("activity.at_recent_pace") : forecastHint;
    const int plotTop =
            paintForecastCaption(painter, forecastCaption, chrome::blockTop + captionHeight);
    const QRect plot(chrome::inset + axis, plotTop, width() - 2 * chrome::inset - axis - ui::px(12),
                     height() - plotTop - chrome::blockTop - captionHeight - sizes::labelGap);
    const QDate first = points.first().first;
    const QDate last = ahead ? end : today;
    const qint64 span = qMax<qint64>(1, first.daysTo(last));
    const auto x = [&](const QDate &date) {
        return plot.left() + plot.width() * double(first.daysTo(date)) / double(span);
    };
    const auto y = [&](int percent) { return plot.bottom() - plot.height() * percent / 100.0; };
    for (int percent = 0; percent <= 100; percent += 25) {
        if (percent)
            painter.setPen(QPen(ui::dividerColor(this), ui::metrics::control::border, Qt::DotLine));
        else
            painter.setPen(QPen(ink, ui::metrics::control::border));
        painter.drawLine(QPointF(plot.left(), y(percent)), QPointF(plot.right(), y(percent)));
        drawCaption(painter,
                    QRect(chrome::inset, int(y(percent)) - captionHeight / 2, axis - ui::px(12),
                          captionHeight),
                    strings::percentage(percent), Qt::AlignRight | Qt::AlignVCenter, ink);
    }
    QPainterPath line;
    line.moveTo(x(first), y(0));
    int previous = 0;
    for (const auto &point : points) {
        line.lineTo(x(point.first), y(previous));
        line.lineTo(x(point.first), y(point.second));
        previous = point.second;
    }
    line.lineTo(x(today), y(previous));
    QPen solid(accent, sizes::lineWidth);
    solid.setJoinStyle(Qt::MiterJoin);
    painter.setPen(solid);
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(line);
    painter.setPen(QPen(ink, ui::metrics::control::border));
    painter.drawLine(QPointF(x(today), plot.top() - ui::px(6)), QPointF(x(today), plot.bottom()));
    if (ahead) {
        painter.setPen(QPen(accent, ui::px(3), Qt::DashLine));
        painter.drawLine(QPointF(x(today), y(previous)), QPointF(x(end), y(100)));
        painter.setPen(QPen(accent, ui::px(3)));
        painter.setBrush(palette().color(QPalette::Window));
        painter.drawEllipse(QPointF(x(end), y(100)), sizes::dotRadius, sizes::dotRadius);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent);
    painter.drawEllipse(QPointF(x(today), y(previous)), sizes::dotRadius, sizes::dotRadius);
    const int labelTop = plot.bottom() + sizes::labelGap;
    const auto area = [&](const QDate &date, const QString &text, Qt::Alignment flags) {
        const int textWidth = ui::interfaceTextWidth(text.toUpper(), caption) + 2;
        int left = int(x(date)) - textWidth / 2;
        if (flags & Qt::AlignLeft)
            left = int(x(date));
        if (flags & Qt::AlignRight)
            left = int(x(date)) - textWidth;
        return QRect(left, labelTop, textWidth, captionHeight);
    };
    const int labelGap = ui::px(16);
    const auto todayText = strings::get("activity.today");
    auto todayArea =
            area(today, todayText, ahead || first == today ? Qt::AlignHCenter : Qt::AlignRight);
    if (ahead) {
        const auto finishText = day(end, end.year() != today.year());
        const auto finishArea = area(end, finishText, Qt::AlignRight);
        todayArea.moveRight(qMin(todayArea.right(), finishArea.left() - labelGap - 1));
        drawCaption(painter, finishArea, finishText, Qt::AlignLeft | Qt::AlignTop, ink);
    }
    if (first != today) {
        const auto firstText = day(first);
        const auto firstArea = area(first, firstText, Qt::AlignLeft);
        if (!firstArea.adjusted(0, 0, labelGap, 0).intersects(todayArea))
            drawCaption(painter, firstArea, firstText, Qt::AlignLeft | Qt::AlignTop, ink);
    }
    drawCaption(painter, todayArea, todayText, Qt::AlignLeft | Qt::AlignTop, ink);
}

void BookChart::paintDays(QPainter &painter)
{
    const auto ink = ui::labelInk(this);
    const auto paper = palette().color(QPalette::Window);
    const auto accent = ui::accentColor(this, ui::ControlIcon::Graph, ink);
    const QFont caption(ui::captionFont());
    const int captionHeight = ui::interfaceLineHeight(caption);
    const int plotTop = forecastHint.isEmpty()
            ? int(chrome::blockTop)
            : paintForecastCaption(painter, forecastHint, chrome::blockTop + captionHeight);
    if (days.isEmpty())
        return;
    // The last thirty days the book was read in, up to its last day.
    const QDate last = days.lastKey();
    const QDate first = qMax(days.firstKey(), last.addDays(-29));
    const int count = int(first.daysTo(last)) + 1;
    const int base = height() - chrome::blockTop - captionHeight - sizes::labelGap;
    const int room = qMax(1, base - plotTop - captionHeight / 2);
    qint64 maximum = 1;
    for (auto date = first; date <= last; date = date.addDays(1))
        maximum = qMax(maximum, days.value(date));
    // A scale of at most four lines at a round time, so the bars read as
    // time: 15 or 30 minutes, or whole hours.
    qint64 scale = 15 * minute;
    for (const qint64 candidate : { 15, 30, 60, 120, 180, 240, 360, 480 }) {
        scale = candidate * minute;
        if (maximum <= 4 * scale)
            break;
    }
    const int lines = int((maximum + scale - 1) / scale);
    maximum = lines * scale;
    const auto scaleLabel = [](qint64 milliseconds) {
        const qint64 minutes = milliseconds / minute;
        return minutes < 60 ? strings::get("stats.duration_minutes").arg(minutes)
                : minutes % 60
                ? strings::get("activity.duration_short").arg(minutes / 60).arg(minutes % 60)
                : strings::get("activity.duration_hours").arg(minutes / 60);
    };
    int labelWidth = 0;
    for (int line = 1; line <= lines; ++line)
        labelWidth = qMax(labelWidth,
                          ui::interfaceTextWidth(scaleLabel(line * scale).toUpper(), caption));
    const int plotLeft = chrome::inset + labelWidth + ui::px(16);
    for (int line = 1; line <= lines; ++line) {
        const int y = base - int(room * double(line * scale) / double(maximum));
        painter.setPen(QPen(ui::dividerColor(this), ui::metrics::control::border, Qt::DotLine));
        painter.drawLine(plotLeft, y, width() - chrome::inset, y);
        drawCaption(painter, QRect(chrome::inset, y - captionHeight / 2, labelWidth, captionHeight),
                    scaleLabel(line * scale), Qt::AlignRight | Qt::AlignVCenter, ink);
    }
    const int inner = width() - chrome::inset - plotLeft;
    const int step = inner / qMax(count, 7);
    const int bar = qMax(2, qMin<int>(sizes::maximumBarWidth, step - ui::px(8)));
    const int left = plotLeft + (inner - count * step) / 2;
    for (int index = 0; index < count; ++index) {
        const auto date = first.addDays(index);
        const qint64 value = days.value(date);
        const int x = left + index * step + (step - bar) / 2;
        if (value <= 0) {
            painter.fillRect(x, base - ui::metrics::control::border, bar,
                             ui::metrics::control::border, ui::dividerColor(this));
            continue;
        }
        const int barHeight = qMax(ui::px(4), int(room * double(value) / double(maximum)));
        const QRect area(x, base - barHeight, bar, barHeight);
        painter.fillRect(area, paper);
        ui::paintEdges(painter, area,
                       ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                       accent, chapters::outline);
    }
    drawCaption(painter, QRect(plotLeft, base + sizes::labelGap, inner, captionHeight), day(first),
                Qt::AlignLeft | Qt::AlignTop, ink);
    drawCaption(painter, QRect(plotLeft, base + sizes::labelGap, inner, captionHeight), day(last),
                Qt::AlignRight | Qt::AlignTop, ink);
}

} // namespace kobalt::activity_ui
