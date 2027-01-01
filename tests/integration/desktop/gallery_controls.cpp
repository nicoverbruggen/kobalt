#include "ui/controls/sliders/range_slider.h"
#include "ui/controls/buttons/caption_button.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void ScreenshotTests::annotationPageEnd_data()
{
    screenshotVariants();
}

void ScreenshotTests::annotationPageEnd()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkAnnotationPageEndMenu(preset, dark);
}

void ScreenshotTests::annotationPageEndVertical_data()
{
    screenshotVariants();
}

void ScreenshotTests::annotationPageEndVertical()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkAnnotationPageEndMenu(preset, dark, true);
}

void ScreenshotTests::androidBrightness_data()
{
    screenshotVariants();
}

void ScreenshotTests::androidBrightness()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkAndroidBrightness(preset, dark, true, true);
}

void ScreenshotTests::resourceFolders_data()
{
    screenshotVariants();
}

void ScreenshotTests::resourceFolders()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkResourceFolders(preset, dark);
}

void ScreenshotTests::customPinnedBookmarks_data()
{
    screenshotVariants();
}

void ScreenshotTests::customPinnedBookmarks()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkCustomPinnedBookmarks(preset, dark);
}

void ScreenshotTests::buttonMappingUnavailable_data()
{
    screenshotVariants();
}

void ScreenshotTests::buttonMappingUnavailable()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, false, false, [](ReaderHostServices &services) {
        services.hardware.pageButtons = [] { return false; };
        services.hardware.buttonControls = [] { return pageButtons::Buttons{}; };
    });
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(fixture.widget("settingsButtonControls")->isHidden());
    QVERIFY(revealSettingsOption(fixture, "settingsTapZones"));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-button-controls-unavailable"));
    QVERIFY(fixture.press("settingsTapZones"));
    QTRY_VERIFY(fixture.visible("settingsTapZonesPopup"));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-tap-zones"));
}

void ScreenshotTests::buttonMapping_data()
{
    screenshotVariants();
}

void ScreenshotTests::buttonMapping()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    const bool volume = preset == 3 || preset == 5;
    Fixture fixture(dark, false, false, true, false, false, [volume](ReaderHostServices &services) {
        services.hardware.pageButtons = [] { return true; };
        services.hardware.buttonControls = [volume] {
            return volume ? pageButtons::volume(3) : pageButtons::paging();
        };
    });
    selectPreview(fixture, preset);
    ::buttonMapping(fixture, screenshotVariant(preset, dark), volume);
}

void ScreenshotTests::swipeLimitsDialog_data()
{
    screenshotVariants();
}

// The edge swipe limits dialog in Nitpicks, with and without a warmth
// light, and the keypad that types a value.
void ScreenshotTests::swipeLimitsDialog()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    const auto variant = screenshotVariant(preset, dark);
    for (const bool warmth : { true, false }) {
        auto light = std::make_shared<GestureLightState>();
        light->warmthSupported = warmth;
        Fixture fixture(dark, false, false, true, false, false,
                        [light](ReaderHostServices &services) {
                            services.hardware.lightAvailable = [] { return true; };
                            services.hardware.light = [light](QWidget *) {
                                return std::make_unique<GestureLight>(light);
                            };
                        });
        QVERIFY(fixture.prepared);
        selectPreview(fixture, preset);
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealNitpick(fixture, "settingsSwipeLimits"));
        if (warmth)
            QVERIFY(capture(fixture, variant + "-settings-swipe-limits-row"));
        QVERIFY(fixture.press("settingsSwipeLimits"));
        QTRY_VERIFY(fixture.visible("swipeLimitsDialog"));
        // A short screen, as in landscape, pages the card.
        QCOMPARE(fixture.widget("swipeLimitsWarmth") != nullptr, warmth);
        capturePages(
                fixture,
                variant + (warmth ? "-settings-swipe-limits" : "-settings-swipe-limits-brightness"),
                "swipeLimitsDialog");
        const auto firstPage = [&] {
            while (fixture.visible("swipeLimitsDialogPrevious")
                   && fixture.widget("swipeLimitsDialogPrevious")->isEnabled())
                if (!fixture.press("swipeLimitsDialogPrevious"))
                    return false;
            return QTest::qWaitFor([&] { return fixture.visible("swipeLimitsBrightness"); });
        };
        QVERIFY(firstPage());
        auto *slider = static_cast<ui::RangeSlider *>(fixture.widget("swipeLimitsBrightness"));
        if (!warmth) {
            // A drag of the high handle past the low one stops one step after it.
            const int y = slider->height() / 2;
            const int right = slider->width() - ui::metrics::control::sliderInset;
            QTest::mousePress(slider, Qt::LeftButton, {}, QPoint(right, y));
            QTest::mouseMove(slider, QPoint(0, y));
            QTest::mouseRelease(slider, Qt::LeftButton, {}, QPoint(0, y));
            QCOMPARE(slider->low(), 0);
            QCOMPARE(slider->high(), 1);
            QVERIFY(fixture.press("swipeLimitsCancel"));
            QTRY_VERIFY(!fixture.visible("swipeLimitsDialog"));
            continue;
        }
        // Type 1% as the lowest brightness on the keypad.
        QVERIFY(fixture.press("swipeLimitsBrightnessLow"));
        QTRY_VERIFY(fixture.visible("swipeLimitsKeypad"));
        // The keypad stays above the dialog that opened it.
        {
            auto *keypad = fixture.widget("swipeLimitsKeypad");
            auto *reader = fixture.window.readerWindow();
            auto *top = reader->childAt(keypad->mapTo(reader, keypad->rect().center()));
            QVERIFY(top && (top == keypad || keypad->isAncestorOf(top)));
        }
        QVERIFY(fixture.press("swipeLimitsKeypadKey0"));
        QVERIFY(capture(fixture, variant + "-settings-swipe-limits-keypad"));
        QVERIFY(fixture.press("swipeLimitsKeypadSet"));
        QTRY_VERIFY(!fixture.widget("swipeLimitsKeypad"));
        // And 80% as the highest.
        QVERIFY(firstPage());
        QVERIFY(fixture.press("swipeLimitsBrightnessHigh"));
        QTRY_VERIFY(fixture.visible("swipeLimitsKeypad"));
        QVERIFY(fixture.press("swipeLimitsKeypadKey7"));
        QVERIFY(fixture.press("swipeLimitsKeypadKey10"));
        QVERIFY(fixture.press("swipeLimitsKeypadSet"));
        QTRY_VERIFY(!fixture.widget("swipeLimitsKeypad"));
        QCOMPARE(slider->low(), 1);
        QCOMPARE(slider->high(), 80);
        QVERIFY(firstPage());
        capturePages(fixture, variant + "-settings-swipe-limits-moved", "swipeLimitsDialog");
        QVERIFY(fixture.press("swipeLimitsApply"));
        QTRY_VERIFY(!fixture.visible("swipeLimitsDialog"));
        QCOMPARE(static_cast<ui::CaptionButton *>(fixture.widget("settingsSwipeLimits"))->caption(),
                 strings::get("common.on").toUpper());
        // Settings saves the limits when it closes.
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_VERIFY(storage::readJson(fixture.paths.preferences())
                            .value(swipeLimits::brightnessHighestKey)
                            .toInt()
                    == 80);
        const auto saved = storage::readJson(fixture.paths.preferences());
        QCOMPARE(saved.value(swipeLimits::brightnessLowestKey).toInt(), 1);
        QVERIFY(!saved.contains(swipeLimits::warmthLowestKey));
    }
}

void ScreenshotTests::nitpicksMenuSwipe_data()
{
    screenshotVariants();
}

void ScreenshotTests::nitpicksMenuSwipe()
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
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    const auto variant = screenshotVariant(preset, dark);
    QVERIFY(revealSettingsOption(fixture, "settingsHideBookOnSleepScreen"));
    QVERIFY(capture(fixture, variant + "-settings-sleep-and-wake"));
    QVERIFY(revealSettingsOption(fixture, "settingsNitpicks"));
    QVERIFY(capture(fixture, variant + "-settings-engine-after-nitpicks"));
    QVERIFY(revealSettingsOption(fixture, "settingsRendering"));
    QVERIFY(capture(fixture, variant + "-settings-system-developer"));
    QVERIFY(revealNitpick(fixture, "settingsMenuGesture"));
    capturePages(fixture, variant + "-settings-nitpicks-sections", "settingsOptions");
    QVERIFY(revealNitpick(fixture, "settingsKeepFootnotesTogether"));
    QVERIFY(fixture.press("settingsKeepFootnotesTogether"));
    QVERIFY(capture(fixture, variant + "-settings-keep-footnotes-together"));
    QVERIFY(fixture.press("settingsKeepFootnotesTogether"));
    QVERIFY(revealNitpick(fixture, "settingsMenuReadingTime"));
    QVERIFY(capture(fixture, variant + "-settings-menu-reading-time"));
    QVERIFY(fixture.press("settingsMenuReadingTime"));
    QTRY_VERIFY(fixture.visible("settingsMenuReadingTimePopup"));
    capturePages(fixture, variant + "-settings-menu-reading-time-choices",
                 "settingsMenuReadingTime");
    QVERIFY(fixture.press("settingsMenuReadingTime_session"));
    QTRY_VERIFY(!fixture.visible("settingsMenuReadingTimePopup"));
    QVERIFY(revealNitpick(fixture, "settingsMenuGesture"));
    const auto name = variant + "-settings-menu-swipe";
    QVERIFY(capture(fixture, name));
    QVERIFY(fixture.press("settingsMenuGesture"));
    QTRY_VERIFY(fixture.visible("settingsMenuGesturePopup"));
    capturePages(fixture, name + "-choices", "settingsMenuGesture");
    QVERIFY(fixture.press("menuGesture_tap_or_swipe"));
    QTRY_VERIFY(!fixture.widget("settingsMenuGesturePopup"));
    QVERIFY(capture(fixture, name + "-enabled"));
}

void ScreenshotTests::fineTypography_data()
{
    screenshotVariants();
}

// The Nitpicks row, the text controls with it on, and a page with overlapping lines and a highlight.
void ScreenshotTests::fineTypography()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);

    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsAnnotationInteraction"));
    QVERIFY(fixture.press("settingsAnnotationInteraction"));
    QTRY_VERIFY(fixture.visible("settingsAnnotationInteraction_quick"));
    QVERIFY(fixture.press("settingsAnnotationInteraction_quick"));
    QTRY_VERIFY(!fixture.visible("settingsAnnotationInteractionPopup"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsFineTypography"));
    QVERIFY(fixture.press("settingsFineTypography"));
    QVERIFY(capture(fixture, name + "-settings-fine-typography"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));

    const auto setSpacing = [&](int stop) {
        auto *slider = fixture.widget("lineSpacing");
        const int inset = ui::metrics::control::sliderInset;
        return fixture.click(slider,
                             { inset + qRound((slider->width() - 2 * inset) * stop / 11.),
                               slider->height() / 2 })
                && QTest::qWaitFor([&] { return previewSettled(fixture); }, 5000);
    };
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("lineSpacing"));
    const auto target = strings::get("reader.text_size_value").arg(QStringLiteral("8.75"));
    for (int step = 0; step < 24 && labelText(fixture, "textSizeValue") != target; ++step)
        QVERIFY(fixture.press("appearanceSmaller"));
    QCOMPARE(labelText(fixture, "textSizeValue"), target);
    QVERIFY(setSpacing(1));
    QVERIFY(capture(fixture, name + "-text-fine"));
    QVERIFY(setSpacing(0));
    // The panel can cover the middle of the page, so its tab closes it first.
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(!fixture.visible("lineSpacing"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.readingReady());

    const auto points = fixture.wordPoints(13);
    QCOMPARE(points.size(), 13);
    const auto first = points[0], last = points[12];
    QVERIFY(first.x() >= 0 && last.x() >= 0);
    QVERIFY(fixture.drag(fixture.widget("readingPage"), first, last, true));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    auto *annotate = qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"));
    QVERIFY(annotate);
    QTRY_VERIFY(!annotate->isChecked() && !fixture.visible("annotationPopover"));
    QVERIFY(capture(fixture, name + "-text-tight-lines"));
}

void ScreenshotTests::swipeChoices_data()
{
    screenshotVariants();
}

void ScreenshotTests::swipeChoices()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, false, false, [preset](ReaderHostServices &services) {
        services.hardware.pageButtons = [preset] { return preset == 2; };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    ::swipeChoices(fixture, screenshotVariant(preset, dark));
}

void ScreenshotTests::illustratedNavigation_data()
{
    screenshotVariants();
}

void ScreenshotTests::illustratedNavigation()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    ::illustratedNavigation(fixture, screenshotVariant(preset, dark));
}

void ScreenshotTests::chapterGroups_data()
{
    screenshotVariants();
}

void ScreenshotTests::chapterGroups()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    ::chapterGroups(fixture, screenshotVariant(preset, dark));
}
