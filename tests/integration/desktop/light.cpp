#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/sliders/range_slider.h"
#include "suite.h"
#include "ui/style/widget_theme.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks brightness and warmth gestures with each feedback choice: queued commands, deferred notices and cancellation.
void DesktopTests::lightGestureFeedback_data()
{
    QTest::addColumn<int>("feedback");
    QTest::addColumn<bool>("warmth");
    QTest::addColumn<bool>("save");
    for (int feedback : { -1, 0, 1 })
        for (bool warmth : { false, true })
            for (bool save : { false, true })
                QTest::newRow(qPrintable(QString("%1-%2-%3").arg(feedback).arg(warmth).arg(save)))
                        << feedback << warmth << save;
}

void DesktopTests::lightGestureFeedback()
{
    QFETCH(int, feedback);
    QFETCH(bool, warmth);
    QFETCH(bool, save);
    auto light = std::make_shared<GestureLightState>();
    Fixture fixture(false, false, false, true, false, false, [light](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [light](QWidget *) {
            return std::make_unique<GestureLight>(light);
        };
    });
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    if (feedback >= 0)
        preferences["show_light_gesture_feedback"] = bool(feedback);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *notice = fixture.widget("brightnessNotice");
    auto *reader = fixture.window.readerWindow();
    QVERIFY(page && notice && page->brightnessEdge && page->warmthEdge);
    auto *feedbackTimer = reader->findChild<QTimer *>("lightFeedbackTimer");
    QVERIFY(feedbackTimer && feedbackTimer->isSingleShot());
    QCOMPARE(feedbackTimer->interval(), 150);
    platform::takeScreenCleanup(reader);
    LightFeedbackEvents events(reader, notice);
    QVERIFY(page->lightStarted(warmth));
    page->lightChanged(.1);
    page->lightChanged(.2);
    // Input queues a light command without changing the feedback widgets.
    QCOMPARE(warmth ? light->warmth : light->brightness, warmth ? 30 : 40);
    QVERIFY(!notice->isVisible());
    QCoreApplication::sendPostedEvents(reader);
    QCOMPARE(light->changes, 1);
    QVERIFY((warmth ? light->warmth : light->brightness) > (warmth ? 30 : 40));
    QVERIFY(!notice->isVisible());
    // Check the debounce without sleeping between inputs: a loaded runner
    // can turn a short wait into a real pause that should show feedback.
    QCOMPARE(feedbackTimer->isActive(), feedback != 0);
    for (int i = 0; i < 5; ++i) {
        page->lightChanged(i % 2 ? .1 : .2);
        QVERIFY(!feedbackTimer->isActive());
        QCoreApplication::sendPostedEvents(reader);
        QCOMPARE(feedbackTimer->isActive(), feedback != 0);
        QVERIFY(!notice->isVisible());
    }
    if (feedback != 0)
        QTRY_VERIFY(notice->isVisible());
    auto *value = notice->findChild<QLabel *>("lightSwipeValue");
    QVERIFY(value);
    const auto displayed = value->text();
    page->lightChanged(.1);
    QCoreApplication::sendPostedEvents(reader);
    QCOMPARE(warmth ? light->warmth : light->brightness, warmth ? 50 : 55);
    QCOMPARE(value->text(), displayed);
    // Release must not lose the last input or let a cancelled command run later.
    page->lightChanged(.3);
    page->lightChanged(.4);
    const int adjusted = warmth ? 90 : 100;
    if (warmth)
        QVERIFY(!light->automatic);
    platform::takeScreenCleanup(reader);
    page->lightFinished(save);
    QCOMPARE(warmth ? light->warmth : light->brightness, save ? adjusted : (warmth ? 30 : 40));
    QCOMPARE(warmth ? light->savedWarmth : light->savedBrightness, save ? adjusted : -1);
    if (warmth)
        QCOMPARE(light->automatic, !save);
    if (save && feedback != 0) {
        QTRY_COMPARE(value->text(), QString::number(adjusted) + '%');
        // Check the scheduled hide here. The quick swipe below measures
        // the actual time on screen for the same timer.
        auto *hide = reader->findChild<QTimer *>("brightnessHideTimer");
        QVERIFY(hide && hide->isActive() && hide->isSingleShot());
        QCOMPARE(hide->interval(), 1500);
        QCOMPARE(hide->timerType(), Qt::PreciseTimer);
        QVERIFY(runLightTimers(reader));
    }
    if (!save)
        QCOMPARE(platform::screenCleanupPending(reader), feedback != 0);
    QTRY_VERIFY(!notice->isVisible());
    // With no pop-up, neither release nor its delayed timer requests cleanup.
    if (feedback == 0) {
        QVERIFY(runLightTimers(reader));
        QVERIFY(!platform::screenCleanupPending(reader));
    }
    QCOMPARE(events.shows, feedback != 0 ? 1 : 0);
    QCOMPARE(events.hides, feedback != 0 ? 1 : 0);
    QCOMPARE(events.flashes, feedback != 0 ? 1 : 0);
    // Also finish before either the command or feedback has been delivered.
    const int original = warmth ? light->warmth : light->brightness;
    QVERIFY(page->lightStarted(warmth));
    page->lightChanged(-.2);
    page->lightFinished(save);
    const int final = save ? original - 30 : original;
    QCOMPARE(warmth ? light->warmth : light->brightness, final);
    if (warmth)
        QCOMPARE(light->automatic, !save);
    if (save && feedback != 0) {
        QTRY_VERIFY(notice->isVisible());
        QTRY_COMPARE(value->text(), QString::number(final) + '%');
        QTRY_VERIFY(!notice->isVisible());
        QVERIFY2(events.lastVisibleMilliseconds >= 1500,
                 "A quick swipe must show its final percentage for at least 1.5 seconds");
    } else {
        QVERIFY(runLightTimers(reader));
        QVERIFY(!notice->isVisible());
    }
    QCOMPARE(warmth ? light->warmth : light->brightness, final);
}

// An edge swipe stops at the saved lowest or highest level. A second
// swipe that starts there goes past it.
void DesktopTests::lightSwipeLimits()
{
    auto light = std::make_shared<GestureLightState>();
    Fixture fixture(false, false, false, true, false, false, [light](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [light](QWidget *) {
            return std::make_unique<GestureLight>(light);
        };
    });
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[swipeLimits::brightnessLowestKey] = 3;
    preferences[swipeLimits::brightnessHighestKey] = 80;
    preferences[swipeLimits::warmthLowestKey] = 10;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    const auto swipe = [&](bool warmth, double moved) {
        if (!page->lightStarted(warmth))
            return -1;
        page->lightChanged(moved);
        page->lightFinished(true);
        return warmth ? light->warmth : light->brightness;
    };
    // From 40%, a long swipe down stops at 3%. The next one turns the light off.
    QCOMPARE(swipe(false, -1), 3);
    QCOMPARE(light->savedBrightness, 3);
    QCOMPARE(swipe(false, -1), 0);
    // Up from 0%, it stops at 80%, then goes on to 100%.
    QCOMPARE(swipe(false, 1), 80);
    QCOMPARE(swipe(false, 1), 100);
    // A short swipe between the limits is unchanged.
    QCOMPARE(swipe(false, -.1), 85);
    // A light with coarse levels stops on the level nearest the limit,
    // 4% here. A swipe that starts there still goes past the limit.
    light->brightnessStep = 4;
    QCOMPARE(swipe(false, -1), 4);
    QCOMPARE(swipe(false, -1), 0);
    // Landing directly on the limit without overshoot still remembers the
    // limit when hardware rounding puts the level back on the near side.
    light->brightness = 40;
    QCOMPARE(swipe(false, -37.0 / 150.0), 4);
    QCOMPARE(swipe(false, -1), 0);
    // One tap on a button of the Light panel reaches the next coarse level.
    light->brightness = 40;
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLight"));
    QTRY_VERIFY(fixture.visible("lightPanel"));
    QVERIFY(fixture.press("brightnessMore"));
    QCOMPARE(light->savedBrightness, 44);
    QVERIFY(fixture.press("brightnessLess"));
    QCOMPARE(light->savedBrightness, 40);
    QVERIFY(fixture.press("navigationLight"));
    QVERIFY(fixture.press("readingPage"));
    light->brightnessStep = 1;
    // Warmth, in steps of 10%, stops at its own lowest level and has no highest.
    QCOMPARE(swipe(true, -1), 10);
    QCOMPARE(swipe(true, -1), 0);
    QCOMPARE(swipe(true, 1), 100);
    // On 24-level warmth, landing directly on 20% rounds to 5/24 (21%, near side).
    light->maximumWarmth = 24;
    light->warmth = 12;
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsSwipeLimits"));
    auto *row = static_cast<ui::CaptionButton *>(fixture.widget("settingsSwipeLimits"));
    QCOMPARE(row->caption(), strings::get("common.on").toUpper());
    QVERIFY(fixture.press("settingsSwipeLimits"));
    QTRY_VERIFY(fixture.visible("swipeLimitsDialog"));
    // Drag brightness high handle past low handle; it stops 1% above low.
    auto *slider = static_cast<ui::RangeSlider *>(fixture.widget("swipeLimitsBrightness"));
    const int y = slider->height() / 2;
    const int right = slider->width() - ui::metrics::control::sliderInset;
    QTest::mousePress(slider, Qt::LeftButton, {}, QPoint(right, y));
    QTest::mouseMove(slider, QPoint(0, y));
    QTest::mouseRelease(slider, Qt::LeftButton, {}, QPoint(0, y));
    QCOMPARE(slider->low(), 3);
    QCOMPARE(slider->high(), 4);
    // Cancel discards the drag.
    QVERIFY(fixture.press("swipeLimitsCancel"));
    QTRY_VERIFY(!fixture.visible("swipeLimitsDialog"));
    // Re-open, set warmth minimum to 20% via keypad, apply, and save Settings.
    QVERIFY(fixture.press("settingsSwipeLimits"));
    QTRY_VERIFY(fixture.visible("swipeLimitsDialog"));
    QVERIFY(fixture.press("swipeLimitsWarmthLow"));
    QTRY_VERIFY(fixture.visible("swipeLimitsKeypad"));
    QVERIFY(fixture.press("swipeLimitsKeypadKey1")); // 2
    QVERIFY(fixture.press("swipeLimitsKeypadKey10")); // 0
    QVERIFY(fixture.press("swipeLimitsKeypadSet"));
    QTRY_VERIFY(!fixture.widget("swipeLimitsKeypad"));
    QVERIFY(fixture.press("swipeLimitsApply"));
    QTRY_VERIFY(!fixture.visible("swipeLimitsDialog"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                         .value(swipeLimits::warmthLowestKey)
                         .toInt(),
                 20);
    // Swipe down from 50% (12/24) by -30% -> lands directly on 20% -> 5/24 (21%).
    // Next swipe down must still go past 20% to 0.
    QCOMPARE(swipe(true, -0.2), 5);
    QCOMPARE(swipe(true, -1), 0);
    // Restore defaults clears all limits and flips the row caption to Off.
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsRestoreDefaults"));
    QVERIFY(fixture.press("settingsRestoreDefaults"));
    QTRY_VERIFY(fixture.visible("settingsRestoreConfirmation"));
    QVERIFY(fixture.press("settingsConfirmDefaults"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsSwipeLimits"));
    QCOMPARE(static_cast<ui::CaptionButton *>(fixture.widget("settingsSwipeLimits"))->caption(),
             strings::get("common.off").toUpper());
}

// Checks that light gestures stay safe without light control, with gestures off and when light calls fail.
void DesktopTests::lightGestureUnavailable_data()
{
    QTest::addColumn<bool>("feedback");
    QTest::addColumn<QString>("failure");
    for (bool feedback : { false, true })
        for (const auto *failure : { "host", "disabled", "initialize", "warmth", "range",
                                     "brightness-write", "warmth-write" })
            QTest::newRow(qPrintable(QString("%1-%2").arg(feedback).arg(failure)))
                    << feedback << QString(failure);
}

void DesktopTests::lightGestureUnavailable()
{
    QFETCH(bool, feedback);
    QFETCH(QString, failure);
    auto light = std::make_shared<GestureLightState>();
    light->available = failure != "initialize";
    light->warmthSupported = failure != "warmth";
    light->maximumWarmth = failure == "range" ? 0 : 100;
    light->failChanges = failure.endsWith("-write");
    Fixture fixture(false, false, false, true, false, false,
                    [light, failure](ReaderHostServices &services) {
                        services.hardware.lightAvailable = [failure] { return failure != "host"; };
                        services.hardware.light = [light](QWidget *) {
                            return std::make_unique<GestureLight>(light);
                        };
                    });
    QVERIFY(fixture.prepared);
    QVERIFY(storage::writeJson(fixture.paths.preferences(),
                               { { "show_light_gesture_feedback", feedback },
                                 { "edge_light_gestures", failure != "disabled" } }));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    if (failure == "host" || failure == "disabled") {
        QVERIFY(!page->brightnessEdge && !page->warmthEdge);
    } else if (failure == "initialize" || failure == "warmth") {
        QVERIFY(!page->warmthEdge);
        QVERIFY(!page->lightStarted(true));
        if (failure == "initialize")
            QVERIFY(!page->lightStarted(false));
        else {
            QVERIFY(page->brightnessEdge);
            QVERIFY(page->lightStarted(false));
            page->lightChanged(.2);
            QCoreApplication::sendPostedEvents(fixture.window.readerWindow());
            QVERIFY(light->brightness > 40);
            if (feedback)
                QTRY_VERIFY(fixture.visible("brightnessNotice"));
            page->lightFinished(false);
        }
    } else {
        QVERIFY(page->lightStarted(failure != "brightness-write"));
        page->lightChanged(.2);
        QCoreApplication::sendPostedEvents(fixture.window.readerWindow());
        QVERIFY(runLightTimers(fixture.window.readerWindow()));
        QVERIFY(!fixture.visible("brightnessNotice"));
        page->lightFinished(false);
    }
    QCOMPARE(light->brightness, 40);
    QCOMPARE(light->warmth, 30);
    QCOMPARE(light->savedBrightness, -1);
    QCOMPARE(light->savedWarmth, -1);
    QVERIFY(!fixture.visible("brightnessNotice"));
}

// Checks the always-present Light dark-mode control, unsupported hosts, a busy writer and save failure.
void DesktopTests::lightDarkModeShortcut_data()
{
    QTest::addColumn<bool>("available");
    QTest::newRow("with-light") << true;
    QTest::newRow("without-light") << false;
}

void DesktopTests::lightDarkModeShortcut()
{
    QFETCH(bool, available);
    auto light = std::make_shared<GestureLightState>();
    Fixture fixture(false, false, false, true, false, false,
                    [light, available](ReaderHostServices &services) {
                        services.hardware.lightAvailable = [available] { return available; };
                        services.hardware.light = [light](QWidget *) {
                            return std::make_unique<GestureLight>(light);
                        };
                    });
    QVERIFY(fixture.prepared);
    if (!available) {
        auto saved = storage::readJson(fixture.paths.preferences());
        saved["light_dark_mode_shortcut"] = true;
        QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    }
    for (int pass = 0; pass < 2; ++pass) {
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE(opened.count(), 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(revealSettingsOption(fixture, "settingsDarkMode"));
        QVERIFY(!fixture.widget("lightDarkModeShortcut"));
        auto *dark = qobject_cast<QCheckBox *>(fixture.widget("settingsDarkMode"));
        QVERIFY(dark && dark->isVisible());
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(!fixture.visible("readingMenuControlsTop"));
        QVERIFY(fixture.press("readingPage"));
        if (available) {
            QVERIFY(!storage::readJson(fixture.paths.preferences())
                             .contains("light_dark_mode_shortcut"));
            QVERIFY(fixture.press("navigationLight"));
            QTRY_VERIFY(fixture.visible("lightPanel"));
            auto *toggle = qobject_cast<QCheckBox *>(fixture.widget("lightDarkMode"));
            QVERIFY(toggle);
            QVERIFY(toggle->isVisible());
            QCOMPARE(toggle->text(), strings::get("settings.dark_mode"));
            QCOMPARE(toggle->accessibleDescription(),
                     strings::get("settings.night_mode_description"));
            if (pass == 0) {
                QVERIFY(!toggle->isChecked());

                struct Gate
                {
                    QSemaphore release;
                    std::atomic_bool entered{ false };
                };

                auto gate = std::make_shared<Gate>();
                storage::RecordWriter blocker;
                auto unblock = qScopeGuard([gate] { gate->release.release(); });
                blocker.post(
                        [gate] {
                            gate->entered.store(true);
                            return gate->release.tryAcquire(1, 3000);
                        },
                        {});
                QTRY_VERIFY(gate->entered.load());
                QElapsedTimer clickTime;
                clickTime.start();
                QVERIFY(fixture.press("lightDarkMode"));
                QVERIFY2(clickTime.elapsed() < 1000,
                         "Dark mode waited for the profile writer on the GUI thread");
                QVERIFY(!fixture.state().value("dark_mode").toBool());
                // The row stays enabled and shows the choice while it
                // saves. A second tap in that time is ignored.
                QVERIFY(toggle->isEnabled() && toggle->isChecked());
                QVERIFY(fixture.press("lightDarkMode"));
                QTRY_VERIFY(toggle->isChecked());
                bool eventDelivered = false;
                QTimer::singleShot(0, [&] { eventDelivered = true; });
                QTRY_VERIFY(eventDelivered);
                gate->release.release();
                QTRY_VERIFY(fixture.state().value("dark_mode").toBool());
                QTRY_VERIFY(!fixture.state().value("busy").toBool());
                QVERIFY(toggle->isChecked());
                QVERIFY(dark->isChecked());
                QVERIFY(kobalt::ui::WidgetTheme::locallyDark(fixture.window.readerWindow()));
                QVERIFY(fixture.press("lightDarkMode"));
                QTRY_VERIFY(!fixture.state().value("dark_mode").toBool());
                QTRY_VERIFY(!fixture.state().value("busy").toBool());
                {
                    BlockedFile blocked(fixture.paths.preferences());
                    QVERIFY(blocked.active());
                    QVERIFY(fixture.press("lightDarkMode"));
                    QTRY_VERIFY(fixture.visible("settingsWriteError"));
                    // There is no Settings draft to drop here.
                    QVERIFY(!fixture.widget("settingsWriteErrorDiscard"));
                    // A failed save keeps dark mode for this session.
                    QTRY_VERIFY(fixture.state().value("dark_mode").toBool());
                    QVERIFY(toggle->isChecked());
                    QVERIFY(blocked.restore());
                }
                QVERIFY(fixture.press("settingsWriteErrorConfirm"));
                QTRY_VERIFY(!fixture.state().value("busy").toBool());
                QVERIFY(fixture.press("lightDarkMode"));
                QTRY_VERIFY(!fixture.state().value("dark_mode").toBool());
                QTRY_VERIFY(!fixture.state().value("busy").toBool());
            }
            QVERIFY(fixture.press("navigationLight"));
            QTRY_VERIFY(!fixture.visible("lightPanel"));
        }
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(revealSettingsOption(fixture, "settingsDarkMode"));
        QVERIFY(!dark->isChecked());
        QVERIFY(fixture.press("settingsDarkMode"));
        QTRY_VERIFY(fixture.state().value("dark_mode").toBool());
        QTRY_VERIFY(dark->isEnabled());
        QVERIFY(dark->isChecked());
        QCOMPARE(qobject_cast<QCheckBox *>(fixture.widget("lightDarkMode"))->isChecked(), true);
        QVERIFY(!storage::readJson(fixture.paths.preferences()).value("dark_mode").toBool());
        QVERIFY(fixture.press("settingsDarkMode"));
        QTRY_VERIFY(!fixture.state().value("dark_mode").toBool());
        QTRY_VERIFY(dark->isEnabled());
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(!fixture.window.readerWindow());
    }
}

// Checks that the saved choice blocks only warmth swipes on hosts with and without a schedule.
void DesktopTests::settingsDisableWarmthSwipes_data()
{
    QTest::addColumn<bool>("scheduleSupported");
    QTest::addColumn<bool>("scheduleEnabled");
    QTest::newRow("schedule-on") << true << true;
    QTest::newRow("schedule-off") << true << false;
    QTest::newRow("no-schedule") << false << false;
}

void DesktopTests::settingsDisableWarmthSwipes()
{
    QFETCH(bool, scheduleSupported);
    QFETCH(bool, scheduleEnabled);
    auto light = std::make_shared<GestureLightState>();
    light->warmthScheduleSupported = scheduleSupported;
    light->automatic = scheduleEnabled;
    Fixture fixture(false, false, false, true, false, false, [light](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [light](QWidget *) {
            return std::make_unique<GestureLight>(light);
        };
    });
    QVERIFY(fixture.prepared);
    for (bool disableSwipes : { true, false }) {
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE(opened.count(), 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealNitpick(fixture, "settingsDisableWarmthSwipes"));
        auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsDisableWarmthSwipes"));
        QVERIFY(option && option->isEnabled());
        QCOMPARE(option->isChecked(), !disableSwipes);
        QVERIFY(fixture.press("settingsDisableWarmthSwipes"));
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("disable_warmth_swipes"),
                     QJsonValue(disableSwipes));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
        auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        QVERIFY(page->brightnessEdge);
        QCOMPARE(page->warmthEdge, !disableSwipes);
        QCOMPARE(light->automatic, scheduleEnabled);
        const auto swipeUp = [&](int x) {
            return fixture.drag(page, QPoint(x, page->height() * 3 / 4),
                                QPoint(x, page->height() / 8));
        };
        QVERIFY(swipeUp(page->width() * 9 / 10));
        if (disableSwipes) {
            QCOMPARE(light->warmth, 30);
            QCOMPARE(light->savedWarmth, -1);
            QCOMPARE(light->automatic, scheduleEnabled);
            QVERIFY(swipeUp(page->width() / 10));
            QTRY_VERIFY(light->savedBrightness > 40);
        } else {
            QTRY_VERIFY(light->savedWarmth > 30);
        }
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationLight"));
        QTRY_VERIFY(fixture.visible("lightPanel"));
        for (const auto *name : { "warmth", "warmthValue", "warmthLess", "warmthMore" }) {
            const auto *widget = fixture.widget(name);
            QVERIFY(widget && widget->isVisible() && widget->isEnabled());
        }
        QVERIFY(fixture.visible("brightness"));
        auto *tip = qobject_cast<QLabel *>(fixture.widget("lightSwipeTip"));
        QVERIFY(tip);
        QCOMPARE(tip->text(),
                 strings::get(disableSwipes ? "light_panel.brightness_swipe_hint"
                                            : "light_panel.swipe_hint"));
        auto *schedule = qobject_cast<QCheckBox *>(fixture.widget("automaticWarmth"));
        QVERIFY(schedule);
        QCOMPARE(schedule->isVisible(), scheduleSupported);
        QCOMPARE(schedule->isChecked(), disableSwipes && scheduleEnabled);
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(!fixture.window.readerWindow());
    }
}

// Checks that the light feedback setting persists after reopening, leaves edge gestures on, and then shows the notice.
void DesktopTests::lightGestureFeedbackPersistence()
{
    auto light = std::make_shared<GestureLightState>();
    Fixture fixture(false, false, false, true, false, false, [light](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [light](QWidget *) {
            return std::make_unique<GestureLight>(light);
        };
    });
    QVERIFY(fixture.prepared);
    for (bool feedback : { false, true }) {
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE(opened.count(), 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsControls"));
        QVERIFY(revealSettingsOption(fixture, "settingsLightGestureFeedback"));
        auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsLightGestureFeedback"));
        auto *edge = qobject_cast<QCheckBox *>(fixture.widget("settingsEdgeLight"));
        QVERIFY(option && edge && edge->isChecked());
        QCOMPARE(option->isChecked(), !feedback);
        QVERIFY(fixture.press("settingsLightGestureFeedback"));
        QCOMPARE(option->isChecked(), feedback);
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_COMPARE(
                storage::readJson(fixture.paths.preferences()).value("show_light_gesture_feedback"),
                QJsonValue(feedback));
        QVERIFY(storage::readJson(fixture.paths.preferences())
                        .value("edge_light_gestures")
                        .toBool());
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(!fixture.window.readerWindow());
    }
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page->lightStarted(false));
    page->lightChanged(.1);
    QTRY_VERIFY(fixture.visible("brightnessNotice"));
    page->lightFinished(false);
}
