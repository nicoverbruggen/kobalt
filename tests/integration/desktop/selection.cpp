#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks word lookup with adjustment handles, then entering annotation mode and saving the range, for one density and theme.
void DesktopTests::wordSelection_data()
{
    annotationSelection_data();
}

void DesktopTests::wordSelection()
{
    QFETCH(bool, dark);
    QFETCH(int, resolution);
    Fixture fixture(dark);
    auto *picker = fixture.window.findChild<QComboBox *>("desktopResolutionPicker");
    picker->setCurrentIndex(picker->findData(resolution));
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    auto *toggle = qobject_cast<QAbstractButton *>(fixture.widget("readingMenuAnnotate"));
    const auto points = fixture.wordPoints(4);
    QCOMPARE(points.size(), 4);
    const auto first = points[0], later = points[3];
    QVERIFY(first.x() >= 0 && later.x() >= 0);
    const auto position = fixture.state().value("position");
    // Release before the word lookup can finish. A page button must cancel
    // the old request even though highlight mode is off.
    {
        auto *reader = fixture.window.readerWindow();
        const auto gate = holdEngine();
        auto release = qScopeGuard([gate] { gate->release.release(); });
        QTRY_VERIFY(gate->entered.load());
        QVERIFY(fixture.selectWord(page, first));
        QVERIFY(reader->automation().inspect().value("annotation_dragging").toBool());
        test::skipPageTurnWindow();
        reader->pageButton(1);
        QVERIFY(reader->automation().inspect().value("busy").toBool());
        QVERIFY(!reader->automation().inspect().value("annotation_dragging").toBool());
    }
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!fixture.visible("dictionary"));
    QVERIFY(fixture.turnPage(-1));
    QTRY_COMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.selectWord(page, first));
    QTRY_VERIFY(fixture.visible("dictionary"));
    auto *headword = qobject_cast<QLabel *>(fixture.widget("dictionaryWord"));
    QVERIFY(headword);
    const auto word = headword->text();
    QCOMPARE(word.split(' ', Qt::SkipEmptyParts).size(), 1);
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty()
                && !page->annotationHandleRect(false).isEmpty());
    QVERIFY(!page->annotationHandleHitRegion().isEmpty());
    QVERIFY(!toggle->isChecked());
    // Moving a held lookup across other words or past a page edge must
    // retain its original word and consume the whole gesture.
    for (const auto destination : { later, QPoint(10, page->height() / 2),
                                    QPoint(page->width() / 2, page->height() - 10) }) {
        QVERIFY(fixture.click(page, first));
        QTRY_VERIFY(fixture.visible("annotationCancel"));
        QVERIFY(fixture.press("annotationCancel"));
        QVERIFY(fixture.drag(page, first, destination, true));
        QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
        QTRY_VERIFY(fixture.visible("dictionary"));
        QCOMPARE(headword->text(), word);
        QVERIFY(page->annotationContains(first - QPoint(0, page->topHeight())));
        QVERIFY(!page->annotationContains(later - QPoint(0, page->topHeight())));
        QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty()
                    && !page->annotationHandleRect(false).isEmpty());
        QVERIFY(!page->annotationHandleHitRegion().isEmpty());
        QCOMPARE(fixture.state().value("position"), position);
        QVERIFY(!toggle->isChecked());
    }
    // Lookup handles adjust a phrase without enabling annotations or turning pages.
    const auto second = fixture.wordPoint(1);
    QVERIFY(second.x() >= 0);
    const auto top = QPoint(0, page->topHeight());
    const auto expectedPhrase = [&](QPoint start) {
        return fixture.coordinateQuery(book, QString(), [start, later, top](EngineDocument &model) {
            return model
                    .annotationRange(model.wordAt(start - top).start, model.wordAt(later - top).end)
                    .text.simplified();
        });
    };
    const auto expanded = expectedPhrase(first), shortened = expectedPhrase(second);
    QVERIFY(!shortened.isEmpty() && expanded != shortened && expanded.endsWith(shortened));
    auto *dictionary = fixture.widget("dictionary");
    const auto definitionFor = strings::get("dictionary_panel.definition_for");
    // Expansion requires crossing the last word's far edge.
    const auto endGrip = page->annotationHandleRect(false).center();
    QVERIFY(fixture.drag(page, endGrip,
                         endGrip + fixture.selectionHandleTarget(later, false)
                                 - fixture.selectionHandleTarget(first, false)
                                 + QPoint(ui::px(8), 0)));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QTRY_VERIFY(fixture.visible("dictionary"));
    QTRY_COMPARE(dictionary->accessibleName(), definitionFor.arg(expanded));
    const auto startGrip = page->annotationHandleRect(true).center();
    QVERIFY(fixture.drag(page, startGrip,
                         startGrip + second - fixture.selectionHandleTarget(first, true)));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QTRY_VERIFY(fixture.visible("dictionary"));
    QTRY_COMPARE(dictionary->accessibleName(), definitionFor.arg(shortened));
    QVERIFY(!toggle->isChecked());
    QCOMPARE(fixture.stored("highlights.json", "highlights").size(), 0);
    QCOMPARE(fixture.state().value("position"), position);
    // A lookup grip stays on this page even when dragged past its edge.
    const auto edgeGrip = page->annotationHandleRect(false).center();
    QVERIFY(fixture.drag(page, edgeGrip, QPoint(page->width() / 2, page->height() - 2)));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QTRY_VERIFY(fixture.visible("dictionary"));
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(page->annotationHandleRect(true).isEmpty()
                && page->annotationHandleRect(false).isEmpty());
    QVERIFY(!page->annotationContains(first - QPoint(0, page->topHeight())));
    QVERIFY(!toggle->isChecked());
    QCOMPARE(fixture.stored("highlights.json", "highlights").size(), 0);
    QVERIFY(fixture.selectWord(page, first));
    QTRY_VERIFY(fixture.visible("dictionary"));
    // A grip can reach the last word before the finger lifts. Turning
    // while it is still down must discard the previous page's release.
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    const auto heldGrip = page->annotationHandleRect(false).center();
    const auto heldExit = QPoint(page->width() / 2, page->height() - 2);
    QVERIFY(fixture.holdDrag(page, heldGrip, heldExit, [&] {
        return QTest::qWaitFor(
                       [&] {
                           return !fixture.state().value("annotation_dragging").toBool()
                                   && !page->annotationHandleRect(false).isEmpty()
                                   && page->annotationHandleRect(false).center() != heldGrip;
                       },
                       5000)
                && fixture.turnPage(1);
    }));
    QVERIFY(fixture.wordPoint(1).x() >= 0);
    QVERIFY(!fixture.visible("dictionary"));
    QVERIFY(fixture.turnPage(-1));
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.selectWord(page, first));
    QTRY_VERIFY(fixture.visible("dictionary"));
    // Cancelling a grip must not schedule a lookup that reopens a dismissed sheet.
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    auto *reader = fixture.window.readerWindow();
    const auto grip = page->annotationHandleRect(false).center();
    const auto at = canvas->mapFromScene(page->mapTo(reader, grip));
    const auto moved = at + QPoint(30, 0);
    QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, at);
    QTest::mouseMove(canvas->viewport(), moved);
    QTRY_VERIFY(fixture.state().value("annotation_dragging").toBool());
    reader->cancelPageGesture();
    QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, moved);
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    // The geometry query waits behind any earlier lookup work on the engine worker.
    QVERIFY(fixture.wordPoint(1).x() >= 0);
    QVERIFY(!fixture.visible("dictionary"));
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(!toggle->isChecked());
    QVERIFY(fixture.click(page, first));
    QTRY_VERIFY(fixture.visible("selectionLookup"));
    QVERIFY(fixture.press("selectionLookup"));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QVERIFY(fixture.click(page, first));
    QVERIFY(!fixture.visible("selectionAnnotate"));
    QVERIFY(!fixture.visible("annotationStyles"));
    for (const auto *name : { "selectionLookup", "annotationCancel" }) {
        auto *button = qobject_cast<QAbstractButton *>(fixture.widget(name));
        QVERIFY(button);
        QCOMPARE(ui::elideInterfaceText(button->text(), button->font(),
                                        button->width() - 2 * ui::px(16)),
                 button->text());
    }
    QVERIFY(fixture.startAnnotation(page, first));
    QTRY_VERIFY(fixture.visible("annotationStyle_shaded"));
    QVERIFY(toggle->isChecked());
    QTRY_VERIFY(!page->annotationHandleRect(false).isEmpty());
    const auto end = page->annotationHandleRect(false).center();
    QVERIFY(fixture.drag(page, end, end + later - first));
    QTRY_VERIFY(!fixture.state().value("annotation_dragging").toBool());
    QTRY_VERIFY(page->annotationHandleRect(false).center() != end);
    QVERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(fixture.click(page, first));
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    QVERIFY(fixture.stored("highlights.json", "highlights")
                    .first()
                    .toObject()
                    .value("text")
                    .toString()
                    .split(' ')
                    .size()
            >= 3);
    QVERIFY(page->annotationHandleRect(true).isEmpty());
    QVERIFY(toggle->isChecked());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    QVERIFY(!toggle->isChecked());
    QVERIFY(!fixture.visible("readingMenuControlsTop"));
    const auto next = fixture.wordPoint(12);
    QVERIFY(next.x() >= 0);
    QVERIFY(fixture.selectWord(page, next));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QCOMPARE(headword->text().split(' ', Qt::SkipEmptyParts).size(), 1);
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty()
                && !page->annotationHandleRect(false).isEmpty());
    QVERIFY(!toggle->isChecked());
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!page->annotationContains(next - QPoint(0, page->topHeight())));
    QVERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(!toggle->isChecked());
}

void DesktopTests::lookupEndsWithItsPage_data()
{
    QTest::addColumn<bool>("sleep");
    QTest::newRow("sleep") << true;
    QTest::newRow("rotation") << false;
}

// Sleep and a rotation close a lookup together with its selected word.
void DesktopTests::lookupEndsWithItsPage()
{
    QFETCH(bool, sleep);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto word = fixture.wordPoint(0);
    QVERIFY(word.x() >= 0);
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    auto *reader = fixture.window.readerWindow();
    if (sleep) {
        reader->sleepReader();
        reader->sleepViewReady();
        reader->wakeReader();
    } else {
        fixture.window.findChild<QAction *>("desktopRotateDevice")->trigger();
    }
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(!fixture.visible("dictionary"));
    QVERIFY(page->annotationHandleRect(true).isEmpty());
    QVERIFY(page->annotationHandleHitRegion().isEmpty());
}

void DesktopTests::dictionaryMenuTap_data()
{
    QTest::addColumn<bool>("definition");
    QTest::newRow("word") << false;
    QTest::newRow("definition") << true;
}

// Checks that a tap that opens the menu cancels a lookup that still waits for its word or definition.
void DesktopTests::dictionaryMenuTap()
{
    QFETCH(bool, definition);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto word = fixture.wordPoint(0);
    QVERIFY(word.x() >= 0);
    if (definition) {
        QVERIFY(fixture.selectWord(page, word));
        QTRY_VERIFY(fixture.visible("dictionary"));
        QVERIFY(fixture.click(page, word));
        QTRY_VERIFY(fixture.visible("selectionLookup"));
    }
    {
        const auto gate = holdEngine();
        auto release = qScopeGuard([gate] { gate->release.release(); });
        QTRY_VERIFY(gate->entered.load());
        if (definition)
            QVERIFY(fixture.press("selectionLookup"));
        else
            QVERIFY(fixture.selectWord(page, word));
        QVERIFY(!fixture.visible("dictionary"));
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.visible("readingMenuControlsTop"));
        const auto state = fixture.window.readerWindow()->automation().inspect();
        QVERIFY(!state.value("annotation_dragging").toBool());
    }
    // This query waits behind the cancelled lookup on the engine worker.
    QVERIFY(fixture.wordPoint(1).x() >= 0);
    QCoreApplication::processEvents();
    QVERIFY(!fixture.visible("dictionary"));
    QVERIFY(fixture.visible("readingMenuControlsTop"));
    QVERIFY(page->annotationHandleRect(true).isEmpty());
    QVERIFY(!page->annotationContains(word - QPoint(0, page->topHeight())));
    // The next lookup works as usual.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(fixture.visible("dictionary"));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
}
