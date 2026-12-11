#pragma once
#include "platform/api/reader_update.h"
#include "platform/api/page_animation_support.h"
#include "platform/api/page_buttons.h"
#include "platform/api/reader_host_services.h"
#include "connections.h"
#include "ui/controls/buttons.h"
#include "ui/controls/options.h"
#include "ui/controls/panels.h"
#include "ui/controls/paging.h"
#include "ui/controls/rows.h"
#include "ui/controls/text.h"
#include "ui/dialogs/modals.h"
#include "dictionaries_page.h"
#include "interface_style.h"
#include "preference_checks.h"
#include "kosync_page.h"
#include "kosync_schedule_sheet.h"
#include "mode_row.h"
#include "assets/font_catalog.h"
#include "reading/style_sample.h"
#include <QHash>
#include <QStackedWidget>
#include <QVector>
#include <QPointer>
#include <QVariant>
#include <array>
#include <memory>

class QButtonGroup;

namespace kobalt {
class AboutPage;
}

namespace kobalt::reader {
QString fontSectionLabel(FontSection section);
// The name of a simulated radio host in the Debug tab.
QString radioHostLabel(SimulatedRadios host);

ui::CaptionButton *listAction(QWidget *parent, QBoxLayout *rows, const char *name,
                              const QString &label, std::function<void()> action, bool wrap = false,
                              int rowHeight = ui::metrics::chrome::listActionHeight);

// The brand-face title of a full-screen settings page. It sits where the
// word "Settings" sits, so every page title shares one baseline.
class SettingsTitle final : public ui::InterfaceLabel
{
public:
    using ui::InterfaceLabel::InterfaceLabel;

protected:
    void paintEvent(QPaintEvent *event) override;
};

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
    Normalization
};

struct SettingsPanelInputs
{
    // The window that holds the panel's dialogs and sheets. The panel can be
    // built in a holder before it moves there.
    QWidget *window = nullptr;
    KeyboardFactory keyboard;
    PageAnimationSupport animationSupport = PageAnimationSupport::Unavailable;
    bool screenRefreshSupported = false;
    bool strongPageTurnRefreshSupported = false;
    bool lightSupported = false, warmthSupported = false;
    bool screenBrightness = false;
    bool colorDisplay = false, colorSchemes = false;
    ReaderBrand brand = ReaderBrand::Other;
    bool showNativeReaderOptions = true;
    bool debugProgressAvailable = false;
    // The Debug tab offers the desktop radio simulator.
    bool radioSimulation = false;
    bool downloadableDictionaries = true;
    bool sleepScreenSupported = false;
    bool automaticBookOpeningSupported = false;
    bool standaloneModeSupported = false;
    // This start runs in Standalone Mode, so Nickel always opens its own books.
    bool standaloneModeActive = false;
    // The host can turn Wi-Fi off when a book opens, or previews a host that can.
    bool wifiPowerSaverSupported = false;
    bool readerStandbySupported = false;
    CheckForUpdate checkForUpdate;
    UpdateChannelPreference updateChannel;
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
    std::function<void(SettingsPage)> tabOpened;
    bool pageIsBuilt(SettingsPage page) const;
    // Repeated requests for the same section reuse its controls and bindings.
    void ensurePage(SettingsPage page);
    void dismissRestore();
    void dismissStandbyConfirmation();
    void dismissAutomaticOpeningConfirmation();
    void dismissStandaloneModeConfirmation();
    // Receives a confirmed choice for Open books automatically in Kobalt.
    // Turning it off asks first; turning it on applies at once.
    std::function<void(bool)> automaticOpeningChosen;
    // Receives a confirmed Standalone Mode choice. Both directions ask first,
    // because saving it restarts the device.
    std::function<void(bool)> standaloneModeChosen;
    // A confirmed restore, after its dialog closed.
    std::function<void()> restoreBookConfirmed, restoreDefaultsConfirmed, restorePresetsConfirmed;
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
                         std::function<void(int)> chosen);
    void setTextWeights(int uiWeight, int headerFooterWeight);
    void showDictionaryFontSizes(int current, const QString &family, bool customFont,
                                 std::function<void(int)> chosen);
    void showDictionaryAlignments(const QString &current,
                                  std::function<void(const QString &)> chosen);
    void showWebSearchProviders(const QString &current,
                                std::function<void(const QString &)> chosen);
    static QString dictionaryAlignmentLabel(const QString &alignment);
    static QString dictionaryFontSizeLabel(int percent, bool compact = false);
    void showTimeRemainingFormats(const QString &current,
                                  std::function<void(const QString &)> chosen);
    static QString timeRemainingFormatLabel(const QString &format);
    void showPercentageFormats(const QString &current, std::function<void(const QString &)> chosen);
    void showSecondaryNumbers(const QString &current, std::function<void(const QString &)> chosen);
    static QString secondaryNumberLabel(const QString &style);
    static QString percentageFormatLabel(const QString &format);
    void showRenderingModes(const QString &current, std::function<void(const QString &)> chosen);
    static QString renderingModeLabel(const QString &mode);
    void showUpdateSettings();
    void showColumns(bool landscape, bool alignChapters, int spacing,
                     std::function<void(bool, bool, int)> chosen);
    static QString columnSpacingLabel(int percent);
    enum class AdvancedText {
        WordSpacing,
        Tracking,
        HangingPunctuation,
        Pagination,
        VerticalSpacing,
        ParagraphSpacing
    };
    static QString paragraphSpacingLabel(int percent);
    void updateButtonControls(const pageButtons::Buttons &buttons, const QJsonObject &preferences);
    void showButtonControls(const pageButtons::Buttons &buttons, const QJsonObject &current,
                            std::function<void(QJsonObject)> chosen);
    // Shows these normalization rules on the Normalization page. A change
    // there calls normalizationChosen with every rule and the preset.
    void showNormalization(const QJsonObject &current);
    std::function<void(QJsonObject)> normalizationChosen;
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
    // Shows or hides the Debug tab. Hiding it leaves the Debug page.
    void showDebug(bool visible);
    // System > Developer.
    ui::DescribedOption *debugModeOption = nullptr;
    // The Debug page. The reader wires the actions and fills the captions.
    ui::CaptionButton *evictBookCacheButton = nullptr, *clearCachesButton = nullptr,
                      *clearDiagnosticLogButton = nullptr;
    ui::DescribedOption *detailedDiagnosticsOption = nullptr;
    // Device facts. Tapping one reads them again.
    ui::CaptionButton *debugVersionButton = nullptr, *debugQtButton = nullptr,
                      *debugFirmwareButton = nullptr, *debugCoresButton = nullptr,
                      *debugStorageButton = nullptr;
    // Desktop radio simulation, when the host offers it.
    ui::CaptionButton *radioHostButton = nullptr;
    ui::DescribedOption *slowRadiosOption = nullptr;
    void showRadioHosts(SimulatedRadios current, std::function<void(SimulatedRadios)> chosen);
    void showPowerManagement(bool visible);
    int fitContent(QSize availableSize);
    ui::DescribedOption *publisherPageOption = nullptr, *sideloadedFontsFirstOption = nullptr,
                        *hideTabLabelsOption = nullptr, *saveWordsOption = nullptr,
                        *softerDividersOption = nullptr;
    // Text size, on the Display tab and in Theming. Both open the same dialog.
    ui::CaptionButton *textSizeButton = nullptr, *themingTextSizeButton = nullptr;
    std::array<ui::DescribedOption *, preferenceCheckCount> preferenceChecks{};
    ui::CaptionButton *webSearchProviderButton = nullptr;
    ui::CaptionButton *themingButton = nullptr, *iconThemeButton = nullptr,
                      *iconColorButton = nullptr, *paletteButton = nullptr;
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
    enum class ThemeChoice { Icons, IconColor, Palette };
    void showThemeChoices(ThemeChoice kind, const InterfaceStyle &style,
                          std::function<void(const QString &)> chosen);
    ui::DescribedOption *wifiPowerSaverOption = nullptr;
    ui::DescribedOption *disableStandbyOption = nullptr;
    ui::DescribedOption *hideBookOnSleepOption = nullptr;
    QStackedWidget *settingsPages = nullptr;
    QVector<QPushButton *> settingsTabButtons;
    ui::CaptionButton *disabledFeaturesButton = nullptr;
    QJsonObject featurePreferences;
    void showDisabledFeatures();
    void updateFeatureOptions();
    // The Display tab's Modes: Zen Mode, Dark Mode and Bold Mode. These point
    // at the shape that shows, cell or row. modesSwitched follows a change of
    // shape, after they point at the new one.
    std::unique_ptr<ModeOptions> modes;
    QCheckBox *zenModeOption = nullptr, *darkOption = nullptr, *bionicOption = nullptr;
    std::function<void()> modesSwitched;
    ui::DescribedOption *animationOption = nullptr, *openingCoverOption = nullptr;
    // Defaults: what new books start with. The reader opens the preset grid.
    ui::CaptionButton *textForNewBooksButton = nullptr;
    ui::DescribedOption *edgeLightOption = nullptr, *lightGestureFeedbackOption = nullptr;
    ui::DescribedOption *hideNonlinearOption = nullptr;
    ui::DescribedOption *inpageFootnotesOption = nullptr;
    // Zen mode shows one short page instead of the tabs: Dark mode, Light
    // when no edge swipe changes it, Sync when it is set up, About, and a bar
    // that leaves Zen mode only after a held press. Leaving turns Zen mode
    // off in the draft and shows all settings; closing Settings applies it.
    void setZenLayout(bool zen);

    std::function<void()> zenLightRequested, zenSyncRequested, zenScheduleRequested, zenLeft;
    ui::DescribedOption *zenDarkOption = nullptr;
    void setZenLightAvailable(bool available);
    void setZenSync(bool ready, bool enabled, const QString &last, const QString &automatic);
    ui::DescribedOption *automaticOpeningOption = nullptr, *minimalAnnotationOption = nullptr;
    ui::DescribedOption *standaloneModeOption = nullptr;
    ui::CaptionButton *defaultFontButton = nullptr, *uiFontButton = nullptr,
                      *uiMonoFontButton = nullptr, *uiWeightButton = nullptr,
                      *headerFooterFontButton = nullptr, *headerFooterWeightButton = nullptr;
    ui::CaptionButton *serifFontButton = nullptr, *sansFontButton = nullptr,
                      *monoFontButton = nullptr;
    ui::CaptionButton *dictionaryFontButton = nullptr, *dictionaryFontSizeButton = nullptr,
                      *dictionaryAlignmentButton = nullptr;
    ui::CaptionButton *columnsButton = nullptr;
    ui::CaptionButton *timeRemainingFormatButton = nullptr, *percentageFormatButton = nullptr,
                      *secondaryNumbersButton = nullptr;
    ui::CaptionButton *renderingButton = nullptr;
    ui::CaptionButton *verticalSpacingButton = nullptr;
    ui::CaptionButton *wordSpacingButton = nullptr, *trackingButton = nullptr,
                      *hangingPunctuationButton = nullptr, *widowsOrphansButton = nullptr;
    ui::CaptionButton *paragraphSpacingButton = nullptr, *beautifierButton = nullptr;
    ui::CaptionButton *sleepScreenButton = nullptr, *sessionTimeoutButton = nullptr,
                      *menuViewButton = nullptr;
    ui::CaptionButton *buttonControlsButton = nullptr;
    ui::CaptionButton *pageNavigationButton = nullptr, *tapZonesButton = nullptr,
                      *longPressButton = nullptr, *navigationBarButton = nullptr,
                      *tappableLinksButton = nullptr, *annotationInteractionButton = nullptr,
                      *chapterGroupsButton = nullptr;
    ui::CaptionButton *refreshButton = nullptr, *refreshStrengthButton = nullptr,
                      *menuGestureButton = nullptr, *swipeLimitsButton = nullptr;
    ui::CaptionButton *resetDefaults = nullptr, *resetPresets = nullptr, *resetBook = nullptr;
    QPushButton *openAcknowledgments = nullptr, *debugProgress = nullptr;
    DictionariesPage *dictionaries = nullptr;
    KosyncPage *kosync = nullptr;
    KosyncScheduleEditor kosyncSchedule;
    QLabel *settingsError = nullptr;

protected:
    void hideEvent(QHideEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool connectionsShown = false;

    // One small list per built-in chooser. Its inputs describe the rows
    // that were built, independently of this opening's selection and callback.
    struct SavedChoiceSheet
    {
        QPointer<ui::ModalOverlay> overlay;
        ui::RadioList *list = nullptr;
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
    QWidget *tabRail = nullptr, *optionsColumn = nullptr;
    QWidget *themingPage = nullptr;
    enum class PageState { Empty, Building, Ready };
    std::array<PageState, int(SettingsPage::Normalization) + 1> pageStates{};
    SettingsPanelInputs inputs;
    std::function<void(SettingsPage)> bindPage;
    void pageReady(SettingsPage page);
    void buildDisplay(QWidget *displayPage);
    void buildControls(QWidget *controlsPage);
    void buildDefaults(QWidget *defaultsPage);
    void buildStyling(QWidget *stylingPage);
    void buildSystem(QWidget *systemPage);
    void buildTheming();
    void buildNitpicks(QWidget *page);
    ui::DescribedOption *addPreferenceCheck(QWidget *page, QBoxLayout *rows, PreferenceCheck id,
                                            const QString &descriptionOverride = {});
    void buildNormalization(QWidget *page);
    QWidget *normalizationPresetBox = nullptr;
    QButtonGroup *normalizationPresets = nullptr;
    QHash<QString, ui::DescribedOption *> normalizationOptions;
    QJsonObject normalizationDraft;
    void buildAbout();
    void buildDebug(QWidget *debugPage);
    void buildZen();
    int fitZenLeave(bool shown, bool landscape);
    bool zen = false;
    QWidget *zenPage = nullptr, *zenMarkBox = nullptr, *zenLeaveBar = nullptr,
            *zenSyncSection = nullptr;
    // The hold button sits in the bar below the page, or in the heading on a
    // landscape screen, where the bar would take too much height.
    QPushButton *zenLeave = nullptr;
    QBoxLayout *headingLayout = nullptr, *leaveLayout = nullptr;
    ui::CaptionButton *zenLightButton = nullptr, *zenSyncButton = nullptr,
                      *zenAutomaticButton = nullptr, *zenAboutButton = nullptr;
    QLabel *settingsTitle = nullptr;
    ui::CellButton *backButton = nullptr;
    // A narrow screen shows the sections as a list. Choosing one opens its
    // page at full width, with a back cell in place of the close cell.
    bool listMode = false, sectionOpen = false;
    // A short screen keeps the rail but puts each icon beside its label, so
    // eight sections fit its height.
    bool shortRail = false;
    void styleTabs(bool list);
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
    QPointer<ui::ChoiceModal> restoreDialog, restorePresetsDialog, restoreBookDialog;

    QPointer<ui::ChoiceModal> standbyDialog;
    QPointer<ui::ChoiceModal> automaticOpeningDialog;
    QPointer<ui::ChoiceModal> standaloneOnDialog, standaloneOffDialog;
    // Builds a confirmation once and keeps it in `dialog`. Cancel and
    // dismissal run `dismiss`, and the primary button runs `confirmed`.
    ui::ChoiceModal *confirmation(QPointer<ui::ChoiceModal> &dialog, const char *name,
                                  const ui::ModalContent &content, const ui::ModalAction &cancel,
                                  const ui::ModalAction &confirm, std::function<void()> dismiss,
                                  std::function<void()> confirmed,
                                  const char *descriptionName = nullptr);
    ui::ChoiceModal *restoreConfirmation();
    ui::ChoiceModal *restorePresetsConfirmation();
    ui::ChoiceModal *restoreBookConfirmation();
    ui::ChoiceModal *standbyConfirmation();
    ui::ChoiceModal *automaticOpeningConfirmation();
    ui::ChoiceModal *standaloneModeConfirmation(bool on);
    void dialogCreated(ui::ChoiceModal *dialog);
    QPointer<ui::ModalOverlay> fontSheet;
    void releaseFontChoice();
    QHash<int, StyleSample> stylingSamples;
    // The open styling sheet, if any, and the option its preview shows.
    QPointer<QWidget> stylingPreview;
    std::function<void()> stylingSampleReady;
    AdvancedText stylingFeature = AdvancedText::WordSpacing;
    int stylingChoice = 0;
    void showStylingPreview();
    void fitStylingCard();
};
} // namespace kobalt::reader
