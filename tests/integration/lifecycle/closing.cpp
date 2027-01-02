#include "suite.h"
#include "fixture.h"
#include "ui/dialogs/choice_modal.h"

using namespace lifecycle;

// Checks the final sync at close and sleep: local position first, a bounded wait and wake during it; HTTPS rows use a loopback server.
void ReaderLifecycleTests::kosyncFinal_data()
{
    QTest::addColumn<QString>("transition");
    QTest::addColumn<bool>("inFlight");
    if (qEnvironmentVariableIsEmpty("KOBALT_KOSYNC_TEST_SERVER")) {
        QTest::newRow("close") << "close" << false;
        QTest::newRow("toolbar-home") << "toolbar-home" << false;
        QTest::newRow("physical-home") << "physical-home" << false;
        QTest::newRow("home-disabled") << "home-disabled" << false;
        QTest::newRow("sleep") << "sleep" << false;
        QTest::newRow("close-during-opening") << "close" << true;
        QTest::newRow("sleep-during-opening") << "sleep" << true;
        QTest::newRow("wake-during-final") << "wake" << false;
        QTest::newRow("busy-event-loop") << "blocked" << false;
    } else {
        QTest::newRow("https-close") << "https-close" << false;
        QTest::newRow("https-sleep") << "https-sleep" << false;
        QTest::newRow("https-filename-close") << "https-filename-close" << false;
        QTest::newRow("https-filename-sleep") << "https-filename-sleep" << false;
        QTest::newRow("https-wake-recovery") << "https-wake-recovery" << false;
        for (const auto *state : { "handoff", "busy", "cancel", "deadline", "sleep" }) {
            const auto name = QByteArray("https-manual-") + state;
            QTest::newRow(name.constData()) << QString::fromLatin1(name) << false;
        }
        QTest::newRow("https-switch-close") << "https-switch-close" << false;
        for (const auto *decision : { "keep", "resume", "dismiss", "invalid" }) {
            const auto name = QByteArray("https-choice-") + decision;
            QTest::newRow(name.constData()) << QString::fromLatin1(name) << false;
        }
    }
}

void ReaderLifecycleTests::kosyncFinal()
{
    QFETCH(QString, transition);
    QFETCH(bool, inFlight);
    const bool live = transition.startsWith("https-");
    if (live)
        transition.remove(0, 6);
    if (live && transition == "wake-recovery") {
        verifyKosyncWakeRecovery();
        return;
    }
    if (live && transition.startsWith("manual-")) {
        verifyKosyncManualHandoff(transition.mid(7));
        return;
    }
    if (live && transition.startsWith("choice-")) {
        verifyKosyncChoice(transition.mid(7));
        return;
    }
    bool filename = transition.startsWith("filename-");
    const bool switchMatching = transition.startsWith("switch-");
    if (switchMatching)
        transition.remove(0, 7);
    if (filename)
        transition.remove(0, 9);
    QTcpServer stalled;
    if (!live)
        QVERIFY(stalled.listen(QHostAddress::LocalHost));
    QSignalSpy attempts(&stalled, &QTcpServer::newConnection);
    auto paths = testPaths();
    QVERIFY(storage::writeJson(
            paths.syncAccount(),
            { { "schema", 1 },
              { "server",
                live ? qEnvironmentVariable("KOBALT_KOSYNC_TEST_SERVER")
                     : QString("https://127.0.0.1:%1").arg(stalled.serverPort()) },
              { "username",
                live ? qEnvironmentVariable("KOBALT_KOSYNC_TEST_USER") : QString("test-reader") },
              { "key", QString(32, 'a') },
              { "device_id", "test-device" },
              { "automatic", true },
              { "sync_on_close", transition != "home-disabled" },
              { "match_method", filename ? "filename" : "binary" } }));
    qint64 clock = 0;
    bool hidden = false;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&clock, &hidden](ReaderHostServices &services) {
        services.lifecycle.suspended = [&hidden] { return hidden; };
        services.lifecycle.monotonicMilliseconds = [&clock] { return clock; };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    if (live) {
        bool prepared = false;
        host.window()->preparePresentation([&](bool ready) { prepared = ready; });
        QTRY_VERIFY_WITH_TIMEOUT(prepared, 1500);
        QVERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    }
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    if (live) {
        QVERIFY(buildKosyncPage(host));
        auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
        QVERIFY(status);
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.up_to_date"), 12000);
        QVERIFY(showsSyncTime(host.window()));
        // Time alone does not sync; a changed position after the interval does.
        status->setText("unchanged position");
        clock += 16 * 60000;
        host.window()->refreshHostPresentation();
        QCoreApplication::processEvents();
        QCOMPARE(status->text(), QString("unchanged position"));
        QVERIFY(host.session()->go(1));
        QTRY_VERIFY(!host.session()->busy());
        QTRY_VERIFY(status->text() != QString("unchanged position"));
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.up_to_date"), 12000);
        if (switchMatching) {
            auto *matching = host.window()->findChild<QPushButton *>("kosyncMatching");
            QVERIFY(matching);
            matching->click();
            auto *option = host.window()->findChild<QAbstractButton *>("kosyncFilename");
            QVERIFY(option);
            option->click();
            QCOMPARE(status->text(), strings::get("kosync.matching_changed"));
            QVERIFY(!kosync::Client(paths.syncAccount()).lastSync().isValid());
            QVERIFY(!showsSyncTime(host.window()));
            auto *sync = host.window()->findChild<QPushButton *>("kosyncNow");
            QVERIFY(sync);
            sync->click();
            QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.up_to_date"), 12000);
            filename = true;
        }
    } else {
        QTRY_VERIFY(host.window()->findChild<QWidget *>("kosyncOpening"));
        QTRY_VERIFY(attempts.count() > 0);
    }
    if (!inFlight) {
        if (!live)
            QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("kosyncCancel")));
        QVERIFY(host.session()->go(1));
        QTRY_VERIFY(!host.session()->busy());
    }
    const auto document =
            filename ? host.session()->syncFilenameDigest() : host.session()->syncDigest();
    const auto position = host.session()->state().value("position").toString();
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    const int openingAttempts = attempts.count();
    QElapsedTimer elapsed;
    elapsed.start();
    QPointer<ReaderWindow> window = host.window();
    const bool home = transition.contains("home");
    bool saved = false;
    if (home) {
        hidden = transition == "physical-home";
        window->checkpointForBackground([&](bool ok) { saved = ok; });
        if (transition != "toolbar-home")
            QTRY_VERIFY(saved);
        if (transition == "home-disabled") {
            QCOMPARE(storage::readBookState(paths, identity).object.value("position").toString(),
                     position);
            QVERIFY(!window->pendingNetworkSync());
            QCOMPARE(attempts.count(), openingAttempts);
            return;
        }
    } else if (transition == "close")
        window->close();
    else
        window->sleepReader();
    if (!live)
        QTRY_VERIFY(window && window->pendingNetworkSync());
    if (!live && !inFlight)
        QTRY_VERIFY_WITH_TIMEOUT(attempts.count() > openingAttempts, 1500);
    if (transition == "toolbar-home")
        QVERIFY(!saved);
    // Close queues the local save. Wait for its completion before inspecting the file.
    QTRY_COMPARE(storage::readBookState(paths, identity).object.value("position").toString(),
                 position);
    if (transition == "blocked") {
        // CPU suspension must not depend on a timer firing on the GUI thread.
        QTest::qSleep(2100);
        QVERIFY(!window->pendingNetworkSync());
        QCoreApplication::processEvents();
    }
    if (transition == "wake") {
        window->wakeReader();
        QVERIFY(!window->pendingNetworkSync());
        QTRY_VERIFY(window->findChild<QWidget *>("kosyncOpening"));
        QVERIFY(click(canvas, window->findChild<QPushButton *>("kosyncCancel")));
    } else {
        // The stalled server never answers, so the final sync ends at its
        // 2 s budget. Run that deadline instead of waiting for it. The
        // busy-event-loop row has already passed it, and a live server
        // answers.
        if (!live && transition != "blocked")
            QVERIFY(runKosyncDeadline(window, 2000));
        QTRY_VERIFY_WITH_TIMEOUT(!window || !window->pendingNetworkSync(), 3500);
        QVERIFY(elapsed.elapsed() < 3500);
        if (transition == "close")
            QTRY_VERIFY(host.idle());
        else if (home) {
            QVERIFY(saved);
            hidden = false;
            QVERIFY(window && window == host.window() && !window->asleep());
            QCOMPARE(opened.count(), 1);
            QCOMPARE(host.session()->state().value("position").toString(), position);
        } else if (!live) {
            QVERIFY(window);
            // Delete the notice that the sleep dismissed, so the check
            // after wake finds the new one.
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            window->wakeReader();
            QTRY_VERIFY(window->findChild<QWidget *>("kosyncOpening"));
            QVERIFY(click(canvas, window->findChild<QPushButton *>("kosyncCancel")));
        }
    }
    if (!live && !inFlight)
        QVERIFY(attempts.count() > openingAttempts);
    if (live) {
        // A second production client observes the final position on the server.
        kosync::Client verify(paths.syncAccount());
        // Closing and sleep write the sync time.
        QVERIFY(verify.lastSync().isValid());
        if (transition != "close")
            QVERIFY(showsSyncTime(window));
        bool received = false;
        QString failure;
        kosync::Progress remote;
        verify.pull(document, [&](kosync::Progress progress, QString error) {
            remote = progress;
            failure = error;
            received = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(received, 12000);
        QVERIFY2(failure.isEmpty(), qPrintable(failure));
        QCOMPARE(remote.position, kosync::uploadPosition(position));
    }
    QCOMPARE(storage::readBookState(paths, identity).object.value("position").toString(), position);
}

void ReaderLifecycleTests::kosyncHome_data()
{
    QTest::addColumn<QString>("action");
    for (const auto *action : { "back", "physical", "forwarded", "late-forward", "quick-return",
                                "double-home", "supersede-back", "interrupt-back", "open-disabled",
                                "close-disabled", "offline", "back-offline", "manual" })
        QTest::newRow(action) << QString::fromLatin1(action);
}

// Hold both replies to check the Home handoff, the uploaded page and the next opening read.
void ReaderLifecycleTests::kosyncHome()
{
    QFETCH(QString, action);
    const bool automatic = action != "manual";
    const bool onOpen = automatic && action != "open-disabled";
    const bool onClose = automatic && action != "close-disabled";
    const bool reconnect = action == "offline" || action == "back-offline";
    const bool twice = action == "double-home";
    const bool superseded = action == "supersede-back";
    const bool quick = action == "quick-return" || twice || superseded;
    bool hidden = false;
    int back = 0;
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://fixture.invalid" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "local" },
                                 { "automatic", automatic },
                                 { "sync_on_open", onOpen },
                                 { "sync_on_close", action != "close-disabled" },
                                 { "sync_on_sleep_wake", !onOpen } }));
    auto http = std::make_shared<KosyncHttpState>();
    auto network = std::make_shared<SyncNetworkState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [http, network, &hidden](ReaderHostServices &services) {
        services.hardware.brand = ReaderBrand::PocketBook;
        services.lifecycle.suspended = [&hidden] { return hidden; };
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
        services.integrations.syncNetwork = [network] {
            return std::make_unique<TestSyncNetwork>(network);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = host.window();
    Canvas canvas(reader, nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    const auto connectWifi = [&] {
        QTRY_VERIFY(network->completed);
        QVERIFY(!network->interactive);
        network->connected = true;
        std::exchange(network->completed, {})(true);
    };
    if (onOpen) {
        connectWifi();
        QTRY_COMPARE(network->releases, 1);
    }
    const auto first = host.session()->state().value("position").toString();
    QVERIFY(host.session()->go(1));
    QTRY_VERIFY(!host.session()->busy());
    const auto local = host.session()->state().value("position").toString();
    QVERIFY(!local.isEmpty() && first != local);
    const int uploads = http->uploads;
    const int connections = network->requests;
    const int requests = http->requests;
    network->connected = onClose && !reconnect;
    http->hold = true;
    const auto physicalHome = [&] {
        hidden = true;
        bool saved = false;
        reader->checkpointForBackground([&](bool ok) { saved = ok; });
        QVERIFY(saved);
    };
    const bool late = action == "late-forward";
    if (action == "physical" || action == "offline" || action == "forwarded" || late
        || (quick && !superseded)) {
        physicalHome();
    } else {
        reader->checkpointForBackground([&](bool ok) {
            back = ok ? 1 : -1;
            if (ok && !superseded)
                reader->homePositionPending = true;
        });
        QTRY_VERIFY(back || reader->pendingNetworkSync());
        QCOMPARE(back, onClose ? 0 : 1);
        if (action == "interrupt-back") {
            physicalHome();
            QCOMPARE(back, -1);
        }
    }
    if (reconnect) {
        QVERIFY(reader->pendingNetworkSync());
        QCOMPARE(http->requests, requests);
        QCOMPARE(network->requests, connections + 1);
        connectWifi();
        QCOMPARE(network->releases, connections);
    }
    if (onClose) {
        QVERIFY(reader->pendingNetworkSync());
        QCOMPARE(http->requests, requests + 1);
        QVERIFY(!http->held.isEmpty() && http->held.last());
        http->held.takeLast()->finish();
        QTRY_COMPARE(http->uploads, uploads + 1);
        QCOMPARE(http->lastUpload.value("progress").toString(), kosync::uploadPosition(local));
        if (!hidden)
            QCOMPARE(back, 0);
        if (quick) {
            hidden = false;
            reader->syncOnResume();
            QCOMPARE(network->requests, connections);
            if (twice) {
                // Return again with the second firmware position still unknown.
                physicalHome();
                hidden = false;
                http->hold = false;
            }
        }
        QVERIFY(!http->held.isEmpty() && http->held.last());
        http->held.takeLast()->finish();
        QTRY_VERIFY(!reader->pendingNetworkSync());
        if (reconnect)
            QCOMPARE(network->releases, connections + 1);
        if (twice) {
            QCOMPARE(network->requests, connections);
            QVERIFY(host.session()->go(1));
            QTRY_VERIFY(!host.session()->busy());
            QCOMPARE(network->requests, connections);
        }
        if (!hidden && (!quick || superseded))
            QCOMPARE(back, 1);
    } else {
        QVERIFY(http->held.isEmpty());
    }
    http->hold = false;
    http->readBody = QJsonDocument(QJsonObject{ { "progress", late ? local : first },
                                                { "percentage", 0.1 },
                                                { "device", "Other" },
                                                { "device_id", "remote" },
                                                { "timestamp", 2 } })
                             .toJson(QJsonDocument::Compact);
    hidden = false;
    if (!quick || twice)
        reader->syncOnResume();
    if (onOpen) {
        QTRY_VERIFY(reader->pendingOpeningSync());
        http->hold = action == "forwarded";
        connectWifi();
        if (http->hold) {
            // The launcher forwards the same book after task activation.
            reader->homePositionPending = true;
            QTRY_VERIFY(!http->held.isEmpty() && http->held.last());
            http->held.takeLast()->finish();
            QVERIFY(!reader->findChild<QWidget *>("kosyncChoice"));
            reader->syncOnResume();
        }
        if (late) {
            // The launcher forwards the same book after the opening reply.
            QTRY_VERIFY(!reader->pendingOpeningSync());
            QVERIFY(!reader->findChild<QWidget *>("kosyncChoice"));
            reader->homePositionPending = true;
            reader->syncOnResume();
        } else {
            QTRY_VERIFY(reader->findChild<QWidget *>("kosyncChoice"));
        }
    }
    QVERIFY(!reader->pendingOpeningSync());
    QCOMPARE(network->requests, connections + int(onOpen) + int(reconnect));
    QCOMPARE(http->uploads, uploads + int(onClose) + int(twice));
    QCOMPARE(opened.count(), 1);
    QCOMPARE(host.window(), reader);
}

void ReaderLifecycleTests::revokedNativeDrainRetainsLocalSave_data()
{
    QTest::addColumn<QString>("scenario");
    for (const auto *scenario :
         { "pending-write", "close-error-visible", "close-during-disposal-retry",
           "sleep-during-disposal-retry", "shutdown-during-sleep", "shutdown-during-disposal-retry",
           "shutdown-with-persistent-failure", "shutdown-during-disposal-write" })
        QTest::newRow(scenario) << QString::fromLatin1(scenario);
}

// Checks that revoking native reading fails its pending save once, ignores the late reply and still offers Retry for a failed local save.
void ReaderLifecycleTests::revokedNativeDrainRetainsLocalSave()
{
    QFETCH(QString, scenario);
    const bool shutdown = scenario.startsWith("shutdown-");
    const bool persistent = scenario == "shutdown-with-persistent-failure";
    const bool inFlight = scenario == "shutdown-during-disposal-write";
    int nativeReplies = 0, localReplies = 0, shutdownReplies = 0;
    bool nativeSaved = true, localSaved = true;
    const auto paths = testPaths();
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
    QTRY_VERIFY(!storage::readBookState(paths, identity).object.isEmpty());
    const auto changeSql = [&](const QString &statement) {
        return storage::profileTransaction(paths.directory, [&](QSqlDatabase &db) {
            QSqlQuery query(db);
            return query.exec(statement);
        });
    };
    QVERIFY(changeSql("CREATE TRIGGER refuse_revoked_checkpoint BEFORE UPDATE ON book_state "
                      "BEGIN SELECT RAISE(ABORT,'test'); END"));

    struct RemoveFailure
    {
        std::function<void()> remove;

        ~RemoveFailure() { remove(); }
    } restore{ [&] { changeSql("DROP TRIGGER IF EXISTS refuse_revoked_checkpoint"); } };

    const auto storedPosition = [&] {
        return storage::readBookState(paths, identity).object.value("position").toString();
    };
    const auto before = storedPosition();
    QVERIFY(host.session()->go(1));
    QTRY_VERIFY(!host.session()->busy());
    const auto position = host.session()->state().value("position").toString();
    QVERIFY(!position.isEmpty() && position != before);
    QPointer<ui::ChoiceModal> previousError;
    std::function<void()> lateDismissal;
    if (scenario == "close-error-visible") {
        host.window()->close();
        QTRY_VERIFY(host.window()->findChild<QWidget *>("closeSaveError"));
        previousError = dynamic_cast<ui::ChoiceModal *>(
                host.window()->findChild<QWidget *>("closeSaveError"));
        QVERIFY(previousError && previousError->isVisible());
        lateDismissal = previousError->dismissed;
        QVERIFY(lateDismissal);
        QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveQuit"));
    }
    host.progress->holdFinish = true;
    host.book()->finishReading([&](NativeActivityResult result) {
        ++nativeReplies;
        nativeSaved = activityCompleted(result);
        QCOMPARE(result, NativeActivityResult::Abandoned);
    });
    QVERIFY(host.progress->finishDone);
    const auto lateNativeReply = host.progress->finishDone;
    const int stops = host.progress->stopAttempts;
    host.window()->revokeNativeReading();
    if (previousError) {
        QVERIFY(!previousError->isVisible());
        previousError->primaryButton()->click();
        QCOMPARE(host.progress->saveRetries, 0);
    }
    host.window()->hide();
    QCOMPARE(host.progress->destroyed, 1);
    QCOMPARE(host.progress->stopAttempts, stops);
    QCOMPARE(nativeReplies, 1);
    QVERIFY(!nativeSaved);
    QVERIFY(!host.book()->hasNativeProgress());
    lateNativeReply(true);
    QCOMPARE(nativeReplies, 1);
    const int writes = host.progress->writeAttempts;
    const auto repair = [&] { return changeSql("DROP TRIGGER refuse_revoked_checkpoint"); };
    if (inFlight)
        QVERIFY(repair());
    host.window()->finishStorageSave(
            [&](bool saved) {
                ++localReplies;
                localSaved = saved;
            },
            false);
    if (inFlight) {
        // The checkpoint acknowledgement is queued. Start shutdown before it can run.
        QVERIFY(host.window()->pendingStorageSave());
    } else {
        // Disposal offers Retry or Quit. An earlier Retry or Keep reading notice
        // must not prevent this prompt from taking over the local save.
        QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveQuit"));
        if (lateDismissal) {
            QTRY_VERIFY(!previousError);
            lateDismissal();
            QVERIFY(panelVisible(host.window(), "closeSaveQuit"));
        }
        if (scenario == "sleep-during-disposal-retry" || scenario == "shutdown-during-sleep") {
            QVERIFY(host.window()->isWindow());
            QVERIFY(panelVisible(host.window(), "closeSaveQuit"));
            host.window()->setOpeningSaveState(OpeningSaveState::Sleeping);
            host.window()->sleepViewReady();
            QVERIFY(!host.window()->isVisible());
            QVERIFY(host.window()->openingSaveParked());
            if (!shutdown) {
                host.window()->setOpeningSaveState(OpeningSaveState::Awake);
                QTRY_VERIFY(panelVisible(host.window(), "closeSaveQuit"));
                QVERIFY(!host.window()->openingSaveParked());
            }
            QCOMPARE(localReplies, 0);
        }
        if (scenario == "close-during-disposal-retry") {
            // Home must not hand the book back while disposal owns Retry.
            QSignalSpy closed(&host, &ReaderFixture::closed);
            QVERIFY(panelVisible(host.window(), "closeSaveQuit"));
            QVERIFY(!host.window()->close());
            QCoreApplication::processEvents();
            QCOMPARE(closed.count(), 0);
            QVERIFY(host.window() && panelVisible(host.window(), "closeSaveQuit"));
        }
        if (!persistent)
            QVERIFY(repair());
    }
    QCOMPARE(localReplies, 0);
    QCOMPARE(host.progress->finishAttempts, 1);
    if (shutdown && !inFlight) {
        QCOMPARE(panelVisible(host.window(), "closeSaveQuit"), scenario != "shutdown-during-sleep");
        QVERIFY(storedPosition() != position);
    } else if (!shutdown) {
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("closeSaveRetry")));
        QTRY_COMPARE(localReplies, 1);
        QVERIFY(localSaved);
    }
    host.window()->prepareShutdown([&] { ++shutdownReplies; }, shutdown);
    QTRY_COMPARE_WITH_TIMEOUT(shutdownReplies, 1, 5000);
    QCOMPARE(storedPosition(), persistent ? before : position);
    // Nickel still needs the original disposal callback to release the reader.
    QCOMPARE(localReplies, 1);
    QCOMPARE(localSaved, !persistent);
    if (persistent)
        QVERIFY(host.window()->automation().transitionSaveFailed());
    QVERIFY(!host.window()->pendingStorageSave());
    QVERIFY(!panelVisible(host.window(), "closeSaveError"));
    QCOMPARE(nativeReplies, 1);
    QCOMPARE(host.progress->writeAttempts, writes);
    QCOMPARE(host.progress->finishAttempts, 1);
    QCOMPARE(host.progress->stopAttempts, stops);
}

void ReaderLifecycleTests::closeWaitsForLocalSave_data()
{
    QTest::addColumn<QString>("action");
    for (const auto *name : { "close", "sync", "pause" })
        QTest::newRow(name) << QString::fromLatin1(name);
}

// Checks that close waits for a held profile writer, keeps the reading page visible and closes once the writer is free.
void ReaderLifecycleTests::closeWaitsForLocalSave()
{
    QFETCH(QString, action);
    const auto paths = testPaths();
    bool syncing = false, suspended = false;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        if (action == "sync")
            services.integrations.nickelSyncing = [&] { return syncing; };
        services.lifecycle.suspended = [&] { return suspended; };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QTRY_VERIFY(host.book()->readingActive());
    const auto identity = host.book()->identity();
    QTRY_VERIFY(!host.window()->pendingStorageSave());
    QVERIFY(host.session()->go(1));
    QTRY_VERIFY(!host.session()->busy());
    const auto position = host.session()->state().value("position");
    QVERIFY(!position.toString().isEmpty());
    std::atomic_bool released{ false }, entered{ false };
    storage::RecordWriter blocker;

    struct Release
    {
        std::atomic_bool &released;

        ~Release() { released = true; }
    } release{ released };

    blocker.post(
            [&] {
                entered = true;
                while (!released)
                    QThread::msleep(1);
                return true;
            },
            {});
    QTRY_VERIFY(entered.load());
    host.window()->close();
    const auto stopped = host.book()->readingMilliseconds();
    host.window()->close();
    // Hold the save past the former overlay delay while processing events.
    QElapsedTimer held;
    held.start();
    QTRY_VERIFY_WITH_TIMEOUT(held.elapsed() >= 1100, 2000);
    QVERIFY(!host.window()->findChild<QWidget *>("saving"));
    QVERIFY(host.window()->isVisible());
    QVERIFY(!host.window()->isEnabled());
    QCOMPARE(closed.count(), 0);
    QCOMPARE(host.book()->readingMilliseconds(), stopped);
    QVERIFY(!host.window()->flushBeforeStandby());
    // With no bridge, a host can still start a sync during the local save.
    syncing = action == "sync";
    suspended = action == "pause";
    released = true;
    if (syncing) {
        auto waiting = [&] { return host.window()->findChild<QPushButton *>("exitWaitForSync"); };
        QTRY_VERIFY(!closed.isEmpty() || waiting());
        QCOMPARE(closed.count(), 0);
        QVERIFY(waiting()->isVisible());
        syncing = false;
        waiting()->click();
    } else if (suspended) {
        qApp->applicationStateChanged(Qt::ApplicationInactive);
        suspended = false;
        qApp->applicationStateChanged(Qt::ApplicationActive);
    }
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(storage::readBookState(paths, identity).object.value("position"), position);
}

// Checks that a failed native position or reading-time save keeps the reader open with Retry, then Quit or Return after a failed retry. The reading time is finished only after the position is written.
void ReaderLifecycleTests::closeRetriesRequiredNativeSaves_data()
{
    QTest::addColumn<bool>("timeSave");
    QTest::addColumn<bool>("discard");
    QTest::addColumn<bool>("resume");
    QTest::newRow("position") << false << false << false;
    QTest::newRow("reading-time") << true << false << false;
    QTest::newRow("quit-position") << false << true << false;
    QTest::newRow("quit-reading-time") << true << true << false;
    QTest::newRow("resume-position") << false << true << true;
    QTest::newRow("resume-reading-time") << true << true << true;
}

void ReaderLifecycleTests::closeRetriesRequiredNativeSaves()
{
    QFETCH(bool, timeSave);
    QFETCH(bool, discard);
    QFETCH(bool, resume);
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
    QCOMPARE(host.progress->writes, 0);
    host.progress->failWrite = !timeSave;
    host.progress->holdFinish = timeSave;
    host.window()->close();
    const auto stopped = host.book()->readingMilliseconds();
    if (timeSave) {
        QTRY_VERIFY(host.progress->finishDone);
        QCOMPARE(host.progress->writesAtFinish, 1);
        QVERIFY(!host.window()->findChild<QWidget *>("saving"));
        QCOMPARE(closed.count(), 0);
        host.progress->completeFinish(false);
    }
    QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveRetry"));
    QCOMPARE(closed.count(), 0);
    // A failed position write does not go on to the reading time.
    QCOMPARE(host.progress->finishAttempts, timeSave ? 1 : 0);
    QCOMPARE(host.book()->readingMilliseconds(), stopped);
    auto *saving = host.window()->findChild<QWidget *>("saving");
    QVERIFY(!saving || !saving->isVisible());
    QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveQuit"));
    host.progress->holdFinish = false;
    host.progress->failWrite = discard && !timeSave;
    host.progress->failFinish = discard && timeSave;
    auto *retry = host.window()->findChild<QPushButton *>("closeSaveRetry");
    const auto started = host.window()->closingTiming().started;
    QVERIFY(started.isValid());
    QVERIFY(click(canvas, retry));
    if (discard) {
        QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveQuit"));
        QCOMPARE(closed.count(), 0);
        auto *notice = dynamic_cast<ui::ChoiceModal *>(
                host.window()->findChild<QWidget *>("closeSaveError"));
        QVERIFY(notice);
        QCOMPARE(notice->titleLabel()->text(), strings::get("closing.retry_failed"));
        QVERIFY(notice->descriptionLabel()->text().startsWith(
                strings::get("closing.quit_warning")));
        QCOMPARE(host.progress->finishAttempts, timeSave ? 2 : 0);
        QVERIFY(host.window()->closingTiming().started == started);
        QCOMPARE(cancellations, 0);
        if (resume) {
            QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("closeSaveReturn")));
            QTRY_VERIFY(!host.window()->findChild<QPushButton *>("closeSaveQuit"));
            QCOMPARE(cancellations, 1);
            QVERIFY(!host.window()->closingTiming().started.isValid());
            QVERIFY(host.window()->closingTiming().stages.isEmpty());
            host.window()->close();
            QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveRetry"));
            QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveQuit"));
            QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("closeSaveRetry")));
            QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveQuit"));
        }
        const auto attempts = host.progress->finishAttempts;
        const auto writes = host.progress->writeAttempts;
        const auto stops = host.progress->stopAttempts;
        const auto saved = host.progress->current;
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("closeSaveQuit")));
        QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
        QCOMPARE(cancellations, resume ? 1 : 0);
        QCOMPARE(host.progress->finishAttempts, attempts);
        QCOMPARE(host.progress->writeAttempts, writes);
        QCOMPARE(host.progress->stopAttempts, stops);
        QCOMPARE(host.progress->current.location, saved.location);
        return;
    }
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(cancellations, 0);
    QCOMPARE(host.progress->finishAttempts, timeSave ? 2 : 1);
    QCOMPARE(host.progress->writesAtFinish, host.progress->writes);
    QCOMPARE(host.progress->writeAttemptsAtFinish, host.progress->writeAttempts);
}

void ReaderLifecycleTests::quitAfterFailedLocalSaveRetry_data()
{
    QTest::addColumn<bool>("localOnly");
    QTest::addColumn<bool>("atEnd");
    QTest::newRow("regular-exit") << false << false;
    QTest::newRow("exit-during-sync") << true << false;
    QTest::newRow("before-finish-question") << false << true;
}

void ReaderLifecycleTests::quitAfterFailedLocalSaveRetry()
{
    QFETCH(bool, localOnly);
    QFETCH(bool, atEnd);
    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    if (localOnly)
        host.configureServices = [](ReaderHostServices &services) {
            services.integrations.nickelSyncing = [] { return true; };
        };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    bool checkpointed = false;
    host.book()->checkpointForClose([&](bool saved) { checkpointed = saved; });
    QTRY_VERIFY(checkpointed);
    const auto saved = storage::readBookState(paths, identity).object;
    const auto changeSql = [&](const QString &statement) {
        return storage::profileTransaction(paths.directory, [&](QSqlDatabase &db) {
            QSqlQuery query(db);
            return query.exec(statement);
        });
    };
    QVERIFY(changeSql("CREATE TRIGGER refuse_quit_checkpoint BEFORE UPDATE ON book_state "
                      "BEGIN SELECT RAISE(ABORT,'test'); END"));

    struct RemoveFailure
    {
        std::function<void()> remove;

        ~RemoveFailure() { remove(); }
    } restore{ [&] { changeSql("DROP TRIGGER IF EXISTS refuse_quit_checkpoint"); } };

    QVERIFY(atEnd ? host.session()->goToFraction(1.0) : host.session()->go(1));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.session()->state().value("position") != saved.value("position"));
    host.window()->close();
    if (localOnly)
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("exitLocalOnly")));
    QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveRetry"));
    QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveQuit"));
    if (atEnd) {
        QVERIFY(!host.window()->findChild<QWidget *>("finishBook"));
        QVERIFY(changeSql("DROP TRIGGER refuse_quit_checkpoint"));
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("closeSaveRetry")));
        QTRY_VERIFY(host.window()->findChild<QWidget *>("finishBook"));
        QCOMPARE(storage::readBookState(paths, identity).object.value("position"),
                 host.session()->state().value("position"));
        host.window()->findChild<QPushButton *>("stillReading")->click();
        QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
        return;
    }
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("closeSaveRetry")));
    if (localOnly) {
        // A failed local-only exit must keep the book open for another save.
        QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveReturn")
                    && host.window()->findChild<QPushButton *>("closeSaveReturn")->isVisible());
        QVERIFY(!host.window()->findChild<QPushButton *>("closeSaveQuit"));
        QCOMPARE(closed.count(), 0);
        QVERIFY(changeSql("DROP TRIGGER refuse_quit_checkpoint"));
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("closeSaveRetry")));
        const auto position = host.session()->state().value("position");
        QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
        QCOMPARE(storage::readBookState(paths, identity).object.value("position"), position);
        return;
    }
    QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveQuit"));
    QCOMPARE(closed.count(), 0);
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("closeSaveQuit")));
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(storage::readBookState(paths, identity).object.value("position"),
             saved.value("position"));
}

void ReaderLifecycleTests::progressExitDuringSync_data()
{
    QTest::addColumn<QString>("action");
    for (const auto *action : { "wait", "conflict", "conflict-while-highlighting", "cancel",
                                "local", "cancel-then-close" })
        QTest::newRow(action) << QString::fromLatin1(action);
}

void ReaderLifecycleTests::progressExitDuringSync()
{
    QFETCH(QString, action);
    const bool highlighting = action == "conflict-while-highlighting";
    const bool conflict = highlighting || action == "conflict";
    bool syncing = true;
    int cancellations = 0;
    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.integrations.nickelSyncing = [&] { return syncing; };
        services.lifecycle.exitCancelled = [&] { ++cancellations; };
    };
    host.progress = std::make_shared<test::HostProgress>();
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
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
    const auto position = host.session()->state().value("position");
    if (highlighting) {
        QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
        auto *annotate = host.window()->findChild<QPushButton *>("readingMenuAnnotate");
        QVERIFY(annotate && annotate->isVisible());
        QVERIFY(click(canvas, annotate));
        QTRY_VERIFY(!annotate->isVisible());
        QVERIFY(annotate->isChecked());
        test::skipPageTurnWindow();
    }
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *exit = host.window()->findChild<QPushButton *>("readingMenuReturn");
    QVERIFY(exit && exit->isVisible());
    auto *bar = host.window()->findChild<QWidget *>("bottomNavigation");
    QVERIFY(bar && bar->isVisible());
    QVERIFY(click(canvas, exit));
    auto *wait = host.window()->findChild<QPushButton *>("exitWaitForSync");
    QVERIFY(wait && wait->isVisible());
    QVERIFY(!exit->isVisible());
    QVERIFY(!bar->isVisible());
    QVERIFY(!host.window()->flushBeforeStandby());
    host.window()->close();
    QCOMPARE(host.window()->findChildren<QPushButton *>("exitWaitForSync").size(), 1);
    QCOMPARE(cancellations, 0);
    const int writes = host.progress->writes;
    if (!conflict) {
        QVERIFY(click(canvas, wait));
        QVERIFY(!wait->isEnabled());
        QCOMPARE(wait->text(), strings::get("closing.waiting_for_sync"));
    }
    if (action == "cancel-then-close") {
        // A button can still emit until the dismissed dialog's deferred deletion.
        // Its local-only choice must never apply to the next exit.
        QPointer<QPushButton> oldLocal = host.window()->findChild<QPushButton *>("exitLocalOnly");
        QVERIFY(oldLocal);
        QVERIFY(clickAt(canvas, QPoint(12, 12)));
        QVERIFY(host.window()->canReload());
        QCOMPARE(cancellations, 1);
        host.window()->close();
        QVERIFY(oldLocal && !oldLocal->isVisible());
        oldLocal->click();
        QCOMPARE(QByteArray(host.window()->prepareForStandby()), QByteArray("exit-sync"));
        QVERIFY(host.window()->isEnabled());
        syncing = false;
    } else if (action == "local") {
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("exitLocalOnly")));
    } else if (action == "cancel") {
        QVERIFY(clickAt(canvas, QPoint(12, 12)));
        QVERIFY(!bar->isVisible());
        syncing = false;
        host.window()->pageButton(1);
        QTRY_VERIFY(host.session()->state().value("position") != position);
        QCOMPARE(closed.count(), 0);
        QCOMPARE(cancellations, 1);
        return;
    } else {
        if (conflict)
            host.progress->publish({ identity, "OEBPS/c3.xhtml#kobo.8.1:7", 200, 1, true });
        syncing = false;
        if (conflict) {
            QPushButton *here = nullptr;
            QTRY_VERIFY((here = host.window()->findChild<QPushButton *>("keepPosition"))
                        && here->isVisible());
            QCOMPARE(host.progress->writes, writes);
            QVERIFY(click(canvas, here));
        }
    }
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(cancellations, action == "cancel-then-close" ? 1 : 0);
    QCOMPARE(storage::readBookState(paths, identity).object.value("position"), position);
    QCOMPARE(host.progress->writes, writes + (action == "local" ? 0 : 1));
}

void ReaderLifecycleTests::slowCloseSave_data()
{
    QTest::addColumn<bool>("keepReading");
    QTest::addColumn<bool>("tolino");
    QTest::addColumn<bool>("resized");
    QTest::newRow("return-after-wake") << true << false << false;
    QTest::newRow("return-after-resize") << true << false << true;
    QTest::newRow("retry-while-writing") << false << true << false;
}

// A pending close save offers recovery without replaying a native reading interval.
void ReaderLifecycleTests::slowCloseSave()
{
    QFETCH(bool, keepReading);
    QFETCH(bool, tolino);
    QFETCH(bool, resized);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    host.configureServices = [tolino](ReaderHostServices &services) {
        services.hardware.brand = tolino ? ReaderBrand::Tolino : ReaderBrand::Kobo;
    };
    CloseHost cleanup{ host };
    host.progress = std::make_shared<test::HostProgress>();
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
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
    if (keepReading) {
        host.window()->sleepReader();
        host.window()->sleepViewReady();
        host.window()->wakeReader();
        QTRY_VERIFY(!host.session()->busy());
    }
    const auto attempts = host.progress->finishAttempts;
    host.progress->holdFinish = true;
    const auto release = qScopeGuard([&] {
        host.progress->holdFinish = false;
        if (host.progress->finishDone)
            host.progress->completeFinish(true);
    });
    host.window()->close();
    QTRY_VERIFY(host.progress->finishDone);
    QVERIFY(!host.window()->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(host.window()->findChild<QPushButton *>("closeSaveReturn"), 9500);
    QCOMPARE(closed.count(), 0);
    // Kobalt's own save is done, so only the host's records wait: the
    // notice offers to close without waiting for them.
    auto *closeNow = host.window()->findChild<QPushButton *>("closeSaveQuit");
    QVERIFY(closeNow);
    QCOMPARE(closeNow->text(), strings::get("closing.close_now"));
    auto *notice =
            dynamic_cast<ui::ChoiceModal *>(host.window()->findChild<QWidget *>("closeSaveError"));
    QVERIFY(notice);
    QCOMPARE(notice->titleLabel()->text(), strings::get("closing.timeout"));
    QCOMPARE(notice->descriptionLabel()->text(),
             strings::get("closing.timeout_detail") + "\n\n"
                     + strings::get(tolino ? "closing.close_now_detail_tolino"
                                           : "closing.close_now_detail_kobo"));
    int page = host.session()->page();
    const int positionWrites = host.progress->writes;
    auto *choice = host.window()->findChild<QPushButton *>(keepReading ? "closeSaveReturn"
                                                                       : "closeSaveRetry");
    const int height = host.session()->image().height();
    if (resized) {
        auto *resize = host.window()->findChild<QTimer *>("viewportResizeTimer");
        QSignalSpy skipped(resize, &QTimer::timeout);
        host.window()->setFixedSize(nativeSize.width(), nativeSize.height() - 200);
        QTRY_COMPARE(skipped.count(), 1);
        QCOMPARE(host.session()->image().height(), height);
    }
    QVERIFY(click(canvas, choice));
    if (resized) {
        QTRY_COMPARE(host.session()->image().height(), height - 200);
        QTRY_VERIFY(!host.session()->busy());
        page = host.session()->page();
    }
    if (keepReading) {
        host.window()->pageButton(1);
        QTRY_VERIFY(host.session()->page() != page);
        QTRY_VERIFY(!host.session()->busy());
    }
    host.progress->holdFinish = false;
    host.progress->completeFinish(true);
    QCOMPARE(host.progress->finishAttempts, attempts + 1);
    if (keepReading) {
        QVERIFY(host.window()->isEnabled());
        QCOMPARE(closed.count(), 0);
        host.window()->close();
    }
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(host.progress->writes, positionWrites + 1);
}

// Checks that a close that waits only for the host's reading time can end at once from the timeout notice. The host's position was written before the reading time, and Kobalt keeps the place it saved.
void ReaderLifecycleTests::closeWithoutWaitingForHost()
{
    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.progress = std::make_shared<test::HostProgress>();
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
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
    QVERIFY(host.session()->turn(1));
    QTRY_VERIFY(!host.session()->busy() && !host.book()->savesPending());
    const auto position = host.session()->state().value("position");
    const int writes = host.progress->writes;
    host.progress->holdFinish = true;
    const auto release = qScopeGuard([&] {
        host.progress->holdFinish = false;
        if (host.progress->finishDone)
            host.progress->completeFinish(true);
    });
    host.window()->close();
    QTRY_VERIFY(host.progress->finishDone);
    QCOMPARE(host.progress->writes, writes + 1);
    QCOMPARE(host.progress->writesAtFinish, writes + 1);
    const auto written = host.progress->current;
    QTRY_VERIFY_WITH_TIMEOUT(host.window()->findChild<QPushButton *>("closeSaveQuit"), 9500);
    QCOMPARE(closed.count(), 0);
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("closeSaveQuit")));
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(host.progress->writes, writes + 1);
    QVERIFY(host.progress->current == written);
    QCOMPARE(storage::readBookState(paths, identity).object.value("position"), position);
}

// Back stays black until the library or a save dialog replaces the menu.
void ReaderLifecycleTests::closeKeepsMenuUntilExitCompletes()
{
    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.progress = std::make_shared<test::HostProgress>();
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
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
    QVERIFY(host.session()->turn(1));
    QTRY_VERIFY(!host.session()->busy() && !host.book()->savesPending());

    auto *page = host.window()->findChild<QWidget *>("readingPage");
    QVERIFY(page);
    QVERIFY(click(canvas, page));
    auto *controls = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    QVERIFY(controls);
    QTRY_VERIFY(controls->isVisible());
    auto *back = controls->findChild<QPushButton *>("readingMenuReturn");
    QVERIFY(back && back->isVisible());
    const auto background = [back] { return back->grab().toImage().pixelColor(4, 4); };
    const auto paper = background();

    // Qt can paint the page under a control. Only an exposed page is a
    // separate reading frame between the menu and the library.
    struct PageFrames : QObject
    {
        QWidget *menu;
        int exposed = 0;

        bool eventFilter(QObject *, QEvent *event) override
        {
            if (event->type() == QEvent::Paint && !menu->isVisible())
                ++exposed;
            return false;
        }
    } frames;

    frames.menu = controls;
    page->installEventFilter(&frames);

    host.progress->holdFinish = true;
    const auto release = qScopeGuard([&] {
        host.progress->holdFinish = false;
        if (host.progress->finishDone)
            host.progress->completeFinish(true);
    });
    const auto point = canvas.mapFromScene(back->mapTo(canvas.surface(), back->rect().center()));
    QTest::mousePress(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QTRY_VERIFY(back->isDown());
    QVERIFY(background().lightness() < paper.lightness() / 2);
    QTest::mouseRelease(canvas.viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QTRY_VERIFY(host.progress->finishDone);
    QCoreApplication::processEvents();
    QVERIFY(controls->isVisible());
    QVERIFY(!back->updatesEnabled());
    QVERIFY(background().lightness() < paper.lightness() / 2);
    QCOMPARE(frames.exposed, 0);
    QCOMPARE(closed.count(), 0);

    // If a save error dialog appears during closing, the menu hides and Back releases.
    host.progress->holdFinish = false;
    host.progress->completeFinish(false);
    QPushButton *keepReading = nullptr;
    QTRY_VERIFY((keepReading = host.window()->findChild<QPushButton *>("closeSaveReturn"))
                != nullptr);
    QVERIFY(!controls->isVisible());
    QVERIFY(back->updatesEnabled());
    QCOMPARE(background(), paper);
    QVERIFY(click(canvas, keepReading));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("closeSaveError"));
    QCOMPARE(closed.count(), 0);

    // A quick tap still needs its first pressed paint after release.
    QVERIFY(click(canvas, page));
    QTRY_VERIFY(controls->isVisible());
    QCoreApplication::processEvents();
    frames.exposed = 0;
    host.progress->holdFinish = true;
    QVERIFY(click(canvas, back));
    QVERIFY(back->updatesEnabled());
    QTRY_VERIFY(host.progress->finishDone);
    QCoreApplication::processEvents();
    QVERIFY(controls->isVisible());
    QVERIFY(background().lightness() < paper.lightness() / 2);
    QCOMPARE(frames.exposed, 0);
    host.progress->holdFinish = false;
    host.progress->completeFinish(true);
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(frames.exposed, 0);
}
