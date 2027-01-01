#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::coordinateProbeSerialization()
{
    Fixture fixture;
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());

    struct Gate
    {
        QSemaphore release;
        std::atomic_bool entered{ false }, finished{ false };
    };

    auto gate = std::make_shared<Gate>();
    auto unblock = qScopeGuard([gate] { gate->release.release(); });
    qt::invoke(
            engineWorker(),
            [gate] {
                EngineJob activity;
                gate->entered.store(true);
                gate->release.acquire();
                gate->finished.store(true);
            },
            Qt::QueuedConnection);
    QTRY_VERIFY(gate->entered.load());
    qt::later(20, qApp, [gate] { gate->release.release(); });
    const auto result = fixture.coordinateQuery(
            book, QPair<bool, bool>{ false, false }, [gate](EngineDocument &model) {
                return qMakePair(QThread::currentThread() == engineWorker()->thread(),
                                 gate->finished.load() && model.pages() > 0);
            });
    QVERIFY2(result.first, "Coordinate probes must use the reader's engine worker");
    QVERIFY2(result.second,
             "A probe must wait behind existing engine work without blocking GUI callbacks");
}

void DesktopTests::annotationGripMenus_data()
{
    QTest::addColumn<bool>("toolbarEntry");
    QTest::newRow("lookup-then-toolbar-native") << false;
    QTest::newRow("annotation-300") << true;
}

void DesktopTests::annotationGripMenus()
{
    QFETCH(bool, toolbarEntry);
    Fixture fixture(toolbarEntry);
    auto *picker = fixture.window.findChild<QComboBox *>("desktopResolutionPicker");
    picker->setCurrentIndex(picker->findData(toolbarEntry ? 300 : 0));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto points = fixture.wordPoints(4);
    QCOMPARE(points.size(), 4);
    const auto first = points[0], second = points[1], fourth = points[3];
    QVERIFY(first.x() >= 0 && second.x() >= 0 && fourth.x() >= 0);
    const auto position = fixture.state().value("position");
    if (toolbarEntry) {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuAnnotate"));
    }
    QVERIFY(fixture.selectWord(page, first));
    if (!toolbarEntry) {
        QTRY_VERIFY(fixture.visible("dictionary"));
        QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty()
                    && !page->annotationHandleRect(false).isEmpty());
        QVERIFY(!fixture.visible("selectionAnnotate"));
        QVERIFY(fixture.startAnnotation(page, first));
        QTRY_VERIFY(fixture.visible("annotationSave"));
    }
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    for (const bool start : { false, true }) {
        // Grips stay usable through the marking palette for either entry route.
        if (!fixture.visible("annotationPopover"))
            QVERIFY(fixture.click(page, first));
        QTRY_VERIFY(fixture.visible("annotationPopover"));
        const auto moving = page->annotationHandleRect(start);
        const auto fixed = page->annotationHandleRect(!start);
        QVERIFY(!moving.isEmpty() && !fixed.isEmpty());
        bool recognized = false;
        auto original = page->annotationDragStarted;
        page->annotationDragStarted = [&](QPoint point, int boundary) {
            recognized = boundary == (start ? 0 : 1);
            return original(point, boundary);
        };
        const bool dragged = fixture.drag(page, moving.center(),
                                          moving.center() + (start ? second : fourth) - first);
        page->annotationDragStarted = original;
        QVERIFY(dragged);
        QVERIFY2(recognized, "An open selection menu must pass handle drags to the page");
        QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
        QTRY_VERIFY(page->annotationHandleRect(start) != moving);
        QCOMPARE(page->annotationHandleRect(!start), fixed);
        QCOMPARE(fixture.state().value("position"), position);
        QVERIFY(fixture.stored("highlights.json", "highlights").isEmpty());
        QVERIFY(!fixture.visible("annotationPopover"));
    }
    if (!fixture.visible("annotationPopover"))
        QVERIFY(fixture.click(page, second));
    QTRY_VERIFY(fixture.visible("annotationPopover"));
    const auto kept = page->annotationHandleRect(true);
    QVERIFY(fixture.click(page, QPoint(10, page->height() / 2)));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    QCOMPARE(page->annotationHandleRect(true), kept);
    QCOMPARE(fixture.state().value("position"), position);
    QCOMPARE(qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked(),
             true);
}
