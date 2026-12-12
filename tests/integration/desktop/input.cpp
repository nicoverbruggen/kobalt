#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks the touch pointer over the reader: transparent corners, centered hotspot, hover and press opacity, Leave and Fill window.
void DesktopTests::touchCursor()
{
    Fixture fixture(false);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    QVERIFY(canvas);

    // Observe delivery rather than waiting for an operating-system tooltip timer.
    class TooltipProbe : public QWidget
    {
    public:
        using QWidget::QWidget;
        int deliveries = 0;

        bool event(QEvent *event) override
        {
            if (event->type() == QEvent::ToolTip) {
                ++deliveries;
                return true;
            }
            return QWidget::event(event);
        }
    };

    auto *screens = fixture.window.findChild<QComboBox *>("desktopScreenPicker");
    auto *start = fixture.window.findChild<standalone::StartScreen *>();
    QVERIFY(screens && start);
    TooltipProbe readerProbe(fixture.window.readerWindow());
    TooltipProbe libraryProbe(start);
    TooltipProbe toolbarProbe(screens);
    TooltipProbe unrelatedProbe;
    for (int preset : { 0, 1, 2, 3, 0 }) {
        screens->setCurrentIndex(preset);
        for (auto *probe : { &readerProbe, &libraryProbe, &toolbarProbe, &unrelatedProbe }) {
            const int before = probe->deliveries;
            QEvent tooltip(QEvent::ToolTip);
            QApplication::sendEvent(probe, &tooltip);
            QCOMPARE(probe->deliveries, before + int(preset == 0 || probe == &unrelatedProbe));
        }
    }
    screens->setCurrentIndex(1);
    const QPoint point = canvas->viewport()->rect().center();
    QMouseEvent hoverEvent(QEvent::MouseMove, point, canvas->viewport()->mapToGlobal(point),
                           Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas->viewport(), &hoverEvent);
    QVERIFY(QApplication::overrideCursor());
    const auto hover = QApplication::overrideCursor()->pixmap().toImage();
    QVERIFY(!hover.isNull());
    QCOMPARE(QApplication::overrideCursor()->hotSpot(), QPoint(14, 14));
    QCOMPARE(hover.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(hover.pixelColor(hover.width() / 2, hover.height() / 2).alpha(), 128);
    QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    const auto pressed = QApplication::overrideCursor()->pixmap().toImage();
    QVERIFY(pressed.pixelColor(pressed.width() / 2, pressed.height() / 2).alpha()
            > hover.pixelColor(hover.width() / 2, hover.height() / 2).alpha());
    QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QCOMPARE(QApplication::overrideCursor()->pixmap().toImage(), hover);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(&fixture.window, &leave);
    QVERIFY(!QApplication::overrideCursor());
    screens->setCurrentIndex(0);
    QTest::mouseMove(canvas->viewport(), point + QPoint(1, 0));
    QVERIFY(!QApplication::overrideCursor());
}

void DesktopTests::touchCursorOutsideReader()
{
    // E-reader presets use the touch pointer across the stage, including
    // the space around the device. The toolbar and the status bar keep
    // the normal pointer.
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<standalone::StartScreen *>();
    auto *picker = fixture.window.findChild<QComboBox *>("desktopScreenPicker");
    auto *statusBar = fixture.window.findChild<QStatusBar *>("desktopStatusBar");
    auto *stage = fixture.window.findChild<QScrollArea *>("desktopStageScroller")->viewport();
    QVERIFY(start && picker && statusBar && stage);
    const auto hover = [](QWidget *target) {
        const QPoint point = target->rect().center();
        QMouseEvent move(QEvent::MouseMove, point, target->mapToGlobal(point), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(target, &move);
    };
    // A point on the paper beside the device.
    const auto hoverPaper = [stage] {
        const QPoint point(4, stage->height() / 2);
        QMouseEvent move(QEvent::MouseMove, point, stage->mapToGlobal(point), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(stage, &move);
    };
    const auto touchPointer = [] {
        const auto *cursor = QApplication::overrideCursor();
        return cursor && !cursor->pixmap().isNull() && cursor->hotSpot() == QPoint(14, 14);
    };
    hover(start);
    QVERIFY(touchPointer());
    hover(picker);
    QVERIFY(!touchPointer());
    hoverPaper();
    QVERIFY(touchPointer());
    hover(statusBar);
    QVERIFY(!touchPointer());
    start->showLibrary();
    auto *library = start->libraryCanvas();
    QTRY_VERIFY(library->isVisible());
    hover(library->viewport());
    QVERIFY(touchPointer());
    hover(picker);
    QVERIFY(!touchPointer());
    hover(&fixture.window);
    QVERIFY(touchPointer());
    // The seven-inch preset follows the same rule.
    picker->setCurrentIndex(2);
    hoverPaper();
    QVERIFY(touchPointer());
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(&fixture.window, &leave);
    QVERIFY(!touchPointer());
    hoverPaper();
    QVERIFY(touchPointer());
    QEvent deactivate(QEvent::WindowDeactivate);
    QApplication::sendEvent(&fixture.window, &deactivate);
    QVERIFY(!touchPointer());
    // Fill window keeps the normal pointer.
    picker->setCurrentIndex(0);
    hover(library->viewport());
    QVERIFY(!touchPointer());
}
