#include "reading/header_footer.h"
#include "render/page_content.h"
#include "platform/api/reader_refresh.h"
#include "ui/controls/rows.h"
#include "ui/controls/text.h"
#include "ui/panel_timing.h"
#include "reader_p.h"
#include "app/reader/settings/settings_panel.h"
#include "reading/appearance_settings.h"
#include "settings/page_navigation.h"
#include "reading/rendering_mode.h"
#include "support/percentage_text.h"
#include "support/qt_compat.h"
#include "support/diagnostics.h"
#include <QElapsedTimer>
#include <QtMath>
#include <initializer_list>
#include <utility>

namespace kobalt::reader {
namespace strings = kobalt::strings;

void Reader::refreshRenderNotice()
{
    if (!busyNotice)
        return;
    renderNoticeTimer.stop();
    const auto progress = session->renderProgress();
    // Slow rotations use the page placeholder instead of a progress dialog.
    const bool active = progress.active && progress.reason != RenderReason::PageLayout
            && !resizePending && !closing && !lifecycleHidden;
    const bool showNotice = active && progress.elapsedMilliseconds >= 1000;
    const char *message = strings::key("reader.applying_appearance_changes");
    switch (progress.reason) {
    case RenderReason::EnableBionic:
        message = strings::key("reader.enabling_bold_reading");
        break;
    case RenderReason::DisableBionic:
        message = strings::key("reader.disabling_bold_reading");
        break;
    case RenderReason::PageLayout:
    case RenderReason::Appearance:
        break;
    }
    const auto text = strings::get(message);
    const int percent = progress.overallPercent();
    const QRect progressRect =
            showNotice && !property("reader_dark").toBool() && pageTextOnly(page->image)
            ? busyNotice->progressUpdateRect(percent, text)
            : QRect();
    platform::setProgressRefresh(this, progressRect);
    busyNotice->setDelayedProgress(active, progress.elapsedMilliseconds, percent, text);
    if (active && !showNotice) {
        renderNoticeTimer.start(int(qMax<qint64>(1, 1000 - progress.elapsedMilliseconds)));
    }
}

void Reader::refresh()
{
    if (lifecycleHidden || rebuildingOverlay)
        return;
    // Keep the entire old frame until the host delivers the new geometry.
    // resizeEvent publishes the prepared page, or the placeholder on timeout.
    if (!rotationTarget.isEmpty()) {
        if (!session->busy() && (!appearanceEdit.preview() || !appearanceEdit.preview()->busy()))
            presentRotation();
        return;
    }
    // A text size change that waited for the reader tries again, outside
    // this refresh.
    if (textSizeRebuildPending && !std::exchange(textSizeRebuildQueued, true)) {
        qt::later(0, this, [this] {
            textSizeRebuildQueued = false;
            // Settings hides in the same call as the rebuild, with no turn of
            // the event loop between them; see finishAppearanceApply().
            finishDeferredSettingsHide();
            rebuildForTextSize(false);
        });
    }
    recoverSleepSave();
    // Each count starts its own clock; see cachedCountHoldMilliseconds().
    if (const bool pending = session->paginationPending();
        std::exchange(paginationSeen, pending) != pending) {
        if (pending)
            paginationClock.start();
        else
            refreshSearchPagination();
    }
    // Apply a waiting KOSync result once the visible reader has settled.
    if (isVisible() && !services.lifecycle.suspended())
        progressSync.resume();
    const bool darkReady = publishPendingDarkMode();
    // An exact page count can arrive without a turn; draw its ticks then.
    if (auto ticks = session->chapterTicks(); ticks != page->progressTicks) {
        page->progressTicks = std::move(ticks);
        page->refreshStrips();
        if (chromeView())
            slotMap->setProgress(page->progressFraction, page->progressTicks);
    }
    auto *settings = general;
    if (settingsVisible() && settings->buttonControlsButton)
        settings->updateButtonControls(buttonControls(), preferences);
    const bool dark = pendingDarkMode >= 0 ? bool(pendingDarkMode)
                                           : session->state().value("dark_mode").toBool(false);
    // The rows stay enabled while a dark mode change renders: a disabled row
    // draws dimmed, which reads as a gray flash on e-ink. applyDarkMode
    // ignores a tap in that time and the next refresh restores the box.
    const bool darkEnabled = !session->temporaryTypography();
    if (!restoringDefaults)
        darkOption.set(dark);
    if (darkOption.widget)
        darkOption.widget->setEnabled(darkEnabled);
    if (settings && settings->zenDarkOption) {
        settings->zenDarkOption->setChecked(darkOption.checked());
        settings->zenDarkOption->setEnabled(darkEnabled);
    }
    lightPopup->setDarkModeShortcut(services.hardware.lightAvailable(), dark, darkEnabled);
    if (recordedOpening && !progressSync.started())
        progressSync.synchronize();
    progressSync.showChoice();
    // Reporting a page to Nickel's reading session asks Nickel for its
    // database, the account and the book. On a page turn that waits until
    // the new page is painted.
    const bool turnFrame = !session->busy() && session->turnDirection() != 0
            && session->image().cacheKey() != page->image.cacheKey();
    if (!turnFrame || book->usesLocalPace())
        observeReading();
    // A sync can call into the host's network; on a turn it starts after the
    // new page is painted, in the refresh that paintTurn() requests.
    if (!turnFrame)
        progressSync.syncWhileReading();
    // The new page's header shows the time of the turn that produced it.
    if (turnFrame && turnStarted.isValid())
        pageTurnMilliseconds = turnStarted.elapsed();
    // The refresh that paintTurn() requested: the same page, already painted.
    const bool afterTurn = turnPainted && !turnFrame;
    if (!turnFrame)
        turnPainted = false;
    if (!darkReady)
        return;
    // syncFrameState consumes the completed jump and its return history.
    // Refresh the destination's text, strips and bookmark ribbon together.
    const bool passageFrame =
            !session->busy() && (!pendingPassage.position.isEmpty() || returningFromLink);
    syncFrameState();
    finishAppearanceApply();
    // A synced position waits while a panel or dialog is open. Check again
    // once the reader is free, including after an apply above closes Settings.
    if (progressCheckDeferred && !progressBlocked())
        progressTick();
    // The KOsync choice was checked above, before an apply could close
    // Settings. Without this second check it waits for the next refresh.
    progressSync.showChoice();
    const bool pickingFont = syncFontPicker();
    showChapterText();
    // Publish only the final viewport. A cancelled intermediate layout must
    // not replace the placeholder while the window is still being resized.
    if (resizePending && !resizeTimer.isActive() && !session->busy()
        && (!appearanceEdit.preview() || !appearanceEdit.preview()->busy()))
        page->setViewportTransition(false);
    const auto nextImage = session->image();
    const auto previousPageImage = page->image.cacheKey();
    // Zen mode's reading stats count each turn that reaches the screen once,
    // also a page button turn with the menu open. Taps buffered during a
    // render do not count.
    if (!session->busy() && session->turnDirection() != 0
        && nextImage.cacheKey() != previousPageImage)
        book->countPageTurn();
    showPageImage(nextImage);
    syncAppearancePreview();
    syncLinkDiscovery();
    syncAnnotations();
    restoreBrowserLookup();
    // The panel needs far longer to draw a page than this function needs
    // for the rest of its work. On a plain page turn, paint now and let the
    // controls, the chapter graph and the saved position follow.
    // Nothing covers the page and its image changed. Asked again further
    // down, after the control syncs have run.
    const auto pageExposed = [&] {
        return isVisible() && !sheetOpen() && !topControls->isVisible() && !positionPromptOpen()
                && !services.lifecycle.suspended() && !applyingText
                && nextImage.cacheKey() != previousPageImage;
    };
    const bool readingTurn =
            !resizePending && pageExposed() && !session->busy() && session->turnDirection() != 0;
    if (readingTurn) {
        paintTurn();
        return;
    }
    if (turnFrame) {
        turnStarted.invalidate();
        // A covered turn or one completed on wake skips paintTurn() and
        // its follow-up refresh. Resume the deferred native clock here.
        if (!book->usesLocalPace())
            observeReading();
    }
    if ((afterTurn || controlsStale) && controlsHidden()) {
        // A page turn changes only what the hidden menu and panels show.
        // Later frame updates keep them stale until they open.
        controlsStale = true;
        syncReadingState();
    } else if (settingsVisible() && !menu->isVisible()) {
        // Settings covers the Text and Layout controls, and each of its tab
        // switches and refits refreshes. Those controls sync when they show.
        controlsStale = true;
        syncReadingControls();
    } else {
        controlsStale = false;
        syncAppearanceControls(pickingFont);
        syncReadingControls();
    }
    // Jumps and layout changes join the activity batch. Layout memory is
    // saved separately because it is a user setting.
    saveSoon();
    // Wait for the selected preview page before clearing the dimmed frame.
    // Settings can also close the menu later than the tap, after applying.
    // Search opened from the Zen menu covers the page; the flash waits for
    // the page it returns to. A chapter chosen in the menu is still
    // rendering when the menu closes: flash the new page, not the old one,
    // so the jump is one flash and not a flash and then the page.
    if ((flashAfterMenu || flashAfterPagePreview) && !session->busy() && isVisible() && !sheetOpen()
        && (flashAfterPagePreview || !topControls->isVisible()) && !(searchPanel.shown())) {
        const bool preview = std::exchange(flashAfterPagePreview, false);
        flashAfterMenu = false;
        requestFlash(preview ? "page-preview" : "menu");
        page->update();
    }
    // Panels invalidate their own pixels. Repaint the reading area only
    // when its content changes, including a completed typography preview.
    if (!readingTurn)
        page->refreshContent(pageExposed() && (session->turnDirection() != 0 || passageFrame));
    if (!recordedOpening && pagePainted)
        recordOpening();
    publishResize();
    if (appearanceEdit.finishPending() && appearanceEdit.ready()) {
        resumeAppearanceApply();
        return;
    }
    if (exitPending) {
        finishExit();
        return;
    }
    openPendingDestination();
    syncNavigation();
    if (seekOpen && !session->busy())
        pageScrubber->showCurrentPage();
    finishAnnotationPresentation();
}

bool Reader::publishPendingDarkMode()
{
    if (pendingDarkMode < 0)
        return true;
    // Main and preview frames use one worker but arrive separately.
    // Publish the new page and UI palette together, never a mixed pair.
    if (session->busy() || (appearanceEdit.preview() && appearanceEdit.preview()->busy()))
        return false;
    const bool target = std::exchange(pendingDarkMode, -1);
    if (session->state().value("dark_mode").toBool(false) != target
        || (appearanceEdit.preview()
            && appearanceEdit.preview()->state().value("dark_mode").toBool(false) != target)) {
        // Settings shows the error; it clears the line when it opens.
        if (settingsError) {
            settingsError->setText(strings::get("reader.could_not_change_dark_mode"));
            settingsError->show();
        }
        return false;
    }
    return true;
}

void Reader::syncFrameState()
{
    // Applying Text or Layout can start a new count while the menu stays open.
    if (topControls->isVisible() && !session->busy() && !closing
        && !services.lifecycle.suspended()) {
        session->requestPagination();
        updateMenuSession();
    }
    if (choices.shown() && !choosingTypography) {
        QVector<int> pages;
        for (const auto &chapter : session->chapters())
            pages.append(chapter.page);
        choices->setChapterPages(pages);
        syncChapterBoundaries();
        choices->setChapterPosition(displayedBookPosition());
    }
    syncBookmarks();
    if (!session->busy() && !pendingSearchHit.start.isEmpty()) {
        const auto hit = std::exchange(pendingSearchHit, {});
        returnToSearchResults = session->error().isEmpty();
        const auto epoch = searchEpoch;
        const auto imageKey = session->image().cacheKey();
        QPointer<Reader> guard(this);
        session->rangeRects(hit.start, hit.end, [guard, epoch, imageKey](QVector<QRect> rects) {
            if (guard && guard->searchEpoch == epoch && !guard->lifecycleHidden
                && guard->page->image.cacheKey() == imageKey)
                guard->page->mark(rects);
        });
    }
    // A preview has a different frame from the book and cannot start a
    // lookup. Do not cancel its panel-dismiss gesture when that frame updates.
    // A new page or layout invalidates the held text, but not the gesture.
    // A decoded image keeps the text geometry and its pending lookup.
    if (!restoringBrowserLookup && !appearanceEdit.panelOpen()
        && (session->busy() || annotationDraft->viewport() != annotationViewportKey()))
        dismissLookup(true);
    if (!session->busy() && !pendingPassage.position.isEmpty()) {
        // Accept the visit only after the engine confirms a different passage.
        const auto origin = std::exchange(pendingPassage, {});
        if (session->error().isEmpty()
            && session->state().value("position").toString() != origin.position) {
            returnToSearchResults = false;
            // One return point covers a chain of pinned reference shortcuts.
            // Ordinary links can still nest above it and return normally.
            if (!origin.pinnedShortcut || linkHistory.isEmpty()
                || !linkHistory.last().pinnedShortcut)
                linkHistory.append(origin);
        }
    }
    if (returningFromLink && !session->busy()) {
        returningFromLink = false;
        if (!linkHistory.isEmpty()
            && session->state().value("position").toString() == linkHistory.last().position)
            linkHistory.removeLast();
    }
    applyTheme(session->state().value("dark_mode").toBool(false));
}

void Reader::finishDeferredSettingsHide()
{
    if (!std::exchange(settingsHideForTextSize, false))
        return;
    if (general)
        general->hide();
    topControls->hide();
    bottomControls->hide();
}

void Reader::finishAppearanceApply()
{
    if (appearanceEdit.applying() && !session->busy()) {
        const bool switchingAppearance = appearanceEdit.appearanceDestination();
        const bool returnToReading = appearanceEdit.destination() == AppearanceDestination::Reading;
        const bool successful = session->error().isEmpty();
        appearanceEdit.completeApply(successful, exitPending);
        if (successful) {
            book->rememberAppearance();
            // Keep Settings covering the page until the destination preview
            // is ready. Showing the reading bars here adds a full refresh.
            if (!switchingAppearance) {
                choices.hideIfBuilt();
                menu->hide();
                if (returnToReading && general && textSizeRebuildPending && textSizeChanged()) {
                    // A new text size builds the controls again next. Settings
                    // keeps covering the page until then, or the page and the
                    // old bars paint once just before the rebuild. The queued
                    // rebuild hides it; see refresh().
                    settingsHideForTextSize = true;
                } else {
                    if (general)
                        general->hide();
                    if (returnToReading) {
                        topControls->hide();
                        bottomControls->hide();
                    } else
                        showControls();
                }
            }
            if (!appearanceEdit.panelDestination())
                appearanceEdit.clearDestination();
        }
    }
}

bool Reader::syncFontPicker()
{
    const bool pickingFont = choosingTypography && choices.shown() && choices->isFontPicker();
    if (choosingTypography && appearanceEdit.panelOpen() && panels->currentIndex() == 0)
        menu->setVisible(!pickingFont && !settingsVisible());
    return pickingFont;
}

// Fills the header and footer slots. An error or image warning takes the
// footer's place until it clears.
void Reader::showChapterText()
{
    platform::requestRefresh(page, platform::RefreshIntent::ReadingPage);
    page->notice = !session->error().isEmpty() ? session->error() : session->imageWarning();
    page->stripPageMargin = session->margin();
    const auto values = chromeValues(ChromeFields::Reading);
    using namespace headerfooter;
    const bool needsChapterCount = values.chapterPagesPending && values.percentTenths < 0
            && !session->busy() && !closing && !services.lifecycle.suspended();
    const bool headerShown = page->showHeader();
    const bool footerShown = page->notice.isEmpty() && page->showFooter();
    for (int slot = 0; slot < slotCount; ++slot) {
        const auto field = page->chrome.slotFields[slot];
        page->slotContents[slot] = content(field, values, page->chrome.uppercase[slot]);
        // The estimate cannot resolve this chapter. A visible count can
        // request the whole layout without waiting for a turn or the menu.
        if (needsChapterCount && (footerSlot(slot) ? footerShown : headerShown)
            && (field == Field::ChapterPage || field == Field::ChapterPagesLeft
                || field == Field::ChapterAndPage))
            session->requestPagination();
    }
    updateHeaderText(values.chapter);
}

void Reader::updateHeaderText(const QString &chapter)
{
    auto text = page->headerText();
    if (text.isEmpty())
        text = chapter.isEmpty() ? strings::get("reader.reading") : chapter;
    header->setText(text);
    header->setAccessibleName(header->text());
}

QRect Reader::appearancePreviewSpace() const
{
    const int top = topControls->geometry().bottom() + 1;
    return { 0, top, width(), menu->geometry().top() - top };
}

bool Reader::appearancePreviewFits() const
{
    // A short space, such as a phone in landscape, gives a page too small to read.
    constexpr int minimumHeight = 200;
    return appearancePreviewSpace().height() >= ui::px(minimumHeight);
}

ReaderSession *Reader::appearanceSession() const
{
    return appearanceEdit.edited() && appearanceEdit.ready() ? appearanceEdit.preview() : session;
}

void Reader::syncAppearancePreview()
{
    if (slotMap && slotMap->isVisible())
        slotMap->setBodyLayout(reflowLayout());
    using Axis = kobalt::reader::AppearancePreview::Axis;
    const bool layoutOpen = menu->isVisible()
            && panels->currentIndex() == int(kobalt::reader::AppearancePage::Layout);
    const bool textOpen = menu->isVisible()
            && panels->currentIndex() == int(kobalt::reader::AppearancePage::Typography);
    if (!layoutOpen)
        appearancePreviewAxis = Axis::None;
    if (!appearancePreview)
        return;
    if ((!layoutOpen && !textOpen) || !appearancePreviewFits()) {
        // Navigation can cancel this request without changing the reading image.
        previewPageKey = previewPageRequested = 0;
        previewPage = {};
        appearancePreview->hide();
        appearancePreview->clear();
        return;
    }
    auto *settings = appearanceSession();
    using Kind = ReaderSession::PreviewPage;
    const bool sample = textOpen && pageNeedsTextSample(settings->image());
    const bool illustrated = textOpen && !sample && !pageTextOnly(settings->image())
            && !pageContent(settings->image()).images.rectangles.isEmpty();
    const auto kind = textOpen ? Kind::Text : Kind::Layout;
    if (previewPageKind != kind) {
        previewPageKind = kind;
        previewPageKey = previewPageRequested = 0;
        previewPage = {};
    }
    const int side = kobalt::readingPixels(marginSlider->value());
    const int vertical = kobalt::readingPixels(verticalMarginSlider->value());
    kobalt::reader::AppearancePreview::Content content;
    content.page = page->size();
    content.bodyTop = page->topHeight();
    content.bodyHeight = bodySize().height();
    if (!textOpen) {
        content.header =
                page->showHeader() || page->progressAtTop() ? page->headerImage() : QImage();
        content.footer =
                page->showFooter() || page->progressAtBottom() ? page->footerImage() : QImage();
    }
    content.horizontalMargin = side;
    content.verticalMargin = vertical;
    content.axis = appearancePreviewAxis;
    content.text = textOpen;
    content.sample = sample;
    const int inset = ui::px(16);
    content.cropTop = qMax(0, settings->topMargin() - inset);
    appearancePreview->setGeometry(appearancePreviewSpace());
    if (!appearancePreview->isVisible())
        appearancePreview->stackUnder(menu);
    const bool dragging = marginSlider->interacting() || verticalMarginSlider->interacting();
    // An edit that waits for its preview session has not reached these settings yet.
    const bool settled = !dragging && !settings->busy() && settings->margin() == side
            && settings->topMargin() == vertical && settings->bottomMargin() == vertical
            && settings->image().size() == bodySize()
            && (!appearanceEdit.edited() || appearanceEdit.ready());
    if (!settled)
        previewPageRequested = 0;
    // An unedited page already starts at the reading position. A short page has too little
    // text to judge, so the Text preview continues with the text that follows it.
    const bool usePage = !sample && !illustrated && settled && !appearanceEdit.edited()
            && (!textOpen || appearancePreview->fillsTextCrop(settings->image(), content.cropTop));
    // One change is one screen update. The picture stays during a drag and while
    // a layout runs, so that nothing draws an in-between state.
    if (usePage) {
        content.body = settings->image();
    } else if (settled && previewPageKey == settings->image().cacheKey()) {
        content.body = previewPage.image;
        const int textHeight = appearancePreview->height() - int(ui::metrics::list::headerHeight);
        // The crop also needs the blank row under the line.
        content.lifted =
                previewPage.uncroppedHeight > 0 && previewPage.uncroppedHeight >= textHeight;
        if (content.lifted || previewPage.uncroppedHeight == 0)
            content.cropTop = previewPage.cropTop;
        content.sample = previewPage.sample;
    } else {
        if (settled && previewPageRequested != settings->image().cacheKey()) {
            const qint64 key = settings->image().cacheKey();
            const auto request = ++previewPageRequest;
            previewPageRequested = key;
            const QPointer<Reader> guard(this);
            const auto current = [guard, key, request] {
                return guard && guard->previewPageRequested == key
                        && guard->previewPageRequest == request;
            };
            // A session that cannot draw now refuses the request, and the
            // next sync asks again. A request that a newer preview or job
            // dropped is asked again at once, or at the next sync if the
            // session is busy then.
            if (!settings->appearancePage(
                        kind, content.cropTop, inset,
                        [guard, key, current](ReaderSession::AppearanceImage image) {
                            if (!current())
                                return;
                            guard->previewPageKey = key;
                            guard->previewPage = std::move(image);
                            guard->syncAppearancePreview();
                        },
                        [guard, current] {
                            if (!current())
                                return;
                            guard->previewPageRequested = 0;
                            guard->syncAppearancePreview();
                        }))
                previewPageRequested = 0;
        }
        if (appearancePreview->isVisible() && appearancePreview->showsText() == textOpen)
            return;
        if (!sample && !illustrated)
            content.body = settings->image();
    }
    appearancePreview->setContent(std::move(content));
    appearancePreview->show();
}

void Reader::showPageImage(const QImage &nextImage)
{
    page->setPageAnimationStyle(services.display.softwarePageAnimations
                                        ? pageTurn::selected(preferences)
                                        : pageTurn::Style::Off);
    auto displayedImage = nextImage;
    if (appearanceEdit.edited() && appearanceEdit.ready() && appearanceEdit.preview()) {
        const auto *preview = appearanceEdit.preview();
        // Opening a panel keeps the current book frame. Use the isolated
        // preview only after appearance or viewport dimensions change.
        if (session->busy()
            || preview->displayedAppearance().settings != session->displayedAppearance().settings
            || preview->image().size() != nextImage.size()) {
            displayedImage = preview->image();
        }
    }
    if (displayedImage.cacheKey() != page->image.cacheKey()) {
        // Temporary search and link marks belong to the old page geometry.
        // Clear them without cancelling the gesture that edits the preview.
        page->mark({});
        page->animationDirection = isVisible() && !appearanceEdit.panelOpen()
                        && !topControls->isVisible() && !settingsVisible()
                        && !linkReturn->isVisible() && !syncDialog && !progressSync.dialog()
                        && !finishDialog && !services.lifecycle.suspended()
                        && (services.display.softwarePageAnimations
                                    ? pageTurn::selected(preferences) != pageTurn::Style::Off
                                    : preferences.value("page_animations").toBool(false))
                        && pageAnimationsEnabled(services.display.animationSupport(),
                                                 session->state().value("dark_mode").toBool(false))
                ? session->turnDirection()
                : 0;
    }
    if (!page->viewportTransition())
        page->image = std::move(displayedImage);
    // Only a turn forward counts towards the session's pace; jumps and reflows do not.
    if (!session->busy()) {
        if (session->state().contains("book_fraction"))
            book->pace().observePosition(session->state().value("position").toString(),
                                         session->turnDirection() > 0);
        else
            book->pace().observe(session->page(), session->turnDirection() > 0);
    }
}

void Reader::paintTurn()
{
    // render_ms ends here: the engine's page and the GUI thread's wait for it.
    // paint_ms covers the damage, the paint and the flush that follow.
    const double rendered = turnStarted.isValid() ? turnStarted.nsecsElapsed() / 1e6 : 0;
    QElapsedTimer painting;
    if (turnStarted.isValid())
        painting.start();
    page->progressFraction = session->mainProgress();
    page->progressTicks = session->chapterTicks();
    page->preparedDamage = session->damage();
    page->preparedFrom = session->damageFrom();
    // The Refresh the screen setting decides which turns flash.
    const bool chapterStart = session->turnDirection() > 0 && session->chapterPage() == 1;
    const auto mode = kobalt::screenRefresh(preferences.value("screen_refresh").toString());
    if (services.display.canScheduleScreenRefresh() && refreshCadence.pageTurn(mode, chapterStart))
        requestFlash(mode == kobalt::ScreenRefresh::Smart || mode == kobalt::ScreenRefresh::Chapter
                             ? "chapter"
                             : "pages");
    if (kobalt::diagnosticsActive())
        kobalt::diagnostic(
                "page-paint-start",
                { { "render_id", double(session->renderId()) }, { "page", session->page() } },
                false);
    const bool einkPreview =
            services.display.einkRefreshPreview && services.display.einkRefreshPreview();
    page->refreshContent(
            true, true,
            pageTurnRefreshStrength(preferences.value(pageTurnRefreshStrengthKey).toString()),
            einkPreview, einkPreview && hasColorDisplay());
    if (turnStarted.isValid() && kobalt::diagnosticsActive())
        kobalt::diagnostic("page-turn-painted",
                           { { "render_id", double(session->renderId()) },
                             { "page", session->page() },
                             { "elapsed_ms", turnStarted.nsecsElapsed() / 1e6 },
                             { "render_ms", rendered },
                             { "paint_ms", painting.nsecsElapsed() / 1e6 },
                             { "whole_book", !session->state().contains("book_fraction") } },
                           false);
    turnStarted.invalidate();
    // The screen composes the flushed page from the event loop. Return
    // to it now; the second pass finds the page unchanged and does the rest.
    turnPainted = true;
    QTimer::singleShot(0, this, [this] { refresh(); });
}

void Reader::syncAppearanceControls(bool pickingFont)
{
    auto *settings =
            appearanceEdit.edited() && appearanceEdit.ready() ? appearanceEdit.preview() : session;
    previewLabel->setText(appearanceEdit.error());
    previewLabel->setVisible(!pickingFont && !appearanceEdit.error().isEmpty());
    if (appearanceEdit.previewState() == AppearanceEditSession::PreviewState::Opening) {
        return;
    }
    // The controls are set when they are built; the book's preset follows
    // the text before that too.
    if (!appearanceBuilt) {
        textPresets.sync();
        return;
    }
    if (!sizeSlider->interacting()) {
        const int halfPoints = kobalt::pixelHalfPoints(settings->fontSize());
        sizeSlider->setValue(halfPoints);
        sizeSlider->valueLabel()->setText(
                strings::get("reader.text_size_value")
                        .arg(QString::number(halfPoints / 2.0, 'f', halfPoints % 2)));
    }
    const auto optical = settings->opticalSizeAxis();
    ui::controlRowOf(opticalSizeSlider)->setVisible(optical.available());
    if (optical.available() && !opticalSizeSlider->interacting()) {
        opticalSizeSlider->setRange(qCeil(optical.minimum), qFloor(optical.maximum));
        QVector<int> stops{ opticalSizeSlider->minimum() };
        for (const int size : { 6, 8, 10, 12, 14, 18, 24, 36, 48, 72, 96, 144 }) {
            if (size > opticalSizeSlider->minimum() && size < opticalSizeSlider->maximum()) {
                stops.append(size);
            }
        }
        stops.append(opticalSizeSlider->maximum());
        opticalSizeSlider->setMarkers(stops, ui::SettingSlider::MarkerMode::Stops);
        opticalSizeSlider->setValue(qRound(settings->opticalSize()));
        const auto caption = strings::get("reader.text_size_value")
                                     .arg(QString::number(opticalSizeSlider->value()));
        opticalSizeSlider->valueLabel()->setText(caption);
    }
    const auto bionic = settings->state().value("bold_reading").toString("off");
    const bool normalWeight = bionic == "off";
    const auto weightAxis = settings->weightAxis();
    // The selected-font button follows the displayed page's appearance.
    const ui::SampleAppearance sampleAppearance{
        normalWeight ? settings->state().value("weight_steps").toInt(settings->thickness()) : 0,
        bionic
    };
    choicesFontAppearance = sampleAppearance;
    if (choices.built())
        choices->setFontAppearance(sampleAppearance);
    fontButton->setAppearance(sampleAppearance);
    for (auto *control : weightControls)
        control->setEnabled(normalWeight);
    ui::controlRowOf(variableWeightSlider)->setVisible(weightAxis.available());
    textPresets.sync();
    // Navigation places this panel above the bottom bar. Moving it below
    // the toolbar here would invalidate it before navigation moves it back.
    fitAppearance();
    if (!weightSlider->interacting()) {
        weightSlider->setValue(normalWeight ? settings->thickness() : 0);
        weightSlider->valueLabel()->setText(
                normalWeight ? strings::get("reader.weight_value").arg(settings->thickness())
                             : strings::get("reader.bionic_weight_locked"));
    }
    if (weightAxis.available() && !variableWeightSlider->interacting()) {
        variableWeightSlider->setRange(weightAxis.minimum, weightAxis.maximum);
        QVector<int> stops{ weightAxis.minimum };
        for (const int weight : { 100, 200, 300, 400, 450, 500, 600, 700, 800, 900 }) {
            if (weight > weightAxis.minimum && weight < weightAxis.maximum) {
                stops.append(weight);
            }
        }
        stops.append(weightAxis.maximum);
        variableWeightSlider->setMarkers(stops, ui::SettingSlider::MarkerMode::Stops);
        variableWeightSlider->setPageStep(50);
        variableWeightSlider->setValue(normalWeight ? settings->weight() : weightAxis.defaultValue);
        variableWeightSlider->valueLabel()->setText(
                normalWeight ? QString::number(settings->weight())
                             : strings::get("reader.bionic_weight_locked"));
    }
    if (!spacingSlider->interacting()) {
        spacingSlider->setValue(settings->spacing());
        spacingSlider->valueLabel()->setText(strings::percentage(settings->spacing()));
    }
    if (!marginSlider->interacting()) {
        marginSlider->setValue(kobalt::marginDesign(settings->margin()));
        marginSlider->valueLabel()->setText(
                QString("%1").arg(kobalt::marginDesign(settings->margin())));
    }
    if (!verticalMarginSlider->interacting()) {
        verticalMarginSlider->setValue(kobalt::marginDesign(settings->topMargin()));
        verticalMarginSlider->valueLabel()->setText(
                QString::number(kobalt::marginDesign(settings->topMargin())));
    }
    fontButton->setFace(settings->fontFace());
    for (auto *button : hyphenButtons)
        button->setChecked(button->property("hyphenation").toString() == settings->hyphenation());
    for (auto *button : alignmentButtons)
        button->setChecked(button->property("alignment").toString() == settings->alignment());
}

bool Reader::controlsHidden() const
{
    return !topControls->isVisible() && !bottomControls->isVisible() && !menu->isVisible()
            && !sheetOpen() && !chapterGraph.shown();
}

void Reader::syncStaleControls()
{
    if (!std::exchange(controlsStale, false))
        return;
    syncAppearanceControls(choosingTypography && choices.shown() && choices->isFontPicker());
    syncReadingControls();
}

// The part of syncReadingControls() that does not depend on a visible control.
void Reader::syncReadingState()
{
    if (session->busy()) {
        if (seekOpen && session->state().contains("book_fraction"))
            pageScrubber->beginNavigation();
        else
            pageScrubber->cancel();
    }
    page->progressFraction = session->mainProgress();
    page->progressTicks = session->chapterTicks();
    if (!session->busy())
        applyingText = false;
    refreshRenderNotice();
    updateOrientationBlock();
}

void Reader::syncReadingControls()
{
    if (session->busy()) {
        if (seekOpen && session->state().contains("book_fraction"))
            pageScrubber->beginNavigation();
        else
            pageScrubber->cancel();
    }
    const bool chapterBar = session->state().contains("book_fraction");
    QVector<QPair<int, QString>> chapters;
    for (const auto &chapter : session->chapters())
        chapters.append({ chapter.page, chapter.title });
    // The turn may adopt Hybrid's whole-book layout. Keep the open Navigate
    // panel until it can show the new reading page in whole-book coordinates.
    const bool keepNavigation = seekOpen && !chapterBar && !session->busy() && !resizePending
            && !appearanceEdit.applying() && pageScrubber->chapterNavigationPending();
    pageScrubber->setChapterBar(chapterBar, keepNavigation);
    pageScrubber->setChapterJumps(chapterBar
                                          || pageNavigation::barButtons(preferences)
                                                  == pageNavigation::BarButtons::Chapters,
                                  keepNavigation);
    if (chapterBar) {
        const bool before =
                session->page() > 0 || session->state().value("continues_before").toBool();
        const bool after = session->page() + 1 < session->pages() || session->continuesAfter();
        pageScrubber->setBook(int(before), 1 + int(before) + int(after), {},
                              session->image().size());
        QVector<int> chapterPages;
        for (const auto &chapter : chapters)
            chapterPages.append(chapter.first);
        pageScrubber->setChapterPosition(session->contentsSelection().current, chapters.size(),
                                         session->chapterTitle(), session->mainPercent(),
                                         session->bookPage(), session->bookPages(), chapterPages,
                                         currentPrintedPage());
    } else {
        pageScrubber->setBook(session->page(), session->pages(), chapters, session->image().size(),
                              session->firstMainPage(), session->lastMainPage(),
                              secondaryNumberStyle());
    }
    pageScrubber->setEnabled(!session->busy());
    const auto chapter = session->chapterTitle().isEmpty() ? strings::get("reader.contents")
                                                           : session->chapterTitle();
    chapterButton->setText(chapter);
    chapterButton->setAccessibleName(strings::get("reader.contents_detail").arg(chapter));
    page->progressFraction = session->mainProgress();
    page->progressTicks = session->chapterTicks();
    if (!session->busy())
        applyingText = false;
    refreshRenderNotice();
    toolbarButtons.light->setEnabled(services.hardware.lightAvailable() && !session->busy()
                                     && !appearanceEdit.applying());
    toolbarButtons.light->setChecked(lightPopup->isVisible()
                                     || appearanceEdit.destination()
                                             == AppearanceDestination::Light);
    toolbarButtons.typography->setEnabled(!session->busy());
    toolbarButtons.layout->setEnabled(!session->busy());
    // Settings applies the newest draft, or waits for the preview to open.
    // Its click handler ignores taps while a panel's changes apply.
    toolbarButtons.settings->setEnabled(!session->busy() || appearanceEdit.applying());
    toolbarButtons.typography->setChecked(!settingsVisible() && appearanceEdit.panelOpen()
                                          && panels->currentIndex() == 0);
    toolbarButtons.layout->setChecked(!settingsVisible() && appearanceEdit.panelOpen()
                                      && panels->currentIndex()
                                              != int(kobalt::reader::AppearancePage::Typography));
    toolbarButtons.settings->setChecked(settingsVisible());
    const bool settingsOpen = settingsVisible();
    // Zen mode moves Search, Annotate and Bookmarks to the bottom tabs.
    const bool zen = zenMode();
    for (auto *action : std::initializer_list<QWidget *>{ toolbarComposition.exitAction,
                                                          toolbarComposition.settings })
        if (action)
            action->setVisible(!settingsOpen);
    toolbarComposition.search->setVisible(!settingsOpen && !zen);
    const bool bookmarksShown = features::enabled(preferences, features::Bookmarks);
    const bool annotationsShown = features::enabled(preferences, features::Annotations);
    const bool wordsShown = dictionaryWords.wordsEnabled();
    const auto marksLabel = strings::get(bookmarksShown && annotationsShown ? "reader.bookmarks"
                                                 : bookmarksShown           ? "bookmarks.title"
                                                 : annotationsShown         ? "annotations.tab"
                                                 : wordsShown               ? "words.title"
                                                                            : "reader.bookmarks");
    if (toolbarComposition.bookmarks->accessibleName() != marksLabel) {
        toolbarComposition.bookmarks->setAccessibleName(marksLabel);
        toolbarComposition.bookmarks->setToolTip(marksLabel);
        // Change only the icon. ui::iconAction would also reset the toolbar
        // button to the outlined action style.
        if (auto *button = dynamic_cast<ui::Button *>(toolbarComposition.bookmarks))
            button->setIconConfiguration(
                    { bookmarksShown ? ui::ControlIcon::Bookmark : ui::ControlIcon::Note,
                      ui::IconRendition::Action });
    }
    toolbarComposition.annotate->setVisible(!settingsOpen && !zen && usesAnnotationToggle());
    toolbarComposition.bookmarks->setVisible(!settingsOpen && !zen
                                             && (bookmarksShown || annotationsShown || wordsShown));
    toolbarComposition.formattingWarning->setVisible(!settingsOpen && !zen
                                                     && session->formattingWarning());
    toolbarComposition.memoryLimitWarning->setVisible(
            !settingsOpen && !zen && session->wholeBookMemoryLimited()
            && (!book || !book->memoryLimitWarningDismissed())
            && renderingMode::effective(renderingMode::fromPreferences(preferences))
                    != renderingMode::Mode::Fast);
    toolbarButtons.graph->setEnabled(!session->busy() && !appearanceEdit.applying());
    toolbarButtons.graph->setChecked(
            chapterGraph.shown() || appearanceEdit.destination() == AppearanceDestination::Stats);
    if (chapterGraph.shown())
        updateGraph();
    updateOrientationBlock();
    const bool locked = orientation->locked();
    for (auto *button : rotationButtons) {
        button->setEnabled(!locked);
        button->setChecked(!orientation->automatic()
                           && button->property("orientation").toInt()
                                   == int(orientation->manual()));
    }
    if (autoRotateOption) {
        autoRotateOption->setEnabled(!locked);
        autoRotateOption->setChecked(orientation->automatic());
    }
    if (lockRotationOption) {
        ui::buttonIcon(lockRotationOption,
                       locked ? ui::ControlIcon::Lock : ui::ControlIcon::LockOpen);
        lockRotationOption->setChecked(locked);
    }
    updateLinkReturn();
}

void Reader::publishResize()
{
    if (resizePending
        && (session->busy() || (appearanceEdit.preview() && appearanceEdit.preview()->busy()))) {
        kobalt::diagnostic(
                "reader-resize-wait",
                { { "width", width() },
                  { "height", height() },
                  { "main_busy", session->busy() },
                  { "preview_busy", appearanceEdit.preview() && appearanceEdit.preview()->busy() },
                  { "updates_enabled", updatesEnabled() } },
                false);
    }
    if (resizePending && !resizeTimer.isActive() && !session->busy()
        && (!appearanceEdit.edited() || !appearanceEdit.preview()->busy())) {
        // refreshContent already queued the reflowed page. Do not repaint it
        // again after that flush, which would add a second refresh.
        resizePending = false;
        kobalt::diagnostic(
                "reader-resize-end",
                { { "width", width() },
                  { "height", height() },
                  { "main_busy", session->busy() },
                  { "preview_busy", appearanceEdit.preview() && appearanceEdit.preview()->busy() },
                  { "updates_enabled", updatesEnabled() },
                  { "resize_pending", resizePending } });
    }
}

void Reader::openPendingDestination()
{
    if (appearanceEdit.panelDestination() && !session->busy() && !appearanceEdit.applying()) {
        if (appearanceEdit.externalDestination()) {
            if (!appearanceEdit.panelOpen() && !settingsVisible()) {
                const auto destination = appearanceEdit.takeDestination();
                if (!lifecycleHidden && !services.lifecycle.suspended() && !exitPending) {
                    if (destination == AppearanceDestination::Stats)
                        openGraph();
                    else if (destination == AppearanceDestination::Chapters)
                        showChapters();
                    else if (destination == AppearanceDestination::Seek)
                        openSeek();
                    else if (destination == AppearanceDestination::Search)
                        openSearch();
                    else if (destination == AppearanceDestination::Bookmarks)
                        openBookmarks();
                    else
                        lightPopup->open();
                }
            }
        } else
            openPanel(appearanceEdit.panelIndex());
    }
}

// Stats uses the shared source count on every platform. A failed count keeps
// the chapter navigation and the existing page-length fallback available.
void Reader::updateGraph()
{
    const bool counted = session->totalWords() >= 0;
    chapterGraph->setWordScopeAvailable(session->hasMainTextBoundary());
    const auto graph = counted
            ? session->chapterGraph()
            : kobalt::chapterPageLengths(session->chapters(), session->bookPages());
    chapterGraph->setData(graph, counted ? session->graphSelection() : session->contentsSelection(),
                          true, {});
    const auto contents = session->chapters();
    const int next = session->contentsSelection().next;
    int nextPages = 0;
    if (next >= 0 && next < contents.size()) {
        const int start = contents[next].page;
        int end = session->bookPages();
        for (const auto &chapter : contents)
            if (chapter.page > start)
                end = qMin(end, chapter.page);
        if (start >= 0 && end > start)
            nextPages = end - start;
    }
    chapterGraph->setChapterNumber(session->contentsSelection().current + 1, contents.size());
    updateReadingStats();
    const bool volume = statsUseWholeVolume();
    const int pages = volume ? session->bookPages() : session->mainPages();
    const int page = volume ? session->bookPage() : session->mainPage();
    chapterGraph->setProgress(
            session->chapterTitle(), session->chapterPage(), session->chapterPages(), nextPages,
            qBound(0, page, qMax(0, pages)), pages, session->statsPercent(volume),
            volume ? session->bookPagesEstimated() : session->mainPagesEstimated(),
            publisherPagesEnabled());
}

void Reader::updateBatteryIndicators(const BatteryStatus &battery)
{
    if (!isVisible() || lifecycleHidden || closing || services.lifecycle.suspended()
        || hideNativeStatus())
        return;
    if (topControls->isVisible()) {
        menuBattery->setStatus(battery.percent, battery.charging);
        navigation->updateBatteryVisibility();
    }

    headerfooter::Values values;
    values.battery = battery.percent;
    values.charging = battery.charging;
    if (fieldChooser && fieldChooser->isVisible()) {
        const int pixels = headerfooter::footerSlot(fieldChooser->slot())
                ? page->footerTextPixels()
                : page->headerTextPixels();
        fieldChooser->updateBattery(values, pixels);
    } else if (slotMap && slotMap->isVisible()) {
        slotMap->updateBattery(values);
    }

    const bool headerShown = page->showHeader();
    const bool footerShown = page->notice.isEmpty() && page->showFooter();
    bool headerChanged = false, footerChanged = false;
    for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
        const bool footer = headerfooter::footerSlot(slot);
        const auto field = page->chrome.slotFields[slot];
        if (!(footer ? footerShown : headerShown) || !headerfooter::batteryField(field))
            continue;
        const auto content = headerfooter::content(field, values, page->chrome.uppercase[slot]);
        if (content == page->slotContents[slot])
            continue;
        page->slotContents[slot] = content;
        (footer ? footerChanged : headerChanged) = true;
    }
    if (headerChanged)
        updateHeaderText(session->chapterTitle());
    if (!headerChanged && !footerChanged)
        return;
    page->refreshStrips();
    if (appearancePreview && appearancePreview->isVisible() && !appearancePreview->showsText())
        appearancePreview->setStrips(page->headerImage(), page->footerImage());
}

void Reader::updateMenuStatus(bool refreshDevice)
{
    const bool nativeStatus = !hideNativeStatus();
    bool clockChanged = false;
    if (refreshDevice && nativeStatus) {
        const auto time = clockText();
        clockChanged = menuClock->text() != time;
        if (clockChanged)
            menuClock->setText(time);
        // The Zen battery can become visible at 20 percent.
        const auto battery = services.hardware.battery();
        menuBattery->setStatus(battery.percent, battery.charging);
    }
    updateMenuSession();
    if (clockChanged && navigation && topControls->isVisible())
        navigation->updateSessionGeometry();
    // Zen mode centers the clock in its group and shows a low battery, and
    // its reading stats follow the minutes read.
    if (refreshDevice && navigation && topControls->isVisible() && zenMode())
        syncNavigation();
    if (chapterGraph.shown())
        updateReadingStats();
}

void Reader::updateMenuSession()
{
    const auto reading = book->sessionReadingMilliseconds();
    QString label;
    const bool counting = menuShowsPagination();
    if (const auto hold = cachedCountHoldMilliseconds();
        hold > 0 && session->paginationPending() && !cachedCountShown.isActive())
        cachedCountShown.start(int(hold));
    menuSession->setCountingPages(counting, publisherPagesEnabled());
    if (!counting && features::enabled(preferences, features::Stats) && reading > 300000)
        label = strings::get("reader.session_minutes").arg(reading / 60000);
    if (menuSession->text() != label)
        menuSession->setText(label);
    menuSession->setVisible(!hideNativeStatus() && !zenMode() && (counting || !label.isEmpty()));
}

// Stats and the reading strips use the same platform or session estimates.
void Reader::updateReadingStats()
{
    const auto reading = book->sessionReadingMilliseconds();
    const bool volume = statsUseWholeVolume();
    const auto estimates = book->estimates(volume);
    chapterGraph->setReading(int(reading / 60000),
                             volume ? session->totalWords() : session->mainWords(),
                             estimates.chapterMilliseconds, estimates.bookMilliseconds,
                             book->sessionPageTurns(), volume);
}

} // namespace kobalt::reader
