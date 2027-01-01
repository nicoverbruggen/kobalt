#include "reader_ui.h"
#include "ui/style/widget_theme.h"
#include "app/reader/annotations/annotation_drag.h"
#include "app/reader/annotations/annotation_controller.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/style/metrics.h"
#include "app/reader/views/reading_page.h"
#include "engine/types.h"
#include "hosts/kobo/display/annotation_damage.h"
#include "platform/api/reader_refresh.h"
#include "tests/support/paint_regions.h"
#include "ui/controls/highlights/highlight_palette.h"
#include "ui/style/scale.h"
#include <QApplication>
#include <QTest>
#include <QTouchEvent>
#include <QTransform>
#include <memory>

using namespace kobalt;
using test::PaintRegions;

void ReaderUiTests::annotationPaintPreservesText_data()
{
    variants();
}

void ReaderUiTests::annotationPaintPreservesText()
{
    QFETCH(bool, dark);
    QFETCH(int, ppi);
    const int density = ui::density();

    struct Restore
    {
        int density;

        ~Restore() { ui::setDensity(density); }
    } restore{ density };

    ui::setDensity(ppi);
    ReadingPage page(nullptr, [] { });
    page.resize(500, 600);
    page.show();
    QCoreApplication::processEvents();
    page.image = QImage(500, 500, QImage::Format_RGB32);
    const QRect passage(100, 100, 200, 60);
    kobalt::ui::WidgetTheme::setDark(&page, dark);
    QPalette palette = page.palette();
    palette.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
    palette.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
    page.setPalette(palette);
    page.image.fill(dark ? Qt::black : Qt::white);
    const QPoint interior = passage.center() + QPoint(0, page.topHeight());
    page.image.setPixelColor(passage.center(), dark ? Qt::white : Qt::black);
    page.refreshContent();
    page.annotate({}, {});
    const QImage plain = page.snapshot();
    page.annotate({ passage }, {});
    const QImage draft = page.snapshot();
    QCOMPARE(draft.pixelColor(interior), plain.pixelColor(interior));
    const int y = passage.top() + page.topHeight();
    const int x = passage.center().x();
    const int baseline = passage.bottom() + page.topHeight();
    const QRect outer = passage.translated(0, page.topHeight()).adjusted(-2, -2, 2, 2);
    const QRect inner = passage.translated(0, page.topHeight()).adjusted(2, 2, -2, -2);
    for (int row = 0; row < draft.height(); ++row)
        for (int col = 0; col < draft.width(); ++col)
            if (!outer.contains(col, row) || inner.contains(col, row))
                QCOMPARE(draft.pixelColor(col, row), plain.pixelColor(col, row));
    for (const QPoint &edge :
         { QPoint(x, y), QPoint(x, baseline), QPoint(passage.left(), interior.y()),
           QPoint(passage.right(), interior.y()) })
        QVERIFY(draft.pixelColor(edge) != plain.pixelColor(edge));
    QCoreApplication::processEvents();
    PaintRegions repairs;
    page.installEventFilter(&repairs);
    page.annotate({ passage }, {});
    QCoreApplication::processEvents();
    QCOMPARE(repairs.count, 0);
    const QRect longer = passage.adjusted(0, 0, 40, 0);
    page.annotate({ longer }, {});
    QCoreApplication::processEvents();
    const QImage preview = page.snapshot();
    const QPoint previewExtension(passage.right() + 30, baseline);
    QVERIFY(repairs.count > 0);
    QVERIFY(repairs.painted.contains(previewExtension));
    QVERIFY(preview != draft);
    repairs.painted = {};
    repairs.count = 0;
    page.annotate({ passage }, {});
    QCoreApplication::processEvents();
    QVERIFY(repairs.count > 0);
    QVERIFY(repairs.painted.contains(previewExtension));
    QCOMPARE(page.snapshot(), draft);
    page.annotate({ passage }, {}, { QRect(320, 220, 80, 30) });
    QVERIFY(page.snapshot() != draft);
    page.annotate({ passage }, {});
    QCOMPARE(page.snapshot(), draft);
    page.annotate({}, { passage });
    const QImage saved = page.snapshot();
    const QColor gray = saved.pixelColor(x + 10, y + 10);
    QVERIFY(gray.red() > 0 && gray.red() < 255);
    QCOMPARE(gray.red(), gray.green());
    QCOMPARE(gray.green(), gray.blue());
    QCOMPARE(saved.pixelColor(interior), plain.pixelColor(interior));
    page.setSavedHighlights({ { QVector<QRect>{ passage, passage }, "yellow" } });
    const QImage yellow = page.snapshot();
    QCOMPARE(yellow.pixelColor(interior), plain.pixelColor(interior));
    QVERIFY(yellow.pixelColor(x + 10, y + 10) != gray);
    QVERIFY(platform::pageRefreshContent(&page).containsColour);
    page.setSavedHighlights({ { QVector<QRect>{ passage }, "blue" } });
    const QImage blue = page.snapshot();
    QCOMPARE(blue.pixelColor(interior), plain.pixelColor(interior));
    QVERIFY(blue.pixelColor(x + 10, y + 10) != yellow.pixelColor(x + 10, y + 10));
    page.setSavedHighlights({ { QVector<QRect>{ passage }, "gray", "underline" } });
    const auto underlined = page.snapshot();
    QCOMPARE(underlined.pixelColor(interior), plain.pixelColor(interior));
    QCOMPARE(underlined.pixelColor(x + 10, y + 10), plain.pixelColor(x + 10, y + 10));
    QVERIFY(underlined != plain && underlined != saved);
    page.setSavedHighlights({ { QVector<QRect>{ passage }, "gray", "dotted" } });
    const auto dotted = page.snapshot();
    QCOMPARE(dotted.pixelColor(interior), plain.pixelColor(interior));
    QVERIFY(dotted != plain && dotted != underlined && dotted != saved);
    bool hasInk = false, hasGap = false;
    for (int at = passage.left(); at <= passage.right(); ++at) {
        const QPoint point(at, baseline);
        hasInk |= dotted.pixelColor(point) != plain.pixelColor(point);
        hasGap |= dotted.pixelColor(point) == plain.pixelColor(point);
    }
    QVERIFY(hasInk && hasGap);
    page.setSavedHighlights({ { QVector<QRect>{ passage }, "blue", "underline" } });
    const auto blueUnderline = page.snapshot();
    QVERIFY(blueUnderline != underlined);
    const QColor lineColor = blueUnderline.pixelColor(passage.left() + 10, baseline);
    QVERIFY(lineColor.blue() > lineColor.red());
    page.setSavedHighlights({ { QVector<QRect>{ passage }, "blue", "dotted" } });
    QVERIFY(page.snapshot() != dotted);
    page.setSavedHighlights(
            { { QVector<QRect>{ passage }, "yellow" }, { QVector<QRect>{ passage }, "gray" } });
    QCOMPARE(page.snapshot(), saved);
    QVERIFY(!platform::pageRefreshContent(&page).containsColour);
    QVERIFY(!platform::annotationRefresh(&page).annotationRepairs.isEmpty());
    page.annotate({}, {});
    QCOMPARE(page.snapshot(), plain);
    QVERIFY(platform::annotationRefresh(&page).annotationRegions.isEmpty());
    // A page turn repairs every pending region that the flush paints.
    AnnotationRepair repair;
    const QRegion wholePage(page.rect());
    const auto outgoing = repair.damage(&page, wholePage, true);
    QVERIFY(!outgoing.isEmpty());
    platform::consumeAnnotationRepairs(&page, outgoing);
    QVERIFY(repair.damage(&page, wholePage, true).isEmpty());

    QRegion paletteDamage;
    {
        ui::HighlightPalette colours("yellow", [](QString) { }, &page);
        colours.resize(page.width(), colours.height());
        colours.syncRepairBounds();
        paletteDamage = QRegion(colours.geometry());
        QCOMPARE(platform::annotationRefresh(&page).paletteRegions, paletteDamage);
        platform::consumeAnnotationRepairs(&page, paletteDamage);
        QVERIFY(platform::annotationRefresh(&page).paletteRepairs.isEmpty());
        QCOMPARE(repair.damage(&page, paletteDamage, false), paletteDamage);
    }
    QVERIFY(platform::annotationRefresh(&page).paletteRegions.isEmpty());
    QCOMPARE(repair.damage(&page, paletteDamage, false), paletteDamage);
    platform::consumeAnnotationRepairs(&page, paletteDamage);
    QVERIFY(repair.damage(&page, paletteDamage, false).isEmpty());
}

void ReaderUiTests::annotationHitTargets()
{
    AnnotationGeometry geometry;
    geometry.rectangles = { { 100, 100, 200, 40 } };
    geometry.end = { { 300, 100 }, { 300, 140 }, { 1, 0 }, true };
    AnnotationHandles handles;
    handles.layout(geometry, Qt::RightArrow, QSize(600, 800), true, -1);
    const QPoint dot = handles[1].center;
    const int tapRadius = ui::metrics::selection::handlePressedRadius;
    const int dragRadius = ui::metrics::selection::handleHitRadius;
    QVERIFY(handles.hit(dot + QPoint(tapRadius, 0)).endTap);
    const QPoint press = dot + QPoint(dragRadius, 0);
    const auto hit = handles.hit(press);
    QCOMPARE(hit.boundary, 1);
    QVERIFY(!hit.endTap);
    QCOMPARE(handles.hit(press + QPoint(1, 0)).boundary, -1);
    AnnotationSelectionGesture gesture;
    gesture.press(hit);
    QVERIFY(!gesture.canStartDrag(false, false));
    QVERIFY(gesture.canStartDrag(true, false));
    QCOMPARE(gesture.target(press), handles[1].target);

    AnnotationPageEdges edges;
    edges.columns = 2;
    edges.first.text = edges.last.text = QStringLiteral("word");
    edges.last.rectangles = geometry.rectangles;
    edges.end = geometry.end;
    const int beyond = geometry.rectangles.first().bottom() + ui::px(8) + 1;
    QCOMPARE(annotationDragPageDirection(edges, QPoint(200, beyond), 800), 1);
    QCOMPARE(annotationDragPageDirection(edges, QPoint(600, beyond), 800), 0);

    edges.columns = 1;
    edges.vertical = true;
    edges.first.rectangles = { QRect(500, 100, 40, 200) };
    edges.last.rectangles = { QRect(100, 100, 40, 200) };
    edges.end = { { 100, 300 }, { 140, 300 }, { 0, 1 }, true };
    QCOMPARE(annotationDragPageDirection(edges, QPoint(50, 200), 800), 1);
    QCOMPARE(annotationDragPageDirection(edges, QPoint(200, 200), 800), 0);
}

void ReaderUiTests::annotationDragRelease()
{
    using reader::AnnotationDrag;
    AnnotationDrag drag;
    const QPoint first(10, 20);
    drag.begin(AnnotationDrag::Boundary::None, first);
    drag.requestPending = true;
    drag.point = QPoint(50, 20);
    drag.released = true;
    QVERIFY(!drag.canRequest());
    QVERIFY(drag.finishHit(first) == AnnotationDrag::Next::Request);
    QVERIFY(drag.canRequest());
    drag.requestPending = true;
    QVERIFY(drag.finishHit(drag.point) == AnnotationDrag::Next::Complete);
    QVERIFY(!drag.active());

    drag.begin(AnnotationDrag::Boundary::End, first);
    QVERIFY(!drag.canRequest());
    drag.edges.first.text = QStringLiteral("word");
    QVERIFY(drag.canRequest());
    drag.endBeforeRelease();
    QVERIFY(!drag.canRequest());
    QVERIFY(drag.takeAwaitedRelease());
    QVERIFY(!drag.takeAwaitedRelease());

    for (const int direction : { -1, 1 }) {
        drag.begin(AnnotationDrag::Boundary::End, first);
        drag.edges.first.text = QStringLiteral("word");
        drag.startTurn(direction);
        drag.released = true;
        QVERIFY(!drag.canRequest());
        QVERIFY(drag.queueTurnEdges(1));
        QVERIFY(!drag.queueTurnEdges(1));
        QVERIFY(drag.queueTurnEdges(2));
        QCOMPARE(drag.finishLoadingEdges(), direction);
        drag.endBeforeRelease();
        QVERIFY(!drag.active());
        QVERIFY(!drag.takeAwaitedRelease());

        drag.beginPageAction();
        drag.startTurn(direction);
        QVERIFY(drag.queueTurnEdges(3));
        drag.end();
        QVERIFY(!drag.queueTurnEdges(4));
        QCOMPARE(drag.finishLoadingEdges(), 0);
        QVERIFY(!drag.takeAwaitedRelease());
    }
}

void ReaderUiTests::annotationMenuCallbacks()
{
    AnnotationDraft draft(AnnotationDraft::Queries{}, [] { return true; });
    draft.setViewport("page");
    AnnotationGeometry geometry;
    geometry.rectangles = { QRect(10, 20, 50, 20), QRect(20, 40, 60, 10) };
    QList<QRect> opened;
    geometry.vertical = true;
    const auto show = [&](reader::AnnotationController::SavedLocation location) {
        QVERIFY(location.vertical);
        opened.append(location.bounds);
    };
    int reopens = 0;
    std::function<void(AnnotationGeometry)> afterDestruction;
    {
        reader::AnnotationController::MenuRequests menus(draft, [&] { ++reopens; });
        auto *timer = menus.findChild<QTimer *>();
        QVERIFY(timer && timer->isSingleShot());
        QCOMPARE(timer->interval(), ui::metrics::selection::reopenMilliseconds);
        menus.scheduleReopen();
        QVERIFY(timer->isActive());
        menus.cancelReopen();
        QVERIFY(!timer->isActive());
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(reopens, 0);

        // Replacing an overlay need not change the page or the selection.
        const auto oldMenu = menus.whenLocated(show);
        const auto generation = draft.generation();
        QWidget window;
        window.resize(900, 1200);
        window.show();
        reader::AnnotationController::Overlays overlays;
        reader::OverlayManager manager([&] {
            reader::OverlayManager::Inventory inventory;
            overlays.addSelection(inventory);
            overlays.addNotice(inventory);
            overlays.addPins(inventory, nullptr);
            overlays.addActions(inventory, nullptr);
            return inventory;
        });
        overlays.buildNotice(window);
        overlays.showNotice(true, window.size());
        QVERIFY(manager.popupVisible() && !manager.inputBarrier()
                && !manager.blocksRebuild(window));
        QPointer<ui::ModalOverlay> actions = new ui::ModalOverlay(&window);
        overlays.showActions(*actions, window.rect());
        QVERIFY(manager.inputBarrier() && manager.blocksRebuild(window));
        const auto oldDismiss = actions->dismissed;
        menus.scheduleReopen();
        auto teardown = manager.teardown();
        overlays.detach(menus);
        QVERIFY(!overlays.noticeTimer.isActive());
        QVERIFY(!timer->isActive());
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(reopens, 0);
        teardown.hideAndDisconnect(&window);
        teardown.destroy();
        QVERIFY(!actions && !manager.popupVisible());
        auto *replacement = new ui::ModalOverlay(&window);
        overlays.showActions(*replacement, window.rect());
        oldDismiss();
        QVERIFY(replacement->isVisible() && manager.inputBarrier());
        overlays.closeActions();
        QVERIFY(!manager.inputBarrier());
        QCOMPARE(draft.generation(), generation);
        oldMenu(geometry);
        QVERIFY(opened.isEmpty());

        const auto nextMenu = menus.whenLocated(show);
        nextMenu(geometry);
        QCOMPARE(opened, QList<QRect>({ QRect(10, 20, 70, 30) }));
        const auto oldPage = menus.whenLocated(show);
        draft.setViewport("next");
        oldPage(geometry);
        QCOMPARE(opened.size(), 1);
        menus.scheduleReopen();
        QVERIFY(timer->isActive());
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(reopens, 1);
        // A new viewport can replace the selected text before the delayed menu fires.
        menus.scheduleReopen();
        draft.setViewport("replacement");
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QCOMPARE(reopens, 1);
        afterDestruction = menus.whenLocated(show);
    }
    afterDestruction(geometry);
    QCOMPARE(opened.size(), 1);
}

void ReaderUiTests::annotationHandlesDragAndCancel()
{
    ReadingPage page(nullptr, [] { });
    page.resize(600, 800);
    page.show();
    page.image = QImage(600, 700, QImage::Format_RGB32);
    page.image.fill(Qt::white);
    page.refreshContent();
    page.setAnnotationInputEnabled(true);
    AnnotationGeometry geometry;
    geometry.rectangles = { { 100, 100, 200, 40 } };
    geometry.start = { { 100, 100 }, { 100, 140 }, { -1, 0 }, true };
    geometry.end = { { 300, 100 }, { 300, 140 }, { 1, 0 }, true };
    page.annotate(geometry.rectangles, {});
    page.setAnnotationHandles(geometry);
    const auto first = page.annotationHandleRect(true), last = page.annotationHandleRect(false);
    QVERIFY(!first.isEmpty() && !last.isEmpty());
    QCOMPARE(first.center(), geometry.start.first + QPoint(0, page.topHeight() - ui::px(6)));
    QCOMPARE(last.center(), geometry.end.last + QPoint(0, page.topHeight() + ui::px(6)));
    int boundary = -2, taps = 0, swipes = 0, finishes = 0;
    bool cancelled = false;
    QPoint moved;
    page.tapped = [&](QPoint) { ++taps; };
    page.swiped = [&](int) { ++swipes; };
    page.annotationDragStarted = [&](QPoint, int value) {
        boundary = value;
        return true;
    };
    page.annotationDragMoved = [&](QPoint point) { moved = point; };
    page.annotationDragFinished = [&](ReadingPage::DragEnd reason) {
        cancelled = reason != ReadingPage::DragEnd::Released;
        ++finishes;
    };
    QTest::mousePress(&page, Qt::LeftButton, Qt::NoModifier, first.center());
    QCOMPARE(boundary, -2);
    QTest::mouseMove(&page, first.center() + QPoint(150, 80));
    QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, first.center() + QPoint(150, 80));
    QCOMPARE(boundary, 0);
    QCOMPARE(finishes, 1);
    QVERIFY(!cancelled);
    QVERIFY(!moved.isNull());
    QCOMPARE(taps, 0);
    QCOMPARE(swipes, 0);
    QTest::mousePress(&page, Qt::LeftButton, Qt::NoModifier, last.center());
    QCOMPARE(boundary, 0);
    QTest::mouseMove(&page, last.center() + QPoint(80, 40));
    QCOMPARE(boundary, 1);
    page.cancelHold();
    QCOMPARE(finishes, 2);
    QVERIFY(cancelled);
    QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, last.center());
    QCOMPARE(finishes, 2);
    QTest::mousePress(&page, Qt::LeftButton, Qt::NoModifier, first.center());
    page.cancelHold();
    QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, first.center() + QPoint(150, 80));
    QCOMPARE(boundary, 1);
    QCOMPARE(finishes, 2);
    QCOMPARE(taps, 0);
    QVERIFY(QTest::qWaitForWindowExposed(&page));
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    auto touch = QTest::touchEvent(&page, device.get(), false);
    touch.press(0, last.center(), &page).commit();
    QCOMPARE(boundary, 1);
    touch.move(0, last.center() + QPoint(80, 40), &page).commit();
    touch.release(0, last.center() + QPoint(80, 40), &page).commit();
    QCOMPARE(finishes, 3);
    QVERIFY(!cancelled);
    QCOMPARE(taps + swipes, 0);
    touch.press(0, first.center(), &page).commit();
    touch.move(0, first.center() + QPoint(80, 40), &page).commit();
    QCOMPARE(boundary, 0);
    QTouchEvent cancel(QEvent::TouchCancel, device.get());
    QApplication::sendEvent(&page, &cancel);
    QCOMPARE(finishes, 4);
    QVERIFY(cancelled);
    touch.release(0, first.center(), &page).commit();
    QCOMPARE(finishes, 4);
    const int previousFinishes = finishes;
    QTest::mouseClick(
            &page, Qt::LeftButton, Qt::NoModifier,
            QPoint(geometry.rectangles.last().right() - 2, geometry.rectangles.last().bottom() - 2)
                    + QPoint(0, page.topHeight()));
    QCOMPARE(taps, 1);
    QCOMPARE(finishes, previousFinishes);
    geometry.start.visible = false;
    page.setAnnotationHandles(geometry);
    QVERIFY(page.annotationHandleRect(true).isEmpty());
    QVERIFY(!page.annotationHandleRect(false).isEmpty());
    page.annotate({}, {});
    QVERIFY(page.annotationHandleRect(false).isEmpty());
    // A normal text swipe keeps page navigation; only a hold arms selection.
    const QPoint textPoint(380, 400);
    boundary = -2;
    const int previousSwipes = swipes;
    QTest::mousePress(&page, Qt::LeftButton, Qt::NoModifier, textPoint);
    QTest::mouseMove(&page, textPoint - QPoint(180, 0));
    QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, textPoint - QPoint(180, 0));
    QCOMPARE(swipes, previousSwipes + 1);
    QCOMPARE(boundary, -2);
    const int beforeHold = finishes;
    QTest::mousePress(&page, Qt::LeftButton, Qt::NoModifier, textPoint);
    QTRY_COMPARE(boundary, -1);
    QTest::mouseMove(&page, textPoint - QPoint(180, 0));
    QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, textPoint - QPoint(180, 0));
    QCOMPARE(finishes, beforeHold + 1);
    QCOMPARE(swipes, previousSwipes + 1);
    QVERIFY(!cancelled);
    boundary = -2;
    touch.press(0, textPoint, &page).commit();
    QTRY_COMPARE(boundary, -1);
    touch.move(0, textPoint + QPoint(80, 0), &page).commit();
    touch.release(0, textPoint + QPoint(80, 0), &page).commit();
    QCOMPARE(finishes, beforeHold + 2);
    QCOMPARE(swipes, previousSwipes + 1);
    page.setAnnotationInputEnabled(false);
    page.setAnnotationHandles(geometry);
    QVERIFY(page.annotationHandleRect(false).isEmpty());
}

void ReaderUiTests::annotationContourKeepsParagraphGaps()
{
    const QVector<QRect> lines{ QRect(100, 100, 200, 30), QRect(100, 138, 180, 30),
                                QRect(100, 210, 200, 30) };
    const auto contour = ReadingPage::annotationContour(lines);
    QVERIFY(contour.contains(QPoint(160, 133)));
    QVERIFY(!contour.contains(QPoint(160, 188)));
    QVERIFY(!contour.contains(QPoint(90, 133)));
    QVERIFY(contour.contains(QPoint(160, 220)));
    QVector<QRect> vertical;
    for (const auto &line : lines) {
        vertical.append(QRect(line.y(), line.x(), line.height(), line.width()));
    }
    const auto verticalContour = ReadingPage::annotationContour(vertical, true);
    QVERIFY(verticalContour.contains(QPoint(133, 160)));
    QVERIFY(!verticalContour.contains(QPoint(188, 160)));
    const auto shortVertical = ReadingPage::annotationContour({ QRect(483, 24, 69, 46) }, true);
    QCOMPARE(shortVertical.boundingRect(), QRect(483, 24, 69, 46));
    const auto transposedHorizontal =
            ReadingPage::annotationContour({ QRect(24, 483, 46, 69) }, false);
    QCOMPARE(shortVertical, QTransform(0, 1, 1, 0, 0, 0).map(transposedHorizontal));
    // A temporary candidate is separate from the draft and must not join it.
    ReadingPage page(nullptr, [] { });
    page.annotate({ lines.first() }, {}, { lines[1] });
    QVERIFY(page.annotationContains(QPoint(160, 115)));
    QVERIFY(!page.annotationContains(QPoint(160, 133)));
    QVERIFY(!page.annotationContains(QPoint(160, 150)));
}
