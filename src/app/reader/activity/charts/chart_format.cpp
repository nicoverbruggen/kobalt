#include "chart_format.h"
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

namespace kobalt::activity_ui {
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

CalendarColors calendarColors(const QWidget *widget, bool colorDisplay, bool strong)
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
} // namespace kobalt::activity_ui
