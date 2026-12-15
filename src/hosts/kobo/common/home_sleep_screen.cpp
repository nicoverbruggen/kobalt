#include "home_sleep_screen.h"
#include "native_symbol.h"
#include "kobalt_logo.h"
#include <QPainter>
#include <utility>
#include "last_read_book.h"
#include "reader_environment.h"
#include "native_ui.h"
#include "window_presentation.h"
#include "app/reader/sleep/sleep_screen.h"
#include "reading/sleep_status.h"
#include "render/sleep_paint.h"
#include "storage/sleep_snapshot.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/percentage_text.h"
#include <QFile>
#include <QImageReader>
#include <QApplication>
#include <QWidget>
#include <QEvent>
#include <QScreen>
#include <QElapsedTimer>

namespace kobalt::nickel {
namespace {
// Nickel's cache of full-screen covers, found by the book's image id. Nickel
// names the two folders after Qt 4's string hash of the id.
QString nativeCoverPath(const QString &imageId)
{
    if (imageId.isEmpty())
        return {};
    uint hash = 0;
    for (const char byte : imageId.toUtf8()) {
        hash = (hash << 4) + static_cast<unsigned char>(byte);
        hash ^= (hash & 0xf0000000) >> 23;
        hash &= 0x0fffffff;
    }
    return QStringLiteral("/mnt/onboard/.kobo-images/%1/%2/%3 - N3_FULL.parsed")
            .arg(hash & 0xff)
            .arg((hash & 0xff00) >> 8)
            .arg(imageId);
}

struct NativeBook
{
    QString title, author, imageId;
    // Nickel's percentage, as My Books shows it; -1 when unknown.
    int percent = -1;
};

// Whether Nickel's own reader is showing a book. Its sleep screen stays Nickel's.
bool nativeReading()
{
    for (auto *widget : QApplication::topLevelWidgets())
        if (widget->isVisible() && widget->inherits("MainWindowView"))
            for (auto *child : widget->findChildren<QWidget *>())
                if (child->isVisible() && child->inherits("ReadingView"))
                    return true;
    return false;
}

// What Nickel shows right now, such as Home or My Books. Reading page uses it
// outside the reader, the way it uses the book's page inside it.
QImage nativeScreen()
{
    for (auto *widget : QApplication::topLevelWidgets())
        if (widget->isVisible() && widget->inherits("MainWindowView")) {
            for (auto *child : widget->findChildren<QWidget *>())
                if (child->isVisible() && child->inherits("AbstractPowerView"))
                    return {};
            return widget->grab().toImage().convertToFormat(QImage::Format_RGB32);
        }
    return {};
}

// Decodes no larger than the screen needs.
QImage readCover(const QString &path, QSize screen)
{
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() > 20 * 1024 * 1024)
        return {};
    QImageReader reader(&file);
    const QSize size = reader.size();
    if (size.isEmpty() || size.width() > 8192 || size.height() > 8192)
        return {};
    if (size.width() > screen.width() || size.height() > screen.height())
        reader.setScaledSize(size.scaled(screen, Qt::KeepAspectRatio));
    return reader.read();
}

} // namespace

HomeSleepScreen::HomeSleepScreen(storage::Paths paths, QObject *parent)
    : QObject(parent),
      paths(std::move(paths)),
      presentation(makeWindowPresentation(nullptr, nativeReaderSleepScreenAvailable()))
{
    qApp->installEventFilter(this);
    observeNativeBattery(this, [this] { updateBattery(); });
}

void HomeSleepScreen::observeBooks()
{
    bookChanges.setSingleShot(true);
    connect(&bookChanges, &QTimer::timeout, this, [this] { refreshBook(); });
    const auto volumes = symbol<QObject *(*)()>("_ZN13VolumeManager14sharedInstanceEv");
    if (auto *manager = volumes ? volumes() : nullptr) {
        connect(manager, SIGNAL(volumeChanged(Volume)), &bookChanges, SLOT(start()));
        connect(manager, SIGNAL(volumeAddedOrRemoved()), &bookChanges, SLOT(start()));
    }
    refreshBook();
}

void HomeSleepScreen::setLibrarySource(LibrarySleepSource source)
{
    library = std::move(source);
    refreshBook();
}

void HomeSleepScreen::releaseBooks()
{
    released = true;
    ++generation;
    states.clear();
    openingBook.clear();
    openingVolume.clear();
    privacyEdits.clear();
    rememberedIdentity.clear();
    bookChanges.stop();
}

void HomeSleepScreen::restoreBooks()
{
    released = false;
    refreshBook();
}

void HomeSleepScreen::pauseBookUpdates(bool pause)
{
    paused = pause;
    if (paused)
        bookChanges.stop();
    else
        refreshBook();
}

void HomeSleepScreen::setPrivacy(const QString &identity, bool hidden)
{
    privacyEdits.insert(identity, hidden);
}

void HomeSleepScreen::setOpeningBook(const QString &identity, QVariantMap volume)
{
    if (identity.isEmpty() && openingBook.isEmpty())
        return;
    openingBook = identity;
    openingVolume = std::move(volume);
    refreshBook();
}

bool HomeSleepScreen::privateBook(const QString &identity) const
{
    const auto it = states.constFind(identity);
    if (it == states.constEnd()
        || (it->status != storage::ReadStatus::Ok && it->status != storage::ReadStatus::Missing))
        return true;
    return privacyEdits.value(identity, it->object.value("hide_book_on_sleep_screen").toBool());
}

void HomeSleepScreen::refreshBook()
{
    if (released || paused)
        return;
    const auto libraryBook = library.identity ? library.identity() : QString();
    // A public browser or Library book can yield to Nickel's stock screen.
    // The privacy choice for that screen belongs to Nickel's selected volume.
    const auto selected = nativePowerBook().value("ContentID").toString();
    QStringList identities;
    for (const auto &id : { selected, libraryBook, openingBook })
        if (!id.isEmpty() && !identities.contains(id))
            identities.append(id);
    for (const auto &old : states.keys())
        if (!identities.contains(old))
            states.remove(old);
    const auto version = ++generation;
    if (identities.isEmpty())
        return;
    stateReader.tryPost([this, identities, version] {
        QHash<QString, storage::JsonRead> next;
        for (const auto &id : identities)
            next.insert(id, storage::readBookState(paths, id));
        qt::invoke(
                this,
                [this, next, version] {
                    if (version == generation)
                        states = next;
                },
                Qt::QueuedConnection);
        return true;
    });
}

void HomeSleepScreen::remember(const sleep::Snapshot &next, const QString &identity)
{
    clear();
    rememberedIdentity = identity;
    save(next, identity);
}

void HomeSleepScreen::save(const sleep::Snapshot &next, const QString &identity)
{
#ifdef KOBALT_SCENARIO_PLAYER
    measuredSave.reset();
    QElapsedTimer prepare;
    prepare.start();
#endif
    invalidated = true;
    remembered = {};
    rememberedToken.clear();
    pendingSave.reset();
    const auto path = paths.sleepScreen();
    const auto token = next.image.isNull() || next.mode == sleep::Mode::Stock
            ? QString()
            : powerBookToken(nativePowerBook(), identity);
    if (token.isEmpty()) {
        if (next.privateBook)
            remembered = next;
        storage::queueSleepSnapshotWork(path, [path] { storage::removeSleepSnapshot(path); });
        return;
    }
    remembered = next;
    pendingSave = std::make_shared<Saved>();
    pendingSave->token = token;
#ifdef KOBALT_SCENARIO_PLAYER
    pendingSave->prepareMs = prepare.nsecsElapsed() / 1e6;
    measuredSave = pendingSave;
#endif
    storage::queueSleepSnapshotWork(path, [path, next, result = pendingSave] {
#ifdef KOBALT_SCENARIO_PLAYER
        QElapsedTimer invalidating;
        invalidating.start();
#endif
        // A failed token lookup or write must leave no stale snapshot on disk.
        storage::removeSleepSnapshot(path);
#ifdef KOBALT_SCENARIO_PLAYER
        const double invalidateMs = invalidating.nsecsElapsed() / 1e6;
        auto &measurement = result->measurement;
        result->ok = storage::measureSleepPersistence(path, next, result->token, measurement);
        measurement["prepare_ms"] = result->prepareMs;
        measurement["invalidate_ms"] = invalidateMs;
        measurement["saved"] = result->ok;
#else
        result->ok = storage::writeSleepSnapshot(path, next, result->token);
#endif
        if (!result->ok)
            diagnostic("sleep-snapshot-save-failed", {}, kobalt::DiagnosticSeverity::Error);
    });
}
#ifdef KOBALT_SCENARIO_PLAYER
QJsonObject HomeSleepScreen::takeSaveMeasurement()
{
    QElapsedTimer wait;
    wait.start();
    finishSave();
    auto result = measuredSave ? measuredSave->measurement : QJsonObject();
    result["drain_ms"] = wait.nsecsElapsed() / 1e6;
    measuredSave.reset();
    return result;
}
#endif
void HomeSleepScreen::finishSave()
{
    storage::finishSleepSnapshotWork();
    if (!pendingSave)
        return;
    if (pendingSave->ok) {
        invalidated = false;
        rememberedToken = pendingSave->token;
    } else {
        remembered = {};
    }
    pendingSave.reset();
}

void HomeSleepScreen::forget()
{
    remember({}, {});
}

sleep::Design HomeSleepScreen::statusPick(const QJsonObject &preferences, bool powerOff)
{
    if (!sleep::randomStatus(preferences, powerOff))
        return sleep::Design::Stock;
    if (!statusChosen) {
        lastStatus = sleep::pickStatus(lastStatus);
        statusChosen = true;
    }
    return lastStatus;
}

bool HomeSleepScreen::preparePrivateScreen(bool powerOff, const QString &openingIdentity)
{
    // In Kobalt's Library before any book, Nickel's last book stays out.
    const bool libraryLogo = openingIdentity.isEmpty() && library.open && library.open();
    auto identity = openingIdentity;
    QJsonObject bookState;
    const auto volume = libraryLogo ? QVariantMap() : nativePowerBook();
    if (identity.isEmpty())
        identity = volume.value("ContentID").toString();
    if (!identity.isEmpty()) {
        const auto state = storage::readBookState(paths, identity, paths.bookState(identity));
        bookState = state.object;
        const bool readable = state.status == storage::ReadStatus::Ok
                || state.status == storage::ReadStatus::Missing;
        if (readable && !state.object.value("hide_book_on_sleep_screen").toBool(false))
            return false;
    }
    // Private statistics can come from the last snapshot. Sleep owns the screen now.
    {
        mainthread::AllowBlocking allow("sleep");
        finishSave();
    }
    // A failed or ambiguous lookup cannot safely opt a private book back into
    // Nickel's cover. Use the neutral screen until its choice can be read.
    clearFrame();
    const auto preferences = storage::readPreferences(paths.preferences()).object;
    sleep::Snapshot source;
    const auto token = powerBookToken(volume, identity);
    // Only a verified private snapshot can supply anonymous statistics. Native
    // covers and old reading-page caches must never become a private backdrop.
    if (!token.isEmpty() && token == rememberedToken && remembered.privateBook)
        source = remembered;
    if (!invalidated && !source.privateBook && !token.isEmpty()) {
        const auto saved =
                storage::readSleepSnapshot(paths.sleepScreen(), token, sleep::Mode::Plain);
        if (saved.privateBook)
            source = saved;
    }
    privateFrame(powerOff, libraryLogo, bookState, preferences, source);
    return true;
}

void HomeSleepScreen::privateFrame(bool powerOff, bool libraryLogo, const QJsonObject &bookState,
                                   const QJsonObject &preferences, sleep::Snapshot source)
{
    const auto *screen = QGuiApplication::primaryScreen();
    const auto finished = bookState.value("finished_position").toString();
    const bool completed =
            !finished.isEmpty() && finished == bookState.value("position").toString();
    const auto key = preferences.value("stats_word_scope").toString() == "volume"
            ? "stats_volume_percent"
            : "stats_main_percent";
    const auto percent =
            bookState.contains(key) ? bookState.value(key) : bookState.value("percent");
    if (completed || percent.isDouble()) {
        source.percent = completed ? 100 : qBound(0, percent.toInt(), 100);
        source.progress =
                strings::get("sleep.percent_read").arg(strings::percentArgument(source.percent));
    }
    const auto chosen = statusPick(preferences, powerOff);
    source.place = sleep::place(preferences, bookState.value("sleep_positions").toObject(),
                                sleep::look(preferences, powerOff, chosen));
    snapshot = sleep::privateSnapshot(screen ? screen->size() : QSize(800, 1200), preferences,
                                      source, false, powerOff, chosen);
    if (source.privateBook && source.design == sleep::Design::Overlay
        && sleep::design(preferences) == sleep::Design::Overlay && !source.image.isNull())
        snapshot.image = source.image;
    if (libraryLogo && !snapshot.image.isNull()) {
        // Before any book, the Library has its own screen, whatever the sleep
        // style: Kobalt's logo with the status bookmark, black on white
        // asleep and white on black when powered off.
        snapshot = sleep::privateSnapshot(snapshot.image.size(), powerOff);
        snapshot.design = sleep::Design::Bookmark;
        snapshot.tile = sleep::Tile::Bookmark;
        snapshot.statusOnly = true;
        auto &image = snapshot.image;
        const QPoint middle(image.width() / 2, image.height() / 2);
        const auto logo = standalone::logo(qRound(qMin(image.width(), image.height()) * 0.15),
                                           powerOff ? Qt::white : Qt::black);
        QPainter painter(&image);
        painter.drawImage(middle - QPoint(logo.width() / 2, logo.height() / 2), logo);
    }
    poweredOff = powerOff;
    composeHome();
}

bool HomeSleepScreen::prepareHomeScreen(bool powerOff, const QString &requestedIdentity)
{
    auto previous = std::move(homeBackdrop);
    const bool hadSleepScreen = !snapshot.image.isNull();
    auto openingIdentity = requestedIdentity;
    if (openingIdentity.isEmpty() && library.identity)
        openingIdentity = library.identity();
    const bool fromLibrary = requestedIdentity.isEmpty() && !openingIdentity.isEmpty();
    const bool libraryLogo = openingIdentity.isEmpty() && library.open && library.open();
    const auto volume = libraryLogo ? QVariantMap() : nativePowerBook();
    const auto nativeIdentity = volume.value("ContentID").toString();
    const auto identity =
            !libraryLogo && openingIdentity.isEmpty() ? nativeIdentity : openingIdentity;
    const auto state = states.value(identity);
    const auto preferences = storage::readPreferencesOnly(paths.preferences());
    clearFrame();
    if (privateBook(identity)) {
        sleep::Snapshot source;
        if (!identity.isEmpty() && rememberedIdentity == identity && remembered.privateBook)
            source = remembered;
        else if (!invalidated && state.status == storage::ReadStatus::Ok
                 && identity == nativeIdentity) {
            const auto token = powerBookToken(volume, identity);
            const auto saved =
                    storage::readSleepSnapshot(paths.sleepScreen(), token, sleep::Mode::Plain);
            if (saved.privateBook)
                source = saved;
        }
        privateFrame(powerOff, libraryLogo, state.object, preferences.object, source);
        return true;
    }
    const auto stockScreen = [&] {
        if (identity == nativeIdentity || !privateBook(nativeIdentity))
            return false;
        privateFrame(powerOff, false, {}, preferences.object, {});
        return true;
    };
    if (!presentation->supportsSleepScreen() || (!fromLibrary && nativeReading())
        || state.status != storage::ReadStatus::Ok || preferences.status != storage::ReadStatus::Ok)
        return stockScreen();
    const auto &bookVolume = identity == nativeIdentity ? volume : openingVolume;
    if (!fromLibrary && requestedIdentity.isEmpty()) {
        const auto status = bookVolume.value("ReadStatus");
        if (!status.isNull() && (status.toInt() == 0 || status.toInt() == 2))
            return stockScreen();
    }
    auto look = sleep::look(preferences.object, powerOff, statusPick(preferences.object, powerOff));
    if (look.mode == sleep::Mode::Stock)
        return stockScreen();
    // Outside the reader, Nickel's own screen is the page. Without it, the
    // cover stands in.
    const auto needsPage = [](sleep::Mode mode) {
        return mode == sleep::Mode::Page || mode == sleep::Mode::Overlay;
    };
    QImage page;
    const bool sharedArt =
            (look.mode == sleep::Mode::Overlay || look.mode == sleep::Mode::Wallpaper)
            && (sleep::design(preferences.object) != sleep::Design::Custom
                || sleep::custom(preferences.object).same);
    const bool reuseArt =
            powerOff && sharedArt && previous.mode == look.mode && !previous.image.isNull();
    const bool keepPage = !powerOff && needsPage(sleep::look(preferences.object, true).mode);
    if (!reuseArt && (needsPage(look.mode) || keepPage)) {
        if (!powerOff || !hadSleepScreen)
            page = fromLibrary && library.page ? library.page() : nativeScreen();
        else if (previous.mode == sleep::Mode::Page)
            page = std::move(previous.image);
    }
    if (keepPage && !sharedArt) {
        homeBackdrop.mode = sleep::Mode::Page;
        homeBackdrop.image = page;
    }
    if (!needsPage(look.mode))
        page = {};
    else if (!reuseArt && page.isNull())
        look.mode = sleep::Mode::Cover;
    const auto *screen = QGuiApplication::primaryScreen();
    QSize size = screen ? screen->size() : QSize(800, 1200);
    size = QSize(qMin(size.width(), size.height()), qMax(size.width(), size.height()));
    NativeBook book;
    if (!fromLibrary && bookVolume.value("ContentID").toString() == identity) {
        book.title = bookVolume.value("Title").toString();
        book.author = bookVolume.value("Attribution").toString();
        book.imageId = bookVolume.value("ImageId", bookVolume.value("ImageID")).toString();
        if (identity == nativeIdentity)
            book.percent =
                    nativeSleepPercent(volume.value("ReadStatus"), volume.value("___PercentRead"));
    }
    if (fromLibrary && library.book) {
        const auto details = library.book(identity);
        book.title = details.title;
        book.author = details.author;
        book.percent = details.percent;
    }
    sleep::Snapshot shot;
    shot.dark = preferences.object.value("dark_mode").toBool(false);
    shot.design = look.design;
    shot.tile = look.tile;
    shot.place = sleep::place(preferences.object, state.object.value("sleep_positions").toObject(),
                              look);
    shot.dimPage = false;
    const auto finished = state.object.value("finished_position").toString();
    const bool completed =
            !finished.isEmpty() && finished == state.object.value("position").toString();
    // Nickel's percentage matches My Books, also after reading in Nickel.
    if (completed || book.percent >= 0 || state.object.value("percent").isDouble()) {
        shot.percent = book.percent >= 0 ? book.percent
                : completed              ? 100
                                         : qBound(0, state.object.value("percent").toInt(), 100);
        shot.progress =
                strings::get("sleep.percent_read").arg(strings::percentArgument(shot.percent));
    }
    shot.details.title = book.title;
    shot.details.author = book.author;
    shot.details.font = preferences.object.value("default_font_face").toString();
    shot.details.greeting = preferences.object.value(sleep::greetingKey).toString();
    shot.mode = look.mode;
    if (reuseArt) {
        shot.image = std::move(previous.image);
        shot.dimPage = previous.dimPage;
    } else if (!page.isNull()) {
        shot.image = std::move(page);
        shot.dimPage = true;
        if (look.mode == sleep::Mode::Overlay) {
            const auto overlay =
                    storage::loadSleepOverlay({ QStringLiteral(KOBALT_CONFIG_DIR "/screensaver"),
                                                QStringLiteral("/mnt/onboard/.adds/screensaver") });
            if (!overlay.isNull()) {
                reader::dimSleepPage(shot.image, shot.dark);
                sleep::drawOverlay(shot.image, overlay);
                shot.dimPage = false;
            }
        }
    } else if (look.mode == sleep::Mode::Cover) {
        const auto cover = fromLibrary ? (library.cover ? library.cover(identity, size) : QImage())
                                       : readCover(nativeCoverPath(book.imageId), size);
        if (!cover.isNull()) {
            shot.image = sleep::coverBackground(cover, size);
            shot.coverArea = sleep::coverArea(cover.size(), size);
        }
    } else if (look.mode == sleep::Mode::Wallpaper) {
        const auto custom = sleep::custom(preferences.object);
        const auto &layer = powerOff && !custom.same ? custom.off : custom.sleep;
        shot.image = reader::sleepWallpaperBackground(
                storage::loadSleepWallpaper({ QStringLiteral(KOBALT_CONFIG_DIR "/wallpapers") },
                                            layer.wallpaper, size),
                size);
    }
    // A missing cover or wallpaper leaves the status on blank paper.
    if (shot.image.isNull()) {
        shot.mode = sleep::Mode::Plain;
        shot.image = QImage(size, QImage::Format_RGB32);
        shot.image.fill(shot.dark ? Qt::black : Qt::white);
    }
    if (!powerOff && sharedArt && shot.mode == look.mode)
        homeBackdrop = shot;
    snapshot = std::move(shot);
    poweredOff = powerOff;
    composeHome();
    diagnostic("home-sleep-screen",
               { { "design", sleep::value(snapshot.design) },
                 { "mode", sleep::value(snapshot.mode) },
                 { "power_off", powerOff } });
    return !snapshot.image.isNull();
}

void HomeSleepScreen::prepare(bool enabled, bool powerOff)
{
    if (enabled && preparePrivateScreen(powerOff))
        return;
    clearFrame();
    if (!enabled || !presentation->supportsSleepScreen())
        return;
    {
        mainthread::AllowBlocking allow("sleep");
        finishSave();
    }
    if (invalidated)
        return;
    const auto preferences = storage::readPreferences(paths.preferences());
    if (preferences.status != storage::ReadStatus::Ok)
        return;
    const auto look =
            sleep::look(preferences.object, powerOff, statusPick(preferences.object, powerOff));
    const auto mode = look.mode;
    const auto token = powerBookToken(nativePowerBook());
    if (!token.isEmpty() && token == rememberedToken && remembered.mode == mode
        && (remembered.coverPath.isEmpty() || storage::currentSleepCover(remembered)))
        snapshot = remembered;
    else
        snapshot = storage::readSleepSnapshot(paths.sleepScreen(), token, mode);
    snapshot.tile = look.tile;
    snapshot.design = look.design;
    snapshot.place = sleep::place(preferences.object, {}, look);
    poweredOff = powerOff;
    reader::portraitSleepSnapshot(snapshot);
    compose();
}

void HomeSleepScreen::preparePowerOff(sleep::Snapshot next)
{
    clear();
    shutdownBackdrop = next;
    snapshot = std::move(next);
    poweredOff = true;
    compose();
}

void HomeSleepScreen::persistPowerOff(const QString &identity)
{
    if (poweredOff && !shutdownBackdrop.image.isNull()) {
        save(shutdownBackdrop, identity);
        // Nickel powers off once the shutdown continues.
        mainthread::AllowBlocking allow("host checkpoint");
        finishSave();
    }
    shutdownBackdrop = {};
}

BatteryTracker::State HomeSleepScreen::activity() const
{
    using State = BatteryTracker::State;
    if (readerView)
        return State::BuiltIn;
    if (storeView)
        return State::Store;
    return homeView ? State::Home : State::Other;
}

void HomeSleepScreen::trackView(QWidget *widget, bool visible)
{
    const auto previous = activity();
    if (!visible) {
        if (readerView == widget)
            readerView.clear();
        if (homeView == widget)
            homeView.clear();
        if (storeView == widget)
            storeView.clear();
    } else {
        const auto object = widget->objectName();
        const auto matches = [&](const char *name) {
            return widget->inherits(name) || object == QLatin1String(name);
        };
        if (matches("ReadingView"))
            readerView = widget;
        else if (matches("HomePageView"))
            homeView = widget;
        else if (matches("WebStoreView") || matches("StoreView") || matches("DiscoverView"))
            storeView = widget;
    }
    if (activityChanged && previous != activity())
        activityChanged();
}

void HomeSleepScreen::observeActivity(std::function<void()> changed)
{
    // Seed once if Nickel already has a page open. Follow its own view events
    // thereafter, without querying a controller or polling the widget tree.
    for (auto *window : QApplication::topLevelWidgets())
        if (window->isVisible() && window->inherits("MainWindowView"))
            for (auto *view : window->findChildren<QWidget *>())
                if (view->isVisible())
                    trackView(view, true);
    activityChanged = std::move(changed);
}

bool HomeSleepScreen::eventFilter(QObject *object, QEvent *event)
{
    if (activityChanged && (event->type() == QEvent::Show || event->type() == QEvent::Hide)
        && object->isWidgetType())
        trackView(static_cast<QWidget *>(object), event->type() == QEvent::Show);
    if (poweredOff && event->type() == QEvent::Show && object->inherits("AbstractPowerView"))
        present();
    return false;
}

void HomeSleepScreen::setFontSource(ReaderEnvironment &environment, std::function<bool()> install)
{
    prepareFonts = [this, &environment, install] {
        const QPointer<HomeSleepScreen> guard(this);
        if (environment.deferHomeFonts([guard, install](bool prepared) {
                if (guard && guard->waitingForFonts())
                    guard->finishFonts(prepared && install());
            }))
            return true;
        install();
        return false;
    };
}

void HomeSleepScreen::composeHome()
{
    // Nickel can turn its power view upright. Keep the original direction
    // through a cancelled wake or a later power-off.
    if (homeOrientation == Qt::PrimaryOrientation) {
        const auto *screen = QGuiApplication::primaryScreen();
        homeOrientation = screen ? screen->orientation() : Qt::PortraitOrientation;
    }
    snapshot.orientation = homeOrientation;
    reader::portraitSleepSnapshot(snapshot);
    if (prepareFonts && prepareFonts())
        fontBackdrop = snapshot;
    compose();
}

void HomeSleepScreen::finishFonts(bool ready)
{
    auto backdrop = std::exchange(fontBackdrop, {});
    if (!ready || backdrop.image.isNull())
        return;
    // Repaint the same privacy-checked frame from its clean backdrop. If
    // Nickel has not shown its power view yet, present() will use the result.
    snapshot = std::move(backdrop);
    compose();
    presentation->updateSleepScreen(snapshot.image, snapshot.image.rect());
}

void HomeSleepScreen::compose()
{
    if (snapshot.image.isNull())
        return;
    const auto battery = nativeReaderBattery();
    paintedBattery = battery;
    const auto status = poweredOff ? reader::SleepStatus::PoweredOff
            : battery.fullyCharged ? reader::SleepStatus::Charged
            : battery.charging     ? reader::SleepStatus::Charging
                                   : reader::SleepStatus::Sleeping;
    snapshot.image = reader::sleepDesignImage(std::move(snapshot.image), snapshot, battery.percent,
                                              status, &underlay);
    snapshot.dimPage = false;
}

void HomeSleepScreen::present()
{
    // Nickel owned the outgoing screen. Clean it when the cover first paints.
    if (!snapshot.image.isNull())
        presentation->presentSleepScreen(snapshot.image, snapshot.orientation, true);
}

void HomeSleepScreen::clear()
{
    statusChosen = false;
    homeOrientation = Qt::PrimaryOrientation;
    clearFrame();
}

void HomeSleepScreen::clearFrame()
{
    presentation->clearSleepScreen();
    snapshot = {};
    underlay.clear();
    shutdownBackdrop = {};
    fontBackdrop = {};
    homeBackdrop = {};
    poweredOff = false;
}

void HomeSleepScreen::updateBattery()
{
    if (poweredOff || (snapshot.image.isNull() && !batteryChanged))
        return;
    const auto battery = nativeReaderBattery();
    if (batteryChanged)
        batteryChanged(battery);
    if (snapshot.image.isNull())
        return;
    // The sleep screen only shows the percentage while charging or fully charged.
    if (battery.charging == paintedBattery.charging
        && battery.fullyCharged == paintedBattery.fullyCharged
        && ((!battery.charging && !battery.fullyCharged)
            || battery.percent == paintedBattery.percent))
        return;
    paintedBattery = battery;
    const auto status = battery.fullyCharged ? reader::SleepStatus::Charged
            : battery.charging               ? reader::SleepStatus::Charging
                                             : reader::SleepStatus::Sleeping;
    const auto area =
            reader::repaintSleepStatus(snapshot.image, underlay, snapshot, battery.percent, status);
    if (!area.isEmpty())
        presentation->updateSleepScreen(snapshot.image, area);
}
} // namespace kobalt::nickel
