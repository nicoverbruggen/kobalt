#include "suite.h"
#include "fixture.h"
#include "render/sleep_paint.h"
#include <QPainter>

using namespace lifecycle;

// Today includes every reading session completed while this reader stays open.
void ReaderLifecycleTests::sleepWidgetsKeepTimeAcrossSessionTimeout()
{
    const auto paths = testPaths();
    const QJsonObject preferences{ { sleep::designKey, "widgets" },
                                   { sessionTimeout::preferenceKey, 15 } };
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    qint64 utc = 100000;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.utc = [&] { return utc; };
    auto state = std::make_shared<test::SleepPresentationState>();
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    QTRY_VERIFY(host.book()->readingMilliseconds() >= 250);
    host.book()->sleepReading(preferences);
    const auto earlier = host.book()->readingMilliseconds();
    utc += 16 * 60000;
    host.book()->observeReading();
    QVERIFY(host.book()->sessionReadingMilliseconds() < earlier);
    const auto snapshot = host.window()->powerScreenSnapshot();
    QVERIFY(!snapshot.image.isNull());
    QVERIFY2(snapshot.details.todayMilliseconds >= earlier,
             "Today dropped the completed session after the sleep timeout");
}

void ReaderLifecycleTests::sleepWidgetsUseSavedDay()
{
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(paths.preferences(), { { sleep::designKey, "widgets" } }));
    qint64 utc = QDateTime(QDate(2026, 11, 10), QTime(9, 0)).toMSecsSinceEpoch();
    {
        ReadingHistory previous(paths.directory, "other-book", {}, {}, "Other", "Author",
                                [&] { return utc; });
        previous.start(0, "start");
        utc += 8 * 60000;
        previous.stop(8 * 60000, "end");
        QVERIFY(previous.save());
    }
    qint64 active = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.utc = [&] { return utc; };
    host.readingClock = [&] { return active; };
    auto state = std::make_shared<test::SleepPresentationState>();
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.book()->readingActive());
    QTRY_COMPARE(host.window()->powerScreenSnapshot().details.todayMilliseconds, qint64(8 * 60000));
    utc += 2 * 60000;
    active += 2 * 60000;
    host.window()->checkpoint();
    QCOMPARE(host.window()->powerScreenSnapshot().details.todayMilliseconds, qint64(10 * 60000));
    host.shutdown();
    QTRY_VERIFY(host.idle());
    host.open(textBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    host.window()->show();
    QTRY_VERIFY(host.book()->readingActive());
    QTRY_COMPARE(host.window()->powerScreenSnapshot().details.todayMilliseconds,
                 qint64(10 * 60000));
}

void ReaderLifecycleTests::sleepWidgetsUseLocalDay_data()
{
    QTest::addColumn<int>("timeout");
    QTest::newRow("short-sleep") << 15;
    QTest::newRow("expired-session") << 15;
    QTest::newRow("never-reset-session") << 0;
}

void ReaderLifecycleTests::sleepWidgetsUseLocalDay()
{
    QFETCH(int, timeout);
    const auto paths = testPaths();
    const QJsonObject preferences{ { sleep::designKey, "widgets" },
                                   { sessionTimeout::preferenceKey, timeout } };
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    const QDate date(2026, 11, 10);
    qint64 utc = QDateTime(date, QTime(23, 50)).toMSecsSinceEpoch();
    qint64 active = 0;
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.utc = [&] { return utc; };
    host.readingClock = [&] { return active; };
    auto state = std::make_shared<test::SleepPresentationState>();
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    QTRY_VERIFY(host.book()->readingActive());
    utc += 15 * 60000;
    active += 15 * 60000;
    auto shot = host.window()->powerScreenSnapshot();
    QCOMPARE(shot.details.todayMilliseconds, qint64(5 * 60000));
    // A completed checkpoint must not be added to this opening twice.
    host.book()->checkpointReadingHistory();
    shot = host.window()->powerScreenSnapshot();
    QCOMPARE(shot.details.todayMilliseconds, qint64(5 * 60000));
    host.window()->sleepReader();
    const int days = QByteArray(QTest::currentDataTag()) == "short-sleep" ? 0 : 3;
    utc = QDateTime(date.addDays(1 + days), QTime(0, 10)).toMSecsSinceEpoch();
    host.window()->wakeReader();
    QTRY_VERIFY(host.book()->readingActive());
    utc += 2 * 60000;
    active += 2 * 60000;
    shot = host.window()->powerScreenSnapshot();
    QCOMPARE(shot.details.todayMilliseconds, qint64((days ? 2 : 7) * 60000));
    host.window()->sleepReader();
    // A sleep spanning midnight contributes zero until reading resumes.
    utc = QDateTime(date.addDays(2 + days), QTime(0, 1)).toMSecsSinceEpoch();
    host.window()->wakeReader();
    QTRY_VERIFY(host.book()->readingActive());
    shot = host.window()->powerScreenSnapshot();
    QCOMPARE(shot.details.todayMilliseconds, qint64(0));
}

void ReaderLifecycleTests::sleepPrivatePreviewsHideBookPixels()
{
    const QSize size(300, 400);
    QImage cover(size, QImage::Format_RGB32), pageImage(size, QImage::Format_RGB32);
    cover.fill(Qt::red);
    pageImage.fill(Qt::green);
    QImage overlay(20, 20, QImage::Format_ARGB32);
    overlay.fill(qRgba(0, 0, 255, 80));
    sleep::Snapshot source;
    source.privateBook = true;
    source.percent = 42;
    source.progress = "42% read";
    source.details.title = "Private title";
    source.details.author = "Private author";
    source.details.chapter = "Private chapter";
    source.details.greeting = "Sleep well";
    for (const auto design : sleep::designs) {
        source.design = design;
        source.tile = sleep::Tile::Bookmark;
        QJsonObject preferences;
        sleep::setDesign(preferences, design);
        preferences[sleep::greetingKey] = source.details.greeting;
        auto expected = sleep::privateSnapshot(size, preferences, source);
        if (design == sleep::Design::Overlay)
            sleep::drawOverlay(expected.image, overlay);
        QImage preview(size, QImage::Format_RGB32);
        preview.fill(Qt::yellow);
        QPainter painter(&preview);
        reader::paintSleepPreview(painter, QRectF(QPointF(), QSizeF(size)), size, cover, pageImage,
                                  overlay, source);
        painter.end();
        QCOMPARE(preview,
                 reader::sleepDesignImage(expected.image, expected, -1,
                                          reader::SleepStatus::Sleeping));
    }
}

void ReaderLifecycleTests::sleepPrivateBookCloseSavesAnonymousDesign()
{
    const auto paths = testPaths();
    QJsonObject preferences;
    sleep::setDesign(preferences, sleep::Design::Ring);
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(coverBook());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    host.book()->setHideBookOnSleepScreen(true);
    host.window()->close();
    QTRY_VERIFY(host.idle());
    QVERIFY(state->saved.privateBook);
    QCOMPARE(state->saved.design, sleep::Design::Ring);
    QVERIFY(state->saved.percent >= 0 && !state->saved.progress.isEmpty());
    QVERIFY(state->saved.details.title.isEmpty() && state->saved.details.author.isEmpty()
            && state->saved.details.chapter.isEmpty() && state->saved.coverPath.isEmpty());
    host.open(coverBook());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QVERIFY(host.book()->hideBookOnSleepScreen());
}

void ReaderLifecycleTests::sleepPrivateBookRetainsNeutralFrameWhenHandoffFails()
{
    const auto paths = testPaths();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [](ReaderHostServices &services) {
        services.display.presentation = [](QWidget *) {
            return std::make_unique<test::HostPresentation>();
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(coverBook());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    host.book()->setHideBookOnSleepScreen(true);
    const auto privateShot = host.window()->powerScreenSnapshot();
    host.window()->sleepReader();
    auto *mask = host.window()->findChild<QLabel *>("privateSleepFrame");
    QVERIFY(mask && mask->isVisible());
    QCOMPARE(mask->grab().toImage().convertToFormat(QImage::Format_RGB32),
             reader::sleepDesignImage(privateShot.image, privateShot, -1,
                                      reader::SleepStatus::Sleeping));
    host.window()->sleepViewReady();
    QVERIFY(host.window()->isVisible() && mask->isVisible());
    host.window()->wakeReader();
    QVERIFY(!host.window()->findChild<QLabel *>("privateSleepFrame"));
    QTRY_VERIFY(host.window()->readyForPresentation());
}

void ReaderLifecycleTests::sleepPocketBookKeepsFirmwareArtwork()
{
    const auto paths = testPaths();
    QJsonObject preferences;
    sleep::setDesign(preferences, sleep::Design::Cover);
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [](ReaderHostServices &services) {
        services.hardware.brand = ReaderBrand::PocketBook;
        services.display.presentation = [](QWidget *) {
            return std::make_unique<test::HostPresentation>();
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(coverBook(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    host.book()->setHideBookOnSleepScreen(true);
    QVERIFY(host.window()->powerScreenSnapshot().image.isNull());
    host.window()->sleepReader(true);
    QVERIFY(!host.window()->findChild<QLabel *>("privateSleepFrame"));
    host.window()->wakeReader();
    QTRY_VERIFY(host.window()->readyForPresentation());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSettings")));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("settingsSystem")));
    for (const auto *name : { "settingsSleepScreen", "settingsHideBookOnSleepScreen" }) {
        const auto *row = host.window()->findChild<QWidget *>(name);
        QVERIFY(!row || !row->isVisible());
    }
}

void ReaderLifecycleTests::sleepPrivateBookOverridesEveryDesign_data()
{
    QTest::addColumn<QString>("design");
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("hasCover");
    for (const auto design : sleep::designs)
        for (bool dark : { false, true })
            QTest::newRow(
                    qPrintable(sleep::value(design) + (dark ? "-dark-coverless" : "-light-cover")))
                    << sleep::value(design) << dark << !dark;
    QTest::newRow("cover-dark-cover") << sleep::value(sleep::Design::Cover) << true << true;
}

void ReaderLifecycleTests::sleepPrivateBookOverridesEveryDesign()
{
    QFETCH(QString, design);
    QFETCH(bool, dark);
    QFETCH(bool, hasCover);
    const auto paths = testPaths();
    QJsonObject preferences{ { "dark_mode", dark } };
    for (const auto choice : sleep::designs)
        if (sleep::value(choice) == design)
            sleep::setDesign(preferences, choice);
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [state](ReaderHostServices &services) {
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(hasCover ? coverBook() : textBook, dark ? nativeSize : nativeSize.transposed());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    if (hasCover && design == sleep::value(sleep::Design::Cover)) {
        // Wait for the embedded cover so a missing image cannot pass for privacy.
        QTRY_VERIFY(!host.window()->powerScreenSnapshot().coverArea.isEmpty());
        const auto visible = host.window()->powerScreenSnapshot();
        QCOMPARE(visible.dark, dark);
        const auto area = visible.coverArea;
        const auto sample = area.topLeft() + QPoint(area.width() / 4, area.height() / 4);
        QCOMPARE(visible.image.pixel(sample), qRgb(0, 192, 0));
    }
    host.book()->setHideBookOnSleepScreen(true);
    const auto backdrop = sleep::privateSnapshot(dark ? nativeSize : nativeSize.transposed(),
                                                 preferences, {}, true);
    const auto awake = host.window()->powerScreenSnapshot();
    QCOMPARE(awake.image, backdrop.image);
    QCOMPARE(awake.mode, sleep::Mode::Plain);
    // Kobo's screen becomes the card; Custom becomes the status it chose.
    QCOMPARE(awake.design, backdrop.design);
    QVERIFY(awake.design != sleep::Design::Stock && awake.design != sleep::Design::Custom);
    QVERIFY(awake.privateBook);
    QCOMPARE(awake.percent, host.session()->statsPercent(!host.session()->hasMainTextBoundary()));
    QVERIFY(awake.coverPath.isEmpty() && awake.coverArea.isEmpty());
    QVERIFY(awake.details.title.isEmpty() && awake.details.author.isEmpty()
            && awake.details.chapter.isEmpty() && awake.details.greeting.isEmpty());
    QVERIFY(!awake.progress.isEmpty());
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    const auto expected =
            reader::sleepDesignImage(awake.image, awake, 67, reader::SleepStatus::Sleeping);
    QCOMPARE(state->image, expected);
    const auto sleeping = host.window()->powerScreenSnapshot();
    QCOMPARE(sleeping.image, awake.image);
    QCOMPARE(
            reader::sleepDesignImage(sleeping.image, sleeping, 67, reader::SleepStatus::PoweredOff),
            reader::sleepDesignImage(awake.image, awake, 67, reader::SleepStatus::PoweredOff));
    host.window()->wakeReader();
    QTRY_VERIFY(host.window()->readyForPresentation());
    QVERIFY(state->image.isNull());
    QCOMPARE(storage::readPreferences(paths.preferences()).object.value(sleep::designKey),
             preferences.value(sleep::designKey));
    QVERIFY(storage::readBookState(paths, host.book()->identity())
                    .object.value("hide_book_on_sleep_screen")
                    .toBool());
}

void ReaderLifecycleTests::sleepRandomStatusUntilWake_data()
{
    QTest::addColumn<bool>("privateBook");
    QTest::addColumn<bool>("randomSleep");
    QTest::addColumn<bool>("randomOff");
    for (const bool hidden : { false, true }) {
        const QByteArray prefix = hidden ? "private-" : "";
        QTest::newRow(prefix + "sleep-and-power-off") << hidden << true << true;
        QTest::newRow(prefix + "sleep-only") << hidden << true << false;
        QTest::newRow(prefix + "power-off-only") << hidden << false << true;
    }
}

void ReaderLifecycleTests::sleepRandomStatusUntilWake()
{
    QFETCH(bool, privateBook);
    QFETCH(bool, randomSleep);
    QFETCH(bool, randomOff);
    const auto paths = testPaths();
    QTemporaryDir wallpapers;
    QVERIFY(wallpapers.isValid());
    QImage wallpaper(32, 32, QImage::Format_RGB32);
    wallpaper.fill(QColor(195, 65, 35));
    QVERIFY(wallpaper.save(wallpapers.filePath("background.png")));
    QJsonObject preferences;
    sleep::Custom custom;
    custom.same = false;
    custom.sleep = { sleep::Mode::Wallpaper,
                     randomSleep ? sleep::Design::Random : sleep::Design::Bookmark,
                     "background.png" };
    custom.off = { sleep::Mode::Plain,
                   randomOff ? sleep::Design::Random : sleep::Design::Seal,
                   {} };
    sleep::setCustom(preferences, custom);
    sleep::setDesign(preferences, sleep::Design::Custom);
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    const auto state = std::make_shared<test::SleepPresentationState>();
    BatteryStatus battery{ 67, false, false };
    std::function<void()> changed;
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.sleepWallpaperDirectories = { wallpapers.path() };
        services.hardware.battery = [&] { return battery; };
        services.hardware.observeBattery = [&](QObject *, std::function<void()> notify) {
            changed = std::move(notify);
        };
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    QTRY_VERIFY(host.window()->property("sleepWallpaperReady").toBool());
    host.book()->setHideBookOnSleepScreen(privateBook);
    QVERIFY(changed);
    auto previousPick = sleep::Design::Stock;
    for (int cycle = 0; cycle < 2; ++cycle) {
        battery.charging = false;
        changed();
        host.window()->sleepReader();
        host.window()->sleepViewReady();
        const auto off = host.window()->powerScreenSnapshot();
        QCOMPARE(off.mode, sleep::Mode::Plain);
        QCOMPARE(off.privateBook, privateBook);
        QVERIFY(!off.image.isNull() && !state->image.isNull());
        if (randomOff)
            QVERIFY(sleep::eligibleStatus(off.design));
        else
            QCOMPARE(off.design, custom.off.status);
        if (privateBook) {
            QVERIFY(off.details.title.isEmpty() && off.details.author.isEmpty()
                    && off.details.chapter.isEmpty() && off.coverPath.isEmpty());
        }
        // Identify the sleeping status from the presented frame. The power-off
        // snapshot has the same statistics, but uses a different background.
        const auto background = privateBook
                ? off.image
                : reader::sleepWallpaperBackground(wallpaper, off.image.size());
        const auto sleepingFrame = [&](sleep::Design status, reader::SleepStatus power) {
            auto shot = off;
            shot.design = status;
            shot.mode = privateBook ? sleep::Mode::Plain : custom.sleep.backdrop;
            shot.tile = sleep::tileFor(status);
            shot.place = sleep::defaultPlace(status);
            return reader::sleepDesignImage(background, shot, battery.percent, power);
        };
        auto sleeping = sleep::Design::Stock;
        for (const auto candidate : sleep::customStatuses) {
            if (sleep::eligibleStatus(candidate)
                && state->image == sleepingFrame(candidate, reader::SleepStatus::Sleeping)) {
                sleeping = candidate;
                break;
            }
        }
        QVERIFY(sleep::eligibleStatus(sleeping));
        if (!randomSleep)
            QCOMPARE(sleeping, custom.sleep.status);
        if (randomSleep && randomOff)
            QCOMPARE(sleeping, off.design);
        const auto pick = randomSleep ? sleeping : off.design;
        QVERIFY(pick != previousPick);
        previousPick = pick;
        host.window()->sleepReader();
        host.window()->sleepViewReady();
        battery.charging = true;
        changed();
        QCOMPARE(state->image, sleepingFrame(sleeping, reader::SleepStatus::Charging));
        QCOMPARE(host.window()->powerScreenSnapshot().design, off.design);
        QCOMPARE(state->presented, cycle + 1);
        host.window()->wakeReader();
        QTRY_VERIFY(host.window()->readyForPresentation());
    }
    const auto saved = storage::readPreferences(paths.preferences()).object;
    QCOMPARE(saved.value(sleep::customKey), preferences.value(sleep::customKey));
    // Power-off can also be the first request after waking.
    const auto direct = host.window()->powerScreenSnapshot().design;
    if (randomOff) {
        QVERIFY(sleep::eligibleStatus(direct));
        QVERIFY(direct != previousPick);
    } else {
        QCOMPARE(direct, custom.off.status);
    }
    QCOMPARE(host.window()->powerScreenSnapshot().design, direct);
}

void ReaderLifecycleTests::sleepPowerOffWithoutCoverKeepsDesign_data()
{
    QTest::addColumn<QString>("design");
    QTest::addColumn<bool>("landscape");
    QTest::addColumn<bool>("dark");
    for (const auto *design :
         { "bookmark", "card", "seal", "medallion", "pill", "caption", "widgets", "framed" })
        for (const bool landscape : { false, true })
            for (const bool dark : { false, true }) {
                const auto name = QString::fromLatin1(design)
                        + (landscape ? "-landscape" : "-portrait") + (dark ? "-dark" : "-light");
                QTest::newRow(qPrintable(name)) << QString::fromLatin1(design) << landscape << dark;
            }
}

// A coverless book must replace Sleeping with Powered off, also after sleep.
void ReaderLifecycleTests::sleepPowerOffWithoutCoverKeepsDesign()
{
    QFETCH(QString, design);
    QFETCH(bool, landscape);
    QFETCH(bool, dark);
    const auto paths = testPaths();
    QVERIFY(storage::writePreferences(paths.preferences(),
                                      { { sleep::designKey, design }, { "dark_mode", dark } }));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [state](ReaderHostServices &services) {
        services.hardware.battery = [] { return BatteryStatus{ 67, false, false }; };
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, landscape ? nativeSize.transposed() : nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    bool coverReady = false;
    host.session()->coverImage({ 2048, 2048 },
                               [&](QImage image, QFileInfo) {
                                   QVERIFY(image.isNull());
                                   coverReady = true;
                               },
                               {});
    QTRY_VERIFY(coverReady);
    const auto awake = host.window()->powerScreenSnapshot();
    QVERIFY(!awake.image.isNull());
    const auto expected =
            reader::sleepDesignImage(awake.image, awake, 67, reader::SleepStatus::PoweredOff);
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    QVERIFY(!state->image.isNull());
    const auto sleeping = host.window()->powerScreenSnapshot();
    QCOMPARE(sleeping.design, awake.design);
    const auto poweredOff =
            reader::sleepDesignImage(sleeping.image, sleeping, 67, reader::SleepStatus::PoweredOff);
    QCOMPARE(poweredOff, expected);
    QVERIFY(poweredOff != state->image);
}

// Kobalt's folder joins Nickel's scan exclusion without losing the
// reader's own.
void ReaderLifecycleTests::sleepKobaltFolderStaysOutOfNickelLibrary()
{
    using namespace kobalt::nickel;
    const QRegularExpression own(QStringLiteral("^(?:") + withKobaltFolder({})
                                 + QStringLiteral(")$"));
    QVERIFY(own.match(".adds/kobalt/wallpapers").hasMatch());
    QVERIFY(own.match(".adds/kobalt").hasMatch());
    QVERIFY(!own.match(".adds/nm").hasMatch() && !own.match("Books").hasMatch());

    // A reader's calibre exclusion keeps working beside Kobalt's.
    const QString calibre = QStringLiteral("calibre");
    const auto both = withKobaltFolder(calibre);
    const QRegularExpression merged(QStringLiteral("^(?:") + both + QStringLiteral(")$"));
    QVERIFY(merged.match("calibre").hasMatch() && merged.match(".adds/kobalt/x").hasMatch());
    QCOMPARE(withKobaltFolder(both), both);
    QTemporaryDir root;
    QSettings settings(root.filePath("nickel.ini"), QSettings::IniFormat);
    const QString key = QStringLiteral("FeatureSettings/ExcludeSyncFolders");
    const QString original = QStringLiteral(R"((books)/\1)");
    settings.setValue(key, original);
    // An earlier build's record of the previous value goes away.
    const QString receipt = QStringLiteral("Kobalt/InstalledSyncExclusion");
    settings.setValue(receipt, QStringList{ original });
    QVERIFY(excludeKobaltFolder(settings));
    QVERIFY(!settings.contains(receipt));
    const auto added = settings.value(key).toString();
    const QRegularExpression expression(added);
    QVERIFY(expression.match("books/books").hasMatch());
    QVERIFY(expression.match(".adds/kobalt/userdata/library-covers").hasMatch());
    QVERIFY(excludeKobaltFolder(settings));
    QCOMPARE(settings.value(key).toString(), added);
    settings.remove(key);
    QVERIFY(excludeKobaltFolder(settings));
    QCOMPARE(settings.value(key).toString(), QString::fromLatin1(kobaltFolderPattern));
    // The installer's dot-folder rule already covers Kobalt's folder.
    const QString dots = QStringLiteral(R"((\.(?!kobo|adobe).+|([^.][^/]*/)+\..+))");
    // As Nickel reads it, after QSettings unescapes the file.
    QCOMPARE(withKobaltFolder(dots), dots);
    // An invalid expression stays; Nickel ignores it either way.
    QCOMPARE(withKobaltFolder(QStringLiteral("(")), QStringLiteral("("));
}

// A Custom screen: a wallpaper and a moved seal while sleeping, its own
// look when powered off, and the book's own position over the global one.
void ReaderLifecycleTests::sleepCustomPowerOffUsesItsOwnLook()
{
    const auto paths = testPaths();
    QTemporaryDir wallpapers;
    QVERIFY(wallpapers.isValid());
    QImage wallpaper(300, 200, QImage::Format_RGB32);
    wallpaper.fill(QColor(200, 30, 30));
    QVERIFY(wallpaper.save(wallpapers.filePath("red.png")));
    QVERIFY(storage::sleepWallpapers({ wallpapers.path() }) == QStringList{ "red.png" });
    sleep::Custom custom;
    custom.same = false;
    custom.sleep = { sleep::Mode::Wallpaper, sleep::Design::Seal, QStringLiteral("red.png") };
    custom.off = { sleep::Mode::Plain, sleep::Design::Pill, {} };
    QJsonObject preferences;
    sleep::setCustom(preferences, custom);
    sleep::setDesign(preferences, sleep::Design::Custom);
    QJsonObject global;
    sleep::setPlace(global, sleep::Design::Seal, sleep::Place::TopLeft);
    preferences[sleep::placesKey] = global;
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto folder = wallpapers.path();
    host.configureServices = [state, folder](ReaderHostServices &services) {
        services.hardware.battery = [] { return BatteryStatus{ 67, false, false }; };
        services.lifecycle.sleepWallpaperDirectories = { folder };
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    auto off = host.window()->powerScreenSnapshot();
    QCOMPARE(off.design, sleep::Design::Pill);
    QCOMPARE(off.mode, sleep::Mode::Plain);
    QCOMPARE(off.place, sleep::Place::Default);
    QTRY_VERIFY(host.window()->property("sleepWallpaperReady").toBool());
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    const auto image = state->image;
    QVERIFY(!image.isNull());
    // The wallpaper fills the screen; the seal sits in the top-left corner.
    const auto red = [&](QPoint point) {
        const QColor color(image.pixel(point));
        return color.red() > 150 && color.green() < 80 && color.blue() < 80;
    };
    const int width = image.width(), height = image.height();
    QVERIFY(red(QPoint(width / 2, height * 3 / 4)));
    QVERIFY(!red(QPoint(width * 24 / 100, height * 4 / 100 + width * 19 / 100)));
    QVERIFY(red(QPoint(width * 76 / 100, height * 96 / 100 - width * 19 / 100)));
    const auto asleep = host.window()->powerScreenSnapshot();
    QCOMPARE(asleep.design, sleep::Design::Pill);
    QCOMPARE(asleep.mode, sleep::Mode::Plain);
    host.window()->wakeReader();
    QTRY_VERIFY(host.window()->readyForPresentation());
    QJsonObject own;
    own[sleep::value(sleep::Design::Pill)] = sleep::value(sleep::Place::Top);
    host.book()->setSleepPositions(own);
    off = host.window()->powerScreenSnapshot();
    QCOMPARE(off.place, sleep::Place::Top);
}

// Power-off after sleep draws a fresh backdrop for every Custom look: the
// same screen with its own status over a wallpaper, and a power-off look
// that differs only in its wallpaper.
void ReaderLifecycleTests::sleepCustomPowerOffRedrawsItsWallpaper_data()
{
    QTest::addColumn<bool>("same");
    QTest::newRow("same-screen") << true;
    QTest::newRow("other-wallpaper") << false;
}

void ReaderLifecycleTests::sleepCustomPowerOffRedrawsItsWallpaper()
{
    QFETCH(bool, same);
    const auto paths = testPaths();
    QTemporaryDir wallpapers;
    QVERIFY(wallpapers.isValid());
    QImage red(300, 200, QImage::Format_RGB32), blue(300, 200, QImage::Format_RGB32);
    red.fill(QColor(200, 30, 30));
    blue.fill(QColor(30, 30, 200));
    QVERIFY(red.save(wallpapers.filePath("red.png")));
    QVERIFY(blue.save(wallpapers.filePath("blue.png")));
    sleep::Custom custom;
    custom.same = same;
    custom.sleep = { sleep::Mode::Wallpaper, sleep::Design::Seal, QStringLiteral("red.png") };
    custom.off = { sleep::Mode::Wallpaper, sleep::Design::Seal, QStringLiteral("blue.png") };
    QJsonObject preferences;
    sleep::setCustom(preferences, custom);
    sleep::setDesign(preferences, sleep::Design::Custom);
    QVERIFY(storage::writePreferences(paths.preferences(), preferences));
    auto state = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto folder = wallpapers.path();
    host.configureServices = [state, folder](ReaderHostServices &services) {
        services.hardware.battery = [] { return BatteryStatus{ 67, false, false }; };
        services.lifecycle.sleepWallpaperDirectories = { folder };
        services.display.presentation = [state](QWidget *) {
            return std::make_unique<test::HostPresentation>(state);
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->show();
    QTRY_VERIFY(host.window()->readyForPresentation());
    QTRY_VERIFY(host.window()->property("sleepWallpaperReady").toBool());
    host.window()->sleepReader();
    host.window()->sleepViewReady();
    const auto off = host.window()->powerScreenSnapshot();
    QCOMPARE(off.design, sleep::Design::Seal);
    QCOMPARE(off.mode, sleep::Mode::Wallpaper);
    // The seal's centre is plain wallpaper in a fresh backdrop.
    const QPoint seal(off.image.width() * 76 / 100,
                      off.image.height() * 96 / 100 - off.image.width() * 19 / 100);
    const QColor colour(off.image.pixel(seal));
    if (same)
        QVERIFY(colour.red() > 150 && colour.blue() < 80);
    else
        QVERIFY(colour.blue() > 150 && colour.red() < 80);
    host.window()->wakeReader();
}
