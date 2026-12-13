#include "book_chart.h"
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
