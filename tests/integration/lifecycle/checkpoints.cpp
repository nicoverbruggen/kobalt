#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

// Checks that shutdown ends at the position-conversion deadline with a stalled engine, keeps the local position and writes no native one.
void ReaderLifecycleTests::shutdownFinalSaveTimesOut()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.progress = std::make_shared<test::HostProgress>();
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!host.session()->busy());
    const int writes = host.progress->writes;
    int completed = 0;
    engineActivity().pause(true);
    host.window()->prepareShutdown([&] { ++completed; });
    // The paused engine holds the mapping, so its 2 s deadline ends the
    // wait. Check it and run it now instead of waiting for it.
    auto *deadline = transitionMappingDeadline(host.window());
    const bool armed = deadline && deadline->isActive();
    if (armed) {
        deadline->stop();
        QMetaObject::invokeMethod(deadline, "timeout", Qt::DirectConnection);
    }
    const bool timedOut = armed && QTest::qWaitFor([&] { return completed == 1; }, 4000);
    // Always release the worker before an assertion or fixture cleanup.
    engineActivity().pause(false);
    QVERIFY(armed);
    QVERIFY(timedOut);
    bool drained = false;
    ReaderSession::drain([&] { drained = true; });
    QTRY_VERIFY(drained);
    QCOMPARE(completed, 1);
    QCOMPARE(host.progress->writes, writes);
    QVERIFY(!storage::readBookState(testPaths(), identity)
                     .object.value("position")
                     .toString()
                     .isEmpty());
}

// Checks that a clock tick repaints only the changed reading strips and does not count as a page turn.
void ReaderLifecycleTests::clockUpdatesOnlyReadingStrips_data()
{
    QTest::addColumn<bool>("custom");
    QTest::addColumn<bool>("header");
    QTest::newRow("default") << false << true;
    QTest::newRow("custom-right") << true << true;
    QTest::newRow("header-off") << false << false;
}

void ReaderLifecycleTests::clockUpdatesOnlyReadingStrips()
{
    QFETCH(bool, custom);
    QFETCH(bool, header);
    QJsonObject preferences{ { "header_footer", custom ? "custom" : "default" } };
    if (custom)
        preferences["header_footer_custom"] =
                QJsonObject{ { "top_left", "nothing" }, { "top_right", "time" } };
    if (!header)
        preferences["header_footer_text"] = QJsonObject{ { "header_size", "off" } };
    QVERIFY(storage::writePreferences(testPaths().preferences(), preferences));
    QString time = "09:00";
    auto local = testLocalTime(9 * 3600000 + 30000);
    int reads = 0;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.clock = [&] {
            ++reads;
            return time;
        };
        services.lifecycle.localDateTime = [&] { return local; };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    auto *clock = host.window()->findChild<QTimer *>("clockTimer");
    QVERIFY(page && clock);
    QTRY_VERIFY(!page->image.isNull());
    QVERIFY(page->image.text("kobalt.animation_text_only") != "true");
    QCoreApplication::processEvents();
    test::PaintRegions paints;
    page->installEventFilter(&paints);
    const auto body = page->image.cacheKey();
    const auto position = host.session()->state().value("position");
    time = "09:01";
    reads = 0;
    local = testLocalTime(9 * 3600000 + 60050);
    QVERIFY(QMetaObject::invokeMethod(clock, "timeout", Qt::DirectConnection));
    QVERIFY(!platform::isPageTurnRefresh(host.window()));
    QCOMPARE(reads, header ? 1 : 0);
    if (header) {
        QVERIFY(page->headerText().contains(time));
        QTRY_VERIFY(!paints.painted.isEmpty());
    } else
        QCoreApplication::processEvents();
    QVERIFY(!paints.painted.intersects(
            QRect(0, page->topHeight(), page->width(),
                  page->height() - page->topHeight() - page->bottomHeight())));
    QCOMPARE(page->image.cacheKey(), body);
    QCOMPARE(host.session()->state().value("position"), position);
    paints.painted = {};
    QVERIFY(QMetaObject::invokeMethod(clock, "timeout", Qt::DirectConnection));
    QCoreApplication::processEvents();
    QVERIFY(paints.painted.isEmpty());
    QCOMPARE(reads, header ? 1 : 0);

    if (header && !custom) {
        // Keep the same time of day across a new date, then a new UTC offset.
        local = local.addDays(1);
        host.window()->refreshHostPresentation();
        QCOMPARE(reads, 2);
        local = QDateTime(local.date(), local.time(), QTimeZone::fromSecondsAheadOfUtc(3600));
        host.window()->refreshHostPresentation();
        QCOMPARE(reads, 3);
        host.window()->resumeReadingClock();
        QCOMPARE(reads, 3);
        host.window()->sleepReader();
        const int beforeWake = reads;
        time = "9:01 AM";
        host.window()->wakeReader();
        QTRY_VERIFY(page->headerText().contains(time));
        QCOMPARE(reads, beforeWake + 1);
    }
}

void ReaderLifecycleTests::preloadedBookOpensWithFreshHost_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("matching-layout") << false;
    QTest::newRow("changed-layout") << true;
}

void ReaderLifecycleTests::preloadedBookOpensWithFreshHost()
{
    QFETCH(bool, dark);
    const auto paths = testPaths();
    const auto path = fixture();
    const auto identity = QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()).toString();
    QString passage;
    {
        ReaderFixture previous(paths, testFonts, testPlaceholder);
        CloseHost cleanup{ previous };
        previous.configureServices = [](ReaderHostServices &services) {
            services.lifecycle.clock = [] { return QStringLiteral("09:00"); };
            services.lifecycle.localDateTime = [] { return testLocalTime(9 * 3600000); };
        };
        QSignalSpy opened(&previous, &ReaderFixture::opened);
        previous.open(path);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        previous.window()->show();
        auto *page =
                dynamic_cast<ReadingPage *>(previous.window()->findChild<QWidget *>("readingPage"));
        QVERIFY(page);
        QTRY_VERIFY(page->headerText().contains("09:00"));
        QTRY_VERIFY(!previous.session()->busy());
        const auto start = previous.session()->pageStart();
        QVERIFY(previous.session()->turn(1));
        QTRY_VERIFY(!previous.session()->busy());
        passage = previous.session()->pageStart();
        QVERIFY(!passage.isEmpty() && passage != start);
        previous.shutdown();
        QTRY_VERIFY_WITH_TIMEOUT(previous.idle(), 10000);
    }
    const auto saved = storage::readBookState(paths, identity);
    QCOMPARE(saved.status, storage::ReadStatus::Ok);
    const auto preferences = appearance::readerPreferences(
            storage::readPreferences(paths.preferences()).object, saved.object);
    auto source = native::openLocalPublication(path);
    QVERIFY(source);
    auto lease = std::make_shared<SourceLease>();
    ReaderSession preload(testFonts, testPlaceholder);
    std::unique_ptr<ReaderSession> kept;
    bool completed = false;
    OpenRequest request{ identity,
                         path,
                         readerInterface().readingViewport(nativeSize, preferences),
                         saved.object,
                         {},
                         lease,
                         source->resources(lease) };
    preload.setScreenSize(nativeSize);
    request.appearanceDefaults = appearance::bookDefaults(preferences, preload.marginLimit());
    preload.open(std::move(request), [&](OpeningResult result) {
        if (result.ready())
            kept = preload.retained();
        completed = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(completed, 30000);
    QVERIFY(kept);
    QVERIFY(lease->revoked());
    const auto digest = kept->sourceHash();
    QVERIFY(!digest.isEmpty());
    QCOMPARE(kept->pageStart(), passage);
    source.reset();
    QCOMPARE(storage::readBookState(paths, identity).object, saved.object);

    // An opening must use the settings and device services from the tap.
    if (dark) {
        auto changed = storage::readPreferences(paths.preferences()).object;
        changed["dark_mode"] = true;
        QVERIFY(storage::writePreferences(paths.preferences(), changed));
    }
    int observers = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.clock = [] { return QStringLiteral("9:00 AM"); };
        services.lifecycle.localDateTime = [] { return testLocalTime(9 * 3600000); };
        services.hardware.observeBattery = [&](QObject *, std::function<void()>) { ++observers; };
        services.hardware.holdWifiOff = [&](QObject *, std::function<bool()>) { ++observers; };
    };
    QSignalSpy reused(&host, &ReaderFixture::reused);
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(path, nativeSize, std::move(kept));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QCOMPARE(reused.count(), dark ? 0 : 1);
    QCOMPARE(host.session()->sourceHash(), digest);
    QCOMPARE(host.session()->pageStart(), passage);
    QCOMPARE(host.session()->state().value("dark_mode").toBool(), dark);
    QVERIFY(!host.session()->image().isNull());
    QCOMPARE(observers, 2);
    host.window()->show();
    auto *page = dynamic_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    QTRY_VERIFY(page->headerText().contains("9:00 AM"));
}

void ReaderLifecycleTests::clockStopsWhileReaderIsHidden_data()
{
    QTest::addColumn<bool>("browser");
    QTest::newRow("ordinary-hide") << false;
    QTest::newRow("browser-handoff") << true;
}

void ReaderLifecycleTests::clockStopsWhileReaderIsHidden()
{
    QFETCH(bool, browser);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QTRY_VERIFY(host.window()->isVisible());
    QTRY_VERIFY(!host.session()->busy()
                && host.session()->resourceStats().value("pending_images").toInt() == 0);
    auto *clock = host.window()->findChild<QTimer *>("clockTimer");
    QVERIFY(clock);
    QSignalSpy ticks(clock, &QTimer::timeout);
    const auto verifyStoppedClock = [&] {
        host.book()->stopReading();
        QVERIFY(!host.book()->readingActive());
        const int before = QTime::currentTime().msecsSinceStartOfDay();
        QVERIFY(QMetaObject::invokeMethod(clock, "timeout", Qt::DirectConnection));
        const int after = QTime::currentTime().msecsSinceStartOfDay();
        if (before / 60000 == after / 60000) {
            QVERIFY(clock->interval() >= 60000 - after % 60000 + 50);
            QVERIFY(clock->interval() <= 60000 - before % 60000 + 50);
        }
    };
    const auto appearance = host.session()->state();
    const auto position = appearance.value("position");
    const auto imageKey = host.session()->image().cacheKey();
    BrowserHandoff handoff;
    QDialog browserDialog;
    browserDialog.setObjectName("N3Dialog");
    QWidget browserView(&browserDialog);
    browserView.setObjectName("N3BrowserView");
    for (int cycle = 0; cycle < 3; ++cycle) {
        QVERIFY(clock->isActive());
        // A hide immediately before the deadline must cancel the wakeup.
        clock->start(1);
        if (browser) {
            handoff.begin(host.window(), [] { return true; });
            browserDialog.show();
        } else {
            host.window()->hide();
        }
        QVERIFY(!host.window()->isVisible());
        QTest::qWait(100);
        QCOMPARE(ticks.count(), 0);
        QVERIFY(!clock->isActive());
        if (browser) {
            browserDialog.hide();
        } else {
            host.window()->show();
        }
        QVERIFY(host.window()->isVisible());
        QVERIFY(clock->isActive());
        QVERIFY(clock->interval() > 0);
        QVERIFY(clock->interval() <= 60050);
        QVERIFY(kobalt::appearance::same(appearance, host.session()->state()));
        QCOMPARE(host.session()->state().value("position"), position);
        QCOMPARE(host.session()->image().cacheKey(), imageKey);
    }
    verifyStoppedClock();
    clock->start(120000);
    QVERIFY(host.session()->updated);
    host.session()->updated();
    QVERIFY(host.book()->readingActive());
    QVERIFY(clock->interval() > 0);
    QVERIFY(clock->interval() <= 60050);
}

// Checks that the host checkpoint, registered first as on Android, pauses the reading clock before later callbacks.
void ReaderLifecycleTests::backgroundCheckpointStopsBeforeOtherCallbacks()
{
    qputenv("KOBALT_ANNOTATIONS_SQLITE", "1");
    bool suspended = false;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&] { return suspended; };
    };
    // Android registers its checkpoint callback before constructing the
    // reader. It can be the last callback to finish before process death.
    bool checkpointSawPausedSession = false;
    connect(qApp, &QGuiApplication::applicationStateChanged, &host,
            [&](Qt::ApplicationState state) {
                if (state != Qt::ApplicationInactive || !host.window())
                    return;
                host.window()->checkpoint();
                storage::profileTransaction(profile, [&](QSqlDatabase &db) {
                    QSqlQuery query(db);
                    if (!query.exec("SELECT COUNT(*) FROM reading_sessions WHERE status='active'")
                        || !query.next())
                        return false;
                    checkpointSawPausedSession =
                            query.value(0).toInt() == 1 && !host.book()->readingActive();
                    return true;
                });
            });
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    host.window()->checkpoint();
    storage::drainWriterThread();
    bool active = false;
    QVERIFY(storage::profileTransaction(profile, [&](QSqlDatabase &db) {
        QSqlQuery query(db);
        if (!query.exec("SELECT COUNT(*) FROM reading_sessions WHERE status='active'")
            || !query.next())
            return false;
        active = query.value(0).toInt() == 1;
        return true;
    }));
    QVERIFY(active);
    suspended = true;
    qApp->applicationStateChanged(Qt::ApplicationInactive);
    QVERIFY2(checkpointSawPausedSession,
             "Host checkpoint left the session running until a later callback");
}

// Checks that after a failed background save the paused reading time stops growing and is saved into the same session row on resume.
void ReaderLifecycleTests::backgroundWriteFailureRetriesWithoutCountingPause()
{
    qputenv("KOBALT_ANNOTATIONS_SQLITE", "1");
    bool suspended = false;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&] { return suspended; };
    };
    const auto value = [&](const QString &statement) {
        QVariant result;
        const bool ok = storage::profileTransaction(profile, [&](QSqlDatabase &db) {
            QSqlQuery query(db);
            if (!query.exec(statement))
                return false;
            if (query.next())
                result = query.value(0);
            return true;
        });
        if (!ok)
            QTest::qFail("Background retry fixture SQL", __FILE__, __LINE__);
        return result;
    };
    connect(qApp, &QGuiApplication::applicationStateChanged, &host,
            [&](Qt::ApplicationState state) {
                if (state == Qt::ApplicationInactive && host.window())
                    host.window()->checkpoint();
            });
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    host.window()->checkpoint();
    QTRY_COMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='active'").toInt(), 1);
    value("CREATE TRIGGER fail_background BEFORE UPDATE ON reading_sessions BEGIN SELECT RAISE(ABORT,'test'); END");
    suspended = true;
    qApp->applicationStateChanged(Qt::ApplicationInactive);
    const auto paused = inspectReader(host).value("session_reading_ms").toVariant().toLongLong();
    QVERIFY(paused > 0);
    QCOMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='active'").toInt(), 1);
    QTest::qWait(40);
    qApp->applicationStateChanged(Qt::ApplicationInactive);
    QCOMPARE(inspectReader(host).value("session_reading_ms").toVariant().toLongLong(), paused);
    value("DROP TRIGGER fail_background");
    suspended = false;
    qApp->applicationStateChanged(Qt::ApplicationActive);
    host.window()->checkpoint();
    QTRY_VERIFY(value("SELECT SUM(active_ms) FROM reading_sessions").toLongLong() >= paused);
    QCOMPARE(value("SELECT COUNT(*) FROM reading_sessions").toInt(), 1);
    qApp->applicationStateChanged(Qt::ApplicationActive);
    QCOMPARE(value("SELECT COUNT(*) FROM reading_sessions").toInt(), 1);
}

void ReaderLifecycleTests::chargingCableReadingTime_data()
{
    QTest::addColumn<bool>("ignoreInactive");
    QTest::newRow("default") << true;
    QTest::newRow("include-menu-time") << false;
}

void ReaderLifecycleTests::chargingCableReadingTime()
{
    QFETCH(bool, ignoreInactive);
    auto paths = testPaths();
    if (!ignoreInactive)
        QVERIFY(storage::writeJson(paths.preferences(),
                                   { { "ignore_inactive_reading_time", false } }));
    qint64 now = 100000;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.readingClock = [&] { return now; };
    host.utc = [&] { return now; };
    host.progress = std::make_shared<test::HostProgress>();
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation() && host.book()->readingActive());
    const auto initial = host.book()->readingMilliseconds();
    host.progress->deviceTransition = true;
    host.window()->wakeReader();
    now += 1000;
    host.progress->deviceTransition = false;
    host.window()->progressTick();
    now += 47000;
    QCOMPARE(host.book()->readingMilliseconds(), initial + 48000);
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QTRY_VERIFY(host.window()->findChild<QWidget *>("readingMenuControlsTop")->isVisible());
    now += 40000;
    QCOMPARE(host.book()->readingMilliseconds(), initial + 48000 + (ignoreInactive ? 0 : 40000));

    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("readingMenuControlsTop")->isVisible());
    const auto sessionBeforeSleep = host.book()->sessionReadingMilliseconds();
    host.window()->sleepReader(false);
    const auto beforeSleep = host.book()->readingMilliseconds();
    // The page wakes just before the 15-minute session timeout.
    now += 15 * 60000 - 1000;
    host.progress->deviceTransition = true;
    host.window()->wakeReader();
    QCOMPARE(host.book()->readingMilliseconds(), beforeSleep);
    now += 5000;
    QCOMPARE(host.book()->readingMilliseconds(), beforeSleep + 5000);
    host.progress->deviceTransition = false;
    host.window()->progressTick();
    QVERIFY(host.book()->readingActive());
    now += 10000;
    QCOMPARE(host.book()->readingMilliseconds(), beforeSleep + 15000);
    QCOMPARE(host.book()->sessionReadingMilliseconds(), sessionBeforeSleep + 15000);
}

void ReaderLifecycleTests::readerReadingHistory_data()
{
    QTest::addColumn<bool>("native");
    QTest::newRow("local") << false;
    QTest::newRow("native") << true;
}

void ReaderLifecycleTests::readerReadingHistory()
{
    QFETCH(bool, native);
    qputenv("KOBALT_ANNOTATIONS_SQLITE", "1");
    bool suspended = false;
    qint64 utc = 100000;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.utc = [&] { return utc; };
    host.readingClock = [&] { return utc; };
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&] { return suspended; };
    };
    const auto value = [&](const QString &statement) {
        QVariant result;
        const bool ok = storage::profileTransaction(profile, [&](QSqlDatabase &db) {
            QSqlQuery query(db);
            if (!query.exec(statement) || !query.next())
                return false;
            result = query.value(0);
            return true;
        });
        if (!ok)
            QTest::qFail("Cannot inspect history", __FILE__, __LINE__);
        return result;
    };
    if (native) {
        host.progress = std::make_shared<test::HostProgress>();
        const auto identity =
                QUrl::fromLocalFile(QFileInfo(fixture()).absoluteFilePath()).toString();
        host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
        host.positions = nickel::positionCodec();
    }
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    host.window()->checkpoint();
    QTRY_COMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='active'").toInt(), 1);
    QVERIFY(!host.window()->findChild<QTimer *>("readingHistoryTimer"));
    utc += 10000;
    host.book()->saveReadingActivity();
    QTRY_VERIFY(!host.book()->savesPending());
    QTRY_VERIFY(value("SELECT SUM(active_ms) FROM reading_sessions").toLongLong() > 0);
    suspended = true;
    qApp->applicationStateChanged(Qt::ApplicationInactive);
    QCOMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='active'").toInt(), 1);
    const auto paused = value("SELECT SUM(active_ms) FROM reading_sessions").toLongLong();
    utc += 40000;
    QCOMPARE(value("SELECT SUM(active_ms) FROM reading_sessions").toLongLong(), paused);
    suspended = false;
    qApp->applicationStateChanged(Qt::ApplicationActive);
    QTRY_COMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='active'").toInt(), 1);
    utc += 10000;
    host.window()->checkpoint();
    QTRY_VERIFY(value("SELECT SUM(active_ms) FROM reading_sessions").toLongLong() > paused);
    auto *page = host.window()->findChild<QWidget *>("readingPage");
    auto *menu = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    auto *sessionLabel = host.window()->findChild<QLabel *>("menuSession");
    QVERIFY(page && menu && sessionLabel);
    const auto pageTime = host.book()->readingMilliseconds();
    const int nativeStops = native ? host.progress->stopAttempts : 0;
    const int nativeEnds = native ? host.progress->finishAttempts : 0;
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(menu->isVisible());
    utc += 300000;
    host.window()->checkpoint();
    QTRY_COMPARE(value("SELECT SUM(active_ms) FROM reading_sessions").toLongLong(), pageTime);
    if (native) {
        QCOMPARE(host.progress->stopAttempts, nativeStops);
        QCOMPARE(host.progress->finishAttempts, nativeEnds);
    }
    // Seed an already-visible session label without waiting five minutes.
    sessionLabel->setText("Previous session");
    sessionLabel->show();
    suspended = true;
    qApp->applicationStateChanged(Qt::ApplicationInactive);
    utc += 15 * 60000;
    suspended = false;
    qApp->applicationStateChanged(Qt::ApplicationActive);
    QVERIFY(menu->isVisible());
    utc += 120000;
    QCOMPARE(host.book()->readingMilliseconds(), pageTime);
    QVERIFY(sessionLabel->text().isEmpty());
    QVERIFY(!sessionLabel->isVisible());
    // Resumed activity stays in memory until a batch or commit point.
    host.book()->saveReadingActivity();
    QTRY_VERIFY(!host.book()->savesPending());
    QTRY_COMPARE(value("SELECT COUNT(*) FROM reading_sessions").toInt(), 2);
    host.window()->hide();
    QCOMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='completed'").toInt(), 2);
    host.window()->show();
    host.window()->checkpoint();
    QTRY_COMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='active'").toInt(), 1);
    host.shutdown();
    QTRY_VERIFY(host.idle());
    QCOMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='active'").toInt(), 0);
    QCOMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='completed'").toInt(), 3);
}
