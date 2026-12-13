#pragma once
#include "return_button.h"
#include "bottom_navigation.h"
#include "navigation_destination.h"

#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/panel.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "ui/controls/indicators/bluetooth_indicator.h"
#include "ui/controls/indicators/wifi_indicator.h"
#include "ui/controls/widget_traits.h"
#include "ui/style/look.h"
#include "ui/style/metrics.h"
#include <QWidget>
#include <functional>
#include <QVector>

class QBoxLayout;
class QLayout;
class QSpacerItem;
class QStackedWidget;
class QPushButton;
class QLabel;
class QFrame;

namespace kobalt {
namespace ui {
class Panel;
class DescribedOption;
class CaptionButton;
class PageScrubber;
} // namespace ui

struct ToolbarButtons
{
    QPushButton *light = nullptr, *typography = nullptr, *layout = nullptr, *settings = nullptr,
                *graph = nullptr, *chapter = nullptr;
    void setChapter(const QString &title);
    void setAvailability(bool busy, bool applying, bool lightAvailable);
    void setSelection(bool lightOpen, bool settingsOpen, bool appearanceOpen, bool typographyOpen,
                      bool graphOpen);
};

struct ToolbarComposition
{
    ui::Panel *panel = nullptr;
    QLayout *rows = nullptr;
    reader::ReturnButton *exitAction = nullptr;
    QPushButton *settings = nullptr, *bookmarks = nullptr, *annotate = nullptr;
    QLabel *clock = nullptr, *session = nullptr;
    ui::BatteryIndicator *battery = nullptr;
    ui::BluetoothIndicator *bluetooth = nullptr;
    ui::WifiIndicator *wifi = nullptr;
    QPushButton *formattingWarning = nullptr;
    QPushButton *memoryLimitWarning = nullptr;
    QPushButton *search = nullptr, *sync = nullptr;
    void setBookmarks(const QString &title, bool bookmarksShown);
    void showActions(bool settingsOpen, bool zen, bool showAnnotate, bool showBookmarks,
                     bool showFormattingWarning, bool showMemoryWarning);
};
class ChapterGraph;

struct NavigationState
{
    QWidget *footer, *appearance;
    // Stats is built when it first opens, so it can be null. Chapters is the
    // open view, or while none is open the widget that the bar stacks under.
    ChapterGraph *stats;
    QWidget *chapters;
    bool chaptersOpen, visible, enabled, lightAvailable;
    int active;
    QString returnLabel;
    QVector<QWidget *> topActions;
    // The Settings panel, or null before Settings first opens.
    QWidget *settings, *light;
    QString returnNote, compactReturnLabel, returnChapter;
    bool scrubberVisible = true;
    int defaultView = -1;
    bool hideTabLabels = false;
    bool navigateEnabled = true, statsEnabled = true;
    // Zen mode keeps Chapters, Search, Annotate and Bookmarks in centered
    // groups. Quick annotation mode hides the Annotate toggle.
    bool zen = false;
    bool showAnnotate = true, bookmarksEnabled = true;
    bool annotating = false, bookmarksOpen = false;
    // Zen mode's reading stats under the top group. Negative chapter minutes
    // mean no estimate yet. An approximate estimate shows "≈".
    bool zenStats = false;
    int sessionMinutes = 0, pageTurns = 0, chapterMinutes = -1;
    bool chapterApproximate = false;
    // Without the Bookmarks feature, the Bookmarks tab opens annotations only.
    bool annotationsOnly = false;
    bool searchOpen = false;
    int bookProgress = -1;
    QString bookPageLabel;
    double bookFraction = 0;
    QVector<double> chapterTicks;
};
} // namespace kobalt

namespace kobalt::reader {
class MenuProgressStrip;
class ZenFrame;
class ZenViewBase;

// Navigation arranges existing panels and reports actions. It does not own book state.
class Navigation final
{
public:
    Navigation(QWidget *parent, const ToolbarComposition &toolbar);
    ~Navigation();
    Navigation(const Navigation &) = delete;
    Navigation &operator=(const Navigation &) = delete;
    std::function<void(NavigationDestination)> activated;
    std::function<void()> returnRequested;
    std::function<void()> stayRequested;
    // Zen mode's stats button turns the reading stats panel on or off.
    std::function<void()> zenStatsToggled;

    int statsTopPadding() const { return ui::metrics::chrome::statsTopPadding; }

    void setStatusVisible(bool visible) { statusVisible = visible; }

    void updateBatteryVisibility();

    void setTextFace(const QString &face) { bar->setTextFace(face); }

    // A camera band at the top holds the status line when it is tall enough.
    // Otherwise the status line and the actions start below the band.
    void setSafeArea(int top, int bottom)
    {
        safeTop = top;
        safeBottom = bottom;
    }

    // A short screen keeps one bar: the status line moves into the action
    // row, between the exit action and the actions on the right.
    void setInlineStatus(bool value) { inlineStatus = value; }

    int statusHeight(bool includeZenGroup = true) const
    {
        // Zen mode's top group always keeps the status line above its cells.
        const int status = statusVisible && (!inlineStatus || (includeZenGroup && zenTop))
                ? int(ui::metrics::chrome::statusHeight)
                : 0;
        return safeTop >= status ? safeTop : safeTop + status;
    }

    int toolbarHeight() const
    {
        return statusHeight() + ui::metrics::chrome::actionHeight
                + (zenTop && zenStatsShown ? int(ui::metrics::chrome::zenStatsHeight) : 0);
    }

    Qt::Edge panelEdge() const { return Qt::TopEdge; }

    QRect panelBounds(QSize size, int height) const;
    void stackPanel(QWidget *panel) const;

    void setScrubber(ui::PageScrubber *widget) { scrubber = widget; }

    void update(QSize size, const NavigationState &state);
    void updateSessionGeometry();

    int navigationTop() const;

    bool isVisible() const { return bar->isVisible(); }

    // The tab bar. It stacks directly under Contents, which holds the font
    // picker, so that opening or closing the picker leaves it in place.
    QWidget *bottomBar() const { return bar; }

    int contentBottom(QSize size) const
    {
        return size.height() - safeBottom - BottomNavigation::barHeight();
    }

    bool contains(QPoint global) const;

private:
    void buildZenToolbar();
    void resetZenToolbar();
    void placeZenBar(QSize size, int height, bool zenView);
    void placeStandardToolbar(QSize size, const QVector<QWidget *> &actions);
    void placeZenToolbar(QSize size, const QVector<QWidget *> &actions,
                         const NavigationState &state);

    // A radio's status icon shows while the radio is on, except while
    // Settings is open: its heading shows both radios.
    bool radioShown(bool on) const { return on && !settingsOpen; }

    ui::PageScrubber *scrubber = nullptr;
    bool statusVisible = true;
    bool settingsOpen = false;
    bool zenTop = false, zenStatsShown = false;
    QLabel *zenMark;
    QPushButton *zenStatsButton;
    QWidget *zenStatsPanel;
    bool inlineStatus = false;
    int safeTop = 0, safeBottom = 0;
    BottomNavigation *bar;
    ui::Panel *toolbar;
    QLayout *toolbarRows;
    ReturnButton *exitAction;
    QWidget *rules, *settings, *bookmarks, *annotate, *upperEdge, *lowerEdge;
    MenuProgressStrip *progressStrip;
    // Paper beside Zen mode's bottom group while Chapters or Bookmarks fills
    // the screen above it.
    ZenViewBase *zenViewBase;
    QLabel *clock, *session;
    ui::BatteryIndicator *battery;
    ui::BluetoothIndicator *bluetooth;
    ui::WifiIndicator *wifi;
    QPushButton *formattingWarning;
    QPushButton *memoryLimitWarning;
    QPushButton *search, *sync;
    ui::Look searchLook, syncLook;
    ui::ButtonPaintMode syncPaint = ui::ButtonPaintMode::Native;
    ui::ButtonPaintMode searchPaint = ui::ButtonPaintMode::Native;
    ui::Look sessionLook, settingsLook, bookmarksLook, annotateLook, formattingWarningLook,
            memoryLimitWarningLook;
    ui::ButtonPaintMode annotatePaint = ui::ButtonPaintMode::Native;
    ui::ButtonPaintMode settingsPaint = ui::ButtonPaintMode::Native,
                        bookmarksPaint = ui::ButtonPaintMode::Native,
                        formattingWarningPaint = ui::ButtonPaintMode::Native,
                        memoryLimitWarningPaint = ui::ButtonPaintMode::Native;
};
} // namespace kobalt::reader
