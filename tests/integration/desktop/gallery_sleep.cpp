#include "suite.h"

#include "fixture.h"
#include "render/sleep_paint.h"

using namespace desktop_tests;

void ScreenshotTests::sleepGallery_data()
{
    screenshotVariants();
}

void ScreenshotTests::sleepGallery()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    QTemporaryDir wallpapers;
    QVERIFY(wallpapers.isValid());
    const auto state = std::make_shared<test::SleepPresentationState>();
    Fixture fixture(dark, false, false, true, false, false,
                    [state, folder = wallpapers.path()](ReaderHostServices &services) {
                        services.hardware.brand = ReaderBrand::Kobo;
                        services.lifecycle.sleepWallpaperDirectories = { folder };
                        services.display.presentation = [state](QWidget *) {
                            return std::make_unique<test::HostPresentation>(state);
                        };
                    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsSleepScreen"));
    const auto name = screenshotVariant(preset, dark);
    QVERIFY(capture(fixture, name + "-sleep-settings"));
    QVERIFY(revealSettingsOption(fixture, "settingsHideBookOnSleepScreen"));
    QVERIFY(fixture.press("settingsHideBookOnSleepScreen"));
    QVERIFY(capture(fixture, name + "-settings-book-privacy"));
    QVERIFY(fixture.press("settingsHideBookOnSleepScreen"));
    QVERIFY(revealSettingsOption(fixture, "settingsSleepScreen"));
    QVERIFY(fixture.press("settingsSleepScreen"));
    QTRY_VERIFY(fixture.visible("sleepGallery"));
    capturePages(fixture, name + "-sleep-gallery", "sleepGallery");
    while (fixture.widget("sleepGalleryPrevious")->isEnabled())
        QVERIFY(fixture.press("sleepGalleryPrevious"));
    QVERIFY(fixture.press("sleepFollowOrientation"));
    QVERIFY(capture(fixture, name + "-sleep-gallery-portrait"));
    QVERIFY(fixture.press("sleepFollowOrientation"));
    QVERIFY(capture(fixture, name + "-sleep-gallery-rotation"));
    auto *notice = fixture.widget("sleepOrientationNotice");
    QVERIFY(notice);
    notice->hide();
    // Capture the hidden greeting editor on Night, the last entry on page three.
    while (fixture.widget("sleepGalleryPrevious")->isEnabled())
        QVERIFY(fixture.press("sleepGalleryPrevious"));
    for (int page = 0; page < 2; ++page)
        QVERIFY(fixture.press("sleepGalleryNext"));
    auto *grid = fixture.widget("sleepGalleryGrid");
    QVERIFY(grid);
    const QPoint night(grid->width() * 3 / 4, grid->height() * 3 / 4);
    QTest::mousePress(grid, Qt::LeftButton, Qt::NoModifier, night);
    QTRY_VERIFY(fixture.visible("sleepGreeting"));
    QTest::mouseRelease(grid, Qt::LeftButton, Qt::NoModifier, night);

    QVERIFY(capture(fixture, name + "-sleep-greeting"));
    QVERIFY(fixture.press("sleepGreetingCancel"));
    // Holding Seal, the first entry on the second row of page two, arranges it.
    while (fixture.widget("sleepGalleryPrevious")->isEnabled())
        QVERIFY(fixture.press("sleepGalleryPrevious"));
    QVERIFY(fixture.press("sleepGalleryNext"));
    const QPoint seal(grid->width() / 4, grid->height() * 3 / 4);
    QTest::mousePress(grid, Qt::LeftButton, Qt::NoModifier, seal);
    QTRY_VERIFY(fixture.visible("sleepArrange"));
    QTest::mouseRelease(grid, Qt::LeftButton, Qt::NoModifier, seal);
    QVERIFY(capture(fixture, name + "-sleep-arrange"));
    QVERIFY(fixture.press("sleepEditorDone"));
    QTRY_VERIFY(!fixture.widget("sleepArrange"));
    // Custom is the second entry on page one. A tap opens its editor.
    QVERIFY(fixture.press("sleepGalleryPrevious"));
    QVERIFY(fixture.click(grid, QPoint(grid->width() * 3 / 4, grid->height() / 4)));
    QTRY_VERIFY(fixture.visible("sleepEditor"));
    QVERIFY(capture(fixture, name + "-sleep-custom"));
    QVERIFY(fixture.press("sleepEditorBackdropNext"));
    QVERIFY(fixture.press("sleepEditorStatusPrevious"));
    QCOMPARE(labelText(fixture, "sleepEditorStatus"), strings::get("sleep.status_random"));
    QVERIFY(capture(fixture, name + "-sleep-custom-random-status"));
    QVERIFY(fixture.press("sleepEditorDone"));
    QTRY_VERIFY(!fixture.widget("sleepEditor"));
    QVERIFY(capture(fixture, name + "-sleep-gallery-custom-random-status"));
    QVERIFY(fixture.click(grid, QPoint(grid->width() * 3 / 4, grid->height() / 4)));
    QTRY_VERIFY(fixture.visible("sleepEditorStatus"));
    QVERIFY(fixture.press("sleepEditorBackdropPrevious"));
    QVERIFY(fixture.press("sleepEditorStatusNext"));
    QVERIFY(fixture.press("sleepEditorHelp"));
    QTRY_VERIFY(fixture.visible("sleepWallpaperHelpPopup"));
    QVERIFY(capture(fixture, name + "-sleep-wallpaper-help"));
    QVERIFY(fixture.press("sleepWallpaperHelpClose"));
    QTRY_VERIFY(!fixture.visible("sleepWallpaperHelpPopup"));
    QVERIFY(fixture.press("sleepEditorSame"));
    QTRY_VERIFY(fixture.visible("sleepEditorPoweredOff"));
    QVERIFY(fixture.press("sleepEditorStatusNext"));
    QVERIFY(capture(fixture, name + "-sleep-custom-power-off"));
    QVERIFY(fixture.press("sleepEditorSame"));
    // Done saves Custom and returns to the list of lock screens.
    QVERIFY(fixture.press("sleepEditorDone"));
    QTRY_VERIFY(!fixture.visible("sleepEditor"));
    QVERIFY(fixture.visible("sleepGallery"));
    QVERIFY(fixture.press("sleepGalleryClose"));
    QVERIFY(revealSettingsOption(fixture, "settingsHideBookOnSleepScreen"));
    QVERIFY(fixture.press("settingsHideBookOnSleepScreen"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto shot = fixture.window.readerWindow()->powerScreenSnapshot();
    QCOMPARE(shot.mode, sleep::Mode::Plain);
    // A native power view fills the screen, including a phone's safe area.
    const auto screen = screenshotSize(preset);
    shot.image = shot.image.scaled(screen);
    QLabel preview;
    preview.resize(shot.image.size());
    preview.show();
    preview.setPixmap(QPixmap::fromImage(
            reader::sleepDesignImage(shot.image, shot, 67, reader::SleepStatus::Sleeping)));
    QVERIFY(capture(fixture, name + "-sleep-private", &preview));
    preview.setPixmap(QPixmap::fromImage(
            reader::sleepDesignImage(shot.image, shot, 67, reader::SleepStatus::PoweredOff)));
    QVERIFY(capture(fixture, name + "-power-off-private", &preview));
    // Each private design retains its own anonymous layout and progress.
    for (const auto design : sleep::designs) {
        // A private Custom screen is the private screen of its status.
        if (design == sleep::Design::Custom)
            continue;
        QJsonObject preferences;
        sleep::setDesign(preferences, design);
        auto privateShot = sleep::privateSnapshot(shot.image.size(), preferences, shot, true);
        preview.setPixmap(QPixmap::fromImage(reader::sleepDesignImage(
                privateShot.image, privateShot, 67, reader::SleepStatus::Sleeping)));
        QVERIFY(capture(fixture, name + "-sleep-private-" + sleep::value(design), &preview));
        preview.setPixmap(QPixmap::fromImage(reader::sleepDesignImage(
                privateShot.image, privateShot, 67, reader::SleepStatus::PoweredOff)));
        QVERIFY(capture(fixture, name + "-power-off-private-" + sleep::value(design), &preview));
    }
}

void ScreenshotTests::formattingWarning_data()
{
    screenshotVariants();
}

void ScreenshotTests::formattingWarning()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, true);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    formattingWarningTour(fixture, screenshotVariant(preset, dark));
}

void ScreenshotTests::memoryLimitWarning_data()
{
    screenshotVariants();
}

void ScreenshotTests::memoryLimitWarning()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, true);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    memoryLimitWarningTour(fixture, screenshotVariant(preset, dark));
}

void ScreenshotTests::textSample_data()
{
    screenshotVariants();
}

void ScreenshotTests::textSample()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    auto *preview = static_cast<reader::AppearancePreview *>(fixture.widget("appearancePreview"));
    QTRY_VERIFY_WITH_TIMEOUT(preview && preview->isVisible() && preview->showsSample()
                                     && previewSettled(fixture),
                             10000);
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-text-sample"));
}
