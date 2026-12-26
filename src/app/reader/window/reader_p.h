#pragma once
#include <QHash>
#include "app/reader/navigation/chapter_header.h"
#include "app/reader/navigation/recent_books_panel.h"
#include "app/reader/navigation/menu_session_label.h"

#include "app/reader/settings/dialogs/field_chooser.h"
#include "app/reader/settings/header_footer_view.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/light/light_gesture_controller.h"
#include "app/reader/activity/activity_controller.h"
#include "app/reader/annotations/annotation_controller.h"
#include "app/reader/annotations/bookmark_tray.h"
#include "app/reader/dictionaries/dictionary_word_controller.h"
#include "app/reader/controllers/book_lifecycle_controller.h"
#include "app/reader/controllers/kosync_controller.h"
#include "app/reader/navigation/navigation_controller.h"
#include "app/reader/controllers/overlay_manager.h"
#include "app/reader/sleep/sleep_controller.h"
#include "app/reader/sleep/sleep_save_recovery.h"
#include "app/reader/settings/text_presets_controller.h"
#include "app/reader/settings/interface_style.h"
#include "app/reader/settings/pages/theming_page.h"
#include "app/reader/settings/pages/controls_page.h"
#include "app/reader/settings/pages/styling_page.h"
#include "app/reader/settings/pages/nitpicks_page.h"
#include "app/reader/settings/preference_checks.h"
#include "app/reader/settings/preferences_store.h"
#include "app/reader/settings/settings_draft.h"
#include "app/reader/settings/pages/system_page.h"
#include "settings/features.h"
#include "support/page_labels.h"
#include "support/strings.h"
// Private to the reader window: its declaration and the widgets only it uses.
// Include it only from the reader's own translation units.
#include "ui/controls/buttons/dropdown_button.h"
#include "app/reader/settings/controls/font_button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/controls/page_scrubber.h"
#include "ui/controls/panel.h"
#include "app/reader/light/light_swipe_notice.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "ui/controls/indicators/bluetooth_indicator.h"
#include "ui/controls/indicators/wifi_indicator.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/dialogs/choice_modal.h"
#include "platform/api/keyboard_controller.h"
#include "ui/style/theme.h"
#include "app/reader_window.h"
#include "app/reader_interface.h"
#include "reading/reading_book.h"
#include "reading/appearance_settings.h"
#include "reading/reader_session.h"
#include "settings/page_navigation.h"
#include "ui/input/tap_filter.h"
#include "app/reader/settings/connections.h"
#include "reading/bookmark_session.h"
#include "reading/highlight_session.h"
#include "storage/annotation_export.h"
#include "storage/record_writer.h"
#include "app/reader/views/reading_page.h"
#include "app/reader/views/image_viewer.h"
#include "app/reader/settings/appearance_preview.h"
#include "app/reader/panels/choice_screen.h"
#include "app/reader/navigation/chapter_contents.h"
#include "app/reader/navigation/chapter_graph.h"
#include "app/about/acknowledgments.h"
#include "app/reader/light/light_panel.h"
#include "app/reader/annotations/bookmark_list.h"
#include "app/reader/dictionaries/dictionary_panel.h"
#include "app/reader/navigation/link_panel.h"
#include "app/reader/panels/search_panel.h"
#include "app/reader/settings/appearance_panel.h"
#include "app/reader/settings/dialogs/appearance_sheet.h"
#include "app/reader/settings/controls/strip_size_control.h"
#include "app/reader/settings/appearance_types.h"
#include "app/reader/settings/dialogs/swipe_limits_dialog.h"
#include "app/reader/settings/dialogs/text_size_dialog.h"
#include "settings/text_presets.h"
#include "app/reader/settings/styling_samples.h"
#include "app/reader/dictionaries/word_list.h"
#include "app/reader/dictionaries/word_page.h"
#include "storage/annotation_database.h"
#include "ui/style/fonts.h"
#include "app/reader/settings/appearance_controller.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "app/reader/navigation/navigation.h"
#include "platform/api/reader_host_services.h"
#include "platform/api/reader_orientation.h"
#include "render/screen_refresh.h"
#include "support/main_thread.h"
#include <QCheckBox>
#include <QElapsedTimer>
#include <QEvent>
#include <QFrame>
#include <QImage>
#include <QJsonObject>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSet>
#include <QStackedWidget>
#include <QTimer>
#include <functional>
#include <memory>
#include <tuple>

class QVBoxLayout;

namespace kobalt::ui {
class ChoiceModal;
class NoticeModal;
} // namespace kobalt::ui

namespace kobalt::reader {
enum class SettingsPage;
class SettingsPanel;
class SleepGallery;
class SleepEditor;

class Reader;

struct PreparedWidgets
{
    BookmarkTray *pins = nullptr;
    ui::ModalOverlay *busyNotice = nullptr;
    ui::LightSwipeNotice *brightnessNotice = nullptr;
    LightPanel *lightPanel = nullptr;
    DictionaryPanel *dictionary = nullptr;
    LinkPanel *link = nullptr;
    SearchPanel *search = nullptr;
    ImageViewer *image = nullptr;
    ChapterGraph *stats = nullptr;
    ChoiceScreen *choices = nullptr;
    BookmarkList *marks = nullptr;
    ui::ModalOverlay *selection = nullptr;
    SettingsPanel *settings = nullptr;
    AppearanceSheet *menu = nullptr;
    HeaderFooterView *headerFooter = nullptr;
    WordList *words = nullptr, *allWords = nullptr;
    WordPage *wordPage = nullptr;
    ui::PageScrubber *scrubber = nullptr;
    ToolbarComposition toolbar;
};

// A prepared window belongs to its host page. Other hosts use a detached holder.
struct PreparedControls : PreparedWidgets
{
    // Destroy Navigation before QWidget deletes the toolbar it uses, including
    // when a change to the interface size replaces the whole holder.
    struct Holder final : QWidget
    {
        std::unique_ptr<Navigation> navigation;
    };

    std::unique_ptr<Holder> holder;
    QPointer<Reader> staged;
    QWidget *root() const;
    QList<QPointer<QWidget>> stagedPanels;
    QVariantList themeInputs;
    QPalette themeColors;

    struct PreparedPalette
    {
        QPointer<QWidget> widget;
        QPalette colors;
    };

    QHash<const QWidget *, PreparedPalette> palettes;
    bool hasPreparedPalette(const QWidget *widget) const;
    void theme(const ReaderDisplay &display, ReaderBrand brand, const QJsonObject &preferences);
    bool matchesTheme(const QWidget *reader, const QPalette &colors) const;
    std::unique_ptr<AppearancePanel> appearance;
    int density = ui::density();
    qreal scale = ui::textScale();
    qreal iconScale = ui::detail::iconScale;
    QFont font = ui::interfaceFont();
    bool includeWords = annotationDatabaseEnabled();
    QString returnLabel;
    AppearancePanelInputs appearanceInputs;
    PageAnimationSupport animations = PageAnimationSupport::Unavailable;
    bool refreshSupported = false;
    bool systemGrayscale = false;
};

// Values tied to one opening. Reset them together before another book can bind.
struct ReaderBookState
{
    ui::SampleAppearance choicesFontAppearance;
    quint64 imageRequest = 0;
    enum class AnnotationMenu { Selection, PageActions };
    bool annotationShowActionsPending = false;
    bool annotationPageActionFailed = false;
    QString annotationFrame;
    // The layout and position of the page that the current draft belongs to.
    QString annotationPlace;
    AnnotationMenu annotationMenu = AnnotationMenu::Selection;
    QRect annotationActionAnchor;
    QVector<QRect> savedHighlightRects;

    qint64 annotationImageKey = 0;
    bool annotationPresentationCapture = false;
    std::function<void(bool)> annotationPresentationReady;
    bool wifiConnected = false;
    int cacheEviction = 0;
    QPointer<kobalt::ui::ModalOverlay> evictionDialog;
    bool reusePreparedTheme = false;
    // The palette applyTheme gave the widgets. The window's own palette is
    // already themed, so it is not a base for another one.
    QPalette themePalette;
    // The power saver's request at sleep. Wake deletes it, which drops a
    // Bluetooth answer that arrives after wake.
    QPointer<QObject> wifiSleepRequest;
    bool manualWifi = false;
    bool controlsStale = false;
    kobalt::ReaderSession *session = nullptr;
    QPointer<kobalt::ReaderOrientation> orientation;
    QPointer<kobalt::ui::ModalOverlay> syncDialog, finishDialog;
    bool finishChoiceForExit = false;
    bool importingProgress = false, comparingProgress = false;
    bool nativeReadingDeferred = false;
    // A progress check found the reader busy. refresh() repeats it once free.
    bool progressCheckDeferred = false;
    bool lifecycleHidden = false;
    bool wifiHeldBeforeSleep = false;
    ui::Panel *exitPaper = nullptr;
    bool sleepNeedsImageCleanup = true;
    QTimer *clockTimer = nullptr;
    // The local date, minute of the day and UTC offset distinguish repeated
    // minutes after standby or a time zone change.
    using ClockMinute = std::tuple<QDate, int, int>;
    ClockMinute timerMinute, displayedMinute;
    QString displayedClock;
    bool clockUsesDesktopFill = false;
    QLabel *menuClock = nullptr;
    MenuSessionLabel *menuSession = nullptr;
    kobalt::ui::BatteryIndicator *menuBattery = nullptr;
    kobalt::ui::BluetoothIndicator *menuBluetooth = nullptr;
    kobalt::ui::WifiIndicator *menuWifi = nullptr;
    kobalt::reader::Connections *connections = nullptr;
    kobalt::ReadingPage *page = nullptr;
    ChapterHeader *header = nullptr;
    AppearanceSheet *menu = nullptr;
    kobalt::ui::Panel *topControls = nullptr;
    BookmarkTray *pinnedBookmarks = nullptr;
    QVector<kobalt::ui::CellButton *> pinnedButtons;
    QPointer<RecentBooksPanel> recentPanel;
    kobalt::ToolbarComposition toolbarComposition;
    SettingsPanel *general = nullptr;
    SettingsDraft settingsEdit;
    kobalt::LightPanel *lightPopup = nullptr;
    QPointer<kobalt::reader::TextSizeDialog> textSizeDialog;
    QPointer<kobalt::reader::SwipeLimitsDialog> swipeLimitsDialog;
    bool textSizeFromTheming = false;
    QJsonObject preferences;
    kobalt::ui::ModalOverlay *busyNotice = nullptr;
    QPointer<kobalt::ui::ModalOverlay> shutdownNotice;
    std::function<void()> pendingRotation;
    QSize rotationTarget;
    kobalt::ui::LightSwipeNotice *brightnessNotice = nullptr;
    QPointer<kobalt::ui::ModalOverlay> debugDialog;
    bool warmthSupported = false;
    int pendingDarkMode = -1;
    bool applicationQuitting = false;
    bool seekOpen = false;
    kobalt::Acknowledgments *acknowledgments = nullptr;
    QStackedWidget *panels = nullptr;
    QLabel *previewLabel = nullptr;
    kobalt::reader::AppearancePreview *appearancePreview = nullptr;
    kobalt::reader::AppearancePreview::Axis appearancePreviewAxis =
            kobalt::reader::AppearancePreview::Axis::None;
    kobalt::ui::PageScrubber *pageScrubber = nullptr;
    bool themeReady = false, darkTheme = false;
    // openSettings() selects the first page itself and fits once at its end,
    // so a page change while it runs needs no fit of its own.
    bool openingSettings = false;
    // Header and footer. The preset is saved per book; the Custom layout is
    // shared by every book that selects it.
    kobalt::headerfooter::Preset chromePreset = kobalt::headerfooter::Preset::Default;
    // Header and footer and the field list fill the reading area like
    // Chapters, over the Layout panel, which stays open beneath them.
    kobalt::reader::HeaderFooterView *headerFooterView = nullptr;
    // Made the first time a header or footer slot is chosen.
    kobalt::reader::FieldChooser *fieldChooser = nullptr;
    std::function<void(const std::function<void(kobalt::headerfooter::Layout &)> &)>
            fieldChooserEdit;
    QElapsedTimer paginationClock;
    bool paginationSeen = false;
    // The layout whose page numbers the open search results show.
    quint64 searchLayout = 0;
    bool provisionalChapterCount = false;
    QTimer *statusTimer = nullptr;
    // How long the whole book took after the session's layout start that
    // statusLayout names, or -1 until it shows.
    quint64 statusLayout = 0;
    qint64 statusWholeBookMilliseconds = -1;
    kobalt::ui::SettingSlider *bookSlider = nullptr;
    QStringList pickerNativeFamilies;
    bool resizePending = false;
    // The settled size still needs a layout. An exit or the background held it up.
    bool resizeDeferred = false;
    bool choosingTypography = false, dismissingFontTouch = false, dismissingFontMouse = false;
    QString navigationFontFace;
    QPointer<kobalt::ui::ModalOverlay> fontDefaultDialog, settingsSheet;
    bool linkReturnAvailable = false;
    QString imageSuggestionPosition;
    bool imageSuggestionDismissed = false;
    kobalt::ui::Panel *linkDiscovery = nullptr;
    QLabel *linkDiscoveryHint = nullptr, *linkDiscoveryExit = nullptr;
    bool revealingLinks = false;
    QString revealedPosition;
    QRect lookupBounds;
    bool lookupVertical = false;
    bool restoringBrowserLookup = false;
    bool statusBoundaryPending = false;
    quint64 chapterActionRequest = 0;
    QPointer<ui::ModalOverlay> chapterActions;
    ui::TapFilter pageTurnFilter;
    QElapsedTimer pageTurnClock;
    // Runs from a tap or swipe until its page is painted; invalid otherwise.
    QElapsedTimer turnStarted;
    // How long the last turn took from the accepted tap to its page image,
    // for the header and footer. Negative before the first turn.
    qint64 pageTurnMilliseconds = -1;
    // The Settings button ignores the second tap of a double tap on a panel's
    // close cell, which sits where the Settings button is. A tap that waited
    // in the queue while the screen repainted still counts as part of the
    // double tap, but only if it was pressed within the guard time of the
    // first. Closing Settings can hold the GUI longer than that on a device.
    bool closeGuarded = false;
    bool closingFromMenu = false;
    int closeGuardGeneration = 0;
    // Source timestamps of the newest press and of the press that armed the
    // close guard. Zero when the platform gives no timestamp.
    quint32 lastPressTime = 0, closeGuardPressTime = 0;
    // Full flashes clear the ghosting that partial page turns leave behind.
    // Turns since the last flash, for the Refresh the screen setting.
    RefreshCadence refreshCadence;
    QPointer<kobalt::ui::ModalOverlay> refreshPopup, wordScopePopup;
    QPointer<kobalt::ui::ModalOverlay> sleepPopup;
    QPointer<kobalt::reader::SleepGallery> sleepGallery;
    QPointer<kobalt::reader::SleepEditor> sleepEditor;
    QPointer<kobalt::ui::ChoiceModal> greetingEditor;
    QPointer<kobalt::ui::ModalOverlay> pageNavigationPopup, tapZonesPopup, longPressPopup,
            navigationBarPopup, menuViewPopup, tappableLinksPopup, footnoteDetectionPopup,
            chapterGroupsPopup, annotationInteractionPopup;
    QPointer<kobalt::ui::ModalOverlay> menuGesturePopup;
    mutable kobalt::BookmarkLayoutKeyCache bookmarkLayout;
    QPointer<ui::ModalOverlay> pendingBookmarkActions;
    QPointer<kobalt::ui::ModalOverlay> customReplaceDialog;
    QPointer<kobalt::ui::ModalOverlay> annotationErrorDialog, settingsWriteErrorDialog;
    QPointer<kobalt::ui::ModalOverlay> formattingWarningDialog;
    QPointer<kobalt::ui::ModalOverlay> memoryLimitWarningDialog;
    bool textSizeRebuildPending = false, textSizeRebuildQueued = false;
    // Keep Settings on screen until the rebuild can replace it or a close
    // can uncover the page. Further input defers the rebuild until close.
    enum class TextSizePanel { None, Keep, Hide };
    TextSizePanel textSizePanel = TextSizePanel::None;
    // The overlay is being replaced. The event filter and the frame hints
    // leave its pointers alone until it is built again.
    bool rebuildingOverlay = false;
    // The last radio states the host reported. The menu shows them again
    // after a rebuild.
    WifiStatus lastWifi;
    BluetoothStatus lastBluetooth;
    bool wifiReported = false, bluetoothReported = false;
    // Set by closeForReload() until the close finishes or is abandoned.
    bool closingForReload = false;
    bool flashAfterMenu = false, flashAfterPagePreview = false;
    // Turning Zen mode on or off replaces the whole menu. The first frame
    // after Settings closes clears the panel.
    bool flashAfterZenSwitch = false;
    // Whether the last painted frame showed Zen mode's Chapters or Bookmarks
    // view, or Settings over the Zen menu.
    bool zenViewPainted = false, zenSettingsPainted = false;
    int navigationActive = -1;
    bool navigationPanelPainted = false;
    bool turnPainted = false;
    // Record the local opening after the first page paints. Native status is
    // attempted once during preparePresentation, before this window takes input.
    bool recordedOpening = false;
    bool homeSyncDue = false;
    // Stages of the opening for "reader-shown".
    QJsonObject openingStages;
    QElapsedTimer openingStarted, building, showing;
    bool shownOnce = false;
    // Local opening saves are queued after the first page paints.
    bool pagePainted = false;
    QPointer<kobalt::ui::ChoiceModal> closeSaveError;
};

struct ReaderTestAccess;

class Reader : public kobalt::ReaderWindow,
               private ReaderBookState,
               private BookLifecycleController::ExitView
{
public:
    friend struct ReaderTestAccess;
    ~Reader() override;
    std::shared_ptr<PreparedControls> park(QWidget *parent) override;
    void releaseBook() override;
    Reader(QWidget *parent, Qt::WindowFlags flags);
    // Navigation restores its toolbar on destruction, so it must live
    // with the reader that owns the widgets, even before a book binds.
    std::unique_ptr<Navigation> stagedNavigation;
    void bind(std::unique_ptr<kobalt::ReadingBook> openedBook,
              kobalt::ReaderOrientation *orientation, kobalt::ReaderHostServices hostServices);

    bool statsUseWholeVolume() const
    {
        return !session->hasMainTextBoundary()
                || preferences.value("stats_word_scope").toString() == "volume";
    }

    void updateGraph();
    void openStatsWordScope();
    void refresh();
    void refreshRenderNotice();
    bool recentBooksEnabled() const override;
    bool readyForPresentation() const override;
    void prepareRotation(QSize target, std::function<void()> rotate) override;
    void preparePresentation(std::function<void(bool)> finished) override;
    void checkpoint() override;
    void checkpointForBackground(std::function<void(bool)> done) override;

    void syncOnResume() override
    {
        homePositionPending = false;
        // Activation and a forwarded launch can each check the firmware
        // position. Only the first check after Home starts an opening sync.
        if (!homeSyncDue) {
            progressSync->resume();
            return;
        }
        homeSyncDue = false;
        progressSync->syncOnResume();
    }

    void resumeHostProgress(const ReadingProgress &, std::function<bool()> current,
                            std::function<void(bool)> done) override;
    const char *prepareForStandby() override;
    bool pendingStorageSave() const override;

    bool transitionSaveFailed() const override { return hostLifecycle->transitionSaveFailed(); }

    void revokeNativeReading() override;
    void finishStorageSave(std::function<void(bool)> finished, bool nativeAllowed = true) override;
    void setOpeningSaveState(OpeningSaveState state) override;
    bool openingSaveParked() const override;
    bool canReload() const override;
    bool closeForReload() override;

    bool reloadRequested() const override { return closingForReload; }

    void prepareUsb(std::function<void()> finished, bool save = false) override;
    void showShutdownNotice(bool restarting) override;
    void prepareShutdown(std::function<void()> finished, bool allowFailedSave = false) override;
    Qt::ScreenOrientation readingOrientation() const;
    sleep::Snapshot powerScreenSnapshot() override;
    void sleepReader(bool externalScreenVisible) override;

    bool asleep() const override { return lifecycleHidden; }

    bool pendingNetworkSync() const override { return progressSync->finalPending(); }

    bool pendingOpeningSync() const override { return progressSync->openingPending(); }

    void prepareWake() override;
    void cancelWake() override;
    void sleepViewReady() override;
    void wakeReader() override;
    void resumeReadingClock() override;
    void progressTick() override;

    ReaderRefreshPage *refreshPage() const override { return page; }

    void refreshHostPresentation() override;

    ReaderRefreshPreview *refreshPreview() override { return page; }

    void showPosition(const QString &position) override { goToPassage(position); }

    void swipeReadingSurface(int direction) override;
    void cancelPageGesture() override;
    void pageButton(int direction) override;
    void physicalPageButton(int key, int direction) override;
    void scriptedPageButton(int direction) override;
    QJsonObject benchmarkState() const override;
    QJsonObject inspect() override;
    bool benchmarkCommand(int command, int argument, const QString &anchor) override;

    bool closeGuardActive() const override { return closeGuarded; }

    bool selectionContains(QPoint point) const override
    {
        return page && page->annotationContains(point - QPoint(0, page->topHeight()));
    }

    bool busy() const override
    {
        return (isVisible() && !pagePainted) || resizeTimer.isActive() || session->busy()
                || session->preparingNeighbours() || stylingSamples.busy();
    }

    void setOpeningTiming(const QElapsedTimer &started, const QJsonObject &stages) override;

    kobalt::ActionTiming closingTiming() const override { return hostLifecycle->closingTiming(); }

    void locateText(const QString &text, std::function<void(QPoint)> found) override;
    void locateLink(const QString &label, std::function<void(QPoint)> found) override;

protected:
    bool event(QEvent *event) override;
    void prepareFrame();
    bool takesPageKeys() const;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void closeEvent(QCloseEvent *event) override;

private:
    // Declared first. Qt sends child events while constructing and destroying members.
    bool readerEventsEnabled = false;
    std::unique_ptr<QObject> bookContext;

    // A window can outlive several books. A late reply belongs only to its opening.
    class BookGuard
    {
        Reader *reader;
        QPointer<QObject> context;

    public:
        explicit BookGuard(Reader *window) : reader(window), context(window->bookContext.get()) { }

        operator Reader *() const { return context ? reader : nullptr; }

        Reader *operator->() const { return reader; }
    };

    void detachBook();
    // Save the original widget pointers before buildOverlay takes them.
    // A text size rebuild invalidates this set.
    PreparedWidgets reusable;
    QSet<QObject *> shownPanels;
    bool parked = false;
    void updateReadingMenuTime();
    void observeReading();
    void buildBookLifecycleController();
    // Each book gets its own page, header, session callbacks, timers and light.
    // The overlay is every control above the page. Its widgets read the
    // interface text size as they are built, so a new size builds the overlay
    // again; see rebuildOverlay(). Each build step makes one group of widgets
    // and connects their signals.
    void buildReadingPage();
    void buildNoticeTimers();
    // Builds the overlay widgets that the first frame and the reading menu
    // need, in the order that decides their stacking. `built` records the
    // time of each step.
    void buildOverlay(const std::function<void(const char *)> &built = {});
    // Each panel adopts its widget before connecting the book callbacks.
    QWidget *buildDictionaryPanel();
    QWidget *buildLinkPanel();
    QWidget *buildSearchPanel();
    QWidget *buildImageViewer();
    QWidget *buildChapterGraph();
    QWidget *buildChoices();
    // Bookmarks, with the saved words views that cover it.
    QWidget *buildBookmarkList();
    QWidget *buildAnnotationPopover();
    // Polish, theme and stack each panel before sizing them together.
    void attachPanel(const char *operation, QWidget *(Reader::*build)(), QWidget *above);
    void placePieces();
    void buildPinnedBookmarks();
    OverlayPiece<kobalt::DictionaryPanel> dictionaryPanel;
    OverlayPiece<kobalt::LinkPanel> linkPanel;
    OverlayPiece<kobalt::SearchPanel> searchPanel;
    OverlayPiece<ImageViewer> imageViewer;
    OverlayPiece<kobalt::ChapterGraph> chapterGraph;
    OverlayPiece<kobalt::ChoiceScreen> choices;
    OverlayPiece<kobalt::BookmarkList> bookmarkList;
    AnnotationController::Overlays annotationOverlays;
    // Detach the controllers before discarding the overlay or returning
    // its reusable panels to the page host.
    void tearDownOverlay(PreparedControls *keep = nullptr);
    // The overlay's place in the window, also after a resize.
    void placeOverlays();
    // `notice` shows the On or Off indicator. Quick annotation mode passes false.
    void enterAnnotations(bool notice = true);
    void leaveAnnotations(bool notice = true);
    void showAnnotationModeNotice();
    void annotationTap(QPoint point);
    void requestAnnotationPageEdges();
    Qt::ArrowType annotationPageEndArrow() const;
    bool canEndAnnotationOnPreviousPage() const;
    bool toggleAnnotationPageActions();
    void moveAnnotationEndToAdjacentPage(int direction);
    AnnotationController::DragActions annotationDragActions();
    bool beginAnnotationDrag(QPoint point, int boundary);
    void moveAnnotationDrag(QPoint point);
    void finishAnnotationDrag(bool cancelled);
    void selectionResolved();
    void clearAnnotationDraft();
    bool annotationMenuSelectionEnabled() const;
    void syncAnnotationControls();
    void saveAnnotation(std::function<void(const QString &)> after = {});
    QPoint selectionLinkPoint() const;
    void showAnnotationActions();
    void updateAnnotationRects(bool showActions = false);
    void paintAnnotationDraft();
    void syncAnnotations();
    QString annotationViewportKey() const;
    void finishAnnotationPresentation();
    void editAnnotation(const QString &id, bool navigate = true);
    using SavedLocation = AnnotationController::SavedLocation;
    void showSavedAnnotationAt(const QString &id, SavedLocation location, bool navigate);
    // The color and style choices of a saved highlight. `colorStep` comes
    // from a noted highlight's Color action and offers Discard instead of the
    // highlight's other actions.
    void showSavedAppearance(const QString &id, SavedLocation location, bool navigate,
                             bool colorStep);
    void openNoteEditor(const QString &id);
    // Tells the Kobo refresh that a finger drags a selection or a handle.
    void setAnnotationDragRefresh(bool dragging);
    // Which presses the open selection menu passes on to the handles.
    void syncPopoverExclusions();
    void showSavedAnnotation(const QString &id, QRect anchor, bool navigate = false);
    void showAnnotationMatches(QVector<QString> ids, QRect anchor, int page = 0);
    void removeAnnotation(const QString &id);
    // A released hold still looks for its word or for the definition.
    bool lookupUnderWay() const;

    struct AnnotationAction
    {
        QString name;
        kobalt::ui::ControlIcon icon;
        QString label;
        std::function<void()> run;
    };

    AnnotationAction savedLookupAction(SavedLocation location);
    void annotationActionsFor(const QVector<AnnotationAction> &actions, QRect anchor,
                              AnnotationMenu menu = AnnotationMenu::Selection,
                              const QString &paletteColor = {},
                              std::function<void(QString)> colorChanged = {},
                              const QString &selectedStyle = {},
                              std::function<void(QString)> styleChanged = {},
                              const QString &note = {});

    bool hasColorDisplay() const
    {
        return services.display.colorDisplay && services.display.colorDisplay();
    }

    bool hasColorSchemes() const { return services.display.colorSchemes && hasColorDisplay(); }

    QString activePalette() const
    {
        return hasColorSchemes() ? settingsEdit.theme.palette : QString();
    }

    void syncAnnotationAppearance();

    bool minimalAnnotationMode() const
    {
        return preferences.value("minimal_annotation_mode").toBool(false);
    }

    void startClockTimer();
    void startDeviceObservers();
    // The radio switches, made on first use so the observers and Settings
    // share one.
    kobalt::reader::Connections &radioConnections();
    void buildSleepController();
    SleepController::State sleepState() const;
    void buildToolbar();
    void buildScrubber();
    kobalt::reader::AppearanceLayout buildMenu();
    void buildAppearance(const kobalt::reader::AppearanceLayout &layout);
    // Bind the prepared Text and Layout controls to the current book.
    void ensureAppearance();
    kobalt::reader::AppearanceLayout appearanceLayout;
    std::unique_ptr<AppearancePanel> appearancePanel;
    // Attach the prepared Settings panel and connect its reader actions.
    void buildSettings(QWidget *parent);
    UpdateChannel savedUpdateChannel() const;
    QString automaticUpdateDueDate() const;
    void checkForAutomaticUpdate();
    void showUpdateOffer(const QString &version, std::function<void()> install);
    void presentChoice(ui::ChoiceModal *choice, std::function<void()> accepted);
    void prepareNewWidgets(QWidget *root);
    void showZenSettings();
    void restoreAppearanceDraft();
    void showSettingsPage(SettingsPage section);
    void ensureSettings();
    void askCacheEviction(bool allBooks);
    // Set when the reader closes to evict the parsed-book cache: 1 for this
    // book, 2 for every book.
    // What applyTheme gives each widget: the reader palette, its text and
    // button icons. Also for widgets built after the theme.
    bool themeWidget(QWidget *widget, const QPalette &colors);
    bool settingsVisible() const;

    void buildKosync();
    void updateKosyncToolbar();
    // At opening, wait for the first paint and a quiet reader. At sleep,
    // wait for the final sync.
    bool wifiPowerSaverVisible() const;
    bool wifiPowerSaverApplies(bool sleeping = false) const;
    void saveWifiPowerAtSleep();
    void cancelWifiPowerAtSleep();
    void prepareAnnotationPresentation(std::function<void(bool)> finished);
    void showFontPicker();
    void showFontDefaultDialog(const QString &face, bool instructions);
    void buildNotices();
    void connectLightGestures();
    void connectPageInput();
    void tapPage(QPoint point, quint32 sourceTime, bool checkLinks = true);
    // The phases of refresh(), in this order.
    bool publishPendingDarkMode();
    void syncFrameState();
    void dismissAppearance(AppearanceController::Dismissal reason, bool returnToReading);
    void updateAppearanceHeader();
    bool syncFontPicker();
    void showChapterText();
    void updateHeaderText(const QString &chapter);
    void showPageImage(const QImage &nextImage);
    QRect appearancePreviewSpace() const;
    bool appearancePreviewFits() const;
    void syncAppearancePreview();
    void paintTurn();
    void syncAppearanceControls(bool pickingFont);
    void fitAppearance();
    void syncReadingControls();
    // After a page turn with the menu and every panel hidden, refresh() skips
    // the control syncs and marks the controls stale. They sync before they
    // show: showControls() and openPanel() sync on their own, and the event
    // filter catches every other way a control container becomes visible.
    bool controlsHidden() const;
    void syncReadingState();
    void syncStaleControls();
    void publishResize();
    void openPendingDestination();
    kobalt::ReaderHostServices services;
    std::unique_ptr<kobalt::WindowPresentation> presentation;
    std::unique_ptr<kobalt::ReadingBook> book;
    static ClockMinute clockMinute(const QDateTime &now);
    void dismissRecentBooks();
    void placeRecentBooks(bool opening = false);
    std::unique_ptr<kobalt::reader::Navigation> navigation;
    ControlsPage *builtControls() const;
    void openControl(ControlsPage::Row row);
    std::unique_ptr<kobalt::LightControls> light;

    bool hideNativeStatus() const;
    // The size that applies without a choice: 125% with a larger system
    // text size, otherwise 100%.
    int platformTextSizePercent() const;
    // Opens the Text size dialog from the Display tab or from Theming.
    // Settings reopens on the same tab after the new size applies.
    void openTextSizeDialog(bool theming);
    void showTextSizeRows();

    // Zen mode keeps only Chapters, Search, Annotate and Bookmarks in the reading menu.
    bool zenMode() const { return preferences.value("zen_mode").toBool(false); }

    // Shows or hides Zen mode's reading stats and remembers the choice.
    void toggleZenStats();
    void setDenseGraph(bool dense);

    QTimer renderNoticeTimer, resizeTimer, rotationTimer;
    void presentRotation();
    void cancelRotation();
    void reopenAnnotationActions();
    OverlayManager::Inventory overlayInventory() const;
    OverlayManager overlays{ [this] { return overlayInventory(); } };
    std::unique_ptr<LightGestureController> lightGestures;

    bool navigateAvailable() const { return features::enabled(preferences, features::Navigate); }

    void openSeek();
    void showSeekPage();

    bool acknowledgmentsVisible() const { return acknowledgments && acknowledgments->isVisible(); }

    kobalt::reader::FieldChooser *ensureFieldChooser();
    QWidget *chromeView() const;
    void openHeaderFooterView();
    void closeChromeViews();
    enum class ChromeFields { Reading, SlotMap, Chooser };
    kobalt::headerfooter::Values chromeValues(ChromeFields fields);
    kobalt::headerfooter::Layout customChrome() const;
    // Custom has a saved layout that differs from Kobalt's.
    bool customModified() const;
    // Before an edit replaces a modified Custom layout with a preset's, ask.
    void confirmCustomReplace(const std::function<void()> &proceed,
                              const std::function<void()> &cancel);
    // Reads the preset and layout from the preferences and shows them.
    void loadChrome();
    // Saves the preset, and the Custom layout when given, then shows them.
    void saveChrome(kobalt::headerfooter::Preset preset,
                    const kobalt::headerfooter::Layout *custom = nullptr,
                    std::function<void()> saved = {});
    void applyStripText(const kobalt::headerfooter::Layout &layout);
    void syncChromeControls();
    void openFieldChooser(int slot);
    void closeFieldChooser();
    // True when a slot shows something that changes with the clock.
    bool chromeTicks() const;
    // The Book status field refreshes every 5 seconds, and only while it
    // shows in a header or footer of the reading page. Without it nothing
    // wakes the reader for it.
    bool bookStatusShown() const;
    bool countingPages() const;
    bool menuShowsPagination() const;
    // A whole book from the parsed-book cache is usually ready within
    // moments. The menu shows its count only once it has taken longer than
    // cachedCountQuietMilliseconds. paginationClock runs from the start of
    // each count, and cachedCountShown asks the menu again when the time
    // is up.
    static constexpr int cachedCountQuietMilliseconds = 2000;
    qint64 cachedCountHoldMilliseconds() const;
    QTimer cachedCountShown;
    void syncStatusTimer();
    bool clockNeeded() const;
    bool paceNeeded() const;
    // Controllers that reference the book are created once in bind(), after preparation.
    std::unique_ptr<AppearanceController> appearanceEdit;
    using AppearanceDestination = kobalt::reader::AppearanceController::Destination;
    void updateOrientationBlock();
    bool rotationControlsBlocked() const;
    void closeSearch();
    void openSearch(const QString &query = {}, bool resume = false);
    void openThemingChoice(ThemingPage::Row row);
    void markThemeCustom();

    void syncLocationUnits();

    bool publisherPagesEnabled() const
    {
        return preferences.value("publisher_page_numbers").toBool();
    }

    QString currentPrintedPage() const
    {
        return publisherPagesEnabled() ? session->currentPrintedPage() : QString();
    }

    QString displayedBookPosition() const
    {
        const auto printed = currentPrintedPage();
        return printed.isEmpty() ? session->displayBookPosition(secondaryNumberStyle())
                                 : strings::get("search_panel.page_number").arg(printed);
    }

    // Names a page of the open book in the same way everywhere.
    PageLabel pageLabel() const
    {
        return [this](int page) { return session->displayPageLabel(page, secondaryNumberStyle()); };
    }

    QString secondaryNumberStyle() const
    {
        return preferences.value(secondaryNumberKey).toString(secondaryNumberStyles().first());
    }

    void applyThemeFonts();
    void applyInterfaceFonts();
    void showSettingsFonts();
    void showSettingsFonts(SettingsPage section);
    void openSettingsFont(const QString &key);
    std::unique_ptr<NavigationController> navigationController;

    bool linksActive() const;
    // What covers the page. Each caller adds the terms that only it needs.
    // A typography panel, Settings or a choice screen.
    bool sheetOpen() const;
    bool hasWarningOrErrorDialog() const;
    bool hasPositionDialog() const;
    // A finish choice can still be saving after its dialog has gone.
    bool positionPromptOpen() const;
    // A tool over the page: the chapter graph, the light popup, the
    // dictionary, search, acknowledgments, a link or a pending lookup.
    bool readingToolOpen() const;
    void syncLinkDiscovery();
    void showRevealedLinks();
    void leaveRevealedLinks();
    void hideRevealedLinks(bool restoreControls = true);
    void dismissLinks();
    void updateLinkReturn();
    bool openLink(QPoint point, bool direct = false, quint32 sourceTime = 0);
    void presentLink(const LinkDetails &details, QRect bounds, ui::PanelTiming &timing);
    void goToPassage(const QString &target, bool pinnedShortcut = false,
                     QAbstractButton *source = nullptr);
    std::unique_ptr<DictionaryWordController> dictionaryWords;

    void dismissLookup(bool keepGesture = false);
    void dismissDictionary();
    // Closes a lookup when its page goes away or changes size.
    void endLookup();
    void updateLookupBounds();
    void lookupSelection();
    void lookupRange(const TextRange &range, std::function<void()> locate);
    void showDictionaryVisit(bool record = true);
    void restoreBrowserLookup();
    QRect readingCardArea() const;
    bool readingCardsExpanded() const;
    void rememberReadingCardSize(bool expanded);
    std::unique_ptr<ActivityController> activityController;
    void resizeText(QSize viewport = {});
    // Lays out the settled window size, or waits until reading can continue.
    void layoutResize();
    void resumeResize();
    // The host's cutout and corner bands for the requested screen size.
    kobalt::SafeArea safeArea(QSize screen = {}) const;
    // The book's text area: the window without the safe area, header and footer.
    QSize bodySize(QSize screen = {}) const;
    ReadingPage::ReflowLayout reflowLayout() const;
    void applyTheme(bool dark);
    void registerPickerFonts(const QString &family = {});
    QString bookFace();
    int dictionaryWeight() const;

    void startClock();
    void startClock(const QDateTime &now);
    QDateTime localDateTime() const;
    QString clockText();
    void updateMenuStatus(bool refreshDevice = false);
    void updateMenuSession();
    void updateBatteryIndicators(const BatteryStatus &battery);
    void updateReadingStats();
    void configureNavigation();
    void activateNavigation(kobalt::NavigationDestination destination);
    QRect panelBounds(int panelHeight) const;
    void syncNavigation();
    void syncPinnedBookmarks();
    void syncStatusBoundary();
    void showControls();
    // returnToPage is false when another view replaces the menu, such as Search.
    void dismissControls(bool returnToPage = true);
    void hideControls(bool returnToPage = true);
    void finishJump(bool search = false, QAbstractButton *source = nullptr);
    void completePendingJump();
    void clearPendingJump();
    void hideMenuForExitDialog();
    enum class PendingJumpDismiss { None, Controls, Search };
    PendingJumpDismiss pendingJumpDismiss = PendingJumpDismiss::None;
    QPointer<QAbstractButton> pendingJumpButton;
    void toggleLight();
    void fitSettings(bool opening = false);
    void openSettings();
    void applyEdgeLight();
    void applyDarkMode(bool enabled);
    void applyBoldReading(bool enabled);
    // The Custom editor, or the arrange page of a design whose status moves.
    void openSleepEditor(sleep::Design design);
    void closeSleepEditor();
    // Each status design's place for the open book.
    QHash<int, sleep::Place> sleepPlaces() const;
    void showSleepScreen();
    void openSleepScreen();
    void showSleepHelp(const QString &name, const QString &title, const QString &description,
                       const QString &hintName = {});
    void editSleepGreeting();
    std::unique_ptr<TextPresetsController> textPresets;
    QRect readingPanelBounds() const;
    void openSessionTimeout();
    void applySleepPreferences(const QJsonObject &next);
    void closeSleepScreen();

    // One row of a choice pop-up.
    struct ChoiceOption
    {
        QString name, label, description;
        bool enabled = true;
    };

    // The setting choices of Settings share one pop-up; see reader_dialogs.cpp.
    void openChoicePopup(QPointer<kobalt::ui::ModalOverlay> &slot, const QString &name,
                         const QString &title, const QString &hint,
                         const QVector<ChoiceOption> &options, int current,
                         std::function<void(int)> chosen, bool focus = true);
    void closePopup(QPointer<kobalt::ui::ModalOverlay> &slot);
    void openTapZones();
    void openLongPressDuration();
    void openPageNavigation();
    void openTappableLinks();
    void openFootnoteDetection();
    void openAnnotationInteraction();
    // Quick annotation mode enters annotation mode for each held selection
    // and leaves it when that selection ends.
    bool quickAnnotations() const;
    bool usesAnnotationToggle() const;
    void settleQuickAnnotations();
    void showMenuGesture();
    void openMenuGesture();
    void openSwipeLimits();
    void openMenuView();
    void openChapterGroups();
    void showNavigationBarButtons();
    void openNavigationBarButtons();
    void applyAutomaticOpening(bool enabled);
    void applyShowKobaltLibrary(bool enabled);
    void updateReturnButton();
    void applySettings();
    void applyPreferences(const QJsonObject &next);
    void finishSettingsWrite(const QJsonObject &next, bool saved);
    pageButtons::Buttons buttonControls() const;
    void saveButtonControls(const QJsonObject &actions);
    void saveMarksSort(const QString &order);
    // Closing Settings can also drop the draft that could not be saved.
    enum class WriteErrorChoice { Confirm, ConfirmOrDiscard };
    void showSettingsWriteError(WriteErrorChoice choice = WriteErrorChoice::Confirm);
    void discardSettings();
    void selectPanel(int index);
    void openPanel(int index);
    void resumeAppearanceApply();
    QWidget *imageInputTarget() const;
    void openImagePreview(QPoint point, const QString &resource = {});
    void showChapters(ContentsList mode = ContentsList::Chapters);
    void syncChapterBoundaries();
    void showChapterActions(int index);
    void toggleGraph();
    void openGraph();
    void openAcknowledgments();
    void showProgressDebug();
    bool progressBlocked() const;
    void resumeProgressChoices();
    void buildProgressChoice(const kobalt::ReadingProgress &shown, int direction, bool located);
    void pageButton(int direction, quint32 sourceTime, bool userInput = true, int physicalKey = 0);
    void turnPage(int direction, quint32 sourceTime = 0, bool userInput = true,
                  ui::InputClock clock = ui::InputClock::Pointer);
    bool pageList(int direction);
    void guardCloseTap();
    bool closeGuardElapsed() const;
    std::unique_ptr<SleepController> sleepController;
    std::unique_ptr<kobalt::KeyboardController> greetingKeyboard;
    // `changed` is the styling setting that just changed, as a
    // SettingsPanel::AdvancedText value, or -1. Its samples already show
    // every option, so only the others are drawn again.
    void showAdvancedText(int changed = -1);
    void showRuledLines();
    StylingSamples stylingSamples;
    static QString refreshExplanation(kobalt::ScreenRefresh mode);
    static QString refreshLabel(kobalt::ScreenRefresh mode);
    void showScreenRefresh();
    void openPageTurnRefreshStrength();
    void openScreenRefresh();
    // Declared after book, so it is destroyed before the session it borrows.
    std::unique_ptr<kobalt::BookmarkSession> bookmarks;
    std::unique_ptr<kobalt::HighlightSession> highlights;
    std::unique_ptr<AnnotationController> annotation;
    QString layoutKey() const;
    void syncBookmarks();
    void openMarksActions();
    void askExportMarks(AnnotationExportFormat format);
    void finishMarksExport(AnnotationExportFormat format, bool saved, const QString &location = {});
    std::unique_ptr<AnnotationExporter> annotationExporter;
    QVector<kobalt::BookmarkRow> bookmarkRows() const;
    void openBookmarks();
    void askRemoveBookmark(const QString &localId);
    void toggleBookmark();
    void showBookmarkError();
    void showHighlightError();
    void showAnnotationError(const QString &message, const QString &title, const QString &name);
    void showStartupNotice();
    // Apply saves Settings before rebuilding the overlay. If the reader is
    // busy, refresh() retries with the same Text size row in Display or Theming.
    void applyTextSize();
    void queueTextSizeRebuild();
    void rebuildForTextSize();
    bool textSizeChanged() const;
    bool overlayRebuildBlocked() const;
    void rebuildOverlay(bool reopenSettings);
    // Delivers the widget events that are still on their way, so that the
    // next frame shows the final layout and no second frame follows.
    void settleWidgets();
    // Hides Settings and the bars as the close asked, when it waited.
    void finishDeferredSettingsHide();
    // A step of a reload's close needs the screen: paint again.
    void showReloadStep();
    // The close goes on after a step: keep its frame again.
    void resumeReloadFreeze();
    // Paints queued updates at once, in one frame.
    void paintPendingNow();
    void abandonReload();
    bool showNotice(const ReaderNotice &notice) override;
    void presentNotice(ui::ModalOverlay *notice, QPushButton *confirm,
                       QPointer<ui::ModalOverlay> &slot, void (*afterDismiss)(Reader &) = nullptr);
    void showFormattingWarning();
    void showMemoryLimitWarning();
    void requestFlash(const char *reason);
    void reportShown();
    void findLink(QVector<kobalt::PageLink> links, int index, QString label,
                  std::function<void(QPoint)> found);
    void locateOnPage(const kobalt::SearchHit &hit, std::function<void(QPoint)> found, int attempt);
    void recordOpening();

    bool closing() const { return hostLifecycle->closing(); }

    bool exitPending() const override { return hostLifecycle->exitPending(); }

    void cancelSwitchExit() override
    {
        if (exitPending() && !hostLifecycle->hostOwnsClose())
            hostLifecycle->cancelExit();
    }

    bool savingExit() const { return hostLifecycle->savingExit(); }

    BookLifecycleController::ExitUi exitUi() const override;
    void dismissProgressChoice() override;
    void showExitSyncWait() override;
    void showProgressChoice() override;
    void showFinishChoice(bool saved) override;
    void dismissFinishChoice();
    void showSaveError(BookLifecycleController::SaveError error) override;
    bool dismissSaveError() override;
    void prepareExit() override;
    void abandonExitActions() override;
    void resumeReading() override;

    std::unique_ptr<SleepSaveRecovery> sleepSave;
    void recoverSleepSave();
    std::unique_ptr<KosyncController> progressSync;
    std::unique_ptr<PreferencesStore> preferenceStore;
    std::unique_ptr<BookLifecycleController> hostLifecycle;
    void saveSoon();
    void describe(QJsonObject &state);
    // True while a tap can turn the page. The main thread then must not write
    // storage or wait for another thread; see support/main_thread.h.
    bool takesInput() const;
    // Declared last, so it is unregistered before the members it reads.
    mainthread::Interaction interaction{ [this] { return takesInput(); } };
};
} // namespace kobalt::reader
