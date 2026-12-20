#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// The application reader is built as a plain window, so its widgets are styled only once.
void DesktopTests::readerWindowFlags()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    int polishes = 0, parentChanges = 0;

    struct ReaderWatch final : QObject
    {
        std::function<void(QObject *, QEvent *)> seen;

        bool eventFilter(QObject *object, QEvent *event) override
        {
            seen(object, event);
            return false;
        }
    } watch;

    watch.seen = [&](QObject *object, QEvent *event) {
        if (object->objectName() != QLatin1String("readerWindow"))
            return;
        if (event->type() == QEvent::Polish)
            ++polishes;
        else if (event->type() == QEvent::ParentChange)
            ++parentChanges;
    };
    qApp->installEventFilter(&watch);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    qApp->removeEventFilter(&watch);
    auto *reader = fixture.window.readerWindow();
    QVERIFY(reader && reader->isWindow());
    QCOMPARE(reader->windowFlags() & Qt::WindowType_Mask, Qt::WindowFlags(Qt::Window));
    QVERIFY(!(reader->windowFlags() & Qt::FramelessWindowHint));
    QCOMPARE(parentChanges, 0);
    QCOMPARE(polishes, 1);
}
