#include "app/reader/settings/dialogs/settings_font_sheet.h"
#include "ui/controls/page_scrubber.h"
#include <algorithm>
#include "platform/api/reader_root.h"
#include "render/page_content.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/text.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/buttons/cell_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/panel.h"
#include "app/reader/light/light_swipe_notice.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "ui/controls/indicators/bluetooth_indicator.h"
#include "ui/controls/indicators/wifi_indicator.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "storage/annotation_database.h"
#include "reading/rendering_mode.h"
#include "assets/bundled_fonts.h"
#include "reader_p.h"
#include "app/about/update_settings_modal.h"
#include "dictionaries/manager.h"
#include "settings/web_search.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "platform/api/display_refresh.h"
#include "support/diagnostics.h"
#include "ui/style/metrics.h"
#include "ui/panel_timing.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/sleep_editor.h"
#include "app/reader/settings/sleep_gallery.h"
#include "render/page_refresh_regions.h"
#include "reading/appearance_settings.h"
#include "settings/page_navigation.h"
#include "render/tap_zones.h"
#include <QApplication>
#include <QGridLayout>
#include <QPainter>
#include <QMap>
#include <QHBoxLayout>
#include <QSlider>
#include <QScreen>
#include <QScopedValueRollback>
#include <QVBoxLayout>
#include <utility>

namespace kobalt::reader {
namespace strings = kobalt::strings;
namespace metrics = kobalt::ui::metrics;
using kobalt::Choice;
using kobalt::ChoiceScreen;
using kobalt::platform::textRefresh;
using kobalt::ui::ControlIcon;
using kobalt::ui::makeButton;

template <class T, class... Args>
static T *takeControl(T *&prepared, QWidget *reader, Args &&...args);

namespace {
kobalt::ui::Button *iconButton(QWidget *parent, QBoxLayout *layout, const char *name,
                               const QString &label, ControlIcon icon)
{
    auto *button = new kobalt::ui::Button({}, parent);
    button->setObjectName(name);
    button->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(button);
    button->setAccessibleName(label);
    button->setToolTip(label);
    kobalt::ui::iconAction(button, icon, label);
    ToolbarComposition::prepareAction(*button);
    return button;
}
} // namespace

Reader::Reader(QWidget *parent, Qt::WindowFlags flags) : ReaderWindow(parent, flags) { }

void Reader::bind(std::unique_ptr<kobalt::ReadingBook> openedBook,
                  kobalt::ReaderOrientation *sensor, kobalt::ReaderHostServices hostServices)
{
    Q_ASSERT(!book);
    // The host finds the current book's radio observers through the reader window.
    bookContext = std::make_unique<QObject>(this);
    services = std::move(hostServices);
    book = std::move(openedBook);
    session = book->session();
    orientation = sensor;
    appearanceEdit = std::make_unique<AppearanceController>(
            *book, orientation, preferences,
            AppearanceController::Callbacks{
                    [this] { return bodySize(rotationTarget); },
                    [this] { return page->topHeight() + page->bottomHeight(); },
                    [this] { return menu->isVisible() && !settingsVisible() && !lifecycleHidden; },
                    [this] { return exitPending(); }, [this] { refresh(); },
                    [this] { syncAppearancePreview(); }, [this] { resumeAppearanceApply(); },
                    [this] { updateAppearanceHeader(); },
                    [this](AppearanceController::Dismissal reason, bool returnToReading) {
                        dismissAppearance(reason, returnToReading);
                    },
                    [this](const QJsonObject &next) { applyPreferences(next); } });
    navigationController = std::make_unique<NavigationController>(
            *session,
            [this] { return closing() || lifecycleHidden || services.lifecycle.suspended(); },
            linkPanel, searchPanel);
    dictionaryWords =
            std::make_unique<DictionaryWordController>(*book, preferences, dictionaryPanel);
    activityController = std::make_unique<ActivityController>(
            *book, services.lifecycle.activityMilliseconds, [this] { refresh(); },
            [this](const ReaderNotice &notice) { showNotice(notice); });
    textPresets = std::make_unique<TextPresetsController>(
            *this, *book, *appearanceEdit, preferences, services.integrations.keyboard,
            TextPresetsController::Callbacks{
                    [this](const QJsonObject &next) { applyPreferences(next); },
                    [this] { refresh(); },
                    [this] {
                        if (menu && menu->isVisible())
                            fitAppearance();
                    },
                    [this] { fitSettings(); }, [this] { return readingPanelBounds(); },
                    [this] { return darkTheme; } });
    sleepSave = std::make_unique<SleepSaveRecovery>(*book, [this] { recoverSleepSave(); });
    progressSync = std::make_unique<KosyncController>(*this, *book, preferences);
    preferenceStore = std::make_unique<PreferencesStore>(
            book->paths(), preferences,
            [this] {
                if (!closing() && !exitPending())
                    showSettingsWriteError();
            },
            [this] { return settingsVisible() && !appearanceEdit->savingSettings(); });
    Q_ASSERT(services.complete());
    ui::retryFailedPrivateInterfaceFonts();
    if (services.integrations.annotationExporter)
        annotationExporter = services.integrations.annotationExporter(this);
    building.start();
    // Qt 5.2 leaves default-constructed timers looking valid.
    openingStarted.invalidate();
    showing.invalidate();
    turnStarted.invalidate();
    setObjectName("readerWindow");
    setProperty("kobalt_touch_window", true);
    // Panels and display adapters find the reader's refresh hints here.
    kobalt::platform::markReaderRoot(this);
    setAttribute(Qt::WA_DeleteOnClose);
    // Member timers belong to the window, so a check of its children finds them.
    for (auto *timer : { &renderNoticeTimer, &resizeTimer, &rotationTimer,
                         &annotationOverlays.noticeTimer, &cachedCountShown })
        timer->setParent(this);
    presentation = services.display.presentation(this);
    Q_ASSERT(presentation);
    presentation->inputResumed = [this] { progressSync->resume(); };
    dictionaryWords->initialize(services.integrations.dictionary(),
                                services.integrations.downloadableDictionaries);
    setWindowModality(Qt::ApplicationModal);
    const auto savedSettings = preferenceStore->load(book->layoutPreferences());
    if (services.display.setReadingTimeout)
        services.display.setReadingTimeout(readingTimeout::minutes(preferences));
    if (session->temporaryTypography())
        appearance::applyBenchmarkLayout(preferences);
    // Saved with the remembered layout below.
    appearance::migrateSlightlyLargerText(preferences, ui::platformTextScale());
    ui::setInterfaceTextSize(appearance::interfaceTextSize(preferences));
    if (kobalt::annotationDatabaseEnabled())
        dictionaryWords->enableWords();
    session->setPublisherPageNumbers(preferences.value("publisher_page_numbers").toBool());
    session->setPaginationTiming(renderingMode::pagination(preferences));
    const auto markLayout = [this] {
        const auto key = layoutKey();
        return publisherPagesEnabled() && !key.isEmpty() ? key + "/printed" : key;
    };
    bookmarks = std::make_unique<kobalt::BookmarkSession>(
            *session, markLayout, book->paths().annotations(), book->identity(),
            book->fingerprint(), session->title(), book->paths().database());
    highlights = std::make_unique<kobalt::HighlightSession>(
            *session, markLayout, book->paths().annotations(), book->identity(),
            book->fingerprint(), session->title(), book->paths().database());
    annotation = std::make_unique<AnnotationController>(
            *session, *highlights,
            AnnotationController::Callbacks{
                    [this] { return !lifecycleHidden && !services.lifecycle.suspended(); },
                    [this] { return hasColorDisplay() || highlights->syncPolicy.syncColors; },
                    [this] { return appearanceEdit->preview(); }, [this] { selectionResolved(); },
                    [this] { return annotationViewportKey(); },
                    [this] {
                        page->setAnnotationHandles(annotation->draft.geometry(),
                                                   annotationPageEndArrow());
                        syncPopoverExclusions();
                    },
                    [this] { reopenAnnotationActions(); }, annotationDragActions() });
    // Keep the delayed menu timer visible to window timer checks.
    annotation->menus.setParent(this);
    buildBookLifecycleController();
    readerEventsEnabled = true;
    // New bookmarks and annotations show the time the reader shows.
    const auto utcNow = [this] { return localDateTime().toUTC(); };
    bookmarks->utcNow = utcNow;
    highlights->utcNow = utcNow;
    highlights->changed = [this] {
        annotation->syncMarkup();
        annotationFrame.clear();
        if (bookmarkList.shown() && bookmarkList->refreshAnnotations()) {
            annotation->showList(*bookmarkList.built(), publisherPagesEnabled());
        }
        if (!annotation->saving()) {
            refresh();
        }
    };
    highlights->saved = [this] { annotation->finishNote(true); };
    // A highlight save on the writer thread failed and the saved list is back.
    highlights->saveFailed = [this] {
        if (annotation->finishNote(false) && !exitPending())
            return;
        kobalt::qt::later(0, bookContext.get(), [this] {
            if (exitPending()) {
                hostLifecycle->annotationFailed(strings::get("annotations.change_not_saved"));
                return;
            }
            showHighlightError();
        });
    };
    bookmarks->pinBeingEdited = [this] {
        return bookmarkList.built() ? bookmarkList.built()->editedPin() : QString();
    };
    bookmarks->changed = [this] {
        if (bookmarkList.shown() && bookmarkList->bookmarksShown()) {
            bookmarkList->showBookmarks(bookmarkRows());
        }
        refresh();
    };
    bookmarks->added = [this] {
        page->bookmarked = true;
        pageScrubber->setCurrentPageBookmarked(true);
        if (bookmarks->resolved()) {
            pageScrubber->setBookmarkedPages(bookmarks->pages());
        }
        page->refreshContent();
        if (bookmarkList.shown() && bookmarkList->bookmarksShown()) {
            bookmarkList->showBookmarks(bookmarkRows());
        }
        saveSoon();
    };
    bookmarks->failed = [this] {
        kobalt::qt::later(0, bookContext.get(), [this] {
            if (exitPending()) {
                hostLifecycle->annotationFailed(bookmarks->error());
                return;
            }
            showBookmarkError();
        });
    };
    // Choose the text weight before the first font is used.
    kobalt::ui::setInterfaceWeight(kobalt::ui::heavierTextSteps);
    settingsEdit.loadTheme(preferences, *session);
    for (const auto *face : { &settingsEdit.theme.mainFace, &settingsEdit.fonts.monoFace,
                              &settingsEdit.fonts.stripFace, &settingsEdit.fonts.dictionaryFace }) {
        if (!face->isEmpty())
            registerPickerFonts(*face);
    }
    applyThemeFonts();
    // Set only our window; native Nickel controls keep their own font.
    setFont(kobalt::ui::interfaceFont());
    kobalt::ui::keepInterfaceUnhinted(this);
    if (!services.display.preparedControls || services.display.preparedControls->staged != this)
        ui::styleRoot(this);
    QElapsedTimer part;
    part.start();
    const auto built = [this, &part](const char *name) {
        openingStages[QString("build_%1_ms").arg(QLatin1String(name))] = part.nsecsElapsed() / 1e6;
        part.restart();
    };
    buildReadingPage();
    buildSleepController();
    built("reading_page");
    startClockTimer();
    // The light belongs to the window. The overlay rebuilds only its panel.
    light = services.hardware.light(this);
    Q_ASSERT(light);
    warmthSupported =
            services.hardware.lightAvailable() && light->initialize() && light->hasWarmth();
    buildNoticeTimers();
    // Set up KOSync and the book's dictionary language before binding Settings.
    buildKosync();
    dictionaryWords->setLanguage(session->state().value("language").toString());
    built("kosync");
    connectLightGestures();
    // Kobo installs its display hook here. Settings needs the result on the first opening.
    kobalt::platform::setReaderRefreshWindow(this);
    buildOverlay(built);
    dictionaryWords->watchWords();
    textRefresh(this);
    // Polish the controls made while binding the book in the same pass
    // that sets their refresh policy. The prepared controls are polished.
    for (auto *widget : findChildren<QWidget *>()) {
        if (!widget->testAttribute(Qt::WA_WState_Polished))
            widget->ensurePolished();
        textRefresh(widget);
    }
    built("refresh");
    connect(header, &QPushButton::clicked, this, [this] {
        if (topControls->isVisible()) {
            flashAfterMenu = true;
            dismissControls();
        } else
            showControls();
    });
    // Keep the displayed page untouched while a turn renders. Refreshing
    // at request time sends the old page to the panel a second time.
    this->session->updated = [this] { refresh(); };
    this->session->renderProgressChanged = [this] {
        if (session->renderProgress().active) {
            book->pauseLocalPace();
        }
        refreshRenderNotice();
    };
    this->session->turnBoundary = [this](int direction) { turnPage(direction, 0, false); };
    this->session->printedLabelsChanged = [this] {
        if (pageScrubber->isVisible())
            pageScrubber->refreshPageLabels();
        if (choices.shown())
            choices->refreshPageLabels();
    };
    // Kobo's Qt 5 does not resize a full-screen window when the screen
    // turns. A reader inside another window follows that window's layout.
    connect(QGuiApplication::primaryScreen(), &QScreen::geometryChanged, this,
            [this](const QRect &geometry) {
                if (isWindow() && isVisible() && !closing())
                    setGeometry(geometry);
            });
    resize(QGuiApplication::primaryScreen()->size());
    sleepController->prepareImages();
    book->onPositionSaved([this](const QString &position, quint64 epoch) {
        if (!lifecycleHidden && !closing() && !exitPending()
            && sleepSave->positionSaved(position, epoch) && closeSaveError)
            closeSaveError->dismissed();
    });
    book->onCheckpointFailed([guard = QPointer<BookLifecycleController>(hostLifecycle.get())] {
        if (guard)
            guard->checkpointFailed();
    });
    connectPageInput();
    openingStages["build_ms"] = building.nsecsElapsed() / 1e6;
    // A host can quit with the reader still visible. End input without
    // starting another close or save after the profile has shut down.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { applicationQuitting = true; });
    qApp->installEventFilter(this);
    if (!session->temporaryTypography())
        preferenceStore->rememberLayoutBeforeInput(savedSettings, session->state());
    startDeviceObservers();
}

void Reader::buildBookLifecycleController()
{
    BookLifecycleController::Callbacks callbacks;
    callbacks.closeImage = [this] {
        if (imageViewer.shown())
            imageViewer->closeImage();
    };
    callbacks.cancelPreviews = [this] {
        if (pageScrubber)
            pageScrubber->cancel();
        sleepController->clearImage();
    };
    callbacks.stopTimers = [this] {
        clockTimer->stop();
        if (statusTimer)
            statusTimer->stop();
    };
    callbacks.markLifecycleHidden = [this] {
        wifiHeldBeforeSleep = false;
        lifecycleHidden = true;
    };
    callbacks.hideReaderWindow = [this] { presentation->hideReader(this); };
    callbacks.statsUseWholeVolume = [this] { return statsUseWholeVolume(); };
    callbacks.describe = [this](QJsonObject &state) { describe(state); };
    callbacks.showCheckpointError = [this] {
        page->notice = strings::get("reader.could_not_save_reading_position");
        page->refreshContent();
    };

    BookLifecycleController::Writes writes{ *bookmarks,       *highlights, *preferenceStore,
                                            *dictionaryWords, *annotation, annotationExporter };
    BookLifecycleController::Host host{ services.lifecycle,
                                        services.diagnostics.continuousStateReports,
                                        services.integrations.nickelSyncing,
                                        services.integrations.deferKosync };
    BookLifecycleController::ExitView &view = *this;
    hostLifecycle = std::make_unique<BookLifecycleController>(
            *this, view, *book, *progressSync, preferences, writes, host, std::move(callbacks));
}

void Reader::buildSleepController()
{
    SleepController::Sources sources;
    sources.coverPath = services.lifecycle.coverImagePath;
    sources.preferEmbedded = services.lifecycle.preferEmbeddedSleepCover;
    sources.overlays = services.lifecycle.sleepOverlayDirectories;
    sources.wallpapers = services.lifecycle.sleepWallpaperDirectories;
    sources.allowPrivate = services.hardware.brand != ReaderBrand::PocketBook;
    SleepController::Callbacks callbacks;
    callbacks.clockText = [this] { return clockText(); };
    callbacks.registerFont = [this](const QString &face) { registerPickerFonts(face); };
    callbacks.orientation = [this] { return readingOrientation(); };
    callbacks.readyForCapture = [this] {
        const auto *modal = QApplication::activeModalWidget();
        const bool foreground = !modal || modal == this || isAncestorOf(modal);
        return isVisible() && foreground && readyForPresentation() && !appearanceEdit->panelOpen();
    };
    callbacks.wallpaperReady = [this](bool ready) { setProperty("sleepWallpaperReady", ready); };
#ifdef KOBALT_SCENARIO_PLAYER
    callbacks.overrideMode = [this] { return services.diagnostics.sleepMode(); };
    callbacks.coverPending = [this](bool pending) {
        setProperty("eval_sleep_cover_pending", pending);
    };
    callbacks.coverReady = [this](bool ready) { setProperty("eval_sleep_cover_ready", ready); };
#endif
    sleepController = std::make_unique<SleepController>(*book, *page, *presentation, preferences,
                                                        sleepGallery, sleepEditor,
                                                        std::move(sources), std::move(callbacks));
}

kobalt::reader::Connections &Reader::radioConnections()
{
    if (!connections) {
        auto controls = services.hardware.radioControls();
        if (controls.setWifi && services.hardware.turnOffWifi) {
            // A successful manual switch takes precedence for this book.
            controls.setWifi = [this, set = controls.setWifi](bool on) {
                if (!set(on))
                    return false;
                manualWifi = on;
                return true;
            };
        }
        connections = new kobalt::reader::Connections(this, std::move(controls));
    }
    return *connections;
}

void Reader::startDeviceObservers()
{
    startClock();
    if (services.hardware.observeBluetooth)
        services.hardware.observeBluetooth(bookContext.get(), [this](BluetoothStatus state) {
            radioConnections().bluetoothChanged(state);
            lastBluetooth = state;
            bluetoothReported = true;
            if (menuBluetooth->setStatus(state.enabled, state.connected) && topControls->isVisible()
                && !lifecycleHidden)
                syncNavigation();
        });
    // Nickel identifies the browser by its reader window. A parked window
    // can outlive this book, so expire the decision with the book.
    if (services.hardware.holdWifiOff)
        services.hardware.holdWifiOff(this, [this, guard = BookGuard(this)] {
            if (!guard)
                return false;
            const bool returning = lifecycleHidden && wifiHeldBeforeSleep && !applicationQuitting
                    && !closing() && !exitPending();
            return (returning || takesInput()) && wifiPowerSaverApplies();
        });
    if (services.hardware.observeWifi)
        services.hardware.observeWifi(bookContext.get(), [this](WifiStatus state) {
            radioConnections().wifiChanged(state);
            wifiConnected = state.connected;
            lastWifi = state;
            wifiReported = true;
            if (menuWifi->setStatus(state.enabled, state.connected, state.strength)
                && topControls->isVisible() && !lifecycleHidden)
                syncNavigation();
        });
    hostLifecycle->updateBattery(services.hardware.battery());
    if (services.hardware.observeBattery) {
        services.hardware.observeBattery(bookContext.get(), [this] {
            const auto battery = services.hardware.battery();
            hostLifecycle->updateBattery(battery);
            if (lifecycleHidden)
                sleepController->updateBattery(battery, *this);
            updateBatteryIndicators(battery);
        });
    }
    // Android can suspend the app without hiding the embedded reader widget.
    connect(qApp, &QGuiApplication::applicationStateChanged, this,
            [this](Qt::ApplicationState state) {
                observeReading();
                if (services.lifecycle.suspended())
                    book->checkpointReadingHistory();
                else if (services.integrations.deferKosync)
                    progressSync->returnFromPause();
                else if (state == Qt::ApplicationActive && services.hardware.menuRadios
                         && !lifecycleHidden && topControls->isVisible())
                    updateMenuStatus(true);
                // An exit that became ready in the background waits for the app.
                hostLifecycle->finishExit();
                resumeResize();
            });
}

void Reader::buildOverlay(const std::function<void(const char *)> &built)
{
    const auto step = [&built](const char *name) {
        if (built)
            built(name);
    };
    prepareControls(services.display.preparedControls, services.display, services.hardware,
                    services.integrations, orientation->automaticAvailable());
    auto &controls = *services.display.preparedControls;
    reusable =
            controls.staged == this ? static_cast<PreparedWidgets &>(controls) : PreparedWidgets{};
    buildToolbar();
    step("toolbar");
    buildScrubber();
    step("bottom_controls");
    appearanceLayout = buildMenu();
    step("menu");
    buildPinnedBookmarks();
    syncLocationUnits();
    step("overlays");
    buildNotices();
    step("notices");
    // The Sync button follows the account that buildKosync() read.
    updateKosyncToolbar();
    if (controls.holder && controls.holder->navigation) {
        stagedNavigation = std::move(controls.holder->navigation);
        stagedNavigation->moveTo(this);
    }
    configureNavigation();
    step("navigation");
    // Attach bottom to top. Panels with the same anchor keep this order.
    attachPanel("reader-panel-dictionary", &Reader::buildDictionaryPanel, topControls);
    attachPanel("reader-panel-link", &Reader::buildLinkPanel, topControls);
    attachPanel("reader-panel-search", &Reader::buildSearchPanel, topControls);
    attachPanel("reader-panel-image", &Reader::buildImageViewer, topControls);
    attachPanel("reader-panel-stats", &Reader::buildChapterGraph, navigation->bottomBar());
    attachPanel("reader-panel-choices", &Reader::buildChoices, pinnedBookmarks);
    auto *feedback = dictionaryWords->wordFeedback();
    attachPanel("reader-panel-bookmarks", &Reader::buildBookmarkList,
                feedback ? feedback : busyNotice);
    attachPanel("reader-panel-annotation", &Reader::buildAnnotationPopover, nullptr);
    placePieces();
    step("panels");
    ensureAppearance();
    step("appearance");
    ensureSettings();
    // Later text size changes rebuild the overlay on a reader that already owns a page.
    services.display.preparedControls->staged.clear();
    step("settings");
    menu->hide();
    topControls->hide();
}

void Reader::tearDownOverlay(PreparedControls *keep)
{
    // Snapshot the widgets before any controller releases its references.
    auto overlay = overlays.teardown();
    lightGestures->detach();
    if (keep) {
        menuSession->setCountingPages(false, false);
        menuSession->clear();
        pageScrubber->setLinksAction({});
        pageScrubber->setReturnAction({}, {});
        pageScrubber->setImageAction({});
        pageScrubber->setActionsAttached(false);
        pageScrubber->setBookmarkedPages({});
        pageScrubber->setCurrentPageBookmarked(false);
        pageScrubber->setBook(0, 1, {}, {});
        pageScrubber->setChapterPosition(-1, {}, {}, 0);
        navigationController->releaseSearch(*searchPanel.built());
        removeEventFilter(bookmarkList.built());
        static_cast<PreparedWidgets &>(*keep) = reusable;
        keep->appearance = std::move(appearancePanel);
    }
    // Stop the work whose results land in overlay widgets.
    navigationController->detachPanels();
    annotationOverlays.detach(annotation->menus);
    stylingSamples.cancel();
    navigationController->detachControls();
    seekOpen = false;
    ++imageRequest;
    restoringBrowserLookup = false;
    dictionaryWords->detach();
    ++chapterActionRequest;
    progressSync->dismissEditors();
    if (connections)
        connections->dismiss();
    // Callbacks that overlay widgets run as they hide or go.
    if (appearancePreview)
        appearancePreview->followPanel(nullptr, {});
    if (general)
        settingsEdit.detach(*general);
    lightPopup->detach();
    if (keep) {
        navigation->clearBook();
        stagedNavigation = std::move(navigation);
    } else {
        // Navigation restores the toolbar buttons before the overlay deletes them.
        navigation.reset();
    }
    greetingKeyboard.reset();
    textPresets->detachPanels();

    overlay.hideAndDisconnect(this);
    if (keep && keep->pins)
        keep->pins->clearBook();

    // Settings and its controls.
    general = nullptr;
    textSizePanel = TextSizePanel::None;
    progressSync->detachSettings();
    // Text and Layout, which ensureAppearance() builds again when they open.
    appearancePanel.reset();
    appearanceLayout = {};
    appearancePreview = nullptr;
    headerFooterView = nullptr;
    fieldChooser = nullptr;
    fieldChooserEdit = {};
    menu = nullptr;
    panels = nullptr;
    previewLabel = nullptr;
    choosingTypography = false;
    // The menu and its bars.
    topControls = nullptr;
    toolbarComposition = {};
    menuClock = nullptr;
    menuSession = nullptr;
    menuBattery = nullptr;
    menuBluetooth = nullptr;
    menuWifi = nullptr;
    pageScrubber = nullptr;
    linkReturnAvailable = false;
    lightPopup = nullptr;
    activityController->detach();
    chapterGraph.reset();
    choices.reset();
    pinnedBookmarks = nullptr;
    pinnedButtons.clear();
    acknowledgments = nullptr;
    linkDiscovery = nullptr;
    linkDiscoveryHint = linkDiscoveryExit = nullptr;
    // The views over the page and the notices.
    bookmarkList.reset();
    navigationController->resetPanels();
    imageViewer.reset();
    busyNotice = nullptr;
    brightnessNotice = nullptr;

    if (!keep) {
        overlay.destroy();
        return;
    }
    // Content views that showed a book can hold results, images or selection
    // callbacks. Replace just those views when we next prepare the controls.
    auto discardShown = [this](auto *&panel) {
        if (shownPanels.contains(panel)) {
            delete panel;
            panel = nullptr;
        }
    };
    discardShown(keep->dictionary);
    discardShown(keep->link);
    discardShown(keep->image);
    discardShown(keep->stats);
    discardShown(keep->choices);
    discardShown(keep->marks);
    if (!keep->marks) {
        keep->words = keep->allWords = nullptr;
        keep->wordPage = nullptr;
    }
    discardShown(keep->selection);
    shownPanels.clear();
    reusable = {};
}

void Reader::buildReadingPage()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    page = new kobalt::ReadingPage(this, services.display.cancelAnimation);
    if (services.display.preparedControls && services.display.preparedControls->staged == this)
        page->lower();
    page->setLongPressDuration(pageNavigation::longPressDuration(preferences));
    page->rightClickAnnotations = services.hardware.rightClickAnnotations;
    auto &links = navigationController->links;
    links.dismissLookup = [this] { dismissLookup(); };
    links.hideReveal = [this] {
        // Reveal opens a link over the page alone. Restoring the toolbars
        // would cover the link's sheet.
        hideRevealedLinks(false);
        syncNavigation();
    };
    links.blockRotation = [this] {
        if (orientation)
            orientation->setBlocked(true);
    };
    links.hidden = [this] { return lifecycleHidden || services.lifecycle.suspended(); };
    links.replayTap = [this](QPoint point, quint32 time) { tapPage(point, time, false); };
    links.present = [this](const LinkDetails &details, QRect bounds, ui::PanelTiming &timing) {
        presentLink(details, bounds, timing);
    };
    links.updateReturn = [this] { updateLinkReturn(); };
    links.settled = [this] {
        updateOrientationBlock();
        updateLinkReturn();
    };
    layout->addWidget(page, 1);
    page->setFont(kobalt::ui::headerFooterFont());
    ui::setTreeLook(page, ui::Look().typeface(ui::Face::HeaderFooter));
    page->held = [this](QPoint point) {
        if (beginAnnotationDrag(point, -1))
            finishAnnotationDrag(false);
    };
    page->imageHeld = [this](QPoint point) {
        if (session->busy() || lifecycleHidden || closing() || exitPending() || annotation->saving()
            || services.lifecycle.suspended() || book->deviceTransition()
            || appearanceEdit->panelOpen() || settingsVisible() || searchPanel.shown()
            || linksActive() || !pageImageAtPoint(page->image, point))
            return false;
        // Small image-only note references keep their link/selection behavior.
        for (const auto &link : session->pageLinks())
            if (link.kind == LinkKind::Footnote)
                for (const auto &rect : link.rectangles)
                    if (rect.contains(point))
                        return false;
        dismissControls();
        dismissLookup();
        clearAnnotationDraft();
        openImagePreview(point);
        return true;
    };
    header = new ChapterHeader(page);
    selectChrome();
}

QWidget *Reader::buildDictionaryPanel()
{
    dictionaryPanel.adopt(takeControl(services.display.preparedControls->dictionary, this,
                                      services.integrations.keyboard));
    dictionaryPanel->setSafeTop(layout()->contentsMargins().top());
    dictionaryPanel->cardSizeChanged = [this](bool expanded) { rememberReadingCardSize(expanded); };
    dictionaryPanel->setDefinitionFont(settingsEdit.fonts.dictionaryFace,
                                       settingsEdit.fonts.dictionarySize);
    dictionaryPanel->setDefinitionAlignment(settingsEdit.fonts.alignment());
    dictionaryPanel->setWebSearchProvider(preferences.value(websearch::preference).toString());
    dictionaryPanel->setLanguage(session->state().value("language").toString());
    dictionaryPanel->dismissed = [this] { dismissDictionary(); };
    dictionaryWords->attachDictionary(
            [this] { return !lifecycleHidden && !services.lifecycle.suspended() && !closing(); },
            [this](bool record) { showDictionaryVisit(record); },
            [this] { showSettingsWriteError(); });
    dictionaryPanel->searchRequested = [this](const QString &query) { openSearch(query); };
    dictionaryPanel->webSearchAvailable = [this] {
        return services.integrations.browserAvailable();
    };
    dictionaryPanel->webSearchRequested = [this](const QUrl &url) {
        if (closing() || lifecycleHidden || services.lifecycle.suspended())
            return;
        if (!services.integrations.browserAvailable()
            || !services.integrations.openBrowser(url, this, BrowserMode::Modal))
            showAnnotationError(strings::get("link_panel.browser_unavailable"),
                                strings::get("dictionary_panel.search_web"),
                                "dictionaryBrowserError");
    };
    return dictionaryPanel.built();
}

QWidget *Reader::buildLinkPanel()
{
    linkPanel.adopt(takeControl(services.display.preparedControls->link, this));
    linkPanel->cardSizeChanged = [this](bool expanded) { rememberReadingCardSize(expanded); };
    linkPanel->dismissed = [this] {
        dismissLookup();
        updateLinkReturn();
    };
    linkPanel->navigate = [this](const QString &target) { goToPassage(target); };
    return linkPanel.built();
}

QWidget *Reader::buildSearchPanel()
{
    searchPanel.adopt(takeControl(services.display.preparedControls->search, this,
                                  services.integrations.keyboard));
    searchPanel->pageLabel = pageLabel();
    navigationController->attachSearch(
            *searchPanel.built(),
            [this](bool jumped) {
                if (jumped)
                    finishJump(true, searchPanel->activatedButton());
                else
                    closeSearch();
            },
            [this] { return lifecycleHidden; });
    syncLocationUnits();
    return searchPanel.built();
}

QWidget *Reader::buildImageViewer()
{
    imageViewer.adopt(takeControl(services.display.preparedControls->image, this));
    imageViewer->rememberView = [this](QString id, QJsonObject view) {
        if (book->rememberImageView(id, view)) {
            book->queueCheckpoint();
        }
    };
    imageViewer->dismissed = [this](bool cleanPage) {
        ++imageRequest;
        if (choices.shown())
            choices->setFocus();
        else
            page->setFocus();
        observeReading();
        platform::requestRefresh(page,
                                 cleanPage ? platform::RefreshIntent::CleanPage
                                           : platform::RefreshIntent::ReadingPage);
        updateOrientationBlock();
        progressTick();
    };
    return imageViewer.built();
}

void Reader::openImagePreview(QPoint point, const QString &resource)
{
    if (session->busy())
        return;
    const auto safe = safeArea();
    imageViewer->setGeometry(rect().adjusted(0, safe.top, 0, -safe.bottom));
    imageViewer->open();
    observeReading();
    updateOrientationBlock();
    const auto request = ++imageRequest;
    BookGuard guard(this);
    session->imageAt(
            point,
            [guard, request](QImage image) {
                if (guard && guard->imageRequest == request && guard->imageViewer.shown()
                    && !guard->lifecycleHidden && !guard->closing()) {
                    const auto id = imageContentId(image);
                    guard->imageViewer->setImage(std::move(image), guard->book->imageView(id));
                }
            },
            resource);
}

void Reader::startClockTimer()
{
    book->onEstimatesChanged([this] {
        // A pending page already picks up the new pace in its normal paint.
        if (closing() || lifecycleHidden || session->busy() || turnPainted || !isVisible()
            || services.lifecycle.suspended()) {
            return;
        }
        if (chapterGraph.shown()) {
            updateReadingStats();
        }
        if (!chromeTicks() || topControls->isVisible() || settingsVisible()
            || dictionaryPanel.shown() || searchPanel.shown() || linksActive()) {
            return;
        }
        const auto before = page->slotContents;
        showChapterText();
        if (page->slotContents != before) {
            page->refreshContent();
        }
    });
    // The clock and menu status change once a minute. Wake just after each
    // change instead of every second.
    clockTimer = new QTimer(this);
    clockTimer->setObjectName("clockTimer");
    clockTimer->setSingleShot(true);
    // Qt rounds a long coarse timer to whole seconds and can fire it up to half
    // a second early, before the minute changes; that costs a second wakeup.
    clockTimer->setTimerType(Qt::PreciseTimer);
    connect(clockTimer, &QTimer::timeout, this, [this] {
        if (!isVisible() || services.lifecycle.suspended())
            return;
        // A timer that fires before the minute changes only re-arms, so the
        // minute work runs once a minute.
        const auto now = localDateTime();
        const bool due = clockMinute(now) != timerMinute;
        // The tick itself always re-arms from this minute.
        clockTimer->stop();
        startClock(now);
        if (!due)
            return;
        // The host's minute work runs whether or not a clock is shown. The
        // reading pace query runs only while something shows its result.
        if (paceNeeded())
            book->minuteTick();
        if (minuteTicked)
            minuteTicked();
        if (topControls->isVisible()) {
            updateMenuStatus(true);
            return;
        }
        if (!chromeTicks() || settingsVisible() || dictionaryPanel.shown() || searchPanel.shown()
            || linksActive())
            return;
        const auto before = page->slotContents;
        showChapterText();
        if (page->slotContents == before)
            return;
        // A clock tick changes the strips, not the book page. Keep its damage
        // out of the page-turn image and colour refresh policy.
        page->refreshContent();
    });
}

static void prepareToolbar(PreparedControls &controls)
{
    auto &toolbarComposition = controls.toolbar;
    auto *topControls = new kobalt::ui::Panel(controls.root(), Qt::BottomEdge);
    topControls->setObjectName("readingMenuControlsTop");
    auto *toolbar = new QVBoxLayout(topControls);
    toolbarComposition.panel = topControls;
    toolbarComposition.rows = toolbar;
    toolbar->setContentsMargins(metrics::panel::toolbarMargins);
    toolbar->setSpacing(metrics::panel::statusGap);
    auto *status = new QGridLayout;
    status->setContentsMargins(metrics::panel::statusMargins);
    toolbar->addLayout(status);
    auto *clockLabel = new ui::InterfaceLabel(topControls);
    clockLabel->setOpticalCentering(true);
    auto *menuClock = clockLabel;
    menuClock->setObjectName("menuClock");
    menuClock->setFixedHeight(metrics::panel::statusHeight);
    menuClock->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    kobalt::ui::setTreeLook(menuClock, kobalt::ui::looks::font(metrics::panel::statusText));
    status->addWidget(menuClock, 0, 0);
    auto *menuSession = new MenuSessionLabel(topControls);
    menuSession->setObjectName("menuSession");
    menuSession->setFixedHeight(metrics::panel::statusHeight);
    menuSession->setAlignment(Qt::AlignCenter);
    kobalt::ui::setTreeLook(menuSession, kobalt::ui::looks::brand(metrics::panel::sessionText));
    status->addWidget(menuSession, 0, 1);
    status->setColumnStretch(0, 1);
    status->setColumnStretch(2, 1);
    auto *menuBattery = new kobalt::ui::BatteryIndicator(topControls);
    menuBattery->setObjectName("menuBattery");
    kobalt::ui::setTreeLook(menuBattery, kobalt::ui::looks::font(metrics::panel::batteryText));
    status->addWidget(menuBattery, 0, 2, Qt::AlignRight);
    auto *menuBluetooth = new kobalt::ui::BluetoothIndicator(topControls);
    menuBluetooth->setObjectName("menuBluetooth");
    toolbarComposition.bluetooth = menuBluetooth;
    auto *menuWifi = new kobalt::ui::WifiIndicator(topControls);
    menuWifi->setObjectName("menuWifi");
    toolbarComposition.wifi = menuWifi;
    auto *top = new QHBoxLayout;
    toolbar->addLayout(top);
    top->setSpacing(metrics::panel::toolbarGap);
    auto *back = new ReturnButton(controls.returnLabel, topControls);
    toolbarComposition.exitAction = back;
    top->addWidget(back);
    back->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    top->addStretch(1);
    toolbarComposition.search = iconButton(topControls, top, "readingMenuSearchOpen",
                                           strings::get("reader.search_book"), ControlIcon::Search);
    toolbarComposition.sync = iconButton(topControls, top, "readingMenuKosyncManual",
                                         strings::get("kosync.sync_now"), ControlIcon::Sync);
    toolbarComposition.bookmarks =
            iconButton(topControls, top, "readingMenuBookmarks", strings::get("reader.bookmarks"),
                       ControlIcon::Bookmark);
    toolbarComposition.annotate =
            iconButton(topControls, top, "readingMenuAnnotate", strings::get("annotations.title"),
                       ControlIcon::Annotate);
    toolbarComposition.formattingWarning =
            iconButton(topControls, top, "formattingWarning",
                       strings::get("reader.formatting_warning"), ControlIcon::FileWarning);
    toolbarComposition.memoryLimitWarning =
            iconButton(topControls, top, "memoryLimitWarning",
                       strings::get("reader.memory_limit_warning"), ControlIcon::Warning);
    toolbarComposition.settings =
            iconButton(topControls, top, "readingMenuSettings",
                       strings::get("reader.reader_settings"), ControlIcon::Settings);
    toolbarComposition.annotate->setCheckable(true);
    toolbarComposition.settings->setCheckable(true);
    toolbarComposition.sync->hide();
    toolbarComposition.clock = menuClock;
    toolbarComposition.session = menuSession;
    toolbarComposition.battery = menuBattery;
}

// A hidden widget belongs to the host until a book needs it. Once bound, its
// callbacks and any book content die with the reader.
template <class T, class... Args>
static T *takeControl(T *&prepared, QWidget *reader, Args &&...args)
{
    if (!prepared)
        return new T(reader, std::forward<Args>(args)...);
    auto *widget = std::exchange(prepared, nullptr);
    if (widget->parentWidget() != reader)
        widget->setParent(reader);
    widget->hide();
    return widget;
}

static std::unique_ptr<AppearancePanel> makeAppearance(AppearanceSheet *menu,
                                                       const AppearanceLayout &layout,
                                                       const AppearancePanelInputs &inputs)
{
    auto panel = std::make_unique<AppearancePanel>(layout, inputs);
    panel->installPresets(*menu);
    return panel;
}

static void prepareBookmarkWords(PreparedControls &c, BookmarkList *marks)
{
    if (!c.includeWords)
        return;
    c.words = new WordList(marks, WordList::Scope::Book);
    marks->setWordsView(c.words);
    c.allWords = new WordList(marks, WordList::Scope::Library);
    marks->addCoveringPanel(c.allWords);
    c.wordPage = new WordPage(marks);
    marks->addCoveringPanel(c.wordPage);
}

static void prepareNotices(PreparedWidgets &controls, QWidget *parent)
{
    if (!controls.busyNotice) {
        auto *notice = new ui::ModalOverlay(parent);
        notice->setDimmed(true);
        notice->setDelayedProgress(false, 0, 0, strings::get("reader.applying_appearance_changes"));
        notice->card()->fitToWidth(metrics::notice::cardWidth);
        notice->centerCard();
        controls.busyNotice = notice;
    }
    if (!controls.brightnessNotice) {
        controls.brightnessNotice = new ui::LightSwipeNotice(parent);
        controls.brightnessNotice->setObjectName("brightnessNotice");
        controls.brightnessNotice->hide();
    }
}

// Creates the next missing part. Returns true once all parts exist.
static bool prepareNextPanel(PreparedControls &c, const KeyboardFactory &keyboard,
                             const ReaderPanelEvents &panelEvents, bool downloadableDictionaries)
{
    auto *parent = c.root();
    parent->setFont(ui::interfaceFont());
    if (!c.toolbar.panel) {
        DiagnosticOperation timing("prepare-toolbar");
        prepareToolbar(c);
        return false;
    }
    if (!c.scrubber) {
        c.scrubber = new ui::PageScrubber(parent);
        return false;
    }
    if (!c.pins) {
        c.pins = new BookmarkTray(parent);
        return false;
    }
    if (!c.menu) {
        DiagnosticOperation timing("prepare-appearance");
        c.menu = new AppearanceSheet(parent);
        c.appearance = makeAppearance(c.menu, c.menu->controls(), c.appearanceInputs);
        return false;
    }
    if (!c.headerFooter) {
        DiagnosticOperation timing("prepare-header-footer");
        c.headerFooter = new HeaderFooterView(parent);
        c.appearance->installHeaderFooter(c.headerFooter->body(), c.headerFooter->rows(),
                                          c.appearanceInputs.phone);
        return false;
    }
    if (!c.dictionary) {
        c.dictionary = new DictionaryPanel(parent, keyboard);
        return false;
    }
    if (!c.link) {
        c.link = new LinkPanel(parent);
        return false;
    }
    if (!c.search) {
        c.search = new SearchPanel(parent, keyboard);
        return false;
    }
    if (!c.image) {
        c.image = new ImageViewer(parent);
        return false;
    }
    if (!c.stats) {
        c.stats = new ChapterGraph(parent, c.appearanceInputs.phone);
        return false;
    }
    if (!c.choices) {
        c.choices = new ChoiceScreen(parent, panelEvents);
        return false;
    }
    if (!c.marks) {
        c.marks = new BookmarkList(parent, keyboard);
        prepareBookmarkWords(c, c.marks);
        return false;
    }
    if (!c.selection) {
        c.selection = new ui::ModalOverlay(parent);
        return false;
    }
    if (!c.settings) {
        DiagnosticOperation timing("prepare-settings");
        SettingsPanelInputs inputs;
        inputs.downloadableDictionaries = downloadableDictionaries;
        inputs.animationSupport = c.animations;
        inputs.screenRefreshSupported = c.refreshSupported;
        inputs.readingTimeoutSupported = c.readingTimeoutSupported;
        inputs.systemGrayscale = c.systemGrayscale;
        c.settings = new SettingsPanel(parent, inputs);
        // The animation hook can change before the next turn. Its option
        // must exist whenever there is a settings panel to update.
        c.settings->ensurePage(SettingsPage::Display);
        return false;
    }
    {
        DiagnosticOperation timing("prepare-zen");
        c.settings->ensurePage(SettingsPage::Zen);
    }
    if (c.staged && !c.staged->stagedNavigation)
        c.staged->stagedNavigation = std::make_unique<Navigation>(c.staged, c.toolbar);
    if (c.holder && !c.holder->navigation)
        c.holder->navigation = std::make_unique<Navigation>(parent, c.toolbar);
    return true;
}

QWidget *PreparedControls::root() const
{
    return staged ? static_cast<QWidget *>(staged.data()) : holder.get();
}

static QString backButtonLabel(const ReaderDisplay &display, const ReaderIntegrations &integrations)
{
    if (integrations.showKobaltLibrary)
        return strings::get(integrations.showKobaltLibrary() ? "library.exit_to_library"
                                                             : "common.back");
    return display.backButtonLabel.isEmpty() ? strings::get("reader.exit")
                                             : display.backButtonLabel;
}

void Reader::updateReturnButton()
{
    auto &controls = *services.display.preparedControls;
    controls.returnLabel = backButtonLabel(services.display, services.integrations);
    toolbarComposition.exitAction->setCaption(controls.returnLabel);
}

bool prepareControls(std::shared_ptr<PreparedControls> &controls, const ReaderDisplay &display,
                     const ReaderHardware &hardware, const ReaderIntegrations &integrations,
                     bool automaticRotation, const QJsonObject *themePreferences,
                     QWidget *preparedPage, bool onePart)
{
    const auto returnLabel = backButtonLabel(display, integrations);
    const AppearancePanelInputs appearance{ display.phoneLayout, hardware.pageButtons(),
                                            hardware.reverseLandscapeButtons(), automaticRotation,
                                            display.systemRotation };
    const auto animations = display.animationSupport();
    const bool refresh = bool(display.screenRefreshSupported);
    if (controls && !controls->root())
        controls.reset();
    if (controls) {
        const auto &old = controls->appearanceInputs;
        if (controls->density != ui::density() || controls->scale != ui::textScale()
            || controls->iconScale != ui::detail::iconScale || controls->font != ui::interfaceFont()
            || controls->includeWords != annotationDatabaseEnabled()
            || controls->systemGrayscale != bool(display.setSystemGrayscale)
            || controls->readingTimeoutSupported != bool(display.setReadingTimeout)
            || controls->refreshSupported != refresh || old.phone != appearance.phone
            || old.sideButtons != appearance.sideButtons
            || old.systemRotation != appearance.systemRotation
            || old.reverseLandscapeButtons != appearance.reverseLandscapeButtons
            || old.automaticRotationAvailable != automaticRotation) {
            // A book can select different metrics after the page was prepared.
            // Only the prebuilt panels are disposable. The window now owns the book.
            if (controls->staged) {
                controls->staged->stagedNavigation.reset();
                if (preparedPage)
                    delete controls->staged.data();
                else
                    for (const auto &panel : controls->stagedPanels)
                        delete panel.data();
            }
            *controls = PreparedControls{};
        }
    }
    if (!controls)
        controls = std::make_shared<PreparedControls>();
    if (!controls->root()) {
        if (preparedPage) {
            controls->staged = new Reader(preparedPage, Qt::Widget);
            controls->staged->hide();
            ui::keepInterfaceUnhinted(controls->staged);
        } else {
            controls->holder = std::make_unique<PreparedControls::Holder>();
            controls->holder->setAttribute(Qt::WA_DontShowOnScreen);
        }
        controls->appearanceInputs = appearance;
        controls->animations = animations;
        controls->refreshSupported = refresh;
        controls->readingTimeoutSupported = bool(display.setReadingTimeout);
        controls->systemGrayscale = bool(display.setSystemGrayscale);
        controls->root()->setObjectName("preparedReaderControls");
        platform::markReaderRoot(controls->root());
        ui::styleRoot(controls->root());
    }
    auto &c = *controls;
    // At startup we do not know whether Back will return to Home or the Library.
    if (c.returnLabel != returnLabel) {
        c.returnLabel = returnLabel;
        if (c.toolbar.exitAction)
            c.toolbar.exitAction->setCaption(returnLabel);
    }
    // The display hook becomes available on the first opening, which can come
    // before the settings exist.
    if (c.animations != animations) {
        c.animations = animations;
        if (c.settings)
            c.settings->displayPage.setAnimationSupport(animations);
    }
    if (c.toolbar.panel && c.menu && c.headerFooter && c.scrubber && c.pins && c.dictionary
        && c.link && c.search && c.image && c.stats && c.choices && c.marks && c.selection
        && c.settings && c.settings->pageIsBuilt(SettingsPage::Zen)) {
        if (preparedPage && c.staged && themePreferences) {
            DiagnosticOperation timing("reader-controls-prepare");
            c.theme(display, hardware.brand, *themePreferences);
        }
        return true;
    }
    DiagnosticOperation timing("reader-controls-prepare");
    // Recent Books can replace a discarded panel after the new reading page
    // exists. Only widgets created during preparation can outlive the book.
    const auto existing = c.staged ? c.staged->children() : QObjectList{};
    bool complete = false;
    do {
        complete = prepareNextPanel(c, integrations.keyboard, display.panelEvents,
                                    integrations.downloadableDictionaries);
    } while (!complete && !onePart);
    if (c.staged && complete) {
        prepareNotices(c, c.staged);
        // The panel needs only the capabilities at construction. Each book
        // supplies a fresh controller for reading levels and handling gestures.
        if (!c.lightPanel && hardware.light) {
            auto controller = hardware.light(c.staged);
            c.lightPanel = new LightPanel(*controller, c.staged);
            c.lightPanel->detach();
        }
    }
    // Polish every new widget, including the light panel and swipe notice,
    // before the Kobo caller restores Nickel's Large Print scale.
    {
        DiagnosticOperation timing("prepare-polish");
        for (auto *child : c.root()->findChildren<QWidget *>())
            child->ensurePolished();
    }
    if (c.staged) {
        if (themePreferences)
            ui::prepareReaderText();
        c.stagedPanels.removeAll(nullptr);
        for (auto *panel : c.root()->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
            if (!existing.contains(panel))
                c.stagedPanels.append(panel);
    }
    if (themePreferences) {
        DiagnosticOperation timing("prepare-theme");
        c.theme(display, hardware.brand, *themePreferences);
    }
    return complete;
}

void Reader::buildToolbar()
{
    auto &prepared = *services.display.preparedControls;
    toolbarComposition = std::exchange(prepared.toolbar, ToolbarComposition{});
    // The Library can reuse the toolbar without parking the old reader.
    toolbarComposition.exitAction->setExitPending(false);
    topControls = toolbarComposition.panel;
    if (topControls->parentWidget() != this)
        topControls->setParent(this);
    page->setRefreshControls(topControls);
    menuClock = toolbarComposition.clock;
    menuSession = static_cast<MenuSessionLabel *>(toolbarComposition.session);
    menuBattery = toolbarComposition.battery;
    menuBluetooth = toolbarComposition.bluetooth;
    menuWifi = toolbarComposition.wifi;
    updateMenuStatus();
    connect(toolbarComposition.exitAction, &QPushButton::clicked, this, [this] {
        const auto &library = services.integrations.showKobaltLibrary;
        if (returnHome && (!library || !library())) {
            dismissControls();
            returnHome();
        } else {
            QScopedValueRollback<bool> fromMenu(closingFromMenu);
            closingFromMenu = true;
            close();
        }
    });
    lightPopup = std::exchange(prepared.lightPanel, nullptr);
    if (lightPopup)
        lightPopup->bind(*light);
    else
        lightPopup = new kobalt::LightPanel(*light, this);
    applyEdgeLight();
    lightPopup->darkModeChanged = [this](bool enabled) { applyDarkMode(enabled); };
    lightPopup->changed = [this] {
        if (navigation && lightPopup->isVisible())
            navigation->stackPanel(lightPopup);
        syncNavigation();
    };
    lightPopup->placement = [this](int h) { return panelBounds(h); };
    lightPopup->availableHeight = [this] {
        return navigation ? navigation->contentBottom(size()) - navigation->toolbarHeight()
                          : height() - 2 * int(metrics::panel::toolbarHeight);
    };
    connect(toolbarComposition.search, &QPushButton::clicked, this,
            [this] { activateNavigation(kobalt::NavigationDestination::Search); });
    connect(toolbarComposition.sync, &QPushButton::clicked, this,
            [this] { progressSync->requestToolbarSync(); });
    connect(toolbarComposition.bookmarks, &QPushButton::clicked, this, [this] { openBookmarks(); });
    connect(toolbarComposition.annotate, &QPushButton::clicked, this, [this] {
        if (annotation->mode())
            leaveAnnotations();
        else
            enterAnnotations();
    });
    connect(toolbarComposition.formattingWarning, &QPushButton::clicked, this,
            [this] { showFormattingWarning(); });
    connect(toolbarComposition.memoryLimitWarning, &QPushButton::clicked, this,
            [this] { showMemoryLimitWarning(); });
    connect(toolbarComposition.settings, &QPushButton::clicked, this, [this] {
        // A panel's close cell sits where this button is. A
        // second tap that lands after the panel closed must
        // not open Settings.
        if (closeGuarded && !closeGuardElapsed())
            return;
        // The button stays enabled while a panel's changes apply, so the
        // visible top bar does not repaint twice. Ignore taps then.
        if (appearanceEdit->applying())
            return;
        if (settingsVisible())
            applySettings();
        else
            openSettings();
    });
    toolbarComposition.bookmarks->setEnabled(bookmarks->available());
    toolbarComposition.annotate->setEnabled(highlights->writable());
    toolbarComposition.formattingWarning->setVisible(session->formattingWarning());
    toolbarComposition.memoryLimitWarning->setVisible(
            session->wholeBookMemoryLimited() && (!book || !book->memoryLimitWarningDismissed())
            && renderingMode::effective(renderingMode::fromPreferences(preferences))
                    != renderingMode::Mode::Fast);
}

void Reader::buildScrubber()
{
    pageScrubber = takeControl(services.display.preparedControls->scrubber, this);
    pageScrubber->setPreviewDismissible(false);
    pageScrubber->linksRequested = [this] { showRevealedLinks(); };
    pageScrubber->imageRequested = [this] {
        const auto target = pageSingleImage(page->image);
        if (!target.isEmpty() && page->imageHeld)
            page->imageHeld(target.center());
    };
    pageScrubber->imageDismissed = [this] {
        imageSuggestionDismissed = true;
        syncNavigation();
    };
    navigationController->attachScrubber(
            *pageScrubber, *page,
            [this] {
                QStringList marked;
                if (features::enabled(preferences, features::Bookmarks))
                    for (const auto &bookmark : bookmarks->bookmarks())
                        marked.append(bookmark.position);
                return marked;
            },
            [this](bool jumped) {
                if (jumped) {
                    flashAfterPagePreview = true;
                    finishJump();
                } else {
                    dismissControls();
                }
            });
    pageScrubber->printedLabel = [this](int page) {
        return publisherPagesEnabled() ? session->navigationPrintedPage(page, false) : QString();
    };
    pageScrubber->cancelled = [this] {
        session->cancelPagePreview();
        seekOpen = false;
    };
}

kobalt::reader::AppearanceLayout Reader::buildMenu()
{
    menu = takeControl(services.display.preparedControls->menu, this);
    panels = menu->pages;
    previewLabel = menu->message;
    headerFooterView = takeControl(services.display.preparedControls->headerFooter, this);
    auto layout = menu->controls();
    layout.headerFooter = headerFooterView->body();
    layout.headerFooterRows = headerFooterView->rows();
    return layout;
}

QWidget *Reader::buildChapterGraph()
{
    chapterGraph.adopt(takeControl(services.display.preparedControls->stats, this,
                                   services.display.phoneLayout));
    chapterGraph->changed = [this] { saveSoon(); };
    chapterGraph->wordScopeRequested = [this] { openStatsWordScope(); };
    chapterGraph->denseChanged = [this](bool dense) { setDenseGraph(dense); };
    chapterGraph->setDense(preferences.value("dense_stats_chart").toBool(false));
    activityController->attach(*chapterGraph.built());
    if (navigation) {
        chapterGraph->setTopPadding(navigation->statsTopPadding());
        chapterGraph->setEdges(navigation->panelEdge());
    }
    return chapterGraph.built();
}

QWidget *Reader::buildChoices()
{
    choices.adopt(takeControl(services.display.preparedControls->choices, this));
    choices->setFontAppearance(choicesFontAppearance);
    choices->changed = [this] {
        if (choosingTypography && choices.shown())
            syncNavigation();
        saveSoon();
    };
    choices->back = [this] {
        choices.hideIfBuilt();
        if (choosingTypography) {
            menu->show();
            if (navigation)
                navigation->stackPanel(menu);
            else
                menu->raise();
        } else {
            guardCloseTap();
            showControls();
        }
        refresh();
    };
    return choices.built();
}

void Reader::buildPinnedBookmarks()
{
    auto *tray = takeControl(services.display.preparedControls->pins, this);
    pinnedBookmarks = tray;
    pinnedBookmarks->raise();
    pinnedButtons = tray->buttons();
    for (auto *button : tray->buttons()) {
        connect(button, &QPushButton::clicked, this, [this, button] {
            if (button->isEnabled())
                goToPassage(button->property("bookmark_position").toString(), true, nullptr,
                            button->property("bookmark_note_reference").toString());
        });
    }
    dictionaryWords->buildFeedback(*this);
}

QWidget *Reader::buildBookmarkList()
{
    auto &marks = services.display.preparedControls->marks;
    if (marks)
        marks->parentWidget()->removeEventFilter(marks);
    bookmarkList.adopt(takeControl(marks, this, services.integrations.keyboard));
    installEventFilter(bookmarkList.built());
    bookmarkList->setCustomPins(session->customPins());
    bookmarkList->setCustomPinDirectory(book->paths().customPins());
    bookmarkList->pageLabel = pageLabel();
    bookmarkList->canSyncPinName = [this](const QString &name) {
        return bookmarks->syncPolicy.acceptsName(name);
    };
    bookmarkList->pinRequested = [this](const QString &localId, const QString &name,
                                        const QString &icon) {
        return bookmarks->setPin(localId, name, icon);
    };
    bookmarkList->actionsRequested = [this] { openMarksActions(); };
    bookmarkList->annotationDetails = [this](const QStringList &ids, QVector<BookmarkRow> &rows) {
        return annotation->loadRows(ids, rows);
    };
    bookmarkList->loadingCancelled = [session = QPointer<HighlightSession>(highlights.get())] {
        if (session)
            session->cancelLookup();
    };
    bookmarkList->setSortOrder(preferences.value("marks_sort").toString("position"));
    bookmarkList->sortRequested = [this](const QString &order) { saveMarksSort(order); };
    bookmarkList->selected = [this](const BookmarkRow &row) {
        auto *source = bookmarkList->activatedButton();
        if (bookmarkList->annotationsShown()) {
            if (const auto *item = highlights->find(row.position))
                goToPassage(item->start, false, source);
        } else {
            goToPassage(row.position, false, source, row.noteReference);
        }
    };
    bookmarkList->tabRequested = [this](bool annotations) {
        if (!features::enabled(preferences,
                               annotations ? features::Annotations : features::Bookmarks))
            return;
        annotationOverlays.popover.hideIfBuilt();
        if (annotations) {
            annotation->showList(*bookmarkList.built(), publisherPagesEnabled());
        } else {
            bookmarkList->showBookmarks(bookmarkRows());
        }
    };
    bookmarkList->back = [this] {
        annotationOverlays.popover.hideIfBuilt();
        bookmarkList.hideIfBuilt();
        guardCloseTap();
        showControls();
        refresh();
    };
    bookmarkList->removeRequested = [this](const QString &id) {
        if (bookmarkList->annotationsShown()) {
            removeAnnotation(id);
        } else {
            askRemoveBookmark(id);
        }
    };
    if (dictionaryWords->hasStore()) {
        auto &prepared = *services.display.preparedControls;
        prepared.words->pageLabel = pageLabel();
        dictionaryWords->attachWords(
                *bookmarkList.built(), *std::exchange(prepared.words, nullptr),
                *std::exchange(prepared.allWords, nullptr),
                *std::exchange(prepared.wordPage, nullptr),
                [this] {
                    return DictionaryWordController::WordStyle{ bookFace(),
                                                                settingsEdit.fonts.dictionaryFace,
                                                                settingsEdit.fonts.dictionarySize,
                                                                settingsEdit.fonts.alignment(),
                                                                dictionaryWeight() };
                },
                [this] { annotationOverlays.popover.hideIfBuilt(); },
                [this](const QString &position) { goToPassage(position); });
    }
    syncLocationUnits();
    return bookmarkList.built();
}

void Reader::buildAppearance(const kobalt::reader::AppearanceLayout &layout)
{
    auto *typeRows = layout.typeRows, *pageRows = layout.pageRows;
    auto controls = std::move(services.display.preparedControls->appearance);
    if (!controls)
        controls =
                makeAppearance(menu, layout, services.display.preparedControls->appearanceInputs);
    appearancePanel = std::move(controls);
    textPresets->attachSection(appearancePanel->presetSection());
    appearancePreview = new kobalt::reader::AppearancePreview(this);
    appearancePreview->followPanel(menu, [this] { syncAppearancePreview(); });
    connect(panels, &QStackedWidget::currentChanged, this, [this] { syncAppearancePreview(); });
    appearancePanel->bindMargins(
            this, [this](auto axis) { appearancePreviewAxis = axis; },
            [this] { syncAppearancePreview(); });
    appearancePanel->onFontRequested(this, [this] {
        if (choices.shown() && choosingTypography) {
            choices.hideIfBuilt();
            refresh();
            return;
        }
        showFontPicker();
    });
    appearancePanel->bindTypography(this, *appearanceEdit);
    appearancePanel->bindRotation(
            this,
            [this](int value) {
                if (rotationControlsBlocked()) {
                    syncReadingControls();
                    return;
                }
                kobalt::diagnostic(
                        "reader-orientation-request",
                        { { "target_orientation", value },
                          { "current_orientation", int(orientation->manual()) },
                          { "width", width() },
                          { "height", height() },
                          { "main_busy", session->busy() },
                          { "preview_busy",
                            appearanceEdit->preview() && appearanceEdit->preview()->busy() },
                          { "updates_enabled", updatesEnabled() },
                          { "resize_pending", resizePending } },
                        false);
                auto settings = orientation->settings();
                settings["orientation"] = value;
                settings["auto_rotate"] = false;
                orientation->configure(settings);
                if (rotationTarget.isEmpty())
                    orientation->reconcileShown(
                            kobalt::shownOrientation(QGuiApplication::primaryScreen()));
                kobalt::diagnostic(
                        "reader-orientation-dispatched",
                        { { "target_orientation", value },
                          { "width", width() },
                          { "height", height() },
                          { "main_busy", session->busy() },
                          { "preview_busy",
                            appearanceEdit->preview() && appearanceEdit->preview()->busy() },
                          { "updates_enabled", updatesEnabled() },
                          { "resize_pending", resizePending } },
                        false);
                refresh();
            },
            [this] {
                if (rotationControlsBlocked()) {
                    syncReadingControls();
                    return;
                }
                appearanceEdit->setError(
                        this->orientation->setAutomatic(true)
                                ? QString()
                                : strings::get("reader.the_orientation_sensor_is_unavailable"));
                refresh();
            },
            [this] {
                if (!rotationControlsBlocked()) {
                    orientation->toggleLock();
                    appearanceEdit->clearError();
                }
                refresh();
            });
    appearancePanel->onHeaderFooterRequested(this, [this] { openHeaderFooterView(); });
    // Close returns to the Layout panel, which stayed open beneath the view.
    connect(headerFooterView->fontButton, &QPushButton::clicked, this,
            [this] { openSettingsFont("header_footer_font_face"); });
    headerFooterView->closed = [this] { closeChromeViews(); };
    appearancePanel->onPresetChosen(this, [this](auto preset) {
        if (session->temporaryTypography()) {
            syncChromeControls();
            return;
        }
        if (preset != chromePreset) {
            // Custom starts from the preset in force until it has a layout of its own.
            const auto custom = customChrome();
            saveChrome(preset, preset == kobalt::headerfooter::Preset::Custom ? &custom : nullptr);
        }
    });
    // A slot starts an edit, so a preset in force may replace Custom first.
    appearancePanel->onSlotChosen([this](int slot) {
        confirmCustomReplace(
                [this, slot] {
                    if (chromePreset != kobalt::headerfooter::Preset::Custom) {
                        const auto start = page->chrome;
                        if (!session->temporaryTypography())
                            saveChrome(kobalt::headerfooter::Preset::Custom, &start,
                                       [this, slot] { openFieldChooser(slot); });
                    } else {
                        openFieldChooser(slot);
                    }
                },
                [] {});
    });
    // An edit starts from the layout in force, so a preset can be adjusted.
    // The result is the shared Custom layout, and the book switches to Custom.
    const auto editCustom =
            [this](const std::function<void(kobalt::headerfooter::Layout &)> &edit) {
                // The pressed segment already looks chosen; Cancel puts it back.
                confirmCustomReplace(
                        [this, edit] {
                            auto custom = page->chrome;
                            edit(custom);
                            if (session->temporaryTypography())
                                syncChromeControls();
                            else
                                saveChrome(kobalt::headerfooter::Preset::Custom, &custom);
                        },
                        [this] { syncChromeControls(); });
            };
    appearancePanel->bindSizes(
            [this](int padding) {
                auto text = page->chrome;
                text.stripPadding = padding;
                applyStripText(text);
            },
            [this](bool footer, int value) {
                auto text = page->chrome;
                (footer ? text.footerEnabled : text.headerEnabled) =
                        value != kobalt::headerfooter::offSize;
                if (value != kobalt::headerfooter::offSize)
                    (footer ? text.footerSize : text.headerSize) = value;
                applyStripText(text);
            });
    appearancePanel->bindProgress(this, editCustom);
    fieldChooserEdit = editCustom;
    // The views belong to the Layout panel and leave with it. The Text tab
    // replaces it with the Text page, which also closes them.
    menu->installEventFilter(this);
    connect(panels, &QStackedWidget::currentChanged, this, [this](int index) {
        if (index == int(kobalt::reader::AppearancePage::Typography))
            closeChromeViews();
    });
    syncChromeControls();
    // Every appearance page uses the same row gap.
    for (auto *rows : { typeRows, pageRows, layout.headerFooterRows }) {
        rows->setSpacing(metrics::control::rowGap);
        if (!rows->count() || !rows->itemAt(rows->count() - 1)->spacerItem())
            rows->addStretch();
    }
}

kobalt::reader::FieldChooser *Reader::ensureFieldChooser()
{
    if (fieldChooser)
        return fieldChooser;
    fieldChooser = new kobalt::reader::FieldChooser(this);
    fieldChooser->hide();
    const auto editCustom = fieldChooserEdit;
    fieldChooser->selected = [this, editCustom](kobalt::headerfooter::Field field) {
        const int slot = fieldChooser->slot();
        editCustom([slot, field](kobalt::headerfooter::Layout &custom) {
            custom.slotFields[slot] = field;
        });
        // A choice ends the list, as choosing a chapter does.
        closeFieldChooser();
    };
    fieldChooser->optionsChanged = [this, editCustom](kobalt::headerfooter::SlotOptions options) {
        const int slot = fieldChooser->slot();
        editCustom([slot, options](kobalt::headerfooter::Layout &custom) {
            custom.setSlotOptions(slot, options);
        });
    };
    fieldChooser->done = [this] { closeFieldChooser(); };
    // The reader's text, as the widgets built with the window have it.
    textRefresh(fieldChooser);
    for (auto *child : fieldChooser->findChildren<QWidget *>())
        textRefresh(child);
    return fieldChooser;
}

void Reader::attachPanel(const char *operation, QWidget *(Reader::*build)(), QWidget *above)
{
    DiagnosticOperation timing(operation);
    // As ensureAppearance() does: dark controls take their colors as they are
    // built, light ones need the full palette pass.
    const auto dark = ui::WidgetTheme::local(this);
    const bool builtInDarkTheme = themeReady && dark == ui::WidgetTheme::Mode::Dark;
    if (!builtInDarkTheme)
        ui::WidgetTheme::set(this, ui::WidgetTheme::Mode::Inherit);
    // The reading card's pointer is a sibling. Only new direct children
    // and their descendants need the reader's palette.
    const auto previous = findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
    auto *piece = (this->*build)();
    if (!builtInDarkTheme)
        ui::WidgetTheme::set(this, dark);
    piece->hide();
    for (auto *root : findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if (!previous.contains(root))
            prepareNewWidgets(root);
    if (above) {
        // Restacking even a hidden panel repaints its old rectangle.
        const auto geometry = piece->geometry();
        piece->setGeometry(QRect());
        piece->stackUnder(above);
        piece->setGeometry(geometry);
    }
}

void Reader::ensureAppearance()
{
    if (appearancePanel)
        return;
    QSet<QWidget *> before;
    if (themeReady)
        for (auto *widget : findChildren<QWidget *>())
            before.insert(widget);
    const auto dark = ui::WidgetTheme::local(this);
    // In dark mode the controls can take their final colors as they are built.
    // Light mode needs the full palette pass for selection and disabled text.
    const bool builtInDarkTheme = themeReady && dark == ui::WidgetTheme::Mode::Dark;
    if (!builtInDarkTheme)
        ui::WidgetTheme::set(this, ui::WidgetTheme::Mode::Inherit);
    buildAppearance(appearanceLayout);
    if (!builtInDarkTheme)
        ui::WidgetTheme::set(this, dark);
    if (!themeReady)
        return;
    // As for Settings: polishing applies the style sheets, which replace the
    // gray roles, and the theme restores them, as for the window's widgets.
    QVector<QWidget *> added;
    for (auto *widget : findChildren<QWidget *>())
        if (!before.contains(widget)) {
            widget->ensurePolished();
            added.append(widget);
        }
    for (auto *widget : added)
        themeWidget(widget, themePalette);
}

void Reader::ensureSettings()
{
    if (general)
        return;
    buildSettings(this);
    general->hide();
    if (themeReady)
        prepareNewWidgets(general);
}

void Reader::prepareNewWidgets(QWidget *root)
{
    const auto prepare = [this](QWidget *widget) {
        widget->ensurePolished();
        if (themeReady)
            themeWidget(widget, themePalette);
        else
            textRefresh(widget);
    };
    prepare(root);
    for (auto *widget : root->findChildren<QWidget *>())
        prepare(widget);
}

UpdateChannel Reader::savedUpdateChannel() const
{
    return services.integrations.otaTrial ? UpdateChannel::Trial
                                          : updateChannelFromPreferences(preferences);
}

QString Reader::automaticUpdateDueDate() const
{
    if (!services.integrations.checkForUpdate
        || !preferences.value("automatic_update_checks").toBool()
        || !(services.integrations.updateWifiConnected ? services.integrations.updateWifiConnected()
                                                       : wifiConnected))
        return {};
    const auto today = localDateTime().date().toString(Qt::ISODate);
    return preferences.value("last_automatic_update_check").toString() == today ? QString() : today;
}

void Reader::checkForAutomaticUpdate()
{
    const auto today = automaticUpdateDueDate();
    if (today.isEmpty())
        return;
    const QString key = QStringLiteral("last_automatic_update_check");
    preferenceStore->persistApplied(qt::object({ { key, preferences.value(key) } }),
                                    qt::object({ { key, today } }));
    const auto channel = savedUpdateChannel();
    services.integrations.checkForUpdate(
            channel, UpdateCheckMode::Automatic,
            [guard = BookGuard(this), channel](QString version, std::function<void()> install) {
                if (guard && install && guard->savedUpdateChannel() == channel
                    && guard->preferences.value("automatic_update_checks").toBool())
                    guard->showUpdateOffer(version, std::move(install));
            });
}

void Reader::buildSettings(QWidget *parent)
{
    kobalt::reader::SettingsPanelInputs settingsInputs;
    settingsInputs.window = this;
    settingsInputs.providerIds = services.integrations.providerIds;
    settingsInputs.checkForUpdate = services.integrations.checkForUpdate;
    settingsInputs.updateChannel = updatePreferencesFor(
            [this] { return preferences; },
            [this](QString key, QJsonValue value) {
                preferenceStore->persistApplied(qt::object({ { key, preferences.value(key) } }),
                                                qt::object({ { key, value } }));
            });
    settingsInputs.updateChannel.trial = services.integrations.otaTrial;
    settingsInputs.keyboard = services.integrations.keyboard;
    settingsInputs.downloadableDictionaries = services.integrations.downloadableDictionaries;
    settingsInputs.animationSupport = services.display.animationSupport();
    settingsInputs.screenRefreshSupported = bool(services.display.screenRefreshSupported);
    settingsInputs.readingTimeoutSupported = bool(services.display.setReadingTimeout);
    settingsInputs.systemGrayscale = bool(services.display.setSystemGrayscale);
    settingsInputs.strongPageTurnRefreshSupported =
            bool(services.display.strongPageTurnRefreshSupported);
    settingsInputs.lightSupported = services.hardware.lightAvailable();
    settingsInputs.screenBrightness = light->hasSystemBrightness();
    settingsInputs.showNativeReaderOptions = services.integrations.showNativeReaderOptions;
    settingsInputs.warmthSupported = warmthSupported;
    settingsInputs.sleepScreenSupported = presentation->supportsSleepScreen();
    settingsInputs.automaticBookOpeningSupported = services.integrations.automaticBookOpening
            && services.integrations.setAutomaticBookOpening;
    settingsInputs.showKobaltLibrarySupported =
            services.integrations.showKobaltLibrary && services.integrations.setShowKobaltLibrary;
    settingsInputs.wifiPowerSaverSupported = bool(services.hardware.turnOffWifi);
    settingsInputs.colorDisplay = hasColorDisplay();
    settingsInputs.colorSchemes = hasColorSchemes();
    settingsInputs.brand = services.hardware.brand;
    settingsInputs.readerStandbySupported = services.lifecycle.readerStandbySupported;
    settingsInputs.debugProgressAvailable = bool(services.diagnostics.simulateProgress);
    if (services.diagnostics.batteryReport)
        settingsInputs.bindBattery = [this](BatteryView &view) { view.bind(services.diagnostics); };
    if (services.diagnostics.applyBooxRefresh)
        settingsInputs.askBooxRefresh = [this] { askDebugExit(DebugExit::BooxRefresh); };
    settingsInputs.radioSimulation = services.diagnostics.simulatedRadios
            && services.diagnostics.simulateRadios && services.diagnostics.slowRadioChanges
            && services.diagnostics.setSlowRadioChanges;
    auto *settings =
            takeControl(services.display.preparedControls->settings, parent, settingsInputs);
    general = settings;
    settingsEdit.attach(*settings);
    textPresets->attachSettings(*settings);
    progressSync->attachSettings(*settings);
    settingsInputs.bindKosync = [this](KosyncPage &page) { progressSync->attachPage(page); };
    settingsInputs.acknowledgmentsRequested = [this] { openAcknowledgments(); };
    settingsInputs.debugProgressRequested = [this] { showProgressDebug(); };
    settings->refitRequested = [this] {
        fitSettings();
        refresh();
    };
    connect(settings->closeButton, &QPushButton::clicked, this, [this] {
        if (appearanceEdit->applying())
            return;
        guardCloseTap();
        appearanceEdit->request(AppearanceDestination::Reading);
        applySettings();
    });
    settings->showDictionaries(
            services.integrations.downloadableDictionaries
            && !(services.display.devicePreview && services.display.devicePreview()));
    settings->systemPage.showPowerManagement(wifiPowerSaverVisible());
    settings->stylingRequested = [this](SettingsPanel::AdvancedText feature) {
        if (!settingsVisible() || general->currentPage() != SettingsPage::Styling
            || page->image.isNull())
            return;
        registerPickerFonts(QString::fromLatin1(defaultFontFace));
        stylingSamples.show(*general, feature, *session, page->image.size(), width() > height(),
                            settingsEdit.darkOption.checked(), settingsEdit.fallbackFaces);
    };
    settings->stylingHidden = [this] { stylingSamples.cancel(); };
    // Every Settings sheet gets the reader's text refresh and stays above
    // the panels; see overlayInventory(). The application event filter already sees
    // its input.
    settings->sheetShown = [this](ui::ModalOverlay *sheet) {
        settingsSheet = sheet;
        for (auto *widget : sheet->findChildren<QWidget *>())
            textRefresh(widget);
        textRefresh(sheet);
        overlays.raisePopups();
    };
    auto &radios = radioConnections();
    radios.attach(settings->connectionsButton);
    radios.sheetShown = settings->sheetShown;
    connect(settings->connectionsButton, &QPushButton::clicked, this,
            [this] { radioConnections().open(this); });
    settings->hidden = [this] { radioConnections().dismiss(); };
    // A dialog that the panel makes later gets the reader's text, as the
    // widgets built with the window did.
    settings->widgetCreated = [this](QWidget *widget) { prepareNewWidgets(widget); };
    settings->onPageChanged(this, [this] {
        if (openingSettings)
            return;
        fitSettings();
        refresh();
    });
    settingsInputs.bindSystem = [this, settings](SystemPage &page) {
        page.bindChoices(*settings, [this] { showSettingsFonts(); });
        page.showPowerManagement(wifiPowerSaverVisible());
        page.showDictionaryOptions(dictionaryWords->hasStore(),
                                   services.integrations.browserAvailable());
        page.actions.sleepScreen = [this] { openSleepScreen(); };
        page.actions.sessionTimeout = [this] { openSessionTimeout(); };
        settings->automaticOpeningChosen = [this](bool enabled) { applyAutomaticOpening(enabled); };
        settings->showKobaltLibraryChosen = [this](bool enabled) {
            applyShowKobaltLibrary(enabled);
        };
    };
    settingsInputs.bindControls = [this](ControlsPage &controls) {
        controls.requested = [this](ControlsPage::Row row) { openControl(row); };
        controls.updateButtonControls(buttonControls(), preferences);
    };
    settingsInputs.bindStyling = [this, settings](StylingPage &page) {
        page.changed = [this](int unchanged) { showAdvancedText(unchanged); };
        page.bindContent(settingsEdit.hideNonlinearOption, settingsEdit.inpageFootnotesOption);
        page.requested = [this, settings](StylingPage::Feature feature) {
            settings->stylingPage.openChoice(*settings, feature, session->alignment());
        };
    };
    settingsInputs.bindDisplay = [this, settings](DisplayPage &page) {
        DisplayPage::Actions actions;
        actions.textSizeRequested = [this] { openTextSizeDialog(false); };
        actions.readingTimeoutRequested = [this, settings] {
            settings->showReadingTimeout(settingsEdit.readingTimeoutMinutes, [this](int minutes) {
                settingsEdit.readingTimeoutMinutes = minutes;
                general->displayPage.setReadingTimeout(minutes);
            });
        };
        actions.refreshRequested = [this] { openScreenRefresh(); };
        actions.darkChanged = [this](bool enabled) { applyDarkMode(enabled); };
        actions.boldChanged = [this](bool enabled) { applyBoldReading(enabled); };
        actions.columnsRequested = [this, settings] {
            settings->showColumns(settingsEdit.landscapeColumns, settingsEdit.chapterSpread,
                                  settingsEdit.columnSpacing,
                                  [this](bool landscape, bool chapters, int spacing) {
                                      settingsEdit.landscapeColumns = landscape;
                                      settingsEdit.chapterSpread = chapters;
                                      settingsEdit.columnSpacing = spacing;
                                      showSettingsPage(SettingsPage::Display);
                                  });
        };
        page.bind(this,
                  { settingsEdit.darkOption, settingsEdit.animationOption,
                    settingsEdit.zenModeOption, settingsEdit.bionicOption },
                  std::move(actions));
    };
    settingsInputs.defaults.newBookTextRequested = [this] { textPresets->openNewBookText(); };
    settingsInputs.defaults.fontRequested = [this](const QString &key) { openSettingsFont(key); };
    settingsInputs.defaults.restoreConfirmed = [this](DefaultsPage::Restore which) {
        switch (which) {
        case DefaultsPage::Restore::Book:
            settingsEdit.restoringBook = true;
            break;
        case DefaultsPage::Restore::Appearance:
            restoreAppearanceDraft();
            break;
        case DefaultsPage::Restore::Presets:
            settingsEdit.restoringPresets = true;
            break;
        }
    };
    settingsInputs.bindDictionaries = [this](DictionariesPage &page) {
        dictionaryWords->attachSettings(page, session->state().value("language").toString(),
                                        services.integrations.syncNetwork,
                                        services.integrations.dictionaryWifiFallback);
    };
    settingsInputs.bindDebug = [this](DebugPage &page) {
        page.bind(book->paths(), services.diagnostics, radioConnections(), [this](bool allBooks) {
            askDebugExit(allBooks ? DebugExit::ClearCaches : DebugExit::EvictBook);
        });
    };
    settingsInputs.bindTheming = [this](ThemingPage &theming) {
        theming.bindOptions(settingsEdit.hideTabLabelsOption, settingsEdit.softerDividersOption,
                            services.display.phoneLayout);
        theming.requested = [this](ThemingPage::Row row) { openThemingChoice(row); };
    };
    settingsInputs.zenDarkChanged = [this](bool on) {
        settingsEdit.darkOption.set(on);
        applyDarkMode(on);
    };
    // Zen mode's settings page opens the Light panel as the Light tab would.
    settingsInputs.zenLightRequested = [this] { toggleLight(); };
    settingsInputs.zenLeft = [this] {
        settingsEdit.zenModeOption.set(false);
        requestFlash("zen-leave");
    };
    auto &nitpicks = settingsInputs.nitpicks;
    nitpicks.menuGesture = [this] { openMenuGesture(); };
    nitpicks.swipeLimits = [this] { openSwipeLimits(); };
    nitpicks.refreshStrength = [this] { openPageTurnRefreshStrength(); };
    settings->bindReader(settingsInputs,
                         [this](SettingsPage section) { showSettingsPage(section); });
}

void Reader::openAcknowledgments()
{
    kobalt::ui::PanelTiming timing("acknowledgments");
    if (!acknowledgments) {
        acknowledgments = new kobalt::Acknowledgments(this);
        acknowledgments->finished = [this] {
            acknowledgments->hide();
            general->raise();
            syncNavigation();
        };
    }
    // Keep the status strip visible, as the open search panel does.
    acknowledgments->setGeometry(
            rect().adjusted(0, navigation->statusHeight(), 0, -safeArea().bottom));
    acknowledgments->open();
    timing.finish(acknowledgments);
    for (auto *widget : acknowledgments->findChildren<QWidget *>())
        textRefresh(widget);
}

void Reader::buildNoticeTimers()
{
    rotationTimer.setObjectName("rotationPlaceholderTimer");
    rotationTimer.setSingleShot(true);
    rotationTimer.setTimerType(Qt::PreciseTimer);
    rotationTimer.setInterval(1000);
    connect(&rotationTimer, &QTimer::timeout, this, [this] { presentRotation(); });
    resizeTimer.setObjectName("viewportResizeTimer");
    resizeTimer.setSingleShot(true);
    resizeTimer.setInterval(100);
    connect(&resizeTimer, &QTimer::timeout, this, [this] { layoutResize(); });
    cachedCountShown.setSingleShot(true);
    connect(&cachedCountShown, &QTimer::timeout, this, [this] {
        if (menuSession && topControls->isVisible())
            updateMenuSession();
    });
    renderNoticeTimer.setSingleShot(true);
    renderNoticeTimer.setTimerType(Qt::PreciseTimer);
    connect(&renderNoticeTimer, &QTimer::timeout, this, [this] { refreshRenderNotice(); });
}

void Reader::buildNotices()
{
    auto &controls = *services.display.preparedControls;
    prepareNotices(controls, this);
    busyNotice = takeControl(controls.busyNotice, this);
    brightnessNotice = takeControl(controls.brightnessNotice, this);
    // Keep both notices above the book controls created since preparation.
    busyNotice->raise();
    brightnessNotice->raise();
    lightGestures->attach(*brightnessNotice);
    annotationOverlays.buildNotice(*this);
}

void Reader::connectLightGestures()
{
    lightGestures = std::make_unique<LightGestureController>(*this, *light, preferences, [this] {
        return !(!takesInput() || book->deviceTransition() || annotation->mode() || session->busy()
                 || sheetOpen() || topControls->isVisible() || dictionaryPanel.shown()
                 || searchPanel.shown() || linksActive() || dictionaryWords->lookupPending()
                 || positionPromptOpen() || lightPopup->isVisible());
    });
    page->lightStarted = [this](bool warmth) {
        if (annotation->mode() || !isVisible() || services.lifecycle.suspended()
            || book->deviceTransition() || this->session->busy() || appearanceEdit->preview()
            || settingsVisible() || topControls->isVisible() || choices.shown()
            || dictionaryPanel.shown() || searchPanel.shown() || linksActive()
            || dictionaryWords->lookupPending() || hasPositionDialog()
            || appearanceEdit->applyingText() || lightPopup->isVisible() || exitPending())
            return false;
        return lightGestures->begin(warmth);
    };
    page->lightChanged = [this](double moved) { lightGestures->move(moved); };
    page->lightFinished = [this](bool save) {
        lightGestures->finish(save);
        if (textSizeRebuildPending)
            refresh();
    };
}

void Reader::connectPageInput()
{
    page->canPreviewHold = [this] {
        return !topControls->isVisible() && !readingToolOpen() && !annotation->gesturePending()
                && !annotation->hasSelection() && !(quickAnnotations() && annotation->mode());
    };
    page->annotationDragStarted = [this](QPoint point, int boundary) {
        return beginAnnotationDrag(point, boundary);
    };
    page->annotationDragMoved = [this](QPoint point) { moveAnnotationDrag(point); };
    page->annotationDragFinished = [this](ReadingPage::DragEnd reason) {
        if (reason != ReadingPage::DragEnd::ShortTap)
            finishAnnotationDrag(reason == ReadingPage::DragEnd::Cancelled);
        else if (quickAnnotations() && annotation->mode())
            leaveAnnotations(false);
        else
            clearAnnotationDraft();
    };
    page->annotationEndHandleTapped = [this] { return toggleAnnotationPageActions(); };
    page->annotationRequested = [this] {
        if (!usesAnnotationToggle() || annotation->saving() || !isEnabled() || !isVisible()
            || lifecycleHidden || closing() || exitPending() || services.lifecycle.suspended()
            || book->deviceTransition() || session->busy() || appearanceEdit->panelOpen()
            || appearanceEdit->applying() || settingsVisible() || choices.shown()
            || topControls->isVisible() || revealingLinks || dictionaryPanel.shown()
            || searchPanel.shown() || linksActive() || dictionaryWords->lookupPending()
            || acknowledgmentsVisible() || bookmarkList.shown() || lightPopup->isVisible()
            || chapterGraph.shown() || !highlights->writable()) {
            return;
        }
        const auto *modal = QApplication::activeModalWidget();
        if (modal && modal != this) {
            return;
        }
        if (overlays.inputBarrier())
            return;
        toolbarComposition.annotate->click();
    };
    page->swiped = [this](int direction) {
        if (!annotation->mode()
            && !pageNavigation::swipes(
                    pageNavigation::mode(preferences, services.hardware.pageButtons()))) {
            return;
        }
        if (dictionaryPanel.shown()) {
            dismissLookup();
            clearAnnotationDraft();
        }
        if (revealingLinks || searchPanel.shown() || linksActive()
            || dictionaryWords->lookupPending() || appearanceEdit->preview() || settingsVisible()
            || choices.shown() || topControls->isVisible())
            return;
        const bool reverse = session->state().value("page_progression_rtl").toBool()
                != preferences.value(pageNavigation::reverseSwipesKey).toBool();
        turnPage(reverse ? -direction : direction, page->gestureTimestamp());
    };
    page->swipedForMenu = [this](bool upward) {
        using pageNavigation::MenuGesture;
        const auto swipe = upward ? MenuGesture::SwipeUp : MenuGesture::SwipeDown;
        const auto gesture = pageNavigation::menuGesture(preferences);
        if ((gesture == swipe || gesture == MenuGesture::TapOrSwipe) && takesInput()
            && !book->deviceTransition() && !topControls->isVisible() && !sheetOpen()
            && !readingToolOpen() && !positionPromptOpen() && !appearanceEdit->applying()
            && !revealingLinks && !bookmarkList.shown()) {
            if (lookupUnderWay())
                clearAnnotationDraft();
            showControls();
        }
    };
    page->tapped = [this](QPoint point) { tapPage(point, page->gestureTimestamp()); };
}

void Reader::tapPage(QPoint point, quint32 sourceTime, bool checkLinks)
{
    if (services.display.einkRefreshPreview && services.display.einkRefreshPreview()
        && page->deferSweepInput(
                [this, point, sourceTime, checkLinks] { tapPage(point, sourceTime, checkLinks); }))
        return;
    const QPoint bodyPoint = point - QPoint(0, page->topHeight());
    if (!topControls->isVisible() && !annotation->draft.range().start.isEmpty()
        && page->annotationContains(bodyPoint)) {
        annotationTap(bodyPoint);
        return;
    }
    if (dictionaryPanel.shown()) {
        dismissDictionary();
        return;
    }
    // The menu opens without the selection of a lookup that this tap overtakes.
    const auto openMenu = [this, lookingUp = lookupUnderWay()] {
        if (lookingUp)
            clearAnnotationDraft();
        showControls();
    };
    if (!annotation->draft.range().start.isEmpty() && !topControls->isVisible())
        dismissLookup(true);
    const qreal x = qreal(point.x()) / qMax(1, page->width());
    if (searchPanel.shown() || linksActive() || dictionaryWords->lookupPending()) {
        dismissLookup();
        updateLinkReturn();
        return;
    }
    if (appearanceEdit->applying())
        return;
    if (revealingLinks) {
        if (!openLink(point - QPoint(0, page->topHeight())))
            leaveRevealedLinks();
        return;
    }
    if (choosingTypography && choices.shown()) {
        choices.hideIfBuilt();
        refresh();
        return;
    }
    const bool devicePreview = services.display.devicePreview && services.display.devicePreview();
    const qreal y = qreal(point.y()) / qMax(1, page->height());
    const auto layout = pageNavigation::tapLayout(preferences);
    if (topControls->isVisible() || choices.shown()) {
        // Some open panels use the layout's menu region as a dismiss target in either mode.
        const bool menuTap = tapZones::action(layout, x, y, tapZones::MenuTap::Enabled)
                == tapZones::Action::Menu;
        const bool basicMenu =
                !seekOpen && !sheetOpen() && !readingToolOpen() && !bookmarkList.shown();
        // Page-turn tap zones only matter here for the panels that use them.
        if (basicMenu || !devicePreview || menuTap || appearanceEdit->panelOpen()
            || chapterGraph.shown() || lightPopup->isVisible()) {
            flashAfterMenu = true;
            dismissControls();
        }
        return;
    }
    const int retry = page->imageRetryAt(bodyPoint);
    if (retry >= 0) {
        if (!lifecycleHidden && !closing() && !exitPending() && !services.lifecycle.suspended()
            && !book->deviceTransition())
            session->retryImage(retry);
        return;
    }
    // Enabled links win when their text overlaps the bookmark shortcut.
    if (!annotation->mode() && point.y() >= page->topHeight()
        && point.y() < page->height() - page->bottomHeight() && checkLinks
        && openLink(bodyPoint, true, sourceTime))
        return;
    if (features::enabled(preferences, features::Bookmarks) && bookmarks->available()
        && page->bookmarkCorner().contains(point)) {
        toggleBookmark();
        return;
    }
    if ((page->headerTextRect().contains(point) || page->footerTextRect().contains(point))
        && preferences.value(appearance::tapHeaderFooterKey).toBool()) {
        page->setStripTextHidden(!page->stripTextHidden());
        return;
    }
    const auto menuTap = pageNavigation::menuTap(pageNavigation::menuGesture(preferences));
    // The centered title opens the menu in every tap-zone layout.
    if ((!devicePreview || tapZones::inMenuSwipeZone(x)) && point.y() < page->topHeight()) {
        openMenu();
        return;
    }
    const auto action = tapZones::action(layout, x, y, menuTap);
    if (action == tapZones::Action::Menu) {
        openMenu();
        return;
    }
    if (!pageNavigation::taps(pageNavigation::mode(preferences, services.hardware.pageButtons()))) {
        return;
    }
    const int direction = action == tapZones::Action::Previous ? -1 : 1;
    const bool reverse = layout == tapZones::Layout::LeftRight
            && session->state().value("page_progression_rtl").toBool();
    turnPage(reverse ? -direction : direction, sourceTime);
}

void Reader::showFontPicker()
{
    if (!appearanceEdit->panelOpen() || panels->currentIndex() != 0)
        return;
    const auto *settings = appearanceEdit->current();
    diagnostic("font-picker-open", {}, false);
    QVector<Choice> items{ { strings::get("reader.publisher_fonts"), QString(), "fontChoice0",
                             strings::get("reader.recommended_fonts") } };
    pickerNativeFamilies = services.display.fontFamilies();
    const auto state = settings->state();
    auto defaultFace = preferences.value("default_font_face").toString(kobalt::defaultFontFace);
    auto fonts = settings->fontCatalog();
    // The publisher row's sample uses Libron.
    for (const auto &font : fonts)
        if (font.family == QLatin1String("Libron"))
            items[0].fontFiles = font.files;
    for (int row = fonts.size() - 1; row >= 0; --row) {
        const auto &font = fonts[row];
        if ((font.origin == FontOrigin::BuiltIn
             && !pickerNativeFamilies.contains(font.family, Qt::CaseInsensitive))
            || (font.origin == FontOrigin::Interface && internationalSupplementalFont(font.family)
                && font.family != settings->fontFace() && font.family != defaultFace))
            fonts.removeAt(row);
    }
    fonts = orderedReadingFonts(std::move(fonts), { settings->fontFace(), defaultFace });
    const bool sideloadedFirst = preferences.value("sideloaded_fonts_first").toBool();
    sortFontSections(fonts, sideloadedFirst);
    for (const auto &font : fonts) {
        const QString section = fontSectionLabel(fontSection(font));
        items.append({ fontDisplayName(font.family), font.family,
                       QString("fontChoice%1").arg(items.size()), section });
        items.last().fontFiles = font.files;
    }
    const int personalCount = sideloadedFirst
            ? std::count_if(
                      fonts.cbegin(), fonts.cend(),
                      [](const ReadingFont &font) { return font.origin == FontOrigin::Sideloaded; })
            : 0;
    std::rotate(items.begin(), items.begin() + 1, items.begin() + personalCount + 1);
    int defaultIndex = -1;
    for (int i = 0; i < items.size(); ++i)
        if (items[i].value == defaultFace)
            defaultIndex = i;
    if (defaultIndex < 0 && !settings->fontFaces().contains(defaultFace)) {
        defaultFace = kobalt::defaultFontFace;
        defaultIndex = personalCount + 1;
    }
    const int embedded = state.value("embedded_font_count").toInt();
    auto serifFallback = state.value("serif_font_face").toString();
    if (serifFallback.isEmpty())
        serifFallback = kobalt::defaultFontFace;
    items[personalCount].detail = embedded > 0
            ? (embedded == 1 ? strings::get("reader.one_embedded_font")
                             : strings::get("reader.embedded_fonts").arg(embedded))
            : strings::get("reader.no_embedded_fonts") + '\n'
                    + strings::get("reader.uses_default_font").arg(fontDisplayName(serifFallback));
    if (defaultIndex >= 0 && defaultIndex < items.size()) {
        auto &detail = items[defaultIndex].detail;
        if (!detail.isEmpty())
            detail += '\n';
        detail += strings::get("reader.default_font");
    }
    Choice slot{ QStringLiteral("Aa"), defaultFace, "fontDefaultSlot",
                 strings::get("reader.recommended_fonts") };
    slot.detail = strings::get("reader.set_default_font");
    slot.placeholder = true;
    // The Publisher fonts row samples Libron to fit its two-line caption.
    // Without this registration the sample can measure a fallback face.
    registerPickerFonts(QString::fromLatin1(kobalt::defaultFontFace));
    if (!services.display.phoneLayout) {
        // Registration reads only metadata. The slot's Aa loads its face when drawn.
        registerPickerFonts(defaultFace);
        items.append(slot);
    }
    choices->defaultRequested = [this](const QString &face, bool instructions) {
        showFontDefaultDialog(face, instructions);
    };
    choices->selected = [this](const QString &face) {
        const auto *current = appearanceEdit->current();
        if (!appearanceEdit->queued() && face == current->fontFace())
            return;
        diagnostic("font-preview-request", {}, false);
        appearanceEdit->mutate([this, face](ReaderSession &preview) {
            if (preview.style(preview.fontSize(), preview.spacing(), face, preview.margin()))
                choices->selectValue(face);
        });
    };
    choosingTypography = true;
    const int bottom = navigation ? navigation->contentBottom(size()) : height();
    const int pickerHeight = qMin(choices->fontPanelHeight(),
                                  bottom - (navigation ? navigation->toolbarHeight() : 0));
    choices->setDropdownGeometry(QRect(0, bottom - pickerHeight, width(), pickerHeight));
    choices->showChoices(strings::get("reader.font"), std::move(items), settings->fontFace(),
                         ChoiceScreen::Mode::Fonts);
    refresh();
}

} // namespace kobalt::reader
