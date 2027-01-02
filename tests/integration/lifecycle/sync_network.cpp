#include "ui/dialogs/choice_modal.h"
#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

// A successful sync sets the sync time only in memory. The reader writes
// it to the account file when the book closes or the account changes, so
// read it from the reader's KOSync page.
bool ReaderLifecycleTests::showsSyncTime(QWidget *window)
{
    auto *label = window ? window->findChild<QLabel *>("kosyncLastSync") : nullptr;
    return label
            && label->text()
            != strings::get("kosync.last_synced").arg(strings::get("kosync.never"));
}

void ReaderLifecycleTests::verifyKosyncManualHandoff(const QString &state)
{
    auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", qEnvironmentVariable("KOBALT_KOSYNC_TEST_SERVER") },
                                 { "username", qEnvironmentVariable("KOBALT_KOSYNC_TEST_USER") },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "manual-handoff" },
                                 { "automatic", false } }));
    auto network = std::make_shared<SyncNetworkState>();
    bool suspended = false;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.integrations.syncNetwork = [network] {
            return std::make_unique<TestSyncNetwork>(network);
        };
        services.lifecycle.suspended = [&] { return suspended; };
    };
    CloseHost cleanup{ host };

    struct ResumeEngine
    {
        ~ResumeEngine() { engineActivity().pause(false); }
    } resume;

    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    kosync::Client seed(paths.syncAccount());
    bool seeded = false;
    QString failure;
    seed.push(host.session()->syncDigest(),
              { host.session()->state().value("position").toString(), {}, {}, 0 }, {},
              [&](QString error) {
                  failure = error;
                  seeded = true;
              });
    QTRY_VERIFY_WITH_TIMEOUT(seeded, 12000);
    QVERIFY2(failure.isEmpty(), qPrintable(failure));
    initializeDiagnostics(paths.directory + "/diagnostics");
    pauseDiagnostics(false);

    struct PauseDiagnostics
    {
        ~PauseDiagnostics() { pauseDiagnostics(true); }
    } diagnostics;

    const auto events = [&] {
        flushDiagnostics();
        QFile file(paths.directory + "/diagnostics/events.jsonl");
        if (!file.open(QIODevice::ReadOnly))
            return QByteArray();
        return file.readAll();
    };
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QVERIFY(buildKosyncPage(host));
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    if (state == "busy") {
        engineActivity().pause(true);
        QVERIFY(host.session()->go(host.session()->page() + 1));
        QVERIFY(host.session()->busy());
    }
    host.window()->findChild<QPushButton *>("kosyncNow")->click();
    QCOMPARE(network->requests, 1);
    QVERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    // Native connection completion can precede restoring the reader.
    suspended = state != "busy";
    if (suspended)
        host.window()->hide();
    network->connected = true;
    auto completed = std::move(network->completed);
    network->completed = {};
    completed(true);
    QTRY_VERIFY_WITH_TIMEOUT(events().contains("\"event\":\"kosync-reader-wait\""), 3000);
    QCOMPARE(status->text(), strings::get("kosync.syncing"));
    QVERIFY(!host.window()->findChild<QPushButton *>("kosyncServer")->isEnabled());
    QVERIFY(!showsSyncTime(host.window()));
    QPointer<QWidget> popup = host.window()->findChild<QWidget *>("kosyncOpening");
    QVERIFY(popup);
    if (state == "deadline") {
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.reader_timeout"), 11000);
    } else if (state == "cancel") {
        host.window()->show();
        QVERIFY(click(canvas, popup->findChild<QPushButton *>("kosyncCancel")));
    } else if (state == "sleep") {
        QElapsedTimer elapsed;
        elapsed.start();
        host.window()->sleepReader();
        QTRY_VERIFY_WITH_TIMEOUT(!host.window()->pendingNetworkSync(), 2100);
        QVERIFY(elapsed.elapsed() < 2100);
    }
    suspended = false;
    engineActivity().pause(false);
    host.window()->show();
    if (state == "cancel" || state == "deadline" || state == "sleep") {
        QTest::qWait(400);
        QVERIFY(!showsSyncTime(host.window()));
    } else {
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.up_to_date"), 3000);
        QVERIFY(showsSyncTime(host.window()));
        QVERIFY(popup && popup->isVisible());
        QCOMPARE(popup->findChild<QLabel *>("modalTitle")->text(),
                 strings::get("kosync.completed"));
        QVERIFY(!popup->findChild<QPushButton *>("kosyncCancel")->isVisible());
        QVERIFY(!host.window()->flushBeforeStandby());
        // The confirmation stays for its dismissal timer's interval. Check
        // the timer and run it now instead of waiting for it.
        auto *dismissal = popup->findChild<QTimer *>("kosyncSuccessTimer");
        QVERIFY(dismissal && dismissal->isActive() && dismissal->interval() >= 1500);
        QCoreApplication::processEvents();
        QVERIFY(popup && popup->isVisible());
        dismissal->stop();
        QMetaObject::invokeMethod(dismissal, "timeout", Qt::DirectConnection);
    }
    QTRY_VERIFY(!popup || !popup->isVisible());
    QCOMPARE(network->requests, 1);
    int reads = 0;
    for (const auto &line : events().split('\n')) {
        const auto event = QJsonDocument::fromJson(line).object();
        if (event.value("event").toString() == "kosync-request-started"
            && event.value("method").toString() == "GET")
            ++reads;
    }
    QCOMPARE(reads, 1);
}

void ReaderLifecycleTests::verifyKosyncNetwork(const QString &scenario)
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
              { "automatic", true } }));
    auto network = std::make_shared<SyncNetworkState>();
    qint64 clock = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [network, &clock](ReaderHostServices &services) {
        services.integrations.syncNetwork = [network] {
            return std::make_unique<TestSyncNetwork>(network);
        };
        services.lifecycle.monotonicMilliseconds = [&clock] { return clock; };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    bool prepared = false;
    host.window()->preparePresentation([&](bool ready) { prepared = ready; });
    QCOMPARE(network->requests, 1);
    QVERIFY(!network->interactive);
    QCOMPARE(attempts.count(), 0);
    QTRY_VERIFY_WITH_TIMEOUT(prepared, 1500);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QPointer<QWidget> popup;
    QTRY_VERIFY((popup = host.window()->findChild<QWidget *>("kosyncOpening"))
                && popup->isVisible());
    const auto lateReady = network->completed;
    QVERIFY(bool(lateReady));
    if (scenario == "ready") {
        network->connected = true;
        auto completed = std::move(network->completed);
        network->completed = {};
        completed(true);
        QTRY_VERIFY(attempts.count() > 0);
        QVERIFY(click(canvas, popup->findChild<QPushButton *>("kosyncCancel")));
    } else if (scenario == "sleep") {
        const auto position = host.session()->state().value("position").toString();
        platform::takeScreenCleanup(host.window());
        host.window()->sleepReader();
        QVERIFY(!platform::screenCleanupPending(host.window()));
        QTRY_COMPARE(network->cancellations, 1);
        QTRY_VERIFY(!host.window()->pendingNetworkSync());
        QCOMPARE(network->requests, 1);
        QCOMPARE(attempts.count(), 0);
        const auto identity =
                QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
        QCOMPARE(storage::readBookState(paths, identity).object.value("position").toString(),
                 position);
    } else if (scenario == "deadline") {
        // The connection never answers, so the sync deadline cancels it.
        QVERIFY(runKosyncDeadline(host.window()));
        QTRY_VERIFY(!popup || !popup->isVisible());
        QCOMPARE(network->cancellations, 1);
        QCOMPARE(attempts.count(), 0);
        QVERIFY(buildKosyncPage(host));
        QCOMPARE(host.window()->findChild<QLabel *>("kosyncStatus")->text(),
                 strings::get("kosync.connection_timeout"));
    } else {
        QVERIFY(click(canvas, popup->findChild<QPushButton *>("kosyncCancel")));
        QCOMPARE(network->cancellations, 1);
        network->connected = true;
        lateReady(true);
        QCoreApplication::processEvents();
        QCOMPARE(attempts.count(), 0);
        network->connected = false;
        QVERIFY(buildKosyncPage(host));
        // A later periodic sync without Wi-Fi permission stays local.
        auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
        QVERIFY(status);
        status->setText("unchanged");
        clock += 16 * 60000;
        QVERIFY(host.session()->turn(1));
        QTRY_VERIFY(!host.session()->busy());
        QCoreApplication::processEvents();
        QCOMPARE(network->requests, 1);
        QCOMPARE(status->text(), strings::get("kosync.no_connection"));
        QCOMPARE(attempts.count(), 0);
        if (scenario == "login") {
            // Editing credentials exposes Sign in even for the saved account.
            auto *username = host.window()->findChild<QPushButton *>("kosyncUsername");
            QVERIFY(username);
            username->click();
            auto *input = host.window()->findChild<QLineEdit *>("kosyncInput");
            QVERIFY(input);
            const auto usernameLook = ui::ownLook(input);
            QCOMPARE(usernameLook.borders.left(), int(ui::metrics::control::border));
            QTRY_VERIFY(input->isVisible());
            const int usernameLeft = input->mapTo(host.window(), QPoint()).x();
            input->setText("another-reader");
            host.window()->findChild<QPushButton *>("kosyncEditSave")->click();
            QTRY_VERIFY(!host.window()->findChild<QLineEdit *>("kosyncInput"));
            host.window()->findChild<QPushButton *>("kosyncPassword")->click();
            input = host.window()->findChild<QLineEdit *>("kosyncInput");
            QVERIFY(input);
            // Both credentials use the same bordered input at the same inset.
            QVERIFY(ui::ownLook(input) == usernameLook);
            QTRY_VERIFY(input->isVisible());
            QCOMPARE(input->mapTo(host.window(), QPoint()).x(), usernameLeft);
            input->setText("fixture-password");
            host.window()->findChild<QPushButton *>("kosyncEditSave")->click();
            QTRY_VERIFY(!host.window()->findChild<QLineEdit *>("kosyncInput"));
            host.window()->findChild<QPushButton *>("kosyncLogin")->click();
        } else {
            auto *sync = host.window()->findChild<QPushButton *>("kosyncNow");
            QVERIFY(sync);
            sync->click();
        }
        QCOMPARE(network->requests, 2);
        QVERIFY(network->interactive);
        QVERIFY(!host.window()->findChild<QPushButton *>("kosyncServer")->isEnabled());
        const auto failed = std::move(network->completed);
        network->completed = {};
        failed(false);
        QCOMPARE(attempts.count(), 0);
        QVERIFY(host.window()->findChild<QPushButton *>("kosyncServer")->isEnabled());
        if (scenario == "login") {
            // A failed connection keeps the draft. Only an explicit retry
            // opens another connection dialog.
            QCOMPARE(network->requests, 2);
            host.window()->findChild<QPushButton *>("kosyncLogin")->click();
            QCOMPARE(network->requests, 3);
            QVERIFY(network->interactive && network->completed);
            const auto retried = std::exchange(network->completed, {});
            retried(false);
            QCOMPARE(attempts.count(), 0);
        }
    }
    QVERIFY(!kosync::Client(paths.syncAccount()).lastSync().isValid());
}

void ReaderLifecycleTests::verifyKosyncWakeRecovery()
{
    const QUrl destination(qEnvironmentVariable("KOBALT_KOSYNC_TEST_SERVER"));
    QTcpServer relay;
    QVector<QPointer<QTcpSocket>> connections;
    int accepted = 0;
    connect(&relay, &QTcpServer::newConnection, &relay, [&] {
        while (auto *incoming = relay.nextPendingConnection()) {
            ++accepted;
            connections.append(incoming);
            auto *upstream = new QTcpSocket(incoming);
            connect(incoming, &QTcpSocket::readyRead, upstream, [incoming, upstream] {
                if (upstream->state() == QAbstractSocket::ConnectedState)
                    upstream->write(incoming->readAll());
            });
            connect(upstream, &QTcpSocket::connected, incoming,
                    [incoming, upstream] { upstream->write(incoming->readAll()); });
            connect(upstream, &QTcpSocket::readyRead, incoming,
                    [incoming, upstream] { incoming->write(upstream->readAll()); });
            connect(incoming, &QTcpSocket::disconnected, incoming, &QObject::deleteLater);
            connect(upstream, &QTcpSocket::disconnected, incoming, &QObject::deleteLater);
            upstream->connectToHost(destination.host(), quint16(destination.port()));
        }
    });
    QVERIFY(relay.listen(QHostAddress::LocalHost));
    const auto port = relay.serverPort();
    auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", QString("https://localhost:%1").arg(port) },
                                 { "username", qEnvironmentVariable("KOBALT_KOSYNC_TEST_USER") },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "wake-recovery-device" },
                                 { "automatic", true } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    // Isolate the initial state from earlier rows using the same server account.
    kosync::Client seed(paths.syncAccount());
    bool seeded = false;
    QString seedError;
    seed.push(host.session()->syncDigest(),
              { host.session()->state().value("position").toString(), {}, {}, 0 }, {},
              [&](QString error) {
                  seedError = error;
                  seeded = true;
              });
    QTRY_VERIFY_WITH_TIMEOUT(seeded, 12000);
    QVERIFY2(seedError.isEmpty(), qPrintable(seedError));
    bool ready = false;
    host.window()->preparePresentation([&](bool ok) { ready = ok; });
    QTRY_VERIFY(ready);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QVERIFY(buildKosyncPage(host));
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.up_to_date"), 12000);
    host.window()->sleepReader();
    QTRY_VERIFY_WITH_TIMEOUT(!host.window()->pendingNetworkSync(), 3500);
    const auto position = host.session()->state().value("position").toString();
    relay.close();
    for (const auto &incoming : connections)
        if (incoming)
            incoming->abort();
    QCoreApplication::processEvents();
    const int before = accepted;
    QTimer::singleShot(1000, &relay, [&] { QVERIFY(relay.listen(QHostAddress::LocalHost, port)); });
    host.window()->wakeReader();
    QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.up_to_date"), 8000);
    QVERIFY(accepted > before);
    QCOMPARE(host.session()->state().value("position").toString(), position);
}

void ReaderLifecycleTests::verifyKosyncChoice(const QString &decision)
{
    const bool forward = decision == "resume";
    const bool invalid = decision == "invalid";
    const QSize size(800, 1136);
    auto paths = testPaths();
    QJsonObject account{ { "schema", 1 },
                         { "server", qEnvironmentVariable("KOBALT_KOSYNC_TEST_SERVER") },
                         { "username", qEnvironmentVariable("KOBALT_KOSYNC_TEST_USER") },
                         { "key", QString(32, 'a') },
                         { "device_id", "choice-local" },
                         { "manual_explanation", false },
                         { "automatic", false } };
    QVERIFY(storage::writeJson(paths.syncAccount(), account));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), size);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    bool ready = false;
    host.window()->preparePresentation([&](bool ok) { ready = ok; });
    QTRY_VERIFY(ready);
    Canvas canvas(host.window(), size);
    canvas.resize(size);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(buildKosyncPage(host));
    const int count = host.session()->pages();
    QVERIFY(count > 10);
    QVERIFY(host.session()->go(int(count * (forward ? 0.8 : 0.2))));
    QTRY_VERIFY(!host.session()->busy());
    const auto remotePosition = invalid ? QString("/not/a/real/position")
                                        : host.session()->state().value("position").toString();
    const auto remoteChapter = host.session()->chapterTitle();
    // A contradictory percentage must not reverse the source-order warning.
    const double remotePercent = decision == "dismiss"
            ? 0.99
            : double(host.session()->page()) / (host.session()->pages() - 1);
    QVERIFY(host.session()->go(int(count * 0.5)));
    QTRY_VERIFY(!host.session()->busy());
    const auto localPosition = host.session()->state().value("position").toString();
    const auto localChapter = host.session()->chapterTitle();
    // The page total can still grow after the book opens. Read it with the page.
    const double localPercent = 100.0 * host.session()->page() / (host.session()->pages() - 1);
    QVERIFY(!localChapter.isEmpty() && !remoteChapter.isEmpty());
    account["device_id"] = "choice-remote";
    account["device_name"] = "Crosspoint X4";
    const auto otherPath = paths.directory + "/remote-account.json";
    QVERIFY(storage::writeJson(otherPath, account));
    kosync::Client other(otherPath);
    const auto document = host.session()->syncDigest();
    bool completed = false;
    QString failure;
    other.push(document, { remotePosition, {}, {}, remotePercent }, {}, [&](QString error) {
        failure = error;
        completed = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(completed, 12000);
    QVERIFY2(failure.isEmpty(), qPrintable(failure));
    auto *sync = host.window()->findChild<QPushButton *>("kosyncNow");
    QVERIFY(sync);
    sync->click();
    QPointer<QWidget> widget;
    QTRY_VERIFY((widget = host.window()->findChild<QWidget *>("kosyncChoice"))
                && widget->isVisible());
    auto *dialog = dynamic_cast<ui::ChoiceModal *>(widget.data());
    QVERIFY(dialog);
    reader::SyncChoiceView *view = nullptr;
    QTRY_VERIFY((view = dynamic_cast<reader::SyncChoiceView *>(
                         dialog->findChild<QWidget *>("kosyncChoiceView")))
                && view->isVisible());
    const auto &jump = view->jump();
    // Source order decides the direction, not the contradictory percentage.
    QCOMPARE(jump.direction(), invalid ? 0 : forward ? 1 : -1);
    QCOMPARE(jump.drawable(), !invalid);
    QCOMPARE(jump.fromChapter, localChapter);
    QCOMPARE(jump.toChapter, invalid ? QString() : remoteChapter);
    QCOMPARE(jump.here, host.session()->page());
    QCOMPARE(qRound(jump.fromPercent), qRound(localPercent));
    if (!invalid)
        QCOMPARE(qRound(jump.toPercent),
                 qRound(100.0 * jump.synced / (host.session()->pages() - 1)));
    QCOMPARE(jump.device, QString("Crosspoint X4"));
    // The server stamps the sync, so a run across midnight reads Yesterday.
    QVERIFY(jump.time.startsWith(strings::get("kosync.today_at").arg(QString()))
            || jump.time.startsWith(strings::get("kosync.yesterday_at").arg(QString())));
    // A long jump leaves the page boxes for a track.
    QVERIFY(invalid || view->scale() != reader::SyncChoiceView::Scale::Pages);
    QVERIFY(host.window()->rect().contains(dialog->card()->geometry()));
    QVERIFY(view->height() >= view->heightForWidth(view->width()));
    QCOMPARE(bool(dialog->findChild<QLabel *>("kosyncChoiceNote")),
             host.session()->mainPages() != host.session()->bookPages());
    QCOMPARE(view->visibleRegion().boundingRect(), view->rect());
    QCOMPARE(host.session()->state().value("position").toString(), localPosition);
    const auto title = invalid ? "kosync.resume_title"
            : forward          ? "kosync.ahead_title"
                               : "kosync.behind_title";
    QCOMPARE(dialog->findChild<QLabel *>("modalTitle")->text(), strings::get(title));
    if (!invalid && !forward)
        QCOMPARE(dialog->focusWidget(), dialog->secondaryButton());
    const auto capture = qEnvironmentVariable("KOBALT_KOSYNC_CHOICE_CAPTURE");
    if (!capture.isEmpty() && (decision == "keep" || forward))
        QVERIFY(host.window()->grab().save(capture + (forward ? "-forward.png" : "-backward.png")));
    if (decision == "dismiss")
        dialog->dismissed();
    else if (decision == "keep")
        dialog->secondaryButton()->click();
    else
        dialog->primaryButton()->click();
    QTRY_VERIFY(!widget || !widget->isVisible());
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    if (decision == "keep") {
        // Stay here completes the manual exchange without another Sync now.
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.up_to_date"), 12000);
    } else if (forward) {
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.resumed"), 12000);
        QCOMPARE(host.session()->state().value("position").toString(),
                 kosync::uploadPosition(remotePosition));
    } else if (invalid) {
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), strings::get("kosync.position_error"), 12000);
        QCOMPARE(host.session()->state().value("position").toString(), localPosition);
    }
    host.window()->close();
    QTRY_VERIFY(host.idle());
    completed = false;
    kosync::Progress received;
    other.pull(document, [&](kosync::Progress value, QString error) {
        received = value;
        failure = error;
        completed = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(completed, 12000);
    QVERIFY2(failure.isEmpty(), qPrintable(failure));
    QCOMPARE(received.position,
             kosync::uploadPosition(decision == "keep" ? localPosition : remotePosition));
}
