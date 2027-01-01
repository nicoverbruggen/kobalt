#include <QScopeGuard>
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void ScreenshotTests::pinnedBookmarks_data()
{
    screenshotVariants();
}

void ScreenshotTests::pinnedBookmarks()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkPinnedBookmarks(preset, dark);
}

void ScreenshotTests::percentageFormat_data()
{
    screenshotVariants();
}

void ScreenshotTests::percentageFormat()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkPercentageFormat(preset, dark, true);
}

void ScreenshotTests::headerFooterSizes_data()
{
    screenshotVariants();
}

void ScreenshotTests::headerFooterSizes()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkHeaderFooterSizes(preset, dark);
}

void ScreenshotTests::menuBookProgress_data()
{
    screenshotVariants();
}

void ScreenshotTests::menuBookProgress()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkMenuBookProgress(preset, dark);
}

void ScreenshotTests::recentBooks_data()
{
    screenshotVariants();
}

void ScreenshotTests::recentBooks()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    qint64 now = 100000;
    Fixture fixture(dark, false, true, true, false, false, {}, {}, true);
    QVERIFY(fixture.prepared);
    fixture.window.setReadingClock([&] { return now; });
    const bool manualSync = (preset == 3 || preset == 5) && dark;
    if (manualSync)
        QVERIFY(storage::writeJson(fixture.paths.syncAccount(),
                                   { { "schema", 1 },
                                     { "server", "https://sync.example" },
                                     { "username", "reader" },
                                     { "key", QString(32, 'a') },
                                     { "device_id", "gallery-device" },
                                     { "automatic", false } }));
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    now += 12 * 60000;
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuRecentBooks"));
    const auto name = screenshotVariant(preset, dark);
    auto *back = fixture.widget("readingMenuReturn");
    auto *recent = fixture.widget("readingMenuRecentBooks");
    if (preset == 3) {
        const int width = fixture.widget("readingMenuControlsTop")->width();
        auto *battery = fixture.widget("menuBattery");
        QVERIFY(battery->isVisible());
        QVERIFY(!fixture.visible("menuClock"));
        QVERIFY(battery->geometry().center().y() >= back->y());
        QVERIFY(battery->geometry().center().y() <= back->geometry().bottom());
        QVERIFY(back->geometry().right() < battery->x());
        QList<const char *> buttons{ "readingMenuRecentBooks", "readingMenuSearchOpen",
                                     "readingMenuAnnotate", "readingMenuBookmarks",
                                     "readingMenuSettings" };
        if (manualSync)
            buttons.insert(1, "readingMenuKosyncManual");
        int i = 0;
        for (const auto *id : buttons) {
            auto *action = fixture.widget(id);
            QVERIFY(action && action->isVisible());
            QCOMPARE(action->y(), back->geometry().bottom() + 1);
            QCOMPARE(action->x(), width * i / buttons.size());
            ++i;
            QCOMPARE(action->geometry().right() + 1, width * i / buttons.size());
        }
    } else {
        QCOMPARE(back->geometry().right() + 1, recent->x());
        if (preset == 5) {
            auto *clock = fixture.widget("menuClock");
            auto *battery = fixture.widget("menuBattery");
            QVERIFY(clock->isVisible() && battery->isVisible());
            QVERIFY(recent->geometry().right() < clock->x());
            QVERIFY(clock->geometry().right() < battery->x());
            auto *search = fixture.widget("readingMenuSearchOpen");
            if (manualSync) {
                auto *sync = fixture.widget("readingMenuKosyncManual");
                QVERIFY(sync->isVisible());
                QVERIFY(battery->geometry().right() < sync->x());
                QCOMPARE(sync->geometry().right() + 1, search->x());
            } else {
                QVERIFY(battery->geometry().right() < search->x());
            }
        }
    }
    auto *session = qobject_cast<QLabel *>(fixture.widget("menuSession"));
    QVERIFY(session);
    const auto expected =
            phonePreset(preset) ? QString() : strings::get("reader.session_minutes").arg(12);
    QTRY_COMPARE(session->text(), expected);
    if (phonePreset(preset))
        QTRY_VERIFY(session->isHidden());
    if (preset == 1) {
        QVERIFY(session->isVisible());
        QVERIFY(session->width() >= session->sizeHint().width());
        QVERIFY(session->x() > fixture.widget("menuClock")->geometry().right());
        QVERIFY(session->geometry().right() < fixture.widget("menuBattery")->x());
        QVERIFY(session->geometry().bottom() < recent->y());
    }
    QVERIFY(capture(fixture, name + "-recent-books"));
    QCOMPARE(session->text(), expected);
    // Exercise the same lock on both the plain cover and the thumbnail layouts.
    auto *reader = fixture.window.readerWindow();
    const auto request = reader->recentBooks;
    reader->recentBooks = [request](int count, ReaderWindow::RecentBooksReady ready) {
        if (!ready)
            return request(count, {});
        request(count, [ready](auto books) {
            if (books.size() > 1)
                books[1].opensInNickel = true;
            ready(books);
        });
    };
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    const int count = preset == 3 ? 3 : preset == 1 ? 5 : preset == 2 ? 6 : 7;
    const auto last = QStringLiteral("recentBook%1").arg(count - 1).toLatin1();
    QTRY_VERIFY(fixture.visible(last.constData()));
    auto *drawer = fixture.widget("recentBooksPanel");
    QCOMPARE(drawer->y(), fixture.widget("readingMenuControlsTop")->height());
    QVERIFY(drawer->geometry().bottom() < fixture.widget("bottomNavigation")->y());
    QCOMPARE(recent->accessibleName(), strings::get("reader.close_recent_books"));
    auto *first = fixture.widget("recentBook0");
    QVERIFY(first->accessibleDescription().isEmpty());
    QCOMPARE(fixture.widget("recentBook1")->accessibleDescription(),
             strings::get("native_ui.read_with_nickel"));
    QCOMPARE(first->y(), 0);
    QVERIFY(drawer->height() - first->height() <= int(ui::metrics::chrome::heavyRule));
    QCOMPARE(drawer->findChildren<QPushButton *>().size(), count);
    QVERIFY(capture(fixture, name + "-recent-books-open"));
    const auto holdFirst = [&] {
        auto *button = fixture.widget("recentBook0");
        QTest::mousePress(button, Qt::LeftButton);
        QTRY_VERIFY(fixture.visible("recentBookConfirmation"));
        QTest::mouseRelease(button, Qt::LeftButton);
        QCOMPARE(opened.count(), 1);
    };
    holdFirst();
    QVERIFY(capture(fixture, name + "-recent-books-remove"));
    QVERIFY(fixture.press("keepRecentBook"));
    QVERIFY(fixture.visible(last.constData()));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    const auto title = fixture.widget("recentBook0")->accessibleName();
    holdFirst();
    QVERIFY(fixture.press("removeRecentBook"));
    QTRY_VERIFY(fixture.visible(last.constData()) && first->accessibleName() != title);
    QCOMPARE(opened.count(), 1);
    // Tapping outside dismisses the drawer without activating the underlying action.
    QVERIFY(fixture.press("readingMenuSearchOpen"));
    QTRY_VERIFY(!drawer->isVisible());
    QCOMPARE(recent->accessibleName(), strings::get("reader.recent_books"));
    QVERIFY(recent->isVisible());
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(fixture.visible(last.constData()));
    QVERIFY(first->accessibleName() != title);
    const auto position = fixture.state().value("position");
    fixture.window.readerWindow()->pageButton(1);
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(!drawer->isVisible());
    QVERIFY(recent->isVisible());

    // The usual gallery covers all have the same proportions. Check actual ink with
    // narrower and wider images as well, including large text and landscape.
    reader->recentBooks = [](int capacity, ReaderWindow::RecentBooksReady ready) {
        if (!ready)
            return;
        QVector<ReaderWindow::RecentBook> books;
        for (int i = 0; i < capacity; ++i) {
            const int w = 90 + 30 * i;
            QImage cover(w, 240, QImage::Format_RGB32);
            cover.fill(Qt::red);
            books.append({ QString::number(w), QStringLiteral("Ink"), cover });
        }
        ready(books);
    };
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(fixture.visible(last.constData()));
    int baseline = -1;
    for (int i = 0; i < count; ++i) {
        auto *button = drawer->findChild<QPushButton *>(QString("recentBook%1").arg(i));
        QVERIFY(button);
        const auto image = button->grab().toImage();
        QRect cover;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixel(x, y) == qRgb(255, 0, 0))
                    cover |= QRect(x, y, 1, 1);
        QVERIFY(!cover.isEmpty());
        if (!i)
            baseline = cover.bottom();
        QCOMPARE(cover.bottom(), baseline);
        const auto title =
                returnInkBounds(image, image.rect().adjusted(0, baseline + 1, 0, 0), dark);
        QVERIFY(!title.isEmpty());
        QVERIFY(qAbs(title.left() - cover.left()) <= ui::px(4));
    }
    QTest::keyClick(drawer, Qt::Key_Escape);
    QTRY_VERIFY(!drawer->isVisible());
    reader->recentBooks = [](int, ReaderWindow::RecentBooksReady ready) {
        if (ready)
            ready({ { "book", "The Secret Garden", {}, true } });
    };
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(first->isVisible());
    QVERIFY(!fixture.visible("recentBook1") && !fixture.visible("recentBooksMessage"));
    QVERIFY(capture(fixture, name + "-recent-books-partial"));
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    reader->recentBooks = [](int, ReaderWindow::RecentBooksReady ready) {
        if (ready)
            ready({});
    };
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(fixture.visible("recentBooksMessage"));
    QVERIFY(!first->isVisible());
    QCOMPARE(fixture.widget("recentBooksMessage")->property("text").toString(),
             strings::get("reader.recent_empty"));
    QVERIFY(capture(fixture, name + "-recent-books-empty"));
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    reader->recentBooks = request;

    // Resizing across the narrow-width boundary must keep the status
    // indicators clear of the buttons, including with larger text.
    if (preset == 1 && !dark) {
        auto *battery = fixture.widget("menuBattery");
        auto *search = fixture.widget("readingMenuSearchOpen");
        for (int width : { 1019, 1020, 1024, 1200, 1800 }) {
            reader->resize(width, 768);
            QTRY_COMPARE(fixture.widget("readingMenuControlsTop")->width(), width);
            QTRY_VERIFY_WITH_TIMEOUT(reader->canReload(), 10000);
            QVERIFY(battery->isVisible() && recent->isVisible());
            QCOMPARE(fixture.visible("menuClock"), width == 1800);
            QVERIFY(!battery->geometry().intersects(recent->geometry()));
            QVERIFY(!battery->geometry().intersects(search->geometry()));
            if (width == 1800) {
                QCOMPARE(recent->y(), back->y());
                QVERIFY(fixture.widget("menuClock")->geometry().right() < battery->x());
            } else {
                QCOMPARE(recent->y(), back->geometry().bottom() + 1);
                QCOMPARE(recent->geometry().right() + 1, search->x());
            }
        }
    }

    // Exercise a wider row with the real library, including a change of capacity.
    if (preset == 1 && !dark && !largeTextVariant()) {
        const auto restore = qScopeGuard([ppi = ui::density()] { ui::setDensity(ppi); });
        ui::setDensity(227);
        for (const auto size : { QSize(1404, 1872), QSize(1872, 1404) }) {
            reader->resize(size);
            QCOMPARE(reader->size(), size);
            QTRY_VERIFY_WITH_TIMEOUT(reader->canReload(), 10000);
            if (!drawer->isVisible())
                QTest::mouseClick(recent, Qt::LeftButton);
            const int expected = size.width() == 1404 ? 9 : 12;
            const auto visible = [&] {
                int n = 0;
                for (auto *button : drawer->findChildren<QPushButton *>())
                    if (button->isVisible())
                        ++n;
                return n;
            };
            QTRY_COMPARE(visible(), expected);
            QCOMPARE(drawer->width(), size.width());
            const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
            if (!output.isEmpty()) {
                QVERIFY(QDir().mkpath(output));
                QVERIFY(drawer->grab().save(output + QString("/recent-%1.png").arg(expected)));
            }
        }
        QTest::keyClick(drawer, Qt::Key_Escape);
    }
}
