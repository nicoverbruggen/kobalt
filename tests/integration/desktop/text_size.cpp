#include "ui/controls/page_scrubber.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// A host text size change while reading builds a new reader window at the
// same place. The old page covers the screen until the new window is
// ready. Slightly larger text keeps the window and builds its controls
// again.
void DesktopTests::liveTextSize()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    // Leave the first page, so the position shows the reader kept its place.
    const auto first = fixture.state().value("position");
    fixture.window.readerWindow()->pageButton(1);
    QTRY_VERIFY(fixture.state().value("position") != first);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto position = fixture.state().value("position");
    QPointer<ReaderWindow> old = fixture.window.readerWindow();
    auto *textSize = fixture.window.findChild<QComboBox *>("desktopTextSizePicker");
    auto *frame = fixture.window.findChild<QLabel *>("desktopReloadFrame");
    QVERIFY(textSize && frame);
    auto *menu = fixture.window.findChild<QMenu *>("desktopTextSizeMenu");
    QVERIFY(menu);
    QCOMPARE(menu->actions().size(), textSize->count());
    QVERIFY(textSize->findData(125) >= 0 && textSize->findData(100) >= 0);
    auto *larger = menu->actions().at(textSize->findData(125));
    auto *normal = menu->actions().at(textSize->findData(100));
    QVERIFY(normal->isChecked() && !larger->isChecked());
    larger->trigger();
    QCOMPARE(textSize->currentData().toInt(), 125);
    QVERIFY(larger->isChecked() && !normal->isChecked());
    QVERIFY(frame->isVisible());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!old);
    QVERIFY(fixture.window.readerWindow());
    QVERIFY(!frame->isVisible());
    QCOMPARE(ui::textScale(), 1.25);
    QCOMPARE(fixture.state().value("position"), position);
    textSize->setCurrentIndex(textSize->findData(100));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 3, 10000);
    QVERIFY(normal->isChecked() && !larger->isChecked());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(ui::textScale(), 1.0);
    QCOMPARE(fixture.state().value("position"), position);
    const auto fontSize = fixture.state().value("font_pixels");
    const auto headerText = fixture.state().value("header_text_pixels");
    const auto footerText = fixture.state().value("footer_text_pixels");
    const int standardIcon = ui::iconPx(100);
    const auto openNitpicks = [&] {
        return fixture.press("readingPage") && fixture.press("readingMenuSettings")
                && fixture.press("settingsSystem")
                && revealSettingsOption(fixture, "settingsTheming")
                && fixture.press("settingsTheming")
                && revealSettingsOption(fixture, "settingsThemingTextSize");
    };
    QVERIFY(openNitpicks());
    const auto divider = ui::dividerColor(fixture.window.readerWindow());
    const auto clockText = [&] {
        auto *clock = fixture.widget("menuClock");
        clock->ensurePolished();
        return clock->font().pixelSize();
    };
    const int standardClock = clockText();
    QVERIFY(standardClock > 0);
    // Softer dividers is a Settings draft. The text size change saves it too.
    QVERIFY(revealSettingsOption(fixture, "settingsSofterDividers"));
    QVERIFY(fixture.press("settingsSofterDividers"));
    QVERIFY(revealSettingsOption(fixture, "settingsThemingTextSize"));
    old = fixture.window.readerWindow();
    QPointer<QWidget> oldSettings = fixture.widget("settingsPanel");
    QVERIFY(chooseTextSize(fixture, 115));
    // The option applies at once, in the same window. Its controls are
    // built again at the new size in one step: Settings is back on Theming
    // with the option on screen as soon as the size changes.
    QTRY_COMPARE(ui::textScale(), 1.15);
    QVERIFY(fixture.visible("settingsPanel"));
    QVERIFY(fixture.visible("settingsThemingTextSize"));
    QVERIFY(!oldSettings);
    QCOMPARE(fixture.window.readerWindow(), old.data());
    QCOMPARE(opened.count(), 3);
    QVERIFY(!frame->isVisible());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(slightlyLargerTextSaved(fixture));
    QCOMPARE(textSizeCaption(fixture), strings::localizedPercent(115));
    QCOMPARE(clockText(), qRound(standardClock * 1.15));
    QCOMPARE(fixture.state().value("position"), position);
    QCOMPARE(fixture.state().value("header_text_pixels"), headerText);
    QCOMPARE(fixture.state().value("footer_text_pixels"), footerText);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QVERIFY(ui::dividerColor(fixture.window.readerWindow()) != divider);
    const auto softer = ui::dividerColor(fixture.window.readerWindow());
    QCOMPARE(fixture.window.readerWindow()->palette().color(QPalette::Light), softer);
    // Icons in cells grow with any interface text size, less than the text.
    QCOMPARE(ui::iconPx(100), qRound(standardIcon * 1.06));
    QCOMPARE(ui::dividerColor(fixture.window.readerWindow()), softer);
    QCOMPARE(fixture.state().value("font_pixels"), fontSize);
    QCOMPARE(fixture.state().value("header_text_pixels"), headerText);
    QCOMPARE(fixture.state().value("footer_text_pixels"), footerText);
    QCOMPARE(fixture.state().value("position"), position);
    QCOMPARE(opened.count(), 3);
    // A larger platform size is only the default: the chosen size stays.
    textSize->setCurrentIndex(textSize->findData(125));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 4, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(ui::textScale(), 1.15);
    QCOMPARE(fixture.state().value("header_text_pixels"), headerText);
    QCOMPARE(fixture.state().value("footer_text_pixels"), footerText);
    QVERIFY(openNitpicks());
    // The chosen size stays, and the row shows it.
    QCOMPARE(textSizeCaption(fixture), strings::localizedPercent(115));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QVERIFY(slightlyLargerTextSaved(fixture));
    textSize->setCurrentIndex(textSize->findData(100));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 5, 10000);
    QCOMPARE(ui::textScale(), 1.15);
}

void DesktopTests::liveTextSizeRepeated_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

// Slightly larger text twice in a row, then the reader's panels. Each
// change builds the controls again in the reader's colors, and the new
// ones work.
void DesktopTests::liveTextSizeRepeated()
{
    QFETCH(bool, dark);
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    auto light = std::make_shared<GestureLightState>();
    Fixture fixture(dark, false, false, true, false, false, [light](ReaderHostServices &services) {
        services.hardware.lightAvailable = [] { return true; };
        services.hardware.light = [light](QWidget *) {
            return std::make_unique<GestureLight>(light);
        };
    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QPointer<ReaderWindow> reader = fixture.window.readerWindow();
    const auto position = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage") && fixture.press("readingMenuSettings"));
    // The text size change saves the other pages before rebuilding the controls.
    QVERIFY(fixture.press("settingsControls"));
    QVERIFY(revealSettingsOption(fixture, "settingsLightGestureFeedback"));
    QVERIFY(fixture.press("settingsLightGestureFeedback"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(revealSettingsOption(fixture, "settingsDebugMode"));
    QVERIFY(fixture.press("settingsDebugMode"));
    QVERIFY(revealSettingsOption(fixture, "settingsTheming") && fixture.press("settingsTheming")
            && revealSettingsOption(fixture, "settingsThemingTextSize"));
    for (const qreal scale : { 1.15, 1.0 }) {
        QVERIFY(revealSettingsOption(fixture, "settingsThemingTextSize"));
        QPointer<QWidget> oldSettings = fixture.widget("settingsPanel");
        QPointer<QWidget> oldNotice = fixture.widget("brightnessNotice");
        QVERIFY(oldSettings && oldNotice);
        QVERIFY(chooseTextSize(fixture, qRound(scale * 100)));
        QTRY_COMPARE(ui::textScale(), scale);
        QVERIFY(!oldSettings && !oldNotice);
        QVERIFY(fixture.visible("settingsPanel"));
        QVERIFY(fixture.visible("settingsThemingTextSize"));
        QCOMPARE(textSizeCaption(fixture), strings::localizedPercent(qRound(scale * 100)));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    }
    QCOMPARE(fixture.window.readerWindow(), reader.data());
    QCOMPARE(opened.count(), 1);
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    const auto openMenu = [&] {
        if (!fixture.visible("readingMenuSettings") && !fixture.press("readingPage"))
            return false;
        return QTest::qWaitFor([&] { return fixture.visible("readingMenuSettings"); });
    };
    const auto saved = storage::readJson(fixture.paths.preferences());
    QCOMPARE(saved.value("show_light_gesture_feedback"), QJsonValue(false));
    QCOMPARE(saved.value("debug_mode"), QJsonValue(true));
    QVERIFY(openMenu());
    const auto paper = fixture.window.readerWindow()->palette().color(QPalette::Window);
    QCOMPARE(paper.lightness() < 128, dark);
    QCOMPARE(fixture.widget("readingMenuControlsTop")->palette().color(QPalette::Window), paper);
    QVERIFY(fixture.visible("bottomNavigation"));
    QCOMPARE(fixture.widget("bottomNavigation")->palette().color(QPalette::Window), paper);
    // Text.
    QVERIFY(openMenu());
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearancePreview")
                && !fixture.state().value("appearance_preview_pending").toBool());
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(!fixture.visible("appearancePreview"));
    // Navigate.
    QVERIFY(openMenu());
    QVERIFY(fixture.press("navigationSeek"));
    auto *scrubber = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(scrubber);
    QTRY_VERIFY(scrubber->previewReady());
    QVERIFY(fixture.press("navigationSeek"));
    // Chapters.
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(!fixture.visible("contents"));
    // Bookmarks.
    QVERIFY(openMenu());
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("bookmarkListClose"));
    QVERIFY(fixture.press("bookmarkListClose"));
    QTRY_VERIFY(!fixture.visible("bookmarkListClose"));
    // Search.
    QVERIFY(openMenu());
    QVERIFY(fixture.press("readingMenuSearchOpen"));
    QTRY_VERIFY(fixture.visible("searchQuery"));
    auto *query = fixture.window.readerWindow()->findChild<QLineEdit *>("searchQuery");
    QVERIFY(query);
    query->setText("Trevelyan");
    QVERIFY(fixture.press("searchSubmit"));
    QVERIFY(fixture.pressSearchResult());
    QTRY_VERIFY(!fixture.visible("search") && !fixture.state().value("busy").toBool());
    // Light.
    QVERIFY(openMenu());
    QVERIFY(fixture.press("navigationLight"));
    QTRY_VERIFY(fixture.visible("lightPanel"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("lightPanel"));
    // A lookup or a selection on the page.
    QTRY_VERIFY(!fixture.visible("readingMenuSettings"));
    const auto word = fixture.wordPoint();
    QVERIFY(word.x() >= 0);
    QVERIFY(fixture.selectWord(fixture.widget("readingPage"), word));
    QTRY_VERIFY(fixture.visible("dictionary") || fixture.visible("annotationPopover"));
    if (fixture.visible("dictionary"))
        QVERIFY(fixture.dismissDictionary());
    else
        QVERIFY(fixture.press("annotationCancel"));
    QCOMPARE(fixture.window.readerWindow(), reader.data());
    QCOMPARE(ui::textScale(), 1.0);
}

// Editing another option while the rebuild waits must not lose the new draft.
// Closing Settings saves it and applies the size without reopening the panel.
void DesktopTests::liveTextSizeDeferred()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QPointer<ReaderWindow> reader = fixture.window.readerWindow();
    QVERIFY(openTextSizeOption(fixture));
    const int standardClock = menuClockPixels(fixture);
    QVERIFY(standardClock > 0);
    QPointer<QWidget> oldSettings = fixture.widget("settingsPanel");
    QPointer<QWidget> oldClock = fixture.widget("menuClock");
    auto block = blockOverlayRebuild(reader);
    QVERIFY(chooseTextSize(fixture, 115));
    QTRY_VERIFY(slightlyLargerTextSaved(fixture));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(ui::textScale(), 1.0);
    QVERIFY(oldSettings && oldClock);
    QTRY_VERIFY(!reader->pendingStorageSave());
    QVERIFY(fixture.visible("settingsThemingTextSize"));
    const auto divider = ui::dividerColor(reader);
    QVERIFY(revealSettingsOption(fixture, "settingsSofterDividers"));
    QVERIFY(fixture.press("settingsSofterDividers"));
    block.reset();
    QCoreApplication::processEvents();
    QCOMPARE(ui::textScale(), 1.0);
    QVERIFY(oldSettings && oldSettings->isVisible());
    QVERIFY(fixture.press("settingsClose"));
    // Closing Settings runs the waiting rebuild, without a page turn.
    QTRY_COMPARE(ui::textScale(), 1.15);
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QVERIFY(!oldSettings && !oldClock);
    QVERIFY(ui::dividerColor(reader) != divider);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!fixture.visible("settingsPanel"));
    QCOMPARE(menuClockPixels(fixture), qRound(standardClock * 1.15));
    QCOMPARE(fixture.window.readerWindow(), reader.data());
    QCOMPARE(opened.count(), 1);
}

// The Text tab of the bottom bar draws its Aa in the reading font. A text
// size change builds the bar again; the new tab keeps that font.
void DesktopTests::liveTextSizeKeepsTextTabFont()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    // Not Jost: the reading font must differ from the interface fonts.
    preferences["default_font_face"] = "NV Ancizar Serif";
    preferences[appearance::inheritTextLayoutKey] = false;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("font_face").toString(), QString("NV Ancizar Serif"));
    // The ink of the Aa, cropped so that the tab's width does not matter.
    const auto textTab = [&] {
        auto *tab = fixture.widget("navigationText");
        if (!tab)
            return QImage();
        const auto image = tab->grab().toImage().convertToFormat(QImage::Format_Grayscale8);
        QRect ink;
        for (int y = 0; y < image.height() * 3 / 5; ++y)
            for (int x = 0; x < image.width(); ++x)
                if (qGray(image.pixel(x, y)) < 128)
                    ink |= QRect(x, y, 1, 1);
        return image.copy(ink);
    };
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    const auto serif = textTab();
    QVERIFY(!serif.isNull());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("navigationText") && !fixture.state().value("busy").toBool());
    // Two rebuilds bring the bar back to the same size, so the pixels compare.
    QVERIFY(openTextSizeOption(fixture));
    QPointer<QWidget> oldTab = fixture.widget("navigationText");
    QVERIFY(chooseTextSize(fixture, 115));
    QTRY_COMPARE(ui::textScale(), 1.15);
    QVERIFY(!oldTab);
    QTRY_VERIFY(fixture.visible("settingsThemingTextSize"));
    QVERIFY(chooseTextSize(fixture, 100));
    QTRY_COMPARE(ui::textScale(), 1.0);
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    if (!fixture.visible("navigationText"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QCOMPARE(textTab(), serif);
}

// Slightly larger text on and off again while the rebuild waits. Nothing
// is built again.
void DesktopTests::liveTextSizeDropped()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QPointer<ReaderWindow> reader = fixture.window.readerWindow();
    QVERIFY(openTextSizeOption(fixture));
    QPointer<QWidget> oldClock = fixture.widget("menuClock");
    auto block = blockOverlayRebuild(reader);
    QVERIFY(chooseTextSize(fixture, 115));
    // The writer can finish before the GUI applies the saved draft.
    QTRY_VERIFY(slightlyLargerTextSaved(fixture));
    QTRY_VERIFY(!reader->pendingStorageSave());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(ui::textScale(), 1.0);
    QVERIFY(fixture.visible("settingsThemingTextSize"));
    QCOMPARE(textSizeCaption(fixture), strings::localizedPercent(115));
    QVERIFY(chooseTextSize(fixture, 100));
    QTRY_VERIFY(!slightlyLargerTextSaved(fixture));
    QTRY_VERIFY(!reader->pendingStorageSave());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    block.reset();
    if (fixture.visible("settingsPanel"))
        QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    reader->pageButton(1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(ui::textScale(), 1.0);
    QVERIFY(oldClock);
    QCOMPARE(fixture.window.readerWindow(), reader.data());
}

// Restore defaults turns Slightly larger text off. The controls are built
// again at the standard size once Settings closes, and Settings stays
// closed.
void DesktopTests::liveTextSizeRestoreDefaults()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QPointer<ReaderWindow> reader = fixture.window.readerWindow();
    QVERIFY(openTextSizeOption(fixture));
    const int standardClock = menuClockPixels(fixture);
    QVERIFY(chooseTextSize(fixture, 115));
    QTRY_COMPARE(ui::textScale(), 1.15);
    QTRY_VERIFY(fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsRestoreDefaults"));
    QVERIFY(fixture.press("settingsRestoreDefaults"));
    QTRY_VERIFY(fixture.visible("settingsRestoreConfirmation"));
    QVERIFY(fixture.press("settingsConfirmDefaults"));
    QPointer<QWidget> oldSettings = fixture.widget("settingsPanel");
    QVERIFY(fixture.press("settingsClose"));
    QTRY_COMPARE(ui::textScale(), 1.0);
    QVERIFY(!oldSettings);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!fixture.visible("settingsPanel"));
    QVERIFY(!slightlyLargerTextSaved(fixture));
    QCOMPARE(menuClockPixels(fixture), standardClock);
    QCOMPARE(fixture.window.readerWindow(), reader.data());
    QCOMPARE(opened.count(), 1);
}

// A new interface text size paints one frame. Nothing paints after the
// rebuild's frame, and after Restore defaults nothing paints between the
// close of Settings and the rebuild.
void DesktopTests::liveTextSizeOneFrame()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    kobalt::initializeDiagnostics(logs.path());
    QMutex mutex;
    int rebuilds = 0, rebuilt = 0, panelOpens = 0;
    kobalt::setDiagnosticObserver([&](const QJsonObject &event) {
        QMutexLocker lock(&mutex);
        const auto name = event.value("event").toString();
        const bool rebuild = event.value("operation").toString() == "reader-overlay-rebuild";
        if (rebuild && name == "operation-start")
            ++rebuilds;
        else if (rebuild && name == "operation-end")
            ++rebuilt;
        else if (name == "panel-open")
            ++panelOpens;
    });
    const auto count = [&](int &value) {
        QMutexLocker lock(&mutex);
        return value;
    };
    {
        Fixture fixture;
        QVERIFY(fixture.prepared);
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(openTextSizeOption(fixture));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        // After the rebuild nothing is on its way that would draw again:
        // no update a widget put off while updates were off, no polish
        // or layout that the next frame did not include. On a Kobo each
        // of them paints a second frame. The desktop host draws the
        // reader for its own reasons too, so paints do not count frames.
        QStringList late;

        struct FrameWatch final : QObject
        {
            std::function<void(QObject *, QEvent *)> seen;

            bool eventFilter(QObject *object, QEvent *event) override
            {
                seen(object, event);
                return false;
            }
        } paints;

        paints.seen = [&](QObject *object, QEvent *event) {
            auto *reader = fixture.window.readerWindow();
            auto *widget = qobject_cast<QWidget *>(object);
            const auto type = event->type();
            if (reader && widget && count(rebuilt) >= 1
                && (type == QEvent::UpdateLater || type == QEvent::LayoutRequest
                    || type == QEvent::PolishRequest)
                && (widget == reader || reader->isAncestorOf(widget)))
                late.append(QString("%1:%2").arg(widget->objectName()).arg(int(type)));
        };
        qApp->installEventFilter(&paints);
        // Settings reports its opening once the work queued after the
        // rebuild's frame has run.
        const int opens = count(panelOpens);
        QVERIFY(chooseTextSize(fixture, 115));
        QTRY_COMPARE(count(rebuilt), 1);
        QTRY_VERIFY(count(panelOpens) > opens);
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
        QVERIFY2(late.isEmpty(), qPrintable(late.mid(0, 12).join(',')));
        QCOMPARE(ui::textScale(), 1.15);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        // Restore defaults turns the option off. Its rebuild waits for the
        // close, and the page that the close uncovers does not paint first.
        QVERIFY(fixture.press("settingsDefaults"));
        QVERIFY(revealSettingsOption(fixture, "settingsRestoreDefaults"));
        QVERIFY(fixture.press("settingsRestoreDefaults"));
        QTRY_VERIFY(fixture.visible("settingsRestoreConfirmation"));
        QVERIFY(fixture.press("settingsConfirmDefaults"));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QCoreApplication::processEvents();
        // Settings keeps covering the page until the rebuild. The rebuild
        // hides it in the same call, so the page under it never paints
        // first. The desktop host draws the whole reader through its
        // graphics view after any change, so other paints here do not
        // show a frame of the reader.
        QStringList beforeRebuild;

        struct CloseWatch final : QObject
        {
            std::function<void(QObject *, QEvent *)> seen;

            bool eventFilter(QObject *object, QEvent *event) override
            {
                seen(object, event);
                return false;
            }
        } early;

        early.seen = [&](QObject *object, QEvent *event) {
            auto *widget = qobject_cast<QWidget *>(object);
            if (!widget || count(rebuilds) >= 2)
                return;
            if (event->type() == QEvent::Paint
                && widget->objectName() == QLatin1String("readingPage"))
                beforeRebuild.append("readingPage painted");
        };
        qApp->installEventFilter(&early);
        QVERIFY(fixture.press("settingsClose"));
        QVERIFY(count(rebuilds) == 2 || fixture.visible("settingsPanel"));
        QTRY_COMPARE(count(rebuilt), 2);
        qApp->removeEventFilter(&early);
        qApp->removeEventFilter(&paints);
        QVERIFY2(beforeRebuild.isEmpty(), qPrintable(beforeRebuild.join(',')));
        QCOMPARE(ui::textScale(), 1.0);
        QVERIFY(!fixture.visible("settingsPanel"));
    }
    kobalt::setDiagnosticObserver({});
    kobalt::pauseDiagnostics(true);
}

// Sleep can start after Settings closed for a new text size and before
// the rebuild that hides it. Settings is gone after wake, the reader
// paints and the rebuild runs.
void DesktopTests::liveTextSizeSleepBeforeRebuild()
{
    if (largeTextVariant())
        QSKIP("This check starts at 100% interface text.");
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QPointer<ReaderWindow> reader = fixture.window.readerWindow();
    QVERIFY(openTextSizeOption(fixture));
    QVERIFY(chooseTextSize(fixture, 115));
    QTRY_COMPARE(ui::textScale(), 1.15);
    QTRY_VERIFY(fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsRestoreDefaults"));
    QVERIFY(fixture.press("settingsRestoreDefaults"));
    QTRY_VERIFY(fixture.visible("settingsRestoreConfirmation"));
    QVERIFY(fixture.press("settingsConfirmDefaults"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    // The close applies at once and leaves Settings on screen for the
    // queued rebuild, which has not run when the sleep starts.
    auto *close = qobject_cast<QAbstractButton *>(fixture.widget("settingsClose"));
    QVERIFY(close);
    close->click();
    QVERIFY(fixture.visible("settingsPanel"));
    QVERIFY(!fixture.state().value("busy").toBool());
    reader->sleepReader();
    // The queued rebuild runs while the reader sleeps, and waits.
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    QCOMPARE(ui::textScale(), 1.15);
    reader->prepareWake();
    reader->wakeReader();
    QTRY_COMPARE(ui::textScale(), 1.0);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!fixture.visible("settingsPanel"));
    QVERIFY(reader->updatesEnabled());
    QCOMPARE(fixture.window.readerWindow(), reader.data());
}
