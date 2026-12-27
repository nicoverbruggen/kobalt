#include "appearance_controller.h"
#include "platform/api/reader_orientation.h"
#include "reading/reading_book.h"
#include "reading/rendering_mode.h"
#include "render/page_content.h"
#include "support/diagnostics.h"
#include "support/qt_compat.h"
#include "support/reading_density.h"
#include "support/strings.h"
#include "ui/style/metrics.h"

namespace kobalt::reader {
AppearanceController::AppearanceController(ReadingBook &book, ReaderOrientation *orientation,
                                           QJsonObject &preferences, Callbacks callbacks)
    : book(book),
      session(book.session()),
      orientation(orientation),
      preferences(preferences),
      callbacks(std::move(callbacks))
{
}

AppearanceController::~AppearanceController()
{
    resetPreview();
}

void AppearanceController::open(std::function<void(ReaderSession &)> firstEdit)
{
    const QSize viewport = callbacks.viewport();
    Q_ASSERT(!preview_);
    previewState_ = PreviewState::Opening;
    error_.clear();
    preview_ = std::make_unique<ReaderSession>(session->fontInputs(), session->placeholderFamily());
    preview_->updated = [this] { callbacks.refresh(); };
    // A user can edit a warming preview before its document opens.
    const bool warming = !firstEdit;
    const quint64 generation = ++generation_;
    QPointer<AppearanceController> guard(this);
    preview_->openPreview(
            *session, viewport,
            [guard, generation, warming](QString error) {
                if (!guard || guard->generation_ != generation)
                    return;
                guard->previewState_ = error.isEmpty() ? PreviewState::Ready : PreviewState::Failed;
                guard->error_ = std::move(error);
                guard->opened(warming);
            },
            std::move(firstEdit));
}

void AppearanceController::resetPreview()
{
    ++generation_;
    edited_ = false;
    if (preview_)
        preview_->updated = {};
    preview_.reset();
    previewState_ = PreviewState::Absent;
}

void AppearanceController::discard()
{
    resetPreview();
    setPanelOpen(false);
    clearDestination();
    applyState_ = ApplyState::Idle;
    retention_ = Retention::Release;
    error_.clear();
}

bool AppearanceController::appearanceDestination() const
{
    return destination_ == Destination::Text || destination_ == Destination::Layout;
}

bool AppearanceController::externalDestination() const
{
    return destination_ == Destination::Light || destination_ == Destination::Stats
            || destination_ == Destination::Chapters || destination_ == Destination::Search
            || destination_ == Destination::Bookmarks || destination_ == Destination::Seek;
}

AppearanceController::Destination AppearanceController::takeDestination()
{
    const auto destination = destination_;
    clearDestination();
    return destination;
}

void AppearanceController::cancelDeferredApply()
{
    if (applyState_ == ApplyState::Deferred)
        applyState_ = ApplyState::Idle;
}

void AppearanceController::cancelNavigation()
{
    if (destination_ != Destination::Reading)
        clearDestination();
}

void AppearanceController::clearContinuation()
{
    cancelNavigation();
    cancelDeferredApply();
}

void AppearanceController::beginApply(Retention retention)
{
    if (destination() == Destination::None)
        destination_ = Destination::Controls;
    retention_ = retention;
    applyState_ = ApplyState::Running;
}

void AppearanceController::completeApply(bool successful, bool exiting)
{
    Q_ASSERT(applying());
    applyState_ = ApplyState::Idle;
    if (successful) {
        initialStripHeight_ = callbacks.stripHeight();
        if (!appearanceDestination())
            setPanelOpen(false);
        if (!appearanceDestination() || retention_ != Retention::Reuse)
            resetPreview();
    } else {
        cancelNavigation();
        if (exiting) {
            resetPreview();
            setPanelOpen(false);
        }
    }
    retention_ = Retention::Release;
}

void AppearanceController::panelOpened(bool wasVisible)
{
    if (!wasVisible && !preview())
        warmAttemptGeneration = 0;
    if (!panelOpen())
        initialStripHeight_ = callbacks.stripHeight();
    setPanelOpen(true);
    appearanceViewport = callbacks.viewport();
    cancelNavigation();
}

bool AppearanceController::canWarm() const
{
    return panelOpen() && !preview() && !session->busy() && callbacks.canWarm()
            && !callbacks.exiting();
}

void AppearanceController::scheduleWarm()
{
    if (!canWarm())
        return;
    const quint64 panelGeneration = panelGeneration_;
    if (warmAttemptGeneration == panelGeneration || warmScheduledGeneration == panelGeneration)
        return;
    warmScheduledGeneration = panelGeneration;
    qt::later(0, this, [this, panelGeneration] {
        if (warmScheduledGeneration == panelGeneration)
            warmScheduledGeneration = 0;
        if (panelGeneration_ != panelGeneration || !canWarm())
            return;
        warmAttemptGeneration = panelGeneration;
        open();
    });
}

void AppearanceController::opened(bool warming)
{
    if (warming) {
        if (!edited() && !ready()) {
            resetPreview();
            clearError();
            return;
        }
    } else {
        diagnostic("appearance-preview-opened",
                   { { "ready", ready() }, { "failed", !error().isEmpty() } }, false);
    }
    if (callbacks.exiting() || finishPending() || externalDestination())
        callbacks.resumeApply();
    else
        callbacks.refresh();
}

void AppearanceController::mutate(std::function<void(ReaderSession &)> operation)
{
    diagnostic("appearance-preview-request", {}, false);
    appearanceViewport = callbacks.viewport();
    if (previewState_ == PreviewState::Failed)
        resetPreview();
    edited_ = true;
    if (!preview_)
        open(std::move(operation));
    else
        operation(*preview_);
    callbacks.refresh();
}

void AppearanceController::resize(QSize viewport)
{
    // The chapter preview is the visible page while editing. Reflow the
    // whole book once when applying the final size and appearance.
    bool resizedPreview = false;
    if (panelOpen()) {
        if (viewport != appearanceViewport) {
            mutate([viewport](ReaderSession &preview) { preview.resize(viewport); });
            resizedPreview = true;
        }
    }
    // A running apply drops the preview when it ends, so the book needs the size too.
    if (!panelOpen() || applyState_ == ApplyState::Running)
        session->resize(viewport);
    applyingText_ = session->busy();
    if (!resizedPreview)
        callbacks.refresh();
}

void AppearanceController::syncLayout()
{
    if (!session->busy())
        applyingText_ = false;
}

bool AppearanceController::beginSettingsSave()
{
    if (queued() && previewState_ == PreviewState::Opening) {
        deferApply();
        return false;
    }
    if (!panelOpen())
        initialStripHeight_ = callbacks.stripHeight();
    applyState_ = ApplyState::SavingSettings;
    return true;
}

void AppearanceController::setDarkMode(bool enabled)
{
    session->setDarkMode(enabled);
    if (preview())
        preview()->setDarkMode(enabled);
}

void AppearanceController::applyBoldReading(const QString &mode)
{
    const appearance::Patch patch(qt::object({ { "bold_reading", mode } }));
    session->editAppearance(patch);
    // Keep an opening preview in the same mode as the book.
    if (preview())
        mutate([patch](ReaderSession &draft) { draft.editAppearance(patch); });
}

appearance::Requested AppearanceController::settingsAppearance() const
{
    return edited() && ready() ? preview()->requestedAppearance()
                               : session->displayedAppearance().settings;
}

void AppearanceController::applySettings(const appearance::Patch &patch, QSize viewport)
{
    const auto requested = settingsAppearance().edited(patch);
    renderingMode::apply(preferences);
    const auto rendering = renderingMode::effective(renderingMode::fromPreferences(preferences));
    session->requestAppearance(requested, viewport,
                               rendering == renderingMode::Mode::Accurate ? 0
                                       : rendering == renderingMode::Mode::Hybrid
                                       ? ReaderSession::hybridChapterMode
                                       : 1,
                               callbacks.stripHeight() != initialStripHeight_);
    applyingText_ = session->busy();
    beginApply(!session->busy() && edited() && ready() ? Retention::Reuse : Retention::Release);
}

void AppearanceController::finishPreview()
{
    if (session->temporaryTypography())
        return;
    if (!panelOpen())
        return;
    if (preview() && !edited()) {
        resetPreview();
        clearError();
    }
    if (preview() && !ready() && !error().isEmpty()) {
        // A failed preview has no settings to apply. Dismiss it without
        // trapping the reader now that panels have no Cancel action.
        orientation->configure(preferences);
        resetPreview();
        setPanelOpen(false);
        cancelDeferredApply();
        callbacks.dismiss(Dismissal::FailedPreview, destination() == Destination::Reading);
        if (!panelDestination())
            clearDestination();
        callbacks.refresh();
        return;
    }
    // Finish opening the draft before applying it to the reading session.
    if (preview() && !ready()) {
        deferApply();
        return;
    }
    cancelDeferredApply();
    auto next = preferences;
    const auto rotation = orientation->settings();
    for (auto it = rotation.begin(); it != rotation.end(); ++it)
        next[it.key()] = it.value();
    if (next != preferences)
        callbacks.applyPreferences(next);
    clearError();
    const QSize viewport = callbacks.viewport();
    const bool stripsChanged = callbacks.stripHeight() != initialStripHeight_;
    if (ready())
        session->requestAppearance(preview()->requestedAppearance(), viewport, -1, stripsChanged);
    else if (session->image().size() != viewport)
        session->requestAppearance(session->displayedAppearance().settings, viewport, -1,
                                   stripsChanged);
    callbacks.updateHeader();
    applyingText_ = session->busy();
    beginApply();
    callbacks.refresh();
}

void AppearanceController::finishApply()
{
    // A refresh while storage is busy must not dismiss an unsaved draft.
    if (applyState_ != ApplyState::Running || session->busy())
        return;
    const bool switchingAppearance = appearanceDestination();
    const bool returnToReading = destination() == Destination::Reading;
    const bool successful = session->error().isEmpty();
    completeApply(successful, callbacks.exiting());
    if (!successful)
        return;
    book.rememberAppearance();
    // Keep Settings covering the page until the destination preview is ready.
    // Showing the reading bars here adds a full refresh.
    if (!switchingAppearance)
        callbacks.dismiss(Dismissal::Applied, returnToReading);
    if (!panelDestination())
        clearDestination();
}

void AppearanceController::clearPage()
{
    // Navigation can cancel this request without changing the reading image.
    previewPageKey = previewPageRequested = 0;
    previewPage = {};
}

void AppearanceController::showPage(AppearancePreview &view, QWidget &panel, const QRect &bounds,
                                    AppearancePreview::Content content, bool dragging)
{
    auto &settings = *current();
    const bool textOpen = content.text;
    const bool sample = textOpen && pageNeedsTextSample(settings.image());
    const bool illustrated = textOpen && !sample && !pageTextOnly(settings.image())
            && !pageContent(settings.image()).images.rectangles.isEmpty();
    using Kind = ReaderSession::PreviewPage;
    const auto kind = textOpen ? Kind::Text : Kind::Layout;
    if (previewPageKind != kind) {
        previewPageKind = kind;
        clearPage();
    }
    content.sample = sample;
    const int inset = ui::px(16);
    const int limit =
            verticalMarginLimitPixels(content.bodyHeight, settings.fontSize(), settings.spacing());
    content.cropTop = qMax(0, qMin(settings.topMargin(), limit) - inset);
    content.lineHeight = qRound(1.2 * settings.fontSize() * settings.spacing() / 100.0);
    view.setGeometry(bounds);
    if (!view.isVisible())
        view.stackUnder(&panel);
    // An edit that waits for its preview session has not reached these settings yet.
    const bool settled = !dragging && !settings.busy()
            && settings.margin() == content.horizontalMargin
            && settings.topMargin() == content.verticalMargin
            && settings.bottomMargin() == content.verticalMargin
            && settings.image().size() == callbacks.viewport() && (!edited() || ready());
    content.verticalMargin = qMin(content.verticalMargin, limit);
    if (!settled)
        previewPageRequested = 0;
    // An unedited page already starts at the reading position. A short page has too little
    // text to judge, so the Text preview continues with the text that follows it.
    const bool usePage = !sample && !illustrated && settled && !edited()
            && (!textOpen || view.fillsTextCrop(settings.image(), content.cropTop));
    // One change is one screen update. The picture stays during a drag and while
    // a layout runs, so that nothing draws an in-between state.
    if (usePage) {
        content.body = settings.image();
    } else if (settled && previewPageKey == settings.image().cacheKey()) {
        content.body = previewPage.image;
        const int textHeight = view.height() - int(ui::metrics::list::headerHeight);
        // The crop also needs the blank row under the line.
        content.lifted =
                previewPage.uncroppedHeight > 0 && previewPage.uncroppedHeight >= textHeight;
        if (content.lifted || previewPage.uncroppedHeight == 0)
            content.cropTop = previewPage.cropTop;
        content.sample = previewPage.sample;
    } else {
        if (settled && previewPageRequested != settings.image().cacheKey())
            requestPage(settings, kind, content.cropTop, inset);
        if (view.isVisible() && view.showsText() == textOpen)
            return;
        if (!sample && !illustrated)
            content.body = settings.image();
    }
    view.setContent(std::move(content));
    view.show();
}

void AppearanceController::requestPage(ReaderSession &settings, ReaderSession::PreviewPage kind,
                                       int cropTop, int inset)
{
    const qint64 key = settings.image().cacheKey();
    const auto request = ++previewPageRequest;
    previewPageRequested = key;
    const QPointer<AppearanceController> guard(this);
    const auto isCurrent = [guard, key, request] {
        return guard && guard->previewPageRequested == key && guard->previewPageRequest == request;
    };
    // A session that cannot draw now refuses the request, and the
    // next sync asks again. A request that a newer preview or job
    // dropped is asked again at once, or at the next sync if the
    // session is busy then.
    if (!settings.appearancePage(
                kind, cropTop, inset,
                [guard, key, isCurrent](ReaderSession::AppearanceImage image) {
                    if (!isCurrent())
                        return;
                    guard->previewPageKey = key;
                    guard->previewPage = std::move(image);
                    guard->callbacks.syncPreview();
                },
                [guard, isCurrent] {
                    if (!isCurrent())
                        return;
                    guard->previewPageRequested = 0;
                    guard->callbacks.syncPreview();
                }))
        previewPageRequested = 0;
}

} // namespace kobalt::reader
