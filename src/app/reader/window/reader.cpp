#ifdef KOBALT_POCKETBOOK_TAP_TRACE
#  include "platforms/pocketbook/tap_trace.h"
#endif
#include "ui/dialogs/action_menu.h"
#include "ui/style/look.h"
#include "reading/header_footer.h"
#include "app/reader/settings/sleep_editor.h"
#include "app/reader/settings/sleep_gallery.h"
#include "render/page_content.h"
#include "reading/remaining_time.h"
#include "ui/controls/buttons.h"
#include "ui/controls/text.h"
#include "ui/controls/paging.h"
#include "ui/controls/panels.h"
#include "ui/dialogs/modals.h"
#include "ui/style/theme.h"
#include "reader_p.h"
#include "support/qt_compat.h"
#include "support/percentage_text.h"
#include "ui/input/input.h"
#include "ui/style/fonts.h"
#include "app/reader/views/sleep_screen.h"
#include "app/reader/views/opening.h"
#include "app/reader/views/kosync_notice.h"
#include "app/reader/settings/settings_panel.h"
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "reading/appearance_settings.h"
#include "storage/reading_history.h"
#include <chrono>
#include <QDateTime>
#include "reading/page_navigation.h"
#include "reading/sleep_screen.h"
#include "render/page_refresh_regions.h"
#include "support/diagnostics.h"
#include "ui/style/metrics.h"
#include "reading/reading_density.h"
#include "ui/panel_timing.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include <QApplication>
#include <QEventLoop>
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
#ifdef KOBALT_SCENARIO_PLAYER
#  include "scenario/sleep_persistence.h"
#endif

namespace kobalt::reader {
namespace strings = kobalt::strings;
using namespace kobalt::storage;
namespace metrics = kobalt::ui::metrics;
using kobalt::Choice;
using kobalt::platform::textRefresh;
using kobalt::ui::makeButton;

Reader::~Reader()
{
    mainthread::AllowBlocking allow("closing reader");
    // QWidget hides children after Reader's members are destroyed. Stop child-owned
    // callbacks now; removing this Reader's own event filters does not stop them.
    if (appearancePreview)
        appearancePreview->followPanel(nullptr, {});
    if (general) {
        general->stylingHidden = {};
        general->hidden = {};
    }
    cancelStylingSamples();
    if (kosyncClient && !releasingForUsb)
        kosyncClient->persistSyncTime();
    if (closeWithoutSaving)
        book->discardPendingSaves();
    // The word store finishes its queued words, so a lookup just before closing is kept.
    savedWords.reset();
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
    cancelKosync();
    dismissKosyncEditors();
    book->onEstimatesChanged({});
    session->cancelPagePreview();
    session->printedLabelsChanged = {};
    if (choices.built())
        choices->printedLabel = {};
    if (pageScrubber) {
        pageScrubber->printedLabel = {};
        pageScrubber->cancel();
        pageScrubber->cancelled = {};
    }
    session->renderProgressChanged = {};
    renderNoticeTimer.stop();
    session->cancelPendingTurn();
    session->turnBoundary = {};
    session->idle = {};
    page->cancelHold();
    brightnessHide.stop();
    lightFeedback.stop();
    annotationModeHide.stop();
    lightPopup->changed = {};
    // Only reusable controls with no remaining book callbacks go back to
    // the host. The rest leave with this window.
    if (services.preparedControls && !services.preparedControls->toolbar.panel) {
        auto &prepared = *services.preparedControls;
        navigation.reset();
        topControls->hide();
        topControls->setParent(prepared.holder.get());
        prepared.toolbar = toolbarComposition;
        prepared.topActions = std::move(topActions);
        prepared.lightButton = toolbarButtons.light;
        prepared.typeButton = toolbarButtons.typography;
        prepared.layoutButton = toolbarButtons.layout;
        prepared.graphButton = toolbarButtons.graph;
        if (searchPanel.built() && !prepared.search) {
            ++searchEpoch;
            prepared.search = searchPanel.built();
            prepared.search->releaseBook();
            prepared.search->setParent(prepared.holder.get());
            searchPanel.reset();
        }
    }
    delete lightPopup;
    light.reset();
    presentation->clearSleepScreen();
    presentation->resumeBackground();
    kobalt::ui::setInterfaceFontFamily({});
    kobalt::ui::setInterfaceMonoFontFamily({});
    kobalt::ui::setHeaderFooterFontFamily({});
    kobalt::ui::setHeaderFooterAddedWeight(2);
}

bool Reader::takesInput() const
{
    return isVisible() && !lifecycleHidden && !closing && !exitPending && !exportRunning
            && !services.suspended();
}

void Reader::checkpoint()
{
    // The host asks before sleep, USB or leaving the app, and needs the
    // position on storage when this returns. Android and desktop also ask
    // once a book opens, a known exception while the first page is shown.
    mainthread::AllowBlocking allow("host checkpoint");
    if (exitPending || exportRunning || closing) {
        book->stopReading(true);
        return;
    }
    // Hosts can checkpoint before our application-state callback. Freeze the
    // clock before any save can block, so background I/O is not reading time.
    if (services.suspended()) {
        book->sleepReading(preferences);
        // A sleep that only checkpoints, such as while Nickel's browser covers
        // the hidden reader, must still end the host's reading session, so the
        // sleep is not counted as reading time. After a full sleep save this
        // finds nothing left to end.
        book->drainReadingSave([](NativeActivityResult) { });
    }
    const bool saved = save(true);
    if (saved && services.deferKosync && services.suspended()) {
        if (!book->usesNativeCloudSync() && kosyncAutomatic() && kosyncClient->signedIn()
            && !book->pendingProgress() && !book->deviceTransition() && !session->busy()
            && !session->temporaryTypography() && !syncCoordinator->pendingProgress()
            && session->pages() > 0) {
            cancelKosync();
            auto job = kosyncClient->deferredAccount();
            job["document"] = QString::fromLatin1(kosyncDocument());
            job["progress"] = kosync::uploadPosition(session->state().value("position").toString());
            job["percentage"] = kosyncPercentage();
            job["baseline"] = syncCoordinator->deferredBaseline();
            job["device"] = kosyncClient->deviceName();
            if (kosyncClient->sendMetadata())
                job["metadata"] = qt::object({ { "filename", session->syncFilename() },
                                               { "title", session->title().trimmed() },
                                               { "authors", session->author().trimmed() } });
            services.deferKosync(job);
        }
    }
}

void Reader::updateReadingMenuTime()
{
    // Hiding the whole window for sleep does not dismiss its menus.
    const bool menuOpen = (topControls && topControls->isVisibleTo(this))
            || (bottomControls && bottomControls->isVisibleTo(this))
            || (general && general->isVisibleTo(this));
    book->setReadingMenuPaused(
            menuOpen
            && preferenceCheckValue(preferences, PreferenceCheck::IgnoreInactiveReadingTime));
}

void Reader::observeReading()
{
    if (closing || exitPending || lifecycleHidden || !isVisible() || services.suspended()) {
        nativeReadingDeferred = false;
        if (!closing && !exitPending && services.suspended())
            book->sleepReading(preferences);
        else
            book->stopReading(exitPending || closing);
        return;
    }
    // A cable transition can block Nickel while the page remains readable.
    nativeReadingDeferred = book->deviceTransition();
    const bool wasReading = book->readingActive();
    if (!nativeReadingDeferred)
        loadTodayReading();
    book->observeReading(!topControls->isVisible() && !settingsVisible() && !choices.shown()
                         && !(imageViewer.shown()) && !dictionaryPanel.shown()
                         && !searchPanel.shown() && !linksActive() && !appearanceEdit.panelOpen()
                         && !syncDialog && !kosyncDialog && !finishDialog);
    if (clockTimer && book->readingActive() != wasReading) {
        startClock();
        updateMenuStatus();
    }
}

void Reader::publishClosedBook()
{
    if (!services.bookClosed || closeWithoutSaving || exitProgress == ExitProgress::LocalOnly)
        return;
    auto publish = std::exchange(services.bookClosed, {});
    QString error;
    const auto location = session->savedNativePosition(&error);
    publish(session->bookPage(), session->bookPages(), book->finishedHere(),
            error.isEmpty() ? location : QString());
}

void Reader::prepareShutdown(std::function<void()> finished, bool allowFailedSave)
{
    allowFailedTransition = allowFailedSave;
    if (closeWithoutSaving) {
        // Hosts also call this while retiring an accepted reader close. The
        // explicit quit waives failed saves, but already queued work must drain.
        // Defer completion so the host cannot delete us inside closeEvent().
        qt::later(0, this, [this, finished] {
            if (pendingStorageSave())
                saveWait.after(
                        [this, finished] { prepareShutdown(finished, allowFailedTransition); });
            else
                finished();
        });
        return;
    }
    if (!services.bookClosed) {
        prepareTransition(std::move(finished), false);
        return;
    }
    prepareTransition(
            [this, finished = std::move(finished)] {
                publishClosedBook();
                finished();
            },
            false);
}

void Reader::prepareUsb(std::function<void()> finished, bool save)
{
    // A bounded save never asks the reader to Retry.
    allowFailedTransition = save;
    if (!save) {
        prepareTransition(std::move(finished), true);
        return;
    }
    // Save as an ordinary close would, but release on time even when storage
    // is slow.
    auto *deadline = new QTimer(this);
    deadline->setObjectName("usbSaveDeadline");
    deadline->setSingleShot(true);
    deadline->setTimerType(Qt::PreciseTimer);
    const auto released = std::make_shared<bool>(false);
    const auto release = [this, finished, released, timer = QPointer<QTimer>(deadline)](bool late) {
        if (std::exchange(*released, true))
            return;
        if (timer) {
            timer->stop();
            timer->deleteLater();
        }
        if (late)
            kobalt::diagnostic("usb-save-deadline", {}, kobalt::DiagnosticSeverity::Warning);
        releaseForUsb(finished);
    };
    connect(deadline, &QTimer::timeout, this, [release] { release(true); });
    deadline->start(usbSaveMilliseconds);
    prepareTransition([release] { release(false); }, false);
}

void Reader::releaseForUsb(std::function<void()> finished)
{
    // End the remaining steps of a save that ran out of time. Its running
    // writes still finish before the files are released.
    ++closeRequest;
    releasingForUsb = closeWithoutSaving = true;
    retryDisposal = {};
    if (closeSaveError) {
        closeSaveError->hide();
        closeSaveError->deleteLater();
        closeSaveError.clear();
    }
    book->releaseNative(false);
    releaseUsbWrites(std::move(finished));
}

void Reader::showShutdownNotice(bool restarting)
{
    if (!isVisible() || lifecycleHidden || closing || services.suspended())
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

void Reader::prepareTransition(std::function<void()> finished, bool usb)
{
    session->pauseHybridTurnPreparation(true);
    if (usb) {
        releasingForUsb = closeWithoutSaving = true;
        retryDisposal = {};
    } else {
        book->retryFailedReadingSave();
    }
    if (imageViewer.shown())
        imageViewer->closeImage();
    clearExitSyncWait();
    const auto request = ++closeRequest;
    setProperty("reader_transition_save_failed", false);
    if (closeSaveError) {
        closeSaveError->hide();
        closeSaveError->deleteLater();
        closeSaveError.clear();
    }
    if (pageScrubber)
        pageScrubber->cancel();
    sleepImage = {};
    presentation->clearSleepScreen();
    session->cancelPendingTurn();
    if (usb)
        book->releaseNative(false);
    else
        book->stopReading(true);
    lifecycleHidden = true;
    exitPending = exportRunning = false;
    closing = true;
    cancelKosync();
    dismissKosyncEditors();
    clockTimer->stop();
    if (statusTimer)
        statusTimer->stop();
    setEnabled(false);
    if (usb) {
        releaseUsbWrites(std::move(finished));
        return;
    }
    auto completed = std::make_shared<bool>(false);
    auto complete = [this, request, finished](const QString &location, const QString &error,
                                              bool mapped) {
        if (request != closeRequest)
            return;
        saveTransition(request, location, error, mapped, finished);
    };
    // Bound the engine mapping wait, not required storage acknowledgements.
    // Each request has its own deadline, so a superseded request still reports
    // its timeout. The name lets tests check and run it instead of waiting.
    auto *deadline = new QTimer(this);
    deadline->setObjectName("transitionMappingDeadline");
    deadline->setSingleShot(true);
    connect(deadline, &QTimer::timeout, this, [deadline, completed, complete] {
        deadline->deleteLater();
        if (std::exchange(*completed, true))
            return;
        kobalt::diagnostic("shutdown-save-timeout");
        complete({}, {}, false);
    });
    deadline->start(2000);
    session->nativePosition([completed, complete, timer = QPointer<QTimer>(deadline)](
                                    const QString &location, const QString &error) {
        // Once the mapping has returned, the deadline has nothing left to do.
        if (timer) {
            timer->stop();
            timer->deleteLater();
        }
        if (!std::exchange(*completed, true))
            complete(location, error, true);
    });
}

void Reader::releaseUsbWrites(std::function<void()> finished)
{
    // A queued write owns no storage yet. Give up those writes and release Nickel
    // once active writes and any open export destination have closed.
    bool idle = book->discardQueuedWrites();
    idle &= bookmarks->discardQueuedWrites();
    idle &= highlights->discardQueuedWrites();
    idle &= preferencesWriter.discardQueued();
    if (savedWords)
        idle &= savedWords->discardQueuedWrites();
    if (reportWriter)
        idle &= reportWriter->discardQueued();
    if (idle && (!annotationExporter || !annotationExporter->writing())) {
        finished();
        return;
    }
    saveWait.after([this, finished] { releaseUsbWrites(finished); });
}

void Reader::saveTransition(quint64 request, const QString &location, const QString &error,
                            bool mapped, std::function<void()> finished, int failures)
{
    if (request != closeRequest)
        return;
    const QPointer<Reader> guard(this);
    const auto again = [this, request, location, error, mapped, finished](int failures) {
        auto *timer = new QTimer(this);
        timer->setObjectName("transitionSaveRetry");
        timer->setSingleShot(true);
        timer->setTimerType(Qt::PreciseTimer);
        connect(timer, &QTimer::timeout, this,
                [this, timer, request, location, error, mapped, finished, failures] {
                    timer->deleteLater();
                    saveTransition(request, location, error, mapped, finished, failures);
                });
        timer->start(100);
    };
    // Waiting for an active operation does not spend or renew its retry budget.
    if (pendingStorageSave()) {
        saveWait.after([this, request, location, error, mapped, finished, failures] {
            saveTransition(request, location, error, mapped, finished, failures);
        });
        return;
    }
    if (failures >= 3) {
        setProperty("reader_transition_save_failed", true);
        kobalt::diagnostic("shutdown-save-failed", { { "attempts", failures } },
                           kobalt::DiagnosticSeverity::Error);
        if (allowFailedTransition || closeWithoutSaving) {
            closeWithoutSaving = true;
            finished();
        } else
            transitionSaveError(
                    [this, again] {
                        book->retryFailedReadingSave();
                        again(0);
                    },
                    finished);
        return;
    }
    const auto retry = [again, failures] { again(failures + 1); };
    if (bookmarks->hasFailedSave() || highlights->hasFailedSave()) {
        bookmarks->retryFailedSave();
        highlights->retryFailedSave();
        retry();
        return;
    }
    book->checkpointForClose(
            [this, guard, request, location, error, mapped, finished, retry](bool saved) {
                if (!guard || request != closeRequest)
                    return;
                if (!saved) {
                    retry();
                    return;
                }
                // As Nickel's reader does, the progress transaction ends the host's
                // reading session and saves its time. finishReading() then saves only
                // what that write did not carry.
                book->stopReading(true);
                if (mapped) {
                    mainthread::AllowBlocking allow("final native progress before storage handoff");
                    const auto result = book->writeNative(location, error, statsUseWholeVolume());
                    if (result.failed()) {
                        retry();
                        return;
                    }
                }
                mainthread::AllowBlocking allow("final native progress before storage handoff");
                book->finishReading([this, guard, request, finished,
                                     retry](NativeActivityResult activityResult) {
                    if (!guard || request != closeRequest)
                        return;
                    if (!activityCompleted(activityResult)) {
                        retry();
                        return;
                    }
                    book->checkpointForClose([this, guard, request, finished, retry](bool saved) {
                        if (!guard || request != closeRequest)
                            return;
                        if (!saved) {
                            retry();
                            return;
                        }
                        finished();
                    });
                });
            });
}

void Reader::prepareSleepCover()
{
    const auto request = ++sleepCoverRequest;
    sleepCover = {};
    sleepCoverSource = {};
#ifdef KOBALT_SCENARIO_PLAYER
    setProperty("eval_sleep_cover_pending", false);
    setProperty("eval_sleep_cover_ready", false);
#endif
    auto mode = sleep::mode(preferences);
#ifdef KOBALT_SCENARIO_PLAYER
    if (scenario::sleepPersistenceOptions().mode >= 0)
        mode = sleep::Mode(scenario::sleepPersistenceOptions().mode);
#endif
    if (!presentation->supportsSleepScreen()
        || (mode != sleep::Mode::Cover && !sleep::uses(preferences, sleep::Mode::Cover))) {
        return;
    }
    // Decode off the GUI thread while the book is available. Keep at most
    // 16 MiB, only for the cover option, and reuse it in either orientation.
    QPointer<Reader> guard(this);
#ifdef KOBALT_SCENARIO_PLAYER
    setProperty("eval_sleep_cover_pending", true);
#endif
    session->coverImage(
            { 2048, 2048 },
            [guard, request](QImage image, QFileInfo source) {
                if (guard && guard->sleepCoverRequest == request) {
                    guard->sleepCover = std::move(image);
                    guard->sleepCoverSource = std::move(source);
#ifdef KOBALT_SCENARIO_PLAYER
                    guard->setProperty("eval_sleep_cover_ready", !guard->sleepCover.isNull());
                    guard->setProperty("eval_sleep_cover_pending", false);
#endif
                }
            },
            services.coverImagePath, services.preferEmbeddedSleepCover);
}

void Reader::prepareSleepOverlay()
{
    if (sleepOverlayLoading || !presentation->supportsSleepScreen()
        || services.sleepOverlayDirectories.isEmpty())
        return;
    sleepOverlayLoading = true;
    const QPointer<Reader> guard(this);
    session->sleepOverlay(services.sleepOverlayDirectories, [guard](QImage image) {
        if (!guard)
            return;
        guard->sleepOverlayLoading = false;
        const bool choosing = bool(guard->sleepGallery);
        if (!choosing && !sleep::uses(guard->preferences, sleep::Mode::Overlay))
            return;
        guard->sleepOverlay = std::move(image);
        if (choosing)
            guard->updateSleepOverlayOption();
    });
}

void Reader::prepareSleepWallpapers()
{
    if (!presentation->supportsSleepScreen() || services.sleepWallpaperDirectories.isEmpty()
        || !session)
        return;
    const auto custom = sleep::custom(preferences);
    const bool chosen = sleep::design(preferences) == sleep::Design::Custom;
    const bool choosing = bool(sleepGallery);
    // Decode only the states that show a wallpaper. The same screen shares one
    // image, so a random pick shows the same wallpaper asleep and powered off.
    // The open gallery still lists the files for the editor.
    const bool sleepWants = (chosen || choosing) && custom.sleep.backdrop == sleep::Mode::Wallpaper;
    const bool offWants =
            (chosen || choosing) && !custom.same && custom.off.backdrop == sleep::Mode::Wallpaper;
    const auto request = ++sleepWallpaperRequest;
    if (!sleepWants)
        sleepWallpaper = {};
    if (!offWants)
        sleepOffWallpaper = sleepWallpaper;
    if (!choosing && !sleepWants && !offWants)
        return;
    QStringList wanted;
    if (sleepWants)
        wanted.append(custom.sleep.wallpaper);
    if (offWants)
        wanted.append(custom.off.wallpaper);
    const QSize screen = page ? page->size() : size();
    const int side = qMax(screen.width(), screen.height());
    const QPointer<Reader> guard(this);
    session->sleepWallpapers(
            services.sleepWallpaperDirectories, wanted, QSize(side, side),
            [guard, request, sleepWants, offWants](QStringList names, QVector<QImage> images) {
                if (!guard || guard->sleepWallpaperRequest != request)
                    return;
                guard->sleepWallpaperNames = std::move(names);
                if (sleepWants)
                    guard->sleepWallpaper = images.value(0);
                guard->sleepOffWallpaper =
                        offWants ? images.value(sleepWants ? 1 : 0) : guard->sleepWallpaper;
                // Lets tests wait for the decode.
                guard->setProperty("sleepWallpaperReady", !guard->sleepWallpaper.isNull());
                guard->updateSleepWallpaperOption();
            });
}

void Reader::sleepBackdrop(const sleep::Look &look, QSize size, sleep::Snapshot &shot,
                           bool poweredOff)
{
    shot.mode = look.mode;
    shot.coverArea = {};
    shot.dimPage = false;
    shot.image = {};
    const auto pageBackdrop = [&] {
        shot.image = page->snapshot(true);
        shot.dimPage = true;
    };
    switch (look.mode) {
    case sleep::Mode::Stock:
        return;
    case sleep::Mode::Plain:
        // Designs without a cover draw the whole screen themselves.
        shot.image = QImage(size, QImage::Format_RGB32);
        shot.image.fill(Qt::white);
        return;
    case sleep::Mode::Wallpaper: {
        const auto &wallpaper = poweredOff ? sleepOffWallpaper : sleepWallpaper;
        shot.image = sleepWallpaperBackground(wallpaper, size);
        // Without a usable wallpaper, the reading page stands in, as for a
        // book without a cover.
        if (shot.image.isNull())
            pageBackdrop();
        return;
    }
    case sleep::Mode::Cover:
        if (sleepCover.isNull()) {
            pageBackdrop();
            return;
        }
        shot.image = sleepCoverBackground(sleepCover, size);
        shot.coverArea = sleep::coverArea(sleepCover.size(), size);
        return;
    case sleep::Mode::Page:
        pageBackdrop();
        return;
    case sleep::Mode::Overlay:
        pageBackdrop();
        if (!shot.image.isNull() && !sleepOverlay.isNull()) {
            dimSleepPage(shot.image, darkTheme);
            sleep::drawOverlay(shot.image, sleepOverlay);
            shot.dimPage = false;
        }
        return;
    }
}

sleep::Design Reader::sleepStatusPick(bool poweredOff)
{
    if (statusPickDue && sleep::randomStatus(preferences, poweredOff)) {
        pickedStatus = sleep::pickStatus(pickedStatus);
        statusPickDue = false;
    }
    return pickedStatus;
}

bool Reader::privateSleepScreen() const
{
    return services.brand != ReaderBrand::PocketBook && book->hideBookOnSleepScreen();
}

sleep::Snapshot Reader::powerScreenSnapshot()
{
    if (privateSleepScreen())
        return privateSleepSnapshot(true);
    if (exportRunning)
        return exitSleepSnapshot;
    if (lifecycleHidden && !sleepImage.isNull()) {
        auto shot = sleepShot;
        shot.dark = darkTheme;
        const auto off = sleep::look(preferences, true, sleepStatusPick(true));
        shot.design = off.design;
        shot.tile = off.tile;
        shot.place = sleep::place(preferences, book->sleepPositions(), off);
        sleepBackdrop(off, sleepImage.size(), shot, true);
        if (!sleep::followsReading(preferences) && !shot.image.isNull())
            portraitSleepSnapshot(shot);
        return shot;
    }
    return captureSleepScreen(true);
}

sleep::Details Reader::sleepDetails()
{
    sleep::Details details;
    details.title = session->title();
    details.author = session->author();
    details.chapter = session->chapterTitle();
    details.clock = clockText();
    // The letter uses the reader's chosen face; private text needs it registered.
    details.font = preferences.value("default_font_face").toString(kobalt::defaultFontFace);
    registerPickerFonts(details.font);
    details.greeting = preferences.value(sleep::greetingKey).toString();
    details.left = sleepDuration(book->estimates().bookMilliseconds,
                                 remainingTime::approximate(preferences));
    loadTodayReading();
    details.todayMilliseconds =
            qMax<qint64>(0, todayReadingFinished) + book->readingDayMilliseconds();
    return details;
}

void Reader::loadTodayReading()
{
    if (!book)
        return;
    const auto day = book->readingDay();
    if (todayReading.valid()) {
        if (todayReading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            if (todayReadingDate != day)
                todayReadingFinished = -1;
            return;
        }
        todayReadingFinished = todayReading.get();
    }
    if (todayReadingDate == day)
        return;
    todayReadingDate = day;
    todayReadingFinished = -1;
    const auto directory = book->paths().directory;
    const auto opening = book->readingOpeningId();
    todayReading = std::async(std::launch::async, [directory, day, opening] {
        return ReadingHistory::dayTotal(directory, day, opening);
    });
}

Qt::ScreenOrientation Reader::readingOrientation() const
{
    return services.rotatesReaderCanvas
            ? orientation->manual()
            : kobalt::shownOrientation(QGuiApplication::primaryScreen());
}

sleep::Snapshot Reader::privateSleepSnapshot(bool poweredOff)
{
    auto snapshot = sleep::privateSnapshot(page->size(), preferences, sleepPreviewSample(),
                                           sleep::followsReading(preferences), poweredOff,
                                           sleepStatusPick(poweredOff));
    // Nickel can change orientation after handoff. A later power screen keeps
    // the direction captured when the reader went to sleep.
    snapshot.orientation =
            lifecycleHidden && !sleepImage.isNull() ? sleepOrientation : readingOrientation();
    if (!sleep::followsReading(preferences))
        portraitSleepSnapshot(snapshot);
    snapshot.place = sleep::place(preferences, book->sleepPositions(),
                                  sleep::Look{ snapshot.design, snapshot.mode, snapshot.tile });
    // Transparent artwork keeps its style, but never reveals the reading page.
    if (sleep::design(preferences) == sleep::Design::Overlay && !sleepOverlay.isNull())
        sleep::drawOverlay(snapshot.image, sleepOverlay);
    return snapshot;
}

sleep::Snapshot Reader::captureSleepScreen(bool poweredOff)
{
    // Privacy must also cover Stock, previews, modal dialogs and unavailable pages.
    if (privateSleepScreen())
        return privateSleepSnapshot(poweredOff);
    // RGB32 needs four bytes per pixel. Bound the optional capture to 16 MiB;
    // oversized viewports keep Nickel's power screen instead.
    const qint64 pixels = qint64(page->width()) * page->height();
    const auto *modal = QApplication::activeModalWidget();
    const bool foreground = !modal || modal == this || isAncestorOf(modal);
    auto look = sleep::look(preferences, poweredOff, sleepStatusPick(poweredOff));
#ifdef KOBALT_SCENARIO_PLAYER
    if (scenario::sleepPersistenceOptions().mode >= 0) {
        look.mode = sleep::Mode(scenario::sleepPersistenceOptions().mode);
        look.design = sleep::legacyDesign(look.mode, look.tile);
    }
#endif
    if (look.mode == sleep::Mode::Stock || !presentation->supportsSleepScreen() || !isVisible()
        || !foreground || pixels <= 0 || pixels > 4 * 1024 * 1024 || !readyForPresentation()
        || appearanceEdit.panelOpen() || session->temporaryTypography())
        return {};
    const QSize sleepSize = sleep::followsReading(preferences)
            ? page->size()
            : QSize(qMin(page->width(), page->height()), qMax(page->width(), page->height()));
    sleep::Snapshot snapshot;
    sleepBackdrop(look, sleepSize, snapshot, poweredOff);
    if (snapshot.image.isNull())
        return {};
    // A book marked as finished is done, wherever its last page sits.
    const int percent = book->finishedHere() ? 100 : session->statsPercent(statsUseWholeVolume());
    snapshot.orientation = readingOrientation();
    snapshot.percent = percent;
    // Progress percentages with one decimal show the same decimal when asleep.
    if (headerfooter::decimalPercentages(preferences))
        snapshot.percentTenths =
                book->finishedHere() ? 1000 : session->statsPercentTenths(statsUseWholeVolume());
    snapshot.progress = strings::get("sleep.percent_read").arg(sleepPercentText(snapshot, true));
    snapshot.remaining = sleepTimeLeft(book->estimates(statsUseWholeVolume()).bookMilliseconds,
                                       remainingTime::approximate(preferences));
    snapshot.dark = darkTheme;
    snapshot.percent = percent;
    snapshot.tile = look.tile;
    snapshot.design = look.design;
    snapshot.place = sleep::place(preferences, book->sleepPositions(), look);
    snapshot.details = sleepDetails();
    if (!snapshot.coverArea.isEmpty() && sleepCoverSource.isFile()) {
        snapshot.coverPath = sleepCoverSource.absoluteFilePath();
        snapshot.coverBytes = sleepCoverSource.size();
        snapshot.coverModified = sleepCoverSource.lastModified().toMSecsSinceEpoch();
    }
    if (!sleep::followsReading(preferences))
        portraitSleepSnapshot(snapshot);
    return snapshot;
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
    if (orientation) {
        orientation->freeze();
    }
    if (pageScrubber)
        pageScrubber->cancel();
    if (lifecycleHidden || closing)
        return;
    // Sleep takes over the save. Its eventual reply must not resume the old Exit on wake.
    const auto sleepRequest = ++closeRequest;
    sleepSaveRequest = sleepRequest;
    sleepSave = SleepSave::Waiting;
    sleepSavePosition = session->state().value("position").toString();
    clearPendingExit();
    const bool color = hasColorDisplay();
    if (externalScreenVisible)
        sleepNeedsImageCleanup = true;
    else if (viewingImage)
        sleepNeedsImageCleanup = viewerHasImage;
    else if ((sleepGallery && sleepGallery->isVisible())
             || (sleepEditor && sleepEditor->isVisible()) || activityOpen())
        sleepNeedsImageCleanup = sleepViewNeedsImageCleanup(*this, color);
    else
        sleepNeedsImageCleanup = page->needsImageCleanup(color);
    session->cancelPendingTurn();
    book->sleepReading(preferences);
    auto snapshot = captureSleepScreen();
    sleepOrientation = snapshot.orientation;
    sleepProgress = snapshot.progress;
    sleepRemaining = snapshot.remaining;
    sleepPercent = snapshot.percent;
    activeSleepTile = snapshot.tile;
    sleepBattery = services.battery();
    const auto status = sleepBattery.fullyCharged ? SleepStatus::Charged
            : sleepBattery.charging               ? SleepStatus::Charging
                                                  : SleepStatus::Sleeping;
    sleepShot = snapshot;
    sleepShot.image = {};
    sleepImage = sleepDesignImage(std::move(snapshot.image), sleepShot, sleepBattery.percent,
                                  status, &sleepUnderlay);
    if (privateSleepScreen()) {
        // Cover the reader before any save pumps events. If the native handoff
        // fails, this opaque frame remains instead of exposing the reading page.
        privateSleepFrame = new QLabel(this);
        privateSleepFrame->setObjectName("privateSleepFrame");
        privateSleepFrame->setAttribute(Qt::WA_OpaquePaintEvent);
        privateSleepFrame->setGeometry(rect());
        privateSleepFrame->setScaledContents(true);
        privateSleepFrame->setPixmap(QPixmap::fromImage(sleepImage));
        privateSleepFrame->show();
        privateSleepFrame->raise();
    }
    services.cancelAnimation();
    page->animationDirection = 0;
    platform::cancelRefreshAnimation(this);
    appearanceEdit.clearContinuation();
    lifecycleHidden = true;
    clockTimer->stop();
    if (statusTimer)
        statusTimer->stop();
    // As Nickel does when the device sleeps, the progress transaction ends
    // the host's reading session and saves its time. A sleep with an
    // unchanged position writes no progress; the drain below then ends the
    // session in a short transaction of its own. Keep the sleep interval
    // intact so a short sleep can resume the same local session.
    QPointer<Reader> guard(this);
    mainthread::blocking("native sleep save");
    QElapsedTimer saveDeadline;
    saveDeadline.start();
    saveNativeProgress();
    // This result means no progress write began. Another Nickel writer can
    // hold the database for a moment. Retry only that failure, within the
    // sleep budget; other failures and progress conflicts keep their policy.
    while (book->nativeSaveResult().status() == NativeSaveResult::Status::BusyBeforeWrite
           && saveDeadline.elapsed() < 2500) {
        QEventLoop retry;
        QTimer::singleShot(
                int(qBound(qint64(1), qint64(2500) - saveDeadline.elapsed(), qint64(100))), &retry,
                &QEventLoop::quit);
        connect(this, &QObject::destroyed, &retry, &QEventLoop::quit);
        retry.exec(QEventLoop::ExcludeUserInputEvents);
        if (!guard || closeRequest != sleepRequest || !lifecycleHidden)
            return;
        saveNativeProgress();
    }
    {
        mainthread::AllowBlocking allow("native progress");
        book->drainReadingSave([guard, sleepRequest](NativeActivityResult result) {
            if (guard && guard->sleepSaveRequest == sleepRequest
                && guard->sleepSave == SleepSave::Waiting) {
                guard->sleepSave =
                        result == NativeActivityResult::Failed ? SleepSave::Retry : SleepSave::Idle;
                guard->recoverSleepSave();
            }
        });
    }
    if (!guard || closeRequest != sleepRequest || !lifecycleHidden)
        return;
    checkpoint();
    // A device can stay asleep until its battery runs out, so the last sync
    // time cannot wait for the book to close. The sleep sync below starts
    // after this point; finishKosync() queues its time.
    kosyncClient->persistSyncTime();
    // Fold waiting saves into the main profile file before a long sleep.
    bookmarks->flush();
    highlights->flush();
    kobalt::storage::checkpointProfile();
    flushDiagnostics(1000);
    closeSearch();
    dismissLookup();
    hideKosyncOpening();
    dismissKosyncEditors();
    if (kosyncPage) {
        kosyncPage->clearPassword();
        kosyncPage->setStatus(kosyncMessage, false);
    }
    kosyncStarted = false;
    if (kosyncDialog) {
        kosyncDialog->hide();
        kosyncDialog->deleteLater();
        kosyncDialog = nullptr;
    }
    refreshRenderNotice();
    if (syncDialog)
        syncDialog->hide();
    if (finishDialog)
        finishDialog->hide();
    // The power saver turns Wi-Fi off once the sleep sync has ended.
    flushKosync([this] { saveWifiPowerAtSleep(); }, kosyncClient->schedule().onSleepWake);
    // Keep the page on screen until Nickel's sleep view replaces it, as in
    // Nickel's own reader. sleepViewReady() submits that view.
}

void Reader::prepareWake()
{
    if (lifecycleHidden && !isVisible())
        presentation->pauseBackground(true);
}

void Reader::updateSleepBattery(const BatteryStatus &battery)
{
    if (!lifecycleHidden || sleepImage.isNull()) {
        return;
    }
    if (battery.charging == sleepBattery.charging
        && battery.fullyCharged == sleepBattery.fullyCharged
        && ((!battery.charging && !battery.fullyCharged)
            || battery.percent == sleepBattery.percent)) {
        return;
    }
    sleepBattery = battery;
    const auto status = battery.fullyCharged ? SleepStatus::Charged
            : battery.charging               ? SleepStatus::Charging
                                             : SleepStatus::Sleeping;
    // Paint over the status in the retained frame. Reusing the composed background
    // avoids another cover decode or another dimming pass while asleep.
    const auto area =
            repaintSleepStatus(sleepImage, sleepUnderlay, sleepShot, battery.percent, status);
    if (area.isEmpty())
        return;
    if (privateSleepFrame)
        privateSleepFrame->setPixmap(QPixmap::fromImage(sleepImage));
    if (!isVisible())
        presentation->updateSleepScreen(sleepImage, area);
}

void Reader::cancelWake()
{
    if (lifecycleHidden && !isVisible())
        presentation->resumeBackground();
}

void Reader::sleepViewReady()
{
    // As a page of another window, the reader stays in its page while that
    // window covers it with its sleep view.
    if (!lifecycleHidden || (isWindow() ? !isVisible() : isHidden()))
        return;
    const bool presented = !sleepImage.isNull()
            && presentation->presentSleepScreen(sleepImage, sleepOrientation,
                                                sleepNeedsImageCleanup);
    if (!presented && privateSleepScreen())
        return;
    // Hiding a top-level window immediately submits the backing store
    // underneath it. Paint Nickel's sleep view first, or that store still
    // contains the library. Do not pump unrelated events during handoff.
    setProperty("reader_preparing_handoff", true);
    presentation->resumeAndRepaintBackground();
    setProperty("reader_preparing_handoff", false);
    // Custom frames request their own waveform; Nickel's stock view keeps
    // the full-screen handoff refresh.
    setProperty("reader_sleep_clean_pending", !presented);
    setProperty("reader_sleep_handoff", true);
    presentation->hideReader(this);
    setProperty("reader_sleep_handoff", false);
}

void Reader::wakeReader()
{
    delete privateSleepFrame.data();
    cancelWifiPowerAtSleep();
    cancelKosync();
    kosyncStarted = false;
    kosyncWaking = true;
    syncCoordinator->resetBackgroundFailures();
    sleepImage = {};
    presentation->clearSleepScreen();
    setProperty("reader_sleep_clean_pending", false);
    const bool menuStayedVisible = lifecycleHidden && topControls->isVisible();
    if (lifecycleHidden) {
        statusPickDue = true;
        displayedMinute = {};
        wakePositionEpoch = book->advancePositionSaveEpoch();
    }
    lifecycleHidden = false;
    if (!closing && !exitPending)
        session->pauseHybridTurnPreparation(false);
    if (sleep::uses(preferences, sleep::Mode::Overlay))
        prepareSleepOverlay();
    // A random wallpaper may change with every sleep. A named one is already
    // decoded, so wake does not decode it again.
    {
        const auto custom = sleep::custom(preferences);
        const auto random = [](const sleep::Layer &layer) {
            return layer.backdrop == sleep::Mode::Wallpaper && layer.wallpaper.isEmpty();
        };
        if (sleep::design(preferences) == sleep::Design::Custom
            && (random(custom.sleep) || (!custom.same && random(custom.off))))
            prepareSleepWallpapers();
    }
    QTimer::singleShot(0, this, [this] { synchronizeKosync(); });
    if (finishDialog)
        finishDialog->show();
    // Showing the reader's own window again flushes it before its widgets
    // repaint. Hold that flush back until the repaint below. A reader that is
    // a page of another window is shown by that window, which may already
    // have done so: its next flush must reach the screen.
    if (isWindow())
        setProperty("reader_preparing_wake", true);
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
    QTimer::singleShot(0, this, [this] {
        for (auto *widget : findChildren<QWidget *>())
            QCoreApplication::sendPostedEvents(widget, QEvent::UpdateLater);
        QCoreApplication::sendPostedEvents(this, QEvent::UpdateLater);
        // Qt posts the frame request to the top-level window.
        QCoreApplication::sendPostedEvents(window(), QEvent::UpdateRequest);
        setProperty("reader_preparing_wake", false);
        if (!lifecycleHidden && isVisible())
            repaint();
    });
}

void Reader::saveNativeProgress()
{
    // Nickel's Volume API runs here only at lifecycle boundaries.
    mainthread::AllowBlocking allow("native progress");
    if (!book->canWriteNative() || session->image().isNull() || !session->error().isEmpty()
        || appearanceEdit.panelOpen() || importingProgress || syncDialog) {
        return;
    }
    const auto anchor = session->state().value("position").toString();
    if (anchor.isEmpty()
        || (anchor == savedNativeAnchor && session->page() == savedNativePage
            && session->pages() == savedNativePages
            && session->statsPercent(statsUseWholeVolume()) == savedNativePercent)) {
        return;
    }
    QString error;
    const auto location = session->savedNativePosition(&error);
    const auto result = book->writeNative(location, error, statsUseWholeVolume());
    if (result.status() == NativeSaveResult::Status::Conflict) {
        return;
    }
    QJsonObject state;
    book->checkpoint(&state, true);
    if (result.saved()) {
        savedNativeAnchor = anchor;
        savedNativePage = session->page();
        savedNativePages = session->pages();
        savedNativePercent = session->statsPercent(statsUseWholeVolume());
    }
}

void Reader::progressTick()
{
    if (closing || exportRunning || exitProgress != ExitProgress::Normal)
        return;
    if (services.suspended() || book->deviceTransition() || !isVisible()) {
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

QVector<QWidget *> Reader::popups() const
{
    // Header and footer and the field list cover the panels, under every other pop-up.
    return { imageViewer.built(),
             annotationPopover.built(),
             headerFooterView,
             fieldChooser,
             busyNotice,
             brightnessNotice,
             annotationModeNotice,
             fontDefaultDialog.data(),
             textSizeDialog.data(),
             swipeLimitsDialog.data(),
             swipeLimitsDialog ? swipeLimitsDialog->keypadDialog() : nullptr,
             settingsSheet.data(),
             kosyncPage ? kosyncPage->editorDialog.data() : nullptr,
             bookmarkList.built() ? bookmarkList.built()->pinDialog() : nullptr,
             bookmarkList.built() ? bookmarkList.built()->pinHelpDialog() : nullptr,
             kosyncDialog.data(),
             linkDialog.data(),
             debugDialog.data(),
             syncDialog.data(),
             finishDialog.data(),
             refreshPopup.data(),
             wordScopePopup.data(),
             sleepPopup.data(),
             pageNavigationPopup.data(),
             tapZonesPopup.data(),
             menuGesturePopup.data(),
             longPressPopup.data(),
             navigationBarPopup.data(),
             chapterGroupsPopup.data(),
             menuViewPopup.data(),
             tappableLinksPopup.data(),
             annotationInteractionPopup.data(),
             marksActions.data(),
             removeDialog.data(),
             annotationExporter ? annotationExporter->dialog() : nullptr,
             customReplaceDialog.data(),
             annotationErrorDialog.data(),
             formattingWarningDialog.data(),
             memoryLimitWarningDialog.data(),
             settingsWriteErrorDialog.data(),
             wordNotice,
             closeSaveError.data() };
}

bool Reader::popup(QObject *object) const
{
    for (auto *widget : popups())
        if (widget && widget == object)
            return true;
    return false;
}

void Reader::raisePopups()
{
    if (raisingPopups)
        return;
    raisingPopups = true;
    for (auto *widget : popups())
        if (widget && widget->isVisible())
            widget->raise();
    raisingPopups = false;
}

bool Reader::event(QEvent *event)
{
    // Qt can already be delivering a batch of posted events when input
    // queues a command. Apply it before this window starts a queued paint.
    if (event->type() == lightCommandEventType()) {
        dispatchLightGesture();
        return true;
    }
    if (event->type() == QEvent::UpdateRequest)
        prepareFrame();
    return QWidget::event(event);
}

// Qt posts each frame request to the top-level window. The reader is that
// window, or a page inside it, such as a page of Nickel's view stack. Its
// refresh hints for the frame must be set before the window paints.
void Reader::prepareFrame()
{
    dispatchLightGesture();
    if (isVisible()) {
        setProperty("reader_navigation_dismissal", false);
        if (flashAfterZenSwitch && !settingsVisible() && !appearanceEdit.applying()) {
            flashAfterZenSwitch = false;
            requestFlash("zen-mode");
        }
        // Opening just the bars leaves the picture underneath unchanged.
        // Check before Zen views reuse the opening hint to group their updates.
        const bool openingBars = property("reader_controls_opening").toBool()
                && topControls->isVisible() && !seekOpen && !platform::isPageTurnRefresh(this);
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
            setProperty("reader_controls_opening", true);
        zenViewPainted = zenView;
        zenSettingsPainted = zenSettings;
        const bool panelVisible = navigation && navigation->isVisible() && topControls->isVisible()
                && navigationActive >= 0;
        // Compare completed frames, not the action that requested a close.
        // Appearance edits keep their panel until the asynchronous apply ends.
        const bool panelClosed = navigationPanelPainted && !panelVisible;
        navigationPanelPainted = panelVisible;
        if (panelClosed) {
            const auto overlays = popups();
            const bool overlayVisible =
                    std::any_of(overlays.cbegin(), overlays.cend(), [](const QWidget *widget) {
                        return widget && widget->isVisible();
                    });
            const bool dismissed = navigation && navigation->isVisible() && topControls->isVisible()
                    && !sheetOpen() && !readingToolOpen() && !bookmarkList.shown() && !seekOpen
                    && !session->busy() && !closeSaveError && !services.suspended()
                    && !overlayVisible;
            setProperty("reader_navigation_dismissal", dismissed);
            setProperty("reader_navigation_dismissal_plain", pageTextOnly(page->image));
        }
        // Later paints can expose the picture again. Keep those partial
        // updates restricted to text pages.
        setProperty("reader_plain_controls",
                    !appearanceEdit.panelOpen() && !settingsVisible() && !choices.shown()
                            && !chapterGraph.shown() && !linkReturn->isVisible()
                            && !dictionaryPanel.shown() && !searchPanel.shown() && !linksActive()
                            && !lookupPending && !acknowledgmentsVisible() && !bookmarkList.shown()
                            && !lightPopup->isVisible() && !busyNotice->isVisible() && !syncDialog
                            && !kosyncDialog && !finishDialog && !annotationErrorDialog
                            && !formattingWarningDialog && !memoryLimitWarningDialog
                            && !settingsWriteErrorDialog && !closeSaveError && !services.suspended()
                            && (openingBars || pageTextOnly(page->image)));
        // These panels hold text and line controls. Changes inside them can
        // use a partial refresh; showing the whole panel keeps its policy.
        QWidget *partialPanel = nullptr;
        if (lightPopup->isVisible()) {
            partialPanel = lightPopup;
        } else if (appearanceEdit.panelOpen() && menu->isVisible() && !busyNotice->isVisible()
                   && !choices.shown()) {
            partialPanel = menu;
        }
        QRect partialControls = partialPanel
                ? QRect(partialPanel->mapTo(this, QPoint()), partialPanel->size())
                : QRect();
        // A margin change redraws the preview above the panel without a flash.
        if (partialPanel == menu && appearancePreview && appearancePreview->isVisible())
            partialControls |= appearancePreview->geometry();
        setProperty("reader_partial_controls", partialControls);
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

bool Reader::eventFilter(QObject *watched, QEvent *event)
{
    // The overlay's pointers are being replaced; see rebuildOverlay().
    if (rebuildingOverlay)
        return false;
    const auto type = event->type();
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
    if (bookmarkList.is(watched) && type == QEvent::Hide) {
        closeMarksActions();
        // Bookmarks reopen on their list, not on a word.
        if (allWords)
            allWords->hide();
        if (wordPage)
            wordPage->hide();
    }
    if ((type == QEvent::ShowToParent || type == QEvent::HideToParent)
        && (watched == topControls || watched == bottomControls || watched == general)) {
        updateReadingMenuTime();
    }
    // A show event arrives before the first paint of the shown control.
    if (controlsStale && type == QEvent::Show
        && (watched == topControls || watched == bottomControls || watched == menu
            || watched == general || choices.is(watched) || chapterGraph.is(watched)))
        syncStaleControls();
    if (type == QEvent::Show
        && (watched == topControls || watched == general || choices.is(watched)
            || dictionaryPanel.is(watched) || searchPanel.is(watched) || linkPanel.is(watched)
            || watched == linkDialog || watched == syncDialog || watched == kosyncDialog
            || watched == finishDialog)) {
        book->pauseLocalPace();
    }
    // The menu shows a clock and can show time left. Both rest while only the
    // page is visible and no field needs them.
    if (type == QEvent::Show && watched == topControls && clockTimer && isVisible()
        && !services.suspended()) {
        session->requestPagination();
        startClock();
        book->minuteTick();
        updateMenuStatus(true);
    }
    if (type == QEvent::Hide && watched == topControls && statusTimer)
        syncStatusTimer();
    // The sheet and the chooser are built separately, on first use. Either
    // can exist without the other.
    if (watched == menu && type == QEvent::Hide) {
        if (fieldChooser)
            fieldChooser->hide();
        if (headerFooterView)
            headerFooterView->hide();
    }
    if ((watched == brightnessNotice || watched == annotationModeNotice || watched == wordNotice)
        && type == QEvent::Hide && isVisible() && !lifecycleHidden && !closing && !exportRunning
        && !exitPending && !services.suspended()) {
        requestFlash(watched == brightnessNotice     ? "light-swipe"
                             : watched == wordNotice ? "word-feedback"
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
    if ((type == QEvent::KeyPress || type == QEvent::KeyRelease) && isVisible() && !lifecycleHidden
        && !services.suspended() && takesPageKeys()) {
        auto *key = static_cast<QKeyEvent *>(event);
        // Nickel also sends Left and Right when its on-screen cursor keys are tapped.
        auto *focus = QApplication::focusWidget();
        const bool cursorArrow = (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)
                && (qobject_cast<QLineEdit *>(focus) || qobject_cast<QTextEdit *>(focus));
        const int direction = cursorArrow ? 0 : services.pageButtonDirection(key);
        if (direction) {
            // Consume both events before a sheet's input barrier handles them.
            if (type == QEvent::KeyPress) {
                if (!closing && !book->deviceTransition() && services.remoteKeyActivity)
                    services.remoteKeyActivity(this, key);
                if (!key->isAutoRepeat())
                    pageButton(direction, quint32(key->timestamp()), true, key->key());
            }
            event->accept();
            return true;
        }
    }
    // While a panel's changes apply, its controls ignore input. Disabling
    // them instead would repaint the whole visible panel in disabled colors,
    // one more screen update before it closes.
    const bool controlInput = type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease
            || type == QEvent::MouseButtonDblClick || type == QEvent::MouseMove
            || type == QEvent::TouchBegin || type == QEvent::TouchUpdate || type == QEvent::TouchEnd
            || type == QEvent::KeyPress || type == QEvent::KeyRelease || type == QEvent::Shortcut;
    if (controlInput && !rotationTarget.isEmpty()) {
        auto *target = qobject_cast<QWidget *>(watched);
        if (target && (target == this || isAncestorOf(target))) {
            event->accept();
            return true;
        }
    }
    if (controlInput && imageViewer.shown()) {
        auto *target = qobject_cast<QWidget *>(watched);
        if (target && (target == this || isAncestorOf(target)) && !imageViewer.is(target)
            && !imageViewer->isAncestorOf(target)) {
            event->accept();
            return true;
        }
    }
    if (controlInput && isVisible() && chromeView()) {
        auto *target = qobject_cast<QWidget *>(watched);
        if (target && (target == this || isAncestorOf(target))) {
            bool inPopup = false;
            for (auto *view : popups())
                if (view && view->isVisible() && (view == target || view->isAncestorOf(target))) {
                    inPopup = true;
                    break;
                }
            // Only the sheet and any confirmation above it accept reader
            // input. Host controls such as Screenshot remain independent.
            if (!inPopup) {
                event->accept();
                return true;
            }
        }
    }
    if (appearanceEdit.applying() && controlInput) {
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
    if (controlInput && rotationButton
        && (rotationButtons.contains(rotationButton) || rotationButton == autoRotateOption
            || rotationButton == lockRotationOption)
        && rotationControlsBlocked()) {
        event->accept();
        return true;
    }
    if (watched == menu && type == QEvent::Paint) {
        schedulePreviewWarm();
    }
    // Panels declare their placement through geometry. The reading status strip
    // owns its separator, including when an existing panel moves or closes.
    if (watched->parent() == this && dynamic_cast<ui::Panel *>(watched)
        && (type == QEvent::Show || type == QEvent::Hide || type == QEvent::Move
            || type == QEvent::Resize)
        && !statusBoundaryPending) {
        statusBoundaryPending = true;
        QTimer::singleShot(0, this, [this] {
            statusBoundaryPending = false;
            syncStatusBoundary();
        });
    }
    // Panels are raised as they open, and a panel created later starts
    // above older widgets. Either can cover a centred pop-up, so put the
    // visible pop-ups back on top whenever another child moves up.
    if ((type == QEvent::ZOrderChange || type == QEvent::Show) && watched->parent() == this
        && !popup(watched))
        raisePopups();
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
        if (inWindow && isVisible() && choosingTypography && choices.shown()
            && !fontDefaultDialog) {
            QPointF point;
            if (!pressPoint(point))
                return QWidget::eventFilter(watched, event);
            const auto openingMenu = [&](const QPushButton *button) {
                return button->isVisible() && button->isEnabled()
                        && QRect(button->mapToGlobal(QPoint()), button->size())
                                   .contains(point.toPoint());
            };
            if (!openingMenu(toolbarButtons.light) && !openingMenu(toolbarButtons.settings)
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
    if (!kobalt::diagnosticsActive())
        return;
    auto fields = openingStages;
    fields["show_ms"] = showing.nsecsElapsed() / 1e6;
    // Count panels already attached when the first reading page paints.
    fields["panel_preparation"] = QStringLiteral("upfront");
    fields["panels_built"] = builtPieces();
    fields["widgets"] = findChildren<QWidget *>().size();
    if (openingStarted.isValid())
        fields["total_ms"] = openingStarted.nsecsElapsed() / 1e6;
    kobalt::diagnostic("reader-shown", fields, false);
}

void Reader::locateText(const QString &text, std::function<void(QPoint)> found)
{
    auto settled = std::make_shared<bool>(false);
    QPointer<Reader> guard(this);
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
        QPointer<Reader> guard(this);
        kobalt::qt::later(20, this, [guard, hit, found, attempt] {
            if (guard)
                guard->locateOnPage(hit, found, attempt + 1);
        });
        return;
    }
    QPointer<Reader> guard(this);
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
    QPointer<Reader> guard(this);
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
    kobalt::diagnostic("reader-visible");
    // The first show ends the opening once the page has painted.
    if (!shownOnce) {
        shownOnce = true;
        // Clear the loading screen with the first page flush.
        requestFlash("book-open");
        if (!showing.isValid())
            showing.start();
        kobalt::ui::afterNextPaint(page, [this] {
            pagePainted = true;
            reportShown();
            if (!recordedOpening)
                recordOpening();
            showStartupNotice();
            if (services.firstPagePainted) {
                services.firstPagePainted([guard = QPointer<Reader>(this)] {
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
        orientation->start(kobalt::shownOrientation(QGuiApplication::primaryScreen()));
        if (!services.systemRotation && !services.desktopUi) {
            orientation->prepareQuarterTurn = [guard = QPointer<Reader>(this)](auto turn) {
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
        QTimer::singleShot(0, this, [this] {
            if (!recordedOpening && pagePainted)
                recordOpening();
        });
}

void Reader::hideEvent(QHideEvent *event)
{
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
    book->stopReading(closing || exitPending || lifecycleHidden);
    appearanceEdit.clearContinuation();
    closeSearch();
    services.cancelAnimation();
    page->animationDirection = 0;
    platform::cancelRefreshAnimation(this);
    // A native browser temporarily covers the lookup. Keep the same word and
    // definition page ready for when its full-screen view closes.
    restoringBrowserLookup =
            property("kobalt_native_browser").toBool() && !dictionaryPanel.hidden();
    if (!restoringBrowserLookup)
        dismissLookup();
    kobalt::diagnostic("reader-hidden");
    if (light)
        lightPopup->hide();
    if (orientation) {
        orientation->prepareQuarterTurn = {};
        // Nickel can hide the parent page outside the explicit sleep handoff.
        orientation->stop(lifecycleHidden && !closing);
    }
    presentation->resumeBackground();
    resizeTimer.stop();
    page->setViewportTransition(false);
    resizePending = false;
    setUpdatesEnabled(true);
    QWidget::hideEvent(event);
}

kobalt::SafeArea Reader::safeArea(QSize screen) const
{
    return services.safeArea ? services.safeArea(screen.isEmpty() ? size() : screen)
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
    if (!isVisible() || closing || lifecycleHidden || page->image.isNull() || target == size()) {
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
    if (!pendingRotation || lifecycleHidden || closing)
        return;
    // Applying the orientation normally delivers resizeEvent before returning.
    // A host can also decline the turn. Keep input usable at the actual size.
    QPointer<Reader> guard(this);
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
    const auto *settings = appearanceSession();
    const int columns = preferences.value("two_columns_landscape").toBool(false)
                    && bodySize().width() > bodySize().height()
            ? 2
            : 1;
    const int gap =
            qRound(settings->fontSize()
                   * preferences.value("column_spacing_percent").toInt(defaultColumnSpacingPercent)
                   / 100.0);
    return { settings->fontSize(), settings->spacing(),
             QMargins(settings->margin(), settings->topMargin(), settings->margin(),
                      settings->bottomMargin()),
             columns, gap };
}

void Reader::resizeEvent(QResizeEvent *)
{
    const bool prepared = rotationTarget == size();
    cancelRotation();
    // The host can restore portrait before it removes the landscape reader.
    // Cover the whole reader, including its header and footer, for that frame.
    if (closing && (exitPaper || property("reader_preparing_handoff").toBool())) {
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
    // Panels that place themselves, such as the dictionary, read the band.
    setProperty("reader_safe_top", safe.top);
    annotationFrame.clear();
    annotationPopover.hideIfBuilt();
    if (isVisible() && window()->windowHandle() && window()->windowHandle()->isExposed()
        && !page->image.isNull() && updatesEnabled()) {
        // Kobo Qt replaces the backing store when the screen turns. Keep
        // painting the current page until reflow finishes, or the new buffer
        // reaches the panel as black while the engine is busy.
        resizePending = true;
        const auto viewport = bodySize();
        kobalt::diagnostic(
                "reader-resize-begin",
                { { "width", width() },
                  { "height", height() },
                  { "viewport_width", viewport.width() },
                  { "viewport_height", viewport.height() },
                  { "main_busy", session->busy() },
                  { "preview_busy", appearanceEdit.preview() && appearanceEdit.preview()->busy() },
                  { "updates_enabled", updatesEnabled() },
                  { "resize_pending", resizePending } });
    }
    lightPopup->hide();
    if (!restoringBrowserLookup)
        dismissLookup();
    header->setGeometry(0, 0, width(), page->topHeight());
    header->setVisible(page->topHeight() > 0);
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
        navigation->setInlineStatus(isShortHeight(height(), ui::density()));
    }
    if (marksActions) {
        marksActions->setGeometry(rect());
        marksActions->fitCard();
    }
    topControls->setGeometry(0, 0, width(),
                             navigation ? navigation->toolbarHeight()
                                        : metrics::panel::toolbarHeight);
    bottomControls->setGeometry(metrics::panel::footer(size()));
    fitAppearance();
    placePieces();
    fitSettings();
    // Full-screen views start below the camera band, as the menu does.
    const auto safeRect = rect().adjusted(0, safe.top, 0, -safe.bottom);
    if (acknowledgments)
        acknowledgments->setGeometry(safeRect);
    // Activity covers the same area as the All presets screen.
    if (activityOpen())
        activityView->setGeometry(textPresetGalleryBounds());
    busyNotice->setGeometry(rect());
    busyNotice->card()->fitToWidth(
            qMin<int>(metrics::notice::cardWidth, width() - 2 * metrics::notice::sideClearance));
    busyNotice->centerCard();
    brightnessNotice->centerIn(size());
    annotationModeNotice->centerIn(size());
    placeWordNotice();
    if (syncDialog)
        syncDialog->setGeometry(rect());
    if (kosyncDialog)
        kosyncDialog->setGeometry(rect());
    if (finishDialog)
        finishDialog->setGeometry(rect());
    if (closeSaveError)
        closeSaveError->setGeometry(rect());
}

void Reader::placePieces(const QWidget *only)
{
    const auto placing = [only](const QWidget *piece) { return piece && (!only || piece == only); };
    const auto safe = safeArea();
    // Full-screen views start below the camera band, as the menu does.
    const auto safeRect = rect().adjusted(0, safe.top, 0, -safe.bottom);
    if (placing(imageViewer.built()))
        imageViewer->setGeometry(safeRect);
    if (placing(chapterGraph.built())) {
        if (navigation)
            chapterGraph->setAvailableHeight(navigation->contentBottom(size())
                                             - navigation->toolbarHeight());
        chapterGraph->resize(width(), chapterGraph->height());
    }
    if (placing(choices.built()))
        choices->setGeometry(rect());
    if (placing(searchPanel.built()))
        searchPanel->setGeometry(safeRect);
    if (placing(bookmarkList.built())) {
        const int bookmarkTop = navigation ? navigation->statusHeight() : 0;
        bookmarkList->setGeometry(0, bookmarkTop, width(),
                                  (navigation ? navigation->contentBottom(size()) : height())
                                          - bookmarkTop);
    }
}

bool Reader::canReload() const
{
    return openingSaveState == OpeningSaveState::Inactive && !exitPending && !closeSaveError
            && !closing;
}

void Reader::closeEvent(QCloseEvent *event)
{
    // The host disposes this window from the opening save's completion.
    // A window close during the save or its Retry prompt must not hand off the book.
    if (openingSaveState != OpeningSaveState::Inactive) {
        event->ignore();
        return;
    }
    if (imageViewer.shown())
        imageViewer->closeImage();
    session->cancelPendingTurn();
    appearanceEdit.clearContinuation();
    closeSearch();
    dismissLookup();
    if (light)
        lightPopup->hide();
    if (!closing) {
        event->ignore();
        if (exitPending || closeSaveError)
            return;
        kobalt::diagnostic("exit-requested");
        if (!closingTimes.started.isValid())
            closingTimes.started.start();
        event->ignore();
        exitPending = true;
        session->pauseHybridTurnPreparation(true);
        QElapsedTimer stopping;
        stopping.start();
        book->stopReading(true);
        closingTimes.add("session", stopping);
        diagnostic("exit-session-stopped", { { "elapsed_ms", double(stopping.elapsed()) } });
        if (topControls->isVisible() || appearanceEdit.panelOpen() || settingsVisible())
            dismissControls();
        finishExit();
        return;
    }
    if (!closeWithoutSaving && privateSleepScreen()) {
        // The accepted close no longer takes input. Drain any earlier backdrop
        // write before handing the anonymous snapshot to the host.
        mainthread::AllowBlocking allow("closing reader");
        presentation->saveSleepScreen(exitSleepSnapshot);
    }
#ifdef KOBALT_SCENARIO_PLAYER
    if (!closeWithoutSaving && !privateSleepScreen()
        && scenario::sleepPersistenceOptions().mode >= 0) {
        QElapsedTimer sleepDispatch;
        sleepDispatch.start();
        presentation->saveSleepScreen(exitSleepSnapshot);
        closingTimes.add("sleep_dispatch", sleepDispatch);
    }
#endif
    exitSleepSnapshot = {};
    setProperty("reader_exit_clean_pending", true);
    setProperty("reader_preparing_handoff", true);
    // Restore orientation while Home is paused, then repaint its backing store
    // before making it visible.
    if (orientation) {
        orientation->stop();
    }
    presentation->resumeAndRepaintBackground();
    setProperty("reader_preparing_handoff", false);
    QElapsedTimer step;
    step.start();
    publishClosedBook();
    book->releaseNative(!closeWithoutSaving && exitProgress != ExitProgress::LocalOnly);
    closingTimes.add("session", step);
    session->updated = {};
    session->printedLabelsChanged = {};
    session->renderProgressChanged = {};
    session->turnBoundary = {};
    session->idle = {};
    renderNoticeTimer.stop();
    busyNotice->setDelayedProgress(false, 0, 0);
    if (cacheEviction) {
        // Debug mode: nothing is kept for a quick return, and the engine
        // worker removes the cache before the host releases the book.
        session->evictDocumentCache(cacheEviction == 2, book->paths().documentCache(),
                                    book->paths().previews());
        if (finished)
            finished(nullptr);
    } else if (finished) {
        finished(session->retained());
    }
    QWidget::closeEvent(event);
}

bool Reader::rotationControlsBlocked() const
{
    return session->busy() || (appearanceEdit.edited() && appearanceEdit.preview()->busy());
}

void Reader::updateOrientationBlock()
{
    if (orientation)
        orientation->setBlocked(lifecycleHidden || services.suspended() || topControls->isVisible()
                                || session->busy() || (imageViewer.shown())
                                || appearanceEdit.panelOpen() || bool(syncDialog)
                                || bool(kosyncDialog) || bool(finishDialog)
                                || bool(annotationErrorDialog) || bool(formattingWarningDialog)
                                || bool(memoryLimitWarningDialog) || bool(settingsWriteErrorDialog)
                                || dictionaryPanel.shown() || searchPanel.shown() || linksActive()
                                || lookupPending);
}

void Reader::closeSearch()
{
    ++searchEpoch;
    pendingSearchHit = {};
    session->cancelSearch();
    const bool searchOpen = searchPanel.shown();
    if (searchOpen)
        returnToSearchResults = false;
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
    if (session->busy() || appearanceEdit.applying()) {
        return;
    }
    if (appearanceEdit.panelOpen() || settingsVisible()) {
        appearanceEdit.request(AppearanceDestination::Seek);
        if (settingsVisible()) {
            applySettings();
        } else {
            finishPreview();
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
    updateLinkReturn();
    pageScrubber->showCurrentPage();
}

void Reader::updateSearchOrigin(bool reset)
{
    if (reset) {
        searchOriginal = session->state().value("position").toString();
        searchOriginalPrintedPage = session->currentPrintedPosition();
        searchOriginalPage = session->bookPage();
    }
    searchPanel->setOrigin(!searchOriginal.isEmpty(), searchOriginalPage,
                           publisherPagesEnabled() ? searchOriginalPrintedPage : QString());
}

void Reader::refreshSearchPagination()
{
    if (!searchPanel.built() || searchOriginal.isEmpty())
        return;
    // The reader may already be visiting a hit when the whole book is ready.
    if (searchOriginal == session->state().value("position").toString()) {
        searchOriginalPage = session->bookPage();
        updateSearchOrigin(false);
    } else {
        const auto origin = searchOriginal;
        session->bookmarkPages({ origin },
                               [guard = QPointer<Reader>(this), origin](QVector<int> pages) {
                                   if (!guard || !guard->searchPanel.built()
                                       || guard->searchOriginal != origin || pages.value(0, -1) < 0)
                                       return;
                                   guard->searchOriginalPage = pages.first();
                                   guard->updateSearchOrigin(false);
                               });
    }
    searchPanel->refreshPagination(session->chapters());
}

void Reader::openSearch(const QString &query, bool resume)
{
    session->cancelPendingTurn();
    if (!isVisible() || lifecycleHidden || closing || services.suspended() || session->busy()
        || appearanceEdit.panelOpen() || appearanceEdit.applying())
        return;
    if (query.isEmpty())
        dismissLookup();
    else
        clearAnnotationDraft();
    const bool zenMenu = zenMode() && topControls->isVisible();
    returnToSearchResults = false;
    dismissControls(false);
    session->prepareSearch();
    searchPanel->setExcerptFont(bookFace());
    searchPanel->setChapters(session->chapters());
    const auto safe = safeArea();
    searchPanel->setGeometry(rect().adjusted(0, safe.top, 0, -safe.bottom));
    updateSearchOrigin(!query.isEmpty() || searchOriginal.isEmpty());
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
    return linkPending || bool(linkDialog) || (linkPanel.shown());
}

bool Reader::sheetOpen() const
{
    return appearanceEdit.panelOpen() || settingsVisible() || choices.shown();
}

bool Reader::positionPromptOpen() const
{
    return syncDialog || kosyncDialog || finishDialog;
}

bool Reader::readingToolOpen() const
{
    return chapterGraph.shown() || lightPopup->isVisible() || dictionaryPanel.shown()
            || searchPanel.shown() || acknowledgmentsVisible() || linksActive() || lookupPending;
}

void Reader::dismissLinkConfirmation()
{
    if (linkDialog) {
        linkDialog->hide();
        linkDialog->deleteLater();
        linkDialog.clear();
    }
}

void Reader::dismissLinks()
{
    ++*linkEpoch;
    linkPending = false;
    if (linkPanel.built()) {
        const bool wasVisible = linkPanel.shown();
        linkPanel->dismiss();
        if (wasVisible) {
            requestFlash("footnote");
            page->update();
        }
    }
    dismissLinkConfirmation();
}

void Reader::updateLinkReturn()
{
    if (!linkReturn)
        return;
    // Cancelling reveal can restore the controls used by the Return action.
    if (revealingLinks)
        syncLinkDiscovery();
    const bool available = (returnToSearchResults || !linkHistory.isEmpty()) && !session->busy()
            && !lifecycleHidden && !closing && !linksActive() && !lookupPending
            && !settingsVisible() && !acknowledgmentsVisible() && !bookmarkList.shown()
            && !lightPopup->isVisible() && !syncDialog && !kosyncDialog && !finishDialog
            && (bottomControls->isVisible()
                || (topControls->isVisible() && !menu->isVisible()
                    && (navigation || !chapterGraph.shown())))
            && !choices.shown() && !searchPanel.shown() && !dictionaryPanel.shown();
    linkReturnAvailable = available;
    linkReturn->setText(strings::get(returnToSearchResults ? "search_panel.back_to_results"
                                                           : "reader.return_to_passage"));
    linkReturn->setVisible(available);
    const int footerHeight = metrics::panel::footerHeight
            + (available ? metrics::links::returnHeight + metrics::panel::footerGap : 0);
    bottomControls->setGeometry(0, height() - footerHeight, width(), footerHeight);
    syncNavigation();
}

bool Reader::openLink(QPoint point, bool direct, quint32 sourceTime)
{
    if (session->busy() || closing || lifecycleHidden || services.suspended() || syncDialog
        || kosyncDialog || finishDialog)
        return false;
    if (point.x() < 0 || point.x() >= page->width() || point.y() < 0
        || point.y() >= page->height() - page->topHeight() - page->bottomHeight())
        return false;
    const auto links = session->pageLinks();
    const auto mode =
            direct ? preferences.value("tappable_links").toString("footnotes") : QString("all");
    const auto hit = linkAtPoint(links, point, mode, int(metrics::links::revealPadding),
                                 direct ? 0 : ui::px(6));
    if (hit.index >= 0) {
        const auto &link = links[hit.index];
        const auto bounds = hit.bounds;
        const bool verifyNote = direct && link.kind == LinkKind::Unresolved
                && (mode == "footnotes" || !bounds.contains(point));
        const QPoint pagePoint = point + QPoint(0, page->topHeight());
        dismissLookup();
        linkPending = true;
        // A link chosen in reveal mode opens like a held link, over the page
        // alone. Restoring the toolbars would cover the link's sheet.
        hideRevealedLinks(false);
        syncNavigation();
        const auto epoch = ++*linkEpoch;
        if (orientation)
            orientation->setBlocked(true);
        QPointer<Reader> guard(this);
        kobalt::ui::PanelTiming timing("footnote");
        // A lookup that cannot start, or whose page is gone before it ends,
        // must not leave the reader waiting for a link.
        const auto abandon = [guard, token = linkEpoch, epoch] {
            if (!guard || token->load() != epoch)
                return;
            guard->linkPending = false;
            guard->dismissLookup();
            guard->updateOrientationBlock();
            guard->updateLinkReturn();
        };
        const bool started = session->linkDetails(
                link.source,
                [guard, bounds, timing, verifyNote, pagePoint, rectangles = link.rectangles,
                 sourceTime](const kobalt::LinkDetails &details) mutable {
                    if (!guard || guard->lifecycleHidden || guard->services.suspended())
                        return;
                    timing.stage("details");
                    auto *reader = guard.data();
                    reader->linkPending = false;
                    if (verifyNote && details.kind != kobalt::LinkKind::Footnote) {
                        reader->dismissLookup();
                        reader->tapPage(pagePoint, sourceTime, false);
                        return;
                    }
                    if (details.kind == kobalt::LinkKind::None) {
                        reader->dismissLookup();
                        reader->updateLinkReturn();
                        return;
                    }
                    if (verifyNote)
                        reader->page->mark(rectangles);
                    if (details.kind == kobalt::LinkKind::Passage) {
                        reader->goToPassage(details.target);
                    } else if (details.kind == kobalt::LinkKind::Website) {
                        auto *dialog = new kobalt::WebsiteDialog(reader);
                        reader->linkDialog = dialog;
                        dialog->browserAvailable = [reader] {
                            return reader->services.browserAvailable();
                        };
                        dialog->openBrowser = [reader](const QUrl &url) {
                            return !reader->closing && !reader->lifecycleHidden
                                    && !reader->services.suspended()
                                    && reader->services.openBrowser(url, reader,
                                                                    BrowserMode::Modal);
                        };
                        dialog->dismissed = [reader] {
                            reader->dismissLookup();
                            reader->updateLinkReturn();
                        };
                        dialog->open(details.target);
                        textRefresh(dialog);
                    } else {
                        reader->linkPanel->setCardMode(
                                ReadingCard::availableFor(reader->size(), readingPpi.load()),
                                reader->readingCardsExpanded());
                        if (details.kind == kobalt::LinkKind::Footnote) {
                            reader->linkPanel->setTextStyle(
                                    reader->bookFace(), reader->settingsDictionaryFontFace,
                                    reader->settingsDictionaryFontSize,
                                    appearance::dictionaryTextAlignment(
                                            reader->settingsDictionaryAlignment));
                        }
                        reader->linkPanel->open(
                                details,
                                bounds.translated(reader->page->mapTo(
                                        reader, QPoint(0, reader->page->topHeight()))),
                                reader->readingCardArea());
                        timing.finish(reader->linkPanel.built());
                        textRefresh(reader->linkPanel.built());
                    }
                    reader->updateOrientationBlock();
                    reader->updateLinkReturn();
                },
                [token = linkEpoch, epoch] { return token->load() == epoch; }, verifyNote, abandon);
        if (!started) {
            abandon();
            return false;
        }
        // Unmarked references that need to be notes get feedback only after confirmation.
        if (!verifyNote)
            page->mark(link.rectangles);
        return true;
    }
    return false;
}

Reader::LinkVisit Reader::currentVisit(bool pinnedShortcut) const
{
    return { session->state().value("position").toString(), session->bookPage(),
             (session->chapterTitle().isEmpty() ? strings::get("reader.reading")
                                                : session->chapterTitle())
                     .toUpper(),
             pinnedShortcut, session->currentPrintedPosition() };
}

void Reader::goToPassage(const QString &target, bool pinnedShortcut)
{
    if (target.isEmpty() || session->busy() || closing || lifecycleHidden || services.suspended()) {
        return;
    }
    const auto origin = currentVisit(pinnedShortcut);
    if (!session->goTo(target)) {
        return;
    }
    pendingPassage = origin;
    dismissLookup();
    dismissControls();
    refresh();
}

void Reader::dismissLookup(bool keepGesture)
{
    if (wordNotice)
        wordNotice->hide();
    annotationModeHide.stop();
    if (annotationModeNotice)
        annotationModeNotice->hide();
    dismissLinks();
    ++lookupEpoch;
    lookupPending = false;
    restoringBrowserLookup = false;
    dictionaryVisit = {};
    dictionaryHistory.clear();
    ++savedLookupEpoch;
    if (keepGesture)
        page->invalidateHoldTarget();
    else
        page->cancelHold();
    brightnessHide.stop();
    if (brightnessNotice)
        brightnessNotice->hide();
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

void Reader::dismissDictionary()
{
    if (annotationMode)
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
    persistAppliedSetting(qt::object({ { key, preferences.value(key) } }),
                          qt::object({ { key, expanded } }));
    syncStatusBoundary();
    requestFlash("reading card resize");
}

void Reader::showDictionaryVisit(bool record)
{
    if (wordNotice)
        wordNotice->hide();
    dictionaryPanel->setChoices(dictionary->choices());
    dictionaryPanel->setBookFont(bookFace());
    dictionaryPanel->setCardMode(ReadingCard::availableFor(size(), readingPpi.load()),
                                 readingCardsExpanded());
    dictionaryPanel->open(dictionaryVisit.query, dictionaryVisit.result, lookupBounds,
                          !dictionaryHistory.isEmpty(), dictionaryVisit.page,
                          dictionaryVisit.definitionWord, readingCardArea(), lookupVertical);
    updateLookupSavedState(record);
}

void Reader::restoreBrowserLookup()
{
    if (!restoringBrowserLookup || !isVisible() || session->busy() || resizeTimer.isActive())
        return;
    restoringBrowserLookup = false;
    annotationDraft->refreshGeometry([this, epoch = lookupEpoch] {
        if (epoch != lookupEpoch || dictionaryPanel.hidden())
            return;
        const auto &geometry = annotationDraft->geometry();
        QRect bounds;
        for (const auto &rect : geometry.rectangles)
            bounds = bounds.united(rect);
        lookupBounds = bounds.translated(page->mapTo(this, QPoint(0, page->topHeight())));
        lookupVertical = geometry.vertical;
        dictionaryPanel->setCardMode(ReadingCard::availableFor(size(), readingPpi.load()),
                                     readingCardsExpanded());
        dictionaryPanel->reposition(lookupBounds, readingCardArea(), lookupVertical);
        paintAnnotationDraft();
    });
}

void Reader::lookupSelection()
{
    if (annotationDraft->range().start.isEmpty() || annotationDraft->range().end.isEmpty())
        return;
    const auto epoch = ++lookupEpoch;
    lookupPending = true;
    updateOrientationBlock();
    updateLinkReturn();
    QPointer<Reader> guard(this);
    kobalt::ui::PanelTiming timing("dictionary");
    session->textRange(
            annotationDraft->range().start, annotationDraft->range().end,
            [guard, epoch, timing](TextRange range) mutable {
                if (!guard || guard->lookupEpoch != epoch || guard->lifecycleHidden
                    || guard->services.suspended())
                    return;
                timing.stage("range");
                guard->lookupPending = false;
                const auto query = range.text.simplified();
                if (query.isEmpty()) {
                    guard->updateOrientationBlock();
                    guard->updateLinkReturn();
                    return;
                }
                QRect bounds;
                const auto &geometry = guard->annotationDraft->geometry();
                for (const auto &rect : geometry.rectangles)
                    bounds = bounds.united(rect);
                guard->lookupVertical = geometry.vertical;
                guard->lookupBounds = bounds.translated(
                        guard->page->mapTo(guard, QPoint(0, guard->page->topHeight())));
                const auto result = guard->dictionary->lookup(guard->book->identity(), query);
                if (!guard || guard->lookupEpoch != epoch || guard->lifecycleHidden)
                    return;
                timing.stage("lookup");
                timing.field("chars", result.html.size());
                guard->dictionaryHistory.clear();
                guard->dictionaryVisit = { query, result };
                guard->lookupContext = range.context;
                guard->lookupPosition = range.start;
                guard->showDictionaryVisit();
                timing.finish(guard->dictionaryPanel.built());
                guard->syncAnnotationControls();
                guard->updateOrientationBlock();
                guard->updateLinkReturn();
            },
            true);
}

QDateTime Reader::localDateTime() const
{
    return services.localDateTime ? services.localDateTime() : QDateTime::currentDateTime();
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
        displayedClock = services.clock ? services.clock() : QString();
        displayedMinute = minute;
        clockUsesDesktopFill = desktopFill;
    }
    return displayedClock;
}

void Reader::resumeReadingClock()
{
    if (!isVisible() || lifecycleHidden || closing || services.suspended() || !clockTimer
        || !clockTimer->isActive())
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
    using kobalt::headerfooter::Field;
    for (const auto field : page->chrome.slotFields)
        if (field == Field::ChapterTimeLeft || field == Field::BookTimeLeft)
            return true;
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
    navigation = std::make_unique<kobalt::reader::Navigation>(this, toolbarComposition);
    // A new Text tab has no sample face yet, so the next sync sets it.
    navigationFontFace.clear();
    navigation->setScrubber(pageScrubber);
    navigation->setStatusVisible(!hideNativeStatus());
    // Stats takes its padding and edges when it is built.
    topControls->setGeometry(0, 0, width(), navigation->toolbarHeight());
    topControls->layout()->activate();
    for (auto *panel :
         { static_cast<kobalt::ui::Panel *>(menu), static_cast<kobalt::ui::Panel *>(lightPopup) })
        panel->setEdges(navigation->panelEdge());
    navigation->returnRequested = [this] { linkReturn->click(); };
    navigation->stayRequested = [this] {
        if (returnToSearchResults)
            returnToSearchResults = false;
        else
            linkHistory.clear();
        updateLinkReturn();
    };
    navigation->activated = [this](kobalt::NavigationDestination destination) {
        activateNavigation(destination);
    };
    navigation->zenStatsToggled = [this] { toggleZenStats(); };
    // Where Contents goes when it is built: Navigation keeps the bar
    // directly under it. Stacking the bar there now means it never moves.
    navigation->bottomBar()->stackUnder(pinnedBookmarks);
}

void Reader::activateNavigation(kobalt::NavigationDestination destination)
{
    using Nav = kobalt::NavigationDestination;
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
        } else if (appearanceEdit.panelOpen() || settingsVisible()) {
            appearanceEdit.request(target);
            if (settingsVisible())
                applySettings();
            else
                finishPreview();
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
    if (restoreControls && !lifecycleHidden && !closing) {
        topControls->show();
        bottomControls->show();
    }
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
    bottomControls->hide();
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
            && features::enabled(preferences, features::HighlightLinks) && !annotationMode
            && !session->busy() && !lifecycleHidden && !closing && !services.suspended()
            && !sheetOpen() && !readingToolOpen() && !positionPromptOpen() && !menu->isVisible()
            && !bookmarkList.shown();
    if (revealingLinks
        && (!available || revealedPosition != session->state().value("position").toString()))
        hideRevealedLinks();
    if (available && !revealingLinks && topControls->isVisible())
        pageScrubber->setLinksAction(
                strings::get("reader.highlight_links").arg(links.size()),
                services.phoneLayout ? strings::get("reader.highlight_links_short") : QString());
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
        linkDiscoveryHint = new ui::InterfaceLabel(
                strings::get("reader.tap_revealed_link").toUpper(), linkDiscovery);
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
        auto *settings = appearanceEdit.edited() && appearanceEdit.ready()
                ? appearanceEdit.preview()
                : session;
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
        const bool imageSuggestion = !imageSuggestionDismissed && !annotationMode && !imageFootnote
                && !session->busy() && !lifecycleHidden && !closing && !services.suspended()
                && !lookupPending && !linksActive() && !dictionaryPanel.shown() && !syncDialog
                && !kosyncDialog && !finishDialog && !imageTarget.isEmpty();
        pageScrubber->setImageAction(imageSuggestion ? strings::get("image.zoom_suggestion")
                                                     : QString());
        QString returnText, returnNote, compactReturnText, returnChapter;
        if (linkReturnAvailable && returnToSearchResults) {
            returnText = strings::get("search_panel.back_to_results");
        } else if (linkReturnAvailable && !linkHistory.isEmpty()) {
            const auto &visit = linkHistory.last();
            const auto printed = publisherPagesEnabled() ? visit.printedPage : QString();
            const auto number = !printed.isEmpty() ? printed
                    : visit.page >= 0              ? QString::number(visit.page + 1)
                                                   : QString();
            if (number.isEmpty()) {
                returnText = strings::get("reader.return_to_passage");
            } else {
                const bool screen = printed.isEmpty() && publisherPagesEnabled();
                returnText = strings::get(screen ? "reader.return_screen" : "reader.return_page")
                                     .arg(number);
                if (services.phoneLayout || active == int(Nav::Stats))
                    compactReturnText = strings::get(screen ? "reader.screen_number"
                                                            : "search_panel.page_number")
                                                .arg(number);
            }
            returnChapter = visit.chapter;
            if (!returnChapter.isEmpty())
                returnNote = strings::get("reader.jumped_from_chapter").arg(returnChapter);
        }
        pageScrubber->setReturnAction(returnText, returnNote,
                                      services.phoneLayout ? compactReturnText : QString());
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
                { bottomControls, menu, chapterGraph.built(),
                  // Closed, the bar stacks under it. Before Contents is built,
                  // that is the place Contents will take: under the pins.
                  cover                          ? cover
                          : bookmarkList.shown() ? static_cast<QWidget *>(bookmarkList.built())
                          : choices.built()      ? static_cast<QWidget *>(choices.built())
                                                 : static_cast<QWidget *>(pinnedBookmarks),
                  cover || chapters || bookmarkList.shown(),
                  topControls->isVisible() && !searchPanel.shown() && !acknowledgmentsVisible(),
                  !session->busy() && !appearanceEdit.applying(), services.lightAvailable(), active,
                  returnText, topActions, general, lightPopup, returnNote, compactReturnText,
                  returnChapter, seekOpen && !zen,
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
                  annotationMode, bookmarkList.shown(), zenStats,
                  int(book->sessionReadingMilliseconds() / 60000), book->sessionPageTurns(),
                  estimates.chapterMilliseconds < 0
                          ? -1
                          : int(qMax<qint64>(1, (estimates.chapterMilliseconds + 30000) / 60000)),
                  estimates.learningPace, !features::enabled(preferences, features::Bookmarks),
                  searchPanel.shown(), showProgress ? session->mainPercent() : -1,
                  progressCaption.toUpper(), showProgress ? session->mainProgress() : 0,
                  showProgress ? session->chapterTicks() : QVector<double>{} });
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
        if (!settingsSheet || !settingsSheet->isVisible())
            headerFooterView->raise();
    }
    if (searchPanel.shown()) {
        const auto safe = safeArea();
        searchPanel->setGeometry(rect().adjusted(0, navigation->statusHeight(), 0, -safe.bottom));
        searchPanel->raise();
    }
    // Use the current toolbar and tab bounds, including after rotation.
    syncPinnedBookmarks();
}

void Reader::showControls()
{
    const bool topVisible = topControls->isVisible();
    const bool opening = !topVisible && !bottomControls->isVisible();
    kobalt::ui::PanelTiming timing("menu");
#ifdef KOBALT_POCKETBOOK_TAP_TRACE
    pbtrace::mark("menu-enter");
#endif
    session->cancelPendingTurn();
    if (opening) {
        // A page turn can defer control updates until after its first paint,
        // and skips them while the menu is hidden. Opening the menu needs the
        // completed page's navigation state now.
        if (controlsStale)
            syncStaleControls();
        else
            syncReadingControls();
#ifdef KOBALT_POCKETBOOK_TAP_TRACE
        pbtrace::mark("controls-ready");
#endif
        flashAfterMenu = property("reader_dark").toBool();
        if (flashAfterMenu) {
            requestFlash("menu-open");
        }
    }
    dismissLinks();
    linkReturn->hide();
    updateMenuStatus();
#ifdef KOBALT_POCKETBOOK_TAP_TRACE
    pbtrace::mark("status-ready");
#endif
    if (orientation)
        orientation->setBlocked(true);
    platform::requestRefresh(page, platform::RefreshIntent::ReadingPage);
    topControls->show();
    bottomControls->show();
    if (!topVisible) {
        topControls->raise();
    }
    if (!navigation) {
        bottomControls->raise();
    }
    updateLinkReturn();
    syncNavigation();
    if (!appearanceEdit.panelDestination() && !zenMode()) {
        switch (pageNavigation::menuView(preferences)) {
        case pageNavigation::MenuView::Seek:
            if (!navigateAvailable())
                break;
            seekOpen = true;
            chapterGraph.hideIfBuilt();
            syncNavigation();
            if (!pageScrubber->selecting())
                pageScrubber->showCurrentPage();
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
#ifdef KOBALT_POCKETBOOK_TAP_TRACE
    pbtrace::mark("navigation-ready");
#endif
    syncAnnotationControls();
    if (opening) {
        // The display submits disjoint bars separately. Paint their completed
        // frame together so they appear in one screen update.
        setProperty("reader_controls_opening", true);
        update();
#ifdef KOBALT_POCKETBOOK_TAP_TRACE
        pbtrace::mark("menu-built");
#endif
        timing.finish(topControls);
#ifdef KOBALT_POCKETBOOK_TAP_TRACE
        if (qEnvironmentVariableIsSet("KOBALT_PB_TAP_TRACE"))
            ui::afterNextPaint(topControls, [] { pbtrace::mark("menu-painted"); });
#endif
    }
}

void Reader::dismissControls(bool returnToPage)
{
    setProperty("reader_navigation_dismissal", false);
    if (pageScrubber)
        pageScrubber->cancel();
    hideRevealedLinks();
    lightPopup->hide();
    chapterGraph.hideIfBuilt();
    if (appearanceEdit.applying())
        return;
    if (settingsVisible() || appearanceEdit.panelOpen()) {
        appearanceEdit.request(AppearanceDestination::Reading);
        if (settingsVisible())
            applySettings();
        else
            finishPreview();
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
    bottomControls->hide();
    appearanceEdit.discard();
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
    appearanceEdit.request(AppearanceDestination::Light);
    choices.hideIfBuilt();
    if (settingsVisible())
        applySettings();
    else if (appearanceEdit.panelOpen())
        finishPreview();
    else {
        menu->hide();
        // Keep Light pending so the controls do not reopen the default view.
        showControls();
        appearanceEdit.clearDestination();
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
    const QPointer<Reader> guard(this);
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
                    QJsonObject state;
                    book->checkpoint(&state, true);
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
        for (const auto &item : actions)
            actionsMenu->action(item.name)->setEnabled(bool(item.triggered));
        actionsMenu->setObjectName("chapterActions");
        actionsMenu->setProperty("reader_standard_modal", true);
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
                            const auto origin = currentVisit();
                            if (session->goTo(position)) {
                                pendingPassage = origin;
                                dismissControls();
                            }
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
        const auto origin = currentVisit();
        if (auxiliary ? session->goTo(value) : session->goToChapter(value.toInt())) {
            pendingPassage = origin;
            dismissControls();
        }
    };
    choosingTypography = false;
    menu->hide();
    bottomControls->hide();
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
    appearanceEdit.request(AppearanceDestination::Stats);
    choices.hideIfBuilt();
    if (settingsVisible())
        applySettings();
    else if (appearanceEdit.panelOpen())
        finishPreview();
    else {
        appearanceEdit.clearDestination();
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
    bottomControls->hide();
    const bool showActivity =
            book->tracksReadingHistory() && features::enabled(preferences, features::Activity);
    if (showActivity)
        chapterGraph->activityRequested = [this] { openActivity(); };
    else
        chapterGraph->activityRequested = {};
    // Keep the last summary until the new one arrives, so the row does not
    // blank and redraw on every visit. A changed summary replaces it.
    chapterGraph->setActivity(showActivity ? activityCaption : QString());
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
        loadActivity();
    refresh();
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
            || chapterGraph.is(view) || view == general || view == menu || view == sleepGallery
            || view == sleepEditor || view == textPresetGallery || view == activityView) {
            return true;
        }
    }
    return false;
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
    if (!session->temporaryTypography() || closing || exportRunning || lifecycleHidden
        || services.suspended() || !isVisible())
        return {};
    const auto source = session->state();
    QJsonObject result;
    for (const auto *key :
         { "page", "pages", "next_page", "position", "font_face", "default_font_face",
           "embedded_font_count", "continues_before", "continues_after" })
        result[QLatin1String(key)] = source.value(QLatin1String(key));
    result["busy"] = busy();
    result["benchmark_typography"] = true;
    result["page_start"] = session->pageStart();
    result["forward_turns"] = session->benchmarkForwardTurns();
    result["backward_turns"] = session->benchmarkBackwardTurns();
    return result;
}

bool Reader::benchmarkCommand(int command, int argument, const QString &anchor)
{
    if (!session->temporaryTypography() || closing || exportRunning || lifecycleHidden
        || services.suspended() || !isVisible() || !isEnabled() || busy()
        || appearanceEdit.panelOpen() || appearanceEdit.applying()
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
    if (resizePending || closeSaveError)
        return;
    if (imageViewer.shown())
        return;
    if ((direction != -1 && direction != 1) || !isEnabled() || !isVisible() || lifecycleHidden
        || services.suspended() || closing || appearanceEdit.applying())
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
    if (userInput && physicalKey && services.buttonControls) {
        const auto actions = preferences.value(pageButtons::preferenceKey).toObject();
        const bool invertLandscape = (physicalKey == Qt::Key_F23 || physicalKey == Qt::Key_F24)
                && width() > height() && actions.value(pageButtons::invertLandscapeKey).toBool();
        // Without saved actions the native direction already follows rotation.
        const bool rotated =
                !actions.isEmpty() && services.pageButtonsRotated && services.pageButtonsRotated();
        for (const auto &button :
             pageButtons::held(services.buttonControls(), rotated != invertLandscape)) {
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
    if (userInput && services.einkRefreshPreview && services.einkRefreshPreview()
        && page->deferSweepInput([this, direction, sourceTime, clock] {
               turnPage(direction, sourceTime, true, clock);
           }))
        return;
    if (annotationSaving) {
        return;
    }
    if (pageScrubber)
        pageScrubber->cancel();
    kobalt::diagnosticInput();
    if (positionPromptOpen() || closeSaveError || annotationErrorDialog || formattingWarningDialog
        || memoryLimitWarningDialog || settingsWriteErrorDialog || !session->canTurn() || closing
        || exitPending || lifecycleHidden || services.suspended() || book->deviceTransition()
        || appearanceEdit.panelOpen() || appearanceEdit.applying())
        return;
    if (!pageTurnClock.isValid())
        pageTurnClock.start();
    const qint64 delivered =
            services.inputMilliseconds ? services.inputMilliseconds() : pageTurnClock.elapsed();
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
    if (!annotationMode && !session->busy() && direction > 0 && !session->continuesAfter()
        && session->nextPage() == session->page() && book->offerFinish()) {
        turnStarted.invalidate();
        showFinishChoice();
        return;
    }
    if (session->turn(direction)) {
        if (annotationMode) {
            if (annotationDrag.active() && annotationDrag.pageAction)
                finishAnnotationDrag(true);
            else
                annotationDraft->invalidate();
            if (std::exchange(annotationPageActionFailed, false))
                annotationShowActionsPending = false;
            annotationPopover.hideIfBuilt();
        }
        ++savedHighlightEpoch;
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
}

void Reader::toggleBookmark()
{
    if (!features::enabled(preferences, features::Bookmarks))
        return;
    if (session->busy())
        return;
    const auto &list = bookmarks->bookmarks();
    for (int i = 0; i < list.size(); ++i)
        if (list[i].pinned() && bookmarks->page(i) == session->page()) {
            askRemoveBookmark(list[i].position);
            return;
        }
    if (bookmarks->toggle(session->page()) != kobalt::BookmarkSession::Toggle::Removed)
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
    if (closing || exportRunning || lifecycleHidden || !isVisible() || session->busy()
        || session->pages() <= 0 || syncDialog || finishDialog || services.suspended()
        || book->deviceTransition())
        return;
    recordedOpening = true;
    if (!kosyncStarted)
        synchronizeKosync();
    // A newer synced position waits for the reader's choice. The first page
    // is on screen, so the local save is queued, not waited for.
    save(true, true);
}

void Reader::finishExit()
{
    if (!exitPending || closing || exportRunning || closeSaveError || session->busy()
        || appearanceEdit.panelOpen() || appearanceEdit.applying() || appearanceEdit.finishPending()
        || lifecycleHidden || services.suspended())
        return;
    if (finishDialog || annotationErrorDialog || settingsWriteErrorDialog)
        return;
    if (exitProgress != ExitProgress::LocalOnly && services.nickelSyncing
        && !book->deviceTransition() && services.nickelSyncing()) {
        showExitSyncWait();
        return;
    }
    clearExitSyncWait();
    if (exitProgress != ExitProgress::LocalOnly && !book->deviceTransition()) {
        book->observeProgress();
        if (book->pendingProgress()) {
            showProgressChoice();
            return;
        }
    }
    if (exitProgress != ExitProgress::LocalOnly && !finishChoiceResolved && book->offerFinish()) {
        showFinishChoice();
        return;
    }
    resumeReloadFreeze();
    if (!closingTimes.started.isValid())
        closingTimes.started.start();
    diagnostic("exit-save-ready", { { "elapsed_ms", double(closingTimes.started.elapsed()) } });
    if (privateSleepScreen())
        exitSleepSnapshot = privateSleepSnapshot(true);
    exportRunning = true;
    dismissProgressChoice();
#ifdef KOBALT_SCENARIO_PLAYER
    if (scenario::sleepPersistenceOptions().mode >= 0) {
        QElapsedTimer sleepCapture;
        sleepCapture.start();
        exitSleepSnapshot = captureSleepScreen();
        closingTimes.add("sleep_capture", sleepCapture);
    }
#endif
    book->stopReading(true);
    setEnabled(false);
    closeStage.start();
    closeCheckpointSaved = false;
    closeBusySince.invalidate();
    const auto request = ++closeRequest;
    // Invalidate this close attempt on timeout. A native write that has already
    // started still owns its completion and may have committed the reading time.
    qt::later(7000, this, [this, request] {
        if (request != closeRequest || !exportRunning || closing || lifecycleHidden)
            return;
        diagnostic("exit-save-timeout",
                   { { "request", double(request) },
                     { "native_time_pending", book->readingSavePending() },
                     { "local_save_pending", book->savesPending() } },
                   DiagnosticSeverity::Warning);
        failExit(request, {}, SaveErrorView::Cause::TimedOut);
    });
    saveExit(request);
}

void Reader::saveExit(quint64 request)
{
    if (request != closeRequest || !exportRunning || lifecycleHidden)
        return;
    // Writer completion and GUI acknowledgement are different barriers. Wait
    // for both before allowing destruction or reporting a failed annotation.
    if (appliedSettingWrites > 0 || annotationSaving || bookmarks->saving() || highlights->saving()
        || book->savesPending() || (annotationExporter && annotationExporter->writing())) {
        saveWait.after([this, request] { saveExit(request); });
        return;
    }
    if (bookmarks->hasFailedSave() || highlights->hasFailedSave()) {
        failExit(request, strings::get("annotations.change_not_saved"));
        return;
    }
    diagnostic("exit-checkpoint-start", { { "pending_wait_ms", double(closeStage.elapsed()) } });
    QElapsedTimer checkpointTimer;
    checkpointTimer.start();
    book->checkpointForClose([this, request, checkpointTimer](bool saved) {
        if (request != closeRequest || !exportRunning || lifecycleHidden)
            return;
        diagnostic("exit-checkpoint-end",
                   { { "elapsed_ms", double(checkpointTimer.elapsed()) }, { "saved", saved } });
        closingTimes.add("checkpoint", closeStage);
        closeStage.restart();
        if (!saved) {
            failExit(request);
            return;
        }
        closeCheckpointSaved = true;
        if (exitProgress == ExitProgress::LocalOnly) {
            save(true, true, false);
            flushKosync([this, request] { finishExitSaved(request); },
                        kosyncClient->schedule().onClose);
            return;
        }
        diagnostic("exit-native-queued");
        session->nativePosition([this, request](const QString &location, const QString &error) {
            finishExitNative(request, location, error);
        });
    });
}

void Reader::finishExitNative(quint64 request, const QString &location, const QString &error)
{
    if (request != closeRequest || !exportRunning || lifecycleHidden)
        return;
    if (services.nickelSyncing && !book->deviceTransition() && services.nickelSyncing()) {
        ++closeRequest;
        exportRunning = false;
        setEnabled(true);
        showExitSyncWait();
        return;
    }
    closingTimes.add("native", closeStage);
    closeStage.restart();
    const QPointer<Reader> guard(this);
    // As Nickel's reader does, the progress transaction ends the host's
    // reading session and saves its time. finishReading() then saves only
    // what that write did not carry, before the reader closes.
    const auto result = [&] {
        mainthread::AllowBlocking allow("final native progress before storage handoff");
        return book->writeNative(location, error, statsUseWholeVolume());
    }();
    closingTimes.add("native", closeStage);
    closeStage.restart();
    // This result means no progress write began. After a book opens, Nickel's
    // idle-priority event thread writes the session's start events and can
    // hold the database for seconds while the device is busy. Retry only that
    // failure, within the sleep budget, before asking the reader, and keep the
    // GUI thread free between attempts.
    if (result.status() == NativeSaveResult::Status::BusyBeforeWrite) {
        if (!closeBusySince.isValid())
            closeBusySince.start();
        if (closeBusySince.elapsed() < 2500) {
            qt::later(100, this, [this, request, location, error] {
                finishExitNative(request, location, error);
            });
            return;
        }
    }
    if (result.status() == NativeSaveResult::Status::Conflict) {
        exportRunning = false;
        ++closeRequest;
        setEnabled(true);
        showProgressChoice();
        return;
    }
    if (result.failed()) {
        failExit(request, result.message());
        return;
    }
    // Without a progress write, this ends the session in a short transaction.
    mainthread::AllowBlocking allow("final native progress before storage handoff");
    book->finishReading([this, guard, request](NativeActivityResult activityResult) {
        if (!guard || request != closeRequest || !exportRunning || lifecycleHidden)
            return;
        closingTimes.add("session", closeStage);
        closeStage.restart();
        if (!activityCompleted(activityResult)) {
            failExit(request);
            return;
        }
        book->markRecent();
        // Keep the verified native baseline with the final local checkpoint.
        book->checkpointForClose([this, guard, request](bool saved) {
            if (!guard || request != closeRequest || !exportRunning || lifecycleHidden)
                return;
            closingTimes.add("checkpoint", closeStage);
            if (!saved) {
                failExit(request);
                return;
            }
            save(true, true, false);
            flushKosync([this, request] { finishExitSaved(request); },
                        kosyncClient->schedule().onClose);
        });
    });
}

void Reader::finishExitSaved(quint64 request)
{
    if (request != closeRequest || !exportRunning || lifecycleHidden)
        return;
    if (localStorageSavePending()
        || (exitProgress != ExitProgress::LocalOnly && book->readingSavePending())) {
        saveWait.after([this, request] { finishExitSaved(request); });
        return;
    }
    closing = true;
    close();
}

void Reader::transitionSaveError(std::function<void()> retry, std::function<void()> discard)
{
    if (closeSaveError)
        return;
    setEnabled(true);
    auto *notice = new SaveErrorView(this, {}, true);
    closeSaveError = notice;
    notice->secondaryButton()->hide();
    notice->setGeometry(rect());
    const auto request = closeRequest;
    const auto dismiss = [this, notice] {
        notice->hide();
        notice->deleteLater();
        closeSaveError.clear();
        setEnabled(false);
    };
    connect(notice->primaryButton(), &QPushButton::clicked, this,
            [this, notice, request, dismiss, retry] {
                if (request != closeRequest || closeSaveError != notice)
                    return;
                dismiss();
                retry();
            });
    connect(notice->quitButton(), &QPushButton::clicked, this,
            [this, notice, request, dismiss, discard] {
                if (request != closeRequest || closeSaveError != notice)
                    return;
                closeWithoutSaving = true;
                dismiss();
                discard();
            });
    presentation->showReader(this, false);
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
    for (auto *widget : notice->findChildren<QWidget *>())
        textRefresh(widget);
}

void Reader::failExit(quint64 request, const QString &error, SaveErrorView::Cause cause)
{
    if (request != closeRequest || lifecycleHidden)
        return;
    clearExitSyncWait();
    ++closeRequest;
    exportRunning = false;
    setEnabled(true);
    if (closeSaveError)
        return;
    // The reader can close once Kobalt has saved the place in the book.
    const bool savedLocally = exitProgress != ExitProgress::LocalOnly
            && cause == SaveErrorView::Cause::TimedOut && closeCheckpointSaved
            && !localStorageSavePending();
    const auto nativeBrand = book->hasNativeProgress() ? services.brand : ReaderBrand::Other;
    auto *notice = new SaveErrorView(this, error,
                                     exitProgress != ExitProgress::LocalOnly && closeSaveRetried
                                             && cause == SaveErrorView::Cause::Failed,
                                     cause, savedLocally, nativeBrand);
    closeSaveError = notice;
    notice->setObjectName("closeSaveError");
    notice->setGeometry(rect());
    const auto dismiss = [this, notice] {
        notice->hide();
        notice->deleteLater();
        closeSaveError.clear();
    };
    connect(notice->primaryButton(), &QPushButton::clicked, this, [this, dismiss] {
        dismiss();
        closeSaveRetried = true;
        book->retryFailedReadingSave();
        bookmarks->retryFailedSave();
        highlights->retryFailedSave();
        finishExit();
    });
    connect(notice->secondaryButton(), &QPushButton::clicked, this, [this, dismiss] {
        dismiss();
        cancelExit();
    });
    if (notice->quitButton())
        connect(notice->quitButton(), &QPushButton::clicked, this, [this, dismiss] {
            dismiss();
            ++closeRequest;
            exportRunning = false;
            closeWithoutSaving = true;
            closing = true;
            close();
        });
    notice->dismissed = [this, dismiss] {
        dismiss();
        cancelExit();
    };
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
    for (auto *widget : notice->findChildren<QWidget *>())
        textRefresh(widget);
    showReloadStep();
}

void Reader::recoverSleepSave()
{
    if ((sleepSave != SleepSave::Retry && sleepSave != SleepSave::Failed) || lifecycleHidden
        || services.suspended() || !isVisible() || closing || exitPending
        || book->deviceTransition() || closeSaveError)
        return;
    if (sleepSave == SleepSave::Retry) {
        sleepSave = SleepSave::Waiting;
        const QPointer<Reader> guard(this);
        book->retryFailedReadingSave(
                [guard, request = sleepSaveRequest](NativeActivityResult result) {
                    if (!guard || guard->sleepSaveRequest != request
                        || guard->sleepSave != SleepSave::Waiting)
                        return;
                    guard->sleepSave = result == NativeActivityResult::Failed ? SleepSave::Failed
                                                                              : SleepSave::Idle;
                    guard->recoverSleepSave();
                },
                ReadingSaveRetry::Background);
        return;
    }
    auto *notice = new SaveErrorView(this);
    closeSaveError = notice;
    notice->setGeometry(rect());
    auto dismiss = [this, notice] {
        sleepSave = SleepSave::Idle;
        notice->hide();
        notice->deleteLater();
        closeSaveError.clear();
    };
    notice->dismissed = dismiss;
    connect(notice->secondaryButton(), &QPushButton::clicked, this, dismiss);
    connect(notice->primaryButton(), &QPushButton::clicked, this, [this, notice, dismiss] {
        notice->primaryButton()->setEnabled(false);
        const QPointer<Reader> guard(this);
        const QPointer<SaveErrorView> dialog(notice);
        book->retryFailedReadingSave([guard, dialog, dismiss](NativeActivityResult result) {
            if (!guard || !dialog || guard->closeSaveError.data() != dialog.data())
                return;
            if (result == NativeActivityResult::Failed) {
                dialog->descriptionLabel()->setText(
                        strings::get("sleep.reading_time_retry_failed"));
                dialog->fitCard();
                dialog->primaryButton()->setEnabled(true);
                dialog->primaryButton()->setFocus();
            } else {
                dismiss();
            }
        });
    });
    notice->show();
    notice->raise();
    notice->primaryButton()->setFocus();
    for (auto *widget : notice->findChildren<QWidget *>())
        textRefresh(widget);
}

void Reader::clearPendingExit()
{
    abandonReload();
    clearExitSyncWait();
    exitProgress = ExitProgress::Normal;
    // An abandoned close keeps the cache. The next Return asks nothing.
    cacheEviction = 0;
    if (finishDialog && finishChoiceForExit) {
        finishDialog->hide();
        finishDialog->deleteLater();
        finishDialog.clear();
    }
    if (closeSaveError) {
        closeSaveError->hide();
        closeSaveError->deleteLater();
        closeSaveError.clear();
    }
    closeSaveRetried = false;
    exitPending = exportRunning = false;
    finishChoiceResolved = false;
    setEnabled(true);
    closingTimes = {};
}

void Reader::cancelExit()
{
    ++closeRequest;
    clearPendingExit();
    session->pauseHybridTurnPreparation(false);
    observeReading();
    refresh();
}

bool Reader::pendingStorageSave() const
{
    return localStorageSavePending() || book->readingSavePending();
}

bool Reader::localStorageSavePending() const
{
    return (annotationExporter && annotationExporter->writing()) || appliedSettingWrites > 0
            || book->savesPending() || bookmarks->saving() || highlights->saving()
            || annotationSaving || (reportWriter && !reportWriter->idle());
}

void Reader::finishStorageSave(std::function<void(bool)> finished, bool nativeAllowed)
{
    session->pauseHybridTurnPreparation(true);
    if (imageViewer.shown())
        imageViewer->closeImage();
    ++closeRequest;
    exitPending = exportRunning = false;
    closing = lifecycleHidden = true;
    if (nativeAllowed)
        book->stopReading(true);
    else {
        const QPointer<Reader> guard(this);
        book->releaseNative(false);
        if (!guard)
            return;
    }
    finishStorageData(std::move(finished), nativeAllowed);
}

void Reader::revokeNativeReading()
{
    session->pauseHybridTurnPreparation(true);
    ++closeRequest;
    exitPending = exportRunning = false;
    closing = lifecycleHidden = true;
    book->releaseNative(false);
}

static constexpr int disposalSaveAttempts = 3;

bool Reader::openingSaveParked() const
{
    return openingSaveState == OpeningSaveState::Sleeping && retryDisposal && !pendingStorageSave();
}

void Reader::setOpeningSaveState(OpeningSaveState state)
{
    const auto previous = std::exchange(openingSaveState, state);
    const bool dismissError = retryDisposal && closeSaveError
            && (state == OpeningSaveState::Sleeping
                || state == OpeningSaveState::LowBatteryShutdown);
    if (dismissError) {
        closeSaveError->hide();
        closeSaveError->deleteLater();
        closeSaveError.clear();
        setEnabled(false);
    }
    // Retry dismisses the notice before its write finishes. The disabled
    // reader can still be visible when Nickel begins the next sleep.
    if (state == OpeningSaveState::Sleeping || dismissError)
        presentation->hideReader(this);
    if (previous == state || !retryDisposal)
        return;
    if (previous == OpeningSaveState::Sleeping
        && (state == OpeningSaveState::Awake || state == OpeningSaveState::Required))
        resumeDisposalSave(disposalSaveAttempts - 1);
    else
        handleDisposalFailure();
}

void Reader::resumeDisposalSave(int failures)
{
    auto retry = std::exchange(retryDisposal, {});
    if (retry)
        retry(failures);
}

void Reader::handleDisposalFailure()
{
    if (allowFailedTransition || openingSaveState == OpeningSaveState::LowBatteryShutdown) {
        closeWithoutSaving = true;
        resumeDisposalSave(0);
    } else if (openingSaveState != OpeningSaveState::Sleeping) {
        // The notice records an explicit Quit before invoking this continuation.
        const auto resume = [this] { resumeDisposalSave(0); };
        transitionSaveError(resume, resume);
    }
}

void Reader::finishStorageData(std::function<void(bool)> finished, bool nativeAllowed, int failures,
                               bool retriedAnnotations)
{
    if (releasingForUsb)
        return;
    if (pendingStorageSave()) {
        saveWait.after([this, finished, nativeAllowed, failures, retriedAnnotations] {
            finishStorageData(finished, nativeAllowed, failures, retriedAnnotations);
        });
        return;
    }
    if (closeWithoutSaving) {
        finished(false);
        return;
    }
    const bool annotationsFailed = bookmarks->hasFailedSave() || highlights->hasFailedSave();
    if (retriedAnnotations && annotationsFailed)
        ++failures;
    if (failures >= disposalSaveAttempts) {
        setProperty("reader_transition_save_failed", true);
        kobalt::diagnostic("disposal-save-failed", { { "attempts", failures } },
                           kobalt::DiagnosticSeverity::Error);
        retryDisposal = [this, finished, nativeAllowed](int failures) {
            if (!closeWithoutSaving)
                book->retryFailedReadingSave();
            finishStorageData(finished, nativeAllowed, failures);
        };
        handleDisposalFailure();
        return;
    }
    const auto retry = [this, finished, nativeAllowed, failures] {
        kobalt::qt::later(100, this, [this, finished, nativeAllowed, failures] {
            finishStorageData(finished, nativeAllowed, failures + 1);
        });
    };
    if (annotationsFailed) {
        bookmarks->retryFailedSave();
        highlights->retryFailedSave();
        // A repaired annotation still needs the checkpoint and native finish
        // from this attempt, including the single retry after wake.
        qt::later(100, this, [this, finished, nativeAllowed, failures] {
            finishStorageData(finished, nativeAllowed, failures, true);
        });
        return;
    }
    const QPointer<Reader> guard(this);
    book->checkpointForClose([this, guard, finished, nativeAllowed, retry](bool saved) {
        if (!guard || guard->releasingForUsb)
            return;
        if (!saved) {
            retry();
            return;
        }
        if (!nativeAllowed) {
            finished(true);
            return;
        }
        book->finishReading([guard, finished, retry](NativeActivityResult activityResult) {
            if (!guard || guard->releasingForUsb)
                return;
            if (activityCompleted(activityResult))
                finished(true);
            else
                retry();
        });
    });
}

// Activity triggers a due batch while the device is already awake. No save
// timer wakes it. A failed batch retains its data through the cooldown.
void Reader::saveSoon()
{
    localSaveDue = true;
    if (!closing && !exportRunning && !lifecycleHidden && !session->busy()
        && book->activitySaveDue(lowBattery ? 60000 : 300000))
        runIdleSave(false);
}

void Reader::runIdleSave(bool beforeStandby)
{
    standbyFlushQueued = false;
    if (!localSaveDue || closing || exportRunning || lifecycleHidden || session->busy()
        || book->savesPending())
        return;
    localSaveDue = false;
    book->saveReadingActivity(lowBattery || beforeStandby);
}

const char *Reader::prepareForStandby()
{
    // Refuse only reader standby. Sleep, USB export and closing must still
    // drain their saves and let the host suspend or release the reader.
    if (services.readerStandbySupported && preferences.value(disableReaderStandbyKey).toBool(false)
        && isVisible() && !lifecycleHidden && !closing && !exportRunning && !services.suspended())
        return "reader-standby-disabled";
    // Standby pauses Qt timers, including the check that resumes a waiting exit.
    if (exitProgress == ExitProgress::WaitingForSync && exitPending && !lifecycleHidden)
        return "exit-sync";
    auto *notice = dynamic_cast<KosyncNotice *>(kosyncDialog.data());
    if (!lifecycleHidden && notice && notice->completing())
        return "sync-notice";
    // Let background saves finish their storage syncs before standby.
    if ((annotationExporter && annotationExporter->writing()) || book->savesPending()
        || book->readingSavePending() || bookmarks->saving() || highlights->saving()
        || kobalt::storage::profileCheckpointPending())
        return "reader-save";
    if (lowBattery && localSaveDue && !book->activitySaveCoolingDown() && !closing && !exportRunning
        && !lifecycleHidden) {
        // Never write from inside Nickel's suspend decision. Queue the save and
        // let Nickel ask again; a busy engine already keeps the device awake.
        if (!std::exchange(standbyFlushQueued, true))
            kobalt::qt::later(0, this, [this] { runIdleSave(true); });
        return "low-battery-save";
    }
    // An accepted annotation can finish its engine queries and queue its write
    // after sleepReader's checkpoint. Sync that late write before sleeping too.
    if ((lowBattery || lifecycleHidden) && kobalt::storage::profileCheckpointDue()) {
        kobalt::storage::requestProfileCheckpoint();
        return "profile-checkpoint";
    }
    // Every profile and settings write runs on the shared writer thread, so
    // its queue covers writers without a check above, such as saved words.
    // This comes last, so a due checkpoint is queued behind those writes.
    return kobalt::storage::writerBusy() ? "profile-writer" : nullptr;
}

// `snapshot` marks a close, sleep or shutdown. `background` queues the
// checkpoint on the book's writer thread; a failure is only logged.
bool Reader::save(bool snapshot, bool background, bool persist)
{
    localSaveDue = false;
    QJsonObject state = book->checkpointState();
    // Only a save that waits for storage, such as sleep, reports a failure.
    // Background saves are transient and only log theirs.
    const bool saved = !persist || book->checkpoint(&state, background);
    if (!saved && !background) {
        page->notice = strings::get("reader.could_not_save_reading_position");
        page->refreshContent();
    }
    // Routine reports are opt-in; snapshots remain available at lifecycle boundaries.
    if (!snapshot && !liveState && !services.development.continuousStateReports)
        return saved;
    if (book->paths().stateReport.isEmpty())
        return saved;
    describe(state);
    // Inspection reports never write or wait on the GUI thread. Pending
    // storage saves include this queue at sleep, USB and close.
    if (!reportWriter)
        reportWriter = std::make_unique<storage::RecordWriter>();
    reportWriter->post([path = book->paths().stateReport, state] { return writeJson(path, state); },
                       {});
    return saved;
}

// What the state report holds besides the checkpoint: the page, the
// layout, the open panel and the bookmarks.
void Reader::describe(QJsonObject &state)
{
    state["page"] = session->page();
    state["pages"] = session->pages();
    if (services.development.detailedStateReports) {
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
    if (services.development.detailedStateReports) {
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
    state["native_ui_font"] = services.uiFont().family();
    state["native_ui_font_resolved"] = QFontInfo(services.uiFont()).family();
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
    state["typography_button_font"] = QFontInfo(toolbarButtons.typography->font()).family();
    state["benchmark_typography"] = session->temporaryTypography();
    state["display_settings"] = preferences;
    state["header_text_pixels"] = page->headerTextPixels();
    state["footer_text_pixels"] = page->footerTextPixels();
    state["header_footer_preset"] = kobalt::headerfooter::presetValue(chromePreset);
    state["reading_top"] = page->topHeight();
    state["reading_bottom"] = page->bottomHeight();
    state["reading_image_height"] = session->image().height();
    state["preview_image_height"] =
            appearanceEdit.preview() ? appearanceEdit.preview()->image().height() : 0;
    state["screen_orientation"] = int(QGuiApplication::primaryScreen()->orientation());
    state["auto_rotation_available"] = orientation && orientation->automaticAvailable();
    state["viewport_width"] = width();
    state["viewport_height"] = height();
    state["header_text"] = page->headerText();
    // A panel that is not built yet is on its first page.
    state["contents_page"] = choices.built() ? choices->chapterPage() : 0;
    state["font_samples"] = choices.built() ? choices->fontSamples() : QJsonObject();
    state["native_font_families"] = QJsonArray::fromStringList(pickerNativeFamilies);
    state["font_button_family"] = fontButton ? fontButton->resolvedFace() : QString();
    state["graph_page"] = chapterGraph.built() ? chapterGraph->graphPage() : 0;
    state["graph_pages"] = chapterGraph.built() ? chapterGraph->graphPages() : 0;
    state["active_panel"] =
            QString::fromLatin1(chapterGraph.shown()        ? "chapters"
                                        : settingsVisible() ? "settings"
                                        : appearanceEdit.panelOpen()
                                        ? panels->currentIndex() == 0 ? "typography" : "layout"
                                        : "");
    state["appearance_panel_open"] = appearanceEdit.panelOpen();
    state["preview_ready"] = appearanceEdit.ready();
    state["preview_queued"] = appearanceEdit.queued();
    state["preview_busy"] = appearanceEdit.preview() && appearanceEdit.preview()->busy();
    state["preview_settings"] =
            appearanceEdit.ready() ? appearanceEdit.preview()->state() : QJsonObject();
    state["typography_panel"] = menu->isVisible();
    state["appearance_preview_fits"] = appearancePreviewFits();
    state["appearance_preview_pending"] =
            previewPageRequested != 0 && previewPageKey != previewPageRequested;
    state["annotation_dragging"] = annotationDrag.active();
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
    return new reader::Reader(std::move(book), orientation, std::move(services));
}
} // namespace kobalt
