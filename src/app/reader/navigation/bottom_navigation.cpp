#include "bottom_navigation.h"
#include "support/percentage_text.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/panel.h"
#include "ui/controls/page_scrubber.h"
#include "ui/input/input.h"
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
#include "zen_frame.h"

namespace kobalt::reader {
namespace chrome = ui::metrics::chrome;

namespace {
// The tab labels are capitals, so the cap height is their ink.
int tabCapital(int pixels)
{
    return ui::interfaceInkBounds(QStringLiteral("H"), ui::chromeFont(pixels)).height();
}

constexpr ui::Px toolbarBorder = chrome::heavyRule;

class Tab final : public ui::Button
{
public:
    Tab(const QString &label, ui::ControlIcon icon, QWidget *parent)
        : ui::Button(label, parent), glyph(icon)
    {
        setCheckable(true);
        setFont(ui::chromeFont(chrome::bottomTabText));
        setAccessibleName(label);
        setToolTip(label);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    }

    // Changes the label and icon, as the toolbar's marks button does.
    void setDestination(const QString &label, ui::ControlIcon icon)
    {
        if (text() == label && glyph == icon)
            return;
        setText(label);
        setAccessibleName(label);
        setToolTip(label);
        glyph = icon;
        update();
    }

    void setGroupEnd(bool end)
    {
        if (groupEnd == end)
            return;
        groupEnd = end;
        update();
    }

    void setLabelsHidden(bool hidden)
    {
        if (labelsHidden == hidden)
            return;
        labelsHidden = hidden;
        update();
    }

    void setSampleFace(const QString &face)
    {
        if (face.isEmpty()) {
            sample = QFont();
            return;
        }
        auto next = ui::fontSample(face);
        // Samples are sized for the 40 pixel cell icons; grow with the tab icon.
        next.setPixelSize(qRound(next.pixelSize() * qreal(chrome::tabIcon) / chrome::cellIcon
                                 * ui::detail::iconScale));
        if (sample == next)
            return;
        sample = next;
        update();
    }

protected:
    bool event(QEvent *event) override
    {
        // A separate pressed frame on Navigate holds up the blank cards
        // for an entire display refresh. Select the tab with those cards.
        const auto type = event->type();
        if (type == QEvent::Hide || type == QEvent::TouchCancel)
            tracking = false;
        if (testAttribute(Qt::WA_AcceptTouchEvents)
            && (type == QEvent::TouchBegin || type == QEvent::TouchUpdate
                || type == QEvent::TouchEnd)) {
            const auto contacts = ui::touchContacts(static_cast<QTouchEvent *>(event));
            if (type == QEvent::TouchBegin)
                tracking = isEnabled();
            if (contacts.size() != 1)
                tracking = false;
            event->accept();
            if (type == QEvent::TouchEnd) {
                const bool activate =
                        tracking && rect().contains(contacts.first().position.toPoint());
                tracking = false;
                if (activate)
                    click();
            }
            return true;
        }
        return ui::Button::event(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const bool active = isChecked() || isDown();
        const auto paper = palette().color(QPalette::Base);
        const auto ink = ui::labelInk(this, QPalette::Text);
        painter.fillRect(rect(), active ? ink : paper);
        // In Zen mode the group's heavy rule follows the last tab.
        if (!active && !groupEnd) {
            ui::paintEdges(painter, rect(), Qt::RightEdge, palette().color(QPalette::Mid));
        }
        const auto color = active ? paper : ink;
        // A disabled tab is one solid color, without the icon's accent.
        const auto iconColor = isEnabled() ? ui::tabIconColor(this) : ui::IconColor::Monochrome;
        // Lift the icon and label together for optical centering.
        const auto label = ui::chromeFont(chrome::bottomTabText);
        const int capital = tabCapital(chrome::bottomTabText);
        const int top = labelsHidden
                ? (height() - chrome::tabIcon) / 2
                : (height() - chrome::tabIcon - chrome::bottomTabGap - capital) / 2 - ui::px(3);
        const QRect icon((width() - chrome::tabIcon) / 2, top, chrome::tabIcon, chrome::tabIcon);
        const auto style = ui::widgetIconStyle(this);
        if (glyph == ui::ControlIcon::Typography) {
            auto face = sample;
            painter.setPen(ui::paintIconBackground(painter, style, glyph, icon, color, iconColor));
            if (style != ui::IconStyle::Plain)
                face.setPixelSize(qMax(1, face.pixelSize() * 3 / 4));
            painter.setFont(face);
            ui::drawOpticalText(painter, QRect(0, icon.top(), width(), icon.height()),
                                QStringLiteral("Aa"), true, {});
        } else {
            ui::paintStyledIcon(painter, style, glyph, icon, color, iconColor);
        }
        if (labelsHidden)
            return;
        painter.setPen(color);
        painter.setFont(label);
        ui::drawOpticalText(painter,
                            QRect(ui::px(2), icon.bottom() + 1 + chrome::bottomTabGap,
                                  width() - ui::px(4), capital),
                            text(), true);
    }

private:
    ui::ControlIcon glyph;
    QFont sample;
    bool labelsHidden = false;
    bool groupEnd = false;
    bool tracking = false;
};
} // namespace

BottomNavigation::BottomNavigation(QWidget *parent)
    : ui::Panel(parent, Qt::TopEdge), ui::WidgetTraits(this)
{
    setObjectName("bottomNavigation");
    setNavigationBar(true);
    rows = new QVBoxLayout(this);
    rows->setContentsMargins(0, toolbarBorder, 0, 0);
    rows->setSpacing(0);
    returnRow = new QWidget(this);
    returnRow->setFixedHeight(ui::metrics::links::returnHeight);
    rows->addWidget(returnRow, 1);
    auto *returnLayout = new QHBoxLayout(returnRow);
    returnLayout->setContentsMargins(0, 0, 0, 0);
    returnLayout->setSpacing(0);
    returnButton = new ui::CaptionButton(ui::ControlIcon::Undo, returnRow);
    returnButton->setObjectName("navigationLinkReturn");
    returnButton->setRule(Qt::BottomEdge);
    returnButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    returnLayout->addWidget(returnButton, 1);
    stay = new ui::CellButton(ui::ControlIcon::Close, returnRow);
    stay->setObjectName("navigationLinkStay");
    stay->setAccessibleName(strings::get("reader.stay_here"));
    stay->setToolTip(stay->accessibleName());
    stay->setFixedWidth(chrome::cellWidth);
    stay->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    stay->setRule(ui::Edges(Qt::LeftEdge) | Qt::BottomEdge);
    returnLayout->addWidget(stay);
    connect(stay, &QPushButton::clicked, this, [this] {
        if (stayRequested)
            stayRequested();
    });
    connect(returnButton, &QPushButton::clicked, this, [this] {
        if (returnRequested)
            returnRequested();
    });
    auto *tabRow = new QWidget(this);
    tabRow->setFixedHeight(barHeight() - toolbarBorder);
    rows->addWidget(tabRow, 2);
    auto *row = new QHBoxLayout(tabRow);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    tabLayout = row;
    // Search, Annotate and Bookmarks follow the destinations' order. Only
    // Zen mode shows them.
    const ui::ControlIcon icons[] = { ui::ControlIcon::Chapters,   ui::ControlIcon::Compass,
                                      ui::ControlIcon::Typography, ui::ControlIcon::Layout,
                                      ui::ControlIcon::Light,      ui::ControlIcon::Graph,
                                      ui::ControlIcon::Search,     ui::ControlIcon::Annotate,
                                      ui::ControlIcon::Bookmark };
    const char *names[] = { "Chapters", "Seek",   "Text",     "Layout",   "Light",
                            "Stats",    "Search", "Annotate", "Bookmarks" };
    const QString labels[] = {
        strings::get("navigation.chapters"), strings::get("navigation.seek"),
        strings::get("navigation.text"),     strings::get("navigation.layout"),
        strings::get("navigation.light"),    strings::get("navigation.stats"),
        strings::get("navigation.search"),   strings::get("navigation.annotate"),
        strings::get("navigation.bookmarks")
    };
    for (int i = 0; i < 9; ++i) {
        auto *tab = new Tab(labels[i], icons[i], tabRow);
        if (i == int(NavigationDestination::Seek))
            tab->setAttribute(Qt::WA_AcceptTouchEvents);
        tab->setObjectName(QString("navigation%1").arg(names[i]));
        tab->setVisible(i <= int(NavigationDestination::Stats));
        row->addWidget(tab, 1);
        tabs.append(tab);
        // The tab paints its own feedback. Only its extension into the panel
        // rule belongs to this widget; repainting the bar flashes every tab.
        const auto updateTabBand = [this, tab] {
            if (panelOpen)
                update(QRect(tab->mapTo(this, QPoint()).x(), 0, tab->width(), toolbarBorder));
        };
        connect(tab, &QPushButton::pressed, this, updateTabBand);
        connect(tab, &QPushButton::released, this, updateTabBand);
        connect(tab, &QPushButton::clicked, this, [this, i] {
            if (activated)
                activated(NavigationDestination(i));
        });
    }
    zenFrame = new ZenFrame(this);
    zenFrame->hide();
    hide();
}

void BottomNavigation::paintEvent(QPaintEvent *event)
{
    if (zen) {
        zenFrame->paintBackground(*this);
        return;
    }
    ui::Panel::paintEvent(event);
    QPainter painter(this);
    if (progressAttached) {
        ui::paintEdges(painter, rect(), Qt::TopEdge, ui::dividerColor(this));
        return;
    }
    if (!panelOpen) {
        ui::paintEdges(painter, rect(), Qt::TopEdge, palette().color(QPalette::WindowText),
                       toolbarBorder);
        return;
    }
    // Extend the active tab up to the panel rule only when no return row sits between them.
    if (!returnRow->isHidden() && rows->direction() == QBoxLayout::TopToBottom)
        return;
    for (auto *tab : tabs)
        if (!tab->isHidden() && (tab->isChecked() || tab->isDown()))
            painter.fillRect(tab->mapTo(this, QPoint()).x(), 0, tab->width(), toolbarBorder,
                             tab->palette().color(QPalette::Text));
}

void BottomNavigation::setPanelOpen(bool open)
{
    if (panelOpen == open)
        return;
    panelOpen = open;
    update(QRect(0, 0, width(), toolbarBorder));
}

void BottomNavigation::setProgressAttached(bool attached)
{
    if (progressAttached == attached)
        return;
    progressAttached = attached;
    if (attached)
        setEdges({});
    else
        setEdges(Qt::TopEdge);
}

void BottomNavigation::clearBook()
{
    hide();
    clearMask();
    setPanelOpen(false);
    setProgressAttached(false);
    setReturnLabel({}, {});
    returnButton->setDown(false);
    stay->setDown(false);
    setTextFace({});
    // The next menu update supplies the layout and enabled tabs.
    zenAnnotating = zenBookmarksOpen = false;
    for (auto *tab : tabs) {
        tab->setDown(false);
        tab->setChecked(false);
    }
}

void BottomNavigation::select(int destination, bool enabled, bool lightAvailable)
{
    using Nav = NavigationDestination;
    for (int i = 0; i < tabs.size(); ++i) {
        // Each tab gets its final state once. Setting it twice repaints it.
        bool checked = i == destination, available = true;
        if (i == int(Nav::Light))
            available = lightAvailable;
        if (i == int(Nav::Annotate)) {
            checked = zen && zenAnnotating;
            available = zenAnnotateAvailable;
        }
        if (i == int(Nav::Bookmarks)) {
            checked = zen && zenBookmarksOpen;
            available = zenBookmarksAvailable;
        }
        if (panelOpen && tabs[i]->isChecked() != checked)
            update(QRect(tabs[i]->mapTo(this, QPoint()).x(), 0, tabs[i]->width(), toolbarBorder));
        tabs[i]->setChecked(checked);
        tabs[i]->setEnabled(enabled && available);
    }
}

void BottomNavigation::setZen(bool value, bool annotations, bool bookmarks, bool annotating,
                              bool bookmarksOpen, bool annotateAvailable, bool bookmarksAvailable,
                              bool annotationsOnly)
{
    zenAnnotating = annotating;
    zenBookmarksOpen = bookmarksOpen;
    zenAnnotateAvailable = annotateAvailable;
    zenBookmarksAvailable = bookmarksAvailable;
    // Without the Bookmarks feature the list holds annotations only.
    static_cast<Tab *>(tabs[int(NavigationDestination::Bookmarks)])
            ->setDestination(strings::get(annotationsOnly ? "navigation.annotations"
                                                          : "navigation.bookmarks"),
                             annotationsOnly ? ui::ControlIcon::Note : ui::ControlIcon::Bookmark);
    using Nav = NavigationDestination;
    tabs[int(Nav::Text)]->setVisible(!value);
    tabs[int(Nav::Layout)]->setVisible(!value);
    tabs[int(Nav::Search)]->setVisible(value);
    tabs[int(Nav::Annotate)]->setVisible(value && annotations);
    tabs[int(Nav::Bookmarks)]->setVisible(value && bookmarks);
    if (value) {
        tabs[int(Nav::Seek)]->hide();
        tabs[int(Nav::Light)]->hide();
        tabs[int(Nav::Stats)]->hide();
    }
    if (zen != value) {
        zen = value;
        // The page shows outside the group, so the bar is no longer opaque.
        setAttribute(Qt::WA_OpaquePaintEvent, !zen);
        const int outset = zen ? ZenFrame::outset() : 0;
        layout()->setContentsMargins(outset, outset + toolbarBorder, outset, 0);
        tabLayout->setContentsMargins(zen ? int(toolbarBorder) : 0, 0, zen ? int(toolbarBorder) : 0,
                                      0);
        zenFrame->setVisible(zen);
        update();
    }
    QPushButton *last = nullptr;
    for (auto *tab : tabs)
        if (!tab->isHidden())
            last = tab;
    for (auto *tab : tabs)
        static_cast<Tab *>(tab)->setGroupEnd(zen && tab == last);
    zenFrame->setGeometry(rect());
    zenFrame->raise();
    updateLabels();
}

void BottomNavigation::setZenAttached(bool attached)
{
    if (zenFrame->setAttached(attached && zen))
        update();
}

void BottomNavigation::setTextFace(const QString &face)
{
    static_cast<Tab *>(tabs[int(NavigationDestination::Text)])->setSampleFace(face);
}

void BottomNavigation::setLightTab(bool shown)
{
    tabs[int(NavigationDestination::Light)]->setVisible(shown && !zen);
    updateLabels();
}

void BottomNavigation::setDefaultView(int destination, bool navigateEnabled, bool statsEnabled)
{
    for (auto tab : { NavigationDestination::Seek, NavigationDestination::Stats })
        tabs[int(tab)]->setVisible(
                !zen && int(tab) != destination
                && (tab == NavigationDestination::Seek ? navigateEnabled : statsEnabled));
    updateLabels();
}

void BottomNavigation::setLabelsHidden(bool hidden)
{
    labelsHidden = hidden;
    rows->activate();
    updateLabels();
}

void BottomNavigation::resizeEvent(QResizeEvent *event)
{
    ui::Panel::resizeEvent(event);
    zenFrame->setGeometry(rect());
    updateLabels();
}

void BottomNavigation::updateLabels()
{
    // A large interface scale leaves the tabs too narrow for some labels.
    // Hide them all, as the option does, rather than elide a few.
    int shown = 0;
    for (auto *tab : tabs)
        shown += !tab->isHidden();
    bool fit = shown > 0;
    const auto font = ui::chromeFont(chrome::bottomTabText);
    for (auto *tab : tabs)
        if (!tab->isHidden()
            && ui::interfaceTextWidth(tab->text(), font)
                    > (zen ? tab->width() : tabLayout->parentWidget()->width() / qMax(1, shown))
                            - ui::px(4))
            fit = false;
    for (auto *tab : tabs) {
        static_cast<Tab *>(tab)->setLabelsHidden(labelsHidden || !fit);
        tab->setProperty("labels_hidden", labelsHidden || !fit);
    }
}

void BottomNavigation::setReturnLabel(const QString &label, const QString &note, bool besideTabs,
                                      const QString &compactLabel, const QString &chapter)
{
    const auto direction = besideTabs ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom;
    if (rows->direction() != direction) {
        rows->setDirection(direction);
        returnButton->setRule(besideTabs ? ui::Edges{} : ui::Edges(Qt::BottomEdge));
        stay->setRule(ui::Edges(Qt::LeftEdge) | (besideTabs ? Qt::RightEdge : Qt::BottomEdge));
    }
    returnRow->setFixedHeight(besideTabs ? barHeight() - toolbarBorder
                                         : int(ui::metrics::links::returnHeight));
    returnRow->setVisible(!label.isEmpty());
    // Beside the tabs the undo arrow supplies the verb. Keep the destination visible.
    returnButton->setText(besideTabs && !compactLabel.isEmpty() ? compactLabel : label);
    returnButton->setCaption(besideTabs ? chapter : note);
    returnButton->setAccessibleName(label.isEmpty() ? QString() : label + " " + note);
}

// Large text makes the tab icon and label taller. The bar grows by the same
// amount, so they keep the space they have at the standard size. As at the
// standard size, the bar keeps its height when the labels are hidden.
int BottomNavigation::barHeight()
{
    if (ui::textScale() == 1)
        return chrome::bottomTabHeight;
    const int icon = chrome::tabIcon - ui::px(chrome::tabIcon.design());
    const int label =
            tabCapital(chrome::bottomTabText) - tabCapital(ui::px(chrome::bottomTabText.design()));
    return chrome::bottomTabHeight + icon + label;
}

int BottomNavigation::navigationHeight() const
{
    return barHeight() + (zen ? ZenFrame::outset() : 0)
            + (returnRow->isHidden() || rows->direction() == QBoxLayout::LeftToRight
                       ? 0
                       : ui::metrics::links::returnHeight);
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
} // namespace kobalt::reader
