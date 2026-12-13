#include "activity_link_row.h"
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

LinkRow::LinkRow(QWidget *parent, const QString &name, const QString &label)
    : ui::Button(QString(), parent), title(label)
{
    setObjectName(name);
    setAccessibleName(label);
}

void LinkRow::setCaption(const QString &text)
{
    caption = text;
    update();
}

void LinkRow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto ink = ui::labelInk(this);
    painter.fillRect(rect(),
                     isDown() ? ui::themeColors(this).pressedPaper
                              : palette().color(QPalette::Window));
    painter.fillRect(0, 0, width(), ui::metrics::control::border, ui::dividerColor(this));
    painter.setRenderHint(QPainter::Antialiasing);
    const int icon = chrome::cellIcon;
    const int chevronLeft = width() - chrome::inset - icon;
    ui::controlIcon(ui::ControlIcon::Next, ink)
            .paint(&painter, QRect(chevronLeft, (height() - icon) / 2, icon, icon));
    const QFont name(ui::interfaceFont(chrome::labelText));
    drawText(painter, QRect(chrome::inset, 0, chevronLeft - chrome::inset, height()), title,
             Qt::AlignLeft | Qt::AlignVCenter, name, ink);
    drawCaption(painter,
                QRect(chrome::inset, 0, chevronLeft - chapters::activityIconGap - chrome::inset,
                      height()),
                caption, Qt::AlignRight | Qt::AlignVCenter, ink);
}
} // namespace kobalt
