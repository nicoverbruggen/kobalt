#include "uninstall_marker.h"
#include "support/qt_compat.h"
#include "native_symbol.h"
#include "native_lifecycle.h"
#include "screensaver_compatibility.h"
#include "reader_environment.h"
#include "engine/engine_activity.h"
#include "storage/profile_database.h"
#include "storage/sleep_snapshot.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "standby_input.h"
#include <QPointer>
#include <QCoreApplication>
#include <QEvent>
#include <QTimer>
#include <dlfcn.h>
#include <memory>
#include <atomic>
#include <utility>
#include <QFile>
#include "support/strings.h"
#include <cerrno>
#include <sys/stat.h>
#ifndef KOBALT_READER_HARDWARE
#  include <QApplication>
#  include <QWidget>
#  include <QWindow>
#  include <QKeyEvent>
#  include "lifecycle_test.h"
#  include <QFile>
#  include <QJsonDocument>
#  include <QSaveFile>
#endif

namespace kobalt {
namespace {
QPointer<NativeLifecycle> active;
std::atomic_bool sessionStorageAvailable{ true };
std::atomic<quint64> stockGeneration{ 1 };

StockStorageHandoff &stockHandoff()
{
    static StockStorageHandoff handoff;
    return handoff;
}

struct PowerApi
{
    const void *(*manager)() =
            symbol<decltype(manager)>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
    bool (*sleeping)(const void *) =
            symbol<decltype(sleeping)>("_ZNK22N3PowerWorkflowManager8sleepingEv");
    bool (*visible)(const void *) =
            symbol<decltype(visible)>("_ZNK22N3PowerWorkflowManager16sleepViewVisibleEv");
    bool (*pin)(const void *) =
            symbol<decltype(pin)>("_ZNK22N3PowerWorkflowManager25pinCodeInputDialogVisibleEv");

    bool available() const { return manager && sleeping && visible && pin; }
};

const PowerApi &powerApi()
{
    static const PowerApi value;
    return value;
}

bool nativeSleeping()
{
    const auto &api = powerApi();
    if (!api.available())
        return true;
    const auto *power = api.manager();
    return power && (api.sleeping(power) || api.visible(power) || api.pin(power));
}
} // namespace

bool NativeLifecycle::powerAvailable()
{
    return powerApi().available();
}

bool NativeLifecycle::deviceSleeping()
{
    const auto &api = powerApi();
    const auto *power = api.available() ? api.manager() : nullptr;
    return power && api.sleeping(power);
}

bool NativeLifecycle::pinScreenActive()
{
    const auto &api = powerApi();
    const auto *power = api.available() ? api.manager() : nullptr;
    return power && !api.sleeping(power) && api.pin(power);
}

bool NativeLifecycle::suspended()
{
    static const auto manager =
            symbol<const void *(*)()>("_ZN19PlugWorkflowManager14sharedInstanceEv");
    static const auto visible =
            symbol<bool (*)(const void *)>("_ZN19PlugWorkflowManager20pluggedInViewVisibleEv");
    return (manager && visible && visible(manager())) || nativeSleeping();
}

void StockStorageHandoff::begin(State next)
{
    // Native workflow and gadget hooks can call each other. Only the first
    // handoff drains work using stock storage and the stock opening's queued invalidation.
    if (state == State::Available) {
        sessionStorageAvailable.store(false);
        ++stockGeneration;
        nickel::dictionaryScan().cancel();
        if (next != State::Shutdown) {
            mainthread::AllowBlocking allow("host checkpoint");
            storage::blockPreviewWork(true);
            nickel::ReaderEnvironment::finishStockStorageWork();
            storage::finishSleepSnapshotWork();
        }
    }
    if (state != State::Shutdown && (state == State::Available || next != State::Preparing))
        state = next;
    if (state != State::Exported || usb)
        return;
    const auto manager = symbol<QObject *(*)()>("_ZN19PlugWorkflowManager14sharedInstanceEv");
    usb = manager ? manager() : nullptr;
    if (usb) {
        connect(usb.data(), SIGNAL(aboutToUnplug()), this, SLOT(unplugging()),
                Qt::DirectConnection);
        connect(usb.data(), SIGNAL(doneProcessing()), this, SLOT(processingDone()),
                Qt::DirectConnection);
    }
}

void StockStorageHandoff::cancel()
{
    if (state == State::Preparing) {
        state = State::Available;
        storage::blockPreviewWork(false);
        sessionStorageAvailable.store(true);
    }
}

void StockStorageHandoff::unplugging()
{
    if (state == State::Exported)
        state = State::Remounting;
}

void StockStorageHandoff::processingDone()
{
    if (state == State::Remounting) {
        state = State::Available;
        storage::blockPreviewWork(false);
        sessionStorageAvailable.store(true);
    }
}

bool NativeLifecycle::stockStorageBlocked()
{
    return stockHandoff().blocked();
}

bool NativeLifecycle::onboardSettingsAvailable()
{
    return active && !active->storageBlocked() && !active->shuttingDown() && !active->removalPending
            && nativeSessionSaveAllowed();
}

quint64 NativeLifecycle::stockStorageGeneration()
{
    return sessionStorageAvailable.load() ? stockGeneration.load() : 0;
}

bool NativeLifecycle::nativeSessionSaveAllowed()
{
    return sessionStorageAvailable.load();
}

bool NativeLifecycle::nativeProgressSaveAllowed()
{
    if (!nativeSessionSaveAllowed())
        return false;
    // A held shutdown owns storage until its save ends or its deadline passes.
    // A visible sleep screen or PIN must not prevent that final write.
    if (active && active->shuttingDown())
        return !active->storageBlocked();
    return !suspended() || usbSaveAllowed() || sleepSaveAllowed();
}

bool NativeLifecycle::usbSaveAllowed()
{
    // The USB prompt can cover the reader before storage is exported. Only the
    // held save permits this write; sleep and PIN still block it.
    return active && active->usbPending && !active->storageReady && !active->exported
            && !active->poweringOff && !nativeSleeping();
}

bool NativeLifecycle::sleepSaveAllowed()
{
    return active && active->savingBeforeSleep && !active->storageBlocked()
            && !active->shuttingDown();
}

void (*nativeHideSleepView)(void *);

extern "C" __attribute__((visibility("default"))) void kobalt_hide_sleep_view(void *manager)
{
    const auto lifecycle = active;
    const bool holding = lifecycle && lifecycle->blocked() && !lifecycle->storageBlocked()
            && !lifecycle->shuttingDown() && !lifecycle->draining && lifecycle->beforeWake;
    if (holding)
        lifecycle->beforeWake();
    nativeHideSleepView(manager);
    // Nickel can refuse to remove the sleep view. Do not leave its window
    // frozen while a lock screen still needs to accept input or repaint.
    const auto visible =
            symbol<bool (*)(const void *)>("_ZNK22N3PowerWorkflowManager16sleepViewVisibleEv");
    const auto pin = symbol<bool (*)(const void *)>(
            "_ZNK22N3PowerWorkflowManager25pinCodeInputDialogVisibleEv");
    if (holding && lifecycle && lifecycle == active
        && (!visible || !pin || visible(manager) || pin(manager)) && lifecycle->cancelWake)
        lifecycle->cancelWake();
}

void (*nativeShowSleepView)(void *);

extern "C" __attribute__((visibility("default"))) void kobalt_show_sleep_view(void *manager)
{
#ifndef KOBALT_READER_HARDWARE
    if (active) {
        // The reader is its own window, or a page of Nickel's window.
        bool covered = false;
        for (auto *top : QApplication::topLevelWidgets()) {
            const auto *reader = top->objectName() == "readerWindow"
                    ? top
                    : top->findChild<QWidget *>("readerWindow");
            covered = covered || (reader && reader->isVisible());
        }
        active->testSleepCovered = covered;
    }
#endif
    nativeShowSleepView(manager);
#ifndef KOBALT_READER_HARDWARE
    if (active) {
        const auto visible =
                symbol<bool (*)(const void *)>("_ZNK22N3PowerWorkflowManager16sleepViewVisibleEv");
        active->testSleepViewReady = visible && visible(manager);
    }
#endif
    NativeLifecycle::finishSleepView();
}

void NativeLifecycle::finishSleepView()
{
    if (active)
        active->checkSleepView("hook");
}

void NativeLifecycle::checkSleepView(const char *source)
{
    if ((asleep && !sleepHandoffPending) || savingBeforeSleep || storageBlocked() || shuttingDown()
        || removalPending)
        return;
    const auto &api = powerApi();
    const auto *power = api.available() ? api.manager() : nullptr;
    const bool visible = power && api.visible(power);
    const bool pin = power && api.pin(power);
    if (!asleep) {
        if (visible && !pin) {
            sleepStartedFromView = true;
            // The save can process events. Check the view again after it returns.
            beginSleep(source);
        }
        return;
    }
    const bool ready = visible && !pin && bool(sleepViewReady);
    if (ready) {
        // Claim this transition before painting. Child show events and a
        // second hook call must not repeat the handoff.
        sleepHandoffPending = false;
        sleepViewCheck.stop();
        sleepViewReady();
    }
    diagnostic(ready ? "sleep-view-handoff" : "sleep-view-unavailable",
               qt::object({ { "source", QString::fromLatin1(source) },
                            { "visible", visible },
                            { "pin", pin },
                            { "sleeping", power && api.sleeping(power) } }),
               false);
}

void NativeLifecycle::queueSleepViewCheck()
{
    if ((!asleep || sleepHandoffPending) && !sleepViewCheck.isActive())
        sleepViewCheck.start(0);
}

bool NativeLifecycle::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::Show && object->inherits("AbstractPowerView"))
        queueSleepViewCheck();
    // PIN and USB views vary by firmware. Recheck after the hide stack
    // unwinds, even when Nickel sends no second resume signal.
    if (event->type() == QEvent::Hide && wakeChecks && wakeRetry.isActive()
        && wakeRetry.interval() != 0)
        wakeRetry.start(0);
    return false;
}

bool (*nativeCanSuspend)(void *);
void (*nativeSuspendDevice)(void *, const QString &);
void (*nativeSuspendDeviceWithAlarm)(void *, const QString &);

extern "C" __attribute__((visibility("default"))) void
kobalt_suspend_device(void *manager, const QString &wakeupCount)
{
    StandbyInputScope input(NativeLifecycle::protectStandbyInput(), wakeupCount);
    DiagnosticOperation operation("nickel-suspend-device");
    nativeSuspendDevice(manager, wakeupCount);
}

extern "C" __attribute__((visibility("default"))) void
kobalt_suspend_device_with_alarm(void *manager, const QString &wakeupCount)
{
    StandbyInputScope input(NativeLifecycle::protectStandbyInput(), wakeupCount);
    DiagnosticOperation operation("nickel-suspend-device-with-alarm");
    nativeSuspendDeviceWithAlarm(manager, wakeupCount);
}

void (*nativeUsbConnect)(void *);
void (*nativeUsbWorkflow)(void *);
void (*nativeAboutUsbConnect)(void *);
void (*nativePowerOff)(void *, bool);
void (*nativeReboot)(void *);

extern "C" __attribute__((visibility("default"))) void kobalt_power_off(void *manager,
                                                                        bool batteryLow)
{
    const auto mode = batteryLow ? NativeLifecycle::Shutdown::BatteryLow
                                 : NativeLifecycle::Shutdown::PowerOff;
    if (!NativeLifecycle::interceptShutdown(static_cast<QObject *>(manager), mode))
        nativePowerOff(manager, batteryLow);
}

extern "C" __attribute__((visibility("default"))) void kobalt_reboot(void *manager)
{
    if (!NativeLifecycle::interceptShutdown(static_cast<QObject *>(manager),
                                            NativeLifecycle::Shutdown::Reboot))
        nativeReboot(manager);
}

extern "C" __attribute__((visibility("default"))) void kobalt_usb_workflow(void *manager)
{
    if (!NativeLifecycle::interceptUsbWorkflow(static_cast<QObject *>(manager))) {
        nativeUsbWorkflow(manager);
    }
}

extern "C" __attribute__((visibility("default"))) void kobalt_usb_about_to_connect(void *manager)
{
    NativeLifecycle::beginUsb();
    nativeAboutUsbConnect(manager);
}

extern "C" __attribute__((visibility("default"))) bool kobalt_can_suspend(void *manager)
{
    StandbyCheck check;
    const bool allowed = check.run(nativeCanSuspend, manager);
    return NativeLifecycle::canSuspend(allowed, &check);
}

extern "C" __attribute__((visibility("default"))) void kobalt_usb_connect(void *manager)
{
    if (!NativeLifecycle::interceptUsb(static_cast<QObject *>(manager)))
        nativeUsbConnect(manager);
}

NativeLifecycle::NativeLifecycle(QObject *parent) : QObject(parent)
{
    sleepViewCheck.setSingleShot(true);
    connect(&sleepViewCheck, &QTimer::timeout, this, [this] { checkSleepView("fallback"); });
    wakeRetry.setSingleShot(true);
    connect(&wakeRetry, &QTimer::timeout, this, &NativeLifecycle::finishWake);
    const auto power = symbol<QObject *(*)()>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
    const auto usb = symbol<QObject *(*)()>("_ZN19PlugWorkflowManager14sharedInstanceEv");
    if (!power || !usb || !nativeUsbWorkflow || !nativeCanSuspend || !nativeUsbConnect
        || !nativeAboutUsbConnect || !nativeShowSleepView || !nativeHideSleepView || !nativePowerOff
        || !nativeReboot)
        return;
    if (!connectScreensaverPowerOff())
        return;
    const auto a = connect(power(), SIGNAL(aboutToSleep()), this, SLOT(aboutToSleep()),
                           Qt::DirectConnection);
    // Nickel can defer resumedFromSleep until the frontlight fade finishes.
    // Start earlier; finishWake still waits for the sleep, PIN and USB views.
    const auto resuming = connect(power(), SIGNAL(resumingFromSleep()), this, SLOT(resumed()),
                                  Qt::DirectConnection);
    const auto b = connect(power(), SIGNAL(resumedFromSleep()), this, SLOT(resumeCompleted()),
                           Qt::DirectConnection);
    const auto c = connect(usb(), SIGNAL(doneProcessing()), this, SLOT(processingDone()),
                           Qt::DirectConnection);
    const auto d =
            connect(usb(), SIGNAL(aboutToUnplug()), this, SLOT(unplugging()), Qt::DirectConnection);
    const auto plugManager = symbol<QObject *(*)()>("_ZN11PlugManager14sharedInstanceEv");
    if (plugManager) {
        connect(plugManager(), SIGNAL(plugged()), this, SLOT(usbPlugged()), Qt::DirectConnection);
    }
    // Standby while a reading page stays visible is separate from the sleep
    // screen workflow. Observe the native signals without requesting a wakeup.
    const auto standby = symbol<QObject *(*)()>("_ZN12PowerManager14sharedInstanceEv");
    if (standby && standby()) {
        const auto entering = connect(standby(), SIGNAL(aboutToSuspend(PermissionRequest *)), this,
                                      SLOT(standbyRequested()), Qt::DirectConnection);
        const auto leaving = connect(standby(), SIGNAL(resumed()), this, SLOT(standbyResumed()));
        if (diagnosticsActive())
            diagnostic("power-observer",
                       { { "standby_request", bool(entering) },
                         { "standby_resume", bool(leaving) },
                         { "suspend_call", bool(nativeSuspendDevice) },
                         { "alarm_suspend_call", bool(nativeSuspendDeviceWithAlarm) },
                         { "kernel_input_guard",
                           bool(nativePowerStringToFile
                                && (nativeSuspendDevice || nativeSuspendDeviceWithAlarm)) } },
                       false);
    }
    connected_ = a && resuming && b && c && d;
    if (connected_) {
        active = this;
        if (!stockStorageBlocked())
            sessionStorageAvailable.store(true);
        QCoreApplication::instance()->installEventFilter(this);
        asleep = nativeSleeping();
        engineActivity().pause(asleep);
    }
#ifndef KOBALT_READER_HARDWARE
    auto *testTimer = new QTimer(this);
    connect(testTimer, &QTimer::timeout, this, &NativeLifecycle::testCommand);
    testTimer->start(100);
#endif
}

void NativeLifecycle::standbyRequested()
{
    observeStandbyRequest();
    if (diagnosticsActive())
        diagnostic("standby-request", {}, false);
}

void NativeLifecycle::standbyResumed()
{
    if (diagnosticsActive())
        diagnostic("standby-resumed", {}, false);
    if (!blocked() && afterStandby)
        afterStandby();
}

void NativeLifecycle::usbPlugged()
{
    // Nickel's signal can be called directly inside its library, bypassing a
    // PLT hook. Wait until its slots have created the confirmation dialog.
    qt::later(0, this, [this] {
        if (usbPrompt && !storageBlocked() && !poweringOff) {
            usbPrompt();
        }
    });
}

void NativeLifecycle::aboutToSleep()
{
    if (!sleepStartedFromView)
        beginSleep("signal");
}

void NativeLifecycle::powerEvent(const char *event, QJsonObject fields)
{
    if (batterySnapshot)
        batterySnapshot(fields);
    if (batteryWriteStats)
        batteryWriteStats(fields);
    diagnostic(event, fields);
}

void NativeLifecycle::recordRadioState(const char *phase)
{
    if (radioSnapshot) {
        QJsonObject radios;
        radios["phase"] = QString::fromLatin1(phase);
        radioSnapshot(radios);
        diagnostic("sleep-radio-state", radios);
    }
}

void NativeLifecycle::beginSleep(const char *source)
{
    const bool starting = !measuringSleep;
    if (starting) {
        sleepStart = SleepEvidence::snapshot();
        sleepRefusals = {};
        measuringSleep = true;
    }
    wakeRetry.stop();
    wakeChecks = 0;
    asleep = true;
    sleepHandoffPending = true;
    engineActivity().pause(!draining && !storageBlocked());
    powerEvent("sleep-start", qt::object({ { "source", QString::fromLatin1(source) } }));
    savingBeforeSleep = true;
    if (sleep) {
        sleep();
    }
    savingBeforeSleep = false;
    // The reader starts its final upload in the sleep callback.
    if (starting)
        recordRadioState("sleep");
    // Older NickelHook users can replace our showSleepView hook without
    // chaining it. Check once after Nickel and the add-on finish their stack.
    // A later power-view Show event schedules another check, without polling.
    if (sleepHandoffPending)
        queueSleepViewCheck();
}

void NativeLifecycle::resumed()
{
    sleepStartedFromView = false;
    sleepHandoffPending = false;
    sleepViewCheck.stop();
    // The completed signal can arrive after the reader is already awake.
    if (!asleep) {
        return;
    }
    // Leave Nickel's resume stack before restoring the reader.
    wakeRetry.start(0);
}

void NativeLifecycle::resumeCompleted()
{
    // The frontlight fade from the previous wake can finish during a new sleep.
    if (!deviceSleeping())
        resumed();
}

void NativeLifecycle::finishWake()
{
    if (poweringOff || removalPending) {
        return;
    }
    const auto &api = powerApi();
    const auto *power = api.available() ? api.manager() : nullptr;
    if (!power || api.sleeping(power)) {
        return;
    }
    if (suspended()) {
        // Sleep, PIN and USB views can outlast their native transition signal.
        // Retry only while awake; another sleep signal cancels the timer.
        wakeRetry.start(++wakeChecks <= 10 ? 25 : 250);
        return;
    }
    if (wakeChecks) {
        diagnostic("wake-retries", { { "checks", wakeChecks } }, false);
        wakeChecks = 0;
    }
    asleep = false;
    if (auto restart = std::exchange(packageRestart, {})) {
        restart();
        if (removalPending)
            return;
    }
    if (storageBlocked()) {
        return;
    }
    engineActivity().pause(false);
    // USB cancellation also resumes the reader, even without a sleep signal.
    if (measuringSleep) {
        const auto end = SleepEvidence::snapshot();
        powerEvent("sleep-end", {});
        recordRadioState("wake");
        auto summary = end.since(sleepStart);
        const auto reasons = sleepRefusals.fields();
        if (!reasons.isEmpty())
            summary["refusal_reasons"] = reasons;
        diagnostic("sleep-summary", summary);
        measuringSleep = false;
    } else {
        powerEvent("reader-resumed", {});
    }
    if (wake) {
        wake();
    }
}

bool NativeLifecycle::protectStandbyInput()
{
    return active && !active->blocked() && active->readerInputActive && active->readerInputActive();
}

namespace {
bool awakeHeld = false;
} // namespace

void NativeLifecycle::holdAwake(bool hold)
{
    awakeHeld = hold;
}

const char *NativeLifecycle::standbyBlocker()
{
    if (awakeHeld)
        return "scenario";
    if (storage::sleepSnapshotWorkPending())
        return "sleep-snapshot";
    // Only a visible, unblocked reader refuses for touch, so the sleep
    // screen and stock Nickel screens keep their standby. See
    // standbyTouchQuiet for why Nickel must not start standby during touch.
    if (protectStandbyInput() && !standbyTouchQuiet())
        return "recent-touch";
    // Active storage work must finish before standby. Only low battery
    // requests a new reading save here; ordinary activity can stay in memory.
    // An opening book also keeps the device awake between its engine jobs.
    if (!active)
        return nullptr;
    if (active->savingBeforeSleep)
        return "sleep-save";
    if (active->sleepViewCheck.isActive())
        return "sleep-view";
    if (active->usbPending)
        return "usb";
    if (active->poweringOff)
        return "shutdown";
    if (!engineActivity().quiescent())
        return "engine";
    const bool opening = active->openingWorkPending && active->openingWorkPending();
    if (opening || active->draining) {
        // A cancelled opening or a revoked reader can wait for Retry until unlock.
        // Every other drain must finish before standby.
        if (!active->draining || !active->asleep || active->storageBlocked()
            || active->removalPending || !active->readerSaveParked || !active->readerSaveParked()
            || !deviceSleeping())
            return opening ? "book-opening" : "storage-drain";
    }
    if (active->sleepWorkBlocker) {
        if (const char *reason = active->sleepWorkBlocker())
            return reason;
    }
    return active->beforeStandby ? active->beforeStandby() : nullptr;
}

bool NativeLifecycle::canSuspend(bool nickelAllows, const StandbyCheck *check)
{
    // Nickel decides first. Preparing Kobalt for standby can queue a save.
    const char *reason = nickelAllows ? standbyBlocker() : "nickel";
    if (reason) {
        recordStandbyRefusal(!nickelAllows);
        if (active && active->measuringSleep) {
            auto &reasons = active->sleepRefusals;
            if (nickelAllows || !check)
                reasons.add(reason);
            else if (!check->managers[0])
                reasons.add(check->requested ? "unknown-manager" : "no-request-observed");
            else
                for (auto *manager : check->managers) {
                    if (!manager)
                        break;
                    reasons.add(manager);
                }
        }
    }
    static const char *previous = nullptr;
    static quint64 attempts = 0;
    if (!diagnosticsActive()) {
        previous = nullptr;
        attempts = 0;
    } else if (reason && previous && qstrcmp(reason, previous) == 0) {
        ++attempts;
    } else {
        if (previous)
            diagnostic("standby-refusal-end",
                       { { "reason", QString::fromLatin1(previous) },
                         { "attempts", QString::number(attempts) } },
                       false);
        previous = reason;
        attempts = reason ? 1 : 0;
        if (reason) {
            QJsonObject fields = qt::object({ { "reason", QString::fromLatin1(reason) } });
            if (qstrcmp(reason, "recent-touch") == 0)
                fields["touch_age_ms"] = double(standbyTouchAge());
            diagnostic("standby-refused", fields, false);
        }
    }
    return !reason;
}

bool NativeLifecycle::interceptShutdown(QObject *manager, Shutdown mode)
{
    if (!active || !active->prepareShutdown || stockStorageBlocked()) {
        sessionStorageAvailable.store(false);
        storage::blockProfile();
        stockHandoff().begin(StockStorageHandoff::State::Shutdown);
        return false;
    }
    // The first request owns the shutdown and its deadline.
    if (active->poweringOff)
        return true;
    // Take the power-off screen from the page before a notice covers it.
    if (mode != Shutdown::Reboot && !active->storageBlocked() && active->preparePowerScreen)
        active->preparePowerScreen(mode);
    active->poweringOff = true;
    nickel::dictionaryScan().cancel();
    // USB export has already released the book. Do not touch exported storage.
    if (active->exported) {
        sessionStorageAvailable.store(false);
        storage::blockProfile();
        return false;
    }
    ++active->generation;
    active->usbPending = false;
    active->pendingGadget.clear();
    active->pendingWorkflow.clear();
    engineActivity().pause(false);
    active->powerEvent("shutdown-save-start",
                       qt::object({ { "reboot", mode == Shutdown::Reboot },
                                    { "battery_low", mode == Shutdown::BatteryLow } }));
    QPointer<QObject> guard(manager);
    const auto lifecycle = active;
    const auto request = active->generation;
    auto *deadline = new QTimer(lifecycle);
    deadline->setObjectName("shutdownSaveDeadline");
    deadline->setSingleShot(true);
    deadline->setTimerType(Qt::PreciseTimer);
    // Callback copies share one handoff. Consume it before calling Nickel,
    // whose shutdown path can reenter this hook while the manager still lives.
    const auto handedOff = std::make_shared<std::atomic_bool>(false);
    const auto handOff = [guard, lifecycle, mode, handedOff, request,
                          timer = QPointer<QTimer>(deadline)](bool late) {
        if (!guard || !lifecycle || lifecycle != active || request != lifecycle->generation
            || handedOff->exchange(true))
            return;
        if (timer)
            timer->deleteLater();
        sessionStorageAvailable.store(false);
        if (late) {
            // A write can still be running. Waiting for it could keep the
            // device on indefinitely, so only refuse new transactions.
            diagnostic("shutdown-save-deadline", {}, DiagnosticSeverity::Warning);
            storage::blockProfile();
        } else {
            QJsonObject fields;
            if (lifecycle->batteryWriteStats)
                lifecycle->batteryWriteStats(fields);
            diagnostic("shutdown-save-complete", fields);
        }
        // The event log is written on its own thread. Let it finish the last
        // events, briefly, before Nickel freezes its threads.
        flushDiagnostics(1000);
        if (mode == Shutdown::Reboot)
            nativeReboot(guard.data());
        else
            nativePowerOff(guard.data(), mode == Shutdown::BatteryLow);
    };
    QObject::connect(deadline, &QTimer::timeout, deadline, [handOff] { handOff(true); });
    deadline->start(shutdownSaveMilliseconds);
    active->prepareShutdown(mode, [handOff, handedOff, save = active->saveBatteryHistory] {
        storage::afterSleepSnapshotWork([handOff, handedOff, save] {
            if (*handedOff)
                return;
            // Every reader write has ended. Close the profile on the writer,
            // after any other waiting write, so Nickel finds no open file. The
            // main thread does not wait: the deadline still applies.
            sessionStorageAvailable.store(false);
            storage::closeProfileLater([handOff, handedOff, save] {
                if (save && !*handedOff)
                    save(*handedOff);
                // The lifecycle can be destroyed while the writer finishes.
                // Check its guard in handOff on the GUI thread.
                qt::invoke(
                        QCoreApplication::instance(), [handOff] { handOff(false); },
                        Qt::QueuedConnection);
            });
        });
    });
    return true;
}

void NativeLifecycle::drainForUsb(quint64 request, std::function<void()> handoff)
{
    const QPointer<NativeLifecycle> guard(this);
    auto prepared = [guard, request, handoff] {
        storage::afterSleepSnapshotWork([guard, request, handoff] {
            if (!guard || request != guard->generation || !guard->usbPending || guard->storageReady)
                return;
            sessionStorageAvailable.store(false);
            // The update worker can still own an open archive or be rotating releases.
            // Revoke its permit first, then drain off the GUI thread before Nickel exports.
            nickel::ReaderEnvironment::afterStockStorageWork(handoff);
        });
    };
    if (!stopTransfer)
        return prepareUsb(std::move(prepared));
    stopTransfer([guard, request, prepared] {
        // Unplug or shutdown can retire this request while files are closing.
        if (guard && request == guard->generation && guard->usbPending && !guard->storageReady
            && !guard->poweringOff)
            guard->prepareUsb(prepared);
    });
}

bool NativeLifecycle::interceptUsbWorkflow(QObject *manager)
{
    if (!active || !active->prepareUsb || stockStorageBlocked()) {
        stockHandoff().begin(StockStorageHandoff::State::Preparing);
        return false;
    }
    // Nickel can take a new connection while it still imports after the last one.
    // Storage is still released, so its own workflow can run at once.
    if (active->exported && active->remounting && !active->poweringOff)
        return false;
    if (active->storageBlocked() || active->poweringOff || active->removalPending
        || active->pendingWorkflow) {
        return true;
    }
    const auto directory = QString::fromLatin1(nickel::configDir);
    active->usbRemoval.begin(
            QFile::exists(directory + QStringLiteral("/.initialized")),
            QFile::exists(directory + QStringLiteral("/" KOBALT_UNINSTALL_MARKER)));
    auto guard = active;
    const auto request = ++active->generation;
    active->pendingWorkflow = manager;
    active->usbPending = true;
    // The reader saves for a bounded time first. The handoff closes and
    // blocks the profile once its running writes have ended.
    storage::blockSleepSnapshotWork(true);
    storage::blockPreviewWork(true);
    active->storageReady = false;
    engineActivity().pause(false);
    diagnostic("usb-release-start");
    const auto handoff = [guard, request] {
        if (!guard || request != guard->generation || !guard->usbPending || guard->storageReady
            || !guard->pendingWorkflow) {
            return;
        }
        // Only a current USB request may close the profile. The reader drain can
        // finish after disconnect has cancelled it and reopened the profile.
        storage::closeProfile(true);
        guard->storageReady = true;
        diagnostic("usb-release-complete");
        if (guard->storageReleased)
            guard->storageReleased();
        if (!guard || request != guard->generation || !guard->pendingWorkflow)
            return;
        auto *manager = guard->pendingWorkflow.data();
        guard->pendingWorkflow.clear();
        // Resume the whole caller, not just its aboutToConnect signal. Nickel
        // can now clear its views and databases after releasing our files.
        nativeUsbWorkflow(manager);
    };
    active->drainForUsb(request, handoff);
    return true;
}

void NativeLifecycle::beginUsb()
{
    if (!active || !active->prepareUsb || stockStorageBlocked()) {
        stockHandoff().begin(StockStorageHandoff::State::Preparing);
        return;
    }
    if (active->storageBlocked() || active->poweringOff)
        return;
    const auto directory = QString::fromLatin1(nickel::configDir);
    active->usbRemoval.begin(
            QFile::exists(directory + QStringLiteral("/.initialized")),
            QFile::exists(directory + QStringLiteral("/" KOBALT_UNINSTALL_MARKER)));
    auto guard = active;
    const auto request = ++active->generation;
    active->usbPending = true;
    // The reader saves for a bounded time first. The handoff closes and
    // blocks the profile once its running writes have ended.
    storage::blockSleepSnapshotWork(true);
    storage::blockPreviewWork(true);
    active->storageReady = false;
    engineActivity().pause(false);
    diagnostic("usb-release-start");
    const auto handoff = [guard, request] {
        if (!guard || request != guard->generation || !guard->usbPending || guard->storageReady)
            return;
        storage::closeProfile(true);
        diagnostic("usb-release-complete");
        guard->storageReady = true;
        if (guard->storageReleased)
            guard->storageReleased();
        if (guard && request == guard->generation)
            guard->finishUsb();
    };
    active->drainForUsb(request, handoff);
}

bool NativeLifecycle::interceptUsb(QObject *manager)
{
    if (!active || !active->prepareUsb || stockStorageBlocked()) {
        stockHandoff().begin(StockStorageHandoff::State::Exported);
        return false;
    }
    if (active->exported && active->remounting && !active->poweringOff) {
        // The end of the first import must not reopen the profile now.
        active->remounting = false;
        return false;
    }
    if (active->exported || active->poweringOff)
        return true;
    beginUsb();
    active->pendingGadget = manager;
    active->finishUsb();
    return true;
}

void NativeLifecycle::finishUsb()
{
    if (!usbPending || !storageReady || pendingWorkflow || !pendingGadget)
        return;
    auto *manager = pendingGadget.data();
    pendingGadget.clear();
    usbPending = false;
    exported = true;
    diagnostic("usb-handoff");
    pauseDiagnostics(true);
#ifndef KOBALT_READER_HARDWARE
    if (testUsb) {
        ++testHandoffs;
        return;
    }
#endif
    nativeUsbConnect(manager);
}

void NativeLifecycle::unplugging()
{
    if (exported)
        remounting = true;
    else
        disconnected();
}

void NativeLifecycle::disconnected()
{
    if (stockStorageBlocked()) {
        stockHandoff().cancel();
        return;
    }
    if (!active || active->exported || active->poweringOff)
        return; // Wait for remount, or leave storage closed for shutdown.
    // USB ended before export. The profile may already have been released
    // while waiting for the gadget, so restore that lifecycle state too.
    const bool preparing = active->usbPending;
    const bool released = active->storageReady;
    if (!active->packageChanged)
        storage::reopenProfile();
    storage::blockSleepSnapshotWork(false);
    storage::blockPreviewWork(false);
    sessionStorageAvailable.store(true);
    // Without a USB request there is no late answer to refuse. A cable that is
    // only unplugged must not refuse the restart after an update.
    if (preparing || released)
        ++active->generation;
    active->usbPending = false;
    active->pendingGadget.clear();
    active->storageReady = false;
    active->pendingWorkflow.clear();
    if (released && !active->packageChanged && active->storageRestored)
        active->storageRestored();
    if (preparing && active->usbCancelled)
        active->usbCancelled();
    active->wakeRetry.start(0);
}

static bool importMatches(bool active);

bool NativeLifecycle::scanLibrary(std::function<void()> done, QObject *owner)
{
    const auto instance = symbol<QObject *(*)()>("_ZN19PlugWorkflowManager14sharedInstanceEv");
    const auto scan = symbol<void (*)(QObject *)>("_ZN19PlugWorkflowManager4syncEv");
    if (!connected_ || !instance || !scan)
        return false;
    // A missing startup completion must not block later transfers forever.
    // Keep even a slow migration until a transfer needs an idle scanner.
    if (scanOwner && !(owner && scanOwner == this && startupScan.hasExpired(30000)))
        return false;
    if (owner && (blocked() || importMatches(true)))
        return false;
    auto *manager = instance();
    if (!manager)
        return false;
    mainthread::blocking("native-library-scan");
    if (!owner)
        startupScan.start();
    scanOwner = owner ? owner : this;
    scanDone = std::move(done);
    scan(manager);
    return true;
}

static bool importMatches(bool active)
{
    static const auto instance =
            symbol<const void *(*)()>("_ZN15N3FSSyncManager14sharedInstanceEv");
    static const auto syncing = symbol<bool (*)(const void *)>("_ZNK13FSSyncManager9isSyncingEv");
    if (!instance || !syncing)
        return false;
    const auto *manager = instance();
    return manager && syncing(manager) == active;
}

bool NativeLifecycle::importIdle()
{
    return importMatches(false);
}

bool NativeLifecycle::shouldWaitForImport(qint64 elapsedSinceStartupMs)
{
    // Nickel may never end an import.
    return elapsedSinceStartupMs < 5 * 60 * 1000 && importMatches(true);
}

void NativeLifecycle::processingDone()
{
    auto completed = std::move(scanDone);
    scanDone = {};
    const bool current = !scanOwner.isNull();
    scanOwner.clear();
    if (current && completed)
        completed();
    // Ordinary library scans also emit this signal. Only a remount ends USB.
    if (poweringOff || !exported || !remounting)
        return;
    remounting = false;
    ++generation;
    usbPending = exported = storageReady = false;
    pendingGadget.clear();
    if (!packageChanged)
        storage::reopenProfile();
    storage::blockSleepSnapshotWork(false);
    storage::blockPreviewWork(false);
    sessionStorageAvailable.store(true);
    pauseDiagnostics(false);
    diagnostic("usb-storage-ready");
    if (restartAfterRemoval())
        return;
    if (!packageChanged && storageRestored)
        storageRestored();
    if (nativeSleeping()) {
        engineActivity().pause(true);
    }
    wakeRetry.start(0);
}

bool NativeLifecycle::restartAfterRemoval()
{
    // A read error must not look like an uninstall request. Nickel has already
    // remounted user storage and completed its USB processing at this point.
    struct stat marker;
    const int result = ::lstat(QFile::encodeName(QString::fromLatin1(nickel::configDir)
                                                 + QStringLiteral("/" KOBALT_UNINSTALL_MARKER))
                                       .constData(),
                               &marker);
    const bool missing = result != 0 && errno == ENOENT;
    return usbRemoval.finish(!missing) && requestRestart(strings::get("native_ui.removing_kobalt"));
}

void NativeLifecycle::holdChangedPackage()
{
    packageChanged = true;
    storage::blockProfile();
}

bool NativeLifecycle::permitCurrent(PackagePermit permit) const
{
    // An active reader handles USB itself. A full export and remount can leave
    // the stock storage generation unchanged while advancing the active one.
    return permit.stock && permit.stock == stockStorageGeneration() && permit.active == generation;
}

bool NativeLifecycle::canRestartPackage(PackagePermit permit) const
{
    return permitCurrent(permit) && !blocked() && !draining;
}

void NativeLifecycle::whenPackageCanRestart(PackagePermit permit, std::function<void(bool)> ready)
{
    const bool onlyAsleep = asleep && !storageBlocked() && !poweringOff && !removalPending;
    if (onlyAsleep && permitCurrent(permit)) {
        packageRestart = [this, permit, ready] { whenPackageCanRestart(permit, ready); };
        return;
    }
    ready(canRestartPackage(permit));
}

#ifdef KOBALT_PACKAGE_READER
// An install has already shown its progress window and rechecked storage on
// the worker. Never retry a stale request after USB has taken ownership.
bool NativeLifecycle::restartInstalledPackage(PackagePermit permit)
{
    if (!canRestartPackage(permit) || !nativeReboot
        || !QFile::exists(QStringLiteral("/usr/local/Kobo/imageformats/libkobalt.so")))
        return false;
    const auto manager = symbol<QObject *(*)()>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
    auto *power = manager ? manager() : nullptr;
    if (!power)
        return false;
    removalPending = true;
    kobalt_reboot(power);
    return true;
}

void NativeLifecycle::restartForPackageUpdate()
{
    // A reader trial can fail before it creates a coordinator. Let the core
    // finish its startup safeguard before rebooting into the restored core.
    static QTimer *retry = nullptr;
    if (retry)
        return;
    retry = new QTimer(qApp);
    const auto restart = [] {
        if (stockStorageBlocked() || (active && active->storageBlocked())
            || !QFile::exists(QStringLiteral("/usr/local/Kobo/imageformats/libkobalt.so")))
            return;
        const auto manager =
                symbol<QObject *(*)()>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
        auto *power = manager ? manager() : nullptr;
        if (!power || !nativeReboot)
            return;
        if (active) {
            if (active->requestRestart(strings::get("about.installing_update")))
                retry->stop();
        } else {
            retry->stop();
            kobalt_reboot(power);
        }
    };
    QObject::connect(retry, &QTimer::timeout, restart);
    retry->start(1000);
}
#endif

bool NativeLifecycle::restart(const QString &message)
{
    return active && active->requestRestart(message);
}

bool NativeLifecycle::requestRestart(const QString &message)
{
    if (removalPending)
        return false;
    const auto manager = symbol<QObject *(*)()>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
    auto *power = manager ? manager() : nullptr;
    if (!power || !nativeReboot)
        return false;
    removalPending = true;
    // Reboot does not depend on whether Nickel can display the message.
    // Leave the current processing stack and give the overlay time to paint.
    // The reboot hook blocks new saves before Nickel closes its databases.
    QPointer<QObject> guard(power);
    qt::later(3000, this, [this, guard] {
        if (guard)
            kobalt_reboot(guard.data());
        else {
            removalPending = false;
            resumed();
        }
    });
    if (message.isEmpty())
        return true;
    const auto window = symbol<void *(*)()>("_ZN20MainWindowController14sharedInstanceEv");
    const auto toast = symbol<void (*)(void *, const QString &, const QString &, int)>(
            "_ZN20MainWindowController5toastERK7QStringS2_i");
    if (window && toast) {
        // Nickel always starts a dismissal timer. Keep its native toast alive
        // through shutdown rather than letting it disappear at the reboot delay.
        if (auto *controller = window())
            toast(controller, message, strings::get("native_ui.restarting_device"), 10000);
    }
    return true;
}
#ifndef KOBALT_READER_HARDWARE
void NativeLifecycle::testCommand()
{
    QFile input("/instance/lifecycle-test.json");
    if (!input.open(QIODevice::ReadOnly))
        return;
    const auto command = QJsonDocument::fromJson(input.readAll()).object();
    input.close();
    input.remove();
    const auto action = command.value("action").toString();
    if (action == "native-power") {
        // The simulator's evdev power action releases any held touch first.
        // Enter Nickel directly to test sleeping during an active gesture.
        const auto manager = symbol<void *(*)()>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
        const auto toggle = symbol<void (*)(void *)>("_ZN22N3PowerWorkflowManager11toggleSleepEv");
        if (manager && toggle)
            toggle(manager());
    } else if (action == "native-power-off") {
        const auto manager =
                symbol<QObject *(*)()>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
        if (manager)
            QMetaObject::invokeMethod(manager(), "powerOff", Qt::DirectConnection,
                                      Q_ARG(bool, false));
    } else if (action == "native-reboot") {
        const auto manager =
                symbol<QObject *(*)()>("_ZN22N3PowerWorkflowManager14sharedInstanceEv");
        // reboot() is not a Qt slot. Enter the installed wrapper with the real
        // manager, then continue into Nickel's original implementation.
        if (manager)
            kobalt_reboot(manager());
    } else if (action == "page-button") {
        nickel::sendTestPageButton(command, blocked());
    } else if (action == "key") {
        // Any Qt key, as a Bluetooth keyboard or remote delivers it through
        // Qt's evdev keyboard handler and Nickel's keymaps.
        if (auto *target = QGuiApplication::focusWindow()) {
            const int key = command.value("key").toInt();
            QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
            QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &press);
            QCoreApplication::sendEvent(target, &release);
        }
    } else if (action == "usb" || action == "usb-unplug") {
        testUsb = true;
        const auto manager = symbol<QObject *(*)()>("_ZN11PlugManager14sharedInstanceEv");
        interceptUsb(manager());
        if (action == "usb-unplug")
            disconnected();
    } else if (action == "native-usb") {
        testUsb = true;
        const auto manager = symbol<QObject *(*)()>("_ZN19PlugWorkflowManager14sharedInstanceEv");
        QMetaObject::invokeMethod(manager(), "onCancelAndConnect", Qt::DirectConnection);
    } else if (action == "native-unplug") {
        const auto manager = symbol<QObject *(*)()>("_ZN19PlugWorkflowManager14sharedInstanceEv");
        QMetaObject::invokeMethod(manager(), "unplugged", Qt::DirectConnection);
    } else if (action == "unplug")
        disconnected();
    else if (action == "mounted") {
        unplugging();
        processingDone();
    } else if (action == "processing-done")
        processingDone();
    QSaveFile output("/instance/artifacts/lifecycle-test.json");
    if (!output.open(QIODevice::WriteOnly))
        return;
    output.write(QJsonDocument(kobalt::qt::object({ { "id", command.value("id") },
                                                    { "asleep", asleep },
                                                    { "usb_pending", usbPending },
                                                    { "exported", exported },
                                                    { "draining", draining },
                                                    { "powering_off", poweringOff },
                                                    { "quiescent", engineActivity().quiescent() },
                                                    { "suspend_allowed", !standbyBlocker() },
                                                    { "sleep_covered", testSleepCovered },
                                                    { "sleep_view_ready", testSleepViewReady },
                                                    { "handoffs", testHandoffs } }))
                         .toJson());
    output.commit();
}
#endif
} // namespace kobalt
