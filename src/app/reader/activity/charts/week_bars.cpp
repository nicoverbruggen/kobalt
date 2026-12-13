#include "week_bars.h"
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
} // namespace kobalt::activity_ui
