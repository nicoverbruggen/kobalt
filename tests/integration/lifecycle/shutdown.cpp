#include "suite.h"
#include "fixture.h"
#include "ui/dialogs/choice_modal.h"

using namespace lifecycle;

void ReaderLifecycleTests::sleepOpeningSaveFailure_data()
{
    QTest::addColumn<QString>("handoff");
    for (const auto *value :
         { "ordinary-sleep", "recovered", "persistent", "sleep-during-retry", "required",
           "repaired-before-usb", "low-battery", "parked-low-battery" })
        QTest::newRow(value) << QString::fromLatin1(value);
}

void ReaderLifecycleTests::sleepOpeningSaveFailure()
{
    QFETCH(QString, handoff);
    auto paths = testPaths();
    bool suspended = false, saved = true;
    int completions = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&] { return suspended; };
        if (handoff == "parked-low-battery")
            services.hardware.battery = [] { return BatteryStatus{ 5, false, false }; };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    auto *reader = host.window();
    QTRY_VERIFY(!host.session()->busy());
    const auto identity = host.book()->identity();
    const auto position = [&] {
        return storage::readBookState(paths, identity).object.value("position").toString();
    };
    const auto before = host.session()->state().value("position").toString();
    QVERIFY(!before.isEmpty());
    bool checkpointed = false;
    host.book()->checkpointForClose([&](bool ok) { checkpointed = ok; });
    QTRY_VERIFY(checkpointed);
    QCOMPARE(position(), before);
    const auto sql = [&](const QString &statement) {
        return storage::profileTransaction(
                paths.directory, [&](QSqlDatabase &db) { return QSqlQuery(db).exec(statement); });
    };
    const auto repair = [&] { return sql("DROP TRIGGER IF EXISTS refuse_sleep_checkpoint"); };
    const auto restore = qScopeGuard([&] {
        repair();
        suspended = false;
    });
    QVERIFY(sql("CREATE TRIGGER refuse_sleep_checkpoint BEFORE UPDATE ON book_state "
                "BEGIN SELECT RAISE(ABORT,'sleep checkpoint'); END"));
    QVERIFY(host.session()->go(1));
    QTRY_VERIFY(!host.session()->busy());
    const auto after = host.session()->state().value("position").toString();
    QVERIFY(!after.isEmpty() && after != before);
    suspended = true;
    const auto retry = [&] { return reader->findChild<QPushButton *>("closeSaveRetry"); };
    if (handoff == "ordinary-sleep") {
        reader->sleepReader();
        QTRY_VERIFY(reader->flushBeforeStandby() && !reader->pendingStorageSave());
        QVERIFY(!reader->automation().transitionSaveFailed());
        QVERIFY(!retry() || !retry()->isVisible());
        QCOMPARE(position(), before);
        return;
    }

    std::atomic_int failures{ 0 };
    initializeDiagnostics(paths.directory + "/diagnostics", false);
    pauseDiagnostics(false);
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == QLatin1String("local-close-save-failed"))
            ++failures;
    });
    const auto resetDiagnostics = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    reader->hide(); // The opening view still owns the screen.
    reader->setOpeningSaveState(OpeningSaveState::Sleeping);
    reader->finishStorageSave([&](bool ok) {
        ++completions;
        saved = ok;
    });
    QVERIFY(reader->pendingStorageSave());
    QVERIFY(!reader->flushBeforeStandby());
    QTRY_VERIFY(reader->openingSaveParked());
    QVERIFY(reader->automation().transitionSaveFailed());
    QTRY_VERIFY(!reader->pendingStorageSave() && reader->flushBeforeStandby());
    QCOMPARE(failures.load(), 3);
    QCOMPARE(completions, 0);
    QCOMPARE(position(), before);
    if (handoff == "parked-low-battery") {
        // The fault stays. At 5% the parked reader must not turn each
        // standby poll into another write that refuses standby.
        const auto beforeStandby = nickel::readerStandbyCheck(reader);
        QTRY_VERIFY(!beforeStandby());
        for (int poll = 0; poll < 5; ++poll) {
            QCoreApplication::processEvents();
            QVERIFY2(!beforeStandby(), qPrintable(QString("standby poll %1").arg(poll)));
        }
        QCOMPARE(failures.load(), 3);
        QCOMPARE(position(), before);
        return;
    }
    if (handoff == "recovered") {
        // A later routine write can leave the profile WAL unsynced even
        // when the failed reader checkpoint has finished all its attempts.
        const QString other = "standby-wal";
        {
            storage::RoutineWrites routine;
            QVERIFY(storage::writeBookState(paths, other, { { "book", other } }));
        }
        QVERIFY(storage::profileCheckpointDue());
        QVERIFY(!nickel::readerStandbyCheck(nullptr)());
        const auto beforeStandby = nickel::readerStandbyCheck(reader);
        {
            QSemaphore release;
            storage::RecordWriter blocker;
            const auto unblock = qScopeGuard([&] { release.release(); });
            // Keep the shared writer ahead of the checkpoint until both standby checks run.
            blocker.post(
                    [&] {
                        release.acquire();
                        return true;
                    },
                    {});
            QVERIFY(beforeStandby());
            QVERIFY(storage::profileCheckpointPending());
            QVERIFY(beforeStandby());
        }
        QTRY_VERIFY(!beforeStandby());
        QVERIFY(!storage::profileHasUnsyncedWrites());
    }
    QVERIFY(!retry());
    QVERIFY(!reader->isVisible());
    reader->setOpeningSaveState(OpeningSaveState::Sleeping);
    const bool repaired = handoff == "recovered" || handoff == "repaired-before-usb";
    if (repaired)
        QVERIFY(repair());
    if (handoff == "required" || handoff == "repaired-before-usb") {
        reader->setOpeningSaveState(OpeningSaveState::Required);
        reader->setOpeningSaveState(OpeningSaveState::Required);
    } else if (handoff == "low-battery") {
        reader->setOpeningSaveState(OpeningSaveState::LowBatteryShutdown);
        QTRY_COMPARE(completions, 1);
        QVERIFY(!saved);
        QCOMPARE(position(), before);
        QVERIFY(!reader->pendingStorageSave());
        return;
    } else {
        suspended = false;
        reader->setOpeningSaveState(OpeningSaveState::Awake);
        reader->setOpeningSaveState(OpeningSaveState::Awake);
    }
    if (handoff == "sleep-during-retry") {
        QTRY_VERIFY(retry() && retry()->isVisible());
        {
            QSemaphore entered, release;
            storage::RecordWriter blocker;
            const auto unblock = qScopeGuard([&] { release.release(); });
            blocker.post(
                    [&] {
                        entered.release();
                        return release.tryAcquire(1, 5000);
                    },
                    {});
            QVERIFY(entered.tryAcquire(1, 5000));
            retry()->click();
            QVERIFY(reader->pendingStorageSave());
            suspended = true;
            reader->setOpeningSaveState(OpeningSaveState::Sleeping);
            QVERIFY(!reader->isVisible());
            QVERIFY(!reader->openingSaveParked());
            QCOMPARE(completions, 0);
        }
        QTRY_VERIFY(reader->openingSaveParked());
        QVERIFY(!reader->isVisible());
        QVERIFY(!retry() || !retry()->isVisible());
        QCOMPARE(position(), before);
        QCOMPARE(completions, 0);
        QVERIFY(repair());
        suspended = false;
        reader->setOpeningSaveState(OpeningSaveState::Awake);
    } else if (!repaired) {
        QTRY_VERIFY(retry() && retry()->isVisible());
        QCOMPARE(completions, 0);
        QCOMPARE(position(), before);
        QCOMPARE(failures.load(), 4); // Three at sleep and one on wake or required handoff.
        // This is a second sleep after wake, or USB cancellation while still asleep.
        suspended = true;
        reader->setOpeningSaveState(OpeningSaveState::Sleeping);
        QTRY_VERIFY(reader->openingSaveParked() && !reader->isVisible());
        QTRY_VERIFY(!retry() || !retry()->isVisible());
        suspended = false;
        reader->setOpeningSaveState(OpeningSaveState::Awake);
        QTRY_VERIFY(retry() && retry()->isVisible());
        QCOMPARE(failures.load(), 5);
        QVERIFY(!reader->close());
        QCoreApplication::processEvents();
        QVERIFY(host.window() == reader && reader->isVisible());
        QVERIFY(retry() && retry()->isVisible());
        QCOMPARE(completions, 0);
        QCOMPARE(position(), before);
        QVERIFY(repair());
        QTest::mouseClick(retry(), Qt::LeftButton);
    }
    QTRY_COMPARE(completions, 1);
    QVERIFY(saved);
    QCOMPARE(position(), after);
}

void ReaderLifecycleTests::shutdownFinalSave_data()
{
    QTest::addColumn<QString>("outcome");
    for (const auto &outcome :
         { "saved", "failed", "persistent-failure", "persistent-retry", "persistent-firmware-exit",
           "battery-low", "battery-low-held", "newer", "timeout" }) {
        QTest::newRow(outcome) << QString::fromLatin1(outcome);
    }
}

void ReaderLifecycleTests::shutdownFinalSave()
{
    QFETCH(QString, outcome);
    QTemporaryDir root;
    auto paths = testPaths();
    paths.directory = root.path();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };

    // Ends before the cleanup closes the reader, so a failed row never
    // leaves the engine worker held.
    struct ResetDelay
    {
        ~ResetDelay()
        {
            delayShutdownEncoding = false;
            releaseShutdownEncoding = true;
        }
    } resetDelay;

    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    host.positions.encode = shutdownPosition;
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!host.session()->busy());
    const int writes = host.progress->writes;
    host.progress->failWrite =
            outcome == "failed" || outcome.startsWith("persistent-") || outcome == "battery-low";
    if (outcome == "newer") {
        host.progress->publish({ identity, "OEBPS/c3.xhtml#kobo.8.1:7", 200, 1, true });
    }
    const auto before = host.progress->current;
    shutdownEncodingReturned = releaseShutdownEncoding = false;
    delayShutdownEncoding = outcome == "timeout";
    const int attempts = host.progress->writeAttempts;
    int completed = 0;
    QElapsedTimer elapsed;
    elapsed.start();
    host.progress->holdFinish = outcome == "battery-low-held";
    host.window()->prepareShutdown([&] { ++completed; }, outcome.startsWith("battery-low"));
    // The engine mapping has a 2 s deadline. Check the timer and run it
    // now instead of waiting for it.
    QPointer<QTimer> mappingDeadline = transitionMappingDeadline(host.window());
    QVERIFY(mappingDeadline);
    const auto runMappingDeadline = [&] {
        mappingDeadline->stop();
        QMetaObject::invokeMethod(mappingDeadline, "timeout", Qt::DirectConnection);
    };
    if (outcome == "battery-low-held") {
        QTRY_VERIFY(host.progress->finishDone);
        // The deadline bounds only the mapping, which has returned and
        // cancelled it, so nothing releases the held storage finish.
        QVERIFY(!mappingDeadline || !mappingDeadline->isActive());
        QCoreApplication::processEvents();
        QCOMPARE(completed, 0);
        // The final position was written before the held finish began.
        QCOMPARE(host.progress->writeAttempts, attempts + 1);
        QCOMPARE(host.progress->writesAtFinish, writes + 1);
        QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveRetry"));
        host.progress->holdFinish = false;
        host.progress->completeFinish(true);
        elapsed.restart();
    }
    const auto armedRetry = [&]() -> QTimer * {
        for (auto *timer : host.window()->findChildren<QTimer *>("transitionSaveRetry")) {
            if (timer->isActive())
                return timer;
        }
        return nullptr;
    };
    if (outcome == "failed" || outcome.startsWith("persistent-") || outcome == "battery-low") {
        // The test advances each retry itself, even if a busy host delivers its timer first.
        struct HoldRetries : QObject
        {
            bool eventFilter(QObject *object, QEvent *event) override
            {
                return event->type() == QEvent::Timer
                        && object->objectName() == "transitionSaveRetry";
            }
        } hold;

        qApp->installEventFilter(&hold);
        const int expectedAttempts = outcome == "failed" ? 1 : 3;
        for (int attempt = 1; attempt <= expectedAttempts; ++attempt) {
            QTRY_VERIFY(armedRetry());
            QCOMPARE(host.progress->writeAttempts - attempts, attempt);
            auto *retry = armedRetry();
            QVERIFY(retry->isSingleShot());
            QCOMPARE(retry->interval(), 100);
            if (outcome == "failed")
                host.progress->failWrite = false;
            retry->stop();
            QMetaObject::invokeMethod(retry, "timeout", Qt::DirectConnection);
        }
    }
    if (outcome.startsWith("persistent-")) {
        QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveQuit"));
        QCOMPARE(completed, 0);
        QCOMPARE(host.progress->writeAttempts - attempts, 3);
        QVERIFY(!armedRetry());
        if (outcome == "persistent-retry") {
            const auto notice = [&] {
                return dynamic_cast<ui::ChoiceModal *>(
                        host.window()->findChild<QWidget *>("closeSaveError"));
            };
            QVERIFY(notice());
            QCOMPARE(notice()->titleLabel()->text(), strings::get("closing.failed"));
            notice()->primaryButton()->click();
            QTRY_VERIFY(notice() && notice()->isVisible());
            QCOMPARE(notice()->titleLabel()->text(), strings::get("closing.retry_failed"));
            QCOMPARE(notice()->descriptionLabel()->text(), strings::get("closing.quit_warning"));
            host.progress->failWrite = false;
            host.window()->findChild<QPushButton *>("closeSaveRetry")->click();
        } else if (outcome == "persistent-firmware-exit") {
            host.window()->prepareShutdown([&] { ++completed; }, true);
            QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveQuit")->isVisible());
        } else
            host.window()->findChild<QPushButton *>("closeSaveQuit")->click();
    }
    if (outcome == "timeout") {
        // The held mapping cannot finish the transition; the deadline does.
        QVERIFY(mappingDeadline && mappingDeadline->isActive());
        QCoreApplication::processEvents();
        QCOMPARE(completed, 0);
        runMappingDeadline();
    }
    QTRY_COMPARE_WITH_TIMEOUT(completed, 1, 3000);
    QVERIFY(elapsed.elapsed() < 2400);
    if (outcome == "timeout") {
        QVERIFY(!shutdownEncodingReturned);
        releaseShutdownEncoding = true;
        QTRY_VERIFY(shutdownEncodingReturned.load());
        // Drain the late engine callback while the window remains alive.
        QTest::qWait(100);
    }
    delayShutdownEncoding = false;
    QCOMPARE(completed, 1);
    if (outcome == "persistent-failure" || outcome == "battery-low") {
        QCOMPARE(host.progress->writeAttempts - attempts, 3);
        QVERIFY(host.window()->automation().transitionSaveFailed());
        QVERIFY(!armedRetry());
    }
    QCOMPARE(host.progress->writes,
             writes
                     + (outcome == "saved" || outcome == "failed" || outcome == "persistent-retry"
                                        || outcome == "battery-low-held"
                                ? 1
                                : 0));
    if (outcome != "saved" && outcome != "failed" && outcome != "persistent-retry"
        && outcome != "battery-low-held") {
        QVERIFY(host.progress->current == before);
    }
    const auto local = storage::readBookState(paths, identity).object;
    QVERIFY(!local.value("position").toString().isEmpty());
}
