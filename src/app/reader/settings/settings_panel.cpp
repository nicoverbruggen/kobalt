#include "app/reader/settings/dialogs/settings_font_sheet.h"
#include "app/reader/settings/dialogs/ruled_lines_sheet.h"
#include "app/reader/settings/dialogs/styling_sheet.h"
#include "ui/controls/paging.h"
#include "ui/controls/mode_banner.h"
#include "reading/reading_progress.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/tab_button.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/word_icons.h"
#include "ui/controls/page_heading.h"
#include "ui/controls/rows/list_header.h"
#include "ui/controls/rows/row_layout.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/text.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/panel.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/dialogs/modal_content.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/notice_modal.h"
#include "ui/style/theme.h"
#include "ui/panel_timing.h"
#include "settings_panel.h"
#include "settings_rows.h"
#include "settings_search.h"
#include "ui/dialogs/choice_sheet.h"
#include "support/qt_compat.h"
#include "settings/text_presets.h"
#include "settings/reading_timeout.h"
#include "settings/features.h"
#include "app/about/about_page.h"
#include "app/about/update_settings_modal.h"
#include "support/reading_density.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "settings/web_search.h"
#include "settings/preferences.h"
#include "settings/rendering_preference.h"
#include "settings/typography.h"
#include "support/percentage_text.h"
#include "ui/style/qt_font.h"
#include "assets/font_catalog.h"
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include <QApplication>
#include <algorithm>
#include <memory>
#include <QtMath>
#include <QButtonGroup>
#include <QGridLayout>
#include <QPointer>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>
#include <QHideEvent>
#include <QRegularExpression>
#include <QPainter>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = ui::metrics::chrome;
using settingsRows::section;
using settingsRows::segmentButton;
using settingsRows::settingsOption;
using ui::listAction;

namespace {

struct Subpage
{
    SettingsPage page, parent;
    const char *button;
    const char *titleKey;
};

constexpr Subpage subpages[] = {
    { SettingsPage::Theming, SettingsPage::System, "settingsTheming", "settings.theming" },
    { SettingsPage::Nitpicks, SettingsPage::System, "settingsNitpicks",
      "settings.section_nitpicks" },
    { SettingsPage::Normalization, SettingsPage::Styling, "settingsBeautifierSettings",
      "reader.book_beautifier" },
    { SettingsPage::PowerSavings, SettingsPage::System, "settingsPowerSavings",
      "settings.section_power_savings" },
    { SettingsPage::Battery, SettingsPage::PowerSavings, "settingsBatteryInformation",
      "settings.battery_information" },
};

const Subpage *subpageFor(SettingsPage page)
{
    for (const auto &subpage : subpages)
        if (subpage.page == page)
            return &subpage;
    return nullptr;
}

struct FeatureOption
{
    features::Feature feature;
    const char *label;
    ui::ControlIcon icon;
};

const FeatureOption featureOptions[] = {
    { features::RecentBooks, "features.recent_books", ui::ControlIcon::Books },
    { features::Navigate, "features.navigate", ui::ControlIcon::Compass },
    { features::Stats, "features.stats", ui::ControlIcon::Graph },
    { features::Activity, "features.activity", ui::ControlIcon::Calendar },
    { features::MenuBookProgress, "features.menu_book_progress", ui::ControlIcon::Percent },
    { features::Kosync, "features.kosync", ui::ControlIcon::Sync },
    { features::Annotations, "features.annotations", ui::ControlIcon::Annotate },
    { features::Bookmarks, "features.bookmarks", ui::ControlIcon::Bookmark },
    { features::HighlightLinks, "features.highlight_links", ui::ControlIcon::Link },
    { features::Words, "features.words", ui::wordIcons::MyWords },
};
static_assert(sizeof(featureOptions) / sizeof(*featureOptions)
                      == sizeof(features::keys) / sizeof(*features::keys),
              "A feature without a checklist row");

// A retained confirmation might have a new font. If Qt has a resize to
// deliver on show, that resize already fits it with the current font.
void showConfirmation(ui::ChoiceModal *dialog)
{
    if (!dialog->testAttribute(Qt::WA_PendingResizeEvent))
        dialog->fitCard();
    dialog->show();
    dialog->raise();
}

} // namespace

ui::DescribedOption *checklistOption(QWidget *parent, const QString &name, const QString &label,
                                     const QString &description, bool first)
{
    return settingsOption(parent, name, label, description, first, true);
}

namespace {
// The chevron of a section row in the narrow Settings list, as other rows
// that open a page show it. It follows its row's size and pressed state.
class SectionChevron final : public QWidget
{
public:
    explicit SectionChevron(QPushButton *row) : QWidget(row), row(row)
    {
        setObjectName("settingsSectionChevron");
        ui::setTreeLook(this, ui::Look().transparent());
        setAttribute(Qt::WA_TransparentForMouseEvents);
        row->installEventFilter(this);
        place();
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Resize)
            place();
        return false;
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        ui::controlIcon(ui::ControlIcon::Next, row->palette().color(QPalette::WindowText))
                .paint(&painter, rect());
    }

private:
    QPushButton *row;

    void place()
    {
        const int size = ui::px(28);
        setGeometry(row->width() - chrome::chevronRight - size / 2, (row->height() - size) / 2,
                    size, size);
    }
};

// Rendered sample pages for the styling sheet. Page-break settings show a
// scaled spread. Spacing settings show the top of the first page at full
// resolution, because scaling would hide the difference. Page spacing adds a
// magnified bottom edge, where the spare space it moves is hatched.

QPushButton *actionButton(QWidget *parent, QBoxLayout *layout, const char *name,
                          const QString &text)
{
    auto *button = new ui::Button(text, parent);
    button->setObjectName(name);
    button->setFocusPolicy(Qt::NoFocus);
    if (layout)
        layout->addWidget(button);
    return button;
}
} // namespace

SettingsPanel::SettingsPanel(QWidget *parent, const SettingsPanelInputs &inputs)
    : ui::Panel(parent, Qt::BottomEdge), inputs(inputs)
{
    setObjectName("settingsPanel");
    setSoftEdges(true);
    auto *generalRows = new QVBoxLayout(this);
    generalRows->setSizeConstraint(QLayout::SetNoConstraint);
    generalRows->setContentsMargins(0, 0, 0, 0);
    generalRows->setSpacing(0);
    heading = new ui::Panel(this, Qt::BottomEdge);
    heading->setObjectName("settingsHeader");
    heading->setEdgeWidth(chrome::heavyRule);
    heading->setFixedHeight(chrome::actionHeight);
    auto *headingRows = new QHBoxLayout(heading);
    headingLayout = headingRows;
    headingRows->setContentsMargins(0, 0, 0, chrome::heavyRule);
    headingRows->setSpacing(0);
    backButton = new ui::CellButton(ui::ControlIcon::Back, heading);
    backButton->setObjectName("settingsBack");
    backButton->setAccessibleName(strings::get("common.back"));
    backButton->setRule(Qt::RightEdge);
    backButton->setFixedWidth(chrome::cellWidth);
    backButton->hide();
    headingRows->addWidget(backButton);
    connect(backButton, &QPushButton::clicked, this, [this] {
        const auto *subpage = subpageFor(currentPage());
        if (zen || subpage) {
            settingsPages->setCurrentIndex(int(zen ? SettingsPage::Zen : subpage->parent));
            if (zen)
                showOptionsPage(returnOptionPage);
            else
                showOptionsPageWith(
                        settingsPages->currentWidget()->findChild<QWidget *>(subpage->button));
            return;
        }
        sectionOpen = false;
        if (refitRequested)
            refitRequested();
    });
    settingsTitle = new ui::PageHeading(strings::get("settings.title"), heading);
    settingsTitle->setObjectName("settingsTitle");
    settingsTitle->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    ui::setTreeLook(settingsTitle, ui::looks::brand(chrome::titleText).transparent());
    headingRows->addWidget(settingsTitle, 1);
    searchButton = new ui::CellButton(ui::ControlIcon::Search, heading);
    searchButton->setObjectName("settingsSearch");
    searchButton->setAccessibleName(strings::get("settings.search"));
    searchButton->setRule(Qt::LeftEdge);
    searchButton->setFixedWidth(chrome::cellWidth);
    headingRows->addWidget(searchButton);
    connect(searchButton, &QPushButton::clicked, this, &SettingsPanel::openSearch);
    connectionsButton = new ConnectionsCell(heading);
    headingRows->addWidget(connectionsButton);
    // The close cell sits on the right, as in Text Presets. An open section
    // replaces it with the back cell on the left.
    closeButton = new ui::CellButton(ui::ControlIcon::Close, heading);
    closeButton->setObjectName("settingsClose");
    closeButton->setAccessibleName(strings::get("settings.close"));
    closeButton->setRule(Qt::LeftEdge);
    closeButton->setFixedWidth(chrome::cellWidth);
    headingRows->addWidget(closeButton);
    generalRows->addWidget(heading);
    sections = new QWidget(this);
    generalRows->addWidget(sections, 1);
    auto *sectionRows = new QBoxLayout(QBoxLayout::LeftToRight, sections);
    sectionRows->setSizeConstraint(QLayout::SetNoConstraint);
    sectionRows->setObjectName("settingsSectionLayout");
    sectionRows->setContentsMargins(0, 0, 0, 0);
    sectionRows->setSpacing(0);
    tabRail = new QWidget(sections);
    tabRail->setObjectName("settingsRail");
    auto *settingsTabs = new QBoxLayout(QBoxLayout::TopToBottom, tabRail);
    settingsTabs->setContentsMargins(0, 0, 0, 0);
    settingsTabs->setSpacing(0);
    sectionRows->addWidget(tabRail);
    optionsColumn = new QWidget(sections);
    auto *optionsRows = new QVBoxLayout(optionsColumn);
    optionsRows->setContentsMargins(0, 0, 0, 0);
    optionsRows->setSpacing(0);
    optionsRows->setSizeConstraint(QLayout::SetNoConstraint);
    sectionRows->addWidget(optionsColumn, 1);
    optionsViewport = new ui::Panel(optionsColumn);
    optionsViewport->setObjectName("settingsViewport");
    optionsRows->addWidget(optionsViewport, 1);
    optionsClip = new QWidget(optionsViewport);
    optionsClip->setObjectName("settingsPageClip");
    optionsPager = new ui::PagerBar(optionsColumn, "settingsOptions");
    optionsPager->counter->setCentering(ui::InterfaceLabel::Centering::Line);
    optionsPager->previous->setRule(Qt::RightEdge);
    optionsPager->next->setRule(ui::Edges(Qt::LeftEdge) | Qt::RightEdge);
    optionsRows->addWidget(optionsPager);
    optionsPager->hide();
    optionsPager->onTurn(
            this, [this](int direction) { showOptionsPage(optionsPager->turnTarget(direction)); });
    settingsPages = new QStackedWidget(optionsClip);
    settingsPages->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    settingsPages->layout()->setSizeConstraint(QLayout::SetNoConstraint);
    settingsPages->setObjectName("settingsPages");
    // The rule beside the rail; see styleRailEdge().
    ui::setLook(
            settingsPages,
            ui::Look().edged(QMargins(metrics::control::border, 0, 0, 0), ui::Tone::Transparent));
    auto *tabGroup = new QButtonGroup(this);
    const char *tabNames[] = { "settingsDisplay", "settingsControls",     "settingsDefaults",
                               "settingsStyling", "settingsDictionaries", "settingsSystem",
                               "settingsAbout",   "settingsKosync",       "settingsDebug" };
    const ui::ControlIcon tabIcons[] = { ui::ControlIcon::Display,      ui::ControlIcon::Swipe,
                                         ui::ControlIcon::Undo,         ui::ControlIcon::Styling,
                                         ui::ControlIcon::Dictionaries, ui::ControlIcon::System,
                                         ui::ControlIcon::About,        ui::ControlIcon::Sync,
                                         ui::ControlIcon::Debug };
    const QStringList tabs = { strings::get("settings.display"),  strings::get("settings.controls"),
                               strings::get("settings.defaults"), strings::get("settings.styling"),
                               strings::get("settings.lookup"),   strings::get("settings.system"),
                               strings::get("settings.about"),    strings::get("kosync.title"),
                               strings::get("settings.debug") };
    for (int index = 0; index < tabs.size(); ++index) {
        auto *button = new ui::TabButton(tabs[index], tabIcons[index], this);
        button->setObjectName(tabNames[index]);
        button->setFocusPolicy(Qt::NoFocus);
        settingsTabs->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, index] {
            const bool same = settingsPages->currentIndex() == index;
            sectionOpen = listMode;
            ensurePage(SettingsPage(index));
            settingsPages->setCurrentIndex(index);
            if (same && listMode && refitRequested)
                refitRequested();
            if (index == int(SettingsPage::Kosync) && kosync && kosync->tabOpened)
                kosync->tabOpened();
        });
        if (index == int(SettingsPage::Dictionaries))
            button->setAccessibleName(strings::get("settings.dictionaries"));
        button->setCheckable(true);
        tabGroup->addButton(button, index);
        settingsTabButtons.append(button);
        ui::setLook(button, ui::looks::tab(index == 0));
        settingsTabs->setStretch(index, 1);
        if (index == int(SettingsPage::Dictionaries) && !inputs.downloadableDictionaries) {
            button->setEnabled(false);
            button->hide();
            settingsTabs->setStretch(index, 0);
        }
        // The reader sets visibility after loading the saved choices.
        if (index == int(SettingsPage::Debug)) {
            button->setEnabled(false);
            button->hide();
        }
    }
    settingsTabs->removeWidget(settingsTabButtons[int(SettingsPage::Kosync)]);
    settingsTabs->insertWidget(int(SettingsPage::About),
                               settingsTabButtons[int(SettingsPage::Kosync)], 1);
    for (int index = 0; index <= int(SettingsPage::Battery); ++index)
        settingsPages->addWidget(new QWidget(settingsPages));
    settingsError = new ui::InterfaceLabel(this);
    settingsError->setWordWrap(true);
    settingsError->hide();
    generalRows->addWidget(settingsError);
    if (inputs.library) {
        libraryHint =
                new ui::ModeBanner(strings::get("library.title"),
                                   strings::get("library.settings_hint"), this, Qt::AlignHCenter);
        libraryHint->setObjectName("librarySettingsHint");
        generalRows->addWidget(libraryHint);
    }
    connect(settingsPages, &QStackedWidget::currentChanged, this, [this](int index) {
        if (isVisible() && (!listMode || sectionOpen || zen || subpageFor(SettingsPage(index))))
            ensurePage(SettingsPage(index));
        if (index == int(SettingsPage::Battery))
            batteryView.refresh();
        // Zen and subpages have no tab.
        if (index < settingsTabButtons.size())
            settingsTabButtons[index]->setChecked(true);
        optionPage = 0;
    });
    settingsTabButtons.first()->setChecked(true);
    settingsTabs->setAlignment(Qt::AlignTop);
    styleTabs(false);
    fitRail();
    hide();
}

SettingsPage SettingsPanel::currentPage() const
{
    return SettingsPage(settingsPages->currentIndex());
}

void SettingsPanel::selectPage(SettingsPage page)
{
    ensurePage(page);
    settingsPages->setCurrentIndex(int(page));
}

void SettingsPanel::forEachBuiltPage(const std::function<void(SettingsPage)> &visit) const
{
    for (int i = 0; i < settingsPages->count(); ++i) {
        const auto page = SettingsPage(i);
        if (pageIsBuilt(page))
            visit(page);
    }
}

void SettingsPanel::onPageChanged(QObject *context, std::function<void()> changed)
{
    disconnect(pageConnection);
    pageConnection = connect(settingsPages, &QStackedWidget::currentChanged, context,
                             [changed = std::move(changed)](int) { changed(); });
}

bool SettingsPanel::takeFirstFit()
{
    auto *page = settingsPages->currentWidget();
    if (!page || fittedPages.contains(page))
        return false;
    fittedPages.insert(page);
    return true;
}

void SettingsPanel::showMessage(const QString &text)
{
    settingsError->setText(text);
    settingsError->show();
}

void SettingsPanel::clearMessage()
{
    settingsError->clear();
    settingsError->hide();
}

SettingsPanel::DraftSnapshot SettingsPanel::detachForRebuild()
{
    DraftSnapshot drafts;
    if (detached)
        return drafts;
    detached = true;
    disconnect(pageConnection);
    fittedPages.clear();
    drafts.system = systemPage.draft();
    drafts.controls = controlsPage.draft();
    drafts.styling = stylingPage.draft();
    drafts.nitpicks = nitpicksPage.draft();
    disconnectReaderCallbacks();
    return drafts;
}

void SettingsPanel::disconnectReaderCallbacks()
{
    stylingHidden = {};
    hidden = {};
    detachSystemPage();
    detachThemingPage();
    detachControlsPage();
    detachDisplay();
    detachStylingPage();
    detachNitpicks();
    detachDebug();
}

bool SettingsPanel::pageIsBuilt(SettingsPage page) const
{
    return pageStates[int(page)] == PageState::Ready;
}

void SettingsPanel::ensurePage(SettingsPage page)
{
    const int index = int(page);
    if (pageStates[index] != PageState::Empty)
        return;
    pageStates[index] = PageState::Building;
    auto *placeholder = settingsPages->widget(index);
    // Qt queues showing rows added to an already visible layout. Build the
    // selected section while hidden so its first fit measures all visible rows.
    const bool visible = placeholder->isVisible();
    if (visible)
        placeholder->hide();
    QWidget *content = placeholder;
    switch (page) {
    case SettingsPage::Display:
        displayPage.build(content, inputs.animationSupport, inputs.screenRefreshSupported,
                          inputs.readingTimeoutSupported);
        break;
    case SettingsPage::Controls:
        controlsPage.build(content, inputs.lightSupported, inputs.screenBrightness,
                           inputs.warmthSupported);
        break;
    case SettingsPage::Defaults:
        defaultsPage.build(content, [this](DefaultsPage::Restore which) {
            settingsPages->setCurrentIndex(int(SettingsPage::Defaults));
            auto *dialog = restoreConfirmation(which);
            showConfirmation(dialog);
            dialog->setFocus();
        });
        break;
    case SettingsPage::Styling:
        stylingPage.build(content, [this] {
            settingsPages->setCurrentIndex(int(SettingsPage::Normalization));
        });
        stylingPage.setJustificationAvailable(systemPage.debugMode());
        break;
    case SettingsPage::Dictionaries:
        content = dictionaries = new DictionariesPage(settingsPages);
        break;
    case SettingsPage::System:
        buildSystem(content);
        break;
    case SettingsPage::About: {
        std::function<void()> manage;
        if (inputs.checkForUpdate)
            manage = [this] { showUpdateSettings(); };
        content = aboutPage = new AboutPage(settingsPages, std::move(manage), inputs.providerIds,
                                            inputs.updateChannel.trial);
        buildAbout();
        break;
    }
    case SettingsPage::Kosync:
        content = kosync =
                new KosyncPage(settingsPages, inputs.window ? inputs.window : parentWidget(),
                               inputs.keyboard, kosyncSchedule);
        kosync->pageChanged = [this](QWidget *row) {
            optionPage = 0;
            if (isVisible()) {
                fitContent(size());
                showOptionsPageWith(row);
            }
        };
        break;
    case SettingsPage::Debug: {
        auto *rows = new QVBoxLayout(content);
        rows->setContentsMargins(0, 0, 0, 0);
        rows->setSpacing(0);
        debugPage.build(content, rows, inputs.radioSimulation);
        debugPage.showRadioHosts = [this](SimulatedRadios current, DebugPage::RadioChosen chosen) {
            showRadioHosts(current, std::move(chosen));
        };
        debugPage.connectionsChanged = [this](bool shown) { setConnectionsShown(shown); };
        break;
    }
    case SettingsPage::Zen:
        zenPage.build(content, optionsColumn, headingLayout, closeButton, widgetCreated);
        break;
    case SettingsPage::Theming:
        themingPage.build(content, inputs.colorDisplay, inputs.colorSchemes);
        break;
    case SettingsPage::Nitpicks:
        nitpicksPage.build(content, inputs.lightSupported, inputs.warmthSupported,
                           inputs.strongPageTurnRefreshSupported);
        break;
    case SettingsPage::Normalization:
        normalizationPage.build(content, optionsViewport, widgetCreated);
        break;
    case SettingsPage::PowerSavings:
        buildPower(content);
        break;
    case SettingsPage::Battery:
        batteryView.build(content, [this](const BatteryView::Notice &notice) {
            if (sheet)
                return;
            auto *detail = new ui::NoticeModal(
                    parentWidget(), { notice.description, notice.title, {}, "batteryDetailTitle" },
                    { strings::get("common.ok"), "batteryDetailClose" });
            detail->setObjectName("batteryDetail");
            detail->descriptionLabel()->setObjectName("batteryDetailText");
            sheet = detail;
            detail->setGeometry(parentWidget()->rect());
            const auto dismiss = [panel = QPointer<SettingsPanel>(this), detail] {
                if (panel && panel->sheet == detail)
                    panel->dismissSheet();
            };
            detail->dismissed = dismiss;
            connect(detail->primaryButton(), &QAbstractButton::clicked, this, dismiss);
            if (widgetCreated)
                widgetCreated(detail);
            presentSheet();
            detail->primaryButton()->setFocus();
        });
        break;
    }
    if (content != placeholder) {
        // Preserve the selected section and send only its original currentChanged.
        const qt::SignalBlocker block(settingsPages);
        const bool selected = settingsPages->currentWidget() == placeholder;
        settingsPages->insertWidget(index, content);
        if (selected)
            settingsPages->setCurrentWidget(content);
        settingsPages->removeWidget(placeholder);
        delete placeholder;
    } else if (visible) {
        content->show();
    }
    content->installEventFilter(this);
    if (page == SettingsPage::Controls || page == SettingsPage::System)
        updateFeatureOptions();
    pageStates[index] = PageState::Ready;
    if (page == SettingsPage::System)
        systemPage.showDraft();
    pageReady(page);
    if (widgetCreated)
        widgetCreated(content);
}

void SettingsPanel::bindReader(const SettingsPanelInputs &readerInputs,
                               std::function<void(SettingsPage)> binding)
{
    if (!detached) {
        detachSystemPage();
        detachThemingPage();
        detachControlsPage();
        detachStylingPage();
        detachDebug();
    }
    if (activeChoices)
        activeChoices->chosen = {};
    if (stylingSheet)
        stylingSheet->retire();
    if (fontSheet)
        fontSheet->release();
    detachDisplay();
    disconnect(acknowledgmentsConnection);
    disconnect(debugProgressConnection);
    if (kosync)
        kosync->detach();
    detached = false;
    inputs = readerInputs;
    bindPage = std::move(binding);
    refreshDebugTab();
    // A binding can build another page. ensurePage binds that page itself.
    const auto existing = pageStates;
    for (std::size_t index = 0; index < existing.size(); ++index)
        if (existing[index] == PageState::Ready)
            pageReady(SettingsPage(index));
}

void SettingsPanel::pageReady(SettingsPage page)
{
    Q_ASSERT(pageIsBuilt(page));
    if (page == SettingsPage::About) {
        auto *context = inputs.window ? inputs.window : this;
        if (inputs.acknowledgmentsRequested)
            acknowledgmentsConnection =
                    aboutPage->onAcknowledgments(context, inputs.acknowledgmentsRequested);
        if (debugProgress && inputs.debugProgressRequested)
            debugProgressConnection = connect(debugProgress, &QPushButton::clicked, context,
                                              inputs.debugProgressRequested);
    }
    if (page == SettingsPage::Kosync && inputs.bindKosync)
        inputs.bindKosync(*kosync);
    if (page == SettingsPage::Controls && inputs.bindControls)
        inputs.bindControls(controlsPage);
    if (page == SettingsPage::Display && inputs.bindDisplay)
        inputs.bindDisplay(displayPage);
    if (page == SettingsPage::Defaults)
        defaultsPage.bind(inputs.defaults);
    if (page == SettingsPage::System && inputs.bindSystem)
        inputs.bindSystem(systemPage);
    if (page == SettingsPage::Dictionaries && inputs.bindDictionaries)
        inputs.bindDictionaries(*dictionaries);
    if (page == SettingsPage::Debug && inputs.bindDebug)
        inputs.bindDebug(debugPage);
    if (page == SettingsPage::Battery && inputs.bindBattery)
        inputs.bindBattery(batteryView);
    if (page == SettingsPage::Styling && inputs.bindStyling)
        inputs.bindStyling(stylingPage);
    if (page == SettingsPage::Nitpicks)
        nitpicksPage.bind(inputs.nitpicks, *this);
    if (page == SettingsPage::Normalization)
        normalizationPage.chosen = [this](QJsonObject value) {
            stylingPage.chooseNormalization(std::move(value));
        };
    if (page == SettingsPage::Theming && inputs.bindTheming)
        inputs.bindTheming(themingPage);
    if (page == SettingsPage::Zen)
        zenPage.bind(inputs.warmthSupported,
                     { inputs.zenDarkChanged, inputs.zenLightRequested,
                       [this] {
                           displayPage.leaveZen();
                           if (inputs.zenLeft)
                               inputs.zenLeft();
                           setZenLayout(false);
                           if (refitRequested)
                               refitRequested();
                       },
                       [this] {
                           returnOptionPage = optionPage;
                           settingsPages->setCurrentIndex(int(SettingsPage::About));
                           if (refitRequested)
                               refitRequested();
                       } });
    if (bindPage)
        bindPage(page);
}

void SettingsPanel::buildSystem(QWidget *page)
{
    SystemPage::Router router;
    router.hiddenFeatures = [this] { showDisabledFeatures(); };
    router.theming = [this] { settingsPages->setCurrentIndex(int(SettingsPage::Theming)); };
    router.nitpicks = [this] { settingsPages->setCurrentIndex(int(SettingsPage::Nitpicks)); };
    router.powerSavings = [this] {
        settingsPages->setCurrentIndex(int(SettingsPage::PowerSavings));
    };
    router.automaticOpening = [this](bool on) {
        if (on) {
            if (automaticOpeningChosen)
                automaticOpeningChosen(true);
            return;
        }
        auto *dialog = automaticOpeningConfirmation();
        showConfirmation(dialog);
        dialog->secondaryButton()->setFocus();
    };
    router.libraryVisibility = [this](bool on) {
        if (showKobaltLibraryChosen)
            showKobaltLibraryChosen(on);
    };
    router.confirmGrayscale = [this] {
        auto *dialog = confirmation(
                grayscaleDialog, "settingsGrayscaleConfirmation",
                { strings::get("settings.system_grayscale_warning"),
                  strings::get("settings.system_grayscale_title"),
                  {} },
                { strings::get("common.cancel"), "settingsKeepColors" },
                { strings::get("settings.system_grayscale_confirm"), "settingsConfirmGrayscale" },
                [this] { dismissGrayscaleConfirmation(); },
                [this] {
                    systemPage.confirmGrayscale();
                    dismissGrayscaleConfirmation();
                });
        showConfirmation(dialog);
        dialog->secondaryButton()->setFocus();
    };
    router.showDebug = [this]() { refreshDebugTab(); };
    systemPage.build(page, inputs, router);
}

void SettingsPanel::buildPower(QWidget *page)
{
    std::function<void()> openBattery;
    if (inputs.bindBattery)
        openBattery = [this] { settingsPages->setCurrentIndex(int(SettingsPage::Battery)); };
    systemPage.buildPower(page, inputs, openBattery, [this] {
        auto *dialog = standbyConfirmation();
        showConfirmation(dialog);
        dialog->secondaryButton()->setFocus();
    });
}

void SettingsPanel::buildAbout()
{
    auto *aboutLayout = static_cast<QGridLayout *>(aboutPage->layout());
    if (inputs.debugProgressAvailable) {
        auto *debugRow = kobalt::ui::horizontalRow();
        aboutLayout->addLayout(debugRow, 0, 0, Qt::AlignRight | Qt::AlignBottom);
        debugProgress = actionButton(aboutPage, debugRow, "settingsDebugProgress", {});
        const auto label = strings::get("reader.debug_progress");
        debugProgress->setAccessibleName(label);
        debugProgress->setToolTip(label);
        kobalt::ui::iconAction(debugProgress, ui::ControlIcon::Debug, label);
        debugProgress->setFixedWidth(metrics::control::iconButtonWidth);
        ui::setTreeLook(debugProgress,
                        ui::Look()
                                .padded(0)
                                .unedged()
                                .widths(metrics::control::stepSize, metrics::control::stepSize)
                                .fixedHeight(metrics::control::stepSize));
        debugProgress->setFixedSize(metrics::control::stepSize, metrics::control::stepSize);
    }
}

void SettingsPanel::setConnectionsShown(bool shown)
{
    connectionsShown = shown;
    // Visible with the close cell, but not beside the back cell.
    connectionsButton->setVisible(shown && !closeButton->isHidden() && backButton->isHidden());
}

void SettingsPanel::showRadioHosts(SimulatedRadios current,
                                   std::function<void(SimulatedRadios)> chosen)
{
    if (sheet)
        return;
    auto *choices = openChoiceSheet("settingsDebugRadioHosts", strings::get("debug.radio_host"),
                                    strings::get("debug.radio_host_description"));
    DebugPage::populateRadioHosts(choices);
    presentChoices(int(current),
                   [chosen = std::move(chosen)](int index) { chosen(SimulatedRadios(index)); });
}

void SettingsPanel::selectTheme(const QString &theme, const InterfaceStyle &style)
{
    selectedTheme = theme;
    themingPage.setTheme(style, { inputs.colorDisplay, inputs.colorSchemes, inputs.brand });
}

void SettingsPanel::showThemeChoices(ThemeChoice kind, const InterfaceStyle &style,
                                     std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    QString name, current, title;
    QStringList ids;
    switch (kind) {
    case ThemeChoice::Icons:
        name = QStringLiteral("settingsIconTheme");
        title = strings::get("settings.icon_theme");
        ids = ui::iconStyleIds();
        current = ui::iconStyleId(style.icons);
        break;
    case ThemeChoice::IconColor:
        name = QStringLiteral("settingsIconColor");
        title = strings::get("settings.icon_colors");
        ids = QStringList{ "default", "monochrome", "color", "nickel_red", "nickel_blue" };
        current = ui::iconColorId(style.iconColor);
        break;
    case ThemeChoice::Palette:
        name = QStringLiteral("settingsColorTheme");
        title = strings::get("settings.palette");
        ids = QStringList{ "grayscale", "blue", "sage", "sepia" };
        current = style.palette;
        break;
    }
    auto *choices = openChoiceSheet(name, title);
    ThemingPage::populateThemes(choices, name, ids, kind, style,
                                { inputs.colorDisplay, inputs.colorSchemes, inputs.brand });
    presentChoices(ids.indexOf(current), [ids, current, chosen](int index) {
        if (ids[index] != current)
            chosen(ids[index]);
    });
}

void SettingsPanel::styleTabs(bool list)
{
    // Rail tabs stack an icon over an uppercase label. List rows put the icon
    // beside the label, as Settings rows do, and show no selection.
    const int height = list ? int(chrome::listActionHeight) : int(chrome::railRowHeight);
    for (auto *button : settingsTabButtons) {
        button->setText(list ? button->label : button->label.toUpper());
        button->setFixedHeight(height);
        button->setIconConfiguration({ button->glyph });
        button->setIconSize(QSize(chrome::tabIcon, chrome::tabIcon));
        const bool beside = list || shortRail;
        button->setIconLabelGap(beside ? int(chrome::inset) : int(chrome::tabGap));
        button->setIconAboveLabel(!beside);
        button->setContentAlignment(beside ? Qt::AlignLeft : Qt::AlignHCenter);
        // A list shows no selection; the rail marks the open section.
        button->setCheckable(!list);
        auto *chevron = button->findChild<QWidget *>("settingsSectionChevron");
        if (!chevron && list)
            chevron = new SectionChevron(button);
        if (chevron)
            chevron->setVisible(list);
        const int border = metrics::control::border;
        auto look = ui::looks::font(list ? int(chrome::labelText) : int(chrome::tabText))
                            .fixedHeight(height - border)
                            .edged(QMargins(0, 0, list ? 0 : border, border), ui::Tone::Divider)
                            .leftAligned()
                            .padded(0, list ? int(chrome::inset) : int(chrome::railInset))
                            .filled(ui::Tone::Paper)
                            .inked(ui::Tone::Ink);
        if (list)
            look.pressed = { ui::Tone::Pressed, ui::Tone::Ink, ui::Tone::Inherit };
        else {
            look.sideTone(Qt::RightEdge, ui::Tone::Ink);
            look.checked = look.pressed = { ui::Tone::Ink, ui::Tone::Paper, ui::Tone::Inherit };
        }
        ui::setLook(button, look);
    }
    const int current = settingsPages->currentIndex();
    if (!list && current >= 0 && current < settingsTabButtons.size())
        settingsTabButtons[current]->setChecked(true);
}

void SettingsPanel::styleRailEdge(bool rail)
{
    if (railEdge == rail)
        return;
    railEdge = rail;
    // Without the rail the rule goes, but the pages keep its inset, as they
    // did when a sheet property hid the rule.
    ui::setLook(settingsPages,
                ui::Look().edged(QMargins(metrics::control::border, 0, 0, 0),
                                 rail ? ui::Tone::Ink : ui::Tone::Transparent));
    const auto left = rail ? ui::Edges(Qt::LeftEdge) : ui::Edges();
    static_cast<ui::Panel *>(optionsViewport)->setEdges(left);
    optionsPager->previous->setRule(left | Qt::RightEdge);
}

int SettingsPanel::fitContent(QSize availableSize)
{
    int fixedHeight = chrome::actionHeight;
    if (libraryHint) {
        const int height = libraryHint->preferredHeight(availableSize.width());
        libraryHint->setFixedHeight(height);
        fixedHeight += height;
    }
    const bool narrow = isNarrowWidth(availableSize.width(), ui::density());
    const bool shortScreen =
            !narrow && parentWidget() && isShortHeight(parentWidget()->height(), ui::density());
    if (shortScreen != shortRail) {
        shortRail = shortScreen;
        styleTabs(false);
    }
    if (narrow != listMode) {
        listMode = narrow;
        // Turning narrow while a section shows keeps that section open, so
        // a rotation does not close an open editor. Settings opens on the list.
        sectionOpen = listMode && isVisible();
        styleTabs(listMode);
    }
    // Zen mode has no rail or section list: its page fills the width, and
    // About, opened from it, has a back cell, as an opened section has.
    const bool zenPageShown = zen && settingsPages->currentIndex() == int(SettingsPage::Zen);
    const bool sectionShown = zen ? !zenPageShown : listMode && sectionOpen;
    const auto page = currentPage();
    const auto *subpage = subpageFor(page);
    const bool theming = page == SettingsPage::Theming;
    const bool normalization = page == SettingsPage::Normalization;
    const bool battery = page == SettingsPage::Battery;
    const bool showList = !subpage && !zen && listMode && !sectionOpen;
    const bool rail = !subpage && !zen && !listMode;
    tabRail->setVisible(rail || showList);
    styleRailEdge(rail);
    optionsColumn->setVisible(!showList);
    backButton->setVisible(sectionShown || subpage);
    closeButton->setVisible(!sectionShown || subpage);
    searchButton->setVisible(!zen && bool(inputs.keyboard));
    connectionsButton->setVisible(connectionsShown && !sectionShown && !subpage);
    settingsTitle->setText(subpage ? strings::get(subpage->titleKey)
                                   : sectionShown
                                   ? settingsTabButtons[settingsPages->currentIndex()]->label
                                   : strings::get("settings.title"));
    if (!showList)
        ensurePage(SettingsPage(settingsPages->currentIndex()));
    normalizationPage.setPresetVisible(normalization);
    zenPage.setMarkVisible(zen);
    if (showList) {
        zenPage.fitLeave(false, false, widgetCreated);
        tabRail->setFixedWidth(availableSize.width());
        optionsPager->hide();
        return availableSize.height();
    }
    if (rail)
        fitRail(availableSize.height() - fixedHeight);
    const int fullWidth = qMax(1, availableSize.width() - (rail ? tabRail->width() : 0));
    const int leaveHeight = zenPage.fitLeave(
            zenPageShown, availableSize.width() > availableSize.height(), widgetCreated);
    auto *content = settingsPages->currentWidget();
    content->ensurePolished();
    auto *rows = content->layout();
    const auto measure = [&](int width) {
        if (content == kosync)
            kosync->fitWidth(width);
        return qMax(rows->minimumSize().height(),
                    rows->hasHeightForWidth() ? rows->totalHeightForWidth(width)
                                              : rows->sizeHint().height());
    };
    const bool dictionaries = settingsPages->currentIndex() == int(SettingsPage::Dictionaries);
    settingsPages->ensurePolished();
    const auto frame = settingsPages->contentsMargins();
    const int contentWidth = qMax(1, fullWidth - frame.left() - frame.right());
    if (settingsPages->currentIndex() == int(SettingsPage::Display))
        displayPage.fitWidth(contentWidth);
    const int presetHeight =
            normalization ? normalizationPage.fitPreset(frame.left(), contentWidth) : 0;
    optionsClip->move(0, presetHeight);
    const int availableHeight =
            qMax(1, availableSize.height() - fixedHeight - leaveHeight - presetHeight);
    if (battery)
        batteryView.fit(availableHeight - optionsPager->height());
    const int contentHeight = dictionaries ? availableHeight : measure(contentWidth);
    const bool overflow = contentHeight > availableHeight;
    const int panelHeight = availableHeight;
    pageHeight = qMax(1, panelHeight - (overflow ? optionsPager->height() : 0));
    optionsViewport->setFixedHeight(presetHeight + pageHeight);
    settingsPages->setFixedSize(fullWidth, qMax(contentHeight, pageHeight));
    settingsPages->layout()->activate();
    content->setGeometry(settingsPages->contentsRect());
    rows->setGeometry(content->rect());
    optionPages.clear();
    int start = 0, sectionStart = -1;
    bool occupied = false;
    if (overflow) {
        for (int index = 0; index < rows->count(); ++index) {
            auto *item = rows->itemAt(index);
            if (item->isEmpty())
                continue;
            auto *row = item->widget();
            const auto geometry = item->geometry().translated(content->pos());
            if (row && dynamic_cast<ui::ListHeader *>(row)) {
                if (battery && occupied && batteryView.startsPage(row)) {
                    optionPages.append({ start, geometry.top() });
                    start = geometry.top();
                    occupied = false;
                }
                if (sectionStart < 0)
                    sectionStart = geometry.top();
                continue;
            }
            const int top = sectionStart >= 0 ? sectionStart : geometry.top();
            const int bottom = geometry.bottom() + 1;
            // Keep section headings with their first option, and a row marked
            // keepWithNext with the row after it.
            int groupBottom = theming ? themingPage.groupBottom(row, bottom) : bottom;
            auto *last = row;
            for (int next = index + 1;
                 next < rows->count() && last && last->property("keepWithNext").toBool(); ++next) {
                auto *following = rows->itemAt(next);
                if (following->isEmpty())
                    break;
                groupBottom = following->geometry().translated(content->pos()).bottom() + 1;
                last = following->widget();
            }
            const int requiredBottom = groupBottom - top <= pageHeight ? groupBottom : bottom;
            if (requiredBottom - start > pageHeight && top > start && occupied) {
                optionPages.append({ start, top });
                start = top;
            }
            // Unusually tall content still needs every part to be reachable.
            while (bottom - start > pageHeight) {
                optionPages.append({ start, start + pageHeight });
                start += pageHeight;
            }
            sectionStart = -1;
            occupied = true;
        }
    }
    optionPages.append({ start, overflow ? qMax(start + 1, contentHeight) : pageHeight });
    // Keep the About button and credit together on short screens.
    // Tall screens retain the existing centered layout.
    if (overflow && settingsPages->currentIndex() == int(SettingsPage::About)) {
        const auto starts = aboutPage->pageStarts(pageHeight);
        optionPages.clear();
        for (int i = 0; i < starts.size(); ++i)
            optionPages.append({ starts[i], starts.value(i + 1, contentHeight) });
    }
    pagedRows = pageRows();
    showOptionsPage(optionPage);
    return panelHeight + fixedHeight + leaveHeight + presetHeight;
}

QVector<QRect> SettingsPanel::pageRows() const
{
    QVector<QRect> result;
    auto *rows =
            settingsPages->currentWidget() ? settingsPages->currentWidget()->layout() : nullptr;
    if (!rows)
        return result;
    for (int index = 0; index < rows->count(); ++index)
        if (!rows->itemAt(index)->isEmpty())
            result.append(rows->itemAt(index)->geometry());
    return result;
}

bool SettingsPanel::eventFilter(QObject *watched, QEvent *event)
{
    // The page's layout handles the request after this filter. Compare the
    // rows once it has, and refit only when one moved or changed height.
    if (event->type() == QEvent::LayoutRequest && watched == settingsPages->currentWidget()
        && isVisible() && optionPages.size() > 1 && !repaginateQueued && refitRequested) {
        repaginateQueued = true;
        qt::later(0, this, [this] {
            repaginateQueued = false;
            if (isVisible() && pageRows() != pagedRows && refitRequested)
                refitRequested();
        });
    }
    return ui::Panel::eventFilter(watched, event);
}

void SettingsPanel::setZenLayout(bool value)
{
    if (zen != value) {
        zen = value;
        // Zen mode opens on its page; leaving it shows Display first.
        settingsPages->setCurrentIndex(int(zen ? SettingsPage::Zen : SettingsPage::Display));
        styleTabs(listMode);
    } else if (zen) {
        settingsPages->setCurrentIndex(int(SettingsPage::Zen));
    }
}

void SettingsPanel::setZenLightAvailable(bool available)
{
    if (zenPage.setLightAvailable(available) && zen && isVisible() && refitRequested)
        refitRequested();
}

void SettingsPanel::setZenSync(bool ready, bool enabled, const QString &last,
                               const QString &automatic)
{
    const bool show = features::enabled(featurePreferences, features::Kosync) && ready;
    if (zenPage.setSync(show, enabled, last, automatic) && zen && isVisible() && refitRequested)
        refitRequested();
}

void SettingsPanel::goBack()
{
    if (search && search->isVisible())
        search->dismiss();
    else if (backButton->isVisible())
        backButton->click();
    else
        closeButton->click();
}

void SettingsPanel::openSearch()
{
    ui::PanelTiming timing("settings-search");
    clearSearchMark();
    if (!search) {
        search = new SettingsSearch(this, inputs.keyboard, [this](QWidget *row) {
            if (widgetCreated)
                widgetCreated(row);
        });
        search->closed = [this] {
            heading->show();
            sections->show();
        };
        search->selected = [this](SettingsPage page, const QString &name) {
            revealSetting(page, name);
        };
        search->indexPage = [this](SettingsPage page) { indexSearchPage(page); };
        if (widgetCreated)
            widgetCreated(search);
    }
    timing.stage("build");
    // Read the rows again each time since feature visibility can change.
    QList<SettingsPage> pages;
    for (int i = 0; i < settingsTabButtons.size(); ++i)
        if (!settingsTabButtons[i]->isHidden() && settingsTabButtons[i]->isEnabled())
            pages.append(SettingsPage(i));
    for (const auto &subpage : subpages)
        if (subpage.page != SettingsPage::Battery)
            pages.append(subpage.page);
    heading->hide();
    sections->hide();
    search->setGeometry(rect());
    search->open(pages);
    timing.finish(search);
}

void SettingsPanel::indexSearchPage(SettingsPage page)
{
    if (const auto *subpage = subpageFor(page)) {
        auto *parent = settingsPages->widget(int(subpage->parent));
        auto *button = parent->findChild<QAbstractButton *>(subpage->button);
        if (!button || button->isHidden())
            return;
        ensurePage(page);
        const auto path = settingsTabButtons[int(subpage->parent)]->label + QStringLiteral(" › ")
                + button->text();
        if (page == SettingsPage::Normalization)
            search->addEntry(page, path, "settingsNormalizationPresetHeading",
                             strings::get("settings.normalization_preset"),
                             strings::get("settings.beautifier_description"));
        search->addPage(page, path, settingsPages->widget(int(page)));
    } else {
        auto *tab = settingsTabButtons[int(page)];
        // The catalog and About have no list of setting rows. Leave their
        // contents deferred until the reader chooses one of these destinations.
        if (page == SettingsPage::Dictionaries) {
            search->addEntry(page, tab->label, {}, tab->accessibleName());
            return;
        }
        if (page == SettingsPage::About) {
            if (inputs.checkForUpdate)
                search->addEntry(page, tab->label, "manageUpdates",
                                 strings::get("about.manage_updates_button"));
            return;
        }
        ensurePage(page);
        if (page == SettingsPage::Kosync)
            kosync->addSearchEntries(*search, tab->label);
        else
            search->addPage(page, tab->label, settingsPages->widget(int(page)));
    }
}

void SettingsPanel::revealSetting(SettingsPage page, const QString &name)
{
    clearSearchMark();
    sectionOpen = listMode;
    const bool same = currentPage() == page;
    selectPage(page);
    if (same && refitRequested)
        refitRequested();
    if (page == SettingsPage::Kosync && kosync) {
        kosync->reveal(name);
        if (kosync->tabOpened)
            kosync->tabOpened();
    }
    // Display can swap cells for full-width rows during the fit. The visible
    // control keeps its name, so resolve it only after the new page is laid out.
    if (name.isEmpty())
        return;
    auto *row = optionsViewport->findChild<QWidget *>(name);
    if (!row || !row->isVisibleTo(optionsViewport))
        return;
    showOptionsPageWith(row);
    searchMark = search->markResult(row);
}

void SettingsPanel::clearSearchMark()
{
    delete searchMark;
}

void SettingsPanel::openTheming()
{
    sectionOpen = listMode;
    returnOptionPage = 0;
    ensurePage(SettingsPage::System);
    settingsPages->setCurrentIndex(int(SettingsPage::System));
    settingsPages->setCurrentIndex(int(SettingsPage::Theming));
}

void SettingsPanel::openDisplay()
{
    sectionOpen = listMode;
    returnOptionPage = 0;
    ensurePage(SettingsPage::Display);
    settingsPages->setCurrentIndex(int(SettingsPage::Display));
}

void SettingsPanel::showOptionsPageWith(QWidget *row)
{
    auto *content = settingsPages->currentWidget();
    if (!row || !content || !content->isAncestorOf(row))
        return;
    const int top = row->mapTo(settingsPages, QPoint()).y();
    for (int page = 0; page < optionPages.size(); ++page)
        if (top < optionPages[page].second) {
            showOptionsPage(page);
            return;
        }
}

void SettingsPanel::showOptionsPage(int page)
{
    if (optionPages.isEmpty())
        return;
    if (optionPage != page)
        clearSearchMark();
    optionPage = qBound(0, page, int(optionPages.size()) - 1);
    const auto range = optionPages[optionPage];
    optionsClip->resize(settingsPages->width(), qMin(pageHeight, range.second - range.first));
    settingsPages->move(0, -range.first);
    optionsPager->setPage(optionPage, optionPages.size());
    const int used = optionsClip->height();
    const int gap = pageHeight - used;
    optionsPager->setBlankArea(
            { optionsClip->mapTo(optionsPager->parentWidget(), QPoint(chrome::inset, used)),
              QSize(qMax(1, settingsPages->width() - 2 * chrome::inset), gap) });
}

SettingsPanel::~SettingsPanel()
{
    detachSystemPage();
    detachThemingPage();
    detachControlsPage();
    detachStylingPage();
    detachDebug();
    delete restoreDialog;
    delete restorePresetsDialog;
    delete restoreBookDialog;
    delete standbyDialog;
    delete grayscaleDialog;
    delete automaticOpeningDialog;
    // The host owns these siblings. Deleting the active sheet also clears
    // any cached QPointer to it.
    delete sheet.data();
    for (const auto &saved : choiceSheets)
        delete saved.overlay;
    delete fontSheet;
}

namespace {
void retireChoiceSheet(ui::ModalOverlay *overlay)
{
    overlay->dismissed = {};
    // A selection callback can reopen the chooser before its click returns.
    // Only the replacement should be found by name while the old sheet waits.
    for (auto *widget : overlay->findChildren<QWidget *>())
        widget->setObjectName({});
    overlay->setObjectName({});
    overlay->deleteLater();
}

} // namespace

void SettingsPanel::showFontChoices(const QString &title, const QVector<ReadingFont> &fonts,
                                    const QString &current, const QString &emptyLabel,
                                    bool interfaceFonts,
                                    std::function<void(const QString &)> chosen,
                                    bool sideloadedFirst)
{
    if (sheet || fonts.isEmpty())
        return;
    auto *popup = fontSheet.data();
    if (popup && !popup->accepts(fonts.size())) {
        retireChoiceSheet(popup);
        popup = nullptr;
    }
    if (!popup) {
        popup = new SettingsFontSheet(parentWidget());
        fontSheet = popup;
        popup->dismissed = [panel = QPointer<SettingsPanel>(this), popup] {
            if (panel && panel->sheet == popup)
                panel->dismissSheet();
        };
    }
    sheet = popup;
    popup->setObjectName("settingsFontPopup");
    popup->configure(title, fonts, current, emptyLabel, interfaceFonts, sideloadedFirst,
                     std::move(chosen));
    presentSheet();
}

void SettingsPanel::releaseFontChoice()
{
    fontSheet.data()->release();
}

void SettingsPanel::showDictionaryAlignments(const QString &current,
                                             std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    const QString name = QStringLiteral("settingsDictionaryAlignment");
    const QStringList alignments{ "default", "left", "center", "right" };
    auto *choices = openChoiceSheet(name, strings::get("settings.dictionary_alignment"));
    if (choices->options().isEmpty())
        for (const auto &alignment : alignments)
            choices->add(name + "_" + alignment, ThemingPage::dictionaryAlignmentLabel(alignment));
    presentChoices(alignments.indexOf(current),
                   [alignments, chosen](int index) { chosen(alignments[index]); });
}

void SettingsPanel::showWebSearchProviders(const QString &current,
                                           std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    const QString name = QStringLiteral("settingsWebSearchProvider");
    auto *choices = openChoiceSheet(name, strings::get("settings.web_search_provider"));
    if (choices->options().isEmpty())
        for (const auto &provider : websearch::providers)
            choices->add(name + "_" + QLatin1String(provider.id), strings::get(provider.label),
                         strings::get(provider.description));
    presentChoices(qMax(0, websearch::providerIndex(current)),
                   [chosen](int index) { chosen(QLatin1String(websearch::providers[index].id)); });
}

void SettingsPanel::showReadingTimeout(int current, std::function<void(int)> chosen)
{
    if (sheet)
        return;
    const QString name = QStringLiteral("settingsReadingTimeout");
    auto *choices = openChoiceSheet(name, strings::get("settings.reading_timeout"),
                                    strings::get("settings.reading_timeout_description"));
    if (choices->options().isEmpty())
        for (int minutes : readingTimeout::choices)
            choices->add(name + "_" + QString::number(minutes),
                         DisplayPage::readingTimeoutLabel(minutes));
    const auto &values = readingTimeout::choices;
    presentChoices(int(std::find(values.begin(), values.end(), current) - values.begin()),
                   [chosen](int index) { chosen(readingTimeout::choices[index]); });
}

ui::RadioList *SettingsPanel::openChoiceSheet(const QString &name, const QString &title,
                                              const QString &hint, const QString &titleName,
                                              QVariantList inputs)
{
    inputs << title << hint;
    inputs.append(choiceSheetAppearance(parentWidget()));
    auto &saved = choiceSheets[name];
    if (!saved.overlay || !saved.list || saved.inputs != inputs) {
        if (saved.overlay)
            retireChoiceSheet(saved.overlay);
        const auto made = ui::makeChoiceSheet(parentWidget(), name, title, hint, titleName);
        saved.overlay = made.overlay;
        saved.list = made.list;
        saved.inputs = std::move(inputs);
        made.overlay->dismissed = [panel = QPointer<SettingsPanel>(this), overlay = made.overlay] {
            if (panel && panel->sheet == overlay)
                panel->dismissSheet();
        };
    }
    sheet = saved.overlay;
    sheet->setGeometry(parentWidget()->rect());
    activeChoices = saved.list;
    return activeChoices;
}

void SettingsPanel::presentChoices(int current, std::function<void(int)> chosen)
{
    activeChoices->setCurrent(current);
    activeChoices->chosen = [this, chosen = std::move(chosen)](int index) {
        dismissSheet();
        chosen(index);
    };
    ui::fitChoiceSheet(sheet, activeChoices);
    presentSheet();
}

void SettingsPanel::showDictionaryFontSizes(int current, const QString &family, bool customFont,
                                            std::function<void(int)> chosen, int weight)
{
    if (sheet)
        return;
    // The largest sample leaves no room for "Extra large" on a phone, or once
    // the interface text grows.
    const bool compact =
            isPhoneScreen(parentWidget()->size(), ui::density()) || ui::textScale() > 1;
    auto *choices = openChoiceSheet("settingsDictionaryFontSize",
                                    strings::get("settings.dictionary_font_size"), {}, {},
                                    { family, customFont, compact, weight,
                                      ui::privateLayoutKey(ReadingCard::bodyFont(family, 100)) });
    if (choices->options().isEmpty()) {
        choices->setMinimumRowHeight(metrics::list::oneLine);
        for (int percent : appearance::dictionaryFontSizes) {
            auto *option = choices->add(QString("settingsDictionaryFontSize%1").arg(percent),
                                        ThemingPage::dictionaryFontSizeLabel(percent, compact));
            option->setAccessibleName(ThemingPage::dictionaryFontSizeLabel(percent));
            const auto font = ReadingCard::bodyFont(family, percent);
            const int lineHeight = ReadingCard::bodyLineHeight(percent, customFont);
            const auto sample = strings::get("settings.dictionary_font_sample");
            auto *preview = new QWidget(option);
            preview->setObjectName(QString("settingsDictionaryFontPreview%1").arg(percent));
            const int padding = ui::px(12);
            auto *layout = new QHBoxLayout(preview);
            layout->setContentsMargins(padding, padding, padding, padding);
            auto *label = new ui::SampleLabel(preview);
            label->optical = true;
            label->setAppearance({ weight });
            label->setTextFormat(Qt::PlainText);
            label->setFont(font);
            label->setText(sample);
            ui::setTreeLook(label,
                            ui::Look()
                                    .typeface(ui::Face::Named, font.family())
                                    .size(font.pixelSize())
                                    .strong(false)
                                    .transparent()
                                    .unedged());
            label->ensurePolished();
            layout->addWidget(label);
            const auto sampleFont = label->font();
            const int height =
                    qCeil(ui::interfaceLineHeight(sampleFont) * qMax(100, lineHeight) / 100.0)
                    + 2 * padding;
            const int textWidth = ui::interfaceTextWidth(sample, sampleFont);
            option->setPreview(preview, { textWidth + 2 * padding, height });
        }
    }
    const auto &sizes = appearance::dictionaryFontSizes;
    presentChoices(int(std::find(sizes.begin(), sizes.end(), current) - sizes.begin()),
                   [chosen](int index) { chosen(appearance::dictionaryFontSizes[index]); });
}

void SettingsPanel::showTextWeights(bool headerFooter, int current, const QFont &sampleFont,
                                    std::function<void(int)> chosen, int dictionaryWeight)
{
    if (sheet)
        return;
    const auto name =
            QString::fromLatin1(headerFooter ? "settingsHeaderFooterWeight" : "settingsUiWeight");
    const auto title = strings::get("settings.ui_font_weight");
    const int base = ui::interfaceBaseWeight();
    const QVector<int> weights{ 0, 2, 4, 6, 8 };
    QString hint;
    if (!headerFooter && dictionaryWeight > current) {
        hint = strings::get(dictionaryWeight >= weights.last()
                                    ? "settings.dictionary_weight_limit"
                                    : "settings.dictionary_weight_minimum")
                       .arg(dictionaryWeight);
    }
    auto *choices = openChoiceSheet(name, title, hint, name + QStringLiteral("Title"),
                                    { sampleFont, base });
    ThemingPage::populateWeights(choices, name, weights, headerFooter, sampleFont, base);
    presentChoices(weights.indexOf(current),
                   [weights, chosen](int index) { chosen(weights[index]); });
}

QString SettingsPanel::columnSpacingLabel(int percent)
{
    return percent == defaultColumnSpacingPercent
            ? strings::get("settings.column_spacing_default")
            : QString::number(percent / 100.0, 'f', 1) + QChar(0x00d7);
}

QString SettingsPanel::timeRemainingFormatLabel(const QString &format)
{
    return strings::get(format == "approximate" ? "settings.time_remaining_approximate"
                                                : "settings.time_remaining_detailed");
}

QString SettingsPanel::paginationLabel(const QString &mode)
{
    return strings::get(("settings.pagination_" + mode).toLatin1().constData());
}

void SettingsPanel::showPagination(const QString &current,
                                   std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    auto *choices = openChoiceSheet("settingsPagination", strings::get("settings.pagination"),
                                    strings::get("settings.pagination_description"));
    const auto &modes = renderingMode::paginationValues();
    if (choices->options().isEmpty())
        for (const auto &mode : modes)
            choices->add("settingsPagination_" + mode, paginationLabel(mode),
                         strings::get(("settings.pagination_" + mode + "_description")
                                              .toLatin1()
                                              .constData()));
    presentChoices(qMax(0, modes.indexOf(current)),
                   [chosen](int index) { chosen(renderingMode::paginationValues().at(index)); });
}

QString SettingsPanel::menuReadingTimeLabel(const QString &mode)
{
    if (mode == "today")
        return strings::get("activity.today");
    return strings::get(mode == "off" ? "common.off" : "stats.session");
}

void SettingsPanel::showMenuReadingTime(const QString &current,
                                        std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    auto *choices =
            openChoiceSheet("settingsMenuReadingTime", strings::get("settings.menu_reading_time"),
                            strings::get("settings.menu_reading_time_description"));
    const auto &modes = appearance::menuReadingTimes();
    if (choices->options().isEmpty()) {
        const auto preview = strings::get("settings.menu_reading_time_preview");
        choices->add("settingsMenuReadingTime_session", menuReadingTimeLabel("session"),
                     preview.arg(strings::get("reader.session_minutes").arg(12)));
        choices->add("settingsMenuReadingTime_today", menuReadingTimeLabel("today"),
                     preview.arg(strings::get("reader.today_minutes").arg(45)));
        choices->add("settingsMenuReadingTime_off", menuReadingTimeLabel("off"),
                     strings::get("settings.menu_reading_time_off"));
    }
    presentChoices(qMax(0, modes.indexOf(current)),
                   [chosen](int index) { chosen(appearance::menuReadingTimes()[index]); });
}

void SettingsPanel::showTimeRemainingFormats(const QString &current,
                                             std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    auto *choices = openChoiceSheet("settingsTimeRemainingFormat",
                                    strings::get("settings.time_remaining_format"),
                                    strings::get("settings.time_remaining_format_description"));
    const QStringList formats{ "detailed", "approximate" };
    if (choices->options().isEmpty())
        for (const auto &format : formats)
            choices->add(QString("settingsTimeRemainingFormat_%1").arg(format),
                         timeRemainingFormatLabel(format),
                         strings::get(QString("settings.time_remaining_%1_description")
                                              .arg(format)
                                              .toLatin1()
                                              .constData()));
    presentChoices(formats.indexOf(current),
                   [chosen, formats](int index) { chosen(formats[index]); });
}

QString SettingsPanel::secondaryNumberLabel(const QString &style)
{
    return strings::get(("settings.secondary_" + style).toLatin1().constData());
}

void SettingsPanel::showSecondaryNumbers(const QString &current,
                                         std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    auto *choices =
            openChoiceSheet("settingsSecondaryNumbers", strings::get("settings.secondary_numbers"),
                            strings::get("settings.secondary_numbers_hint"));
    const auto &styles = secondaryNumberStyles();
    if (choices->options().isEmpty())
        for (const auto &style : styles) {
            QStringList front, back;
            // One main-text page between two 27-page sections.
            for (int n : { 1, 2, 27 }) {
                front.append(bookPageLabel(n - 1, 27, 27, style));
                back.append(bookPageLabel(27 + n, 27, 27, style));
            }
            choices->add("settingsSecondaryNumbers_" + style, secondaryNumberLabel(style),
                         strings::get("settings.secondary_preview")
                                 .arg(front.join(", "), back.join(", ")));
        }
    presentChoices(styles.indexOf(current),
                   [chosen](int index) { chosen(secondaryNumberStyles()[index]); });
}

QString SettingsPanel::percentageFormatLabel(const QString &format)
{
    return strings::get(format == "decimal" ? "settings.percentage_decimal"
                                            : "settings.percentage_whole");
}

void SettingsPanel::showPercentageFormats(const QString &current,
                                          std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    auto *choices =
            openChoiceSheet("settingsPercentageFormat", strings::get("settings.percentage_format"),
                            strings::get("settings.percentage_format_description"));
    const QStringList formats{ "whole", "decimal" };
    if (choices->options().isEmpty()) {
        choices->add(QStringLiteral("settingsPercentageFormat_whole"),
                     percentageFormatLabel("whole"),
                     strings::get("settings.percentage_whole_description")
                             .arg(strings::percentArgument(8)));
        choices->add(QStringLiteral("settingsPercentageFormat_decimal"),
                     percentageFormatLabel("decimal"),
                     strings::get("settings.percentage_decimal_description")
                             .arg(strings::percentArgument(8.1, 1)));
    }
    presentChoices(formats.indexOf(current),
                   [chosen, formats](int index) { chosen(formats[index]); });
}

void SettingsPanel::showRenderingModes(const QString &current,
                                       std::function<void(const QString &)> chosen)
{
    if (sheet)
        return;
    // Hybrid replaces Fast. Debug mode still offers it.
    QStringList modes{ "hybrid", "accurate" };
    if (pageIsBuilt(SettingsPage::System) && systemPage.debugMode())
        modes.insert(1, "fast");
    auto *choices = openChoiceSheet("settingsRendering", strings::get("settings.rendering"),
                                    strings::get("settings.rendering_description"), {}, { modes });
    if (choices->options().isEmpty())
        for (const auto &mode : modes)
            choices->add(QString("settingsRendering_%1").arg(mode),
                         SystemPage::renderingModeLabel(mode),
                         strings::get(mode == "accurate" ? "settings.rendering_accurate_description"
                                              : mode == "fast"
                                              ? "settings.rendering_fast_description"
                                              : "settings.rendering_hybrid_description"));
    presentChoices(modes.indexOf(current), [chosen, modes](int index) { chosen(modes[index]); });
}

void SettingsPanel::showUpdateSettings()
{
    if (sheet)
        return;
    sheet = new UpdateSettingsModal(parentWidget(), inputs.checkForUpdate, inputs.updateChannel);
    sheet->dismissed = [this] { dismissSheet(); };
    if (widgetCreated)
        widgetCreated(sheet);
    presentSheet();
}

void SettingsPanel::showColumns(bool landscape, bool alignChapters, int spacing,
                                std::function<void(bool, bool, int)> chosen)
{
    if (sheet)
        return;
    sheet = new ui::ModalOverlay(parentWidget());
    sheet->setObjectName("settingsColumnsPopup");
    sheet->setDimmed(true);
    sheet->setGeometry(parentWidget()->rect());
    sheet->dismissed = [this] { dismissSheet(); };
    auto *card = sheet->card();
    auto *rows = card->rows();
    rows->setContentsMargins(metrics::control::border, metrics::notice::cardMargins.top(),
                             metrics::control::border, metrics::control::border);
    rows->setSpacing(0);
    card->heading(strings::get("reader.columns"), strings::get("settings.columns_description"));

    auto *columns = checklistOption(card, "settingsLandscapeColumns",
                                    strings::get("settings.landscape_columns"),
                                    strings::get("settings.landscape_columns_description"), true);
    auto *chapters = checklistOption(card, "settingsChapterStartsSpread",
                                     strings::get("settings.chapter_spread"),
                                     strings::get("settings.chapter_spread_description"), false);
    rows->addWidget(columns);
    rows->addWidget(chapters);
    columns->setChecked(landscape);
    chapters->setChecked(alignChapters);
    chapters->setEnabled(landscape);
    connect(columns, &QCheckBox::toggled, chapters, &QWidget::setEnabled);

    auto *area = new QWidget(card);
    auto *controls = new QVBoxLayout(area);
    controls->setContentsMargins(chrome::inset, ui::px(32), chrome::inset, ui::px(32));
    rows->addWidget(area);
    auto *gap = ui::sliderRow(area, controls, "settingsColumnSpacingSetting",
                              "settingsColumnSpacingValue", strings::get("reader.column_spacing"),
                              "settingsColumnSpacingLess", "settingsColumnSpacingMore", 100, 300,
                              50, {});
    gap->setMarkers({ 100, 150, 200, 250, 300 }, ui::SettingSlider::MarkerMode::Stops);
    // With larger interface text, the prefix leaves no room for the default's value.
    area->findChild<QLabel *>("settingsColumnSpacingSettingCurrentPrefix")->hide();
    const auto showValue = [gap](int value) {
        const auto label = columnSpacingLabel(value);
        gap->valueLabel()->setText(label);
        gap->setAccessibleDescription(label);
    };
    connect(gap, &QSlider::valueChanged, gap, showValue);
    gap->setValue(spacing);
    showValue(gap->value());
    area->setEnabled(landscape);
    connect(columns, &QCheckBox::toggled, area, &QWidget::setEnabled);

    auto *cancel = ui::makeModalButton(
            card, { strings::get("common.cancel"), "settingsColumnsCancel" }, false);
    auto *done =
            ui::makeModalButton(card, { strings::get("common.done"), "settingsColumnsDone" }, true);
    card->adaptiveActions({ cancel, done });
    connect(cancel, &QPushButton::clicked, this, [this] { dismissSheet(); });
    connect(done, &QPushButton::clicked, this, [this, columns, chapters, gap, chosen] {
        const bool enabled = columns->isChecked();
        const bool aligned = chapters->isChecked();
        const int percent = gap->value();
        dismissSheet();
        chosen(enabled, aligned, percent);
    });

    const int width =
            qMin<int>(ui::px(1064), parentWidget()->width() - 2 * metrics::notice::sideClearance);
    for (auto *option : { columns, chapters })
        option->setFixedHeight(option->heightForWidth(width - 2 * metrics::control::border));
    card->fitToWidth(width);
    sheet->centerCard();
    presentSheet();
}

namespace {
// Width available to the sample inside the sheet's border and side padding.
int stylingSampleWidth(const QWidget *parent)
{
    return qMax(1,
                StyleSampleSheet::sheetWidth(parent) - 2 * int(metrics::control::border)
                        - 2 * int(ui::px(24)));
}

} // namespace

int SettingsPanel::stylingEdgeHeight() const
{
    return ui::px(200);
}

QSize SettingsPanel::stylingEdgeSize(QSize readingPage) const
{
    // The page's full width, scaled to the sheet, shows this much height.
    const qreal scale = qMin<qreal>(1,
                                    qreal(stylingSampleWidth(parentWidget()))
                                            * qMax<qreal>(1, devicePixelRatio())
                                            / qMax(1, readingPage.width()));
    return { readingPage.width(),
             qRound(stylingEdgeHeight() * qMax<qreal>(1, devicePixelRatio()) / scale) };
}

QSize SettingsPanel::stylingPageSize(QSize readingPage, bool edge) const
{
    if (readingPage.isEmpty())
        return {};
    // Two pages side by side, no taller than about two fifths of the screen,
    // or three tenths when the magnified edge shares the sheet.
    const qreal ratio = qMax<qreal>(1, devicePixelRatio());
    const int width = (stylingSampleWidth(parentWidget()) - ui::px(16)) / 2;
    QSize page(width, qRound(qreal(width) * readingPage.height() / readingPage.width()));
    const int tallest = edge ? parentWidget()->height() * 3 / 10 : parentWidget()->height() * 2 / 5;
    if (page.height() > tallest)
        page = QSize(qRound(qreal(tallest) * readingPage.width() / readingPage.height()), tallest);
    return page * ratio;
}

QSize SettingsPanel::stylingCropSize(QSize readingPage, int horizontalMargin) const
{
    // Whole lines, so the spaces at both ends of a line stay visible. The
    // preview scales them down only when the line is wider than the sheet. The reading
    // page's pixels are interface pixels at every screen scale.
    const int text = qMax(1, readingPage.width() - 2 * horizontalMargin);
    const qreal scale = qMin<qreal>(1, qreal(stylingSampleWidth(parentWidget())) / text);
    return { text, qMin(readingPage.height(), qRound(ui::px(300) / scale)) };
}

QSize SettingsPanel::stylingTextPageSize(QSize readingPage, int horizontalMargin) const
{
    // Reflow wide reading lines for the capped modal instead of shrinking their
    // glyphs. Keep the book's margins and the paper beside the cropped text.
    if (readingPage.width() <= ui::px(1264))
        return readingPage;
    const int side = qMin(horizontalMargin, int(ui::px(16)));
    readingPage.setWidth(
            qMin(readingPage.width(),
                 stylingSampleWidth(parentWidget()) + 2 * horizontalMargin - 2 * side));
    return readingPage;
}

void SettingsPanel::showAdvancedTextChoices(AdvancedText feature, int current,
                                            std::function<void(int)> chosen,
                                            const QString &alignment)
{
    showStylingChoices(feature, current, std::move(chosen), alignment, -1, {});
}

void SettingsPanel::showRuledLines(const StylingPage::RuledLines &choice,
                                   std::function<void(const StylingPage::RuledLines &)> chosen)
{
    if (sheet)
        return;
    // A dismissed sheet is deleted later. Its controls must not change anything.
    auto open = std::make_shared<QPointer<QWidget>>();
    auto *popup = new RuledLinesSheet(
            parentWidget(), choice,
            [this, open, chosen = std::move(chosen)](const StylingPage::RuledLines &next) {
                if (*open && sheet.data() == open->data())
                    chosen(next);
            },
            hasBook());
    *open = popup;
    openStyleSample(popup);
    presentStyleSample();
}

void SettingsPanel::showPageSpacingChoices(int mode, int scope,
                                           std::function<void(int, int)> chosen)
{
    showStylingChoices(AdvancedText::VerticalSpacing, mode, {}, {}, scope, std::move(chosen));
}

void SettingsPanel::showParagraphAdjustments(int spacing, int indent, bool skipOpening,
                                             std::function<void(int, int, bool)> chosen)
{
    showStylingChoices(AdvancedText::ParagraphSpacing, spacing, {}, {}, indent, {}, skipOpening,
                       std::move(chosen));
}

void SettingsPanel::showStylingChoices(AdvancedText feature, int current,
                                       std::function<void(int)> chosen, const QString &alignment,
                                       int secondary, std::function<void(int, int)> pairChosen,
                                       bool skipOpening,
                                       std::function<void(int, int, bool)> paragraphChosen)
{
    if (sheet)
        return;
    auto *popup = new StylingSheet(parentWidget());
    openStyleSample(popup);
    popup->configure(*this, feature, current, std::move(chosen), alignment, secondary,
                     std::move(pairChosen), skipOpening, std::move(paragraphChosen));
    presentStyleSample();
}

void SettingsPanel::openStyleSample(StyleSampleSheet *popup)
{
    sheet = popup;
    stylingSheet = popup;
    popup->dismissed = [panel = QPointer<SettingsPanel>(this), popup] {
        if (panel && panel->sheet == popup)
            panel->dismissSheet();
    };
}

void SettingsPanel::presentStyleSample()
{
    const auto popup = stylingSheet;
    presentSheet();
    if (!stylingSheet || stylingSheet != popup)
        return;
    const auto feature = popup->feature();
    const auto sample = stylingSamples.value(int(feature));
    popup->setSample(sample);
    if (!sample.valid() && stylingRequested)
        stylingRequested(feature);
}

void SettingsPanel::setStylingSample(AdvancedText feature, const StyleSample &sample)
{
    stylingSamples[int(feature)] = sample;
    if (stylingSheet && stylingSheet->feature() == feature)
        stylingSheet->setSample(sample);
}

void SettingsPanel::invalidateStylingSamples(int unchanged)
{
    const auto kept = stylingSamples.value(unchanged);
    stylingSamples.clear();
    if (kept.valid())
        stylingSamples.insert(unchanged, kept);
    // The caller cancelled every sample, so one still being drawn must be asked for again.
    if (stylingSheet && (int(stylingSheet->feature()) != unchanged || !kept.valid())) {
        const auto feature = stylingSheet->feature();
        stylingSheet->setSample({});
        if (stylingRequested)
            stylingRequested(feature);
    }
}

void SettingsPanel::dismissSheet()
{
    if (!sheet)
        return;
    // The closed Styling sheet is deleted later. Until then, only the next sheet's
    // preview may answer to the shared name.
    if (stylingSheet)
        stylingSheet->retire();
    stylingSheet.clear();
    const auto closing = sheet;
    sheet.clear();
    const bool retained = activeChoices || closing.data() == fontSheet.data();
    if (activeChoices) {
        activeChoices->chosen = {};
        activeChoices = nullptr;
    } else if (closing.data() == fontSheet.data()) {
        releaseFontChoice();
    }
    closing->hide();
    if (!retained && closing)
        closing->deleteLater();
}

void SettingsPanel::presentSheet()
{
    sheet->show();
    sheet->raise();
    sheet->setFocus();
    if (sheetShown)
        sheetShown(sheet);
}

void SettingsPanel::dialogCreated(ui::ChoiceModal *dialog)
{
    dialog->setDimmed(true);
    dialog->hide();
    if (widgetCreated)
        widgetCreated(dialog);
}

ui::ChoiceModal *
SettingsPanel::confirmation(QPointer<ui::ChoiceModal> &dialog, const char *name,
                            const ui::ModalContent &content, const ui::ModalAction &cancel,
                            const ui::ModalAction &confirm, std::function<void()> dismiss,
                            std::function<void()> confirmed, const char *descriptionName)
{
    if (dialog)
        return dialog;
    dialog = new ui::ChoiceModal(parentWidget(), content, cancel, confirm);
    dialog->setObjectName(name);
    if (descriptionName)
        dialog->descriptionLabel()->setObjectName(descriptionName);
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, dismiss);
    connect(dialog->primaryButton(), &QPushButton::clicked, this, std::move(confirmed));
    dialog->dismissed = std::move(dismiss);
    dialogCreated(dialog);
    return dialog;
}

ui::ChoiceModal *SettingsPanel::restoreConfirmation(DefaultsPage::Restore which)
{
    const auto cancel = [this] { dismissRestore(); };
    const auto confirm = [this, which] {
        dismissRestore();
        if (defaultsPage.confirmRestore(which))
            settingsPages->setCurrentIndex(int(SettingsPage::Defaults));
    };
    switch (which) {
    case DefaultsPage::Restore::Appearance:
        return confirmation(
                restoreDialog, "settingsRestoreConfirmation",
                { strings::get(
                          inputs.library
                                  ? "library.restore_appearance_detail"
                                  : "reader.your_reading_position_stays_the_same_the_defaults_apply_when_you_c"),
                  strings::get("reader.restore_appearance_defaults_prompt"),
                  {},
                  "settingsRestoreTitle" },
                { strings::get("common.cancel"), "settingsKeepDefaults" },
                { strings::get("reader.restore_defaults"), "settingsConfirmDefaults" }, cancel,
                confirm, "settingsRestoreDescription");
    case DefaultsPage::Restore::Book:
        return confirmation(
                restoreBookDialog, "settingsRestoreBookConfirmation",
                { strings::get("reader.restore_book_defaults_detail"),
                  strings::get("reader.restore_book_defaults_prompt"),
                  {} },
                { strings::get("common.cancel"), "settingsKeepBookDefaults" },
                { strings::get("reader.restore_defaults"), "settingsConfirmBookDefaults" }, cancel,
                confirm);
    case DefaultsPage::Restore::Presets:
        return confirmation(
                restorePresetsDialog, "settingsRestorePresetsConfirmation",
                { strings::get("text_presets.restore_detail"),
                  strings::get("text_presets.restore_prompt"),
                  {} },
                { strings::get("common.cancel"), "settingsKeepPresets" },
                { strings::get("text_presets.restore_confirm"), "settingsConfirmPresets" }, cancel,
                confirm);
    }
    Q_UNREACHABLE();
}

ui::ChoiceModal *SettingsPanel::automaticOpeningConfirmation()
{
    // Turning automatic opening off sends every later book to Kobo's
    // reader, so ask first.
    return confirmation(
            automaticOpeningDialog, "settingsAutomaticBookOpeningConfirmation",
            { strings::get(inputs.brand == ReaderBrand::PocketBook
                                   ? "pocketbook.default_reader_off_description"
                                   : "settings.automatic_book_opening_off_description"),
              strings::get(inputs.brand == ReaderBrand::PocketBook
                                   ? "pocketbook.default_reader_off_title"
                                   : "settings.automatic_book_opening_off_title"),
              {} },
            { strings::get("common.cancel"), "settingsKeepAutomaticBookOpening" },
            { strings::get(inputs.brand == ReaderBrand::PocketBook
                                   ? "pocketbook.default_reader_off"
                                   : "settings.automatic_book_opening_off"),
              "settingsConfirmAutomaticBookOpeningOff" },
            [this] { dismissAutomaticOpeningConfirmation(); },
            [this] {
                dismissAutomaticOpeningConfirmation();
                if (automaticOpeningChosen)
                    automaticOpeningChosen(false);
            });
}

ui::ChoiceModal *SettingsPanel::standbyConfirmation()
{
    return confirmation(
            standbyDialog, "settingsStandbyConfirmation",
            { strings::get("settings.disable_reader_standby_warning"),
              strings::get("settings.disable_reader_standby_title"),
              {} },
            { strings::get("common.cancel"), "settingsKeepReaderStandby" },
            { strings::get("settings.disable_reader_standby"), "settingsConfirmDisableStandby" },
            [this] { dismissStandbyConfirmation(); },
            [this] {
                systemPage.confirmDisableStandby();
                dismissStandbyConfirmation();
            });
}

void SettingsPanel::dismissConfirmations()
{
    dismissRestore();
    dismissStandbyConfirmation();
    dismissGrayscaleConfirmation();
    dismissAutomaticOpeningConfirmation();
}

void SettingsPanel::dismissRestore()
{
    if (restoreDialog && !restoreDialog->isHidden()) {
        restoreDialog->hide();
        defaultsPage.focusRestore(DefaultsPage::Restore::Appearance);
    }
    if (restorePresetsDialog && !restorePresetsDialog->isHidden()) {
        restorePresetsDialog->hide();
        defaultsPage.focusRestore(DefaultsPage::Restore::Presets);
    }
    if (restoreBookDialog && !restoreBookDialog->isHidden()) {
        restoreBookDialog->hide();
        defaultsPage.focusRestore(DefaultsPage::Restore::Book);
    }
}

void SettingsPanel::dismissAutomaticOpeningConfirmation()
{
    if (!automaticOpeningDialog || automaticOpeningDialog->isHidden())
        return;
    automaticOpeningDialog->hide();
    systemPage.focusAutomaticOpening();
}

void SettingsPanel::dismissGrayscaleConfirmation()
{
    if (!grayscaleDialog || grayscaleDialog->isHidden())
        return;
    grayscaleDialog->hide();
    systemPage.focusGrayscale();
}

void SettingsPanel::dismissStandbyConfirmation()
{
    if (!standbyDialog || standbyDialog->isHidden())
        return;
    standbyDialog->hide();
    systemPage.focusStandby();
}

void SettingsPanel::hideEvent(QHideEvent *event)
{
    if (search && !search->isHidden())
        search->dismiss();
    clearSearchMark();
    kosyncSchedule.dismiss();
    // The next opening starts on the section list.
    sectionOpen = false;
    dismissConfirmations();
    dismissSheet();
    if (stylingHidden)
        stylingHidden();
    if (hidden)
        hidden();
    stylingSamples.clear();
    ui::Panel::hideEvent(event);
}

void SettingsPanel::resizeEvent(QResizeEvent *event)
{
    // The font picker fits itself to the reader. A pending resize of this panel
    // can arrive during painting even when the header and footer editor opened it.
    if (sheet.data() != fontSheet.data())
        dismissSheet();
    if (search && !search->isHidden())
        search->setGeometry(rect());
    ui::Panel::resizeEvent(event);
}

void SettingsPanel::showDictionaries(bool visible)
{
    auto *button = settingsTabButtons[int(SettingsPage::Dictionaries)];
    button->setVisible(visible);
    button->setEnabled(visible);
    if (!visible && settingsPages->currentIndex() == int(SettingsPage::Dictionaries))
        settingsPages->setCurrentIndex(int(SettingsPage::Display));
    fitRail();
}

void SettingsPanel::refreshDebugTab()
{
    stylingPage.setJustificationAvailable(systemPage.debugMode());
    const bool visible = !inputs.library && systemPage.debugMode();
    auto *button = settingsTabButtons[int(SettingsPage::Debug)];
    if (button->isVisibleTo(this) == visible && button->isEnabled() == visible)
        return;
    button->setVisible(visible);
    button->setEnabled(visible);
    if (!visible && settingsPages->currentIndex() == int(SettingsPage::Debug))
        settingsPages->setCurrentIndex(int(SettingsPage::System));
    fitRail();
    // The checkbox changes the tabs while Settings is open: fit the rail to
    // the panel again, as Hidden features does.
    if (isVisible() && refitRequested)
        refitRequested();
}

void SettingsPanel::updateFeatureOptions()
{
    QStringList labels, hidden;
    for (const auto &entry : featureOptions) {
        labels.append(strings::get(entry.label));
        if (!features::enabled(featurePreferences, entry.feature))
            hidden.append(labels.last());
    }
    systemPage.showFeatures(labels, hidden, features::enabled(featurePreferences, features::Words));
    controlsPage.showAnnotations(features::enabled(featurePreferences, features::Annotations));
    auto *syncTab = settingsTabButtons[int(SettingsPage::Kosync)];
    syncTab->setVisible(features::enabled(featurePreferences, features::Kosync));
    if (syncTab->isHidden() && settingsPages->currentIndex() == int(SettingsPage::Kosync))
        settingsPages->setCurrentIndex(int(SettingsPage::System));
}

void SettingsPanel::showDisabledFeatures()
{
    if (sheet)
        return;
    sheet = new ui::ModalOverlay(parentWidget());
    sheet->setObjectName("settingsDisabledFeaturesPopup");
    sheet->setDimmed(true);
    sheet->setGeometry(parentWidget()->rect());
    sheet->dismissed = [this] { dismissSheet(); };
    auto *card = sheet->card();
    auto *rows = card->rows();
    rows->setContentsMargins(metrics::control::border, metrics::notice::cardMargins.top(),
                             metrics::control::border, metrics::control::border);
    rows->setSpacing(0);
    card->heading(strings::get("settings.disable_features"),
                  strings::get("settings.disable_features_description"));
    auto draft = std::make_shared<QJsonObject>(featurePreferences);
    QVector<ui::DescribedOption *> options;
    ui::DescribedOption *stats = nullptr, *activity = nullptr;
    for (const auto &entry : featureOptions) {
        const auto *key = features::keys[entry.feature];
        auto description = strings::get((QByteArray(entry.label) + "_description").constData());
        if (entry.feature == features::Kosync) {
            const auto brand = readerBrandName(inputs.brand);
            if (!brand.isEmpty())
                description += " " + strings::get("features.kosync_native_sync").arg(brand);
        }
        auto *option = checklistOption(card, QString("settingsDisableFeature_%1").arg(key),
                                       strings::get(entry.label), description, options.isEmpty());
        auto presentation = option->presentation();
        presentation.leadingIndicator = false;
        option->setPresentation(presentation);
        using Branch = ui::DescribedOption::IconBranch;
        auto branch = Branch::None;
        if (entry.feature == features::Stats) {
            stats = option;
            stats->setProperty("keepWithNext", true);
            branch = Branch::Parent;
        } else if (entry.feature == features::Activity) {
            activity = option;
            branch = Branch::Child;
        }
        option->setLeadingIcon(entry.icon, branch);
        option->setChecked(draft->value(key).toBool(false));
        rows->addWidget(option);
        options.append(option);
        connect(option, &QCheckBox::clicked, card,
                [draft, key](bool hidden) { (*draft)[key] = hidden; });
    }
    const auto updateActivity = [activity, draft] {
        activity->setEnabled(features::enabled(*draft, features::Stats));
        activity->setChecked(!features::enabled(*draft, features::Activity));
    };
    connect(stats, &QCheckBox::clicked, card, updateActivity);
    updateActivity();
    auto *cancel = ui::makeModalButton(
            card, { strings::get("common.cancel"), "settingsDisabledFeaturesCancel" }, false);
    auto *done = ui::makeModalButton(
            card, { strings::get("common.done"), "settingsDisabledFeaturesDone" }, true);
    card->adaptiveActions({ cancel, done });
    connect(cancel, &QPushButton::clicked, this, [this] { dismissSheet(); });
    connect(done, &QPushButton::clicked, this, [this, draft] {
        featurePreferences = *draft;
        dismissSheet();
        updateFeatureOptions();
        if (refitRequested)
            refitRequested();
    });
    const int width =
            qMin<int>(ui::px(1064), parentWidget()->width() - 2 * metrics::notice::sideClearance);
    // The rows keep their own height for the width. A height fixed here is wrong
    // once a short screen widens the card, and the first page count then uses it.
    card->fitToWidth(width);
    sheet->centerCard();
    presentSheet();
}

void SettingsPanel::fitRail(int availableHeight)
{
    // As wide as the widest visible label, or the icon above it, with the
    // rail's margin on each side. Without Dictionaries the rail narrows.
    int visible = 0;
    for (auto *button : settingsTabButtons)
        if (!button->isHidden())
            ++visible;
    // The rail uses the full panel height, independently of the list pager.
    const int rowHeight = availableHeight > 0
            ? qMin<int>(chrome::railRowHeight, qMax(1, availableHeight) / qMax(1, visible))
            : int(chrome::railRowHeight);
    int widest = chrome::tabIcon;
    for (auto *button : settingsTabButtons)
        if (!button->isHidden()) {
            if (button->height() != rowHeight) {
                // The look's heights must agree with the fitted height.
                auto look = ui::ownLook(button);
                look.fixedHeight(qMax(0, rowHeight - int(metrics::control::border)));
                ui::setLook(button, look);
                button->setFixedHeight(rowHeight);
                button->setIconSize(QSize(
                        chrome::tabIcon,
                        qMax(1,
                             qMin<int>(chrome::tabIcon,
                                       rowHeight - chrome::tabText - chrome::tabGap - ui::px(8)))));
            }
            button->ensurePolished();
            widest = qMax(widest,
                          ui::interfaceTextWidth(button->text(), button->font())
                                  + (shortRail ? int(chrome::tabIcon) + int(chrome::inset) : 0));
        }
    tabRail->setFixedWidth(widest + 2 * chrome::railInset);
}

} // namespace kobalt::reader
