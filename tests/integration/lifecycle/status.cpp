#include "suite.h"
#include "fixture.h"
#include "app/reader/settings/pages/zen_page.h"
#include <cstdlib>

using namespace lifecycle;

// Checks Wi-Fi indicator placement, size and visibility in the status strip, in both themes and densities.
void ReaderLifecycleTests::wifiStatus_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("ppi");
    for (const bool dark : { false, true })
        for (const int ppi : { 300, 212 })
            QTest::newRow(qPrintable(QString("%1-%2").arg(dark ? "dark" : "light").arg(ppi)))
                    << dark << ppi;
}

void ReaderLifecycleTests::wifiStatus()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    const int previousDensity = ui::density();

    struct Restore
    {
        int density;

        ~Restore() { ui::setDensity(density); }
    } restore{ previousDensity };

    ui::setDensity(ppi);
    auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.preferences(), { { "dark_mode", dark } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    std::function<void(WifiStatus)> wifiChanged;
    std::function<void(BluetoothStatus)> bluetoothChanged;
    host.configureServices = [&](ReaderHostServices &services) {
        services.hardware.observeWifi = [&](QObject *, std::function<void(WifiStatus)> changed) {
            wifiChanged = changed;
            changed({ true, true, 4 });
        };
        services.hardware.observeBluetooth = [&](QObject *,
                                                 std::function<void(BluetoothStatus)> changed) {
            bluetoothChanged = changed;
            changed({ true, true });
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *wifi = host.window()->findChild<QWidget *>("menuWifi");
    auto *bluetooth = host.window()->findChild<QWidget *>("menuBluetooth");
    auto *battery = host.window()->findChild<QWidget *>("menuBattery");
    QVERIFY(wifi && bluetooth && battery);
    QTRY_VERIFY(wifi->isVisible() && bluetooth->isVisible());
    QVERIFY(wifi->geometry().right() < bluetooth->x());
    QVERIFY(bluetooth->geometry().right() < battery->x());
    QVERIFY(wifi->accessibleName().contains("4 of 4"));
    const auto strong = wifi->grab().toImage();
    const auto inkBounds = [dark](const QImage &image) {
        QRect bounds;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const auto color = image.pixelColor(x, y);
                const int ink = dark ? qGray(color.rgb()) : 255 - qGray(color.rgb());
                if (ink > 0 && color.alpha() > 0)
                    bounds |= QRect(x, y, 1, 1);
            }
        return bounds;
    };
    const auto wifiInk = inkBounds(strong);
    const auto bluetoothInk = inkBounds(bluetooth->grab().toImage());
    QVERIFY(qAbs(wifiInk.height() - 0.9 * bluetoothInk.height()) <= 1);
    QVERIFY(qAbs(QRectF(wifiInk).center().y() - QRectF(bluetoothInk).center().y() + ui::px(1))
            <= 0.5);
    const auto capture = qEnvironmentVariable("KOBALT_WIFI_CAPTURE_DIR");
    if (!capture.isEmpty()) {
        QVERIFY(QDir().mkpath(capture));
        QVERIFY(host.window()->grab().save(
                capture + QString("/wifi-%1-%2.png").arg(dark ? "dark" : "light").arg(ppi)));
        QVERIFY(host.window()
                        ->grab(QRect(0, 0, host.window()->width(), ui::px(60)))
                        .save(capture
                              + QString("/wifi-statusbar-%1-%2.png")
                                        .arg(dark ? "dark" : "light")
                                        .arg(ppi)));
    }
    wifiChanged({ true, true, 1 });
    QVERIFY(wifi->accessibleName().contains("1 of 4"));
    QVERIFY(strong != wifi->grab().toImage());
    wifiChanged({ true, true, 4 });
    const int withBluetooth = wifi->x();
    const auto bluetoothSlot = QRectF(bluetooth->geometry()).center().x();
    bluetoothChanged({});
    QTRY_VERIFY(!bluetooth->isVisible());
    QVERIFY(wifi->x() > withBluetooth);
    QCOMPARE(QRectF(wifi->geometry()).center().x(), bluetoothSlot);
    if (!capture.isEmpty())
        QVERIFY(host.window()
                        ->grab(QRect(0, 0, host.window()->width(), ui::px(60)))
                        .save(capture
                              + QString("/wifi-only-statusbar-%1-%2.png")
                                        .arg(dark ? "dark" : "light")
                                        .arg(ppi)));
    // Wi-Fi on without a network shows full signal, dimmed.
    wifiChanged({ true, false, -1 });
    QTRY_VERIFY(wifi->isVisible());
    const auto offline = wifi->grab().toImage();
    wifiChanged({ true, true, -1 });
    QTRY_VERIFY(wifi->isVisible());
    QVERIFY(wifi->grab().toImage() != offline);
    wifiChanged({ true, true, 0 });
    QTRY_VERIFY(wifi->isVisible());
    wifiChanged({ false, false, -1 });
    QTRY_VERIFY(!wifi->isVisible());
    // Bluetooth on without a device is dimmed too.
    wifiChanged({ true, true, 4 });
    bluetoothChanged({ true, true });
    QTRY_VERIFY(wifi->isVisible() && bluetooth->isVisible());
    const auto device = bluetooth->grab().toImage();
    bluetoothChanged({ true, false });
    QVERIFY(bluetooth->isVisible());
    QVERIFY(bluetooth->grab().toImage() != device);
    QCOMPARE(bluetooth->accessibleName(), strings::get("components.bluetooth_enabled"));
    // The Settings heading shows both radios instead.
    QVERIFY(openSettings(host));
    QTRY_VERIFY(!wifi->isVisible() && !bluetooth->isVisible());
}

void ReaderLifecycleTests::menuRadioStatus_data()
{
    QTest::addColumn<bool>("zen");
    QTest::newRow("normal") << false;
    QTest::newRow("zen") << true;
}

void ReaderLifecycleTests::menuRadioStatus()
{
    QFETCH(bool, zen);
    auto now = testLocalTime(9 * 3600000);
    MenuRadioStatus status;
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(paths.preferences(), QJsonObject{ { "zen_mode", zen } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.localDateTime = [&] { return now; };
        services.hardware.menuRadios = [&] { return status; };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *wifi = host.window()->findChild<QWidget *>("menuWifi");
    auto *bluetooth = host.window()->findChild<QWidget *>("menuBluetooth");
    auto *clock = host.window()->findChild<QTimer *>("clockTimer");
    QVERIFY(wifi && bluetooth && clock);
    status = { { true, true, 3 }, { true, false } };
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    if (zen) {
        QVERIFY(!wifi->isVisible() && !bluetooth->isVisible());
        QVERIFY(openSettings(host));
        qApp->applicationStateChanged(Qt::ApplicationActive);
        QVERIFY(!wifi->isVisible() && !bluetooth->isVisible());
        auto *leave = host.window()->findChild<QPushButton *>("settingsZenLeave");
        QVERIFY(leave && reader::ZenPage::setHoldInterval(leave, 10));
        QTest::mousePress(leave, Qt::LeftButton);
        QTRY_VERIFY(!leave->isVisible());
        QTest::mouseRelease(leave, Qt::LeftButton);
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsClose")));
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("settingsPanel")->isVisible());
        QTRY_VERIFY(!storage::readJson(paths.preferences()).value("zen_mode").toBool(true));
        QVERIFY(wifi->accessibleName().contains("3 of 4"));
        QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
        QTRY_VERIFY(wifi->isVisible() && bluetooth->isVisible());
        return;
    }
    QTRY_VERIFY(wifi->isVisible() && bluetooth->isVisible());
    QVERIFY(wifi->geometry().right() < bluetooth->x());
    QVERIFY(wifi->accessibleName().contains("3 of 4"));
    QCOMPARE(bluetooth->accessibleName(), strings::get("components.bluetooth_enabled"));
    QVERIFY(openSettings(host));
    QVERIFY(wifi->isVisible() && bluetooth->isVisible());
    status = { {}, { true, true } };
    now = now.addSecs(60);
    QVERIFY(QMetaObject::invokeMethod(clock, "timeout", Qt::DirectConnection));
    QVERIFY(!wifi->isVisible() && bluetooth->isVisible());
    QCOMPARE(bluetooth->accessibleName(), strings::get("components.bluetooth_connected"));
    status = { { true, false, -1 }, {} };
    qApp->applicationStateChanged(Qt::ApplicationActive);
    QVERIFY(wifi->isVisible() && !bluetooth->isVisible());
    QCOMPARE(wifi->accessibleName(), strings::get("components.wifi_disconnected"));
}

// Uses the real reading clock and Settings checklist to hide session text without stopping time collection.
void ReaderLifecycleTests::readingTimeStatsVisibility_data()
{
    QTest::addColumn<bool>("hidden");
    QTest::addColumn<QSize>("size");
    QTest::addColumn<QString>("mode");
    for (bool hidden : { false, true })
        for (const QSize size : { QSize(1072, 1448), QSize(720, 1600) })
            QTest::newRow(qPrintable(
                    QString("%1-%2").arg(hidden ? "hidden" : "visible").arg(size.width())))
                    << hidden << size << QString();
    QTest::newRow("today") << false << QSize(1072, 1448) << QString("today");
    QTest::newRow("off") << false << QSize(720, 1600) << QString("off");
}

void ReaderLifecycleTests::readingTimeStatsVisibility()
{
    const auto restoreQuiet = skipPaginationQuietPeriod();
    QFETCH(bool, hidden);
    QFETCH(QSize, size);
    QFETCH(QString, mode);
    const auto capture = qEnvironmentVariable("KOBALT_STATS_VISIBILITY_CAPTURE_DIR");
    // This case needs a real chapter count, with no substantial layout work.
    // The review captures retain their original book.
    QTemporaryDir bookDirectory;
    QString source = fixture();
    if (capture.isEmpty()) {
        QVERIFY(bookDirectory.isValid());
        QVERIFY(test::writeBook(bookDirectory.path(), "reading-clock.epub",
                                test::engineBook(false, 2, 1)));
        source = bookDirectory.filePath("reading-clock.epub");
    }
    const auto paths = testPaths();
    QJsonObject preferences{ { "disable_stats", hidden } };
    if (!mode.isEmpty())
        preferences["menu_reading_time"] = mode;
    QVERIFY(storage::writeJson(paths.preferences(), preferences));
    qint64 now = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.readingClock = [&] { return now; };
    host.utc = [&] { return QDateTime(QDate(2026, 6, 2), QTime(12, 0)).toMSecsSinceEpoch() + now; };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(source, size);
    QTRY_COMPARE(opened.count(), 1);
    Canvas canvas(host.window(), size);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QTRY_VERIFY(host.book()->readingActive());
    now += 12 * 60000;
    QVERIFY(clickAt(canvas, QPoint(size.width() / 2, size.height() / 2)));
    auto *message = host.window()->findChild<QLabel *>("menuSession");
    auto *clock = host.window()->findChild<QLabel *>("menuClock");
    auto *battery = host.window()->findChild<QWidget *>("menuBattery");
    auto *timer = host.window()->findChild<QTimer *>("clockTimer");
    QVERIFY(message && clock && battery && timer);
    const auto expected = [&](int today) {
        if (hidden || mode == "off")
            return QString();
        return mode == "today" ? strings::get("reader.today_minutes").arg(today)
                               : strings::get("reader.session_minutes").arg(12);
    };
    const auto check = [&] {
        return message->isVisible() == !expected(12).isEmpty() && message->text() == expected(12)
                && clock->isVisible() && battery->isVisible()
                && host.book()->sessionReadingMilliseconds() == 12 * 60000;
    };
    QTRY_VERIFY_WITH_TIMEOUT(!host.session()->paginationPending(), 30000);
    QVERIFY2(check(), "The settled menu must show reading time only when Stats is visible");
    if (!capture.isEmpty() && mode.isEmpty()) {
        QVERIFY(QDir().mkpath(capture));
        QCoreApplication::processEvents();
        QVERIFY(host.window()->grab().save(
                capture
                + QString("/%1-menu-stats-%2.png")
                          .arg(size.width() == 720 ? "phone" : "six-inch")
                          .arg(hidden ? "hidden" : "visible")));
    }
    const auto clockBounds = clock->geometry();
    const auto batteryBounds = battery->geometry();
    for (int pass = 0; pass < 2; ++pass) {
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSettings")));
        now += 5 * 60000;
        QCOMPARE(host.book()->sessionReadingMilliseconds(), qint64(12 * 60000));
        if (pass == 0) {
            host.window()->sleepReader();
            host.window()->sleepViewReady();
            now += 3 * 60000;
            host.window()->wakeReader();
            QTRY_VERIFY(host.book()->readingActive());
            QVERIFY(host.window()->findChild<QWidget *>("settingsPanel")->isVisible());
            now += 60000;
            QCOMPARE(host.book()->sessionReadingMilliseconds(), qint64(12 * 60000));
        }
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsSystem")));
        auto *features = host.window()->findChild<QPushButton *>("settingsDisabledFeatures");
        QVERIFY(features);
        for (int page = 0; !features->isVisible() && page < 10; ++page)
            QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsOptionsNext")));
        QVERIFY(click(canvas, features));
        auto *option =
                host.window()->findChild<QCheckBox *>("settingsDisableFeature_disable_stats");
        QVERIFY(option);
        QCOMPARE(option->isChecked(), hidden);
        QVERIFY(click(canvas, option));
        QVERIFY(click(canvas,
                      host.window()->findChild<QPushButton *>("settingsDisabledFeaturesDone")));
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("settingsDisabledFeaturesPopup"));
        auto *back = host.window()->findChild<QPushButton *>("settingsBack");
        if (back->isVisible())
            QVERIFY(click(canvas, back));
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsClose")));
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("settingsPanel")->isVisible());
        hidden = !hidden;
        QTRY_COMPARE(storage::readJson(paths.preferences()).value("disable_stats").toBool(),
                     hidden);
        QVERIFY(clickAt(canvas, QPoint(size.width() / 2, size.height() / 2)));
        QVERIFY2(
                check(),
                "Session message must follow Stats visibility without changing reading time or status icons");
        QCOMPARE(clock->geometry(), clockBounds);
        QCOMPARE(battery->geometry(), batteryBounds);
        now += 2 * 60000;
        // Timer updates and a later menu presentation must keep the same visibility.
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QVERIFY2(
                check(),
                "Session message must follow Stats visibility without changing reading time or status icons");
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("navigationChapters")));
        QVERIFY2(
                check(),
                "Session message must follow Stats visibility without changing reading time or status icons");
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("navigationChapters")));
        QVERIFY2(
                check(),
                "Session message must follow Stats visibility without changing reading time or status icons");
    }
    // Hiding the feature does not disable the active reading clock.
    QVERIFY(clickAt(canvas, QPoint(size.width() / 2, size.height() / 2)));
    QTRY_VERIFY(host.book()->readingActive());
    now += 60000;
    QCOMPARE(host.book()->sessionReadingMilliseconds(), qint64(13 * 60000));
    host.shutdown();
    QTRY_VERIFY(host.idle());
    if (mode == "today") {
        auto other = test::engineBook(false, 2, 1);
        other["OEBPS/book.opf"].replace("Native reader fixture", "Second book");
        QVERIFY(test::writeBook(bookDirectory.path(), "second.epub", other));
        source = bookDirectory.filePath("second.epub");
    }
    host.open(source, size);
    QTRY_COMPARE(opened.count(), 2);
    Canvas reopened(host.window(), size);
    reopened.resize(900, 900);
    reopened.show();
    QVERIFY(QTest::qWaitForWindowExposed(&reopened));
    QTRY_VERIFY(!host.session()->busy());
    QTRY_VERIFY(host.book()->readingActive());
    now += 12 * 60000;
    QVERIFY(clickAt(reopened, QPoint(size.width() / 2, size.height() / 2)));
    QTRY_VERIFY(host.window()->findChild<QWidget *>("readingMenuControlsTop")->isVisible());
    message = host.window()->findChild<QLabel *>("menuSession");
    QVERIFY(message);
    QTRY_VERIFY_WITH_TIMEOUT(!host.session()->paginationPending(), 30000);
    // Today combines the prior 13 minutes and the new session's 12 exactly once.
    QTRY_COMPARE(message->text(), expected(25));
    QCOMPARE(message->isVisible(), !expected(25).isEmpty());
    QCOMPARE(host.book()->sessionReadingMilliseconds(), qint64(12 * 60000));
    if (mode != "today")
        return;

    // Removing the first book's activity must also remove its 13 minutes from Today.
    const auto ready = [&](const char *name) {
        auto *widget = host.window()->findChild<QWidget *>(name);
        // The activity tabs stay disabled until their data has loaded.
        return widget && widget->isVisible() && widget->isEnabled();
    };
    for (const auto *name :
         { "navigationStats", "graphActivity", "activityWelcomeClose", "activityBooksTab",
           "activityBook2", "activityDeleteBook", "activityConfirmDelete" }) {
        QTRY_VERIFY2(ready(name), name);
        QVERIFY2(click(reopened, host.window()->findChild<QWidget *>(name)), name);
    }
    QTRY_VERIFY(ready("activityBooks"));
    QVERIFY(click(reopened, host.window()->findChild<QWidget *>("activityClose")));
    QVERIFY(click(reopened, host.window()->findChild<QWidget *>("navigationStats")));
    QTRY_COMPARE(message->text(), expected(12));
}

// Checks that reading-time text fits and centers in the status strip for each minute width and radio icon combination.
void ReaderLifecycleTests::readingTimeStatus_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("ppi");
    QTest::addColumn<qreal>("textScale");
    QTest::addColumn<QSize>("viewport");
    for (bool dark : { false, true })
        for (int ppi : { 300, 212 })
            for (qreal scale : { 1.0, 1.5 })
                for (QSize viewport : { QSize(1072, 1448), QSize(1448, 600) })
                    QTest::newRow(qPrintable(QString("%1-%2-%3-%4x%5")
                                                     .arg(dark ? "dark" : "light")
                                                     .arg(ppi)
                                                     .arg(scale)
                                                     .arg(viewport.width())
                                                     .arg(viewport.height())))
                            << dark << ppi << scale << viewport;
}

void ReaderLifecycleTests::readingTimeStatus()
{
    const auto restoreQuiet = skipPaginationQuietPeriod();
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    QFETCH(qreal, textScale);
    QFETCH(QSize, viewport);
    const int previousDensity = ui::density();
    const qreal previousTextScale = ui::textScale();
    const auto restore = qScopeGuard([&] {
        ui::setDensity(previousDensity);
        ui::setLargeText(previousTextScale);
    });
    ui::setDensity(ppi);
    ui::setLargeText(textScale);
    auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.preferences(), { { "dark_mode", dark } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    std::function<void(WifiStatus)> wifiChanged;
    std::function<void(BluetoothStatus)> bluetoothChanged;
    QString clockText = "09:00";
    int timeOfDay = 9 * 3600000;
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.clock = [&] { return clockText; };
        services.lifecycle.localDateTime = [&] { return testLocalTime(timeOfDay); };
        services.hardware.observeWifi = [&](QObject *, std::function<void(WifiStatus)> changed) {
            wifiChanged = changed;
            changed({ true, true, 4 });
        };
        services.hardware.observeBluetooth = [&](QObject *,
                                                 std::function<void(BluetoothStatus)> changed) {
            bluetoothChanged = changed;
            changed({ true, true });
        };
    };
    const QSize size(ui::px(viewport.width()), ui::px(viewport.height()));
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), size);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), size);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(clickAt(canvas, QPoint(size.width() / 2, size.height() / 2)));
    QTRY_VERIFY_WITH_TIMEOUT(!host.session()->paginationPending(), 30000);
    auto *session = host.window()->findChild<QLabel *>("menuSession");
    auto *clock = host.window()->findChild<QLabel *>("menuClock");
    auto *wifi = host.window()->findChild<QWidget *>("menuWifi");
    auto *bluetooth = host.window()->findChild<QWidget *>("menuBluetooth");
    auto *battery = host.window()->findChild<QWidget *>("menuBattery");
    QVERIFY(session && clock && wifi && bluetooth && battery);
    QCOMPARE(clock->width(), clock->sizeHint().width());
    const auto font = session->font();
    const auto batteryBounds = battery->geometry();
    const auto bluetoothBounds = bluetooth->geometry();
    const auto wifiBounds = wifi->geometry();
    for (int minutes : { 5, 15, 120 }) {
        // Use the production wording without waiting for a long reading session.
        session->setText(strings::get("reader.session_minutes").arg(minutes));
        session->show();
        for (int radios : { 3, 1, 2, 0, 3 }) {
            bluetoothChanged({ !(radios & 2), !(radios & 2) });
            wifiChanged({ bool(radios & 1), bool(radios & 1), 4 });
            bluetoothChanged({ bool(radios & 2), bool(radios & 2) });
            QTRY_VERIFY(session->isVisible());
            QCOMPARE(session->font(), font);
            QCOMPARE(battery->geometry(), batteryBounds);
            QWidget *right = wifi->isVisible() ? wifi
                    : bluetooth->isVisible()   ? bluetooth
                                               : battery;
            if (session->width() > 0) {
                QVERIFY(session->x() >= clock->geometry().right() + 1);
                QVERIFY(session->geometry().right() < right->x());
            }
            const int available = right->x() - clock->geometry().right() - 1
                    - 2 * int(ui::metrics::chrome::inset);
            if (session->sizeHint().width() <= available)
                QVERIFY2(session->width() >= session->sizeHint().width(),
                         qPrintable(session->text()));
            if (available >= 0) {
                const qreal midpoint = (clock->geometry().right() + 1 + right->x()) / 2.;
                QVERIFY(qAbs(QRectF(session->geometry()).center().x() - midpoint) <= .5);
            }
            if (radios == 3) {
                QCOMPARE(bluetooth->geometry(), bluetoothBounds);
                QCOMPARE(wifi->geometry(), wifiBounds);
            }
            const auto capture = qEnvironmentVariable("KOBALT_READING_TIME_CAPTURE_DIR");
            if (!capture.isEmpty()) {
                QVERIFY(QDir().mkpath(capture));
                QVERIFY(host.window()
                                ->grab(QRect(0, 0, size.width(), ui::textPx(60)))
                                .save(capture
                                      + QString("/reading-time-%1-%2-%3-%4-%5%6.png")
                                                .arg(dark ? "dark" : "light")
                                                .arg(ppi)
                                                .arg(textScale)
                                                .arg(minutes)
                                                .arg(radios)
                                                .arg(isShortHeight(size.height(), ppi) ? "-short"
                                                                                       : "")));
            }
        }
    }
    // Minute changes keep the same centering while the menu stays open.
    const auto sessionBounds = session->geometry();
    auto *timer = host.window()->findChild<QTimer *>("clockTimer");
    timeOfDay += 60000;
    QVERIFY(timer && QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QVERIFY(session->text().isEmpty());
    QVERIFY(!session->isVisible());
    QCOMPARE(session->geometry(), sessionBounds);
    clockText = "9:01";
    timeOfDay += 60000;
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QCOMPARE(clock->text(), clockText);
    QCOMPARE(clock->width(), clock->sizeHint().width());
    const int available =
            wifi->x() - clock->geometry().right() - 1 - 2 * int(ui::metrics::chrome::inset);
    if (available >= 0) {
        const qreal midpoint = (clock->geometry().right() + 1 + wifi->x()) / 2.;
        QVERIFY(qAbs(QRectF(session->geometry()).center().x() - midpoint) <= .5);
    }
}

void ReaderLifecycleTests::cursorArrowsReachReaderEditors()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [](ReaderHostServices &services) {
        services.hardware.pageButtonDirection = [](QKeyEvent *key) {
            if (key->key() == Qt::Key_Left)
                return -1;
            return key->key() == Qt::Key_Right ? 1 : 0;
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->setWindowFlags(Qt::Window);
    host.window()->setWindowModality(Qt::ApplicationModal);
    host.window()->show();
    QTRY_COMPARE(QApplication::activeModalWidget(), host.window());

    QLineEdit query(host.window());
    QTextEdit note(host.window());
    for (QWidget *editor : { static_cast<QWidget *>(&query), static_cast<QWidget *>(&note) }) {
        editor->show();
        editor->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), editor);
        QTest::keyClicks(editor, "abc");
        QTest::keyClick(editor, Qt::Key_Left);
        QTest::keyClick(editor, Qt::Key_Left);
        QTest::keyClick(editor, Qt::Key_Right);
        QTest::keyClicks(editor, "x");
        QCOMPARE(editor == &query ? query.text() : note.toPlainText(), QString("abxc"));
        editor->hide();
    }
}

void ReaderLifecycleTests::remoteKeyActivityRequiresActiveReading()
{
    int reports = 0;
    bool suspended = false;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.hardware.pageButtonDirection = [](QKeyEvent *event) {
            return event->key() == Qt::Key_Right ? 1 : 0;
        };
        services.lifecycle.suspended = [&] { return suspended; };
        services.hardware.remoteKeyActivity = [&](QObject *owner, QKeyEvent *event) {
            QCOMPARE(owner, static_cast<QObject *>(host.window()));
            QCOMPARE(event->type(), QEvent::KeyPress);
            ++reports;
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->setWindowFlags(Qt::Window);
    host.window()->setWindowModality(Qt::ApplicationModal);
    host.window()->show();
    QTRY_VERIFY(!host.session()->busy());
    QTRY_COMPARE(QApplication::activeModalWidget(), host.window());
    auto sendKey = [&](QEvent::Type type, int key, bool repeat = false) {
        QKeyEvent event(type, key, Qt::NoModifier, 106, 0, 0, {}, repeat);
        QCoreApplication::sendEvent(host.window(), &event);
    };
    const auto position = [&] { return host.session()->state().value("position").toString(); };
    const QString initial = position();
    QVERIFY(!initial.isEmpty());
    const bool nextChapter = host.session()->page() + 1 == host.session()->pages()
            && host.session()->continuesAfter();
    const int nextPage = nextChapter ? 0 : host.session()->nextPage();
    sendKey(QEvent::KeyPress, Qt::Key_Right);
    QCOMPARE(reports, 1);
    QTRY_VERIFY(!host.session()->busy() && position() != initial);
    QCOMPARE(host.session()->page(), nextPage);
    const auto turned = position();
    QVERIFY(!turned.isEmpty());
    sendKey(QEvent::KeyRelease, Qt::Key_Right);
    QCOMPARE(reports, 1);
    sendKey(QEvent::KeyPress, Qt::Key_Right, true);
    QCOMPARE(reports, 2);
    QVERIFY(!host.session()->busy());
    QCOMPARE(position(), turned);
    sendKey(QEvent::KeyPress, Qt::Key_A);
    QCOMPARE(reports, 2);
    suspended = true;
    sendKey(QEvent::KeyPress, Qt::Key_Right);
    QCOMPARE(reports, 2);
    suspended = false;
    host.window()->hide();
    sendKey(QEvent::KeyPress, Qt::Key_Right);
    QCOMPARE(reports, 2);
}

// Sleep preserves a page-turn prompt and cancels an exit prompt, including any late choice.
void ReaderLifecycleTests::finishChoiceSurvivesSleepAndRequiresActiveReader_data()
{
    QTest::addColumn<bool>("markFinished");
    QTest::addColumn<bool>("exitRequested");
    QTest::addColumn<bool>("suppress");
    QTest::addColumn<bool>("closeFirst");
    QTest::addColumn<bool>("neverAsk");
    QTest::newRow("never-ask") << false << true << false << false << true;
    QTest::newRow("suppress-still-reading") << false << false << true << false << false;
    QTest::newRow("suppress-mark-finished") << true << false << true << false << false;
    QTest::newRow("suppress-exit-still-reading") << false << true << true << false << false;
    QTest::newRow("suppress-exit-mark-finished") << true << true << true << false << false;
    QTest::newRow("still-reading") << false << false << false << false << false;
    QTest::newRow("mark-finished") << true << false << false << false << false;
    QTest::newRow("exit-still-reading") << false << true << false << false << false;
    QTest::newRow("exit-mark-finished") << true << true << false << false << false;
    QTest::newRow("exit-opens-prompt") << false << true << false << true << false;
    QTest::newRow("retired-exit-prompt") << true << true << true << true << false;
}

void ReaderLifecycleTests::finishChoiceSurvivesSleepAndRequiresActiveReader()
{
    QFETCH(bool, markFinished);
    QFETCH(bool, exitRequested);
    QFETCH(bool, suppress);
    QFETCH(bool, closeFirst);
    QFETCH(bool, neverAsk);
    QTemporaryDir root;
    QVERIFY(root.isValid());
    auto paths = testPaths();
    paths.directory = root.path();
    bool suspended = false;
    if (neverAsk)
        QVERIFY(storage::writeJson(paths.preferences(), { { "never_ask_to_finish", true } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&] { return suspended; };
    };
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
    QVERIFY(host.session()->goToFraction(1.0));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(!host.session()->continuesAfter());
    QCOMPARE(host.session()->nextPage(), host.session()->page());
    if (neverAsk) {
        const auto position = host.session()->state().value("position");
        host.window()->pageButton(1);
        QVERIFY(!host.window()->findChild<QWidget *>("finishBook"));
        QVERIFY(!host.window()->close());
        QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
        QCOMPARE(host.progress->current.status, 1);
        const auto saved = storage::readBookState(paths, identity).object;
        QCOMPARE(saved.value("position"), position);
        QVERIFY(!saved.value("suppress_finish_prompt").toBool());
        QVERIFY(saved.value("finished_position").toString().isEmpty());
        return;
    }
    if (closeFirst)
        QVERIFY(!host.window()->close());
    else
        host.window()->pageButton(1);
    QPointer<QWidget> dialog;
    QTRY_VERIFY((dialog = host.window()->findChild<QWidget *>("finishBook"))
                && dialog->isVisible());
    // Losing the process while the prompt is open must leave the current
    // passage on disk, without answering the question for the reader.
    const auto saved = storage::readBookState(paths, identity).object;
    QCOMPARE(saved.value("position"), host.session()->state().value("position"));
    QVERIFY(!storage::profileHasUnsyncedWrites());
    QVERIFY(saved.value("finished_position").toString().isEmpty());
    QVERIFY(!saved.value("suppress_finish_prompt").toBool());
    QCOMPARE(host.progress->writes, 0);
    auto *choice = dialog->findChild<QPushButton *>(markFinished ? "markFinished" : "stillReading");
    QVERIFY(choice);
    auto *suppression = dialog->findChild<QCheckBox *>("suppressFinishPrompt");
    QVERIFY(suppression);
    suppression->setChecked(suppress);
    if (exitRequested) {
        // Home can request close while a choice is already open.
        // Repeated close requests must keep that choice unresolved.
        QVERIFY(!host.window()->close());
        QVERIFY(!host.window()->close());
        QVERIFY(dialog && dialog->isVisible());
        QVERIFY(!host.idle());
        QCOMPARE(host.progress->current.status, 1);
    }
    suspended = true;
    choice->click();
    QVERIFY(dialog && dialog->isVisible());
    QCOMPARE(host.progress->current.status, 1);
    suspended = false;
    host.window()->sleepReader();
    QVERIFY(!dialog || dialog->isHidden());
    host.window()->sleepViewReady();
    host.window()->wakeReader();
    if (closeFirst && markFinished) {
        // Keep the retired prompt alive across the asynchronous checkpoint.
        QVERIFY(dialog && dialog->isHidden());
        QCoreApplication::removePostedEvents(dialog.data(), QEvent::DeferredDelete);
        QVERIFY(!host.window()->close());
        const auto visibleChoice = [&]() -> QPushButton * {
            for (auto *button : host.window()->findChildren<QPushButton *>("stillReading"))
                if (button->isVisible())
                    return button;
            return nullptr;
        };
        QPointer<QPushButton> replacement;
        QTRY_VERIFY((replacement = visibleChoice()) && replacement->isEnabled());
        QVERIFY(dialog && dialog->isHidden() && choice->isEnabled());
        choice->click();
        QVERIFY(replacement && replacement->isVisible());
        QVERIFY(!host.book()->finishedHere());
        QVERIFY(host.book()->offerFinish());
        replacement->click();
        QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
        QCOMPARE(host.progress->current.status, 1);
        return;
    }
    if (closeFirst) {
        QTRY_VERIFY(host.window()->readyForPresentation());
        // Hybrid can still be counting whole-book pages when the reader wakes.
        const int lastPage = host.session()->page();
        QVERIFY(lastPage > 0);
        host.window()->pageButton(-1);
        QTRY_VERIFY(!host.session()->busy() && host.session()->page() == lastPage - 1);
        QVERIFY(!dialog || !dialog->isVisible());
        return;
    }
    QTRY_VERIFY(dialog && dialog->isVisible());
    choice->click();
    if (markFinished)
        QVERIFY(host.window()->closingTiming().started.isValid());
    QTRY_VERIFY(!dialog);
    if (markFinished) {
        QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
        QCOMPARE(host.progress->current.status, markFinished ? 2 : 1);
    } else {
        QVERIFY(!host.idle());
        QCOMPARE(host.progress->current.status, 1);
        test::skipPageTurnWindow();
        host.window()->pageButton(1);
        if (suppress) {
            QTest::qWait(100);
            QVERIFY(!host.window()->findChild<QWidget *>("finishBook"));
        } else {
            QTRY_VERIFY((dialog = host.window()->findChild<QWidget *>("finishBook"))
                        && dialog->isVisible());
        }
    }
}

// Check the saved passage after an interrupted exit, then check that the
// per-book choice survives another restart without affecting other books.
void ReaderLifecycleTests::finishPromptPersistence()
{
    // A fresh process must restore the choice without any prior Reader state.
    const auto inherited = qEnvironmentVariable("KOBALT_TEST_FINISH_PROFILE");
    QTemporaryDir root;
    QVERIFY(root.isValid());
    auto paths = testPaths();
    paths.directory = inherited.isEmpty() ? root.path() : inherited;
    const auto bookPath =
            inherited.isEmpty() ? textBook : qEnvironmentVariable("KOBALT_TEST_FINISH_BOOK");
    const auto identity = QUrl::fromLocalFile(QFileInfo(bookPath).absoluteFilePath()).toString();
    const auto interrupt = qEnvironmentVariableIsSet("KOBALT_TEST_INTERRUPT_FINISH");
    const QByteArray marker("KOBALT_FINISH_POSITION ");
    QByteArray position;
    const auto runChild = [&](bool stopAtPrompt) {
        QProcess child;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("KOBALT_TEST_FINISH_PROFILE", paths.directory);
        environment.insert("KOBALT_TEST_FINISH_BOOK", bookPath);
        if (stopAtPrompt)
            environment.insert("KOBALT_TEST_INTERRUPT_FINISH", "1");
        environment.insert("TMPDIR", root.path());
        child.setProcessEnvironment(environment);
        child.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        child.start(QCoreApplication::applicationFilePath(), { "finishPromptPersistence" });
        QVERIFY(child.waitForFinished(60000));
        const auto output = child.readAll();
        QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
                 output.constData());
        if (stopAtPrompt) {
            for (const auto &line : output.split('\n'))
                if (line.startsWith(marker))
                    position = line.mid(marker.size());
            QVERIFY2(!position.isEmpty(), output.constData());
        }
    };
    if (inherited.isEmpty()) {
        runChild(true);
        if (QTest::currentTestFailed())
            return;
        const auto recovered = storage::readBookState(paths, identity).object;
        QCOMPARE(recovered.value("position").toString().toUtf8(), position);
        QVERIFY(recovered.value("finished_position").toString().isEmpty());
        QVERIFY(!recovered.value("suppress_finish_prompt").toBool());
    }
    if (inherited.isEmpty() || interrupt) {
        ReaderFixture host(paths, testFonts, testPlaceholder);
        CloseHost cleanup{ host };
        QSignalSpy opened(&host, &ReaderFixture::opened);
        host.open(bookPath, nativeSize);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        Canvas canvas(host.window(), nativeSize);
        canvas.resize(900, 900);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QTRY_VERIFY(!host.session()->busy());
        if (!interrupt)
            QCOMPARE(host.session()->state().value("position").toString().toUtf8(), position);
        QVERIFY(host.session()->goToFraction(1.0));
        QTRY_VERIFY(!host.session()->busy());
        if (interrupt) {
            // Save a later passage first, then move back before closing.
            host.window()->checkpoint();
            const auto later = host.session()->state().value("position");
            QCOMPARE(storage::readBookState(paths, identity).object.value("position"), later);
            host.window()->pageButton(-1);
            QTRY_VERIFY(!host.session()->busy()
                        && host.session()->state().value("position") != later);
            QVERIFY(!host.window()->close());
            QPointer<QWidget> prompt;
            QTRY_VERIFY(host.window()
                        && (prompt = host.window()->findChild<QWidget *>("finishBook"))
                        && prompt->isVisible());
            const auto current = host.session()->state().value("position").toString();
            QTextStream(stdout) << '\n' << marker << current << Qt::endl;
            std::_Exit(0);
        }
        host.window()->pageButton(1);
        QPointer<QWidget> dialog;
        QTRY_VERIFY((dialog = host.window()->findChild<QWidget *>("finishBook"))
                    && dialog->isVisible());
        auto *option = dialog->findChild<QCheckBox *>("suppressFinishPrompt");
        QVERIFY(option);
        option->click();
        dialog->findChild<QPushButton *>("stillReading")->click();
        QTRY_VERIFY(!dialog);
        QVERIFY(!host.window()->close());
        QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
    }
    const auto saved = storage::readBookState(paths, identity).object;
    QVERIFY(saved.value("suppress_finish_prompt").toBool());
    QVERIFY(!saved.value("position").toString().isEmpty());
    {
        ReaderFixture host(paths, testFonts, testPlaceholder);
        CloseHost cleanup{ host };
        QSignalSpy opened(&host, &ReaderFixture::opened);
        host.open(bookPath, nativeSize);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        Canvas canvas(host.window(), nativeSize);
        canvas.resize(900, 900);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QTRY_VERIFY(!host.session()->busy());
        QVERIFY(host.session()->goToFraction(1.0));
        QTRY_VERIFY(!host.session()->busy());
        host.window()->pageButton(1);
        QTest::qWait(100);
        QVERIFY(!host.window()->findChild<QWidget *>("finishBook"));
        QVERIFY(!host.window()->close());
        QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
        const auto otherBook = root.path() + "/other.epub";
        QVERIFY(QFile::copy(bookPath, otherBook));
        host.open(otherBook, nativeSize);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
        Canvas otherCanvas(host.window(), nativeSize);
        otherCanvas.resize(900, 900);
        otherCanvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&otherCanvas));
        QTRY_VERIFY(!host.session()->busy());
        QVERIFY(host.session()->goToFraction(1.0));
        QTRY_VERIFY(!host.session()->busy());
        host.window()->pageButton(1);
        QTRY_VERIFY(host.window()->findChild<QWidget *>("finishBook"));
        host.window()->findChild<QPushButton *>("markFinished")->click();
        QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 10000);
    }
    storage::closeProfile();
    if (inherited.isEmpty())
        runChild(false);
}
