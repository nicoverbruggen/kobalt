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
#include "menu_progress_strip.h"
#include "zen_frame.h"
#include "zen_view_base.h"

namespace kobalt {
void ToolbarButtons::setChapter(const QString &title)
{
    chapter->setText(title);
    chapter->setAccessibleName(strings::get("reader.contents_detail").arg(title));
}

void ToolbarButtons::setAvailability(bool busy, bool applying, bool lightAvailable)
{
    light->setEnabled(lightAvailable && !busy && !applying);
    typography->setEnabled(!busy);
    layout->setEnabled(!busy);
    // Settings can wait for an opening preview. Its handler ignores taps during application.
    settings->setEnabled(!busy || applying);
    graph->setEnabled(!busy && !applying);
}

void ToolbarButtons::setSelection(bool lightOpen, bool settingsOpen, bool appearanceOpen,
                                  bool typographyOpen, bool graphOpen)
{
    light->setChecked(lightOpen);
    typography->setChecked(!settingsOpen && appearanceOpen && typographyOpen);
    layout->setChecked(!settingsOpen && appearanceOpen && !typographyOpen);
    settings->setChecked(settingsOpen);
    graph->setChecked(graphOpen);
}

void ToolbarComposition::setBookmarks(const QString &title, bool bookmarksShown)
{
    if (bookmarks->accessibleName() != title) {
        bookmarks->setAccessibleName(title);
        bookmarks->setToolTip(title);
        // Change only the icon. ui::iconAction would also reset the toolbar
        // button to the outlined action style.
        if (auto *button = dynamic_cast<ui::Button *>(bookmarks))
            button->setIconConfiguration(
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

class ToolbarRules final : public QWidget
{
public:
    explicit ToolbarRules(QWidget *parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        ui::setLook(this, ui::Look().transparent());
    }

protected:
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
        for (int cell = 1; cell <= property("right_actions").toInt(); ++cell) {
            painter.fillRect(width() - cell * chrome::cellWidth - border, status, border,
                             height() - status, ink);
        }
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
      clock(controls.clock),
      session(controls.session),
      battery(controls.battery),
      bluetooth(controls.bluetooth),
      wifi(controls.wifi),
      formattingWarning(controls.formattingWarning),
      memoryLimitWarning(controls.memoryLimitWarning),
      search(controls.search),
      sync(controls.sync)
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
    buildZenToolbar();
    sessionLook = ui::ownLook(session);
    settingsLook = ui::ownLook(settings);
    bookmarksLook = ui::ownLook(bookmarks);
    ui::setTreeLook(session, ui::looks::font(chrome::countText).slanted());
    ui::setLook(settings, ui::Look().unedged().padded(0));
    settings->setFixedSize(chrome::cellWidth, chrome::actionHeight);
    if (auto *button = dynamic_cast<ui::Button *>(settings)) {
        settingsPaint = button->paintMode();
        button->setPaintMode(ui::ButtonPaintMode::ToolbarCell);
    }
    ui::setLook(bookmarks, ui::Look().unedged().padded(0));
    bookmarks->setFixedSize(chrome::cellWidth, chrome::actionHeight);
    if (auto *button = dynamic_cast<ui::Button *>(bookmarks)) {
        bookmarksPaint = button->paintMode();
        button->setPaintMode(ui::ButtonPaintMode::ToolbarCell);
    }
    if (search) {
        searchLook = ui::ownLook(search);
        ui::setLook(search, ui::Look().unedged().padded(0));
        search->setFixedSize(chrome::cellWidth, chrome::actionHeight);
        if (auto *button = dynamic_cast<ui::Button *>(search)) {
            searchPaint = button->paintMode();
            button->setPaintMode(ui::ButtonPaintMode::ToolbarCell);
        }
    }
    if (sync) {
        syncLook = ui::ownLook(sync);
        ui::setLook(sync, ui::Look().unedged().padded(0));
        sync->setFixedSize(chrome::cellWidth, chrome::actionHeight);
        if (auto *button = dynamic_cast<ui::Button *>(sync)) {
            syncPaint = button->paintMode();
            button->setPaintMode(ui::ButtonPaintMode::ToolbarCell);
        }
    }
    if (annotate) {
        annotateLook = ui::ownLook(annotate);
        ui::setLook(annotate, ui::Look().unedged().padded(0));
        annotate->setFixedSize(chrome::cellWidth, chrome::actionHeight);
        if (auto *button = dynamic_cast<ui::Button *>(annotate)) {
            annotatePaint = button->paintMode();
            button->setPaintMode(ui::ButtonPaintMode::ToolbarCell);
        }
    }
    if (formattingWarning) {
        formattingWarningLook = ui::ownLook(formattingWarning);
        formattingWarning->setFixedSize(chrome::cellWidth, chrome::actionHeight);
        ui::setLook(formattingWarning, ui::Look().unedged().padded(0));
        if (auto *button = dynamic_cast<ui::Button *>(formattingWarning)) {
            formattingWarningPaint = button->paintMode();
            button->setPaintMode(ui::ButtonPaintMode::ToolbarCell);
        }
    }
    if (memoryLimitWarning) {
        memoryLimitWarningLook = ui::ownLook(memoryLimitWarning);
        memoryLimitWarning->setFixedSize(chrome::cellWidth, chrome::actionHeight);
        ui::setLook(memoryLimitWarning, ui::Look().unedged().padded(0));
        if (auto *button = dynamic_cast<ui::Button *>(memoryLimitWarning)) {
            memoryLimitWarningPaint = button->paintMode();
            button->setPaintMode(ui::ButtonPaintMode::ToolbarCell);
        }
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

Navigation::~Navigation()
{
    delete bar;
    delete zenMark;
    delete zenStatsButton;
    delete zenStatsPanel;
    delete rules;
    delete upperEdge;
    delete lowerEdge;
    delete progressStrip;
    delete zenViewBase;
    if (auto *button = dynamic_cast<ui::Button *>(settings))
        button->setPaintMode(settingsPaint);
    if (auto *button = dynamic_cast<ui::Button *>(bookmarks))
        button->setPaintMode(bookmarksPaint);
    if (formattingWarning) {
        if (auto *button = dynamic_cast<ui::Button *>(formattingWarning)) {
            button->setPaintMode(formattingWarningPaint);
        }
        ui::setLook(formattingWarning, formattingWarningLook);
        formattingWarning->setFixedSize(ui::metrics::control::toolbarButtonSize,
                                        ui::metrics::control::toolbarButtonSize);
    }
    if (memoryLimitWarning) {
        if (auto *button = dynamic_cast<ui::Button *>(memoryLimitWarning)) {
            button->setPaintMode(memoryLimitWarningPaint);
        }
        ui::setLook(memoryLimitWarning, memoryLimitWarningLook);
        memoryLimitWarning->setFixedSize(ui::metrics::control::toolbarButtonSize,
                                         ui::metrics::control::toolbarButtonSize);
    }
    if (annotate) {
        ui::setLook(annotate, annotateLook);
        annotate->setFixedSize(ui::metrics::control::toolbarButtonSize,
                               ui::metrics::control::toolbarButtonSize);
        if (auto *button = dynamic_cast<ui::Button *>(annotate)) {
            button->setPaintMode(annotatePaint);
        }
    }
    if (search) {
        ui::setLook(search, searchLook);
        search->setFixedSize(ui::metrics::control::toolbarButtonSize,
                             ui::metrics::control::toolbarButtonSize);
        if (auto *button = dynamic_cast<ui::Button *>(search)) {
            button->setPaintMode(searchPaint);
        }
    }
    ui::setLook(session, sessionLook);
    if (sync) {
        ui::setLook(sync, syncLook);
        sync->setFixedSize(ui::metrics::control::toolbarButtonSize,
                           ui::metrics::control::toolbarButtonSize);
        if (auto *button = dynamic_cast<ui::Button *>(sync))
            button->setPaintMode(syncPaint);
    }
    ui::setLook(settings, settingsLook);
    ui::setLook(bookmarks, bookmarksLook);
    settings->setFixedSize(ui::metrics::control::toolbarButtonSize,
                           ui::metrics::control::toolbarButtonSize);
    bookmarks->setFixedSize(ui::metrics::control::toolbarButtonSize,
                            ui::metrics::control::toolbarButtonSize);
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

void Navigation::placeStandardToolbar(QSize size, const QVector<QWidget *> &actions)
{
    // Undo Zen mode's top group first, so the exit caption counts below.
    resetZenToolbar();
    clock->setVisible(statusVisible);
    updateBatteryVisibility();
    settings->setFixedWidth(chrome::cellWidth);
    int rightActions = 0;
    for (auto *action : actions)
        if (action && !action->isHidden())
            ++rightActions;
    // A large interface scale can leave too little room for the exit caption.
    // The arrow then keeps a cell of its own, as each action does.
    // When the caption nearly reaches the actions, the exit action meets them,
    // so its divider and theirs draw as one line.
    const int exitWidth = exitAction->sizeHint().width();
    const int exitRoom = size.width() - rightActions * chrome::cellWidth;
    const int exitCell = exitWidth > exitRoom              ? int(chrome::cellWidth)
            : exitRoom - exitWidth < chrome::cellWidth / 2 ? exitRoom
                                                           : exitWidth;
    // A narrow gap should not look like an empty toolbar cell.
    exitAction->setDivider(exitRoom - exitCell >= int(chrome::cellWidth));
    // The status line keeps its proportions as large text enlarges it. It
    // sits at the bottom of a taller camera band, or inside the action row.
    const int statusTop = inlineStatus ? statusHeight()
                    + (int(chrome::actionHeight) - int(ui::metrics::panel::statusHeight)) / 2
                                       : statusHeight()
                    - (statusVisible ? int(ui::metrics::chrome::statusHeight) : 0) + ui::textPx(10);
    const int statusLeft = inlineStatus ? exitCell + int(chrome::inset) : int(chrome::inset);
    const int statusRight = size.width()
            - (inlineStatus ? rightActions * int(chrome::cellWidth) : 0) - chrome::inset;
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
    int actionRight = size.width();
    for (auto *action : actions) {
        if (!action || action->isHidden())
            continue;
        actionRight -= chrome::cellWidth;
        action->setGeometry(actionRight, statusHeight(), chrome::cellWidth, chrome::actionHeight);
    }
    exitAction->setGeometry(0, statusHeight(), exitCell, chrome::actionHeight);
    if (rules->property("right_actions").toInt() != rightActions) {
        rules->setProperty("right_actions", rightActions);
        rules->update();
    }
}

void Navigation::update(QSize size, const NavigationState &state)
{
    // Settings is built on first use, so the panel can still be missing.
    settingsOpen = state.settings && state.settings->isVisible();
    // Zen mode's top group belongs to the reading menu alone. Chapters,
    // Bookmarks, Search and Settings keep the regular top bar.
    zenTop = state.zen && !state.chaptersOpen && !settingsOpen && !state.searchOpen;
    zenStatsShown = zenTop && state.zenStats;
    const bool progressShown = state.visible && state.bookProgress >= 0;
    state.footer->hide();
    toolbar->setGeometry(0, 0, size.width(), toolbarHeight());
    rules->setProperty("status_height", statusHeight());
    rules->setGeometry(toolbar->rect());
    rules->show();
    rules->raise();
    const QVector<QWidget *> actions{ settings, bookmarks,         annotate,          search,
                                      sync,     formattingWarning, memoryLimitWarning };
    if (zenTop)
        placeZenToolbar(size, actions, state);
    else
        placeStandardToolbar(size, actions);
    for (auto *action : state.topActions)
        action->hide();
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
                state.bookmarksOpen, annotate && annotate->isEnabled(),
                bookmarks && bookmarks->isEnabled(), state.annotationsOnly);
    // Under Chapters and Bookmarks the Zen tabs attach to the view.
    const bool zenView = state.zen && state.chaptersOpen && !settingsOpen;
    bar->setZenAttached(zenView);
    const int height = bar->navigationHeight();
    if (state.zen) {
        placeZenBar(size, height, zenView);
    } else {
        bar->setGeometry(0, size.height() - safeBottom - height, size.width(), height);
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
    const int left = qMin(right, clock->geometry().right() + 1 + gap);
    // Center the session in the gap after the time text, without reserving
    // the clock's unused width or moving the status icons.
    session->setGeometry(left, clock->y(), right - left, ui::metrics::panel::statusHeight);
}

bool Navigation::contains(QPoint global) const
{
    return bar->isVisible() && QRect(bar->mapToGlobal(QPoint()), bar->size()).contains(global);
}
} // namespace kobalt::reader
