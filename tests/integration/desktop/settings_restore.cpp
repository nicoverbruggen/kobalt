#include "ui/controls/buttons/caption_button.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks Settings > Defaults > Restore default presets: Cancel keeps the list, and a
// confirmed restore applies when Settings closes. Deleted and changed examples come back
// first, the user's own preset stays, and the appearance defaults are left alone.
// Restore book defaults returns only this book's text to what a new book
// starts with. The global margins stay.
void DesktopTests::settingsRestoreBook()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["new_book_text"] = "book";
    preferences["inherit_text_layout"] = false;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto original = fixture.state();
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceLarger"));
    QVERIFY(fixture.press("appearanceLarger"));
    QVERIFY(fixture.press("appearanceHeavier"));
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("appearanceWider"));
    QVERIFY(fixture.press("appearanceWider"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QTRY_VERIFY(!fixture.visible("readingMenuPanel"));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("font_pixels").toInt()
                                     > original.value("font_pixels").toInt(),
                             30000);
    const int margin = fixture.state().value("margin_pixels").toInt();
    QVERIFY(margin > original.value("margin_pixels").toInt());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsRestoreBookDefaults"));
    QVERIFY(fixture.press("settingsRestoreBookDefaults"));
    QTRY_VERIFY(fixture.visible("settingsRestoreBookConfirmation"));
    QVERIFY(fixture.press("settingsConfirmBookDefaults"));
    QTRY_VERIFY(!fixture.visible("settingsRestoreBookConfirmation"));
    auto *restore =
            dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsRestoreBookDefaults"));
    QVERIFY(restore && !restore->isEnabled());
    QCOMPARE(restore->text(), strings::get("reader.book_defaults_selected"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    const auto expected = appearance::bookDefaults(storage::readJson(fixture.paths.preferences()));
    QTRY_COMPARE_WITH_TIMEOUT(fixture.state().value("font_pixels"), expected.value("font_pixels"),
                              30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("weight_steps"), expected.value("weight_steps"));
    QCOMPARE(fixture.state().value("margin_pixels").toInt(), margin);
}

// A saved preset does not name the Theming row, which shows its
// description, and Back from Theming returns to the row's options page.
void DesktopTests::settingsPausedPresetCaption()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["ui_theme"] = "playful";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    auto *counter = fixture.window.readerWindow()->findChild<QLabel *>("settingsOptionsPage");
    QVERIFY(counter);
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    const auto systemPage = counter->text();
    auto *theming = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsTheming"));
    QVERIFY(theming);
    QVERIFY(theming->caption().isEmpty());
    QVERIFY(fixture.press("settingsTheming"));
    QVERIFY(fixture.press("settingsBack"));
    QCOMPARE(counter->text(), systemPage);
}

// With Same as last book, Restore book defaults restores Book default:
// the last book's text is usually this book's own.
void DesktopTests::settingsRestoreBookLast()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["new_book_text"] = "last";
    preferences["last_text_layout"] = QJsonObject{ { "font_pixels", 60 }, { "reading_ppi", 300 } };
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsRestoreBookDefaults"));
    QVERIFY(fixture.press("settingsRestoreBookDefaults"));
    QTRY_VERIFY(fixture.visible("settingsRestoreBookConfirmation"));
    QVERIFY(fixture.press("settingsConfirmBookDefaults"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    auto bookDefault = storage::readJson(fixture.paths.preferences());
    bookDefault["new_book_text"] = "book";
    const auto expected = appearance::bookDefaults(bookDefault).value("font_pixels");
    QVERIFY(expected.toInt() != 60);
    QTRY_COMPARE_WITH_TIMEOUT(fixture.state().value("font_pixels"), expected, 30000);
}
