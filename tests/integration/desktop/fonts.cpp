#include "app/reader/settings/dialogs/settings_font_sheet.h"
#include "app/reader/panels/choice_screen.h"
#include "app/reader/panels/choice.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/buttons/caption_button.h"
#include "suite.h"
#include "app/reader/settings/settings_panel.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks that a reused font cell repaints its whole area after paging.
// Qt 5.2 does not repaint a hidden caption's area; desktop Qt 6 does, so this cannot show that failure.
void DesktopTests::fontPagingClearsCaptions()
{
    // Font pages reuse their cells. A cell that shows another font must
    // repaint completely, so a caption from the previous page cannot stay
    // on screen. Qt 5.2 on Kobo leaves a hidden caption's area unpainted
    // unless the cell asks for a full repaint. Desktop Qt 6 repaints that
    // area by itself, so this check guards the contract but cannot show
    // the Qt 5.2 failure.
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_VERIFY(fixture.visible("choices"));
    auto *choices = dynamic_cast<ChoiceScreen *>(fixture.widget("choices"));
    QVERIFY(choices);
    QVector<Choice> fonts{
        { "Publisher Fonts", {}, "testFont0", "Fonts", 0, -1, "No embedded fonts\nUses Libron" }
    };
    for (int i = 1; i < 40; ++i)
        fonts.append(
                { QString("Font %1").arg(i), "Libron", QString("testFont%1").arg(i), "Fonts" });
    choices->showChoices("Font", fonts, {}, ChoiceScreen::Mode::Fonts);
    QTRY_VERIFY(fixture.visible("testFont0Detail"));
    auto *cell = fixture.widget("testFont0");
    QVERIFY(cell);
    QTest::qWait(100);

    struct Paints : QObject
    {
        QRegion painted;

        bool eventFilter(QObject *, QEvent *event) override
        {
            if (event->type() == QEvent::Paint)
                painted += static_cast<QPaintEvent *>(event)->region();
            return false;
        }
    } paints;

    cell->installEventFilter(&paints);
    QVERIFY(fixture.press("fontPagerNext"));
    QTRY_VERIFY(cell->isVisible() && cell->objectName() != "testFont0");
    QTRY_VERIFY2(paints.painted.contains(cell->rect()),
                 "A reused font cell kept pixels from the previous page");
    cell->removeEventFilter(&paints);
}

// Checks bundled families, both sides of the interface font limit and retention after selection.
void DesktopTests::interfaceFontSizeLimit()
{
    QTemporaryDir fonts;
    QVERIFY(fonts.isValid());
    const auto source = assets->file("fonts/ebook-supplemental/NV_Bitter-Regular.ttf");
    const auto small = fonts.filePath("KF_Small.ttf"), large = fonts.filePath("KF_Large.ttf");
    QVERIFY(test::renamedFontFixture(source, small, "NV Bitter", "KF Little"));
    QVERIFY(test::renamedFontFixture(source, large, "NV Bitter", "KF Bigger"));
    // Padding after the tables leaves the font valid.
    QVERIFY(QFile::resize(small, interfaceFontByteLimit - 1));
    QVERIFY(QFile::resize(large, interfaceFontByteLimit));
    Fixture fixture(false, false, false, true, false, false, {}, fonts.path());
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    QVERIFY(revealSettingsOption(fixture, "settingsUiFont"));
    QVERIFY(fixture.press("settingsUiFont"));
    QTRY_VERIFY(fixture.visible("settingsFontPopup"));
    auto *list = static_cast<ui::RadioList *>(fixture.widget("settingsFontChoices"));
    QVERIFY(list);
    ui::DescribedOption *smallRow = nullptr, *largeRow = nullptr;
    QStringList enabledFamilies;
    for (auto *option : list->options()) {
        const auto family = kobalt::reader::fontChoiceFamily(option);
        if (option->isEnabled())
            enabledFamilies.append(family);
        if (family == "KF Little")
            smallRow = option;
        if (family == "KF Bigger")
            largeRow = option;
    }
    QVERIFY(enabledFamilies.contains("NV Garamond"));
    QVERIFY(enabledFamilies.contains("NV Charis"));
    QVERIFY(smallRow && largeRow);
    QVERIFY(smallRow->isEnabled());
    QVERIFY(!largeRow->isEnabled());
    QCOMPARE(largeRow->accessibleDescription(), strings::get("settings.font_too_large"));
    fixture.press(largeRow->objectName().toLatin1().constData());
    QVERIFY2(fixture.visible("settingsFontPopup"), "A disabled font was chosen");
    QVERIFY(fixture.press(smallRow->objectName().toLatin1().constData()));
    QTRY_COMPARE(ui::interfaceFont().family(), QString("KF Little"));
    // The chosen faces stay in memory: interface text draws without the file.
    QVERIFY(QFile::remove(small));
    ui::refreshInterfaceText(fixture.window.readerWindow());
    QVERIFY(!ui::renderPrivateText("Mark text", ui::interfaceFont(20)).image.isNull());
}

// Checks the selected KF row in both font pickers, unchanged defaults and the reading position after reopening.
void DesktopTests::kfFontVariants_data()
{
    QTest::addColumn<bool>("personalFirst");
    QTest::newRow("default") << false;
    QTest::newRow("sideloaded-first") << true;
}

void DesktopTests::kfFontVariants()
{
    QFETCH(bool, personalFirst);
    QTemporaryDir fonts;
    QVERIFY(fonts.isValid());
    const auto path = fonts.filePath("KF_Bitter.ttf");
    QVERIFY(!ui::registerPrivateInterfaceFont(path, "KF Bitter"));
    QVERIFY(test::renamedFontFixture(assets->file("fonts/ebook-supplemental/NV_Bitter-Regular.ttf"),
                                     path, "NV Bitter", "KF Bitter"));
    QVERIFY(!ui::registerPrivateInterfaceFont(path, "KF Bitter"));
    Fixture fixture(false, false, false, true, false, false, {}, fonts.path());
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["default_font_face"] = "KF Bitter";
    preferences[appearance::inheritTextLayoutKey] = false;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    const auto position = fixture.state().value("position");
    QCOMPARE(fixture.state().value("font_face"), QJsonValue("KF Bitter"));
    QVERIFY(fixture.press("readingPage"));
    if (personalFirst) {
        QVERIFY(fixture.press("readingMenuSettings"));
        QVERIFY(fixture.press("settingsSystem"));
        QVERIFY(revealNitpick(fixture, "settingsSideloadedFontsFirst"));
        QVERIFY(fixture.press("settingsSideloadedFontsFirst"));
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel"));
        QTRY_VERIFY(storage::readJson(fixture.paths.preferences())
                            .value("sideloaded_fonts_first")
                            .toBool());
        if (!fixture.visible("navigationText"))
            QVERIFY(fixture.press("readingPage"));
    }
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_VERIFY(fixture.visible("choices"));
    QVERIFY(!ui::nativeEditorFontData(QFont("KF Bitter")).isEmpty());
    auto *picker = fixture.widget("choices");
    bool selected = false;
    for (auto *button : picker->findChildren<QAbstractButton *>())
        selected |= button->isVisible() && button->isChecked()
                && button->accessibleName() == "KF Bitter";
    QVERIFY(selected);
    auto *grid = static_cast<ChoiceScreen *>(picker);
    QStringList families;
    auto *counter = qobject_cast<QLabel *>(fixture.widget("fontPagerPage"));
    QVERIFY(counter);
    const auto startPage = counter->text();
    QCOMPARE(startPage.startsWith("1 "), personalFirst);
    for (int page = 0; page < 20; ++page) {
        const auto pageFamilies = grid->fontSamples().keys();
        if (labelText(fixture, "fontSection") == "UI FONTS")
            QCOMPARE(pageFamilies,
                     (QStringList{ "IBM Plex Mono", "IBM Plex Sans", "Kalam", "Playpen Sans" }));
        else
            QVERIFY(!pageFamilies.contains("IBM Plex Sans"));
        families.append(pageFamilies);
        QVERIFY(fixture.press("fontPagerNext"));
        if (counter->text() == startPage)
            break;
    }
    QCOMPARE(counter->text(), startPage);
    for (const auto *face : { "IBM Plex Mono", "IBM Plex Sans", "Kalam", "Playpen Sans", "Basker",
                              "Adelph", "Yrsa", "Castoro", "Halcyon", "Aleo", "Andada", "Cartisse",
                              "Publica", "Alegreya", "Scarlet", "Technical" })
        QVERIFY2(families.contains(face), face);
    QVERIFY(!families.contains("Noto Serif"));
    QVERIFY(!families.contains("Noto Sans Math"));
    QVERIFY(!families.contains("Noto Serif Armenian"));

    QVERIFY(fixture.press("fontClose"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsDefaultFont"));
    QVERIFY(fixture.press("settingsDefaultFont"));
    QTRY_VERIFY(fixture.visible("settingsFontChoices"));
    QAbstractButton *selectedOption = nullptr;
    for (auto *button : fixture.widget("settingsFontChoices")->findChildren<QAbstractButton *>())
        if (kobalt::reader::fontChoiceFamily(button) == "KF Bitter")
            selectedOption = button;
    QVERIFY(selectedOption && selectedOption->isChecked());
    QVERIFY(fixture.click(selectedOption));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("default_font_face"),
             QJsonValue("KF Bitter"));
    QCOMPARE(fixture.state().value("font_face"), QJsonValue("KF Bitter"));
    QCOMPARE(fixture.state().value("position"), position);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("font_face"), QJsonValue("KF Bitter"));
    QCOMPARE(fixture.state().value("position"), position);
}

void DesktopTests::publisherFontDefault()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[appearance::inheritTextLayoutKey] = false;
    preferences["default_font_face"] = "Noto Serif";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto originalFace = fixture.state().value("font_face");
    QCOMPARE(originalFace.toString(), QString("Noto Serif"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_COMPARE(labelText(fixture, "fontSection"), QString("SUPPLEMENTAL FONTS (INTERNATIONAL)"));
    auto *fontChoices = fixture.widget("choices");
    QAbstractButton *saved = nullptr;
    for (auto *button : fontChoices->findChildren<QAbstractButton *>())
        if (button->isVisible() && button->isChecked() && button->accessibleName() == "Noto Serif")
            saved = button;
    QVERIFY(saved);
    auto *detail = fontChoices->findChild<QLabel *>(saved->objectName() + "Detail");
    QVERIFY(detail && detail->text().contains(strings::get("reader.default_font").toUpper()));
    QVERIFY(fixture.press("fontClose"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsDefaultFont"));
    QVERIFY(fixture.press("settingsDefaultFont"));
    QTRY_VERIFY(fixture.visible("settingsFontChoices"));
    auto *previous = qobject_cast<QPushButton *>(fixture.widget("settingsFontPrevious"));
    QVERIFY(previous);
    while (previous->isEnabled())
        QVERIFY(fixture.click(previous));
    QTRY_VERIFY(fixture.visible("settingsFontChoice0"));
    auto *publisher = qobject_cast<QAbstractButton *>(fixture.widget("settingsFontChoice0"));
    QVERIFY(publisher);
    QCOMPARE(publisher->text(), strings::get("reader.publisher_fonts"));
    QVERIFY(kobalt::reader::fontChoiceFamily(publisher).isEmpty());
    QVERIFY(fixture.press("settingsFontChoice0"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    auto stored = storage::readJson(fixture.paths.preferences());
    QCOMPARE(stored.value("schema").toInt(), 1);
    QCOMPARE(stored.value("default_font_face"), QJsonValue(""));
    QCOMPARE(fixture.state().value("font_face"), originalFace);
    QCOMPARE(fixture.state().value("default_font_face").toString(), QString(defaultFontFace));
    // Reopening Settings must retain Publisher rather than repair it to Libron.
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsDefaultFont"));
    auto *defaultButton = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsDefaultFont"));
    QVERIFY(defaultButton);
    QCOMPARE(defaultButton->caption(), strings::get("reader.publisher_fonts").toUpper());
    QVERIFY(fixture.press("settingsDefaultFont"));
    QTRY_VERIFY(fixture.visible("settingsFontChoice0"));
    QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget("settingsFontChoice0"))->isChecked());
    QVERIFY(fixture.press("settingsFontChoice0"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    const auto other = fixture.directory.path() + "/publisher-default.epub";
    QVERIFY(copyAsOtherBook(book, other));
    fixture.window.openBook(other);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("font_face"), QJsonValue(""));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_VERIFY(fixture.visible("fontChoice0"));
    auto *picker = dynamic_cast<ChoiceScreen *>(fixture.widget("choices"));
    QVERIFY(picker);
    QVERIFY(picker->findChild<QLabel *>("fontChoice0Detail")
                    ->text()
                    .contains(strings::get("reader.default_font").toUpper()));
    auto *selectedFont = qobject_cast<QAbstractButton *>(fixture.widget("fontChoice0"));
    QVERIFY(selectedFont && selectedFont->isChecked());
    for (int repeat = 0; repeat < 2; ++repeat) {
        QVERIFY(fixture.press("fontChoice0"));
        QVERIFY(selectedFont->isChecked());
        QCOMPARE(fixture.state().value("font_face"), QJsonValue(""));
        QVERIFY(!fixture.state().value("preview_busy").toBool());
    }
    auto *amaron = picker->findChild<QAbstractButton *>("fontChoice2");
    auto *help = picker->findChild<QAbstractButton *>("fontDefaultSlot");
    QVERIFY(amaron && help);
    QCOMPARE(amaron->accessibleName(), QString("Amaron"));
    QCOMPARE(help->geometry().right(), picker->width() - 1);
    auto *pageCounter = fixture.widget("fontPagerPage");
    QVERIFY(pageCounter);
    QCOMPARE(help->geometry().bottom(), pageCounter->parentWidget()->y() - 1);
    // The help slot is separate from the empty Publisher font value.
    QVERIFY(fixture.press("fontDefaultSlot"));
    QTRY_VERIFY(fixture.visible("fontDefaultDialog"));
    QVERIFY(!fixture.visible("fontDefaultCancel"));
    QVERIFY(fixture.press("fontDefaultConfirm"));
    QTRY_VERIFY(!fixture.widget("fontDefaultDialog"));
    QTest::keyClick(fixture.widget("fontChoice1"), Qt::Key_F10, Qt::ShiftModifier);
    QTRY_VERIFY(fixture.visible("fontDefaultCancel"));
    QVERIFY(fixture.press("fontDefaultConfirm"));
    QTRY_VERIFY(!fixture.widget("fontDefaultDialog"));
    QTRY_COMPARE(
            storage::readJson(fixture.paths.preferences()).value("default_font_face").toString(),
            QString(defaultFontFace));
    QTRY_VERIFY(!fixture.state().value("preview_busy").toBool());
    QTest::keyClick(fixture.widget("fontChoice0"), Qt::Key_F10, Qt::ShiftModifier);
    QTRY_VERIFY(fixture.visible("fontDefaultCancel"));
    QCOMPARE(fixture.widget("fontDefaultTitle")->property("text").toString(),
             strings::get("reader.make_default_font").arg(strings::get("reader.publisher_fonts")));
    QVERIFY(fixture.press("fontDefaultCancel"));
    QTRY_VERIFY(!fixture.widget("fontDefaultDialog"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("default_font_face").toString(),
             QString(defaultFontFace));
    QTest::keyClick(fixture.widget("fontChoice0"), Qt::Key_F10, Qt::ShiftModifier);
    QTRY_VERIFY(fixture.visible("fontDefaultCancel"));
    QVERIFY(fixture.press("fontDefaultConfirm"));
    QTRY_VERIFY(!fixture.widget("fontDefaultDialog"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("default_font_face"),
                 QJsonValue(""));
    QTRY_VERIFY(!fixture.state().value("preview_busy").toBool());
    QVERIFY(fixture.press("fontClose"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("readingMenuPanel") && !fixture.state().value("busy").toBool());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 3);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("font_face"), originalFace);
}
