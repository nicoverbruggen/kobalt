#include "ui/controls/page_scrubber.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks Navigate swipes, thumbnail taps, book boundaries, cancelled sequences and page-button preview movement.
void DesktopTests::navigation_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("defaultNavigate");
    QTest::newRow("light") << false << false;
    QTest::newRow("dark") << true << false;
    QTest::newRow("default-navigate-light") << false << true;
    QTest::newRow("default-navigate-dark") << true << true;
}

void DesktopTests::navigation()
{
    QFETCH(bool, dark);
    QFETCH(bool, defaultNavigate);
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
    touchPreview.previewRequested = [&](int page, QSize size) {
        QImage image(size, QImage::Format_RGB32);
        image.fill(Qt::white);
        touchPreview.setPreview(page, image);
    };
    int committed = -1;
    touchPreview.accepted = [&](int page) { committed = page; };
    touchPreview.showCurrentPage();
    QTRY_VERIFY(touchPreview.previewReady());
    auto *device = QTest::createTouchDevice();
    auto touch = QTest::touchEvent(&touchPreview, device, false);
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
    auto *side = touchPreview.findChild<QWidget *>("previewNextPage");
    QVERIFY(side && side->isVisible());
    const auto sideStart = side->pos() + QPoint(10, side->height() / 2);
    swipe(sideStart, sideStart - travel);
    QCOMPARE(touchPreview.selectedPage(), 1);
    QTRY_VERIFY(touchPreview.previewReady());
    QCOMPARE(committed, -1);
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
}
