#pragma once
#include "platform/api/reader_update.h"
#include "platform/api/page_animation_support.h"
#include "platform/api/page_buttons.h"
#include "platform/api/reader_host_services.h"
#include "app/reader/settings/controls/connections_cell.h"
#include "connections.h"
#include "app/reader/settings/pages/controls_page.h"
#include "ui/controls/buttons/tab_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/panel.h"
#include "ui/controls/paging.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/modal_action.h"
#include "ui/dialogs/modal_content.h"
#include "ui/dialogs/choice_modal.h"
#include "app/reader/settings/pages/battery_view.h"
#include "app/reader/settings/pages/debug_page.h"
#include "app/reader/settings/pages/defaults_page.h"
#include "app/reader/settings/pages/dictionaries_page.h"
#include "app/reader/settings/pages/display_page.h"
#include "interface_style.h"
#include "app/reader/settings/pages/nitpicks_page.h"
#include "app/reader/settings/pages/kosync_page.h"
#include "app/reader/settings/dialogs/kosync_schedule_editor.h"
#include "app/reader/settings/pages/normalization_page.h"
#include "app/reader/settings/pages/styling_page.h"
#include "app/reader/settings/pages/system_page.h"
#include "app/reader/settings/pages/theming_page.h"
#include "app/reader/settings/pages/zen_page.h"
#include "assets/font_catalog.h"
#include "reading/style_sample.h"
#include <QHash>
#include <QStackedWidget>
#include <QSet>
#include <QVector>
#include <QPointer>
#include <QVariant>
#include <array>
#include <memory>

namespace kobalt {
namespace ui {
class ModeBanner;
}
class AboutPage;
} // namespace kobalt

namespace kobalt::reader {
class SettingsFontSheet;
class SettingsSearch;
class StyleSampleSheet;

// A Settings checkbox row: a square box before the label, with dividers.
ui::DescribedOption *checklistOption(QWidget *parent, const QString &name, const QString &label,
                                     const QString &description, bool first);

// Settings tabs, in the order of the stacked pages.
enum class SettingsPage {
    Display,
    Controls,
    Defaults,
    Styling,
    Dictionaries,
    System,
    About,
    Kosync,
    // Shown only in debug mode, after About.
    Debug,
    // Zen mode's own page. It has no tab: the rail is hidden in Zen mode.
    Zen,
    Theming,
    Nitpicks,
    // Book normalization, opened from Styling.
    Normalization,
    PowerSavings,
    Battery
};

struct SettingsPanelInputs
{
    // The window that holds the panel's dialogs and sheets. The panel can be
    // built in a holder before it moves there.
    QWidget *window = nullptr;
    KeyboardFactory keyboard;
    bool library = false;
    PageAnimationSupport animationSupport = PageAnimationSupport::Unavailable;
    bool screenRefreshSupported = false;
    bool readingTimeoutSupported = false;
    bool systemGrayscale = false;
    bool strongPageTurnRefreshSupported = false;
    bool lightSupported = false, warmthSupported = false;
    bool screenBrightness = false;
    bool colorDisplay = false, colorSchemes = false;
    ReaderBrand brand = ReaderBrand::Other;
    bool showNativeReaderOptions = true;
    bool debugProgressAvailable = false;
    // The Debug tab offers the desktop radio simulator.
    bool radioSimulation = false;
    std::function<void()> askBooxRefresh;
    bool downloadableDictionaries = true;
    bool sleepScreenSupported = false;
    bool automaticBookOpeningSupported = false;
    bool showKobaltLibrarySupported = false;

    // The host can turn Wi-Fi off when a book opens, or previews a host that can.
    bool wifiPowerSaverSupported = false;
    bool readerStandbySupported = false;
    QStringList providerIds;
    CheckForUpdate checkForUpdate;
    UpdateChannelPreference updateChannel;
    std::function<void(StylingPage &)> bindStyling;
    std::function<void()> acknowledgmentsRequested, debugProgressRequested;
    std::function<void(KosyncPage &)> bindKosync;
    std::function<void(ControlsPage &)> bindControls;
    DefaultsPage::Actions defaults;
    std::function<void(DictionariesPage &)> bindDictionaries;
    std::function<void(DebugPage &)> bindDebug;
    std::function<void(BatteryView &)> bindBattery;
    std::function<void(DisplayPage &)> bindDisplay;
    std::function<void(SystemPage &)> bindSystem;
    std::function<void(ThemingPage &)> bindTheming;
    std::function<void(bool)> zenDarkChanged;
    std::function<void()> zenLightRequested, zenLeft;
    NitpicksPage::Actions nitpicks;
};

// Qt parents own every widget. Reader installs policy callbacks after construction.
class SettingsPanel final : public ui::Panel
{
public:
    SettingsPanel(QWidget *parent, const SettingsPanelInputs &inputs);
    ~SettingsPanel() override;
    // Bind existing sections now and each deferred section after its controls exist.
    void bindReader(const SettingsPanelInputs &readerInputs,
                    std::function<void(SettingsPage)> bindPage);

    void clearDeferredKosyncBinding() { inputs.bindKosync = {}; }

    struct DraftSnapshot
    {
        SystemPage::Draft system;
        ControlsPage::Draft controls;
        StylingPage::Draft styling;
        NitpicksPage::Draft nitpicks;
    };

    DraftSnapshot detachForRebuild();
    void disconnectReaderCallbacks();
    SettingsPage currentPage() const;
    void selectPage(SettingsPage page);
    void forEachBuiltPage(const std::function<void(SettingsPage)> &visit) const;
    void onPageChanged(QObject *context, std::function<void()> changed);
    bool takeFirstFit();
    void showMessage(const QString &text);
    void clearMessage();

    bool hasBook() const { return !inputs.library; }

    ReaderBrand brand() const { return inputs.brand; }

    bool pageIsBuilt(SettingsPage page) const;
    // Repeated requests for the same section reuse its controls and bindings.
    void ensurePage(SettingsPage page);
    void dismissConfirmations();
    void goBack();
    // Receives a confirmed choice for Open books automatically in Kobalt.
    // Turning it off asks first; turning it on applies at once.
    std::function<void(bool)> automaticOpeningChosen;
    std::function<void(bool)> showKobaltLibraryChosen;
    // Prepares newly built sections and widgets outside them, such as dialogs.
    std::function<void(QWidget *)> widgetCreated;
    // With `interfaceFonts`, a family too large for the interface shows
    // disabled, with the reason.
    void showFontChoices(const QString &title, const QVector<ReadingFont> &fonts,
                         const QString &current, const QString &emptyLabel, bool interfaceFonts,
                         std::function<void(const QString &)> chosen, bool sideloadedFirst = false);
    void dismissSheet();
    // Shows, raises and focuses the open sheet, then reports it through
    // sheetShown().
    void presentSheet();
    void showTextWeights(bool headerFooter, int current, const QFont &sampleFont,
                         std::function<void(int)> chosen, int dictionaryWeight = 0);
    void showDictionaryFontSizes(int current, const QString &family, bool customFont,
                                 std::function<void(int)> chosen, int weight = 0);
    void showDictionaryAlignments(const QString &current,
                                  std::function<void(const QString &)> chosen);
    void showWebSearchProviders(const QString &current,
                                std::function<void(const QString &)> chosen);
    void showMenuReadingTime(const QString &current, std::function<void(const QString &)> chosen);
    static QString menuReadingTimeLabel(const QString &mode);
    void showPagination(const QString &current, std::function<void(const QString &)> chosen);
    static QString paginationLabel(const QString &mode);
    void showTimeRemainingFormats(const QString &current,
                                  std::function<void(const QString &)> chosen);
    static QString timeRemainingFormatLabel(const QString &format);
    void showPercentageFormats(const QString &current, std::function<void(const QString &)> chosen);
    void showSecondaryNumbers(const QString &current, std::function<void(const QString &)> chosen);
    static QString secondaryNumberLabel(const QString &style);
    static QString percentageFormatLabel(const QString &format);
    void showRenderingModes(const QString &current, std::function<void(const QString &)> chosen);
    void showUpdateSettings();
    void showReadingTimeout(int current, std::function<void(int)> chosen);
    void showColumns(bool landscape, bool alignChapters, int spacing,
                     std::function<void(bool, bool, int)> chosen);
    static QString columnSpacingLabel(int percent);
    using AdvancedText = StylingPage::Feature;
    StylingPage stylingPage;

    void detachStylingPage()
    {
        inputs.bindStyling = {};
        stylingPage.requested = {};
        stylingPage.changed = {};
        normalizationPage.chosen = {};
    }

    ControlsPage controlsPage;

    void detachControlsPage()
    {
        inputs.bindControls = {};
        controlsPage.requested = {};
    }

    void showButtonControls(const pageButtons::Buttons &buttons, const QJsonObject &current,
                            std::function<void(QJsonObject)> chosen);

    void showNormalization(const QJsonObject &current) { normalizationPage.setDraft(current); }

    void showRuledLines(const StylingPage::RuledLines &choice,
                        std::function<void(const StylingPage::RuledLines &)> chosen);
    void showPageSpacingChoices(int mode, int scope, std::function<void(int, int)> chosen);
    void showParagraphAdjustments(int spacing, int indent, bool skipOpening,
                                  std::function<void(int, int, bool)> chosen);
    // The sheet stays open while choosing, so each choice can be compared in
    // its preview.
    void showAdvancedTextChoices(AdvancedText feature, int current, std::function<void(int)> chosen,
                                 const QString &alignment = {});
    // Rendered sample pages for every option of one setting, shown when its
    // sheet is open.
    void setStylingSample(AdvancedText feature, const StyleSample &sample);
    void invalidateStylingSamples(int unchanged = -1);
    std::function<void(AdvancedText)> stylingRequested;
    // Called when the panel hides, so pending sample renders can stop.
    std::function<void()> stylingHidden;
    // Called when the panel hides, so sheets that the reader owns close with it.
    std::function<void()> hidden;
    // Sizes the sample is drawn at, in device pixels, for a reading page.
    // `edge` leaves room for the magnified bottom edge of page spacing.
    QSize stylingPageSize(QSize readingPage, bool edge = false) const;
    int stylingEdgeHeight() const;
    // The page region, in device pixels, that fills the magnified edge.
    QSize stylingEdgeSize(QSize readingPage) const;
    QSize stylingCropSize(QSize readingPage, int horizontalMargin) const;
    QSize stylingTextPageSize(QSize readingPage, int horizontalMargin) const;
    QPointer<ui::ModalOverlay> sheet;
    // Called each time a sheet appears, so the reader can set its e-ink
    // refresh and keep it above other pop-ups.
    std::function<void(ui::ModalOverlay *)> sheetShown;
    ui::CellButton *closeButton = nullptr;
    // Left of the close cell, on hosts that can switch radios. It opens the
    // Connections sheet. It hides with the close cell in a section.
    ConnectionsCell *connectionsButton = nullptr;
    void setConnectionsShown(bool shown);
    // Asks the reader to fit the panel again, for changes that do not switch
    // the page, such as returning to the section list.
    std::function<void()> refitRequested;
    void showDictionaries(bool visible);
    void refreshDebugTab();

    SystemPage systemPage;

    SystemPage::PowerSupport powerSupport() const
    {
        return { inputs.wifiPowerSaverSupported, inputs.readerStandbySupported };
    }

    void detachSystemPage()
    {
        inputs.bindSystem = {};
        inputs.bindBattery = {};
        batteryView.detach();
        systemPage.actions = {};
        automaticOpeningChosen = {};
        showKobaltLibraryChosen = {};
    }

    void showDebugDetails()
    {
        debugPage.show(settingsTabButtons[int(SettingsPage::Debug)]->isEnabled());
    }

    void detachDebug()
    {
        inputs.bindDebug = {};
        debugPage.detach();
    }

    int fitContent(QSize availableSize);
    NitpicksPage nitpicksPage;

    void detachNitpicks()
    {
        inputs.nitpicks = {};
        nitpicksPage.actions = {};
    }

    ThemingPage themingPage;

    void detachThemingPage()
    {
        inputs.bindTheming = {};
        themingPage.requested = {};
    }

    QString selectedTheme;
    void selectTheme(const QString &theme, const InterfaceStyle &style);
    // Selects System > Theming, as its tab and row do. Back returns to the
    // first page of System.
    void openTheming();
    // Selects the Display tab, as its tab does.
    void openDisplay();
    // Shows the page of the current section that holds `row`. Call after
    // fitContent(), which cuts the pages.
    void showOptionsPageWith(QWidget *row);
    using ThemeChoice = ThemingPage::ThemeChoice;
    void showThemeChoices(ThemeChoice kind, const InterfaceStyle &style,
                          std::function<void(const QString &)> chosen);
    QVector<ui::TabButton *> settingsTabButtons;
    QJsonObject featurePreferences;
    void showDisabledFeatures();
    void updateFeatureOptions();
    DisplayPage displayPage;

    void detachDisplay()
    {
        inputs.bindDisplay = {};
        displayPage.detach();
    }

    DefaultsPage defaultsPage;
    // Zen mode shows one short page instead of the tabs: Dark mode, Light
    // when no edge swipe changes it, Sync when it is set up, About, and a bar
    // that leaves Zen mode only after a held press. Leaving turns Zen mode
    // off in the draft and shows all settings; closing Settings applies it.
    void setZenLayout(bool zen);

    ZenPage zenPage;
    void setZenLightAvailable(bool available);
    void setZenSync(bool ready, bool enabled, const QString &last, const QString &automatic);
    KosyncScheduleEditor kosyncSchedule;

protected:
    void hideEvent(QHideEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QStackedWidget *settingsPages = nullptr;
    QLabel *settingsError = nullptr;
    ui::ModeBanner *libraryHint = nullptr;
    QSet<const QWidget *> fittedPages;
    QMetaObject::Connection pageConnection;
    void dismissRestore();
    void dismissStandbyConfirmation();
    void dismissGrayscaleConfirmation();
    void dismissAutomaticOpeningConfirmation();
    bool detached = false;
    bool connectionsShown = false;

    // One small list per built-in chooser. Its inputs describe the rows
    // that were built, independently of this opening's selection and callback.
    struct SavedChoiceSheet
    {
        QPointer<ui::ModalOverlay> overlay;
        QPointer<ui::RadioList> list;
        QVariantList inputs;
    };

    QHash<QString, SavedChoiceSheet> choiceSheets;
    QPointer<ui::RadioList> activeChoices;
    ui::RadioList *openChoiceSheet(const QString &name, const QString &title,
                                   const QString &hint = {}, const QString &titleName = {},
                                   QVariantList inputs = {});
    void presentChoices(int current, std::function<void(int)> chosen);
    void showStylingChoices(AdvancedText feature, int current, std::function<void(int)> chosen,
                            const QString &alignment, int secondary,
                            std::function<void(int, int)> pairChosen, bool skipOpening = true,
                            std::function<void(int, int, bool)> paragraphChosen = {});
    void openStyleSample(StyleSampleSheet *popup);
    void presentStyleSample();
    QWidget *tabRail = nullptr, *optionsColumn = nullptr;
    enum class PageState { Empty, Building, Ready };
    std::array<PageState, int(SettingsPage::Battery) + 1> pageStates{};
    SettingsPanelInputs inputs;
    std::function<void(SettingsPage)> bindPage;
    void pageReady(SettingsPage page);
    void buildSystem(QWidget *page);
    void buildPower(QWidget *page);
    NormalizationPage normalizationPage;
    void buildAbout();
    DictionariesPage *dictionaries = nullptr;
    DebugPage debugPage;
    BatteryView batteryView;
    void showRadioHosts(SimulatedRadios current, DebugPage::RadioChosen chosen);
    bool zen = false;
    ui::Panel *heading = nullptr;
    QWidget *sections = nullptr;
    ui::CellButton *searchButton = nullptr;
    SettingsSearch *search = nullptr;
    QPointer<QWidget> searchMark;
    void openSearch();
    void indexSearchPage(SettingsPage page);
    void revealSetting(SettingsPage page, const QString &name);
    void clearSearchMark();
    QBoxLayout *headingLayout = nullptr;
    QLabel *settingsTitle = nullptr;
    ui::CellButton *backButton = nullptr;
    // A narrow screen shows the sections as a list. Choosing one opens its
    // page at full width, with a back cell in place of the close cell.
    bool listMode = false, sectionOpen = false;
    // A short screen keeps the rail but puts each icon beside its label, so
    // eight sections fit its height.
    bool shortRail = false;
    void styleTabs(bool list);
    // The rule and insets beside the rail, drawn only while it shows.
    void styleRailEdge(bool rail);
    bool railEdge = false;
    QWidget *optionsViewport = nullptr, *optionsClip = nullptr;
    ui::PagerBar *optionsPager = nullptr;
    QVector<QPair<int, int>> optionPages;
    // The row positions the pages were cut from. A row that changes its
    // height afterwards, for example when its description wraps anew, moves
    // the rows below it, so the pages are cut again.
    QVector<QRect> pagedRows;
    QVector<QRect> pageRows() const;
    bool repaginateQueued = false;
    int optionPage = 0, pageHeight = 0;
    int returnOptionPage = 0;
    void showOptionsPage(int page);
    void fitRail(int availableHeight = 0);
    AboutPage *aboutPage = nullptr;
    QPushButton *debugProgress = nullptr;
    QMetaObject::Connection acknowledgmentsConnection, debugProgressConnection;
    KosyncPage *kosync = nullptr;
    QPointer<ui::ChoiceModal> restoreDialog, restorePresetsDialog, restoreBookDialog;

    QPointer<ui::ChoiceModal> standbyDialog;
    QPointer<ui::ChoiceModal> grayscaleDialog;
    QPointer<ui::ChoiceModal> automaticOpeningDialog;
    // Builds a confirmation once and keeps it in `dialog`. Cancel and
    // dismissal run `dismiss`, and the primary button runs `confirmed`.
    ui::ChoiceModal *confirmation(QPointer<ui::ChoiceModal> &dialog, const char *name,
                                  const ui::ModalContent &content, const ui::ModalAction &cancel,
                                  const ui::ModalAction &confirm, std::function<void()> dismiss,
                                  std::function<void()> confirmed,
                                  const char *descriptionName = nullptr);
    ui::ChoiceModal *restoreConfirmation(DefaultsPage::Restore which);
    ui::ChoiceModal *standbyConfirmation();
    ui::ChoiceModal *automaticOpeningConfirmation();
    void dialogCreated(ui::ChoiceModal *dialog);
    QPointer<SettingsFontSheet> fontSheet;
    void releaseFontChoice();
    QHash<int, StyleSample> stylingSamples;
    QPointer<StyleSampleSheet> stylingSheet;
};
} // namespace kobalt::reader
