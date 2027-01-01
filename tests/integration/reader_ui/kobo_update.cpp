#include "reader_ui.h"
#include "hosts/kobo/common/native_font_scale.h"
#include "hosts/kobo/common/update_window.h"
#include "hosts/kobo/nickel-qt5/touch_input.h"
#include "support/strings.h"
#include <QApplication>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QTest>
#include <memory>

using namespace kobalt;

// Firmware 4's touch input clicks the update window's Retry and Cancel buttons, which get no mouse events of their own.
void ReaderUiTests::updateWindowTakesTouch()
{
    const bool synthesized =
            QCoreApplication::testAttribute(Qt::AA_SynthesizeMouseForUnhandledTouchEvents);
    QCoreApplication::setAttribute(Qt::AA_SynthesizeMouseForUnhandledTouchEvents, false);
    const auto restore = qScopeGuard([synthesized] {
        QCoreApplication::setAttribute(Qt::AA_SynthesizeMouseForUnhandledTouchEvents, synthesized);
    });
    QObject input;
    nickel_qt5::installTouchInput(&input);
    {
        QPointer<nickel::UpdateWindow> validation =
                new nickel::UpdateWindow(nickel::UpdateWindow::Mode::Validation);
        validation->coverScreen();
        validation->show();
        QVERIFY(QTest::qWaitForWindowExposed(validation));
        const auto screen = QGuiApplication::primaryScreen()->geometry();
        QCOMPARE(validation->geometry(), screen);
        auto *card = validation->findChild<QWidget *>("kobaltUpdateCard");
        QVERIFY(card && card->width() < screen.width());
        // White on black. Every label must have readable text.
        QCOMPARE(validation->grab().toImage().pixelColor(2, 2), QColor(Qt::black));
        for (auto *label : validation->findChildren<QLabel *>()) {
            if (!label->isVisible())
                continue;
            const auto drawn = label->grab().toImage();
            QCOMPARE(drawn.pixelColor(0, 0), QColor(Qt::black));
            bool ink = false;
            for (int y = 0; y < drawn.height() && !ink; ++y)
                for (int x = 0; x < drawn.width() && !ink; ++x)
                    ink = drawn.pixelColor(x, y).lightness() > 200;
            QVERIFY(ink);
        }
        QCOMPARE(validation->windowModality(), Qt::ApplicationModal);
        auto *bar = validation->findChild<QProgressBar *>();
        QVERIFY(bar && bar->isVisible() && bar->value() < bar->minimum());
        bool title = false, notice = false;
        for (auto *label : validation->findChildren<QLabel *>())
            if (label->isVisible() && label->text() == strings::get("native_ui.validating"))
                title = true;
            else if (label->isVisible()
                     && label->text() == strings::get("native_ui.validating_wait"))
                notice = true;
        QVERIFY(title && notice);
        for (auto *button : validation->findChildren<QPushButton *>())
            QVERIFY(!button->isVisible());
        QTest::keyClick(validation, Qt::Key_Escape);
        QVERIFY(validation && validation->isVisible());
        validation->accept();
        QTRY_VERIFY(!validation);
    }
    QPointer<nickel::UpdateWindow> window = new nickel::UpdateWindow;
    const auto cleanup = qScopeGuard([&window] { delete window; });
    window->setFixedWidth(1264 * 4 / 5);
    int retries = 0;
    window->retry = [&] { ++retries; };
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    window->progress(update::Phase::Storage, -1);
    const auto shows = [&](const char *key) {
        for (auto *item : window->findChildren<QLabel *>())
            if (item->isVisible() && item->text() == strings::get(key))
                return true;
        return false;
    };
    QVERIFY(shows("about.update_storage"));
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    const auto tap = [&](const char *name) {
        auto *button = window->findChild<QPushButton *>(name);
        QVERIFY2(button && button->isVisible(), name);
        const QPoint point = button->mapTo(window.data(), button->rect().center());
        // The headless screen is smaller than a Kobo's. Touch input finds
        // its target on screen, so bring the button onto it.
        const QRect screen = window->screen()->geometry();
        window->move(screen.center() - point);
        QTRY_COMPARE(QApplication::widgetAt(window->mapToGlobal(point)), button);
        QTest::touchEvent(window.data(), device.get()).press(0, point);
        QTest::touchEvent(window.data(), device.get()).release(0, point);
    };
    window->finish(strings::get("about.update_failed"), true, true);
    // The buttons reach the 3 px border.
    QCOMPARE(window->findChild<QPushButton *>("closeUpdate")->mapTo(window.data(), QPoint()).x(),
             3);
    tap("retryDownload");
    QCOMPARE(retries, 1);
    window->finish(strings::get("about.update_recovery"), true);
    QVERIFY(shows("about.update_recovery"));
    QVERIFY(!window->findChild<QPushButton *>("retryDownload")->isVisible());
    window->finish(strings::get("about.update_failed"), true, true);
    tap("closeUpdate");
    QTRY_VERIFY(!window || !window->isVisible());
}

// The update window keeps Large Print's style sheet scale out while it shows, as the reader does, since it scales its own text.
void ReaderUiTests::updateWindowKeepsLargePrintOut()
{
    qApp->setProperty("fontScale", 1.45f);
    const auto restore = qScopeGuard([] { qApp->setProperty("fontScale", QVariant()); });
    QPointer<nickel::UpdateWindow> window = new nickel::UpdateWindow;
    window->setFixedWidth(1264 * 4 / 5);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QVERIFY2(!qApp->property("fontScale").isValid(),
             "Nickel's scale must not reach the update window's fonts");
    QCOMPARE(nickel::nativeFontScale(), qreal(1.45f));
    delete window;
    QCOMPARE(qApp->property("fontScale").toFloat(), 1.45f);
}
