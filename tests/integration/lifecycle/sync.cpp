#include "ui/controls/buttons/caption_button.h"
#include "ui/dialogs/choice_modal.h"
#include "ui/dialogs/modal_overlay.h"
#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

// Hiding KOSync cancels an outstanding periodic check without signing out.
static void hideDuringSync(ReaderFixture &host, KosyncHttpState &http, qint64 &clock,
                           const int &clockReads)
{
    QNetworkReply::NetworkError outcome = QNetworkReply::NoError;
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    const auto turn = [&](int direction, int elapsed) {
        clock += elapsed;
        QVERIFY(host.session()->turn(direction));
        QTRY_VERIFY(!host.session()->busy());
    };
    const auto hide = [&](bool hidden) {
        auto *panel = openSettings(host, "settingsSystem");
        QVERIFY(panel);
        auto *features = panel->findChild<QAbstractButton *>("settingsDisabledFeatures");
        QVERIFY(features && features->isEnabled());
        features->click();
        auto *window = host.window();
        auto *option = window->findChild<QCheckBox *>("settingsDisableFeature_disable_kosync");
        QVERIFY(option && option->isEnabled());
        QCOMPARE(option->isChecked(), !hidden);
        option->click();
        auto *done = window->findChild<QPushButton *>("settingsDisabledFeaturesDone");
        auto *tab = panel->findChild<QPushButton *>("settingsKosync");
        auto *close = panel->findChild<QPushButton *>("settingsClose");
        QVERIFY(done && tab && close);
        done->click();
        QCOMPARE(tab->isHidden(), hidden);
        close->click();
        QTRY_VERIFY(panel->isHidden() && !host.session()->busy());
        QTRY_VERIFY(!window->automation().closeGuardActive());
        QTRY_VERIFY(!window->findChild<QWidget *>("settingsDisabledFeaturesPopup"));
    };
    // Opening starts the interval after the first paint, before the opening
    // snapshot. An exposed window alone does not mean that paint has run.
    QTRY_VERIFY(QFile::exists(testPaths().stateReport));
    const auto interval = kosync::scheduleIntervalMilliseconds({});
    const int openingReads = clockReads;
    turn(1, interval - 1);
    // The post-paint refresh checks the interval for the new position.
    QTRY_VERIFY(clockReads > openingReads);
    QCOMPARE(http.requests, 0);
    http.hold = true;
    turn(-1, 1);
    QTRY_COMPARE(http.held.size(), 1);
    auto reply = http.held.takeFirst();
    QVERIFY(reply && !reply->isFinished());
    QObject::connect(reply, &QNetworkReply::finished, &canvas,
                     [reply, &outcome] { outcome = reply->error(); });
    hide(true);
    if (QTest::currentTestFailed())
        return;
    QTRY_COMPARE(outcome, QNetworkReply::OperationCanceledError);
    http.hold = false;
    turn(1, 61 * 60000);
    QCOMPARE(http.requests, 1);
    QCOMPARE(http.uploads, 0);
    QVERIFY(!host.window()->findChild<QWidget *>("kosyncChoice"));
    QVERIFY(kosync::Client(testPaths().syncAccount()).signedIn());
    hide(false);
    if (QTest::currentTestFailed())
        return;
    auto *panel = openSettings(host, "settingsKosync");
    QVERIFY(panel);
    auto *sync = panel->findChild<QPushButton *>("kosyncNow");
    QVERIFY(sync && sync->isEnabled());
    sync->click();
    QTRY_COMPARE(http.uploads, 1);
    QCOMPARE(http.requests, 3);
}

// Check account availability, the toolbar Sync button and the Sync mode sheet.
void ReaderLifecycleTests::kosyncAccountGating_data()
{
    QTest::addColumn<QString>("account");
    for (const auto *name : { "missing", "signed-out", "not-authenticated", "malformed",
                              "future-account", "automatic-off", "logout", "feature-disabled",
                              "feature-disabled-manual", "hide-during-sync" })
        QTest::newRow(name) << QString::fromLatin1(name);
}

void ReaderLifecycleTests::kosyncAccountGating()
{
    QFETCH(QString, account);
    const bool hideDuringRequest = account == "hide-during-sync";
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QSignalSpy attempts(&server, &QTcpServer::newConnection);
    const auto paths = testPaths();
    if (account != "missing") {
        const bool authenticated = account == "automatic-off" || account == "logout"
                || account.startsWith("feature-disabled") || hideDuringRequest;
        QJsonObject data{
            { "schema", account == "future-account" ? 2 : 1 },
            { "server", QString("https://127.0.0.1:%1").arg(server.serverPort()) },
            { "username", account == "signed-out" ? QString() : QStringLiteral("reader") },
            { "key",
              authenticated                    ? QString(32, 'a')
                      : account == "malformed" ? QStringLiteral("invalid")
                                               : QString() },
            { "device_id", "test-device" },
            { "automatic", account != "automatic-off" && account != "feature-disabled-manual" }
        };
        if (account.startsWith("feature-disabled"))
            data["always_show_sync_button"] = true;
        if (hideDuringRequest)
            data["sync_on_open"] = false;
        QVERIFY(storage::writeJson(paths.syncAccount(), data));
    }
    if (account.startsWith("feature-disabled"))
        QVERIFY(storage::writeJson(paths.preferences(), { { "disable_kosync", true } }));
    const auto accountBytes = [&] {
        QFile file(paths.syncAccount());
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    const auto original = accountBytes();
    auto network = std::make_shared<SyncNetworkState>();
    auto http = std::make_shared<KosyncHttpState>();
    int factories = 0;
    qint64 clock = hideDuringRequest ? 2 * 60 * 60000 : 0;
    int clockReads = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        if (!hideDuringRequest)
            services.integrations.syncNetwork = [&] {
                ++factories;
                return std::make_unique<TestSyncNetwork>(network);
            };
        services.lifecycle.monotonicMilliseconds = [&] {
            ++clockReads;
            return clock;
        };
        if (account == "logout" || hideDuringRequest)
            services.integrations.kosyncHttp = [http] {
                return std::make_unique<KosyncHttp>(http);
            };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *manual = host.window()->findChild<QPushButton *>("readingMenuKosyncManual");
    QVERIFY(manual);
    QCOMPARE(!manual->isHidden(), account == "automatic-off");
    if (hideDuringRequest)
        return hideDuringSync(host, *http, clock, clockReads);
    if (account == "logout") {
        network->connected = true;
        http->discoveryPage = "<title>Grimmory</title>";
        QVERIFY(openSettings(host, "settingsKosync"));
        auto *serverField = host.window()->findChild<QPushButton *>("kosyncServer");
        QVERIFY(serverField);
        QTRY_COMPARE(serverField->accessibleDescription(), strings::get("kosync.system_grimmory"));
        QCOMPARE(http->requests, 0);
        network->connected = false;
        auto *automatic = host.window()->findChild<QPushButton *>("kosyncAutomatic");
        QVERIFY(automatic && automatic->isEnabled());
        const auto choose = [&](const char *key) {
            automatic->click();
            auto *sheet = host.window()->findChildren<QWidget *>("kosyncAutomaticPopup").last();
            QVERIFY(!sheet->isHidden());
            auto *choice = sheet->findChild<QAbstractButton *>(key);
            QVERIFY(choice);
            choice->click();
            QVERIFY(sheet->isHidden());
        };
        choose("kosyncManualSmartSync");
        QVERIFY(!manual->isHidden());
        QCOMPARE(kosync::Client(paths.syncAccount()).mode(), kosync::Mode::ManualSmartSync);
        choose("kosyncManual");
        QVERIFY(!manual->isHidden());
        QCOMPARE(kosync::Client(paths.syncAccount()).mode(), kosync::Mode::Manual);
        choose("kosyncAutomaticOn");
        QVERIFY(manual->isHidden());
        host.window()->findChild<QPushButton *>("kosyncScheduleRow")->click();
        auto *sheet = host.window()->findChildren<QWidget *>("kosyncAutomaticPopup").last();
        auto *interval = sheet->findChild<QPushButton *>("kosyncInterval");
        QVERIFY(interval);
        interval->click();
        auto *intervals = host.window()->findChild<QWidget *>("kosyncIntervalPopup");
        QVERIFY(intervals);
        intervals->findChild<QAbstractButton *>("kosyncInterval_30")->click();
        auto *toolbar = sheet->findChild<QAbstractButton *>("kosyncAlwaysShowSyncButton");
        QVERIFY(toolbar && !toolbar->isChecked());
        toolbar->click();
        QVERIFY(!manual->isHidden());
        QVERIFY(kosync::Client(paths.syncAccount()).schedule().alwaysShowSyncButton);
        toolbar->click();
        QVERIFY(manual->isHidden());
        sheet->findChild<QPushButton *>("kosyncScheduleClose")->click();
        QCOMPARE(kosync::Client(paths.syncAccount()).schedule().minutes, 30);
        host.window()->findChild<QPushButton *>("kosyncAccount")->click();
        auto *logout = host.window()->findChild<QPushButton *>("kosyncLogout");
        QVERIFY(logout && logout->isEnabled());
        const auto beforeLogout = accountBytes();
        logout->click();
        QPointer<QWidget> confirmation = host.window()->findChild<QWidget *>("kosyncLogoutDialog");
        QVERIFY(confirmation);
        QCOMPARE(accountBytes(), beforeLogout);
        auto *cancel = confirmation->findChild<QPushButton *>("kosyncLogoutCancel");
        QVERIFY(cancel);
        cancel->click();
        QCOMPARE(accountBytes(), beforeLogout);
        QTRY_VERIFY(!confirmation);
        logout->click();
        confirmation = host.window()->findChild<QWidget *>("kosyncLogoutDialog");
        QVERIFY(confirmation);
        auto *confirm = confirmation->findChild<QPushButton *>("kosyncLogoutConfirm");
        QVERIFY(confirm);
        confirm->click();
        QVERIFY(!kosync::Client(paths.syncAccount()).signedIn());
        QVERIFY(manual->isHidden());
    }
    QCOMPARE(factories, account == "automatic-off" || account == "logout" ? 1 : 0);
    bool presented = false;
    host.window()->preparePresentation([&](bool ready) { presented = ready; });
    QVERIFY(presented);
    QVERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    // Inactive accounts never sync while reading, however long since the last sync.
    clock += 61 * 60000;
    QVERIFY(host.session()->turn(1));
    QTRY_VERIFY(!host.session()->busy());
    QCoreApplication::processEvents();
    QCOMPARE(network->requests, 0);
    QCOMPARE(attempts.count(), 0);
    host.shutdown();
    QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
    QCOMPARE(network->requests, 0);
    QCOMPARE(attempts.count(), 0);
    if (account != "logout")
        QCOMPARE(accountBytes(), original);
}

// Missing fields do not submit. Failed sign-in keeps the draft for an explicit retry.
void ReaderLifecycleTests::kosyncSignInValidation_data()
{
    QTest::addColumn<QString>("editedField");
    QTest::addColumn<QString>("replacement");
    QTest::newRow("unchanged") << QString() << QString();
    QTest::newRow("username") << QString("kosyncUsername") << QString("different-reader");
    QTest::newRow("server") << QString("kosyncServer") << QString("https://other.invalid");
}

void ReaderLifecycleTests::kosyncSignInValidation()
{
    QFETCH(QString, editedField);
    QFETCH(QString, replacement);
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://sync.invalid" },
                                 { "username", "reader" },
                                 { "key", "" },
                                 { "automatic", false },
                                 { "device_id", "sign-in-test" } }));
    auto http = std::make_shared<KosyncHttpState>();
    http->readStatus = 401;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    auto *window = host.window();
    QVERIFY(openSettings(host));
    window->findChild<QPushButton *>("settingsKosync")->click();
    auto *login = window->findChild<QPushButton *>("kosyncLogin");
    auto *status = window->findChild<QLabel *>("kosyncStatus");
    auto *password =
            dynamic_cast<ui::CaptionButton *>(window->findChild<QWidget *>("kosyncPassword"));
    QVERIFY(login && status && password);

    const auto edit = [&](const QString &field, const QString &text) {
        auto *button = window->findChild<QPushButton *>(field);
        QVERIFY(button);
        button->click();
        QPointer<QLineEdit> input = window->findChild<QLineEdit *>("kosyncInput");
        QVERIFY(input);
        input->setText(text);
        window->findChild<QPushButton *>("kosyncEditSave")->click();
        QTRY_VERIFY(!input);
    };
    login->click();
    QCOMPARE(status->text(), strings::get("kosync.missing_password"));
    auto *serverField = window->findChild<QPushButton *>("kosyncServer");
    QVERIFY(serverField && serverField->accessibleDescription().isEmpty());
    QCOMPARE(http->requests, 0);
    const QString draft = QStringLiteral("test-password");
    edit("kosyncPassword", draft);
    login->click();
    QTRY_COMPARE(status->text(), strings::get("kosync.auth_error"));
    QCOMPARE(http->requests, 1);
    const auto masked = QStringLiteral("••••••••");
    QCOMPARE(password->caption(), masked);
    if (!editedField.isEmpty())
        edit(editedField, replacement);
    QCOMPARE(password->caption(), masked);
    QCOMPARE(http->requests, 1);

    http->readStatus = 200;
    http->readBody = R"({"authorized":"OK"})";
    login->click();
    QTRY_COMPARE(status->text(), strings::get("kosync.signed_in"));
    QCOMPARE(http->requests, 2);
    QCOMPARE(serverField->accessibleDescription(), strings::get("kosync.system_compatible"));
    const auto server =
            editedField == "kosyncServer" ? replacement : QString("https://sync.invalid");
    const auto username = editedField == "kosyncUsername" ? replacement : QString("reader");
    QCOMPARE(http->lastAuthentication.url(), QUrl(server + "/users/auth"));
    QCOMPARE(http->lastAuthentication.rawHeader("x-auth-user"), username.toUtf8());
    QCOMPARE(http->lastAuthentication.rawHeader("x-auth-key"),
             QCryptographicHash::hash(draft.toUtf8(), QCryptographicHash::Md5).toHex());
    const auto saved = storage::readJsonFile(paths.syncAccount()).object;
    QCOMPARE(saved.value("server").toString(), server);
    QCOMPARE(saved.value("username").toString(), username);
    QCOMPARE(saved.value("key").toString().toLatin1(),
             http->lastAuthentication.rawHeader("x-auth-key"));
    QCOMPARE(password->caption(), strings::get("kosync.not_set"));
    QVERIFY(!login->isVisible());
    auto *start = window->findChild<QPushButton *>("kosyncStart");
    auto *later = window->findChild<QPushButton *>("kosyncLater");
    auto *annotations = window->findChild<QCheckBox *>("kosyncAnnotations");
    QVERIFY(start && later && annotations && annotations->isVisible() && !annotations->isEnabled());
    QVERIFY(!saved.value("automatic").toBool());
    QVERIFY(kosync::Client(paths.syncAccount()).setupPending());
    later->click();
    QVERIFY(!later->isVisible() && !annotations->isVisible());
    QCOMPARE(start->text(), strings::get("kosync.finish"));
    start->click();
    QVERIFY(later->isVisible());
    QCOMPARE(http->requests, 2);
    window->findChild<QPushButton *>("kosyncAutomatic")->click();
    window->findChild<QAbstractButton *>("kosyncManual")->click();
    if (editedField.isEmpty()) {
        window->findChild<QPushButton *>("kosyncServerType")->click();
        window->findChild<QAbstractButton *>("kosyncTypeCrosspoint")->click();
        QTRY_VERIFY(!window->findChild<QWidget *>("kosyncServerTypeDialog"));
        QVERIFY(annotations->isChecked() && annotations->isEnabled());
        auto *metadata = window->findChild<QCheckBox *>("kosyncMetadata");
        QVERIFY(metadata && metadata->isChecked());
        annotations->click();
        QVERIFY(!kosync::Client(paths.syncAccount()).setupAnnotations());
        later->click();
        start->click();
        QVERIFY(!annotations->isChecked());
        annotations->click();
        metadata->click();
        start->click();
        QTRY_VERIFY(window->findChild<QPushButton *>("kosyncAnnotationsCancel"));
        window->findChild<QPushButton *>("kosyncAnnotationsCancel")->click();
        QTRY_VERIFY(!window->findChild<QWidget *>("kosyncAnnotationsDialog"));
        QVERIFY(kosync::Client(paths.syncAccount()).setupPending());
        start->click();
        QTRY_VERIFY(window->findChild<QPushButton *>("kosyncAnnotationsConfirm"));
        window->findChild<QPushButton *>("kosyncAnnotationsConfirm")->click();
        QTRY_VERIFY(kosync::Client(paths.syncAccount()).syncAnnotations());
        QVERIFY(!kosync::Client(paths.syncAccount()).sendMetadata());
    } else
        start->click();
    QVERIFY(!kosync::Client(paths.syncAccount()).setupPending());
    QCOMPARE(http->requests, 2);
    window->findChild<QPushButton *>("kosyncAccount")->click();
    edit("kosyncServer", server);
    QVERIFY(!login->isVisible());
    edit("kosyncUsername", username);
    QVERIFY(!login->isVisible());

    edit("kosyncServer", "https://pending.invalid");
    edit("kosyncPassword", "pending-test-password");
    QCOMPARE(password->caption(), masked);
    window->findChild<QPushButton *>("kosyncUndo")->click();
    QCOMPARE(password->caption(), strings::get("kosync.not_set"));
    window->findChild<QPushButton *>("kosyncAccount")->click();
    auto *logout = window->findChild<QPushButton *>("kosyncLogout");
    QVERIFY(logout && logout->isEnabled() && !logout->isHidden());
    logout->click();
    auto *confirm = window->findChild<QPushButton *>("kosyncLogoutConfirm");
    QVERIFY(confirm);
    confirm->click();
    QCOMPARE(status->text(), strings::get("kosync.signed_out"));
    QCOMPARE(password->caption(), strings::get("kosync.not_set"));
    QVERIFY(!kosync::Client(paths.syncAccount()).signedIn());
    login->click();
    QCOMPARE(status->text(), strings::get("kosync.missing_password"));
    QCOMPARE(http->requests, 2);
}

// The held reply must not cover the save error. Keep reading releases the pending choice.
static void deliverSyncDuringSaveError(ReaderFixture &host, Canvas &canvas, KosyncHttpState &http)
{
    QTRY_COMPARE(http.held.size(), 1);
    host.progress->failFinish = true;
    host.window()->close();
    QPointer<QPushButton> stay;
    QTRY_VERIFY(host.window() && (stay = host.window()->findChild<QPushButton *>("closeSaveReturn"))
                && stay->isVisible());
    host.progress->failFinish = false;
    QCOMPARE(host.progress->finishAttempts, 1);

    http.hold = false;
    const auto reply = http.held.takeFirst();
    QVERIFY(reply && !reply->isFinished());
    reply->finish();
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    QTRY_COMPARE(status->text(), strings::get("kosync.pending"));
    auto *choice = host.window()->findChild<QWidget *>("kosyncChoice");
    QVERIFY(!choice || !choice->isVisible());
    QVERIFY(stay && click(canvas, stay));
}

// Check the source order even when the reported percentage points the other way.
void ReaderLifecycleTests::kosyncAutoApplyForward_data()
{
    QTest::addColumn<QString>("scenario");
    QTest::addColumn<kosync::Mode>("mode");
    QTest::addColumn<bool>("expectChoice");
    using Mode = kosync::Mode;
    QTest::newRow("forward") << QString("forward") << Mode::Automatic << false;
    QTest::newRow("forward-after-sleep")
            << QString("forward-after-sleep") << Mode::Automatic << false;
    QTest::newRow("backward") << QString("backward") << Mode::Automatic << true;
    QTest::newRow("equal") << QString("equal") << Mode::Automatic << false;
    QTest::newRow("disabled") << QString("disabled") << Mode::Automatic << true;
    QTest::newRow("default") << QString("default") << Mode::Automatic << true;
    QTest::newRow("manual") << QString("sync-now") << Mode::Automatic << true;
    QTest::newRow("manual-toolbar") << QString("toolbar") << Mode::Manual << true;
    QTest::newRow("automatic-toolbar") << QString("toolbar") << Mode::Automatic << true;
    QTest::newRow("unresolvable") << QString("unresolvable") << Mode::Automatic << true;
    QTest::newRow("note-choice") << QString("note") << Mode::Manual << true;
    QTest::newRow("note-smart") << QString("note") << Mode::ManualSmartSync << false;
    QTest::newRow("note-equal") << QString("note-equal") << Mode::ManualSmartSync << false;
    QTest::newRow("notes-chapter") << QString("notes-chapter") << Mode::ManualSmartSync << false;
    QTest::newRow("fully-manual") << QString("forward") << Mode::Manual << true;
    QTest::newRow("tap-forward") << QString("forward") << Mode::ManualSmartSync << false;
    QTest::newRow("fully-manual-behind") << QString("backward") << Mode::Manual << true;
    QTest::newRow("manual-remote-changed") << QString("remote-changed") << Mode::Manual << true;
    QTest::newRow("tap-upload") << QString("backward") << Mode::ManualSmartSync << false;
    QTest::newRow("toolbar-upload") << QString("toolbar-upload") << Mode::ManualSmartSync << false;
    QTest::newRow("tap-same-device") << QString("same-device") << Mode::ManualSmartSync << false;
    QTest::newRow("tap-missing") << QString("missing") << Mode::ManualSmartSync << false;
    QTest::newRow("tap-equal") << QString("equal") << Mode::ManualSmartSync << false;
    QTest::newRow("tap-unresolvable") << QString("unresolvable") << Mode::ManualSmartSync << true;
    QTest::newRow("toolbar-forward") << QString("toolbar") << Mode::ManualSmartSync << false;
    QTest::newRow("periodic-during-save-error")
            << QString("periodic-during-save-error") << Mode::Automatic << true;
}

void ReaderLifecycleTests::kosyncAutoApplyForward()
{
    QFETCH(QString, scenario);
    QFETCH(kosync::Mode, mode);
    QFETCH(bool, expectChoice);
    const bool automaticToolbar = mode == kosync::Mode::Automatic && scenario == "toolbar";
    const bool manual =
            mode != kosync::Mode::Automatic || scenario == "sync-now" || automaticToolbar;
    const bool notesChapter = scenario == "notes-chapter";
    const bool continuation = scenario == "note" || scenario == "note-equal";
    const bool remoteChanged = scenario == "remote-changed";
    const bool backward =
            scenario == "backward" || scenario == "toolbar-upload" || notesChapter || remoteChanged;
    const bool upload =
            mode == kosync::Mode::ManualSmartSync && (backward || scenario == "missing");
    const bool failedClose = scenario == "periodic-during-save-error";
    const bool equal = scenario == "equal" || scenario == "note-equal";
    const bool unresolvable = scenario == "unresolvable";
    const bool sleepBetween = scenario == "forward-after-sleep";
    const bool settingsOpen = mode == kosync::Mode::ManualSmartSync && scenario == "forward";
    const auto paths = testPaths();
    QJsonObject account{ { "schema", 1 },
                         { "server", "https://fixture.invalid" },
                         { "username", "reader" },
                         { "key", QString(32, 'a') },
                         { "device_id", "local" },
                         { "automatic", mode == kosync::Mode::Automatic },
                         { "manual_explanation", automaticToolbar },
                         { "sync_on_open", scenario != "sync-now" && !automaticToolbar },
                         { "sync_on_close", false } };
    if (automaticToolbar)
        account["always_show_sync_button"] = true;
    if (mode == kosync::Mode::ManualSmartSync)
        account["manual_smart_sync"] = true;
    else if (failedClose)
        account["sync_interval_minutes"] = 15;
    else if (scenario != "default")
        account["auto_apply_forward"] = scenario != "disabled";
    QVERIFY(storage::writeJson(paths.syncAccount(), account));
    auto network = std::make_shared<SyncNetworkState>();
    auto http = std::make_shared<KosyncHttpState>();
    bool suspended = false, prepared = false;
    qint64 clock = 0;
    const bool note = continuation || notesChapter;
    QTemporaryDir directory;
    const auto bookPath = note ? directory.filePath("notes.epub") : fixture();
    const auto restoreMode = qScopeGuard([note] {
        if (note)
            renderingMode::setOverride(-1);
    });
    if (note) {
        QVERIFY(directory.isValid());
        QVERIFY(test::writeBook(directory.path(), "notes.epub", test::linkBook()));
        QVERIFY(storage::writePreferences(paths.preferences(), { { "inpage_footnotes", true } }));
        renderingMode::setOverride(0);
    }
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [network, http, &suspended, &clock,
                              failedClose](ReaderHostServices &services) {
        services.integrations.syncNetwork = [network] {
            return std::make_unique<TestSyncNetwork>(network);
        };
        services.integrations.kosyncWifiControl = true;
        services.lifecycle.suspended = [&suspended] { return suspended; };
        if (failedClose)
            services.lifecycle.monotonicMilliseconds = [&clock] { return clock; };
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    const auto identity = QUrl::fromLocalFile(QFileInfo(bookPath).absoluteFilePath()).toString();
    if (failedClose) {
        host.progress = std::make_shared<test::HostProgress>();
        host.progress->current = { identity, {}, 100, 1, true };
        host.positions = nickel::positionCodec();
    }
    host.open(bookPath, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);

    auto *session = host.session();
    const int pages = session->pages();
    QString newer;
    if (remoteChanged) {
        QVERIFY(session->go(pages * 4 / 5));
        QTRY_VERIFY(!session->busy());
        newer = session->state().value("position").toString();
        QVERIFY(!newer.isEmpty());
    }
    // The remote reader is in Passages, after the citation but before Notes.
    if (note)
        QVERIFY(session->goToChapter(1));
    else {
        QVERIFY(pages > 10);
        QVERIFY(session->go(backward ? pages / 5 : pages * 4 / 5));
    }
    QTRY_VERIFY(!session->busy());
    const auto other = session->state().value("position").toString();
    if (note)
        QCOMPARE(session->chapterTitle(), QStringLiteral("Passages"));
    if (notesChapter)
        QVERIFY(session->goToChapter(2));
    else
        QVERIFY(session->go(continuation ? 1 : pages / 2));
    QTRY_VERIFY(!session->busy());
    if (notesChapter) {
        QCOMPARE(session->chapterTitle(), QStringLiteral("Notes"));
        QVERIFY(session->state().value("note_reference").toString().isEmpty());
    } else if (continuation) {
        QCOMPARE(session->chapterTitle(), QStringLiteral("References"));
        QVERIFY(!session->state().value("note_reference").toString().isEmpty());
    }
    auto local = session->state().value("position").toString();
    QVERIFY(!local.isEmpty() && !other.isEmpty() && local != other);
    const auto remote = equal ? local : unresolvable ? QString("/not/a/real/position") : other;
    // The reported percentage disagrees with the direction in the book.
    const auto setRemote = [&](const QString &position) {
        http->readBody =
                QJsonDocument(QJsonObject{ { "progress", position },
                                           { "percentage", backward ? 0.99 : 0.01 },
                                           { "device", "Other" },
                                           { "device_id",
                                             scenario == "same-device" ? "local" : "remote" },
                                           { "timestamp", 1 } })
                        .toJson(QJsonDocument::Compact);
    };
    setRemote(failedClose ? local : remote);
    if (scenario == "missing")
        http->readBody = "{}";
    const auto connectWifi = [&] {
        QVERIFY(bool(network->completed));
        network->connected = true;
        const auto completed = std::exchange(network->completed, {});
        completed(true);
    };
    host.window()->preparePresentation([&](bool ready) { prepared = ready; });
    QCOMPARE(network->requests, manual ? 0 : 1);
    if (!manual) {
        QVERIFY(!prepared);
        QVERIFY(!network->interactive);
        connectWifi();
    }
    QTRY_VERIFY(prepared);
    if (sleepBetween) {
        QTRY_COMPARE(network->releases, 1);
        // The opening exchange has ended, but the reader cannot apply its result yet.
        suspended = true;
    }
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    if (sleepBetween) {
        host.window()->sleepReader();
        QCOMPARE(session->state().value("position").toString(), local);
        suspended = false;
        host.window()->wakeReader();
    }
    auto *toolbarSync = host.window()->findChild<QPushButton *>("readingMenuKosyncManual");
    const auto tapToolbarSync = [&] {
        // A direct click on a hidden toolbar misses the menu's position guard.
        auto *page = host.window()->findChild<QWidget *>("readingPage");
        QVERIFY(page && toolbarSync);
        QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
        QTRY_VERIFY(toolbarSync->isVisible());
        QVERIFY(click(canvas, toolbarSync));
        QVERIFY(!toolbarSync->isVisible());
    };
    if (manual) {
        if (scenario == "toolbar" || scenario == "toolbar-upload") {
            tapToolbarSync();
            if (QTest::currentTestFailed())
                return;
            QVERIFY(!toolbarSync->isEnabled());
            if (automaticToolbar) {
                QVERIFY(!host.window()->findChild<QWidget *>("kosyncManualPrompt"));
                const kosync::Client saved(paths.syncAccount());
                QVERIFY(saved.manualExplanation());
                QVERIFY(saved.automatic());
                QVERIFY(!saved.schedule().onOpen);
            }
        } else {
            if (settingsOpen)
                QVERIFY(openSettings(host, "settingsKosync"));
            else
                QVERIFY(buildKosyncPage(host));
            host.window()->findChild<QPushButton *>("kosyncNow")->click();
        }
        QCOMPARE(network->requests, 1);
        QVERIFY(network->interactive);
        connectWifi();
    } else if (failedClose) {
        // Establish the interval with a completed opening sync at the local position.
        // The other reader moves ahead before the next scheduled read.
        QTRY_COMPARE(network->releases, 1);
        QCOMPARE(http->requests, 1);
        QVERIFY(buildKosyncPage(host));
        QTRY_VERIFY(showsSyncTime(host.window()));
        setRemote(remote);
        http->hold = true;
        clock += 15 * 60000;
        QVERIFY(session->go(pages / 3));
        QTRY_VERIFY(!session->busy());
        local = session->state().value("position").toString();
        QVERIFY(!local.isEmpty() && local != remote);
        deliverSyncDuringSaveError(host, canvas, *http);
        if (QTest::currentTestFailed())
            return;
    }

    if (settingsOpen) {
        auto *sync = host.window()->findChild<QPushButton *>("kosyncNow");
        auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
        QTRY_COMPARE(status->text(), strings::get("kosync.jump_pending"));
        QVERIFY(sync->isEnabled());
        QCOMPARE(session->state().value("position").toString(), local);
        sync->click();
        QCOMPARE(network->requests, 1);
        QCOMPARE(status->text(), strings::get("kosync.jump_pending"));
        host.window()->findChild<QPushButton *>("settingsClose")->click();
    }
    const auto expected = upload ? local : remote;
    if (!expectChoice) {
        QTRY_COMPARE(session->state().value("position").toString(), expected);
        // Sync now already built the page. Its status updates even while the notice is visible.
        if (!host.window()->findChild<QLabel *>("kosyncLastSync"))
            QVERIFY(buildKosyncPage(host));
        QTRY_VERIFY(showsSyncTime(host.window()));
        QVERIFY(!host.window()->findChild<QWidget *>("kosyncChoice"));
    } else {
        ui::ChoiceModal *choice = nullptr;
        QTRY_VERIFY((choice = dynamic_cast<ui::ChoiceModal *>(
                             host.window()->findChild<QWidget *>("kosyncChoice")))
                    && choice->isVisible() && choice->primaryButton()->isEnabled());
        QCOMPARE(choice->titleLabel()->text(),
                 strings::get(backward               ? "kosync.behind_title"
                                      : unresolvable ? "kosync.resume_title"
                                                     : "kosync.ahead_title"));
        QCOMPARE(session->state().value("position").toString(), local);
        if (scenario == "toolbar" && mode == kosync::Mode::Manual) {
            // Revisit a dismissed choice directly, without a second request.
            QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, 4)));
            QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncChoice"));
            tapToolbarSync();
            QTRY_VERIFY(panelVisible(host.window(), "kosyncChoice"));
            QCOMPARE(network->requests, 1);
        }
    }
    QCOMPARE(http->requests, (upload || failedClose) ? 2 : 1);
    QCOMPARE(http->uploads, upload ? 1 : 0);
    if (upload)
        QCOMPARE(http->lastUpload.value("progress").toString(), kosync::uploadPosition(local));
    QCOMPARE(network->releases, manual ? 0 : 1);
    if (mode == kosync::Mode::Manual && backward) {
        // Stay here authorizes replacing only the position shown in the prompt.
        auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
        auto *keep = host.window()->findChild<QPushButton *>("kosyncKeep");
        QVERIFY(status && keep);
        if (remoteChanged)
            setRemote(newer);
        http->hold = true;
        keep->click();
        QCOMPARE(network->requests, 2);
        connectWifi();
        QTRY_COMPARE(http->held.size(), 1);
        QCOMPARE(http->uploads, 0);
        http->held.takeFirst()->finish();
        if (remoteChanged) {
            ui::ChoiceModal *next = nullptr;
            QTRY_VERIFY((next = dynamic_cast<ui::ChoiceModal *>(
                                 host.window()->findChild<QWidget *>("kosyncChoice")))
                        && next->isVisible() && next->primaryButton()->isEnabled());
            QCOMPARE(next->titleLabel()->text(), strings::get("kosync.ahead_title"));
            QCOMPARE(http->requests, 2);
            QCOMPARE(http->uploads, 0);
            QCOMPARE(session->state().value("position").toString(), local);
            return;
        }
        QTRY_COMPARE(http->held.size(), 1);
        QCOMPARE(http->uploads, 1);
        QCOMPARE(http->lastUpload.value("progress").toString(), kosync::uploadPosition(local));
        QVERIFY(status->text() != strings::get("kosync.up_to_date"));
        http->held.takeFirst()->finish();
        QTRY_COMPARE(status->text(), strings::get("kosync.up_to_date"));
        QCOMPARE(session->state().value("position").toString(), local);
    }
    if (!expectChoice && !equal && !sleepBetween) {
        host.shutdown();
        QTRY_VERIFY(host.idle());
        QCOMPARE(storage::readBookState(paths, identity).object.value("position").toString(),
                 expected);
    }
}

// Checks the opening sync against a stalled server: input blocking, Cancel sync, grace period, timeout and repaint.
void ReaderLifecycleTests::kosyncOpening_data()
{
    QTest::addColumn<QString>("outcome");
    QTest::newRow("cancel-sync") << QString("cancel");
    QTest::newRow("offline-deadline") << QString("deadline");
    QTest::newRow("completed") << QString("completed");
}

void ReaderLifecycleTests::kosyncOpening()
{
    QFETCH(QString, outcome);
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
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    const auto capture = qEnvironmentVariable("KOBALT_KOSYNC_CAPTURE");
    host.open(capture.isEmpty() ? textBook : fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    bool prepared = false;
    QElapsedTimer openingSync;
    openingSync.start();
    qint64 presentedAt = -1;
    host.window()->preparePresentation([&](bool ready) {
        presentedAt = openingSync.elapsed();
        prepared = ready;
    });
    QVERIFY(!prepared);
    QVERIFY(!host.window()->isVisible());
    QVERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    QTRY_VERIFY_WITH_TIMEOUT(prepared, 1500);
    QVERIFY2(presentedAt >= 450 && presentedAt < 1700,
             qPrintable(QString("Opening presentation took %1 ms").arg(presentedAt)));
    QVERIFY(attempts.count() > 0);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->findChild<QWidget *>("kosyncOpening"));
    QPointer<QWidget> popup = host.window()->findChild<QWidget *>("kosyncOpening");
    QTRY_VERIFY(popup->isVisible());
    QTRY_VERIFY(attempts.count() > 0);
    const auto before = host.session()->state().value("position").toString();
    const auto page = host.session()->page();
    host.window()->pageButton(1);
    QCOMPARE(host.session()->page(), page);
    QVERIFY(!host.session()->busy());
    auto *button = popup->findChild<QPushButton *>("kosyncCancel");
    QVERIFY(button && button->isVisible());
    QCOMPARE(button->text(), strings::get("kosync.cancel_sync"));
    auto *icon = popup->findChild<QLabel *>("kosyncStatusIcon");
    QVERIFY(icon && icon->isVisible() && !icon->pixmap().isNull());
    QVERIFY(icon->parentWidget() == popup->findChild<QLabel *>("modalTitle")->parentWidget());
    QVERIFY(!button->font().bold());
    QVERIFY(popup->findChild<QLabel *>("modalDescription")
                    ->text()
                    .contains("Kobalt is syncing your progress"));
    if (!capture.isEmpty())
        QVERIFY(host.window()->grab().save(capture));
    auto *paper = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(paper);
    QCoreApplication::processEvents();
    PaintRegions paints;
    paper->installEventFilter(&paints);
    platform::takeScreenCleanup(host.window());
    if (outcome == "cancel") {
        QVERIFY(click(canvas, button));
        QTRY_VERIFY(!popup || !popup->isVisible());
    } else if (outcome == "completed") {
        // Finish the production notice without requiring an HTTPS server.
        // Its timer invokes the reader's normal dismissal callback.
        auto *notice = dynamic_cast<reader::KosyncNotice *>(popup.data());
        QVERIFY(notice);
        notice->complete();
        // Run the dismissal timer instead of waiting for it.
        auto *dismissal = notice->findChild<QTimer *>("kosyncSuccessTimer");
        QVERIFY(dismissal && dismissal->isActive());
        dismissal->stop();
        QMetaObject::invokeMethod(dismissal, "timeout", Qt::DirectConnection);
        QTRY_VERIFY(!popup || !popup->isVisible());
    } else {
        // The stalled server never answers, so the sync deadline ends the
        // opening sync. Run it instead of waiting 10 s for it.
        QVERIFY(runKosyncDeadline(host.window()));
        QTRY_VERIFY(!popup || !popup->isVisible());
    }
    QVERIFY(platform::screenCleanupPending(host.window()));
    QTRY_COMPARE(paints.painted, QRegion(paper->rect()));
    QCOMPARE(host.session()->state().value("position").toString(), before);
    host.window()->pageButton(1);
    QTRY_VERIFY(!host.session()->busy() && host.session()->page() > page);
}

// Sleep cancels a sign-in, so the page must not keep saying "Signing in".
void ReaderLifecycleTests::kosyncSignInSleep()
{
    QTcpServer stalled;
    QVERIFY(stalled.listen(QHostAddress::LocalHost));
    auto paths = testPaths();
    QVERIFY(storage::writeJson(
            paths.syncAccount(),
            { { "schema", 1 },
              { "server", QString("https://127.0.0.1:%1").arg(stalled.serverPort()) },
              { "username", "reader" },
              { "key", QString() },
              { "automatic", true },
              { "device_id", "test-device" } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QVERIFY(buildKosyncPage(host));
    host.window()->findChild<QPushButton *>("kosyncPassword")->click();
    auto *input = host.window()->findChild<QLineEdit *>("kosyncInput");
    QVERIFY(input);
    input->setText("test-password");
    host.window()->findChild<QPushButton *>("kosyncEditSave")->click();
    host.window()->findChild<QPushButton *>("kosyncLogin")->click();
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    QTRY_COMPARE(status->text(), strings::get("kosync.signing_in"));
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    QTRY_VERIFY(!host.window()->pendingNetworkSync());
    QCOMPARE(status->text(), QString());
    host.window()->wakeReader();
}

// Sleep dismisses a revealed editor and clears a saved draft before wake.
void ReaderLifecycleTests::kosyncPasswordSleep()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->findChild<QPushButton *>("readingMenuSettings")->click();
    host.window()->findChild<QPushButton *>("settingsKosync")->click();
    host.window()->findChild<QPushButton *>("kosyncPassword")->click();
    QPointer<QLineEdit> input = host.window()->findChild<QLineEdit *>("kosyncInput");
    QVERIFY(input);
    input->setText("draft-password");
    host.window()->findChild<QPushButton *>("kosyncEditSave")->click();
    QTRY_VERIFY(!input);
    host.window()->findChild<QPushButton *>("kosyncPassword")->click();
    input = host.window()->findChild<QLineEdit *>("kosyncInput");
    QVERIFY(input && input->text() == "draft-password");
    input->setText("unfinished-password");
    host.window()->findChild<QPushButton *>("kosyncPasswordReveal")->click();
    QCOMPARE(input->echoMode(), QLineEdit::Normal);
    host.window()->sleepReader();
    QTRY_VERIFY(!input || !input->isVisible());
    QVERIFY(!input || input->echoMode() == QLineEdit::Password);
    host.window()->sleepViewReady();
    host.window()->wakeReader();
    QTRY_VERIFY(!host.window()->findChild<QLineEdit *>("kosyncInput"));
    auto *settings = host.window()->findChild<QWidget *>("settingsPanel");
    if (!settings->isVisible())
        host.window()->findChild<QPushButton *>("readingMenuSettings")->click();
    host.window()->findChild<QPushButton *>("settingsKosync")->click();
    host.window()->findChild<QPushButton *>("kosyncPassword")->click();
    input = host.window()->findChild<QLineEdit *>("kosyncInput");
    QVERIFY(input);
    QCOMPARE(input->echoMode(), QLineEdit::Password);
    QVERIFY(input->text().isEmpty());
}

void ReaderLifecycleTests::kosyncPause_data()
{
    QTest::addColumn<bool>("automatic");
    QTest::addColumn<bool>("signedIn");
    QTest::addColumn<bool>("chapter");
    QTest::addColumn<bool>("rejectFirst");
    QTest::newRow("automatic") << true << true << false << false;
    QTest::newRow("automatic-chapter") << true << true << true << false;
    QTest::newRow("inactive-before-pause") << true << true << false << true;
    QTest::newRow("manual") << false << true << false << false;
    QTest::newRow("signed-out") << true << false << false << false;
}

// Pause hands off saved progress and reconciliation evidence only for an automatic account.
void ReaderLifecycleTests::kosyncPause()
{
    QFETCH(bool, automatic);
    QFETCH(bool, signedIn);
    QFETCH(bool, chapter);
    QFETCH(bool, rejectFirst);
    renderingMode::setOverride(chapter ? 1 : 0);
    const auto restoreMode = qScopeGuard([] { renderingMode::setOverride(-1); });
    const auto paths = testPaths();
    if (signedIn)
        QVERIFY(storage::writeJson(paths.syncAccount(),
                                   { { "schema", 1 },
                                     { "server", "https://127.0.0.1:9" },
                                     { "username", "fixture" },
                                     { "key", QString(32, 'a') },
                                     { "device_id", "fixture-device" },
                                     { "automatic", automatic },
                                     { "sync_on_open", false },
                                     { "sync_on_close", false } }));
    bool suspended = false;
    int attempts = 0;
    QJsonObject queued;
    QString persisted;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&] { return suspended; };
        services.integrations.deferKosync = [&](const QJsonObject &job) {
            if (++attempts == 1 && rejectFirst)
                return false;
            queued = job;
            persisted = storage::readBookState(paths, host.book()->identity())
                                .object.value("position")
                                .toString();
            return true;
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    host.window()->checkpoint();
    QVERIFY(queued.isEmpty());
    for (int turn = 0; turn < 4; ++turn) {
        QVERIFY(host.session()->turn(1));
        QTRY_VERIFY(!host.session()->busy());
    }
    const auto frame = host.session()->state();
    QCOMPARE(frame.contains("book_fraction"), chapter);
    const double local = double(host.session()->page()) / qMax(1, host.session()->pages() - 1);
    const double percentage = chapter ? frame.value("book_fraction").toDouble() : local;
    if (chapter)
        QVERIFY(local != percentage);
    const auto position = host.session()->state().value("position").toString();
    suspended = true;
    host.window()->checkpoint();
    if (!automatic || !signedIn) {
        QVERIFY(queued.isEmpty());
        QCOMPARE(attempts, 0);
        return;
    }
    if (rejectFirst) {
        QCOMPARE(attempts, 1);
        QVERIFY(queued.isEmpty());
        host.window()->checkpoint();
    }
    // Hidden and suspended can both follow a successful handoff.
    host.window()->checkpoint();
    QCOMPARE(attempts, rejectFirst ? 2 : 1);
    QCOMPARE(queued.value("progress").toString(), kosync::uploadPosition(position));
    QCOMPARE(persisted, position);
    QCOMPARE(queued.value("percentage").toDouble(-1), percentage);
    QCOMPARE(queued.value("account_path").toString(), paths.syncAccount());
    QCOMPARE(queued.value("account").toObject().value("key_sha256").toString().size(), 64);
    QVERIFY(!queued.contains("key"));
    QVERIFY(!queued.value("baseline").toObject().value("pending").toBool());
    suspended = false;
    qApp->applicationStateChanged(Qt::ApplicationActive);
    suspended = true;
    host.window()->checkpoint();
    QCOMPARE(attempts, rejectFirst ? 3 : 2);
}

void ReaderLifecycleTests::kosyncSleepSavesSyncTime_data()
{
    QTest::addColumn<bool>("sleepSync");
    QTest::newRow("reading") << false;
    QTest::newRow("sleep-sync") << true;
}

// Checks that sleep saves the sync time, also when the sleep sync ends later, and that a sleep without a sync writes nothing.
void ReaderLifecycleTests::kosyncSleepSavesSyncTime()
{
    QFETCH(bool, sleepSync);
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://127.0.0.1:9" },
                                 { "username", "test-reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "test-device" },
                                 { "automatic", true },
                                 { "sync_on_open", !sleepSync },
                                 { "sync_on_sleep_wake", sleepSync } }));
    const auto savedSyncTime = [&] {
        return storage::readJsonFile(paths.syncAccount()).object.value("last_sync").toString();
    };
    auto http = std::make_shared<KosyncHttpState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [http](ReaderHostServices &services) {
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
        services.integrations.kosyncSleepWake = true;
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
    QPointer<ReaderWindow> window = host.window();
    QVERIFY(buildKosyncPage(host));
    auto *status = window->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    if (!sleepSync) {
        // The opening sync keeps its time in memory until the sleep.
        QTRY_COMPARE(status->text(), strings::get("kosync.up_to_date"));
        QCOMPARE(http->requests, 2);
        QVERIFY(savedSyncTime().isEmpty());
        window->sleepReader();
        QVERIFY(QDateTime::fromString(savedSyncTime(), Qt::ISODate).isValid());
        const auto modified = QFileInfo(paths.syncAccount()).lastModified();
        const auto contents = storage::readJsonFile(paths.syncAccount()).object;
        window->sleepViewReady();
        window->wakeReader();
        QCoreApplication::processEvents();
        window->sleepReader();
        QCOMPARE(http->requests, 2);
        QCOMPARE(QFileInfo(paths.syncAccount()).lastModified(), modified);
        QCOMPARE(storage::readJsonFile(paths.syncAccount()).object, contents);
        return;
    }
    QCOMPARE(http->requests, 0);
    http->hold = true;
    window->sleepReader();
    // The sleep sync starts after the sleep save and is still in flight.
    QCOMPARE(http->requests, 1);
    QVERIFY(window->pendingNetworkSync());
    QVERIFY(savedSyncTime().isEmpty());
    http->hold = false;
    for (const auto &reply : std::exchange(http->held, {}))
        if (reply)
            QMetaObject::invokeMethod(reply, [reply] { reply->finish(); }, Qt::QueuedConnection);
    QTRY_VERIFY(!window->pendingNetworkSync());
    QCOMPARE(http->requests, 2);
    QTRY_VERIFY(QDateTime::fromString(savedSyncTime(), Qt::ISODate).isValid());
}

// Checks the toolbar Sync button: the first-use prompt until confirmed, an interactive request, the busy button and the error notice.
void ReaderLifecycleTests::kosyncManualToolbar()
{
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://127.0.0.1:1" },
                                 { "username", "test-reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "test-device" },
                                 { "automatic", false } }));
    auto network = std::make_shared<SyncNetworkState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [network](ReaderHostServices &services) {
        services.integrations.syncNetwork = [network] {
            return std::make_unique<TestSyncNetwork>(network);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    auto *window = host.window();
    auto *manual = window->findChild<QPushButton *>("readingMenuKosyncManual");
    auto *page = static_cast<ReadingPage *>(window->findChild<QWidget *>("readingPage"));
    QVERIFY(page && manual);
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(manual->isVisible());
    QVERIFY(click(canvas, manual));
    QPointer<QWidget> prompt = window->findChild<QWidget *>("kosyncManualPrompt");
    QVERIFY(prompt && prompt->isVisible());
    auto *dialog = dynamic_cast<ui::ModalOverlay *>(prompt.data());
    QVERIFY(dialog && dialog->dismissed);
    const auto lateDismiss = dialog->dismissed;
    QCOMPARE(network->requests, 0);
    prompt->findChild<QPushButton *>("kosyncManualCancel")->click();
    QVERIFY(!prompt || !prompt->isVisible());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(kosync::Client(paths.syncAccount()).manualExplanation());
    QVERIFY(manual->isVisible());
    QVERIFY(click(canvas, manual));
    prompt = window->findChild<QWidget *>("kosyncManualPrompt");
    QVERIFY(prompt && prompt->isVisible());
    lateDismiss();
    QVERIFY(prompt && prompt->isVisible());
    QCOMPARE(network->requests, 0);
    prompt->findChild<QPushButton *>("kosyncManualConfirm")->click();
    QCOMPARE(network->requests, 1);
    QVERIFY(network->interactive);
    QVERIFY(!kosync::Client(paths.syncAccount()).manualExplanation());
    QVERIFY(!manual->isEnabled());
    QVERIFY(!manual->isVisible());
    auto complete = std::move(network->completed);
    complete(false);
    QVERIFY(manual->isEnabled());
    QCOMPARE(page->notice, strings::get("kosync.no_connection"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(manual->isVisible());
    QVERIFY(click(canvas, manual));
    QCOMPARE(network->requests, 2);
    QVERIFY(!window->findChild<QWidget *>("kosyncManualPrompt"));
    complete = std::move(network->completed);
    complete(false);
    window->sleepReader();
    QCOMPARE(network->requests, 2);
    QVERIFY(!kosync::Client(paths.syncAccount()).manualExplanation());
}

// Check the device label, document matching and metadata consent on the actual uploads.
void ReaderLifecycleTests::kosyncMetadata()
{
    auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://fixture.invalid" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "fixture" },
                                 { "automatic", false },
                                 { "send_metadata", true } }));
    auto http = std::make_shared<KosyncHttpState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [http](ReaderHostServices &services) {
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *settings = openSettings(host, "settingsKosync");
    QVERIFY(settings);
    auto *sync = settings->findChild<QPushButton *>("kosyncNow");
    QVERIFY(sync && sync->isEnabled());
    auto *options = settings->findChild<QPushButton *>("kosyncDeviceOptions");
    auto *back = settings->findChild<QPushButton *>("kosyncBack");
    options->click();
    auto *checkbox = settings->findChild<QCheckBox *>("kosyncMetadata");
    QVERIFY(checkbox && checkbox->isChecked());
    auto *device =
            dynamic_cast<ui::CaptionButton *>(settings->findChild<QWidget *>("kosyncDeviceName"));
    QVERIFY(device);
    const auto defaultName = device->caption();
    QVERIFY(!defaultName.isEmpty());
    const auto rename = [&](const QString &name) {
        device->click();
        QPointer<QLineEdit> input = host.window()->findChild<QLineEdit *>("kosyncInput");
        auto *save = host.window()->findChild<QPushButton *>("kosyncEditSave");
        QVERIFY(input && save);
        input->setText(name);
        save->click();
        QTRY_VERIFY(!input);
        QCOMPARE(device->caption(), name.isEmpty() ? defaultName : name);
        QCOMPARE(kosync::Client(paths.syncAccount()).customDeviceName(), name);
    };
    const QString customName = "Travel reader";
    rename(customName);
    if (QTest::currentTestFailed())
        return;
    back->click();
    sync->click();
    QTRY_COMPARE(http->uploads, 1);
    QCOMPARE(http->lastUpload.value("device").toString(), customName);
    QCOMPARE(http->lastUpload.value("device_id").toString(), QString("fixture"));
    const auto document = http->lastUpload.value("document").toString();
    QVERIFY(!document.isEmpty());
    QCOMPARE(document, QString::fromLatin1(host.session()->syncDigest()));
    const auto metadata = http->lastUpload.value("metadata").toObject();
    QCOMPARE(metadata.value("filename").toString(), QFileInfo(textBook).fileName());
    QVERIFY(!host.session()->title().isEmpty());
    QCOMPARE(metadata.value("title").toString(), host.session()->title().trimmed());
    QVERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    QTRY_VERIFY(checkbox->isEnabled());
    options->click();
    checkbox->click();
    QVERIFY(!checkbox->isChecked());
    QCOMPARE(storage::readJson(paths.syncAccount()).value("send_metadata").toBool(true), false);
    rename({});
    if (QTest::currentTestFailed())
        return;
    back->click();
    QTRY_VERIFY(sync->isEnabled());
    sync->click();
    QTRY_COMPARE(http->uploads, 2);
    QCOMPARE(http->lastUpload.value("document").toString(), document);
    QCOMPARE(http->lastUpload.value("device").toString(), defaultName);
    QCOMPARE(http->lastUpload.value("device_id").toString(), QString("fixture"));
    QVERIFY(!http->lastUpload.contains("metadata"));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    QTRY_VERIFY(checkbox->isEnabled());
    options->click();
    auto *matching = settings->findChild<QPushButton *>("kosyncMatching");
    QVERIFY(matching && matching->isEnabled());
    matching->click();
    auto *filename = host.window()->findChild<QAbstractButton *>("kosyncFilename");
    QVERIFY(filename && !filename->isChecked());
    filename->click();
    QVERIFY(kosync::Client(paths.syncAccount()).filenameMatching());
    const auto digest = QString::fromLatin1(host.session()->syncFilenameDigest());
    QVERIFY(!digest.isEmpty() && digest != document);
    back->click();
    QTRY_VERIFY(sync->isEnabled());
    sync->click();
    QTRY_COMPARE(http->uploads, 3);
    QCOMPARE(http->lastUpload.value("document").toString(), digest);
    QVERIFY(!http->lastUpload.contains("metadata"));
}

void ReaderLifecycleTests::kosyncMissingProgress_data()
{
    QTest::addColumn<int>("statusCode");
    QTest::addColumn<QByteArray>("body");
    QTest::addColumn<bool>("missing");
    QTest::newRow("empty-object") << 200 << QByteArray("{}") << true;
    QTest::newRow("empty-array") << 200 << QByteArray("[]") << true;
    QTest::newRow("grimmory-empty-progress")
            << 200
            << QByteArray(
                       R"({"document":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","progress":null,"percentage":null,"timestamp":null,"device":"Grimmory","device_id":"Grimmory"})")
            << true;
    QTest::newRow("missing-progress") << 404 << QByteArray(R"({"status":"not found"})") << true;
    QTest::newRow("grimmory-missing-progress")
            << 404
            << QByteArray(
                       R"({"status":404,"message":"No progress found for user and book","timestamp":"2026-11-15T12:00:00"})")
            << true;
    QTest::newRow("grimmory-missing-book")
            << 404
            << QByteArray(
                       R"({"status":404,"message":"Book not found for hash aaaa","timestamp":"2026-11-15T12:00:00"})")
            << false;
    QTest::newRow("missing-route") << 404 << QByteArray("<html>Not Found</html>") << false;
    QTest::newRow("ambiguous-404") << 404 << QByteArray("{}") << false;
    QTest::newRow("auth-failure") << 401 << QByteArray(R"({"status":"not found"})") << false;
    QTest::newRow("server-failure") << 500 << QByteArray(R"({"status":"not found"})") << false;
}

void ReaderLifecycleTests::kosyncMissingProgress()
{
    QFETCH(int, statusCode);
    QFETCH(QByteArray, body);
    QFETCH(bool, missing);
    auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://fixture.invalid" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "fixture" },
                                 { "automatic", false } }));
    auto http = std::make_shared<KosyncHttpState>();
    http->readStatus = statusCode;
    http->readBody = body;
    http->uploadBody = R"({"status":"progress updated"})";
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [http](ReaderHostServices &services) {
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    const auto position = host.session()->state().value("position");
    host.window()->findChild<QPushButton *>("readingMenuSettings")->click();
    host.window()->findChild<QPushButton *>("settingsKosync")->click();
    host.window()->findChild<QPushButton *>("kosyncNow")->click();
    if (missing) {
        QTRY_VERIFY(showsSyncTime(host.window()));
        QCOMPARE(http->uploads, 1);
        QCOMPARE(http->requests, 2);
    } else {
        auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
        QVERIFY(status);
        QTRY_COMPARE(status->text(),
                     strings::get(statusCode == 401           ? "kosync.auth_error"
                                          : statusCode == 500 ? "kosync.server_error"
                                                              : "kosync.route_error"));
        QCOMPARE(http->uploads, 0);
        QCOMPARE(http->requests, 1);
        QVERIFY(!showsSyncTime(host.window()));
    }
    QCOMPARE(host.session()->state().value("position"), position);
}

// An invalid remote position keeps the local position even if disabling automatic sync fails.
void ReaderLifecycleTests::kosyncInvalidPosition_data()
{
    QTest::addColumn<bool>("saveFails");
    QTest::addColumn<bool>("smartSync");
    QTest::newRow("saved") << false << false;
    QTest::newRow("save-failed") << true << false;
    QTest::newRow("manual-smart-sync") << false << true;
}

void ReaderLifecycleTests::kosyncInvalidPosition()
{
    QFETCH(bool, saveFails);
    QFETCH(bool, smartSync);
    const auto paths = testPaths();
    const auto account = paths.syncAccount();
    QVERIFY(storage::writeJson(account,
                               { { "schema", 1 },
                                 { "server", "https://fixture.invalid" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "local" },
                                 { "automatic", !smartSync },
                                 { "manual_smart_sync", smartSync },
                                 { "sync_on_open", false } }));
    auto http = std::make_shared<KosyncHttpState>();
    http->readBody =
            R"({"progress":"/not/a/real/position","percentage":0.7,"device":"Other","device_id":"remote","timestamp":1})";
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [http](ReaderHostServices &services) {
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QVERIFY(buildKosyncPage(host));
    const auto position = host.session()->state().value("position");
    host.window()->findChild<QPushButton *>("kosyncNow")->click();
    ui::ChoiceModal *choice = nullptr;
    QTRY_VERIFY((choice = dynamic_cast<ui::ChoiceModal *>(
                         host.window()->findChild<QWidget *>("kosyncChoice")))
                && choice->isVisible() && choice->primaryButton()->isEnabled());
    if (saveFails)
        QVERIFY(storage::writeJson(account, { { "schema", 99 }, { "automatic", true } }));
    choice->primaryButton()->click();
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    QTRY_COMPARE(status->text(),
                 strings::get(saveFails ? "kosync.storage_error" : "kosync.position_error"));
    QCOMPARE(host.session()->state().value("position"), position);
    const auto saved = storage::readJson(account);
    QCOMPARE(saved.value("automatic").toBool(), saveFails);
    QCOMPARE(saved.value("manual_smart_sync").toBool(), smartSync);
    QCOMPARE(http->uploads, 0);
}

void ReaderLifecycleTests::kosyncFailure_data()
{
    QTest::addColumn<bool>("upload");
    QTest::addColumn<bool>("toolbar");
    QTest::newRow("read") << false << false;
    QTest::newRow("upload") << true << false;
    QTest::newRow("automatic-crosspoint-toolbar") << false << true;
}

// A failed read or upload keeps its explanation visible and leaves progress unchanged.
void ReaderLifecycleTests::kosyncFailure()
{
    QFETCH(bool, upload);
    QFETCH(bool, toolbar);
    auto paths = testPaths();
    QJsonObject account{ { "schema", 1 },
                         { "server", "https://fixture.invalid" },
                         { "username", "reader" },
                         { "key", QString(32, 'a') },
                         { "device_id", "fixture" },
                         { "automatic", toolbar } };
    if (toolbar) {
        account["always_show_sync_button"] = true;
        account["server_type"] = "crosspoint";
        account["server_system"] = "crosspoint";
        account["crosspoint_sync_v2"] = true;
    }
    QVERIFY(storage::writeJson(paths.syncAccount(), account));
    auto http = std::make_shared<KosyncHttpState>();
    http->readStatus = upload ? 200 : 401;
    http->uploadStatus = 401;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [http](ReaderHostServices &services) {
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(toolbar ? fixture() : textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    if (toolbar) {
        bool prepared = false;
        host.window()->preparePresentation([&](bool ready) { prepared = ready; });
        QTRY_VERIFY(prepared);
        QCOMPARE(http->requests, 1);
    }
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    const auto position = host.session()->state().value("position");
    if (toolbar) {
        // The same failure is silent on open but visible after a toolbar tap.
        auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
        QVERIFY(page && page->notice != strings::get("kosync.auth_error"));
        auto *button = host.window()->findChild<QPushButton *>("readingMenuKosyncManual");
        QVERIFY(button && !button->isHidden() && button->isEnabled());
        button->click();
        QTRY_COMPARE(http->requests, 2);
        QTRY_VERIFY(button->isEnabled());
        QCOMPARE(page->notice, strings::get("kosync.auth_error"));
        QCOMPARE(host.session()->state().value("position"), position);
        return;
    }
    host.window()->findChild<QPushButton *>("readingMenuSettings")->click();
    host.window()->findChild<QPushButton *>("settingsKosync")->click();
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    host.window()->findChild<QPushButton *>("kosyncNow")->click();
    QTRY_COMPARE(status->text(), strings::get("kosync.auth_error"));
    QCOMPARE(http->requests, upload ? 2 : 1);
    QCOMPARE(host.session()->state().value("position"), position);
    QVERIFY(!showsSyncTime(host.window()));
    auto *next = host.window()->findChild<QPushButton *>("settingsOptionsNext");
    for (int page = 0; page < 10 && next && next->isVisible() && next->isEnabled()
         && status->visibleRegion().boundingRect() != status->rect();
         ++page) {
        next->click();
        QCoreApplication::processEvents();
    }
    QTRY_COMPARE(status->visibleRegion().boundingRect(), status->rect());
    QVERIFY(status->height() >= status->heightForWidth(status->width()));
}

void ReaderLifecycleTests::kosyncBufferedTurn_data()
{
    QTest::addColumn<QString>("decision");
    for (const auto *name : { "keep", "changed", "resume", "dismiss", "matched", "boundary" })
        QTest::newRow(name) << QString::fromLatin1(name);
}

// A periodic reply must wait for the last accepted turn before comparing positions.
void ReaderLifecycleTests::kosyncBufferedTurn()
{
    QFETCH(QString, decision);
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://fixture.invalid" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "local" },
                                 { "automatic", true },
                                 { "sync_on_open", false },
                                 { "sync_on_close", false },
                                 { "sync_interval_minutes", 15 } }));
    auto http = std::make_shared<KosyncHttpState>();
    qint64 clock = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.monotonicMilliseconds = [&] { return clock; };
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    auto *session = host.session();
    QTRY_VERIFY(!session->busy());
    QVERIFY(session->go(6));
    QTRY_VERIFY(!session->busy() && session->page() == 6);
    const auto position = [&] { return session->state().value("position").toString(); };
    const auto remote = position();
    const int remotePage = session->bookPage();
    QVERIFY(!remote.isEmpty());
    http->readBody = QJsonDocument(QJsonObject{ { "progress", remote },
                                                { "percentage", 0.1 },
                                                { "device", "Other" },
                                                { "device_id", "remote" } })
                             .toJson(QJsonDocument::Compact);
    http->hold = true;
    clock += 15 * 60000;
    const bool boundary = decision == "boundary";
    const int start = boundary ? 1 : decision == "matched" ? 4 : 2;
    QVERIFY(session->go(start));
    QTRY_VERIFY(!session->busy() && session->page() == start);
    QTRY_COMPARE(http->held.size(), 1);

    // Polling can miss a choice that opens before the next queued turn runs.
    struct ChoiceShown final : QObject
    {
        ReaderSession *session = nullptr;
        int page = -1;

        bool eventFilter(QObject *object, QEvent *event) override
        {
            if (page < 0 && event->type() == QEvent::Show && object->objectName() == "kosyncChoice")
                page = session->page();
            return false;
        }
    } shown;

    shown.session = session;
    qApp->installEventFilter(&shown);
    const auto gate = std::make_shared<QSemaphore>();
    const auto release = qScopeGuard([gate] { gate->release(); });
    qt::invoke(engineWorker(), [gate] { gate->acquire(); }, Qt::QueuedConnection);
    const int direction = boundary ? -1 : 1;
    QVERIFY(session->turn(direction));
    QVERIFY(session->busy());
    QVERIFY(session->turn(direction));
    http->hold = false;
    http->held.takeFirst()->finish();
    auto *deadline = host.window()->findChild<QTimer *>("kosyncDeadline");
    QVERIFY(deadline && deadline->isActive());
    QCOMPARE(shown.page, -1);
    gate->release();

    // A buffered turn past the first page leaves the reader on that page.
    const int finalPage = boundary ? 0 : start + 2;
    QTRY_VERIFY(!session->busy() && session->page() == finalPage);
    QTRY_VERIFY(!deadline->isActive());
    QCOMPARE(http->requests, 1);
    QCOMPARE(http->uploads, 0);
    if (decision == "matched") {
        QCOMPARE(position(), remote);
        QCOMPARE(shown.page, -1);
        return;
    }
    QTRY_VERIFY(shown.page >= 0);
    QCOMPARE(shown.page, finalPage);
    const auto local = position();
    auto *choice =
            dynamic_cast<ui::ChoiceModal *>(host.window()->findChild<QWidget *>("kosyncChoice"));
    QVERIFY(choice && choice->isVisible());
    QTRY_VERIFY(choice->primaryButton()->isEnabled());
    auto *view = dynamic_cast<reader::SyncChoiceView *>(
            choice->findChild<QWidget *>("kosyncChoiceView"));
    QVERIFY(view && view->isVisible());
    QCOMPARE(view->jump().here, session->bookPage());
    QCOMPARE(view->jump().synced, remotePage);
    QCOMPARE(choice->titleLabel()->text(), strings::get("kosync.ahead_title"));
    test::skipPageTurnWindow();
    host.window()->pageButton(1);
    QVERIFY(!session->busy());
    QCOMPARE(position(), local);

    if (decision == "changed") {
        auto updated = QJsonDocument::fromJson(http->readBody).object();
        updated["timestamp"] = 123;
        http->readBody = QJsonDocument(updated).toJson();
    }
    if (decision == "dismiss")
        QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, 4)));
    else
        QVERIFY(click(canvas,
                      decision == "resume" ? choice->primaryButton() : choice->secondaryButton()));
    if (decision == "changed") {
        QTRY_COMPARE(http->requests, 2);
        QTRY_VERIFY(panelVisible(host.window(), "kosyncChoice"));
    } else {
        QTRY_VERIFY(!panelVisible(host.window(), "kosyncChoice"));
    }
    QTRY_VERIFY(!session->busy());
    QCOMPARE(position(), decision == "resume" ? remote : local);
    if (decision == "keep" || boundary) {
        QTRY_COMPARE(http->uploads, 1);
        QCOMPARE(http->requests, 3);
        QCOMPARE(http->lastUpload.value("progress").toString(), kosync::uploadPosition(local));
    } else {
        QCOMPARE(http->uploads, 0);
    }
}

// A response received under a native dialog resumes when the host releases input.
void ReaderLifecycleTests::kosyncDialogResume()
{
    auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://fixture.invalid" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "fixture" },
                                 { "automatic", false } }));
    auto http = std::make_shared<KosyncHttpState>();
    http->hold = true;
    bool suspended = false;
    WindowPresentation *presentation = nullptr;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.integrations.kosyncHttp = [http] { return std::make_unique<KosyncHttp>(http); };
        services.lifecycle.suspended = [&] { return suspended; };
        services.display.presentation = [&](QWidget *) {
            auto result = std::make_unique<test::HostPresentation>();
            presentation = result.get();
            return result;
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(presentation && presentation->inputResumed);
    const auto position = host.session()->state().value("position");
    host.window()->findChild<QPushButton *>("readingMenuSettings")->click();
    host.window()->findChild<QPushButton *>("settingsKosync")->click();
    host.window()->findChild<QPushButton *>("kosyncNow")->click();
    QTRY_COMPARE(http->held.size(), 1);
    suspended = true;
    http->held.takeFirst()->finish();
    QCOMPARE(http->uploads, 0);
    auto *deadline = host.window()->findChild<QTimer *>("kosyncDeadline");
    QVERIFY(deadline && deadline->isActive());
    suspended = false;
    http->hold = false;
    presentation->inputResumed();
    QTRY_COMPARE(http->uploads, 1);
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    QTRY_COMPARE(status->text(), strings::get("kosync.up_to_date"));
    QCOMPARE(http->requests, 2);
    QVERIFY(!deadline->isActive());
    QCOMPARE(host.session()->state().value("position"), position);
}

// Checks Sync now in Settings: no deadline while a connection waits for permission, then the Syncing notice and its Cancel.
void ReaderLifecycleTests::kosyncManualConnection_data()
{
    QTest::addColumn<QString>("connection");
    for (const auto *connection : { "permission", "connected", "desktop" })
        QTest::newRow(connection) << QString::fromLatin1(connection);
}

void ReaderLifecycleTests::kosyncManualConnection()
{
    QFETCH(QString, connection);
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
              { "automatic", false } }));
    auto network = std::make_shared<SyncNetworkState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    if (connection != "desktop")
        host.configureServices = [network](ReaderHostServices &services) {
            services.integrations.syncNetwork = [network] {
                return std::make_unique<TestSyncNetwork>(network);
            };
        };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    host.window()->findChild<QPushButton *>("readingMenuSettings")->click();
    host.window()->findChild<QPushButton *>("settingsKosync")->click();
    auto *settings = host.window()->findChild<QWidget *>("settingsPanel");
    QTRY_VERIFY(settings->isVisible());
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("kosyncNow")));
    if (connection != "desktop") {
        QCOMPARE(network->requests, 1);
        QVERIFY(network->interactive);
        QVERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
        if (connection == "permission") {
            // An interactive connection arms the sync deadline only once
            // it connects, so a permission prompt can take as long as the
            // user needs. Check that no reader timer is left that could
            // end the wait, instead of waiting past the 10 s deadline.
            QTRY_VERIFY2_WITH_TIMEOUT(activeReaderTimers(host.window()).isEmpty(),
                                      qPrintable("Active reader timers: "
                                                 + activeReaderTimers(host.window()).join(", ")),
                                      10000);
            auto *deadline = host.window()->findChild<QTimer *>("kosyncDeadline");
            QVERIFY(deadline && !deadline->isActive());
        } else {
            QEventLoop permission;
            QTimer::singleShot(100, &permission, &QEventLoop::quit);
            permission.exec();
        }
        QVERIFY(bool(network->completed));
        QVERIFY(!host.window()->findChild<QPushButton *>("kosyncServer")->isEnabled());
        QCOMPARE(network->cancellations, 0);
        QCOMPARE(attempts.count(), 0);
        auto completed = std::move(network->completed);
        network->completed = {};
        network->connected = connection == "connected";
        completed(network->connected);
        if (!network->connected)
            QCOMPARE(host.window()->findChild<QLabel *>("kosyncStatus")->text(),
                     strings::get("kosync.no_connection"));
    }
    if (connection != "permission") {
        QVERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
        auto *cancel = settings->findChild<QPushButton *>("kosyncNow");
        QCOMPARE(cancel->text(), strings::get("kosync.cancel_sync"));
        QTRY_VERIFY(attempts.count() > 0);
        QVERIFY(kosync::networkInUse(0));
        const auto capture = qEnvironmentVariable("KOBALT_KOSYNC_MANUAL_CAPTURE");
        if (!capture.isEmpty() && connection == "connected")
            QVERIFY(host.window()->grab().save(capture));
        const auto page = host.session()->page();
        host.window()->pageButton(1);
        QCOMPARE(host.session()->page(), page);
        QVERIFY(click(canvas, cancel));
        QCOMPARE(cancel->text(), strings::get("kosync.sync_now"));
        // Includes an outstanding reply, lookup, or scheduled HTTP retry.
        QVERIFY(!kosync::networkInUse(0));
        auto *deadline = host.window()->findChild<QTimer *>("kosyncDeadline");
        QVERIFY(deadline && !deadline->isActive());
        QCOMPARE(host.window()->findChild<QLabel *>("kosyncStatus")->text(),
                 strings::get("kosync.skipped"));
    }
    QVERIFY(settings->isVisible());
    QVERIFY(host.window()->findChild<QPushButton *>("kosyncServer")->isEnabled());
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsClose")));
    QTRY_VERIFY(!settings->isVisible());
}

// Checks that the opening sync sends no HTTP before a connection is ready: Cancel, the deadline, sleep, and a later Sync now or Sign in.
void ReaderLifecycleTests::kosyncNetwork_data()
{
    QTest::addColumn<QString>("scenario");
    for (const auto *scenario : { "cancel", "deadline", "ready", "sleep", "login" })
        QTest::newRow(scenario) << QString::fromLatin1(scenario);
}

void ReaderLifecycleTests::kosyncNetwork()
{
    QFETCH(QString, scenario);
    verifyKosyncNetwork(scenario);
}

// Checks that each sync moment switched off starts no connection, and how a skipped opening sync starts the interval.
void ReaderLifecycleTests::kosyncMoments_data()
{
    QTest::addColumn<int>("minutes");
    QTest::addColumn<bool>("automaticAfterWake");
    QTest::newRow("never-while-reading") << kosync::neverWhileReading << false;
    QTest::newRow("fifteen-minutes") << 15 << false;
    QTest::newRow("automatic-after-wake") << 15 << true;
}

// Each moment has its own switch. With opening, sleep and wake and
// periodic syncs turned off, only Sync now contacts the network. A skipped
// opening sync starts the interval, so the first page does not sync early.
// A wake whose sync could not run does not decide the switch of the
// opening sync that turning automatic sync on starts later.
void ReaderLifecycleTests::kosyncMoments()
{
    QFETCH(int, minutes);
    QFETCH(bool, automaticAfterWake);
    QTcpServer stalled;
    QVERIFY(stalled.listen(QHostAddress::LocalHost));
    auto paths = testPaths();
    QVERIFY(storage::writeJson(
            paths.syncAccount(),
            { { "schema", 1 },
              { "server", QString("https://127.0.0.1:%1").arg(stalled.serverPort()) },
              { "username", "test-reader" },
              { "key", QString(32, 'a') },
              { "device_id", "test-device" },
              { "automatic", !automaticAfterWake },
              { "sync_interval_minutes", minutes },
              { "sync_on_open", automaticAfterWake },
              { "sync_on_sleep_wake", false },
              { "sync_on_close", false } }));
    auto network = std::make_shared<SyncNetworkState>();
    // Start far past every interval, as a device clock counted from boot does.
    qint64 clock = 2 * 60 * 60000;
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
    bool presented = false;
    host.window()->preparePresentation([&](bool ready) { presented = ready; });
    QVERIFY(presented);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QCoreApplication::processEvents();
    QVERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    QCOMPARE(network->requests, 0);
    QVERIFY(buildKosyncPage(host));
    QCOMPARE(network->requests, 0);
    if (automaticAfterWake) {
        // With automatic sync off, the wake sync cannot run.
        host.window()->sleepReader();
        host.window()->wakeReader();
        QCoreApplication::processEvents();
        QCOMPARE(network->requests, 0);
        host.window()->findChild<QPushButton *>("kosyncAutomatic")->click();
        auto *sheet = host.window()->findChild<QWidget *>("kosyncAutomaticPopup");
        QVERIFY(sheet);
        sheet->findChild<QAbstractButton *>("kosyncAutomaticOn")->click();
        QVERIFY(kosync::Client(paths.syncAccount()).automatic());
        // The next page starts an opening sync, which follows the opening
        // switch, not the wake switch.
        QVERIFY(host.session()->turn(1));
        QTRY_VERIFY(!host.session()->busy());
        QCoreApplication::processEvents();
        QCOMPARE(network->requests, 1);
        QVERIFY(!network->interactive);
        return;
    }
    auto *status = host.window()->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    status->setText("unchanged");
    int direction = 1;
    const auto readOn = [&](int elapsed) {
        clock += qint64(elapsed) * 60000;
        QVERIFY(host.session()->turn(direction));
        direction = -direction;
        QTRY_VERIFY(!host.session()->busy());
        QCoreApplication::processEvents();
    };
    readOn(1);
    QCOMPARE(status->text(), QString("unchanged"));
    const auto lastClock = clock;
    clock = -1;
    readOn(0);
    QCOMPARE(status->text(), QString("unchanged"));
    clock = lastClock - 5 * 60000;
    readOn(0);
    QCOMPARE(status->text(), QString("unchanged"));
    clock = lastClock;
    readOn(0);
    QCOMPARE(status->text(), QString("unchanged"));
    // Never while reading: no page syncs. Every 15 minutes: the interval
    // counts from the skipped opening sync, and Wait keeps the sync local.
    readOn(15);
    QCOMPARE(status->text(),
             minutes < 0 ? QString("unchanged") : strings::get("kosync.no_connection"));
    QCOMPARE(network->requests, 0);
    host.window()->sleepReader();
    host.window()->wakeReader();
    QCoreApplication::processEvents();
    QCOMPARE(network->requests, 0);
    QVERIFY(!host.window()->findChild<QWidget *>("kosyncOpening"));
    host.window()->findChild<QPushButton *>("kosyncNow")->click();
    QCOMPARE(network->requests, 1);
    QVERIFY(network->interactive);
}
