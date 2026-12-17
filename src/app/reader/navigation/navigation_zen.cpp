#include "navigation_zen.h"
#include "navigation.h"
#include "support/percentage_text.h"
#include "support/strings.h"
#include "ui/controls/text.h"
#include "ui/style/fonts.h"
#include "ui/style/theme.h"
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QStringList>
#include <QVariant>
#include <QtMath>
#include "zen_geometry.h"
#include "zen_stats_panel.h"
#include "zen_frame.h"
#include "zen_view_base.h"

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;
using namespace zenGeometry;

namespace {
// Zen mode's reading stats button shows the chart icon with a chevron. The
// chevron points down while the panel is closed and up while it is open.
class ZenStatsButton final : public QPushButton
{
public:
    explicit ZenStatsButton(QWidget *parent) : QPushButton(parent)
    {
        setObjectName("zenStats");
        setFocusPolicy(Qt::NoFocus);
        setAccessibleName(strings::get("zen.reading_stats"));
        setToolTip(accessibleName());
        setCheckable(true);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const bool pressed = isDown();
        const auto paper = palette().color(QPalette::Window);
        const auto ink = palette().color(QPalette::WindowText);
        painter.fillRect(rect(), pressed ? ink : paper);
        const int icon = chrome::cellIcon, chevron = chrome::selectorIcon, gap = ui::px(10);
        const int left = (width() - icon - gap - chevron) / 2;
        const auto color = pressed ? paper : ink;
        ui::paintStyledIcon(painter, ui::widgetIconStyle(this), ui::ControlIcon::Graph,
                            QRect(left, (height() - icon) / 2, icon, icon), color);
        ui::controlIcon(isChecked() ? ui::ControlIcon::Up : ui::ControlIcon::Down, color)
                .paint(&painter,
                       QRect(left + icon + gap, (height() - chevron) / 2, chevron, chevron));
    }
};

} // namespace

void paintZenToolbarRules(QPainter &painter, const QWidget &rules, int status, int zenWidth)
{
    const int border = ui::metrics::control::border;
    const auto ink = rules.palette().color(QPalette::Mid);
    // Zen mode: a centered group hanging from the top edge, with the
    // status line above its cells and rounded bottom corners.
    const int left = rules.property("zen_left").toInt(), cell = rules.property("zen_cell").toInt();
    const qreal rule = chrome::zenRule;
    const QRectF group(left - rule, 0, zenWidth + 2 * rule, rules.height());
    painter.setRenderHint(QPainter::Antialiasing);
    paintCornerMasks(painter, group, chrome::zenCorner, false,
                     rules.palette().color(QPalette::Window));
    painter.fillRect(left, status - border, zenWidth, border, ink);
    const int stats = rules.property("zen_stats_top").toInt();
    for (int column = 1; column < zenWidth / cell; ++column)
        painter.fillRect(left + column * cell - border, status, border,
                         (stats > 0 ? stats : rules.height()) - status, ink);
    if (stats > 0) {
        painter.fillRect(left, stats - border, zenWidth, border, ink);
        for (int column = 1; column < 3; ++column)
            painter.fillRect(left + column * zenWidth / 3 - border, stats, border,
                             rules.height() - stats, ink);
    }
    painter.setPen(
            QPen(rules.palette().color(QPalette::WindowText), rule, Qt::SolidLine, Qt::FlatCap));
    painter.drawPath(openFrame(group.adjusted(rule / 2, -rule, -rule / 2, -rule / 2),
                               chrome::zenCorner - rule / 2, Qt::TopEdge));
}

void Navigation::placeZenBar(QSize size, int height, bool zenView)
{
    // A centered group, as wide as its visible tabs.
    const int width = bar->zenTabCount() * bar->zenCellWidth(size.width())
            + 2 * (ZenFrame::outset() + int(chrome::heavyRule));
    bar->setGeometry((size.width() - width) / 2, size.height() - safeBottom - height, width,
                     height);
    // Attached, the group is square from the view's rule down. Above
    // that rule, the view shows.
    const auto shape = zenView
            ? QRegion(0, ZenFrame::outset(), bar->width(), bar->height() - ZenFrame::outset())
            : roundedMask(QRect(QPoint(), bar->size()), true);
    if (bar->mask() != shape)
        bar->setMask(shape);
}

void Navigation::buildZenToolbar()
{
    zenMark = ui::makeZenMark(toolbar, "zenMark");
    zenMark->hide();
    zenStatsButton = new ZenStatsButton(toolbar);
    zenStatsButton->hide();
    QObject::connect(zenStatsButton, &QPushButton::clicked, zenStatsButton, [this] {
        if (zenStatsToggled)
            zenStatsToggled();
    });
    zenStatsPanel = new ZenStatsPanel(toolbar);
    zenStatsPanel->hide();
}

void Navigation::resetZenToolbar()
{
    if (!toolbar->mask().isEmpty())
        toolbar->clearMask();
    zenMark->hide();
    zenStatsButton->hide();
    zenStatsPanel->hide();
    if (rules->property("zen_width").toInt()) {
        exitAction->setArrowOnly(false);
        rules->setProperty("zen_width", 0);
        rules->update();
    }
}

void Navigation::placeZenToolbar(QSize size, const NavigationState &state)
{
    // The back arrow, reading stats and Settings in a centered group, below a
    // status line with the Zen mark, the clock and a low battery. The other
    // actions are tabs in the bottom group, or hidden. Like the bottom group,
    // it keeps the usual inset from the screen edges.
    const int count = recent->isHidden() ? 3 : 4;
    const int cell = qMin(int(chrome::zenTopCellWidth),
                          (size.width() - 2 * (int(chrome::zenRule) + int(chrome::inset))) / count);
    const int groupWidth = count * cell, left = (size.width() - groupWidth) / 2;
    for (auto *action : actions)
        if (action != settings)
            action->hide();
    settings->setFixedWidth(cell);
    settings->setGeometry(left + (count - 1) * cell, statusHeight(), cell, chrome::actionHeight);
    // The arrow alone. Its accessible name stays Exit Kobalt or Library.
    exitAction->setArrowOnly(true);
    exitAction->setGeometry(left, statusHeight(), cell, chrome::actionHeight);
    exitAction->setDivider(false);
    if (!recent->isHidden()) {
        recent->setRule({});
        recent->setGeometry(left + cell, statusHeight(), cell, chrome::actionHeight);
    }
    zenStatsButton->setChecked(zenStatsShown);
    zenStatsButton->setGeometry(left + (count - 2) * cell, statusHeight(), cell,
                                chrome::actionHeight);
    zenStatsButton->show();
    const int statsTop = statusHeight() + chrome::actionHeight;
    if (zenStatsShown) {
        const auto unit = [](int minutes) {
            QVector<QPair<QString, QString>> parts;
            if (minutes < 60)
                return parts << qMakePair(QString::number(minutes), strings::get("zen.minutes"));
            parts << qMakePair(QString::number(minutes / 60), strings::get("zen.hours"));
            if (minutes % 60)
                parts << qMakePair(QString::number(minutes % 60), strings::get("zen.minutes"));
            return parts;
        };
        using Figure = ZenStatsPanel::Figure;
        QVector<Figure> figures{
            { unit(state.sessionMinutes), strings::get("zen.this_session"), false },
            { { qMakePair(strings::count(state.pageTurns), QString()) },
              strings::get("zen.pages_turned"),
              false },
            { state.chapterMinutes < 0 ? QVector<QPair<QString, QString>>{ qMakePair(
                                                 QStringLiteral("–"), QString()) }
                                       : unit(state.chapterMinutes),
              strings::get("zen.chapter_left"),
              state.chapterMinutes >= 0 && state.chapterApproximate },
        };
        static_cast<ZenStatsPanel *>(zenStatsPanel)->setFigures(figures);
        zenStatsPanel->setGeometry(left, statsTop, groupWidth,
                                   chrome::zenStatsHeight - int(chrome::zenRule));
    }
    zenStatsPanel->setVisible(zenStatsShown);
    if (rules->property("zen_stats_top").toInt() != (zenStatsShown ? statsTop : 0)) {
        rules->setProperty("zen_stats_top", zenStatsShown ? statsTop : 0);
        rules->update();
    }
    // The status row lies between the top of the status line and its
    // divider. The clock's digits, the Zen mark and the battery are centered
    // on it by their ink, not by their text boxes.
    const int line = ui::metrics::panel::statusHeight;
    const int rowTop = statusHeight() - (statusVisible ? int(chrome::statusHeight) : 0);
    const int rowCenter =
            rowTop + (int(chrome::statusHeight) - int(ui::metrics::control::border)) / 2;
    // The clock centers its digits' ink in its label, so the label centers
    // on the row.
    const int clockTop = rowCenter - line / 2;
    const int clockWidth = qMin(ui::textPx(160), clock->sizeHint().width());
    clock->setGeometry(left + (groupWidth - clockWidth) / 2, clockTop, clockWidth, line);
    // The mark keeps the same space to its left as above and below it, and
    // the battery's icon the same space to its right.
    zenMark->adjustSize();
    const int markTop = rowCenter - zenMark->height() / 2, margin = markTop - rowTop;
    zenMark->move(left + margin, markTop);
    clock->setVisible(statusVisible);
    zenMark->setVisible(statusVisible);
    updateBatteryVisibility();
    // The icon's ink ends before the indicator's right edge.
    const int batteryInk = battery->width() - int(ui::metrics::panel::batteryIconSize) + 1
            + qCeil(ui::batteryWidth(ui::metrics::panel::batteryBodyHeight));
    battery->move(left + groupWidth - margin - batteryInk, clockTop);
    if (bluetooth)
        bluetooth->hide();
    if (wifi)
        wifi->hide();
    // Only the group paints. The page shows beside it.
    const auto shape = roundedMask(QRect(left - int(chrome::zenRule), 0,
                                         groupWidth + 2 * int(chrome::zenRule), toolbarHeight()),
                                   false);
    // Setting a mask repaints the group, so an unchanged mask is not set again.
    if (toolbar->mask() != shape)
        toolbar->setMask(shape);
    if (rules->property("zen_left").toInt() != left
        || rules->property("zen_width").toInt() != groupWidth
        || rules->property("zen_cell").toInt() != cell) {
        rules->setProperty("zen_left", left);
        rules->setProperty("zen_width", groupWidth);
        rules->setProperty("zen_cell", cell);
        rules->update();
    }
}
} // namespace kobalt::reader
