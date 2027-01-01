#include "ui/controls/options/described_option.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Exercise the desktop provider through Settings and a real reader turn.
void DesktopTests::softwarePageAnimations_data()
{
    QTest::addColumn<int>("preset");
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("android");
    QTest::newRow("fill") << 0 << false << false;
    QTest::newRow("six-inch") << 1 << false << false;
    QTest::newRow("seven-inch") << 2 << true << false;
    QTest::newRow("phone") << 3 << true << false;
    QTest::newRow("android-light") << 3 << false << true;
    QTest::newRow("android-dark") << 3 << true << true;
}

void DesktopTests::softwarePageAnimations()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    QFETCH(bool, android);
    Fixture fixture(dark, false, false, true, false, false,
                    [android](ReaderHostServices &services) {
                        if (android) {
                            services.display.screenRefreshSupported = {};
                            services.display.strongPageTurnRefreshSupported = {};
                        }
                    });
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["page_animations"] = true; // The e-paper preference remains independent.
    preferences["screen_refresh"] = "1";
    preferences["page_turn_refresh_strength"] = "strong";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    const auto settings = [&] {
        if (!fixture.visible("readingMenuSettings"))
            if (!fixture.press("readingPage"))
                return false;
        if (!fixture.press("readingMenuSettings"))
            return false;
        if (fixture.visible("settingsDisplay") && !fixture.press("settingsDisplay"))
            return false;
        return revealSettingsOption(fixture, "settingsPageAnimations");
    };
    QVERIFY(settings());
    QCOMPARE(bool(fixture.widget("settingsScreenRefresh")), !android);
    QVERIFY(!fixture.widget("settingsPageTurnRefreshStrength"));
    if (!fixture.visible("settingsSystem"))
        QVERIFY(fixture.press("settingsBack"));
    QVERIFY(fixture.press("settingsSystem"));
    QVERIFY(openNitpicks(fixture));
    QCOMPARE(bool(fixture.widget("settingsPageTurnRefreshStrength")), !android);
    QVERIFY(fixture.press("settingsBack"));
    if (!fixture.visible("settingsDisplay"))
        QVERIFY(fixture.press("settingsBack"));
    QVERIFY(fixture.press("settingsDisplay"));
    QVERIFY(revealSettingsOption(fixture, "settingsPageAnimations"));
    auto *row = dynamic_cast<ui::DescribedOption *>(fixture.widget("settingsPageAnimations"));
    QVERIFY(row);
    QVERIFY(!row->isChecked());
    for (auto style : { pageTurn::Style::Sweep, pageTurn::Style::Off }) {
        QVERIFY(fixture.press("settingsPageAnimations"));
        QCOMPARE(row->isChecked(), style == pageTurn::Style::Sweep);
        QVERIFY(fixture.press("settingsClose"));
        QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
        QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                             .value(pageTurn::preferenceKey)
                             .toString(),
                     pageTurn::value(style));
        const auto saved = storage::readJson(fixture.paths.preferences());
        QVERIFY(saved.value("page_animations").toBool());
        QCOMPARE(saved.value("screen_refresh").toString(), QString("1"));
        QCOMPARE(saved.value("page_turn_refresh_strength").toString(), QString("strong"));
        if (fixture.visible("readingMenuControlsTop"))
            QVERIFY(fixture.press("readingPage"));
        auto *reader = fixture.window.readerWindow();
        auto *animation = reader->findChild<QTimeLine *>("pageTurn");
        QVERIFY(animation);
        const int before = fixture.state().value("page").toInt();
        QVERIFY(fixture.turnPage(1));
        QVERIFY(fixture.state().value("page").toInt() > before);
        if (style == pageTurn::Style::Off)
            QCOMPARE(animation->state(), QTimeLine::NotRunning);
        else {
            QTRY_COMPARE(animation->state(), QTimeLine::Running);
            QTRY_COMPARE(animation->state(), QTimeLine::NotRunning);
        }
        QVERIFY(settings());
        QCOMPARE(row->isChecked(), style == pageTurn::Style::Sweep);
    }
}

// Checks that the phone's rounded screen corners and border match the bezel on screen and in exported screenshots.
void DesktopTests::phoneFrame()
{
    Fixture fixture(false, false, true);
    QVERIFY(fixture.prepared);
    auto *mask = fixture.window.findChild<QWidget *>("desktopPhoneScreenMask");
    QVERIFY(mask);
    const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
    if (!output.isEmpty())
        QVERIFY(QDir().mkpath(output));
    for (const bool landscape : { false, true }) {
        selectPreview(fixture, landscape ? 5 : 3);
        QTRY_VERIFY(mask->isVisible());
        QCoreApplication::processEvents();
        const QRect screen = mask->geometry();
        const QImage displayed = fixture.window.centralWidget()->grab().toImage();
        const QImage exported(fixture.window.saveScreenshot(fixture.directory.path()));
        QVERIFY(!displayed.isNull() && !exported.isNull());
        if (!output.isEmpty()) {
            const auto name = landscape ? "phone-frame-landscape" : "phone-frame-portrait";
            const auto frame =
                    fixture.window.findChild<QWidget *>("desktopDeviceFrame")->geometry();
            const auto scale = displayed.devicePixelRatio();
            const QRect crop(qRound(frame.x() * scale), qRound(frame.y() * scale),
                             qRound(frame.width() * scale), qRound(frame.height() * scale));
            QVERIFY(displayed.copy(crop).save(output + '/' + name + ".png"));
        }
        for (const auto &image : { displayed, exported }) {
            const qreal scale = qreal(image.width()) / fixture.window.centralWidget()->width();
            const auto pixel = [&](QPoint point) {
                return image.pixelColor(qFloor((point.x() + 0.5) * scale),
                                        qFloor((point.y() + 0.5) * scale));
            };
            // Both the covered screen corners and their border belong to the bezel.
            for (int inset : { -1, 3 }) {
                QCOMPARE(pixel(screen.topLeft() + QPoint(inset, inset)), QColor("#121213"));
                QCOMPARE(pixel(screen.topRight() + QPoint(-inset, inset)), QColor("#121213"));
                QCOMPARE(pixel(screen.bottomLeft() + QPoint(inset, -inset)), QColor("#121213"));
                QCOMPARE(pixel(screen.bottomRight() + QPoint(-inset, -inset)), QColor("#121213"));
            }
        }
    }
}

// Checks that the phone bookmark ribbon reaches the top edge through the camera band and clears when removed.
void DesktopTests::bookmarkRibbonSafeArea_data()
{
    bookmarks_data();
}

void DesktopTests::bookmarkRibbonSafeArea()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(3);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *reader = fixture.window.readerWindow();
    QVERIFY(page && reader);
    QVERIFY(page->y() > 0);
    QVERIFY(!page->bookmarked);
    for (bool marked : { true, false }) {
        // A refresh restores the ribbon from the session's bookmarks.
        QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
        QTRY_COMPARE(page->bookmarked, marked);
        const auto image = reader->grab().toImage();
        const auto ribbon = page->ribbonRect().translated(page->pos());
        const auto paper = page->palette().color(QPalette::Window);
        const auto ink = page->palette().color(QPalette::WindowText);
        QCOMPARE(image.pixelColor(ribbon.center().x(), 0), marked ? ink : paper);
        QCOMPARE(image.pixelColor(ribbon.center().x(), page->y() - 1), marked ? ink : paper);
        QCOMPARE(image.pixelColor(ribbon.left() - 2, 0), paper);
        if (marked) {
            QVERIFY(fixture.press("readingPage"));
            QVERIFY(fixture.press("readingMenuSearchOpen"));
            const auto searchImage = reader->grab().toImage();
            QCOMPARE(searchImage.pixelColor(ribbon.center().x(), 0), paper);
            QCOMPARE(searchImage.pixelColor(ribbon.center().x(), 1), paper);
            QVERIFY(fixture.press("searchBack"));
            QVERIFY(!fixture.visible("search"));
        }
    }
}

// The opening screen uses the Library's device pixels and scale, so it
// keeps the preview's size on every display, as the Library and the reader do.
void DesktopTests::openingFollowsPreviewScale()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    start->showLibrary();
    auto *library = start->libraryCanvas();
    QTRY_VERIFY(library->isVisible());
    const auto matches = [&] {
        auto *opening = static_cast<shell::WidgetCanvas *>(
                start->findChild<QGraphicsView *>("androidOpeningCanvas"));
        return opening && opening->content && library->transform() == opening->transform()
                && library->sceneRect() == opening->sceneRect()
                && opening->content->size() == library->sceneRect().size().toSize();
    };
    for (int preset : { 1, 3 }) {
        fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(preset);
        start->showOpening();
        QTRY_VERIFY(matches());
        // A new preview size reaches the opening screen too.
        fixture.window.findChild<QSlider *>("desktopZoomSlider")->setValue(60);
        QTRY_VERIFY(matches());
        fixture.window.findChild<QCheckBox *>("desktopZoomAutomatic")->setChecked(true);
        start->releaseOpening();
    }
}

// Sleep before a reload's close finishes abandons the reload. The old
// window stays, and a later ordinary close returns to the Library.
void DesktopTests::abandonedReload()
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
    auto *textSize = fixture.window.findChild<QComboBox *>("desktopTextSizePicker");
    auto *frame = fixture.window.findChild<QLabel *>("desktopReloadFrame");
    QVERIFY(reader && textSize && frame);
    textSize->setCurrentIndex(textSize->findData(125));
    QVERIFY(frame->isVisible());
    QVERIFY(reader->reloadRequested());
    reader->sleepReader();
    QVERIFY(!reader->reloadRequested());
    QVERIFY(!frame->isVisible());
    reader->prepareWake();
    reader->wakeReader();
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.window.readerWindow(), reader.data());
    QVERIFY(reader->updatesEnabled());
    QCOMPARE(opened.count(), 1);
    reader->close();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 10000);
    QVERIFY(!reader);
    QCOMPARE(opened.count(), 1);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QTRY_VERIFY(start && start->libraryShown());
}

// Checks that closing the reader lets the host capture visible text before the widget hides, with one notification.
void DesktopTests::booxRetirementFrame()
{

    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    QVERIFY(storage::writeJson(
            paths.preferences(),
            { { "default_menu_view", "none" }, { "highlight_help_seen", true } }));
    ReaderLifecycleController controller(
            paths, engineFontInputs(*assets, {}, {}), placeholderFontFamily(*assets, *copies),
            desktop::readerHostServices, [](Qt::ScreenOrientation) { });
    const auto drain = qScopeGuard([&] {
        controller.close();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Reader did not drain after retirement", __FILE__, __LINE__);
    });
    QWidget window;
    auto *layout = new QStackedLayout(&window);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *canvas = new shell::WidgetCanvas(&window);
    layout->addWidget(canvas);
    window.resize(600, 800);
    window.show();
    shell::SurfaceHandoff handoff(window);
    connect(&controller, &ReaderLifecycleController::opened, &window, [&] {
        canvas->setContent(controller.window());
        canvas->fitContent();
        controller.window()->show();
    });
    QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
    QSignalSpy retiring(&controller, &ReaderLifecycleController::retiring);
    bool visibleAtRetirement = false;
    QImage lastFrame;
    connect(&controller, &ReaderLifecycleController::retiring, &window, [&] {
        visibleAtRetirement = controller.window() && controller.window()->isVisible();
        handoff.hold();
        lastFrame = window.grab().toImage();
    });
    controller.open(book, QSize(600, 800));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(controller.window()->readyForPresentation());
    QCoreApplication::processEvents();
    canvas->viewport()->repaint();
    const auto before = window.grab().toImage();
    int beforeInk = 0;
    for (int y = 0; y < before.height(); ++y)
        for (int x = 0; x < before.width(); ++x)
            beforeInk += qGray(before.pixel(x, y)) < 100;
    QVERIFY(beforeInk > 100);
    handoff.capture();
    controller.window()->close();
    QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
    QCOMPARE(retiring.count(), 1);
    QVERIFY(visibleAtRetirement);
    QVERIFY(handoff.active());
    QVERIFY(!lastFrame.isNull());
    int ink = 0;
    for (int y = 0; y < lastFrame.height(); ++y)
        for (int x = 0; x < lastFrame.width(); ++x)
            ink += qGray(lastFrame.pixel(x, y)) < 100;
    QVERIFY(ink > 100);
}

// Checks that each BOOX menu dismissal requests one cleanup frame, kept until a submission is accepted.
void DesktopTests::booxMenuDismissalRefresh_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

void DesktopTests::booxMenuDismissalRefresh()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["default_menu_view"] = "none";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *reader = fixture.window.readerWindow();
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    QVERIFY(reader && canvas);
    const QRegion damage(QRect(0, 0, 100, 100));
    // A retry belongs to one canvas even when both share the same Surface.
    android::BooxFrameQueue first, second;
    android::RefreshFrame clean;
    clean.clean = true;
    clean.screenPixels = damage;
    qint64 request = 0;
    const auto defer = [&](const auto &frame) {
        request = frame.cleanRequest;
        return false;
    };
    QVERIFY(!first.prepare(clean, defer));
    const auto id = request;
    QVERIFY(id != 0);
    QVERIFY(!first.present(defer));
    QCOMPARE(request, id);
    first.reset();
    QVERIFY(!second.prepare(clean, defer));
    QVERIFY(request != id);

    android::takeRefreshFrame(reader, canvas->viewport(), damage);
    for (int cycle = 0; cycle < 3; ++cycle) {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("readingMenuControlsTop"));
        const auto opening = android::takeRefreshFrame(reader, canvas->viewport(), damage);
        QCOMPARE(opening.clean, dark);
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
        QTRY_VERIFY(platform::screenCleanupPending(reader));
        // An unavailable Android surface must retain the cleanup request.
        bool rejectedClean = false;
        QVERIFY(!android::prepareRefreshFrame(reader, canvas->viewport(), damage,
                                              [&](const auto &frame) {
                                                  rejectedClean = frame.clean;
                                                  return false;
                                              }));
        QVERIFY(rejectedClean);
        QVERIFY(platform::screenCleanupPending(reader));
        android::BooxFrameQueue queue;
        int cleanFrames = 0;
        QVERIFY(android::prepareRefreshFrame(
                reader, canvas->viewport(), damage, [&](const auto &frame) {
                    return queue.prepare(frame, [&](const auto &submitted) {
                        cleanFrames += submitted.clean;
                        return true;
                    });
                }));
        QCOMPARE(cleanFrames, 1);
        QVERIFY(!queue.pending());
        QVERIFY(!android::takeRefreshFrame(reader, canvas->viewport(), damage).clean);
    }
}
