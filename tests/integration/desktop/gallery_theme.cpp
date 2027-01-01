#include "ui/controls/buttons/caption_button.h"
#include "platform/api/battery_usage.h"
#include "suite.h"

#include "fixture.h"
#include <QTimer>

using namespace desktop_tests;

void ScreenshotTests::zenMenu_data()
{
    screenshotVariants();
}

void ScreenshotTests::zenMenu()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto saved = storage::readJson(fixture.paths.preferences());
    saved["zen_mode"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    const QDateTime lastSync(QDate(2026, 11, 9), QTime(8, 12));
    QVERIFY(storage::writeJson(fixture.paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://127.0.0.1" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "gallery-device" },
                                 { "automatic", true },
                                 { "sync_on_open", false },
                                 { "sync_on_close", false },
                                 { "last_sync", lastSync.toUTC().toString(Qt::ISODate) } }));
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    if (!fixture.visible("bottomNavigation"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationSearch"));
    const auto name = screenshotVariant(preset, dark);
    QVERIFY(capture(fixture, name + "-zen-menu"));
    QVERIFY(fixture.press("navigationSearch"));
    QTRY_VERIFY(fixture.visible("search"));
    QVERIFY(fixture.visible("menuClock"));
    QVERIFY(fixture.visible("menuBattery"));
    QVERIFY(fixture.widget("readingMenuControlsTop")->mask().isEmpty());
    QVERIFY(fixture.press("searchBack"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("zenStats"));
    QVERIFY(fixture.press("zenStats"));
    QTRY_VERIFY(fixture.visible("zenStatsPanel"));
    QVERIFY(capture(fixture, name + "-zen-stats"));
    QVERIFY(fixture.press("zenStats"));
    QTRY_VERIFY(!fixture.visible("zenStatsPanel"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    QVERIFY(capture(fixture, name + "-zen-chapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(!fixture.visible("contents"));
    // Settings in Zen mode, with a signed-in sync account so the page
    // shows every section it can.
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsZenSettings"));
    QTRY_VERIFY(fixture.visible("settingsZenSyncNow"));
    // The landscape phone has no camera inset and puts its clock in the menu row.
    if (preset == 5)
        QCOMPARE(fixture.widget("settingsPanel")->y(), 0);
    QVERIFY(capture(fixture, name + "-zen-settings"));
    if (preset == 4 || preset == 5) {
        // The hold button ends above the heading's bottom rule, including
        // after switching themes while the button is in the heading.
        auto *leave = fixture.widget("settingsZenLeave");
        auto *heading = fixture.widget("settingsHeader");
        QVERIFY(leave && heading && leave->parentWidget() == heading);
        const int end = heading->rect().bottom() - heading->layout()->contentsMargins().bottom();
        QCOMPARE(leave->geometry().bottom(), end);
        QVERIFY(fixture.press("settingsZenDarkMode"));
        QTRY_COMPARE(ui::darkTheme(leave), !dark);
        QCOMPARE(leave->geometry().bottom(), end);
    }
    QVERIFY(fixture.press("settingsClose"));
}

// Zen mode shows the battery only at 20% or lower.
void ScreenshotTests::zenBattery_data()
{
    screenshotVariants();
}

void ScreenshotTests::zenBattery()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    int percent = 18;
    Fixture fixture(dark, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.hardware.battery = [&] { return BatteryStatus{ percent, false, false }; };
    });
    QVERIFY(fixture.prepared);
    auto saved = storage::readJson(fixture.paths.preferences());
    saved["zen_mode"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    if (!fixture.visible("bottomNavigation"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationSearch"));
    QCOMPARE(fixture.visible("menuBattery"), fixture.visible("menuClock"));
    // The battery icon keeps the same space to its right as the Zen mark
    // to its left, measured by their ink.
    if (fixture.visible("menuBattery")) {
        auto *battery = fixture.widget("menuBattery");
        const auto *mark = fixture.widget("zenMark");
        const int groupLeft = fixture.widget("readingMenuReturn")->x();
        const int groupRight = fixture.widget("readingMenuSettings")->geometry().right();
        const auto image = battery->grab().toImage();
        const qreal ratio = image.devicePixelRatio();
        const int ink = qGray(battery->palette().color(QPalette::WindowText).rgb());
        int inkRight = -1;
        for (int y = 0; y < image.height(); ++y)
            for (int x = image.width() - 1; x > inkRight; --x)
                if (qAbs(qGray(image.pixel(x, y)) - ink) < 64)
                    inkRight = x;
        QVERIFY(inkRight >= 0);
        const int right = groupRight - (battery->x() + int(inkRight / ratio));
        QVERIFY2(qAbs(right - (mark->x() - groupLeft)) <= 1,
                 qPrintable(QString("%1 vs %2").arg(right).arg(mark->x() - groupLeft)));
    }
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-zen-battery"));
    if (fixture.visible("menuClock")) {
        for (const int level : { 21, 20 }) {
            QVERIFY(fixture.press("readingPage"));
            QTRY_VERIFY(!fixture.visible("menuClock"));
            percent = level;
            QVERIFY(fixture.press("readingPage"));
            QTRY_VERIFY(fixture.visible("menuClock"));
            QCOMPARE(fixture.visible("menuBattery"), level <= 20);
        }
    }
}

void ScreenshotTests::theming_data()
{
    screenshotVariants();
}

void ScreenshotTests::theming()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto saved = storage::readJson(fixture.paths.preferences());
    saved["ui_font_face"] = QStringLiteral("NV Jost");
    saved["header_footer_added_weight"] = 6;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto bookFace = fixture.state().value("font_face");
    QCOMPARE(ui::interfaceFont().family(), QStringLiteral("NV Jost"));
    const auto showTheme = [&] {
        return fixture.press("readingMenuSettings") && fixture.press("settingsSystem")
                && revealSettingsOption(fixture, "settingsTheming")
                && fixture.press("settingsTheming");
    };
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(showTheme());
    QVERIFY(fixture.press("settingsIconTheme"));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-theme-styles"));
    QVERIFY(fixture.press("settingsIconTheme_plain"));
    QCOMPARE(fixture.state().value("font_face"), bookFace);
    QCOMPARE(ui::headerFooterAddedWeight(), 6);
    QVERIFY(fixture.press("settingsIconColor"));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-theme-icons"));
    QVERIFY(fixture.press("settingsIconColor_color"));
    rewindPager(fixture, "settingsOptionsPrevious");
    capturePages(fixture, screenshotVariant(preset, dark) + "-custom-theme", "settingsOptions");
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (!fixture.visible("readingMenuSettings"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-color-only-menu"));
}

void ScreenshotTests::paletteViews_data()
{
    screenshotVariants();
}

void ScreenshotTests::paletteViews()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    for (const auto *palette : { "sage", "sepia" }) {
        // Color schemes are an Android feature, so the scene runs as an
        // Android host with a color display.
        Fixture fixture(dark, false, false, true, false, false, [](ReaderHostServices &host) {
            host.display.colorDisplay = [] { return true; };
            host.display.colorSchemes = true;
        });
        QVERIFY(fixture.prepared);
        auto saved = storage::readJson(fixture.paths.preferences());
        saved["ui_theme"] = QStringLiteral("custom");
        saved["ui_palette"] = QString::fromLatin1(palette);
        saved["ui_font_face"] = QStringLiteral("Playpen Sans");
        saved["zen_mode"] = true;
        QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
        selectPreview(fixture, preset);
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        openPrologueBody(fixture);
        if (!fixture.visible("bottomNavigation"))
            QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationSearch"));
        const auto prefix = screenshotVariant(preset, dark) + "-" + palette;
        QVERIFY(capture(fixture, prefix + "-zen"));
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(fixture.window.idle());
        auto *start = fixture.window.findChild<shell::StartScreen *>();
        QVERIFY(start && start->libraryShown());
        auto *toolbar = start->library()->findChild<QPushButton *>("librarySearch");
        QVERIFY(toolbar);
        QCOMPARE(ui::widgetIconStyle(toolbar), ui::IconStyle::Plain);
        QCOMPARE(ui::interfacePalette(toolbar), QString::fromLatin1(palette));
        QCOMPARE(toolbar->window()->font().family(), QStringLiteral("Playpen Sans"));
        QVERIFY(capture(fixture, prefix + "-library"));
    }
}

void ScreenshotTests::activityHiddenEntry_data()
{
    screenshotVariants();
}

void ScreenshotTests::activityHiddenEntry()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), { { "disable_activity", true } }));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("chapterGraph"));
    QVERIFY(!fixture.visible("graphActivity") && !fixture.visible("graphActivityCell"));
    QTRY_VERIFY_WITH_TIMEOUT(!labelText(fixture, "graphBookWords").isEmpty(), 10000);
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-stats-activity-hidden-entry"));
}

static void koboIntegrationSettings(ReaderHostServices &services)
{
    services.integrations.automaticBookOpening = [] { return true; };
    services.integrations.showKobaltLibrary = [] { return false; };
    const auto accept = [](bool, std::function<void(bool)> done) { done(true); };
    services.integrations.setAutomaticBookOpening = accept;
    services.integrations.setShowKobaltLibrary = accept;
}

void ScreenshotTests::standbySettings_data()
{
    screenshotVariants();
}

void ScreenshotTests::standbySettings()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    bool pageVisible = false;
    int booxRequests = 0;
    int historyDays = 30;
    bool historyReady = false;
    int historyReads = 0;
    bool staleReply = false;
    int reports = 0;
    Fixture fixture(dark, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.lifecycle.readerVisible = [&](bool visible, bool page) {
            pageVisible = visible && page;
        };
        services.hardware.battery = [] { return BatteryStatus{ 73, false, false }; };
        services.hardware.turnOffWifi = [](QObject *, std::function<void(bool)> done) {
            done(false);
        };
        services.diagnostics.applyBooxRefresh = [&] { ++booxRequests; };
        services.diagnostics.batteryReport = [&] {
            ++reports;
            BatteryReport report;
            report.percent = 73;
            report.unplugged = true;
            report.current.reading = { 12240000, 14 };
            report.current.home = { 1320000, 4.15 };
            report.current.builtIn = { 900000, 0 };
            report.current.store = { 180000, 0 };
            report.current.other = { 120000, 0 };
            report.current.standby = { 2200000, 0 };
            report.current.sleep = { 130080000, 5 };
            report.current.mixedPoints = 1;
            report.session = report.current;
            report.session.chargingMilliseconds = 9420000;
            constexpr auto h = BatteryUsage::hour;
            // Move the previous sessions outside all windows for the shorter histories.
            const int end = historyDays == 30 ? 720 : 1440;
            report.session.until = end * h;
            const int hours = historyDays == 7 ? 168 : historyDays ? 48 : 12;
            for (int i = 1; i <= hours; ++i)
                report.session.hours.append(BatteryUsage::Hour{ (end - i) * h, h,
                                                                i > 48           ? .25
                                                                        : i > 24 ? .625
                                                                                 : .5,
                                                                h / 5 });
            if (historyDays == 30)
                report.session.hours.append(BatteryUsage::Hour{ 671 * h, 26 * 60000, 0, 0 });
            using Interval = BatteryPoint::Interval;
            const auto point = [&](int minutesAgo, int percent,
                                   Interval interval = Interval::Awake) {
                report.timeline.append(BatteryPoint{ report.session.until - minutesAgo * 60000LL,
                                                     percent, interval });
            };
            point(1200, 100, Interval::Unknown);
            point(1170, 98);
            point(1150, 95);
            point(1110, 94);
            point(810, 92, Interval::Sleep);
            point(795, 89);
            point(750, 88);
            point(700, 86);
            point(400, 84, Interval::Sleep);
            point(370, 83);
            point(330, 79);
            point(45, 78, Interval::Sleep);
            point(15, 76);
            point(0, 73);
            return report;
        };
        services.diagnostics.batteryHistory = [&](BatteryHistoryReply reply) {
            ++historyReads;
            if (!historyReady) {
                reply(false, {});
                return;
            }
            BatteryUsage prior;
            prior.reading = { 72000000, 84 };
            prior.home = { 14160000, 18 };
            prior.builtIn = { 28800000, 24 };
            prior.store = { 5400000, 4 };
            prior.other = { 8400000, 6 };
            constexpr auto h = BatteryUsage::hour;
            // A read already in flight can finish after the clock changes.
            prior.until = (historyDays == 30 && !staleReply ? 720 : 1440) * h;
            using Interval = BatteryPoint::Interval;
            // An isolated 30-second connection, then repeated USB debugging cycles.
            const auto start = prior.until - 24 * h;
            prior.samples = { { start, 82, Interval::Unknown },
                              { start + 10 * 60000, 82, Interval::Awake, true },
                              { start + 10 * 60000 + 30000, 82, Interval::Awake } };
            for (int i = 0; i < 18; ++i) {
                const auto plug = start + (80 + 8 * i) * 60000;
                prior.samples.append(BatteryPoint{ plug, 82 + i, Interval::Awake, true });
                prior.samples.append(BatteryPoint{ plug + 5 * 60000, 83 + i, Interval::Awake });
            }
            staleReply = false;
            prior.chargingMilliseconds = 3 * h;
            for (int i = 0; i < 329; ++i)
                prior.hours.append(BatteryUsage::Hour{ i * h, h, 104. / 329, h / 12 });
            // Fourteen days on battery, then 2 h 37 min charging before the current run.
            for (int i = 332; i <= 668; ++i) {
                const auto observed = i == 332 ? 3 * 60000 : i == 668 ? 57 * 60000 : h;
                const double points = i < 552 ? 65. * observed / (219 * h + 3 * 60000)
                                              : 30. * observed / (116 * h + 57 * 60000);
                prior.hours.append(BatteryUsage::Hour{ i * h, observed, points, observed / 12 });
            }
            prior.standby = { 42400000, 0 };
            prior.sleep = { 2112840000, 37 };
            QTimer::singleShot(0, qApp, [reply, prior] { reply(true, prior); });
        };
        koboIntegrationSettings(services);
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(pageVisible);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!pageVisible);
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    const auto name = screenshotVariant(preset, dark);
    capturePages(fixture, name + "-settings-system", "settingsOptions");
    QVERIFY(revealSettingsOption(fixture, "settingsDisabledFeatures"));
    QVERIFY(fixture.press("settingsDisabledFeatures"));
    QTRY_VERIFY(fixture.visible("settingsDisabledFeaturesPopup"));
    capturePages(fixture, name + "-settings-features", "settingsDisabledFeaturesPopup");
    QVERIFY(fixture.revealCardRow(fixture.widget("settingsDisableFeature_disable_stats")));
    QVERIFY(fixture.press("settingsDisableFeature_disable_stats"));
    auto *activity = fixture.widget("settingsDisableFeature_disable_activity");
    QVERIFY(fixture.revealCardRow(activity));
    QVERIFY(!activity->isEnabled());
    QVERIFY(capture(fixture, name + "-settings-features-stats-hidden"));
    QVERIFY(fixture.press("settingsDisabledFeaturesCancel"));

    QVERIFY(revealSettingsOption(fixture, "settingsPowerSavings"));
    QVERIFY(capture(fixture, name + "-settings-power-entry"));
    QVERIFY(fixture.press("settingsPowerSavings"));
    QTRY_VERIFY(fixture.visible("settingsPowerOptions"));
    capturePages(fixture, name + "-settings-power-savings", "settingsOptions");
    QVERIFY(revealSettingsOption(fixture, "settingsWifiPowerSaver"));
    QVERIFY(revealSettingsOption(fixture, "settingsPagination"));
    QVERIFY(fixture.press("settingsPagination"));
    QTRY_VERIFY(fixture.visible("settingsPaginationPopup"));
    capturePages(fixture, name + "-settings-pagination-choices", "settingsPagination");
    QVERIFY(fixture.press("settingsPagination_default"));
    QTRY_VERIFY(!fixture.visible("settingsPaginationPopup"));
    QVERIFY(revealSettingsOption(fixture, "settingsDisableReaderStandby"));
    QVERIFY(fixture.press("settingsDisableReaderStandby"));
    QTRY_VERIFY(fixture.visible("settingsStandbyConfirmation"));
    QVERIFY(capture(fixture, name + "-settings-standby-confirmation"));
    QVERIFY(fixture.press("settingsKeepReaderStandby"));
    QTRY_VERIFY(!fixture.visible("settingsStandbyConfirmation"));

    // Real hosts initialize diagnostics before showing Debug settings.
    // Include a rotated log so its size and removal are visible.
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    const auto drainLog = qScopeGuard([] { pauseDiagnostics(true); });
    // A search should find the Power Savings row without opening Battery information or Debug.
    QVERIFY(fixture.widget("settingsDebug")->isHidden());
    QVERIFY(revealSettingsOption(fixture, "settingsBatteryInformation"));
    auto *battery = fixture.widget("settingsBatteryInformation");
    QCOMPARE(battery->accessibleDescription(),
             strings::get("settings.battery_information_description"));
    QVERIFY(battery->y() < fixture.widget("settingsDisableReaderStandby")->y());
    if (fixture.visible("settingsBack"))
        QVERIFY(fixture.press("settingsBack"));
    QVERIFY(fixture.press("settingsSearch"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("settingsSearchQuery"));
    QVERIFY(query);
    query->setText("battery information");
    QTRY_VERIFY(fixture.visible("settingsSearchResult0"));
    QVERIFY(fixture.press("settingsSearchResult0"));
    QTRY_VERIFY(fixture.visible("settingsSearchMark"));
    QVERIFY(battery->isVisible());
    QVERIFY(!fixture.widget("batteryTimeline"));
    QVERIFY(!fixture.widget("settingsDebugClearLog"));
    QVERIFY(capture(fixture, name + "-settings-battery-match"));
    QVERIFY(fixture.press("settingsBatteryInformation"));
    QTRY_VERIFY(fixture.visible("batteryTimeline"));
    QVERIFY(fixture.visible("settingsSearch"));
    QVERIFY(!fixture.visible("settingsSearchMark"));
    const auto caption = [&](const char *name) {
        return fixture.widget(name)->accessibleDescription();
    };
    QCOMPARE(caption("batteryTimeline"), QString("73%"));
    QVERIFY(caption("batteryReading").endsWith("4.12%"));
    QVERIFY(caption("batteryHome").contains("4.15%"));
    QVERIFY(caption("batteryStandby").endsWith("– · –"));
    QVERIFY(caption("batteryOther").endsWith("–"));
    QVERIFY(!caption("batteryTotalReading").contains("98%"));
    QVERIFY(!fixture.widget("batteryComparison"));
    if (name == "six-inch-light")
        QCOMPARE(fixture.widget("settingsOptionsPage")->property("text").toString(),
                 QString("1 of 3"));
    historyReady = true;
    const int beforeRefresh = reports;
    QVERIFY(fixture.press("batteryTimeline"));
    QTRY_VERIFY(caption("batteryTotalReading").contains("98%"));
    QCOMPARE(reports, beforeRefresh + 1);
    const auto initialReads = historyReads;
    historyDays = 0;
    QVERIFY(fixture.press("batteryTimeline"));
    QTRY_COMPARE(historyReads, initialReads + 1);
    QTRY_VERIFY(caption("batteryTotalReading").contains("98%"));
    QTRY_VERIFY(fixture.visible("batteryEstimateWaiting"));
    QVERIFY(fixture.widget("batteryEstimateWaiting")
                    ->property("text")
                    .toString()
                    .contains("Not enough time has elapsed for accurate estimates."));
    QVERIFY(!fixture.visible("batteryDay") && !fixture.visible("batteryWeek")
            && !fixture.visible("batteryMonth"));
    QVERIFY(capture(fixture, name + "-settings-battery-waiting"));
    historyDays = 2;
    QVERIFY(fixture.press("batteryTimeline"));
    QTRY_VERIFY(fixture.visible("batteryDay"));
    QVERIFY(fixture.visible("batteryEstimateWaiting") && !fixture.visible("batteryWeek")
            && !fixture.visible("batteryMonth"));
    QVERIFY(capture(fixture, name + "-settings-battery-partial"));
    historyDays = 7;
    QVERIFY(fixture.press("batteryTimeline"));
    QTRY_VERIFY(fixture.visible("batteryWeek"));
    QVERIFY(fixture.visible("batteryDay") && !fixture.visible("batteryMonth"));
    QCOMPARE(fixture.widget("batteryEstimateWaiting")->accessibleName(), QString("30 days"));
    QCOMPARE(historyReads, initialReads + 1);
    staleReply = true;
    historyDays = 30;
    QVERIFY(fixture.press("batteryTimeline"));
    QTRY_VERIFY(!fixture.visible("batteryEstimateWaiting"));
    QCOMPARE(historyReads, initialReads + 3);
    QVERIFY(caption("batteryDay").contains("13.5%"));
    QVERIFY(caption("batteryDay").contains("5d 10h left"));
    QVERIFY(caption("batteryDay").contains("26h of reading"));
    QTRY_VERIFY(caption("batteryWeek").contains("8.3%"));
    QVERIFY(caption("batteryMonth").contains("7.6%"));
    const auto *day = fixture.widget("batteryDay");
    const auto *week = fixture.widget("batteryWeek");
    const auto *month = fixture.widget("batteryMonth");
    QCOMPARE(day->y(), week->y());
    QCOMPARE(week->y(), month->y());
    QVERIFY(day->x() < week->x() && week->x() < month->x());
    QCOMPARE(fixture.widget("batteryBuiltIn")->property("text").toString(),
             QString("Built-in reader"));
    // Standby used more than Home overall, but less since unplugging.
    const auto ordered = [&](std::initializer_list<const char *> names) {
        int previous = -1;
        for (const auto *name : names) {
            const auto *row = fixture.widget(name);
            if (!row || row->y() <= previous)
                return false;
            previous = row->y();
        }
        return true;
    };
    QTRY_VERIFY(ordered({ "batteryTotalReading", "batteryTotalSleep", "batteryTotalBuiltIn",
                          "batteryTotalHome", "batteryTotalOther", "batteryTotalStore",
                          "batteryTotalStandby", "batteryTotalMixed" }));
    QTRY_VERIFY(ordered({ "batteryReading", "batterySleep", "batteryHome", "batteryBuiltIn",
                          "batteryStore", "batteryOther", "batteryStandby", "batteryMixed" }));
    QVERIFY(fixture.visible("settingsOptionsNext"));
    capturePages(fixture, name + "-settings-battery", "settingsOptions");
    QVERIFY(revealSettingsOption(fixture, "batteryDay"));
    QVERIFY(fixture.press("batteryDay"));
    QTRY_VERIFY(fixture.visible("batteryDetailClose"));
    QCOMPARE(fixture.widget("batteryDetailTitle")->property("text").toString(),
             QString("Last 48 hours"));
    const auto estimate = fixture.widget("batteryDetailText")->property("text").toString();
    QVERIFY(estimate.contains("over the last 48 hours, you have about 5d 10h left"));
    QVERIFY(estimate.contains("26h of reading"));
    QVERIFY(estimate.contains("48 h on battery · 13.5% per day"));
    QVERIFY(capture(fixture, name + "-settings-battery-estimate"));
    QVERIFY(fixture.press("batteryDetailClose"));
    QTRY_VERIFY(!fixture.widget("batteryDetail"));
    for (const auto *cell : { "batteryWeek", "batteryMonth" }) {
        QVERIFY(fixture.press(cell));
        QTRY_VERIFY(fixture.visible("batteryDetailClose"));
        QCOMPARE(fixture.widget("batteryDetailTitle")->property("text"),
                 fixture.widget(cell)->property("text"));
        QVERIFY(fixture.press("batteryDetailClose"));
        QTRY_VERIFY(!fixture.widget("batteryDetail"));
    }
    for (const auto *row : { "batteryTotalStandby", "batteryStandby" }) {
        QVERIFY(revealSettingsOption(fixture, row));
        const int before = reports;
        QVERIFY(fixture.press(row));
        QTRY_VERIFY(fixture.visible("batteryDetailClose"));
        QCOMPARE(reports, before);
        QCOMPARE(fixture.widget("batteryDetailTitle")->property("text").toString(),
                 QString("Standby"));
        const auto text = fixture.widget("batteryDetailText")->property("text").toString();
        QVERIFY(text.contains("stays visible"));
        QVERIFY(text.contains("Since unplugging · "));
        QVERIFY(text.contains("Previous sessions · "));
        QVERIFY(text.contains("Overall · "));
        QVERIFY(!text.contains("%"));
        if (QString::fromLatin1(row) == "batteryStandby")
            QVERIFY(capture(fixture, name + "-settings-battery-standby"));
        QVERIFY(fixture.press("batteryDetailClose"));
        QTRY_VERIFY(!fixture.widget("batteryDetail"));
    }
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(fixture.visible("settingsBatteryInformation"));
    QVERIFY(!fixture.visible("settingsSearchMark"));
    QVERIFY(fixture.widget("settingsDebug")->isHidden());
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(fixture.visible("settingsPowerSavings"));

    QFile previous(diagnosticLogPath() + ".previous");
    QVERIFY(previous.open(QIODevice::WriteOnly));
    QVERIFY(previous.resize(1000000));
    previous.close();

    // System > Developer > Debug mode shows the Debug tab.
    QVERIFY(fixture.widget("settingsDebug")->isHidden());
    QVERIFY(revealSettingsOption(fixture, "settingsDebugMode"));
    QVERIFY(fixture.press("settingsDebugMode"));
    // A phone lists the sections: the tab shows once the list is back.
    QTRY_VERIFY(!fixture.widget("settingsDebug")->isHidden());
    QVERIFY(fixture.press("settingsDebug"));
    QTRY_VERIFY(fixture.visible("settingsDebugEvictCache"));
    // The storage facts arrive from the logging worker.
    auto *storage = static_cast<ui::CaptionButton *>(fixture.widget("settingsDebugStorage"));
    QTRY_VERIFY(!storage->caption().isEmpty());
    // Show a fixed 32 GB instead of the development disk's free space, as
    // the dictionary captures do. The cache size is the profile's own.
    const auto facts = QRegularExpression("^[0-9.]+ [GM]B FREE, CACHES ([0-9.]+ [GM]B)$")
                               .match(storage->caption());
    QVERIFY2(facts.hasMatch(), qPrintable(storage->caption()));
    storage->setCaption(
            strings::get("debug.storage_value").arg("32 GB", facts.captured(1)).toUpper());
    auto *log = static_cast<ui::CaptionButton *>(fixture.widget("settingsDebugClearLog"));
    QCOMPARE(log->caption(), QString("1.0 MB"));
    capturePages(fixture, name + "-settings-debug", "settingsOptions");
    QVERIFY(revealSettingsOption(fixture, "settingsDebugClearLog"));
    QVERIFY(fixture.press("settingsDebugClearLog"));
    QTRY_COMPARE(log->caption(), QString("0.0 MB"));
    QVERIFY(revealSettingsOption(fixture, "settingsDebugEvictCache"));
    QVERIFY(fixture.press("settingsDebugEvictCache"));
    QTRY_VERIFY(fixture.visible("cacheEviction"));
    QVERIFY(capture(fixture, name + "-settings-debug-eviction"));
    QVERIFY(fixture.press("cacheEvictionCancel"));
    QTRY_VERIFY(!fixture.widget("cacheEviction"));
    if (!fixture.visible("settingsSystem"))
        QVERIFY(fixture.press("settingsBack"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsSystemBooxRefresh"));
    QVERIFY(capture(fixture, name + "-settings-system-boox-row"));
    QVERIFY(fixture.press("settingsSystemBooxRefresh"));
    QTRY_VERIFY(fixture.visible("booxRefresh"));
    QVERIFY(capture(fixture, name + "-settings-system-boox"));
    QVERIFY(fixture.press("booxRefreshCancel"));
    QTRY_VERIFY(!fixture.widget("booxRefresh"));
    QCOMPARE(booxRequests, 0);
    QVERIFY(fixture.press("settingsSystemBooxRefresh"));
    QTRY_VERIFY(fixture.visible("booxRefreshConfirm"));
    QVERIFY(fixture.press("booxRefreshConfirm"));
    QTRY_COMPARE(booxRequests, 1);
}

void ScreenshotTests::automaticOpeningConfirmation_data()
{
    screenshotVariants();
}

void ScreenshotTests::automaticOpeningConfirmation()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, false, false, [](ReaderHostServices &services) {
        koboIntegrationSettings(services);
        services.display.setSystemGrayscale = [](bool) { };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(fixture.press("settingsAutomaticBookOpening"));
    QTRY_VERIFY(fixture.visible("settingsAutomaticBookOpeningConfirmation"));
    QVERIFY(capture(fixture,
                    screenshotVariant(preset, dark) + "-settings-automatic-opening-confirmation"));
    QVERIFY(fixture.press("settingsKeepAutomaticBookOpening"));
    QTRY_VERIFY(!fixture.visible("settingsAutomaticBookOpeningConfirmation"));
    QVERIFY(revealSettingsOption(fixture, "settingsShowKobaltLibrary"));
    auto *library = qobject_cast<QCheckBox *>(fixture.widget("settingsShowKobaltLibrary"));
    QVERIFY(library && library->isEnabled() && !library->isChecked());
    QVERIFY(fixture.press("settingsShowKobaltLibrary"));
    QTRY_VERIFY(library->isChecked() && library->isEnabled());
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-settings-library-visible"));
    QVERIFY(revealSettingsOption(fixture, "settingsSystemGrayscale"));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-settings-system-grayscale"));
    QVERIFY(fixture.press("settingsSystemGrayscale"));
    QTRY_VERIFY(fixture.visible("settingsGrayscaleConfirmation"));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-settings-grayscale-confirmation"));
    QVERIFY(fixture.press("settingsKeepColors"));
}
