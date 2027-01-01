#include "../common/uninstall_marker.h"
#include "display_format.h"
#include "refresh.h"
#include "../common/diagnostics.h"
#include "../common/sync_exclusion.h"
#include "hosts/kobo/common/native_symbol.h"
#include "support/qt_compat.h"
#include "hosts/kobo/display/framebuffer_driver.h"
#include "hosts/kobo/display/page_animation.h"
#include "render/blue_noise.h"
#include "hooks.h"
#include "periodic_sync.h"
#include "hosts/kobo/common/native_tile_cover.h"
#include "hosts/kobo/common/standby_diagnostics.h"
#include "hosts/kobo/common/startup_recovery.h"
#include "hosts/kobo/common/book_menu.h"
#include "hosts/kobo/common/provider_loader.h"
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include "storage/preview_store.h"
#include "hosts/kobo/common/native_fallback.h"
#include "hosts/kobo/common/native_lifecycle.h"
#include "hosts/kobo/common/native_publication.h"
#include "hosts/kobo/common/native_progress.h"
#include "hosts/kobo/common/native_ui.h"
#include "hosts/kobo/common/crash_reports.h"
#include "support/diagnostics.h"
#include "hosts/kobo/common/native_startup.h"
#include "hosts/kobo/common/native_startup_wait.h"
#include "hosts/kobo/common/reader_environment.h"
#include "hosts/kobo/common/reader_coordinator.h"
#include "hosts/kobo/common/address_hook.h"
#include "hosts/kobo/common/library_tab.h"
#include "hosts/kobo/common/kobalt_settings.h"
#include <NickelHook.h>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QScreen>
#include <QTimer>
#include <dlfcn.h>
#include <utility>
#ifdef KOBALT_READER_HARDWARE
#  include <cerrno>
#  include <fcntl.h>
#  include <unistd.h>
#endif

#ifdef KOBALT_PACKAGE_READER
static bool coreInitialized = false;

extern "C" Q_DECL_EXPORT bool kobaltCoreReady()
{
    return coreInitialized;
}
#endif

namespace {
using namespace kobalt::nickel_qt6;
using kobalt::storage::readJson;
using kobalt::storage::writeJson;
using namespace kobalt::nickel;

ReaderEnvironment &environment()
{
    static ReaderEnvironment value;
    return value;
}

std::function<bool(const void *, const void *, kobalt::LibraryOpening)> beginOpening;
bool alternativeEnabled();
bool nativeInitialized = false;
bool nativeFinishing = false;
std::function<void()> nativeInitializationFinished;

extern "C" __attribute__((visibility("default"))) void
kobalt_finish_initialization(void *application)
{
    kobalt::diagnostic("native-initialization-enter");
    nativeFinishing = true;
    nativeFinishInitialization(application);
    nativeFinishing = false;
    kobalt::diagnostic("native-initialization-return");
    // Wait until Nickel has finished wiring its native workflows. A lazy
    // singleton getter cannot prove that initialization is complete.
    nativeInitialized = true;
    if (nativeInitializationFinished)
        nativeInitializationFinished();
}

extern "C" __attribute__((visibility("default"))) void
kobalt_handle_opener(void *mixin, const void *volume, const void *context)
{
    kobalt::nickel::forgetHomeSleepScreen();
    kobalt::LibraryOpening opening;
    if (!kobalt::NativeLifecycle::stockStorageBlocked()
        && kobalt::readerChoice(volume, alternativeEnabled(), &opening) && beginOpening
        && beginOpening(volume, context, opening))
        return;
    kobalt::nickel::ReaderCoordinator::openingInNickel();
    nativeHandleOpener(mixin, volume, context);
}

void updatePrerendering();

extern "C" __attribute__((visibility("default"))) void kobalt_continue_using(void *manager)
{
    kobalt::diagnostic("usb-declined");
    nativeContinueUsing(manager);
    kobalt::NativeProgress::disconnected();
    kobalt::NativeLifecycle::disconnected();
    updatePrerendering();
}

extern "C" __attribute__((visibility("default")))
// USB can change config.json, so read the reader choice again after it.
void kobalt_unplugged(void *manager)
{
    kobalt::diagnostic("usb-unplugged");
    nativeUnplugged(manager);
    kobalt::NativeProgress::disconnected();
    kobalt::NativeLifecycle::disconnected();
    updatePrerendering();
}

bool enabled()
{
    if (kobalt::storage::profileDisabled(QString::fromLatin1(profileDir)))
        return false;
#ifdef KOBALT_READER_HARDWARE
    return QFile::exists(KOBALT_CONFIG_DIR "/" KOBALT_UNINSTALL_MARKER);
#else
    return QFile::exists("/instance/kobalt-enabled");
#endif
}

// Asset availability is retained between boot and USB storage boundaries.
bool readerAvailable()
{
    return !kobalt::NativeLifecycle::stockStorageBlocked() && enabled()
            && environment().assetsAvailable();
}

#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
int benchmarkReader = -1;
#endif

// A reader preference is independent of the installation and recovery markers.
bool alternativeEnabled()
{
#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
    if (benchmarkReader >= 0)
        return benchmarkReader != 0;
#endif
    if (!QFile::exists(selectionPath))
        return true;
    return readJson(selectionPath).value("enabled").toBool(false);
}

QPointer<ReaderCoordinator> settingsReader;
void *(*prerenderManager)();
void (*stopPrerendering)(void *);

bool prerenderSuppressed = false;

bool suppressPrerendering()
{
    return prerenderSuppressed;
}

extern "C" __attribute__((visibility("default"))) bool kobalt_prerender_allowed(const void *manager)
{
    // Both new-volume and sleep scheduling ask this before creating tasks.
    // Keep native ownership and completion paths intact by denying new work.
    return !suppressPrerendering() && nativePrerenderAllowed(manager);
}

void updatePrerendering()
{
    // Nickel's prerendering prepares books for its own reader in the
    // background. Kobalt blocks it whenever Kobalt is available, whichever
    // reader opens Nickel's books, to keep background work low.
    bool block = true;
#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
    // A benchmark of Nickel's reader measures it as it ships.
    if (benchmarkReader >= 0)
        block = benchmarkReader != 0;
#endif
    const bool next = block && settingsReader && readerAvailable();
    // Cache the choice at startup and after USB. A Home paint must not
    // read settings from storage while the finger is on the screen.
    kobalt::platform::setHomePressEnabled(next && alternativeEnabled());
    if (next == prerenderSuppressed)
        return;
    prerenderSuppressed = next;
    if (next) {
        // instance() returns the borrowed interface subobject. Its exported
        // adjusting thunk calls the native stop path, including queued work.
        stopPrerendering(prerenderManager());
    }
    nh_log("reader: background prerendering %s", next ? "suppressed" : "returned to native policy");
}

#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
bool setBenchmarkReader(int choice)
{
    if (choice < -1 || choice > 1)
        return false;
    benchmarkReader = choice;
    updatePrerendering();
    return true;
}
#endif

// The reader choice changes only on a user's tap: on Kobalt's Settings >
// System or on Nickel's Reading Settings. Log which one, so a book opening
// in the other reader can be traced back to the tap.
void logReaderChoice(bool previous, bool on, const char *source)
{
    if (previous != on)
        kobalt::diagnostic(
                "setting-changed",
                kobalt::qt::object({ { "setting", QStringLiteral("open_books_in_kobalt") },
                                     { "previous", previous },
                                     { "value", on },
                                     { "source", QString::fromLatin1(source) } }),
                kobalt::DiagnosticSeverity::Activity);
}

bool setAlternativeEnabled(bool on, const char *source)
{
    const auto read = kobalt::storage::readJsonFile(selectionPath);
    if (read.status != kobalt::storage::ReadStatus::Ok
        && read.status != kobalt::storage::ReadStatus::Missing)
        return false;
    auto config = read.object;
    const bool previous = config.value("enabled").toBool(config.isEmpty());
    config["enabled"] = on;
    if (!writeJson(selectionPath, config))
        return false;
    logReaderChoice(previous, on, source);
    return true;
}

void saveReaderChoice(bool on, const char *source, std::function<void(bool)> done)
{
    static kobalt::storage::RecordWriter writer(kobalt::storage::RecordWriter::Delivery::All);
    writer.post([on, source] { return setAlternativeEnabled(on, source); },
                [on, done = std::move(done)](bool saved) {
                    kobalt::qt::invoke(
                            qApp,
                            [saved, on, done] {
                                if (saved)
                                    kobalt::platform::setHomePressEnabled(on
                                                                          && prerenderSuppressed);
                                done(saved);
                            },
                            Qt::QueuedConnection);
                });
}

void setAlternativeFromKobalt(bool on, std::function<void(bool)> done)
{
    saveReaderChoice(on, "kobalt", std::move(done));
}

void setAlternativeFromNickel(bool on, std::function<void(bool)> done)
{
    saveReaderChoice(on, "nickel", std::move(done));
}

extern "C" __attribute__((visibility("default"))) void kobalt_settings_constructor(QWidget *view,
                                                                                   QWidget *parent)
{
    settingsConstructor(view, parent);
    if (!settingsReader)
        return;
    kobalt::nickel::installKobaltSettings(
            view,
            { alternativeEnabled, setAlternativeFromNickel, kobalt::libraryTab::saved,
              kobalt::libraryTab::saveInBackground,
              environment().setSystemGrayscale ? systemGrayscaleEnabled : nullptr,
              [] { return environment().grayscaleConfirmed; },
              [](bool on, std::function<void(bool)> done) {
                  environment().saveSystemGrayscale(on, std::move(done));
              },
              [] { return settingsReader && settingsReader->bookTransferAvailable(); },
              [](QWidget *owner) {
                  return settingsReader ? settingsReader->showBookTransfer(owner) : nullptr;
              } });
}
#ifdef KOBALT_READER_HARDWARE
#  ifdef KOBALT_READER_TEMPORARY
bool armFlag(const char *path, const QByteArray &message)
{
    const int fd = ::open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0)
        return false;
    bool ok = ::write(fd, message.constData(), message.size()) == message.size();
    if (::fsync(fd) != 0)
        ok = false;
    if (::close(fd) != 0)
        ok = false;
    const int directory = ::open(KOBALT_CONFIG_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory < 0)
        return false;
    if (::fsync(directory) != 0)
        ok = false;
    if (::close(directory) != 0)
        ok = false;
    return ok;
}
#  endif
bool supportedFirmware()
{
    QFile version("/mnt/onboard/.kobo/version");
    if (!version.open(QIODevice::ReadOnly))
        return false;
    const auto fields = version.readAll().trimmed().split(',');
    if (fields.size() != 6)
        return false;
    const auto release = fields[2].split('.');
    bool majorOk = false, minorOk = false;
    const int major = release.value(0).toInt(&majorOk), minor = release.value(1).toInt(&minorOk);
    return majorOk && minorOk && ((major == 5 && minor >= 18) || major == 6);
}

bool uninstall()
{
    // The absent uninstall flag is NickelHook's normal removal trigger.
    // unlink also preserves real errors without resolving an absent path.
    const auto remove = [](const char *path) { return ::unlink(path) == 0 || errno == ENOENT; };
    const bool active = remove(activePath);
    const bool startup = remove(startupPath);
    // Nickel keeps skipping Kobalt's folder. The covers and images that stay
    // there would otherwise show up as books.
    return remove(KOBALT_CONFIG_DIR "/" KOBALT_UNINSTALL_MARKER) && active && startup;
}
#endif
// Startup owns no book request. An opener retries on its original stack, so
// Volume and Context references never survive the native call that supplied them.
class Startup : public QObject
{
public:
    explicit Startup(QObject *parent) : QObject(parent)
    {
        elapsed.start();
#ifndef KOBALT_READER_HARDWARE
        test = readJson("/instance/kobalt-startup-test.json");
#endif
        connect(&retry, &QTimer::timeout, this, [this] {
            if (kobalt::NativeLifecycle::stockStorageBlocked())
                return;
            if (++ticks >= 120 && nativeInitialized)
                retry.stop();
            attempt(false);
            if (!controller && !rejected && ticks % 20 == 0) {
                kobalt::diagnostic(
                        "startup-state",
                        kobalt::qt::object(
                                { { "native_initialized", nativeInitialized },
                                  { "native_finishing", nativeFinishing },
                                  { "power_guard_known",
                                    kobalt::nickel::startup_detail::constructionGuard()
                                            != nullptr },
                                  { "power_constructed",
                                    kobalt::nickel::startup_detail::existingPower() != nullptr },
                                  { "native_state_ready", kobalt::nickel::nativeStartupReady() },
                                  { "reason", lastWait },
                                  { "ticks", ticks },
                                  { "elapsed_ms", double(elapsed.elapsed()) } }),
                        false);
            }
            if (ticks >= 120 && nativeInitialized && !controller && !rejected)
                kobalt::diagnostic("startup-deferred",
                                   kobalt::qt::object({ { "reason", lastWait } }));
        });
        retry.setInterval(250);
    }

    void start()
    {
        retry.start();
        kobalt::qt::later(0, this, [this] { attempt(false); });
    }

    bool open(const void *volume, const void *context, kobalt::LibraryOpening opening)
    {
        kobalt::diagnostic("startup-opener",
                           kobalt::qt::object({ { "native_initialized", nativeInitialized },
                                                { "controller_ready", bool(controller) },
                                                { "rejected", rejected } }),
                           false);
        if (initializing) {
            reentered = true;
            return false;
        }
        attempt(true);
        return controller
                && controller->begin(
                        [&] {
                            auto request = std::make_unique<kobalt::NativeOpening>();
                            if (!request->retain(volume, context))
                                return std::unique_ptr<kobalt::NativeOpening>();
                            return request;
                        },
                        opening);
    }

    void attempt(bool fromOpener)
    {
        if (rejected || initializing || kobalt::NativeLifecycle::stockStorageBlocked())
            return;
        const auto storage = kobalt::NativeLifecycle::stockStorageGeneration();
        if (!storage)
            return;
        if (!environment().verificationForStorage(storage)) {
            environment().verifyAssets(
                    this, "boot",
                    [this](bool valid) {
                        if (kobalt::NativeLifecycle::stockStorageBlocked())
                            return;
                        // A new controller starts preparation inside attempt().
                        if (!controller)
                            attempt(false);
                        else if (valid)
                            controller->prepareStartupReader();
                    },
                    kobalt::NativeLifecycle::stockStorageGeneration);
        }
#ifdef KOBALT_PACKAGE_READER
        if (!environment().interface())
            return;
#endif
        if (controller)
            return;
        if (!nativeInitialized && !nativeFinishing && kobalt::nickel::nativeStartupReady()) {
            nativeInitialized = true;
            kobalt::diagnostic("startup-recovered",
                               kobalt::qt::object({ { "reason", "native-state" },
                                                    { "elapsed_ms", double(elapsed.elapsed()) } }));
        }
        const auto nativeWaitResult =
                nativeWait.update(nativeInitialized && !nativeFinishing, elapsed.elapsed());
        using WaitResult = kobalt::nickel::NativeStartupWait::Result;
        if (nativeWaitResult == WaitResult::Waiting || nativeWaitResult == WaitResult::TimedOut) {
            if (nativeWaitResult == WaitResult::TimedOut) {
                retry.stop();
                reportStartupFailure();
                environment().reportSession(
                        kobalt::qt::object({ { "status", "stock" },
                                             { "reason", "Waiting for native initialization" } }));
                kobalt::diagnostic(
                        "startup-deferred",
                        kobalt::qt::object({ { "reason", "native-initialization" },
                                             { "elapsed_ms", double(elapsed.elapsed()) } }));
            }
            waiting("native-initialization");
            return;
        }
        if (nativeWaitResult == WaitResult::Recovered) {
            cancelStartupFailure();
            // Resume bounded retries if the screen or native services need more time.
            ticks = 0;
            retry.start();
            kobalt::diagnostic("startup-recovered",
                               kobalt::qt::object({ { "reason", "late-native-initialization" },
                                                    { "elapsed_ms", double(elapsed.elapsed()) } }));
        }
        auto *screen = QGuiApplication::primaryScreen();
        if (!screen || screen->size().isEmpty()) {
            waiting("screen");
            return;
        }
#ifdef KOBALT_READER_HARDWARE
        if (screen->size().width() >= screen->size().height() || screen->devicePixelRatio() != 1) {
            waiting("portrait-screen");
            return;
        }
#else
        if (test.value("reject").toBool()) {
            rejected = true;
            retry.stop();
            waiting("test-rejected");
            return;
        }
        if (test.value("defer_until_opener").toBool() && !fromOpener) {
            waiting("test-opener");
            return;
        }
        if (test.value("wait_attempts").toInt() > 0) {
            test["wait_attempts"] = test.value("wait_attempts").toInt() - 1;
            waiting("test-screen");
            return;
        }
#endif
#ifdef KOBALT_READER_HARDWARE
        // Waiting for Nickel or a usable screen runs no Kobalt initialization.
        // Arm only the synchronous attempt, so deferral cannot look like a crash.
        if (!kobalt_startup_begin(startupPath)) {
            rejected = true;
            retry.stop();
            kobalt::diagnostic("startup-arm-failed", {}, kobalt::DiagnosticSeverity::Error);
            reportStartupFailure(true);
            return;
        }
#endif
        initializing = true;
        reentered = false;
        const auto finish = [this]([[maybe_unused]] bool deferred = true) {
#ifdef KOBALT_READER_HARDWARE
            if (deferred
                && !kobalt_startup_recovered(startupPath,
                                             KOBALT_CONFIG_DIR "/startup-removed.txt")) {
                rejected = true;
                retry.stop();
                kobalt::diagnostic("startup-disarm-failed", {}, kobalt::DiagnosticSeverity::Error);
                reportStartupFailure(true);
            }
#endif
            initializing = false;
        };
        if (!QDir().mkpath(QString::fromLatin1(configDir))
            || (!QFile::exists(selectionPath)
                && !writeJson(selectionPath, { { "enabled", true } }))) {
            waiting("preferences");
            finish();
            return;
        }
        CoordinatorBindings bindings{ readerAvailable, elapsed };
        bindings.holdLibraryWifi = holdLibraryWifi;
        bindings.automaticBookOpening = alternativeEnabled;
        // Show the switch only on firmware that supports the tab.
        if (kobalt::libraryTab::supported()) {
            bindings.showKobaltLibrary = kobalt::libraryTab::requested;
            bindings.setShowKobaltLibrary = kobalt::libraryTab::saveInBackground;
        }
        bindings.setAutomaticBookOpening = setAlternativeFromKobalt;
        bindings.beginOpeningFeedback = kobalt::platform::beginOpeningFeedback;
        bindings.readerPageAppearing = kobalt::platform::readerPageAppearing;
        bindings.endOpeningFeedback = kobalt::platform::endOpeningFeedback;
#if defined(KOBALT_BENCHMARK_API) || defined(KOBALT_SCENARIO_PLAYER)
        bindings.setBenchmarkReader = setBenchmarkReader;
#endif
        auto *candidate = new ReaderCoordinator(environment(), bindings, qApp);
        if (!candidate->available() || reentered) {
            delete candidate;
            waiting(reentered ? "reentrant-opening" : "lifecycle");
            finish();
            return;
        }
        settingsReader = candidate;
        updatePrerendering();
        if (reentered) {
            settingsReader = nullptr;
            updatePrerendering();
            delete candidate;
            waiting("reentrant-opening");
            finish();
            return;
        }
#ifdef KOBALT_READER_HARDWARE
        if (!kobalt_startup_recovered(startupPath, KOBALT_CONFIG_DIR "/startup-removed.txt")) {
            settingsReader = nullptr;
            updatePrerendering();
            delete candidate;
            waiting("startup-guard");
            finish();
            return;
        }
#endif
        cancelStartupFailure();
        controller = candidate;
        kobalt::libraryTab::watchNavigation(kobalt::libraryTab::saved(),
                                            [coordinator = QPointer<ReaderCoordinator>(candidate)] {
                                                if (coordinator)
                                                    coordinator->openLibrary();
                                            });
        kobalt::libraryTab::setInterfaceFonts(
                [coordinator = QPointer<ReaderCoordinator>(candidate)] {
                    return coordinator && coordinator->loadInterfaceFonts();
                });
        retry.stop();
        finish(false);
        environment().reportSession({ { "status", "ready" } });
        kobalt::diagnostic(
                "ready", { { "startup_ms", double(elapsed.elapsed()) }, { "opener", fromOpener } });
        candidate->finishStartup();
        // Prepare hidden controls first, then preload if Nickel is idle.
        candidate->prepareStartupReader();
        nh_log("reader: native controller ready");
    }

private:
    QPointer<ReaderCoordinator> controller;
    QTimer retry;
    QElapsedTimer elapsed;
    kobalt::nickel::NativeStartupWait nativeWait;
    QString lastWait;
    bool initializing = false, reentered = false, rejected = false;
    int ticks = 0;
#ifndef KOBALT_READER_HARDWARE
    QJsonObject test;
#endif
    void waiting(const QString &reason)
    {
        // A book opening can reach a new failure after the timer stops.
        if (ticks >= 120 && nativeInitialized && !rejected)
            reportDeferredStartup(reason);
        if (lastWait == reason)
            return;
        lastWait = reason;
        kobalt::diagnostic("startup-wait",
                           { { "reason", reason }, { "elapsed_ms", double(elapsed.elapsed()) } });
    }
};

int initialize()
{
    const bool detailed = kobalt::diagnosticsRequested(QString::fromLatin1(configDir));
    QElapsedTimer migration;
    if (detailed)
        migration.start();
    // Remove old files while Nickel is initializing. The coordinator requests
    // their library reconciliation once native startup has completed.
    const bool migrated = kobalt::storage::migratePreviews(
            QString::fromLatin1(configDir) + "/cache/previews", true);
    const double migrationMs = detailed ? migration.nsecsElapsed() / 1e6 : 0;
    if (!migrated)
        nh_log("reader: preview cache migration incomplete");
#ifdef KOBALT_READER_HARDWARE
    kobalt::installCrashReports(QString::fromLatin1(configDir) + "/crash-reporting",
                                QStringLiteral("/mnt/onboard"));
    // Nickel deletes the firmware's crash logs at its next analytics upload.
    // Firmware 6 writes them in logs/stacks; firmware 4 writes them in .kobo.
    for (const auto *source : { "/mnt/onboard/.kobo/logs/stacks", "/mnt/onboard/.kobo" })
        kobalt::collectFirmwareCrashLogs(QString::fromLatin1(source),
                                         QString::fromLatin1(configDir) + "/crash-reporting");
#endif
    kobalt::setDiagnosticSystem(kobalt::nickel::diagnosticSystem());
    kobalt::initializeDiagnostics(QString::fromLatin1(configDir) + "/diagnostics", detailed);
    if (detailed)
        kobalt::diagnostic("preview-migration",
                           { { "elapsed_ms", migrationMs }, { "ok", migrated } }, false);
    kobalt::setDiagnosticsMarker(QString::fromLatin1(configDir));
    kobalt::nickel::checkOnboardRecoveryFiles(QStringLiteral("/mnt/onboard"));
    kobalt::initializeStandbyDiagnostics();
    kobalt::diagnostic(
            "startup-hooks",
            kobalt::qt::object(
                    { { "finish_hook_available", bool(nativeFinishInitialization) },
                      { "finish_next_is_stock",
                        reinterpret_cast<void *>(nativeFinishInitialization)
                                == dlsym(RTLD_DEFAULT,
                                         "_ZN18Nickel3Application20finishInitializationEv") },
                      { "native_initialized", nativeInitialized },
                      { "application_available", bool(qApp) } }));
#ifdef KOBALT_READER_TEMPORARY
    if (!armFlag(KOBALT_CONFIG_DIR "/uninstall-now",
                 "Temporary reader: remove on the next Nickel start.\n")) {
        kobalt::diagnostic("removal-arm-failed", {}, kobalt::DiagnosticSeverity::Error);
        reportStartupFailure(true);
        nh_log("reader: cannot arm removal; disabling library");
        nh_delete_file("/usr/local/Kobo/libkobalt.so.failsafe");
        return 0;
    }
#endif
    if (!enabled()) {
        kobalt::diagnostic("disabled");
        return 0;
    }
    if (!firmwareSupported()) {
        kobalt::diagnostic("firmware-rejected", {}, kobalt::DiagnosticSeverity::Warning);
        reportStartupFailure();
        return 0;
    }
    prerenderManager = kobalt::symbol<decltype(prerenderManager)>(
            "_ZN26IPrerenderToPersistManager8instanceEv");
    stopPrerendering = kobalt::symbol<decltype(stopPrerendering)>(
            "_ZThn8_N25PrerenderToPersistManager16stopPrerenderingEv");
    if (!kobalt::NativeOpening::available() || !kobalt::NativePublication::available()
        || !kobalt::NativeProgress::available() || !kobalt::NativeLifecycle::powerAvailable()
        || !prerenderManager || !stopPrerendering) {
        kobalt::diagnostic("native-api-unavailable", {}, kobalt::DiagnosticSeverity::Warning);
        reportStartupFailure();
        return 0;
    }
    kobalt::nickel::redirectUsbDialog();
#ifdef KOBALT_READER_HARDWARE
    if (!supportedFirmware()) {
        kobalt::diagnostic("hardware-rejected", {}, kobalt::DiagnosticSeverity::Warning);
        reportStartupFailure();
        environment().reportSession(
                { { "status", "stock" },
                  { "reason", "Requires firmware 5.18 or later 5.x, or 6.x" } });
        return 0;
    }
#  ifdef KOBALT_READER_TEMPORARY
    kobalt::diagnostic("installation", { { "temporary", true } });
#  else
    kobalt::diagnostic("installation", { { "temporary", false } });
#  endif
#endif
    kobalt::installDisplayFormatHook();
    // Only on supported firmware: keep wallpapers and PNGs in Kobalt's folder
    // out of My Books.
    if (!kobalt::nickel::excludeKobaltFolder())
        kobalt::diagnostic("sync-exclusion-failed", {}, kobalt::DiagnosticSeverity::Warning);
    kobalt::initializeNativeTileCoverProbe();
    // Choose once before any book opens. Cached pages keep their image pixels
    // even when the user toggles system grayscale on a colour panel.
    const auto panel = kobalt::pageAnimationPanel();
    if (panel != kobalt::AnimationPanel::None)
        kobalt::imageDithering = panel == kobalt::AnimationPanel::Color
                ? kobalt::ImageDithering::Color
                : kobalt::ImageDithering::Monochrome;
    if (kobalt::colorKoboPanel(qgetenv("PRODUCT"), kobalt::framebufferDriver())) {
        if (installSystemGrayscale())
            environment().setSystemGrayscale = setSystemGrayscale;
        else
            kobalt::diagnostic("grayscale-unavailable", {}, kobalt::DiagnosticSeverity::Warning);
    }
    auto *startup = new Startup(qApp);
    beginOpening = [startup](const void *volume, const void *context,
                             kobalt::LibraryOpening opening) {
        return startup->open(volume, context, opening);
    };
    nativeInitializationFinished = [startup] {
        kobalt::qt::later(0, startup, [startup] { startup->attempt(false); });
    };
    const auto &providers = kobalt::native::loadBookProviders(QStringLiteral(KOBALT_CONFIG_DIR));
    kobalt::configureBookMenu([] { return readerAvailable() && bool(beginOpening); },
                              alternativeEnabled, providers);
    environment().assetsChanged = updatePrerendering;
    startup->start();
#ifdef KOBALT_PACKAGE_READER
    // The bootstrap can now leave recovery to the core, even if the reader
    // package fails its separate startup check.
    coreInitialized = true;
#endif
    kobalt::diagnostic("startup-listening");
    installBluetoothVetoHook();
    return 0;
}
} // namespace

namespace kobalt::nickel_qt6 {
int initializeReader()
{
    return initialize();
}
#ifdef KOBALT_READER_HARDWARE
bool uninstallReader()
{
    return uninstall();
}
#endif
} // namespace kobalt::nickel_qt6
