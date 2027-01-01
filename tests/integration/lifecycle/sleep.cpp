#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

void ReaderLifecycleTests::closedReaderDoesNotSaveSleepScreen_data()
{
    QTest::addColumn<QString>("mode");
    QTest::addColumn<bool>("dark");
    for (const auto &mode : { QString("stock"), QString("page"), QString("cover") })
        for (bool dark : { false, true })
            QTest::newRow(qPrintable(mode + (dark ? "-dark" : "-light"))) << mode << dark;
}

void ReaderLifecycleTests::closedReaderDoesNotSaveSleepScreen()
{
    QFETCH(QString, mode);
    QFETCH(bool, dark);
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(paths.preferences(),
                                      { { sleep::preferenceKey, mode }, { "dark_mode", dark } }));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(coverBook());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    bool coverReady = false;
    host.session()->coverImage({ 2048, 2048 }, [&](QImage, QFileInfo) { coverReady = true; }, {});
    QTRY_VERIFY(coverReady);
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    const auto expected = state->image;
    host.window()->wakeReader();
    QTRY_VERIFY(host.window()->readyForPresentation());
    const auto backdrop = host.window()->powerScreenSnapshot();
    if (mode != "stock") {
        QVERIFY(!backdrop.image.isNull());
        QCOMPARE(backdrop.dark, dark);
        QCOMPARE(reader::sleepScreenImage(backdrop.image, backdrop.progress, backdrop.remaining,
                                          dark, -1, reader::SleepStatus::Sleeping, backdrop.dimPage,
                                          backdrop.tile, backdrop.percent),
                 expected);
    }
    host.window()->close();
    QTRY_VERIFY(host.idle());
    QCOMPARE(state->savedCount, 0);
}

void ReaderLifecycleTests::usbDoesNotSaveSleepScreen()
{
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.preferences(), { { sleep::preferenceKey, "page" } }));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    host.progress = std::make_shared<test::HostProgress>();
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    const auto expected = host.window()->powerScreenSnapshot();
    QVERIFY(!expected.image.isNull());
    host.progress->finishPending = true;
    const auto releaseNative = qScopeGuard([&] { host.progress->completeFinish(true); });
    QVERIFY(host.window()->pendingStorageSave());
    const int writes = host.progress->writeAttempts;
    bool released = false;
    int ordinaryCompletions = 0;
    host.window()->finishStorageSave([&](bool) { ++ordinaryCompletions; });
    host.window()->prepareUsb([&] { released = true; });
    QTRY_VERIFY_WITH_TIMEOUT(released, 500);
    host.progress->completeFinish(true);
    QCoreApplication::processEvents();
    QCOMPARE(ordinaryCompletions, 0);
    QCOMPARE(host.progress->writeAttempts, writes);
    QCOMPARE(state->savedCount, 0);
}

// With one-decimal progress percentages, Kobalt's sleep and power-off
// screens show the same decimal; whole percentages stay whole.
void ReaderLifecycleTests::sleepScreenFollowsDecimalPercentages_data()
{
    QTest::addColumn<bool>("decimal");
    QTest::newRow("whole") << false;
    QTest::newRow("decimal") << true;
}

void ReaderLifecycleTests::sleepScreenFollowsDecimalPercentages()
{
    QFETCH(bool, decimal);
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(
            paths.preferences(),
            { { sleep::preferenceKey, "page" },
              { headerfooter::percentageFormatKey, decimal ? "decimal" : "whole" } }));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    host.progress = std::make_shared<test::HostProgress>();
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    const auto snapshot = host.window()->powerScreenSnapshot();
    QVERIFY(!snapshot.image.isNull() && snapshot.percent >= 0);
    if (decimal) {
        QVERIFY(snapshot.percentTenths >= 0);
        QCOMPARE(snapshot.percentTenths / 10, snapshot.percent);
        QCOMPARE(snapshot.progress,
                 strings::get("sleep.percent_read")
                         .arg(strings::percentArgument(snapshot.percentTenths / 10.0, 1)));
    } else {
        QCOMPARE(snapshot.percentTenths, -1);
        QCOMPARE(snapshot.progress,
                 strings::get("sleep.percent_read")
                         .arg(strings::percentArgument(qint64(snapshot.percent))));
    }
}

static void openForStorageHandoff(ReaderFixture &host)
{
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    host.positions.encode = shutdownPosition;
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!host.session()->busy());
}

void ReaderLifecycleTests::usbSavesBeforeReleaseWithinDeadline_data()
{
    QTest::addColumn<bool>("stalled");
    QTest::addColumn<bool>("synced");
    QTest::newRow("saved") << false << false;
    QTest::newRow("deadline") << true << false;
    QTest::newRow("synced") << false << true;
}

void ReaderLifecycleTests::usbSavesBeforeReleaseWithinDeadline()
{
    QFETCH(bool, stalled);
    QFETCH(bool, synced);
    int releases = 0;
    QTemporaryDir root;
    auto paths = testPaths();
    paths.directory = root.path();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    if (synced) {
        QVERIFY(storage::writeJson(paths.syncAccount(),
                                   { { "schema", 1 },
                                     { "server", "https://fixture.invalid" },
                                     { "username", "reader" },
                                     { "key", QString(32, 'a') },
                                     { "device_id", "fixture" },
                                     { "automatic", false } }));
        auto http = std::make_shared<KosyncHttpState>();
        http->readStatus = 404;
        http->readBody = R"({"status":"not found"})";
        http->uploadBody = R"({"status":"progress updated"})";
        host.configureServices = [http](ReaderHostServices &services) {
            services.integrations.kosyncHttp = [http] {
                return std::make_unique<KosyncHttp>(http);
            };
        };
    }
    openForStorageHandoff(host);
    QVERIFY(!QTest::currentTestFailed());
    if (synced) {
        host.window()->show();
        QVERIFY(buildKosyncPage(host));
        host.window()->findChild<QPushButton *>("kosyncNow")->click();
        QTRY_VERIFY(showsSyncTime(host.window()));
    }
    // Holding the finish keeps Nickel's reading session open after the
    // progress write, so the save cannot end.
    host.progress->holdFinish = stalled || synced;
    const auto releaseNative = qScopeGuard([&] { host.progress->completeFinish(true); });
    const int writes = host.progress->writeAttempts;
    host.window()->prepareUsb([&] { ++releases; }, true);
    auto *deadline = host.window()->findChild<QTimer *>("usbSaveDeadline");
    QVERIFY(deadline && deadline->isActive());
    QCOMPARE(deadline->interval(), ReaderWindow::usbSaveMilliseconds);
    if (synced) {
        QTRY_VERIFY(host.progress->finishDone);
        QCOMPARE(releases, 0);
        QVERIFY(!kosync::Client(paths.syncAccount()).lastSync().isValid());
        host.progress->completeFinish(true);
    }
    if (stalled) {
        // Keep the queued reply even after USB destroys the native bridge.
        QTRY_VERIFY(host.progress->finishDone);
        QVERIFY(host.progress->writeAttempts > writes);
        const auto lateReply = host.progress->finishDone;
        QCOMPARE(releases, 0);
        deadline->start(0);
        QTRY_COMPARE_WITH_TIMEOUT(releases, 1, 5000);
        QCOMPARE(host.progress->destroyed, 1);
        const int afterRelease = host.progress->writeAttempts;
        lateReply(true);
        QCoreApplication::processEvents();
        QCOMPARE(releases, 1);
        QCOMPARE(host.progress->writeAttempts, afterRelease);
    } else {
        QTRY_COMPARE_WITH_TIMEOUT(releases, 1, 5000);
        QVERIFY2(host.progress->writeAttempts > writes,
                 "USB released the book without saving native progress");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!host.window()->findChild<QTimer *>("usbSaveDeadline"));
        if (synced) {
            QVERIFY(!kosync::Client::accountWritesPending());
            QVERIFY(kosync::Client(paths.syncAccount()).lastSync().isValid());
        }
    }
}

void ReaderLifecycleTests::closeWaitsForBookmarkRetry_data()
{
    QTest::addColumn<QString>("handoff");
    QTest::addColumn<bool>("persistent");
    QTest::newRow("usb") << QString("usb") << false;
    QTest::newRow("disposal") << QString("disposal") << false;
    QTest::newRow("usb-failure") << QString("usb") << true;
    QTest::newRow("shutdown-failure") << QString("shutdown") << true;
    QTest::newRow("disposal-failure") << QString("disposal") << true;
    QTest::newRow("pause-at-retry") << QString("pause") << true;
}

// The book remains writable even if every bookmark attempt fails.
void ReaderLifecycleTests::closeWaitsForBookmarkRetry()
{
    QFETCH(QString, handoff);
    QFETCH(bool, persistent);
    bool suspended = false;
    int releases = 0;
    QTemporaryDir root;
    auto paths = testPaths();
    paths.directory = root.path();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&suspended](ReaderHostServices &services) {
        services.lifecycle.suspended = [&suspended] { return suspended; };
    };
    CloseHost cleanup{ host };
    if (handoff == "pause") {
        QSignalSpy opened(&host, &ReaderFixture::opened);
        host.open(textBook, nativeSize);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        QTRY_VERIFY(!host.session()->busy());
    } else {
        openForStorageHandoff(host);
        QVERIFY(!QTest::currentTestFailed());
    }
    const auto identity = host.book()->identity();
    int failedBookmarks = 0, savedBookmarks = 0;
    const auto sql = [&](const QString &statement) {
        return storage::profileTransaction(
                paths.directory, [&](QSqlDatabase &db) { return QSqlQuery(db).exec(statement); });
    };
    const auto restore = qScopeGuard([&] {
        suspended = false;
        setDiagnosticObserver({});
        pauseDiagnostics(true);
        sql("DROP TRIGGER IF EXISTS refuse_bookmark");
    });
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    host.window()->checkpoint();
    QVERIFY(host.session()->turn(1));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(sql("CREATE TRIGGER refuse_bookmark BEFORE INSERT ON entries "
                "BEGIN SELECT RAISE(ABORT,'bookmark'); END"));
    initializeDiagnostics(paths.directory + "/diagnostics", false);
    pauseDiagnostics(false);
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") != QLatin1String("bookmarks-saved"))
            return;
        if (!event.value("failed").toBool())
            ++savedBookmarks;
        else if (++failedBookmarks == 3 && !persistent)
            // The initial write and two retries failed. Allow the last retry.
            QVERIFY(sql("DROP TRIGGER refuse_bookmark"));
    });
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->bookmarkCorner().center())));
    QTRY_COMPARE(failedBookmarks, 1);
    QTRY_VERIFY(host.window()->findChild<QPushButton *>("bookmarkErrorConfirm"));
    host.window()->findChild<QPushButton *>("bookmarkErrorConfirm")->click();
    QVERIFY(host.session()->turn(1));
    QTRY_VERIFY(!host.session()->busy());
    const auto passage = host.session()->state().value("position").toString();
    QVERIFY(!passage.isEmpty());
    QVERIFY(storage::readBookState(paths, identity).object.value("position") != passage);

    if (handoff == "pause") {
        QSignalSpy closed(&host, &ReaderFixture::closed);
        QVERIFY(!host.window()->close());
        QTRY_VERIFY(host.window()->findChild<QPushButton *>("closeSaveRetry"));
        // Android checkpoints on application deactivation, before it can be killed.
        suspended = true;
        qApp->applicationStateChanged(Qt::ApplicationInactive);
        host.window()->checkpoint();
        const auto stored = storage::readBookState(paths, identity).object.value("position");
        suspended = false;
        qApp->applicationStateChanged(Qt::ApplicationActive);
        QCOMPARE(closed.count(), 0);
        auto *retry = host.window()->findChild<QPushButton *>("closeSaveRetry");
        QVERIFY(retry);
        QVERIFY(sql("DROP TRIGGER refuse_bookmark"));
        retry->click();
        QTRY_COMPARE(closed.count(), 1);
        QCOMPARE(savedBookmarks, 1);
        QCOMPARE(stored.toString(), passage);
        return;
    }
    const int writes = host.progress->writeAttempts;
    bool saved = false;
    if (handoff == "shutdown") {
        host.window()->prepareShutdown([&] { ++releases; }, true);
    } else if (handoff == "usb") {
        host.window()->prepareUsb([&] { ++releases; }, true);
    } else {
        if (persistent)
            host.window()->setOpeningSaveState(OpeningSaveState::Sleeping);
        host.window()->finishStorageSave(
                [&](bool ok) {
                    saved = ok;
                    ++releases;
                },
                false);
    }
    if (handoff == "disposal" && persistent) {
        QTRY_VERIFY(host.window()->openingSaveParked());
        QCOMPARE(releases, 0);
        QVERIFY(host.window()->automation().transitionSaveFailed());
        QCOMPARE(failedBookmarks, 4);
        const auto stored = storage::readBookState(paths, identity).object.value("position");
        QVERIFY(sql("DROP TRIGGER refuse_bookmark"));
        host.window()->setOpeningSaveState(OpeningSaveState::Awake);
        QTRY_COMPARE(releases, 1);
        QVERIFY(saved);
        QCOMPARE(savedBookmarks, 1);
        QCOMPARE(stored.toString(), passage);
        return;
    }
    QTRY_COMPARE_WITH_TIMEOUT(releases, 1, 5000);
    QCOMPARE(failedBookmarks, persistent ? 4 : 3);
    QCOMPARE(savedBookmarks, persistent ? 0 : 1);
    QCOMPARE(storage::readBookState(paths, identity).object.value("position").toString(), passage);
    QCOMPARE(host.window()->automation().transitionSaveFailed(), persistent);
    if (persistent)
        return;
    if (handoff == "usb")
        QVERIFY(host.progress->writeAttempts > writes);
    else
        QVERIFY(saved);
}

void ReaderLifecycleTests::persistedSleepScreenRejectsStaleAndDamagedFrames()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.path() + "/cache/sleep-screen.png";
    sleep::Snapshot snapshot;
    snapshot.image = QImage(100, 200, QImage::Format_RGB32);
    snapshot.image.fill(Qt::darkGray);
    snapshot.orientation = Qt::InvertedPortraitOrientation;
    snapshot.progress = "42% read";
    snapshot.remaining = "37 min to go";
    snapshot.dark = true;
    snapshot.mode = sleep::Mode::Page;
    QVERIFY(storage::writeSleepSnapshot(path, snapshot, "book-stamp"));
    const auto loaded = storage::readSleepSnapshot(path, "book-stamp", sleep::Mode::Page);
    QCOMPARE(loaded.image, snapshot.image);
    QCOMPARE(loaded.orientation, snapshot.orientation);
    QCOMPARE(loaded.progress, snapshot.progress);
    QCOMPARE(loaded.remaining, snapshot.remaining);
    QCOMPARE(loaded.dark, snapshot.dark);
    QCOMPARE(loaded.percent, -1);
    snapshot.percent = 42;
    QVERIFY(storage::writeSleepSnapshot(path, snapshot, "book-stamp"));
    QCOMPARE(storage::readSleepSnapshot(path, "book-stamp", sleep::Mode::Page).percent, 42);
    QCOMPARE(storage::readSleepSnapshot(path, "book-stamp", sleep::Mode::Page).percentTenths, -1);
    snapshot.percentTenths = 427;
    QVERIFY(storage::writeSleepSnapshot(path, snapshot, "book-stamp"));
    QCOMPARE(storage::readSleepSnapshot(path, "book-stamp", sleep::Mode::Page).percentTenths, 427);
    snapshot.percentTenths = -1;
    {
        // Images saved before the percentage was stored still load.
        QImageWriter writer(path, "png");
        writer.setText("kobalt",
                       R"({"version":1,"token":"book-stamp","mode":"page","orientation":4,)"
                       R"("progress":"42% read","remaining":"","dark":false,"dim":true})");
        QVERIFY(writer.write(snapshot.image));
    }
    const auto older = storage::readSleepSnapshot(path, "book-stamp", sleep::Mode::Page);
    QCOMPARE(older.image, snapshot.image);
    QCOMPARE(older.percent, -1);
    QVERIFY(storage::readSleepSnapshot(path, "other-book", sleep::Mode::Page).image.isNull());
    QVERIFY(storage::readSleepSnapshot(path, "", sleep::Mode::Page).image.isNull());
    QVERIFY(storage::readSleepSnapshot(path, "book-stamp", sleep::Mode::Cover).image.isNull());
    QVERIFY(storage::readSleepSnapshot(path, "book-stamp", sleep::Mode::Stock).image.isNull());
    snapshot.image = QImage(4096, 4096, QImage::Format_RGB32);
    QVERIFY(!storage::writeSleepSnapshot(path, snapshot, "book-stamp"));
    QVERIFY(!storage::readSleepSnapshot(path, "book-stamp", sleep::Mode::Page).image.isNull());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QVERIFY(file.write("damaged") > 0);
    file.close();
    QVERIFY(storage::readSleepSnapshot(path, "book-stamp", sleep::Mode::Page).image.isNull());
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.resize(21 * 1024 * 1024));
    file.close();
    QVERIFY(storage::readSleepSnapshot(path, "book-stamp", sleep::Mode::Page).image.isNull());
}

void ReaderLifecycleTests::homeSleepScreenUsesSelectedBook()
{
    QCOMPARE(nickel::nativeSleepPercent(0, 100), 0);
    QCOMPARE(nickel::nativeSleepPercent(1, 27), 27);
    QCOMPARE(nickel::nativeSleepPercent(2, 94), 100);
    QCOMPARE(nickel::nativeSleepPercent({}, {}), -1);
    QVariantMap volume{ { "ContentID", "book" }, { "DateLastRead", "2026-10-24T09:00:00Z" } };
    const auto token = nickel::powerBookToken(volume);
    QCOMPARE(token, QStringLiteral("[\"book\",\"2026-10-24T09:00:00Z\"]"));
    QCOMPARE(nickel::powerBookToken(volume, "book"), token);
    QVERIFY(nickel::powerBookToken(volume, "different").isEmpty());
    volume["DateLastRead"] = "2026-10-24T09:00:01Z";
    QVERIFY(nickel::powerBookToken(volume) != token);
    volume.remove("DateLastRead");
    QVERIFY(nickel::powerBookToken(volume).isEmpty());
    QVERIFY(nickel::powerBookToken({}).isEmpty());
}

void ReaderLifecycleTests::readerUsesSelectedSleepScreen_data()
{
    QTest::addColumn<bool>("supported");
    QTest::addColumn<bool>("enabled");
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("chargeState");
    QTest::addColumn<QString>("selectedMode");
    QTest::addColumn<bool>("hasCover");
    QTest::addColumn<QString>("hostCover");
    QTest::newRow("stock-default")
            << true << false << false << 0 << QString() << false << QString();
    QTest::newRow("custom-light") << true << true << false << 0 << QString() << false << QString();
    QTest::newRow("custom-dark") << true << true << true << 0 << QString() << false << QString();
    QTest::newRow("unsupported-host")
            << false << true << false << 0 << QString() << false << QString();
    QTest::newRow("charging-light")
            << true << true << false << 1 << QString() << false << QString();
    QTest::newRow("charging-dark") << true << true << true << 1 << QString() << false << QString();
    QTest::newRow("charged-light") << true << true << false << 2 << QString() << false << QString();
    QTest::newRow("charged-dark") << true << true << true << 2 << QString() << false << QString();
    QTest::newRow("cover-light") << true << true << false << 1 << QString("cover") << true
                                 << QString();
    QTest::newRow("cover-dark") << true << true << true << 2 << QString("cover") << true
                                << QString();
    QTest::newRow("legacy-cover") << true << true << false << 0 << QString() << true << QString();
    QTest::newRow("page-with-cover")
            << true << true << false << 0 << QString("page") << true << QString();
    QTest::newRow("missing-cover")
            << true << true << false << 0 << QString("cover") << false << QString();
    QTest::newRow("stock-with-cover")
            << true << false << false << 0 << QString("stock") << true << QString();
    QTest::newRow("native-cover") << true << true << false << 0 << QString("cover") << true
                                  << QString("valid");
    QTest::newRow("native-cover-without-embedded")
            << true << true << true << 1 << QString("cover") << false << QString("valid");
    QTest::newRow("native-corrupt-fallback")
            << true << true << false << 0 << QString("cover") << true << QString("corrupt");
    QTest::newRow("native-missing-text-fallback")
            << true << true << false << 0 << QString("cover") << false << QString("missing");
    QTest::newRow("page-ignores-native-cover")
            << true << true << false << 0 << QString("page") << true << QString("valid");
    QTest::newRow("unsupported-native-cover")
            << false << true << false << 0 << QString("cover") << true << QString("valid");
}

void ReaderLifecycleTests::readerUsesSelectedSleepScreen()
{
    QFETCH(bool, supported);
    QFETCH(bool, enabled);
    QFETCH(bool, dark);
    QFETCH(int, chargeState);
    QFETCH(QString, selectedMode);
    QFETCH(bool, hasCover);
    QFETCH(QString, hostCover);
    QTemporaryDir coverDirectory;
    QVERIFY(coverDirectory.isValid());
    const auto coverPath =
            hostCover.isEmpty() ? QString() : coverDirectory.path() + "/cover.parsed";
    if (hostCover == "valid") {
        QImage nativeCover(80, 160, QImage::Format_RGB32);
        nativeCover.fill(Qt::red);
        QVERIFY(nativeCover.save(coverPath, "PNG"));
    } else if (hostCover == "corrupt") {
        QFile file(coverPath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write("not an image") > 0);
    }
    const auto paths = testPaths();
    const auto mode = selectedMode.isEmpty() ? (enabled ? "cover" : "stock") : selectedMode;
    const QJsonObject preferences{ { sleep::preferenceKey, mode }, { "dark_mode", dark } };
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    auto sleep = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    const auto book = hasCover ? coverBook() : textBook;
    // Exercise Kobo's missing native pace, independently of local history.
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { QUrl::fromLocalFile(QFileInfo(book).absoluteFilePath()).toString(),
                               "OEBPS/c1.xhtml", 100, 1, true };
    host.configureServices = [sleep, supported, chargeState, hasCover,
                              coverPath](ReaderHostServices &services) {
        services.lifecycle.coverImagePath = coverPath;
        // Exercise the host fallback when the publication has no artwork.
        services.lifecycle.preferEmbeddedSleepCover = !hasCover;
        services.hardware.battery = [chargeState] {
            return BatteryStatus{ 67, chargeState > 0, chargeState == 2 };
        };
        services.display.presentation = [sleep, supported](QWidget *) {
            return std::make_unique<test::HostPresentation>(supported ? sleep : nullptr);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(book, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    auto *page = host.window()->findChild<QWidget *>("readingPage");
    QVERIFY(page);
    const auto original = page->grab().toImage();
    QImage cover;
    bool coverReady = false;
    host.session()->coverImage(
            { 2048, 2048 },
            [&](QImage image, QFileInfo) {
                cover = std::move(image);
                coverReady = true;
            },
            coverPath);
    QTRY_VERIFY(coverReady);
    QCOMPARE(!cover.isNull(), hasCover || hostCover == "valid");
    if (hostCover == "valid") {
        QCOMPARE(cover.size(), QSize(80, 160));
        QCOMPARE(cover.pixel(40, 80), qRgb(255, 0, 0));
    } else if (hasCover) {
        QCOMPARE(cover.size(), QSize(128, 64));
        QVERIFY(host.session()->coverThumbnail().isNull());
    }
    const bool useCover = sleep::mode(preferences) == sleep::Mode::Cover && !cover.isNull();
    const auto background = useCover ? reader::sleepCoverBackground(cover, page->size())
                                     : static_cast<ReadingPage *>(page)->snapshot(true);
    const auto status = chargeState == 2 ? reader::SleepStatus::Charged
            : chargeState == 1           ? reader::SleepStatus::Charging
                                         : reader::SleepStatus::Sleeping;
    // Hybrid can still be paging within one chapter. Use the reader's default statistics scope.
    const int percent = host.session()->statsPercent(!host.session()->hasMainTextBoundary());
    // This profile has no native reading pace and has not made forward turns.
    const auto expected = reader::sleepScreenImage(
            background, strings::get("sleep.percent_read").arg(strings::percentArgument(percent)),
            {}, dark, 67, status, !useCover, sleep::tile(preferences), percent);
    host.window()->sleepReader();
    QVERIFY(host.window()->isVisible());
    QVERIFY(sleep->image.isNull());
    host.window()->sleepViewReady();
    QCOMPARE(sleep->presented, supported && enabled ? 1 : 0);
    QVERIFY(!host.window()->isVisible());
    if (supported && enabled) {
        QCOMPARE(sleep->image.size(), original.size());
        QVERIFY(sleep->image != original);
        QCOMPARE(sleep->image, expected);
        const auto copy = sleep->image;
        host.window()->sleepViewReady();
        QCOMPARE(sleep->presented, 1);
        QCOMPARE(sleep->image, copy);
    }
    host.window()->wakeReader();
    QVERIFY(sleep->image.isNull());
    QVERIFY(host.window()->isVisible());
    QTRY_VERIFY(!host.session()->busy());
}

void ReaderLifecycleTests::sleepScreenUpdatesWhilePluggedIn_data()
{
    QTest::addColumn<QString>("mode");
    QTest::addColumn<bool>("dark");
    QTest::addColumn<QString>("tile");
    for (const auto &mode : { QString("stock"), QString("page"), QString("cover") }) {
        QTest::newRow(qPrintable(mode + "-light")) << mode << false << QString();
        QTest::newRow(qPrintable(mode + "-dark")) << mode << true << QString();
    }
    for (const auto &tile : { QString("card"), QString("bookmark") }) {
        QTest::newRow(qPrintable("page-" + tile + "-light")) << QString("page") << false << tile;
        QTest::newRow(qPrintable("cover-" + tile + "-dark")) << QString("cover") << true << tile;
    }
}

void ReaderLifecycleTests::sleepScreenUpdatesWhilePluggedIn()
{
    QFETCH(QString, mode);
    QFETCH(bool, dark);
    QFETCH(QString, tile);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    storage::Paths paths{ directory.path() };
    QJsonObject preferences{ { sleep::preferenceKey, mode }, { "dark_mode", dark } };
    if (!tile.isEmpty())
        preferences[sleep::tileKey] = tile;
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    auto state = std::make_shared<test::SleepPresentationState>();
    BatteryStatus battery{ 66, false, false };
    std::function<void()> changed;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.configureServices = [&](ReaderHostServices &services) {
        services.hardware.battery = [&] { return battery; };
        services.hardware.observeBattery = [&](QObject *, std::function<void()> callback) {
            changed = std::move(callback);
        };
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(coverBook(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    bool coverReady = false;
    host.session()->coverImage({ 2048, 2048 }, [&](QImage, QFileInfo) { coverReady = true; }, {});
    QTRY_VERIFY(coverReady);
    QVERIFY(changed);
    changed();
    QCOMPARE(state->updated, 0);
    // Sleep must sample charging even if the host has not sent a notification.
    battery = { 67, true, false };
    host.window()->sleepReader();
    changed();
    QCOMPARE(state->updated, 0);
    host.window()->sleepViewReady();
    if (mode == "stock") {
        QVERIFY(state->image.isNull());
        battery = { 100, true, true };
        changed();
        QCOMPARE(state->updated, 0);
        host.window()->wakeReader();
        return;
    }
    QCOMPARE(state->presented, 1);
    changed();
    QCOMPARE(state->updated, 0);
    const auto initial = state->image;
    QVERIFY(!initial.isNull());
    // A point on the page that the selected tile does not cover.
    const QPoint outside = sleep::tile(preferences) == sleep::Tile::Bookmark ? QPoint(100, 200)
                                                                             : QPoint(1000, 200);
    battery.percent = 68;
    changed();
    QCOMPARE(state->updated, 1);
    QVERIFY(state->image != initial);
    QCOMPARE(state->image.pixel(outside), initial.pixel(outside));
    QVERIFY(!state->damage.isEmpty());
    QVERIFY(!state->damage.contains(outside));
    if (sleep::tile(preferences) == sleep::Tile::Bookmark) {
        // Bookmark keeps one area whether or not a time estimate is shown.
        QCOMPARE(state->damage,
                 reader::sleepScreenCardRect(initial.size(), false, sleep::tile(preferences)));
    }
    const auto charging = state->image;
    changed();
    QCOMPARE(state->updated, 1);
    battery = { 100, true, true };
    changed();
    QCOMPARE(state->updated, 2);
    QVERIFY(state->image != charging);
    const auto charged = state->image;
    battery = { 100, false, false };
    changed();
    QCOMPARE(state->updated, 3);
    QVERIFY(state->image != charged);
    QCOMPARE(state->image.pixel(outside), initial.pixel(outside));
    const auto unplugged = state->image;
    battery.percent = 20;
    changed();
    QCOMPARE(state->updated, 3);
    QCOMPARE(state->image, unplugged);
    host.window()->wakeReader();
    battery = { 21, true, false };
    changed();
    QCOMPARE(state->updated, 3);
    QVERIFY(state->image.isNull());
}
