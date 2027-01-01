#include "diagnostics.h"
#include "battery_history.h"
#include "battery_gauge.h"
#include "clocks.h"
#include "reading/appearance_settings.h"
#include "reader_coordinator.h"
#include "app/library/transfer_dialog.h"
#include "book_transfer_session.h"
#include "native_network_state.h"
#include "native_wifi_power.h"
#include "library_tab.h"
#include "library_session.h"
#include "local_book_path.h"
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
#include "storage/reader_storage.h"
#include "storage/preview_store.h"
#include "storage/sleep_snapshot.h"
#include "reading/reader_session.h"
#include "engine/engine_activity.h"
#include "native_lifecycle.h"
#include "standby_input.h"
#include "native_authorization.h"
#include "native_publication.h"
#include "native_progress.h"
#include "native_reading_session.h"
#include "native_dictionary.h"
#include "publication/native_resources.h"
#include "publication/book_provider.h"
#include "reading_bridge.h"
#include "engine_positions.h"
#include "native_ui.h"
#include "native_font_scale.h"
#include "platform/api/reader_orientation.h"
#include "platform/api/reader_refresh.h"
#include "hosts/kobo/display/reader_screen.h"
#include "orientation.h"
#include "support/diagnostics.h"
#include "reader_environment.h"
#include "reader_host_services.h"
#include "ui/style/fonts.h"
#include "app/reader_interface.h"
#include "hosts/kobo/display/screen_density.h"
#include <NickelHook.h>
#include <QDir>
#include <QDateTime>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QTimer>
#include <QKeyEvent>
#include <QScreen>
#ifdef KOBALT_SCENARIO_PLAYER
#  include "sync/kosync.h"
#  include "tools/scenario/sync_server.h"
#endif
#include <QThread>
#include <QJsonDocument>
#include <cstring>
#include <utility>

namespace kobalt::nickel {

namespace {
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
} // namespace

#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
bool ReaderCoordinator::useBenchmarkTypography(const QString &identity)
{
    return benchmarkTypographyEnabled && benchmarkPublication(identity);
}

extern "C" __attribute__((visibility("default"))) int
kobalt_benchmark_typography_v1(const char *contentId, int enable)
{
    if (!qApp || QThread::currentThread() != qApp->thread() || !contentId
        || (enable != 0 && enable != 1) || !benchmarkPublication(QString::fromUtf8(contentId))
        || !activeCoordinator || (enable && !activeCoordinator->idle()))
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
    return idle() && bindings_.setBenchmarkReader && bindings_.setBenchmarkReader(enabled ? 1 : 0);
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
    auto state = run.reader->automation().benchmarkState();
    if (!state.isEmpty())
        state["book"] = identity;
    return state;
}

bool ReaderCoordinator::benchmarkCommand(const QString &identity, int command, int argument,
                                         const QString &anchor)
{
    return benchmarkTypographyEnabled && benchmarkPublication(identity) && identity == run.identity
            && run.reader && run.reader->automation().benchmarkCommand(command, argument, anchor);
}

#endif

ReaderCoordinator::ReadingRun::ReadingRun() = default;
ReaderCoordinator::ReadingRun::~ReadingRun() = default;

void ReaderCoordinator::observeBattery(NativeBatteryStatus status, bool fresh)
{
    static const auto boot = bootTimeClock();
    const bool usb = lifecycle->storageBlocked();
    const auto state = lifecycle->sleepRequested() ? BatteryTracker::State::Sleep
            : usb                                  ? BatteryTracker::State::Other
            : pageVisible                          ? BatteryTracker::State::Reading
            : readerVisible || (libraryPage && libraryPage->shown()) ? BatteryTracker::State::Kobalt
                                                                     : homeSleep->activity();
    // Share the last counter on progress ticks and cached notifications.
    // Read at a handoff so the next discharge starts on the right screen.
    static const BatteryGauge gauge;
    const auto &last = battery->lastSample();
    const auto charge = fresh || state != last.state ? gauge.sample() : last.charge;
    // Gauge IO between the clocks would look like standby.
    timespec now{};
    const auto monotonic = clock_gettime(CLOCK_MONOTONIC, &now) == 0
            ? qint64(now.tv_sec) * 1000 + now.tv_nsec / 1000000
            : qint64(-1);
    const BatteryTracker::Sample sample{
        status, boot ? boot() : -1,       monotonic, state, QDateTime::currentMSecsSinceEpoch(),
        charge, lifecycle->shuttingDown()
    };
    if (usb)
        battery->observeUsb(sample);
    else
        battery->observe(sample);
}

void ReaderCoordinator::sampleBattery(NativeBatteryStatus status, bool fresh)
{
    observeBattery(status, fresh);
    if (!lifecycle->blocked())
        batteryHistory->consider(*battery);
}

ReaderHostServices ReaderCoordinator::servicesForReader()
{
    auto services = readerHostServices();
    if (environment_.setSystemGrayscale)
        services.display.setSystemGrayscale = [&environment = environment_](bool on) {
            environment.applySavedGrayscale(on);
        };
#ifdef KOBALT_PACKAGE_READER
    services.integrations.otaTrial = update::hasTrialApi();
#endif
    services.integrations.automaticBookOpening = bindings_.automaticBookOpening;
    services.integrations.setAutomaticBookOpening = bindings_.setAutomaticBookOpening;
    services.integrations.showKobaltLibrary = bindings_.showKobaltLibrary;
    services.integrations.setShowKobaltLibrary = bindings_.setShowKobaltLibrary;
    services.lifecycle.firstPagePainted = [this](std::function<void()> accepted) {
        if (NativeLifecycle::onboardSettingsAvailable())
            dictionaryScan().startOnce();
#ifdef KOBALT_PACKAGE_READER
        if (const auto finish = finishMigrationOnFirstPage())
            return finish(std::move(accepted));
#endif
        accepted();
    };
    if (bindings_.configureWifiPower)
        bindings_.configureWifiPower(services, lifecycle);
    return services;
}

void ReaderCoordinator::provideBatteryReport(ReaderHostServices &services)
{
    if (!battery)
        return;
    const QPointer<ReaderCoordinator> guard(this);
    services.lifecycle.readerVisible = [guard](bool visible, bool page) {
        if (guard && guard->homeSleep
            && (guard->readerVisible != visible || guard->pageVisible != page)) {
            guard->readerVisible = visible;
            guard->pageVisible = page;
            guard->sampleBattery(guard->battery->lastStatus());
        }
    };
    services.diagnostics.batteryReport = [guard] {
        if (!guard)
            return BatteryReport{};
        // A save here could contend with the same screen's history read.
        guard->observeBattery(nativeReaderBattery(), true);
        return guard->battery->report();
    };
    services.diagnostics.batteryHistory = [guard](BatteryHistoryReply reply) {
        if (!guard || guard->lifecycle->blocked())
            return;
        guard->batteryHistory->requestPrevious([guard, reply](bool available, BatteryUsage usage) {
            if (guard && !guard->lifecycle->blocked())
                reply(available, std::move(usage));
        });
    };
}

bool ReaderCoordinator::readerOwnsPowerScreen() const
{
    // A detached reader can still owe a save. Home draws its privacy screen.
    return run.reader && !busy && !heldSave && !BrowserHandoff::activeFor(run.reader);
}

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
    if (readerBrand() == ReaderBrand::Kobo) {
        battery = std::make_unique<BatteryTracker>();
        batteryHistory = std::make_shared<BatteryHistory>(
                environment_.paths.directory, [](const BatteryHistory::Operation &operation) {
                    return ReaderEnvironment::tryBatteryStorageWork([&] {
                        return NativeLifecycle::nativeSessionSaveAllowed() && operation();
                    });
                });
        homeSleep->observeActivity([this] {
            // Nickel's cached level is enough for the screen change.
            if (!readerVisible && !(libraryPage && libraryPage->shown())
                && !lifecycle->sleepRequested())
                sampleBattery(battery->lastStatus());
        });
        sampleBattery(nativeReaderBattery(), true);
        if (bindings_.configureWifiPower)
            refreshNativeBluetoothPower(lifecycle);
        lifecycle->radioSnapshot = [this, wifi = observeWifiDiagnostics(lifecycle),
                                    syncing = NativeProgress::syncQuery()](QJsonObject &fields) {
            wifi(fields);
            auto *reader = library && library->reading() ? library->reader() : run.reader.data();
            const auto bluetooth = observedBluetoothPower(
                    bindings_.configureWifiPower ? static_cast<QObject *>(lifecycle) : reader);
            fields["bluetooth_enabled"] = bluetooth == BluetoothPower::Unknown
                    ? QJsonValue()
                    : QJsonValue(bluetooth == BluetoothPower::On);
            fields["nickel_syncing"] = syncing ? QJsonValue(syncing()) : QJsonValue();
            fields["final_sync_pending"] = bool(reader && reader->pendingNetworkSync());
            const auto status = battery->lastStatus();
            fields["charging"] = status.charging;
            fields["fully_charged"] = status.fullyCharged;
            fields["percent"] = status.percent;
        };
        homeSleep->batteryChanged = [this](NativeBatteryStatus status) {
            sampleBattery(status, true);
        };
        lifecycle->batteryWriteStats = [history = batteryHistory](QJsonObject &fields) {
            if (diagnosticsActive())
                fields["battery_writes"] = history->writeDiagnostics();
        };
        lifecycle->batterySnapshot = [this](QJsonObject &fields) {
            if (lifecycle->blocked())
                batteryHistory->pause();
            const bool cached = lifecycle->sleepRequested() && !lifecycle->shuttingDown();
            sampleBattery(cached ? battery->lastStatus() : nativeReaderBattery(), !cached);
            if (diagnosticsActive())
                fields["battery_usage"] = battery->diagnosticFields();
            if (lifecycle->shuttingDown() && !lifecycle->storageBlocked()) {
                lifecycle->saveBatteryHistory = [history = batteryHistory,
                                                 snapshot = batteryHistory->capture(*battery)](
                                                        const std::atomic_bool &cancelled) {
                    if (!history->finish(snapshot, &cancelled))
                        diagnostic("battery-history-save-failed", {}, DiagnosticSeverity::Warning);
                };
            }
        };
    }
    authorization->revoked = [this](kobalt::NativeAuthorization::Reason) {
        const QPointer<ReaderWindow> reader = run.reader;
        if (reader)
            reader->revokeNativeReading();
        homeNavigation.cancel();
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
    lifecycle->readerSaveParked = [this] {
        return heldSave && heldSave == run.reader && !disposingForUsb
                && heldSave->openingSaveParked();
    };
    lifecycle->sleepWorkBlocker = [this]() -> const char * {
        if (transfer && transfer->holdsStandby())
            return "book-transfer";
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
#ifdef KOBALT_PACKAGE_READER
    if (!environment_.activationToken.isEmpty()) {
        awaitingReturn = true;
        qApp->installEventFilter(this);
        qt::later(5 * 60 * 1000, this, [this] { cancelUpdateReturn(); });
    }
    environment_.validationChanged = [guard = QPointer<ReaderCoordinator>(this)] {
        if (!guard)
            return;
        if (guard->environment_.validation == Validation::Failed)
            guard->closeValidationWindow();
        else
            guard->validateInstallation();
    };
#endif
    lifecycle->sleep = [this] {
        if (lifecycle->shuttingDown())
            return;
#ifdef KOBALT_PACKAGE_READER
        cancelUpdateReturn();
        if (environment_.validation == Validation::Rendering)
            cancelPreload();
        closeValidationWindow();
#endif
        homeSleep->pauseBookUpdates(true);
        homeSleep->clearFrame();
        homeNavigation.cancel();
        authorization->setBlocked(true);
        timer.stop();
        // Hide a retry notice from the previous wake before capturing Home.
        if (heldSave && !lifecycle->storageBlocked())
            heldSave->setOpeningSaveState(OpeningSaveState::Sleeping);
        const bool homeOwnsSleep = !readerOwnsPowerScreen();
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
        } else if (run.reader && !heldSave) {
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
        if (readerOwnsPowerScreen())
            run.reader->sleepViewReady();
        // Preparation may finish disposing between the sleep and view signals.
        // Present a prepared Home frame independently of the remaining reader.
        homeSleep->present();
    };
    lifecycle->beforeWake = [this] {
        homeSleep->clearFrame();
        if (run.reader && !busy && !heldSave) {
            run.reader->prepareWake();
        }
    };
    lifecycle->cancelWake = [this] {
        if (run.reader && !busy && !heldSave) {
            run.reader->cancelWake();
        }
    };
    lifecycle->wake = [this] {
        if (bindings_.configureWifiPower)
            refreshNativeBluetoothPower(lifecycle);
        homeSleep->pauseBookUpdates(false);
        homeSleep->clear();
        if (heldSave) {
            heldSave->setOpeningSaveState(OpeningSaveState::Awake);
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
#ifdef KOBALT_PACKAGE_READER
        cancelUpdateReturn();
        closeValidationWindow();
#endif
        if (batteryHistory)
            batteryHistory->pause();
        homeSleep->clear();
        homeNavigation.cancel();
        authorization->setBlocked(true);
        timer.stop();
        disposeForTransition(std::move(ready), false, true);
    };
    lifecycle->usbCancelled = [this] {
        if (heldSave && (lifecycle->sleepRequested() || NativeLifecycle::suspended()))
            heldSave->setOpeningSaveState(OpeningSaveState::Sleeping);
        // finishWake resumes an awake reader once Nickel's views are clear.
    };
    lifecycle->storageReleased = [this] {
        if (battery) {
            batteryHistory->storageReleased();
            sampleBattery(nativeReaderBattery(), true);
        }
        homeSleep->releaseBooks();
        environment_.invalidateAssets();
        // The files can change while the computer has the storage.
        interfaceFontsLoaded = false;
        ++controlRequest;
        preparedControls.reset();
        preparedPage.reset();
    };
    lifecycle->storageRestored = [this] {
        if (battery)
            sampleBattery(nativeReaderBattery(), true);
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
        if (transfer)
            transfer->interrupt();
        homeSleep->pauseBookUpdates(true);
        if (mode == NativeLifecycle::Shutdown::Reboot) {
            homeSleep->clear();
            return;
        }
        // The reader hides after handing its sleep frame to Nickel, but still
        // owns this book and the clean backdrop needed for power-off.
        if (readerOwnsPowerScreen())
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
#ifdef KOBALT_PACKAGE_READER
        // The window can wait for the asset check without a preload to cancel.
        closeValidationWindow();
#endif
        homeNavigation.cancel();
        authorization->setBlocked(true);
        timer.stop();
        // Revocation can dispose the reader while its bookmark is being
        // exported. Keep the shutdown continuation with the shared drain.
        cleanupCallbacks.append(std::move(ready));
        if (disposingForUsb)
            return; // The USB drain already owns the files and the continuation.
        if (heldSave && busy) {
            // The original disposal already owns the reader and its completion.
            heldSave->setOpeningSaveState(mode == NativeLifecycle::Shutdown::BatteryLow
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
    // Both USB entry points wait here before releasing the Library or
    // Nickel's storage. A simultaneous shutdown joins the same drain.
    lifecycle->stopTransfer = [this](std::function<void()> ready) {
        if (transfer)
            transfer->interrupt(std::move(ready));
        else
            ready();
    };
    lifecycle->prepareShutdown =
            [this, prepare = std::move(lifecycle->prepareShutdown)](NativeLifecycle::Shutdown mode,
                                                                    std::function<void()> ready) {
                if (transfer)
                    transfer->interrupt([prepare, mode, ready] { prepare(mode, ready); });
                else
                    prepare(mode, std::move(ready));
            };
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
    if (readerVisible && lifecycle->draining) {
        // Disposal owns Retry or Quit. A Home request here would have no
        // normal window close to finish the request.
        event->accept();
        return true;
    }
    // Home also cancels a tap that is waiting for fonts before the first paint.
    const bool opening = (readerPage && readerPage->heldPage())
            || (run.loading && run.loading->window()
                && (run.loading->window()->isVisible() || busy))
            || (run.fallbackAlert && run.fallbackAlert->isVisible());
    if (!homeNavigation.pending() && !readerVisible && !opening) {
        return false;
    }
    // Consume both edges. Nickel must navigate only after the normal close
    // has saved progress and released the book, including any exit choices.
    if (homeNavigation.request(*event, bindings_.goHome)) {
        recentTarget.clear();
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
    if (homeNavigation.pending())
        homeNavigation.finish(lifecycle->blocked() || kobalt::NativeLifecycle::suspended());
}

bool ReaderCoordinator::idle() const
{
    return !library && !transfer && !busy && !run.reader && !run.fallbackAlert
            && !lifecycle->draining;
}

QString ReaderCoordinator::bookTransferAddress() const
{
    if (!startupReady || transfer || updating || busy || run.reader || run.fallbackAlert
        || lifecycle->blocked() || lifecycle->draining || NativeLifecycle::suspended()
        || (library && library->reading()))
        return {};
    return transferWifiAddress();
}

library::TransferDialog *ReaderCoordinator::showBookTransfer(QWidget *parent,
                                                             const QString &privateShelf)
{
    const auto address = bookTransferAddress();
    if (!parent || address.isEmpty())
        return nullptr;
    BookTransferSession::Scan scan;
    if (privateShelf.isEmpty()) {
        scan = [this](QObject *owner, std::function<void()> done) {
            return lifecycle->scanLibrary(std::move(done), owner);
        };
    }
    auto *view = new library::TransferDialog(parent, !privateShelf.isEmpty());
    transfer = new BookTransferSession(
            view, std::move(scan),
            [this, shelf = library] {
                if (shelf && shelf == library && !lifecycle->blocked())
                    shelf->rescanBooks();
            },
            this);
    const auto directory =
            privateShelf.isEmpty() ? QStringLiteral("/mnt/onboard/Books/Kobalt") : privateShelf;
    transfer->start(address, directory,
                    LibrarySession::transferIndex(library, directory, !privateShelf.isEmpty()));
    view->show();
    view->raise();
    view->setFocus();
    return view;
}

void ReaderCoordinator::finishStartup()
{
    if (startupReady)
        return;
#ifdef KOBALT_PACKAGE_READER
    if (environment_.validation != Validation::Ready)
        return;
#endif
    startupReady = true;
    homeSleep->observeBooks();
#ifdef KOBALT_READER_HARDWARE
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
        // Share the reader's existing progress tick. A quiet gauge need not
        // leave a long reading session unsaved. Do not query the hardware.
        if (battery && !hide && !lifecycle->blocked())
            sampleBattery(battery->lastStatus());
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
            run.baseline, run.diskBaseline, localReaderBookPath(run.identity),
            kobalt::ReadingHistory::UtcClock(), nickel::bootTimeClock());
    auto services = servicesForReader();
    provideBatteryReport(services);
    services.display.preparedControls = std::move(preparedControls);
#ifdef KOBALT_SCENARIO_PLAYER
    services.diagnostics.sleepOverride = scenarioSleep;
    kobalt::scenario::useSyncServer(services);
#endif
    services.lifecycle.sleepPrivacyChanged = [this](const QString &identity, bool hidden) {
        homeSleep->setPrivacy(identity, hidden);
    };
    // Push the hidden page before binding the book. Keeping the same parent
    // saves Qt from recomputing Nickel's style sheets for the entire reader.
    const QPointer<QWidget> host = openPage(readerPage);
    services.display.parent = host;
    // A text-size change can leave no reusable window. Build its replacement
    // in the held page so the following switch can park it again.
    if (host && readerPage->heldPage() && !services.display.preparedControls)
        reader::prepareControls(services.display.preparedControls, services.display,
                                services.hardware, services.integrations,
                                run.orientation->automaticAvailable(), nullptr, host);
    services.lifecycle.exitCancelled = [this] {
        homeNavigation.cancel();
        recentTarget.clear();
        if (run.reader && run.reader->recentBookUnavailable)
            run.reader->recentBookUnavailable();
    };
#ifdef KOBALT_PACKAGE_READER
    services.integrations.checkForUpdate = updateCheck();
#endif
    services.display.presentation = [this, identity = run.identity](QWidget *reader) {
        return makeWindowPresentation(reader, nativeReaderSleepScreenAvailable(),
                                      [this, identity](const sleep::Snapshot &snapshot) {
                                          if (!lifecycle->blocked()
                                              && !NativeLifecycle::suspended()) {
                                              homeSleep->remember(snapshot, identity);
                                          }
                                      });
    };
    services.lifecycle.coverImagePath =
            run.nativePublication ? run.nativePublication->coverPath() : QString();
    services.lifecycle.startupNotice = std::exchange(pendingNotice, kobalt::ReaderNotice{});
    // Only the authorized publication can confirm the saved word's edition.
    if (!run.libraryOpening.passage.isEmpty()
        && (run.expectedHash.isEmpty()
            || run.libraryOpening.fingerprint != QString::fromLatin1(run.expectedHash))) {
        run.libraryOpening.passage.clear();
        if (services.lifecycle.startupNotice.message.isEmpty())
            services.lifecycle.startupNotice = { strings::get("words.title"),
                                                 strings::get("words.passage_missing"),
                                                 QStringLiteral("libraryPassageMissing") };
    }
    const auto suspended = services.lifecycle.suspended;
    services.lifecycle.suspended = [this, suspended] {
        return NativeDialogOverlay::activeFor(run.reader) || suspended();
    };
    NativeFontScaleScope building;
    auto *reader = run.interface->createWindow(std::move(book), run.orientation.get(),
                                               std::move(services));
    reader->openingDiagnostics = std::move(run.openingDiagnostics);
    ignoreNativeFontScale(reader);
    if (host) {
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

void ReaderCoordinator::showReader()
{
    if (kobalt::NativeLifecycle::suspended()) {
        cancelOpening();
        return;
    }
#ifdef KOBALT_SCENARIO_PLAYER
    if (!scenariosPlaying && run.opening)
        scenarioOpening = run.opening->copy();
#endif
    const bool koboCloud = run.opening && kobalt::isKoboCloudBook(run.opening->volume());
    run.opening.reset();
    // Read Nickel's page-button setting again for this book.
    forgetNativeInvertedPageButtons();
    QElapsedTimer creating;
    creating.start();
    // createReader transfers the native progress monitor to the reading bridge.
    const QPointer<NativeProgress> progress(run.nativeProgress.get());
    run.reader = createReader(koboCloud);
    profileForSwitch = false;
    enableRecentBooks(environment_.paths.directory, progress);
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
        run.cpus.release();
        homeSleep->setOpeningBook({}, {});
        auto closing = run.reader ? run.reader->closingTiming() : kobalt::ActionTiming{};
        QPointer<ReaderWindow> parked;
        if (retained && !lifecycle->blocked() && !NativeLifecycle::suspended() && run.reader
            && readerPage && readerPage->content() == run.reader) {
            // Keep Nickel's bars hidden through the drain and the next opening.
            const bool returning = libraryTab::requested() && !homeNavigation.pending();
            const bool switching =
                    (returning || !recentTarget.isEmpty()) && readerPage->holdForSwitch();
            const bool keep = !switching && bindings_.keepReaderPage && readerPage->canRetire();
            auto next = switching || keep ? nullptr : std::make_unique<NickelPage>();
            auto *host = switching ? readerPage->heldPage()
                    : keep         ? run.reader->parentWidget()
                                   : next->prepare();
            if (auto controls = parkReader(run.reader, host)) {
                if (keep)
                    next = readerPage->retire();
                preparedPage = std::move(next);
                preparedControls = std::move(controls);
                parked = run.reader;
                lifecycle->beforeStandby = {};
            }
        }
        // Do not let the visibility poll show the reader again.
        run.reader.clear();
        if (!readerPage || !readerPage->heldPage())
            releaseReaderPage();
        if (!retained || lifecycle->blocked() || kobalt::NativeLifecycle::suspended()) {
            // A Home press that closed this reader still goes Home.
            disposeForTransition([this] {
                if (homeNavigation.pending())
                    finishHomeNavigation();
                else if (libraryTab::requested())
                    openLibrary();
            });
            return;
        }
        run.session = std::move(retained);
        if (run.sourceLease)
            run.sourceLease->cancel();
        // Let the close handler return before releasing the book and its
        // callbacks. Drain its last jobs before closing Nickel's service.
        lifecycle->draining = true;
        ++generation;
        auto drain = [this, closing] {
            if (run.session)
                run.session->cancelSource();
            run.nativePublication.reset();
            run.opening.reset();
            run.orientation.reset();
            kobalt::releaseResourceConnections([this, closing] {
                lifecycle->draining = false;
                QFile::remove(activePath);
                // Only an immediate switch between Kobalt books can keep the
                // writer connection. Home and the native reader get a closed file.
                QElapsedTimer profile;
                profile.start();
                if (historyProfile && !recentTarget.isEmpty()
                    && recentReader == RecentReader::Kobalt && !homeNavigation.pending()
                    && cleanupCallbacks.isEmpty() && !lifecycle->blocked()
                    && !NativeLifecycle::suspended() && !updating)
                    profileForSwitch = kobalt::storage::prepareProfileSwitch();
                else if (historyProfile)
                    kobalt::storage::closeProfileAfterBook();
                else
                    kobalt::storage::closeProfile();
                auto timing = closing;
                timing.add("profile", profile);
                kobalt::reportBookClose(timing);
                status("closed");
                const bool returnToLibrary = libraryTab::requested() && !homeNavigation.pending();
                if (homeNavigation.pending())
                    recentTarget.clear();
                finishHomeNavigation();
                // USB or revocation may have arrived during the barrier.
                if (!cleanupCallbacks.isEmpty()) {
                    disposeForTransition([] { });
                    return;
                }
                if (lifecycle->blocked() || (recentTarget.isEmpty() && !returnToLibrary))
                    releaseReaderPage();
                if (lifecycle->blocked() && !lifecycle->storageBlocked())
                    kobalt::engineActivity().pause(true);
                else if (!lifecycle->blocked()) {
                    authorization->setBlocked(false);
                    timer.start();
                    if (!recentTarget.isEmpty()) {
                        finishRecentOpening();
                        // Nickel can refuse or defer authorization. Only an
                        // accepted opening has taken over the connection.
                        if (!run.opening && std::exchange(profileForSwitch, false))
                            kobalt::storage::closeProfileAfterBook();
                    } else if (returnToLibrary) {
                        openLibrary();
                        // The Library takes the page on success. A disabled tab
                        // or a failed opening must still uncover Nickel.
                        releaseReaderPage();
                    } else
                        prepareReaderControls();
                }
            });
        };
        if (parked) {
            qt::later(0, this, [this, parked, drain] {
                if (parked)
                    parked->releaseBook();
                drainReadingJobs(drain);
            });
        } else {
            drainReadingJobs(drain);
        }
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
        if (!guard->run.libraryOpening.passage.isEmpty())
            reader->showPosition(std::exchange(guard->run.libraryOpening.passage, {}));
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
            // Nickel refreshes the exposed window when the dialog hides. Paint
            // the page behind it first, using the pending book-open cleanup.
            if (guard->run.loading && guard->run.loading->window())
                platform::revealReader(guard->run.loading->window(), reader);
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
        reader->preparePresentation(present);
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
    // A module may be gone at the next boot. Never preload its book as a local ZIP.
    const auto record = !run.nativePublication || !run.nativePublication->isLocalEpub()
            ? QJsonObject()
            : qt::object({ { "book", run.identity }, { "path", run.filePath } });
    lastBook->post(
            [path = lastBookPath(), record] {
                QDir().mkpath(QFileInfo(path).absolutePath());
                return storage::readJson(path) == record || storage::writeJson(path, record);
            },
            {});
}

std::unique_ptr<ReaderSession> ReaderCoordinator::takePreparedSession()
{
    if (preparedSession)
        return std::move(preparedSession);
    return std::make_unique<ReaderSession>(environment_.fonts(), environment_.placeholderFamily());
}

void ReaderCoordinator::measureEventDelay(const char *phase)
{
    if (!diagnosticsActive())
        return;
    QElapsedTimer timer;
    timer.start();
    qt::invoke(
            this,
            [timer, phase] {
                diagnostic("ui-queue-delay",
                           { { "phase", QString::fromLatin1(phase) },
                             { "elapsed_ms", timer.nsecsElapsed() / 1e6 } },
                           false);
            },
            Qt::QueuedConnection);
}

void ReaderCoordinator::prepareStartupReader()
{
    prepareReaderControls(true);
}

void ReaderCoordinator::prepareReaderControls(bool preloadBook)
{
    DiagnosticOperation requestTiming("request-reader-controls");
    measureEventDelay("controls");
#ifdef KOBALT_PACKAGE_READER
    // Asset verification can finish before or after Nickel starts.
    validateInstallation();
    if (environment_.validation != Validation::Ready) {
        if (environment_.validation == Validation::Rendering)
            prepareControlPart(&environment_.sampleSettings);
        return;
    }
    finishStartup();
    // Returning after an update is an explicit opening. Keep it independent
    // of the availability of the hidden page and speculative work.
    if (preloadBook && awaitingReturn && !returnTicket.isEmpty()) {
        prepareControlPart(nullptr);
        preloadLastBook();
        return;
    }
#endif
    // The verified asset flag can become visible before the boot worker
    // publishes its fonts. Its completion will resume startup preparation.
    if (!preloadBook || environment_.canPrepareSpeculatively())
        prepareControlPart(nullptr, preloadBook);
}

void ReaderCoordinator::prepareInterface(QJsonObject &preferences)
{
    ui::setDensity(currentScreenDensity());
    ui::setLargeText(nativeFontScale());
    appearance::migrateSlightlyLargerText(preferences, ui::platformTextScale());
    ui::setInterfaceTextSize(appearance::interfaceTextSize(preferences));
}

void ReaderCoordinator::prepareControlPart(const QJsonObject *snapshot, bool preloadBook)
{
    if (library || updating || busy || run.reader || lifecycle->blocked() || lifecycle->draining
        || NativeLifecycle::suspended() || !environment_.assetsAvailable() || !loadInterfaceFonts())
        return;
    NativeFontScaleScope building;
    // Read once per preparation. Nickel's text scale can change between parts.
    DiagnosticOperation part("prepare-control-part");
    const auto request = ++controlRequest;
    const auto saved = snapshot
            ? *snapshot
            : storage::readPreferencesOnly(environment_.paths.preferences()).object;
    auto preferences = saved;
    prepareInterface(preferences);
    auto services = readerHostServices();
    services.display.setSystemGrayscale = environment_.setSystemGrayscale;
    const bool prepareFonts = !preparedSession && !run.session && !preload.session;
    if (prepareFonts) {
        preparedSession = takePreparedSession();
        preparedSession->prepareFonts();
    }
    if (!preparedPage)
        preparedPage = std::make_unique<NickelPage>();
    // One part per pass of the event loop, so Nickel can handle input in between.
    if (prepareFonts
        || !reader::prepareControls(preparedControls, services.display, services.hardware,
                                    services.integrations, nativeOrientationSensor() != nullptr,
                                    &preferences, preparedPage->prepare(), true)) {
        kobalt::qt::later(0, this, [this, request, saved, preloadBook] {
            // Without a session, Nickel opened a book itself and needs the memory.
            if (request == controlRequest && (preparedSession || run.session || preload.session))
                prepareControlPart(&saved, preloadBook);
        });
    } else if (preloadBook) {
        // Yield to queued openings. Give a short startup scan one chance to
        // finish, then abandon speculation if Nickel is still busy.
        const int delay = NativeLifecycle::importIdle() ? 0 : 500;
        qt::later(delay, this, [this, request, epoch = preloadRequest] {
            if (request == controlRequest && epoch == preloadRequest)
                preloadLastBook();
        });
    }
}

bool ReaderCoordinator::canPreload() const
{
    return !library && !updating && bindings_.enabled() && !busy && !run.reader && !run.session
            && !preload.session && !lifecycle->blocked() && !lifecycle->draining
            && !NativeLifecycle::suspended();
}

bool ReaderCoordinator::preloadOpportunity() const
{
    if (!canPreload() || !idle() || !environment_.assetsAvailable())
        return false;
#ifdef KOBALT_PACKAGE_READER
    if (awaitingReturn && !returnTicket.isEmpty())
        return true;
#endif
    QString reason;
    if (!standbyTouchQuiet())
        reason = QStringLiteral("touch");
    else if (bindings_.automaticBookOpening && !bindings_.automaticBookOpening())
        reason = QStringLiteral("nickel");
    else if (!NativeLifecycle::importIdle())
        reason = QStringLiteral("import");
    else
        return true;
    diagnostic("book-preload-skipped", { { "reason", reason } }, false);
    return false;
}

void ReaderCoordinator::preloadLastBook()
{
    DiagnosticOperation requestTiming("request-book-preload");
    if (!preloadOpportunity())
        return;
    if (!lastBook)
        lastBook = std::make_unique<storage::RecordWriter>();
    QPointer<ReaderCoordinator> guard(this);
    const auto paths = environment_.paths;
    // The record, the book's saved state and the preferences are read on the
    // writer thread. The archive check reads the book's ZIP directory.
    const bool queued = lastBook->tryPost([guard, paths, requestId = ++preloadRequest,
                                           recordPath = lastBookPath()] {
        DiagnosticOperation lookup("preload-lookup");
        const auto record = storage::readJson(recordPath);
        const auto identity = record.value("book").toString();
        const auto path = record.value("path").toString();
        // A plain EPUB that is still on the device. Protected books
        // open in Nickel's reader and are never preloaded.
        if (identity.isEmpty() || !QFileInfo(path).isFile())
            return true;
        // Downloaded EPUBs can have extensionless paths. Only local EPUB
        // openings write this record. Never consult a native provider here.
        const BookRequest request{ path, identity, QStringLiteral("application/epub+zip") };
        const auto *provider = BookProviders::builtIn().resolve(request);
        if (!provider)
            return true;
        const std::shared_ptr<native::PublicationEndpoint> source =
                provider->open(request, nullptr, nullptr);
        if (!source)
            return true;
        const auto stored = storage::readBookState(paths, identity, paths.bookState(identity));
        if (stored.status != storage::ReadStatus::Ok
            && stored.status != storage::ReadStatus::Missing)
            return true;
        const auto preferences = storage::readPreferences(paths.preferences()).object;
        kobalt::qt::invoke(
                qApp,
                [guard, requestId, identity, path, saved = stored.object, preferences, source] {
                    if (guard && guard->preloadRequest == requestId)
                        guard->startPreload(identity, path, saved, preferences, *source);
                },
                Qt::QueuedConnection);
        return true;
    });
    if (!queued)
        diagnostic("reader-preload-worker-unavailable", {}, DiagnosticSeverity::Warning);
}

void ReaderCoordinator::startPreload(const QString &identity, const QString &path,
                                     QJsonObject saved, const QJsonObject &stored,
                                     const native::PublicationEndpoint &source)
{
    DiagnosticOperation dispatch("preload-dispatch");
    if (!preloadOpportunity())
        return;
    if (saved.value("book").toString() != identity)
        saved = {};
#ifdef KOBALT_PACKAGE_READER
    if (awaitingReturn && !saved.value("position").toString().isEmpty())
        returnHash = saved.value("fingerprint").toString().toLatin1();
#endif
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
    const auto screen = QGuiApplication::primaryScreen()->size();
    const auto size = environment_.interface()->readingViewport(screen, preferences);
    // Kobalt's memory share counts from before the prepared book.
    markMemoryBase();
    preload.session = takePreparedSession();
    preload.lease = std::make_shared<SourceLease>();
    preload.started.start();
    diagnostic("book-preload-start");
    QPointer<ReaderCoordinator> guard(this);
    auto *session = preload.session.get();
    session->setScreenSize(screen);
    session->setPublisherPageNumbers(preferences.value("publisher_page_numbers").toBool());
    session->open({ identity,
                    path,
                    size,
                    saved,
                    QString(),
                    preload.lease,
                    source.resources(preload.lease),
                    positionCodec(),
                    environment_.paths.documentCache(),
                    {},
                    originalAppearance,
                    environment_.paths.directory + "/userstyle.css",
                    appearance::bookDefaults(preferences, session->marginLimit()),
                    {},
                    false,
                    environment_.paths.customPins(),
                    {},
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
#ifdef KOBALT_PACKAGE_READER
                      self.tryUpdateReturn();
#endif
                  });
}

void ReaderCoordinator::cancelPreload()
{
    // A profile read can still be queued before the engine session exists.
    ++preloadRequest;
    if (!preload.session)
        return;
    DiagnosticOperation cancelling("cancel-preload");
    if (preload.lease)
        preload.lease->cancel();
    preload.session.reset();
    preload.lease.reset();
#ifdef KOBALT_PACKAGE_READER
    if (environment_.validation == Validation::Rendering) {
        closeValidationWindow();
        environment_.validation = Validation::Pending;
        qt::later(0, this, [this] { validateInstallation(); });
        return;
    }
#endif
    diagnostic("book-preload-cancelled");
}

ReaderCoordinator::~ReaderCoordinator()
{
    // The reader can destroy the borrowed light after Home has gone away.
}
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

NickelPage::Events ReaderCoordinator::pageEvents()
{
    // Nickel keeps one full-screen page across book and Library changes.
    // Look up its current content each time a covering view goes away.
    const QPointer<ReaderCoordinator> guard(this);
    const auto changed = [guard, sleep = QPointer<HomeSleepScreen>(homeSleep.get())] {
        if (guard && sleep && guard->battery && guard->libraryPage)
            guard->sampleBattery(guard->battery->lastStatus());
    };
    auto appeared = std::make_shared<bool>(false);
    const auto appearing = [guard, appeared, changed] {
        changed();
        if (!guard)
            return;
        if (!std::exchange(*appeared, true)) {
            if (guard->busy && guard->bindings_.readerPageAppearing)
                guard->bindings_.readerPageAppearing();
            return;
        }
        const auto &page = guard->libraryPage ? guard->libraryPage : guard->readerPage;
        const QPointer<QWidget> shown = page ? page->content() : nullptr;
        if (!shown)
            return;
        // Firmware 6 calls this before showing the page.
        platform::requestScreenCleanup(shown);
        kobalt::qt::later(0, shown, [shown] {
            if (shown && shown->isVisible())
                shown->update();
        });
    };
    return { appearing, changed, changed };
}

QWidget *ReaderCoordinator::openPage(std::unique_ptr<NickelPage> &slot)
{
    if (slot)
        return slot->heldPage();
    if (!NickelPage::available())
        return nullptr;
    auto page = preparedPage ? std::move(preparedPage) : std::make_unique<nickel::NickelPage>();
    QWidget *host = page->open(pageEvents());
    if (!host)
        return nullptr;
    slot = std::move(page);
    return host;
}

void ReaderCoordinator::presentReader(QWidget *reader)
{
    // A reader that was built inside its page is shown in place.
    if (readerPage && readerPage->content() == reader) {
        reader->show();
        readerPage->reveal();
        return;
    }
    auto page = std::make_unique<NickelPage>();
    if (page->push(reader, pageEvents()))
        readerPage = std::move(page);
    else
        reader->showFullScreen();
}

void ReaderCoordinator::releaseReaderPage()
{
    if (!run.reader && readerPage && readerPage->heldPage() && preparedControls) {
        // The previous book has already released its controls. A cancelled
        // switch can keep them just as a normal close does.
        if (!updating && !lifecycle->blocked() && !lifecycle->draining
            && !NativeLifecycle::suspended())
            preparedPage = readerPage->parkHeldReader();
        if (!preparedPage)
            preparedControls.reset();
    }
    readerPage.reset();
}

void ReaderCoordinator::openingInNickel()
{
    if (activeCoordinator && activeCoordinator->idle())
        activeCoordinator->releaseIdleBook();
}

void ReaderCoordinator::releaseIdleBook()
{
    // A late boot font callback must not recreate the session we release here.
    environment_.cancelStartupPreparation();
    ++controlRequest;
    preparedSession.reset();
    cancelPreload();
    authorization->end();
    run.session.reset();
    run.sourceLease.reset();
}

void ReaderCoordinator::openLibrary()
{
    if (libraryTab::requested())
        showLibraryPage();
}

void ReaderCoordinator::showLibraryPage()
{
    if (!bindings_.enabled())
        return;
#ifdef KOBALT_PACKAGE_READER
    if (environment_.validation != Validation::Ready)
        return;
#endif
    if (updating || lifecycle->blocked())
        return;
    if (!idle() || NativeLifecycle::suspended())
        return;
    // The Library is a page of Nickel's view stack. Without Nickel's
    // controller functions it would be a window over Nickel's sleep and USB
    // views, so it does not open.
    if (!nickel::NickelPage::available()) {
        kobalt::diagnostic("library-unavailable", {}, kobalt::DiagnosticSeverity::Warning);
        return;
    }
    if (!environment_.assetsAvailable()) {
        kobalt::diagnostic("library-assets-unavailable", {}, kobalt::DiagnosticSeverity::Warning);
        return;
    }
    // Drop any speculative or retained document before the Library can
    // change its position or reopen the same book with a different layout.
    releaseIdleBook();
    loadInterfaceFonts();
    auto services = [this] {
        auto services = servicesForReader();
        provideBatteryReport(services);
        services.lifecycle.sleepPrivacyChanged = [this](const QString &identity, bool hidden) {
            homeSleep->setPrivacy(identity, hidden);
        };
        // The session holds Nickel's silent Wi-Fi connections off for as long
        // as it exists, so the reader must not replace that hold with its own.
        services.hardware.holdWifiOff = nullptr;
        // Shared books open through Nickel. Only local documents use this reader.
        services.integrations.nickelSyncing = nullptr;
        // As for a Nickel book: a dialog of Nickel's over the book holds it.
        services.lifecycle.suspended = [this, suspended = services.lifecycle.suspended] {
            auto *reader = library ? library->reader() : nullptr;
            return (reader && NativeDialogOverlay::activeFor(reader)) || suspended();
        };
        // As for a Nickel book: the reader's sleep frame goes to the sleep screen.
        services.display.presentation = [this](QWidget *reader) {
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
    library->setTransferAction(
            [this](QWidget *parent, const QString &folder) {
                return showBookTransfer(parent, folder);
            },
            [this] { return bookTransferAvailable(); });
    enableLibraryOpening();
    // Opening a Nickel book can reset saved data without showing a reader.
    if (pendingNotice.name == QLatin1String("recoveryNotice"))
        library->showRecoveryNotice(std::exchange(pendingNotice, ReaderNotice{}));
    // The adapter must be able to defer periodic sync before suppressing
    // silent requests. Nickel's browser can also open over the book.
    if (bindings_.holdLibraryWifi)
        bindings_.holdLibraryWifi(library, [this](quintptr) {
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
    // The active reader owns standby until its page is dismissed.
    lifecycle->beforeStandby = [this] {
        auto *reader = library && library->reading() ? library->reader() : nullptr;
        return reader ? reader->prepareForStandby() : nullptr;
    };
    kobalt::diagnostic("library-opened");
    if (readerPage && readerPage->heldPage())
        libraryPage = std::move(readerPage);
    if (!openPage(libraryPage) || !libraryPage->showLibrary(library)) {
        kobalt::diagnostic("library-push-failed", {}, kobalt::DiagnosticSeverity::Warning);
        closeLibrary();
    } else if (battery)
        sampleBattery(battery->lastStatus());
}

void ReaderCoordinator::closeLibrary()
{
    if (!library)
        return;
    if (transfer)
        transfer->interrupt();
    // On Exit or USB, the page also owns any hidden, prepared reader.
    // When opening a book the page and those controls go to the reader.
    if (libraryPage)
        preparedControls.reset();
    libraryPage.reset();
    if (battery)
        sampleBattery(battery->lastStatus());
    library->deleteLater();
    library.clear();
    lifecycle->beforeStandby = {};
    homeSleep->setLibrarySource({});
}

void ReaderCoordinator::routeLifecycleToLibrary()
{
    // The coordinator keeps its own part of each transition: its sleep screen
    // and authorization. A shared book closes the Library before opening.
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
        if (transfer)
            transfer->sleep();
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
    lifecycle->wake = [this, original = std::move(lifecycle->wake)] {
        original();
        if (transfer && !lifecycle->blocked())
            transfer->wake();
    };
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
                library->finish(
                        [this, original, ready = std::move(ready)]() mutable {
                            closeLibrary();
                            original(std::move(ready));
                        },
                        LibrarySession::CloseReason::Usb);
            };
    lifecycle->prepareShutdown =
            [this, original = std::move(lifecycle->prepareShutdown)](NativeLifecycle::Shutdown mode,
                                                                     std::function<void()> ready) {
                if (!library) {
                    original(mode, std::move(ready));
                    return;
                }
                library->finish(
                        [this, original, mode, ready = std::move(ready)]() mutable {
                            closeLibrary();
                            original(mode, std::move(ready));
                        },
                        LibrarySession::CloseReason::Shutdown);
            };
}
} // namespace kobalt::nickel
