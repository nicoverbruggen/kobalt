#include "diagnostics.h"
#include "clocks.h"
#include "native_tile_cover.h"
#include "reading/appearance_settings.h"
#include "reader_coordinator.h"
#include "native_wifi_power.h"
#include "standalone_entry.h"
#include "library_session.h"
#include "home_sleep_screen.h"
#include "window_presentation.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "book_menu.h"
#include "browser_handoff.h"
#include "app/reader_window.h"
#include "reading/reading_book.h"
#include "reading/rendering_mode.h"
#include "storage/profile_database.h"
#include "storage/annotation_database.h"
#include "storage/reader_storage.h"
#include "storage/preview_store.h"
#include "storage/sleep_snapshot.h"
#include "reading/reader_session.h"
#include "engine/engine_activity.h"
#include "native_lifecycle.h"
#include "native_authorization.h"
#include "native_publication.h"
#include "native_progress.h"
#include "progress_policy.h"
#include "native_reading_session.h"
#include "native_dictionary.h"
#include "publication/native_resources.h"
#include "publication/local_resources.h"
#include "reading_bridge.h"
#include "engine_positions.h"
#include "native_ui.h"
#include "native_fallback.h"
#include "native_font_scale.h"
#include "platform/api/reader_orientation.h"
#include "platform/api/reader_refresh.h"
#include "orientation.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "reader_environment.h"
#ifdef KOBALT_PACKAGE_READER
#  include "update_window.h"
#endif
#include "reader_host_services.h"
#include "ui/style/fonts.h"
#include "app/reader_interface.h"
#include "app/messages/opening_message.h"
#include "app/messages/recovery_message.h"
#ifdef KOBALT_SCENARIO_PLAYER
#  include "app/messages/benchmark_message.h"
#endif
#include "platforms/kobo/display/screen_density.h"
#include <NickelHook.h>
#include "native_sync_network.h"
#include <QDir>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QTimer>
#include <QKeyEvent>
#include <QScreen>
#ifdef KOBALT_SCENARIO_PLAYER
#  include "sync/kosync.h"
#  include "scenario/player.h"
#  include "scenario/sleep_persistence.h"
#  include <QJsonArray>
#  include <QJsonDocument>
#  include <QMouseEvent>
#  include "scenario/files.h"
#  include <QWindow>
#  include <dlfcn.h>
#endif
#include <QThread>
#include <QJsonDocument>
#include <cstring>
#include <utility>

namespace kobalt::nickel {
using kobalt::storage::readJson;
using kobalt::storage::writeJson;

namespace {
// A profile path as the user finds it on the Kobo's storage over USB.
QString usbPath(QString path)
{
    if (path.startsWith(QLatin1String("/mnt/onboard/")))
        path.remove(0, int(qstrlen("/mnt/onboard/")));
    return path;
}

bool externalScreenVisible(const QWidget *reader)
{
    auto *active = QApplication::activeWindow();
    const auto *window = reader->window();
    return !reader->isVisible() || NativeDialogOverlay::activeFor(reader)
            || (active && active != window && !window->isAncestorOf(active));
}

QPointer<ReaderCoordinator> activeCoordinator;
#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
bool benchmarkTypographyEnabled = false;

bool benchmarkPublication(const QString &identity)
{
    return identity == QStringLiteral("file:///mnt/onboard/kobalt-benchmark.kepub.epub");
}

#endif
#ifdef KOBALT_SCENARIO_PLAYER
// Nickel's own store sync, for the evaluation player. On firmware 4.46.23836
// and 6.0.279225 the status-bar sync button calls N3SyncManager::sync(). The
// call returns once the sync has started, and Nickel's workers do the rest.
struct NativeSync
{
    QObject *(*instance)() = reinterpret_cast<decltype(instance)>(
            dlsym(RTLD_DEFAULT, "_ZN13N3SyncManager14sharedInstanceEv"));
    void (*sync)(QObject *) = reinterpret_cast<decltype(sync)>(dlsym(RTLD_DEFAULT,
                                                                     "_ZN13N3SyncManager4syncEv"));
    bool (*syncing)(const QObject *) = reinterpret_cast<decltype(syncing)>(
            dlsym(RTLD_DEFAULT, "_ZNK15SyncManagerBase9isSyncingEv"));

    QObject *manager() const { return instance && sync && syncing ? instance() : nullptr; }
};

// The radio calls a scenario uses to start from Wi-Fi off. off() is the call
// that KOSync's release makes after a sync it connected for.
struct NativeRadio
{
    QObject *(*instance)() = reinterpret_cast<decltype(instance)>(
            dlsym(RTLD_DEFAULT, "_ZN15WirelessManager14sharedInstanceEv"));
    void (*off)(QObject *) = reinterpret_cast<decltype(off)>(dlsym(RTLD_DEFAULT,
                                                                   "_ZN15WirelessManager3offEv"));
    bool (*up)(QObject *) = reinterpret_cast<decltype(up)>(dlsym(RTLD_DEFAULT,
                                                                 "_ZNK15WirelessManager2upEv"));

    QObject *manager() const { return instance && off && up ? instance() : nullptr; }
};
#endif
} // namespace

#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
extern "C" __attribute__((visibility("default"))) int
kobalt_benchmark_typography_v1(const char *contentId, int enable)
{
    if (!qApp || QThread::currentThread() != qApp->thread() || !contentId
        || (enable != 0 && enable != 1) || !benchmarkPublication(QString::fromUtf8(contentId))
        || !activeCoordinator || (enable && !activeCoordinator->idleForBenchmark()))
        return 0;
    if (!enable && !activeCoordinator->clearBenchmarkReader())
        return 0;
    benchmarkTypographyEnabled = enable != 0;
    return 1;
}

extern "C" __attribute__((visibility("default"))) int
kobalt_benchmark_state_v1(const char *contentId, char *buffer, int capacity)
{
    if (!qApp || QThread::currentThread() != qApp->thread() || !contentId || !buffer
        || capacity <= 0 || !activeCoordinator)
        return 0;
    const auto state = activeCoordinator->benchmarkState(QString::fromUtf8(contentId));
    if (state.isEmpty())
        return 0;
    const auto json = QJsonDocument(state).toJson(QJsonDocument::Compact);
    if (json.size() >= capacity)
        return 0;
    std::memcpy(buffer, json.constData(), json.size());
    buffer[json.size()] = '\0';
    return json.size();
}

extern "C" __attribute__((visibility("default"))) int
kobalt_benchmark_command_v1(const char *contentId, int command, int argument)
{
    if (!qApp || QThread::currentThread() != qApp->thread() || !contentId || !activeCoordinator)
        return 0;
    return activeCoordinator->benchmarkCommand(QString::fromUtf8(contentId), command, argument);
}

extern "C" __attribute__((visibility("default"))) int
kobalt_benchmark_seek_v1(const char *contentId, const char *pageStart)
{
    if (!qApp || QThread::currentThread() != qApp->thread() || !contentId || !pageStart
        || !activeCoordinator)
        return 0;
    return activeCoordinator->benchmarkCommand(QString::fromUtf8(contentId), 5, 0,
                                               QString::fromUtf8(pageStart));
}

extern "C" __attribute__((visibility("default"))) int
kobalt_benchmark_reader_v1(const char *contentId, int enable)
{
    if (!qApp || QThread::currentThread() != qApp->thread() || !contentId
        || (enable != 0 && enable != 1) || !benchmarkPublication(QString::fromUtf8(contentId))
        || !benchmarkTypographyEnabled || !activeCoordinator)
        return 0;
    return activeCoordinator->selectBenchmarkReader(enable != 0);
}

bool ReaderCoordinator::selectBenchmarkReader(bool enabled)
{
    return idleForBenchmark() && bindings_.setBenchmarkReader
            && bindings_.setBenchmarkReader(enabled ? 1 : 0);
}

bool ReaderCoordinator::clearBenchmarkReader()
{
    // Cleanup may run while the reader finishes its closing jobs.
    return !bindings_.setBenchmarkReader || bindings_.setBenchmarkReader(-1);
}

QJsonObject ReaderCoordinator::benchmarkState(const QString &identity) const
{
    if (!benchmarkTypographyEnabled || !benchmarkPublication(identity) || identity != run.identity
        || !run.reader)
        return {};
    auto state = run.reader->benchmarkState();
    if (!state.isEmpty())
        state["book"] = identity;
    return state;
}

bool ReaderCoordinator::benchmarkCommand(const QString &identity, int command, int argument,
                                         const QString &anchor)
{
    return benchmarkTypographyEnabled && benchmarkPublication(identity) && identity == run.identity
            && run.reader && run.reader->benchmarkCommand(command, argument, anchor);
}

#endif

ReaderCoordinator::ReadingRun::ReadingRun() = default;
ReaderCoordinator::ReadingRun::~ReadingRun() = default;

ReaderCoordinator::ReaderCoordinator(ReaderEnvironment &environment, CoordinatorBindings bindings,
                                     QObject *parent)
    : QObject(parent),
      environment_(environment),
      bindings_(bindings),
      lifecycle(new kobalt::NativeLifecycle(this)),
      authorization(new kobalt::NativeAuthorization(this))
{
    activeCoordinator = this;
    homeSleep = std::make_unique<HomeSleepScreen>(environment_.paths, this);
    authorization->revoked = [this](kobalt::NativeAuthorization::Reason) {
        const QPointer<ReaderWindow> reader = run.reader;
        if (reader)
            reader->revokeNativeReading();
        homeAfterClose = false;
        homeSleep->forget();
        if (run.sourceLease)
            run.sourceLease->revoke();
        timer.stop();
        // Hiding a reader inside a page would leave Nickel's page empty until
        // disposal ends, so the page goes at once and Nickel shows its view.
        if (readerPage)
            releaseReaderPage();
        else if (reader)
            reader->hide();
        // Save the local checkpoint and release all content without native
        // progress writeback or retrying the retained opening request.
        disposeForTransition([this] { status("authorization-lost"); }, false);
    };
    lifecycle->readerInputActive = [this] { return run.reader && run.reader->isVisible(); };
    lifecycle->afterStandby = [this] {
        if (!busy && run.reader)
            run.reader->resumeReadingClock();
    };
    // busy covers the whole opening, also before and after its engine jobs.
    // A fallback or error dialog also sets busy, but waits for the user.
    lifecycle->openingWorkPending = [this] { return busy && !run.fallbackAlert; };
    lifecycle->openingSaveParked = [this] {
        return sleepingOpening && sleepingOpening->openingSaveParked();
    };
    lifecycle->sleepWorkBlocker = [this]() -> const char * {
        if (homeSleep->waitingForFonts())
            return "sleep-fonts";
        if (run.reader && run.reader->pendingNetworkSync())
            return "network-sync";
        return run.reader && run.reader->pendingStorageSave() ? "reader-save" : nullptr;
    };
    // Outside the reader, Kobalt's screen still uses its own type. The fonts
    // load with the first book otherwise. Load them once, only when the home
    // screen draws, and never while a reader owns them. Input cannot arrive
    // while the device sleeps or powers off.
    homeSleep->setFontSource(environment_, [this] { return loadInterfaceFonts(); });
    lifecycle->sleep = [this] {
        if (lifecycle->shuttingDown())
            return;
        homeSleep->pauseBookUpdates(true);
        homeSleep->clearFrame();
        homeAfterClose = false;
        authorization->setBlocked(true);
        timer.stop();
        // Hide a retry notice from the previous wake before capturing Home.
        if (sleepingOpening && !lifecycle->storageBlocked())
            sleepingOpening->setOpeningSaveState(OpeningSaveState::Sleeping);
        const bool browser = run.reader && BrowserHandoff::activeFor(run.reader);
        const bool homeOwnsSleep = busy || !run.reader || browser;
        // The page of a reader that is not shown yet is empty. It goes
        // before the capture of Nickel's screen below.
        if (busy && readerPage)
            releaseReaderPage();
        // A preparing reader can outlive asynchronous disposal. Prepare its
        // private backdrop before disposal changes the run or its busy state.
        // Once closed, identity is only retained for reuse: consult Nickel then.
        if (bindings_.enabled() && homeOwnsSleep)
            homeSleep->prepareHomeScreen(false, busy || run.reader ? run.identity : QString());
        if (busy) {
            if (!lifecycle->draining)
                disposeForTransition([] { });
        } else if (run.reader) {
            // The browser owns the screen while this reader is already
            // hidden. Keep its saved position without creating a sleep cover.
            if (BrowserHandoff::activeFor(run.reader))
                run.reader->checkpoint();
            else
                run.reader->sleepReader(externalScreenVisible(run.reader));
        } else if (run.fallbackAlert) {
            disposeForTransition([] { });
        }
    };
    lifecycle->sleepViewReady = [this] {
        if (run.reader && !busy && !BrowserHandoff::activeFor(run.reader))
            run.reader->sleepViewReady();
        // Preparation may finish disposing between the sleep and view signals.
        // Present a prepared Home frame independently of the remaining reader.
        homeSleep->present();
    };
    lifecycle->beforeWake = [this] {
        homeSleep->clearFrame();
        if (run.reader && !busy) {
            run.reader->prepareWake();
        }
    };
    lifecycle->cancelWake = [this] {
        if (run.reader && !busy) {
            run.reader->cancelWake();
        }
    };
    lifecycle->wake = [this] {
        homeSleep->pauseBookUpdates(false);
        homeSleep->clear();
        if (sleepingOpening) {
            sleepingOpening->setOpeningSaveState(OpeningSaveState::Awake);
            return;
        }
        if (lifecycle->draining || busy) {
            return;
        }
        authorization->setBlocked(false);
        timer.start();
        // A book preloaded at Home first gets an authorization session at the tap.
        if (run.reader || (run.session && authorization->generation())) {
            const bool allowed = authorization->checkNow();
            if (allowed && run.reader && !BrowserHandoff::activeFor(run.reader)) {
                run.reader->wakeReader();
                // A sync can finish while the device sleeps. Check after the wake paint.
                checkProgressSoon();
            } else if (!allowed && (run.reader || run.session) && !lifecycle->draining) {
                // A deferred or unavailable check must not leave an invisible
                // reader holding Nickel's backing store indefinitely.
                kobalt::diagnostic("resume-authorization-unavailable", {},
                                   kobalt::DiagnosticSeverity::Warning);
                // An unverified account must not receive native progress or time writes.
                disposeForTransition([this] { status("authorization-unavailable"); }, false);
            }
        }
    };
    lifecycle->prepareUsb = [this](std::function<void()> ready) {
        homeSleep->clear();
        homeAfterClose = false;
        authorization->setBlocked(true);
        timer.stop();
        disposeForTransition(std::move(ready), false, true);
    };
    lifecycle->usbCancelled = [this] {
        if (sleepingOpening && (lifecycle->sleepRequested() || NativeLifecycle::suspended()))
            sleepingOpening->setOpeningSaveState(OpeningSaveState::Sleeping);
        // finishWake resumes an awake reader once Nickel's views are clear.
    };
    lifecycle->storageReleased = [this] {
        homeSleep->releaseBooks();
        environment_.invalidateAssets();
        // The files can change while the computer has the storage.
        interfaceFontsLoaded = false;
        preparedControls.reset();
    };
    lifecycle->storageRestored = [this] {
        homeSleep->restoreBooks();
#ifdef KOBALT_READER_HARDWARE
        if (startupReady)
            environment_.recordSuccessfulLaunch(NativeLifecycle::stockStorageGeneration);
#endif
        environment_.verifyAssets(
                this, "usb",
                [this](bool valid) {
                    if (valid)
                        prepareReaderControls();
                },
                NativeLifecycle::stockStorageGeneration);
    };
    lifecycle->preparePowerScreen = [this](NativeLifecycle::Shutdown mode) {
        homeSleep->pauseBookUpdates(true);
        if (mode == NativeLifecycle::Shutdown::Reboot) {
            homeSleep->clear();
            return;
        }
        // The reader hides after handing its sleep frame to Nickel, but still
        // owns this book and the clean backdrop needed for power-off.
        const bool readerOwnsScreen = run.reader && !busy && !BrowserHandoff::activeFor(run.reader);
        if (readerOwnsScreen)
            homeSleep->preparePowerOff(run.reader->powerScreenSnapshot());
        else if (bindings_.enabled())
            homeSleep->prepareHomeScreen(true, busy || run.reader ? run.identity : QString());
        else
            homeSleep->clear();
        // Nickel can keep the existing power view visible through shutdown.
        if (lifecycle->sleepRequested())
            homeSleep->present();
    };
    lifecycle->prepareShutdown = [this](NativeLifecycle::Shutdown mode,
                                        std::function<void()> ready) {
        homeAfterClose = false;
        authorization->setBlocked(true);
        timer.stop();
        // Revocation can dispose the reader while its bookmark is being
        // exported. Keep the shutdown continuation with the shared drain.
        cleanupCallbacks.append(std::move(ready));
        if (disposingForUsb)
            return; // The USB drain already owns the files and the continuation.
        if (sleepingOpening) {
            // The original disposal already owns the reader and its completion.
            sleepingOpening->setOpeningSaveState(mode == NativeLifecycle::Shutdown::BatteryLow
                                                         ? OpeningSaveState::LowBatteryShutdown
                                                         : OpeningSaveState::Required);
        } else if (run.reader && !busy) {
            run.reader->showShutdownNotice(mode == NativeLifecycle::Shutdown::Reboot);
            // The lifecycle deadline ends the wait, so a failed save never
            // asks the reader to choose between Retry and Quit here.
            run.reader->prepareShutdown([this] { disposeForTransition([] { }); }, true);
        } else
            disposeForTransition([] { });
    };
    routeLifecycleToLibrary();
    if (bindings_.installInput)
        bindings_.installInput(this);
    connect(&timer, &QTimer::timeout, this, [this] { poll(); });
    // Nickel's sleep, wake, USB and sync signals drive the reader. This check
    // repeats the visibility checks in case a transition left the reader in the
    // wrong state. It reads Nickel's saved position only after a signal or a
    // failed read, or once a minute when Nickel's signals are unavailable.
    // A visible reader runs it on its clock tick (minuteTicked); this timer is
    // the fallback for a hidden or sleeping reader, and slightly longer than a
    // minute so a ticking clock always comes first.
    timer.setTimerType(Qt::PreciseTimer);
    timer.setInterval(65000);
    if (!lifecycle->blocked())
        timer.start();
    if (!NativeLifecycle::stockStorageBlocked() && available()) {
        openingDark = storage::readPreferences(environment_.paths.preferences())
                              .object.value("dark_mode")
                              .toBool(false);
    }
#ifdef KOBALT_SCENARIO_PLAYER
    // A device set up for scenarios must not sync the benchmark book, also
    // not when a person opens it to start the run.
    if (!NativeLifecycle::stockStorageBlocked()
        && QFile::exists(QString::fromLatin1(configDir) + "/scenarios/scenarios.json"))
        kobalt::kosync::pauseAutomatic(true);
#endif
}

void forgetHomeSleepScreen()
{
    if (activeCoordinator)
        activeCoordinator->forgetSleepScreen();
    else if (!NativeLifecycle::suspended() && NativeLifecycle::nativeSessionSaveAllowed()) {
        const auto path = storage::Paths{ QString::fromLatin1(profileDir) }.sleepScreen();
        storage::queueSleepSnapshotWork(path, [path] { storage::removeSleepSnapshot(path); });
    }
}

void ReaderCoordinator::forgetSleepScreen()
{
    if (!lifecycle->storageBlocked() && !lifecycle->shuttingDown())
        homeSleep->forget();
}

bool interceptHomeKey(QKeyEvent *event)
{
    return activeCoordinator && activeCoordinator->handleHomeKey(event);
}

bool ReaderCoordinator::handleHomeKey(QKeyEvent *event)
{
    if (!bindings_.goHome
        || (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)) {
        return false;
    }
    if (event->key() != Qt::Key_Home || event->modifiers() != Qt::NoModifier || lifecycle->blocked()
        || kobalt::NativeLifecycle::suspended()) {
        return false;
    }
    const bool readerVisible =
            run.reader && run.reader->isVisible() && !BrowserHandoff::activeFor(run.reader);
    if (readerVisible && sleepingOpening) {
        // Only Retry or Quit may resolve the failed opening save.
        event->accept();
        return true;
    }
    const bool openingVisible =
            (run.loading && run.loading->window() && run.loading->window()->isVisible())
            || (run.fallbackAlert && run.fallbackAlert->isVisible());
    if (!homeAfterClose && !readerVisible && !openingVisible) {
        return false;
    }
    // Consume both edges. Nickel must navigate only after the normal close
    // has saved progress and released the book, including any exit choices.
    if (event->type() == QEvent::KeyPress && !event->isAutoRepeat() && !homeAfterClose) {
        homeAfterClose = true;
        if (readerVisible) {
            run.reader->close();
        } else {
            disposeForTransition([this] { finishHomeNavigation(); });
        }
    }
    event->accept();
    return true;
}

void ReaderCoordinator::finishHomeNavigation()
{
    if (std::exchange(homeAfterClose, false) && !lifecycle->blocked()
        && !kobalt::NativeLifecycle::suspended()) {
        bindings_.goHome();
    }
}

bool ReaderCoordinator::idleForBenchmark() const
{
    return !busy && !run.reader && !run.fallbackAlert && !lifecycle->draining;
}

void ReaderCoordinator::finishStartup()
{
    homeSleep->observeBooks();
#ifdef KOBALT_READER_HARDWARE
    startupReady = true;
    environment_.recordSuccessfulLaunch(NativeLifecycle::stockStorageGeneration);
#endif
    const auto directory = environment_.paths.previews();
    if (storage::previewMigrationNeedsScan(directory))
        lifecycle->scanLibrary([directory] { storage::completePreviewMigration(directory); });
}

bool ReaderCoordinator::available() const
{
    return lifecycle->connected() && authorization->available()
            && kobalt::NativeReadingSession::available();
}

bool ReaderCoordinator::begin(const RetainOpening &retainOpening)
{
    QElapsedTimer openingStarted;
    openingStarted.start();
    if (updating)
        return true;
    if (!available() || !environment_.interface() || !environment_.assetsAvailable())
        return false;
    if (lifecycle->blocked() || lifecycle->draining)
        return true;
    if (!bindings_.enabled() || kobalt::NativeLifecycle::suspended())
        return false;
    // Ignore another opening while this request owns the modal loading UI.
    if (busy || run.reader || run.fallbackAlert)
        return true;
    auto request = retainOpening();
    if (!request)
        return false;
    if (!readerBookFormatSupported(request->volume()))
        return false;
    // A preload that is still running gives way to the book that was tapped.
    // One that finished is the kept book in run.session.
    cancelPreload();
    run.opening = std::move(request);
    busy = true;
    watch();
    run.openingTimer = openingStarted;
    run.openingTimings = qt::object({ { "handoff_ms", double(openingStarted.elapsed()) } });
    QWidget *background = QApplication::activeWindow();
    for (auto *window : QApplication::topLevelWidgets())
        if (window->isVisible() && window->inherits("MainWindowView")) {
            background = window;
            break;
        }
    run.interface = environment_.interface();
    run.loading = run.interface->createOpeningSurface(background, openingDark,
                                                      readerHostServices().presentation);
    ignoreNativeFontScale(run.loading->window());
    connect(run.loading->window(), &QDialog::rejected, this, [this] { cancelOpening(); });
    const auto epoch = generation;
    run.loading->afterFirstPaint([this, epoch] {
        if (epoch != generation || !busy || !run.opening || !run.loading)
            return;
        const auto elapsed = run.openingTimer.elapsed();
        run.openingTimings["first_frame_ms"] = double(elapsed);
        diagnostic("opening-first-frame", { { "elapsed_ms", double(elapsed) } });
        const QPointer<ReaderCoordinator> guard(this);
        environment_.whenOpeningFontsReady([guard, epoch] {
            if (guard && epoch == guard->generation && guard->busy && guard->run.opening
                && guard->run.loading)
                guard->prepareOpeningControls();
        });
    });
    run.loading->window()->show();
    run.loading->window()->raise();
    return true;
}

// A retained book shows only the logo until the loading controls are needed.
static constexpr int preparedLoadingDelay = 600;

void ReaderCoordinator::prepareOpeningControls()
{
    QString nextIdentity, nextPath;
    const auto route = readerBookCandidateRoute(run.opening->volume(), &nextIdentity, &nextPath);
    run.openingTimings["candidate_ms"] = double(run.openingTimer.elapsed());
    if (route == ReaderBookRoute::Unsupported) {
        auto fallback = std::move(run.opening);
        release();
        if (fallback && !lifecycle->blocked() && !lifecycle->draining
            && !NativeLifecycle::suspended())
            fallback->openStock();
        return;
    }
    const bool prepared = run.session && nextIdentity == run.identity && nextPath == run.filePath;
    const bool discardRetained = run.session && !prepared;
    run.identity = nextIdentity;
    const auto values = symbol<QVariantMap (*)(const void *)>("_ZNK6Volume11getDbValuesEv");
    homeSleep->setOpeningBook(nextIdentity, values ? values(run.opening->volume()) : QVariantMap());
    run.filePath = nextPath;
    // The logo splash has reached Qt's backing store. No font registration,
    // storage commit or live widget layout can hold up that first feedback.
    kobalt::markMemoryBase();
    if (!kobalt::ui::initializeOpeningFonts(environment_.assets)) {
        missingAssets(environment_.assetsAvailable());
        return;
    }
    // Each step until the book work starts, to find time spent outside Kobalt.
    const auto step = [this](const char *name) {
        diagnostic("opening-step",
                   { { "step", QString::fromLatin1(name) },
                     { "elapsed_ms", double(run.openingTimer.elapsed()) } });
    };
    step("fonts");
    const bool armed = writeJson(activePath, kobalt::qt::object({ { "book", run.identity } }));
    step("armed");
    if (!armed || !authorization->begin(run.identity)) {
        if (!armed)
            diagnostic("session-arm-failed", {}, DiagnosticSeverity::Error);
        auto fallback = std::move(run.opening);
        release();
        if (fallback && !lifecycle->blocked() && !lifecycle->draining
            && !NativeLifecycle::suspended())
            fallback->openStock();
        return;
    }
    step("authorized");
    auto preferences = storage::readPreferences(environment_.paths.preferences()).object;
    openingDark = preferences.value("dark_mode").toBool(false);
    run.interface->setDensity(currentScreenDensity());
    run.interface->setLargeText(nativeFontScale());
    // The reader saves the migration when it opens.
    appearance::migrateSlightlyLargerText(preferences, ui::platformTextScale());
    ui::setInterfaceTextSize(appearance::interfaceTextSize(preferences));
    step("screen");
    if (prepared) {
        const auto epoch = generation;
        const auto coverPath = nativeReaderCoverPath(run.opening->volume());
        kobalt::qt::later(preparedLoadingDelay, this, [this, epoch, preferences, coverPath] {
            if (epoch != generation || !busy || !run.loading || run.reader)
                return;
            diagnostic("opening-controls-late");
            {
                NativeFontScaleScope building;
                run.loading->prepareControls(preferences);
            }
            run.loading->loadCover(coverPath);
            run.loading->setProgress(kobalt::openingProgressPercent(
                    run.openingStage, run.openingPercent, run.openingTimer.elapsed()));
        });
        ui::setInterfaceWeight(ui::heavierTextSteps);
    } else {
        NativeFontScaleScope building;
        ui::setInterfaceWeight(ui::heavierTextSteps);
        run.loading->prepareControls(preferences);
    }
    if (!prepared && nativeTileCoverProbeEnabled()) {
        const auto image = nativeTileCoverProbeImage(run.opening->volume());
        run.loading->window()->setProperty("kobalt_tile_cover_probe", true);
        run.loading->setCover(image);
        diagnostic("tile-cover-probe-seeded",
                   qt::object({ { "generation", double(generation) },
                                { "width", image.width() },
                                { "height", image.height() },
                                { "image_key", QString::number(image.cacheKey()) } }));
    }
    if (!prepared)
        run.loading->loadCover(nativeReaderCoverPath(run.opening->volume()));
    run.openingStage = OpeningStage::Content;
    run.openingPercent = -1;
    run.progressPainted = -1000;
    updateOpening(OpeningStage::Content, 0);
    const auto epoch = generation;
    step("controls");
    const auto continueOpening = [this, epoch, route, discardRetained, preferences] {
        if (epoch != generation || !busy || !run.opening || !run.loading)
            return;
        run.openingTimings["loading_frame_ms"] = double(run.openingTimer.elapsed());
        diagnostic("opening-step",
                   { { "step", QStringLiteral("after-paint") },
                     { "elapsed_ms", run.openingTimings.value("loading_frame_ms").toDouble() } });
        if (discardRetained) {
            if (run.sourceLease)
                run.sourceLease->cancel();
            run.session.reset();
            run.sourceLease.reset();
        }
        prepareOpening(route, preferences);
    };
    // The wait lets the loading controls paint before the work starts. A
    // prepared book shows only the logo, which has painted already, and on a
    // Kobo the wait for the next event pass took about 0.4 s.
    if (prepared)
        continueOpening();
    else
        run.loading->afterFirstPaint(continueOpening);
}

void ReaderCoordinator::missingAssets(bool assetsReady)
{
    kobalt::diagnostic(assetsReady ? "interface-fonts-unavailable" : "assets-unavailable");
    const bool filesystemRecovery =
            !assetsReady && environment_.assets.hasFilesystemRecoveryFiles();
    if (filesystemRecovery) {
        kobalt::diagnostic("asset-filesystem-recovery");
    }
    auto fallback = std::move(run.opening);
    release();
    run.fallbackAlert =
            kobalt::showMissingAssetsAlert(QStringLiteral(KOBALT_VERSION), filesystemRecovery);
    if (!run.fallbackAlert) {
        kobalt::diagnostic("assets-alert-unavailable", {}, kobalt::DiagnosticSeverity::Warning);
        status("stock");
        if (fallback && !lifecycle->blocked() && !lifecycle->draining
            && !kobalt::NativeLifecycle::suspended()) {
            fallback->openStock();
        }
        return;
    }
    busy = true;
    watch();
    const auto epoch = generation;
    connect(run.fallbackAlert.data(), &QDialog::finished, this, [this, epoch] {
        if (epoch == generation) {
            busy = false;
            run.fallbackAlert.clear();
            status("ready");
        }
    });
    status("assets-unavailable");
}

void ReaderCoordinator::prepareOpening(kobalt::ReaderBookRoute candidate, QJsonObject preferences)
{
    // Nickel initializes its own database and imports books during startup.
    // Wait until a reading request, with the loading view already painted,
    // before opening our database or importing the profile's saved files.
    if (!profilePrepared) {
        kobalt::storage::ProfileRecovery recovery;
        profilePrepared = kobalt::storage::prepareProfile(environment_.paths, &recovery);
#ifdef KOBALT_PACKAGE_READER
        if (!environment_.presentationTrial.isEmpty()
            && (recovery.storageFailed || !profilePrepared || recovery.recovered())) {
            recoverFailedTrial();
            return;
        }
#endif
        if (recovery.storageFailed) {
            fail(strings::get("opening.storage_failed_detail"), kobalt::OpeningFallback::Storage);
            return;
        }
        // Profile preparation can replace damaged settings with defaults.
        preferences = kobalt::storage::readPreferences(environment_.paths.preferences()).object;
        if (recovery.recovered())
            pendingNotice = kobalt::profileRecoveryNotice(
                    recovery, usbPath(environment_.paths.directory + "/backups"));
    }
    if (!historyProfile && kobalt::annotationDatabaseEnabled()) {
        QString error;
        if (profilePrepared)
            historyProfile =
                    kobalt::ReadingHistory::openProfile(environment_.paths.directory, &error);
        if (!historyProfile) {
            fail(error == "profile-in-use" ? strings::get("error.profile_already_in_use")
                                           : strings::get("error.saved_data_unavailable"));
            return;
        }
    }
    status("loading");
    const bool assetsReady = environment_.assetsAvailable();
    bool fontsChanged = false;
    // Loaded faces stay valid until USB releases the assets. Loading them again
    // would read and hash the same files and reset the private text caches.
    if (!interfaceFontsLoaded || !assetsReady)
        interfaceFontsLoaded = assetsReady
                && kobalt::ui::initializeInterfaceFonts(environment_.assets, &fontsChanged);
    if (!interfaceFontsLoaded) {
        missingAssets(assetsReady);
        return;
    }
    if (fontsChanged) {
        run.loading->refreshFonts();
    }
    QString identity, path;
    const auto route = candidate == kobalt::ReaderBookRoute::Direct
            ? kobalt::readerBookRoute(run.opening->volume(), &identity, &path)
            : candidate;
    if (route == kobalt::ReaderBookRoute::Protected) {
        fail(QString(), kobalt::OpeningFallback::Protected);
    } else if (route == kobalt::ReaderBookRoute::Remembered) {
        fail(QString(), kobalt::OpeningFallback::Remembered);
    } else if (route == kobalt::ReaderBookRoute::Failed) {
        fail(strings::get("opening.failed"));
    } else if (route != kobalt::ReaderBookRoute::Direct || identity != run.identity
               || path != run.filePath) {
        fail(strings::get(
                "reader_controller.native_publication_does_not_match_the_opening_request"));
    } else {
        run.orientation = std::make_unique<kobalt::ReaderOrientation>(
                kobalt::nativeOrientationSensor(), kobalt::turnReaderScreen,
                kobalt::ownReaderRotation, kobalt::NativeLifecycle::pinScreenActive);
        run.orientation->configure(preferences);
        run.statePath = environment_.paths.bookState(run.identity);
        load(preferences);
    }
}

void ReaderCoordinator::updateOpening(kobalt::OpeningStage stage, int percent)
{
    if (!run.loading || int(stage) < int(run.openingStage))
        return;
    percent = qBound(0, percent, 100);
    const bool changedStage = stage != run.openingStage;
    if (!changedStage && percent <= run.openingPercent)
        return;
    // Limit display work on e-ink. Stage changes and completion are immediate.
    const auto now = run.openingTimer.elapsed();
    if (!changedStage && percent != 100 && now - run.progressPainted < 200)
        return;
    if (changedStage || percent == 100)
        kobalt::diagnostic("opening-stage",
                           kobalt::qt::object({ { "stage", int(stage) },
                                                { "percent", percent },
                                                { "elapsed_ms", double(now) } }));
    run.openingStage = stage;
    run.openingPercent = percent;
    run.progressPainted = now;
    run.loading->showProgress(kobalt::openingProgressPercent(stage, percent, now));
}

void ReaderCoordinator::status(const QString &value, const QString &reason)
{
    int nativeViews = 0, nativeReaders = 0;
    for (auto *widget : QApplication::allWidgets()) {
        const QByteArray type = widget->metaObject()->className();
        nativeViews += type == "ReadingView";
        nativeReaders += type == "PageImageReader";
    }
    kobalt::diagnostic("session",
                       kobalt::qt::object({ { "status", value },
                                            { "failed", !reason.isEmpty() },
                                            { "native_views", nativeViews },
                                            { "native_readers", nativeReaders },
                                            { "opening_timings", run.openingTimings } }));
    environment_.reportSession(kobalt::qt::object({ { "status", value },
                                                    { "reason", reason },
                                                    { "book", run.identity },
                                                    { "native_views", nativeViews },
                                                    { "native_readers", nativeReaders },
                                                    { "retained_book", bool(run.session) && !busy },
                                                    { "opening_timings", run.openingTimings } }));
    nh_log("reader: %s %s", qPrintable(value), qPrintable(reason));
}

void ReaderCoordinator::hideLoading()
{
    if (run.loading) {
        if (auto *window = run.loading->window())
            window->disconnect(this);
        run.loading.reset();
    }
}

void ReaderCoordinator::drainReadingJobs(std::function<void()> finished)
{
    kobalt::ReaderSession::drain(std::move(finished));
}

void ReaderCoordinator::disposeForTransition(std::function<void()> finished, bool nativeAllowed,
                                             bool usb)
{
    environment_.cancelOpeningFontWait();
    cancelPreload();
    authorization->end();
    if (run.fallbackAlert)
        run.fallbackAlert->reject();
    cleanupCallbacks.append(std::move(finished));
    if (lifecycle->draining) {
        if (usb && !disposingForUsb && run.reader) {
            disposingForUsb = true;
            saveBeforeUsb = false;
            finishDisposal(busy ? "cancelled" : "closed", false);
        }
        return;
    }
    disposingForUsb = usb;
    saveBeforeUsb = usb && !busy;
    lifecycle->draining = true;
    if (busy && run.reader && nativeAllowed && !lifecycle->storageBlocked()
        && !lifecycle->shuttingDown()
        && (lifecycle->sleepRequested() || NativeLifecycle::deviceSleeping())) {
        sleepingOpening = run.reader;
        sleepingOpening->setOpeningSaveState(OpeningSaveState::Sleeping);
    }
    const QString finalStatus = busy ? "cancelled" : "closed";
    ++generation;
    if (run.sourceLease)
        run.sourceLease->cancel();
    kobalt::engineActivity().pause(false);
    // The page of a reader that was never shown is empty, and the save below
    // can outlast the opening view. The page goes first, so that Nickel
    // shows its own view at once, as it did before the reader had a page.
    if (busy && readerPage)
        releaseReaderPage();
    hideLoading();
    finishDisposal(finalStatus, nativeAllowed);
}

void ReaderCoordinator::finishDisposal(const QString &finalStatus, bool nativeAllowed)
{
    if (run.reader) {
        const QPointer<ReaderCoordinator> guard(this);
        const auto reader = run.reader;
        const bool usb = disposingForUsb;
        const auto released = [guard, reader, finalStatus, nativeAllowed, usb](bool saved) {
            if (!guard || !reader || guard->run.reader != reader || guard->disposingForUsb != usb
                || (!usb && !NativeLifecycle::nativeSessionSaveAllowed()))
                return;
            // Reader completion means every in-flight write has ended, even
            // when the bounded save job failed. Do not renew its budget here.
#ifdef KOBALT_PACKAGE_READER
            if (guard->updating && !saved)
                guard->updateSaveFailed = true;
#endif
            if (!saved && !usb)
                kobalt::diagnostic("reader-disposed-unsaved", {},
                                   kobalt::DiagnosticSeverity::Error);
            if (reader == guard->sleepingOpening)
                guard->sleepingOpening.clear();
            guard->releaseReaderPage();
            delete reader.data();
            if (guard)
                guard->finishDisposal(finalStatus, nativeAllowed);
        };
        if (usb)
            reader->prepareUsb([released] { released(false); }, saveBeforeUsb);
        else
            reader->finishStorageSave(released, nativeAllowed);
        return;
    }
    homeSleep->setOpeningBook({}, {});
    run.session.reset();
    run.nativeProgress.reset();
    run.opening.reset();
    run.orientation.reset();
    busy = false;
    // The publication must outlive requests already using its native server.
    // Deleting sessions invalidates their GUI callbacks before draining.
    drainReadingJobs([this, finalStatus] {
        run.nativePublication.reset();
        run.sourceLease.reset();
        QFile::remove(activePath);
        status(finalStatus);
        kobalt::releaseResourceConnections([this] {
            disposingForUsb = saveBeforeUsb = false;
            lifecycle->draining = false;
            if (lifecycle->blocked() && !lifecycle->storageBlocked())
                kobalt::engineActivity().pause(true);
            // The reader and its savers are gone; leave one closed file.
            kobalt::storage::closeProfile();
            // USB must not export storage with the history ownership file open.
            // Reacquire and recover on the next opening after this drain.
            historyProfile.reset();
            const auto callbacks = std::exchange(cleanupCallbacks, {});
            for (const auto &callback : callbacks)
                callback();
            if (!lifecycle->blocked() && !lifecycle->draining) {
                kobalt::engineActivity().pause(false);
                authorization->setBlocked(false);
                timer.start();
            }
        });
    });
}

void ReaderCoordinator::release(bool endAuthorization)
{
    environment_.cancelOpeningFontWait();
    cancelPreload();
    if (endAuthorization)
        authorization->end();
    ++generation;
    if (run.fallbackAlert) {
        run.fallbackAlert->reject();
        run.fallbackAlert.clear();
    }
    if (run.sourceLease)
        run.sourceLease->cancel();
    hideLoading();
    homeSleep->setOpeningBook({}, {});
    run.session.reset();
    run.nativeProgress.reset();
    run.nativePublication.reset();
    run.opening.reset();
    run.orientation.reset();
    run.sourceLease.reset();
    busy = false;
    QFile::remove(activePath);
}

void ReaderCoordinator::cancelOpening()
{
    if (run.reader && busy) {
        disposeForTransition([this] { status("cancelled"); });
        return;
    }
    release();
    status("cancelled");
}

void ReaderCoordinator::fail(const QString &reason, kobalt::OpeningFallback state,
                             bool publicationRejected)
{
    const bool automatic = state == kobalt::OpeningFallback::Protected
            || state == kobalt::OpeningFallback::Remembered;
    const bool protectedBook = state == kobalt::OpeningFallback::Protected;
    kobalt::diagnostic(protectedBook       ? "opening-protected-handoff"
                               : automatic ? "opening-remembered-handoff"
                                           : "opening-failed",
                       { { "error_code", kobalt::diagnosticErrorCode(reason) } });
    auto fallback = std::move(run.opening);
    // Keep the splash on screen while releasing failed loading resources.
    auto view = std::move(run.loading);
    if (view && view->window())
        view->window()->disconnect(this);
    release(false);
    status("stock", reason);
    run.loading = std::move(view);
    if (fallback && run.loading && !lifecycle->blocked() && !lifecycle->draining
        && !kobalt::NativeLifecycle::suspended()) {
        const auto epoch = generation;
        const std::shared_ptr<kobalt::NativeOpening> retained(std::move(fallback));
        busy = true;
        watch();
        run.loading->showFallback(state, readerBrandName(readerBrand()));
        run.fallbackAlert = run.loading->window();
        kobalt::bindReaderFallback(
                this, run.fallbackAlert,
                [this, epoch, retained, publicationRejected] {
                    if (epoch != generation)
                        return;
                    busy = false;
                    run.fallbackAlert.clear();
                    hideLoading();
                    const bool allowed = !lifecycle->blocked() && !lifecycle->draining
                            && !kobalt::NativeLifecycle::suspended() && authorization->checkNow();
                    authorization->end();
                    if (allowed) {
                        if (publicationRejected)
                            kobalt::rememberNativeBook(run.identity, run.filePath, false);
                        retained->openStock();
                    }
                },
                automatic ? 3000 : -1);
        if (run.fallbackAlert)
            connect(run.fallbackAlert.data(), &QDialog::finished, this, [this, epoch] {
                if (epoch == generation) {
                    busy = false;
                    run.fallbackAlert.clear();
                    hideLoading();
                    authorization->end();
                }
            });
    } else {
        hideLoading();
        authorization->end();
    }
}

bool ReaderCoordinator::sameBook() const
{
    return busy && run.nativePublication && run.nativePublication->active();
}

void ReaderCoordinator::poll()
{
#ifndef KOBALT_READER_HARDWARE
    kobalt::NativeProgress::testCommand();
    kobalt::NativeReadingSession::testCommand();
    kobalt::NativeAuthorization::testCommand();
    if (!kobalt::NativeLifecycle::suspended())
        kobalt::NativeDictionary::testCommand();
#endif
    if (lifecycle->blocked() || lifecycle->draining)
        return;
    if (run.reader && !busy) {
        const bool hide = kobalt::NativeLifecycle::suspended();
        // A reader that is its own window hides for sleep. As a page of
        // Nickel's view stack it stays in its page, and Nickel covers the page.
        const bool awake = run.reader->isWindow() ? run.reader->isVisible() : !run.reader->asleep();
        if (hide && awake)
            run.reader->sleepReader(externalScreenVisible(run.reader));
        else if (!hide && !awake && !BrowserHandoff::activeFor(run.reader)) {
            authorization->setBlocked(false);
            if (!authorization->checkNow() || !run.reader)
                return;
            run.reader->wakeReader();
        }
        if (run.reader)
            run.reader->progressTick();
    } else if (busy && kobalt::NativeLifecycle::suspended())
        cancelOpening();
#ifdef KOBALT_READER_HARDWARE
    // Nothing needs watching without a book. The next opening starts the timer again.
    if (!run.reader && !busy)
        timer.stop();
#endif
}

void ReaderCoordinator::checkProgressSoon()
{
    // Leave Nickel's signal, or the opening and wake work, before reading
    // Nickel's saved position.
    QPointer<ReaderWindow> reader(run.reader);
    kobalt::qt::later(0, this, [this, reader] {
        if (reader && reader == run.reader && !busy && !lifecycle->blocked()
            && !lifecycle->draining)
            reader->progressTick();
    });
}

void ReaderCoordinator::watch()
{
    if (!lifecycle->blocked() && !timer.isActive())
        timer.start();
}

void ReaderCoordinator::load(const QJsonObject &globalPreferences)
{
    if (kobalt::NativeLifecycle::suspended()) {
        cancelOpening();
        return;
    }
    run.orientation->start(kobalt::shownOrientation(QGuiApplication::primaryScreen()));
    // A retained document is data, never proof that access is still allowed.
    if (run.session && !authorization->checkNow()) {
        if (!lifecycle->draining)
            fail(strings::get("reader_controller.native_authorization_is_unavailable"));
        return;
    }
    QString error;
    run.nativePublication = std::make_unique<kobalt::NativePublication>();
    if (!run.nativePublication->open(
                run.opening->volume(), run.opening->bookmark(), &error,
                bindings_.publicationKeys ? bindings_.publicationKeys(*run.opening) : nullptr)) {
        fail(error);
        return;
    }
    if (run.nativePublication->identity() != run.identity
        || run.nativePublication->path() != run.filePath) {
        if (bindings_.publicationMismatch)
            bindings_.publicationMismatch(*run.nativePublication, run.identity, run.filePath);
        fail(strings::get(
                "reader_controller.native_publication_does_not_match_the_opening_request"));
        return;
    }
    run.openingTimings["prepare_ms"] = run.openingTimer.elapsed();
    run.layoutStarted = run.openingTimer.elapsed();
    const auto stored =
            kobalt::storage::readBookState(environment_.paths, run.identity, run.statePath);
    if (stored.status != kobalt::storage::ReadStatus::Ok
        && stored.status != kobalt::storage::ReadStatus::Missing) {
        fail(strings::get("error.saved_data_unavailable"));
        return;
    }
    auto saved = stored.object;
    if (saved.value("book").toString() != run.identity)
        saved = {};
    run.nativeProgress = std::make_unique<kobalt::NativeProgress>(
            run.identity, isKoboCloudBook(run.opening->volume()));
    run.diskBaseline = run.nativeProgress->readOpening();
    const auto savedBaseline =
            kobalt::ReadingProgress::fromJson(saved.value("nickel_progress").toObject());
    const bool unread = kobalt::resetNativeUnread(saved, run.diskBaseline);
    const bool useNative = unread || kobalt::preferNativeProgress(run.diskBaseline, savedBaseline)
            || retryLegacyCfi(run.diskBaseline, savedBaseline, saved);
    run.baseline = run.diskBaseline.valid ? run.diskBaseline : savedBaseline;
    const auto localFallbackPosition =
            useNative && !unread ? saved.value("position").toString() : QString();
    if (useNative) {
        saved.remove("position");
        saved.remove("finished_position");
    }
    if (!run.session)
        run.session = std::make_unique<kobalt::ReaderSession>(environment_.fonts(),
                                                              environment_.placeholderFamily());
    run.sourceLease = std::make_shared<kobalt::SourceLease>();
    const auto originalAppearance = saved;
    QJsonObject temporaryAppearance;
#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
    if (benchmarkTypographyEnabled && benchmarkPublication(run.identity))
        temporaryAppearance = kobalt::appearance::benchmarkTypography();
#endif
    const auto preferences = kobalt::appearance::readerPreferences(globalPreferences, saved);
    kobalt::renderingMode::apply(preferences);
    run.orientation->configure(preferences);
    saved["dark_mode"] = preferences.value("dark_mode").toBool(false);
    saved["bold_reading"] = preferences.value("bold_reading").toString("off");
    saved["avoid_wasteful_styling"] = preferences.value("avoid_wasteful_styling").toBool(true);
    const auto size =
            run.interface->readingViewport(QGuiApplication::primaryScreen()->size(), preferences);
    const auto nativeLocation = unread
            ? QString()
            : (useNative ? run.diskBaseline.location : run.nativePublication->location());
    const auto bookDefaults = kobalt::appearance::bookDefaults(preferences);
    const bool restart = run.diskBaseline.valid && run.diskBaseline.status == 2;
    run.session->setPublisherPageNumbers(preferences.value("publisher_page_numbers").toBool());
    std::function<void(QImage)> openingCover;
    if (preferences.value("show_opening_cover").toBool(true)) {
        openingCover = [this](QImage cover) {
            if (run.loading)
                run.loading->setCover(std::move(cover));
        };
    }
    run.session->open(
            { run.identity,
              run.filePath,
              size,
              saved,
              nativeLocation,
              run.sourceLease,
              run.nativePublication->resources(run.sourceLease),
              positionCodec(run.nativeProgress->isKoboCloud()
                            || nativeCfiStart(run.baseline.location) >= 0),
              environment_.paths.documentCache(),
              temporaryAppearance,
              originalAppearance,
              environment_.paths.directory + "/userstyle.css",
              bookDefaults,
              {},
              restart,
              run.nativePublication->coverPath(),
              environment_.paths.customPins(),
              QStringLiteral(KOBALT_CONFIG_DIR "/dictionaries"),
              true,
              {},
              localFallbackPosition,
              QT_VERSION < QT_VERSION_CHECK(6, 0, 0) },
            [this](const kobalt::OpeningResult &outcome) {
                run.openingTimings["load_and_layout_ms"] =
                        run.openingTimer.elapsed() - run.layoutStarted;
                if (!outcome.ready()) {
                    fail(kobalt::openingMessage(outcome), kobalt::OpeningFallback::Failure,
                         outcome.rememberRejection());
                    return;
                }
                if (!sameBook()) {
                    fail(strings::get("reader_controller.native_publication_service_closed"));
                    return;
                }
                run.nativeProgress->setPackagePath(outcome.packagePath);
                run.expectedHash = run.session->sourceHash();
                run.openingTimings["resource_cache"] = run.session->resourceStats();
                showReader();
            },
            [this](kobalt::OpeningStage stage, int percent) { updateOpening(stage, percent); },
            std::move(openingCover),
            [this] {
                if (run.loading)
                    run.loading->setReopening();
            });
}

namespace {
QWidget *openPageFor(std::unique_ptr<nickel::NickelPage> &slot,
                     std::shared_ptr<QPointer<QWidget>> content);
} // namespace

kobalt::ReaderWindow *ReaderCoordinator::createReader(bool koboCloud)
{
    run.nativeProgress->changeAvailable = [this] { checkProgressSoon(); };
    if (!run.nativeProgress->signalsChanges())
        kobalt::diagnostic("native-progress-signals-unavailable", {},
                           kobalt::DiagnosticSeverity::Warning);
    auto book = std::make_unique<kobalt::ReadingBook>(
            std::move(run.session), run.statePath, environment_.paths, run.identity,
            run.expectedHash,
            kobalt::nickel::makeReadingBridge(run.identity, std::move(run.nativeProgress),
                                              koboCloud),
            run.baseline, run.diskBaseline, QString(), kobalt::ReadingHistory::UtcClock(),
            nickel::bootTimeClock());
    auto services = readerHostServices();
    services.preparedControls = preparedControls;
    services.sleepPrivacyChanged = [this](const QString &identity, bool hidden) {
        homeSleep->setPrivacy(identity, hidden);
    };
    // Where Nickel can show the reader as a page, the page goes to Nickel
    // first and the reader is built inside it. A reader that moved into the
    // page afterwards had its style sheets worked out again at each move.
    auto pageContent = std::make_shared<QPointer<QWidget>>();
    const QPointer<QWidget> host = openPageFor(readerPage, pageContent);
    services.parent = host;
#ifdef KOBALT_PACKAGE_READER
    services.firstPagePainted = firstPageAcceptance([this] { return bool(run.reader); });
    if (update::hasUpdateApi()) {
        services.checkForUpdate = [this](UpdateChannel channel, UpdateCheckMode mode,
                                         UpdateOffer offer) {
            const auto epoch = generation;
            auto *network = new NativeSyncNetwork;
            network->setParent(run.reader);
            auto ready = [this, network, epoch, offer, channel](bool connected) {
                network->deleteLater();
                if (epoch != generation || !run.reader)
                    return;
                if (!connected) {
                    offer(strings::get("about.update_wifi_failed"), {});
                    return;
                }
                environment_.updatePackage(
                        this, update::Operation::Check, {},
                        [this, epoch, offer, channel](update::Result result) {
                            if (epoch != generation || !run.reader)
                                return;
                            if (result.state != update::State::Available) {
                                if (result.state == update::State::Failed)
                                    diagnostic("update-check-failed",
                                               { { "error", result.detail } },
                                               DiagnosticSeverity::Warning);
                                offer(strings::get(result.state == update::State::Current
                                                           ? "about.update_current"
                                                           : "about.update_failed"),
                                      {});
                                return;
                            }
                            offer(strings::get("about.available_notice").arg(result.detail),
                                  [this, epoch, channel, receipt = result.releaseId] {
                                      qt::later(0, this, [this, epoch, receipt, channel] {
                                          if (epoch == generation && run.reader)
                                              installUpdate(receipt, channel);
                                      });
                                  });
                        },
                        {}, channel);
            };
            if (mode == UpdateCheckMode::Automatic)
                ready(network->connected());
            else
                network->prepare(true, std::move(ready));
        };
    }
#endif
    services.presentation = [this, identity = run.identity](QWidget *reader) {
        return makeWindowPresentation(reader, nativeReaderSleepScreenAvailable(),
                                      [this, identity](const sleep::Snapshot &snapshot) {
                                          if (!lifecycle->blocked()
                                              && !NativeLifecycle::suspended()) {
                                              homeSleep->remember(snapshot, identity);
                                          }
                                      });
    };
    services.coverImagePath =
            run.nativePublication ? run.nativePublication->coverPath() : QString();
    services.startupNotice = std::exchange(pendingNotice, kobalt::ReaderNotice{});
    services.automaticBookOpening = bindings_.automaticBookOpening;
    if (bindings_.setAutomaticBookOpening)
        services.setAutomaticBookOpening = [save = bindings_.setAutomaticBookOpening](
                                                   bool enabled, std::function<void(bool)> done) {
            done(save(enabled));
        };
    services.standaloneMode = bindings_.standaloneMode;
    services.setStandaloneMode = bindings_.setStandaloneMode;
    services.standaloneModeActive = kobalt::standalone::enabled();
    const auto suspended = services.suspended;
    services.suspended = [this, suspended] {
        return NativeDialogOverlay::activeFor(run.reader) || suspended();
    };
    NativeFontScaleScope building;
    auto *reader = run.interface->createWindow(std::move(book), run.orientation.get(),
                                               std::move(services));
    ignoreNativeFontScale(reader);
    if (host) {
        *pageContent = reader;
        if (!readerPage || !readerPage->place(reader)) {
            // The page did not take the reader. It becomes a window again
            // and is shown as one, or pushed with a page of its own.
            kobalt::diagnostic("reader-page-place-failed", {}, kobalt::DiagnosticSeverity::Warning);
            reader->setParent(nullptr, Qt::Window | Qt::FramelessWindowHint);
            releaseReaderPage();
        }
    }
    return reader;
}

#ifdef KOBALT_PACKAGE_READER
std::function<void(std::function<void()>)>
ReaderCoordinator::firstPageAcceptance(std::function<bool()> readerOpen)
{
    if (!environment_.presentationTrial.isEmpty()) {
        const auto epoch = generation;
        return [this, epoch, readerOpen](std::function<void()> afterAcceptance) {
            if (generation != epoch || lifecycle->blocked() || !readerOpen())
                return;
            environment_.acceptTrial(this, [this, epoch, afterAcceptance](bool accepted) {
                if (accepted) {
                    environment_.recordSuccessfulLaunch(NativeLifecycle::stockStorageGeneration);
                    environment_.finishProfileMigration();
                    if (generation == epoch && !lifecycle->blocked())
                        afterAcceptance();
                } else if (generation == epoch && !lifecycle->blocked()) {
                    recoverFailedTrial();
                }
            });
        };
    }
    if (!environment_.profileMigrationFinished) {
        // Without a trial, the first page from the migrated profile is enough.
        return [this](std::function<void()> afterPage) {
            environment_.finishProfileMigration();
            afterPage();
        };
    }
    return {};
}

void ReaderCoordinator::recoverFailedTrial()
{
    updating = true;
    // In Standalone Mode the trial's book is open in the Library. Close and
    // save it first, as USB and shutdown do, so nothing takes input while
    // the disposal below closes the profile.
    if (library) {
        library->finish([this] {
            // deleteLater() leaves the pointer set. Clear it, so the call
            // below takes the disposal path.
            closeLibrary();
            library.clear();
            recoverFailedTrial();
        });
        return;
    }
    disposeForTransition([this] {
        if (lifecycle->blocked()) {
            updating = false;
            return;
        }
        if (bindings_.goHome)
            bindings_.goHome();
        // Leave the attempt marker intact. The bootstrap restores both the
        // package and the profile before loading any code on the next boot.
        NativeLifecycle::restartForPackageUpdate();
    });
}

void ReaderCoordinator::installUpdate(const QString &receipt, UpdateChannel channel)
{
    if (updating || lifecycle->blocked() || lifecycle->draining)
        return;
    updating = true;
    updateSaveFailed = false;
    disposeForTransition([this, receipt, channel] {
        if (updateSaveFailed || lifecycle->blocked()) {
            updating = false;
            pendingNotice = { strings::get("about.check_update"),
                              strings::get("about.update_cancelled"), "updateCancelled" };
            return;
        }
        if (bindings_.goHome)
            bindings_.goHome();
        auto *window = new UpdateWindow;
        window->setFixedWidth(QGuiApplication::primaryScreen()->availableGeometry().width() * 4
                              / 5);
        connect(this, &QObject::destroyed, window, &QObject::deleteLater);
        window->show();
        window->raise();
        connect(window, &QDialog::finished, this, [this] { updating = false; });
        window->retry = [this, window, receipt, channel] {
            if (lifecycle->blocked() || lifecycle->draining) {
                window->finish(strings::get("about.update_cancelled"), true);
                return;
            }
            environment_.updatePackage(
                    window, update::Operation::Update, receipt,
                    [window](update::Result result) {
                        if (result.state == update::State::Restart) {
                            window->finish(strings::get("about.update_restart_detail"), false);
                            NativeLifecycle::restartForPackageUpdate(true);
                            return;
                        }

                        const auto message = result.state == update::State::Current
                                ? strings::get("about.update_current")
                                : result.detail.isEmpty() ? strings::get("about.update_failed")
                                                          : result.detail;
                        window->finish(message, true, result.retryDownload);
                    },
                    [window](update::Phase phase, int percent) {
                        window->progress(phase, percent);
                    },
                    channel);
        };
        window->retry();
    });
}
#endif

void ReaderCoordinator::showReader()
{
    if (kobalt::NativeLifecycle::suspended()) {
        cancelOpening();
        return;
    }
#ifdef KOBALT_SCENARIO_PLAYER
    if (!scenarioOpening && run.opening)
        scenarioOpening = run.opening->copy();
#endif
    const bool koboCloud = run.opening && kobalt::isKoboCloudBook(run.opening->volume());
    run.opening.reset();
    // Read Nickel's page-button setting again for this book.
    forgetNativeInvertedPageButtons();
    QElapsedTimer creating;
    creating.start();
    run.reader = createReader(koboCloud);
    lifecycle->beforeStandby = readerStandbyCheck(run.reader);
    const double created = creating.nsecsElapsed() / 1e6;
    if (run.loading)
        run.loading->showProgress(kobalt::openingBarWindow);
    // While the reader is visible and awake, its clock tick runs this check, so
    // the device wakes once a minute. The timer then only covers a reader that
    // is hidden or asleep, and the tick keeps pushing it back.
    run.reader->minuteTicked = [this] {
        if (!lifecycle->blocked())
            timer.start();
        kobalt::qt::later(0, this, [this] { poll(); });
    };
    run.reader->finished = [this](std::unique_ptr<kobalt::ReaderSession> retained) {
        homeSleep->setOpeningBook({}, {});
        auto closing = run.reader ? run.reader->closingTiming() : kobalt::ActionTiming{};
        if (run.reader)
            openingDark = run.reader->property("reader_dark").toBool();
        // closeEvent has accepted this close. Do not let the visibility
        // poll show the reader again before Qt processes deleteLater().
        run.reader.clear();
        releaseReaderPage();
        if (!retained || lifecycle->blocked() || kobalt::NativeLifecycle::suspended()) {
            // A Home press that closed this reader still goes Home.
            disposeForTransition([this] { finishHomeNavigation(); });
            return;
        }
        run.session = std::move(retained);
        if (run.sourceLease)
            run.sourceLease->cancel();
        // The old facade dies with the window. Drain its last jobs before
        // closing Nickel's service; idle RAM owns no native file handles.
        lifecycle->draining = true;
        ++generation;
        drainReadingJobs([this, closing] {
            if (run.session)
                run.session->cancelSource();
            run.nativePublication.reset();
            run.opening.reset();
            run.orientation.reset();
            kobalt::releaseResourceConnections([this, closing] {
                lifecycle->draining = false;
                QFile::remove(activePath);
                // The reader and its savers are gone; leave one closed file
                // while Nickel shows Home.
                QElapsedTimer profile;
                profile.start();
                if (historyProfile)
                    kobalt::storage::closeProfileAfterBook();
                else
                    kobalt::storage::closeProfile();
                auto timing = closing;
                timing.add("profile", profile);
                kobalt::reportBookClose(timing);
                status("closed");
                finishHomeNavigation();
                // USB or revocation may have arrived during the barrier.
                if (!cleanupCallbacks.isEmpty()) {
                    disposeForTransition([] { });
                    return;
                }
                if (lifecycle->blocked() && !lifecycle->storageBlocked())
                    kobalt::engineActivity().pause(true);
                else if (!lifecycle->blocked()) {
                    authorization->setBlocked(false);
                    timer.start();
                    prepareReaderControls();
                }
            });
        });
    };
    const auto epoch = generation;
    QPointer<ReaderCoordinator> guard(this);
    QPointer<ReaderWindow> reader(run.reader);
    const auto lease = run.sourceLease;
    QElapsedTimer waiting;
    waiting.start();
    auto present = [guard, reader, epoch, lease, created, waiting](bool ready) {
        if (!guard || !reader || guard->generation != epoch || guard->run.reader != reader
            || guard->run.sourceLease != lease) {
            return;
        }
        if (!ready || guard->lifecycle->blocked() || kobalt::NativeLifecycle::suspended() || !lease
            || lease->revoked() || !guard->sameBook()) {
            guard->disposeForTransition([] { });
            return;
        }
        guard->busy = false;
        if (guard->run.loading)
            guard->run.loading->setProgress(100);
        const auto &timings = guard->run.openingTimings;
        reader->setOpeningTiming(
                guard->run.openingTimer,
                kobalt::qt::object({ { "prepare_ms", timings.value("prepare_ms") },
                                     { "engine_ms", timings.value("load_and_layout_ms") },
                                     { "window_ms", created },
                                     { "wait_ms", waiting.nsecsElapsed() / 1e6 } }));
        {
            // No separate polish first: the show polishes the reader in
            // its final place. A reader that was built inside its page does
            // not move. A reader that moves into a page here has every
            // widget's style sheets worked out again by the move.
            DiagnosticOperation showing("reader-show");
            guard->presentReader(reader);
        }
        {
            // Finish deferred widget paints before removing the opening view.
            DiagnosticOperation painting("reader-first-paints");
            for (auto *widget : reader->findChildren<QWidget *>()) {
                QCoreApplication::sendPostedEvents(widget, QEvent::UpdateLater);
            }
            QCoreApplication::sendPostedEvents(reader, QEvent::UpdateLater);
            // Qt posts the frame request to the top-level window: the reader,
            // or Nickel's window that holds its page.
            QCoreApplication::sendPostedEvents(reader->window(), QEvent::UpdateRequest);
        }
        guard->hideLoading();
        guard->run.openingTimings["total_ms"] = guard->run.openingTimer.elapsed();
        guard->status("reading");
        guard->rememberLastBook();
        // A sync can finish while the book opens.
        guard->checkProgressSoon();
#ifdef KOBALT_SCENARIO_PLAYER
        guard->startScenarios();
#endif
    };
    // Nickel sends the painted window step to the screen from its event
    // loop, and preparing the presentation starts with a wait for Nickel.
    // Give the loop one pass first. Presenting the reader later does not
    // wait: a pass there let queued work hold the main thread for a second.
    kobalt::qt::later(0, this, [guard, reader, epoch, present] {
        if (!guard || !reader || guard->generation != epoch || guard->run.reader != reader)
            return;
#ifdef KOBALT_PACKAGE_READER
        reader->preparePresentation([guard, reader, epoch, present](bool ready) {
            if (!guard || !reader || guard->generation != epoch || guard->run.reader != reader)
                return;
            if (!ready && !guard->environment_.presentationTrial.isEmpty()
                && !guard->lifecycle->blocked() && guard->sameBook()) {
                guard->recoverFailedTrial();
                return;
            }
            present(ready);
        });
#else
        reader->preparePresentation(present);
#endif
    });
}

QString ReaderCoordinator::lastBookPath() const
{
    return environment_.paths.directory + "/cache/last-book.json";
}

void ReaderCoordinator::rememberLastBook()
{
    if (run.identity.isEmpty() || run.filePath.isEmpty())
        return;
    if (!lastBook)
        lastBook = std::make_unique<storage::RecordWriter>();
    const auto record = qt::object({ { "book", run.identity }, { "path", run.filePath } });
    lastBook->post(
            [path = lastBookPath(), record] {
                QDir().mkpath(QFileInfo(path).absolutePath());
                return storage::readJson(path) == record || storage::writeJson(path, record);
            },
            {});
}

void ReaderCoordinator::prepareReaderControls()
{
    if (!reader::prepareControlsUpfront())
        return;
    if (standalone::requested() || standalone::enabled() || updating || busy || run.reader
        || lifecycle->blocked() || lifecycle->draining || NativeLifecycle::suspended()
        || !environment_.assetsAvailable() || !loadInterfaceFonts())
        return;
    NativeFontScaleScope building;
    ui::setDensity(currentScreenDensity());
    ui::setLargeText(nativeFontScale());
    auto preferences = storage::readPreferencesOnly(environment_.paths.preferences()).object;
    appearance::migrateSlightlyLargerText(preferences, ui::platformTextScale());
    ui::setInterfaceTextSize(appearance::interfaceTextSize(preferences));
    reader::prepareControls(preparedControls, readerHostServices(),
                            nativeOrientationSensor() != nullptr, &preferences);
}

void ReaderCoordinator::preloadLastBook()
{
    // Skip speculative work while the requested Standalone tab is still being set up.
    if (standalone::requested() || updating || !bindings_.enabled() || busy || run.reader
        || run.session || preload.session || lifecycle->blocked() || lifecycle->draining
        || NativeLifecycle::suspended() || !environment_.assetsAvailable())
        return;
    if (!lastBook)
        lastBook = std::make_unique<storage::RecordWriter>();
    QPointer<ReaderCoordinator> guard(this);
    const auto paths = environment_.paths;
    // The record, the book's saved state and the preferences are read on the
    // writer thread. The archive check reads the book's ZIP directory.
    const bool queued = lastBook->tryPost([guard, paths, recordPath = lastBookPath()] {
        const auto record = storage::readJson(recordPath);
        const auto identity = record.value("book").toString();
        const auto path = record.value("path").toString();
        // A plain EPUB that is still on the device. Protected books
        // open in Nickel's reader and are never preloaded.
        if (identity.isEmpty() || !QFileInfo(path).isFile() || !native::openLocalPublication(path))
            return true;
        const auto stored = storage::readBookState(paths, identity, paths.bookState(identity));
        if (stored.status != storage::ReadStatus::Ok
            && stored.status != storage::ReadStatus::Missing)
            return true;
        const auto preferences = storage::readPreferences(paths.preferences()).object;
        kobalt::qt::invoke(
                qApp,
                [guard, identity, path, saved = stored.object, preferences] {
                    if (guard)
                        guard->startPreload(identity, path, saved, preferences);
                },
                Qt::QueuedConnection);
        return true;
    });
    if (!queued)
        diagnostic("reader-preload-worker-unavailable", {}, DiagnosticSeverity::Warning);
}

void ReaderCoordinator::startPreload(const QString &identity, const QString &path,
                                     QJsonObject saved, const QJsonObject &stored)
{
    if (updating || !bindings_.enabled() || busy || run.reader || run.session || preload.session
        || lifecycle->blocked() || lifecycle->draining || NativeLifecycle::suspended())
        return;
    if (saved.value("book").toString() != identity)
        saved = {};
    // As load() prepares an opening. The tap opens the kept book again with
    // Nickel's progress and the current preferences.
    const auto originalAppearance = saved;
    const auto preferences = appearance::readerPreferences(stored, saved);
    renderingMode::apply(preferences);
    saved["dark_mode"] = preferences.value("dark_mode").toBool(false);
    saved["bold_reading"] = preferences.value("bold_reading").toString("off");
    saved["avoid_wasteful_styling"] = preferences.value("avoid_wasteful_styling").toBool(true);
    if (!environment_.interface())
        return;
    const auto size = environment_.interface()->readingViewport(
            QGuiApplication::primaryScreen()->size(), preferences);
    // Kobalt's memory share counts from before the prepared book.
    markMemoryBase();
    preload.session =
            std::make_unique<ReaderSession>(environment_.fonts(), environment_.placeholderFamily());
    preload.lease = std::make_shared<SourceLease>();
    preload.started.start();
    diagnostic("book-preload-start");
    QPointer<ReaderCoordinator> guard(this);
    auto *session = preload.session.get();
    session->setPublisherPageNumbers(preferences.value("publisher_page_numbers").toBool());
    session->open({ identity,
                    path,
                    size,
                    saved,
                    QString(),
                    preload.lease,
                    localResourceFactory(path, preload.lease),
                    positionCodec(),
                    environment_.paths.documentCache(),
                    {},
                    originalAppearance,
                    environment_.paths.directory + "/userstyle.css",
                    appearance::bookDefaults(preferences),
                    {},
                    false,
                    QString(),
                    environment_.paths.customPins(),
                    QStringLiteral(KOBALT_CONFIG_DIR "/dictionaries"),
                    true },
                  [guard, session, identity, path](const OpeningResult &outcome) {
                      if (!guard || guard->preload.session.get() != session)
                          return;
                      auto &self = *guard;
                      const double elapsed = double(self.preload.started.elapsed());
                      // An opening, USB or another transition took over meanwhile.
                      const bool usable = outcome.ready() && !self.busy && !self.run.reader
                              && !self.run.session && !self.lifecycle->blocked()
                              && !self.lifecycle->draining && !NativeLifecycle::suspended();
                      auto kept = usable ? self.preload.session->retained() : nullptr;
                      diagnostic("book-preload-end",
                                 { { "ready", bool(kept) }, { "elapsed_ms", elapsed } });
                      self.preload.lease->cancel();
                      self.preload.session.reset();
                      self.preload.lease.reset();
                      if (!kept)
                          return;
                      self.run.session = std::move(kept);
                      self.run.identity = identity;
                      self.run.filePath = path;
                  });
}

void ReaderCoordinator::cancelPreload()
{
    if (!preload.session)
        return;
    if (preload.lease)
        preload.lease->cancel();
    preload.session.reset();
    preload.lease.reset();
    diagnostic("book-preload-cancelled");
}

#ifdef KOBALT_SCENARIO_PLAYER
void ReaderCoordinator::startScenarios()
{
    const auto path = QString::fromLatin1(configDir) + "/scenarios/scenarios.json";
    if (scenariosStarted || !kobalt::diagnosticsActive() || !QFile::exists(path))
        return;
    scenariosStarted = true;
    QPointer<ReaderCoordinator> guard(this);
    // Let the opening finish its queued work before the first step.
    kobalt::qt::later(2000, this, [guard, path] {
        if (guard)
            guard->runScenarios(path);
    });
}

void ReaderCoordinator::runScenarios(const QString &path)
{
    QFile source(path);
    const auto file = source.open(QIODevice::ReadOnly)
            ? QJsonDocument::fromJson(source.readAll()).object()
            : QJsonObject();
    kobalt::scenario::Options options;
    options.filter = file.value("filter").toString();
    // A check that only needs to see each scenario work can run fewer repetitions.
    if (file.value("repeat_scale").toDouble() > 0)
        options.repeatScale = file.value("repeat_scale").toDouble();
    const auto books = file.value("books").toObject();
    for (auto it = books.begin(); it != books.end(); ++it)
        if (QFileInfo(it.value().toObject().value("file").toString()).fileName()
            == QFileInfo(run.filePath).fileName())
            options.openBook = it.key();
    // A book entry marked `current` stands for whichever book is open, so
    // that a run can measure a book that is not in the package.
    if (options.openBook.isEmpty())
        for (auto it = books.begin(); it != books.end(); ++it)
            if (it.value().toObject().value("current").toBool())
                options.openBook = it.key();
    // Books open from Nickel's library. The host can open the first book again
    // from a copy of its opening request, but no other book.
    kobalt::scenario::Host host;
    const auto openKey = options.openBook;
    host.opens = [this, openKey](const QString &key) { return key == openKey && scenarioOpening; };
    host.open = [this, openKey](const QString &key) {
        if (key != openKey || !scenarioOpening)
            return false;
        auto opening = std::make_shared<std::unique_ptr<NativeOpening>>(scenarioOpening->copy());
        return *opening && begin([opening] { return std::move(*opening); });
    };
    // The player asks for this while no book is open. The next opening
    // then parses and lays out the book again.
    host.forget = [this](const QString &) {
        // The closed book stays in memory for a quick return. A cold opening
        // must not reuse it.
        run.session.reset();
        return kobalt::scenario::clearCaches(scenarioWriter, environment_.paths);
    };
    host.reader = [this]() -> QWidget * { return run.reader.data(); };
    host.busy = [this] {
        return run.reader
                && (run.reader->busy()
                    || run.reader->property("eval_sleep_cover_pending").toBool());
    };
    host.idle = [this] { return idleForBenchmark(); };
    host.wifiControl = [] { return NativeSyncNetwork::canTurnOff(); };
    host.nativeSync = [this]() -> QString {
        static const NativeSync native;
        auto *manager = native.manager();
        if (!manager)
            return QStringLiteral("this firmware has no N3SyncManager::sync()");
        QElapsedTimer call;
        call.start();
        native.sync(manager);
        const double callMs = call.nsecsElapsed() / 1e6;
        const bool started = native.syncing(manager);
        kobalt::diagnostic("native-sync-start",
                           kobalt::qt::object({ { "call_ms", callMs }, { "syncing", started } }),
                           false);
        if (!started)
            return QStringLiteral("Nickel did not start a sync");
        // Log the end, so samples can be matched to the sync they overlap.
        // The Wi-Fi power saver reads isSyncing() on this thread too.
        auto *poll = new QTimer(this);
        auto elapsed = std::make_shared<QElapsedTimer>();
        elapsed->start();
        connect(poll, &QTimer::timeout, this, [poll, elapsed] {
            auto *current = native.manager();
            const bool running = current && native.syncing(current);
            if (running && elapsed->elapsed() < 600000)
                return;
            poll->stop();
            poll->deleteLater();
            kobalt::diagnostic("native-sync-end",
                               kobalt::qt::object({ { "elapsed_ms", elapsed->nsecsElapsed() / 1e6 },
                                                    { "ended", !running } }),
                               false);
        });
        poll->start(100);
        return {};
    };
    host.nativeSyncing = [] {
        static const NativeSync native;
        auto *manager = native.manager();
        return manager && native.syncing(manager);
    };
    host.wifiOff = []() -> QString {
        static const NativeRadio radio;
        auto *manager = radio.manager();
        if (!manager)
            return QStringLiteral("this firmware has no WirelessManager::off()");
        // Its own name, so this harness call neither uses up the one-time
        // main-thread report for KOSync's wifi-off nor looks like it in the log.
        mainthread::AllowBlocking allow("scenario wifi step");
        mainthread::BlockingOperation wait("scenario-wifi-off");
        radio.off(manager);
        return {};
    };
    host.wifiUp = [] {
        static const NativeRadio radio;
        auto *manager = radio.manager();
        return manager && radio.up(manager);
    };
    host.realMilliseconds = nickel::bootTimeClock();
    // Nickel asks canSuspend before each standby, so a refusal keeps the
    // device awake. A kernel wake lock does not work here: Nickel reads
    // wakeup_count on the GUI thread before it suspends, and that read waits
    // while a lock is held, which freezes the reader and the run with it.
    host.keepAwake = [](bool awake) { NativeLifecycle::holdAwake(awake); };
    host.sleepPersistence = [this](const QJsonObject &request) {
        auto &options = scenario::sleepPersistenceOptions();
        const auto action = request.value("action").toString();
        if (request.isEmpty()) {
            homeSleep->finishSave();
            options = {};
            return QJsonObject();
        }
        const auto error = [](const QString &message) {
            return qt::object({ { "error", message } });
        };
        if (action == "configure") {
            homeSleep->takeSaveMeasurement();
            const auto mode = request.value("mode").toString();
            if (mode != "stock" && mode != "page" && mode != "cover")
                return error("invalid sleep persistence configuration");
            options.mode = int(mode == "stock"           ? sleep::Mode::Stock
                                       : mode == "cover" ? sleep::Mode::Cover
                                                         : sleep::Mode::Page);
            return QJsonObject();
        }
        if (action == "drain") {
            auto result = homeSleep->takeSaveMeasurement();
            result["mode"] = sleep::value(sleep::Mode(options.mode));
            if (options.mode != int(sleep::Mode::Stock) && !result.value("saved").toBool()
                && !result.contains("error"))
                result["error"] = QStringLiteral("the close did not persist a sleep snapshot");
            return result;
        }
        if (options.mode == int(sleep::Mode::Cover)
            && (!run.reader || !run.reader->property("eval_sleep_cover_ready").toBool()))
            return error("the cover did not decode; refusing to measure a fallback page");
        if (action == "ready")
            return QJsonObject();
        return error("unknown sleep benchmark action");
    };
    host.dictionary = [] {
        const auto services = readerHostServices();
        const auto dictionary = services.dictionary ? services.dictionary() : nullptr;
        return dictionary && !dictionary->choices().isEmpty();
    };
    host.light = [] {
        const auto services = readerHostServices();
        return services.lightAvailable && services.lightAvailable();
    };
    host.rotation = [] { return true; };
    host.locate = [](QWidget *widget, const QPoint &point) -> QPair<QWindow *, QPointF> {
        auto *window = widget->window();
        return { window->windowHandle(), QPointF(widget->mapTo(window, point)) };
    };
    // Kobalt's touch filter takes a spontaneous mouse press in its windows as
    // a sign that Qt synthesizes mouse events, and stops translating touch.
    // Send the presses to the widget under the point instead.
    host.press = [](QWidget *widget, const QPoint &point, bool press) {
        static QPointer<QWidget> pressed;
        QWidget *target = press ? nullptr : pressed.data();
        if (!target) {
            target = widget->childAt(point);
            if (!target)
                target = widget;
        }
        pressed = press ? target : nullptr;
        const QPoint local = target == widget ? point : target->mapFrom(widget, point);
        QMouseEvent event(press ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease,
                          QPointF(local), QPointF(widget->mapToGlobal(point)), Qt::LeftButton,
                          press ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(target, &event);
    };
    kobalt::diagnostic(
            "scenario-run-start",
            kobalt::qt::object({ { "scenarios", file.value("scenarios").toArray().size() } }),
            false);
    // With `chapter_variants`, every scenario runs twice: with the book
    // opened as a whole, then in chapter mode. The first scenario of a run
    // must open the book again, so that the choice applies.
    const bool variants = file.value("chapter_variants").toBool();
    QVector<QJsonObject> results;
    for (int pass = 0; pass < (variants ? 2 : 1); ++pass) {
        if (variants)
            kobalt::renderingMode::setOverride(pass);
        for (auto result : kobalt::scenario::run(file, host, options)) {
            if (variants) {
                const QString variant = QString::fromLatin1(pass ? "chapter" : "whole-book");
                result["variant"] = variant;
                result["id"] = result.value("id").toString() + QLatin1Char('.') + variant;
            }
            results.append(result);
        }
    }
    if (variants)
        kobalt::renderingMode::setOverride(-1);
    auto header = kobalt::qt::object({ { "kind", "kobalt-device-run" },
                                       { "target", QString("qt%1").arg(QT_VERSION >> 16) },
                                       { "version", QString::fromLatin1(KOBALT_VERSION) },
                                       { "qt", QString::fromLatin1(qVersion()) } });
    QFile version("/mnt/onboard/.kobo/version");
    if (version.open(QIODevice::ReadOnly)) {
        const auto device = kobalt::nickel::diagnosticDeviceFields(version.read(512));
        for (auto it = device.begin(); it != device.end(); ++it)
            header[it.key()] = it.value();
    }
    // One line per scenario, kept apart from the rotating event log.
    const auto folder = QString::fromLatin1(configDir) + "/diagnostics";
    QPointer<ReaderCoordinator> guard(this);
    kobalt::scenario::saveResults(
            scenarioWriter, folder + "/scenarios.jsonl", header, results,
            [guard, results, folder](bool saved) {
                if (!guard)
                    return;
                kobalt::diagnostic(
                        "scenario-run-end",
                        kobalt::qt::object({ { "results", results.size() }, { "saved", saved } }));
                // Tell whoever started the run that it ended. When the run lost its
                // reader, the next opening shows the notice instead.
                const auto notice = kobalt::benchmarkNotice(results, saved, usbPath(folder));
                if (!guard->run.reader || !guard->run.reader->showNotice(notice))
                    guard->pendingNotice = notice;
            });
}
#endif

ReaderCoordinator::~ReaderCoordinator() = default;
} // namespace kobalt::nickel

namespace kobalt::nickel {
bool ReaderCoordinator::loadInterfaceFonts()
{
    if (!environment_.assetsAvailable())
        return false;
    if (!interfaceFontsLoaded && !run.reader && !lifecycle->storageBlocked())
        interfaceFontsLoaded = kobalt::ui::initializeInterfaceFonts(environment_.assets);
    return interfaceFontsLoaded;
}

namespace {
// Shows Kobalt's content as a page of Nickel's view stack, where the firmware
// has the functions for it. Returns false otherwise.
bool showAsPage(std::unique_ptr<nickel::NickelPage> &slot, QWidget *content)
{
    if (!nickel::NickelPage::available())
        return false;
    QPointer<QWidget> shown = content;
    // Nickel shows the page again when a view of its own that covered it
    // goes, such as its sleep view at wake. The screen still shows that view,
    // so the content returns with one clean refresh. Firmware 6 calls this
    // before it shows the page, so paint once Nickel is done.
    auto appeared = std::make_shared<bool>(false);
    const auto appearing = [shown, appeared] {
        if (!std::exchange(*appeared, true) || !shown)
            return;
        platform::requestScreenCleanup(shown);
        kobalt::qt::later(0, shown, [shown] {
            if (shown && shown->isVisible())
                shown->update();
        });
    };
    // Nickel also removes the page itself when it clears its stack, as at a
    // USB connect. The content then leaves the page, and Kobalt's own
    // transition closes it.
    auto page = std::make_unique<nickel::NickelPage>();
    if (!page->push(content, { appearing, {}, {} }))
        return false;
    slot = std::move(page);
    return true;
}
} // namespace

namespace {
// Pushes an empty page for a reader that is then built inside it. `content`
// receives the reader once it exists. Returns null where Nickel cannot show
// a page, or while another page of the reader is still pushed.
QWidget *openPageFor(std::unique_ptr<nickel::NickelPage> &slot,
                     std::shared_ptr<QPointer<QWidget>> content)
{
    if (slot || !nickel::NickelPage::available())
        return nullptr;
    // As in showAsPage: the first appearance is the push itself.
    auto appeared = std::make_shared<bool>(false);
    const auto appearing = [content, appeared] {
        const QPointer<QWidget> shown = *content;
        if (!std::exchange(*appeared, true) || !shown)
            return;
        platform::requestScreenCleanup(shown);
        kobalt::qt::later(0, shown, [shown] {
            if (shown && shown->isVisible())
                shown->update();
        });
    };
    auto page = std::make_unique<nickel::NickelPage>();
    QWidget *host = page->open({ appearing, {}, {} });
    if (!host)
        return nullptr;
    slot = std::move(page);
    return host;
}
} // namespace

void ReaderCoordinator::presentReader(QWidget *reader)
{
    // A reader that was built inside its page is shown in place.
    if (readerPage && readerPage->content() == reader) {
        reader->show();
        return;
    }
    if (!showAsPage(readerPage, reader))
        reader->showFullScreen();
}

void ReaderCoordinator::releaseReaderPage()
{
    readerPage.reset();
}

void ReaderCoordinator::openLibrary()
{
    if (!standalone::enabled() || lifecycle->blocked())
        return;
    if (library)
        return;
    // The Library is a page of Nickel's view stack. Without Nickel's
    // controller functions it would be a window over Nickel's sleep and USB
    // views, so it does not open.
    if (!nickel::NickelPage::available()) {
        kobalt::diagnostic("standalone-library-unavailable", {},
                           kobalt::DiagnosticSeverity::Warning);
        return;
    }
    if (!environment_.assetsAvailable()) {
        kobalt::diagnostic("standalone-library-assets-unavailable", {},
                           kobalt::DiagnosticSeverity::Warning);
        return;
    }
    loadInterfaceFonts();
    auto services = [this] {
        auto services = readerHostServices();
        services.sleepPrivacyChanged = [this](const QString &identity, bool hidden) {
            homeSleep->setPrivacy(identity, hidden);
        };
#ifdef KOBALT_PACKAGE_READER
        // In Standalone Mode only the Library opens books, so its first page
        // accepts a new package and finishes a profile migration.
        services.firstPagePainted =
                firstPageAcceptance([this] { return library && library->reader(); });
#endif
        // The session holds Nickel's silent Wi-Fi connections off for as long
        // as it exists, so the reader must not replace that hold with its own.
        services.holdWifiOff = nullptr;
        // Nickel's sync cannot change a Library book, so closing one does not
        // wait for it.
        services.nickelSyncing = nullptr;
        services.standaloneModeActive = true;
        services.standaloneMode = bindings_.standaloneMode;
        services.setStandaloneMode = bindings_.setStandaloneMode;
        // As for a Nickel book: a dialog of Nickel's over the book holds it.
        services.suspended = [this, suspended = services.suspended] {
            auto *reader = library ? library->reader() : nullptr;
            return (reader && NativeDialogOverlay::activeFor(reader)) || suspended();
        };
        // As for a Nickel book: the reader's sleep frame goes to the sleep screen.
        services.presentation = [this](QWidget *reader) {
            return makeWindowPresentation(
                    reader, nativeReaderSleepScreenAvailable(),
                    [this](const sleep::Snapshot &snapshot) {
                        if (library && !lifecycle->blocked() && !NativeLifecycle::suspended())
                            homeSleep->remember(snapshot, library->bookIdentity());
                    });
        };
        return services;
    };
    library = new LibrarySession(environment_.paths, environment_.fonts(),
                                 environment_.placeholderFamily(), services,
                                 QStringLiteral("/mnt/onboard"));
    // Nickel connects to Wi-Fi silently after every wake and may sync on that
    // connection. Kobalt's Library has no use for either. KOSync still
    // connects: nativeWifiHeldOff() lets it through. Nickel's browser marks the
    // book's reader window, not the Library, so the decision checks the book.
    // This does not depend on the Wi-Fi power saver setting.
    holdNativeWifiOff(library, [this] {
        return !(library && library->reading() && BrowserHandoff::activeFor(library->reader()));
    });
    connect(library, &LibrarySession::booksChanged, this, [this] { homeSleep->refreshBook(); });
    connect(library, &LibrarySession::exited, this, [this] { closeLibrary(); });
    // Outside a book, the sleep and power-off screen follows the Library's last
    // book, as Home follows Nickel's last-read book.
    LibrarySleepSource source;
    source.identity = [this] { return library ? library->lastBookIdentity() : QString(); };
    source.book = [this](const QString &identity) {
        LibrarySleepSource::Book book;
        if (library)
            library->bookDetails(identity, &book.title, &book.author, &book.percent);
        return book;
    };
    source.cover = [this](const QString &identity, QSize screen) {
        return library ? library->cover(identity, screen) : QImage();
    };
    source.page = [this] { return library ? library->screen() : QImage(); };
    source.open = [this] { return bool(library); };
    homeSleep->setLibrarySource(std::move(source));
    // Kobalt's reader never opens Nickel's books in this mode, so the
    // Library's book owns standby.
    lifecycle->beforeStandby = [this] {
        auto *reader = library && library->reading() ? library->reader() : nullptr;
        return reader ? reader->prepareForStandby() : nullptr;
    };
    kobalt::diagnostic("standalone-library-opened");
    if (!showAsPage(libraryPage, library)) {
        kobalt::diagnostic("standalone-library-push-failed", {},
                           kobalt::DiagnosticSeverity::Warning);
        closeLibrary();
    }
}

void ReaderCoordinator::closeLibrary()
{
    if (!library)
        return;
    // Nickel shows its view under the page again, such as the Kobalt tab.
    libraryPage.reset();
    library->deleteLater();
    homeSleep->setLibrarySource({});
}

void ReaderCoordinator::routeLifecycleToLibrary()
{
    // The coordinator keeps its own part of each transition: its sleep screen
    // and authorization. It has no Nickel book open in Standalone Mode.
    const auto route = [this](std::function<void()> &callback, auto toLibrary) {
        callback = [this, original = std::move(callback), toLibrary] {
            if (original)
                original();
            if (library)
                (library->*toLibrary)();
        };
    };
    // A book open in the Library hands its own sleep frame to the sleep
    // screen, so the coordinator must not prepare its Home frame over it.
    lifecycle->sleep = [this, original = std::move(lifecycle->sleep)] {
        if (library && library->reading()) {
            library->sleep();
            return;
        }
        if (original)
            original();
        if (library)
            library->sleep();
    };
    // A book in the Library presents its own sleep frame. Without one, the
    // coordinator presents its Home frame on Nickel's power view.
    lifecycle->sleepViewReady = [this, original = std::move(lifecycle->sleepViewReady)] {
        const bool reading = library && library->reading();
        if (reading)
            library->sleepViewReady();
        if (original)
            original();
        if (library && !reading)
            library->sleepViewReady();
    };
    route(lifecycle->beforeWake, &LibrarySession::prepareWake);
    route(lifecycle->cancelWake, &LibrarySession::cancelWake);
    route(lifecycle->wake, &LibrarySession::wake);
    lifecycle->readerInputActive = [this, original = std::move(lifecycle->readerInputActive)] {
        return (library && library->isVisible() && !library->sleeping())
                || (original && original());
    };
    lifecycle->sleepWorkBlocker = [this, original = std::move(lifecycle->sleepWorkBlocker)] {
        auto *reader = library && library->reading() ? library->reader() : nullptr;
        if (reader && reader->pendingNetworkSync())
            return "network-sync";
        if (reader && reader->pendingStorageSave())
            return "reader-save";
        return original ? original() : nullptr;
    };
    lifecycle->afterStandby = [this, original = std::move(lifecycle->afterStandby)] {
        if (auto *reader = library && library->reading() ? library->reader() : nullptr)
            reader->resumeReadingClock();
        else if (original)
            original();
    };
    // As with a Nickel book: the Library's open book supplies its own
    // power-off frame, which the Home screen cannot rebuild.
    lifecycle->preparePowerScreen = [this, original = std::move(lifecycle->preparePowerScreen)](
                                            NativeLifecycle::Shutdown mode) {
        if (mode != NativeLifecycle::Shutdown::Reboot && library && library->reading()) {
            homeSleep->preparePowerOff(library->reader()->powerScreenSnapshot());
            if (lifecycle->sleepRequested())
                homeSleep->present();
            return;
        }
        if (original)
            original(mode);
    };
    // USB and shutdown close the Library's book and save it first, then run
    // the coordinator's own preparation, which finds no Nickel book open.
    lifecycle->prepareUsb =
            [this, original = std::move(lifecycle->prepareUsb)](std::function<void()> ready) {
                if (!library) {
                    original(std::move(ready));
                    return;
                }
                library->finish([this, original, ready = std::move(ready)]() mutable {
                    closeLibrary();
                    original(std::move(ready));
                });
            };
    lifecycle->prepareShutdown =
            [this, original = std::move(lifecycle->prepareShutdown)](NativeLifecycle::Shutdown mode,
                                                                     std::function<void()> ready) {
                if (!library) {
                    original(mode, std::move(ready));
                    return;
                }
                library->finish([this, original, mode, ready = std::move(ready)]() mutable {
                    closeLibrary();
                    original(mode, std::move(ready));
                });
            };
}
} // namespace kobalt::nickel
