#include "suite.h"

#include "fixture.h"
#include <memory>

using namespace desktop_tests;

void DesktopTests::annotationTwoFingerTapConsumesWholeSequence()
{
    ReadingPage page(nullptr, [] { });
    page.resize(600, 900);
    page.show();
    QVERIFY(QTest::qWaitForWindowExposed(&page));
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    auto touch = QTest::touchEvent(&page, device.get(), false);
    const QPoint first(240, 420), second(340, 470);
    int requests = 0, taps = 0, holds = 0, swipes = 0, lightChanges = 0;
    page.annotationRequested = [&] { ++requests; };
    page.tapped = [&](QPoint) { ++taps; };
    page.held = [&](QPoint) { ++holds; };
    page.swiped = [&](int) { ++swipes; };
    page.lightChanged = [&](double) { ++lightChanges; };
    auto releaseBoth = [&] {
        touch.release(0, first, &page).release(1, second, &page).commit();
        QCoreApplication::processEvents();
    };
    touch.press(0, first, &page).press(1, second, &page).commit();
    releaseBoth();
    QCOMPARE(requests, 1);
    QCOMPARE(taps + holds + swipes + lightChanges, 0);
    // Releasing one finger must not turn the remaining finger into a tap.
    touch.press(0, first, &page).commit();
    touch.move(0, first + QPoint(1, 0), &page).commit();
    touch.stationary(0).press(1, second, &page).commit();
    touch.release(1, second, &page).stationary(0).commit();
    touch.release(0, first, &page).commit();
    QCOMPARE(requests, 2);
    QCOMPARE(taps + holds + swipes + lightChanges, 0);
    // A failed two-finger swipe is consumed, including its last release.
    touch.press(0, first, &page).press(1, second, &page).commit();
    touch.move(0, first + QPoint(180, 0), &page).stationary(1).commit();
    releaseBoth();
    QCOMPARE(requests, 2);
    QCOMPARE(taps + holds + swipes + lightChanges, 0);
    // Three contacts and late second contacts never become shortcuts.
    touch.press(0, first, &page).press(1, second, &page).press(2, QPoint(300, 430), &page).commit();
    touch.release(0, first, &page)
            .release(1, second, &page)
            .release(2, QPoint(300, 430), &page)
            .commit();
    touch.press(0, first, &page).commit();
    QTest::qWait(170);
    touch.stationary(0).press(1, second, &page).commit();
    releaseBoth();
    QCOMPARE(requests, 2);
    QCOMPARE(taps + holds + swipes + lightChanges, 0);
    touch.press(0, first, &page).press(1, second, &page).commit();
    QTest::qWait(370);
    releaseBoth();
    QCOMPARE(requests, 2);
    QCOMPARE(taps + holds + swipes + lightChanges, 0);
    touch.press(0, QPoint(60, 420), &page).press(1, second, &page).commit();
    touch.release(0, QPoint(60, 420), &page).release(1, second, &page).commit();
    touch.press(0, first, &page).press(1, second, &page).commit();
    QTouchEvent cancelled(QEvent::TouchCancel, device.get());
    QApplication::sendEvent(&page, &cancelled);
    releaseBoth();
    QCOMPARE(requests, 2);
    QCOMPARE(taps + holds + swipes + lightChanges, 0);
    // Single-finger reading remains available after failed gestures.
    touch.press(0, first, &page).commit();
    touch.release(0, first, &page).commit();
    QCOMPARE(taps, 1);
    QCOMPARE(holds + swipes + lightChanges, 0);
}

void DesktopTests::annotationRightClickRejectsChords()
{
    ReadingPage page(nullptr, [] { });
    page.rightClickAnnotations = true;
    page.resize(600, 900);
    page.show();
    QVERIFY(QTest::qWaitForWindowExposed(&page));
    int requests = 0;
    page.annotationRequested = [&] { ++requests; };
    const QPoint point(300, 450);
    QTest::mouseRelease(&page, Qt::RightButton, Qt::NoModifier, point);
    QCOMPARE(requests, 0);
    QTest::mousePress(&page, Qt::RightButton, Qt::NoModifier, point);
    QTest::mousePress(&page, Qt::LeftButton, Qt::NoModifier, point);
    QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, point);
    QTest::mouseRelease(&page, Qt::RightButton, Qt::NoModifier, point);
    QCOMPARE(requests, 0);
    QTest::mousePress(&page, Qt::RightButton, Qt::NoModifier, point);
    QTest::mouseRelease(&page, Qt::LeftButton, Qt::NoModifier, point);
    QTest::mouseRelease(&page, Qt::RightButton, Qt::NoModifier, point);
    QCOMPARE(requests, 0);
    QTest::mouseClick(&page, Qt::RightButton, Qt::NoModifier, point);
    QCOMPARE(requests, 1);
    page.rightClickAnnotations = false;
    QTest::mouseClick(&page, Qt::RightButton, Qt::NoModifier, point);
    QCOMPARE(requests, 1);
}
