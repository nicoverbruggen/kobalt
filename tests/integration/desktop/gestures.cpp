#include "app/reader/settings/dialogs/tap_zones_dialog.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/controls/buttons/caption_button.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks that a Settings choice pop-up closes on a backdrop tap and stays open on a tap on its title or padding.
void DesktopTests::settingsChoicePopupDismissal()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    for (const auto *row :
         { "settingsScreenRefresh", "settingsPageTurnRefreshStrength", "settingsChapterGroups" }) {
        const auto popup = QByteArray(row) + "Popup", title = QByteArray(row) + "Title";
        const bool strength = qstrcmp(row, "settingsPageTurnRefreshStrength") == 0;
        const char *tab = strength                           ? "settingsSystem"
                : qstrcmp(row, "settingsChapterGroups") == 0 ? "settingsControls"
                                                             : "settingsDisplay";
        QVERIFY(fixture.press(tab));
        if (strength)
            QVERIFY(revealNitpick(fixture, row));
        else
            QTRY_VERIFY(fixture.reveal(fixture.widget(row)));
        QVERIFY(fixture.press(row));
        QTRY_VERIFY(fixture.visible(popup.constData()));
        auto *overlay = static_cast<ui::ModalOverlay *>(fixture.widget(popup.constData()));
        auto *card = overlay->card();
        auto *titleLabel = fixture.widget(title.constData());
        QVERIFY(titleLabel);
        QVERIFY(fixture.press(title.constData()));
        QVERIFY(fixture.visible(popup.constData()));
        // Tap inside the heading padding so the preview's scaling cannot round outside the card.
        const QPoint padding(card->rect().center().x(), titleLabel->mapTo(card, QPoint()).y() / 2);
        QVERIFY(fixture.click(card, padding));
        QCoreApplication::processEvents();
        QVERIFY(fixture.visible(popup.constData()));
        const QPoint backdrop(card->x() / 2, card->y() / 2);
        QVERIFY(!card->geometry().contains(backdrop));
        QVERIFY(fixture.click(overlay, backdrop));
        QTRY_VERIFY(!fixture.widget(popup.constData()));
        // The row still opens the pop-up after a dismissal.
        QVERIFY(fixture.press(row));
        QTRY_VERIFY(fixture.visible(popup.constData()));
        QVERIFY(fixture.click(static_cast<ui::ModalOverlay *>(fixture.widget(popup.constData())),
                              backdrop));
        QTRY_VERIFY(!fixture.widget(popup.constData()));
        if (strength)
            QVERIFY(fixture.press("settingsBack"));
    }
}

// Checks horizontal swipe reversal, mode changes and restart without changing tap or button direction.
void DesktopTests::pageSwipes_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("rtl");
    QTest::addColumn<bool>("landscape");
    QTest::addColumn<bool>("reversed");
    for (bool dark : { false, true })
        for (bool rtl : { false, true })
            for (bool landscape : { false, true })
                for (bool reversed : { false, true })
                    QTest::newRow(qPrintable(
                            QString("%1-%2-%3-%4").arg(dark).arg(rtl).arg(landscape).arg(reversed)))
                            << dark << rtl << landscape << reversed;
}

void DesktopTests::pageSwipes()
{
    QFETCH(bool, dark);
    QFETCH(bool, rtl);
    QFETCH(bool, landscape);
    QFETCH(bool, reversed);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, landscape ? 4 : 1);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["reverse_page_swipes"] = reversed;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    auto files = test::engineBook(false, 3, 60);
    if (rtl)
        files["OEBPS/book.opf"].replace("page-progression-direction=\"ltr\"",
                                        "page-progression-direction=\"rtl\"");
    QVERIFY(writeBook(fixture.directory.path(), "swipes.epub", files));
    const auto path = fixture.directory.filePath("swipes.epub");
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("page_progression_rtl").toBool(), rtl);
    // Logical hardware turns keep their direction, independently of swipes.
    QVERIFY(fixture.turnPage(1));
    QVERIFY(fixture.turnPage(1));
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    auto *page = fixture.widget("readingPage");
    const auto swipe = [&](bool left, int expected) {
        const int before = fixture.state().value("page").toInt();
        const auto center = page->rect().center();
        const QPoint travel(page->width() / 5, 0);
        test::skipPageTurnWindow();
        QVERIFY(fixture.drag(page, center + (left ? travel : -travel),
                             center + (left ? -travel : travel)));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QTRY_COMPARE(fixture.state().value("page").toInt(), before + expected);
    };
    swipe(true, rtl != reversed ? -1 : 1);
    swipe(false, rtl != reversed ? 1 : -1);
    // Ordinary tap zones follow the book, regardless of swipe direction.
    const int beforeTap = fixture.state().value("page").toInt();
    test::skipPageTurnWindow();
    QVERIFY(fixture.click(page, QPoint(page->width() * (rtl ? 1 : 5) / 6, page->height() / 2)));
    QTRY_COMPARE(fixture.state().value("page").toInt(), beforeTap + 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    // A vertical reading gesture is not a page turn.
    const int beforeVertical = fixture.state().value("page").toInt();
    test::skipPageTurnWindow();
    QVERIFY(fixture.drag(page, page->rect().center(),
                         page->rect().center() + QPoint(0, page->height() / 4)));
    QCOMPARE(fixture.state().value("page").toInt(), beforeVertical);
    // Change modes without losing the direction, then flip it in the same reader.
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(fixture.press("settingsPageNavigation"));
    QVERIFY(fixture.press("navigation_taps_only"));
    QTRY_VERIFY(!fixture.widget("settingsPageNavigationPopup"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    swipe(true, 0);
    const int tapsOnlyPage = fixture.state().value("page").toInt();
    test::skipPageTurnWindow();
    fixture.window.readerWindow()->swipeReadingSurface(1);
    QVERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("page").toInt(), tapsOnlyPage);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(fixture.press("settingsPageNavigation"));
    QVERIFY(fixture.press("reverseSwipeDirection"));
    QTRY_VERIFY(fixture.widget("settingsPanel")->isEnabled());
    QVERIFY(fixture.widget("navigation_taps_only")->property("checked").toBool());
    QVERIFY(fixture.press("navigation_swipes_only"));
    QTRY_VERIFY(!fixture.widget("settingsPageNavigationPopup"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    swipe(true, rtl != !reversed ? -1 : 1);
    swipe(false, rtl != !reversed ? 1 : -1);
    const auto beforeDisabledTap = fixture.state().value("page");
    test::skipPageTurnWindow();
    QVERIFY(fixture.click(page, QPoint(page->width() * 5 / 6, page->height() / 2)));
    QCOMPARE(fixture.state().value("page"), beforeDisabledTap);
    // Close and reopen through a fresh controller to verify saved settings.
    fixture.window.close();
    QTRY_VERIFY(fixture.window.idle());
    desktop::Window relaunched(fixture.paths, fixture.fontInputs, fixturePlaceholder(), {},
                               [](ReaderHostServices &services) {
                                   services.lifecycle.inputMilliseconds = test::inputMilliseconds;
                               });
    relaunched.resize(920, 800);
    relaunched.show();
    QSignalSpy reopened(&relaunched, &desktop::Window::bookOpened);
    relaunched.openBook(path);
    QTRY_COMPARE(reopened.count(), 1);
    auto *reader = relaunched.readerWindow();
    QVERIFY(reader);
    QTRY_VERIFY(!reader->automation().busy());
    const int beforeRestartSwipe = reader->automation().inspect().value("page").toInt();
    const int forward = rtl != !reversed ? -1 : 1;
    test::skipPageTurnWindow();
    {
        QWidget overlay(reader);
        overlay.show();
        QVERIFY(overlay.isVisible());
        reader->swipeReadingSurface(forward);
        QVERIFY(!reader->automation().busy());
        QCOMPARE(reader->automation().inspect().value("page").toInt(), beforeRestartSwipe);
    }
    reader->swipeReadingSurface(forward);
    QTRY_COMPARE(reader->automation().inspect().value("page").toInt(), beforeRestartSwipe + 1);
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("reverse_page_swipes").toBool(),
             !reversed);
    relaunched.close();
    QTRY_VERIFY(relaunched.idle());
}

void DesktopTests::tapHeaderFooter()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    const auto menuVisible = [&] { return fixture.visible("readingMenuControlsTop"); };
    const auto center = page->rect().center();
    const auto header = page->headerTextRect();
    const auto footer = page->footerTextRect();
    QVERIFY(!header.isEmpty() && !footer.isEmpty());
    const auto changeOption = [&](bool enable) {
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealNitpick(fixture, "settingsTapHeaderFooter"));
        auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsTapHeaderFooter"));
        QVERIFY(option && option->isChecked() != enable);
        QVERIFY(fixture.press("settingsTapHeaderFooter"));
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("tap_header_footer"),
                     QJsonValue(enable));
        if (menuVisible())
            QVERIFY(fixture.click(page, center));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    };

    // The title opens the menu until the reader opts in.
    QVERIFY(fixture.click(page, header.center()));
    QTRY_VERIFY(menuVisible());
    changeOption(true);
    const auto before = page->snapshot();
    const auto body = page->bodyImage().cacheKey();
    const auto number = fixture.state().value("page");
    QVERIFY(fixture.click(page, footer.center()));
    QVERIFY(!menuVisible());
    QCOMPARE(page->headerTextRect(), header);
    QCOMPARE(page->footerTextRect(), footer);
    QCOMPARE(page->bodyImage().cacheKey(), body);
    QCOMPARE(fixture.state().value("page"), number);
    const auto hidden = page->snapshot();
    const auto hiddenAsleep = page->snapshot(true);
    for (const auto &band : { header, footer }) {
        auto blank = before.copy(band);
        blank.fill(blank.pixel(0, 0));
        QVERIFY(before.copy(band) != blank);
        QCOMPARE(hidden.copy(band), blank);
        QCOMPARE(hiddenAsleep.copy(band), blank);
    }
    QVERIFY(fixture.click(page, center));
    QTRY_VERIFY(menuVisible());
    QVERIFY(fixture.click(page, center));
    QTRY_VERIFY(!menuVisible());
    QCOMPARE(page->snapshot(), hidden);
    QVERIFY(fixture.click(page, header.center()));
    const auto shown = page->snapshot();
    const auto shownAsleep = page->snapshot(true);
    QVERIFY(shown.copy(header) != hidden.copy(header));
    QVERIFY(shown.copy(footer) != hidden.copy(footer));
    QVERIFY(shownAsleep.copy(header) != hiddenAsleep.copy(header));
    QVERIFY(shownAsleep.copy(footer) != hiddenAsleep.copy(footer));
    QVERIFY(fixture.click(page, header.center()));
    QCOMPARE(page->snapshot(), hidden);
    test::skipPageTurnWindow();
    QVERIFY(fixture.click(page, QPoint(page->width() * 5 / 6, center.y())));
    QTRY_COMPARE(fixture.state().value("page").toInt(), number.toInt() + 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto next = page->snapshot();
    QCOMPARE(next.copy(header), hidden.copy(header));
    QCOMPARE(next.copy(footer), hidden.copy(footer));
    test::skipPageTurnWindow();
    QVERIFY(fixture.click(page, center));
    QTRY_VERIFY(menuVisible());
    changeOption(false);
    QVERIFY(!page->stripTextHidden());
    QVERIFY(page->snapshot().copy(footer) != hidden.copy(footer));
    QVERIFY(fixture.click(page, header.center()));
    QTRY_VERIFY(menuVisible());
}

void DesktopTests::menuGesture_data()
{
    QTest::addColumn<QString>("choice");
    QTest::addColumn<QString>("choiceLabel");
    QTest::addColumn<QString>("hint");
    QTest::newRow("swipe-up") << QString("swipe_up")
                              << strings::get("settings.menu_gesture_swipe_up")
                              << QString("settings.tap_zones_swipe_up_hint");
    QTest::newRow("swipe-down-from-legacy-off")
            << QString("swipe_down") << strings::get("settings.menu_gesture_swipe_down")
            << QString("settings.tap_zones_swipe_down_hint");
    QTest::newRow("tap-or-swipe") << QString("tap_or_swipe")
                                  << strings::get("settings.menu_gesture_tap_or_swipe")
                                  << QString("settings.tap_zones_tap_or_swipe_hint");
}

// Checks radio choices, preview hints, persistence and competing reader gestures.
void DesktopTests::menuGesture()
{
    QFETCH(QString, choice);
    QFETCH(QString, choiceLabel);
    QFETCH(QString, hint);
    const bool upward = choice == "swipe_up";
    const bool combined = choice == "tap_or_swipe";
    const auto choiceRow = ("menuGesture_" + choice).toLatin1();
    auto light = std::make_shared<GestureLightState>();
    Fixture fixture(false, false, false, true, false, false, [light](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [light](QWidget *) {
            return std::make_unique<GestureLight>(light);
        };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    if (choice == "swipe_down") {
        auto preferences = storage::readJson(fixture.paths.preferences());
        preferences["swipe_up_for_menu"] = false;
        QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    }
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto center = page->rect().center();
    const int fromY = page->height() * 3 / 4;
    const int toY = page->height() / 8;
    const QPoint from(center.x(), fromY), to(center.x(), toY);
    const auto menuVisible = [&] { return fixture.visible("readingMenuControlsTop"); };
    QVERIFY(fixture.drag(page, from, to));
    QVERIFY(!menuVisible());
    QVERIFY(fixture.drag(page, to, from));
    QVERIFY(!menuVisible());
    QVERIFY(fixture.click(page, center));
    QTRY_VERIFY(menuVisible());
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    auto *nitpicks = fixture.widget("settingsNitpicks");
    QVERIFY(nitpicks);
    QCOMPARE(nitpicks->accessibleDescription(), strings::get("settings.nitpicks_description"));
    auto *systemRows = nitpicks->parentWidget()->layout();
    QCOMPARE(systemRows->indexOf(nitpicks),
             systemRows->indexOf(fixture.widget("settingsTheming")) + 1);
    QCOMPARE(systemRows->indexOf(fixture.widget("settingsPowerSavings")),
             systemRows->indexOf(fixture.widget("settingsHideBookOnSleepScreen")) + 1);
    QCOMPARE(systemRows->indexOf(fixture.widget("settingsSystemDictionaryHeading")),
             systemRows->indexOf(fixture.widget("settingsPowerSavings")) + 1);
    QVERIFY(revealNitpick(fixture, "settingsMenuGesture"));
    auto *entry = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsMenuGesture"));
    QVERIFY(entry && entry->isVisible());
    QCOMPARE(entry->caption(), QString("TAP"));
    auto *rows = entry->parentWidget()->layout();
    QStringList rowNames;
    for (int index = 0; index < rows->count(); ++index)
        if (auto *row = rows->itemAt(index)->widget())
            rowNames.append(row->objectName());
    const QStringList expectedRows{ "settingsNitpicksControlsHeading",
                                    "settingsMenuGesture",
                                    "settingsTapHeaderFooter",
                                    "settingsSwipeLimits",
                                    "settingsDisableWarmthSwipes",
                                    "settingsImmediatelySaveHighlight",
                                    "settingsPageTurnRefreshStrength",
                                    "settingsNitpicksProgressHeading",
                                    "settingsIgnoreInactiveReadingTime",
                                    "settingsNeverAskToFinish",
                                    "settingsMenuReadingTime",
                                    "settingsTimeRemainingFormat",
                                    "settingsPercentageFormat",
                                    "settingsNitpicksPageNumbersHeading",
                                    "settingsSecondaryNumbers",
                                    "settingsPublisherPageNumbers",
                                    "settingsNitpicksStartupHeading",
                                    "settingsHideOpeningCover",
                                    "settingsNitpicksTypographyHeading",
                                    "settingsSideloadedFontsFirst",
                                    "settingsFineTypography",
                                    "settingsKeepFootnotesTogether" };
    QCOMPARE(rowNames, expectedRows);
    auto *ignoreInactive =
            qobject_cast<QCheckBox *>(fixture.widget("settingsIgnoreInactiveReadingTime"));
    QVERIFY(ignoreInactive && ignoreInactive->isChecked());
    ignoreInactive->click();
    QVERIFY(fixture.press("settingsBack"));
    QVERIFY(!fixture.visible("settingsNitpicksOptions"));
    QVERIFY(revealNitpick(fixture, "settingsMenuGesture"));
    QVERIFY(fixture.press("settingsMenuGesture"));
    const auto checkChoice = [&](const QString &selected) {
        for (const auto *name : { "menuGesture_tap", "menuGesture_swipe_up",
                                  "menuGesture_swipe_down", "menuGesture_tap_or_swipe" }) {
            const auto *radio = qobject_cast<QCheckBox *>(fixture.widget(name));
            QVERIFY(radio);
            QCOMPARE(radio->isChecked(), selected == QLatin1String(name));
        }
    };
    checkChoice("menuGesture_tap");
    const auto *tap = qobject_cast<QCheckBox *>(fixture.widget("menuGesture_tap"));
    QVERIFY(tap);
    QCOMPARE(tap->text(), strings::get("settings.menu_gesture_tap_default"));
    const auto *selected = qobject_cast<QCheckBox *>(fixture.widget(choiceRow.constData()));
    QVERIFY(selected);
    QCOMPARE(selected->text(), choiceLabel);
    QVERIFY(fixture.press(choiceRow.constData()));
    QTRY_VERIFY(!fixture.widget("settingsMenuGesturePopup"));
    QCOMPARE(entry->caption(), choiceLabel.toUpper());
    QVERIFY(fixture.press("settingsBack"));
    if (!fixture.visible("settingsControls"))
        QVERIFY(fixture.press("settingsBack"));
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsTapZones"));
    QVERIFY(fixture.press("settingsTapZones"));
    auto *previewHint = qobject_cast<QLabel *>(fixture.widget("settingsTapZonesHint"));
    QVERIFY(previewHint && previewHint->isVisible());
    QCOMPARE(previewHint->text(), strings::get(qPrintable(hint)));
    const auto beforeApply = storage::readJson(fixture.paths.preferences());
    QVERIFY(!beforeApply.contains("swipe_up_for_menu"));
    QCOMPARE(beforeApply.value("menu_gesture").toString("tap"), QString("tap"));
    QVERIFY(fixture.click(fixture.widget("settingsTapZonesPopup"), QPoint(2, 2)));
    QTRY_VERIFY(!fixture.visible("settingsTapZonesPopup"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("menu_gesture"),
                 QJsonValue(choice));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("ignore_inactive_reading_time"),
             QJsonValue(false));
    if (menuVisible())
        QVERIFY(fixture.click(page, center));
    QVERIFY(!menuVisible());

    const int before = fixture.state().value("page").toInt();
    test::skipPageTurnWindow();
    QVERIFY(fixture.click(page, QPoint(page->width() * 3 / 5, center.y())));
    const int afterTap = before + (combined ? 0 : 1);
    QTRY_COMPARE(fixture.state().value("page").toInt(), afterTap);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(menuVisible(), combined);
    if (combined)
        QVERIFY(fixture.click(page, center));
    const auto swipeStart = upward ? from : to;
    const auto swipeEnd = upward ? to : from;
    QVERIFY(fixture.drag(page, swipeEnd, swipeStart));
    QCOMPARE(menuVisible(), combined);
    if (combined)
        QVERIFY(fixture.click(page, center));
    QVERIFY(fixture.drag(page, QPoint(page->width() / 4, swipeStart.y()), swipeEnd));
    QVERIFY(!menuVisible());
    QCOMPARE(light->changes, 0);
    QVERIFY(fixture.drag(page, QPoint(page->width() / 10, fromY), to));
    QTRY_VERIFY(light->savedBrightness > 40);
    QVERIFY(!menuVisible());
    QVERIFY(fixture.drag(page, QPoint(page->width() * 9 / 10, fromY), to));
    QTRY_VERIFY(light->savedWarmth > 30);
    QVERIFY(!menuVisible());

    test::skipPageTurnWindow();
    QVERIFY(fixture.drag(page, QPoint(page->width() * 5 / 6, center.y()),
                         QPoint(page->width() / 6, center.y())));
    QTRY_COMPARE(fixture.state().value("page").toInt(), afterTap + 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.drag(page, swipeStart, swipeEnd));
    QTRY_VERIFY(menuVisible());
    QVERIFY(fixture.click(page, center));
    QVERIFY(!menuVisible());
    QCOMPARE(fixture.state().value("page").toInt(), afterTap + 1);
    QVERIFY(page->topHeight() > 0);
    QVERIFY(fixture.click(page, QPoint(center.x(), page->topHeight() / 2)));
    QTRY_VERIFY(menuVisible());

    fixture.window.readerWindow()->close();
    QTRY_VERIFY(!fixture.window.readerWindow());
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && page->isVisible());
    QVERIFY(fixture.drag(page, swipeStart, swipeEnd));
    QTRY_VERIFY(menuVisible());
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsMenuGesture"));
    QVERIFY(fixture.press("settingsMenuGesture"));
    checkChoice(QString::fromLatin1(choiceRow));
    QVERIFY(fixture.press("menuGesture_tap"));
    QTRY_VERIFY(!fixture.widget("settingsMenuGesturePopup"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("menu_gesture"),
                 QJsonValue(QString("tap")));
    if (menuVisible())
        QVERIFY(fixture.click(page, center));
    QVERIFY(fixture.click(page, center));
    QTRY_VERIFY(menuVisible());
}

// The complete card fits after rotation, including the longest hint at large text.
void DesktopTests::tapZonesLayout()
{
    const auto previous = ui::textScale();
    const auto restore = qScopeGuard([previous] { ui::setTextScale(previous); });
    int captionHeight = 0;
    for (const qreal scale : { 1., 1.25 }) {
        ui::setTextScale(scale);
        QWidget host;
        const QSize phone(720, 1480);
        host.resize(phone);
        host.show();
        reader::TapZonesDialog dialog(&host, tapZones::Layout::LeftRight,
                                      pageNavigation::MenuGesture::SwipeDown, false, {});
        dialog.show();
        auto *card = dialog.card();
        int currentHeight = 0;
        for (const auto size : { phone, phone.transposed(), phone }) {
            host.resize(size);
            QTRY_COMPARE(dialog.size(), size);
            QVERIFY(dialog.rect().contains(card->geometry()));
            for (const auto *name : { "settingsTapZonesTitle", "settingsTapZonesHint",
                                      "settingsTapZonesOneHandedHint" }) {
                auto *label = card->findChild<QLabel *>(name);
                QVERIFY(label && label->isVisible());
                const QRect bounds(label->mapTo(card, QPoint()), label->size());
                QVERIFY(card->rect().contains(bounds));
                QVERIFY(label->height() >= label->heightForWidth(label->width()));
            }
            QSet<int> rows;
            for (auto layout : tapZones::layouts) {
                auto *choice = card->findChild<QPushButton *>("settingsTapZones_"
                                                              + pageNavigation::tapValue(layout));
                QVERIFY(choice && choice->isVisible());
                QVERIFY(card->rect().contains(choice->geometry()));
                rows.insert(choice->y());
            }
            QCOMPARE(rows.size(), size == phone ? 2 : 1);
            auto *choice = card->findChild<QPushButton *>("settingsTapZones_one_handed");
            QVERIFY(choice);
            const auto caption =
                    choice->grab(QRect(0, ui::px(232), choice->width(), ui::px(40))).toImage();
            QRect ink;
            for (int y = 0; y < caption.height(); ++y)
                for (int x = 0; x < caption.width(); ++x)
                    if (qGray(caption.pixel(x, y)) < 128)
                        ink |= QRect(x, y, 1, 1);
            QVERIFY(caption.rect().adjusted(1, 1, -1, -1).contains(ink));
            if (currentHeight)
                QCOMPARE(ink.height(), currentHeight);
            currentHeight = ink.height();
        }
        QVERIFY(currentHeight > captionHeight);
        captionHeight = currentHeight;
    }
}

void DesktopTests::menuGestureTapZones_data()
{
    QTest::addColumn<QString>("layout");
    QTest::addColumn<bool>("rtl");
    QTest::addColumn<QString>("navigation");
    QTest::addColumn<int>("beforeMidpoint");
    QTest::addColumn<int>("atMidpoint");
    QTest::addColumn<QString>("gesture");
    const QString up = "swipe_up", down = "swipe_down";
    const QString taps = "taps_and_swipes";
    QTest::newRow("left-right") << QString("left_right") << false << taps << -1 << 1 << QString();
    QTest::newRow("left-right-rtl") << QString("left_right") << true << taps << 1 << -1 << down;
    QTest::newRow("reversed") << QString("reversed") << false << taps << 1 << -1 << down;
    QTest::newRow("reversed-rtl") << QString("reversed") << true << taps << 1 << -1 << down;
    QTest::newRow("top-bottom") << QString("top_bottom") << false << taps << -1 << 1 << up;
    QTest::newRow("top-bottom-rtl") << QString("top_bottom") << true << taps << -1 << 1 << down;
    QTest::newRow("one-handed") << QString("one_handed") << false << taps << 1 << 1 << up;
    QTest::newRow("one-handed-rtl") << QString("one_handed") << true << taps << 1 << 1 << down;
    QTest::newRow("top-bottom-tap")
            << QString("top_bottom") << false << taps << 0 << 0 << QString("tap");
    QTest::newRow("one-handed-combined")
            << QString("one_handed") << false << taps << 0 << 0 << QString("tap_or_swipe");
    QTest::newRow("taps-only") << QString("left_right") << false << QString("taps_only") << -1 << 1
                               << up;
    QTest::newRow("swipes-only") << QString("one_handed") << false << QString("swipes_only") << 0
                                 << 0 << down;
    QTest::newRow("buttons-only") << QString("left_right") << false << QString("buttons_only") << 0
                                  << 0 << down;
}

// Checks both sides of the former menu zone and opening the menu in each navigation mode.
void DesktopTests::menuGestureTapZones()
{
    QFETCH(QString, layout);
    QFETCH(bool, rtl);
    QFETCH(QString, navigation);
    QFETCH(int, beforeMidpoint);
    QFETCH(int, atMidpoint);
    QFETCH(QString, gesture);
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.hardware.pageButtons = [] { return true; };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["tap_zones"] = layout;
    preferences["page_navigation"] = navigation;
    if (gesture.isEmpty())
        preferences["swipe_up_for_menu"] = true;
    else
        preferences["menu_gesture"] = gesture;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    auto files = test::engineBook(false, 3, 60);
    if (rtl)
        files["OEBPS/book.opf"].replace("page-progression-direction=\"ltr\"",
                                        "page-progression-direction=\"rtl\"");
    QVERIFY(writeBook(fixture.directory.path(), "tap-zones.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("tap-zones.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("page_progression_rtl").toBool(), rtl);
    if (gesture.isEmpty()) {
        const auto migrated = storage::readJson(fixture.paths.preferences());
        QCOMPARE(migrated.value("menu_gesture").toString(), QString("swipe_up"));
        QVERIFY(!migrated.contains("swipe_up_for_menu"));
    }
    QVERIFY(fixture.turnPage(1));
    QVERIFY(fixture.turnPage(1));

    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && page->isVisible());
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    if (gesture == "tap" || gesture == "tap_or_swipe") {
        const int initial = fixture.state().value("page").toInt();
        QVERIFY(page->topHeight() > 0);
        test::skipPageTurnWindow();
        QVERIFY(fixture.click(page, QPoint(page->width() / 2, page->topHeight() / 2)));
        QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
        QCOMPARE(fixture.state().value("page").toInt(), initial);
        return;
    }
    // The scaled desktop canvas can round adjacent points to the same pixel.
    const QPoint midpoint((page->width() + 1) / 2, (page->height() + 1) / 2);
    const QPoint before = midpoint - (layout == "top_bottom" ? QPoint(0, 1) : QPoint(1, 0));
    const int initial = fixture.state().value("page").toInt();
    test::skipPageTurnWindow();
    QTest::mouseClick(page, Qt::LeftButton, Qt::NoModifier, before);
    QTRY_COMPARE(fixture.state().value("page").toInt(), initial + beforeMidpoint);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    test::skipPageTurnWindow();
    QTest::mouseClick(page, Qt::LeftButton, Qt::NoModifier, midpoint);
    QTRY_COMPARE(fixture.state().value("page").toInt(), initial + beforeMidpoint + atMidpoint);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!fixture.visible("readingMenuControlsTop"));

    const QPoint lower(midpoint.x(), page->height() * 3 / 4);
    const QPoint upper(midpoint.x(), page->height() / 8);
    const bool downward = gesture == "swipe_down";
    QVERIFY(fixture.drag(page, downward ? upper : lower, downward ? lower : upper));
    QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
    QCOMPARE(fixture.state().value("page").toInt(), initial + beforeMidpoint + atMidpoint);

    // Loading One-handed preserves Swipes only. Choosing it again enables taps too.
    if (navigation == "swipes_only") {
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsControls"));
        QVERIFY(fixture.press("settingsTapZones"));
        QVERIFY(fixture.press("settingsTapZones_one_handed"));
        QVERIFY(fixture.press("settingsPageNavigation"));
        QTRY_VERIFY(fixture.visible("navigation_taps_and_swipes"));
        QVERIFY(fixture.widget("navigation_taps_and_swipes")->property("checked").toBool());
        for (const auto *name : { "navigation_taps_only", "navigation_buttons_only" })
            QVERIFY(fixture.widget(name) && !fixture.widget(name)->isEnabled());
        QVERIFY(fixture.click(fixture.widget("settingsPageNavigationPopup"), QPoint(2, 2)));
        const auto path = fixture.paths.preferences();
        QCOMPARE(storage::readJson(path).value("page_navigation"), QJsonValue("swipes_only"));
        QVERIFY(fixture.press("settingsClose"));
        QTRY_COMPARE(storage::readJson(path).value("page_navigation"),
                     QJsonValue("taps_and_swipes"));
        QCOMPARE(storage::readJson(path).value("tap_zones"), QJsonValue("one_handed"));
    }
}

// Checks independent navigation and swipe-direction choices through the production modal.
void DesktopTests::swipeChoices_data()
{
    screenshotVariants();
}

void DesktopTests::swipeChoices()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, false, false, [preset](ReaderHostServices &services) {
        services.hardware.pageButtons = [preset] { return preset == 2; };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    ::swipeChoices(fixture);
}
