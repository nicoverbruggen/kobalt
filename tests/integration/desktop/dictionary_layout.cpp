#include "app/reader/settings/dialogs/settings_font_sheet.h"
#include "ui/controls/paged_text.h"
#include "ui/controls/labels/sample_label.h"
#include "ui/controls/buttons/caption_button.h"
#include "suite.h"
#include "app/reader/settings/settings_panel.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::dictionarySafeArea()
{
    SafeArea safe;
    Fixture fixture(false, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.display.safeArea = [&safe](QSize) { return safe; };
    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    const auto size = reader->size();
    safe = { 480, 0, 0 };
    reader->refreshHostPresentation();
    QTRY_VERIFY(reader->readyForPresentation());
    QCOMPARE(reader->size(), size);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QCOMPARE(page->y(), safe.top);
    const auto point = fixture.wordPoint();
    QVERIFY(point.y() < reader->height() / 2);
    QVERIFY(page->mapTo(reader, point).y() > reader->height() / 2);
    QVERIFY(fixture.selectWord(page, point));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QVERIFY(fixture.press("dictionaryResize"));
    QCOMPARE(fixture.widget("dictionary")->y(), safe.top);
}

void DesktopTests::dictionaryAppearance_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("thickness");
    QTest::addColumn<int>("uiWeight");
    QTest::newRow("book") << false << 6 << 2;
    QTest::newRow("ui-limit") << false << 8 << 4;
    QTest::newRow("above-ui-range") << true << 12 << 4;
    QTest::newRow("ui") << false << 2 << 6;
    QTest::newRow("equal") << true << 8 << 8;
    QTest::newRow("regular") << false << 0 << 0;
}

// Compare the selected thickness with the UI setting, including the cached previews.
void DesktopTests::dictionaryAppearance()
{
    QFETCH(bool, dark);
    QFETCH(int, thickness);
    QFETCH(int, uiWeight);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["last_text_layout"] =
            QJsonObject{ { "weight_steps", thickness }, { "font_face", "Libron" } };
    preferences["ui_added_weight"] = uiWeight;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto position = fixture.state().value("position");
    auto bodyFace = fixture.state().value("font_face").toString();
    if (bodyFace.isEmpty())
        bodyFace = fixture.state().value("text_font_face").toString();
    if (bodyFace.isEmpty())
        bodyFace = QString::fromLatin1(defaultFontFace);
    auto *definition = dynamic_cast<ui::PagedText *>(fixture.widget("dictionaryDefinition"));
    QVERIFY(definition);
    QVERIFY(fixture.selectWord(page, fixture.wordPoint()));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QCOMPARE(definition->textFont().family(), bodyFace);
    QCOMPARE(fixture.state().value("weight_steps").toInt(), thickness);
    QCOMPARE(definition->textWeight(), qMax(thickness, uiWeight));
    definition->setHtml("<p>Test <b>definition</b></p>");
    const auto rendered = definition->grab().toImage();
    definition->setTextFont(definition->textFont(), thickness || uiWeight ? 0 : 6);
    QVERIFY(definition->grab().toImage() != rendered);
    QVERIFY(fixture.dismissDictionary());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(!fixture.visible("settingsDictionaryFontSize"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    const auto checkHint = [&](bool expected) {
        QVERIFY(revealSettingsOption(fixture, "settingsUiWeight"));
        QVERIFY(fixture.press("settingsUiWeight"));
        auto *popup = fixture.widget("settingsUiWeightPopup");
        QVERIFY(popup && popup->isVisible());
        const auto hint = strings::get(thickness >= 8 ? "settings.dictionary_weight_limit"
                                                      : "settings.dictionary_weight_minimum")
                                  .arg(thickness);
        bool found = false;
        for (auto *label : popup->findChildren<QLabel *>())
            found |= label->text() == hint && label->isVisible();
        QCOMPARE(found, expected);
        for (int steps : { 0, 2, 4, 6, 8 }) {
            auto *option = fixture.widget(qPrintable(QString("settingsUiWeight%1").arg(steps)));
            QVERIFY(option && option->isEnabled());
        }
        QTest::keyClick(popup, Qt::Key_Escape);
        QTRY_VERIFY(!fixture.visible("settingsUiWeightPopup"));
    };
    checkHint(thickness > uiWeight);
    if (thickness == 6) {
        // Keep the same Theming page while Bold Reading suspends and restores Thickness.
        QVERIFY(revealSettingsOption(fixture, "settingsDictionaryFont"));
        const auto row = [&] { return fixture.widget("settingsDictionaryFont")->grab().toImage(); };
        const auto original = row();
        for (bool bold : { true, false }) {
            QVERIFY(fixture.press("settingsBack"));
            QVERIFY(fixture.press("settingsDisplay"));
            QVERIFY(revealSettingsOption(fixture, "settingsBionicReading"));
            QVERIFY(fixture.press("settingsBionicReading"));
            QTRY_COMPARE(fixture.state().value("bold_reading").toString(),
                         bold ? QStringLiteral("bold") : QStringLiteral("off"));
            QTRY_VERIFY(!fixture.state().value("busy").toBool());
            QVERIFY(fixture.press("settingsSystem"));
            QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
            QVERIFY(fixture.press("settingsTheming"));
            QVERIFY(revealSettingsOption(fixture, "settingsDictionaryFont"));
            QCOMPARE(row() != original, bold);
            checkHint(!bold);
        }
        // A live edit can overtake Thickness and remove the hint.
        QVERIFY(revealSettingsOption(fixture, "settingsUiWeight"));
        QVERIFY(fixture.press("settingsUiWeight"));
        QVERIFY(fixture.press("settingsUiWeight8"));
        QTRY_VERIFY(!fixture.visible("settingsUiWeightPopup"));
        uiWeight = 8;
        checkHint(false);
    }
    QVERIFY(revealSettingsOption(fixture, "settingsDictionaryFontSize"));
    QVERIFY(fixture.press("settingsDictionaryFontSize"));
    QTRY_VERIFY(fixture.visible("settingsDictionaryFontSizePopup"));
    auto *defaultPreview = fixture.widget("settingsDictionaryFontPreview100");
    QVERIFY(defaultPreview);
    auto *defaultSample = dynamic_cast<ui::SampleLabel *>(defaultPreview->findChild<QLabel *>());
    QVERIFY(defaultSample);
    QCOMPARE(defaultSample->font().family(), bodyFace);
    QCOMPARE(defaultSample->sampleAppearance().weight, qMax(thickness, uiWeight));
    QVERIFY(fixture.press("settingsDictionaryFontSize100"));
    QVERIFY(revealSettingsOption(fixture, "settingsDictionaryFont"));
    auto *fontOption = dynamic_cast<ui::CaptionButton *>(fixture.widget("settingsDictionaryFont"));
    QVERIFY(fontOption);
    QCOMPARE(fontOption->typefacePreview(), bodyFace);
    QVERIFY(fixture.press("settingsDictionaryFont"));
    QTRY_VERIFY(fixture.visible("settingsFontPopup"));
    QAbstractButton *chosen = nullptr;
    for (int attempt = 0; attempt < 12 && !chosen; ++attempt) {
        for (auto *option : reader->findChildren<QAbstractButton *>())
            if (option->isVisible() && option->objectName().startsWith("settingsFontChoice")
                && kobalt::reader::fontChoiceFamily(option) == "Libron")
                chosen = option;
        if (!chosen)
            QVERIFY(fixture.press("settingsFontNext"));
    }
    QVERIFY(chosen);
    QVERIFY(fixture.press(qPrintable(chosen->objectName())));
    QTRY_VERIFY(!fixture.visible("settingsFontPopup"));
    checkHint(false);
    QVERIFY(revealSettingsOption(fixture, "settingsDictionaryFontSize"));
    QVERIFY(fixture.press("settingsDictionaryFontSize"));
    QTRY_VERIFY(fixture.visible("settingsDictionaryFontSizePopup"));
    auto *popup = fixture.widget("settingsDictionaryFontSizePopup");
    auto *preview = fixture.widget("settingsDictionaryFontPreview100");
    QVERIFY(preview);
    auto *sampleLabel = dynamic_cast<ui::SampleLabel *>(preview->findChild<QLabel *>());
    QVERIFY(sampleLabel);
    QCOMPARE(sampleLabel->sampleAppearance().weight, uiWeight);
    for (int percent : appearance::dictionaryFontSizes) {
        auto *option =
                fixture.widget(qPrintable(QString("settingsDictionaryFontSize%1").arg(percent)));
        QVERIFY(option && option->isVisible());
        QVERIFY(popup->rect().contains(QRect(option->mapTo(popup, QPoint()), option->size())));
    }
    QVERIFY(fixture.press("settingsDictionaryFontSize140"));
    QVERIFY(revealSettingsOption(fixture, "settingsDictionaryAlignment"));
    QVERIFY(fixture.press("settingsDictionaryAlignment"));
    QVERIFY(fixture.press("settingsDictionaryAlignment_center"));
    QVERIFY(!storage::readJson(fixture.paths.preferences()).contains("dictionary_font_face"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(
            storage::readJson(fixture.paths.preferences()).value("dictionary_font_face").toString(),
            QString("Libron"));
    QCOMPARE(storage::readJson(fixture.paths.preferences()).value("dictionary_font_size").toInt(),
             140);
    QCOMPARE(
            storage::readJson(fixture.paths.preferences()).value("dictionary_alignment").toString(),
            QStringLiteral("center"));
    QCOMPARE(fixture.state().value("position"), position);
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.selectWord(page, fixture.wordPoint()));
    QTRY_VERIFY(fixture.visible("dictionary"));
    definition = dynamic_cast<ui::PagedText *>(fixture.widget("dictionaryDefinition"));
    QVERIFY(definition);
    QCOMPARE(definition->textFont().family(), QString("Libron"));
    QCOMPARE(definition->textWeight(), uiWeight);
    QCOMPARE(definition->textFont().pixelSize(), ReadingCard::bodyFont("Libron", 140).pixelSize());
    definition->setHtml(QStringLiteral("<p align='left'>Short definition.</p>"));
    const auto sample = definition->grab().toImage();
    const auto ink = returnInkBounds(sample, sample.rect(), dark);
    QVERIFY(!ink.isEmpty());
    QVERIFY(qAbs(ink.center().x() - sample.rect().center().x()) <= 3);
    QVERIFY(fixture.dismissDictionary());
    reader->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    definition = dynamic_cast<ui::PagedText *>(fixture.widget("dictionaryDefinition"));
    QVERIFY(definition);
    QCOMPARE(definition->textFont().family(), QString("Libron"));
    QCOMPARE(definition->textFont().pixelSize(), ReadingCard::bodyFont("Libron", 140).pixelSize());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(fixture.press("settingsRestoreDefaults"));
    QTRY_VERIFY(fixture.visible("settingsRestoreConfirmation"));
    QVERIFY(fixture.press("settingsConfirmDefaults"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto defaults = storage::readJson(fixture.paths.preferences());
    QVERIFY(defaults.value("dictionary_font_face").toString().isEmpty());
    QCOMPARE(defaults.value("dictionary_font_size").toInt(), 100);
    QCOMPARE(defaults.value("dictionary_alignment").toString(), QStringLiteral("default"));
}

void DesktopTests::dictionaryRedraw_data()
{
    bookmarks_data();
}

void DesktopTests::dictionaryRedraw()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDictionaries"));
    QTRY_VERIFY(fixture.visible("dictionaryRow0"));
    auto *dictionaries = dynamic_cast<reader::DictionariesPage *>(fixture.widget("dictionaries"));
    QVERIFY(dictionaries);
    dictionaries->setStorage({}, 32000000000LL);
    // Resizing the page queues the list layout and then a canvas repaint.
    // Sample the visible title after those updates reach the preview.
    const auto titleHasInk = [&] {
        auto *row = fixture.widget("dictionaryRow0");
        if (!row)
            return false;
        auto *reader = fixture.window.readerWindow();
        auto *canvas = reader->graphicsProxyWidget()->scene()->views().first();
        for (auto *label : row->findChildren<QLabel *>()) {
            if (!label->isVisible() || !label->text().contains("English"))
                continue;
            if (label->palette().color(QPalette::WindowText)
                != (dark ? QColor(Qt::white) : QColor(Qt::black)))
                return false;
            const auto at = [&](QPoint point) {
                return canvas->viewport()->mapTo(fixture.window.centralWidget(),
                                                 canvas->mapFromScene(label->mapTo(reader, point)));
            };
            const QImage frame(fixture.window.saveScreenshot(fixture.directory.path()));
            const auto scale = frame.devicePixelRatio();
            const QRect bounds(at(label->rect().topLeft()) * scale,
                               at(label->rect().bottomRight()) * scale);
            if (!frame.rect().contains(bounds))
                return false;
            int ink = 0;
            const auto pixels = frame.convertToFormat(QImage::Format_ARGB32);
            for (int y = bounds.top() + 2; y < bounds.bottom() - 2; ++y)
                for (int x = bounds.left() + 2; x < bounds.right() - 2; ++x) {
                    const auto pixel = pixels.pixel(x, y);
                    const int gray = qGray(pixel);
                    ink += qAlpha(pixel) > 200 && (dark ? gray > 200 : gray < 80);
                }
            return ink > 10;
        }
        return false;
    };
    QTRY_VERIFY2(titleHasInk(), "The visible dictionary title never reached the canvas");
}
