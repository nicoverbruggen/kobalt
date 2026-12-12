#include "sleep_controller.h"
#include "app/reader/views/reading_page.h"
#include "app/reader/views/sleep_screen.h"
#include "app/reader/settings/sleep_editor.h"
#include "app/reader/settings/sleep_gallery.h"
#include "platform/api/window_presentation.h"
#include "reading/appearance_settings.h"
#include "reading/header_footer.h"
#include "reading/reader_session.h"
#include "reading/reading_book.h"
#include "reading/remaining_time.h"
#include "reading/sleep_status.h"
#include "render/sleep_paint.h"
#include "storage/reading_history.h"
#include "support/strings.h"
#include <QDateTime>
#include <QLabel>
#include <QPixmap>
#include <chrono>
#include <utility>

namespace kobalt::reader {
SleepController::SleepController(ReadingBook &book, ReadingPage &page,
                                 WindowPresentation &presentation, const QJsonObject &preferences,
                                 const QPointer<SleepGallery> &gallery,
                                 const QPointer<SleepEditor> &editor, Sources sources,
                                 Callbacks callbacks)
    : book(&book),
      session(book.session()),
      page(&page),
      presentation(&presentation),
      preferences(preferences),
      sleepGallery(gallery),
      sleepEditor(editor),
      sources(std::move(sources)),
      callbacks(std::move(callbacks))
{
}

void SleepController::prepareImages()
{
    prepareCover();
    loadTodayReading();
    if (sleep::uses(preferences, sleep::Mode::Overlay))
        prepareOverlay();
    prepareWallpapers();
}

void SleepController::prepareWakeImages()
{
    if (sleep::uses(preferences, sleep::Mode::Overlay))
        prepareOverlay();
    // A random wallpaper may change with every sleep. A named one is already
    // decoded, so wake does not decode it again.
    {
        const auto custom = sleep::custom(preferences);
        const auto random = [](const sleep::Layer &layer) {
            return layer.backdrop == sleep::Mode::Wallpaper && layer.wallpaper.isEmpty();
        };
        if (sleep::design(preferences) == sleep::Design::Custom
            && (random(custom.sleep) || (!custom.same && random(custom.off))))
            prepareWallpapers();
    }
}

void SleepController::prepareCover()
{
    const auto request = ++sleepCoverRequest;
    sleepCover = {};
    sleepCoverSource = {};
#ifdef KOBALT_SCENARIO_PLAYER
    callbacks.coverPending(false);
    callbacks.coverReady(false);
#endif
    auto mode = sleep::mode(preferences);
#ifdef KOBALT_SCENARIO_PLAYER
    if (const auto *overrideMode = callbacks.overrideMode())
        mode = *overrideMode;
#endif
    if (!presentation->supportsSleepScreen()
        || (mode != sleep::Mode::Cover && !sleep::uses(preferences, sleep::Mode::Cover))) {
        return;
    }
    // Decode off the GUI thread while the book is available. Keep at most
    // 16 MiB, only for the cover option, and reuse it in either orientation.
    QPointer<SleepController> guard(this);
#ifdef KOBALT_SCENARIO_PLAYER
    callbacks.coverPending(true);
#endif
    session->coverImage(
            { 2048, 2048 },
            [guard, request](QImage image, QFileInfo source) {
                if (guard && guard->sleepCoverRequest == request) {
                    guard->sleepCover = std::move(image);
                    guard->sleepCoverSource = std::move(source);
#ifdef KOBALT_SCENARIO_PLAYER
                    guard->callbacks.coverReady(!guard->sleepCover.isNull());
                    guard->callbacks.coverPending(false);
#endif
                }
            },
            sources.coverPath, sources.preferEmbedded);
}

void SleepController::prepareOverlay()
{
    if (sleepOverlayLoading || !presentation->supportsSleepScreen() || sources.overlays.isEmpty())
        return;
    sleepOverlayLoading = true;
    const QPointer<SleepController> guard(this);
    session->sleepOverlay(sources.overlays, [guard](QImage image) {
        if (!guard)
            return;
        guard->sleepOverlayLoading = false;
        const bool choosing = bool(guard->sleepGallery);
        if (!choosing && !sleep::uses(guard->preferences, sleep::Mode::Overlay))
            return;
        guard->sleepOverlay = std::move(image);
        if (choosing)
            guard->updateOverlayOption();
    });
}

void SleepController::prepareWallpapers()
{
    if (!presentation->supportsSleepScreen() || sources.wallpapers.isEmpty() || !session)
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
    const QSize screen = page->size();
    const int side = qMax(screen.width(), screen.height());
    const QPointer<SleepController> guard(this);
    session->sleepWallpapers(
            sources.wallpapers, wanted, QSize(side, side),
            [guard, request, sleepWants, offWants](QStringList names, QVector<QImage> images) {
                if (!guard || guard->sleepWallpaperRequest != request)
                    return;
                guard->sleepWallpaperNames = std::move(names);
                if (sleepWants)
                    guard->sleepWallpaper = images.value(0);
                guard->sleepOffWallpaper =
                        offWants ? images.value(sleepWants ? 1 : 0) : guard->sleepWallpaper;
                // Lets tests wait for the decode.
                guard->callbacks.wallpaperReady(!guard->sleepWallpaper.isNull());
                guard->updateWallpaperOption();
            });
}

void SleepController::releaseUnusedImages()
{
    if (!sleep::uses(preferences, sleep::Mode::Overlay))
        sleepOverlay = {};
    // The gallery and the editor keep the cover while they are open.
    // Release it once no sleep look draws it.
    if (!sleep::uses(preferences, sleep::Mode::Cover)) {
        ++sleepCoverRequest;
        sleepCover = {};
        sleepCoverSource = {};
    }
}

void SleepController::setGalleryWallpapers()
{
    sleepGallery->setWallpapers(sleepWallpaper, sleepOffWallpaper);
}

void SleepController::setGalleryImages()
{
    if (!sleepCover.isNull())
        sleepGallery->setCover(sleepCover);
    else
        loadGalleryCover();
    if (page)
        sleepGallery->setPage(page->snapshot(true));
    if (!sleepOverlay.isNull())
        sleepGallery->setOverlay(sleepOverlay);
}

void SleepController::setEditorImages(SleepEditor &editor)
{
    editor.setImages(sleepCover, page ? page->snapshot(true) : QImage(), sleepOverlay);
    if (sleepCover.isNull())
        loadGalleryCover();
    editor.setWallpapers(sleepWallpaperNames);
}

void SleepController::requestEditorWallpapers(QPointer<SleepEditor> editor,
                                              const QStringList &wanted, QSize bound)
{
    if (!session || sources.wallpapers.isEmpty())
        return;
    const QPointer<SleepController> guard(this);
    session->sleepWallpapers(
            sources.wallpapers, wanted, bound,
            [guard, editor, wanted, bound](QStringList names, QVector<QImage> images) {
                if (!guard)
                    return;
                guard->sleepWallpaperNames = names;
                if (!editor)
                    return;
                editor->setWallpapers(names);
                if (!wanted.isEmpty())
                    editor->setWallpaper(wanted.first(), bound, images.value(0));
            });
}

void SleepController::updateWallpaperOption()
{
    if (sleepGallery)
        sleepGallery->setWallpapers(sleepWallpaper, sleepOffWallpaper);
    if (sleepEditor)
        sleepEditor->setWallpapers(sleepWallpaperNames);
}

void SleepController::loadGalleryCover()
{
    if (!session)
        return;
    const auto request = ++sleepCoverRequest;
    QPointer<SleepController> guard(this);
    session->coverImage(
            { 2048, 2048 },
            [guard, request](QImage image, QFileInfo source) {
                if (!guard || guard->sleepCoverRequest != request)
                    return;
                // Keep it for sleep too when the cover designs are chosen.
                guard->sleepCover = image;
                guard->sleepCoverSource = std::move(source);
                if (guard->sleepGallery)
                    guard->sleepGallery->setCover(image);
                // An editor opened before the cover arrived shows it now.
                if (guard->sleepEditor)
                    guard->sleepEditor->setCover(image);
            },
            sources.coverPath, sources.preferEmbedded);
}

void SleepController::updateOverlayOption()
{
    if (!sleepGallery)
        return;
    sleepGallery->setEnabled(sleep::Design::Overlay, !sleepOverlay.isNull());
    if (!sleepOverlay.isNull())
        sleepGallery->setOverlay(sleepOverlay);
}

void SleepController::backdrop(const sleep::Look &look, QSize size, sleep::Snapshot &shot,
                               bool poweredOff, bool dark)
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
            dimSleepPage(shot.image, dark);
            sleep::drawOverlay(shot.image, sleepOverlay);
            shot.dimPage = false;
        }
        return;
    }
}

sleep::Design SleepController::statusPick(bool poweredOff)
{
    if (statusPickDue && sleep::randomStatus(preferences, poweredOff)) {
        pickedStatus = sleep::pickStatus(pickedStatus);
        statusPickDue = false;
    }
    return pickedStatus;
}

bool SleepController::privateScreen() const
{
    return sources.allowPrivate && (pendingHide || book->hideBookOnSleepScreen());
}

void SleepController::captureExit(State state, bool poweredOff)
{
    exitShot = capture(state, poweredOff);
}

sleep::Snapshot SleepController::powerSnapshot(State state, bool exporting)
{
    if (privateScreen())
        return privateSnapshot(state, true);
    if (exporting)
        return exitShot;
    if (state.hidden && !sleepImage.isNull()) {
        auto shot = sleepShot;
        shot.dark = state.dark;
        const auto off = sleep::look(preferences, true, statusPick(true));
        shot.design = off.design;
        shot.tile = off.tile;
        shot.place = sleep::place(preferences, book->sleepPositions(), off);
        backdrop(off, sleepImage.size(), shot, true, state.dark);
        if (!sleep::followsReading(preferences) && !shot.image.isNull())
            portraitSleepSnapshot(shot);
        return shot;
    }
    return capture(state, true);
}

sleep::Details SleepController::details()
{
    sleep::Details details;
    details.title = session->title();
    details.author = session->author();
    details.chapter = session->chapterTitle();
    details.clock = callbacks.clockText();
    // The letter uses the reader's chosen face; private text needs it registered.
    details.font = preferences.value("default_font_face").toString(kobalt::defaultFontFace);
    callbacks.registerFont(details.font);
    details.greeting = preferences.value(sleep::greetingKey).toString();
    details.left = sleepDuration(book->estimates().bookMilliseconds,
                                 remainingTime::approximate(preferences));
    loadTodayReading();
    details.todayMilliseconds =
            qMax<qint64>(0, todayReadingFinished) + book->readingDayMilliseconds();
    return details;
}

void SleepController::loadTodayReading()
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

sleep::Snapshot SleepController::previewSample(State state)
{
    sleep::Snapshot sample;
    const int percent = book && session
            ? (book->finishedHere() ? 100 : session->statsPercent(state.wholeVolume))
            : 0;
    sample.percent = percent;
    if (book && session && headerfooter::decimalPercentages(preferences))
        sample.percentTenths =
                book->finishedHere() ? 1000 : session->statsPercentTenths(state.wholeVolume);
    sample.progress = strings::get("sleep.percent_read").arg(sleepPercentText(sample, true));
    if (book) {
        sample.remaining = sleepTimeLeft(book->estimates(state.wholeVolume).bookMilliseconds,
                                         remainingTime::approximate(preferences));
    }
    sample.dark = state.dark;
    sample.dimPage = false;
    sample.tile = sleep::savedTile(preferences);
    if (session && book)
        sample.details = details();
    sample.privateBook = book && book->hideBookOnSleepScreen();
    return sample;
}

sleep::Snapshot SleepController::privateSnapshot(State state, bool poweredOff)
{
    auto snapshot = sleep::privateSnapshot(page->size(), preferences, previewSample(state),
                                           sleep::followsReading(preferences), poweredOff,
                                           statusPick(poweredOff));
    // Nickel can change orientation after handoff. A later power screen keeps
    // the direction captured when the reader went to sleep.
    snapshot.orientation =
            state.hidden && !sleepImage.isNull() ? sleepOrientation : callbacks.orientation();
    if (!sleep::followsReading(preferences))
        portraitSleepSnapshot(snapshot);
    snapshot.place = sleep::place(preferences, book->sleepPositions(),
                                  sleep::Look{ snapshot.design, snapshot.mode, snapshot.tile });
    // Transparent artwork keeps its style, but never reveals the reading page.
    if (sleep::design(preferences) == sleep::Design::Overlay && !sleepOverlay.isNull())
        sleep::drawOverlay(snapshot.image, sleepOverlay);
    return snapshot;
}

sleep::Snapshot SleepController::capture(State state, bool poweredOff)
{
    // Privacy must also cover Stock, previews, modal dialogs and unavailable pages.
    if (privateScreen())
        return privateSnapshot(state, poweredOff);
    // RGB32 needs four bytes per pixel. Bound the optional capture to 16 MiB;
    // oversized viewports keep Nickel's power screen instead.
    const qint64 pixels = qint64(page->width()) * page->height();
    auto look = sleep::look(preferences, poweredOff, statusPick(poweredOff));
#ifdef KOBALT_SCENARIO_PLAYER
    if (const auto *overrideMode = callbacks.overrideMode()) {
        look.mode = *overrideMode;
        look.design = sleep::legacyDesign(look.mode, look.tile);
    }
#endif
    if (look.mode == sleep::Mode::Stock || !presentation->supportsSleepScreen() || pixels <= 0
        || pixels > 4 * 1024 * 1024 || !callbacks.readyForCapture()
        || session->temporaryTypography())
        return {};
    const QSize sleepSize = sleep::followsReading(preferences)
            ? page->size()
            : QSize(qMin(page->width(), page->height()), qMax(page->width(), page->height()));
    sleep::Snapshot snapshot;
    backdrop(look, sleepSize, snapshot, poweredOff, state.dark);
    if (snapshot.image.isNull())
        return {};
    // A book marked as finished is done, wherever its last page sits.
    const int percent = book->finishedHere() ? 100 : session->statsPercent(state.wholeVolume);
    snapshot.orientation = callbacks.orientation();
    snapshot.percent = percent;
    // Progress percentages with one decimal show the same decimal when asleep.
    if (headerfooter::decimalPercentages(preferences))
        snapshot.percentTenths =
                book->finishedHere() ? 1000 : session->statsPercentTenths(state.wholeVolume);
    snapshot.progress = strings::get("sleep.percent_read").arg(sleepPercentText(snapshot, true));
    snapshot.remaining = sleepTimeLeft(book->estimates(state.wholeVolume).bookMilliseconds,
                                       remainingTime::approximate(preferences));
    snapshot.dark = state.dark;
    snapshot.tile = look.tile;
    snapshot.design = look.design;
    snapshot.place = sleep::place(preferences, book->sleepPositions(), look);
    snapshot.details = details();
    if (!snapshot.coverArea.isEmpty() && sleepCoverSource.isFile()) {
        snapshot.coverPath = sleepCoverSource.absoluteFilePath();
        snapshot.coverBytes = sleepCoverSource.size();
        snapshot.coverModified = sleepCoverSource.lastModified().toMSecsSinceEpoch();
    }
    if (!sleep::followsReading(preferences))
        portraitSleepSnapshot(snapshot);
    return snapshot;
}

void SleepController::compose(State state, QWidget &window,
                              const std::function<BatteryStatus()> &battery)
{
    auto snapshot = capture(state, false);
    sleepOrientation = snapshot.orientation;
    sleepBattery = battery();
    const auto status = sleepBattery.fullyCharged ? SleepStatus::Charged
            : sleepBattery.charging               ? SleepStatus::Charging
                                                  : SleepStatus::Sleeping;
    sleepShot = snapshot;
    sleepShot.image = {};
    sleepImage = sleepDesignImage(std::move(snapshot.image), sleepShot, sleepBattery.percent,
                                  status, &sleepUnderlay);
    if (privateScreen()) {
        // Cover the reader before any save pumps events. If the native handoff
        // fails, this opaque frame remains instead of exposing the reading page.
        privateSleepFrame = new QLabel(&window);
        privateSleepFrame->setObjectName("privateSleepFrame");
        privateSleepFrame->setAttribute(Qt::WA_OpaquePaintEvent);
        privateSleepFrame->setGeometry(window.rect());
        privateSleepFrame->setScaledContents(true);
        privateSleepFrame->setPixmap(QPixmap::fromImage(sleepImage));
        privateSleepFrame->show();
        privateSleepFrame->raise();
    }
}

bool SleepController::present(bool needsCleanup)
{
    return !sleepImage.isNull()
            && presentation->presentSleepScreen(sleepImage, sleepOrientation, needsCleanup);
}

void SleepController::removePrivateFrame()
{
    delete privateSleepFrame.data();
}

void SleepController::clearImage()
{
    sleepImage = {};
    presentation->clearSleepScreen();
}

void SleepController::updateBattery(const BatteryStatus &battery, const QWidget &window)
{
    if (sleepImage.isNull()) {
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
    if (!window.isVisible())
        presentation->updateSleepScreen(sleepImage, area);
}
} // namespace kobalt::reader
