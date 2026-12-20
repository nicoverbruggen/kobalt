#include "suite.h"
#include "fixture.h"

using namespace lifecycle;

#ifndef KOBALT_NO_SENSORS
// A return turn received during reflow must reach the reader and release input.
void ReaderLifecycleTests::rotationRoundTripKeepsReadingResponsive_data()
{
    QTest::addColumn<bool>("columns");
    QTest::newRow("one-column") << false;
    QTest::newRow("two-columns") << true;
}

void ReaderLifecycleTests::rotationRoundTripKeepsReadingResponsive()
{
    QFETCH(bool, columns);
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(
            paths.preferences(),
            { { "auto_rotate", true }, { "two_columns_landscape", columns } }));
    test::Factory factory;
    test::SensorRegistration registration("kobalt-round-trip", &factory);
    QOrientationSensor sensor;
    sensor.setIdentifier("kobalt-round-trip");
    QVERIFY(sensor.start());
    factory.backend->sample(QOrientationReading::TopUp);
    QPointer<ReaderWindow> window;
    auto shown = Qt::PortraitOrientation;
    ReaderOrientation rotation(&sensor, [&](Qt::ScreenOrientation value) {
        shown = value;
        const bool landscape =
                value == Qt::LandscapeOrientation || value == Qt::InvertedLandscapeOrientation;
        if (window)
            window->resize(landscape ? nativeSize.transposed() : nativeSize);
    });
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.rotation = &rotation;
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    window = host.window();
    window->show();
    QTRY_VERIFY(window->readyForPresentation());
    const auto position = host.session()->state().value("position");
    auto *page = static_cast<ReadingPage *>(window->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    for (auto outward : { QOrientationReading::LeftUp, QOrientationReading::RightUp }) {
        const auto release = std::make_shared<QSemaphore>();
        qt::invoke(engineWorker(), [release] { release->acquire(); }, Qt::QueuedConnection);
        bool held = true;
        const auto unblock = qScopeGuard([&] {
            if (held)
                release->release();
        });
        const auto before = page->snapshot();
        auto *timer = window->findChild<QTimer *>("rotationPlaceholderTimer");
        QVERIFY(timer);
        factory.backend->sample(outward);
        QTRY_VERIFY(host.session()->busy());
        QVERIFY(timer->isActive());
        QCOMPARE(timer->interval(), 1000);
        QCOMPARE(shown, Qt::PortraitOrientation);
        QVERIFY(!page->viewportTransition());
        QCOMPARE(page->snapshot(), before);
        window->pageButton(1);
        QTest::mouseClick(page, Qt::LeftButton, Qt::NoModifier, page->rect().center());
        auto *controls = window->findChild<QWidget *>("readingMenuControlsTop");
        QVERIFY(controls && !controls->isVisible());
        if (outward == QOrientationReading::LeftUp) {
            QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
            QCOMPARE(shown, Qt::LandscapeOrientation);
            QVERIFY(page->viewportTransition());
        }
        factory.backend->sample(QOrientationReading::TopUp);
        auto *debounce = rotation.findChild<QTimer *>("orientationDebounce");
        QVERIFY(debounce);
        QTRY_VERIFY(!debounce->isActive());
        QCOMPARE(shown,
                 outward == QOrientationReading::LeftUp ? Qt::LandscapeOrientation
                                                        : Qt::PortraitOrientation);
        held = false;
        release->release();
        QTRY_VERIFY(shown == Qt::PortraitOrientation && !host.session()->busy());
        QTRY_VERIFY(window->readyForPresentation());
        QVERIFY(!timer->isActive());
        QVERIFY(!page->viewportTransition());
        QCOMPARE(host.session()->state().value("position"), position);
    }
    const auto currentPage = host.session()->page();
    test::skipPageTurnWindow();
    window->pageButton(1);
    QTRY_VERIFY(host.session()->page() > currentPage);
    QTRY_VERIFY(window->readyForPresentation());
}

// Settings holds rotation, then applies the last permitted sample without another movement.
void ReaderLifecycleTests::settingsOrientationHandoff_data()
{
    QTest::addColumn<bool>("automatic");
    QTest::addColumn<int>("initial");
    QTest::addColumn<int>("sample");
    QTest::addColumn<int>("expected");
    QTest::newRow("auto-landscape")
            << true << int(Qt::PortraitOrientation) << int(QOrientationReading::LeftUp)
            << int(Qt::LandscapeOrientation);
    QTest::newRow("auto-portrait")
            << true << int(Qt::LandscapeOrientation) << int(QOrientationReading::TopUp)
            << int(Qt::PortraitOrientation);
    QTest::newRow("portrait-lock")
            << false << int(Qt::PortraitOrientation) << int(QOrientationReading::LeftUp)
            << int(Qt::PortraitOrientation);
    QTest::newRow("landscape-lock")
            << false << int(Qt::LandscapeOrientation) << int(QOrientationReading::TopUp)
            << int(Qt::LandscapeOrientation);
    QTest::newRow("inverted-landscape-lock")
            << false << int(Qt::LandscapeOrientation) << int(QOrientationReading::RightUp)
            << int(Qt::InvertedLandscapeOrientation);
}

void ReaderLifecycleTests::settingsOrientationHandoff()
{
    QFETCH(bool, automatic);
    QFETCH(int, initial);
    QFETCH(int, sample);
    QFETCH(int, expected);
    QVERIFY(storage::writeJson(testPaths().preferences(),
                               { { "auto_rotate", automatic }, { "orientation", initial } }));
    test::Factory factory;
    test::SensorRegistration registration("kobalt-settings-test", &factory);
    QOrientationSensor sensor;
    sensor.setIdentifier("kobalt-settings-test");
    QVERIFY(sensor.start());
    factory.backend->sample(initial == int(Qt::LandscapeOrientation) ? QOrientationReading::LeftUp
                                                                     : QOrientationReading::TopUp);
    auto shown = Qt::ScreenOrientation(initial);
    ReaderOrientation rotation(&sensor, [&](Qt::ScreenOrientation value) { shown = value; });
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    host.rotation = &rotation;
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    rotation.start(Qt::PortraitOrientation);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSettings")));
    auto *panel = host.window()->findChild<QWidget *>("settingsPanel");
    QTRY_VERIFY(panel->isVisible());
    factory.backend->sample(QOrientationReading::Orientation(sample));
    auto *debounce = rotation.findChild<QTimer *>("orientationDebounce");
    QVERIFY(debounce);
    QTRY_VERIFY(!debounce->isActive());
    QCOMPARE(shown, Qt::ScreenOrientation(initial));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsClose")));
    QTRY_VERIFY(!panel->isVisible() && !host.session()->busy());
    QVERIFY(!host.window()->findChild<QWidget *>("readingMenuControlsTop")->isVisible());
    QTRY_COMPARE(shown, Qt::ScreenOrientation(expected));
}

void ReaderLifecycleTests::exactRotationLock()
{
    test::Factory factory;
    test::SensorRegistration registration("kobalt-lock-test", &factory);
    QOrientationSensor sensor;
    sensor.setIdentifier("kobalt-lock-test");
    QVERIFY(sensor.start());
    factory.backend->sample(QOrientationReading::TopDown);
    auto shown = Qt::PortraitOrientation;
    ReaderOrientation rotation(&sensor, [&](Qt::ScreenOrientation value) { shown = value; });
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    host.rotation = &rotation;
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    rotation.start(Qt::PortraitOrientation);
    QCOMPARE(shown, Qt::InvertedPortraitOrientation);
    QJsonObject presentation;
    initializeDiagnostics(testPaths().directory + "/diagnostics", false);
    pauseDiagnostics(false);
    const auto restore = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == QLatin1String("reader-orientation-show"))
            presentation = event;
    });
    auto *window = host.window();
    Canvas canvas(window, nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(window->readyForPresentation());
    QCOMPARE(presentation.value("orientation").toInt(), int(Qt::PortraitOrientation));
    QCOMPARE(presentation.value("shown_orientation").toInt(),
             int(shownOrientation(QGuiApplication::primaryScreen())));
    QCOMPARE(presentation.value("width").toInt(), window->width());
    QCOMPARE(presentation.value("height").toInt(), window->height());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QVERIFY(click(canvas, window->findChild<QPushButton *>("navigationLayout")));
    auto *portrait = window->findChild<QPushButton *>("orientation1");
    auto *landscape = window->findChild<QPushButton *>("orientation2");
    auto *both = window->findChild<QPushButton *>("autoRotate");
    QTRY_VERIFY(portrait && portrait->isVisible() && portrait->isChecked());
    QVERIFY(landscape && landscape->isVisible());
    QVERIFY(both && both->isVisible());
    auto *lock = window->findChild<QPushButton *>("lockRotation");
    QVERIFY(lock && lock->isVisible() && !lock->isChecked());
    const auto capture = qEnvironmentVariable("KOBALT_TEST_ROTATION_CAPTURE");
    if (!capture.isEmpty())
        QVERIFY(window->grab().save(capture + "/rotation-controls.png"));
    const int lockRight = lock->mapTo(window, lock->rect().topRight()).x();
    const int portraitLeft = portrait->mapTo(window, QPoint()).x();
    QVERIFY2(lockRight + 1 < portraitLeft,
             qPrintable(QString("Lock ends at %1 and Portrait starts at %2, lock width %3")
                                .arg(lockRight)
                                .arg(portraitLeft)
                                .arg(lock->width())));
    QVERIFY(!lock->icon().isNull());
    const auto unlockedIcon = lock->icon().pixmap(lock->iconSize()).toImage();

    auto *debounce = rotation.findChild<QTimer *>("orientationDebounce");
    QVERIFY(debounce);
    factory.backend->sample(QOrientationReading::TopUp);
    QVERIFY(debounce->isActive());
    QVERIFY(click(canvas, lock));
    QVERIFY(lock->isChecked() && portrait->isChecked() && !both->isChecked());
    QVERIFY(lock->isEnabled() && !portrait->isEnabled() && !landscape->isEnabled()
            && !both->isEnabled());
    QVERIFY(lock->icon().pixmap(lock->iconSize()).toImage() != unlockedIcon);
    QCOMPARE(shown, Qt::InvertedPortraitOrientation);
    QVERIFY(!debounce->isActive());
    if (!capture.isEmpty())
        QVERIFY(window->grab().save(capture + "/rotation-locked.png"));
    factory.backend->sample(QOrientationReading::LeftUp);
    factory.backend->sample(QOrientationReading::TopUp);
    QVERIFY(!debounce->isActive());
    QCOMPARE(shown, Qt::InvertedPortraitOrientation);

    QVERIFY(click(canvas, window->findChild<QPushButton *>("navigationLayout")));
    QTRY_VERIFY(!lock->isVisible());
    QTRY_VERIFY(!window->pendingStorageSave());
    const auto savedRotation = storage::readJson(testPaths().preferences());
    QCOMPARE(savedRotation.value("locked_orientation").toInt(),
             int(Qt::InvertedPortraitOrientation));
    QCOMPARE(savedRotation.value("orientation").toInt(), int(Qt::PortraitOrientation));
    QVERIFY(!savedRotation.value("auto_rotate").toBool());

    QVERIFY(click(canvas, window->findChild<QPushButton *>("navigationLayout")));
    QTRY_VERIFY(lock->isVisible() && lock->isChecked() && portrait->isChecked());
    QVERIFY(click(canvas, lock));
    QVERIFY(!lock->isChecked() && portrait->isChecked() && both->isEnabled());
    QVERIFY(click(canvas, both));
    factory.backend->sample(QOrientationReading::LeftUp);
    QVERIFY(debounce->isActive());
    QVERIFY(click(canvas, lock));
    QVERIFY(both->isChecked() && lock->isChecked() && !both->isEnabled());
    if (!capture.isEmpty())
        QVERIFY(window->grab().save(capture + "/rotation-both-locked.png"));
    factory.backend->sample(QOrientationReading::TopUp);
    QVERIFY(!debounce->isActive());
    QCOMPARE(shown, Qt::InvertedPortraitOrientation);

    factory.backend->sample(QOrientationReading::LeftUp);
    QVERIFY(click(canvas, lock));
    QVERIFY(both->isChecked() && !lock->isChecked() && both->isEnabled());
    QCOMPARE(lock->icon().pixmap(lock->iconSize()).toImage(), unlockedIcon);
    QVERIFY(debounce->isActive());
    QVERIFY(click(canvas, window->findChild<QPushButton *>("navigationLayout")));
    QTRY_VERIFY(!lock->isVisible());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QTRY_COMPARE(shown, Qt::LandscapeOrientation);
    QTRY_VERIFY(!window->pendingStorageSave());
    const auto unlocked = storage::readJson(testPaths().preferences());
    QCOMPARE(unlocked.value("locked_orientation").toInt(-1), int(Qt::PrimaryOrientation));
    QVERIFY(unlocked.value("auto_rotate").toBool());
}

void ReaderLifecycleTests::sleepRequestFreezesOrientationBeforeHandoff_data()
{
    QTest::addColumn<bool>("handoff");
    QTest::addColumn<bool>("embedded");
    QTest::newRow("completed-sleep") << true << false;
    QTest::newRow("wake-before-handoff") << false << false;
    QTest::newRow("nickel-stack") << true << true;
}

void ReaderLifecycleTests::sleepRequestFreezesOrientationBeforeHandoff()
{
    QFETCH(bool, handoff);
    QFETCH(bool, embedded);
    test::Factory factory;
    test::SensorRegistration registration("kobalt-sleep-test", &factory);
    QOrientationSensor sensor;
    sensor.setIdentifier("kobalt-sleep-test");
    QVERIFY(sensor.start());
    factory.backend->sample(QOrientationReading::TopUp);
    auto shown = Qt::PortraitOrientation;
    ReaderOrientation rotation(&sensor, [&](Qt::ScreenOrientation value) { shown = value; });
    QStackedWidget stack;
    QWidget bookPage, sleepPage;
    if (embedded) {
        stack.addWidget(&bookPage);
        stack.addWidget(&sleepPage);
        stack.resize(nativeSize);
        stack.show();
    }
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    host.rotation = &rotation;
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    if (embedded)
        host.window()->setParent(&bookPage);
    rotation.start(Qt::PortraitOrientation);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    // A new angle arms the 250 ms debounce. The sleep request cancels it,
    // and a sample while asleep does not arm it again, so no turn can
    // follow. Check the timer instead of waiting past its interval.
    auto *debounce = rotation.findChild<QTimer *>("orientationDebounce");
    QVERIFY(debounce && debounce->isSingleShot());
    factory.backend->sample(QOrientationReading::TopDown);
    QVERIFY(debounce->isActive());
    QCOMPARE(debounce->interval(), 250);
    host.window()->sleepReader();
    QVERIFY(host.window()->isVisible());
    QVERIFY(!debounce->isActive());
    QCoreApplication::processEvents();
    QCOMPARE(shown, Qt::PortraitOrientation);
    factory.backend->sample(QOrientationReading::TopDown);
    QVERIFY(!debounce->isActive());
    QCoreApplication::processEvents();
    QCOMPARE(shown, Qt::PortraitOrientation);
    if (handoff) {
        // Nickel can switch the parent page before Kobalt hands off the view.
        if (embedded)
            stack.setCurrentWidget(&sleepPage);
        host.window()->sleepViewReady();
        factory.backend->sample(QOrientationReading::TopDown);
        QCOMPARE(sensor.reading()->orientation(), QOrientationReading::TopUp);
    }
    if (embedded) {
        host.window()->prepareWake();
        stack.setCurrentWidget(&bookPage);
    }
    host.window()->wakeReader();
    QTRY_VERIFY(host.window()->readyForPresentation());
    factory.backend->sample(QOrientationReading::TopDown);
    QTRY_COMPARE(shown, Qt::InvertedPortraitOrientation);
}

void ReaderLifecycleTests::closePublishesHeldOrientationBeforeBackgroundPaint()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    test::Factory factory;
    test::SensorRegistration registration("kobalt-close-test", &factory);
    QOrientationSensor sensor;
    sensor.setIdentifier("kobalt-close-test");
    QVERIFY(sensor.start());
    factory.backend->sample(QOrientationReading::TopUp);
    auto shown = Qt::PortraitOrientation;
    int notifications = 0;
    QObject::connect(&sensor, &QSensor::readingChanged, [&] {
        ++notifications;
        if (sensor.reading()->orientation() == QOrientationReading::TopDown) {
            shown = Qt::InvertedPortraitOrientation;
        }
    });
    ReaderOrientation rotation(&sensor, [&](Qt::ScreenOrientation value) { shown = value; });
    QList<Qt::ScreenOrientation> painted;
    ReaderFixture host(storage::Paths{ directory.path() }, testFonts, testPlaceholder);
    host.rotation = &rotation;
    host.configureServices = [&](ReaderHostServices &services) {
        services.display.presentation = [&](QWidget *) {
            auto presentation = std::make_unique<test::HostPresentation>();
            presentation->repaint = [&] { painted.append(shown); };
            return presentation;
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    rotation.start(Qt::PortraitOrientation);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    factory.backend->sample(QOrientationReading::TopDown);
    QTRY_COMPARE(shown, Qt::InvertedPortraitOrientation);
    QCOMPARE(notifications, 0);
    host.window()->close();
    QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 30000);
    QCOMPARE(notifications, 1);
    QVERIFY(!painted.isEmpty());
    QCOMPARE(painted.first(), Qt::InvertedPortraitOrientation);
}

#endif

void ReaderLifecycleTests::closeRestoresOrientationBeforeBackgroundPaint()
{
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.preferences(),
                               { { "orientation", int(Qt::LandscapeOrientation) } }));
    auto shown = Qt::PortraitOrientation;
    QPointer<ReaderWindow> window;
    ReaderOrientation rotation(nullptr, [&](Qt::ScreenOrientation value) {
        shown = value;
        if (window)
            window->resize(value == Qt::LandscapeOrientation ? nativeSize.transposed()
                                                             : nativeSize);
    });
    QList<Qt::ScreenOrientation> painted;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    host.rotation = &rotation;
    host.configureServices = [&](ReaderHostServices &services) {
        services.display.presentation = [&](QWidget *) {
            auto presentation = std::make_unique<test::HostPresentation>();
            presentation->repaint = [&] {
                painted.append(shown);
                QCOMPARE(window->size(), nativeSize);
                auto *page =
                        static_cast<ReadingPage *>(window->findChild<QWidget *>("readingPage"));
                QVERIFY(page);
                QVERIFY(!page->viewportTransition());
                const auto frame = window->grab().toImage().convertToFormat(QImage::Format_RGB32);
                QImage paper(frame.size(), frame.format());
                paper.fill(window->palette().color(QPalette::Window).rgb());
                QCOMPARE(frame, paper);
            };
            return presentation;
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize.transposed());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    window = host.window();
    rotation.start(Qt::PortraitOrientation);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    QCOMPARE(shown, Qt::LandscapeOrientation);
    host.window()->close();
    QTRY_VERIFY_WITH_TIMEOUT(host.idle(), 30000);
    QVERIFY(!painted.isEmpty());
    QCOMPARE(painted.first(), Qt::PortraitOrientation);
    QVERIFY(storage::writeJson(paths.preferences(), {}));
}

void ReaderLifecycleTests::rotationOwnership()
{
    QList<int> calls;
    {
        ReaderOrientation orientation(
                nullptr, [&](Qt::ScreenOrientation value) { calls.append(int(value)); },
                [&](bool owned) { calls.append(owned ? -1 : -2); });
        orientation.configure(QJsonObject{ { "orientation", int(Qt::LandscapeOrientation) } });
        QVERIFY(calls.isEmpty());
        orientation.start(Qt::PortraitOrientation);
        QCOMPARE(calls, QList<int>({ -1, int(Qt::LandscapeOrientation) }));
        orientation.start(Qt::PortraitOrientation);
        QCOMPARE(calls.size(), 2);
        orientation.stop();
        QCOMPARE(calls,
                 QList<int>(
                         { -1, int(Qt::LandscapeOrientation), int(Qt::PortraitOrientation), -2 }));
        orientation.stop();
        QCOMPARE(calls.size(), 4);
        orientation.start(Qt::PortraitOrientation);
    }
    QCOMPARE(calls.mid(4),
             QList<int>({ -1, int(Qt::LandscapeOrientation), int(Qt::PortraitOrientation), -2 }));
}
