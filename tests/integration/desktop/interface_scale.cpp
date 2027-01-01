#include "ui/controls/options/described_option.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Kobo's Large Print Mode enlarges interface text, at most to 150%.
// Controls keep their size.
void DesktopTests::largeInterfaceScale()
{
    // A book opened from Nickel has a Light tab and a Back button.
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.display.backButtonLabel = strings::get("common.back");
    });
    QVERIFY(fixture.prepared);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(1);
    auto *textSize = fixture.window.findChild<QComboBox *>("desktopTextSizePicker");
    textSize->setCurrentIndex(textSize->findData(125));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    if (!fixture.visible("bottomNavigation"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("bottomNavigation"));
    // The desktop picker sets the same scales as Kobo and Android.
    QCOMPARE(ui::textScale(), 1.25);
    QCOMPARE(ui::metrics::chrome::tabIcon, qRound(ui::px(48) * 1.1));
    const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
    const auto save = [&](const QString &name) {
        QCoreApplication::processEvents();
        return output.isEmpty()
                || fixture.window.readerWindow()->grab().save(output + "/large-" + name + ".png");
    };
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(fixture.window.grab().save(output + "/large-window.png"));
    }
    QVERIFY(save("menu"));
    // The tabs keep their size, and at 125% their labels still fit.
    for (const char *name : { "navigationChapters", "navigationSeek", "navigationText",
                              "navigationLayout", "navigationLight", "navigationStats" })
        QVERIFY2(!fixture.widget(name)->property("labels_hidden").toBool(), name);
    QVERIFY(fixture.widget("readingMenuReturn")->width() > int(ui::metrics::chrome::cellWidth));
    QCOMPARE(fixture.widget("readingMenuReturn")->accessibleName(), QStringLiteral("Back"));
    auto *returnTitle = qobject_cast<QLabel *>(fixture.widget("readingMenuReturnTitle"));
    QVERIFY(returnTitle && returnTitle->isVisible());
    QCOMPARE(returnTitle->text(), QStringLiteral("Back"));
    // The status line grows with its text.
    auto *clock = qobject_cast<QLabel *>(fixture.widget("menuClock"));
    QVERIFY(clock);
    QCOMPARE(clock->height(), qRound(ui::px(40) * 1.25));
    QVERIFY(ui::interfaceTextWidth(clock->text(), clock->font()) <= clock->contentsRect().width());
    QCOMPARE(clock->font().pixelSize(), qRound(ui::px(30) * 1.25));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceFont"));
    QVERIFY(fixture.visible("textSize"));
    QVERIFY(save("text"));
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("headerFooter"));
    QVERIFY(save("layout"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("chapterGraph"));
    QVERIFY(save("stats"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    QVERIFY(save("chapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(!fixture.visible("contents"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsTitle"));
    QCOMPARE(fixture.widget("settingsTitle")->contentsMargins().left(),
             int(ui::metrics::chrome::inset));
    // A larger option title moves its description down instead of covering it.
    auto *option = dynamic_cast<ui::DescribedOption *>(fixture.widget("settingsPageAnimations"));
    QVERIFY(option);
    QFont label = option->font();
    label.setPixelSize(option->presentation().labelPixels);
    QVERIFY(option->height()
            >= ui::interfaceLineHeight(label) + int(ui::metrics::settings::descriptionBottom));
    QVERIFY(save("settings"));
    // At this size the Display tab can fit on one page.
    if (fixture.visible("settingsOptionsNext")
        && fixture.widget("settingsOptionsNext")->isEnabled()) {
        QVERIFY(fixture.press("settingsOptionsNext"));
        QVERIFY(save("settings-2"));
    }
}

// A caption that does not fit beside the toolbar actions leaves Exit with
// its arrow alone, in a cell of the actions' width.
void DesktopTests::largeInterfaceScaleLongExit()
{
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.display.backButtonLabel =
                QString(QStringLiteral("Return to the library ")).repeated(2).trimmed();
    });
    QVERIFY(fixture.prepared);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(1);
    auto *textSize = fixture.window.findChild<QComboBox *>("desktopTextSizePicker");
    textSize->setCurrentIndex(textSize->findData(125));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (!fixture.visible("bottomNavigation"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("bottomNavigation"));
    QCOMPARE(fixture.widget("readingMenuReturn")->width(), int(ui::metrics::chrome::cellWidth));
    // The tab bar grows with the icon and label, so the label keeps the
    // space below it that it has at the standard size.
    auto *tab = fixture.widget("navigationChapters");
    QVERIFY(!tab->property("labels_hidden").toBool());
    const auto tabImage = tab->grab().toImage();
    int inkBottom = -1;
    for (int y = 0; y < tabImage.height(); ++y)
        for (int x = tabImage.width() / 4; x < tabImage.width() * 3 / 4; ++x)
            if (qGray(tabImage.pixel(x, y)) < 128)
                inkBottom = y;
    const int standardCapital =
            ui::interfaceInkBounds(QStringLiteral("H"), ui::interfaceFont(ui::px(26))).height();
    const int standardSpace =
            (ui::px(112) - ui::px(3) - ui::px(48) - ui::px(10) - standardCapital) / 2;
    QVERIFY2(tabImage.height() - 1 - inkBottom >= standardSpace - 1,
             qPrintable(QStringLiteral("%1 below the label, %2 at the standard size")
                                .arg(tabImage.height() - 1 - inkBottom)
                                .arg(standardSpace)));
    const auto caption = fixture.widget("readingMenuReturnTitle")->grab().toImage();
    for (int y = 0; y < caption.height(); ++y)
        for (int x = 0; x < caption.width(); ++x)
            QVERIFY2(qAlpha(caption.pixel(x, y)) <= 128 || qGray(caption.pixel(x, y)) > 128,
                     "the exit caption must not draw in the arrow's cell");
    // The Library and the reader use one text size.
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    const auto queryPixels = [start] {
        auto *query = start->library()->findChild<QLineEdit *>("librarySearchQuery");
        query->ensurePolished();
        return query->font().pixelSize();
    };
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(!fixture.window.readerWindow());
    QTRY_VERIFY(start->libraryShown());
    QCOMPARE(ui::textScale(), 1.25);
    QCOMPARE(queryPixels(), qRound(ui::px(36) * 1.25));
    // A failed opening shows its error in the Library at the same size.
    const auto broken = fixture.directory.path() + "/broken.epub";
    QFile file(broken);
    QVERIFY(file.open(QIODevice::WriteOnly) && file.write("not a book") > 0);
    file.close();
    qreal failedScale = 0;
    QObject::connect(&fixture.window, &desktop::Window::bookFailed, &fixture.window,
                     [&failedScale] { failedScale = ui::textScale(); });
    fixture.window.openBook(broken);
    QTRY_VERIFY(failedScale > 0);
    QCOMPARE(failedScale, 1.25);
    QCOMPARE(queryPixels(), qRound(ui::px(36) * 1.25));
    // Without an open book, the picker restyles the Library at once.
    textSize->setCurrentIndex(textSize->findData(100));
    QCOMPARE(ui::textScale(), 1.0);
    QCOMPARE(queryPixels(), int(ui::px(36)));
    QVERIFY(start->library()->isVisible());
}

void DesktopTests::nitpicksTypographyPage_data()
{
    QTest::addColumn<bool>("light");
    QTest::addColumn<bool>("refresh");
    QTest::addColumn<int>("text");
    // The rows for edge swipe limits and refresh strength depend on the device.
    for (const bool light : { false, true })
        for (const bool refresh : { false, true })
            for (const int text : { 100, 125 })
                QTest::addRow("%s%s-%d", light ? "light" : "no-light", refresh ? "-refresh" : "",
                              text)
                        << light << refresh << text;
}

// The heading and all four rows of Typography share a page, whatever is above them.
void DesktopTests::nitpicksTypographyPage()
{
    QFETCH(bool, light);
    QFETCH(bool, refresh);
    QFETCH(int, text);
    auto lightState = std::make_shared<GestureLightState>();
    Fixture fixture(false, false, false, true, false, false, [=](ReaderHostServices &services) {
        services.hardware.lightAvailable = [=] { return light; };
        services.display.strongPageTurnRefreshSupported = [=] { return refresh; };
        if (light)
            services.hardware.light = [lightState](QWidget *) {
                return std::make_unique<GestureLight>(lightState);
            };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    auto *textSize = fixture.window.findChild<QComboBox *>("desktopTextSizePicker");
    textSize->setCurrentIndex(textSize->findData(text));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealNitpick(fixture, "settingsMenuGesture"));
    QCOMPARE(fixture.widget("settingsSwipeLimits") != nullptr, light);
    QCOMPARE(!fixture.widget("settingsPageTurnRefreshStrength")->isHidden(), refresh);
    const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
    QStringList together;
    for (int page = 1; page < 20; ++page) {
        QCoreApplication::processEvents();
        if (!output.isEmpty())
            QVERIFY(fixture.window.readerWindow()->grab().save(
                    QString("%1/nitpicks-%2-%3.png")
                            .arg(output, QString::fromUtf8(QTest::currentDataTag()))
                            .arg(page)));
        QStringList shown;
        for (const auto *name :
             { "settingsNitpicksTypographyHeading", "settingsSideloadedFontsFirst",
               "settingsFineTypography", "settingsKeepFootnotesTogether" }) {
            auto *row = fixture.widget(name);
            QVERIFY(row);
            const auto visible = row->visibleRegion().boundingRect();
            // No row is cut in two by the end of a page.
            QVERIFY2(visible.isEmpty() || visible == row->rect(), name);
            if (!visible.isEmpty())
                shown.append(name);
        }
        QVERIFY2(shown.isEmpty() || shown.size() == 4, qPrintable(shown.join(", ")));
        together += shown;
        auto *next = fixture.widget("settingsOptionsNext");
        if (!next->isVisible() || !next->isEnabled())
            break;
        QVERIFY(fixture.press("settingsOptionsNext"));
    }
    QCOMPARE(together.size(), 4);
}
