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
    Fixture fixture(dark, false, true, true, false, false, {}, {}, true);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuRecentBooks"));
    const auto name = screenshotVariant(preset, dark);
    auto *back = fixture.widget("readingMenuReturn");
    auto *recent = fixture.widget("readingMenuRecentBooks");
    QCOMPARE(back->geometry().right() + 1, recent->x());
    if (preset == 3) {
        const int cell = fixture.widget("readingMenuControlsTop")->width() / 6;
        int i = 0;
        for (const auto *id :
             { "readingMenuReturn", "readingMenuRecentBooks", "readingMenuSearchOpen",
               "readingMenuAnnotate", "readingMenuBookmarks", "readingMenuSettings" }) {
            auto *action = fixture.widget(id);
            QVERIFY(action && action->isVisible());
            QCOMPARE(action->width(), cell);
            QCOMPARE(action->x(), cell * i++);
        }
    }
    QVERIFY(capture(fixture, name + "-recent-books"));
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(fixture.visible("recentBook4"));
    auto *drawer = fixture.widget("recentBooksPanel");
    QCOMPARE(drawer->y(), fixture.widget("readingMenuControlsTop")->height());
    QVERIFY(drawer->geometry().bottom() < fixture.window.readerWindow()->height());
    QVERIFY(capture(fixture, name + "-recent-books-open"));
    QVERIFY(fixture.press("recentBooksClose"));
    QTRY_VERIFY(!drawer->isVisible());
    QVERIFY(recent->isVisible());
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(fixture.visible("recentBook4"));
    const auto position = fixture.state().value("position");
    fixture.window.readerWindow()->pageButton(1);
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(!drawer->isVisible());
    QVERIFY(recent->isVisible());
}
