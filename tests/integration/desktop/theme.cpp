#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/options/radio_list.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Icons start monochrome. The Default picker choice follows the host.
void DesktopTests::defaultIconTheme_data()
{
    QTest::addColumn<bool>("color");
    QTest::addColumn<int>("brand");
    QTest::addColumn<int>("expected");
    QTest::newRow("other") << true << int(ReaderBrand::Other) << int(ui::IconColor::Default);
    QTest::newRow("kobo") << true << int(ReaderBrand::Kobo) << int(ui::IconColor::NickelRed);
    QTest::newRow("tolino") << true << int(ReaderBrand::Tolino) << int(ui::IconColor::NickelBlue);
    QTest::newRow("monochrome-kobo")
            << false << int(ReaderBrand::Kobo) << int(ui::IconColor::Monochrome);
    QTest::newRow("monochrome-tolino")
            << false << int(ReaderBrand::Tolino) << int(ui::IconColor::Monochrome);
}

void DesktopTests::defaultIconTheme()
{
    QFETCH(bool, color);
    QFETCH(int, brand);
    QFETCH(int, expected);
    Fixture fixture(false, false, false, true, false, false,
                    [color, brand](ReaderHostServices &host) {
                        host.hardware.brand = static_cast<ReaderBrand>(brand);
                        host.display.colorDisplay = [color] { return color; };
                    });
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    const auto hasColoredInk = [](QWidget *widget) {
        const auto image = widget->grab().toImage().convertToFormat(QImage::Format_RGB32);
        for (int y = 0; y < image.height(); ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x)
                if (qAbs(qBlue(line[x]) - qRed(line[x])) > 40)
                    return true;
        }
        return false;
    };
    for (const auto *name : { "readingMenuSearchOpen", "readingMenuSettings" }) {
        QVERIFY2(fixture.visible(name), name);
        QVERIFY2(!hasColoredInk(fixture.widget(name)), name);
    }
    for (const auto *name : { "navigationChapters", "navigationLayout" }) {
        QVERIFY(fixture.visible(name));
        QCOMPARE(ui::tabIconColor(fixture.widget(name)), ui::IconColor::Monochrome);
        QVERIFY(!hasColoredInk(fixture.widget(name)));
    }
    QVERIFY(fixture.press("navigationSeek"));
    for (const auto *name : { "navigationPrevious", "navigationNext" }) {
        QTRY_VERIFY(fixture.visible(name));
        QVERIFY(!hasColoredInk(fixture.widget(name)));
    }
    QVERIFY(fixture.press("navigationSeek"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.visible("settingsSystem"));
    QVERIFY(!hasColoredInk(fixture.widget("settingsSystem")));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming") && fixture.press("settingsTheming"));
    auto *styleRow = static_cast<ui::CaptionButton *>(fixture.widget("settingsIconTheme"));
    QVERIFY(styleRow && styleRow->sample());
    styleRow->setDown(true);
    const auto pressedRow = styleRow->grab();
    const auto image = pressedRow.toImage();
    const auto corner = styleRow->sample()->geometry().topLeft();
    const qreal scale = pressedRow.devicePixelRatio();
    QCOMPARE(image.pixelColor(qRound(corner.x() * scale), qRound(corner.y() * scale)),
             ui::themeColors(styleRow).pressedPaper);
    styleRow->setDown(false);
    for (const auto *id : { "soft_disc", "keyline", "inset_badge" }) {
        QVERIFY(fixture.press("settingsIconTheme"));
        const auto name = QByteArray("settingsIconTheme_") + id;
        if (!fixture.visible(name.constData()))
            QVERIFY(fixture.press("settingsIconThemeNext"));
        QVERIFY(fixture.press(name.constData()));
        QCOMPARE(ui::widgetIconStyle(styleRow), ui::iconStyleFromId(id));
    }
    auto *colorRow = static_cast<ui::CaptionButton *>(fixture.widget("settingsIconColor"));
    QVERIFY(colorRow && colorRow->isVisible());
    QCOMPARE(colorRow->isEnabled(), color);
    QCOMPARE(colorRow->caption(), strings::get("settings.icon_monochrome").toUpper());
    if (!color) {
        colorRow->click();
        QVERIFY(!fixture.visible("settingsIconColor_default"));
        QVERIFY(!hasColoredInk(colorRow->sample()));
    } else {
        QVERIFY(fixture.press("settingsIconColor"));
        QVERIFY(fixture.visible("settingsIconColor_default"));
        QCOMPARE(hasColoredInk(fixture.widget("settingsIconColor_default")), true);
        auto *variety =
                static_cast<ui::DescribedOption *>(fixture.widget("settingsIconColor_color"));
        QVERIFY(variety && variety->previewWidget());
        const auto swatches = variety->previewWidget()->grab().toImage();
        QVector<QRgb> dots;
        QRgb previous = 0;
        const int y = swatches.height() / 2;
        for (int x = 1; x < swatches.width() - 1; ++x) {
            const auto pixel = swatches.pixel(x, y);
            // Sample solid interiors and skip antialiased edges and the row background.
            if (pixel != swatches.pixel(x, 0) && pixel == swatches.pixel(x - 1, y)
                && pixel == swatches.pixel(x + 1, y) && pixel != previous) {
                dots.append(pixel);
                previous = pixel;
            }
        }
        QCOMPARE(dots.size(), 3);
        QVERIFY(qRed(dots[0]) > qGreen(dots[0]));
        QVERIFY(qGreen(dots[1]) > qRed(dots[1]));
        QVERIFY(qBlue(dots[2]) > qGreen(dots[2]));
        QVERIFY(fixture.press("settingsIconColor_monochrome"));
        QVERIFY(fixture.press("settingsIconColor"));
        for (const auto *id : { "nickel_red", "nickel_blue" }) {
            const auto name = QByteArray("settingsIconColor_") + id;
            if (!fixture.visible(name.constData()))
                QVERIFY(fixture.press("settingsIconColorNext"));
            QVERIFY(fixture.press(name.constData()));
            QCOMPARE(ui::iconColorId(ui::tabIconColor(colorRow)), QString::fromLatin1(id));
            QVERIFY(fixture.press("settingsIconColor"));
        }
        if (!fixture.visible("settingsIconColor_default"))
            QVERIFY(fixture.press("settingsIconColorPrevious"));
        QVERIFY(fixture.press("settingsIconColor_default"));
        QCOMPARE(int(ui::tabIconColor(colorRow)), expected);
    }
    QVERIFY(fixture.press("settingsClose"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("ui_icon_style").toString(),
                 QStringLiteral("inset_badge"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("ui_icon_color").toString(),
                 color ? QStringLiteral("default") : QStringLiteral("monochrome"));
}

void DesktopTests::androidColorSchemes_data()
{
    QTest::addColumn<bool>("android");
    QTest::addColumn<bool>("color");
    QTest::addColumn<bool>("dark");
    QTest::newRow("android-light") << true << true << false;
    QTest::newRow("android-dark") << true << true << true;
    QTest::newRow("android-monochrome") << true << false << false;
    QTest::newRow("other-color") << false << true << false;
}

// Checks that Android color displays apply a scheme and its accent, and other hosts keep a neutral palette.
void DesktopTests::androidColorSchemes()
{
    QFETCH(bool, android);
    QFETCH(bool, color);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, false, false,
                    [android, color](ReaderHostServices &host) {
                        host.display.colorDisplay = [color] { return color; };
                        host.display.colorSchemes = android;
                    });
    auto saved = storage::readJson(fixture.paths.preferences());
    saved["ui_theme"] = QStringLiteral("custom");
    saved["ui_palette"] = QStringLiteral("blue");
    saved["ui_icon_color"] = QStringLiteral("nickel_red");
    QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *reader = fixture.window.readerWindow();
    const bool available = android && color;
    QCOMPARE(reader->palette().color(QPalette::Window),
             ui::themeColors(dark, available ? QStringLiteral("blue") : QString()).paper);
    QCOMPARE(ui::tabIconColor(reader),
             color ? ui::IconColor::NickelRed : ui::IconColor::Monochrome);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    QCOMPARE(fixture.widget("settingsColorTheme") != nullptr, available);
    QVERIFY(!fixture.widget("settingsThemePreset"));
    if (!available)
        return;

    const auto chooseScheme = [&](const char *id, ui::IconColor accent) {
        QVERIFY(fixture.press("settingsColorTheme"));
        const auto option = QByteArray("settingsColorTheme_") + id;
        if (!fixture.visible(option.constData()))
            QVERIFY(fixture.press("settingsColorThemeNext"));
        QVERIFY(fixture.press(option.constData()));
        const auto &scheme = ui::themeColors(dark, QString::fromLatin1(id));
        QCOMPARE(reader->palette().color(QPalette::Window), scheme.paper);
        QCOMPARE(fixture.widget("settingsColorTheme")
                         ->parentWidget()
                         ->palette()
                         .color(QPalette::Window),
                 scheme.paper);
        QCOMPARE(ui::tabIconColor(reader), accent);
    };
    chooseScheme("sage", ui::IconColor::Sage);
    chooseScheme("sepia", ui::IconColor::Sepia);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("ui_palette").toString(),
                 QStringLiteral("sepia"));
    saved = storage::readJson(fixture.paths.preferences());
    QCOMPARE(saved.value("ui_icon_color").toString(), QStringLiteral("default"));
    reader->close();
    QTRY_VERIFY(fixture.window.idle());

    auto *start = fixture.window.findChild<standalone::StartScreen *>();
    QVERIFY(start && start->libraryShown());
    start->applyLibraryTheme(saved, engineFontInputs(*assets, {}, {}).sources, true);
    const auto paper = ui::themeColors(dark, QStringLiteral("sepia")).paper;
    QCOMPARE(start->library()->palette().color(QPalette::Window), paper);
    start->showOpening();
    auto *opening = start->openingCanvas()->content->findChild<QDialog *>("opening");
    QVERIFY(opening);
    QCOMPARE(opening->palette().color(QPalette::Window), paper);
    start->releaseOpening();
}

// An old pastel profile keeps its tiles on every toolbar, with color confined to the tabs.
void DesktopTests::zenToolbarIconStyle()
{
    Fixture fixture;
    auto saved = storage::readJson(fixture.paths.preferences());
    saved["zen_mode"] = true;
    saved["ui_theme"] = QStringLiteral("custom");
    saved["ui_icon_style"] = QStringLiteral("pastel");
    QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    if (!fixture.visible("zenStats"))
        QVERIFY(fixture.press("readingPage"));
    const auto checkTile = [](QWidget *widget) {
        QVERIFY(widget && widget->isVisible());
        const auto image = widget->grab().toImage().convertToFormat(QImage::Format_RGB32);
        int tilePixels = 0;
        for (int y = 0; y < image.height(); ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                QVERIFY2(qIsGray(line[x]), qPrintable(widget->objectName()));
                tilePixels += line[x] == qRgb(225, 225, 225) || line[x] == qRgb(62, 62, 62);
            }
        }
        QVERIFY2(tilePixels > 16, qPrintable(widget->objectName()));
    };
    for (const auto *name : { "readingMenuReturn", "zenStats", "readingMenuSettings" })
        checkTile(fixture.widget(name));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    auto *start = fixture.window.findChild<standalone::StartScreen *>();
    QVERIFY(start && start->libraryShown());
    for (const auto *name : { "librarySearch", "libraryMore", "libraryViewHome", "libraryViewList",
                              "libraryViewGrid" })
        checkTile(start->library()->findChild<QWidget *>(name));
}

// Settings from the theme prototype select the theme they described.
void DesktopTests::prototypeThemeKeys()
{
    QCOMPARE(reader::savedThemeId({}), QStringLiteral("classic"));
    QCOMPARE(reader::savedInterfaceStyle({}).iconColor, ui::IconColor::Monochrome);
    QCOMPARE(reader::customInterfaceStyle({ { "ui_icon_style", "plain" } }).iconColor,
             ui::IconColor::Monochrome);
    QCOMPARE(reader::savedThemeId({ { "playful_theme", true } }), QStringLiteral("playful"));
    QCOMPARE(reader::savedThemeId({ { "ui_font_face", "Bitter" } }), QStringLiteral("custom"));
    const QJsonObject colorful{ { "ui_colorful_icons", true } };
    QCOMPARE(reader::savedThemeId(colorful), QStringLiteral("custom"));
    QCOMPARE(reader::savedInterfaceStyle(colorful).icons, ui::IconStyle::Tiles);
    QCOMPARE(reader::savedInterfaceStyle(colorful).iconColor, ui::IconColor::Variety);
    const QJsonObject rings{ { "ui_theme", "custom" }, { "ui_icon_style", "rings" } };
    QCOMPARE(reader::savedInterfaceStyle(rings).iconColor, ui::IconColor::Variety);
    auto custom = rings;
    custom["ui_icon_color"] = QStringLiteral("default");
    QCOMPARE(reader::savedInterfaceStyle(custom).icons, ui::IconStyle::Rings);
    QCOMPARE(reader::savedInterfaceStyle(custom).iconColor, ui::IconColor::Default);
    QCOMPARE(reader::savedThemeId({ { "ui_theme", "notebook" }, { "ui_colorful_icons", true } }),
             QStringLiteral("notebook"));

    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["ui_theme"] = QStringLiteral("playful");
    preferences["ui_font_face"] = QStringLiteral("NV Jost");
    preferences["ui_icon_style"] = QStringLiteral("rings");
    preferences["ui_palette"] = QStringLiteral("sepia");
    preferences["show_opening_cover"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(ui::interfaceFont().family(), QStringLiteral("Kalam"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsHideOpeningCover"));
    QVERIFY(fixture.press("settingsHideOpeningCover"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("show_opening_cover"),
                 QJsonValue(false));
    const auto saved = storage::readJson(fixture.paths.preferences());
    for (const auto *key : { "ui_theme", "ui_font_face", "ui_icon_style", "ui_palette" })
        QCOMPARE(saved.value(key), preferences.value(key));
}

// A new interface font restyles every widget. The busy notice and its bar
// show while that runs and are gone when it ends.
void DesktopTests::themeApplyProgress()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    auto *bar = fixture.widget("applyingProgress");
    QVERIFY(bar);

    struct Shows : QObject
    {
        int count = 0;
        QStringList texts;

        bool eventFilter(QObject *object, QEvent *event) override
        {
            if (event->type() == QEvent::Show) {
                ++count;
                if (auto *label =
                            static_cast<QWidget *>(object)->parentWidget()->findChild<QLabel *>(
                                    "updatingText"))
                    texts << label->text();
            }
            return false;
        }
    } shows;

    QVERIFY(revealSettingsOption(fixture, "settingsUiFont"));
    QVERIFY(fixture.press("settingsUiFont"));
    QTRY_VERIFY(fixture.visible("settingsFontPopup"));
    ui::DescribedOption *kalam = nullptr;
    for (int page = 0; page < 10 && !kalam; ++page) {
        for (auto *option :
             static_cast<ui::RadioList *>(fixture.widget("settingsFontChoices"))->options())
            if (option->isVisible() && option->text() == "Kalam")
                kalam = option;
        if (!kalam && (!fixture.visible("settingsFontNext") || !fixture.press("settingsFontNext")))
            break;
    }
    QVERIFY(kalam);
    bar->installEventFilter(&shows);
    QVERIFY(fixture.click(kalam));
    QTRY_COMPARE(ui::interfaceFont().family(), QStringLiteral("Kalam"));
    bar->removeEventFilter(&shows);
    QVERIFY(shows.count > 0);
    QCOMPARE(shows.texts.value(0), strings::get("reader.applying_theme"));
    QVERIFY(!bar->isVisible());
}

void DesktopTests::stylesheet()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    // Isolate CSS reload from the publisher styles of the general book.
    QVERIFY(createBook(fixture.directory.path()));
    const auto styledBook = fixture.directory.path() + "/text.epub";
    const auto cssPath = fixture.paths.directory + "/userstyle.css";
    QFile css(cssPath);
    const QByteArray rules = "p { color: #ff0000 !important; }";
    QVERIFY(css.open(QIODevice::WriteOnly));
    QCOMPARE(css.write(rules), rules.size());
    css.close();
    const auto redPixels = [&] {
        const auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        if (!page)
            return 0;
        const auto image = page->image.convertToFormat(QImage::Format_RGB32);
        int red = 0;
        for (int y = 0; y < image.height(); ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x)
                red += qRed(row[x]) > 180 && qGreen(row[x]) < 80 && qBlue(row[x]) < 80;
        }
        return red;
    };
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(styledBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QVERIFY(redPixels() > 100);
    QVERIFY(QFile::remove(cssPath));
    QVERIFY(redPixels() > 100); // Changes apply on the next opening.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuReturn"));
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    fixture.window.openBook(styledBook);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QCOMPARE(redPixels(), 0);
}

// After any theme changes, each reader panel and Settings page looks as
// it does when it is first built in the current theme. Views are visited
// both before and only after the changes, because a view that Qt has not
// polished yet takes its style in another order.
void DesktopTests::themeChanges()
{
    QVector<ThemeView> fresh[2], toggled[2], restored[2], unvisited[2];
    const auto open = [](Fixture &fixture) {
        selectPreview(fixture, 1);
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    };
    for (const bool dark : { false, true }) {
        {
            Fixture fixture(dark);
            QVERIFY(fixture.prepared);
            open(fixture);
            for (auto *views : { &fresh[dark], &toggled[dark], &restored[dark] }) {
                if (views != &fresh[dark])
                    toggleTheme(fixture);
                if (!QTest::currentTestFailed())
                    grabThemeViews(fixture, views);
                if (QTest::currentTestFailed())
                    return;
            }
        }
        Fixture fixture(dark);
        QVERIFY(fixture.prepared);
        open(fixture);
        toggleTheme(fixture);
        if (!QTest::currentTestFailed())
            toggleTheme(fixture);
        if (!QTest::currentTestFailed())
            grabThemeViews(fixture, &unvisited[dark]);
        if (QTest::currentTestFailed())
            return;
    }
    QStringList failures;
    for (const bool dark : { false, true }) {
        const QString theme = dark ? "dark" : "light";
        const auto check = [&](const QVector<ThemeView> &views, const QString &scenario) {
            const auto differences = themeViewDifferences(fresh[dark], views);
            if (!differences.isEmpty())
                failures << theme + ' ' + scenario + ":\n" + differences;
        };
        check(toggled[!dark], "after one change");
        check(restored[dark], "after two changes");
        check(unvisited[dark], "after two changes, visited afterwards");
    }
    for (const auto &failure : failures)
        qWarning().noquote() << failure;
    QVERIFY2(failures.isEmpty(), "Views differ from freshly built ones");
}
