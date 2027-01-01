#include "ui/dialogs/action_menu.h"
#include "ui/style/look.h"
#include "reading/header_footer.h"
#include "settings/preferences.h"
#include "app/reader/settings/sleep_editor.h"
#include "app/reader/settings/sleep_gallery.h"
#include "render/page_content.h"
#include "ui/controls/buttons/button.h"
#include "ui/input/hover.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/controls/paging.h"
#include "ui/controls/panel.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "reader_p.h"
#include "support/qt_compat.h"
#include "support/percentage_text.h"
#include "ui/input/input.h"
#include "ui/style/fonts.h"
#include "app/reader/sleep/sleep_screen.h"
#include "app/reader/settings/settings_panel.h"
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "platform/api/reader_root.h"
#include "reading/appearance_settings.h"
#include <QDateTime>
#include "settings/page_navigation.h"
#include "render/page_refresh_regions.h"
#include "support/diagnostics.h"
#include "ui/style/metrics.h"
#include "support/reading_density.h"
#include "ui/panel_timing.h"
#include <QApplication>
#include <QJsonArray>
#include <QFontInfo>
#include <QHideEvent>
#include <QResizeEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTextEdit>
#include <QScreen>
#include <QWindow>
#include <QShowEvent>
#include <QTime>
#include <QTouchEvent>
#include <utility>

namespace kobalt::reader {
namespace strings = kobalt::strings;
namespace metrics = kobalt::ui::metrics;
using kobalt::Choice;
using kobalt::platform::textRefresh;
using kobalt::ui::makeButton;

Reader::~Reader()
{
    detachBook();
}

void Reader::detachBook()
{
    // Member timers can send ChildRemoved after the lifecycle controller is gone.
    readerEventsEnabled = false;
    if (!book)
        return;
    // USB can retire a visible Library reader directly. QWidget hides it
    // too late for Reader::hideEvent to end the reading interval.
    if (services.lifecycle.readerVisible && isVisible())
        services.lifecycle.readerVisible(false, false);
    book->onPositionSaved({});
    textSizeRebuildPending = false;
    mainthread::AllowBlocking allow("closing reader");
    // QWidget hides children after Reader's members are destroyed. Stop child-owned
    // callbacks now; removing this Reader's own event filters does not stop them.
    if (appearancePreview)
        appearancePreview->followPanel(nullptr, {});
    if (general)
        general->disconnectReaderCallbacks();
    stylingSamples.cancel();
    hostLifecycle->finishWrites();
    flushDiagnostics(1000);
    // Member destruction can send events before QObject removes our filters.
    qApp->removeEventFilter(this);
    for (auto *widget : findChildren<QWidget *>())
        widget->removeEventFilter(this);
    // Qt drops these connections only in ~QObject, after the members, the book
    // among them, are gone. Hiding the window in ~QWidget can change the
    // application state and would call back into a half-destroyed reader.
    disconnect(qApp, nullptr, this, nullptr);
    disconnect(QGuiApplication::primaryScreen(), nullptr, this, nullptr);
    annotationExporter.reset();
    progressSync->cancel();
    progressSync->dismissEditors();
    progressSync->detachSettings();
    book->onEstimatesChanged({});
    session->printedLabelsChanged = {};
    if (choices.built())
        choices->printedLabel = {};
    navigationController->detachControls();
    session->renderProgressChanged = {};
    renderNoticeTimer.stop();
    session->cancelPendingTurn();
    session->turnBoundary = {};
    session->idle = {};
    page->cancelHold();
    lightGestures->detach();
    if (!parked)
        annotationOverlays.detach(annotation->menus);
    lightPopup->changed = {};
    // Only reusable controls with no remaining book callbacks go back to
    // the host. The rest leave with this window.
    if (navigation && pinnedBookmarks && services.display.preparedControls
        && services.display.preparedControls->holder
        && !services.display.preparedControls->toolbar.panel) {
        auto &prepared = *services.display.preparedControls;
        navigation->clearBook();
        navigation->moveTo(prepared.holder.get());
        prepared.holder->navigation = std::move(navigation);
        menuSession->setCountingPages(false, false);
        menuSession->clear();
        topControls->hide();
        topControls->setParent(prepared.holder.get());
        prepared.toolbar = toolbarComposition;
        prepared.pins = pinnedBookmarks;
        prepared.pins->hide();
        prepared.pins->clearBook();
        prepared.pins->setParent(prepared.holder.get());
        if (searchPanel.built() && !prepared.search) {
            prepared.search = searchPanel.built();
            navigationController->releaseSearch(*prepared.search);
            prepared.search->setParent(prepared.holder.get());
            searchPanel.reset();
        }
    }
    if (parked)
        tearDownOverlay(services.display.preparedControls.get());
    else {
        if (searchPanel.built())
            searchPanel->detach();
        delete lightPopup;
    }
    light.reset();
    presentation->clearSleepScreen();
    presentation->resumeBackground();
    presentation->inputResumed = {};
    kobalt::ui::setInterfaceFontFamily({});
    kobalt::ui::setInterfaceMonoFontFamily({});
    kobalt::ui::setHeaderFooterFontFamily({});
    kobalt::ui::setHeaderFooterAddedWeight(2);
}

std::shared_ptr<PreparedControls> Reader::park(QWidget *parent)
{
    if (!parent || !reusable.toolbar.panel || !readerEventsEnabled || rebuildingOverlay)
        return {};
    DiagnosticOperation timing("reader-window-move");
    setAttribute(Qt::WA_DeleteOnClose, false);
    hide();
    // The toolbar belongs to the next book too. Reset it off screen.
    if (!topControls->isHidden())
        hideControls(false);
    setParent(parent);
    parked = true;
    return services.display.preparedControls;
}

void Reader::releaseBook()
{
    if (!parked)
        return;
    DiagnosticOperation timing("reader-window-release");
    auto controls = services.display.preparedControls;
    detachBook();
    if (platform::readerRefreshWindow() == this)
        platform::setReaderRefreshWindow(nullptr);
    bookContext.reset();
    for (auto *timer : { &renderNoticeTimer, &resizeTimer, &rotationTimer,
                         &annotationOverlays.noticeTimer, &cachedCountShown }) {
        timer->stop();
        timer->disconnect(this);
        timer->setParent(nullptr);
    }

    hostLifecycle.reset();
    preferenceStore.reset();
    progressSync.reset();
    sleepSave.reset();
    annotation.reset();
    highlights.reset();
    bookmarks.reset();
    sleepController.reset();
    textPresets.reset();
    activityController.reset();
    dictionaryWords.reset();
    navigationController.reset();
    appearanceEdit.reset();
    lightGestures.reset();
    presentation.reset();
    // Every remaining child added by bind() belongs to this book, including
    // the reading page, clock and refresh hints. Only keep the original panels.
    delete layout();
    QList<QPointer<QObject>> discard;
    for (auto *child : children()) {
        auto *widget = qobject_cast<QWidget *>(child);
        if (!widget || !controls->stagedPanels.contains(widget))
            discard.append(child);
    }
    for (const auto &child : discard)
        delete child.data();

    book.reset();
    services = {};
    openingDiagnostics.reset();
    finished = {};
    reloadInterrupted = {};
    switchSavePrompt = {};
    recentBooks = {};
    cancelRecentBooks = {};
    removeRecentBook = {};
    openRecentBook = {};
    recentBookUnavailable = {};
    returnHome = {};
    homePositionPending = false;
    minuteTicked = {};
    static_cast<ReaderBookState &>(*this) = ReaderBookState{};
    // The host disables input while the closing book saves.
    setEnabled(true);
    parked = false;
    controls->staged = this;
    setObjectName("preparedReaderControls");
    diagnostic("reader-window-parked", { { "widgets", findChildren<QWidget *>().size() } }, false);
}

bool Reader::takesInput() const
{
    return !applicationQuitting && isVisible() && !lifecycleHidden && !closing() && !exitPending()
            && !services.lifecycle.suspended();
}

void Reader::checkpoint()
{
    preferenceStore->saveApplied();
    hostLifecycle->checkpoint();
}

void Reader::checkpointForBackground(std::function<void(bool)> done)
{
    homeSyncDue = true;
    // The writer keeps its order, so the checkpoint also waits for these.
    preferenceStore->saveApplied();
    hostLifecycle->checkpointForBackground(std::move(done));
}

void Reader::updateReadingMenuTime()
{
    // Hiding the whole window for sleep does not dismiss its menus.
    const bool menuOpen = (topControls && topControls->isVisibleTo(this))
            || (general && general->isVisibleTo(this));
    if (services.lifecycle.readerVisible && isVisible())
        services.lifecycle.readerVisible(true, !menuOpen);
    book->setReadingMenuPaused(
            menuOpen
            && preferenceCheckValue(preferences, PreferenceCheck::IgnoreInactiveReadingTime));
}

void Reader::observeReading()
{
    if (closing() || exitPending() || lifecycleHidden || !isVisible()
        || services.lifecycle.suspended()) {
        nativeReadingDeferred = false;
        if (!closing() && !exitPending() && services.lifecycle.suspended())
            book->sleepReading(preferences);
        else
            book->stopReading(exitPending() || closing());
        return;
    }
    // A cable transition can block Nickel while the page remains readable.
    nativeReadingDeferred = book->deviceTransition();
    const bool wasReading = book->readingActive();
    if (!nativeReadingDeferred)
        book->loadTodayReading();
    book->observeReading(!topControls->isVisible() && !settingsVisible() && !choices.shown()
                         && !(imageViewer.shown()) && !dictionaryPanel.shown()
                         && !searchPanel.shown() && !linksActive() && !appearanceEdit->panelOpen()
                         && !hasPositionDialog());
    if (clockTimer && book->readingActive() != wasReading) {
        startClock();
        updateMenuStatus();
    }
}

void Reader::prepareShutdown(std::function<void()> finished, bool allowFailedSave)
{
    hostLifecycle->prepareShutdown(std::move(finished), allowFailedSave);
}

void Reader::prepareUsb(std::function<void()> finished, bool save)
{
    hostLifecycle->prepareUsb(std::move(finished), save);
}

void Reader::showShutdownNotice(bool restarting)
{
    if (!isVisible() || lifecycleHidden || closing() || services.lifecycle.suspended())
        return;
    if (shutdownNotice)
        shutdownNotice->deleteLater();
    shutdownNotice = new kobalt::ui::ModalOverlay(this);
    shutdownNotice->setObjectName("shutdownNotice");
    shutdownNotice->setDimmed(true);
    auto *card = shutdownNotice->card();
    card->title(strings::get(restarting ? "shutdown.restarting" : "shutdown.shutting_down"),
                "shutdownTitle");
    card->message(strings::get("shutdown.saving"), "shutdownMessage");
    shutdownNotice->setGeometry(rect());
    card->fitToWidth(
            qMin<int>(metrics::notice::cardWidth, width() - 2 * metrics::notice::sideClearance));
    shutdownNotice->centerCard();
    shutdownNotice->show();
    shutdownNotice->raise();
}

SleepController::State Reader::sleepState() const
{
    return { darkTheme, lifecycleHidden, statsUseWholeVolume() };
}

sleep::Snapshot Reader::powerScreenSnapshot()
{
    return sleepController->powerSnapshot(sleepState(), savingExit());
}

Qt::ScreenOrientation Reader::readingOrientation() const
{
    return services.display.rotatesReaderCanvas
            ? orientation->manual()
            : kobalt::shownOrientation(QGuiApplication::primaryScreen());
}

void Reader::sleepReader(bool externalScreenVisible)
{
    // The device is going to sleep; no tap can turn the page until it wakes.
    mainthread::AllowBlocking allow("sleep");
    cancelRotation();
    // A close of Settings that waited for a text size rebuild ends before the
    // sleep frame is taken. The rebuild waits for the wake.
    finishDeferredSettingsHide();
    const bool viewingImage = imageViewer.shown();
    const bool viewerHasImage = viewingImage && imageViewer->hasImage();
    if (viewingImage)
        imageViewer->closeImage(false); // The sleep frame will clear the image.
    book->retryFailedReadingSave();
    preferenceStore->saveApplied();
    if (orientation) {
        orientation->freeze();
    }
    if (pageScrubber)
        pageScrubber->cancel();
    if (lifecycleHidden || closing())
        return;
    // Nickel may request its automatic reconnect before wakeReader shows us.
    wifiHeldBeforeSleep = isVisible() && !exitPending() && wifiPowerSaverApplies();
    // Sleep takes over the save. Its eventual reply must not resume the old Exit on wake.
    const auto sleepRequest = sleepSave->begin();
    dismissRecentBooks();
    if (cancelRecentBooks)
        cancelRecentBooks();
    hostLifecycle->cancelExit(BookLifecycleController::Cancellation::Sleep);
    const bool color = hasColorDisplay();
    if (externalScreenVisible)
        sleepNeedsImageCleanup = true;
    else if (viewingImage)
        sleepNeedsImageCleanup = viewerHasImage;
    else if ((sleepGallery && sleepGallery->isVisible())
             || (sleepEditor && sleepEditor->isVisible()) || activityController->isOpen())
        sleepNeedsImageCleanup = sleepViewNeedsImageCleanup(*this, color);
    else
        sleepNeedsImageCleanup = page->needsImageCleanup(color);
    session->cancelPendingTurn();
    book->sleepReading(preferences);
    sleepController->compose(sleepState(), *this, services.hardware.battery);
    services.display.cancelAnimation();
    page->animationDirection = 0;
    platform::cancelRefreshAnimation(this);
    appearanceEdit->clearContinuation();
    lifecycleHidden = true;
    clockTimer->stop();
    if (statusTimer)
        statusTimer->stop();
    if (!sleepSave->save(sleepRequest, [this] {
            return SleepSaveRecovery::Context{ !closing() && lifecycleHidden,
                                               !appearanceEdit->panelOpen() && !importingProgress
                                                       && !syncDialog,
                                               statsUseWholeVolume() };
        }))
        return;
    hostLifecycle->checkpointForSleep();
    flushDiagnostics(1000);
    closeSearch();
    endLookup();
    progressSync->dismissForSleep();
    refreshRenderNotice();
    if (syncDialog)
        syncDialog->hide();
    if (finishDialog)
        finishDialog->hide();
    // The power saver turns Wi-Fi off once the sleep sync has ended.
    progressSync->flushForSleep([this] { saveWifiPowerAtSleep(); });
    // Keep the page on screen until Nickel's sleep view replaces it, as in
    // Nickel's own reader. sleepViewReady() submits that view.
}

void Reader::prepareWake()
{
    if (lifecycleHidden && !isVisible())
        presentation->pauseBackground(true);
}

void Reader::cancelWake()
{
    wifiHeldBeforeSleep = false;
    if (lifecycleHidden && !isVisible())
        presentation->resumeBackground();
}

void Reader::sleepViewReady()
{
    // As a page of another window, the reader stays in its page while that
    // window covers it with its sleep view.
    if (!lifecycleHidden || (isWindow() ? !isVisible() : isHidden()))
        return;
    const bool presented = sleepController->present(sleepNeedsImageCleanup);
    if (!presented && sleepController->privateScreen())
        return;
    // Hiding a top-level window immediately submits the backing store
    // underneath it. Paint Nickel's sleep view first, or that store still
    // contains the library. Do not pump unrelated events during handoff.
    platform::setPreparingHandoff(this, true);
    presentation->resumeAndRepaintBackground();
    platform::setPreparingHandoff(this, false);
    // Custom frames request their own waveform; Nickel's stock view keeps
    // the full-screen handoff refresh.
    platform::setSleepCleanPending(this, !presented);
    platform::setSleepHandoff(this, true);
    presentation->hideReader(this);
    platform::setSleepHandoff(this, false);
}

void Reader::wakeReader()
{
    homePositionPending = false;
    wifiHeldBeforeSleep = false;
    sleepController->removePrivateFrame();
    cancelWifiPowerAtSleep();
    progressSync->beginWake();
    sleepController->clearImage();
    platform::setSleepCleanPending(this, false);
    const bool menuStayedVisible = lifecycleHidden && topControls->isVisible();
    if (lifecycleHidden) {
        sleepController->resetStatus();
        displayedMinute = {};
        sleepSave->wake();
    }
    lifecycleHidden = false;
    if (!closing() && !exitPending())
        session->pauseHybridTurnPreparation(false);
    sleepController->prepareWakeImages();
    QTimer::singleShot(0, bookContext.get(), [this] { progressSync->synchronize(); });
    if (finishDialog)
        finishDialog->show();
    // Showing the reader's own window again flushes it before its widgets
    // repaint. Hold that flush back until the repaint below. A reader that is
    // a page of another window is shown by that window, which may already
    // have done so: its next flush must reach the screen.
    if (isWindow())
        platform::setPreparingWake(this, true);
    if (orientation) {
        orientation->start(kobalt::shownOrientation(QGuiApplication::primaryScreen()));
    }
    presentation->showReader(this, true);
    // A wake before the native sleep handoff did not hide and reshow the toolbar.
    if (menuStayedVisible)
        updateMenuStatus(true);
    book->invalidateProgress();
    startClock();
    refresh();
    QTimer::singleShot(0, bookContext.get(), [this] {
        for (auto *widget : findChildren<QWidget *>())
            QCoreApplication::sendPostedEvents(widget, QEvent::UpdateLater);
        QCoreApplication::sendPostedEvents(this, QEvent::UpdateLater);
        // Qt posts the frame request to the top-level window.
        QCoreApplication::sendPostedEvents(window(), QEvent::UpdateRequest);
        platform::setPreparingWake(this, false);
        if (!lifecycleHidden && isVisible()) {
            repaint();
            book->requestBookmark();
        }
    });
}

void Reader::progressTick()
{
    if (closing() || savingExit() || hostLifecycle->progressBlocked())
        return;
    if (services.lifecycle.suspended() || book->deviceTransition() || !isVisible()) {
        if (syncDialog)
            syncDialog->hide();
        return;
    }
    if (importingProgress)
        return;
    if (nativeReadingDeferred)
        observeReading();
    if (progressBlocked()) {
        if (syncDialog)
            syncDialog->hide();
        progressCheckDeferred = true;
        return;
    }
    progressCheckDeferred = false;
    book->pollProgress();
    showProgressChoice();
}

OverlayManager::Inventory Reader::overlayInventory() const
{
    using Role = OverlayManager::Role;
    using Removal = OverlayManager::Removal;
    auto *bookmarkPanel = bookmarkList.built();

    // Popups are raised from bottom to top. Removal groups keep dialogs
    // ahead of their panels even when a panel sits lower in the stack.
    OverlayManager::Inventory inventory;
    inventory.add({
            { imageViewer.built(), Role::Popup, Removal::Reading },
    });
    annotationOverlays.addSelection(inventory);
    inventory.add({
            { recentPanel, Role::Popup, Removal::Controls },
            { recentPanel ? recentPanel->confirmation() : nullptr, Role::Popup, Removal::Controls },
            { headerFooterView, Role::Popup, Removal::Controls },
            { fieldChooser, Role::Popup, Removal::Fields },
            { choices.built() ? choices->listPopup() : nullptr, Role::Popup, Removal::Retained },
            { chapterActions, Role::Popup, Removal::Actions },
            { busyNotice, Role::BusyNotice, Removal::Reading },
            { brightnessNotice, Role::PassiveNotice, Removal::Reading },
    });
    annotationOverlays.addNotice(inventory);
    inventory.add({
            { fontDefaultDialog, Role::Popup, Removal::Dialogs },
            { textSizeDialog, Role::Popup, Removal::Dialogs },
            { swipeLimitsDialog, Role::Popup, Removal::Dialogs },
            { swipeLimitsDialog ? swipeLimitsDialog->keypadDialog() : nullptr, Role::Popup,
              Removal::Retained },
            { settingsSheet, Role::Popup, Removal::Sheet },
    });
    progressSync->addEditorOverlay(inventory);
    annotationOverlays.addPins(inventory, bookmarkPanel);
    progressSync->addBookPrompt(inventory);
    navigationController->addLinkOverlay(inventory);
    inventory.add({
            { debugDialog, Role::Popup, Removal::Dialogs },
            { debugExitDialog, Role::Control, Removal::Dialogs },
            { syncDialog, Role::BookPrompt, Removal::Retained },
            { finishDialog, Role::BookPrompt, Removal::Retained },
            { refreshPopup, Role::Popup, Removal::Dialogs },
            { wordScopePopup, Role::Popup, Removal::Dialogs },
            { sleepPopup, Role::Popup, Removal::Dialogs },
            { sleepGallery, Role::Panel, Removal::Dialogs },
            { sleepEditor, Role::Panel, Removal::Dialogs },
            { greetingEditor, Role::Panel, Removal::Dialogs },
    });
    textPresets->addOverlays(inventory);
    inventory.add({
            { pageNavigationPopup, Role::Popup, Removal::Dialogs },
            { tapZonesPopup, Role::Popup, Removal::Dialogs },
            { menuGesturePopup, Role::Popup, Removal::Actions },
            { longPressPopup, Role::Popup, Removal::Dialogs },
            { chapterGroupsPopup, Role::Popup, Removal::Interactions },
            { menuViewPopup, Role::Popup, Removal::Dialogs },
            { tappableLinksPopup, Role::Popup, Removal::Dialogs },
            { footnoteDetectionPopup, Role::Popup, Removal::Dialogs },
            { annotationInteractionPopup, Role::Popup, Removal::Interactions },
    });
    annotationOverlays.addActions(inventory, annotationExporter.get());
    inventory.add({
            { customReplaceDialog, Role::Popup, Removal::Actions },
            { annotationErrorDialog, Role::Popup, Removal::Actions },
            { formattingWarningDialog, Role::Popup, Removal::Warnings },
            { memoryLimitWarningDialog, Role::Popup, Removal::Warnings },
            { settingsWriteErrorDialog, Role::Popup, Removal::Actions },
    });
    activityController->addOverlays(inventory);
    inventory.add({
            { general, Role::Control, Removal::Panels },
            { acknowledgments, Role::Panel, Removal::Panels },
            { appearancePreview, Role::Control, Removal::Controls },
            { linkDiscovery, Role::Control, Removal::Controls },
            { menu, Role::Control, Removal::Controls },
            { topControls, Role::Control, Removal::Controls },
    });
    navigationController->addControls(inventory);
    inventory.add({
            { lightPopup, Role::Panel, Removal::Controls },
            { chapterGraph.built(), Role::Panel, Removal::Controls },
            { choices.built(), Role::Panel, Removal::Controls },
            { pinnedBookmarks, Role::Control, Removal::Controls },
            { bookmarkPanel, Role::Panel, Removal::Controls },
    });
    dictionaryWords->addFeedback(inventory);
    inventory.add({
            { closeSaveError, Role::BookPrompt, Removal::Retained },
            { shutdownNotice, Role::Popup, Removal::Retained },
    });
    dictionaryWords->addPanel(inventory);
    navigationController->addPanels(inventory);
    return inventory;
}

bool Reader::event(QEvent *event)
{
    if (!readerEventsEnabled)
        return QWidget::event(event);
    // Qt can already be delivering a batch of posted events when input
    // queues a command. Apply it before this window starts a queued paint.
    if (lightGestures && event->type() == LightGestureController::commandEventType()) {
        lightGestures->dispatch();
        return true;
    }
    // A dialog deleted while visible can go straight to ChildRemoved without Hide.
    if (event->type() == QEvent::ChildRemoved && isVisible() && textSizeRebuildPending && !closing()
        && !rebuildingOverlay)
        queueTextSizeRebuild();
    if (event->type() == QEvent::UpdateRequest)
        prepareFrame();
    return QWidget::event(event);
}

// Qt posts each frame request to the top-level window. The reader is that
// window, or a page inside it, such as a page of Nickel's view stack. Its
// refresh hints for the frame must be set before the window paints.
void Reader::prepareFrame()
{
    if (lightGestures)
        lightGestures->dispatch();
    if (isVisible()) {
        platform::setNavigationDismissal(this, false);
        if (flashAfterZenSwitch && !settingsVisible() && !appearanceEdit->applying()) {
            flashAfterZenSwitch = false;
            requestFlash("zen-mode");
        }
        // Opening just the bars leaves the picture underneath unchanged.
        // Check before Zen views reuse the opening hint to group their updates.
        const bool openingBars = platform::controlsRefresh(this).opening && topControls->isVisible()
                && !seekOpen && !platform::isPageTurnRefresh(this);
        // In Zen mode, Chapters and Bookmarks cover the page beside the bottom
        // group, and Settings returns to a menu of separate groups. The
        // display would refresh those disjoint parts one by one. Opening the
        // views and returning from Settings use one screen update instead, as
        // opening the menu does.
        const bool zen = zenMode() && topControls->isVisible();
        const bool zenSettings = zen && settingsVisible();
        const bool zenView = zen && !zenSettings
                && (bookmarkList.shown() || (choices.shown() && !choosingTypography));
        if ((zenView && !zenViewPainted) || (zen && zenSettingsPainted && !zenSettings))
            platform::setControlsOpening(this, true);
        zenViewPainted = zenView;
        zenSettingsPainted = zenSettings;
        const bool panelVisible = navigation && navigation->isVisible() && topControls->isVisible()
                && navigationActive >= 0;
        // Compare completed frames, not the action that requested a close.
        // Appearance edits keep their panel until the asynchronous apply ends.
        const bool panelClosed = navigationPanelPainted && !panelVisible;
        navigationPanelPainted = panelVisible;
        if (panelClosed) {
            const bool overlayVisible = overlays.popupVisible();
            const bool dismissed = navigation && navigation->isVisible() && topControls->isVisible()
                    && !sheetOpen() && !readingToolOpen() && !bookmarkList.shown() && !seekOpen
                    && !session->busy() && !closeSaveError && !services.lifecycle.suspended()
                    && !overlayVisible;
            platform::setNavigationDismissal(this, dismissed);
            platform::setNavigationDismissalPlain(this, pageTextOnly(page->image));
        }
        // Later paints can expose the picture again. Keep those partial
        // updates restricted to text pages.
        platform::setPlainControls(this,
                                   !sheetOpen() && !readingToolOpen() && !bookmarkList.shown()
                                           && !busyNotice->isVisible() && !hasPositionDialog()
                                           && !hasWarningOrErrorDialog() && !closeSaveError
                                           && !services.lifecycle.suspended()
                                           && (openingBars || pageTextOnly(page->image)));
        // These panels hold text and line controls. Changes inside them can
        // use a partial refresh; showing the whole panel keeps its policy.
        QWidget *partialPanel = nullptr;
        if (lightPopup->isVisible()) {
            partialPanel = lightPopup;
        } else if (appearanceEdit->panelOpen() && menu->isVisible() && !busyNotice->isVisible()
                   && !choices.shown()) {
            partialPanel = menu;
        }
        QRect partialControls = partialPanel
                ? QRect(partialPanel->mapTo(this, QPoint()), partialPanel->size())
                : QRect();
        // A margin change redraws the preview above the panel without a flash.
        if (partialPanel == menu && appearancePreview && appearancePreview->isVisible())
            partialControls |= appearancePreview->geometry();
        platform::setPartialControls(this, partialControls);
    }
}

// Page keys go to the application, not to a widget. The reader takes them
// while it is the active modal window, or, as a page inside another window,
// such as Nickel's, while no modal window is open and no dialog of that
// window lies over the page.
bool Reader::takesPageKeys() const
{
    const auto *modal = QApplication::activeModalWidget();
    return modal == this || (!isWindow() && !modal && !platform::coveredInWindow(this));
}

QWidget *Reader::imageInputTarget() const
{
    // A settings error and an update offer can arrive in either order. Qt
    // moves a raised widget to the end of its parent's list of children.
    const auto &stack = children();
    for (int i = stack.size() - 1; i >= 0 && stack[i] != imageViewer.built(); --i) {
        auto *modal = dynamic_cast<ui::ModalOverlay *>(stack[i]);
        if (modal && modal->isVisible() && modal->inputBarrier())
            return modal;
    }
    return imageViewer.built();
}

bool Reader::eventFilter(QObject *watched, QEvent *event)
{
    // The overlay's pointers are being replaced; see rebuildOverlay().
    if (!readerEventsEnabled || rebuildingOverlay)
        return false;
    const auto type = event->type();
    if (type == QEvent::Show && watched->parent() == this && reusable.toolbar.panel)
        shownPanels.insert(watched);
    if (type == QEvent::UpdateRequest && watched != this && watched == window())
        prepareFrame();
    // This filter sees every event in the application. Leave at once for the
    // frequent types it never handles. A new branch for one of these types
    // must remove it from this list.
    switch (type) {
    case QEvent::Timer:
    case QEvent::MetaCall:
    case QEvent::SockAct:
    case QEvent::UpdateRequest:
    case QEvent::UpdateLater:
    case QEvent::DeferredDelete:
    case QEvent::LayoutRequest:
    case QEvent::ChildAdded:
    case QEvent::ChildPolished:
    case QEvent::ChildRemoved:
        return false;
    default:
        break;
    }
    const bool controlInput = type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease
            || type == QEvent::MouseButtonDblClick || type == QEvent::MouseMove
            || type == QEvent::TouchBegin || type == QEvent::TouchUpdate || type == QEvent::TouchEnd
            || type == QEvent::KeyPress || type == QEvent::KeyRelease || type == QEvent::Shortcut;
    if (applicationQuitting
        && (controlInput || type == QEvent::Wheel || type == QEvent::InputMethod)) {
        auto *target = qobject_cast<QWidget *>(watched);
        if (!target || (target != this && !isAncestorOf(target)))
            return false;
        event->accept();
        return true;
    }
    if (type == QEvent::TouchBegin || type == QEvent::TouchUpdate
        || type == QEvent::MouseButtonPress || type == QEvent::KeyPress)
        kobalt::diagnosticInput();
    // Check the cheap event type before the diagnostics state; this filter
    // sees every event in the application.
    if ((type == QEvent::TouchBegin || type == QEvent::TouchEnd || type == QEvent::TouchCancel
         || type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease
         || type == QEvent::KeyPress || type == QEvent::KeyRelease)
        && kobalt::diagnosticsActive()) {
        const bool input = type != QEvent::TouchCancel;
        kobalt::diagnostic("input-event",
                           { { "type", int(type) },
                             { "source_ms",
                               input ? double(static_cast<QInputEvent *>(event)->timestamp()) : 0 },
                             { "spontaneous", event->spontaneous() } },
                           false);
    }
    // Widgets that forward a press, such as a canvas, send a copy without the
    // input's time. Keep the time of the press the platform delivered.
    if ((type == QEvent::TouchBegin || type == QEvent::MouseButtonPress || type == QEvent::KeyPress)
        && event->spontaneous())
        lastPressTime = quint32(static_cast<QInputEvent *>(event)->timestamp());
    if (type == QEvent::MouseButtonPress || type == QEvent::TouchBegin || type == QEvent::KeyPress
        || (type == QEvent::Hide && choices.is(watched)))
        ++chapterActionRequest;
    // A modal can outlive the Settings save and close without a reader refresh.
    if (type == QEvent::Hide && textSizeRebuildPending && watched->parent() == this)
        queueTextSizeRebuild();
    if (bookmarkList.is(watched) && type == QEvent::Hide) {
        annotationOverlays.closeActions();
        // Bookmarks reopen on their list, not on a word.
        dictionaryWords->closeWordPages();
    }
    if ((type == QEvent::ShowToParent || type == QEvent::HideToParent)
        && (watched == topControls || watched == general)) {
        updateReadingMenuTime();
    }
    // A show event arrives before the first paint of the shown control.
    if (controlsStale && type == QEvent::Show
        && (watched == topControls || watched == menu || watched == general || choices.is(watched)
            || chapterGraph.is(watched)))
        syncStaleControls();
    if (type == QEvent::Show
        && (watched == topControls || watched == general || choices.is(watched)
            || dictionaryPanel.is(watched) || searchPanel.is(watched) || linkPanel.is(watched)
            || watched == navigationController->linkDialog() || watched == syncDialog
            || watched == progressSync->dialog() || watched == finishDialog)) {
        book->pauseLocalPace();
    }
    // The menu shows a clock and can show time left. Both rest while only the
    // page is visible and no field needs them.
    if (type == QEvent::Show && watched == topControls && clockTimer && isVisible()
        && !services.lifecycle.suspended()) {
        // A menu opened immediately can cover the entire reading page. Qt
        // then skips its paint. Chapters still needs the background counts.
        session->readerPresented();
        session->requestPagination();
        startClock();
        book->minuteTick();
        updateMenuStatus(true);
    }
    // The first Book status field can be selected under the menu, before
    // its timer exists. Check again when the panel uncovers the strips.
    if ((type == QEvent::Hide || type == QEvent::Show)
        && (watched == topControls || watched == general || dictionaryPanel.is(watched)
            || searchPanel.is(watched) || linkPanel.is(watched)
            || watched == navigationController->linkDialog())) {
        syncStatusTimer();
        if (type == QEvent::Hide && statusTimer && statusTimer->isActive()) {
            showChapterText();
            page->refreshContent();
        }
    }
    // The sheet and the chooser are built separately, on first use. Either
    // can exist without the other.
    if (watched == menu && type == QEvent::Hide) {
        if (fieldChooser)
            fieldChooser->hide();
        if (headerFooterView)
            headerFooterView->hide();
    }
    if ((watched == brightnessNotice || annotationOverlays.isNotice(watched)
         || dictionaryWords->isFeedback(watched))
        && type == QEvent::Hide && isVisible() && !lifecycleHidden && !closing() && !exitPending()
        && !services.lifecycle.suspended()) {
        requestFlash(watched == brightnessNotice                    ? "light-swipe"
                             : dictionaryWords->isFeedback(watched) ? "word-feedback"
                                                                    : "annotation-mode");
        page->update();
    }
    // Kobo screens have no hover. Qt still sends hover events when a touch
    // moves between widgets, and repaints any widget that tracks hover, which
    // refreshes unchanged pixels. No reader widget draws a hover state.
    if (ui::isHoverEvent(event)) {
        auto *target = qobject_cast<QWidget *>(watched);
        if (target && (target == this || isAncestorOf(target)))
            return true;
    }
    if (recentPanel && recentPanel->isVisible() && type == QEvent::KeyPress) {
        const auto key = static_cast<QKeyEvent *>(event)->key();
        if (key == Qt::Key_Back || key == Qt::Key_Escape) {
            if (recentPanel->confirmation())
                recentPanel->cancelRemoval();
            else
                dismissRecentBooks();
            event->accept();
            return true;
        }
    }
    if ((type == QEvent::KeyPress || type == QEvent::KeyRelease) && isVisible() && !lifecycleHidden
        && !services.lifecycle.suspended() && takesPageKeys()) {
        auto *key = static_cast<QKeyEvent *>(event);
        // Nickel also sends Left and Right when its on-screen cursor keys are tapped.
        auto *focus = QApplication::focusWidget();
        const bool cursorArrow = (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)
                && (qobject_cast<QLineEdit *>(focus) || qobject_cast<QTextEdit *>(focus));
        const int direction = cursorArrow ? 0 : services.hardware.pageButtonDirection(key);
        if (direction) {
            // Consume both events before a sheet's input barrier handles them.
            if (type == QEvent::KeyPress) {
                if (!closing() && !book->deviceTransition() && services.hardware.remoteKeyActivity)
                    services.hardware.remoteKeyActivity(this, key);
                if (!key->isAutoRepeat())
                    pageButton(direction, quint32(key->timestamp()), true, key->key());
            }
            event->accept();
            return true;
        }
    }
    if (controlInput
        && (!rotationTarget.isEmpty() || pendingJumpDismiss != PendingJumpDismiss::None)) {
        auto *target = qobject_cast<QWidget *>(watched);
        if (target && (target == this || isAncestorOf(target))) {
            // Moving focus to another row can release the first button
            // before the second press reaches this filter.
            if (pendingJumpButton)
                pendingJumpButton->setDown(true);
            event->accept();
            return true;
        }
    }
    if (controlInput && imageViewer.shown()) {
        auto *target = qobject_cast<QWidget *>(watched);
        auto *front = imageInputTarget();
        if (target && (target == this || isAncestorOf(target)) && target != front
            && !front->isAncestorOf(target)) {
            event->accept();
            return true;
        }
    }
    if (controlInput && isVisible() && chromeView()) {
        auto *target = qobject_cast<QWidget *>(watched);
        if (target && (target == this || isAncestorOf(target))) {
            // Only the sheet and any confirmation above it accept reader
            // input. Host controls such as Screenshot remain independent.
            if (!overlays.inVisiblePopup(target)) {
                event->accept();
                return true;
            }
        }
    }
    // Do not replace Settings under a new edit while the text size waits.
    if (textSizePanel == TextSizePanel::Keep
        && (type == QEvent::MouseButtonPress || type == QEvent::TouchBegin
            || type == QEvent::KeyPress)
        && general) {
        auto *target = qobject_cast<QWidget *>(watched);
        if (target && (target == general || general->isAncestorOf(target)))
            textSizePanel = TextSizePanel::None;
    }
    // While a panel's changes apply, its controls ignore input. Disabling
    // them instead would repaint the whole visible panel in disabled colors,
    // one more screen update before it closes.
    if (appearanceEdit->applying() && controlInput) {
        auto *target = qobject_cast<QWidget *>(watched);
        if (target
            && (target == menu || target == general || menu->isAncestorOf(target)
                || (general && general->isAncestorOf(target)))) {
            event->accept();
            return true;
        }
    }
    // Reflow temporarily blocks rotation without repainting its buttons in
    // disabled colors. Keep the selected orientation visible until it changes.
    auto *rotationButton = controlInput ? qobject_cast<QPushButton *>(watched) : nullptr;
    if (controlInput && rotationButton && appearancePanel
        && appearancePanel->isRotationControl(rotationButton) && rotationControlsBlocked()) {
        event->accept();
        return true;
    }
    if (watched == menu && type == QEvent::Paint) {
        appearanceEdit->scheduleWarm();
    }
    // Panels declare their placement through geometry. The reading status strip
    // owns its separator, including when an existing panel moves or closes.
    if (watched->parent() == this && dynamic_cast<ui::Panel *>(watched)
        && (type == QEvent::Show || type == QEvent::Hide || type == QEvent::Move
            || type == QEvent::Resize)
        && !statusBoundaryPending) {
        statusBoundaryPending = true;
        QTimer::singleShot(0, bookContext.get(), [this] {
            statusBoundaryPending = false;
            syncStatusBoundary();
        });
    }
    // Panels are raised as they open, and a panel created later starts
    // above older widgets. Either can cover a centred pop-up, so put the
    // visible pop-ups back on top whenever another child moves up.
    if ((type == QEvent::ZOrderChange || type == QEvent::Show) && watched->parent() == this)
        overlays.raisePopups(watched);
    const bool touch = type == QEvent::TouchBegin || type == QEvent::TouchUpdate
            || type == QEvent::TouchEnd || type == QEvent::TouchCancel;
    const bool mouse = type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick
            || type == QEvent::MouseMove || type == QEvent::MouseButtonRelease;
    if (!touch && !mouse)
        return QWidget::eventFilter(watched, event);
    bool &dismissing = touch ? dismissingFontTouch : dismissingFontMouse;
    const bool begin = type == QEvent::TouchBegin || type == QEvent::MouseButtonPress
            || type == QEvent::MouseButtonDblClick;
    if (begin) {
        dismissing = false;
        // Only a press on a widget of this window decides a dismissal. A reader
        // shown in a canvas, as on the Mac and Android, also sees the canvas's
        // own press. Its screen position does not match the embedded widgets'
        // mapToGlobal(), so it would close a pop-up that was pressed. The
        // position is mapped through the pressed widget for the same reason.
        auto *target = qobject_cast<QWidget *>(watched);
        const bool inWindow = target && (target == this || isAncestorOf(target));
        const auto pressPoint = [&](QPointF &point) {
            if (touch) {
                const auto points = kobalt::ui::touchPositions(static_cast<QTouchEvent *>(event));
                if (points.isEmpty())
                    return false;
                point = target->mapToGlobal(points.first().toPoint());
            } else
                point = target->mapToGlobal(
                        kobalt::ui::mousePosition(static_cast<QMouseEvent *>(event)).toPoint());
            return true;
        };
        if (inWindow && recentPanel && recentPanel->isVisible() && target != recentPanel
            && !recentPanel->isAncestorOf(target) && !overlays.inVisiblePopup(target)
            && target != navigation->recentButton()) {
            dismissRecentBooks();
            dismissing = true;
        } else if (inWindow && isVisible() && choosingTypography && choices.shown()
                   && !fontDefaultDialog) {
            QPointF point;
            if (!pressPoint(point))
                return QWidget::eventFilter(watched, event);
            const auto openingMenu = [&](const QPushButton *button) {
                return button->isVisible() && button->isEnabled()
                        && QRect(button->mapToGlobal(QPoint()), button->size())
                                   .contains(point.toPoint());
            };
            if (!openingMenu(toolbarComposition.settings)
                && !QRect(choices->mapToGlobal(QPoint()), choices->size())
                            .contains(point.toPoint())) {
                dismissing = true;
                choices.hideIfBuilt();
                refresh();
            }
        }
    }
    if (!dismissing)
        return QWidget::eventFilter(watched, event);
    // Let the host canvas release its mouse grab. Consume only the events
    // it forwards into this reader, as for the original press.
    auto *target = qobject_cast<QWidget *>(watched);
    if (!target || (target != this && !isAncestorOf(target)))
        return QWidget::eventFilter(watched, event);
    // Consume the whole gesture so an outside tap cannot also turn a page
    // or apply the draft through the button underneath the dropdown.
    if (type == QEvent::TouchEnd || type == QEvent::TouchCancel
        || type == QEvent::MouseButtonRelease)
        dismissing = false;
    event->accept();
    return true;
}

bool Reader::readyForPresentation() const
{
    const QSize viewport = bodySize();
    return isVisible() && updatesEnabled() && !resizePending && !session->busy()
            && !page->image.isNull() && page->image.size() == viewport
            && (session->resourceStats().value("pending_images").toInt() == 0
                || !session->error().isEmpty());
}

void Reader::setOpeningTiming(const QElapsedTimer &started, const QJsonObject &stages)
{
    openingStarted = started;
    // Showing starts when the host hands the window over, so the host's own
    // preparation of the screen counts as part of it.
    showing.start();
    for (auto it = stages.begin(); it != stages.end(); ++it)
        openingStages[it.key()] = it.value();
}

void Reader::reportShown()
{
    QJsonObject fields;
    if (kobalt::diagnosticsActive()) {
        fields = openingStages;
        fields["show_ms"] = showing.nsecsElapsed() / 1e6;
        // Count panels already attached when the first reading page paints.
        fields["panel_preparation"] = QStringLiteral("upfront");
        int attached = 0;
        for (auto *panel : std::initializer_list<QWidget *>{
                     dictionaryPanel.built(), linkPanel.built(), searchPanel.built(),
                     imageViewer.built(), chapterGraph.built(), choices.built(),
                     bookmarkList.built(), annotationOverlays.popover.built() })
            attached += panel != nullptr;
        fields["panels_built"] = attached;
        fields["widgets"] = findChildren<QWidget *>().size();
        if (openingStarted.isValid())
            fields["total_ms"] = openingStarted.nsecsElapsed() / 1e6;
    }
    if (session->bookPage() >= 0 && session->bookPages() > 0) {
        fields["book_page"] = session->bookPage() + 1;
        fields["book_pages"] = session->bookPages();
        fields["estimated"] = session->bookPagesEstimated();
    }
    kobalt::diagnostic("reader-shown", fields, false);
    openingDiagnostics.reset();
}

void Reader::locateText(const QString &text, std::function<void(QPoint)> found)
{
    auto settled = std::make_shared<bool>(false);
    BookGuard guard(this);
    session->search(text, [guard, text, found, settled](kobalt::SearchBatch batch) {
        if (!guard || *settled)
            return;
        // A hit inside a longer word, such as "set" in "reset", does not count.
        const auto joins = [](const QString &side, bool last) {
            return !side.isEmpty() && side.at(last ? side.size() - 1 : 0).isLetterOrNumber();
        };
        for (const auto &hit : batch.hits) {
            if (hit.text.compare(text, Qt::CaseInsensitive) != 0 || joins(hit.before, true)
                || joins(hit.after, false))
                continue;
            *settled = true;
            guard->session->cancelSearch();
            if (guard->session->state().contains("book_fraction")
                || hit.page != guard->session->page())
                guard->session->goTo(hit.start);
            guard->locateOnPage(hit, found, 0);
            return;
        }
        if (batch.done) {
            *settled = true;
            found({ -1, -1 });
        }
    });
}

// The turn to the hit's page renders first; its rectangles exist only then.
void Reader::locateOnPage(const kobalt::SearchHit &hit, std::function<void(QPoint)> found,
                          int attempt)
{
    if (session->busy()) {
        if (attempt >= 500) {
            found({ -1, -1 });
            return;
        }
        BookGuard guard(this);
        kobalt::qt::later(20, bookContext.get(), [guard, hit, found, attempt] {
            if (guard)
                guard->locateOnPage(hit, found, attempt + 1);
        });
        return;
    }
    BookGuard guard(this);
    session->rangeRects(hit.start, hit.end, [guard, found](QVector<QRect> rectangles) {
        if (!guard || rectangles.isEmpty())
            found({ -1, -1 });
        else
            found(rectangles.first().center() + QPoint(0, guard->page->topHeight()));
    });
}

void Reader::locateLink(const QString &label, std::function<void(QPoint)> found)
{
    findLink(session->pageLinks(), 0, label, std::move(found));
}

void Reader::findLink(QVector<kobalt::PageLink> links, int index, QString label,
                      std::function<void(QPoint)> found)
{
    if (index >= links.size()) {
        found({ -1, -1 });
        return;
    }
    const auto link = links.at(index);
    BookGuard guard(this);
    session->linkDetails(
            link.source, [guard, links, index, label, found, link](kobalt::LinkDetails details) {
                if (!guard)
                    return;
                if (details.label == label && !link.rectangles.isEmpty())
                    found(link.rectangles.first().center() + QPoint(0, guard->page->topHeight()));
                else
                    guard->findLink(links, index + 1, label, found);
            });
}

void Reader::showEvent(QShowEvent *event)
{
    if (!readerEventsEnabled)
        return QWidget::showEvent(event);
    if (services.lifecycle.readerVisible)
        updateReadingMenuTime();
    kobalt::diagnostic("reader-visible");
    // The first show ends the opening once the page has painted.
    if (!shownOnce) {
        shownOnce = true;
        // Clear the loading screen with the first page flush.
        requestFlash("book-open");
        if (services.hardware.brand == ReaderBrand::PocketBook)
            session->prepareFirstTurn();
        if (!showing.isValid())
            showing.start();
    }
    // Sleep can hide the window before its first paint. Watch again at the next show.
    if (!pagePainted) {
        kobalt::ui::afterNextPaint(page, [this] {
            if (std::exchange(pagePainted, true))
                return;
            reportShown();
            session->readerPresented();
            // The first page takes priority. Start the optional lookup after its paint.
            qt::later(0, bookContext.get(), [this] {
                if (recentBooksEnabled() && !recentPanel && canReload())
                    recentBooks(RecentBooksPanel::capacity(width()), {});
            });
            if (!recordedOpening)
                recordOpening();
            showStartupNotice();
            if (services.lifecycle.firstPagePainted) {
                services.lifecycle.firstPagePainted([guard = BookGuard(this)] {
                    if (guard)
                        guard->checkForAutomaticUpdate();
                });
            } else {
                checkForAutomaticUpdate();
            }
        });
    }
    // A modal window still lets Nickel repaint its library behind us.
    // Those background flushes can request GC16 over our reading page.
    presentation->pauseBackground();
    if (orientation) {
        const auto shown = kobalt::shownOrientation(QGuiApplication::primaryScreen());
        auto fields = orientation->settings();
        fields["shown_orientation"] = int(shown);
        fields["width"] = width();
        fields["height"] = height();
        kobalt::diagnostic("reader-orientation-show", fields, false);
        // Nickel can turn the screen after we start loading the book.
        orientation->reconcileShown(shown);
        orientation->start(shown);
        if (!services.display.systemRotation && !services.display.desktopUi) {
            orientation->prepareQuarterTurn = [guard = BookGuard(this)](auto turn) {
                if (guard)
                    guard->prepareRotation(guard->size().transposed(), std::move(turn));
                else
                    turn();
            };
        }
    }
    QWidget::showEvent(event);
    resizeText();
    observeReading();
    if (clockTimer)
        startClock();
    // The first refresh runs before the window is visible. Record the
    // opening once it is and its page has painted; a busy session retries from
    // its next refresh.
    if (!recordedOpening)
        QTimer::singleShot(0, bookContext.get(), [this] {
            if (!recordedOpening && pagePainted)
                recordOpening();
        });
}

void Reader::hideEvent(QHideEvent *event)
{
    if (!readerEventsEnabled)
        return QWidget::hideEvent(event);
    if (services.lifecycle.readerVisible)
        services.lifecycle.readerVisible(false, false);
    cancelRotation();
    if (imageViewer.shown())
        imageViewer->closeImage();
    if (clockTimer)
        clockTimer->stop();
    if (statusTimer)
        statusTimer->stop();
    if (pageScrubber)
        pageScrubber->cancel();
    renderNoticeTimer.stop();
    busyNotice->setDelayedProgress(false, 0, 0);
    session->cancelPendingTurn();
    book->stopReading(closing() || exitPending() || lifecycleHidden);
    appearanceEdit->clearContinuation();
    closeSearch();
    services.display.cancelAnimation();
    page->animationDirection = 0;
    platform::cancelRefreshAnimation(this);
    // A native browser temporarily covers the lookup. Keep the same word and
    // definition page ready for when its full-screen view closes.
    restoringBrowserLookup = platform::NativeBrowser::activeFor(this) && !dictionaryPanel.hidden();
    if (!restoringBrowserLookup)
        endLookup();
    kobalt::diagnostic("reader-hidden");
    if (light)
        lightPopup->hide();
    if (orientation) {
        orientation->prepareQuarterTurn = {};
        // Nickel can hide the parent page outside the explicit sleep handoff.
        orientation->stop(lifecycleHidden && !closing());
    }
    presentation->resumeBackground();
    resizeTimer.stop();
    page->setViewportTransition(false);
    resizePending = resizeDeferred = false;
    setUpdatesEnabled(true);
    QWidget::hideEvent(event);
}

kobalt::SafeArea Reader::safeArea(QSize screen) const
{
    return services.display.safeArea ? services.display.safeArea(screen.isEmpty() ? size() : screen)
                                     : kobalt::SafeArea{};
}

QSize Reader::bodySize(QSize screen) const
{
    if (screen.isEmpty())
        screen = size();
    const auto safe = safeArea(screen);
    const int strips = page->topHeight() + page->bottomHeight();
    return { screen.width(), qMax(1, screen.height() - safe.top - safe.bottom - strips) };
}

void Reader::prepareRotation(QSize target, std::function<void()> rotate)
{
    if (!isVisible() || closing() || lifecycleHidden || page->image.isNull() || target == size()) {
        const bool reversed = !rotationTarget.isEmpty();
        cancelRotation();
        rotate();
        if (reversed)
            resizeText();
        return;
    }
    // Lay out at the destination size before Qt replaces the backing store.
    // A quarter turn has a known size and need not wait for resize events to settle.
    resizeTimer.stop();
    resizePending = true;
    page->cancelHold();
    rotationTarget = target;
    pendingRotation = std::move(rotate);
    rotationTimer.start();
    if (orientation)
        orientation->setBlocked(true);
    resizeText(bodySize(target));
}

void Reader::presentRotation()
{
    rotationTimer.stop();
    if (!pendingRotation || lifecycleHidden || closing())
        return;
    // Applying the orientation normally delivers resizeEvent before returning.
    // A host can also decline the turn. Keep input usable at the actual size.
    BookGuard guard(this);
    auto rotate = std::exchange(pendingRotation, {});
    rotate();
    if (guard && !rotationTarget.isEmpty()) {
        cancelRotation();
        resizeText();
    }
}

void Reader::cancelRotation()
{
    rotationTimer.stop();
    pendingRotation = {};
    rotationTarget = {};
}

void Reader::paintEvent(QPaintEvent *event)
{
    ReaderWindow::paintEvent(event);
    if (!page || page->y() <= 0)
        return;
    QPainter painter(this);
    painter.fillRect(QRect(0, 0, width(), page->y()), palette().color(QPalette::Window));
    if (!page->bookmarked || lifecycleHidden || (topControls && topControls->isVisible())
        || settingsVisible() || (imageViewer.shown()))
        return;
    // The page stays below the camera band. Only the bookmark continues
    // through it, so its notch and the reading layout keep their positions.
    const auto ribbon = page->ribbonRect().translated(page->pos());
    painter.fillRect(QRect(ribbon.x(), 0, ribbon.width(), page->y()),
                     palette().color(QPalette::WindowText));
}

ReadingPage::ReflowLayout Reader::reflowLayout() const
{
    const auto *settings = appearanceEdit->current();
    const int columns = preferences.value("two_columns_landscape").toBool(false)
                    && bodySize().width() > bodySize().height()
            ? 2
            : 1;
    const int gap =
            qRound(settings->fontSize()
                   * preferences.value("column_spacing_percent").toInt(defaultColumnSpacingPercent)
                   / 100.0);
    const int limit = verticalMarginLimitPixels(bodySize().height(), settings->fontSize(),
                                                settings->spacing());
    return { settings->fontSize(), settings->spacing(),
             QMargins(settings->margin(), qMin(settings->topMargin(), limit), settings->margin(),
                      qMin(settings->bottomMargin(), limit)),
             columns, gap };
}

void Reader::resizeEvent(QResizeEvent *event)
{
    // Nickel can resize a hidden, prepared window while navigating Home.
    if (!readerEventsEnabled || !page)
        return;
    // Android can repeat the current size as the keyboard closes. Keep a hold
    // on the unchanged page. Explicit safe-area updates pass a null event.
    if (event && event->oldSize() == event->size())
        return;
    const bool prepared = rotationTarget == size();
    cancelRotation();
    // The host can restore portrait before it removes the landscape reader.
    // Cover the whole reader, including its header and footer, for that frame.
    if (closing() && (exitPaper || platform::handoffRefresh(this).preparingHandoff)) {
        if (!exitPaper)
            exitPaper = new ui::Panel(this);
        exitPaper->setGeometry(rect());
        exitPaper->show();
        return;
    }

    // Paper fills the cutout bands; the page and the menu bars stay inside them.
    const auto safe = safeArea();
    layout()->setContentsMargins(0, safe.top, 0, safe.bottom);
    layout()->activate();
    page->setCornerRadii(safe.top ? 0 : safe.cornerRadius, safe.bottom ? 0 : safe.cornerRadius);
    if (auto *panel = dictionaryPanel.built())
        panel->setSafeTop(safe.top);
    annotationFrame.clear();
    annotationOverlays.popover.hideIfBuilt();
    if (isVisible() && window()->windowHandle() && window()->windowHandle()->isExposed()
        && !page->image.isNull() && updatesEnabled()) {
        // Kobo Qt replaces the backing store when the screen turns. Keep
        // painting the current page until reflow finishes, or the new buffer
        // reaches the panel as black while the engine is busy.
        resizePending = true;
        const auto viewport = bodySize();
        kobalt::diagnostic("reader-resize-begin",
                           { { "width", width() },
                             { "height", height() },
                             { "viewport_width", viewport.width() },
                             { "viewport_height", viewport.height() },
                             { "main_busy", session->busy() },
                             { "preview_busy",
                               appearanceEdit->preview() && appearanceEdit->preview()->busy() },
                             { "updates_enabled", updatesEnabled() },
                             { "resize_pending", resizePending } });
    }
    lightPopup->hide();
    if (!restoringBrowserLookup)
        endLookup();
    updateAppearanceHeader();
    placeOverlays();
    if (isVisible() && !page->image.isNull() && bodySize() != page->image.size()
        && (!prepared || rotationControlsBlocked())) {
        resizePending = true;
        page->reflowLayout = reflowLayout();
        page->setViewportTransition(true);
        if (!prepared)
            resizeTimer.start();
        page->refreshContent();
    } else {
        resizeTimer.stop();
        resizeText();
    }
    syncNavigation();
}

void Reader::placeOverlays()
{
    const auto safe = safeArea();
    if (navigation) {
        navigation->setSafeArea(safe.top, safe.bottom);
        navigation->updateStatusLayout(size(), recentBooksEnabled());
    }
    annotationOverlays.resize(rect());
    topControls->setGeometry(0, 0, width(),
                             navigation ? navigation->toolbarHeight()
                                        : metrics::panel::toolbarHeight);
    fitAppearance();
    placePieces();
    fitSettings();
    if (sleepGallery)
        sleepGallery->setGeometry(general ? general->geometry() : rect());
    if (sleepEditor && sleepGallery)
        sleepEditor->setGeometry(sleepGallery->geometry());
    textPresets->placeGallery();
    // Full-screen views start below the camera band, as the menu does.
    const auto safeRect = rect().adjusted(0, safe.top, 0, -safe.bottom);
    if (acknowledgments)
        acknowledgments->setGeometry(safeRect);
    // Activity covers the same area as the All presets screen.
    if (activityController->isOpen())
        activityController->view()->setGeometry(readingPanelBounds());
    busyNotice->setGeometry(rect());
    busyNotice->card()->fitToWidth(
            qMin<int>(metrics::notice::cardWidth, width() - 2 * metrics::notice::sideClearance));
    busyNotice->centerCard();
    brightnessNotice->centerIn(size());
    dictionaryWords->placeFeedback(rect());
    if (syncDialog)
        syncDialog->setGeometry(rect());
    if (progressSync->dialog())
        progressSync->dialog()->setGeometry(rect());
    if (finishDialog)
        finishDialog->setGeometry(rect());
    if (closeSaveError)
        closeSaveError->setGeometry(rect());
}

void Reader::placePieces()
{
    const auto safe = safeArea();
    // Full-screen views start below the camera band, as the menu does.
    const auto safeRect = rect().adjusted(0, safe.top, 0, -safe.bottom);
    if (imageViewer.built())
        imageViewer->setGeometry(safeRect);
    if (chapterGraph.built()) {
        if (navigation)
            chapterGraph->setAvailableHeight(navigation->contentBottom(size())
                                             - navigation->toolbarHeight());
        chapterGraph->resize(width(), chapterGraph->height());
    }
    if (choices.built())
        choices->setGeometry(rect());
    if (searchPanel.built())
        searchPanel->setGeometry(safeRect);
    if (bookmarkList.built()) {
        const int bookmarkTop = navigation ? navigation->statusHeight() : 0;
        bookmarkList->setGeometry(0, bookmarkTop, width(),
                                  (navigation ? navigation->contentBottom(size()) : height())
                                          - bookmarkTop);
    }
}

bool Reader::canReload() const
{
    return hostLifecycle->canRequestExit();
}

void Reader::closeEvent(QCloseEvent *event)
{
    if (!readerEventsEnabled)
        return QWidget::closeEvent(event);
    // A host-owned save releases the window through its own completion.
    // A second close here would skip Retry and return the session twice.
    if (hostLifecycle->hostOwnsClose()) {
        event->ignore();
        return;
    }
    if (imageViewer.shown())
        imageViewer->closeImage();
    session->cancelPendingTurn();
    appearanceEdit->clearContinuation();
    closeSearch();
    dismissLookup();
    if (light)
        lightPopup->hide();
    if (!closing()) {
        event->ignore();
        if (!hostLifecycle->requestExit())
            return;
        if (cancelRecentBooks)
            cancelRecentBooks();
        if (appearanceEdit->panelOpen() || settingsVisible()
            || (topControls->isVisible() && !closingFromMenu))
            dismissControls();
        else if (topControls->isVisible()) {
            dismissRecentBooks();
            hideRevealedLinks();
            toolbarComposition.exitAction->setExitPending(true);
        }
        hostLifecycle->finishExit();
        return;
    }
    if (!hostLifecycle->discardingSaves() && sleepController->privateScreen()) {
        // The accepted close no longer takes input. Drain any earlier backdrop
        // write before handing the anonymous snapshot to the host.
        mainthread::AllowBlocking allow("closing reader");
        presentation->saveSleepScreen(sleepController->exitSnapshot());
    }
#ifdef KOBALT_SCENARIO_PLAYER
    if (!hostLifecycle->discardingSaves() && !sleepController->privateScreen()
        && services.diagnostics.sleepMode()) {
        QElapsedTimer sleepDispatch;
        sleepDispatch.start();
        presentation->saveSleepScreen(sleepController->exitSnapshot());
        hostLifecycle->recordSleepDispatch(sleepDispatch);
    }
#endif
    sleepController->releaseExitSnapshot();
    platform::setExitCleanPending(this, true);
    platform::setPreparingHandoff(this, true);
    // Restore orientation while Home is paused, then repaint its backing store
    // before making it visible.
    if (orientation) {
        orientation->stop();
    }
    presentation->resumeAndRepaintBackground();
    platform::setPreparingHandoff(this, false);
    hostLifecycle->handoff();
    session->updated = {};
    session->printedLabelsChanged = {};
    session->renderProgressChanged = {};
    session->turnBoundary = {};
    session->idle = {};
    renderNoticeTimer.stop();
    busyNotice->setDelayedProgress(false, 0, 0);
    if (debugExit == DebugExit::BooxRefresh && !hostLifecycle->discardingSaves())
        services.diagnostics.applyBooxRefresh();
    if (debugExit == DebugExit::EvictBook || debugExit == DebugExit::ClearCaches) {
        // Debug mode: nothing is kept for a quick return, and the engine
        // worker removes the cache before the host releases the book.
        session->evictDocumentCache(debugExit == DebugExit::ClearCaches,
                                    book->paths().documentCache(), book->paths().previews());
        if (finished)
            finished(nullptr);
    } else if (finished) {
        finished(session->retained());
    }
    QWidget::closeEvent(event);
}

bool Reader::rotationControlsBlocked() const
{
    return session->busy() || (appearanceEdit->edited() && appearanceEdit->preview()->busy());
}

void Reader::updateOrientationBlock()
{
    if (orientation)
        orientation->setBlocked(
                lifecycleHidden || services.lifecycle.suspended() || topControls->isVisible()
                || session->busy() || (imageViewer.shown()) || appearanceEdit->panelOpen()
                || hasPositionDialog() || hasWarningOrErrorDialog() || dictionaryPanel.shown()
                || searchPanel.shown() || linksActive() || dictionaryWords->lookupPending());
}

void Reader::closeSearch()
{
    clearPendingJump();
    navigationController->stopSearch();
    const bool searchOpen = searchPanel.shown();
    if (searchOpen)
        navigationController->clearSearchReturn();
    if (searchPanel.built()) {
        searchPanel->stop();
        searchPanel.hideIfBuilt();
    }
    if (searchOpen)
        topControls->hide();
    updateOrientationBlock();
    syncNavigation();
    // Search opened from the Zen menu clears the panel as it closes, also
    // without a jump. A pending cleanup must not wait for the next turn.
    // Without an open Search, as when Settings opens, the flag keeps its
    // meaning for the menu.
    if (searchOpen && std::exchange(flashAfterMenu, false)) {
        requestFlash("menu");
        page->update();
    }
}

void Reader::openSeek()
{
    if (!navigateAvailable())
        return;
    if (session->busy() || appearanceEdit->applying()) {
        return;
    }
    if (appearanceEdit->panelOpen() || settingsVisible()) {
        appearanceEdit->request(AppearanceDestination::Seek);
        if (settingsVisible()) {
            applySettings();
        } else {
            appearanceEdit->finishPreview();
        }
        return;
    }
    if (seekOpen) {
        if (pageNavigation::menuView(preferences) == pageNavigation::MenuView::Seek)
            return;
        seekOpen = false;
        pageScrubber->cancel();
        showControls();
        return;
    }
    choices.hideIfBuilt();
    lightPopup->hide();
    chapterGraph.hideIfBuilt();
    seekOpen = true;
    session->requestPagination(true);
    updateLinkReturn();
    showSeekPage();
}

void Reader::showSeekPage()
{
    if (!pageScrubber->isVisible() || !pageScrubber->isEnabled() || session->busy())
        return;
    if (session->adoptWholeBookForNavigation())
        pageScrubber->beginNavigation();
    else
        pageScrubber->showCurrentPage();
}

void Reader::openSearch(const QString &query, bool resume)
{
    session->cancelPendingTurn();
    if (!isVisible() || lifecycleHidden || closing() || services.lifecycle.suspended()
        || session->busy() || appearanceEdit->panelOpen() || appearanceEdit->applying())
        return;
    if (query.isEmpty())
        dismissLookup();
    else
        clearAnnotationDraft();
    const bool zenMenu = zenMode() && topControls->isVisible();
    navigationController->clearSearchReturn();
    dismissControls(false);
    // Keep the previous results' origin while a long lookup is still being edited.
    const auto &origin =
            navigationController->prepareSearch(searchPanel->fitsQuery(query) ? query : QString());
    searchPanel->setExcerptFont(bookFace());
    searchPanel->setChapters(session->chapters());
    const auto safe = safeArea();
    searchPanel->setGeometry(rect().adjusted(0, safe.top, 0, -safe.bottom));
    origin.applyTo(*searchPanel.built());
    searchPanel->open(query, resume);
    topControls->show();
    updateMenuStatus();
    syncNavigation();
    topControls->raise();
    searchPanel->raise();
    if (orientation)
        orientation->setBlocked(true);
    for (auto *widget : searchPanel->findChildren<QWidget *>())
        textRefresh(widget);
    textRefresh(searchPanel.built());
    // Search covers the page. The Zen menu's cleanup waits for the page
    // Search returns to.
    if (zenMenu)
        flashAfterMenu = true;
}

bool Reader::linksActive() const
{
    return navigationController->linksActive();
}

bool Reader::sheetOpen() const
{
    return appearanceEdit->panelOpen() || settingsVisible() || choices.shown();
}

bool Reader::hasWarningOrErrorDialog() const
{
    return annotationErrorDialog || formattingWarningDialog || memoryLimitWarningDialog
            || settingsWriteErrorDialog;
}

bool Reader::hasPositionDialog() const
{
    return syncDialog || progressSync->dialog() || finishDialog;
}

bool Reader::positionPromptOpen() const
{
    return hasPositionDialog() || hostLifecycle->savingForFinish();
}

bool Reader::readingToolOpen() const
{
    return chapterGraph.shown() || lightPopup->isVisible() || dictionaryPanel.shown()
            || searchPanel.shown() || acknowledgmentsVisible() || linksActive()
            || dictionaryWords->lookupPending();
}

void Reader::dismissLinks()
{
    if (navigationController->dismissLinks()) {
        requestFlash("footnote");
        page->update();
    }
}

void Reader::updateLinkReturn()
{
    if (!pageScrubber)
        return;
    // Cancelling reveal can restore the controls used by the Return action.
    if (revealingLinks)
        syncLinkDiscovery();
    linkReturnAvailable = navigationController->hasReturn() && !session->busy() && !lifecycleHidden
            && !closing() && !linksActive() && !dictionaryWords->lookupPending()
            && !settingsVisible() && !acknowledgmentsVisible() && !bookmarkList.shown()
            && !lightPopup->isVisible() && !hasPositionDialog() && topControls->isVisible()
            && !menu->isVisible() && (navigation || !chapterGraph.shown()) && !choices.shown()
            && !searchPanel.shown() && !dictionaryPanel.shown();
    syncNavigation();
}

bool Reader::openLink(QPoint point, bool direct, quint32 sourceTime)
{
    if (session->busy() || closing() || lifecycleHidden || services.lifecycle.suspended()
        || hasPositionDialog())
        return false;
    const auto mode =
            direct ? preferences.value("tappable_links").toString("footnotes") : QString("all");
    return navigationController->openLink(*page, point, mode, direct, sourceTime,
                                          preferences.value(appearance::moreFootnotesKey).toBool());
}

void Reader::presentLink(const LinkDetails &details, QRect bounds, ui::PanelTiming &timing)
{
    if (details.kind == kobalt::LinkKind::Passage) {
        goToPassage(details.target);
    } else if (!details.sectionStart.isEmpty()) {
        textRefresh(navigationController->offerSection(
                *this, [this, start = details.sectionStart] { goToPassage(start); }));
    } else if (details.kind == kobalt::LinkKind::Website) {
        textRefresh(navigationController->openWebsite(
                *this, details.target, [this] { return services.integrations.browserAvailable(); },
                [this](const QUrl &url) {
                    return !closing() && !lifecycleHidden && !services.lifecycle.suspended()
                            && services.integrations.openBrowser(url, this, BrowserMode::Modal);
                }));
    } else {
        linkPanel->setCardMode(ReadingCard::availableFor(size(), readingPpi.load()),
                               readingCardsExpanded());
        if (details.kind == kobalt::LinkKind::Footnote) {
            linkPanel->setTextStyle(bookFace(), settingsEdit.fonts.dictionaryFace,
                                    settingsEdit.fonts.dictionarySize,
                                    settingsEdit.fonts.alignment(), dictionaryWeight());
        }
        linkPanel->open(details, bounds.translated(page->mapTo(this, QPoint(0, page->topHeight()))),
                        readingCardArea());
        timing.finish(linkPanel.built());
        textRefresh(linkPanel.built());
    }
}

void Reader::goToPassage(const QString &target, bool pinnedShortcut, QAbstractButton *source,
                         const QString &noteReference)
{
    if (pendingJumpDismiss != PendingJumpDismiss::None)
        return;
    if (!navigationController->goToPassage(target, pinnedShortcut, noteReference))
        return;
    finishJump(false, source);
}

void Reader::clearPendingJump()
{
    pendingJumpDismiss = PendingJumpDismiss::None;
    if (pendingJumpButton) {
        pendingJumpButton->setDown(false);
        pendingJumpButton.clear();
    }
}

void Reader::finishJump(bool search, QAbstractButton *source)
{
    if (session->busy()) {
        clearPendingJump();
        pendingJumpDismiss = search ? PendingJumpDismiss::Search : PendingJumpDismiss::Controls;
        if (source) {
            pendingJumpButton = source;
            pendingJumpButton->setDown(true);
        }
        return;
    }
    clearPendingJump();
    if (search) {
        closeSearch();
    } else {
        dismissLookup();
        dismissControls();
    }
}

void Reader::completePendingJump()
{
    const auto pending = pendingJumpDismiss;
    clearPendingJump();
    if (pending == PendingJumpDismiss::Search) {
        if (searchPanel.built()) {
            searchPanel->stop();
            searchPanel.hideIfBuilt();
        }
        topControls->hide();
        updateOrientationBlock();
    } else if (pending == PendingJumpDismiss::Controls) {
        dismissLookup();
        hideControls(true);
    }
}

void Reader::dismissLookup(bool keepGesture)
{
    annotationOverlays.hideNotice();
    dismissLinks();
    restoringBrowserLookup = false;
    dictionaryWords->cancelVisit();
    if (keepGesture)
        page->invalidateHoldTarget();
    else
        page->cancelHold();
    lightGestures->hideNotice();
    page->mark({});
    if (dictionaryPanel.built()) {
        const bool wasVisible = dictionaryPanel.shown();
        dictionaryPanel->dismiss();
        if (wasVisible) {
            requestFlash("dictionary");
            page->update();
        }
    }
    updateOrientationBlock();
}

bool Reader::lookupUnderWay() const
{
    return !annotation->mode()
            && (annotation->gesturePending() || dictionaryWords->lookupPending());
}

void Reader::endLookup()
{
    // The selected word belongs to its dictionary. A selection without one, such
    // as a passage in highlight mode, stays.
    if (dictionaryPanel.shown() || dictionaryWords->lookupPending())
        dismissDictionary();
    else
        dismissLookup();
}

void Reader::dismissDictionary()
{
    if (annotation->mode())
        dismissLookup();
    else
        clearAnnotationDraft();
    updateLinkReturn();
}

QRect Reader::readingCardArea() const
{
    return page->geometry().adjusted(0, page->topHeight(), 0, -page->bottomHeight());
}

bool Reader::readingCardsExpanded() const
{
    return preferences.value("reading_cards_expanded").toBool();
}

void Reader::rememberReadingCardSize(bool expanded)
{
    const QString key = QStringLiteral("reading_cards_expanded");
    preferenceStore->persistApplied(qt::object({ { key, preferences.value(key) } }),
                                    qt::object({ { key, expanded } }));
    syncStatusBoundary();
    requestFlash("reading card resize");
}

void Reader::showDictionaryVisit(bool record)
{
    dictionaryPanel->setChoices(dictionaryWords->choices());
    dictionaryPanel->setBookFont(bookFace(), dictionaryWeight());
    dictionaryPanel->setCardMode(ReadingCard::availableFor(size(), readingPpi.load()),
                                 readingCardsExpanded());
    dictionaryWords->showVisit(lookupBounds, readingCardArea(), lookupVertical, record);
}

void Reader::restoreBrowserLookup()
{
    if (!restoringBrowserLookup || !isVisible() || session->busy() || resizeTimer.isActive())
        return;
    restoringBrowserLookup = false;
    const auto reposition = [this] {
        if (dictionaryPanel.hidden())
            return;
        dictionaryPanel->setCardMode(ReadingCard::availableFor(size(), readingPpi.load()),
                                     readingCardsExpanded());
        dictionaryPanel->reposition(lookupBounds, readingCardArea(), lookupVertical);
    };
    // A saved highlight already supplied its bounds and has no selection handles.
    if (!annotation->hasSelection()) {
        reposition();
        return;
    }
    annotation->draft.refreshGeometry(dictionaryWords->forCurrentVisit([this, reposition] {
        updateLookupBounds();
        reposition();
        paintAnnotationDraft();
    }));
}

void Reader::updateLookupBounds()
{
    const auto &geometry = annotation->draft.geometry();
    QRect bounds;
    for (const auto &rect : geometry.rectangles)
        bounds = bounds.united(rect);
    lookupBounds = bounds.translated(page->mapTo(this, QPoint(0, page->topHeight())));
    lookupVertical = geometry.vertical;
}

void Reader::lookupSelection()
{
    lookupRange(annotation->draft.range(), [this] { updateLookupBounds(); });
}

void Reader::lookupRange(const TextRange &range, std::function<void()> locate)
{
    DictionaryWordController::SelectionActions actions;
    actions.hidden = [this] { return lifecycleHidden; };
    actions.suspended = [this] { return services.lifecycle.suspended(); };
    actions.syncControls = [this] {
        updateOrientationBlock();
        updateLinkReturn();
    };
    actions.locate = std::move(locate);
    actions.present = [this](ui::PanelTiming &timing) {
        showDictionaryVisit();
        timing.finish(dictionaryPanel.built());
        syncAnnotationControls();
    };
    dictionaryWords->lookupSelection(range, std::move(actions));
}

QDateTime Reader::localDateTime() const
{
    return services.lifecycle.localDateTime ? services.lifecycle.localDateTime()
                                            : QDateTime::currentDateTime();
}

Reader::ClockMinute Reader::clockMinute(const QDateTime &now)
{
    return ClockMinute(now.date(), now.time().msecsSinceStartOfDay() / 60000, now.offsetFromUtc());
}

QString Reader::clockText()
{
    const auto minute = clockMinute(localDateTime());
    // Desktop Fill uses the system time while device previews use a fixed time.
    const bool desktopFill = hideNativeStatus();
    // Nickel reads its 12/24-hour preference when it formats the time.
    if (displayedMinute != minute || clockUsesDesktopFill != desktopFill) {
        displayedClock = services.lifecycle.clock ? services.lifecycle.clock() : QString();
        displayedMinute = minute;
        clockUsesDesktopFill = desktopFill;
    }
    return displayedClock;
}

void Reader::resumeReadingClock()
{
    if (!isVisible() || lifecycleHidden || closing() || services.lifecycle.suspended()
        || !clockTimer || !clockTimer->isActive())
        return;

    using namespace kobalt::headerfooter;
    bool visibleClock = topControls && topControls->isVisible();
    for (int slot = 0; !visibleClock && slot < slotCount; ++slot)
        visibleClock = page->chrome.slotFields[slot] == Field::Time
                && (footerSlot(slot) ? page->showFooter() : page->showHeader());
    if (visibleClock)
        startClock();
}

void Reader::startClock()
{
    startClock(localDateTime());
}

// The minute tick serves the host's minute work, a header or footer field
// that changes with time and the reading menu's status row.
bool Reader::clockNeeded() const
{
    // The clock starts before the menu is built.
    return minuteTicked || chromeTicks() || (topControls && topControls->isVisible());
}

// The platform's reading pace feeds the time-left fields, the menu's Zen
// stats and the Stats view. Nothing else reads it between two lifecycle saves.
bool Reader::paceNeeded() const
{
    using namespace kobalt::headerfooter;
    const auto &layout = page->chrome;
    for (int slot = 0; slot < slotCount; ++slot) {
        const auto field = layout.slotFields[slot];
        if ((field == Field::ChapterTimeLeft || field == Field::BookTimeLeft)
            && (footerSlot(slot) ? layout.footerEnabled : layout.headerEnabled))
            return true;
    }
    return topControls && topControls->isVisible();
}

// Wake once a minute, just after the wall-clock minute changes. The session
// minutes appear only in the reading menu, which pauses the reading clock and
// refreshes its status when it opens, so no other minute needs a wakeup. The
// reader's other periodic work runs on the same tick.
void Reader::startClock(const QDateTime &now)
{
    // Called where the clock's consumers or the reader's visibility change,
    // which are the Book status field's conditions too.
    syncStatusTimer();
    // Without a consumer the reader does not wake at all. A consumer that
    // appears later starts the clock: see the callers of startClock().
    if (!clockNeeded()) {
        clockTimer->stop();
        return;
    }
    // A restart after the minute changed, before its tick ran, keeps that tick.
    const auto minute = clockMinute(now);
    if (clockTimer->isActive() && minute != timerMinute) {
        clockTimer->start(0);
        return;
    }
    timerMinute = minute;
    clockTimer->start(60000 - now.time().msecsSinceStartOfDay() % 60000 + 50);
}

void Reader::configureNavigation()
{
    navigation = std::move(stagedNavigation);
    if (!navigation)
        navigation = std::make_unique<kobalt::reader::Navigation>(this, toolbarComposition);
    // The next sync sets the Text tab sample for this book.
    navigationFontFace.clear();
    navigation->setScrubber(pageScrubber);
    navigation->setStatusVisible(!hideNativeStatus());
    // Stats takes its padding and edges when it is built.
    topControls->setGeometry(0, 0, width(), navigation->toolbarHeight());
    topControls->layout()->activate();
    for (auto *panel :
         { static_cast<kobalt::ui::Panel *>(menu), static_cast<kobalt::ui::Panel *>(lightPopup) })
        panel->setEdges(navigation->panelEdge());
    navigation->returnRequested = pageScrubber->returnRequested = [this] {
        navigationController->returnToOrigin([this] { openSearch({}, true); },
                                             [this] { finishJump(); });
    };
    navigation->stayRequested = pageScrubber->stayRequested = [this] {
        navigationController->stay();
        updateLinkReturn();
    };
    navigation->activated = [this](kobalt::NavigationDestination destination) {
        activateNavigation(destination);
    };
    connect(navigation->recentButton(), &QPushButton::clicked, this, [this](bool checked) {
        if (!checked || !recentBooksEnabled() || !canReload()) {
            dismissRecentBooks();
            return;
        }
        if (!recentPanel) {
            recentPanel = new RecentBooksPanel(this);
            prepareNewWidgets(recentPanel);
        }
        placeRecentBooks(true);
    });
    navigation->zenStatsToggled = [this] { toggleZenStats(); };
    // Where Contents goes when it is built: Navigation keeps the bar
    // directly under it. Stacking the bar there now means it never moves.
    navigation->bottomBar()->stackUnder(pinnedBookmarks);
}

void Reader::activateNavigation(kobalt::NavigationDestination destination)
{
    using Nav = kobalt::NavigationDestination;
    if (appearanceEdit->savingSettings())
        return;
    session->cancelPendingTurn();
    if (destination == Nav::Bookmarks) {
        // The selected tab closes the list, as its close cell does.
        if (bookmarkList.shown())
            bookmarkList->back();
        else
            openBookmarks();
        syncNavigation();
        return;
    }
    if (destination == Nav::Annotate) {
        if (!usesAnnotationToggle())
            return;
        bookmarkList.hideIfBuilt();
        toolbarComposition.annotate->click();
        syncNavigation();
        return;
    }
    bookmarkList.hideIfBuilt();
    if (destination != Nav::Seek) {
        pageScrubber->cancel();
    }
    if (destination == Nav::Seek)
        openSeek();
    else if (destination == Nav::Text)
        selectPanel(0);
    else if (destination == Nav::Layout)
        selectPanel(1);
    else if (destination == Nav::Light)
        toggleLight();
    else if (destination == Nav::Stats)
        toggleGraph();
    else {
        const auto target = destination == Nav::Chapters ? AppearanceDestination::Chapters
                                                         : AppearanceDestination::Search;
        if (target == AppearanceDestination::Chapters && choices.shown() && !choosingTypography) {
            choices.hideIfBuilt();
            showControls();
        } else if (appearanceEdit->panelOpen() || settingsVisible()) {
            appearanceEdit->request(target);
            if (settingsVisible())
                applySettings();
            else
                appearanceEdit->finishPreview();
        } else if (target == AppearanceDestination::Chapters)
            showChapters();
        else
            openSearch();
    }
    syncNavigation();
}

QRect Reader::panelBounds(int panelHeight) const
{
    return navigation ? navigation->panelBounds(size(), panelHeight)
                      : QRect(0, metrics::panel::toolbarHeight, width(), panelHeight);
}

void Reader::syncStatusBoundary()
{
    const int boundary = page->topHeight();
    bool adjacent = false;
    for (auto *child : children()) {
        auto *panel = dynamic_cast<ui::Panel *>(child);
        if (panel && panel->isVisible() && panel->y() == boundary && panel->x() == 0
            && panel->width() == width()) {
            adjacent = true;
            break;
        }
    }
    page->setPanelBelowHeader(boundary > 0 && adjacent);
}

void Reader::hideRevealedLinks(bool restoreControls)
{
    if (!revealingLinks)
        return;
    if (linkDiscovery)
        linkDiscovery->hide();
    if (restoreControls && !lifecycleHidden && !closing())
        topControls->show();
    revealingLinks = false;
    revealedPosition.clear();
    page->revealLinks({});
}

void Reader::showRevealedLinks()
{
    session->cancelPendingTurn();
    revealingLinks = true;
    revealedPosition = session->state().value("position").toString();
    // Reveal mode must expose links beneath the ordinary toolbars too.
    topControls->hide();
    syncNavigation();
}

void Reader::leaveRevealedLinks()
{
    dismissControls();
}

void Reader::syncLinkDiscovery()
{
    if (!pageScrubber)
        return;
    if (!revealingLinks && !topControls->isVisible()) {
        pageScrubber->setLinksAction({});
        return;
    }
    const auto &links = session->pageLinks();
    const bool available = !links.isEmpty()
            && features::enabled(preferences, features::HighlightLinks) && !annotation->mode()
            && !session->busy() && !lifecycleHidden && !closing() && !services.lifecycle.suspended()
            && !sheetOpen() && !readingToolOpen() && !positionPromptOpen() && !menu->isVisible()
            && !bookmarkList.shown();
    if (revealingLinks
        && (!available || revealedPosition != session->state().value("position").toString()))
        hideRevealedLinks();
    if (available && !revealingLinks && topControls->isVisible())
        pageScrubber->setLinksAction(strings::get("reader.highlight_links").arg(links.size()),
                                     services.display.phoneLayout
                                             ? strings::get("reader.highlight_links_short")
                                             : QString());
    else
        pageScrubber->setLinksAction({});
    if (!revealingLinks)
        return;

    QVector<QRect> rectangles, circles;
    for (const auto &link : links) {
        for (const auto &rect : link.rectangles) {
            rectangles += rect;
            if (link.circularTarget(rect))
                circles += rect;
        }
    }
    page->revealLinks(rectangles, circles);

    // The hint replaces a reading strip that fits its own font. Without
    // one, the highlights and the tap to leave are still available.
    const auto fits = [](int strip, int text) {
        return strip > 0 && strip >= ui::interfaceLineHeight(ui::headerFooterFont(text));
    };
    const bool top = fits(page->topHeight(), page->headerTextPixels());
    const int strip = top ? page->topHeight() : page->bottomHeight();
    const int text = top ? page->headerTextPixels() : page->footerTextPixels();
    if (!top && !fits(strip, text)) {
        if (linkDiscovery)
            linkDiscovery->hide();
        return;
    }

    const bool first = !linkDiscovery;
    if (first) {
        linkDiscovery = new ui::Panel(this);
        linkDiscovery->setObjectName("linkDiscovery");
        // Tapping the hint leaves reveal mode just like tapping unlinked text.
        linkDiscovery->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto *row = new QHBoxLayout(linkDiscovery);
        row->setSpacing(metrics::links::hintGap);
        linkDiscoveryHint = new ui::InterfaceLabel(linkDiscovery);
        linkDiscoveryHint->setObjectName("linkDiscoveryHint");
        linkDiscoveryHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        row->addWidget(linkDiscoveryHint, 1);
        linkDiscoveryExit = new ui::InterfaceLabel(
                strings::get("reader.tap_elsewhere_to_exit").toUpper(), linkDiscovery);
        linkDiscoveryExit->setObjectName("linkDiscoveryExit");
        row->addWidget(linkDiscoveryExit);
    }
    linkDiscovery->setDividers(top ? Qt::BottomEdge : Qt::TopEdge);
    // Keep the opaque labels off the divider.
    const int border = metrics::control::border;
    linkDiscovery->layout()->setContentsMargins(metrics::reading::headerSide, top ? 0 : border,
                                                metrics::reading::headerSide, top ? border : 0);
    const auto look = ui::Look().typeface(ui::Face::HeaderFooter).size(text).inked(ui::Tone::Ink);
    ui::setLook(linkDiscoveryHint, look);
    ui::setLook(linkDiscoveryExit, look);
    if (first)
        prepareNewWidgets(linkDiscovery);
    // Keep the exit instruction even if a large strip font leaves no room for the hint.
    const int hintWidth = width() - 2 * metrics::reading::headerSide - metrics::links::hintGap
            - linkDiscoveryExit->sizeHint().width();
    auto hint = strings::get("reader.tap_revealed_link").toUpper();
    if (ui::interfaceTextWidth(hint, linkDiscoveryHint->font()) > hintWidth) {
        hint = strings::get("reader.tap_revealed_link_short").toUpper();
        if (ui::interfaceTextWidth(hint, linkDiscoveryHint->font()) > hintWidth)
            hint.clear();
    }
    linkDiscoveryHint->setText(hint);
    linkDiscovery->setGeometry(0, top ? 0 : height() - strip, width(), strip);
    linkDiscovery->show();
    linkDiscovery->raise();
}

void Reader::syncNavigation()
{
    updateKosyncToolbar();
    syncStatusBoundary();
    if (navigation) {
        navigation->setStatusVisible(!hideNativeStatus());
    }
    syncLinkDiscovery();
    if (!navigation) {
        syncPinnedBookmarks();
        return;
    }
    if (topControls->isVisible()) {
        auto *settings = appearanceEdit->current();
        QString face = settings->fontFace();
        if (face.isEmpty())
            face = settings->state().value("text_font_face").toString();
        if (face.isEmpty())
            face = QString::fromLatin1(kobalt::defaultFontFace);
        if (face != navigationFontFace) {
            navigationFontFace = face;
            bool loadable = false;
            for (const auto &font : session->fontCatalog())
                loadable |= font.family == face;
            if (!loadable)
                face = QString::fromLatin1(kobalt::defaultFontFace);
            registerPickerFonts(face);
            navigation->setTextFace(face);
        }
    }
    const bool chapters = choices.shown() && !choosingTypography;
    // The field list takes the place Chapters takes, under the Layout tab.
    // Header and footer is a sheet over the page, placed like Font below.
    QWidget *cover = fieldChooser && fieldChooser->isVisible() ? fieldChooser : nullptr;
    const bool chromeSheet = !cover && headerFooterView && headerFooterView->isVisible();
    using Nav = kobalt::NavigationDestination;
    const bool zen = zenMode();
    const auto menuStyle = pageNavigation::menuView(preferences);
    // Only Zen mode's reading stats use the estimates here.
    const bool zenStats = zen && preferences.value("zen_stats").toBool(false);
    const auto estimates = zenStats ? book->estimates() : decltype(book->estimates()){};
    const auto update = [&] {
        const int active = cover || chromeSheet ? int(Nav::Layout)
                : chapters                      ? int(Nav::Chapters)
                : choosingTypography && choices.shown() && choices->isFontPicker() ? int(Nav::Text)
                : menu->isVisible()
                ? (panels->currentIndex() == 0 ? int(Nav::Text) : int(Nav::Layout))
                : lightPopup->isVisible() ? int(Nav::Light)
                : chapterGraph.shown()    ? int(Nav::Stats)
                : seekOpen                ? int(Nav::Seek)
                                          : -1;
        // Zen mode opens Bookmarks from a tab, so closing it with that tab
        // gets the same single screen update as closing Chapters.
        navigationActive = active < 0 && zen && bookmarkList.shown() ? int(Nav::Bookmarks) : active;
        const auto position = session->state().value("position").toString();
        if (imageSuggestionPosition != position) {
            imageSuggestionPosition = position;
            imageSuggestionDismissed = false;
        }
        const auto imageTarget = pageSingleImage(page->image);
        bool imageFootnote = false;
        if (!imageTarget.isEmpty())
            for (const auto &link : session->pageLinks())
                if (link.kind == LinkKind::Footnote)
                    for (const auto &rect : link.rectangles)
                        imageFootnote |= rect.intersects(imageTarget);
        const bool imageSuggestion = !imageSuggestionDismissed && !annotation->mode()
                && !imageFootnote && !session->busy() && !lifecycleHidden && !closing()
                && !services.lifecycle.suspended() && !dictionaryWords->lookupPending()
                && !linksActive() && !dictionaryPanel.shown() && !hasPositionDialog()
                && !imageTarget.isEmpty();
        pageScrubber->setImageAction(imageSuggestion ? strings::get("image.zoom_suggestion")
                                                     : QString());
        const auto action = linkReturnAvailable
                ? navigationController->returnAction(publisherPagesEnabled(),
                                                     services.display.phoneLayout
                                                             || active == int(Nav::Stats),
                                                     secondaryNumberStyle())
                : NavigationController::ReturnAction{};
        pageScrubber->setReturnAction(action.text, action.note,
                                      services.display.phoneLayout ? action.compact : QString());
        const bool showProgress = topControls->isVisible() && active < 0 && !zen
                && menuStyle == pageNavigation::MenuView::Standard
                && features::enabled(preferences, features::MenuBookProgress) && !sheetOpen()
                && !readingToolOpen() && !bookmarkList.shown() && !positionPromptOpen();
        const bool havePage =
                showProgress && (session->bookPages() > 0 || !currentPrintedPage().isEmpty());
        auto progressCaption = havePage ? displayedBookPosition() : QString();
        if (showProgress && !session->chapterTitle().isEmpty()) {
            if (!progressCaption.isEmpty())
                progressCaption += QStringLiteral(" · ");
            progressCaption += session->chapterTitle();
        }
        navigation->update(
                size(),
                { menu, chapterGraph.built(),
                  // Closed, the bar stacks under it. Before Contents is built,
                  // that is the place Contents will take: under the pins.
                  cover                          ? cover
                          : bookmarkList.shown() ? static_cast<QWidget *>(bookmarkList.built())
                          : choices.built()      ? static_cast<QWidget *>(choices.built())
                                                 : static_cast<QWidget *>(pinnedBookmarks),
                  cover || chapters || bookmarkList.shown(),
                  topControls->isVisible() && !searchPanel.shown() && !acknowledgmentsVisible(),
                  !session->busy() && !appearanceEdit->applying(),
                  services.hardware.lightAvailable(), active, action.text, general, lightPopup,
                  action.note, action.compact, action.chapter, seekOpen && !zen,
                  zen ? -1
                          : menuStyle == pageNavigation::MenuView::Seek && navigateAvailable()
                          ? int(Nav::Seek)
                          : menuStyle == pageNavigation::MenuView::Stats ? int(Nav::Stats)
                                                                         : -1,
                  (isNarrowWidth(width(), ui::density())
                   || preferences.value("hide_tab_labels").toBool(false)),
                  navigateAvailable(), features::enabled(preferences, features::Stats), zen,
                  usesAnnotationToggle(),
                  features::enabled(preferences, features::Bookmarks)
                          || features::enabled(preferences, features::Annotations),
                  annotation->mode(), bookmarkList.shown(), zenStats,
                  int(book->sessionReadingMilliseconds() / 60000), book->sessionPageTurns(),
                  estimates.chapterMilliseconds < 0
                          ? -1
                          : int(qMax<qint64>(1, (estimates.chapterMilliseconds + 30000) / 60000)),
                  estimates.learningPace, !features::enabled(preferences, features::Bookmarks),
                  searchPanel.shown(), showProgress ? session->mainPercent() : -1,
                  progressCaption.toUpper(), showProgress ? session->mainProgress() : 0,
                  showProgress ? session->chapterTicks() : QVector<double>{},
                  recentBooksEnabled() && !appearanceEdit->panelOpen()
                          && !(choosingTypography && choices.shown()),
                  !zen && bool(services.hardware.menuRadios) });
        // The Zen menu leaves the page visible beside its groups, so the
        // header and footer hide while it is open. The page does not reflow.
        page->setStripsHidden(zen && topControls->isVisible());
    };
    update();
    if (choosingTypography && choices.shown()) {
        if (choices->isFontPicker()) {
            const int bottom = navigation->contentBottom(size());
            const int pickerHeight =
                    qMin(choices->fontPanelHeight(), qMax(1, bottom - navigation->toolbarHeight()));
            choices->setFontGeometry(QRect(0, bottom - pickerHeight, width(), pickerHeight));
        }
        // Dropdowns cover the reading-panel rules raised by navigation.
        choices->raise();
    }
    if (chromeSheet) {
        headerFooterView->setGeometry(
                rect().adjusted(0, navigation->statusHeight(), 0, -safeArea().bottom));
        // A preview can finish while a confirmation is open above the sheet.
        overlays.raisePopups();
    }
    if (searchPanel.shown()) {
        const auto safe = safeArea();
        searchPanel->setGeometry(rect().adjusted(0, navigation->statusHeight(), 0, -safe.bottom));
        searchPanel->raise();
    }
    // Use the current toolbar and tab bounds, including after rotation.
    syncPinnedBookmarks();
    if (recentPanel && recentPanel->isVisible())
        placeRecentBooks();
}

void Reader::placeRecentBooks(bool opening)
{
    if (!navigation->recentButton()->isVisible()) {
        dismissRecentBooks();
        return;
    }
    const int top = navigation->toolbarHeight();
    const int bottom = navigation->navigationTop();
    if (opening)
        recentPanel->present(top, bottom);
    else
        recentPanel->place(top, bottom);
}

void Reader::dismissRecentBooks()
{
    if (navigation)
        navigation->recentButton()->setChecked(false);
    if (!recentPanel || recentPanel->isHidden())
        return;
    if (cancelRecentBooks)
        cancelRecentBooks();
    recentBookUnavailable = {};
    recentPanel->hide();
}

void Reader::showControls()
{
    const bool opening = !topControls->isVisible();
    kobalt::ui::PanelTiming timing("menu");
    services.display.panelEvents.mark("menu-enter");
    session->cancelPendingTurn();
    if (opening) {
        // A page turn can defer control updates until after its first paint,
        // and skips them while the menu is hidden. Opening the menu needs the
        // completed page's navigation state now.
        if (controlsStale)
            syncStaleControls();
        else
            syncReadingControls();
        services.display.panelEvents.mark("controls-ready");
        flashAfterMenu = ui::WidgetTheme::locallyDark(this);
        if (flashAfterMenu) {
            requestFlash("menu-open");
        }
    }
    dismissLinks();
    updateMenuStatus();
    services.display.panelEvents.mark("status-ready");
    if (orientation)
        orientation->setBlocked(true);
    platform::requestRefresh(page, platform::RefreshIntent::ReadingPage);
    topControls->show();
    if (opening)
        topControls->raise();
    updateLinkReturn();
    if (!appearanceEdit->panelDestination() && !zenMode()) {
        switch (pageNavigation::menuView(preferences)) {
        case pageNavigation::MenuView::Seek:
            if (!navigateAvailable())
                break;
            seekOpen = true;
            session->requestPagination(true);
            chapterGraph.hideIfBuilt();
            syncNavigation();
            showSeekPage();
            break;
        case pageNavigation::MenuView::Stats:
            seekOpen = false;
            pageScrubber->cancel();
            openGraph();
            break;
        case pageNavigation::MenuView::Standard:
        case pageNavigation::MenuView::Minimal:
            break;
        }
    }
    services.display.panelEvents.mark("navigation-ready");
    syncAnnotationControls();
    if (opening) {
        // The display submits disjoint bars separately. Paint their completed
        // frame together so they appear in one screen update.
        platform::setControlsOpening(this, true);
        update();
        services.display.panelEvents.mark("menu-built");
        timing.finish(topControls);
        if (services.display.panelEvents.watchMenuPaint)
            services.display.panelEvents.watchMenuPaint(topControls);
    }
}

void Reader::hideControls(bool returnToPage)
{
    clearPendingJump();
    toolbarComposition.exitAction->setExitPending(false);
    dismissRecentBooks();
    platform::setNavigationDismissal(this, false);
    if (pageScrubber)
        pageScrubber->cancel();
    hideRevealedLinks();
    lightPopup->hide();
    chapterGraph.hideIfBuilt();
    if (appearanceEdit->applying())
        return;
    if (settingsVisible() || appearanceEdit->panelOpen()) {
        appearanceEdit->request(AppearanceDestination::Reading);
        if (settingsVisible())
            applySettings();
        else
            appearanceEdit->finishPreview();
        return;
    }
    // The Zen groups lie over the text and the header and footer return
    // under them. Every way out of the Zen menu clears the panel.
    if (returnToPage && zenMode() && topControls->isVisible())
        flashAfterMenu = true;
    choices.hideIfBuilt();
    bookmarkList.hideIfBuilt();
    if (general)
        general->hide();
    menu->hide();
    topControls->hide();
    appearanceEdit->discard();
    // A pending exit can show the sync prompt before refresh updates navigation.
    if (exitPending())
        syncNavigation();
}

void Reader::dismissControls(bool returnToPage)
{
    hideControls(returnToPage);
    refresh();
}

void Reader::toggleLight()
{
    session->cancelPendingTurn();
    chapterGraph.hideIfBuilt();
    if (lightPopup->isVisible()) {
        lightPopup->hide();
        showControls();
        return;
    }
    appearanceEdit->request(AppearanceDestination::Light);
    choices.hideIfBuilt();
    if (settingsVisible())
        applySettings();
    else if (appearanceEdit->panelOpen())
        appearanceEdit->finishPreview();
    else {
        menu->hide();
        // Keep Light pending so the controls do not reopen the default view.
        showControls();
        appearanceEdit->clearDestination();
        lightPopup->open();
    }
}

void Reader::syncChapterBoundaries()
{
    const auto marks = session->mainTextMarks();
    const auto links = session->chapters();
    int start = -1, end = -1;
    for (int i = 0; i < links.size(); ++i) {
        if (links[i].page < 0 || links[i].position.isEmpty())
            continue;
        if (links[i].page <= session->firstMainPage()
            && (start < 0 || links[start].page < links[i].page))
            start = i;
        if (links[i].page <= session->lastMainPage())
            end = i;
    }
    start = marks.value("start").toObject().value("index").toInt(start);
    end = marks.value("end").toObject().value("index").toInt(end);
    choices->setChapterBoundaries(start, end, session->firstMainPage(), session->lastMainPage());
}

void Reader::showChapterActions(int index)
{
    const auto links = session->chapters();
    if (index < 0 || index >= links.size())
        return;
    const auto title = links[index].title;
    const BookGuard guard(this);
    const auto request = ++chapterActionRequest;
    session->chapterBoundaryActions(index, [this, guard, title, request](const auto &available) {
        if (!guard || request != chapterActionRequest || !choices.shown())
            return;
        QVector<ui::ActionMenuItem> actions{
            ui::actionItem(strings::get("chapter_contents.mark_start"), "markStart",
                           ui::ControlIcon::BookStart, {}),
            ui::actionItem(strings::get("chapter_contents.mark_end"), "markEnd",
                           ui::ControlIcon::BookEnd, {})
        };
        for (const auto &action : available) {
            const auto apply = [this, action] {
                if (action.apply()) {
                    book->queueCheckpoint();
                    syncChapterBoundaries();
                }
            };
            if (!action.reset) {
                actions[action.start ? 0 : 1].triggered = apply;
                continue;
            }
            auto restore = ui::actionItem(strings::get(action.start ? "chapter_contents.reset_start"
                                                                    : "chapter_contents.reset_end"),
                                          action.start ? "resetStart" : "resetEnd",
                                          ui::ControlIcon::PinOff, apply);
            restore.startsSection = actions.size() == 2;
            actions.append(restore);
        }
        ui::ActionMenuHeader header;
        header.title = title;
        auto *actionsMenu = new ui::ActionMenu(this, header, actions);
        chapterActions = actionsMenu;
        for (const auto &item : actions)
            actionsMenu->action(item.name)->setEnabled(bool(item.triggered));
        actionsMenu->setObjectName("chapterActions");
        actionsMenu->dismissed = [actionsMenu] {
            actionsMenu->hide();
            actionsMenu->deleteLater();
        };
        actionsMenu->setDimmed(true);
        actionsMenu->setGeometry(rect());
        actionsMenu->fitCard();
        actionsMenu->show();
        actionsMenu->raise();
        actionsMenu->setFocus();
    });
}

static bool numericPageLabel(const QString &label)
{
    return !label.isEmpty() && std::all_of(label.cbegin(), label.cend(), [](QChar c) {
        return c >= QLatin1Char('0') && c <= QLatin1Char('9');
    });
}

void Reader::showChapters(ContentsList mode)
{
    ++chapterActionRequest;
    session->cancelPendingTurn();
    lightPopup->hide();
    chapterGraph.hideIfBuilt();
    QVector<Choice> items;
    QString current;
    choices->boundaryRequested = [this](int i) { showChapterActions(i); };
    choices->printedLabel = [this](int i) {
        return publisherPagesEnabled() ? session->navigationPrintedPage(i, true) : QString();
    };
    choices->pageLabel = [this](int p) {
        return screenLabel(session->displayPageLabel(p, secondaryNumberStyle()),
                           publisherPagesEnabled());
    };
    const bool auxiliary = mode != ContentsList::Chapters;
    const auto list = mode == ContentsList::Landmarks ? session->landmarks()
            : mode == ContentsList::PrintedPages      ? session->printedPages()
                                                      : session->chapters();
    for (const auto &chapter : list) {
        if (mode == ContentsList::PrintedPages && numericPageLabel(chapter.title.trimmed()))
            continue;
        const int index = items.size();
        const auto name = (mode == ContentsList::Landmarks ? QStringLiteral("landmark%1")
                                   : auxiliary             ? QStringLiteral("printedPage%1")
                                                           : QStringLiteral("chapter%1"))
                                  .arg(index);
        // The value is the index of the entry: several entries can share a
        // position until chapter mode loads their text.
        items.append({ chapter.title.isEmpty() && !chapter.labelImage.isEmpty()
                               ? strings::get("chapter_contents.illustrated_entry").arg(index + 1)
                               : chapter.title,
                       auxiliary                            ? chapter.position
                               : chapter.position.isEmpty() ? QString()
                                                            : QString::number(index),
                       name,
                       {},
                       chapter.depth,
                       chapter.page });
        items.last().labelImage = chapter.labelImage;
        if (!auxiliary && index == session->contentsSelection().current)
            current = name;
    }
    QVector<ContentsList> lists{ ContentsList::Chapters };
    if (!session->printedPages().isEmpty())
        lists.append(ContentsList::PrintedPages);
    if (!session->landmarks().isEmpty())
        lists.append(ContentsList::Landmarks);
    choices->setListMode(mode, lists, publisherPagesEnabled());
    choices->switchList = [this](ContentsList selected) {
        if (selected == ContentsList::PrintedPages) {
            QHash<QString, QString> pages;
            bool hasOtherLabels = false;
            for (const auto &page : session->printedPages()) {
                const auto label = page.title.trimmed();
                if (!numericPageLabel(label))
                    hasOtherLabels = true;
                else if (!pages.contains(label))
                    pages.insert(label, page.position);
            }
            if (!pages.isEmpty()) {
                choices->showPrintedPageInput(
                        pages, hasOtherLabels,
                        [this](const QString &position) {
                            if (pendingJumpDismiss != PendingJumpDismiss::None)
                                return;
                            if (navigationController->goToContents(position, true))
                                finishJump();
                        },
                        [this] { showChapters(ContentsList::PrintedPages); });
                return;
            }
        }
        showChapters(selected);
    };
    choices->previewImage = [this](const QString &resource) { openImagePreview({}, resource); };
    // A jump from the contents can be undone with Return to page, like a
    // link or a jump from the scrubber.
    choices->selected = [this, auxiliary](const QString &value) {
        if (pendingJumpDismiss != PendingJumpDismiss::None)
            return;
        if (navigationController->goToContents(value, auxiliary))
            finishJump(false, choices->activatedButton());
    };
    choosingTypography = false;
    menu->hide();
    // Open at the size navigation gives the list, so the current chapter's page stays in view.
    const int top = navigation ? navigation->statusHeight() : 0;
    choices->setGeometry(0, top, width(),
                         (navigation ? navigation->contentBottom(size()) : height()) - top);
    syncChapterBoundaries();
    choices->setChapterPosition(displayedBookPosition());
    const auto groups = preferences.value("chapter_groups").toString();
    choices->showChoices(session->title(), std::move(items), current, ChoiceScreen::Mode::Chapters,
                         groups == "off"           ? ChapterGroups::Off
                                 : groups == "all" ? ChapterGroups::All
                                                   : ChapterGroups::Current);
    refresh();
}

void Reader::toggleGraph()
{
    if (!features::enabled(preferences, features::Stats))
        return;
    session->cancelPendingTurn();
    lightPopup->hide();
    if (chapterGraph.shown()) {
        chapterGraph.hideIfBuilt();
        showControls();
        refresh();
        return;
    }
    appearanceEdit->request(AppearanceDestination::Stats);
    choices.hideIfBuilt();
    if (settingsVisible())
        applySettings();
    else if (appearanceEdit->panelOpen())
        appearanceEdit->finishPreview();
    else {
        appearanceEdit->clearDestination();
        openGraph();
    }
}

void Reader::openGraph()
{
    if (!features::enabled(preferences, features::Stats))
        return;
    session->cancelPendingTurn();
    menu->hide();
    if (general)
        general->hide();
    choices.hideIfBuilt();
    topControls->show();
    const bool showActivity = activityController->available(preferences);
    if (showActivity)
        chapterGraph->activityRequested = [this] {
            activityController->open(
                    this, [this] { return readingPanelBounds(); }, services.display.colorDisplay,
                    preferences, *preferenceStore);
        };
    else
        chapterGraph->activityRequested = {};
    // Keep the last summary until the new one arrives, so the row does not
    // blank and redraw on every visit. A changed summary replaces it.
    chapterGraph->setActivity(showActivity ? activityController->caption() : QString());
    updateGraph();
    if (navigation) {
        chapterGraph->setAvailableHeight(navigation->contentBottom(size())
                                         - navigation->toolbarHeight());
        chapterGraph->setGeometry(navigation->panelBounds(size(), chapterGraph->height()));
    }
    chapterGraph->open();
    if (navigation)
        navigation->stackPanel(chapterGraph.built());
    if (showActivity)
        activityController->load();
    refresh();
}

QRect Reader::readingPanelBounds() const
{
    const int top = navigation ? navigation->statusHeight() : 0;
    return { 0, top, width(), qMax(1, height() - top) };
}

// The topmost sheet owns page buttons, even when its current page has no arrows.
bool Reader::pageList(int direction)
{
    const auto children = findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
    for (int index = children.size() - 1; index >= 0; --index) {
        auto *view = children[index];
        if (!view->isVisible())
            continue;
        // Discover standard pagers instead of keeping a second inventory of
        // every paged screen. Galleries and future sheets use the same route.
        if (ui::turnVisiblePageControl(view, direction))
            return true;
        const auto *modal = dynamic_cast<ui::ModalOverlay *>(view);
        if ((modal && modal->inputBarrier()) || choices.is(view) || bookmarkList.is(view)
            || searchPanel.is(view) || view == acknowledgments || view == fieldChooser
            || view == headerFooterView || dictionaryPanel.is(view) || linkPanel.is(view)
            || chapterGraph.is(view) || view == general || view == menu || view == recentPanel
            || view == sleepGallery || view == sleepEditor || textPresets->ownsPageButtons(view)
            || activityController->ownsPageButtons(view)) {
            return true;
        }
    }
    return false;
}

void Reader::swipeReadingSurface(int direction)
{
    for (auto *child : findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if (child->isVisible() && child != page)
            return;
    if (page->swiped)
        page->swiped(direction);
}

void Reader::cancelPageGesture()
{
    page->cancelHold();
}

void Reader::pageButton(int direction)
{
    pageButton(direction, 0);
}

void Reader::physicalPageButton(int key, int direction)
{
    pageButton(direction, 0, true, key);
}

QJsonObject Reader::benchmarkState() const
{
    if (!session->temporaryTypography() || closing() || savingExit() || lifecycleHidden
        || services.lifecycle.suspended() || !isVisible())
        return {};
    const auto source = session->state();
    QJsonObject result;
    for (const auto *key :
         { "page", "pages", "next_page", "position", "font_face", "default_font_face",
           "embedded_font_count", "continues_before", "continues_after" })
        result[QLatin1String(key)] = source.value(QLatin1String(key));
    result["busy"] = busy();
    // A prepared whole book can still be waiting for a chapter frame to give way.
    result["full_document"] = source.value("pages").toInt() > 0 && !source.contains("book_fraction")
            && !session->wholeBookMemoryLimited();
    result["benchmark_typography"] = true;
    result["page_start"] = session->pageStart();
    result["forward_turns"] = session->benchmarkForwardTurns();
    result["backward_turns"] = session->benchmarkBackwardTurns();
    return result;
}

bool Reader::benchmarkCommand(int command, int argument, const QString &anchor)
{
    if (!session->temporaryTypography() || closing() || savingExit() || lifecycleHidden
        || services.lifecycle.suspended() || !isVisible() || !isEnabled() || busy()
        || appearanceEdit->panelOpen() || appearanceEdit->applying()
        || (QApplication::activeModalWidget() && QApplication::activeModalWidget() != this)
        || (QApplication::activePopupWidget() && QApplication::activePopupWidget() != this))
        return false;
    if (command == 4 && argument == 0) {
        dismissControls();
        return session->goToFraction(0);
    }
    if (command == 5 && anchor.startsWith('/')) {
        dismissControls();
        return anchor == session->pageStart() || session->goTo(anchor);
    }
    if (command == 3) {
        if (argument < 0 || argument >= session->pages())
            return false;
        dismissControls();
        return argument == session->page() || session->go(argument);
    }
    if ((command != 1 && command != 2) || !controlsHidden())
        return false;
    scriptedPageButton(command == 1 ? 1 : -1);
    return true;
}

void Reader::scriptedPageButton(int direction)
{
    pageButton(direction, 0, false);
}

void Reader::pageButton(int direction, quint32 sourceTime, bool userInput, int physicalKey)
{
    if (applicationQuitting || resizePending || closeSaveError)
        return;
    if (imageViewer.shown())
        return;
    if ((direction != -1 && direction != 1) || !isEnabled() || !isVisible() || lifecycleHidden
        || services.lifecycle.suspended() || closing() || appearanceEdit->applying())
        return;
    const auto *modal = QApplication::activeModalWidget();
    if (modal && modal != this)
        return;
    if (pageList(direction))
        return;
    if (seekOpen && pageScrubber && pageScrubber->isVisible()) {
        pageScrubber->turnPreview(direction);
        return;
    }
    if (!session->canTurn() || sheetOpen() || readingToolOpen() || revealingLinks
        || bookmarkList.shown())
        return;
    if (userInput && physicalKey && services.hardware.buttonControls) {
        const auto actions = preferences.value(pageButtons::preferenceKey).toObject();
        const bool invertLandscape = (physicalKey == Qt::Key_F23 || physicalKey == Qt::Key_F24)
                && width() > height() && actions.value(pageButtons::invertLandscapeKey).toBool();
        // Without saved actions the native direction already follows rotation.
        const bool rotated = !actions.isEmpty() && services.hardware.pageButtonsRotated
                && services.hardware.pageButtonsRotated();
        for (const auto &button :
             pageButtons::held(services.hardware.buttonControls(), rotated != invertLandscape)) {
            if (button.key == physicalKey) {
                direction = pageButtons::direction(preferences, button.id,
                                                   invertLandscape ? -direction : direction);
                break;
            }
        }
    }
    if (direction)
        turnPage(direction, sourceTime, userInput, ui::InputClock::Key);
}

void Reader::turnPage(int direction, quint32 sourceTime, bool userInput, ui::InputClock clock)
{
    if (userInput && services.display.einkRefreshPreview && services.display.einkRefreshPreview()
        && page->deferSweepInput([this, direction, sourceTime, clock] {
               turnPage(direction, sourceTime, true, clock);
           }))
        return;
    if (annotation->saving()) {
        return;
    }
    if (pageScrubber)
        pageScrubber->cancel();
    kobalt::diagnosticInput();
    if (positionPromptOpen() || closeSaveError || hasWarningOrErrorDialog() || !session->canTurn()
        || closing() || exitPending() || lifecycleHidden || services.lifecycle.suspended()
        || book->deviceTransition() || appearanceEdit->panelOpen() || appearanceEdit->applying())
        return;
    if (!pageTurnClock.isValid())
        pageTurnClock.start();
    const qint64 delivered = services.lifecycle.inputMilliseconds
            ? services.lifecycle.inputMilliseconds()
            : pageTurnClock.elapsed();
    const bool accepted = !userInput || pageTurnFilter.accept(sourceTime, delivered, clock);
    if (kobalt::diagnosticsActive())
        kobalt::diagnostic("page-turn-input",
                           { { "direction", direction },
                             { "source_ms", double(sourceTime) },
                             { "accepted", accepted },
                             { "busy", session->busy() },
                             { "page", session->page() } },
                           false);
    if (!accepted)
        return;
    // A turn buffered behind a running one keeps the time of the first tap.
    if (!turnStarted.isValid())
        turnStarted.start();
    if (!annotation->mode() && !session->busy() && direction > 0 && !session->continuesAfter()
        && session->nextPage() == session->page() && hostLifecycle->requestFinishChoice()) {
        turnStarted.invalidate();
        return;
    }
    if (session->turn(direction)) {
        // An external turn supersedes both lookup holds and highlight drags.
        // Neither can use a word or edge from the new page.
        if (annotation->mode() && !annotation->dragging())
            annotation->draft.invalidate();
        if (annotation->gesturePending())
            finishAnnotationDrag(true);
        if (annotation->mode()) {
            if (std::exchange(annotationPageActionFailed, false))
                annotationShowActionsPending = false;
            annotationOverlays.popover.hideIfBuilt();
        }
        annotation->cancelSavedGeometry();
    } else {
        turnStarted.invalidate();
    }
}

// The layout that bookmark pages belong to, including the page area size.
QString Reader::layoutKey() const
{
    return bookmarkLayout.key(session->pages(), session->state(), bodySize());
}

void Reader::syncBookmarks()
{
    if (!bookmarks->available() || session->busy() || session->pages() <= 0)
        return;
    const bool resolved = bookmarks->sync();
    page->bookmarked = features::enabled(preferences, features::Bookmarks) && resolved
            && bookmarks->marked(session->page());
    pageScrubber->setCurrentPageBookmarked(page->bookmarked);
    pageScrubber->setBookmarkedPages(resolved && features::enabled(preferences, features::Bookmarks)
                                             ? bookmarks->pages()
                                             : QVector<int>());
    if (resolved && pendingBookmarkActions && pendingBookmarkActions->isVisible()) {
        annotationOverlays.closeActions();
        openMarksActions();
    }
}

void Reader::toggleBookmark()
{
    if (!features::enabled(preferences, features::Bookmarks))
        return;
    if (session->busy())
        return;
    const auto pages = bookmarks->resolvedPages();
    const int current = session->page();
    if (current < 0)
        return;
    const int first = pages.indexOf(current);
    if (first >= 0) {
        // A page is not a unique deletion target after reflow or sync.
        if (pages.indexOf(current, first + 1) >= 0) {
            if (!bookmarkList.shown())
                openBookmarks();
            if (bookmarkList.shown() && bookmarkList->bookmarksShown())
                bookmarkList->revealCurrentBookmark();
            return;
        }
        const auto &mark = bookmarks->bookmarks().at(first);
        if (mark.pinned() || !mark.name.isEmpty()) {
            askRemoveBookmark(mark.localId);
            return;
        }
    }
    if (bookmarks->toggle(current) != kobalt::BookmarkSession::Toggle::Removed)
        return;
    syncBookmarks();
    if (bookmarkList.shown() && bookmarkList->bookmarksShown())
        bookmarkList->showBookmarks(bookmarkRows());
    page->refreshContent();
    saveSoon();
}

void Reader::requestFlash(const char *reason)
{
    platform::requestScreenCleanup(this);
    refreshCadence.requestedCleanup();
    if (kobalt::diagnosticsActive())
        kobalt::diagnostic("full-flash", { { "reason", reason } }, false);
}

void Reader::recordOpening()
{
    if (closing() || savingExit() || lifecycleHidden || !isVisible() || session->busy()
        || session->pages() <= 0 || syncDialog || finishDialog || services.lifecycle.suspended()
        || book->deviceTransition())
        return;
    recordedOpening = true;
    if (!progressSync->started())
        progressSync->synchronize();
    // A newer synced position waits for the reader's choice. The first page
    // is on screen, so the local save is queued, not waited for.
    hostLifecycle->queueCheckpoint(BookLifecycleController::Report::Snapshot);
}

void Reader::prepareExit()
{
    resumeReloadFreeze();
    if (sleepController->privateScreen())
        sleepController->captureExit(sleepState(), true);
    dismissProgressChoice();
#ifdef KOBALT_SCENARIO_PLAYER
    if (services.diagnostics.sleepMode()) {
        QElapsedTimer sleepCapture;
        sleepCapture.start();
        sleepController->captureExit(sleepState(), false);
        hostLifecycle->recordSleepCapture(sleepCapture);
    }
#endif
}

BookLifecycleController::ExitUi Reader::exitUi() const
{
    using ExitUi = BookLifecycleController::ExitUi;
    if (closeSaveError)
        return ExitUi::SaveError;
    if (finishDialog || annotationErrorDialog || settingsWriteErrorDialog
        || appearanceEdit->panelOpen() || appearanceEdit->applying()
        || appearanceEdit->finishPending())
        return ExitUi::EditingOrChoosing;
    return ExitUi::Ready;
}

void Reader::abandonExitActions()
{
    toolbarComposition.exitAction->setExitPending(false);
    abandonReload();
    // An abandoned close must not replay a debug action on the next exit.
    debugExit = DebugExit::None;
    // A page-turn prompt survives sleep even if Home requested an exit while it was open.
    if (finishDialog && finishChoiceForExit)
        dismissFinishChoice();
    dismissSaveError();
}

void Reader::dismissFinishChoice()
{
    const auto dialog = finishDialog;
    finishDialog.clear();
    dialog->hide();
    dialog->deleteLater();
}

void Reader::resumeReading()
{
    observeReading();
    resumeResize();
    refresh();
}

bool Reader::pendingStorageSave() const
{
    return hostLifecycle->pendingStorageSave();
}

void Reader::finishStorageSave(std::function<void(bool)> finished, bool nativeAllowed)
{
    hostLifecycle->finishStorageSave(std::move(finished), nativeAllowed);
}

void Reader::revokeNativeReading()
{
    hostLifecycle->revokeNativeReading();
}

bool Reader::openingSaveParked() const
{
    return hostLifecycle->openingSaveParked();
}

void Reader::setOpeningSaveState(OpeningSaveState state)
{
    hostLifecycle->setOpeningSaveState(state);
}

void Reader::saveSoon()
{
    hostLifecycle->saveSoon();
}

const char *Reader::prepareForStandby()
{
    return hostLifecycle->prepareForStandby();
}

// What the state report holds besides the checkpoint: the page, the
// layout, the open panel and the bookmarks.
void Reader::describe(QJsonObject &state)
{
    state["page"] = session->page();
    state["pages"] = session->pages();
    if (services.diagnostics.detailedStateReports) {
        state["main_first_page"] = session->firstMainPage();
        state["main_last_page"] = session->lastMainPage();
        const auto printed = currentPrintedPage();
        state["main_page_label"] = printed.isEmpty()
                ? session->displayPageLabel(session->bookPage(), secondaryNumberStyle())
                : printed;
        state["main_percent"] = session->mainPercent();
    }
    state["cached_pages"] = session->cachedPages();
    state["chapters"] = session->chapters().size();
    if (services.diagnostics.detailedStateReports) {
        QJsonArray links;
        for (const auto &link : session->pageLinks()) {
            QJsonArray rectangles;
            for (const auto &r : link.rectangles)
                rectangles.append(kobalt::qt::array(
                        { r.x(), r.y() + page->topHeight(), r.width(), r.height() }));
            links.append(kobalt::qt::object(
                    { { "source", link.source }, { "rectangles", rectangles } }));
        }
        state["links"] = links;
        QJsonArray counts, positions, titles, pages;
        for (const auto &chapter : session->chapterGraph()) {
            counts.append(double(chapter.words));
            positions.append(chapter.position);
            titles.append(chapter.title);
            pages.append(chapter.page);
        }
        state["word_counts"] =
                kobalt::qt::object({ { "ready", session->totalWords() >= 0 },
                                     { "total_words", double(session->totalWords()) },
                                     { "main_words", double(session->mainWords()) },
                                     { "words", counts },
                                     { "positions", positions },
                                     { "titles", titles },
                                     { "mapped_pages", pages },
                                     { "current", session->graphSelection().current },
                                     { "next", session->graphSelection().next } });
        const auto estimates = book->estimates();
        state["reading_estimates"] =
                kobalt::qt::object({ { "chapter_ms", double(estimates.chapterMilliseconds) },
                                     { "book_ms", double(estimates.bookMilliseconds) },
                                     { "learning", estimates.learningPace } });
    }
    state["resource_cache"] = session->resourceStats();
    state["busy"] = resizeTimer.isActive() || session->busy();
    // The saved choice, which changes as Dark Mode starts to apply.
    state["dark_mode_preference"] = preferences.value("dark_mode").toBool(false);
    state["page_text_only"] = pageTextOnly(session->image());
    state["page_quality_mono"] = !kobalt::pageRefreshRegions(session->image(), false).isEmpty();
    state["page_quality_colour"] = !kobalt::pageRefreshRegions(session->image(), true).isEmpty();
    state["native_ui_font"] = services.display.uiFont().family();
    state["native_ui_font_resolved"] = QFontInfo(services.display.uiFont()).family();
    state["ui_font_alias"] = font().family();
    state["ui_font_substitute"] = kobalt::ui::interfaceFontFamily();
    state["ui_font_resolved"] = QFontInfo(font()).family();
    state["interface_weight"] = kobalt::ui::interfaceWeight();
    state["reading_chrome_font"] = QFontInfo(page->font()).family();
    state["session_reading_ms"] = double(book->sessionReadingMilliseconds());
    state["menu_session_text"] = menuSession->text();
    state["menu_clock_font"] = QFontInfo(menuClock->font()).family();
    state["menu_battery_font"] = QFontInfo(menuBattery->font()).family();
    state["ui_icon_set"] = QStringLiteral("Phosphor");
    // Keep reporting the toolbar's interface font. The Text tab uses a book font sample.
    state["typography_button_font"] = QFontInfo(toolbarComposition.settings->font()).family();
    state["benchmark_typography"] = session->temporaryTypography();
    state["display_settings"] = preferences;
    state["header_text_pixels"] = page->headerTextPixels();
    state["footer_text_pixels"] = page->footerTextPixels();
    state["header_footer_preset"] = kobalt::headerfooter::presetValue(chromePreset);
    state["reading_top"] = page->topHeight();
    state["reading_bottom"] = page->bottomHeight();
    state["reading_image_height"] = session->image().height();
    state["preview_image_height"] =
            appearanceEdit->preview() ? appearanceEdit->preview()->image().height() : 0;
    state["screen_orientation"] = int(readingOrientation());
    state["auto_rotation_available"] = orientation && orientation->automaticAvailable();
    state["viewport_width"] = width();
    state["viewport_height"] = height();
    state["header_text"] = page->headerText();
    state["contents_page"] = choices.built() ? choices->chapterPage() : 0;
    state["font_samples"] = choices.built() ? choices->fontSamples() : QJsonObject();
    state["native_font_families"] = QJsonArray::fromStringList(pickerNativeFamilies);
    state["font_button_family"] = appearancePanel ? appearancePanel->fontFamily() : QString();
    state["graph_page"] = chapterGraph.built() ? chapterGraph->graphPage() : 0;
    state["graph_pages"] = chapterGraph.built() ? chapterGraph->graphPages() : 0;
    state["active_panel"] =
            QString::fromLatin1(chapterGraph.shown()        ? "chapters"
                                        : settingsVisible() ? "settings"
                                        : appearanceEdit->panelOpen()
                                        ? panels->currentIndex() == 0 ? "typography" : "layout"
                                        : "");
    state["appearance_panel_open"] = appearanceEdit->panelOpen();
    state["appearance_applying"] = appearanceEdit->applying();
    state["preview_ready"] = appearanceEdit->ready();
    state["preview_queued"] = appearanceEdit->queued();
    state["preview_busy"] = appearanceEdit->preview() && appearanceEdit->preview()->busy();
    state["preview_settings"] =
            appearanceEdit->ready() ? appearanceEdit->preview()->state() : QJsonObject();
    state["typography_panel"] = menu->isVisible();
    state["appearance_preview_fits"] = appearancePreviewFits();
    state["appearance_preview_pending"] = appearanceEdit->pagePending();
    state["annotation_dragging"] = annotation->dragging();
    state["bookmarked"] = page->bookmarked;
    state["bookmark_count"] = bookmarks->available() ? int(bookmarks->bookmarks().size()) : -1;
    state["bookmark_pages"] = [this] {
        QJsonArray pages;
        for (int p : bookmarks->pages())
            pages.append(p);
        return pages;
    }();
    state["highlight_count"] = highlights ? int(highlights->highlights().size()) : -1;
}

QJsonObject Reader::inspect()
{
    auto state = book->checkpointState();
    describe(state);
    return state;
}
} // namespace kobalt::reader

namespace kobalt {
ReaderWindow *createReaderWindow(std::unique_ptr<ReadingBook> book, ReaderOrientation *orientation,
                                 ReaderHostServices services)
{
    auto &controls = services.display.preparedControls;
    auto *parent = services.display.parent;
    auto *window = controls ? controls->staged.data() : nullptr;
    if (!window || !parent || window->parentWidget() != parent) {
        if (controls && !controls->holder)
            controls.reset();
        window = new reader::Reader(
                parent, parent ? Qt::WindowFlags(Qt::Widget) : services.display.windowFlags);
    } else {
        diagnostic("reader-prepared-window", {});
    }
    window->bind(std::move(book), orientation, std::move(services));
    return window;
}
} // namespace kobalt
