#include "ui/controls/options/described_option.h"
#include "ui/controls/buttons/caption_button.h"
#include "suite.h"
#include "app/reader/settings/pages/zen_page.h"
#include "app/reader/settings/settings_panel.h"
#include <QStackedWidget>

#include "fixture.h"
#include "composition.h"

using namespace desktop_tests;

void DesktopTests::settingsSearch_data()
{
    QTest::addColumn<int>("preset");
    QTest::newRow("reader") << 1;
    QTest::newRow("libra") << 2;
    QTest::newRow("phone") << 3;
    QTest::newRow("landscape") << 5;
}

// A result navigates to the matching row without pressing it or changing its value.
void DesktopTests::settingsSearch()
{
    QFETCH(int, preset);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsSearch"));
    QVERIFY(!fixture.widget("settingsSearchQuery"));
    // Inspect the opening before Qt delivers the first paint. Back must
    // cancel this pass even when another search opens immediately.
    auto *openSearch = qobject_cast<QAbstractButton *>(fixture.widget("settingsSearch"));
    QVERIFY(openSearch);
    openSearch->click();
    QVERIFY(fixture.visible("settingsSearchQuery"));
    QVERIFY(!fixture.widget("settingsDefaultFont"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("settingsSearchQuery"));
    QVERIFY(query);
    query->setText("recent books");
    QVERIFY(!fixture.visible("settingsSearchResult0"));
    auto *back = qobject_cast<QAbstractButton *>(fixture.widget("settingsSearchBack"));
    QVERIFY(back);
    back->click();
    openSearch->click();
    QVERIFY(query->text().isEmpty());
    query->setText("publisher page");
    query->setText("recent books");
    QTRY_VERIFY(fixture.visible("settingsSearchResult0"));
    auto *first = qobject_cast<QPushButton *>(fixture.widget("settingsSearchResult0"));
    QVERIFY(first);
    QCOMPARE(first->text(), strings::get("settings.hidden_features"));
    query->setText(strings::get("settings.ruled_lines"));
    QCOMPARE(first->text(), strings::get("settings.ruled_lines"));
    QVERIFY(first->accessibleDescription().startsWith(strings::get("settings.styling")));
    QVERIFY(!fixture.visible("settingsSearchResult1"));
    QVERIFY(!fixture.visible("settingsSearchNext"));
    QVERIFY(!fixture.widget("settingsDebugClearCaches"));
    query->setText("clear all caches");
    QVERIFY(!fixture.visible("settingsSearchResult0"));
    QVERIFY(fixture.visible("settingsSearchMessage"));
    QVERIFY(fixture.press("settingsSearchClear"));
    QVERIFY(query->text().isEmpty());
    query->setText("page");
    QTRY_VERIFY(fixture.visible("settingsSearchNext"));
    composeText(query, " ");
    QVERIFY(fixture.press("settingsSearchSubmit"));
    QCOMPARE(query->text(), QString("page "));
    QTRY_VERIFY(fixture.visible("settingsSearchNext"));
    QVERIFY(fixture.press("settingsSearchNext"));
    QVERIFY(fixture.widget("settingsSearchPrevious")->isEnabled());
    query->setText("   KOBALT  lgoo ");
    QVERIFY(!fixture.visible("settingsSearchNext"));
    QVERIFY(first->isVisible());
    QCOMPARE(first->text(), strings::get("settings.opening_cover"));
    QVERIFY(first->accessibleDescription().contains(strings::get("settings.section_nitpicks")));
    const auto onPage = [&](const char *name) {
        auto *row = fixture.widget(name);
        auto *clip = fixture.widget("settingsPageClip");
        return row && row->isVisible() && clip->isAncestorOf(row)
                && clip->rect().contains(QRect(row->mapTo(clip, QPoint()), row->size()));
    };
    auto *cover = qobject_cast<QCheckBox *>(fixture.widget("settingsHideOpeningCover"));
    QVERIFY(cover && !cover->isChecked());
    QVERIFY(fixture.press("settingsSearchResult0"));
    QTRY_VERIFY(onPage("settingsHideOpeningCover"));
    auto *mark = fixture.widget("settingsSearchMark");
    QVERIFY(mark && mark->isVisible());
    QVERIFY(mark->testAttribute(Qt::WA_TransparentForMouseEvents));
    QVERIFY(!mark->autoFillBackground());
    const auto target = QRect(cover->mapTo(mark->parentWidget(), QPoint()), cover->size());
    QVERIFY(mark->parentWidget()->rect().contains(mark->geometry()));
    QVERIFY(mark->geometry().intersects(target.adjusted(0, -1, 0, 1)));
    if (preset == 2) {
        QCOMPARE(mark->geometry().bottom(), target.center().y());
        QVERIFY(mark->geometry().center().x() > target.center().x());
        // Nickel gives a transparent widget a transparent Window role. The
        // caption still needs solid letters inside the black block.
        auto palette = mark->palette();
        palette.setColor(QPalette::Window, Qt::transparent);
        mark->setPalette(palette);
        const auto image = mark->grab().toImage();
        int letters = 0;
        for (int y = ui::px(10); y < ui::px(40); ++y)
            for (int x = ui::px(14); x < image.width() - ui::px(14); ++x)
                if (qGray(image.pixel(x, y)) > 200)
                    ++letters;
        QVERIFY(letters > 50);
    }
    QVERIFY(!cover->isChecked());
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(onPage("settingsNitpicks"));
    QVERIFY(!fixture.visible("settingsSearchMark"));
    QVERIFY(fixture.press("settingsSearch"));
    QVERIFY(query->text().isEmpty());
    query->setText("recent books");
    QTRY_COMPARE(first->text(), strings::get("settings.hidden_features"));
    QVERIFY(fixture.press("settingsSearchResult0"));
    QTRY_VERIFY(onPage("settingsDisabledFeatures"));
    QVERIFY(fixture.visible("settingsSearchMark"));
    QVERIFY(fixture.press("settingsSearch"));
    QVERIFY(!fixture.visible("settingsSearchMark"));
    query->setText("hybrid engine");
    QTRY_COMPARE(first->text(), strings::get("settings.pagination"));
    QVERIFY(first->accessibleDescription().contains(
            strings::get("settings.section_power_savings")));
    QVERIFY(fixture.press("settingsSearchResult0"));
    QTRY_VERIFY(onPage("settingsPagination"));
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(onPage("settingsPowerSavings"));
    QVERIFY(fixture.press("settingsSearch"));
    query->setText("letter spacng");
    QTRY_COMPARE(first->text(), strings::get("settings.justification_tracking"));
    query->setText("wraper margins");
    QVERIFY(fixture.press("settingsSearchResult0"));
    QTRY_VERIFY(onPage("settingsNormalizationWrapperMargins"));
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(onPage("settingsBeautifierSettings"));
    QVERIFY(fixture.press("settingsSearch"));
    query->setText("footer font weight");
    QTRY_VERIFY(fixture.visible("settingsSearchResult0"));
    QVERIFY(fixture.press("settingsSearchResult0"));
    QTRY_VERIFY(onPage("settingsHeaderFooterWeight"));
    QVERIFY(fixture.visible("settingsSearchMark"));
    // Only the rail puts a rule on the left edge of the page.
    const auto edgeRule = [&] {
        auto *viewport = fixture.widget("settingsViewport");
        const auto image = viewport->grab().toImage();
        return image.pixelColor(0, image.height() - 1)
                != viewport->palette().color(QPalette::Window);
    };
    QVERIFY(!fixture.visible("settingsRail") && !edgeRule());
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(onPage("settingsTheming"));
    QCOMPARE(edgeRule(), fixture.visible("settingsRail"));
    QVERIFY(fixture.press("settingsSearch"));
    query->setText("dakr mode");
    QTRY_COMPARE(first->text(), strings::get("settings.dark_mode"));
    QVERIFY(fixture.press("settingsSearchResult0"));
    QTRY_VERIFY(onPage("settingsDarkMode"));
    auto *dark = qobject_cast<QCheckBox *>(fixture.widget("settingsDarkMode"));
    QVERIFY(dark && !dark->isChecked());
    QVERIFY(fixture.visible("settingsSearchMark"));
    QVERIFY(fixture.click(dark));
    QVERIFY(dark->isChecked());
    QVERIFY(!fixture.visible("settingsSearchMark"));
    QVERIFY(fixture.click(dark));
    QVERIFY(fixture.press("settingsSearch"));
    query->setText("font");
    QVERIFY(fixture.press("settingsSearchBack"));
    QTRY_VERIFY(onPage("settingsDarkMode"));
    QVERIFY(fixture.press("settingsSearch"));
    query->setText(strings::get("text_presets.restore"));
    QTRY_VERIFY(fixture.visible("settingsSearchResult0"));
    QVERIFY(fixture.press("settingsSearchResult0"));
    QTRY_VERIFY(onPage("settingsRestorePresets"));
    QVERIFY(!fixture.visible("settingsRestorePresetsConfirmation"));
    auto *pages = qobject_cast<QStackedWidget *>(fixture.widget("settingsPages"));
    QVERIFY(pages);
    auto *sync =
            dynamic_cast<reader::KosyncPage *>(pages->widget(int(reader::SettingsPage::Kosync)));
    QVERIFY(sync);
    int visits = 0;
    sync->tabOpened = [&] { ++visits; };
    QVERIFY(fixture.press("settingsSearch"));
    query->setText(strings::get("kosync.server"));
    QTRY_VERIFY(fixture.visible("settingsSearchResult0"));
    QCOMPARE(visits, 0);
    QVERIFY(fixture.press("settingsSearchResult0"));
    QTRY_VERIFY(onPage("kosyncServer"));
    QCOMPARE(visits, 1);
    sync->tabOpened = {};
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
}

void DesktopTests::settingsLazyPages_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("phone");
    QTest::newRow("light") << false << false;
    QTest::newRow("dark") << true << false;
    QTest::newRow("phone-dark") << true << true;
}

void DesktopTests::settingsLazyPages()
{
    QFETCH(bool, dark);
    QFETCH(bool, phone);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, phone ? 3 : 1);
    auto settings = storage::readJson(fixture.paths.preferences());
    settings["edge_light_gestures"] = false;
    settings["show_light_gesture_feedback"] = false;
    settings["minimal_annotation_mode"] = true;
    settings["save_looked_up_words"] = false;
    settings["disable_reader_standby"] = true;
    settings["paragraph_spacing"] = 50;
    settings["default_font_face"] = "NV Bitter";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), settings));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsControls"));
    QVERIFY(fixture.widget("settingsDarkMode"));
    QCOMPARE(fixture.visible("settingsDarkMode"), !phone);
    for (const char *name : { "settingsEdgeLight", "settingsDefaultFont", "kosyncLogin",
                              "settingsDebugClearCaches", "settingsIconTheme" })
        QVERIFY2(!fixture.widget(name), name);

    QVERIFY(fixture.press("settingsControls"));
    QPointer<QCheckBox> edge = qobject_cast<QCheckBox *>(fixture.widget("settingsEdgeLight"));
    QVERIFY(edge && !edge->isChecked());
    QCOMPARE(ui::darkTheme(edge), dark);
    if (phone)
        QVERIFY(fixture.press("settingsBack"));
    QVERIFY(fixture.press("settingsDisplay"));
    auto *darkOption = qobject_cast<QCheckBox *>(fixture.widget("settingsDarkMode"));
    QVERIFY(darkOption);
    QCOMPARE(darkOption->isChecked(), dark);
    if (phone)
        QVERIFY(fixture.press("settingsBack"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(edge && fixture.widget("settingsEdgeLight") == edge);
    QVERIFY(!fixture.widget("settingsDefaultFont"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    const auto saved = storage::readJson(fixture.paths.preferences());
    QCOMPARE(saved.value("default_font_face").toString(), QString("NV Bitter"));
    QCOMPARE(saved.value("edge_light_gestures"), QJsonValue(false));
    for (const auto *key :
         { "show_light_gesture_feedback", "minimal_annotation_mode", "save_looked_up_words",
           "disable_reader_standby", "paragraph_spacing" })
        QCOMPARE(saved.value(key), settings.value(key));
}

// Closing Settings without visiting Nitpicks preserves stored values and
// fills in missing defaults. Restore only resets some of those settings.
void DesktopTests::settingsPlainChecks()
{
    {
        Fixture fixture;
        QVERIFY(fixture.prepared);
        const auto initial = storage::readJson(fixture.paths.preferences());
        QVERIFY(!initial.contains(appearance::disableWarmthSwipesKey));
        QVERIFY(!initial.contains(appearance::immediatelySaveHighlightKey));
        QVERIFY(!initial.contains("ignore_inactive_reading_time"));
        QVERIFY(!initial.contains("never_ask_to_finish"));
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QTRY_VERIFY(fixture.visible("settingsPanel"));
        for (const char *name : { "settingsDisableWarmthSwipes", "settingsImmediatelySaveHighlight",
                                  "settingsIgnoreInactiveReadingTime" })
            QVERIFY2(!fixture.widget(name), name);
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        const auto saved = storage::readJson(fixture.paths.preferences());
        QCOMPARE(saved.value("edge_light_gestures"), QJsonValue(true));
        QCOMPARE(saved.value("show_light_gesture_feedback"), QJsonValue(true));
        QCOMPARE(saved.value("minimal_annotation_mode"), QJsonValue(false));
        QCOMPARE(saved.value("save_looked_up_words"), QJsonValue(true));
        QVERIFY(!saved.contains("turn_off_wifi_on_open"));
        QCOMPARE(saved.value(appearance::disableWarmthSwipesKey), QJsonValue(false));
        QCOMPARE(saved.value(appearance::immediatelySaveHighlightKey), QJsonValue(false));
        QCOMPARE(saved.value("ignore_inactive_reading_time"), QJsonValue(true));
        QCOMPARE(saved.value("never_ask_to_finish"), QJsonValue(false));
        QCOMPARE(saved.value("time_remaining_format"), QJsonValue("detailed"));
        QCOMPARE(saved.value("header_footer_percentage_format"), QJsonValue("whole"));
        QCOMPARE(saved.value("secondary_page_numbers"), QJsonValue("upper_roman"));
        QCOMPARE(saved.value("hybrid_pagination"), QJsonValue("default"));
    }

    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto prefs = storage::readJson(fixture.paths.preferences());
    prefs[appearance::disableWarmthSwipesKey] = true;
    prefs[appearance::immediatelySaveHighlightKey] = true;
    prefs["ignore_inactive_reading_time"] = false;
    prefs["never_ask_to_finish"] = true;
    prefs["time_remaining_format"] = "approximate";
    prefs["menu_reading_time"] = "today";
    prefs["header_footer_percentage_format"] = "decimal";
    prefs["secondary_page_numbers"] = "prefixed";
    prefs["hybrid_pagination"] = "quick";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), prefs));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());

    // Apply with Nitpicks unvisited preserves the stored values.
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsPanel"));
    for (const char *name : { "settingsDisableWarmthSwipes", "settingsImmediatelySaveHighlight",
                              "settingsIgnoreInactiveReadingTime" })
        QVERIFY2(!fixture.widget(name), name);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    auto saved = storage::readJson(fixture.paths.preferences());
    QCOMPARE(saved.value(appearance::disableWarmthSwipesKey), QJsonValue(true));
    QCOMPARE(saved.value(appearance::immediatelySaveHighlightKey), QJsonValue(true));
    QCOMPARE(saved.value("ignore_inactive_reading_time"), QJsonValue(false));
    QCOMPARE(saved.value("never_ask_to_finish"), QJsonValue(true));
    QCOMPARE(saved.value("time_remaining_format"), QJsonValue("approximate"));
    QCOMPARE(saved.value("menu_reading_time"), QJsonValue("today"));
    QCOMPARE(saved.value("header_footer_percentage_format"), QJsonValue("decimal"));
    QCOMPARE(saved.value("secondary_page_numbers"), QJsonValue("prefixed"));
    QCOMPARE(saved.value("hybrid_pagination"), QJsonValue("quick"));

    // Restore resets progress options but keeps page numbering.
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsRestoreDefaults"));
    QVERIFY(fixture.press("settingsRestoreDefaults"));
    QTRY_VERIFY(fixture.visible("settingsRestoreConfirmation"));
    QVERIFY(fixture.press("settingsConfirmDefaults"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    saved = storage::readJson(fixture.paths.preferences());
    QCOMPARE(saved.value(appearance::disableWarmthSwipesKey), QJsonValue(true));
    QCOMPARE(saved.value(appearance::immediatelySaveHighlightKey), QJsonValue(true));
    QCOMPARE(saved.value("ignore_inactive_reading_time"), QJsonValue(true));
    QCOMPARE(saved.value("never_ask_to_finish"), QJsonValue(false));
    QCOMPARE(saved.value("time_remaining_format"), QJsonValue("detailed"));
    QCOMPARE(saved.value("header_footer_percentage_format"), QJsonValue("whole"));
    QCOMPARE(saved.value("secondary_page_numbers"), QJsonValue("prefixed"));
    QCOMPARE(saved.value("menu_reading_time"), QJsonValue("session"));
    QCOMPARE(saved.value("hybrid_pagination"), QJsonValue("default"));

    // Visiting Nitpicks binds the widgets to those values and keeps capability checks.
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsDisableWarmthSwipes"));
    auto *warmth = qobject_cast<QCheckBox *>(fixture.widget("settingsDisableWarmthSwipes"));
    QVERIFY(warmth && !warmth->isEnabled() && warmth->isChecked());
    QVERIFY(revealNitpick(fixture, "settingsImmediatelySaveHighlight"));
    auto *immediate = qobject_cast<QCheckBox *>(fixture.widget("settingsImmediatelySaveHighlight"));
    QVERIFY(immediate && immediate->isChecked());
    QVERIFY(fixture.press("settingsImmediatelySaveHighlight"));
    QTRY_VERIFY(!immediate->isChecked());
    QVERIFY(revealNitpick(fixture, "settingsIgnoreInactiveReadingTime"));
    auto *inactive = qobject_cast<QCheckBox *>(fixture.widget("settingsIgnoreInactiveReadingTime"));
    QVERIFY(inactive && inactive->isChecked());
    QVERIFY(fixture.press("settingsIgnoreInactiveReadingTime"));
    QTRY_VERIFY(!inactive->isChecked());
    QVERIFY(revealNitpick(fixture, "settingsNeverAskToFinish"));
    auto *neverAsk = qobject_cast<QCheckBox *>(fixture.widget("settingsNeverAskToFinish"));
    QVERIFY(neverAsk && !neverAsk->isChecked());
    QVERIFY(fixture.press("settingsNeverAskToFinish"));
    QTRY_VERIFY(neverAsk->isChecked());
    QVERIFY(revealNitpick(fixture, "settingsMenuReadingTime"));
    QVERIFY(fixture.press("settingsMenuReadingTime"));
    QTRY_VERIFY(fixture.visible("settingsMenuReadingTimePopup"));
    auto *session = fixture.widget("settingsMenuReadingTime_session");
    auto *today = fixture.widget("settingsMenuReadingTime_today");
    QVERIFY(session && today);
    QCOMPARE(session->accessibleDescription(),
             QStringLiteral("“%1”").arg(strings::get("reader.session_minutes").arg(12)));
    QCOMPARE(today->accessibleDescription(),
             QStringLiteral("“%1”").arg(strings::get("reader.today_minutes").arg(45)));
    QVERIFY(fixture.press("settingsMenuReadingTime_today"));
    QTRY_VERIFY(!fixture.visible("settingsMenuReadingTimePopup"));
    auto *readingTime =
            dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsMenuReadingTime"));
    QVERIFY(readingTime);
    QCOMPARE(readingTime->caption(), strings::get("activity.today").toUpper());
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("menu_reading_time"),
             QJsonValue("session"));
    QVERIFY(fixture.press("settingsBack"));
    QVERIFY(revealSettingsOption(fixture, "settingsPowerSavings"));
    QVERIFY(fixture.press("settingsPowerSavings"));
    QVERIFY(revealSettingsOption(fixture, "settingsPagination"));
    QVERIFY(fixture.press("settingsPagination"));
    QTRY_VERIFY(fixture.visible("settingsPaginationPopup"));
    QVERIFY(fixture.press("settingsPagination_battery_efficient"));
    QTRY_VERIFY(!fixture.visible("settingsPaginationPopup"));
    auto *counting = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsPagination"));
    QVERIFY(counting);
    QCOMPARE(counting->caption(), strings::get("settings.pagination_battery_efficient").toUpper());
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("hybrid_pagination"),
             QJsonValue("default"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    saved = storage::readJson(fixture.paths.preferences());
    QCOMPARE(saved.value(appearance::disableWarmthSwipesKey), QJsonValue(true));
    QCOMPARE(saved.value(appearance::immediatelySaveHighlightKey), QJsonValue(false));
    QCOMPARE(saved.value("ignore_inactive_reading_time"), QJsonValue(false));
    QCOMPARE(saved.value("never_ask_to_finish"), QJsonValue(true));
    QCOMPARE(saved.value("menu_reading_time"), QJsonValue("today"));
    QCOMPARE(saved.value("hybrid_pagination"), QJsonValue("battery_efficient"));
}

void DesktopTests::settingsZenPage_data()
{
    QTest::addColumn<bool>("signedIn");
    QTest::addColumn<bool>("shortScreen");
    QTest::newRow("signed-out") << false << false;
    QTest::newRow("signed-in") << true << false;
    QTest::newRow("phone-landscape") << true << true;
}

void DesktopTests::settingsZenPage()
{
    QFETCH(bool, signedIn);
    QFETCH(bool, shortScreen);
    auto light = std::make_shared<GestureLightState>();
    Fixture fixture(false, false, false, true, false, false, [light](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [light](QWidget *) {
            return std::make_unique<GestureLight>(light);
        };
    });
    QVERIFY(fixture.prepared);
    auto saved = storage::readJson(fixture.paths.preferences());
    saved["zen_mode"] = true;
    saved["edge_light_gestures"] = false;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    if (signedIn) {
        QVERIFY(storage::writeJson(fixture.paths.syncAccount(),
                                   { { "schema", 1 },
                                     { "server", "https://127.0.0.1" },
                                     { "username", "reader" },
                                     { "key", QString(32, 'a') },
                                     { "device_id", "test-device" },
                                     { "sync_on_open", false },
                                     { "sync_on_close", false },
                                     { "always_show_sync_button", true },
                                     { "automatic", false } }));
    }
    if (shortScreen)
        selectPreview(fixture, 5);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto openSettings = [&fixture] {
        if (!fixture.visible("readingMenuSettings"))
            QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuSettings"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QTRY_VERIFY(fixture.visible("settingsPanel"));
    };
    openSettings();
    // One page without the rail, marked ZEN.
    QTRY_VERIFY(fixture.visible("settingsZenSettings"));
    QVERIFY(!fixture.visible("settingsRail"));
    QVERIFY(fixture.visible("settingsZenMark"));
    QVERIFY(fixture.visible("settingsClose"));
    for (const char *name : { "settingsZenDarkMode", "settingsZenAbout", "settingsZenLeave" })
        QVERIFY2(fixture.visible(name), name);
    QTRY_COMPARE(fixture.visible("settingsZenSyncHeading"), signedIn);
    QCOMPARE(fixture.visible("settingsZenSyncNow"), signedIn);
    QCOMPARE(fixture.visible("settingsZenAutomaticSync"), signedIn);
    QVERIFY(!fixture.visible("settingsDarkMode"));
    for (const char *row : { "kosyncLogin", "settingsEdgeLight", "aboutVersion" })
        QVERIFY2(!fixture.widget(row), row);
    auto *darkRow = dynamic_cast<ui::DescribedOption *>(fixture.widget("settingsZenDarkMode"));
    QVERIFY(darkRow);
    QCOMPARE(darkRow->text(), strings::get("settings.dark_mode"));
    QCOMPARE(darkRow->accessibleDescription(), strings::get("settings.dark_mode_subtitle"));
    if (shortScreen) {
        auto *clip = fixture.widget("settingsPageClip");
        QVERIFY(clip);
        QVERIFY(clip->rect().contains(QRect(darkRow->mapTo(clip, QPoint()), darkRow->size())));
        QVERIFY(darkRow->height() >= darkRow->heightForWidth(darkRow->width()));
        const auto firstPage = labelText(fixture, "settingsOptionsPage");
        QVERIFY(revealSettingsOption(fixture, "settingsZenAbout"));
        const auto aboutPage = labelText(fixture, "settingsOptionsPage");
        QVERIFY(aboutPage != firstPage);
        QVERIFY(fixture.press("settingsZenAbout"));
        QVERIFY(fixture.press("settingsBack"));
        QCOMPARE(labelText(fixture, "settingsOptionsPage"), aboutPage);
        return;
    }
    if (signedIn) {
        QVERIFY(fixture.press("settingsZenAutomaticSync"));
        QTRY_VERIFY(fixture.visible("kosyncAutomaticPopup"));
        QVERIFY(!fixture.widget("kosyncLogin"));
        QVERIFY(fixture.press("kosyncAutomaticOn"));
        QVERIFY(storage::readJson(fixture.paths.syncAccount()).value("automatic").toBool());
        auto *toolbarSync = fixture.widget("readingMenuKosyncManual");
        QVERIFY(toolbarSync && toolbarSync->isHidden());
        // Fail a save in this temporary profile, then retry the same choice.
        const auto account = fixture.paths.syncAccount();
        const auto backup = account + ".saved";
        QVERIFY(QFile::rename(account, backup));
        QVERIFY(QDir().mkdir(account));
        QVERIFY(fixture.press("kosyncManualSmartSync"));
        QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget("kosyncAutomaticOn"))->isChecked());
        QVERIFY(!qobject_cast<QAbstractButton *>(fixture.widget("kosyncManualSmartSync"))
                         ->isChecked());
        QVERIFY(fixture.press("kosyncSchedule"));
        QVERIFY(fixture.press("kosyncOnClose"));
        QVERIFY(!qobject_cast<QAbstractButton *>(fixture.widget("kosyncOnClose"))->isChecked());
        QVERIFY(QDir().rmdir(account));
        QVERIFY(QFile::rename(backup, account));
        QVERIFY(fixture.press("kosyncOnClose"));
        QVERIFY(storage::readJson(fixture.paths.syncAccount()).value("sync_on_close").toBool());
        QVERIFY(fixture.press("kosyncScheduleClose"));
        QVERIFY(fixture.press("kosyncManual"));
        QVERIFY(!fixture.visible("kosyncSchedule"));
        QVERIFY(fixture.press("kosyncAutomaticClose"));
        QTRY_VERIFY(!fixture.visible("kosyncAutomaticPopup"));
        QVERIFY(!fixture.widget("kosyncLogin"));
    }
    QVERIFY(!fixture.state().value("dark_mode").toBool());
    QVERIFY(fixture.press("settingsZenDarkMode"));
    QTRY_VERIFY(fixture.state().value("dark_mode").toBool());
    QVERIFY(!fixture.visible("settingsDarkMode"));
    QVERIFY(fixture.press("settingsZenDarkMode"));
    QTRY_VERIFY(!fixture.state().value("dark_mode").toBool());
    // About opens full width with a back cell, without the hold button.
    QVERIFY(fixture.press("settingsZenAbout"));
    QTRY_VERIFY(fixture.visible("settingsBack"));
    QVERIFY(!fixture.visible("settingsZenSettings"));
    QVERIFY(!fixture.visible("settingsZenLeave"));
    QVERIFY(!fixture.visible("settingsRail"));
    QVERIFY(fixture.press("settingsBack"));
    QTRY_VERIFY(fixture.visible("settingsZenSettings"));
    QVERIFY(fixture.visible("settingsZenLeave"));
    // Without edge swipes, Light is the only way to change the light: it
    // closes Settings and opens the Light panel.
    QVERIFY(fixture.visible("settingsZenLight"));
    QVERIFY(fixture.press("settingsZenLight"));
    QTRY_VERIFY(fixture.visible("lightPanel"));
    QVERIFY(!fixture.visible("settingsPanel"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("lightPanel"));
    openSettings();
    QTRY_VERIFY(fixture.visible("settingsZenSettings"));
    // Letting go before the last step keeps Zen mode.
    auto *leave = qobject_cast<QPushButton *>(fixture.widget("settingsZenLeave"));
    QVERIFY(leave);
    QVERIFY(kobalt::reader::ZenPage::setHoldInterval(leave, 1000000));
    QTest::mousePress(leave, Qt::LeftButton);
    QVERIFY(leave->isDown());
    QTest::mouseRelease(leave, Qt::LeftButton);
    QCOMPARE(kobalt::reader::ZenPage::holdStep(leave), 0);
    QVERIFY(fixture.visible("settingsZenSettings"));
    QVERIFY(storage::readJson(fixture.paths.preferences()).value("zen_mode").toBool());
    // A press that ends because Settings is hidden, without a release,
    // keeps Zen mode too: the steps would have finished within the wait.
    QVERIFY(kobalt::reader::ZenPage::setHoldInterval(leave, 20));
    QTest::mousePress(leave, Qt::LeftButton);
    auto *holder = leave->parentWidget();
    holder->hide();
    QTest::qWait(100);
    holder->show();
    QCOMPARE(kobalt::reader::ZenPage::holdStep(leave), 0);
    QVERIFY(!leave->isDown());
    QVERIFY(!fixture.visible("settingsZenMode"));
    QVERIFY(fixture.visible("settingsZenSettings"));
    // Held through all three steps, Zen mode turns off in the draft and
    // all settings return, starting on Display.
    QVERIFY(kobalt::reader::ZenPage::setHoldInterval(leave, 10));
    QTest::mousePress(leave, Qt::LeftButton);
    QTRY_VERIFY(fixture.visible("settingsRail"));
    QTest::mouseRelease(leave, Qt::LeftButton);
    QVERIFY(fixture.visible("settingsDisplayOptions"));
    QVERIFY(fixture.visible("settingsZenMode"));
    QVERIFY(!fixture.visible("settingsZenSettings"));
    QVERIFY(!fixture.visible("settingsZenMark"));
    QVERIFY(!qobject_cast<QCheckBox *>(fixture.widget("settingsZenMode"))->isChecked());
    // Closing Settings applies it.
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!storage::readJson(fixture.paths.preferences()).value("zen_mode").toBool(true));
    // Settings opened outside Zen mode has the rail and no Zen page.
    openSettings();
    QTRY_VERIFY(fixture.visible("settingsRail"));
    QVERIFY(!fixture.visible("settingsZenSettings"));
    QVERIFY(!fixture.visible("settingsZenLeave"));
    // Back in Zen mode, the button and its note start empty again.
    QVERIFY(fixture.press("settingsZenMode"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(storage::readJson(fixture.paths.preferences()).value("zen_mode").toBool());
    openSettings();
    QTRY_VERIFY(fixture.visible("settingsZenLeave"));
    QCOMPARE(kobalt::reader::ZenPage::holdStep(leave), 0);
    QVERIFY(!leave->isDown());
    QCOMPARE(qobject_cast<QLabel *>(fixture.widget("settingsZenLeaveNote"))->text(),
             strings::get("settings.zen_leave_note"));
    QVERIFY(fixture.press("settingsClose"));
}

void DesktopTests::settingsOpeningCover_data()
{
    QTest::addColumn<bool>("initialCover");
    QTest::newRow("cover-default") << true;
    QTest::newRow("logo-cold-open") << false;
}

// Switch books directly, then open from the Library with the new cover setting.
void DesktopTests::settingsOpeningCover()
{
    QFETCH(bool, initialCover);
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    if (!initialCover) {
        auto preferences = storage::readJson(fixture.paths.preferences());
        preferences["show_opening_cover"] = false;
        QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    }
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    const auto other = fixture.paths.directory + "/other.epub";
    QVERIFY(QFile::copy(book, other));
    // The host normally supplies this snapshot when constructing the Library.
    auto *library = fixture.window.findChild<shell::StartScreen *>()->library();
    library->setReaderPreferences(storage::readJson(fixture.paths.preferences()));
    for (int pass = 0; pass < 3; ++pass) {
        const bool showCover = pass == 1 ? !initialCover : initialCover;
        fixture.window.openBook(pass == 1 ? other : book);
        auto *start = fixture.window.findChild<shell::StartScreen *>();
        QPointer<QWidget> surface(start->openingCanvas());
        QVERIFY(surface);
        QPointer<QDialog> opening =
                start->openingCanvas()->content->findChild<QDialog *>("opening");
        QVERIFY(opening);
        auto *brand = opening->findChild<QLabel *>("openingBrand");
        QVERIFY(brand);
        QCOMPARE(brand->isHidden(), showCover);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), pass + 1, 30000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(!start->openingCanvas() && !surface && !opening);
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealNitpick(fixture, "settingsHideOpeningCover"));
        auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsHideOpeningCover"));
        QVERIFY(option);
        QCOMPARE(option->isChecked(), !showCover);
        if (pass < 2)
            QVERIFY(fixture.press("settingsHideOpeningCover"));
        QVERIFY(fixture.press("settingsClose"));
        QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("show_opening_cover"),
                     QJsonValue(pass < 2 ? !showCover : showCover));
        if (pass == 0)
            continue;
        fixture.window.readerWindow()->close();
        // The Library receives the saved cover preference after the reader drains.
        QTRY_VERIFY(!fixture.window.readerWindow() && start->isVisible() && start->libraryShown());
    }
}

// The six-inch light theme uses 100% interface text in "1-light" and 125% in "1-large".
void DesktopTests::settingsRendering_data()
{
    QTest::addColumn<int>("preset");
    QTest::newRow("1-light") << 1;
    QTest::newRow("1-large") << 1;
}

// Checks that switching from the default Hybrid to Accurate and back preserves the reading position.
void DesktopTests::settingsRendering()
{
    QFETCH(int, preset);
    // The test runner pins Accurate. Let the preference decide here.
    const auto pinned = qgetenv("KOBALT_CHAPTER_MODE");
    qunsetenv("KOBALT_CHAPTER_MODE");
    const auto restore = qScopeGuard([pinned] {
        if (pinned.isEmpty())
            qunsetenv("KOBALT_CHAPTER_MODE");
        else
            qputenv("KOBALT_CHAPTER_MODE", pinned);
    });
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    const auto open = [&](bool fast) {
        const int count = opened.count();
        fixture.window.openBook(book);
        if (!QTest::qWaitFor([&] { return opened.count() == count + 1; }, 30000)
            || !QTest::qWaitFor([&] { return !fixture.state().value("busy").toBool(); }, 30000))
            return false;
        // Only a book that opens in chapter mode reports its chapter load time.
        return fixture.state().contains("chapter_load_ms") == fast;
    };
    // In chapter mode the page index starts again in every chapter, so
    // wait for the reading position to move.
    const auto turn = [&] {
        const auto before = fixture.state().value("position").toString();
        test::skipPageTurnWindow();
        fixture.window.readerWindow()->pageButton(1);
        return QTest::qWaitFor(
                [&] {
                    const auto current = fixture.state();
                    return !current.value("busy").toBool()
                            && current.value("position").toString() != before;
                },
                5000);
    };
    const auto close = [&] {
        fixture.window.readerWindow()->close();
        return QTest::qWaitFor([&] { return !fixture.window.readerWindow(); }, 30000);
    };
    const QString folder = qEnvironmentVariable("KOBALT_RENDERING_CAPTURES");
    const auto save = [&](const QString &name) {
        if (folder.isEmpty())
            return true;
        QCoreApplication::processEvents();
        auto *surface = fixture.window.readerWindow();
        QImage pixels(surface->size(), QImage::Format_ARGB32_Premultiplied);
        pixels.fill(Qt::transparent);
        surface->render(&pixels);
        pixels.setDotsPerMeterX(qRound(300 / 0.0254));
        pixels.setDotsPerMeterY(qRound(300 / 0.0254));
        return QDir().mkpath(folder)
                && pixels.save(folder + '/' + screenshotVariant(preset, false) + '-' + name
                               + ".png");
    };
    const auto choose = [&](const char *mode, const QString &before, const QString &after) {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealSettingsOption(fixture, "settingsRendering"));
        auto *row = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsRendering"));
        QVERIFY(row);
        auto *heading = fixture.widget("settingsSystemDeveloperHeading");
        QVERIFY(heading && heading->isVisible());
        auto *rows = row->parentWidget()->layout();
        QCOMPARE(rows->indexOf(row), rows->indexOf(heading) + 1);
        QCOMPARE(rows->indexOf(fixture.widget("settingsDebugMode")), rows->indexOf(row) + 1);
        QVERIFY(row->accessibleDescription().isEmpty());
        QCOMPARE(row->text(), strings::get("settings.rendering"));
        QCOMPARE(row->caption(), before.toUpper());
        // The captures show the default choice.
        const bool capture = before == strings::get("settings.rendering_hybrid");
        QVERIFY(!capture || save("rendering-row"));
        QVERIFY(fixture.press("settingsRendering"));
        QTRY_VERIFY(fixture.visible("settingsRenderingPopup"));
        QVERIFY(!capture || save("rendering-choices"));
        QVERIFY(fixture.press(qPrintable(QString("settingsRendering_%1").arg(mode))));
        QTRY_VERIFY(!fixture.visible("settingsRenderingPopup"));
        QCOMPARE(row->caption(), after.toUpper());
        QVERIFY(fixture.press("settingsClose"));
        QTRY_COMPARE(
                storage::readJson(fixture.paths.preferences()).value(renderingMode::preferenceKey),
                QJsonValue(mode));
    };
    const auto hybrid = strings::get("settings.rendering_hybrid"),
               accurate = strings::get("settings.rendering_accurate");

    QVERIFY(!storage::readJson(fixture.paths.preferences()).contains(renderingMode::preferenceKey));
    QVERIFY(open(true));
    for (int turns = 0; turns < 3; ++turns)
        QVERIFY(turn());
    const auto fastPosition = fixture.state().value("position").toString();
    QVERIFY(!fastPosition.isEmpty());
    choose("accurate", hybrid, accurate);
    if (QTest::currentTestFailed())
        return;
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(!fixture.state().contains("chapter_load_ms"));
    QCOMPARE(opened.count(), 1);
    QCOMPARE(fixture.state().value("position").toString(), fastPosition);
    QVERIFY(close());
    QVERIFY(open(false));
    QCOMPARE(fixture.state().value("position").toString(), fastPosition);

    QVERIFY(turn());
    const auto accuratePosition = fixture.state().value("position").toString();
    QVERIFY(accuratePosition != fastPosition);
    // Hybrid keeps the whole book that is laid out: nothing reloads.
    // The next opening starts with the chapter.
    choose("hybrid", accurate, hybrid);
    if (QTest::currentTestFailed())
        return;
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!fixture.state().contains("chapter_load_ms"));
    QCOMPARE(opened.count(), 2);
    QCOMPARE(fixture.state().value("position").toString(), accuratePosition);
    QVERIFY(close());
    QVERIFY(open(true));
    QCOMPARE(fixture.state().value("position").toString(), accuratePosition);
    // Faster is not offered for now.
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsRendering"));
    QVERIFY(fixture.press("settingsRendering"));
    QTRY_VERIFY(fixture.visible("settingsRenderingPopup"));
    QVERIFY(fixture.widget("settingsRendering_hybrid")
            && fixture.widget("settingsRendering_accurate"));
    QVERIFY(!fixture.window.findChild<QWidget *>("settingsRendering_fast"));
}

void DesktopTests::settingsAndroidBrightness_data()
{
    screenshotVariants();
}

void DesktopTests::settingsAndroidBrightness()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkAndroidBrightness(preset, dark, false);
    checkAndroidBrightness(preset, dark, true);
}

void DesktopTests::settingsSystemGrayscale()
{
    QList<bool> changes;
    Fixture fixture(false, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.display.setSystemGrayscale = [&](bool on) { changes.append(on); };
    });
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto openSystem = [&] {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealSettingsOption(fixture, "settingsSystemGrayscale"));
    };
    openSystem();
    auto *gray = qobject_cast<QCheckBox *>(fixture.widget("settingsSystemGrayscale"));
    QVERIFY(gray && !gray->isChecked());
    QVERIFY(fixture.widget("settingsSystemOptions")->isAncestorOf(gray));
    QVERIFY(fixture.press("settingsSystemGrayscale"));
    QTRY_VERIFY(fixture.visible("settingsGrayscaleConfirmation"));
    QVERIFY(!gray->isChecked() && changes.isEmpty());
    QVERIFY(fixture.press("settingsKeepColors"));
    QVERIFY(!gray->isChecked() && !fixture.visible("settingsGrayscaleConfirmation"));
    QVERIFY(fixture.press("settingsSystemGrayscale"));
    QVERIFY(fixture.press("settingsConfirmGrayscale"));
    QVERIFY(gray->isChecked() && changes.isEmpty());
    QVERIFY(fixture.press("settingsClose"));
    QTRY_COMPARE(changes, QList<bool>{ true });
    const auto path = fixture.paths.preferences();
    QVERIFY(storage::readJson(path).value("system_grayscale").toBool());
    QVERIFY(storage::readJson(path).value("system_grayscale_confirmed").toBool());
    for (bool on : { false, true }) {
        QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
        openSystem();
        QVERIFY(fixture.press("settingsSystemGrayscale"));
        QVERIFY(!fixture.visible("settingsGrayscaleConfirmation"));
        QVERIFY(fixture.press("settingsClose"));
        QTRY_COMPARE(storage::readJson(path).value("system_grayscale"), QJsonValue(on));
        QVERIFY(storage::readJson(path).value("system_grayscale_confirmed").toBool());
    }
    QTRY_COMPARE(changes, QList<bool>({ true, false, true }));
}

void DesktopTests::settingsAutomaticOpening()
{
    auto opening = std::make_shared<bool>(true);
    auto saves = std::make_shared<int>(0);
    Fixture fixture(false, false, false, true, false, false,
                    [opening, saves](ReaderHostServices &services) {
                        services.integrations.automaticBookOpening = [opening] { return *opening; };
                        services.integrations.setAutomaticBookOpening =
                                [opening, saves](bool on, std::function<void(bool)> done) {
                                    *opening = on;
                                    ++*saves;
                                    done(true);
                                };
                    });
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsAutomaticBookOpening"));
    QVERIFY(option && option->isEnabled() && option->isChecked());
    // On the six-inch portrait layout, these rows fit without paging.
    int lastTop = -1;
    auto *panel = fixture.widget("settingsPanel");
    QVERIFY(panel);
    for (const auto *name :
         { "settingsAutomaticBookOpening", "settingsDisabledFeatures", "settingsTheming",
           "settingsNitpicks", "settingsSleepScreen", "settingsSessionTimeout" }) {
        auto *row = fixture.widget(name);
        QVERIFY2(row && row->visibleRegion().boundingRect() == row->rect(), name);
        const int top = row->mapTo(panel, QPoint()).y();
        QVERIFY(top > lastTop);
        lastTop = top;
    }
    QVERIFY(!fixture.widget("settingsHideTabLabels"));
    QVERIFY(revealSettingsOption(fixture, "settingsHideBookOnSleepScreen"));
    auto *sleepPrivacy = fixture.widget("settingsHideBookOnSleepScreen");
    QCOMPARE(sleepPrivacy->visibleRegion().boundingRect(), sleepPrivacy->rect());
    QVERIFY(revealSettingsOption(fixture, "settingsAutomaticBookOpening"));
    // Cancel keeps the choice and saves nothing.
    QVERIFY(fixture.press("settingsAutomaticBookOpening"));
    QTRY_VERIFY(fixture.visible("settingsAutomaticBookOpeningConfirmation"));
    QVERIFY(option->isChecked());
    QCOMPARE(*saves, 0);
    QVERIFY(fixture.press("settingsKeepAutomaticBookOpening"));
    QVERIFY(!fixture.visible("settingsAutomaticBookOpeningConfirmation"));
    QVERIFY(option->isChecked() && *opening);
    QCOMPARE(*saves, 0);
    // Confirming turns it off.
    QVERIFY(fixture.press("settingsAutomaticBookOpening"));
    QTRY_VERIFY(fixture.visible("settingsAutomaticBookOpeningConfirmation"));
    QVERIFY(fixture.press("settingsConfirmAutomaticBookOpeningOff"));
    QVERIFY(!fixture.visible("settingsAutomaticBookOpeningConfirmation"));
    QVERIFY(!option->isChecked() && !*opening);
    QCOMPARE(*saves, 1);
    // Turning it on applies at once.
    QVERIFY(fixture.press("settingsAutomaticBookOpening"));
    QVERIFY(!fixture.visible("settingsAutomaticBookOpeningConfirmation"));
    QVERIFY(option->isChecked() && *opening);
    QCOMPARE(*saves, 2);
    // Closing Settings with an unanswered question keeps it on.
    QVERIFY(fixture.press("settingsAutomaticBookOpening"));
    QTRY_VERIFY(fixture.visible("settingsAutomaticBookOpeningConfirmation"));
    auto *close = qobject_cast<QPushButton *>(fixture.widget("settingsClose"));
    QVERIFY(close);
    close->click();
    QTRY_VERIFY(!fixture.visible("settingsAutomaticBookOpeningConfirmation"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QVERIFY(*opening);
    QCOMPARE(*saves, 2);

    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(fixture.press("settingsTheming"));
    for (const char *name : { "settingsThemingSecondaryTypographyHeading",
                              "settingsHeaderFooterFont", "settingsHeaderFooterWeight" }) {
        auto *row = fixture.widget(name);
        QVERIFY2(row, name);
        QTRY_VERIFY2(row->visibleRegion().boundingRect() == row->rect(), name);
    }
    QVERIFY(revealSettingsOption(fixture, "settingsHideTabLabels"));
    auto *hideLabels = qobject_cast<QCheckBox *>(fixture.widget("settingsHideTabLabels"));
    QVERIFY(hideLabels && hideLabels->isVisible());
    QVERIFY(!hideLabels->isChecked());
    QVERIFY(fixture.press("settingsHideTabLabels"));
    QVERIFY(fixture.press("settingsBack"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(storage::readJson(fixture.paths.preferences()).value("hide_tab_labels").toBool());
}
