#include "ui/dialogs/modal_overlay.h"
#include "suite.h"

#include "fixture.h"
#include <QScopeGuard>

using namespace desktop_tests;

// Cancel and a tap outside the Text size dialog keep the size and the controls.
void DesktopTests::liveTextSizeCancelled()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(openTextSizeOption(fixture));
    QPointer<QWidget> settings = fixture.widget("settingsPanel");
    const auto saved = storage::readJson(fixture.paths.preferences());
    for (const bool backdrop : { false, true }) {
        QVERIFY(fixture.press("settingsThemingTextSize"));
        QTRY_VERIFY(fixture.visible("uiTextSizeDialog"));
        QVERIFY(fixture.press("uiTextSizeLarger"));
        QVERIFY(fixture.press("uiTextSizeLarger"));
        if (backdrop) {
            auto *dialog = dynamic_cast<ui::ModalOverlay *>(fixture.widget("uiTextSizeDialog"));
            QVERIFY(dialog);
            const auto card = dialog->card()->geometry();
            QVERIFY(fixture.click(dialog, QPoint(card.center().x(), card.top() / 2)));
        } else {
            QVERIFY(fixture.press("uiTextSizeCancel"));
        }
        QTRY_VERIFY(!fixture.visible("uiTextSizeDialog"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QCoreApplication::processEvents();
        QVERIFY(settings && fixture.visible("settingsPanel"));
        QCOMPARE(ui::textScale(), 1.0);
        QCOMPARE(textSizeCaption(fixture), strings::localizedPercent(100));
        QCOMPARE(storage::readJson(fixture.paths.preferences()), saved);
    }
}

void DesktopTests::liveTextSizeRows_data()
{
    QTest::addColumn<int>("ppi");
    QTest::newRow("standard") << 300;
    QTest::newRow("elipsa") << 227;
}

// The Text size rows on the Display tab and in Theming open the same dialog with the same value.
void DesktopTests::liveTextSizeRows()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    QFETCH(int, ppi);
    const auto restoreDensity =
            qScopeGuard([previous = ui::density()] { ui::setDensity(previous); });
    Fixture fixture;
    QVERIFY(fixture.prepared);
    ui::setDensity(ppi);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(openTextSizeOption(fixture));
    QVERIFY(chooseTextSize(fixture, 110));
    QTRY_COMPARE(ui::textScale(), 1.1);
    QTRY_VERIFY(fixture.visible("settingsThemingTextSize")
                && !fixture.state().value("busy").toBool());
    QCOMPARE(textSizeCaption(fixture), strings::localizedPercent(110));
    QVERIFY(fixture.press("settingsDisplay"));
    QVERIFY(revealSettingsOption(fixture, "settingsTextSize"));
    QCOMPARE(textSizeCaption(fixture, "settingsTextSize"), strings::localizedPercent(110));
    for (const char *row : { "settingsTextSize", "settingsThemingTextSize" }) {
        if (QByteArray(row) == "settingsThemingTextSize")
            QVERIFY(fixture.press("settingsSystem")
                    && revealSettingsOption(fixture, "settingsTheming")
                    && fixture.press("settingsTheming")
                    && revealSettingsOption(fixture, "settingsThemingTextSize"));
        QVERIFY(fixture.press(row));
        QTRY_VERIFY(fixture.visible("uiTextSizeDialog"));
        QCOMPARE(qobject_cast<QSlider *>(fixture.widget("uiTextSizeSlider"))->value(), 110);
        QCOMPARE(fixture.window.readerWindow()->findChildren<QWidget *>("uiTextSizeDialog").size(),
                 1);
        QVERIFY(fixture.press("uiTextSizeCancel"));
        QTRY_VERIFY(!fixture.visible("uiTextSizeDialog"));
    }
    // Applied from the Display tab, Settings reopens there with the row.
    QVERIFY(fixture.press("settingsDisplay"));
    QVERIFY(chooseTextSize(fixture, 120, "settingsTextSize"));
    QTRY_COMPARE(ui::textScale(), 1.2);
    QTRY_VERIFY(fixture.visible("settingsTextSize") && !fixture.state().value("busy").toBool());
    QCOMPARE(textSizeCaption(fixture, "settingsTextSize"), strings::localizedPercent(120));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("interface_text_size").toInt(),
             120);

    // Apply can finish saving before the reader can replace its controls.
    auto *reader = fixture.window.readerWindow();
    const auto position = fixture.state().value("position");
    auto block = blockOverlayRebuild(reader);
    QVERIFY(chooseTextSize(fixture, 115, "settingsTextSize"));
    QTRY_VERIFY(slightlyLargerTextSaved(fixture));
    QTRY_VERIFY(!reader->pendingStorageSave() && !fixture.state().value("busy").toBool());
    QCOMPARE(ui::textScale(), 1.2);
    QVERIFY(fixture.visible("settingsTextSize"));
    block.reset();
    QTRY_COMPARE(ui::textScale(), 1.15);
    QVERIFY(fixture.visible("settingsTextSize"));
    QCOMPARE(textSizeCaption(fixture, "settingsTextSize"), strings::localizedPercent(115));
    QCOMPARE(fixture.state().value("position"), position);
    QCOMPARE(opened.count(), 1);
}

// The header and footer keep their sizes when the system or Settings enlarges interface text.
void DesktopTests::liveTextSizeStripsFit_data()
{
    QTest::addColumn<bool>("chosen");
    QTest::addColumn<bool>("largest");
    QTest::newRow("system") << false << false;
    QTest::newRow("chosen") << true << false;
    // The largest strip text, with the progress rule and its ticks.
    QTest::newRow("largest") << true << true;
}

void DesktopTests::liveTextSizeStripsFit()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    QFETCH(bool, chosen);
    QFETCH(bool, largest);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    if (largest) {
        using namespace headerfooter;
        auto layout = presetLayout(Preset::Default);
        layout.progressBar = layout.progressTicks = true;
        layout.headerSize = layout.footerSize = maximumSize;
        auto preferences = storage::readJson(fixture.paths.preferences());
        preferences[customKey] = toJson(layout);
        preferences[presetKey] = presetValue(Preset::Custom);
        preferences[textKey] = textSettings(layout);
        QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    }
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto *before = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(before);
    const int headerText = before->headerTextPixels(), footerText = before->footerTextPixels();
    const int topHeight = before->topHeight(), bottomHeight = before->bottomHeight();
    if (chosen) {
        QVERIFY(openTextSizeOption(fixture));
        QVERIFY(chooseTextSize(fixture, 125));
        QTRY_COMPARE(ui::textScale(), 1.25);
        QTRY_VERIFY(fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    } else {
        auto *textSize = fixture.window.findChild<QComboBox *>("desktopTextSizePicker");
        textSize->setCurrentIndex(textSize->findData(125));
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QCOMPARE(ui::textScale(), 1.25);
    }
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QCOMPARE(page->headerTextPixels(), headerText);
    QCOMPARE(page->footerTextPixels(), footerText);
    QCOMPARE(page->topHeight(), topHeight);
    QCOMPARE(page->bottomHeight(), bottomHeight);
    if (largest) {
        QVERIFY(page->chrome.progressBar);
        QTRY_VERIFY(!page->shownTicks().isEmpty());
    }
    QVERIFY(page->headerTextRect().height() > 0 && page->footerTextRect().height() > 0);
    QVERIFY2(ui::interfaceLineHeight(ui::headerFooterFont(page->headerTextPixels()))
                     <= page->headerTextRect().height(),
             "Header text is taller than its strip");
    QVERIFY2(ui::interfaceLineHeight(ui::headerFooterFont(page->footerTextPixels()))
                     <= page->footerTextRect().height(),
             "Footer text is taller than its strip");
}

void DesktopTests::liveTextSizeLegacyOption_data()
{
    QTest::addColumn<int>("platform");
    QTest::newRow("standard") << 100;
    QTest::newRow("larger") << 125;
}

// Opening a book replaces the old Slightly larger text option once.
void DesktopTests::liveTextSizeLegacyOption()
{
    if (largeTextVariant())
        QSKIP("This check chooses the platform's text size.");
    QFETCH(int, platform);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["slightly_larger_text"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    auto *textSize = fixture.window.findChild<QComboBox *>("desktopTextSizePicker");
    textSize->setCurrentIndex(textSize->findData(platform));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    // At the standard size the option gave 115%. A larger platform size
    // took precedence, so it still applies.
    QCOMPARE(ui::textScale(), platform == 100 ? 1.15 : 1.25);
    QTRY_VERIFY(!fixture.window.readerWindow()->pendingStorageSave());
    const auto saved = storage::readJson(fixture.paths.preferences());
    QVERIFY(!saved.contains("slightly_larger_text"));
    QCOMPARE(saved.contains("interface_text_size"), platform == 100);
    QCOMPARE(slightlyLargerTextSaved(fixture), platform == 100);
}
