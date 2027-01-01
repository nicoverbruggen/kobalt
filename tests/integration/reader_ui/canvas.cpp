#include "reader_ui.h"
#include "ui/style/widget_theme.h"
#include "input_helpers.h"
#include "ui/controls/buttons/button.h"
#include "ui/controls/sliders/setting_slider.h"
#include "ui/dialogs/notice_modal.h"
#include <QApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QTouchEvent>
#include <memory>

using namespace kobalt;
using test::Canvas;

namespace {
class DeleteOnTouchCancel final : public QPushButton
{
public:
    using QPushButton::QPushButton;

    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::TouchCancel) {
            delete this;
            return true;
        }
        return QPushButton::event(event);
    }
};
} // namespace

void ReaderUiTests::canvasPreservesTouchTime()
{
    class StampWidget final : public QWidget
    {
    public:
        ulong pressed = 0, released = 0;

        void mousePressEvent(QMouseEvent *event) override { pressed = event->timestamp(); }

        void mouseReleaseEvent(QMouseEvent *event) override { released = event->timestamp(); }
    };

    shell::WidgetCanvas canvas(nullptr);
    auto *widget = new StampWidget;
    canvas.setContent(widget);
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    for (const auto type : { QEvent::TouchBegin, QEvent::TouchEnd }) {
        QTouchEvent event(type, device.get(), Qt::NoModifier,
                          { QEventPoint(0,
                                        type == QEvent::TouchBegin ? QEventPoint::Pressed
                                                                   : QEventPoint::Released,
                                        QPointF(), QPointF()) });
        event.setTimestamp(type == QEvent::TouchBegin ? 1000 : 2000);
        QApplication::sendEvent(canvas.viewport(), &event);
    }
    QCOMPARE(widget->pressed, ulong(1000));
    QCOMPARE(widget->released, ulong(2000));
}

void ReaderUiTests::cancelledCanvasTouchRestoresSlider_data()
{
    QTest::addColumn<bool>("secondFinger");
    QTest::newRow("touch-cancel") << false;
    QTest::newRow("second-finger") << true;
}

void ReaderUiTests::cancelledCanvasTouchRestoresSlider()
{
    QFETCH(bool, secondFinger);
    shell::WidgetCanvas canvas(nullptr);
    canvas.resize(400, 300);
    auto *host = new QWidget;
    auto *slider = new ui::SettingSlider(host, 0, 100);
    slider->setGeometry(0, 0, 350, 100);
    slider->setValue(25);
    int commits = 0;
    slider->committed = [&](int) { ++commits; };
    canvas.setContent(host);
    canvas.fitContent();
    canvas.show();
    host->show();
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    QTouchEvent begin(QEvent::TouchBegin, device.get(), Qt::NoModifier,
                      { QEventPoint(0, QEventPoint::Pressed, QPointF(), QPointF()) });
    QApplication::sendEvent(canvas.viewport(), &begin);
    QCOMPARE(slider->value(), 0);
    QTouchEvent cancelled(
            secondFinger ? QEvent::TouchUpdate : QEvent::TouchCancel, device.get(), Qt::NoModifier,
            secondFinger ? QList<QEventPoint>{ QEventPoint(0, QEventPoint::Stationary, QPointF(),
                                                           QPointF()),
                                               QEventPoint(1, QEventPoint::Pressed, QPointF(10, 10),
                                                           QPointF(10, 10)) }
                         : QList<QEventPoint>{});
    QApplication::sendEvent(canvas.viewport(), &cancelled);
    QCOMPARE(slider->value(), 25);
    QCOMPARE(commits, 0);
    QMouseEvent move(QEvent::MouseMove, QPointF(300, 50), QPointF(300, 50), Qt::NoButton,
                     Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(slider, &move);
    QCOMPARE(slider->value(), 25);
}

void ReaderUiTests::canvasCancellationCanDeleteTarget()
{
    shell::WidgetCanvas canvas(nullptr);
    canvas.resize(400, 300);
    auto *host = new QWidget;
    QPointer<DeleteOnTouchCancel> button = new DeleteOnTouchCancel(host);
    button->setGeometry(0, 0, 350, 100);
    canvas.setContent(host);
    canvas.fitContent();
    canvas.show();
    host->show();
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    QTouchEvent begin(QEvent::TouchBegin, device.get(), Qt::NoModifier,
                      { QEventPoint(0, QEventPoint::Pressed, QPointF(), QPointF()) });
    QApplication::sendEvent(canvas.viewport(), &begin);
    QVERIFY(button->isDown());
    QTouchEvent cancel(QEvent::TouchCancel, device.get());
    QApplication::sendEvent(canvas.viewport(), &cancel);
    QVERIFY(button.isNull());
    QApplication::sendEvent(canvas.viewport(), &cancel);
}

void ReaderUiTests::canvasCancellationKeepsReentrantGesture()
{
    shell::WidgetCanvas canvas(nullptr);
    canvas.resize(400, 300);
    auto *host = new QWidget;
    auto *first = new QPushButton(host);
    first->setGeometry(0, 0, 180, 100);
    auto *second = new QPushButton(host);
    second->setGeometry(200, 0, 180, 100);
    QSignalSpy firstClicks(first, &QPushButton::clicked),
            secondClicks(second, &QPushButton::clicked);
    canvas.setContent(host);
    canvas.fitContent();
    canvas.show();
    host->show();
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    const auto send = [&](QEvent::Type type, QPointF position) {
        QTouchEvent event(type, device.get(), Qt::NoModifier,
                          { QEventPoint(0,
                                        type == QEvent::TouchBegin ? QEventPoint::Pressed
                                                                   : QEventPoint::Released,
                                        position, position) });
        QApplication::sendEvent(canvas.viewport(), &event);
    };
    send(QEvent::TouchBegin, QPointF(50, 50));
    QVERIFY(first->isDown());
    // Cancellation callbacks may begin the next gesture before cancel returns.
    bool firstWasReleased = false;
    canvas.cancelGesture = [&] {
        firstWasReleased = !first->isDown();
        first->move(200, 0);
        second->move(0, 0);
        send(QEvent::TouchBegin, QPointF());
    };
    QTouchEvent cancel(QEvent::TouchCancel, device.get());
    QApplication::sendEvent(canvas.viewport(), &cancel);
    QVERIFY(firstWasReleased);
    QVERIFY(second->isDown());
    send(QEvent::TouchEnd, QPointF());
    QCOMPARE(firstClicks.count(), 0);
    QCOMPARE(secondClicks.count(), 1);
    QVERIFY(!second->isDown());
}

void ReaderUiTests::canvasReleaseCanDeleteWidgets_data()
{
    QTest::addColumn<bool>("deleteContent");
    QTest::newRow("target") << false;
    QTest::newRow("content") << true;
}

void ReaderUiTests::canvasReleaseCanDeleteWidgets()
{
    QFETCH(bool, deleteContent);
    shell::WidgetCanvas canvas(nullptr);
    canvas.resize(400, 300);
    QPointer<QWidget> host = new QWidget;
    QPointer<QPushButton> button = new QPushButton(host);
    button->setGeometry(0, 0, 350, 100);
    int clicks = 0;
    connect(button, &QPushButton::clicked, &canvas, [&] {
        ++clicks;
        if (deleteContent)
            delete host.data();
        else
            delete button.data();
    });
    canvas.setContent(host);
    canvas.fitContent();
    canvas.show();
    host->show();
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    QTouchEvent begin(QEvent::TouchBegin, device.get(), Qt::NoModifier,
                      { QEventPoint(0, QEventPoint::Pressed, QPointF(50, 50), QPointF(50, 50)) });
    QApplication::sendEvent(canvas.viewport(), &begin);
    QVERIFY(button->isDown());
    QTouchEvent end(QEvent::TouchEnd, device.get(), Qt::NoModifier,
                    { QEventPoint(0, QEventPoint::Released, QPointF(50, 50), QPointF(50, 50)) });
    QApplication::sendEvent(canvas.viewport(), &end);
    QCOMPARE(clicks, 1);
    QVERIFY(button.isNull());
    QCOMPARE(canvas.content.isNull(), deleteContent);
    QTouchEvent cancel(QEvent::TouchCancel, device.get());
    QApplication::sendEvent(canvas.viewport(), &cancel);
    QApplication::sendEvent(canvas.viewport(), &end);
    QCOMPARE(clicks, 1);
}

void ReaderUiTests::canvasInputRespectsModalBarrier()
{
    auto *surface = new QWidget;
    surface->resize(420, 600);
    auto *button = new ui::Button("Underlying action", surface);
    button->setGeometry(20, 20, 180, 60);
    QSignalSpy activated(button, &QPushButton::clicked);
    auto *overlay = new ui::NoticeModal(surface, { "Modal input barrier", "Notice", {} },
                                        { "OK", "testModalConfirm" });
    int dismissals = 0;
    overlay->dismissed = [&] { ++dismissals; };
    Canvas canvas(surface, QSize(420, 600));
    canvas.resize(420, 600);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QVERIFY(click(canvas, button));
    QCOMPARE(activated.count(), 1);
    button->setEnabled(false);
    QVERIFY(!click(canvas, button));
    QVERIFY(clickAt(canvas, button->geometry().center()));
    QCOMPARE(activated.count(), 1);
    button->setEnabled(true);
    button->hide();
    QVERIFY(!click(canvas, button));
    button->show();
    for (bool dark : { false, true }) {
        kobalt::ui::WidgetTheme::setDark(surface, dark);
        auto colors = surface->palette();
        colors.setColor(QPalette::Window, dark ? Qt::black : Qt::white);
        colors.setColor(QPalette::WindowText, dark ? Qt::white : Qt::black);
        surface->setPalette(colors);
        overlay->fitCard();
        overlay->show();
        overlay->raise();
        QTRY_COMPARE(overlay->geometry(), surface->rect());
        QVERIFY(overlay->rect().contains(overlay->card()->geometry()));
        QVERIFY(!click(canvas, button));
        QCOMPARE(activated.count(), 1);
        const int before = dismissals;
        QVERIFY(clickAt(canvas, button->geometry().center()));
        QCOMPARE(dismissals, before + 1);
        QCOMPARE(activated.count(), 1);
        surface->setFixedSize(dark ? QSize(420, 600) : QSize(600, 420));
        QTRY_COMPARE(overlay->geometry(), surface->rect());
        QVERIFY(overlay->rect().contains(overlay->card()->geometry()));
        QVERIFY((overlay->card()->geometry().center() - overlay->rect().center()).manhattanLength()
                <= 2);
        QVERIFY(!click(canvas, button));
        QCOMPARE(activated.count(), 1);
        overlay->hide();
    }
    QVERIFY(click(canvas, button));
    QCOMPARE(activated.count(), 2);
}
