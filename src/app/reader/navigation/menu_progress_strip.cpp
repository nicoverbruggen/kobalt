#include "menu_progress_strip.h"
#include "support/percentage_text.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/panel.h"
#include "ui/controls/page_scrubber.h"
#include "ui/style/theme.h"
#include "navigation.h"
#include "navigation_zen.h"
#include "chapter_graph.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "support/strings.h"
#include <QPaintEvent>
#include <QPainter>
#include <QStackedWidget>
#include <QtMath>

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;
constexpr ui::Px toolbarBorder = chrome::heavyRule;

MenuProgressStrip::MenuProgressStrip(QWidget *parent) : QWidget(parent)
{
    setObjectName("readingMenuProgress");
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
}

void MenuProgressStrip::setPosition(const QString &page, int progress, double fraction,
                                    const QVector<double> &ticks, int actionsHeight)
{
    const auto percent = progress < 0 ? QString() : strings::percentage(progress);
    if (pageLabel == page && percentLabel == percent && bookFraction == fraction
        && chapterTicks == ticks && actionHeight == actionsHeight)
        return;
    pageLabel = page;
    percentLabel = percent;
    bookFraction = fraction;
    chapterTicks = ticks;
    actionHeight = actionsHeight;
    setAccessibleName(page.isEmpty() ? percent : page + QStringLiteral(" · ") + percent);
    update();
}

int MenuProgressStrip::stripHeight() const
{
    const int text = ui::interfaceLineHeight(captionFont());
    return trackTop() + trackHeight()
            + qMax(int(ui::metrics::scrubber::captionHeight), text + 2 * ui::px(14));
}

int MenuProgressStrip::actionsBottom() const
{
    return toolbarBorder + actionHeight;
}

void MenuProgressStrip::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto colors = palette();
    const auto ink = colors.color(QPalette::WindowText);
    const auto divider = ui::dividerColor(this);
    painter.fillRect(rect(), colors.color(QPalette::Window));
    ui::paintEdges(painter, rect(), Qt::TopEdge, ink, toolbarBorder);

    const int railTop = trackTop();
    const int marker = qRound(width() * bookFraction);
    painter.fillRect(0, railTop, width(), trackHeight(), divider);
    painter.fillRect(0, railTop, marker, trackHeight(), ink);
    const int gap = 2 * int(ui::metrics::control::border);
    for (const double tick : chapterTicks)
        painter.fillRect(qRound(width() * tick) - gap / 2, railTop, gap, trackHeight(),
                         colors.color(QPalette::Window));
    const int markerWidth = qMin(width(), ui::px(6));
    const int markerTop = railTop - markerOverhang();
    painter.fillRect(qBound(0, marker - markerWidth / 2, width() - markerWidth), markerTop,
                     markerWidth, trackHeight() + 2 * markerOverhang(), ink);

    const auto font = captionFont();
    painter.setFont(font);
    painter.setPen(ink);
    const int inset = chrome::inset;
    const int captionTop = railTop + trackHeight();
    const int captionHeight = height() - captionTop;
    const int percentWidth = ui::interfaceTextWidth(percentLabel, font);
    const int percentLeft = width() - inset - percentWidth;
    const int pageWidth = qMax(0, percentLeft - inset - ui::px(24));
    ui::drawOpticalText(painter, QRect(inset, captionTop, pageWidth, captionHeight), pageLabel);
    ui::drawOpticalText(painter, QRect(percentLeft, captionTop, percentWidth, captionHeight),
                        percentLabel, true);
}

int MenuProgressStrip::trackHeight()
{
    return ui::px(14);
}

int MenuProgressStrip::markerOverhang()
{
    return ui::px(12);
}

int MenuProgressStrip::trackTop() const
{
    return actionsBottom() + ui::px(actionHeight > 0 ? 6 : 22);
}

QFont MenuProgressStrip::captionFont()
{
    return ui::captionFont(ui::textPx(ui::metrics::scrubber::text.design()));
}
} // namespace kobalt::reader
