#include "shade_legend.h"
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
} // namespace kobalt::activity_ui
