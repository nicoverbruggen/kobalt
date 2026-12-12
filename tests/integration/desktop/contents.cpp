#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks that a jump from the Chapters list offers Return to page back to the page left.
void DesktopTests::contentsReturn()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto origin = fixture.state().value("position").toString();
    // Hybrid names the passage while the page number is not known yet.
    const int originPage = fixture.state().contains("book_fraction")
            ? fixture.state().value("rough_page").toInt()
            : fixture.state().value("page").toInt() + 1;
    const auto returnLabel = originPage > 0 ? strings::get("reader.return_page").arg(originPage)
                                            : strings::get("reader.return_to_passage");
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    QVERIFY(fixture.press("chapter3"));
    QTRY_VERIFY(!fixture.visible("contents"));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QVERIFY(fixture.state().value("position").toString() != origin);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QCOMPARE(fixture.widget("scrubberReturn")->property("text").toString(), returnLabel);
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QTRY_COMPARE(fixture.state().value("position").toString(), origin);
    // The completed return consumes its entry. Reopening the controls must
    // not offer another jump back to the same page.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(!fixture.visible("scrubberReturn"));
    QVERIFY(!fixture.visible("navigationLinkReturn"));
}

// Drives the real reader's last TOC page without allocating one widget per song.
void DesktopTests::largeToc()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QVERIFY(test::writeBook(fixture.directory.path(), "songs.epub", test::songbook(10001)));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("songs.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("chapters").toInt(), 10000);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contents"));
    QVERIFY(fixture.press("contentsPrevious"));
    QTRY_VERIFY(fixture.visible("chapter9990Toggle"));
    QVERIFY(fixture.press("chapter9990Toggle"));
    for (int page = 0; page < 3 && !fixture.visible("chapter9999"); ++page)
        QVERIFY(fixture.press("contentsNext"));
    QTRY_VERIFY(fixture.visible("chapter9999"));
    QCOMPARE(fixture.widget("chapter9999Title")->property("text").toString(),
             QString("Song 10000"));
    QVERIFY(fixture.widget("contents")->findChildren<QWidget *>().size() < 200);
    QVERIFY(fixture.press("chapter9999"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Song 10000"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter9999"));
    QVERIFY(fixture.widget("chapter9999")->property("checked").toBool());
    QVERIFY(fixture.press("contentsPrevious"));
    QVERIFY(fixture.press("contentsNext"));
    QTRY_VERIFY(fixture.visible("chapter9999"));
}
