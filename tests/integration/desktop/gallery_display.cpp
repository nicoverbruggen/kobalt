#include "ui/controls/options/radio_list.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void ScreenshotTests::viewportTransition_data()
{
    screenshotVariants();
}

void ScreenshotTests::viewportTransition()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    rotate->trigger();
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = dynamic_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    // Keep the original frame until the one-second fallback, then capture the bars.
    const auto release = std::make_shared<QSemaphore>();
    const auto unblock = qScopeGuard([release] { release->release(); });
    qt::invoke(engineWorker(), [release] { release->acquire(); }, Qt::QueuedConnection);
    const auto before = page->snapshot();
    rotate->trigger();
    QCOMPARE(page->snapshot(), before);
    auto *timer = fixture.window.readerWindow()->findChild<QTimer *>("rotationPlaceholderTimer");
    QVERIFY(timer && timer->isActive());
    QCOMPARE(timer->interval(), 1000);
    QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
    QVERIFY(page->viewportTransition());
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-viewport-transition"));
}

void ScreenshotTests::interfaceFontLimit_data()
{
    screenshotVariants();
}

void ScreenshotTests::interfaceFontLimit()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    QTemporaryDir fonts;
    QVERIFY(fonts.isValid());
    const auto source = assets->file("fonts/ebook-supplemental/NV_Bitter-Regular.ttf");
    const auto large = fonts.filePath("KF_Bigger.ttf");
    QVERIFY(test::renamedFontFixture(source, large, "NV Bitter", "KF Bigger"));
    QFile file(large);
    QVERIFY(file.open(QIODevice::Append));
    QCOMPARE(file.write(QByteArray(int(interfaceFontByteLimit), '\0')),
             qint64(interfaceFontByteLimit));
    file.close();
    Fixture fixture(dark, false, false, true, false, false, {}, fonts.path());
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming"));
    QVERIFY(fixture.press("settingsTheming"));
    QVERIFY(revealSettingsOption(fixture, "settingsUiFont"));
    QVERIFY(fixture.press("settingsUiFont"));
    QTRY_VERIFY(fixture.visible("settingsFontPopup"));
    // Page to the disabled custom font, so the capture shows its reason.
    for (int page = 0; page < 10; ++page) {
        bool shown = false;
        for (auto *option :
             static_cast<ui::RadioList *>(fixture.widget("settingsFontChoices"))->options())
            shown |= option->isVisible() && !option->isEnabled();
        if (shown || !fixture.visible("settingsFontNext") || !fixture.press("settingsFontNext"))
            break;
    }
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-interface-font-limit"));
}

void ScreenshotTests::shutdownNotice_data()
{
    screenshotVariants();
}

void ScreenshotTests::shutdownNotice()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    QVERIFY(reader);
    reader->showShutdownNotice(false);
    QTRY_VERIFY(fixture.visible("shutdownNotice"));
    QVERIFY(capture(fixture, screenshotVariant(preset, dark) + "-shutdown-notice"));
}

void ScreenshotTests::androidPageAnimations_data()
{
    screenshotVariants();
}

void ScreenshotTests::androidPageAnimations()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, false, true, false, false, [](ReaderHostServices &services) {
        services.display.softwarePageAnimations = true;
        services.display.animationSupport = [] { return PageAnimationSupport::Supported; };
        services.display.screenRefreshSupported = {};
        services.display.strongPageTurnRefreshSupported = {};
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDisplay"));
    QVERIFY(revealSettingsOption(fixture, "settingsPageAnimations"));
    const auto name = screenshotVariant(preset, dark);
    captureBook = { { "title", "Type Tester with Android software animation support" },
                    { "fixture", "ordinary Android display capability" } };
    const auto resetBook = qScopeGuard([] { captureBook = {}; });
    QVERIFY(fixture.press("settingsPageAnimations"));
    QVERIFY(capture(fixture, name + "-page-turn-animation"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    if (fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    auto *animation = fixture.window.readerWindow()->findChild<QTimeLine *>("pageTurn");
    QVERIFY(animation);
    QVERIFY(fixture.turnPage(1));
    QTRY_COMPARE(animation->state(), QTimeLine::Running);
    animation->setPaused(true);
    animation->setCurrentTime(animation->duration() / 2);
    QVERIFY(capture(fixture, name + "-page-turn-sweep"));
    animation->stop();
}

void ScreenshotTests::pressFeedback_data()
{
    screenshotVariants();
}

void ScreenshotTests::pressFeedback()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    const auto name = screenshotVariant(preset, dark);
    Fixture fixture(dark, false, false, true, false, false, [](ReaderHostServices &services) {
        // The color palette is available on color readers, independently of theme.
        services.display.colorDisplay = [] { return true; };
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    const auto states = [&](const char *target, const QString &scene) {
        auto *button = qobject_cast<QAbstractButton *>(fixture.widget(target));
        QVERIFY(button && button->isVisible() && button->isEnabled());
        QVERIFY(capture(fixture, name + '-' + scene));
        // Use the existing reader canvas so input follows the production path.
        auto *canvas = fixture.window.findChild<QGraphicsView *>();
        QVERIFY(canvas);
        auto *reader = fixture.window.readerWindow();
        const auto point = canvas->mapFromScene(button->mapTo(reader, button->rect().center()));
        const bool checked = button->isChecked();
        // Keep action side effects out of a visual state comparison.
        const QSignalBlocker block(button);
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QTRY_VERIFY(button->isDown());
        QVERIFY(capture(fixture, name + '-' + scene + "-pressed"));
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        button->setChecked(checked);
        QVERIFY(!button->isDown());
        QCOMPARE(button->isChecked(), checked);
        QVERIFY(capture(fixture, name + '-' + scene + "-released"));
    };
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsKosync"));
    QVERIFY(revealSettingsOption(fixture, "kosyncLogin"));
    states("kosyncLogin", "kosync-login-feedback");
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (!fixture.visible("readingMenuAnnotate"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto word = fixture.wordPoint();
    QVERIFY(word.x() >= 0);
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    QTRY_VERIFY(fixture.visible("annotationColor_yellow"));
    states("annotationColor_yellow", "annotation-color-feedback");
    // The Library owns a separate native canvas and the same checkbox control.
    Fixture library(dark, false, true);
    QVERIFY(library.prepared);
    selectPreview(library, preset);
    auto *start = library.window.findChild<standalone::StartScreen *>();
    QVERIFY(start);
    start->showLibrary();
    auto *view = start->library();
    QTRY_COMPARE(view->width(), screenshotSize(preset).width());
    auto *more = view->findChild<QAbstractButton *>("libraryMore");
    QVERIFY(more);
    more->click();
    view->findChild<QAbstractButton *>("libraryMoreFolders")->click();
    auto *check = view->findChild<QAbstractButton *>("libraryCheckAtStart");
    QTRY_VERIFY(check && check->isVisible());
    QVERIFY(capture(library, name + "-library-option-feedback"));
    auto *canvas = start->libraryCanvas();
    const auto point = canvas->mapFromScene(check->mapTo(view, check->rect().center()));
    const bool checked = check->isChecked();
    const QSignalBlocker block(check);
    QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QTRY_VERIFY(check->isDown());
    QVERIFY(capture(library, name + "-library-option-feedback-pressed"));
    QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    check->setChecked(checked);
    QVERIFY(!check->isDown());
    QVERIFY(capture(library, name + "-library-option-feedback-released"));
}

void ScreenshotTests::imageViewer_data()
{
    screenshotVariants();
}

void ScreenshotTests::imageViewer()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkImageViewer(preset, dark, true);
}

void ScreenshotTests::pageAnimationCompatibility_data()
{
    screenshotVariants();
}

void ScreenshotTests::pageAnimationCompatibility()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkPageAnimationCompatibility(preset, dark);
}
