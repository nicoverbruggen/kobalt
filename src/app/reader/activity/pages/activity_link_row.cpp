#include "activity_link_row.h"
#include "app/reader/activity/activity_style.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/icons.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include <QFont>
#include <QPainter>
#include <QPalette>

namespace kobalt {
namespace chrome = ui::metrics::chrome;
namespace chapters = ui::metrics::chapters;

using activity_ui::drawCaption;
using activity_ui::drawText;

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
