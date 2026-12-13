#include "hour_bars.h"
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
} // namespace kobalt::activity_ui
