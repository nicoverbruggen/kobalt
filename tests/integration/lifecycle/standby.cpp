#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

// An accepted highlight must finish saving with the sleep pause still requested.
void ReaderLifecycleTests::sleepFinishesHighlightSave_data()
{
    QTest::addColumn<int>("stage");
    QTest::newRow("selection-only") << 0;
    QTest::newRow("prepare-range") << 1;
    QTest::newRow("save-text") << 2;
}

void ReaderLifecycleTests::sleepFinishesHighlightSave()
{
    QFETCH(int, stage);
    const auto paths = testPaths();
    bool suspended = false;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&] { return suspended; };
    };
    CloseHost cleanup{ host };
    const auto release = std::make_shared<QSemaphore>();
    const auto entered = std::make_shared<QSemaphore>();
    const auto resume = qScopeGuard([&] {
        release->release(2);
        engineActivity().pause(false);
    });
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVector<SearchHit> hits;
    bool done = false;
    host.session()->search("reader", [&](SearchBatch batch) {
        hits += batch.hits;
        done = batch.done;
    });
    QTRY_VERIFY(done && !hits.isEmpty());
    QVector<QRect> rects;
    done = false;
    host.session()->rangeRects(hits.first().start, hits.first().end, [&](QVector<QRect> value) {
        rects = value;
        done = true;
    });
    QTRY_VERIFY(done && !rects.isEmpty());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    page->annotationRequested();
    page->held(rects.first().center());
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    page->tapped(rects.first().center() + QPoint(0, page->topHeight()));
    QPushButton *save = nullptr;
    QTRY_VERIFY((save = host.window()->findChild<QPushButton *>("annotationSave"))
                && save->isVisible());
    QTRY_VERIFY(!host.window()->pendingStorageSave());
    auto barrier = [=] {
        qt::invoke(
                engineWorker(),
                [=] {
                    entered->release();
                    release->acquire();
                },
                Qt::QueuedConnection);
    };
    barrier();
    QTRY_VERIFY(entered->available() == 1);
    if (stage) {
        save->click();
        QVERIFY(host.window()->pendingStorageSave());
    }
    if (stage == 2) {
        // The range reply queues the text query behind this second barrier.
        barrier();
        release->release();
        QTRY_VERIFY(entered->available() == 2);
    }
    engineActivity().pause(true);
    suspended = true;
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    release->release();
    QTRY_VERIFY(!host.window()->pendingStorageSave());
    QTRY_VERIFY(engineActivity().quiescent());
    QVERIFY(!host.window()->pendingNetworkSync());
    if (stage)
        QVERIFY(storage::profileHasUnsyncedWrites());
    QTRY_VERIFY(host.window()->flushBeforeStandby());
    QVERIFY(!storage::profileHasUnsyncedWrites());
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    HighlightStore store(paths.annotations(), identity, host.session()->sourceHash(), "test",
                         paths.database());
    QVERIFY(store.load());
    QCOMPARE(store.highlights().size(), stage ? 1 : 0);
    if (stage)
        QVERIFY(store.highlights().first().text.contains("reader"));
    // With the save finished, subsequent engine work must remain parked.
    const auto replied = std::make_shared<bool>(false);
    host.session()->rangeRects(hits.first().start, hits.first().end,
                               [replied](QVector<QRect>) { *replied = true; });
    QTest::qWait(50);
    QVERIFY(!*replied);
    engineActivity().pause(false);
    suspended = false;
    host.window()->wakeReader();
    QTRY_VERIFY(*replied);
    host.shutdown();
    QTRY_VERIFY(host.idle());
    QVERIFY(store.load());
    QCOMPARE(store.highlights().size(), stage ? 1 : 0);
}

void ReaderLifecycleTests::readerStandbySetting_data()
{
    QTest::addColumn<QJsonValue>("saved");
    QTest::addColumn<bool>("supported");
    QTest::addColumn<bool>("disabled");
    QTest::newRow("default") << QJsonValue() << true << false;
    QTest::newRow("enabled") << QJsonValue(false) << true << false;
    QTest::newRow("disabled") << QJsonValue(true) << true << true;
    QTest::newRow("invalid") << QJsonValue("true") << true << false;
    QTest::newRow("unsupported") << QJsonValue(true) << false << false;
}

void ReaderLifecycleTests::readerStandbySetting()
{
    QFETCH(QJsonValue, saved);
    QFETCH(bool, supported);
    QFETCH(bool, disabled);
    auto paths = testPaths();
    QJsonObject preferences{ { "schema", 1 } };
    if (!saved.isNull())
        preferences["disable_reader_standby"] = saved;
    QVERIFY(storage::writeJson(paths.preferences(), preferences));
    bool suspended = false;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.readerStandbySupported = supported;
        services.lifecycle.suspended = [&] { return suspended; };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    QTRY_VERIFY(!host.book()->savesPending());
    QTRY_COMPARE(host.window()->flushBeforeStandby(), !disabled);
    // Explicit sleep must still reach the native suspend path.
    suspended = true;
    QTRY_VERIFY(host.window()->flushBeforeStandby());
    suspended = false;
    QTRY_COMPARE(host.window()->flushBeforeStandby(), !disabled);
    host.window()->hide();
    QTRY_VERIFY(host.window()->flushBeforeStandby());
    host.window()->show();
    QTRY_COMPARE(host.window()->flushBeforeStandby(), !disabled);
    host.shutdown();
    QTRY_VERIFY(host.idle());
}

// Checks when opening a book asks the host to turn Wi-Fi off: each account and schedule, the saver setting and Bluetooth.
void ReaderLifecycleTests::wifiPowerSaver_data()
{
    QTest::addColumn<QString>("account");
    QTest::addColumn<QJsonValue>("setting");
    QTest::addColumn<bool>("bluetooth");
    QTest::addColumn<bool>("expected");
    const QJsonValue on(true);
    QTest::newRow("no-account") << "none" << on << false << true;
    QTest::newRow("manual-sync") << "manual" << on << false << true;
    QTest::newRow("automatic") << "default" << on << false << false;
    QTest::newRow("automatic-never-while-reading") << "never" << on << false << false;
    QTest::newRow("automatic-turn-on-wifi") << "wake" << on << false << false;
    QTest::newRow("setting-default") << "none" << QJsonValue() << false << true;
    QTest::newRow("setting-off") << "none" << QJsonValue(false) << false << false;
    QTest::newRow("bluetooth-on") << "none" << on << true << false;
}

// The first page takes input before the host receives the power-saving request.
void ReaderLifecycleTests::wifiPowerSaver()
{
    QFETCH(QString, account);
    QFETCH(QJsonValue, setting);
    QFETCH(bool, bluetooth);
    QFETCH(bool, expected);
    QTcpServer stalled;
    QVERIFY(stalled.listen(QHostAddress::LocalHost));
    auto paths = testPaths();
    if (setting.isBool())
        QVERIFY(storage::writePreferences(paths.preferences(),
                                          { { "turn_off_wifi_on_open", setting } }));
    if (account != "none") {
        QJsonObject saved{ { "schema", 1 },
                           { "server", QString("https://127.0.0.1:%1").arg(stalled.serverPort()) },
                           { "username", "test-reader" },
                           { "key", QString(32, 'a') },
                           { "device_id", "test-device" },
                           { "automatic", account != "manual" } };
        if (account != "default" && account != "manual") {
            for (const auto *key : { "sync_on_open", "sync_on_sleep_wake", "sync_on_close" })
                saved[key] = false;
            saved["sync_interval_minutes"] = account == "never" ? kosync::neverWhileReading : 15;
            saved["wake_wifi"] = account == "wake";
        } else
            saved["sync_on_open"] = false;
        QVERIFY(storage::writeJson(paths.syncAccount(), saved));
    }
    auto network = std::make_shared<SyncNetworkState>();
    int requests = 0;
    std::function<void(bool)> answer;
    QPointer<QObject> holdOwner;
    std::function<bool()> holding;
    QList<bool> switches;
    bool accept = false;
    std::function<void(WifiStatus)> report;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.integrations.syncNetwork = [network] {
            return std::make_unique<TestSyncNetwork>(network);
        };
        services.integrations.kosyncSleepWake = services.integrations.kosyncWifiControl = true;
        services.hardware.observeBluetooth =
                [bluetooth](QObject *, std::function<void(BluetoothStatus)> changed) {
                    if (bluetooth)
                        changed({ true, false });
                };
        services.hardware.turnOffWifi = [&](QObject *, WifiPowerMoment moment,
                                            std::function<void(bool)> done) {
            if (moment == WifiPowerMoment::Sleep) {
                done(true);
                return;
            }
            ++requests;
            QCOMPARE(moment, WifiPowerMoment::Opening);
            answer = std::move(done);
        };
        services.hardware.holdWifiOff = [&](QObject *owner, std::function<bool()> decision) {
            holdOwner = owner;
            holding = std::move(decision);
        };
        services.hardware.radios = [] { return RadioCapabilities{ true, false, false }; };
        services.hardware.observeWifi = [&](QObject *, std::function<void(WifiStatus)> changed) {
            report = std::move(changed);
            report({});
        };
        services.hardware.setWifi = [&](bool on) {
            switches.append(on);
            return accept;
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    // The same rules apply to the host's automatic wake reconnect.
    QCOMPARE(holdOwner.data(), static_cast<QObject *>(host.window()));
    QVERIFY(holding);
    QVERIFY(!holding());
    bool presented = false, ready = false;
    host.window()->preparePresentation([&](bool value) {
        presented = true;
        ready = value;
    });
    QCOMPARE(requests, 0);
    QVERIFY(presented && ready);
    QCOMPARE(network->requests, 0);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QCOMPARE(holding(), expected);
    if (expected) {
        QPointer<QTimer> timer;
        QTRY_VERIFY((timer = host.window()->findChild<QTimer *>("openingWifiTimer")));
        QVERIFY(timer->isActive());
        QTest::keyPress(host.window(), Qt::Key_Shift);
        QVERIFY(!timer->isActive());
        QCOMPARE(requests, 0);
        QTest::keyRelease(host.window(), Qt::Key_Shift);
        QVERIFY(timer->isActive());
        if (account == "manual") {
            host.window()->hide();
            QVERIFY(!timer);
            QCOMPARE(requests, 0);
            return;
        }
        QTRY_COMPARE(requests, 1);
        QVERIFY(host.window()->readyForPresentation());
        QVERIFY(answer);
        answer(true);
    } else {
        QCOMPARE(requests, 0);
        QVERIFY(!host.window()->findChild<QTimer *>("openingWifiTimer"));
    }
    if (setting.isNull()) {
        auto *panel = openSettings(host);
        QVERIFY(panel);
        auto *connections = panel->findChild<QPushButton *>("settingsConnections");
        QVERIFY(connections);
        connections->click();
        auto *wifi = host.window()->findChild<QCheckBox *>("connectionsWifi");
        QVERIFY(wifi);
        wifi->click();
        QTRY_COMPARE(switches.size(), 1);
        QVERIFY(holding());
        accept = true;
        wifi->click();
        QTRY_COMPARE(switches.size(), 2);
        QVERIFY(!holding());
        WifiStatus on;
        on.enabled = true;
        report(on);
        wifi->click();
        QTRY_COMPARE(switches, QList<bool>({ true, true, false }));
        QVERIFY(holding());
    }
    if (account == "none") {
        host.window()->sleepReader();
        host.window()->sleepViewReady();
        QCOMPARE(holding(), expected);
        host.window()->cancelWake();
        QVERIFY(!holding());
        host.window()->wakeReader();
        QTRY_COMPARE(holding(), expected);
    }
    // Hiding the graphics view alone leaves its proxy widget visible.
    host.window()->hide();
    QVERIFY(!holding());
}

// A periodic sync may turn on Wi-Fi only when the schedule allows it. Three
// failed background connections stop further tries until Sync now. Every
// sync that asked for Wi-Fi silently releases it when it ends, whether it
// connected or not; Sync now does not.
void ReaderLifecycleTests::kosyncBackgroundWifi()
{
    QTcpServer stalled;
    QVERIFY(stalled.listen(QHostAddress::LocalHost));
    QSignalSpy attempts(&stalled, &QTcpServer::newConnection);
    auto paths = testPaths();
    QVERIFY(storage::writeJson(
            paths.syncAccount(),
            { { "schema", 1 },
              { "server", QString("https://127.0.0.1:%1").arg(stalled.serverPort()) },
              { "username", "test-reader" },
              { "key", QString(32, 'a') },
              { "device_id", "test-device" },
              { "automatic", true },
              { "sync_interval_minutes", 5 },
              { "wake_wifi", true } }));
    auto network = std::make_shared<SyncNetworkState>();
    qint64 clock = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [network, &clock](ReaderHostServices &services) {
        services.integrations.syncNetwork = [network] {
            return std::make_unique<TestSyncNetwork>(network);
        };
        services.integrations.kosyncSleepWake = services.integrations.kosyncWifiControl = true;
        services.lifecycle.monotonicMilliseconds = [&clock] { return clock; };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    bool prepared = false;
    host.window()->preparePresentation([&](bool ready) { prepared = ready; });
    QTRY_VERIFY_WITH_TIMEOUT(prepared, 1500);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QPointer<QWidget> popup;
    QTRY_VERIFY((popup = host.window()->findChild<QWidget *>("kosyncOpening"))
                && popup->isVisible());
    QVERIFY(click(canvas, popup->findChild<QPushButton *>("kosyncCancel")));
    QCOMPARE(network->requests, 1);
    QVERIFY(buildKosyncPage(host));
    QCOMPARE(network->requests, 1);
    // A page turn syncs once five minutes have passed since the last sync.
    int direction = 1;
    const auto readOn = [&](double minutes) {
        clock += qint64(minutes * 60000);
        QVERIFY(host.session()->turn(direction));
        direction = -direction;
        QTRY_VERIFY(!host.session()->busy());
        QCoreApplication::processEvents();
    };
    readOn(4);
    QCOMPARE(network->requests, 1);
    const auto fail = [&] {
        QVERIFY(bool(network->completed));
        auto completed = std::move(network->completed);
        network->completed = {};
        completed(false);
    };
    // A connection that never answers ends at the sync deadline and
    // counts as a failure, like one that reports failure.
    readOn(5);
    QCOMPARE(network->requests, 2);
    QVERIFY(!network->interactive);
    QVERIFY(runKosyncDeadline(host.window()));
    QTRY_VERIFY(!network->completed);
    for (int attempt = 2; attempt <= kosync::backgroundConnectionLimit; ++attempt) {
        readOn(5);
        QCOMPARE(network->requests, 1 + attempt);
        QVERIFY(!network->interactive);
        fail();
    }
    readOn(5);
    QCOMPARE(network->requests, 1 + kosync::backgroundConnectionLimit);
    // The skipped opening sync and each failed periodic one.
    QCOMPARE(network->releases, 1 + kosync::backgroundConnectionLimit);
    // Sync now resets the count and the next periodic sync tries again.
    host.window()->findChild<QPushButton *>("kosyncNow")->click();
    QCOMPARE(network->requests, 2 + kosync::backgroundConnectionLimit);
    QVERIFY(network->interactive);
    fail();
    QCOMPARE(network->releases, 1 + kosync::backgroundConnectionLimit);
    readOn(5);
    QCOMPARE(network->requests, 3 + kosync::backgroundConnectionLimit);
    QVERIFY(!network->interactive);
    network->connected = true;
    auto completed = std::move(network->completed);
    network->completed = {};
    completed(true);
    // The stalled server ends the exchange at its deadline. Run it once
    // the request has reached the server.
    QTRY_VERIFY(attempts.count() > 0);
    QCOMPARE(network->releases, 1 + kosync::backgroundConnectionLimit);
    QVERIFY(runKosyncDeadline(host.window()));
    QTRY_COMPARE(network->releases, 2 + kosync::backgroundConnectionLimit);
    network->connected = false;
    // Without permission to turn on Wi-Fi, a periodic sync stays local.
    host.window()->findChild<QPushButton *>("kosyncAutomatic")->click();
    auto *sheet = host.window()->findChild<QWidget *>("kosyncAutomaticPopup");
    QVERIFY(sheet);
    sheet->findChild<QPushButton *>("kosyncSchedule")->click();
    sheet->findChild<QPushButton *>("kosyncWifiWait")->click();
    sheet->findChild<QPushButton *>("kosyncScheduleClose")->click();
    sheet->findChild<QPushButton *>("kosyncAutomaticClose")->click();
    QCOMPARE(kosync::Client(paths.syncAccount()).schedule().wakeWifi, false);
    const auto requests = network->requests;
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    status->setText("unchanged");
    readOn(5);
    QCOMPARE(network->requests, requests);
    QCOMPARE(status->text(), strings::get("kosync.no_connection"));
    // Time alone does not sync: a refresh long after the interval, without
    // a new position, does nothing.
    status->setText("unchanged");
    clock += 61 * 60000;
    host.window()->refreshHostPresentation();
    QCoreApplication::processEvents();
    QCOMPARE(status->text(), QString("unchanged"));
    // Every page: a turn syncs only when 30 seconds have passed since the last sync.
    host.window()->findChild<QPushButton *>("kosyncAutomatic")->click();
    sheet = host.window()->findChild<QWidget *>("kosyncAutomaticPopup");
    QVERIFY(sheet);
    sheet->findChild<QPushButton *>("kosyncSchedule")->click();
    sheet->findChild<QPushButton *>("kosyncInterval")->click();
    auto *intervals = host.window()->findChild<QWidget *>("kosyncIntervalPopup");
    QVERIFY(intervals);
    intervals->findChild<QAbstractButton *>("kosyncInterval_0")->click();
    sheet->findChild<QPushButton *>("kosyncScheduleClose")->click();
    sheet->findChild<QPushButton *>("kosyncAutomaticClose")->click();
    QCOMPARE(kosync::Client(paths.syncAccount()).schedule().minutes, 0);
    readOn(1);
    QCOMPARE(status->text(), strings::get("kosync.no_connection"));
    status->setText("unchanged");
    readOn(0.4);
    QCOMPARE(status->text(), QString("unchanged"));
    readOn(0.2);
    QCOMPARE(status->text(), strings::get("kosync.no_connection"));
    QCOMPARE(network->requests, requests);
}

// Checks that opening, wake and periodic syncs release their Wi-Fi request however they end, and that Sync now does not.
void ReaderLifecycleTests::kosyncWifiRelease_data()
{
    QTest::addColumn<QString>("scenario");
    for (const auto *scenario : { "opening-skip", "opening-failure", "wake-end", "wake-skip",
                                  "wake-close", "periodic-close" })
        QTest::newRow(scenario) << QString::fromLatin1(scenario);
}

// An opening, wake or periodic sync asks for Wi-Fi silently. When it ends,
// whether it succeeded, failed, reached its deadline, was skipped or was
// cancelled by close, it releases the Wi-Fi it asked for. The network
// controller turns Wi-Fi off only when that request turned it on. Sync now
// leaves Wi-Fi as it is.
void ReaderLifecycleTests::kosyncWifiRelease()
{
    QFETCH(QString, scenario);
    QTcpServer stalled;
    QVERIFY(stalled.listen(QHostAddress::LocalHost));
    QSignalSpy attempts(&stalled, &QTcpServer::newConnection);
    auto paths = testPaths();
    const bool opening = scenario.startsWith("opening");
    QVERIFY(storage::writeJson(
            paths.syncAccount(),
            { { "schema", 1 },
              { "server", QString("https://127.0.0.1:%1").arg(stalled.serverPort()) },
              { "username", "test-reader" },
              { "key", QString(32, 'a') },
              { "device_id", "test-device" },
              { "automatic", true },
              { "sync_interval_minutes", 5 },
              { "wake_wifi", true },
              { "sync_on_open", opening },
              { "sync_on_sleep_wake", true },
              { "sync_on_close", false } }));
    auto network = std::make_shared<SyncNetworkState>();
    qint64 clock = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [network, &clock](ReaderHostServices &services) {
        services.integrations.syncNetwork = [network] {
            return std::make_unique<TestSyncNetwork>(network);
        };
        services.integrations.kosyncSleepWake = services.integrations.kosyncWifiControl = true;
        services.lifecycle.monotonicMilliseconds = [&clock] { return clock; };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    const auto complete = [&](bool connected) {
        QVERIFY(bool(network->completed));
        auto completed = std::move(network->completed);
        network->completed = {};
        network->connected = connected;
        completed(connected);
    };
    bool prepared = false;
    host.window()->preparePresentation([&](bool ready) { prepared = ready; });
    QCOMPARE(network->requests, opening ? 1 : 0);
    QVERIFY(!network->interactive);
    // A failed connection ends the opening sync under the loading screen.
    if (scenario == "opening-failure") {
        complete(false);
        QCOMPARE(network->releases, 1);
    }
    QTRY_VERIFY_WITH_TIMEOUT(prepared, 1500);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    const auto skip = [&] {
        QPointer<QWidget> popup;
        QTRY_VERIFY((popup = host.window()->findChild<QWidget *>("kosyncOpening"))
                    && popup->isVisible());
        QVERIFY(click(canvas, popup->findChild<QPushButton *>("kosyncCancel")));
        QTRY_VERIFY(!popup || !popup->isVisible());
    };
    const auto close = [&] {
        host.shutdown();
        QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
    };
    if (scenario == "opening-failure") {
        QCOMPARE(network->releases, 1);
    } else if (scenario == "opening-skip") {
        skip();
        QCOMPARE(network->releases, 1);
        // Sync now leaves Wi-Fi as it is, whether it connects or not.
        QVERIFY(buildKosyncPage(host));
        auto *sync = host.window()->findChild<QPushButton *>("kosyncNow");
        QVERIFY(sync);
        sync->click();
        QCOMPARE(network->requests, 2);
        QVERIFY(network->interactive);
        complete(true);
        skip();
        sync->click();
        QCOMPARE(network->requests, 3);
        QVERIFY(network->interactive);
        complete(false);
        QCOMPARE(network->releases, 1);
    } else if (scenario.startsWith("wake")) {
        host.window()->sleepReader();
        host.window()->wakeReader();
        QTRY_COMPARE(network->requests, 1);
        QVERIFY(!network->interactive);
        QCOMPARE(network->releases, 0);
        if (scenario == "wake-end") {
            // The stalled server ends the exchange at the sync deadline.
            // Run it once the request has reached the server.
            complete(true);
            QTRY_VERIFY(attempts.count() > 0);
            QCOMPARE(network->releases, 0);
            QVERIFY(runKosyncDeadline(host.window()));
            QTRY_COMPARE(network->releases, 1);
        } else if (scenario == "wake-skip") {
            skip();
            QCOMPARE(network->releases, 1);
        } else {
            close();
            QCOMPARE(network->releases, 1);
        }
    } else {
        // The skipped opening sync starts the interval once the first page is shown.
        QTRY_VERIFY(!host.session()->busy());
        QCoreApplication::processEvents();
        clock += 6 * 60000;
        QVERIFY(host.session()->turn(1));
        QTRY_VERIFY(!host.session()->busy());
        QCoreApplication::processEvents();
        QCOMPARE(network->requests, 1);
        QVERIFY(!network->interactive);
        QCOMPARE(network->releases, 0);
        close();
        QCOMPARE(network->releases, 1);
    }
}

// Checks that the Wi-Fi power saver turns Wi-Fi off only after the sleep sync, and that wake drops the request.
void ReaderLifecycleTests::wifiPowerSaverAtSleep_data()
{
    QTest::addColumn<QJsonValue>("setting");
    QTest::addColumn<bool>("expected");
    QTest::newRow("saver-on") << QJsonValue(true) << true;
    QTest::newRow("saver-default") << QJsonValue() << true;
    QTest::newRow("saver-off") << QJsonValue(false) << false;
}

// At sleep the power saver asks the host to turn Wi-Fi off as soon as the
// sleep sync has ended, also with automatic KOSync. KOSync itself leaves
// a connection it did not open alone. Wake drops an unanswered request.
void ReaderLifecycleTests::wifiPowerSaverAtSleep()
{
    QFETCH(QJsonValue, setting);
    QFETCH(bool, expected);
    QTcpServer stalled;
    QVERIFY(stalled.listen(QHostAddress::LocalHost));
    auto paths = testPaths();
    if (setting.isBool())
        QVERIFY(storage::writePreferences(paths.preferences(),
                                          { { "turn_off_wifi_on_open", setting } }));
    QVERIFY(storage::writeJson(
            paths.syncAccount(),
            { { "schema", 1 },
              { "server", QString("https://127.0.0.1:%1").arg(stalled.serverPort()) },
              { "username", "test-reader" },
              { "key", QString(32, 'a') },
              { "device_id", "test-device" },
              { "automatic", true },
              { "wake_wifi", true },
              { "sync_on_open", false },
              { "sync_on_sleep_wake", true },
              { "sync_on_close", false } }));
    // Wi-Fi is already on, so the sleep sync can use it.
    auto network = std::make_shared<SyncNetworkState>();
    network->connected = true;
    int requests = 0;
    QPointer<QObject> context;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.integrations.syncNetwork = [network] {
            return std::make_unique<TestSyncNetwork>(network);
        };
        services.integrations.kosyncSleepWake = services.integrations.kosyncWifiControl = true;
        services.hardware.turnOffWifi = [&](QObject *request, WifiPowerMoment moment,
                                            std::function<void(bool)>) {
            ++requests;
            QCOMPARE(moment, WifiPowerMoment::Sleep);
            context = request;
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    bool presented = false;
    host.window()->preparePresentation([&](bool ready) { presented = ready; });
    QVERIFY(presented);
    // Automatic KOSync keeps Wi-Fi on while the book is open.
    QCOMPARE(requests, 0);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(buildKosyncPage(host));
    QCOMPARE(requests, 0);
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    status->setText("unchanged");
    host.window()->sleepReader();
    // The sleep sync sends the position first; the stalled server ends it
    // at its budget.
    QVERIFY(host.window()->pendingNetworkSync());
    QCOMPARE(requests, 0);
    QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.timeout_error"), 3000);
    QCOMPARE(requests, expected ? 1 : 0);
    if (expected)
        QVERIFY(context);
    QCOMPARE(network->requests, 0);
    QCOMPARE(network->releases, 0);
    host.window()->wakeReader();
    QVERIFY(!context);
}
