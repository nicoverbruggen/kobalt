#include "ui/controls/buttons/caption_button.h"
#include "suite.h"

#include "fixture.h"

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
        auto *start = fixture.window.findChild<standalone::StartScreen *>();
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
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-stats-activity-hidden-entry"));
}

void ScreenshotTests::standbySettings_data()
{
    screenshotVariants();
}

void ScreenshotTests::standbySettings()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, false, false, [](ReaderHostServices &services) {
        services.integrations.automaticBookOpening = [] { return true; };
        services.integrations.setAutomaticBookOpening = [](bool, std::function<void(bool)> done) {
            done(true);
        };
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
    QFile previous(diagnosticLogPath() + ".previous");
    QVERIFY(previous.open(QIODevice::WriteOnly));
    QVERIFY(previous.resize(1000000));
    previous.close();

    // System > Developer > Debug mode shows the Debug tab.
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
}

void ScreenshotTests::automaticOpeningConfirmation_data()
{
    screenshotVariants();
}

void ScreenshotTests::automaticOpeningConfirmation()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    // A Kobo host supplies the reader choice. The desktop app has none.
    Fixture fixture(dark, false, false, true, false, false, [](ReaderHostServices &services) {
        services.integrations.automaticBookOpening = [] { return true; };
        services.integrations.setAutomaticBookOpening = [](bool, std::function<void(bool)> done) {
            done(true);
        };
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
}
