#include "ui/controls/page_scrubber.h"
#include "suite.h"

#include "fixture.h"
#include <memory>

using namespace desktop_tests;

// Sleep and exit discard an unconfirmed Navigate preview, even after its image is ready.
void DesktopTests::navigationInterrupted()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto *power = fixture.window.findChild<QPushButton *>("desktopPowerButton");
    QVERIFY(power);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    openPrologueBody(fixture);
    const auto origin = fixture.state().value("position");
    QVERIFY(fixture.turnPage(1));
    const auto next = fixture.state().value("position");
    QVERIFY(fixture.turnPage(-1));
    QCOMPARE(fixture.state().value("position"), origin);
    for (const bool sleep : { true, false }) {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationSeek"));
        QVERIFY(fixture.press("navigationSeek"));
        auto *scrubber = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
        QVERIFY(scrubber);
        QTRY_VERIFY(scrubber->previewReady());
        const auto initial = scrubber->selectedPage();
        auto *slider = scrubber->slider();
        QVERIFY(fixture.click(slider, { slider->width() * 3 / 4, slider->height() / 2 }));
        QTRY_VERIFY(scrubber->selectedPage() != initial && scrubber->previewReady());
        QCOMPARE(fixture.state().value("position"), origin);
        if (sleep) {
            power->click();
            QTRY_VERIFY(fixture.window.readerWindow()->isHidden());
            QVERIFY(!scrubber->selecting());
            QTRY_VERIFY(power->isEnabled());
            power->click();
            QTRY_VERIFY(fixture.window.readerWindow()->isVisible());
            if (fixture.visible("readingMenuControlsTop"))
                QVERIFY(fixture.press("readingPage"));
        } else {
            QVERIFY(fixture.press("readingMenuReturn"));
            QTRY_VERIFY(fixture.window.idle());
            fixture.window.openBook(book);
            QTRY_COMPARE(opened.count(), 2);
        }
        QTRY_VERIFY(fixture.readingReady());
        QCOMPARE(fixture.state().value("position"), origin);
        QVERIFY(!fixture.visible("bookPosition"));
        QVERIFY(fixture.turnPage(1));
        QCOMPARE(fixture.state().value("position"), next);
        QVERIFY(fixture.turnPage(-1));
        QCOMPARE(fixture.state().value("position"), origin);
    }
}

// Panning the magnified range changes the candidate but does not commit the jump.
static void zoomedNavigation()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QByteArray chapter = "<html xmlns='http://www.w3.org/1999/xhtml'><body>";
    for (int page = 1; page <= 160; ++page)
        chapter +=
                "<p style='page-break-after:always'>Passage " + QByteArray::number(page) + "</p>";
    chapter += "</body></html>";
    QVERIFY(writeBook(fixture.directory.path(), "map.epub",
                      test::epub({ { "map.xhtml", chapter } }, { "Map", "en" })));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("map.epub"));
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    const auto origin = fixture.state().value("position");
    const int initial = fixture.state().value("page").toInt();
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationSeek"));
    QVERIFY(fixture.press("navigationSeek"));
    QTRY_VERIFY(fixture.visible("scrubberOverviewToggle"));
    auto *scrubber = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(scrubber);
    QTRY_VERIFY(scrubber->previewReady());
    auto *slider = scrubber->slider();
    const int last = slider->maximum();
    QVERIFY(fixture.press("scrubberOverviewToggle"));
    QTRY_VERIFY(fixture.visible("scrubberZoomIn"));
    QVERIFY(fixture.press("scrubberZoomIn"));
    QTRY_VERIFY(scrubber->previewReady() && slider->maximum() < last);
    auto *map = dynamic_cast<ui::RangeOverview *>(fixture.widget("scrubberOverview"));
    const int span = slider->maximum() - slider->minimum();
    for (const bool accept : { false, true }) {
        QCOMPARE(scrubber->selectedPage(), initial);
        QVERIFY(map && map->isVisible() && map->isEnabled());
        QCOMPARE(slider->maximum() - slider->minimum(), span);
        const auto start = map->windowBounds().center();
        QVERIFY(fixture.drag(map, start, { map->width() - 2, start.y() }));
        QTRY_VERIFY(scrubber->previewReady() && slider->maximum() == last);
        QCOMPARE(slider->minimum(), last - span);
        const auto destination = last - span + initial;
        QCOMPARE(scrubber->selectedPage(), destination);
        QCOMPARE(fixture.state().value("position"), origin);
        if (!accept) {
            QVERIFY(fixture.press("navigationSeek"));
            QTRY_VERIFY(!scrubber->selecting());
            QCOMPARE(fixture.state().value("position"), origin);
            // Cancel recenters the range but keeps the map open and zoomed.
            QVERIFY(fixture.press("navigationSeek"));
            QTRY_VERIFY(scrubber->previewReady());
            continue;
        }
        QVERIFY(fixture.click(scrubber, scrubber->previewBounds().center()));
        QTRY_VERIFY(fixture.readingReady());
        QCOMPARE(fixture.state().value("page").toInt(), destination);
        QVERIFY(fixture.state().value("position") != origin);
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("scrubberReturn"));
        QVERIFY(fixture.press("scrubberReturn"));
        QTRY_VERIFY(fixture.readingReady() && fixture.state().value("position") == origin);
    }
}

// Checks Navigate swipes, thumbnail taps, book boundaries, cancelled sequences and page-button preview movement.
void DesktopTests::navigation_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("defaultNavigate");
    QTest::addColumn<bool>("zoom");
    QTest::newRow("light") << false << false << false;
    QTest::newRow("dark") << true << false << false;
    QTest::newRow("default-navigate-light") << false << true << false;
    QTest::newRow("default-navigate-dark") << true << true << false;
    QTest::newRow("zoom-and-pan") << false << false << true;
}

void DesktopTests::navigation()
{
    QFETCH(bool, dark);
    QFETCH(bool, defaultNavigate);
    QFETCH(bool, zoom);
    if (zoom)
        return zoomedNavigation();
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["default_menu_view"] = defaultNavigate ? "seek" : "none";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    if (!defaultNavigate)
        openPrologueBody(fixture);
    const auto origin = fixture.state().value("position");
    if (!fixture.visible("bottomNavigation"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("bottomNavigation"));
    if (!defaultNavigate) {
        auto *bar = fixture.widget("bottomNavigation");
        QVERIFY(fixture.visible("readingMenuProgress"));
        QCOMPARE(bar->grab().toImage().pixelColor(bar->width() / 2, 0), ui::dividerColor(bar));
        QVERIFY(fixture.press("navigationSeek"));
    }
    QTRY_VERIFY(fixture.visible("bookPosition"));
    auto *scrubber = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(scrubber);
    QTRY_VERIFY(scrubber->previewReady());
    if (defaultNavigate) {
        auto *bar = fixture.widget("bottomNavigation");
        QCOMPARE(bar->grab().toImage().pixelColor(bar->width() / 2, 0),
                 bar->palette().color(QPalette::WindowText));
        auto *seek = fixture.widget("navigationSeek");
        QVERIFY(seek && seek->isHidden());
        const int x = seek->mapTo(bar, seek->rect().center()).x();
        QCOMPARE(bar->grab().toImage().pixelColor(x, int(ui::metrics::control::border)),
                 bar->palette().color(QPalette::Window));
    }
    const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(fixture.window.grab().save(
                output + (dark ? "/navigate-dark.png" : "/navigate-light.png")));
    }
    const int initial = scrubber->selectedPage();
    if (defaultNavigate) {
        QCOMPARE(initial, 0);
        fixture.window.readerWindow()->pageButton(-1);
        QCOMPARE(scrubber->selectedPage(), 0);
        QCOMPARE(fixture.state().value("position"), origin);
    }
    fixture.window.readerWindow()->pageButton(1);
    QTRY_COMPARE(scrubber->selectedPage(), initial + 1);
    QCOMPARE(fixture.state().value("position"), origin);
    fixture.window.readerWindow()->pageButton(-1);
    QTRY_COMPARE(scrubber->selectedPage(), initial);
    QCOMPARE(fixture.state().value("position"), origin);
    if (defaultNavigate) {
        fixture.window.readerWindow()->pageButton(1);
        QTRY_COMPARE(scrubber->selectedPage(), initial + 1);
        QTRY_VERIFY(scrubber->previewReady());
        QVERIFY(fixture.click(scrubber, scrubber->previewBounds().center()));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QTRY_COMPARE(fixture.state().value("page").toInt(), initial + 1);
        return;
    }
    QVERIFY(fixture.click(
            scrubber->slider(),
            { scrubber->slider()->width() * 3 / 4, scrubber->slider()->height() / 2 }));
    QTRY_VERIFY(scrubber->previewReady());
    const int destination = scrubber->selectedPage();
    QVERIFY(destination != fixture.state().value("page").toInt());
    QCOMPARE(fixture.state().value("position"), origin);
    const auto center = scrubber->previewBounds().center();
    const int distance = scrubber->previewBounds().width() / 3;
    QVERIFY(fixture.drag(scrubber, center + QPoint(distance / 2, 0),
                         center - QPoint(distance / 2, 0)));
    QTRY_COMPARE(scrubber->selectedPage(), destination + 1);
    QTRY_VERIFY(scrubber->previewReady());
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.drag(scrubber, center - QPoint(distance / 2, 0),
                         center + QPoint(distance / 2, 0)));
    QTRY_COMPARE(scrubber->selectedPage(), destination);
    QTRY_VERIFY(scrubber->previewReady());
    // A vertical drag must neither open the preview nor turn a page.
    QVERIFY(fixture.drag(scrubber, center, center + QPoint(0, distance)));
    QCOMPARE(scrubber->selectedPage(), destination);
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.click(fixture.widget("previewNextPage"),
                          { 10, fixture.widget("previewNextPage")->height() / 2 }));
    QTRY_COMPARE(scrubber->selectedPage(), destination + 1);
    QTRY_VERIFY(scrubber->previewReady());
    QVERIFY(fixture.click(fixture.widget("previewPreviousPage"),
                          { fixture.widget("previewPreviousPage")->width() - 10,
                            fixture.widget("previewPreviousPage")->height() / 2 }));
    QTRY_COMPARE(scrubber->selectedPage(), destination);
    QTRY_VERIFY(scrubber->previewReady());
    QVERIFY(fixture.press("navigationSeek"));
    QTRY_VERIFY(!scrubber->selecting());
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.press("navigationSeek"));
    QTRY_VERIFY(fixture.visible("bookPosition"));
    QVERIFY(fixture.click(
            scrubber->slider(),
            { scrubber->slider()->width() * 3 / 4, scrubber->slider()->height() / 2 }));
    QTRY_VERIFY(scrubber->previewReady());
    const int accepted = scrubber->selectedPage();
    QVERIFY(fixture.click(scrubber, scrubber->previewBounds().center()));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("page").toInt(), accepted);
    QCOMPARE(opened.count(), 1);

    // Exercise real touch sequences independently of mouse emulation.
    ui::PageScrubber touchPreview(nullptr);
    touchPreview.resize(800, 1200);
    touchPreview.setBook(1, 3, {}, { 600, 900 });
    touchPreview.show();
    QVERIFY(QTest::qWaitForWindowExposed(&touchPreview));
    touchPreview.previewRequested = [&](QVector<int> pages, QSize size) {
        QImage image(size, QImage::Format_RGB32);
        image.fill(Qt::white);
        for (int page : pages)
            touchPreview.setPreview(page, image);
    };
    int committed = -1;
    touchPreview.accepted = [&](int page) { committed = page; };
    touchPreview.showCurrentPage();
    QTRY_VERIFY(touchPreview.previewReady());
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    auto touch = QTest::touchEvent(&touchPreview, device.get(), false);
    const auto middle = touchPreview.previewBounds().center();
    const QPoint travel(100, 0);
    const auto swipe = [&](QPoint from, QPoint to) {
        touch.press(0, from).commit();
        touch.move(0, to).commit();
        touch.release(0, to).commit();
    };
    swipe(middle + travel, middle - travel);
    QCOMPARE(touchPreview.selectedPage(), 2);
    QTRY_VERIFY(touchPreview.previewReady());
    QCOMPARE(committed, -1);
    swipe(middle + travel, middle - travel);
    QCOMPARE(touchPreview.selectedPage(), 2); // Last page clamps.
    swipe(middle - travel, middle + travel);
    QCOMPARE(touchPreview.selectedPage(), 1);
    QTRY_VERIFY(touchPreview.previewReady());
    swipe(middle - travel, middle + travel);
    QCOMPARE(touchPreview.selectedPage(), 0);
    QTRY_VERIFY(touchPreview.previewReady());
    swipe(middle - travel, middle + travel);
    QCOMPARE(touchPreview.selectedPage(), 0); // First page clamps.
    auto *side = touchPreview.findChild<QPushButton *>("previewNextPage");
    QVERIFY(side && side->isVisible());
    const auto sideStart = side->pos() + QPoint(10, side->height() / 2);
    swipe(sideStart, sideStart - travel);
    QCOMPARE(touchPreview.selectedPage(), 1);
    QTRY_VERIFY(touchPreview.previewReady());
    QCOMPARE(committed, -1);
    const auto arrow = side->geometry().intersected(touchPreview.rect()).center();
    const auto idle = touchPreview.grab().toImage();
    touch.press(0, arrow).commit();
    QVERIFY(!side->isDown());
    QCOMPARE(touchPreview.grab().toImage(), idle);
    touch.move(0, arrow - QPoint(0, 60)).commit();
    QVERIFY(!side->isDown());
    touch.release(0, arrow - QPoint(0, 60)).commit();
    QCOMPARE(touchPreview.selectedPage(), 1);
    QCOMPARE(touchPreview.grab().toImage(), idle);
    // Multiple fingers cancel the whole sequence, even after one lifts.
    touch.press(0, middle).commit();
    touch.stationary(0).press(1, middle + travel).commit();
    touch.move(0, middle - travel).stationary(1).commit();
    touch.release(0, middle - travel).release(1, middle + travel).commit();
    QCOMPARE(touchPreview.selectedPage(), 1);
    QCOMPARE(committed, -1);
    touch.press(0, middle).commit();
    QEvent cancel(QEvent::TouchCancel);
    QApplication::sendEvent(&touchPreview, &cancel);
    touch.release(0, middle).commit();
    QCOMPARE(committed, -1);
    touch.press(0, middle).commit();
    touch.release(0, middle).commit();
    QCOMPARE(committed, 1);

    // Hybrid uses page turns while the full scrubber is unavailable.
    touchPreview.setChapterBar(true);
    touchPreview.showCurrentPage();
    QVector<int> turns;
    touchPreview.pageRequested = [&](int direction) { turns.append(direction); };
    committed = -1;
    const auto hybridCenter = touchPreview.previewBounds().center();
    swipe(hybridCenter + travel, hybridCenter - travel);
    swipe(hybridCenter - travel, hybridCenter + travel);
    swipe(hybridCenter, hybridCenter + QPoint(0, 100));
    QCOMPARE(turns, QVector<int>({ 1, -1 }));
    QCOMPARE(committed, -1);
}
