#include "hosts/kobo/nickel-qt5/bluetooth_veto.h"
#include "hosts/kobo/nickel-qt6/bluetooth_veto.h"
#include "hosts/kobo/common/last_boot.h"
#include "hosts/kobo/common/startup_recovery.h"
#include "hosts/kobo/common/native_lifecycle.h"
#include "hosts/kobo/common/native_ui.h"
#include "hosts/kobo/common/reader_environment.h"
#include "hosts/kobo/common/standby_input.h"
#include "engine/engine_activity.h"
#include "library/cover_thumbnails.h"
#include "publication/local_resources.h"
#include "storage/preview_store.h"
#include "storage/profile_database.h"
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include "storage/sleep_snapshot.h"
#include "open_descriptor.h"
#include "check.h"

extern "C" bool kobalt_can_suspend(void *);
extern "C" void kobalt_power_off(void *, bool);
#include "support/diagnostics.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QDateTime>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QThread>
#include <QSemaphore>
#include <QSqlQuery>
#include <QVector>
#include <atomic>
#include <memory>
#include <new>
#include <thread>

// Nickel's exported managers and signals, resolved by the production adapter.
class PlugManager : public QObject
{
    Q_OBJECT
public:
    static PlugManager *sharedInstance();
signals:
    void plugged();
    void unplugged();
    void ac_plugged();
    void ac_unplugged();
};

PlugManager *PlugManager::sharedInstance()
{
    static PlugManager plug;
    return &plug;
}

struct HardwareInterface
{
    bool isCharging();
};

bool HardwareInterface::isCharging()
{
    return false;
}

struct HardwareFactory
{
    static QObject *sharedInstance();
};

static int gaugeQueries;

QObject *HardwareFactory::sharedInstance()
{
    ++gaugeQueries;
    return nullptr;
}

static void sharedBatteryNotification()
{
    QObject home;
    auto *plug = PlugManager::sharedInstance();
    int delivered = 0;
    const auto read = [&] {
        ++delivered;
        kobalt::nativeReaderBattery();
    };
    kobalt::observeNativeBattery(&home, read);
    {
        QObject reader;
        kobalt::observeNativeBattery(&reader, read);
        gaugeQueries = 0;
        emit plug->plugged();
        require(!delivered, "Read before Nickel finished the plug notification");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        require(delivered == 2 && gaugeQueries == 1, "Duplicate battery gauge read");
    }
    emit plug->unplugged();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    require(delivered == 3 && gaugeQueries == 2, "Unplug lost or delivered to a closed reader");
    kobalt::nativeReaderBattery();
    require(gaugeQueries == 3, "A manual read reused an obsolete notification");
}

class N3PowerWorkflowManager : public QObject
{
    Q_OBJECT
public:
    bool asleep = false, visible = false, pin = false;
    static N3PowerWorkflowManager *sharedInstance();
    bool sleeping() const;
    bool sleepViewVisible() const;
    bool pinCodeInputDialogVisible() const;
signals:
    void aboutToSleep();
    void resumingFromSleep();
    void resumedFromSleep();
};

N3PowerWorkflowManager *N3PowerWorkflowManager::sharedInstance()
{
    static N3PowerWorkflowManager manager;
    return &manager;
}

bool N3PowerWorkflowManager::sleeping() const
{
    return asleep;
}

bool N3PowerWorkflowManager::sleepViewVisible() const
{
    return visible;
}

bool N3PowerWorkflowManager::pinCodeInputDialogVisible() const
{
    return pin;
}

class PermissionRequest;

class PowerManager : public QObject
{
    Q_OBJECT
public:
    static PowerManager *sharedInstance();
signals:
    void aboutToSuspend(PermissionRequest *);
    void resumed();
};

PowerManager *PowerManager::sharedInstance()
{
    static PowerManager manager;
    return &manager;
}

extern "C" void kobalt_suspend_device(void *, const QString &);
extern "C" void kobalt_suspend_device_with_alarm(void *, const QString &);

class AbstractPowerView : public QObject
{
    Q_OBJECT
};

extern "C" void kobalt_show_sleep_view(void *);

class PlugWorkflowManager : public QObject
{
    Q_OBJECT
public:
    static PlugWorkflowManager *sharedInstance();
    bool pluggedInViewVisible() const;
    void sync();
    int scans = 0;
signals:
    void aboutToConnect();
    void aboutToUnplug();
    void doneProcessing();
};

PlugWorkflowManager *PlugWorkflowManager::sharedInstance()
{
    static PlugWorkflowManager manager;
    return &manager;
}

void PlugWorkflowManager::sync()
{
    ++scans;
}

bool PlugWorkflowManager::pluggedInViewVisible() const
{
    return false;
}

namespace {
QString profile;
int handoffs = 0, workflows = 0, shutdowns = 0;

bool available()
{
    return kobalt::storage::profileTransaction(profile, [](QSqlDatabase &) { return true; });
}

void unused(void *) { }

void handoff(void *)
{
    require(!available(), "USB handoff left the profile writable");
    require(!kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
            "USB handoff allowed a late native session write");
    ++handoffs;
}

void workflow(void *manager)
{
    require(!available(), "USB workflow resumed before the profile was blocked");
    ++workflows;
    kobalt::NativeLifecycle::interceptUsb(static_cast<QObject *>(manager));
}

void poweredOff(void *, bool)
{
    ++shutdowns;
}
} // namespace

// Checks the Kobo lifecycle adapter with controlled Nickel signals: standby during an opening, sleep-view handoff, PIN rotation, USB entry and power-off.
static void lastSuccessfulBoot()
{
    using namespace kobalt::nickel;
    using kobalt::storage::ReadStatus;
    QTemporaryDir root;
    require(root.isValid(), "Cannot create last boot fixture");
    const auto directory = root.path();
    require(readLastBoot(directory).status == ReadStatus::Missing,
            "An older install without a marker has a known version");
    const auto record = [&](const QString &version, const QString &firmware) {
        kobalt::storage::runOnWriterThread([&] {
            require(recordLastBoot(directory, version, firmware),
                    "Cannot record successful launch");
        });
    };
    const auto previous = [&] {
        const auto state = readLastBoot(directory);
        require(state.status == ReadStatus::Ok, "Cannot read previous successful launch");
        return state.object;
    };

    record("1.3", "4.41.23145");
    const auto first = previous();
    require(first.size() == 2 && first.value("kobalt_version").toString() == "1.3"
                    && first.value("kobo_firmware_version").toString() == "4.41.23145",
            "The first boot did not record exactly the two versions");
    // The startup guard can arm before an attempted launch, but the last
    // successful boot belongs to the earlier process until startup is ready.
    const auto guard = QFile::encodeName(root.filePath("startup-session"));
    require(kobalt_startup_begin(guard.constData()) && previous() == first,
            "An attempted launch replaced the previous successful boot");

    const auto old = QDateTime::fromSecsSinceEpoch(946684800);
    const auto path = lastBootPath(directory);
    QFile marker(path);
    require(marker.open(QIODevice::ReadWrite)
                    && marker.setFileTime(old, QFileDevice::FileModificationTime),
            "Cannot date the existing last boot file");
    marker.close();
    record("1.3", "4.41.23145");
    require(QFileInfo(path).lastModified() == old, "An unchanged launch rewrote last-boot.json");

    require(kobalt_startup_complete(guard.constData()), "Cannot clear the attempted startup");
    record("1.3", "4.42.23296");
    require(previous().value("kobo_firmware_version").toString() == "4.42.23296",
            "A firmware-only change did not update the last boot");
    record("1.2", {});
    const auto downgrade = previous();
    require(downgrade.value("kobalt_version").toString() == "1.2"
                    && downgrade.value("kobo_firmware_version").toString().isEmpty(),
            "A downgrade with unavailable firmware was not recorded");
}

static void bluetoothVetoSite()
{
    // Thumb instructions relative to BluetoothManagerD0Ev in 4.38.23852.
    QByteArray code(0x48, 0);
    code += QByteArray::fromHex("5b6888681d6863f75aea0028e7d02bf72aed037a13b900232b70e0e72bf722ed");
    const auto base = reinterpret_cast<std::uintptr_t>(code.data());
    require(kobalt::nickel_qt5::bluetoothVetoCaller(base, base, code.size()) == base + 0x5a,
            "Expected the first category return address on the Bluetooth denial path");
    require(!kobalt::nickel_qt5::bluetoothVetoCaller(base, base, code.size() - 1)
                    && !kobalt::nickel_qt5::bluetoothVetoCaller(base, base + 2, code.size()),
            "Bluetooth matcher accepted a partial mapping");
    for (int i = 0x48; i < code.size(); ++i) {
        code.data()[i] ^= 1;
        require(!kobalt::nickel_qt5::bluetoothVetoCaller(base, base, code.size()),
                "Bluetooth attribution survived a changed decision sequence");
        code.data()[i] ^= 1;
    }
    // Firmware 6.1 calls up() before branching over the slot teardown.
    QByteArray newer(0x150, 0);
    newer += QByteArray::fromHex("5b6890681d68d0f518edf0b9");
    newer += QByteArray(62, 0);
    newer += QByteArray::fromHex("1b4b02a8e158fef7b8fd9df80c3013b900232b70d5e7");
    const auto stop = reinterpret_cast<std::uintptr_t>(newer.data());
    const auto match = kobalt::nickel_qt6::bluetoothVetoCaller;
    require(match(stop, stop, newer.size()) == stop + 0x15a,
            "Expected the Bluetooth query return address");
    require(!match(stop, stop, newer.size() - 1), "Accepted truncated Bluetooth denial");
    for (int i = 0x150; i < newer.size(); ++i) {
        if (i >= 0x150 + 12 && i < 0x150 + 74)
            continue;
        newer.data()[i] ^= 1;
        require(!match(stop, stop, newer.size()), "Accepted changed Bluetooth query or denial");
        newer.data()[i] ^= 1;
    }
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    require(QString::fromLatin1(kobalt::nickel::selectionPath)
                    == QString::fromLatin1(kobalt::nickel::configDir) + "/config.json",
            "Kobo selection filename changed");
    // FSSyncManager logs on both paths in firmware 5 and 6.
    const std::uint16_t sync[] = { 0x7a03, 0x2b00, 0xd0eb, 0x6843, 0x466f,
                                   0x7a03, 0x2b00, 0xd175, 0x2300, 0x702b };
    const auto address = reinterpret_cast<quintptr>(sync);
    require(!kobalt::standbyDenialCaller(address, sizeof(sync) - 1)
                    && kobalt::standbyDenialCaller(address, sizeof(sync)) == address + 10,
            "An allow-path log must never count as a suspend veto");
    bluetoothVetoSite();
    sharedBatteryNotification();
    lastSuccessfulBoot();
    QTemporaryDir root;
    profile = root.path();
    require(available(), "Cannot initialize lifecycle profile");
    kobalt::nativeShowSleepView = kobalt::nativeHideSleepView = unused;
    kobalt::nativeCanSuspend = [](void *) { return true; };
    kobalt::nativeUsbConnect = handoff;
    kobalt::nativeUsbWorkflow = workflow;
    kobalt::nativeAboutUsbConnect = kobalt::nativeReboot = unused;
    kobalt::nativePowerOff = poweredOff;
    auto *usb = PlugWorkflowManager::sharedInstance();
    // Before the coordinator exists, declining the workflow keeps Nickel's storage.
    require(!kobalt::NativeLifecycle::interceptUsbWorkflow(usb)
                    && kobalt::NativeLifecycle::stockStorageBlocked(),
            "Stock USB preparation did not block startup");
    kobalt::NativeLifecycle::disconnected();
    require(kobalt::NativeLifecycle::nativeSessionSaveAllowed()
                    && !kobalt::NativeLifecycle::stockStorageBlocked(),
            "Declining stock USB kept storage blocked");

    // Actual gadget export must drain an earlier stock opening's deletion.
    std::atomic_bool stockInvalidated{ false };
    kobalt::storage::queueSleepSnapshotWork("stock-opening", [&] { stockInvalidated = true; });
    require(!kobalt::NativeLifecycle::interceptUsb(usb) && stockInvalidated
                    && !kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
            "Stock USB handoff raced an early snapshot invalidation");
    kobalt::NativeLifecycle::disconnected();
    emit usb->doneProcessing();
    require(kobalt::NativeLifecycle::stockStorageBlocked()
                    && !kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
            "An unplug hook or unrelated scan reopened stock USB storage");
    N3PowerWorkflowManager::sharedInstance();
    QTemporaryDir logs;
    kobalt::initializeDiagnostics(logs.path());
    QJsonObject observedPower;
    int requested = 0, resumed = 0, suspendStarts = 0, suspendEnds = 0;
    kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
        const auto name = event.value("event").toString();
        if (name == "power-observer")
            observedPower = event;
        if (name == "standby-request")
            ++requested;
        if (name == "standby-resumed")
            ++resumed;
        if (event.value("operation").toString().startsWith("nickel-suspend-device")) {
            if (name == "operation-start")
                ++suspendStarts;
            if (name == "operation-end")
                ++suspendEnds;
        }
    });
    auto *standby = PowerManager::sharedInstance();
    kobalt::nativeSuspendDevice =
            kobalt::nativeSuspendDeviceWithAlarm = [](void *manager, const QString &wakeupCount) {
                require(manager == PowerManager::sharedInstance() && wakeupCount == "123",
                        "Suspend hook changed its native arguments");
            };
    auto owner = std::make_unique<kobalt::NativeLifecycle>(nullptr);
    auto &lifecycle = *owner;
    require(lifecycle.blocked() && lifecycle.storageBlocked()
                    && !kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
            "A new coordinator reopened storage during a stock export");
    emit usb->aboutToUnplug();
    kobalt::NativeLifecycle::disconnected();
    require(lifecycle.storageBlocked() && !kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
            "Stock unplug restored snapshot access before remount");
    require(!kobalt::NativeLifecycle::interceptUsb(usb), "Stock USB reconnect was intercepted");
    emit usb->doneProcessing();
    require(lifecycle.storageBlocked() && !kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
            "The first remount reopened storage during the second export");
    emit usb->aboutToUnplug();
    emit usb->doneProcessing();
    require(!lifecycle.blocked() && kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
            "Stock remount did not restore snapshot access");
    int scanCompletions = 0;
    require(lifecycle.scanLibrary([&] { ++scanCompletions; }) && usb->scans == 1,
            "Native library scan was not requested");
    require(!lifecycle.scanLibrary([&] { ++scanCompletions; }) && usb->scans == 1,
            "A pending library scan was requested twice");
    emit usb->doneProcessing();
    emit usb->doneProcessing();
    require(scanCompletions == 1, "Scan completion was not consumed exactly once");
    {
        QObject transfer;
        require(lifecycle.scanLibrary([&] { ++scanCompletions; }, &transfer),
                "The next transfer could not start a scan");
    }
    emit usb->doneProcessing();
    require(scanCompletions == 1, "A later scan replied to an abandoned transfer");
    {
        QObject transfer;
        require(lifecycle.scanLibrary([&] { ++scanCompletions; }, &transfer),
                "Could not start a scan before timeout");
    }
    require(lifecycle.scanLibrary([&] { ++scanCompletions; }),
            "An expired transfer retained the scan callback");
    emit usb->doneProcessing();
    require(scanCompletions == 2, "The new scan did not complete");
    require(!kobalt::NativeLifecycle::shouldWaitForImport(0),
            "Kobalt waits on firmware without an import manager");
    require(lifecycle.connected(), "Mock Nickel managers did not connect");
    require(!kobalt::NativeLifecycle::protectStandbyInput(),
            "Reader input guard activated without a reader");
    lifecycle.readerInputActive = [] { return true; };
    require(kobalt::NativeLifecycle::protectStandbyInput(),
            "Active reader did not enable the input guard");
    require(observedPower.value("standby_request").toBool()
                    && observedPower.value("standby_resume").toBool(),
            "Standby signal capabilities were not recorded");
    int samples = 0;
    lifecycle.batterySnapshot = [&](QJsonObject &fields) {
        ++samples;
        fields["battery_usage"] = samples;
    };
    emit standby->aboutToSuspend(nullptr);
    kobalt_suspend_device(standby, QStringLiteral("123"));
    kobalt_suspend_device_with_alarm(standby, QStringLiteral("123"));
    emit standby->resumed();
    require(samples == 0, "Standby must not sample the battery");
    require(requested == 1 && resumed == 1 && suspendStarts == 2 && suspendEnds == 2,
            "Standby transitions or paired suspend operation records were lost");
    kobalt::setDiagnosticObserver({});

    // An opening book keeps the device awake between its engine jobs, and
    // standby is allowed again when the opening ends.
    bool opening = true;
    lifecycle.openingWorkPending = [&] { return opening; };
    require(!kobalt::NativeLifecycle::canSuspend(), "Standby interrupted an opening book");
    opening = false;
    require(kobalt::NativeLifecycle::canSuspend(), "A finished opening kept the device awake");

    // A slow battery commit can suspend with the device. Only USB export
    // must wait for the worker to close its database handle.
    {
        using kobalt::nickel::ReaderEnvironment;
        QSemaphore entered, release;
        std::thread worker([&] {
            require(ReaderEnvironment::tryBatteryStorageWork([&] {
                        entered.release();
                        return release.tryAcquire(1, 5000);
                    }),
                    "Battery work stalled or could not start");
        });
        require(entered.tryAcquire(1, 5000), "No battery storage permit");
        require(kobalt::NativeLifecycle::canSuspend(), "Battery storage refused standby");
        QEventLoop delivered;
        bool ready = false;
        ReaderEnvironment::afterStockStorageWork([&] {
            ready = true;
            delivered.quit();
        });
        require(!ready, "USB exported storage with an open battery handle");
        release.release();
        worker.join();
        QTimer::singleShot(5000, &delivered, &QEventLoop::quit);
        delivered.exec();
        require(ready, "USB did not resume after battery storage closed");
    }

    // The updater must drain an admitted battery transaction and prevent
    // another one until the rollback snapshot is complete.
    {
        using kobalt::nickel::ReaderEnvironment;
        QSemaphore writing, finishWrite, starting, copying, finishCopy;
        std::atomic_bool active{ false };
        std::thread writer([&] {
            require(ReaderEnvironment::tryBatteryStorageWork([&] {
                        active = true;
                        writing.release();
                        const bool done = finishWrite.tryAcquire(1, 5000);
                        active = false;
                        return done;
                    }),
                    "Battery transaction did not finish");
        });
        require(writing.tryAcquire(1, 5000), "No battery transaction");
        std::thread backup([&] {
            starting.release();
            const auto lock = ReaderEnvironment::lockForProfileCopy();
            require(!active, "Update copied an active battery transaction");
            copying.release();
            require(finishCopy.tryAcquire(1, 5000), "Update did not release profile");
        });
        require(starting.tryAcquire(1, 5000), "Update worker failed to start");
        finishWrite.release();
        require(copying.tryAcquire(1, 5000), "Backup failed to drain battery work");
        require(!ReaderEnvironment::tryBatteryStorageWork([] { return true; }),
                "Battery job started during rollback backup");
        finishCopy.release();
        writer.join();
        backup.join();
    }

    {
        QList<QJsonObject> events;
        kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
            if (event.value("event").toString().startsWith("standby-refus"))
                events.append(event);
        });
        int prepares = 0;
        lifecycle.beforeStandby = [&] {
            ++prepares;
            return "low-battery-save";
        };
        kobalt::nativeCanSuspend = [](void *) { return false; };
        require(!kobalt_can_suspend(nullptr) && !kobalt_can_suspend(nullptr) && prepares == 0,
                "Nickel's veto ran the reader preparation");
        kobalt::nativeCanSuspend = [](void *) { return true; };
        require(!kobalt_can_suspend(nullptr) && prepares == 1, "Reader veto was lost");
        lifecycle.beforeStandby = {};
        require(kobalt_can_suspend(nullptr), "Completed preparation kept standby blocked");
        require(events.size() == 4 && events[0].value("reason").toString() == "nickel"
                        && events[1].value("attempts").toString() == "2"
                        && events[2].value("reason").toString() == "low-battery-save"
                        && events[3].value("attempts").toString() == "1",
                "Refusal diagnostics lost the reason transition or repeated a run");
        kobalt::setDiagnosticObserver({});
    }

    // Nickel's wakeup_count read waits while touch holds a kernel wakeup
    // source, so a visible reader refuses standby during recent touch.
    {
        // Start near zero so the real clock restored below sees these
        // touches as long past.
        qint64 now = 1;
        const auto clock = kobalt::standbyInputClock;
        static qint64 *testNow = nullptr;
        testNow = &now;
        kobalt::standbyInputClock = [] { return *testNow; };
        QList<QJsonObject> refusals;
        kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
            const auto name = event.value("event").toString();
            if (name == "standby-refused" || name == "standby-refusal-end")
                refusals.append(event);
        });
        require(kobalt::NativeLifecycle::canSuspend(), "Standby was refused before any touch");
        kobalt::noteStandbyTouch();
        now += kobalt::standbyTouchQuietMilliseconds - 1;
        require(!kobalt::NativeLifecycle::canSuspend() && !kobalt::NativeLifecycle::canSuspend(),
                "Standby started during recent touch");
        // The Qt5 input guard records the same touch time.
        now += 1;
        kobalt::acquireStandbyTouch();
        require(!kobalt::NativeLifecycle::canSuspend(), "A guarded touch read allowed standby");
        now += kobalt::standbyTouchQuietMilliseconds;
        require(kobalt::NativeLifecycle::canSuspend(),
                "Touch kept the device awake after the window");
        require(refusals.size() == 2
                        && refusals.at(0).value("event").toString() == "standby-refused"
                        && refusals.at(0).value("touch_age_ms").toDouble()
                                == double(kobalt::standbyTouchQuietMilliseconds - 1)
                        && refusals.at(1).value("event").toString() == "standby-refusal-end"
                        && refusals.at(1).value("attempts").toString() == "3",
                "Touch refusals were not logged once per run");

        // Without a visible reader, touch keeps Nickel's own standby.
        kobalt::noteStandbyTouch();
        const auto readerInput = lifecycle.readerInputActive;
        lifecycle.readerInputActive = [] { return false; };
        require(kobalt::NativeLifecycle::canSuspend(), "Touch refused standby without a reader");
        lifecycle.readerInputActive = readerInput;
        now += kobalt::standbyTouchQuietMilliseconds;
        kobalt::setDiagnosticObserver({});
        kobalt::standbyInputClock = clock;
    }

    auto *power = N3PowerWorkflowManager::sharedInstance();
    require(samples == 0, "A standby check or refusal sampled the battery");
    int sleepHandoffs = 0;
    lifecycle.sleepViewReady = [&] { ++sleepHandoffs; };
    const auto wake = [&] {
        power->asleep = power->visible = power->pin = false;
        emit power->resumingFromSleep();
        QCoreApplication::processEvents();
        require(!lifecycle.blocked(), "Wake did not release sleep state");
    };
    // A visible native sleep view must pause reading even without aboutToSleep.
    {
        int sleepStarts = 0, wakeups = 0;
        lifecycle.sleep = [&] {
            ++sleepStarts;
            require(kobalt::NativeLifecycle::sleepSaveAllowed(),
                    "Recovered sleep could not save the reading session");
            require(!kobalt::NativeLifecycle::canSuspend(),
                    "Standby interrupted the recovered sleep save");
        };
        lifecycle.wake = [&] { ++wakeups; };
        emit standby->aboutToSuspend(nullptr);
        emit standby->resumed();
        QCoreApplication::processEvents();
        require(sleepStarts == 0 && !lifecycle.blocked(),
                "Ordinary reader standby started a sleep");
        AbstractPowerView view;
        QEvent shown(QEvent::Show);
        power->visible = power->pin = true;
        kobalt_show_sleep_view(power);
        QCoreApplication::sendEvent(&view, &shown);
        QCoreApplication::processEvents();
        require(sleepStarts == 0 && sleepHandoffs == 0, "An awake PIN started a sleep");
        power->visible = power->pin = false;

        for (bool bypassHook : { false, true }) {
            const auto before = sleepStarts;
            power->asleep = power->visible = true;
            if (bypassHook) {
                QCoreApplication::sendEvent(&view, &shown);
                require(!kobalt::NativeLifecycle::canSuspend(),
                        "Standby raced the sleep view's queued check");
            } else {
                kobalt_show_sleep_view(power);
            }
            // Nickel can finish the previous wake after the next sleep has started.
            emit power->resumedFromSleep();
            QCoreApplication::processEvents();
            require(lifecycle.blocked() && sleepStarts == before + 1,
                    "The native sleep view did not start sleep without aboutToSleep");
            // Sleep preparation queues a fresh view check after the save.
            QCoreApplication::processEvents();
            require(sleepHandoffs == sleepStarts, "Recovered sleep did not hand off its view");
            emit power->aboutToSleep();
            kobalt_show_sleep_view(power);
            QCoreApplication::processEvents();
            require(sleepStarts == before + 1 && sleepHandoffs == sleepStarts,
                    "A late aboutToSleep repeated the recovered sleep");
            if (bypassHook) {
                power->asleep = power->visible = false;
                emit power->resumedFromSleep();
                QCoreApplication::processEvents();
            } else {
                wake();
            }
            emit power->resumedFromSleep();
            QCoreApplication::processEvents();
            require(!lifecycle.blocked() && wakeups == sleepStarts,
                    "Recovered sleep did not wake exactly once");
        }
        lifecycle.sleep = {};
        lifecycle.wake = {};
        sleepHandoffs = 0;
    }
    // The sleep-screen transition precedes the separate hardware suspend gate.
    {
        auto save = std::make_unique<kobalt::EngineDrain>();
        const auto previousSamples = samples;
        int snapshots = 0;
        int summaries = 0;
        QStringList phases;
        bool pending = false;
        lifecycle.sleep = [&] { pending = true; };
        lifecycle.radioSnapshot = [&](QJsonObject &fields) {
            fields["charging"] = false;
            fields["final_sync_pending"] = pending;
        };
        kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
            const auto name = event.value("event").toString();
            if (name == "sleep-radio-state" && !event.value("charging").toBool(true)) {
                phases.append(event.value("phase").toString());
                require(event.value("final_sync_pending").toBool() == (phases.last() == "sleep"),
                        "Sleep must report the final sync started by the reader");
            }
            if (name == "sleep-summary") {
                ++summaries;
                const auto reasons = event.value("refusal_reasons").toObject();
                require(event.value("nickel_refusals").toInt() == 5
                                && event.value("kobalt_refusals").toInt() >= 1
                                && reasons.value("no-request-observed").toInt() == 1
                                && reasons.value("unknown-manager").toInt() == 2
                                && reasons.value("PlugWorkflowManager").toInt() == 2
                                && reasons.value("WirelessManager").toInt() == 2
                                && reasons.value("BluetoothManager").toInt() == 2,
                        "Sleep summary lost or double-counted a standby veto");
                int total = 0;
                for (auto count : reasons)
                    total += count.toInt();
                require(total == 9 + event.value("kobalt_refusals").toInt(),
                        "Count each manager once per refused check");
            }
            if ((name == "sleep-start" || name == "sleep-end")
                && event.value("battery_usage").toInt() > previousSamples)
                ++snapshots;
        });
        power->asleep = power->visible = true;
        emit power->aboutToSleep();
        QCoreApplication::processEvents();
        require(!kobalt::NativeLifecycle::canSuspend(), "Sleep suspended an accepted save");
        kobalt::nativeCanSuspend = [](void *) { return false; };
        require(!kobalt_can_suspend(standby), "A pre-signal refusal was ignored");
        kobalt::nativeCanSuspend = [](void *manager) {
            emit static_cast<PowerManager *>(manager)->aboutToSuspend(nullptr);
            return false;
        };
        require(!kobalt_can_suspend(standby), "An unobserved slot veto was ignored");
        kobalt::nativeCanSuspend = [](void *manager) {
            kobalt::observeStandbyVeto("PlugWorkflowManager");
            kobalt::observeStandbyVeto("BluetoothManager");
            emit static_cast<PowerManager *>(manager)->aboutToSuspend(nullptr);
            kobalt::observeStandbyVeto("WirelessManager");
            kobalt::observeStandbyVeto("WirelessManager");
            return false;
        };
        require(!kobalt_can_suspend(standby) && !kobalt_can_suspend(standby),
                "A repeated firmware veto was ignored");
        kobalt::nativeCanSuspend = [](void *manager) {
            emit static_cast<PowerManager *>(manager)->aboutToSuspend(nullptr);
            return false;
        };
        require(!kobalt_can_suspend(standby), "An earlier unknown veto was ignored");
        kobalt::nativeCanSuspend = [](void *) { return true; };
        require(kobalt::NativeLifecycle::onboardSettingsAvailable(),
                "Sleep alone must permit the Wi-Fi settings check");
        pending = false;
        kobalt::engineActivity().enter();
        kobalt::engineActivity().leave();
        save.reset();
        require(kobalt::NativeLifecycle::canSuspend(), "Finished save held sleep awake");
        wake();
        require(samples == previousSamples + 2, "Expected one sample on sleep and one on wake");
        kobalt::NativeLifecycle::disconnected();
        QCoreApplication::processEvents();
        lifecycle.radioSnapshot = {};
        lifecycle.sleep = {};
        require(summaries == 1 && phases == QStringList({ "sleep", "wake" }),
                "USB disconnect without sleep must not fabricate another wake");
        kobalt::setDiagnosticObserver({});
        require(snapshots == 2, "Battery readings were missing from sleep diagnostics");
    }
    // Replay the long overnight refusal run with no diagnostic observer. An
    // observer itself enables detailed logging, unlike a regular release.
    {
        kobalt::setDetailedDiagnostics(false);
        require(!kobalt::diagnosticsActive(), "Expected regular diagnostics");
        kobalt::clearDiagnosticLog();
        power->asleep = power->visible = true;
        emit power->aboutToSleep();
        QCoreApplication::processEvents();
        const int before = samples;
        kobalt::nativeCanSuspend = [](void *manager) {
            emit static_cast<PowerManager *>(manager)->aboutToSuspend(nullptr);
            kobalt::observeStandbyVeto("PeriodicSyncScheduler");
            return false;
        };
        for (int i = 0; i < 7805; ++i)
            require(!kobalt_can_suspend(standby), "A scheduler veto was lost");
        require(samples == before, "Refusals sampled the battery");
        kobalt::nativeCanSuspend = [](void *) { return true; };
        wake();
        std::thread drain([] { require(kobalt::flushDiagnostics(), "Log did not drain"); });
        drain.join();
        QFile log(kobalt::diagnosticLogPath());
        require(log.open(QIODevice::ReadOnly), "Missing regular diagnostics");
        int summaries = 0;
        while (!log.atEnd()) {
            const auto entry = QJsonDocument::fromJson(log.readLine()).object();
            const auto event = entry.value("event").toString();
            require(event != "standby-request" && !event.startsWith("standby-refus"),
                    "Regular logs recorded individual standby checks");
            if (event == "sleep-summary") {
                const auto reasons = entry.value("refusal_reasons").toObject();
                require(reasons.size() == 1
                                && reasons.value("PeriodicSyncScheduler").toInt() == 7805
                                && entry.value("nickel_refusals").toInt() == 7805,
                        "Regular diagnostics lost refusals or retained an earlier sleep");
                ++summaries;
            }
        }
        require(summaries == 1, "Expected one regular sleep summary");
        kobalt::setDetailedDiagnostics(true);
    }
    // A failed reader save can wait in memory only while Nickel owns sleep.
    {
        opening = lifecycle.draining = true;
        bool parked = false, writerBusy = false;
        int wakeups = 0;
        lifecycle.readerSaveParked = [&] { return parked; };
        lifecycle.sleepWorkBlocker = [&] { return writerBusy ? "reader-save" : nullptr; };
        lifecycle.wake = [&] { ++wakeups; };
        power->asleep = power->visible = true;
        emit power->aboutToSleep();
        QCoreApplication::processEvents();
        require(!kobalt::NativeLifecycle::canSuspend(), "A running opening save permitted standby");
        parked = true;
        writerBusy = true;
        require(!kobalt::NativeLifecycle::canSuspend(), "A parked opening hid an active writer");
        writerBusy = false;
        opening = false;
        parked = false;
        require(!kobalt::NativeLifecycle::canSuspend(),
                "A different cleanup borrowed the parked save exception");
        parked = true;
        require(kobalt::NativeLifecycle::canSuspend(), "A parked revoked book held Nickel awake");
        opening = true;
        require(kobalt::NativeLifecycle::canSuspend(), "An idle failed save kept Nickel awake");
        power->asleep = power->visible = false;
        power->pin = true;
        emit power->resumingFromSleep();
        QCoreApplication::processEvents();
        require(wakeups == 0 && !kobalt::NativeLifecycle::canSuspend(),
                "The native PIN unlocked the pending save or released its standby gate");
        // Relocking before PIN entry cancels that wake. The next unlock is the first recovery.
        power->asleep = power->visible = true;
        emit power->aboutToSleep();
        emit power->resumedFromSleep();
        QCoreApplication::processEvents();
        require(wakeups == 0, "A late resume signal retried a save during the next sleep");
        wake();
        emit power->resumedFromSleep();
        QCoreApplication::processEvents();
        require(wakeups == 1 && !kobalt::NativeLifecycle::canSuspend(),
                "A genuine wake must deliver the paused opening once and restore the standby gate");
        lifecycle.draining = false;
        lifecycle.readerSaveParked = {};
        lifecycle.sleepWorkBlocker = {};
        lifecycle.wake = {};
    }
    // Reach the slower retry interval without sleeping in the test. A hide
    // must release the reader in one event loop pass. If the view disappears
    // without an event, the timer must still recover the reader exactly once.
    for (bool hide : { true, false }) {
        power->asleep = power->visible = true;
        emit power->aboutToSleep();
        power->asleep = power->visible = false;
        power->pin = true;
        int wakeups = 0;
        QEventLoop delivered;
        lifecycle.wake = [&] {
            ++wakeups;
            delivered.quit();
        };
        for (int retry = 0; retry < 12; ++retry) {
            emit power->resumingFromSleep();
            QCoreApplication::processEvents();
            require(lifecycle.blocked() && !wakeups, "Reader resumed under the PIN");
        }
        power->pin = false;
        if (hide) {
            QEvent hidden(QEvent::Hide);
            QCoreApplication::sendEvent(power, &hidden);
            QCoreApplication::processEvents();
        } else {
            QTimer::singleShot(5000, &delivered, &QEventLoop::quit);
            delivered.exec();
        }
        require(!lifecycle.blocked() && wakeups == 1, "PIN wake delayed, lost or duplicated");
        lifecycle.wake = {};
    }
    // An opening must not prevent Nickel from showing its sleep screen.
    opening = true;
    for (int cycle = 0; cycle < 2; ++cycle) {
        power->asleep = power->visible = true;
        power->pin = false;
        emit power->aboutToSleep();
        require(!kobalt::NativeLifecycle::pinScreenActive(),
                "Sleep screen permits native PIN rotation");
        power->pin = true;
        require(!kobalt::NativeLifecycle::pinScreenActive(),
                "Sleeping device permits native PIN rotation");
        power->asleep = false;
        emit power->resumingFromSleep();
        QCoreApplication::processEvents();
        require(kobalt::NativeLifecycle::pinScreenActive(),
                "Awake PIN did not permit native rotation");
        require(lifecycle.blocked() && kobalt::NativeLifecycle::suspended(),
                "PIN entry resumed the reader");
        power->visible = false;
        require(kobalt::NativeLifecycle::pinScreenActive(),
                "PIN rotation depends on the underlying sleep view");
        power->asleep = true;
        require(!kobalt::NativeLifecycle::pinScreenActive(),
                "Returning to sleep retained PIN rotation");
        wake();
        require(!kobalt::NativeLifecycle::pinScreenActive(), "Unlock retained PIN rotation");
    }
    opening = false;
    sleepHandoffs = 0;
    // An old NickelHook user can overwrite our showSleepView hook. Both
    // paths must hand off exactly once after the native sleep view is ready.
    for (bool bypassHook : { true, false }) {
        const int before = sleepHandoffs;
        power->asleep = true;
        emit power->aboutToSleep();
        require(!kobalt::NativeLifecycle::protectStandbyInput(),
                "Sleep-screen suspension kept the reading input guard");
        power->visible = true;
        if (!bypassHook)
            kobalt_show_sleep_view(power);
        QCoreApplication::processEvents();
        require(sleepHandoffs == before + 1, "Missing or duplicate sleep handoff");
        kobalt_show_sleep_view(power);
        require(sleepHandoffs == before + 1, "Repeated hook duplicated sleep handoff");
        wake();
    }
    // A late view can appear after the first queued check. Do not expose the
    // library or a PIN prompt while waiting, or keep suspend blocked forever.
    power->asleep = true;
    emit power->aboutToSleep();
    require(!kobalt::NativeLifecycle::canSuspend(), "Suspend raced the queued handoff check");
    QCoreApplication::processEvents();
    require(sleepHandoffs == 2, "Handed off before a native sleep view existed");
    require(kobalt::NativeLifecycle::canSuspend(),
            "Missing sleep view blocked suspend indefinitely");
    power->visible = power->pin = true;
    kobalt_show_sleep_view(power);
    require(sleepHandoffs == 2, "Handed off over the PIN prompt");
    power->pin = false;
    AbstractPowerView view;
    QEvent shown(QEvent::Show);
    QCoreApplication::sendEvent(&view, &shown);
    QCoreApplication::processEvents();
    require(sleepHandoffs == 3, "Late native view did not recover the bypassed hook");
    wake();
    power->asleep = true;
    emit power->aboutToSleep();
    power->visible = true;
    wake();
    require(sleepHandoffs == 3, "Cancelled sleep ran a stale handoff");
    QVector<std::function<void()>> drains;
    lifecycle.prepareUsb = [&](std::function<void()> ready) { drains.append(std::move(ready)); };
    power->asleep = true;
    emit power->aboutToSleep();
    power->visible = true;
    kobalt::NativeLifecycle::interceptUsbWorkflow(usb);
    QCoreApplication::processEvents();
    require(sleepHandoffs == 3, "A queued sleep handoff crossed USB preparation");
    const auto cancelledSleepUsb = drains.takeLast();
    int cancellations = 0, usbWakeups = 0;
    lifecycle.usbCancelled = [&] { ++cancellations; };
    lifecycle.wake = [&] { ++usbWakeups; };
    power->asleep = power->visible = false;
    power->pin = true;
    emit power->resumingFromSleep();
    QCoreApplication::processEvents();
    require(!kobalt::NativeLifecycle::canSuspend() && usbWakeups == 0,
            "A pending USB workflow or PIN allowed a reader wake");
    kobalt::NativeLifecycle::disconnected();
    kobalt::NativeLifecycle::disconnected();
    cancelledSleepUsb();
    QCoreApplication::processEvents();
    require(cancellations == 1 && usbWakeups == 0,
            "A cancelled USB workflow fired twice or resumed the reader behind the PIN");
    wake();
    require(usbWakeups == 1, "Unlock did not deliver the wake after USB cancellation");
    lifecycle.wake = {};
    lifecycle.usbCancelled = {};
    std::function<void()> stopped;
    lifecycle.stopTransfer = [&](std::function<void()> ready) { stopped = std::move(ready); };
    kobalt::NativeLifecycle::interceptUsbWorkflow(usb);
    kobalt::NativeLifecycle::disconnected();
    stopped();
    require(drains.isEmpty(), "A cancelled transfer drain must not close the reader");
    lifecycle.stopTransfer = {};
    int assetReleases = 0, assetRestores = 0;
    lifecycle.storageReleased = [&] {
        require(!available() && !kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
                "Asset invalidation preceded the storage handoff");
        ++assetReleases;
    };
    lifecycle.storageRestored = [&] {
        require(available() && kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
                "Asset verification preceded the completed remount");
        ++assetRestores;
    };
    const auto remount = [&] {
        const int before = assetRestores;
        kobalt::NativeLifecycle::disconnected();
        require(!available(), "Disconnect reopened exported storage");
        require(!kobalt::NativeLifecycle::onboardSettingsAvailable(),
                "Exported storage must block the Wi-Fi settings check");
        emit usb->doneProcessing();
        require(!available(), "An ordinary scan reopened exported storage");
        require(assetRestores == before, "An ordinary scan rechecked exported assets");
        emit usb->aboutToUnplug();
        emit usb->doneProcessing();
        require(available() && !lifecycle.blocked(), "Remount did not reopen the profile");
        require(kobalt::NativeLifecycle::onboardSettingsAvailable(),
                "Remount must restore the Wi-Fi settings check");
        require(kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
                "Remount left native session saves blocked");
        require(assetRestores == before + 1, "Remount did not request one asset verification");
        emit usb->doneProcessing();
        require(assetRestores == before + 1, "A duplicate scan repeated asset verification");
    };
    // The drain can finish before Nickel supplies the gadget. Cancelling
    // then restores storage and its asset check without exporting it.
    {
        const int releases = assetReleases, restores = assetRestores;
        kobalt::NativeLifecycle::beginUsb();
        const auto finish = drains.takeLast();
        finish();
        require(!available() && assetReleases == releases + 1,
                "USB preparation did not release storage before gadget handoff");
        finish();
        require(assetReleases == releases + 1,
                "A duplicate drain completion released storage twice before gadget handoff");
        kobalt::NativeLifecycle::disconnected();
        require(available() && assetRestores == restores + 1,
                "Cancelled gadget handoff stranded asset verification");
    }
    // A disconnect can arrive while the workflow's storage-release observer runs.
    {
        const auto released = lifecycle.storageReleased;
        const int restores = assetRestores;
        lifecycle.storageReleased = [&] {
            released();
            kobalt::NativeLifecycle::interceptUsb(usb);
            require(!handoffs, "USB gadget started before its pending workflow resumed");
            kobalt::NativeLifecycle::disconnected();
        };
        kobalt::NativeLifecycle::interceptUsbWorkflow(usb);
        drains.takeLast()();
        lifecycle.storageReleased = released;
        require(available() && !lifecycle.blocked() && assetRestores == restores + 1,
                "Disconnect during storage release did not restore the profile and assets");
        require(!workflows && !handoffs, "Disconnect during storage release started Nickel USB");
    }
    // Both native USB entry points must release the connection before handoff.
    for (bool fullWorkflow : { false, true }) {
        const int releasesBefore = assetReleases;
        QSemaphore entered, release;
        std::atomic_bool timedOut{ false };
        kobalt::storage::queueSleepSnapshotWork("held-snapshot", [&] {
            entered.release();
            timedOut = !release.tryAcquire(1, 5000);
        });
        require(entered.tryAcquire(1, 5000), "Snapshot did not start");
        std::atomic_bool savedNext{ false };
        if (fullWorkflow)
            kobalt::storage::queueSleepSnapshotWork("failed-snapshot",
                                                    [] { throw std::bad_alloc(); });
        kobalt::storage::queueSleepSnapshotWork("next-snapshot", [&] { savedNext = true; });
        if (!fullWorkflow)
            kobalt::storage::queueSleepSnapshotWork("next-snapshot", {});
        require(!kobalt::NativeLifecycle::canSuspend(), "Standby interrupted snapshot storage");
        if (fullWorkflow)
            kobalt::NativeLifecycle::interceptUsbWorkflow(usb);
        else
            kobalt::NativeLifecycle::interceptUsb(usb);
        // The reader's bounded final save still needs storage here.
        require(available(), "Pending USB blocked storage before the reader saved");
        require(kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
                "Pending USB blocked the reader's native final save");
        const auto finish = drains.takeLast();
        finish();
        require(assetReleases == releasesBefore,
                "USB released storage while a snapshot was pending");
        QEventLoop delivered;
        kobalt::storage::afterSleepSnapshotWork([&] { delivered.quit(); });
        QTimer::singleShot(5000, &delivered, &QEventLoop::quit);
        release.release();
        delivered.exec();
        require(!timedOut, "USB blocked the event thread on the snapshot");
        require(!savedNext, "Queued snapshot ran after USB took over");
        require(!available(), "USB preparation did not keep the profile closed");
        const int count = handoffs;
        finish();
        require(handoffs == count, "A duplicate completion repeated USB handoff");
        remount();
    }
    require(handoffs == 2 && workflows == 1, "USB entry points did not complete");
    require(argc == 2, "Expected a book with a cover");
    // The writer can post a cancelled preload while the GUI thread is
    // draining it. Its queued result still owns the inspected EPUB.
    {
        const QString path = QString::fromLocal8Bit(argv[1]);
        QSemaphore entered, release;
        std::atomic_bool posted{ false };
        kobalt::storage::RecordWriter preload;
        require(preload.tryPost([&] {
            const std::shared_ptr<kobalt::native::PublicationEndpoint> source =
                    kobalt::native::openLocalPublication(path);
            entered.release();
            if (!source || !release.tryAcquire(1, 5000))
                return false;
            posted = kobalt::qt::invoke(qApp, [source] { }, Qt::QueuedConnection);
            return posted.load();
        }),
                "Could not start the preload");
        require(entered.tryAcquire(1, 5000) && kobalt::test::openDescriptor(path) >= 0,
                "The preload did not hold the inspected book");
        kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
            if (event.value("event") == "operation-start"
                && event.value("operation") == "profile-database-drain")
                release.release();
        });
        QEventLoop delivered;
        bool closed = false;
        kobalt::nickel::ReaderEnvironment::releaseReaderStorage([&] {
            closed = kobalt::test::openDescriptor(path) < 0;
            delivered.quit();
        });
        QTimer::singleShot(5000, &delivered, &QEventLoop::quit);
        delivered.exec();
        kobalt::setDiagnosticObserver({});
        require(posted, "Preload did not queue its result during profile drain");
        require(closed, "The cancelled preload kept its book open through storage release");
    }
    // Both workers can outlive the reader that started them. Hold a real
    // write while the reader closes, including the book file for Activity.
    for (bool activity : { true, false }) {
        const auto cache = root.filePath(activity ? "covers" : "tiles");
        const int before = handoffs;
        const int releases = assetReleases;
        QSemaphore entered, release;
        std::atomic_bool timedOut{ false };
        kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
            if (event.value("event") == "operation-start"
                && event.value("operation") == "preview-write") {
                entered.release();
                timedOut = !release.tryAcquire(1, 5000);
            }
        });
        if (activity) {
            kobalt::library::CoverThumbnails covers(cache);
            covers.request({ { "book", QString::fromLocal8Bit(argv[1]) } }, QSize(32, 32),
                           [](const QString &, const QImage &, bool) { });
            require(entered.tryAcquire(1, 5000), "Activity cover write did not start");
        } else {
            kobalt::storage::PreviewStore tiles(cache);
            QImage tile(32, 32, QImage::Format_RGB32);
            tile.fill(Qt::white);
            tiles.insert("preset", tile);
            require(entered.tryAcquire(1, 5000), "Preview write did not start");
            tiles.insert("queued", tile);
        }
        kobalt::setDiagnosticObserver({});
        if (activity)
            kobalt::NativeLifecycle::interceptUsbWorkflow(usb);
        else
            kobalt::NativeLifecycle::interceptUsb(usb);
        QImage late(32, 32, QImage::Format_RGB32);
        late.fill(Qt::black);
        kobalt::storage::PreviewStore(cache).insert("late", late);
        drains.takeLast()();
        const bool waited = handoffs == before && assetReleases == releases;
        release.release();
        if (!waited)
            kobalt::storage::finishPreviewWork();
        QElapsedTimer timer;
        timer.start();
        while (handoffs == before && timer.elapsed() < 5000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        require(waited,
                activity ? "USB exported storage during an Activity cover write"
                         : "USB exported storage during a preset preview write");
        require(!timedOut && handoffs == before + 1, "USB blocked or lost its preview drain");
        remount();
        require(QDir(cache).entryList({ "*.preview" }, QDir::Files).size() == 1
                        && kobalt::storage::readPreview(cache, "late").isNull()
                        && (activity || !kobalt::storage::readPreview(cache, "preset").isNull()),
                "USB must finish only the preview write that had already started");
    }
    // Nickel can take a new connection while it still imports after the last one.
    // The profile is closed at that point, so the export can start again at once.
    {
        kobalt::NativeLifecycle::interceptUsb(usb);
        drains.takeLast()();
        emit usb->aboutToUnplug();
        require(!kobalt::NativeLifecycle::interceptUsbWorkflow(usb),
                "A new USB connection during the import was ignored");
        require(!kobalt::NativeLifecycle::interceptUsb(usb),
                "A new USB export during the import was ignored");
        emit usb->doneProcessing();
        require(!available() && lifecycle.storageBlocked(),
                "The end of the first import reopened storage during the second export");
        remount();
    }
    // Cancel while the asynchronous reader drain is pending. Its late result
    // must not block storage again, including when a newer USB request exists.
    for (bool fullWorkflow : { false, true }) {
        const int before = handoffs;
        if (fullWorkflow)
            kobalt::NativeLifecycle::interceptUsbWorkflow(usb);
        else
            kobalt::NativeLifecycle::interceptUsb(usb);
        const auto cancelled = drains.takeLast();
        const int releases = assetReleases, restores = assetRestores;
        kobalt::NativeLifecycle::disconnected();
        cancelled();
        require(assetReleases == releases && assetRestores == restores,
                "Cancelled USB cleanup changed asset verification");
        require(available() && !lifecycle.blocked() && handoffs == before,
                "Cancelled USB cleanup blocked the profile or exported storage");
        require(kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
                "Cancelled USB blocked native session retry");
        kobalt::NativeLifecycle::interceptUsbWorkflow(usb);
        const auto current = drains.takeLast();
        cancelled();
        require(available() && lifecycle.storageBlocked(),
                "A stale completion affected the newer USB request");
        require(!kobalt::NativeLifecycle::onboardSettingsAvailable(),
                "USB preparation must block the Wi-Fi settings check before export");
        require(assetReleases == releases && assetRestores == restores,
                "A stale USB completion changed the asset gate");
        current();
        remount();
    }
    // A failed queued write still drains and permits USB handoff. Nickel must
    // not wait forever because a save failed on a full or failing volume.
    require(kobalt::storage::profileTransaction(
                    profile,
                    [](QSqlDatabase &db) {
                        QSqlQuery query(db);
                        return query.exec(
                                "CREATE TRIGGER refuse_save BEFORE INSERT ON book_state BEGIN SELECT RAISE(ABORT,'test'); END");
                    }),
            "Cannot obstruct the final save");
    std::atomic_int saved{ -1 };
    kobalt::storage::RecordWriter writer;
    writer.post(
            [] {
                QJsonObject state;
                state["book"] = "failed-save";
                return kobalt::storage::writeBookState(kobalt::storage::Paths{ profile },
                                                       "failed-save", state);
            },
            [&](bool ok) { saved = ok ? 1 : 0; });
    const auto install = lifecycle.packagePermit();
    require(lifecycle.canRestartPackage(install), "A fresh update lost its restart permit");
    kobalt::NativeLifecycle::disconnected();
    require(lifecycle.canRestartPackage(install),
            "Unplugging a cable without a USB request refused the update restart");
    // An update can finish behind the sleep screen. Its restart waits for the wake.
    {
        int answers = 0;
        bool allowed = false;
        const auto ready = std::exchange(lifecycle.sleepViewReady, {});
        power->asleep = power->visible = true;
        emit power->aboutToSleep();
        QCoreApplication::processEvents();
        require(lifecycle.canRunScenarios(install), "Sleep cancelled a scenario");
        lifecycle.whenPackageCanRestart(install, [&](bool value) {
            ++answers;
            allowed = value;
        });
        require(answers == 0, "Sleep refused the restart of a finished update");
        wake();
        require(answers == 1 && allowed, "Waking did not continue the update restart");
        lifecycle.sleepViewReady = ready;
    }
    const int beforeFailure = handoffs;
    kobalt::NativeLifecycle::interceptUsb(usb);
    require(!lifecycle.canRunScenarios(install), "A scenario started during USB preparation");
    drains.takeLast()();
    require(saved == 0 && handoffs == beforeFailure + 1, "A failed save prevented USB handoff");
    remount();
    require(!lifecycle.canRestartPackage(install),
            "An update restart survived a complete USB export and remount");
    require(!lifecycle.canRunScenarios(install)
                    && lifecycle.canRunScenarios(lifecycle.packagePermit()),
            "A delayed scenario could not distinguish a USB cycle from a fresh start");
    bool refused = false;
    lifecycle.whenPackageCanRestart(install, [&](bool allowed) { refused = !allowed; });
    require(refused, "A stale update restart was left waiting");
    // Power-off supersedes a pending USB drain. A cable disconnect cannot
    // release the shutdown's storage barrier.
    QSemaphore enteredSnapshot, releaseSnapshot;
    std::atomic_bool snapshotTimedOut{ false };
    kobalt::storage::queueSleepSnapshotWork("power-off", [&] {
        enteredSnapshot.release();
        snapshotTimedOut = !releaseSnapshot.tryAcquire(1, 5000);
    });
    require(enteredSnapshot.tryAcquire(1, 5000), "Snapshot did not start");
    kobalt::NativeLifecycle::interceptUsb(usb);
    const auto abandoned = drains.takeLast();
    std::atomic_int saves{ 0 };
    int reportedSaves = -1;
    lifecycle.batteryWriteStats = [&](QJsonObject &) { reportedSaves = saves.load(); };
    lifecycle.saveBatteryHistory = [&](const std::atomic_bool &) {
        require(QThread::currentThread() != QCoreApplication::instance()->thread(),
                "Battery history blocked the GUI thread");
        ++saves;
    };
    lifecycle.prepareShutdown = [](kobalt::NativeLifecycle::Shutdown, std::function<void()> ready) {
        ready();
    };
    power->asleep = true;
    emit power->aboutToSleep();
    power->visible = true;
    kobalt_power_off(power, false);
    require(!shutdowns, "Power-off interrupted snapshot storage");
    require(saves == 0, "Battery history ran before the shutdown drain");
    kobalt::NativeLifecycle::disconnected();
    abandoned();
    require(!shutdowns, "An abandoned USB completion continued power-off");
    QEventLoop delivered;
    kobalt::storage::afterSleepSnapshotWork([&] { delivered.quit(); });
    QTimer::singleShot(5000, &delivered, &QEventLoop::quit);
    releaseSnapshot.release();
    delivered.exec();
    require(!snapshotTimedOut, "Power-off waited for the snapshot on the event thread");
    // The profile closes on its writer, then Nickel continues.
    QElapsedTimer closing;
    closing.start();
    while (!shutdowns && closing.elapsed() < 5000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    require(sleepHandoffs == 3, "A queued sleep handoff crossed power-off");
    require(shutdowns == 1 && !available(), "USB cancellation reopened storage during shutdown");
    require(saves == 1, "Shutdown did not save battery history once");
    require(reportedSaves == 1, "Shutdown timing omitted the final battery save");
    require(!kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
            "USB cancellation reopened native saves during shutdown");
    kobalt::storage::reopenProfile();
    kobalt::storage::closeProfile();
    kobalt::pauseDiagnostics(true);

    owner.reset();
    // Closing an interrupted update warning must leave the old reader locked
    // out even when USB is cancelled or the computer returns the storage.
    {
        kobalt::NativeLifecycle changed(nullptr);
        changed.prepareUsb = [](std::function<void()> ready) { ready(); };
        changed.holdChangedPackage();
        require(!available(), "A changed package did not block profile access");
        kobalt::NativeLifecycle::beginUsb();
        kobalt::NativeLifecycle::disconnected();
        require(!available(), "USB cancellation reopened the old reader's profile");
        const int before = handoffs;
        kobalt::NativeLifecycle::interceptUsb(usb);
        require(handoffs == before + 1, "Changed package blocked USB access");
        emit usb->aboutToUnplug();
        emit usb->doneProcessing();
        require(!changed.storageBlocked() && !available(),
                "USB remount reopened the old reader's profile");
    }
    kobalt::storage::reopenProfile();

    // A stock shutdown wins over either USB signal, also across coordinator startup.
    require(!kobalt::NativeLifecycle::interceptUsb(usb), "Stock USB should continue in Nickel");
    emit usb->aboutToUnplug();
    require(!kobalt::NativeLifecycle::interceptShutdown(
                    usb, kobalt::NativeLifecycle::Shutdown::PowerOff),
            "Stock power-off should continue in Nickel");
    kobalt::NativeLifecycle::disconnected();
    emit usb->doneProcessing();
    kobalt::NativeLifecycle late(nullptr);
    require(late.storageBlocked() && !kobalt::NativeLifecycle::nativeSessionSaveAllowed(),
            "USB completion or a new coordinator reopened storage during stock power-off");

    // The USB drain starts the engine worker. Its join runs on aboutToQuit.
    QTimer::singleShot(0, &app, &QCoreApplication::quit);
    return app.exec();
}

#include "native_lifecycle.moc"
