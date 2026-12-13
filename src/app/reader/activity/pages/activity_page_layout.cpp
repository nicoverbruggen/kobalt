#include "activity_page_layout.h"
#include "ui/controls/panel.h"
#include "app/reader/activity/activity_view.h"
#include "app/reader/activity/activity_calendar.h"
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

namespace kobalt::activity_ui {
namespace chapters = ui::metrics::chapters;

QString clock(qint64 utc)
{
    return QDateTime::fromMSecsSinceEpoch(utc).time().toString(QStringLiteral("HH:mm"));
}

QString authorCaption(const QString &author)
{
    static const QRegularExpression lineBreak(QStringLiteral("\\s*\\R\\s*"),
                                              QRegularExpression::UseUnicodePropertiesOption);
    return author.trimmed().toUpper().replace(lineBreak, QStringLiteral(", "));
}

// "6 h 10 min" with the numbers in the brand face and the units small, as in
// the figure cells. Returns the width; draws only when `painter` is set.
int drawFigure(QPainter *painter, int right, int baseline, qint64 milliseconds, int pixels,
               const QColor &color)
{
    const qint64 minutes = qMax<qint64>(0, (milliseconds + 30000) / minute);
    QVector<QPair<QString, bool>> parts;
    if (minutes >= 60) {
        parts.append({ QString::number(minutes / 60), true });
        parts.append({ strings::get("activity.hours_unit"), false });
        if (minutes % 60)
            parts.append({ QString("%1").arg(minutes % 60, 2, 10, QChar('0')), true });
    } else {
        parts.append({ QString::number(minutes), true });
    }
    if (minutes < 60 || minutes % 60)
        parts.append({ strings::get("stats.minutes"), false });
    const QFont number(ui::brandFont(pixels)), unit(ui::interfaceFont(chapters::unitText));
    const int gap = chapters::unitGap;
    int width = 0;
    for (const auto &part : parts)
        width += ui::interfaceTextWidth(part.first, part.second ? number : unit) + gap;
    width -= gap;
    if (!painter)
        return width;
    int x = right - width;
    painter->setPen(color);
    for (const auto &part : parts) {
        const auto &font = part.second ? number : unit;
        const int textWidth = ui::interfaceTextWidth(part.first, font);
        const int ascent = ui::interfaceLineAscent(font);
        painter->setFont(font);
        ui::drawInterfaceText(
                *painter, QRect(x, baseline - ascent, textWidth + 2, ui::interfaceLineHeight(font)),
                part.first, Qt::AlignLeft | Qt::AlignTop);
        x += textWidth + gap;
    }
    return width;
}

// A list row is at least its design height and grows with larger text.
int rowHeight(int design, int lines)
{
    return qMax(design, lines + 2 * ui::px(20));
}

// Rows made after a load, on a page turn or a book's page, need the same
// e-ink preparation as the rest of Activity.
void prepareRows(QWidget *page)
{
    platform::textRefresh(page);
    for (auto *widget : page->findChildren<QWidget *>())
        platform::textRefresh(widget);
}
} // namespace kobalt::activity_ui
