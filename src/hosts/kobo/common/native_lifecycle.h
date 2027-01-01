#pragma once
#include "usb_removal.h"
#include "standby_diagnostics.h"
#include <QObject>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <atomic>
#include <functional>

namespace kobalt {
extern void (*nativeShowSleepView)(void *);
extern void (*nativeHideSleepView)(void *);
extern bool (*nativeCanSuspend)(void *);
extern void (*nativeSuspendDevice)(void *, const QString &);
extern void (*nativeSuspendDeviceWithAlarm)(void *, const QString &);
extern void (*nativeUsbConnect)(void *);
extern void (*nativeUsbWorkflow)(void *);
extern void (*nativeAboutUsbConnect)(void *);
extern void (*nativePowerOff)(void *, bool);
extern void (*nativeReboot)(void *);

// Observes Nickel's USB completion even when no reader coordinator is installed.
class StockStorageHandoff final : public QObject
{
    Q_OBJECT
public:
    enum class State { Available, Preparing, Exported, Remounting, Shutdown };
    void begin(State state);
    void cancel();

    bool blocked() const { return state != State::Available; }

private slots:
    void unplugging();
    void processingDone();

private:
    State state = State::Available;
    QPointer<QObject> usb;
};

struct PackagePermit
{
    quint64 stock;
    quint64 active;
};

// Construct only after firmwareSupported() accepts Nickel. Nickel owns power and storage;
// this adapter prepares Kobalt before those native transitions continue.
class NativeLifecycle : public QObject
{
    Q_OBJECT
public:
    enum class Shutdown { PowerOff, BatteryLow, Reboot };
    explicit NativeLifecycle(QObject *parent);
    static bool powerAvailable();

    PackagePermit packagePermit() const { return { stockStorageGeneration(), generation }; }

    // A scenario can span sleep, but never a USB handoff, even after remount.
    bool canRunScenarios(PackagePermit permit) const
    {
        return !storageBlocked() && !shuttingDown() && permitCurrent(permit);
    }

    bool canRestartPackage(PackagePermit permit) const;
    // Reports whether the installed package may restart the device. During
    // sleep the answer waits for the wake.
    void whenPackageCanRestart(PackagePermit permit, std::function<void(bool)> ready);
    void holdChangedPackage();
#ifdef KOBALT_PACKAGE_READER
    static void restartForPackageUpdate();
    bool restartInstalledPackage(PackagePermit permit);
#endif
    bool requestRestart(const QString &message);
    // requestRestart on the running lifecycle, for callers that do not own it.
    static bool restart(const QString &message);
    static bool suspended();
    static bool deviceSleeping();
    // PIN entry can own native rotation while the reader remains suspended.
    static bool pinScreenActive();
    static bool sleepSaveAllowed();
    // Thread-safe gate for queued session writes. Closed before storage is
    // handed to USB or Nickel begins its final shutdown.
    static bool nativeSessionSaveAllowed();
    static bool stockStorageBlocked();
    // GUI thread only. USB preparation can block new reads before the
    // last queued writes finish. Sleep alone still permits settings reads.
    static bool onboardSettingsAvailable();
    // A boot worker may read through this generation. A stock handoff retires
    // it, even when storage returns before the worker reports its result.
    // Zero means USB or shutdown currently owns storage.
    static quint64 stockStorageGeneration();
    // GUI-thread permission for progress writes, including the sleep handoff
    // and a held USB or shutdown save behind a native dialog or sleep screen.
    static bool nativeProgressSaveAllowed();
    // How long power-off, low-battery power-off and reboot wait for the reader
    // to save before Nickel continues. Nickel must be able to shut down.
    static constexpr int shutdownSaveMilliseconds = 10000;

    bool connected() const { return connected_; }

    // Request Nickel's ordinary local-library scan after native initialization.
    // The completion is consumed once, when doneProcessing is emitted. A
    // temporary owner can retire its request on timeout or storage handoff.
    bool scanLibrary(std::function<void()> done, QObject *owner = nullptr);

    // Defer installation validation during an import for up to five minutes from startup.
    static bool importIdle();
    static bool shouldWaitForImport(qint64 elapsedSinceStartupMs);

    bool blocked() const { return asleep || storageBlocked() || poweringOff || removalPending; }

    bool shuttingDown() const { return poweringOff; }

    bool storageBlocked() const { return usbPending || exported || stockStorageBlocked(); }

    bool draining = false;

    bool sleepRequested() const { return asleep; }

    std::function<void(Shutdown)> preparePowerScreen;
    std::function<void()> sleep, sleepViewReady, wake, beforeWake, cancelWake, usbPrompt;
    std::function<const char *()> sleepWorkBlocker;
    // True while a book opens, from the request until the reader is shown.
    // canSuspend then answers false. A dialog that waits for the user is not
    // opening work.
    std::function<bool()> openingWorkPending, readerSaveParked;
    std::function<void()> usbCancelled;
    static void finishSleepView();
    std::function<void(std::function<void()>)> stopTransfer, prepareUsb;
    std::function<void()> storageReleased, storageRestored;
    // Saves the reader before Nickel shuts down. Nickel continues when the
    // continuation runs or after shutdownSaveMilliseconds, whichever is first.
    std::function<void(Shutdown, std::function<void()>)> prepareShutdown;
    // Sample only on explicit sleep, wake and shutdown. Never on a standby request.
    std::function<void(QJsonObject &)> batterySnapshot;
    std::function<void(QJsonObject &)> radioSnapshot;
    // Read counters without taking another sample or scheduling any work.
    std::function<void(QJsonObject &)> batteryWriteStats;
    // Frozen at shutdown. Runs on the profile worker after closing the database.
    std::function<void(const std::atomic_bool &)> saveBatteryHistory;
    // A static reason keeps the device awake until reader work finishes.
    std::function<const char *()> beforeStandby;
    std::function<void()> afterStandby;
    std::function<bool()> readerInputActive;
    static bool protectStandbyInput();
    static void disconnected();
    static bool canSuspend(bool nickelAllows = true, const StandbyCheck *check = nullptr);
    // For the scenario player: true makes canSuspend answer false, so Nickel's
    // standby leaves the device awake while a run lasts.
    static void holdAwake(bool hold);
    static void beginUsb();
    static bool interceptUsb(QObject *manager);
    static bool interceptUsbWorkflow(QObject *manager);
    static bool interceptShutdown(QObject *manager, Shutdown mode);
    // The held USB workflow may still write the reader's final save.
    static bool usbSaveAllowed();
#ifndef KOBALT_READER_HARDWARE
    void testCommand();
    bool testUsb = false;
    int testHandoffs = 0;
    bool testSleepCovered = false, testSleepViewReady = false;
#endif
private slots:
    void standbyRequested();
    void standbyResumed();
    void usbPlugged();
    void aboutToSleep();
    void resumed();
    void resumeCompleted();
    void processingDone();
    void unplugging();

private:
    static const char *standbyBlocker();
    void powerEvent(const char *event, QJsonObject fields);
    void recordRadioState(const char *phase);
    SleepEvidence sleepStart;
    StandbyReasons sleepRefusals;
    bool measuringSleep = false;
    std::function<void()> scanDone;
    QElapsedTimer startupScan;
    QPointer<QObject> scanOwner;
    bool eventFilter(QObject *object, QEvent *event) override;
    void beginSleep(const char *source);
    void checkSleepView(const char *source);
    void queueSleepViewCheck();
    bool sleepHandoffPending = false;
    bool sleepStartedFromView = false;
    QTimer sleepViewCheck;
    bool savingBeforeSleep = false;
    bool connected_ = false, asleep = false, usbPending = false, exported = false,
         poweringOff = false;
    bool storageReady = false, remounting = false;
    QPointer<QObject> pendingGadget, pendingWorkflow;
    void drainForUsb(quint64 request, std::function<void()> handoff);
    void finishUsb();
    void finishWake();
    QTimer wakeRetry;
    int wakeChecks = 0;
    quint64 generation = 0;
    UsbRemoval usbRemoval;
    bool removalPending = false;
    std::function<void()> packageRestart;
    bool permitCurrent(PackagePermit permit) const;
    bool packageChanged = false;
    bool restartAfterRemoval();
};
} // namespace kobalt
