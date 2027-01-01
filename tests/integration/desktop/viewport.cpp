#include "suite.h"

#include "fixture.h"
#include "app/reader/views/image_viewer.h"
#include "render/blue_noise.h"

using namespace desktop_tests;

void DesktopTests::viewportTransition()
{
    ReadingPage page(nullptr, [] { });
    page.chrome = headerfooter::presetLayout(headerfooter::Preset::Phone);
    page.resize(800, 600);
    page.setPalette(ui::readerPalette(page.palette(), false));
    page.image = QImage(200, 400, QImage::Format_RGB32);
    page.image.fill(Qt::black);
    page.refreshContent();
    const auto original = page.image.cacheKey();
    page.setViewportTransition(true);
    const auto preview = page.snapshot();
    const QRect body(0, page.topHeight(), page.width(),
                     page.height() - page.topHeight() - page.bottomHeight());
    const auto ink = ui::themeColors(&page).divider;
    QCOMPARE(preview.pixelColor(100, body.top() + 30), ink);
    QCOMPARE(preview.pixelColor(100, body.top() + 90), ink);
    QCOMPARE(preview.pixelColor(100, body.top() + 60), QColor(Qt::white));
    QCOMPARE(preview.pixelColor(100, body.top() + 24), ink);
    QCOMPARE(preview.pixelColor(100, body.top() + 18), QColor(Qt::white));
    // A larger font and wider spacing move the rows; margins and the
    // gutter remain paper in a two-column placeholder.
    page.reflowLayout = { 60, 200, QMargins(40, 20, 40, 20), 2, 80 };
    const auto columns = page.snapshot();
    QCOMPARE(columns.pixelColor(150, body.top() + 80), ink);
    QCOMPARE(columns.pixelColor(150, body.top() + 200), ink);
    QCOMPARE(columns.pixelColor(150, body.top() + 140), QColor(Qt::white));
    QCOMPARE(columns.pixelColor(10, body.top() + 80), QColor(Qt::white));
    QCOMPARE(columns.pixelColor(400, body.top() + 80), QColor(Qt::white));
    page.reflowLayout = {};
    // The placeholders are the only sign of the layout: no notice appears.
    QVERIFY(!page.findChild<QTimer *>("viewportNoticeTimer"));
    QCoreApplication::processEvents();
    QCOMPARE(page.snapshot(), preview);
    QCOMPARE(page.image.cacheKey(), original);
    int taps = 0;
    page.tapped = [&](QPoint) { ++taps; };
    QTest::mouseClick(&page, Qt::LeftButton, Qt::NoModifier, page.rect().center());
    QCOMPARE(taps, 0);
    page.setViewportTransition(false);
    QVERIFY(!page.viewportTransition());
    QCOMPARE(page.snapshot().pixelColor(1, body.center().y()), QColor(Qt::black));
}

// Checks that rotation, preset changes and resizing keep the position, a superseded resize shows no frame and taps wait.
void DesktopTests::viewportChanges()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    auto *page = dynamic_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *picker = fixture.window.findChild<QComboBox *>("desktopScreenPicker");
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    QVERIFY(reader && page && picker && rotate);
    const auto position = fixture.state().value("position");
    // Optional real-time capture of the production desktop surface. No
    // worker delay is injected into these rotation, preset or resize steps.
    const auto output = qEnvironmentVariable("KOBALT_VIEWPORT_VIDEO");
    QFile timeline(output + "/frames.tsv");
    QTimer captureTimer;
    QElapsedTimer clock;
    int frame = 0;
    bool saved = true;
    QString phase = "Rotation";
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(timeline.open(QIODevice::WriteOnly));
        fixture.window.resize(1000, 900);
        clock.start();
        connect(&captureTimer, &QTimer::timeout, &captureTimer, [&] {
            const auto ms = clock.elapsed();
            auto image = fixture.window.grab().toImage();
            QImage canvas(1200, 1000, QImage::Format_RGB32);
            canvas.fill(QColor("#202124"));
            QPainter painter(&canvas);
            painter.setPen(Qt::white);
            painter.setFont(QFont("Helvetica", 20));
            painter.drawText(QRect(24, 8, 1152, 42), Qt::AlignCenter, phase);
            painter.drawImage(QPoint((1200 - image.width()) / 2, 60), image);
            painter.end();
            const auto name = QString("frame-%1.png").arg(frame++, 5, 10, QLatin1Char('0'));
            saved = saved && canvas.save(output + '/' + name);
            timeline.write((QString::number(ms) + '\t' + name + '\n').toUtf8());
        });
        captureTimer.start(40);
        QTest::qWait(600);
    }
    const auto portrait = page->snapshot();
    auto *placeholder = reader->findChild<QTimer *>("rotationPlaceholderTimer");
    QVERIFY(placeholder);
    QSignalSpy expired(placeholder, &QTimer::timeout);
    rotate->trigger();
    QVERIFY(placeholder->isActive());
    QVERIFY(!page->viewportTransition());
    QCOMPARE(page->snapshot(), portrait);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!placeholder->isActive());
    QCOMPARE(expired.count(), 0);
    QCOMPARE(page->size(), portrait.size().transposed());
    QVERIFY(!page->viewportTransition());
    QCOMPARE(page->image.size(),
             QSize(page->width(), page->height() - page->topHeight() - page->bottomHeight()));
    QCOMPARE(fixture.state().value("position"), position);
    if (!output.isEmpty())
        QTest::qWait(800);
    phase = "Preset change";
    picker->setCurrentIndex(2);
    QVERIFY(page->viewportTransition());
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!page->viewportTransition());
    if (!output.isEmpty())
        QTest::qWait(800);
    phase = "Continuous window resizing";
    picker->setCurrentIndex(0);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    for (int step = 0; step <= 16; ++step) {
        fixture.window.resize(1000 - step * 18, 900 - step * 12);
        QTest::qWait(35);
    }
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!page->viewportTransition());
    QCOMPARE(page->image.size(),
             QSize(page->width(), page->height() - page->topHeight() - page->bottomHeight()));
    if (!output.isEmpty())
        QTest::qWait(1000);
    captureTimer.stop();
    QVERIFY(saved);
    // A second turn back to the original size cancels the pending rotation.
    picker->setCurrentIndex(1);
    QTRY_VERIFY(reader->readyForPresentation());
    const auto landscape = page->snapshot();
    rotate->trigger();
    QVERIFY(placeholder->isActive());
    rotate->trigger();
    QVERIFY(!placeholder->isActive());
    QCOMPARE(page->snapshot(), landscape);
    QTRY_VERIFY(reader->readyForPresentation());
    QCOMPARE(page->size(), landscape.size());
    QCOMPARE(fixture.state().value("position"), position);
    picker->setCurrentIndex(0);
    QTRY_VERIFY(reader->readyForPresentation());
    // A superseded resize must not publish its frame. Hold the engine
    // while the reader receives several sizes, including the original.
    const auto release = std::make_shared<QSemaphore>();
    qt::invoke(engineWorker(), [release] { release->acquire(); }, Qt::QueuedConnection);
    const auto unblock = qScopeGuard([release] { release->release(); });
    const auto old = page->image.cacheKey();
    auto *resize = reader->findChild<QTimer *>("viewportResizeTimer");
    QVERIFY(resize);
    QSignalSpy dispatched(resize, &QTimer::timeout);
    fixture.window.resize(900, 700);
    QTRY_COMPARE(dispatched.count(), 1);
    fixture.window.resize(850, 750);
    QTRY_COMPARE(dispatched.count(), 2);
    QVERIFY(page->viewportTransition());
    QCOMPARE(page->image.cacheKey(), old);
    reader->pageButton(1);
    QTest::mouseClick(page, Qt::LeftButton, Qt::NoModifier, page->rect().center());
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    release->release();
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!page->viewportTransition());
    QCOMPARE(page->image.size(),
             QSize(page->width(), page->height() - page->topHeight() - page->bottomHeight()));
    QCOMPARE(fixture.state().value("position"), position);
}

// Checks that a resize while the app is suspended is laid out when the app returns.
void DesktopTests::viewportWhileSuspended()
{
    bool suspended = false;
    Fixture fixture(false, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&suspended] { return suspended; };
    });
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    auto *reader = fixture.window.readerWindow();
    QTRY_VERIFY(reader->readyForPresentation());
    auto *page = dynamic_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *resize = reader->findChild<QTimer *>("viewportResizeTimer");
    QVERIFY(page && resize);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    QTRY_VERIFY(reader->readyForPresentation());
    QSignalSpy skipped(resize, &QTimer::timeout);
    suspended = true;
    fixture.window.resize(900, 700);
    QTRY_COMPARE(skipped.count(), 1);
    QVERIFY(page->viewportTransition());
    suspended = false;
    emit qGuiApp->applicationStateChanged(Qt::ApplicationActive);
    QTRY_VERIFY(reader->readyForPresentation());
    QVERIFY(!page->viewportTransition());
    QCOMPARE(page->image.size(),
             QSize(page->width(), page->height() - page->topHeight() - page->bottomHeight()));
}

// Checks that a resize while a Text change is applied reaches the book.
void DesktopTests::viewportDuringApply()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    auto *page = dynamic_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *resize = reader->findChild<QTimer *>("viewportResizeTimer");
    QVERIFY(page && resize);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    QTRY_VERIFY(reader->readyForPresentation());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(previewSettled(fixture));
    QVERIFY(fixture.press("appearanceLarger"));
    QTRY_VERIFY(previewSettled(fixture));
    const auto release = std::make_shared<QSemaphore>();
    qt::invoke(engineWorker(), [release] { release->acquire(); }, Qt::QueuedConnection);
    const auto unblock = qScopeGuard([release] { release->release(); });
    // Leaving the panel applies the change to the whole book.
    QVERIFY(fixture.press("navigationSeek"));
    QTRY_VERIFY(fixture.state().value("busy").toBool());
    QSignalSpy resized(resize, &QTimer::timeout);
    fixture.window.resize(900, 700);
    QTRY_COMPARE(resized.count(), 1);
    release->release();
    QTRY_VERIFY(fixture.visible("pageScrubber") && !fixture.state().value("busy").toBool());
    QTRY_VERIFY(!page->viewportTransition());
    QTRY_COMPARE(page->image.size(),
                 QSize(page->width(), page->height() - page->topHeight() - page->bottomHeight()));
}

void DesktopTests::settingsTextPreviewPages()
{
    textPreviewPages();

    // Markdown previews use the original stream. Text and Layout must keep
    // the bookmarked passage when they reflow the document and on reopen.
    Fixture fixture;
    QVERIFY(fixture.prepared);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(2);
    QFile file(fixture.directory.filePath("notes.md"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    const auto text = "# Notes\n\n" + QByteArray("One **short** paragraph.\n\n").repeated(200);
    QCOMPARE(file.write(text), text.size());
    file.close();
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(file.fileName());
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(fixture.turnPage(1));
    QVERIFY(fixture.turnPage(1));
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && fixture.click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY(page->bookmarked);
    const auto original = fixture.state();
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceLarger"));
    QVERIFY(fixture.press("appearanceLarger"));
    QTRY_VERIFY(previewSettled(fixture));
    QVERIFY(fixture.state().value("preview_ready").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.readingReady());
    const int pixels = fixture.state().value("font_pixels").toInt();
    QVERIFY(pixels > original.value("font_pixels").toInt());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("orientation2"));
    QVERIFY(fixture.press("appearanceWider"));
    QTRY_VERIFY(previewSettled(fixture));
    QVERIFY(fixture.press("orientation2"));
    QTRY_VERIFY(previewSettled(fixture));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.readingReady());
    const auto edited = fixture.state();
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences()).value("orientation").toInt(),
                 int(Qt::LandscapeOrientation));
    QVERIFY(edited.value("margin_pixels").toInt() > original.value("margin_pixels").toInt());
    QTRY_VERIFY(page->bookmarked);
    QCOMPARE(fixture.state().value("position"), original.value("position"));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(file.fileName());
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QTRY_VERIFY(page && page->bookmarked);
    const auto reopened = fixture.state();
    QCOMPARE(reopened.value("orientation").toInt(), int(Qt::LandscapeOrientation));
    for (const auto *key : { "position", "font_pixels", "margin_pixels" })
        QCOMPARE(reopened.value(key), edited.value(key));
}

// Checks the image viewer from Zoom image and a cover hold: zoom, pan, Fit, touch gestures, dismissal and kept zoom and pan.
void DesktopTests::imageViewer_data()
{
    screenshotVariants();
}

void DesktopTests::imageViewer()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkImageViewer(preset, dark, false);
}

void DesktopTests::imageViewerDithering()
{
    const auto previous = imageDithering.exchange(ImageDithering::Off);
    const auto reset = qScopeGuard([previous] { imageDithering = previous; });
    ImageViewer viewer(nullptr);
    viewer.resize(800, 900);
    viewer.open();
    auto *canvas = viewer.findChild<QWidget *>("imageCanvas");
    auto *controls = viewer.findChild<QWidget *>("imageControls");
    QVERIFY(canvas && controls);
    QImage source(64, 16, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            source.setPixel(x, y, qRgb(4 * x, 131, 173));
    const auto capture = [](QWidget *widget) {
        QImage pixels(widget->size(), QImage::Format_RGB32);
        widget->render(&pixels);
        return pixels;
    };
    viewer.setImage(source);
    const auto plain = capture(canvas);
    const auto buttons = capture(controls);
    const auto center = canvas->rect().center();
    for (auto mode : { ImageDithering::Monochrome, ImageDithering::Color }) {
        imageDithering = mode;
        viewer.setImage(source);
        const auto settled = capture(canvas);
        QCOMPARE(capture(controls), buttons);
        QCOMPARE(settled.pixel(0, 0), plain.pixel(0, 0));
        for (int y = center.y() - 8; y <= center.y() + 8; ++y)
            for (int x = 0; x < canvas->width(); ++x)
                QCOMPARE(settled.pixel(x, y),
                         blueNoisePixel(plain.pixel(x, y), x, y, mode == ImageDithering::Color));
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, center);
        QCOMPARE(capture(canvas), plain);
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, center);
        QCOMPARE(capture(canvas), settled);
        QTest::keyClick(&viewer, Qt::Key_Plus);
        QVERIFY(capture(canvas) != settled);
        QTest::keyClick(&viewer, Qt::Key_0);
        QCOMPARE(capture(canvas), settled);
    }
}

// Checks that a resize while the viewer loads an image does not lose the image.
void DesktopTests::imageViewerDuringResize()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    auto *reader = fixture.window.readerWindow();
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    QTRY_VERIFY(reader->readyForPresentation());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberImage"));
    const auto gate = holdEngine();
    const auto release = qScopeGuard([gate] { gate->release.release(); });
    QVERIFY(fixture.press("scrubberImage"));
    QTRY_VERIFY(fixture.visible("imageViewer"));
    QSignalSpy resized(reader->findChild<QTimer *>("viewportResizeTimer"), &QTimer::timeout);
    fixture.window.resize(900, 700);
    QTRY_COMPARE(resized.count(), 1);
    gate->release.release();
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.visible("imageViewer"));
    QTRY_VERIFY(fixture.widget("imageCanvas")->property("imageReady").toBool());
}

// Checks the page-animation setting for each support value: availability, explanation, toggle and typography.
void DesktopTests::pageAnimationCompatibility_data()
{
    screenshotVariants();
}

void DesktopTests::pageAnimationCompatibility()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkPageAnimationCompatibility(preset, dark);
}

// Checks missing and saved animation preferences through page turns, Settings and Light.
void DesktopTests::pageAnimationDarkMode_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<QJsonValue>("preference");
    for (bool dark : { false, true }) {
        const char *theme = dark ? "dark" : "light";
        QTest::addRow("%s-default", theme) << dark << QJsonValue(QJsonValue::Undefined);
        QTest::addRow("%s-saved-off", theme) << dark << QJsonValue(false);
        QTest::addRow("%s-saved-on", theme) << dark << QJsonValue(true);
    }
}

void DesktopTests::pageAnimationDarkMode()
{
    QFETCH(bool, dark);
    QFETCH(QJsonValue, preference);
    const bool initiallyEnabled = preference.toBool(false);
    for (auto support :
         { PageAnimationSupport::Uncertain, PageAnimationSupport::UncertainBothThemes,
           PageAnimationSupport::Supported, PageAnimationSupport::Unavailable }) {
        auto light = std::make_shared<GestureLightState>();
        Fixture fixture(dark, false, false, true, false, false,
                        [support, light](ReaderHostServices &services) {
                            services.display.softwarePageAnimations = false;
                            services.display.animationSupport = [support] { return support; };
                            services.hardware.lightAvailable = [] { return true; };
                            services.hardware.light = [light](QWidget *) {
                                return std::make_unique<GestureLight>(light);
                            };
                        });
        QVERIFY(fixture.prepared);
        auto saved = storage::readJson(fixture.paths.preferences());
        saved.insert("page_animations", preference);
        saved["screen_refresh"] = "manual";
        QVERIFY(storage::writeJson(fixture.paths.preferences(), saved));
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE(opened.count(), 1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        openPrologueBody(fixture);
        auto *reader = fixture.window.readerWindow();

        struct TurnWatch final : QObject
        {
            bool animated = false;
            // A later refresh clears the one-frame marker. Observe it
            // when published instead of sampling it after paint.
            bool frame = false;

            bool eventFilter(QObject *object, QEvent *event) override
            {
                auto *window = static_cast<QWidget *>(object);
                if (platform::RefreshHintChange::is(event, platform::RefreshHint::PageTurn))
                    frame = frame || platform::isPageTurnRefresh(window);
                if (platform::RefreshHintChange::is(event, platform::RefreshHint::Animation)
                    && platform::refreshAnimationDirection(window))
                    animated = true;
                return false;
            }
        } watch;

        reader->installEventFilter(&watch);
        const auto turn = [&](bool configured, bool theme) {
            if (fixture.visible("readingMenuControlsTop"))
                QVERIFY(fixture.press("readingPage"));
            platform::cancelRefreshAnimation(reader);
            platform::setPageTurnHint(reader, platform::PageTurnRefresh::None);
            watch.animated = watch.frame = false;
            QVERIFY(fixture.turnPage(1));
            QTRY_VERIFY(watch.frame);
            const bool expected = configured && support != PageAnimationSupport::Unavailable
                    && !(theme && support == PageAnimationSupport::Uncertain);
            QCOMPARE(watch.animated, expected);
            const auto stored =
                    storage::readJson(fixture.paths.preferences()).value("page_animations");
            if (preference.isUndefined() && stored.isUndefined())
                QVERIFY(!configured);
            else
                QCOMPARE(stored, QJsonValue(configured));
        };
        turn(initiallyEnabled, dark);
        toggleTheme(fixture);
        turn(initiallyEnabled, !dark);
        // The Light shortcut uses a separate save/apply path.
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationLight"));
        QTRY_VERIFY(fixture.visible("lightDarkMode"));
        QVERIFY(fixture.press("lightDarkMode"));
        QTRY_COMPARE(fixture.state().value("dark_mode").toBool(), dark);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        turn(initiallyEnabled, dark);
        if (support != PageAnimationSupport::Unavailable) {
            for (bool configured : { !initiallyEnabled, initiallyEnabled }) {
                QVERIFY(fixture.press("readingPage"));
                QVERIFY(fixture.press("readingMenuSettings"));
                QVERIFY(revealSettingsOption(fixture, "settingsPageAnimations"));
                auto *option = qobject_cast<QCheckBox *>(fixture.widget("settingsPageAnimations"));
                QVERIFY(option && option->isChecked() == !configured);
                QVERIFY(fixture.press("settingsPageAnimations"));
                QVERIFY(fixture.press("settingsClose"));
                QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
                turn(configured, dark);
            }
        }
        reader->removeEventFilter(&watch);
    }
}
