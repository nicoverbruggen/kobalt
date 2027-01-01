#include "support/percentage_text.h"
#include "support/reading_density.h"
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
#include "menu_progress_strip.h"
#include "zen_frame.h"
#include "zen_stats_panel.h"
#include "zen_view_base.h"

namespace kobalt {
void ToolbarComposition::prepareAction(ui::Button &button)
{
    // The host keeps square buttons until the next Reader attaches the toolbar.
    button.setPaintMode(ui::ButtonPaintMode::ToolbarSquare);
    button.setFixedSize(ui::metrics::control::toolbarButtonSize,
                        ui::metrics::control::toolbarButtonSize);
    ui::setLook(&button, ui::Look().bare());
}

void ToolbarComposition::setBookmarks(const QString &title, bool bookmarksShown)
{
    if (bookmarks->accessibleName() != title) {
        bookmarks->setAccessibleName(title);
        bookmarks->setToolTip(title);
        // Change only the icon. ui::iconAction would also reset the toolbar
        // button to the outlined action style.
        bookmarks->setIconConfiguration(
                { bookmarksShown ? ui::ControlIcon::Bookmark : ui::ControlIcon::Note,
                  ui::IconRendition::Action });
    }
}

void ToolbarComposition::showActions(bool settingsOpen, bool zen, bool showAnnotate,
                                     bool showBookmarks, bool showFormattingWarning,
                                     bool showMemoryWarning)
{
    if (exitAction)
        exitAction->setVisible(!settingsOpen);
    if (settings)
        settings->setVisible(!settingsOpen);
    // Zen mode moves Search, Annotate and Bookmarks to the bottom tabs.
    const bool visible = !settingsOpen && !zen;
    search->setVisible(visible);
    annotate->setVisible(visible && showAnnotate);
    bookmarks->setVisible(visible && showBookmarks);
    formattingWarning->setVisible(visible && showFormattingWarning);
    memoryLimitWarning->setVisible(visible && showMemoryWarning);
}
} // namespace kobalt

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;

namespace {
constexpr ui::Px toolbarBorder = chrome::heavyRule;
constexpr ui::Px recentWidth{ 130 };

class RecentBooksButton final : public ui::CellButton
{
public:
    explicit RecentBooksButton(QWidget *parent)
        : CellButton(ui::ControlIcon::Books, parent,
                     ui::iconPx(ui::metrics::control::iconSize.design()))
    {
        setCheckable(true);
        setProperty("themed_icon", true);
        setAccessibleName(strings::get("reader.recent_books"));
        setToolTip(accessibleName());
        connect(this, &QPushButton::toggled, this, [this](bool open) {
            setAccessibleName(open ? strings::get("reader.close_recent_books")
                                   : strings::get("reader.recent_books"));
        });
    }

private:
    void paintEvent(QPaintEvent *) override
    {
        paintCell(true, -ui::iconPx(17), ui::IconRendition::Action);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool active = isEnabled() && (isDown() || isChecked());
        const auto ink = active ? palette().color(QPalette::Window) : ui::labelInk(this);
        painter.setPen(QPen(ink, ui::iconPx(3), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const QPointF center(width() / 2.0 + ui::iconPx(23), height() / 2.0 - ui::iconPx(2));
        const int half = ui::iconPx(8);
        const qreal tip = isChecked() ? -half / 2.0 : half / 2.0;
        painter.drawPolyline(QPolygonF({ center + QPointF(-half, -tip), center + QPointF(0, tip),
                                         center + QPointF(half, -tip) }));
    }
};

class ToolbarRules final : public QWidget
{
public:
    void setDividers(const QVector<int> &edges)
    {
        if (dividers == edges)
            return;
        dividers = edges;
        update();
    }

    explicit ToolbarRules(QWidget *parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        ui::setLook(this, ui::Look().transparent());
    }

private:
    QVector<int> dividers;

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const int status = property("status_height").toInt();
        const int zenWidth = property("zen_width").toInt();
        if (zenWidth > 0) {
            paintZenToolbarRules(painter, *this, status, zenWidth);
            return;
        }
        const int border = ui::metrics::control::border;
        const auto ink = palette().color(QPalette::Mid);
        if (status)
            painter.fillRect(0, status - border, width(), border, ink);
        for (const int x : dividers)
            painter.fillRect(x - border, status, border, height() - status, ink);
        ui::paintEdges(painter, rect(), Qt::BottomEdge, palette().color(QPalette::WindowText),
                       toolbarBorder);
    }
};

class ReadingRule final : public QWidget
{
public:
    explicit ReadingRule(QWidget *parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        ui::setLook(this, ui::Look().transparent());
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        ui::paintEdges(painter, rect(), Qt::TopEdge, palette().color(QPalette::WindowText),
                       height());
    }
};

} // namespace

Navigation::Navigation(QWidget *parent, const ToolbarComposition &controls)
    : bar(new BottomNavigation(parent)),
      toolbar(controls.panel),
      toolbarRows(controls.rows),
      exitAction(controls.exitAction),
      settings(controls.settings),
      bookmarks(controls.bookmarks),
      annotate(controls.annotate),
      sync(controls.sync),
      actions{ controls.settings,
               controls.bookmarks,
               controls.annotate,
               controls.search,
               controls.sync,
               controls.formattingWarning,
               controls.memoryLimitWarning },
      clock(controls.clock),
      session(controls.session),
      battery(controls.battery),
      bluetooth(controls.bluetooth),
      wifi(controls.wifi)
{
    zenViewBase = new ZenViewBase(parent);
    zenViewBase->setObjectName("zenViewBase");
    upperEdge = new ReadingRule(parent);
    upperEdge->setObjectName("navigationUpperEdge");
    lowerEdge = new ReadingRule(parent);
    lowerEdge->setObjectName("navigationLowerEdge");
    progressStrip = new MenuProgressStrip(parent);
    toolbar->setEdges({});
    toolbarRows->setEnabled(false);
    rules = new ToolbarRules(toolbar);
    rules->lower();
    recent = new RecentBooksButton(toolbar);
    recent->setObjectName("readingMenuRecentBooks");
    recent->hide();
    buildZenToolbar();
    sessionLook = ui::ownLook(session);
    ui::setTreeLook(session, ui::looks::font(chrome::countText).slanted());
    for (auto *button : actions) {
        ui::setLook(button, ui::Look().unedged().padded(0));
        button->setFixedSize(chrome::cellWidth, chrome::actionHeight);
        button->setPaintMode(ui::ButtonPaintMode::ToolbarCell);
    }
    bar->activated = [this](NavigationDestination destination) {
        if (activated)
            activated(destination);
    };
    bar->returnRequested = [this] {
        if (returnRequested)
            returnRequested();
    };
    bar->stayRequested = [this] {
        if (stayRequested)
            stayRequested();
    };
}

void Navigation::moveTo(QWidget *parent)
{
    bar->setParent(parent);
    zenViewBase->setParent(parent);
    upperEdge->setParent(parent);
    lowerEdge->setParent(parent);
    progressStrip->setParent(parent);
}

void Navigation::clearBook()
{
    // Keep the widget connections. configureNavigation supplies new book callbacks.
    activated = {};
    returnRequested = {};
    stayRequested = {};
    zenStatsToggled = {};
    scrubber = nullptr;
    safe = {};
    splitTop = 0;
    hideRadios = zenTop = zenStatsShown = inlineStatus = splitToolbar = false;
    bar->clearBook();
    upperEdge->hide();
    lowerEdge->hide();
    rules->hide();
    zenViewBase->hide();
    resetZenToolbar();
    zenStatsButton->setChecked(false);
    zenStatsButton->setDown(false);
    zenStatsPanel->setFigures({});
    recent->hide();
    recent->setChecked(false);
    recent->setDown(false);
    progressStrip->hide();
    progressStrip->setPosition({}, -1, 0, {}, 0);
}

Navigation::~Navigation()
{
    delete bar;
    delete zenMark;
    delete recent;
    delete zenStatsButton;
    delete zenStatsPanel;
    delete rules;
    delete upperEdge;
    delete lowerEdge;
    delete progressStrip;
    delete zenViewBase;
    for (auto *button : actions)
        ToolbarComposition::prepareAction(*button);
    ui::setLook(session, sessionLook);
    toolbar->setEdges(Qt::BottomEdge);
    toolbarRows->setEnabled(true);
    toolbarRows->invalidate();
}

QRect Navigation::panelBounds(QSize size, int height) const
{
    return QRect(0, contentBottom(size) - height, size.width(), height);
}

int Navigation::navigationTop() const
{
    return progressStrip->isHidden() ? bar->y() : progressStrip->y();
}

void Navigation::stackPanel(QWidget *panel) const
{
    // Keep the header rule in place when a bottom panel opens. Raising the
    // rule again would repaint unchanged toolbar pixels beneath it.
    panel->stackUnder(upperEdge);
}

void Navigation::updateStatusLayout(QSize size, bool recentBooks)
{
    inlineStatus = isShortHeight(size.height(), ui::density());
    splitToolbar = false;
    splitLeft = splitRight = 0;
    compactStatus = false;
    if (!recentBooks || zenTop)
        return;
    // On a short screen the status indicators share the row with the
    // buttons. Reserve room for the widest clock before deciding to split.
    int required = int(recentWidth) + int(chrome::cellWidth);
    for (auto *action : actions)
        if (!action->isHidden())
            required += chrome::cellWidth;
    if (inlineStatus && statusVisible) {
        const int gap = ui::metrics::panel::bluetoothGap;
        required += qMax(0, exitAction->sizeHint().width() - int(chrome::cellWidth))
                + 2 * int(chrome::inset) + ui::textPx(160) + gap
                + int(ui::metrics::panel::batteryWidth);
        if (bluetooth)
            required += bluetooth->width() + gap;
        if (wifi)
            required += wifi->width() + gap;
    }
    splitToolbar = isNarrowWidth(size.width(), ui::density()) || required > size.width();
    splitTop = safe.top;
    if (!splitToolbar || size.width() >= size.height()
        || !isNarrowWidth(size.width(), ui::density()) || safe.cutoutLeft < 0
        || safe.cutoutRight > size.width() || safe.cutoutRight <= safe.cutoutLeft || safe.top <= 0)
        return;

    const int gap = ui::metrics::panel::bluetoothGap;
    const int inset = chrome::inset;
    const int row = chrome::actionHeight;
    // Keep the second row below the cutout and the first row clear of rounded corners.
    const int top = qMax(safe.top + gap - row, 0);
    if (top >= safe.top || cornerInset(safe.cornerRadius, top + row / 4) > inset)
        return;

    // Reserve the counting hourglass even when pagination has finished.
    const int icon = ui::metrics::panel::bluetoothIconSize;
    const int left = exitAction->sizeHint().width() + inset + icon + gap;
    int right = inset + int(ui::metrics::panel::batteryWidth) + gap;
    if (bluetooth && radioShown(bluetooth->active()))
        right += qMax(icon, bluetooth->width()) + gap;
    if (wifi && radioShown(wifi->active()))
        right += qMax(icon, wifi->width()) + gap;
    const int before = safe.cutoutLeft;
    const int after = size.width() - safe.cutoutRight;
    if (before < left || after < right) {
        if (after >= left + right)
            splitLeft = safe.cutoutRight;
        else if (before >= left + right)
            splitRight = size.width() - before;
        else {
            // A wide notch leaves one cell for Back. Put the hourglass beside the battery.
            const int compactRight = right - int(ui::metrics::panel::batteryWidth)
                    + int(ui::metrics::panel::batteryIconSize) + icon + gap;
            if (before < int(chrome::cellWidth) + gap || after < compactRight)
                return;
            compactStatus = true;
        }
    }
    splitTop = top;
}

void Navigation::placeStandardToolbar(QSize size)
{
    // Undo Zen mode's top group first, so the exit caption counts below.
    resetZenToolbar();
    clock->setVisible(statusVisible && !splitToolbar);
    updateBatteryVisibility();
    int rightActions = 0;
    for (auto *action : actions)
        if (!action->isHidden())
            ++rightActions;
    // A large interface scale can leave too little room for the exit caption.
    // The arrow then keeps a cell of its own, as each action does.
    // When the caption nearly reaches the actions, the exit action meets them,
    // so its divider and theirs draw as one line.
    const bool showRecent = !recent->isHidden();
    const int booksWidth = showRecent && !splitToolbar ? int(recentWidth) : 0;
    const int firstTop = splitToolbar ? splitTop : statusHeight();
    const int actionsTop = splitToolbar ? firstTop + int(chrome::actionHeight) : firstTop;
    int available = size.width() - booksWidth - splitLeft - splitRight;
    if (!splitToolbar) {
        available -= rightActions * chrome::cellWidth;
    } else if (statusVisible) {
        available -= battery->width() + 2 * int(chrome::inset);
        const int gap = ui::metrics::panel::bluetoothGap;
        if (bluetooth && radioShown(bluetooth->active()))
            available -= bluetooth->width() + gap;
        if (wifi && radioShown(wifi->active()))
            available -= wifi->width() + gap;
    }
    const int exitWidth = exitAction->sizeHint().width();
    const int exitCell = compactStatus || exitWidth > available ? int(chrome::cellWidth)
            : !splitToolbar && available - exitWidth < chrome::cellWidth / 2 ? available
                                                                             : exitWidth;
    // A narrow gap should not look like an empty toolbar cell.
    exitAction->setDivider(showRecent || available - exitCell >= int(chrome::cellWidth));
    const int recentRight = splitLeft + exitCell + booksWidth;
    if (splitToolbar) {
        recent->setRule({});
    } else if (showRecent) {
        recent->setGeometry(exitCell, firstTop, booksWidth, chrome::actionHeight);
        recent->setRule(available > exitCell ? ui::Edges(Qt::RightEdge) : ui::Edges{});
    }
    // The status line keeps its proportions as large text enlarges it. It
    // sits at the bottom of a taller camera band, or inside the action row.
    const int statusTop = inlineStatus || splitToolbar
            ? firstTop + (int(chrome::actionHeight) - int(ui::metrics::panel::statusHeight)) / 2
            : statusHeight() - (statusVisible ? int(ui::metrics::chrome::statusHeight) : 0)
                    + ui::textPx(10);
    const int statusLeft = (inlineStatus || splitToolbar ? recentRight : 0) + int(chrome::inset);
    const int statusRight = size.width() - splitRight
            - (inlineStatus && !splitToolbar ? rightActions * int(chrome::cellWidth) : 0)
            - chrome::inset;
    // The final width at once: a full width first, then the text width, would
    // repaint the toolbar on every update.
    clock->setGeometry(statusLeft, statusTop, qMin(ui::textPx(160), clock->sizeHint().width()),
                       ui::metrics::panel::statusHeight);
    battery->move(statusRight - battery->width(), statusTop);
    const int statusGap = ui::metrics::panel::bluetoothGap;
    QWidget *previousStatus = nullptr;
    const auto placeStatus = [&](QWidget *indicator) {
        const int x = previousStatus ? previousStatus->x() - statusGap - indicator->width()
                                     : battery->x() - statusGap
                        - (int(ui::metrics::panel::bluetoothIconSize) + indicator->width()) / 2;
        indicator->move(x, statusTop);
        previousStatus = indicator;
    };
    const auto placeRadio = [&](QWidget *indicator, bool on) {
        indicator->setVisible(statusVisible && radioShown(on));
        if (radioShown(on))
            placeStatus(indicator);
    };
    if (bluetooth)
        placeRadio(bluetooth, bluetooth->active());
    if (wifi)
        placeRadio(wifi, wifi->active());
    updateSessionGeometry();
    QVector<int> dividers;
    int actionRight = size.width();
    const int cells = rightActions + (splitToolbar ? 1 : 0);
    const auto placeCell = [&](ui::Button *action) {
        const int right = actionRight;
        // Divide at cumulative boundaries so the last cell ends at the edge.
        actionRight = splitToolbar ? (cells - 1 - int(dividers.size())) * size.width() / cells
                                   : right - int(chrome::cellWidth);
        dividers.append(actionRight);
        if (action != recent && action->width() != right - actionRight)
            action->setFixedWidth(right - actionRight);
        action->setGeometry(actionRight, actionsTop, right - actionRight, chrome::actionHeight);
    };
    for (auto *action : actions) {
        if (!action->isHidden())
            placeCell(action);
        if (splitToolbar && action == sync)
            placeCell(recent);
    }
    exitAction->setGeometry(splitLeft, firstTop, exitCell, chrome::actionHeight);
    static_cast<ToolbarRules *>(rules)->setDividers(dividers);
}

void Navigation::update(QSize size, const NavigationState &state)
{
    // Settings is built on first use, so the panel can still be missing.
    const bool settingsOpen = state.settings && state.settings->isVisible();
    hideRadios = settingsOpen && !state.radiosInSettings;
    // Zen mode's top group belongs to the reading menu alone. Chapters,
    // Bookmarks, Search and Settings keep the regular top bar.
    zenTop = state.zen && !state.chaptersOpen && !settingsOpen && !state.searchOpen;
    zenStatsShown = zenTop && state.zenStats;
    const bool progressShown = state.visible && state.bookProgress >= 0;
    const bool showRecent =
            state.recentBooks && !settingsOpen && !state.searchOpen && !state.chaptersOpen;
    updateStatusLayout(size, showRecent);
    battery->setFixedWidth(compactStatus ? int(ui::metrics::panel::batteryIconSize)
                                         : int(ui::metrics::panel::batteryWidth));
    toolbar->setGeometry(0, 0, size.width(), toolbarHeight());
    rules->setProperty("status_height",
                       splitToolbar ? splitTop + int(chrome::actionHeight) : statusHeight());
    rules->setGeometry(toolbar->rect());
    rules->show();
    rules->raise();
    recent->setVisible(showRecent);
    if (zenTop)
        placeZenToolbar(size, state);
    else
        placeStandardToolbar(size);
    const bool scrubberShown = scrubber
            && (state.scrubberVisible || state.active == int(NavigationDestination::Seek)
                || scrubber->hasActions())
            && state.visible
            && (state.active < 0 || state.active == int(NavigationDestination::Seek))
            && !state.chaptersOpen && !settingsOpen && !state.appearance->isVisible()
            && !(state.stats && state.stats->isVisible()) && !state.light->isVisible();
    const bool statsOpen = state.active == int(NavigationDestination::Stats);
    bar->setReturnLabel(!scrubber || statsOpen ? state.returnLabel : QString(), state.returnNote,
                        statsOpen && size.width() > size.height(), state.compactReturnLabel,
                        state.returnChapter);
    bar->setZen(state.zen, state.showAnnotate, state.bookmarksEnabled, state.annotating,
                state.bookmarksOpen, annotate->isEnabled(), bookmarks->isEnabled(),
                state.annotationsOnly);
    // Under Chapters and Bookmarks the Zen tabs attach to the view.
    const bool zenView = state.zen && state.chaptersOpen && !settingsOpen;
    bar->setZenAttached(zenView);
    const int height = bar->navigationHeight();
    if (state.zen) {
        placeZenBar(size, height, zenView);
    } else {
        bar->setGeometry(0, size.height() - safe.bottom - height, size.width(), height);
        if (!bar->mask().isEmpty())
            bar->clearMask();
    }
    bar->setVisible(state.visible && !settingsOpen);
    bar->setProgressAttached(progressShown);
    const bool actionsAttached = progressShown && scrubberShown && scrubber->hasActions();
    const int actionHeight = actionsAttached ? scrubber->attachedActionsHeight() : 0;
    if (progressShown) {
        progressStrip->setPosition(state.bookPageLabel, state.bookProgress, state.bookFraction,
                                   state.chapterTicks, actionHeight);
        const int stripHeight = progressStrip->stripHeight();
        progressStrip->setGeometry(0, bar->y() - stripHeight, size.width(), stripHeight);
        if (progressStrip->isHidden()) {
            progressStrip->stackUnder(upperEdge);
            progressStrip->show();
        }
    } else {
        progressStrip->hide();
    }
    if (scrubber) {
        const int actionsBottom =
                navigationTop() + (actionsAttached ? progressStrip->actionsBottom() : 0);
        scrubber->setBarVisible(state.scrubberVisible);
        scrubber->setActionsAttached(actionsAttached);
        scrubber->setGeometry(0, toolbarHeight(), size.width(),
                              qMax(1, actionsBottom - toolbarHeight()));
        scrubber->setVisible(scrubberShown);
        if (scrubberShown)
            scrubber->stackUnder(upperEdge);
        if (actionsAttached)
            progressStrip->stackUnder(scrubber);
    }
    if (!state.visible) {
        upperEdge->hide();
        lowerEdge->hide();
        zenViewBase->hide();
        return;
    }
    bar->setLightTab(state.lightAvailable);
    bar->setDefaultView(state.defaultView, state.navigateEnabled, state.statsEnabled);
    bar->setLabelsHidden(state.hideTabLabels);
    if (state.appearance->isVisible())
        state.appearance->setGeometry(panelBounds(size, state.appearance->height()));
    if (state.stats && state.stats->isVisible()) {
        state.stats->setAvailableHeight(bar->y() - toolbarHeight());
        state.stats->setGeometry(0, bar->y() - state.stats->height(), size.width(),
                                 state.stats->height());
    }
    // Chapters covers the header's action row with its own bar; the status strip stays.
    if (state.chaptersOpen) {
        // In Zen mode the view ends on the attached tabs' heavy rule, as it
        // ends on the regular bar's rule.
        state.chapters->setGeometry(0, statusHeight(), size.width(),
                                    bar->y() + (zenView ? ZenFrame::outset() : 0) - statusHeight());
    }
    bar->select(state.active, state.enabled, state.lightAvailable);
    int top = toolbarHeight(), bottom = bar->y();
    if (settingsOpen)
        top = state.settings->geometry().bottom() + 1;
    for (auto *panel : { state.appearance, static_cast<QWidget *>(state.stats), state.light })
        if (panel && panel->isVisible())
            bottom = qMin(bottom, panel->y());
    const bool attachedScrubber = scrubberShown && state.scrubberVisible;
    bar->setPanelOpen(bottom < bar->y() || attachedScrubber);
    // Zen mode's groups draw their own rules. Under Chapters and Bookmarks the
    // paper below the view draws the heavy rule above the attached tabs. Each
    // rule gets its final state once: showing and hiding it again repaints it,
    // also under Settings, which covers both rules.
    if (!state.chaptersOpen && !state.zen && !settingsOpen) {
        upperEdge->setGeometry(0, top - ui::px(2), size.width(), ui::px(2));
        upperEdge->show();
        lowerEdge->setGeometry(0, bottom, size.width(),
                               attachedScrubber ? int(ui::metrics::control::border)
                                                : int(toolbarBorder));
        lowerEdge->setVisible(!progressShown);
    } else {
        upperEdge->hide();
        lowerEdge->hide();
    }
    // Keep the bar below the font picker even while the picker is hidden.
    // Opening or closing it then leaves the header rule's order unchanged.
    if (!state.chaptersOpen) {
        if (state.chapters)
            bar->stackUnder(state.chapters);
    } else {
        bar->raise();
    }
    // Keep the same stacking order on replay. Raising each rule in turn
    // invalidates its pixels even when no panel or rule has changed.
    lowerEdge->stackUnder(bar);
    upperEdge->stackUnder(lowerEdge);
    if (state.chaptersOpen) {
        state.chapters->stackUnder(upperEdge);
    }
    if (zenView) {
        zenViewBase->place(size, bar->y() + ZenFrame::outset(), lowerEdge);
    } else {
        zenViewBase->hide();
    }
}

void Navigation::updateBatteryVisibility()
{
    const int level = battery->level();
    battery->setVisible(statusVisible && (!zenTop || (level >= 0 && level <= 20)));
}

void Navigation::updateSessionGeometry()
{
    clock->resize(qMin(ui::textPx(160), clock->sizeHint().width()), clock->height());
    int right = battery->x();
    if (bluetooth && radioShown(bluetooth->active()))
        right = qMin(right, bluetooth->x());
    if (wifi && radioShown(wifi->active()))
        right = qMin(right, wifi->x());
    const int gap = ui::metrics::panel::bluetoothGap;
    right = qMax(0, right - gap);
    const int left = compactStatus
            ? right - int(ui::metrics::panel::bluetoothIconSize)
            : qMin(right, splitToolbar ? clock->x() : clock->geometry().right() + 1 + gap);
    // Center the session in the gap after the time text, without reserving
    // the clock's unused width or moving the status icons.
    session->setGeometry(left, clock->y(), right - left, ui::metrics::panel::statusHeight);
}
} // namespace kobalt::reader
