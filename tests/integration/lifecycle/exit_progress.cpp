#include "suite.h"
#include "fixture.h"
#include "app/reader/navigation/navigation_controller.h"
#include "ui/dialogs/choice_modal.h"

using namespace lifecycle;

void ReaderLifecycleTests::sleepCancelsPendingExit_data()
{
    QTest::addColumn<bool>("waitForCloseNotice");
    QTest::addColumn<bool>("usbAfterWake");
    QTest::addColumn<bool>("finishCheckpoint");
    QTest::newRow("save-in-flight") << false << false << false;
    QTest::newRow("timeout-notice-open") << true << false << false;
    QTest::newRow("late-failure-during-usb") << false << true << false;
    QTest::newRow("before-finish-question") << false << false << true;
}

void ReaderLifecycleTests::sleepCancelsPendingExit()
{
    QFETCH(bool, waitForCloseNotice);
    QFETCH(bool, usbAfterWake);
    QFETCH(bool, finishCheckpoint);
    int handoffs = 0;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    if (finishCheckpoint) {
        QVERIFY(host.session()->goToFraction(1.0));
        QTRY_VERIFY(!host.session()->busy() && !host.window()->pendingStorageSave());
        QVERIFY(host.book()->offerFinish());
        const int last = host.session()->page();
        QVERIFY(!host.window()->close());
        QVERIFY(!host.window()->isEnabled());
        // Sleep before Qt delivers the checkpoint reply that opens the question.
        QVERIFY(!host.window()->findChild<QWidget *>("finishBook"));
        host.window()->sleepReader();
        host.window()->sleepViewReady();
        host.window()->wakeReader();
        QTRY_VERIFY(!host.window()->pendingStorageSave());
        QVERIFY(host.window()->isEnabled());
        QVERIFY(!host.window()->findChild<QWidget *>("finishBook"));
        host.window()->pageButton(-1);
        QTRY_VERIFY(!host.session()->busy() && host.session()->page() == last - 1);
        QCOMPARE(closed.count(), 0);
        return;
    }
    const int page = host.session()->page();

    host.progress->holdFinish = true;
    host.window()->close();
    QTRY_VERIFY(host.progress->finishDone);
    QCOMPARE(host.progress->writesAtFinish, host.progress->writes);
    QVERIFY(!host.window()->isEnabled());
    if (waitForCloseNotice)
        QTRY_VERIFY_WITH_TIMEOUT(host.window()->findChild<QWidget *>("closeSaveError"), 9500);
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    host.window()->wakeReader();
    host.window()->pageButton(1);
    QVERIFY(host.window()->isEnabled());
    auto *notice = host.window()->findChild<QWidget *>("closeSaveError");
    QVERIFY(!notice || !notice->isVisible());
    QTRY_VERIFY(!host.session()->busy() && host.session()->page() == page + 1);
    QVERIFY(host.progress->finishDone);

    if (usbAfterWake) {
        // A failed close from before sleep must not complete the new USB save.
        const auto position = host.session()->state().value("position").toString();
        QVERIFY(!position.isEmpty());
        const int writes = host.progress->writes;
        const int finishes = host.progress->finishAttempts;
        host.window()->prepareUsb([&] { ++handoffs; }, true);
        QPointer<QTimer> mapping = transitionMappingDeadline(host.window());
        QVERIFY(mapping);
        QTRY_VERIFY(!mapping || !mapping->isActive());
        QCOMPARE(handoffs, 0);
        QCOMPARE(host.progress->writes, writes);
        host.progress->completeFinish(false);
        QTRY_VERIFY(host.progress->finishDone);
        QCOMPARE(host.progress->finishAttempts, finishes + 1);
        QCOMPARE(host.progress->writesAtFinish, writes + 1);
        QCOMPARE(host.progress->saveRetries, 0);
        QCOMPARE(handoffs, 0);
        QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveRetry"));
        QVERIFY(!host.window()->findChild<QPushButton *>("sleepSaveRetry"));
        host.progress->holdFinish = false;
        host.progress->completeFinish(true);
        QTRY_COMPARE(handoffs, 1);
        QCoreApplication::processEvents();
        QCOMPARE(handoffs, 1);
        QCOMPARE(closed.count(), 0);
        QCOMPARE(host.progress->writes, writes + 1);
        QCOMPARE(storage::readBookState(testPaths(), identity).object.value("position").toString(),
                 position);
        return;
    }

    host.progress->holdFinish = false;
    host.progress->completeFinish(true);
    test::skipPageTurnWindow();
    host.window()->pageButton(1);
    QTRY_VERIFY(host.session() && !host.session()->busy() && host.session()->page() == page + 2);
    QCOMPARE(closed.count(), 0);
    QCOMPARE(host.progress->finishAttempts, 1);
    host.window()->close();
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
}

// An older local close can report its saved position after the reader has woken.
void ReaderLifecycleTests::preSleepCloseAcknowledgedAfterWake()
{
    bool closeSaved = false;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.progress = std::make_shared<test::HostProgress>();
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy() && !host.book()->savesPending());

    QSemaphore release;
    storage::RecordWriter blocker;
    blocker.post(
            [&] {
                release.acquire();
                return true;
            },
            {});
    const auto unblock = qScopeGuard([&] { release.release(); });
    host.book()->checkpointForClose([&](bool saved) { closeSaved = saved; });
    const int originalPage = host.session()->page();
    test::skipPageTurnWindow();
    host.window()->pageButton(1);
    QTRY_COMPARE(host.session()->page(), originalPage + 1);
    QTRY_VERIFY(!host.session()->busy());

    // Complete storage without dispatching its queued GUI acknowledgement.
    QSemaphore writerFinished;
    storage::RecordWriter marker;
    marker.post([] { return true; }, [&](bool) { writerFinished.release(); });
    release.release();
    QVERIFY(writerFinished.tryAcquire(1, 3000));
    QVERIFY(!closeSaved);
    host.progress->failFinish = true;
    const auto restore = qScopeGuard([&] { host.progress->failFinish = false; });
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    host.window()->wakeReader();
    QTRY_VERIFY(closeSaved);
    QVERIFY(host.progress->retryDone);
    host.progress->retryDone(false);
    QVERIFY(host.window()->findChild<QPushButton *>("sleepSaveRetry"));
}

void ReaderLifecycleTests::retryFailedSaveAfterWake_data()
{
    QTest::addColumn<bool>("failAsleep");
    QTest::addColumn<bool>("autoSucceeds");
    QTest::addColumn<QString>("newSave");
    QTest::addColumn<bool>("progressDuringError");
    QTest::newRow("failure-after-page-turn") << false << false << QString() << false;
    QTest::newRow("failure-before-wake") << true << false << QString() << false;
    QTest::newRow("background-retry-succeeds") << true << true << QString() << false;
    QTest::newRow("new-save-before-original-reply")
            << false << false << QString("original") << false;
    QTest::newRow("new-save-before-retry-reply") << false << false << QString("retry") << false;
    QTest::newRow("progress-during-save-error") << true << false << QString() << true;
}

void ReaderLifecycleTests::retryFailedSaveAfterWake()
{
    QFETCH(bool, failAsleep);
    QFETCH(bool, autoSucceeds);
    QFETCH(QString, newSave);
    QFETCH(bool, progressDuringError);
    int cancellations = 0;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.exitCancelled = [&] { ++cancellations; };
    };
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    const int initial = host.session()->page();
    host.progress->holdFinish = true;
    host.window()->close();
    QTRY_VERIFY(host.progress->finishDone);
    QCOMPARE(host.progress->writesAtFinish, host.progress->writes);
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    if (failAsleep) {
        host.progress->completeFinish(false);
        QCOMPARE(host.progress->saveRetries, 0);
    }
    host.window()->wakeReader();
    const auto advance = [&] {
        const int page = host.session()->page();
        test::skipPageTurnWindow();
        host.window()->pageButton(1);
        return QTest::qWaitFor(
                [&] { return !host.session()->busy() && host.session()->page() == page + 1; },
                1500);
    };
    const auto saveCurrentPage = [&] {
        const auto position = host.session()->state().value("position").toString();
        host.book()->saveReadingActivity();
        return QTest::qWaitFor([&] { return !host.book()->savesPending(); }, 3000)
                && storage::readBookState(testPaths(), identity).object.value("position").toString()
                == position;
    };
    if (!failAsleep) {
        QVERIFY(advance());
        if (newSave == "original")
            QVERIFY(saveCurrentPage());
        host.progress->completeFinish(false);
    }
    const auto retryButton = [&] {
        return host.window()->findChild<QPushButton *>("sleepSaveRetry");
    };
    if (newSave != "original") {
        QTRY_VERIFY_WITH_TIMEOUT(host.progress->retryDone, 800);
        QVERIFY(!retryButton());
        QVERIFY(advance());
        if (newSave == "retry")
            QVERIFY(saveCurrentPage());
        auto complete = std::move(host.progress->retryDone);
        complete(autoSucceeds);
    }
    const int page = host.session()->page();
    const auto position = host.session()->state().value("position").toString();
    QVERIFY(page > initial && !position.isEmpty());
    if (autoSucceeds || !newSave.isEmpty()) {
        QVERIFY(!retryButton());
        QCOMPARE(host.progress->saveRetries, newSave == "original" ? 0 : 1);
    } else if (progressDuringError) {
        QTRY_VERIFY(panelVisible(host.window(), "sleepSaveError"));
        QCOMPARE(cancellations, 1); // Sleep cancelled the original exit.
        QVERIFY(!host.window()->close());
        QCOMPARE(cancellations, 2); // The wake prompt refused a new exit.
        QVERIFY(panelVisible(host.window(), "sleepSaveError"));
        host.progress->publish({ identity, "OEBPS/c3.xhtml#kobo.8.1:7", 200, 1, true });
        host.window()->progressTick();
        QVERIFY(host.progress->changed);
        QVERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("sleepSaveReturn")));
        // Return must consume the notification before another page turn or clock tick.
        QVERIFY(!host.progress->changed);
        QVERIFY(!panelVisible(host.window(), "sleepSaveError"));
        QTRY_VERIFY(panelVisible(host.window(), "syncedPosition"));
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("keepPosition")));
        QVERIFY(!host.book()->pendingProgress());
        QCOMPARE(host.progress->saveRetries, 1);
    } else {
        QPointer<QPushButton> retry;
        QTRY_VERIFY_WITH_TIMEOUT((retry = retryButton()) && retry->isVisible(), 1500);
        const int stops = host.progress->stopAttempts;
        test::skipPageTurnWindow();
        host.window()->pageButton(1);
        QVERIFY(!host.session()->busy());
        QCOMPARE(host.session()->page(), page);
        for (bool saved : { false, true }) {
            QVERIFY(click(canvas, retry));
            QVERIFY(host.progress->retryDone);
            QVERIFY(!retry->isEnabled());
            auto complete = std::move(host.progress->retryDone);
            complete(saved);
            if (!saved) {
                QTRY_VERIFY(retry && retry->isVisible() && retry->isEnabled());
                auto *notice = dynamic_cast<ui::ChoiceModal *>(
                        host.window()->findChild<QWidget *>("sleepSaveError"));
                QVERIFY(notice);
                QCOMPARE(notice->descriptionLabel()->text(),
                         strings::get("sleep.reading_time_retry_failed"));
            }
        }
        QTRY_VERIFY(!retry || !retry->isVisible());
        QCOMPARE(host.progress->saveRetries, 3);
        QCOMPARE(host.progress->stopAttempts, stops);
    }
    QCOMPARE(host.session()->state().value("position").toString(), position);
    QCOMPARE(closed.count(), 0);
    QVERIFY(advance());
    const auto latest = host.session()->state().value("position").toString();
    host.progress->holdFinish = false;
    host.window()->close();
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(storage::readBookState(testPaths(), identity).object.value("position").toString(),
             latest);
}

void ReaderLifecycleTests::hybridTurnPreparationDuringExit_data()
{
    QTest::addColumn<QString>("exit");
    for (const auto *exit : { "reading", "closed", "cancelled", "sleep", "failed", "layout" })
        QTest::newRow(exit) << QString::fromLatin1(exit);
}

// Closing stops idle whole-book turn preparation until reading resumes.
void ReaderLifecycleTests::hybridTurnPreparationDuringExit()
{
    QFETCH(QString, exit);
    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(0);
    const auto restoreMode = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });

    QTemporaryDir book;
    QVERIFY(book.isValid());
    QVERIFY(test::writeBook(book.path(), "songs.epub", test::songbook(200)));
    const auto paths = testPaths();
    bool syncing = exit == "cancelled" || exit == "sleep" || exit == "layout";
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.integrations.nickelSyncing = [&] { return syncing; };
    };
    if (exit == "failed") {
        host.progress = std::make_shared<test::HostProgress>();
        const auto identity = QUrl::fromLocalFile(book.filePath("songs.epub")).toString();
        host.progress->current = { identity, "songs.xhtml", 100, 1, true };
        host.positions = nickel::positionCodec();
    }

    struct Preparation
    {
        QSemaphore release;
        QSemaphore paginationRequested, closeCancelled;
        std::atomic_bool estimating{ false }, queueChecked{ false };
        std::atomic_int starts{ 0 }, finished{ 0 }, completed{ 0 };
        std::atomic_bool gateTimedOut{ false }, gatedTurnCompleted{ false };
    };

    const auto prep = std::make_shared<Preparation>();
    initializeDiagnostics(paths.directory + "/diagnostics", false);
    pauseDiagnostics(false);
    setDiagnosticObserver([prep, syncing, exit](const QJsonObject &event) {
        const auto work = event.value("work").toString();
        const auto name = event.value("event").toString();
        // Interrupt the opening estimate with the explicit pagination request.
        if (syncing && work == "Page estimates" && name == "engine-work-start"
            && !prep->estimating.exchange(true) && !prep->paginationRequested.tryAcquire(1, 20000))
            prep->gateTimedOut = true;
        if (work != (exit == "layout" ? "Full document" : "Whole-book turn"))
            return;
        if (name == "engine-work-start") {
            if (++prep->starts == 1 && !prep->release.tryAcquire(1, 20000))
                prep->gateTimedOut = true;
        } else if (name == "engine-work-end") {
            const bool completed = event.value("completed").toBool();
            if (prep->starts.load() == 1)
                prep->gatedTurnCompleted = completed;
            if (completed)
                ++prep->completed;
            // Hold the opening retry until the sync choice has been dismissed.
            if (++prep->finished == 1 && syncing && !prep->closeCancelled.tryAcquire(1, 20000))
                prep->gateTimedOut = true;
        }
    });
    const auto release = qScopeGuard([prep] {
        prep->release.release();
        prep->paginationRequested.release();
        prep->closeCancelled.release();
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });

    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(book.filePath("songs.epub"), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    if (syncing)
        QTRY_VERIFY(prep->estimating.load());
    host.session()->requestPagination();
    prep->paginationRequested.release();
    QTRY_COMPARE_WITH_TIMEOUT(prep->starts.load(), 1, 10000);

    if (exit == "reading") {
        prep->release.release();
        QTRY_VERIFY(prep->gatedTurnCompleted.load());
        QVERIFY(!prep->gateTimedOut.load());
        return;
    }
    if (exit == "failed")
        host.progress->failFinish = true;
    host.window()->close();
    if (syncing)
        QTRY_VERIFY(host.window()->findChild<QPushButton *>("exitWaitForSync"));
    prep->release.release();
    QTRY_COMPARE(prep->finished.load(), 1);
    QVERIFY(!prep->gateTimedOut.load());
    QCOMPARE(prep->completed.load(), 0);
    if (exit == "closed") {
        QTRY_COMPARE(closed.count(), 1);
        QCOMPARE(prep->starts.load(), 1);
        return;
    }

    // Let queued retries pass through the GUI and worker without announcing new engine work.
    const auto checkQueue = [prep] {
        prep->queueChecked = false;
        qt::invoke(
                qApp,
                [prep] {
                    qt::invoke(
                            engineWorkerForIdle(), [prep] { prep->queueChecked = true; },
                            Qt::QueuedConnection);
                },
                Qt::QueuedConnection);
        return QTest::qWaitFor([prep] { return prep->queueChecked.load(); });
    };
    if (exit == "sleep") {
        host.window()->sleepReader();
        host.window()->sleepViewReady();
        syncing = false;
        prep->closeCancelled.release();
        // A premature resume would queue neighbours, then a second job for the turn.
        QVERIFY(checkQueue());
        QVERIFY(checkQueue());
        QCOMPARE(prep->starts.load(), 1);
        QVERIFY(host.book() && !host.book()->readingActive());
        host.window()->wakeReader();
    } else if (syncing) {
        QVERIFY(clickAt(canvas, QPoint(12, 12)));
        syncing = false;
        prep->closeCancelled.release();
    } else {
        QPushButton *stay = nullptr;
        QTRY_VERIFY((stay = host.window()->findChild<QPushButton *>("closeSaveReturn"))
                    && stay->isVisible());
        host.progress->failFinish = false;
        QVERIFY(click(canvas, stay));
    }
    // Resuming reading restarts preparation without another page turn.
    QTRY_VERIFY(host.book() && host.book()->readingActive());
    QTRY_VERIFY(prep->completed.load() >= 1);
    QVERIFY(checkQueue());
    QVERIFY(!prep->gateTimedOut.load());
    QCOMPARE(prep->completed.load(), 1);
    QCOMPARE(closed.count(), 0);
}

// Checks that a whole-book build that is ready stops the layout clock.
// Hybrid shows that layout from the next turn, which can come much
// later; Book status shows how long the build took.
void ReaderLifecycleTests::layoutTimeEndsWhenWholeBookIsReady()
{
    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(0);
    const auto restore = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(test::writeBook(directory.path(), "songs.epub", test::songbook(200)));
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(directory.filePath("songs.epub"), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY_WITH_TIMEOUT(!host.session()->busy(), 30000);
    // Reading starts the build of the whole book. Turns keep the count
    // going, as in Book status.
    QElapsedTimer waited, sinceTurn;
    waited.start();
    sinceTurn.start();
    host.window()->pageButton(1);
    while (waited.elapsed() < 120000 && host.session()->layoutProgressPercent() < 100) {
        if (sinceTurn.elapsed() > 3000 && !host.session()->busy()) {
            host.window()->pageButton(1);
            sinceTurn.restart();
        }
        QTest::qWait(50);
    }
    QCOMPARE(host.session()->layoutProgressPercent(), 100);
    // Without a turn, the time no longer grows.
    const auto frozen = [&host] {
        const auto before = host.session()->layoutMilliseconds();
        QTest::qWait(20);
        return before >= 0 && host.session()->layoutMilliseconds() == before;
    };
    QTRY_VERIFY_WITH_TIMEOUT(frozen(), 10000);
}

// Checks that at close the native position is written before the native reading-time finish, and that the close waits for that finish.
void ReaderLifecycleTests::closeWritesPositionBeforeNativeTime()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QCOMPARE(host.progress->writes, 0);
    host.progress->holdFinish = true;
    const auto attempts = host.progress->writeAttempts;
    host.window()->close();
    QTRY_VERIFY(host.progress->finishDone);
    QCOMPARE(host.progress->writeAttemptsAtFinish, attempts + 1);
    QCOMPARE(host.progress->writesAtFinish, 1);
    QCOMPARE(host.progress->finishAttempts, 1);
    QCOMPARE(closed.count(), 0);
    QVERIFY(!host.window()->findChild<QWidget *>("saving"));
    QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveRetry"));
    host.progress->holdFinish = false;
    host.progress->completeFinish(true);
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(host.progress->writeAttempts, attempts + 1);
    QCOMPARE(host.progress->finishAttempts, 1);
}

// Checks that at sleep the native position is written before the reading-time finish, which sleep does not wait for: immediate, held, failed and busy-database cases.
void ReaderLifecycleTests::sleepWritesPositionBeforeNativeTime_data()
{
    QTest::addColumn<bool>("held");
    QTest::addColumn<bool>("saved");
    QTest::addColumn<int>("contention");
    QTest::addColumn<bool>("wakeDuringRetry");
    QTest::newRow("immediate") << false << true << 0 << false;
    QTest::newRow("failed") << false << false << 0 << false;
    QTest::newRow("held") << true << true << 0 << false;
    QTest::newRow("held-failed") << true << false << 0 << false;
    QTest::newRow("busy-before-write") << false << false << 150 << false;
    QTest::newRow("persistent-busy") << false << false << 2800 << false;
    QTest::newRow("wake-during-retry") << false << true << 0 << true;
}

void ReaderLifecycleTests::sleepWritesPositionBeforeNativeTime()
{
    QFETCH(bool, held);
    QFETCH(bool, saved);
    QFETCH(int, contention);
    QFETCH(bool, wakeDuringRetry);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    const auto release = qScopeGuard([progress = host.progress] {
        progress->holdFinish = false;
        if (progress->finishDone)
            progress->completeFinish(true);
    });
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.session()->go(1));
    QTRY_VERIFY(!host.session()->busy());
    const auto position = host.session()->state().value("position").toString();
    host.progress->holdFinish = held;
    host.progress->failFinish = !saved;
    if (contention || wakeDuringRetry) {
        host.progress->failWrite = true;
        host.progress->busyBeforeWrite = true;
        host.progress->writeError = "A different message for a typed busy result.";
        // The retry loop is the first point where sleep processes queued events.
        QTimer::singleShot(contention, host.window(), [&host, wakeDuringRetry] {
            host.progress->failWrite = false;
            if (wakeDuringRetry)
                host.window()->wakeReader();
        });
    }
    QElapsedTimer elapsed;
    elapsed.start();
    host.window()->sleepReader();
    if (wakeDuringRetry) {
        QVERIFY(!host.window()->asleep());
        QCOMPARE(host.progress->writeAttempts, 1);
        QCOMPARE(host.progress->finishAttempts, 0);
        // The interrupted sleep must not suppress the next position save.
        host.window()->sleepReader();
        QCOMPARE(host.progress->writeAttempts, 2);
        QCOMPARE(host.progress->writes, 1);
        QCOMPARE(host.progress->finishAttempts, 1);
        host.window()->wakeReader();
        return;
    }
    QCOMPARE(storage::readBookState(testPaths(), identity).object.value("position").toString(),
             position);
    QCOMPARE(host.progress->finishAttempts, 1);
    // The finish began after every progress write attempt of the sleep.
    QCOMPARE(host.progress->writeAttemptsAtFinish, host.progress->writeAttempts);
    QCOMPARE(host.progress->writesAtFinish, host.progress->writes);
    if (contention) {
        QVERIFY(host.progress->writeAttempts > 1);
        QCOMPARE(host.progress->writes, contention < 2500 ? 1 : 0);
        QVERIFY(elapsed.elapsed() >= qMin(contention, 2500) - 100);
        QVERIFY(elapsed.elapsed() < 2800);
        QTRY_VERIFY(!host.progress->failWrite);
        return;
    }
    QCOMPARE(host.progress->writeAttempts, 1);
    QCOMPARE(host.progress->writes, 1);
    // Sleep does not wait for a held finish. Its result arrives later.
    QCOMPARE(host.progress->finishPending, held);
    if (held) {
        QVERIFY(elapsed.elapsed() < 2500);
        host.progress->holdFinish = false;
        host.progress->completeFinish(saved);
    }
    // A failed finish is retried once the reader wakes.
    host.window()->sleepViewReady();
    host.window()->wakeReader();
    if (saved) {
        QTRY_VERIFY(!host.session()->busy());
        QCOMPARE(host.progress->saveRetries, 0);
    } else {
        QTRY_COMPARE(host.progress->saveRetries, 1);
    }
    QCOMPARE(host.progress->writes, 1);
}

// Checks that a close retries a busy Nickel database for 2.5 seconds before it asks the reader.
void ReaderLifecycleTests::closeRetriesBusyDatabase_data()
{
    QTest::addColumn<int>("contention");
    QTest::newRow("brief") << 300;
    QTest::newRow("persistent") << 0;
}

void ReaderLifecycleTests::closeRetriesBusyDatabase()
{
    QFETCH(int, contention);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.session()->go(1));
    QTRY_VERIFY(!host.session()->busy());
    host.progress->failWrite = true;
    host.progress->busyBeforeWrite = true;
    host.progress->writeError = "Nickel database is busy.";
    if (contention)
        QTimer::singleShot(contention, host.window(),
                           [progress = host.progress] { progress->failWrite = false; });
    QElapsedTimer elapsed;
    elapsed.start();
    host.window()->close();
    if (contention) {
        QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 5000);
        QVERIFY(host.progress->writeAttempts > 1);
        QCOMPARE(host.progress->writes, 1);
        return;
    }
    QTRY_VERIFY_WITH_TIMEOUT(host.window()->findChild<QWidget *>("closeSaveError"), 6000);
    QVERIFY(elapsed.elapsed() >= 2500);
    QVERIFY(host.progress->writeAttempts > 1);
    QCOMPARE(host.progress->writes, 0);
    QCOMPARE(closed.count(), 0);
    // A retry from the notice saves once Nickel lets go.
    host.progress->failWrite = false;
    host.window()->findChild<QPushButton *>("closeSaveRetry")->click();
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 5000);
    QCOMPARE(host.progress->writes, 1);
}

// Returning to the same page hides the return action even after a footnote reflows.
void ReaderLifecycleTests::returnHiddenOnReflowedNote()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    renderingMode::setOverride(0);
    const auto restoreMode = qScopeGuard([] { renderingMode::setOverride(-1); });
    auto files = test::linkBook();
    files["OEBPS/second.xhtml"].replace(
            "</body>",
            "<p>Again <a role='doc-noteref' href='Notes/foot%20notes.xhtml#long'>same note</a>.</p></body>");
    QVERIFY(test::writeBook(directory.path(), "reflow-note.epub", files));
    const auto localPath = directory.filePath("reflow-note.epub");
    auto lease = std::make_shared<SourceLease>();
    ReaderSession session(testFonts, testPlaceholder);
    bool ready = false;
    session.open({ QUrl::fromLocalFile(localPath).toString(),
                   localPath,
                   { 800, 900 },
                   { { "inpage_footnotes", true }, { "font_pixels", 32 } },
                   {},
                   lease,
                   localResourceFactory(localPath, lease) },
                 [&](OpeningResult result) { ready = result.ready(); });
    QTRY_VERIFY(ready && !session.busy());
    QVERIFY(session.goToChapter(1));
    QTRY_VERIFY(!session.busy());
    for (int i = 0; i < 50 && session.state().value("note_reference").toString().isEmpty(); ++i) {
        QVERIFY(session.turn(1));
        QTRY_VERIFY(!session.busy());
    }
    const auto ref = session.state().value("note_reference").toString();
    QVERIFY(!ref.isEmpty());
    QCOMPARE(session.chapterTitle(), QStringLiteral("Passages"));
    session.resize({ 800, 1600 });
    QTRY_VERIFY(!session.busy());
    QCOMPARE(session.state().value("note_reference").toString(), ref);
    const int mixed = session.page();
    const auto start = session.pageStart();
    QVERIFY(!start.isEmpty());
    kobalt::reader::OverlayPiece<LinkPanel> linkPanel;
    kobalt::reader::OverlayPiece<SearchPanel> searchPanel;
    kobalt::reader::NavigationController controller(
            session, [] { return false; }, linkPanel, searchPanel);
    controller.links.updateReturn = [] { };
    QVERIFY(controller.goToContents(QStringLiteral("2"), false));
    QTRY_VERIFY(!session.busy());
    controller.finishPassage();
    QVERIFY(session.page() > mixed);
    QVERIFY(!controller.returnAction(false, false, {}).text.isEmpty());
    // Ordinary page turns back to the same screen use its body anchor.
    for (int i = 0; i < 100 && session.page() > mixed; ++i) {
        QVERIFY(session.turn(-1));
        QTRY_VERIFY(!session.busy());
    }
    QCOMPARE(session.page(), mixed);
    QCOMPARE(session.pageStart(), start);
    QVERIFY(session.state().value("note_reference").toString().isEmpty());
    const auto action = controller.returnAction(false, false, {});
    QVERIFY2(action.text.isEmpty(), "Return to page offered on the same mixed page");
}

void ReaderLifecycleTests::progressStackBookmarkOnClose_data()
{
    QTest::addColumn<bool>("turn");
    QTest::newRow("stay") << false;
    QTest::newRow("turn") << true;
}

// A close keeps the imported Stack CFI or exports the CFI of the new page.
void ReaderLifecycleTests::progressStackBookmarkOnClose()
{
    QFETCH(bool, turn);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    const QString location = "OEBPS/c2.xhtml^^epubcfi(/6/4[c2]!/4/4/2[kobo.2.1])";
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, location, 100, 1, true };
    host.positions = nickel::positionCodec();
    host.importHostProgress = true;
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QCOMPARE(host.session()->state().value("imported_native_location").toString(), location);
    if (turn) {
        QVERIFY(host.session()->turn(1));
        QTRY_VERIFY(!host.session()->busy());
    }
    host.window()->close();
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(host.progress->writes, 1);
    const auto saved = host.progress->current.location;
    QVERIFY2(saved.startsWith("OEBPS/c2.xhtml^^epubcfi("), qPrintable(saved));
    QCOMPARE(saved == location, !turn);
}

// A fallback page must not replace the synced bookmark, even after reopening.
void ReaderLifecycleTests::progressOpeningPreservesUnresolvedBookmark_data()
{
    QTest::addColumn<QString>("legacyLocation");
    QTest::newRow("retry") << QString();
    QTest::newRow("upgrade-qt6") << QString("epubcfi(/6/9998!/4/2)");
    QTest::newRow("upgrade-qt5") << QString("OEBPS/c2.xhtml%5E%5Eepubcfi%28/6/9998%21/4/2%29");
}

void ReaderLifecycleTests::progressOpeningPreservesUnresolvedBookmark()
{
    QFETCH(QString, legacyLocation);
    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    ReadingProgress synced{ identity, "epubcfi(/6/9998!/4/2)", 100, 1, true };
    if (!legacyLocation.isEmpty())
        synced.location.prepend("OEBPS/c2.xhtml^^");
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = synced;
    host.positions = nickel::positionCodec();
    host.importHostProgress = true;
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    QString localPosition;
    for (int opening = 1; opening <= 2; ++opening) {
        host.open(textBook, nativeSize);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), opening, 30000);
        Canvas canvas(host.window(), nativeSize);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QTRY_VERIFY(!host.session()->busy());
        if (opening == 1) {
            const auto initial = host.session()->state().value("position").toString();
            QVERIFY(host.session()->turn(1));
            QTRY_VERIFY(!host.session()->busy());
            localPosition = host.session()->state().value("position").toString();
            QVERIFY(!localPosition.isEmpty() && localPosition != initial);
        } else {
            QCOMPARE(host.session()->state().value("position").toString(), localPosition);
        }
        host.window()->close();
        QTRY_COMPARE_WITH_TIMEOUT(closed.count(), opening, 10000);
        QCOMPARE(host.progress->writeAttempts, 0);
        QVERIFY(host.progress->current == synced);
        auto saved = storage::readBookState(paths, identity, paths.bookState(identity)).object;
        QVERIFY(!saved.value("position").toString().isEmpty());
        if (opening == 1 && !legacyLocation.isEmpty()) {
            // Model the older build saving a fallback page before Nickel was updated.
            mainthread::AllowBlocking allow("seed a legacy progress checkpoint");
            auto legacy = synced;
            legacy.location = legacyLocation;
            saved["nickel_progress"] = legacy.json();
            saved.remove("native_import_checked");
            QVERIFY(storage::writeBookState(paths, identity, saved));
        }
    }
}

// The same character appears both under the citation and in the Notes chapter.
void ReaderLifecycleTests::progressFallbackRestoresNoteContinuation()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(test::writeBook(directory.path(), "notes.epub", test::linkBook()));
    const auto path = directory.filePath("notes.epub");
    const auto identity = QUrl::fromLocalFile(path).toString();
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(paths.preferences(), { { "inpage_footnotes", true } }));
    renderingMode::setOverride(0);
    const auto restoreMode = qScopeGuard([] { renderingMode::setOverride(-1); });
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.positions = nickel::positionCodec();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/first.xhtml", 100, 1, true };
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    const ReadingProgress synced{ identity, "epubcfi(/6/9998!/4/2)", 200, 1, true };
    QString position, reference;
    int page = -1;
    for (int opening = 1; opening <= 3; ++opening) {
        // Compare an ordinary local reopen with fallback after a later sync.
        if (opening == 3) {
            host.progress = std::make_shared<test::HostProgress>();
            host.progress->current = synced;
            host.importHostProgress = true;
        }
        host.open(path, nativeSize);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), opening, 30000);
        Canvas canvas(host.window(), nativeSize);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        auto *session = host.session();
        QTRY_VERIFY(!session->busy());
        if (opening == 1) {
            for (int turn = 0; turn < 5 && reference.isEmpty(); ++turn) {
                QVERIFY(session->turn(1));
                QTRY_VERIFY(!session->busy());
                reference = session->state().value("note_reference").toString();
            }
            QVERIFY2(!reference.isEmpty(), "Expected a note-only page in References");
            position = session->state().value("position").toString();
            QVERIFY(!position.isEmpty());
            page = session->page();
        }
        QCOMPARE(session->nativePositionFallback(), opening == 3);
        QCOMPARE(session->chapterTitle(), QStringLiteral("References"));
        QCOMPARE(session->page(), page);
        QCOMPARE(session->state().value("position").toString(), position);
        QCOMPARE(session->state().value("note_reference").toString(), reference);
        host.window()->close();
        QTRY_COMPARE_WITH_TIMEOUT(closed.count(), opening, 10000);
        const auto saved =
                storage::readBookState(paths, identity, paths.bookState(identity)).object;
        QCOMPARE(saved.value("position").toString(), position);
        QCOMPARE(saved.value("note_reference").toString(), reference);
    }
    QCOMPARE(host.progress->writeAttempts, 0);
    QVERIFY(host.progress->current == synced);
}

// Checks that opening marks the book as reading in Nickel once, writes no position and does not retry after a failure.
void ReaderLifecycleTests::nativeOpeningStatus_data()
{
    QTest::addColumn<bool>("fails");
    QTest::newRow("saved") << false;
    QTest::newRow("failed") << true;
}

void ReaderLifecycleTests::nativeOpeningStatus()
{
    QFETCH(bool, fails);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.progress->failWrite = fails;
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    bool prepared = false;
    host.window()->preparePresentation([&](bool ready) { prepared = ready; });
    QTRY_VERIFY(prepared);
    QCOMPARE(host.progress->openingAttempts, 1);
    QCOMPARE(host.progress->writeAttempts, 0);
    QCOMPARE(host.progress->current.modified, qint64(100));
    QCOMPARE(host.progress->current.location, QString("OEBPS/c1.xhtml"));
    host.progress->failWrite = false;
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    // A retry of the opening status would need an armed timer. Wait for
    // the follow-up work of the opening to end instead of for a time.
    QTRY_VERIFY2_WITH_TIMEOUT(
            activeReaderTimers(host.window()).isEmpty(),
            qPrintable("Active reader timers: " + activeReaderTimers(host.window()).join(", ")),
            10000);
    QCOMPARE(host.progress->openingAttempts, 1);
    QCOMPARE(host.progress->writeAttempts, 0);
    host.window()->preparePresentation([](bool) { });
    QTest::qWait(50);
    QCOMPARE(host.progress->openingAttempts, 1);
    QVERIFY(!host.window()->findChild<QTimer *>("nativeOpeningSaveTimer"));
}

void ReaderLifecycleTests::nativeProgressWaitsForSleep_data()
{
    QTest::addColumn<QString>("outcome");
    for (const auto *outcome : { "saved", "newer", "failed" }) {
        QTest::newRow(outcome) << QString::fromLatin1(outcome);
    }
}

// A reading pause saves the local position. Sleep also writes Nickel's copy.
void ReaderLifecycleTests::nativeProgressWaitsForSleep()
{
    QFETCH(QString, outcome);
    QTemporaryDir root;
    auto paths = testPaths();
    paths.directory = root.path();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QCOMPARE(host.progress->writes, 0);
    const int writes = host.progress->writes;
    QVERIFY(host.session()->go(1));
    QTRY_VERIFY(!host.session()->busy());
    const auto anchor = host.session()->state().value("position").toString();
    const auto stored = [&] {
        return storage::readBookState(paths, identity).object.value("position").toString();
    };
    QTRY_COMPARE_WITH_TIMEOUT(stored(), anchor, 5000);
    // The row can be visible before the reader receives the save acknowledgement.
    QTRY_VERIFY(host.window()->flushBeforeStandby());
    QCOMPARE(host.progress->writes, writes);
    QString error;
    const auto expected = host.session()->savedNativePosition(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(!expected.isEmpty());
    // The fixture has no main-text boundary. Nickel gets progress through the book,
    // even when the renderer has page numbers for just the current chapter.
    QVERIFY(!host.session()->hasMainTextBoundary());
    const double percent = host.session()->progressPercent();
    if (outcome == "newer") {
        host.progress->publish({ identity, "OEBPS/c3.xhtml#kobo.8.1:7", 200, 1, true });
    }
    host.progress->failWrite = outcome == "failed";
    // The old busy wording must not turn an unverified write into a retry.
    host.progress->writeError =
            strings::get("error.nickel_database_is_busy_local_position_was_retained");
    const auto before = host.progress->current;
    host.window()->sleepReader();
    QCOMPARE(host.progress->writes, writes + (outcome == "saved" ? 1 : 0));
    if (outcome == "failed")
        QCOMPARE(host.progress->writeAttempts, 1);
    if (outcome == "saved") {
        QCOMPARE(host.progress->current.location, expected);
        QCOMPARE(host.progress->percent, percent);
    } else {
        QVERIFY(host.progress->current == before);
    }
    QCOMPARE(stored(), anchor);
    if (outcome == "saved") {
        host.window()->wakeReader();
        QTRY_VERIFY(!host.session()->busy());
        QCOMPARE(host.session()->state().value("position").toString(), anchor);
        host.progress->publish({ identity, "OEBPS/c3.xhtml#kobo.8.1:7",
                                 host.progress->current.modified + 100, 1, true });
        host.window()->progressTick();
        QWidget *card = nullptr;
        QTRY_VERIFY((card = host.window()->findChild<QWidget *>("syncedPosition"))
                    && card->isVisible());
        auto *keep = card->findChild<QPushButton *>("keepPosition");
        QVERIFY(keep);
        QTest::mouseClick(keep, Qt::LeftButton);
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
        QTRY_VERIFY(!host.session()->busy());
        host.window()->sleepReader();
        QCOMPARE(host.progress->writes, writes + 2);
        QCOMPARE(host.progress->current.location, expected);
    }
}

// Leaving the book and then the app saves the place, and the book closes when the app returns.
void ReaderLifecycleTests::exitResumesWithTheApp()
{
    const auto paths = testPaths();
    bool suspended = false;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&suspended](ReaderHostServices &services) {
        services.lifecycle.suspended = [&suspended] { return suspended; };
    };
    CloseHost cleanup{ host };
    const auto active = qScopeGuard([&suspended] { suspended = false; });
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    const auto identity = host.book()->identity();
    const auto stored = [&] {
        return storage::readBookState(paths, identity).object.value("position").toString();
    };
    const auto position = [&] { return host.session()->state().value("position").toString(); };
    // The first paint queues a checkpoint. Wait for it before turning so it
    // cannot capture the position that the exit checkpoint must save.
    QTRY_VERIFY(!position().isEmpty() && !host.window()->pendingStorageSave()
                && stored() == position());
    const auto opening = position();
    const int first = host.session()->page();
    for (int page = first + 1; page <= first + 2; ++page) {
        test::skipPageTurnWindow();
        host.window()->pageButton(1);
        QTRY_VERIFY(!host.session()->busy() && host.session()->page() == page);
        QTRY_VERIFY(!host.window()->pendingStorageSave());
    }
    const auto read = position();
    QVERIFY(!read.isEmpty());
    QVERIFY(read != opening);
    QCOMPARE(stored(), opening);

    // The exit waits for a page that is still being prepared.
    QVERIFY(host.session()->goToFraction(0.5));
    QVERIFY(host.session()->busy());
    QVERIFY(!host.window()->close());
    suspended = true;
    qApp->applicationStateChanged(Qt::ApplicationInactive);
    host.window()->checkpoint();
    QCOMPARE(stored(), read);
    QTRY_VERIFY(!host.session()->busy());
    QCOMPARE(closed.count(), 0);

    suspended = false;
    qApp->applicationStateChanged(Qt::ApplicationActive);
    QTRY_COMPARE(closed.count(), 1);
}
