#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

// Checks that settings that become unusable while a book is open do not fail the close and stay unchanged.
void ReaderLifecycleTests::closeWithUnusableSettings()
{
    QTemporaryDir root;
    auto paths = testPaths();
    paths.directory = root.path();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy() && !host.book()->savesPending());
    // Settings that become unusable while a book is open skip the layout
    // memory. The reading position still saves, and the file is kept.
    const QByteArray future = "{\"schema\":2}";
    {
        QFile settings(paths.preferences());
        QVERIFY(settings.open(QIODevice::WriteOnly | QIODevice::Truncate)
                && settings.write(future) == future.size());
    }
    QVERIFY(host.session()->setVerticalMargins(readingPixels(40)));
    QTRY_VERIFY(!host.session()->busy());
    QJsonObject snapshot;
    QVERIFY(host.book()->checkpoint(&snapshot));
    bool done = false, saved = false;
    host.book()->checkpointForClose([&](bool result) {
        done = true;
        saved = result;
    });
    QTRY_VERIFY(done);
    QVERIFY(saved);
    QFile settings(paths.preferences());
    QVERIFY(settings.open(QIODevice::ReadOnly));
    QCOMPARE(settings.readAll(), future);
}

void ReaderLifecycleTests::automaticUpdateOnOpen_data()
{
    QTest::addColumn<bool>("enabled");
    QTest::addColumn<bool>("connected");
    QTest::addColumn<QString>("lastCheck");
    QTest::addColumn<int>("requests");
    QTest::newRow("default-off") << false << true << QString() << 0;
    QTest::newRow("offline") << true << false << QString() << 0;
    QTest::newRow("already-checked") << true << true << QStringLiteral("2026-11-24") << 0;
    QTest::newRow("trial-not-now") << true << true << QStringLiteral("2026-11-23") << 1;
    QTest::newRow("not-now") << true << true << QStringLiteral("2026-11-23") << 1;
    QTest::newRow("update-now") << true << true << QStringLiteral("2026-11-23") << 1;
    QTest::newRow("viewer-not-now") << true << true << QStringLiteral("2026-11-23") << 1;
    QTest::newRow("viewer-update-now") << true << true << QStringLiteral("2026-11-23") << 1;
    QTest::newRow("viewer-error-first") << true << true << QStringLiteral("2026-11-23") << 1;
    QTest::newRow("viewer-error-last") << true << true << QStringLiteral("2026-11-23") << 1;
    QTest::newRow("viewer-suspended") << true << true << QStringLiteral("2026-11-23") << 1;
}

// Check that a connected reader only checks once a day after opt-in and never installs automatically.
void ReaderLifecycleTests::automaticUpdateOnOpen()
{
    QFETCH(bool, enabled);
    QFETCH(bool, connected);
    QFETCH(QString, lastCheck);
    QFETCH(int, requests);
    const auto paths = testPaths();
    const bool trial = QByteArray(QTest::currentDataTag()) == "trial-not-now";
    QJsonObject prefs{ { "update_channel", "nightly" },
                       { "last_automatic_update_check", lastCheck } };
    if (enabled)
        prefs.insert("automatic_update_checks", true);
    QVERIFY(storage::writePreferences(paths.preferences(), prefs));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    std::function<void()> acceptTrial;
    int shutdowns = 0;
    int checks = 0;
    UpdateOffer pending;
    int installs = 0;
    bool suspended = false;
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&] { return suspended; };
        services.lifecycle.firstPagePainted = [&](std::function<void()> done) {
            acceptTrial = done;
        };
        if (!requests)
            services.lifecycle.startupNotice = { "Reader opened", "First page painted",
                                                 "firstPagePainted" };
        services.lifecycle.localDateTime = [] {
            return QDateTime(QDate(2026, 11, 24), QTime(10, 0));
        };
        services.hardware.observeWifi = [&](QObject *, std::function<void(WifiStatus)> changed) {
            changed({ connected, connected, -1 });
        };
        services.hardware.turnOffWifi = [&](QObject *, std::function<void(bool)> done) {
            ++shutdowns;
            done(connected);
        };
        services.integrations.otaTrial = trial;
        services.integrations.checkForUpdate = [&](UpdateChannel channel, UpdateCheckMode mode,
                                                   UpdateOffer offer) {
            ++checks;
            QCOMPARE(channel, trial ? UpdateChannel::Trial : UpdateChannel::Nightly);
            QCOMPARE(mode, UpdateCheckMode::Automatic);
            pending = std::move(offer);
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QVERIFY(!acceptTrial);
    bool presented = false;
    host.window()->preparePresentation([&](bool ready) { presented = ready; });
    QTRY_VERIFY(presented);
    QCOMPARE(shutdowns, 0);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(acceptTrial);
    QCOMPARE(checks, 0);
    QCOMPARE(shutdowns, 0);
    const QByteArray scenario(QTest::currentDataTag());
    const bool failWrite = scenario.startsWith("viewer-error-");
    if (failWrite)
        QVERIFY(storage::writeJson(paths.preferences(), { { "schema", 2 } }));
    const auto restore = qScopeGuard([&] {
        if (failWrite)
            storage::writeJson(paths.preferences(), prefs);
    });
    acceptTrial();
    if (!requests)
        QTRY_VERIFY(host.window()->findChild<QWidget *>("firstPagePainted"));
    QTRY_COMPARE(checks, requests);
    if (requests) {
        if (!failWrite) {
            QTRY_COMPARE(storage::readPreferences(paths.preferences())
                                 .object.value("last_automatic_update_check")
                                 .toString(),
                         QStringLiteral("2026-11-24"));
        }
        QVERIFY(pending);
        ImageViewer *viewer = nullptr;
        if (scenario.startsWith("viewer-")) {
            viewer =
                    dynamic_cast<ImageViewer *>(host.window()->findChild<QWidget *>("imageViewer"));
            QVERIFY(viewer);
            viewer->setGeometry(host.window()->rect());
            viewer->open();
            QVERIFY(viewer->isVisible());
        }
        const auto confirm = [&] {
            return host.window()->findChild<QPushButton *>("settingsWriteErrorConfirm");
        };
        const auto dismissError = [&] {
            QTRY_VERIFY(confirm() && confirm()->isVisible());
            QVERIFY(click(canvas, confirm()));
            QTRY_VERIFY(!confirm());
            QCOMPARE(storage::readJson(paths.preferences()).value("schema").toInt(), 2);
        };
        if (scenario == "viewer-error-first")
            QTRY_VERIFY(confirm() && confirm()->isVisible());
        suspended = scenario == "viewer-suspended";
        pending("v1.2.3", [&] { ++installs; });
        QPointer<QWidget> choice = host.window()->findChild<QWidget *>("automaticUpdateAvailable");
        if (suspended) {
            suspended = false;
            QVERIFY(!choice);
            QCOMPARE(installs, 0);
            QVERIFY(viewer && viewer->isVisible());
            return;
        }
        if (scenario == "viewer-error-last")
            dismissError();
        QVERIFY(choice && choice->isVisible());
        QCOMPARE(installs, 0);
        const bool accept = scenario.endsWith("update-now");
        auto *action = choice->findChild<QPushButton *>(accept ? "updateNow" : "updateNotNow");
        QVERIFY(action);
        QVERIFY(click(canvas, action));
        QVERIFY(!choice || !choice->isVisible());
        QCOMPARE(installs, int(accept));
        QCOMPARE(checks, 1);
        if (scenario == "viewer-error-first")
            dismissError();
        if (viewer) {
            QVERIFY(viewer->isVisible());
            QCOMPARE(host.window()->focusWidget(), viewer);
            viewer->closeImage();
            QCOMPARE(installs, int(accept));
        }
        if (!failWrite)
            QVERIFY(storage::readPreferences(paths.preferences())
                            .object.value("automatic_update_checks")
                            .toBool());
    } else {
        QCOMPARE(installs, 0);
    }
}

// Checks that the profile-reset notice says in the open reader that the data is backed up and closes on confirm.
void ReaderLifecycleTests::recoveryNoticeAfterFirstPage()
{
    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    storage::ProfileRecovery recovery;
    recovery.settings = true;
    const auto startup = profileRecoveryNotice(recovery);
    const auto message = startup.message;
    storage::ProfileRecovery skipped;
    skipped.importFailed = true;
    const auto notImported = profileRecoveryNotice(skipped);
    QCOMPARE(notImported.title, strings::get("recovery.import_title"));
    QCOMPARE(notImported.message, strings::get("recovery.import"));
    host.configureServices = [startup](ReaderHostServices &services) {
        services.lifecycle.startupNotice = startup;
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QWidget *notice = nullptr;
    QTRY_VERIFY((notice = host.window()->findChild<QWidget *>("recoveryNotice"))
                && notice->isVisible());
    auto *text = host.window()->findChild<QLabel *>("recoveryNoticeMessage");
    QVERIFY(text && text->text() == message && message.contains(strings::get("recovery.backups")));
    auto *confirm = host.window()->findChild<QPushButton *>("recoveryNoticeConfirm");
    QVERIFY(confirm);
    confirm->click();
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("recoveryNotice"));
}

void ReaderLifecycleTests::benchmarkNoticeAfterRun()
{
    const auto completed = qt::object({ { "id", "page.turn" }, { "status", "completed" } });
    const auto skipped = qt::object({ { "id", "panel.footnote" }, { "status", "skipped" } });
    const auto failed = qt::object({ { "id", "book.close" },
                                     { "status", "failed" },
                                     { "reason", "the reader did not close" } });
    const QString folder = ".adds/kobalt/diagnostics";
    const BenchmarkTitles titles(
            qt::object({ { "success_title", "Validated" }, { "failure_title", "Not validated" } }));
    const auto finished = benchmarkNotice({ completed, skipped }, true, folder, titles);
    QCOMPARE(finished.title, titles.finished);
    QVERIFY(finished.message.contains(strings::get("benchmark.timings").arg(1).arg(0).arg(1))
            && finished.message.contains(folder));
    // Checks are counted apart from the timings.
    const auto check = qt::object(
            { { "id", "check.search" }, { "kind", "check" }, { "status", "completed" } });
    const auto validated = benchmarkNotice({ completed, check, check }, true, folder, titles);
    QVERIFY(validated.message.contains(strings::get("benchmark.checks").arg(2).arg(0).arg(0))
            && validated.message.contains(strings::get("benchmark.timings").arg(1).arg(0).arg(0)));
    int started = 0;
    const auto stopped =
            benchmarkStoppedNotice("check.search", folder, titles, [&started] { ++started; });
    QVERIFY(stopped.title == titles.failed && stopped.message.contains("check.search")
            && stopped.message.contains(folder));
    const auto between = benchmarkStoppedNotice("run", folder, titles, {});
    QVERIFY(between.message.contains(strings::get("benchmark.stopped")));
    const auto aborted = benchmarkNotice({ completed, failed, skipped }, true, folder, titles);
    QCOMPARE(aborted.title, titles.failed);
    // A scenario file without a title gets the general one.
    QCOMPARE(benchmarkNotice({ failed }, true, folder, BenchmarkTitles(QJsonObject())).title,
             strings::get("benchmark.failed"));
    QVERIFY(aborted.message.contains("book.close")
            && aborted.message.contains("the reader did not close")
            && aborted.message.contains(folder));
    QCOMPARE(benchmarkNotice({ completed }, false, folder, titles).title, titles.failed);
    // Skipping every check validates nothing.
    const auto skippedCheck =
            qt::object({ { "id", "check.light" }, { "kind", "check" }, { "status", "skipped" } });
    QCOMPARE(benchmarkNotice({ completed, skippedCheck }, true, folder, titles).title,
             titles.failed);
    QCOMPARE(benchmarkNotice({}, true, folder, titles).title, titles.failed);

    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    // A hidden window cannot show it, so the host keeps it for later.
    QVERIFY(!host.window()->showNotice(finished));
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.window()->showNotice(aborted));
    auto *notice = host.window()->findChild<QWidget *>("benchmarkNotice");
    QVERIFY(notice && notice->isVisible());
    auto *text = host.window()->findChild<QLabel *>("benchmarkNoticeMessage");
    QVERIFY(text && text->text() == aborted.message);
    // One notice at a time.
    QVERIFY(!host.window()->showNotice(finished));
    auto *confirm = host.window()->findChild<QPushButton *>("benchmarkNoticeConfirm");
    QVERIFY(confirm);
    confirm->click();
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("benchmarkNotice"));
    // After a run that stopped, only the second button starts a new one.
    for (const auto *button : { "benchmarkNoticeConfirm", "benchmarkNoticeAction" }) {
        QVERIFY(host.window()->showNotice(stopped));
        QCOMPARE(started, 0);
        auto *choice = host.window()->findChild<QPushButton *>(button);
        QVERIFY(choice && choice->isVisible());
        choice->click();
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("benchmarkNotice"));
    }
    QCOMPARE(started, 1);
}

// Checks that activity saves wait for a batch without timers, save at once on low battery until charging, and cool down after a failure.
void ReaderLifecycleTests::activityBatchesAndLowBattery_data()
{
    QTest::addColumn<bool>("completeFailureFirst");
    QTest::newRow("immediate-standby") << false;
    QTest::newRow("completed-failure") << true;
}

void ReaderLifecycleTests::activityBatchesAndLowBattery()
{
    QFETCH(bool, completeFailureFirst);
    QTemporaryDir root;
    auto paths = testPaths();
    paths.directory = root.path();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    BatteryStatus battery{ 50, false, false };
    std::function<void()> batteryChanged;
    host.configureServices = [&](ReaderHostServices &services) {
        services.hardware.battery = [&] { return battery; };
        services.hardware.observeBattery = [&](QObject *, std::function<void()> changed) {
            batteryChanged = changed;
        };
    };
    const auto identity = QUrl::fromLocalFile(QFileInfo(fixture()).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/cover.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy()
                && host.session()->resourceStats().value("pending_images").toInt() == 0);
    const auto stored = [&] {
        return storage::readBookState(paths, identity).object.value("position").toString();
    };
    const auto current = [&] { return host.session()->state().value("position").toString(); };
    QTRY_COMPARE(stored(), current());
    const auto turn = [&] {
        const auto before = current();
        test::skipPageTurnWindow();
        host.window()->pageButton(1);
        QTRY_VERIFY(!host.session()->busy() && current() != before);
        QTRY_VERIFY(!host.book()->savesPending());
    };
    const auto initial = stored();
    turn();
    // A delayed save after the turn would need an armed timer. Wait for
    // the turn's follow-up work to end instead of for a time.
    QTRY_VERIFY2_WITH_TIMEOUT(
            activeReaderTimers(host.window()).isEmpty(),
            qPrintable("Active reader timers: " + activeReaderTimers(host.window()).join(", ")),
            10000);
    QCOMPARE(stored(), initial);
    QTRY_VERIFY(host.window()->flushBeforeStandby());
    QCOMPARE(stored(), initial);
    QVERIFY(!host.window()->findChild<QTimer *>("idleSaveTimer"));
    QVERIFY(!host.window()->findChild<QTimer *>("readingHistoryTimer"));
    QVERIFY(!host.book()->activitySaveDue());
    QVERIFY(host.book()->activitySaveDue(0));
    host.book()->saveReadingActivity();
    QTRY_VERIFY(!host.book()->savesPending());
    QCOMPARE(stored(), current());
    QVERIFY(storage::profileHasUnsyncedWrites());
    QCOMPARE(host.progress->writes, 0);

    battery.percent = 5;
    QVERIFY(batteryChanged);
    batteryChanged();
    turn();
    QTRY_VERIFY(!host.window()->flushBeforeStandby());
    QTRY_COMPARE(stored(), current());
    QTRY_VERIFY(host.window()->flushBeforeStandby());
    QVERIFY(!storage::profileHasUnsyncedWrites());

    int failures = 0;
    host.book()->onCheckpointFailed([&] { ++failures; });
    storage::closeProfile();
    QVERIFY(QFile::setPermissions(paths.database(), QFileDevice::ReadOwner));
    turn();
    // The engine can finish before the queued refresh marks the position
    // for saving. Keep asking until standby queues the save, or its failure
    // has already completed.
    QTRY_VERIFY(!host.window()->flushBeforeStandby() || failures == 1);
    if (completeFailureFirst) {
        QTRY_COMPARE(failures, 1);
    }
    // The failed batch can finish before Nickel asks about standby.
    // Cooldown permits standby once no write remains pending.
    if (host.window()->flushBeforeStandby()) {
        QCOMPARE(failures, 1);
        QVERIFY(!host.book()->savesPending());
        QVERIFY(host.book()->activitySaveCoolingDown());
    }
    QTRY_COMPARE(failures, 1);
    QVERIFY(host.book()->activitySaveCoolingDown());
    QTRY_VERIFY(host.window()->flushBeforeStandby());
    QVERIFY(QFile::setPermissions(paths.database(),
                                  QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    host.book()->saveReadingActivity();
    // A save and its retries keep savesPending() true until they end.
    QTRY_VERIFY(!host.book()->savesPending());
    QCOMPARE(failures, 1);
    QVERIFY(stored() != current());
    host.window()->checkpoint();
    QCOMPARE(stored(), current());
    QVERIFY(!host.book()->activitySaveCoolingDown());
    QVERIFY(!storage::profileHasUnsyncedWrites());
    battery.charging = true;
    batteryChanged();
    const auto saved = stored();
    turn();
    QTRY_VERIFY(host.window()->flushBeforeStandby());
    QCOMPARE(stored(), saved);
}
