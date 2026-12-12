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

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;

namespace {
// The bottom group's whole shape, out to its rule: `rect` with rounded top
// corners. Nothing of the group paints outside it.
QPainterPath zenOutline(const QRectF &rect)
{
    const qreal radius = chrome::zenCorner;
    QPainterPath path;
    path.addRoundedRect(rect.adjusted(0, 0, 0, radius), radius, radius);
    QPainterPath bounds;
    bounds.addRect(rect);
    return path.intersected(bounds);
}

// A rule along three sides of `rect`, open at `open`, with rounded corners
// on the closed side.
QPainterPath openFrame(const QRectF &rect, qreal radius, Qt::Edge open)
{
    QPainterPath path;
    const qreal d = 2 * radius;
    if (open == Qt::BottomEdge) {
        path.moveTo(rect.bottomLeft());
        path.lineTo(rect.left(), rect.top() + radius);
        path.arcTo(rect.left(), rect.top(), d, d, 180, -90);
        path.lineTo(rect.right() - radius, rect.top());
        path.arcTo(rect.right() - d, rect.top(), d, d, 90, -90);
        path.lineTo(rect.bottomRight());
    } else {
        path.moveTo(rect.topLeft());
        path.lineTo(rect.left(), rect.bottom() - radius);
        path.arcTo(rect.left(), rect.bottom() - d, d, d, 180, 90);
        path.lineTo(rect.right() - radius, rect.bottom());
        path.arcTo(rect.right() - d, rect.bottom() - d, d, d, 270, 90);
        path.lineTo(rect.topRight());
    }
    return path;
}

// A widget mask with rounded corners. Zen mode's groups lie over the page,
// and the mask keeps their paper and cells inside the rounded rule. A mask
// has no partial pixels, so it follows a curve a little outside the rule's:
// the rule's smoothed outer edge then blends into paper instead of being cut
// off in steps.
QRegion roundedMask(const QRect &rect, bool top)
{
    const qreal grow = 2, radius = chrome::zenCorner + grow;
    QPainterPath path;
    path.addRoundedRect(
            QRectF(rect).adjusted(-grow, top ? -grow : -radius, grow, top ? radius : grow), radius,
            radius);
    QPainterPath bounds;
    bounds.addRect(rect);
    return QRegion(path.intersected(bounds).toFillPolygon().toPolygon());
}

// Paper over the square corners outside a rounded frame, so a pressed or
// selected cell keeps the rounded shape.
void paintCornerMasks(QPainter &painter, const QRectF &rect, qreal radius, bool top,
                      const QColor &paper)
{
    QPainterPath rounded;
    rounded.addRoundedRect(rect.adjusted(0, top ? 0 : -radius, 0, top ? radius : 0), radius,
                           radius);
    const qreal y = top ? rect.top() : rect.bottom() - radius;
    for (const qreal x : { rect.left(), rect.right() - radius }) {
        QPainterPath corner;
        corner.addRect(QRectF(x, y, radius, radius));
        painter.fillPath(corner.subtracted(rounded), paper);
    }
}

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

// Zen mode's reading stats panel shows one figure under each top cell, a
// number with its units over a caption.
class ZenStatsPanel final : public QWidget
{
public:
    struct Figure
    {
        QVector<QPair<QString, QString>> parts; // Each number with its unit.
        QString caption;
        bool approximate = false;

        bool operator==(const Figure &other) const
        {
            return parts == other.parts && caption == other.caption
                    && approximate == other.approximate;
        }
    };

    explicit ZenStatsPanel(QWidget *parent) : QWidget(parent) { setObjectName("zenStatsPanel"); }

    void setFigures(const QVector<Figure> &next)
    {
        if (figures == next)
            return;
        figures = next;
        setAccessibleName(text());
        update();
    }

    // The figures' text, for checks and accessibility.
    QString text() const
    {
        QStringList out;
        for (const auto &figure : figures) {
            QStringList number;
            for (const auto &part : figure.parts)
                number << part.first + (part.second.isEmpty() ? QString() : " " + part.second);
            out << (figure.approximate ? QStringLiteral("≈ ") : QString()) + number.join(' ') + " "
                            + figure.caption;
        }
        return out.join(", ");
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().color(QPalette::Window));
        painter.setPen(palette().color(QPalette::WindowText));
        const int column = figures.isEmpty() ? 0 : width() / figures.size();
        // Large text or a long value can be wider than a column. All figures
        // then shrink together, so they keep one size.
        auto numberFont = ui::interfaceFont(chrome::zenStatText);
        auto unitFont = ui::interfaceFont(chrome::zenStatUnit);
        auto approximateFont = ui::interfaceFont(chrome::zenStatApproximate);
        auto captionFont = ui::captionFont();
        // Each figure as tokens: the ≈ of an estimate, then each number with
        // its unit in the smaller size.
        const auto tokens = [&](const Figure &figure) {
            QVector<QPair<QString, const QFont *>> out;
            if (figure.approximate)
                out.append({ QStringLiteral("≈"), &approximateFont });
            for (const auto &part : figure.parts) {
                out.append({ part.first, &numberFont });
                if (!part.second.isEmpty())
                    out.append({ part.second, &unitFont });
            }
            return out;
        };
        const int gap = ui::px(6), captionGap = ui::textPx(20), margin = ui::px(12);
        const auto figureWidth = [&](const Figure &figure) {
            const auto parts = tokens(figure);
            int total = 0;
            for (int t = 0; t < parts.size(); ++t)
                total += ui::interfaceTextWidth(parts[t].first, *parts[t].second)
                        + (t + 1 < parts.size() ? gap : 0);
            return total;
        };
        qreal scale = 1;
        for (const auto &figure : figures) {
            const int widest = qMax(figureWidth(figure),
                                    ui::interfaceTextWidth(figure.caption.toUpper(), captionFont));
            if (widest > column - 2 * margin)
                scale = qMin(scale, qreal(column - 2 * margin) / widest);
        }
        if (scale < 1) {
            for (auto *font : { &numberFont, &unitFont, &approximateFont, &captionFont })
                font->setPixelSize(qMax(1, int(font->pixelSize() * scale)));
        }
        const QFontMetrics numbers(numberFont), captions(captionFont);
        const int block = numbers.ascent() + captionGap + captions.height();
        const int baseline = (height() - block) / 2 + numbers.ascent();
        for (int i = 0; i < figures.size(); ++i) {
            const auto &figure = figures[i];
            const auto parts = tokens(figure);
            const int total = figureWidth(figure);
            int x = i * column + (column - total) / 2;
            for (const auto &token : parts) {
                painter.setFont(*token.second);
                painter.drawText(x, baseline, token.first);
                x += ui::interfaceTextWidth(token.first, *token.second) + gap;
            }
            painter.setFont(captionFont);
            painter.drawText(QRect(i * column, baseline + captionGap, column, captions.height()),
                             Qt::AlignHCenter | Qt::AlignTop, figure.caption.toUpper());
        }
    }

private:
    QVector<Figure> figures;
};
} // namespace

ZenViewBase::ZenViewBase(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    hide();
}

void ZenViewBase::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Window));
    ui::paintEdges(painter, rect(), Qt::TopEdge, palette().color(QPalette::WindowText),
                   chrome::heavyRule);
}

void ZenViewBase::place(QSize size, int end, QWidget *lowerEdge)
{
    // The view fills the screen, so no page text shows beside the
    // bottom group. Stack the paper only when it appears: restacking
    // repaints it.
    setGeometry(0, end, size.width(), size.height() - end);
    if (isHidden()) {
        stackUnder(lowerEdge);
        show();
    }
}

ZenFrame::ZenFrame(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    ui::setLook(this, ui::Look().transparent());
}

// How much wider Zen mode's bottom rule is than the regular heavy rule. The
// group's layout adds it outside the tabs.
int ZenFrame::outset()
{
    return qMax(0, int(chrome::zenRule) - int(chrome::heavyRule));
}

bool ZenFrame::setAttached(bool value)
{
    if (attached == value)
        return false;
    attached = value;
    update();
    return true;
}

void ZenFrame::paintBackground(QWidget &bar) const
{
    if (attached) {
        // Square paper under the view's heavy rule, which the frame draws.
        QPainter(&bar).fillRect(bar.rect(), bar.palette().color(QPalette::Window));
        return;
    }
    // The mask leaves the page visible outside the rounded corners.
    QPainter painter(&bar);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillPath(zenOutline(bar.rect()), bar.palette().color(QPalette::Window));
}

void ZenFrame::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    if (attached) {
        // The rule continues the paper's rule below the view. The tabs
        // start below it; dividers close them at both ends, as they
        // separate them.
        const int band = ZenFrame::outset() + int(chrome::heavyRule);
        const int border = ui::metrics::control::border;
        painter.fillRect(0, ZenFrame::outset(), width(), chrome::heavyRule,
                         palette().color(QPalette::WindowText));
        const auto divider = palette().color(QPalette::Mid);
        painter.fillRect(band - border, band, border, height() - band, divider);
        painter.fillRect(width() - band, band, border, height() - band, divider);
        return;
    }
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal rule = chrome::zenRule, radius = chrome::zenCorner;
    const QRectF outer(rect());
    // Paper over each corner square outside the rule's inner curve, so a
    // selected tab keeps the rounded shape. The group's mask clips anything
    // outside the rule.
    const QRectF inner = outer.adjusted(rule, rule, -rule, 0);
    QPainterPath tabs;
    tabs.addRoundedRect(inner.adjusted(0, 0, 0, radius), radius - rule, radius - rule);
    for (const qreal x : { outer.left(), outer.right() - radius }) {
        QPainterPath corner;
        corner.addRect(QRectF(x, outer.top(), radius, radius));
        painter.fillPath(corner.subtracted(tabs), palette().color(QPalette::Window));
    }
    painter.setPen(QPen(palette().color(QPalette::WindowText), rule, Qt::SolidLine, Qt::FlatCap));
    painter.drawPath(openFrame(outer.adjusted(rule / 2, rule / 2, -rule / 2, rule),
                               radius - rule / 2, Qt::BottomEdge));
}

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
    // The cell dividers continue through the stats panel, between its
    // figures. A divider separates the panel from the cells.
    for (int column = 1; column < 3; ++column)
        painter.fillRect(left + column * cell - border, status, border, rules.height() - status,
                         ink);
    const int stats = rules.property("zen_stats_top").toInt();
    if (stats > 0)
        painter.fillRect(left, stats - border, zenWidth, border, ink);
    painter.setPen(
            QPen(rules.palette().color(QPalette::WindowText), rule, Qt::SolidLine, Qt::FlatCap));
    painter.drawPath(openFrame(group.adjusted(rule / 2, -rule, -rule / 2, -rule / 2),
                               chrome::zenCorner - rule / 2, Qt::TopEdge));
}

int BottomNavigation::zenTabCount() const
{
    int count = 0;
    for (auto *tab : tabs)
        count += !tab->isHidden();
    return qMax(1, count);
}

int BottomNavigation::zenCellWidth(int available) const
{
    // The group keeps the usual inset from the screen edges.
    const int room =
            available - 2 * (ZenFrame::outset() + int(chrome::heavyRule) + int(chrome::inset));
    return qMin(int(chrome::zenCellWidth), room / zenTabCount());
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
    if (exitAction->property("reader_arrow_only").toBool()) {
        exitAction->setProperty("reader_arrow_only", false);
        if (auto *title = exitAction->findChild<QWidget *>("readingMenuReturnTitle"))
            title->show();
        exitAction->update();
    }
    if (rules->property("zen_width").toInt()) {
        rules->setProperty("zen_width", 0);
        rules->update();
    }
}

void Navigation::placeZenToolbar(QSize size, const QVector<QWidget *> &actions,
                                 const NavigationState &state)
{
    // The back arrow, reading stats and Settings in a centered group, below a
    // status line with the Zen mark, the clock and a low battery. The other
    // actions are tabs in the bottom group, or hidden. Like the bottom group,
    // it keeps the usual inset from the screen edges.
    const int cell = qMin(int(chrome::zenTopCellWidth),
                          (size.width() - 2 * (int(chrome::zenRule) + int(chrome::inset))) / 3);
    const int groupWidth = 3 * cell, left = (size.width() - groupWidth) / 2;
    for (auto *action : actions)
        if (action && action != settings)
            action->hide();
    settings->setFixedWidth(cell);
    settings->setGeometry(left + 2 * cell, statusHeight(), cell, chrome::actionHeight);
    // The arrow alone. Its accessible name stays Exit Kobalt or Library.
    if (auto *title = exitAction->findChild<QWidget *>("readingMenuReturnTitle"))
        title->hide();
    exitAction->setProperty("reader_arrow_only", true);
    exitAction->setGeometry(left, statusHeight(), cell, chrome::actionHeight);
    if (exitAction->property("reader_return_divider").toBool()) {
        exitAction->setProperty("reader_return_divider", false);
        exitAction->update();
    }
    zenStatsButton->setChecked(zenStatsShown);
    zenStatsButton->setGeometry(left + cell, statusHeight(), cell, chrome::actionHeight);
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
