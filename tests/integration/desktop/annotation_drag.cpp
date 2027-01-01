#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

static void crossPageRows()
{
    QTest::addColumn<bool>("startHandle");
    QTest::addColumn<int>("direction");
    QTest::addColumn<bool>("interrupt");
    QTest::newRow("start-backward") << true << -1 << false;
    QTest::newRow("start-forward") << true << 1 << false;
    QTest::newRow("end-backward") << false << -1 << false;
    QTest::newRow("end-forward") << false << 1 << false;
}

void DesktopTests::annotationCrossPageDrag_data()
{
    crossPageRows();
    QTest::newRow("interrupt-backward") << true << -1 << true;
    QTest::newRow("interrupt-forward") << false << 1 << true;
}

void DesktopTests::annotationCrossPageDrag()
{
    checkCrossPageDrag(true);
}

void DesktopTests::annotationPageEndMenu_data()
{
    QTest::addColumn<bool>("vertical");
    QTest::addColumn<bool>("smallText");
    QTest::newRow("horizontal-ltr") << false << false;
    QTest::newRow("vertical-rtl") << true << false;
    QTest::newRow("vertical-rtl-small-text") << true << true;
}

void DesktopTests::annotationPageEndMenu()
{
    QFETCH(bool, vertical);
    QFETCH(bool, smallText);
    checkAnnotationPageEndMenu(1, false, vertical, smallText);
}

void DesktopTests::selectionCrossPageDrag_data()
{
    crossPageRows();
}

void DesktopTests::selectionCrossPageDrag()
{
    checkCrossPageDrag(false);
}

void DesktopTests::annotationSectionBoundary_data()
{
    crossPageRows();
}

void DesktopTests::annotationSectionBoundary()
{
    checkCrossPageDrag(true, true);
}

void DesktopTests::checkCrossPageDrag(bool toolbarEntry, bool sectionBoundary)
{
    QFETCH(bool, startHandle);
    QFETCH(int, direction);
    Fixture fixture(startHandle);
    auto *picker = fixture.window.findChild<QComboBox *>("desktopResolutionPicker");
    picker->setCurrentIndex(picker->findData(startHandle ? 0 : 300));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    // Use chapter-interior pages for continuation, and the two sides of
    // the Prologue/Chapter One boundary for the section clamp.
    const int advance = sectionBoundary ? (direction > 0 ? 1 : 2) : 3;
    for (int i = 0; i < advance; ++i) {
        QVERIFY(fixture.turnPage(1));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    }
    const int origin = fixture.state().value("page").toInt();
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    if (toolbarEntry) {
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuAnnotate"));
    }
    const auto first = fixture.wordPoint();
    QVERIFY(first.x() >= 0);
    QVERIFY(fixture.selectWord(page, first));
    if (!toolbarEntry) {
        QTRY_VERIFY(fixture.visible("dictionary"));
        QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty()
                    && !page->annotationHandleRect(false).isEmpty());
        QVERIFY(!fixture.visible("selectionAnnotate"));
        QVERIFY(fixture.startAnnotation(page, first));
        QTRY_VERIFY(fixture.visible("annotationSave"));
    }
    QTRY_VERIFY(!page->annotationHandleRect(startHandle).isEmpty());
    const auto edges = fixture.pageEdges();
    QCOMPARE(direction > 0 ? edges.continuesAfter : edges.continuesBefore, !sectionBoundary);
    QVERIFY(!edges.first.text.isEmpty() && !edges.last.text.isEmpty());
    const auto edge = direction > 0 ? edges.end : edges.start;
    QVERIFY(edge.visible);
    const QPoint target = (edge.first + edge.last) / 2 + edge.outward * ui::px(20);
    const auto handle = page->annotationHandleRect(startHandle).center();
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    const auto map = [&](QPoint point) { return canvas->mapFromScene(page->mapTo(reader, point)); };
    // Preserve the handle-to-word offset used by the production pointer path.
    const QPoint offset = handle - fixture.selectionHandleTarget(first, startHandle);
    const QPoint exit = target + QPoint(0, page->topHeight()) + offset;
    QFETCH(bool, interrupt);
    if (interrupt) {
        const auto start = page->annotationHandleRect(true);
        const auto end = page->annotationHandleRect(false);
        // Let the first edge query finish, then hold the turn until the
        // physical button has queued a second turn behind it.
        std::shared_ptr<EngineGate> gate;
        const auto original = page->annotationDragStarted;
        page->annotationDragStarted = [&](QPoint point, int boundary) {
            if (!original(point, boundary))
                return false;
            if (!gate)
                gate = holdEngine();
            return true;
        };
        const bool cancelled = fixture.holdDrag(page, handle, exit, [&] {
            if (!QTest::qWaitFor(
                        [&] {
                            if (!gate || !gate->entered.load())
                                return false;
                            const auto state = reader->automation().inspect();
                            return state.value("busy").toBool()
                                    && state.value("annotation_dragging").toBool();
                        },
                        5000))
                return false;
            test::skipPageTurnWindow();
            reader->pageButton(direction);
            return !reader->automation().inspect().value("annotation_dragging").toBool();
        });
        page->annotationDragStarted = original;
        if (gate)
            gate->release.release();
        QVERIFY(cancelled);
        QTRY_VERIFY(fixture.state().value("page").toInt() == origin + 2 * direction
                    && !fixture.state().value("busy").toBool());
        QVERIFY(!fixture.visible("annotationPopover"));
        QVERIFY(fixture.turnPage(-direction));
        QVERIFY(fixture.turnPage(-direction));
        QTRY_COMPARE(page->annotationHandleRect(true), start);
        QTRY_COMPARE(page->annotationHandleRect(false), end);
        return;
    }
    auto *hold = page->findChild<QTimer *>("readingPageHoldTimer");
    QVERIFY(hold);
    QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, map(handle));
    QTest::mouseMove(canvas->viewport(), map(exit));
    if (sectionBoundary) {
        QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
        QVERIFY(!hold->isActive());
        QCOMPARE(fixture.state().value("page").toInt(), origin);
        const auto boundary = direction > 0 ? edges.last : edges.first;
        QVERIFY(page->annotationContains(boundary.rectangles.first().center()));
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, map(exit));
        QCOMPARE(fixture.state().value("page").toInt(), origin);
        return;
    }
    const bool turned = QTest::qWaitFor(
            [&] {
                return fixture.state().value("page").toInt() == origin + direction
                        && !fixture.state().value("busy").toBool();
            },
            5000);
    if (!turned)
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, map(exit));
    QVERIFY(turned);
    QTRY_VERIFY(
            !(direction > 0 ? page->annotationHandleRect(false) : page->annotationHandleRect(true))
                     .isEmpty());
    auto destination = fixture.pageEdges();
    auto selected = direction > 0 ? destination.first : destination.last;
    if (direction < 0)
        QVERIFY2(!selected.punctuation,
                 "Backward extension must stop on the last word, not punctuation");
    QVERIFY(page->annotationContains(selected.rectangles.first().center()));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    const auto stoppedStart = page->annotationHandleRect(true),
               stoppedEnd = page->annotationHandleRect(false);
    // The held pointer must not arm another long press or restart the drag.
    QVERIFY(!hold->isActive());
    const auto inside = fixture.wordPoint(2);
    QTest::mouseMove(canvas->viewport(), map(inside + offset));
    const auto destinationEdge = direction > 0 ? destination.end : destination.start;
    const auto beyond = (destinationEdge.first + destinationEdge.last) / 2
            + destinationEdge.outward * ui::px(20) + QPoint(0, page->topHeight()) + offset;
    QTest::mouseMove(canvas->viewport(), map(beyond));
    // Let the engine finish any request the moves queued and deliver its reply.
    const auto drained = std::make_shared<std::atomic_bool>(false);
    qt::invoke(engineWorker(), [drained] { drained->store(true); }, Qt::QueuedConnection);
    QTRY_VERIFY(drained->load());
    QCoreApplication::processEvents();
    QCOMPARE(fixture.state().value("page").toInt(), origin + direction);
    QVERIFY(!fixture.state().value("annotation_dragging").toBool());
    QCOMPARE(page->annotationHandleRect(true), stoppedStart);
    QCOMPARE(page->annotationHandleRect(false), stoppedEnd);
    QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, map(beyond));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    int expectedPage = origin + direction;
    QCOMPARE(fixture.state().value("page").toInt(), expectedPage);
    if (!startHandle && direction > 0) {
        // A fresh grip drag can extend the same selection to another page.
        const auto grip = page->annotationHandleRect(false).center();
        const auto selectedPoint =
                selected.rectangles.first().center() + QPoint(0, page->topHeight());
        const auto freshOffset = grip - fixture.selectionHandleTarget(selectedPoint, false);
        const auto nextExit = (destination.end.first + destination.end.last) / 2
                + destination.end.outward * ui::px(20) + QPoint(0, page->topHeight()) + freshOffset;
        QVERIFY(fixture.drag(page, grip, nextExit));
        ++expectedPage;
        QTRY_VERIFY(fixture.state().value("page").toInt() == expectedPage
                    && !fixture.state().value("busy").toBool());
        QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
        destination = fixture.pageEdges();
        selected = destination.first;
        QTRY_VERIFY(page->annotationContains(selected.rectangles.first().center()));
    }
    // Both explicit entry routes keep annotation mode active after saving.
    if (!fixture.visible("annotationPopover"))
        QVERIFY(fixture.click(page,
                              selected.rectangles.first().center() + QPoint(0, page->topHeight())));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    QVERIFY(fixture.stored("highlights.json", "highlights")
                    .first()
                    .toObject()
                    .value("text")
                    .toString()
                    .size()
            > 100);
    QVERIFY(fixture.press("readingPage"));
    auto *toggle = qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"));
    QVERIFY(toggle);
    QCOMPARE(toggle->isChecked(), true);
}

void DesktopTests::annotationCrossPageOverlap_data()
{
    QTest::addColumn<int>("direction");
    QTest::newRow("backward") << -1;
    QTest::newRow("forward") << 1;
}

void DesktopTests::annotationCrossPageOverlap()
{
    QFETCH(int, direction);
    Fixture fixture;
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *reader = fixture.window.readerWindow();
    for (int i = 0; i < 3; ++i) {
        QVERIFY(fixture.turnPage(1));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
    }
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto edges = fixture.pageEdges();
    const auto word = direction > 0 ? edges.first : edges.last;
    QVERIFY(!word.rectangles.isEmpty());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    const auto marked = word.rectangles.first().center() + QPoint(0, page->topHeight());
    QVERIFY(fixture.selectWord(page, marked));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    const auto saved = fixture.stored("highlights.json", "highlights");
    QVERIFY(fixture.turnPage(-direction));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const int origin = fixture.state().value("page").toInt();
    const auto first = fixture.wordPoint();
    QVERIFY(fixture.selectWord(page, first));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    const bool start = direction < 0;
    const auto handle = page->annotationHandleRect(start).center();
    const auto bounds = fixture.pageEdges();
    const auto edge = direction > 0 ? bounds.end : bounds.start;
    const auto exit = (edge.first + edge.last) / 2 + edge.outward * ui::px(20)
            + QPoint(0, page->topHeight()) + handle - fixture.selectionHandleTarget(first, start);
    QVERIFY(fixture.drag(page, handle, exit));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool()
                && !fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("page").toInt(), origin);
    QTRY_VERIFY(!page->annotationHandleRect(start).isEmpty());
    QVERIFY(page->annotationContains(first - QPoint(0, page->topHeight())));
    QVERIFY(!fixture.visible("annotationOverlap"));
    QCOMPARE(fixture.stored("highlights.json", "highlights"), saved);
    // Moves before the boundary remain valid. The blocked turn must not
    // include the saved passage, and the remaining draft can still be saved.
    if (direction > 0) {
        // The last accepted drag move can leave the end handle over the word's center.
        // Hold the half of the word farther from the handle.
        const auto wordRect = bounds.last.rectangles.last();
        const auto last = wordRect.center();
        const int quarter = wordRect.width() / 4;
        const bool handleOnRight = page->annotationHandleRect(false).center().x() > last.x();
        const auto press = last + QPoint(handleOnRight ? -quarter : quarter, page->topHeight());
        QVERIFY(!page->annotationHandleHitRegion().contains(press));
        QVERIFY(fixture.selectWord(page, press));
        QTRY_VERIFY(fixture.visible("annotationSave"));
        QTRY_VERIFY(page->annotationHandleRect(false).width()
                    > page->annotationHandleRect(true).width());
        QVERIFY(fixture.click(page, page->annotationHandleRect(false).center()));
        QTRY_VERIFY(fixture.visible("annotationExtendNextPage"));
        QVERIFY(fixture.press("annotationExtendNextPage"));
        QTRY_VERIFY(fixture.visible("annotationPageActionFailed"));
        QCOMPARE(fixture.state().value("page").toInt(), origin);
        QVERIFY(page->annotationContains(last));
        QCOMPARE(fixture.stored("highlights.json", "highlights"), saved);
    } else {
        QVERIFY(fixture.click(page, first));
    }
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 2);
    QVERIFY(fixture.stored("highlights.json", "highlights").contains(saved.first()));
}

void DesktopTests::annotationOverlap_data()
{
    bookmarks_data();
}

void DesktopTests::annotationOverlap()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto points = fixture.wordPoints(13);
    QCOMPARE(points.size(), 13);
    const auto first = points[0], second = points[1], fourth = points[3], beyond = points[12];
    QVERIFY(first.x() >= 0 && second.x() >= 0 && fourth.x() >= 0 && beyond.x() >= 0);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.selectWord(page, second));
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    const QPoint handle = page->annotationHandleRect(false).center();
    QVERIFY(fixture.drag(page, handle, handle + fourth - second));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QVERIFY(fixture.click(page, second));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    const auto saved = fixture.stored("highlights.json", "highlights").first().toObject();
    // Both annotation entry routes reject crossing another saved passage.
    // Check both handles, including moves beyond the whole mark.
    for (bool marking : { true, false }) {
        for (bool fromLeft : { true, false }) {
            const QPoint word = fromLeft ? first : beyond;
            QVERIFY(fixture.selectWord(page, word));
            if (!marking) {
                QTRY_VERIFY(fixture.visible("dictionary"));
                QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
                QVERIFY(!fixture.visible("selectionAnnotate"));
                QVERIFY(fixture.startAnnotation(page, word));
            }
            QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
            const auto start = page->annotationHandleRect(true),
                       end = page->annotationHandleRect(false);
            const QPoint grip = (fromLeft ? end : start).center();
            QVERIFY(fixture.drag(page, grip, grip + (fromLeft ? beyond : first) - word));
            QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
            QCOMPARE(fromLeft ? page->annotationHandleRect(true)
                              : page->annotationHandleRect(false),
                     fromLeft ? start : end);
            QVERIFY(!page->annotationContains(second - QPoint(0, page->topHeight())));
            QVERIFY(!page->annotationContains(fourth - QPoint(0, page->topHeight())));
            QVERIFY(!fixture.visible("annotationOverlap"));
            QCOMPARE(fixture.stored("highlights.json", "highlights").first().toObject(), saved);
            if (!fixture.visible("annotationCancel"))
                QVERIFY(fixture.click(page, word));
            QTRY_VERIFY(fixture.visible("annotationCancel"));
            QVERIFY(fixture.press("annotationCancel"));
            if (!marking) {
                QVERIFY(fixture.press("readingPage"));
                QVERIFY(fixture.press("readingMenuAnnotate"));
                QVERIFY(!fixture.visible("readingMenuControlsTop"));
            }
        }
        if (marking) {
            QVERIFY(fixture.press("readingPage"));
            QVERIFY(fixture.press("readingMenuAnnotate"));
            QVERIFY(!fixture.visible("readingMenuControlsTop"));
        }
    }
    // Adjust may change its own saved range, but cannot cross another mark.
    QVERIFY(fixture.selectWord(page, beyond));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    QVERIFY(!fixture.visible("selectionAnnotate"));
    QVERIFY(fixture.startAnnotation(page, beyond));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 2);
    const auto highlights = fixture.stored("highlights.json", "highlights");
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(!qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    QVERIFY(fixture.selectWord(page, beyond));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QVERIFY(!fixture.visible("annotationEdit"));
    QVERIFY(fixture.startAnnotation(page, beyond));
    QTRY_VERIFY(fixture.visible("annotationEdit"));
    QVERIFY(!fixture.visible("annotationSave"));
    QVERIFY(page->annotationHandleRect(true).isEmpty()
            && page->annotationHandleRect(false).isEmpty());
    QVERIFY(fixture.press("annotationEdit"));
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"))->isChecked());
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty()
                && !page->annotationHandleRect(false).isEmpty());
    const QPoint grip = page->annotationHandleRect(true).center();
    QVERIFY(fixture.drag(page, grip, grip + first - beyond));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QVERIFY(!page->annotationContains(second - QPoint(0, page->topHeight())));
    QVERIFY(!page->annotationContains(fourth - QPoint(0, page->topHeight())));
    QVERIFY(!fixture.visible("annotationOverlap"));
    QCOMPARE(fixture.stored("highlights.json", "highlights"), highlights);
}
