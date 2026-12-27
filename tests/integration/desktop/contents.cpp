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
    const auto returnLabel = originPage > 0 ? strings::get("reader.return_page").arg("I")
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

// The return label follows the new layout while the jump keeps the original passage.
void DesktopTests::returnAfterReflow()
{
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(0);
    const auto restore = qScopeGuard([quiet] { renderingMode::setBuildQuietMilliseconds(quiet); });
    Fixture fixture;
    QVERIFY(fixture.prepared);
    // This check needs exact return labels after reflow without another page turn.
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[renderingMode::paginationKey] = "quick";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    auto files = test::engineBook(false, 5, 40);
    // Short, forced pages make the saved passage's text fraction a poor page estimate.
    files["OEBPS/c4.xhtml"].replace(
            "</h1>",
            "</h1><p style='page-break-before:always'>One</p>"
            "<p style='page-break-before:always'>Two</p><p style='page-break-before:always'>Three</p>"
            "<p style='page-break-before:always'>Four</p>");
    QVERIFY(writeBook(fixture.directory.path(), "reflow.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("reflow.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    const auto paginated = [&] {
        const auto state = fixture.state();
        return !state.value("busy").toBool()
                && (!state.contains("book_fraction") || state.value("whole_book_ready").toBool());
    };
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    // Three ordinary turns start Hybrid's background pagination.
    for (int i = 0; i < 3; ++i)
        QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY_WITH_TIMEOUT(paginated(), 10000);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter3"));
    QVERIFY(fixture.press("chapter3"));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Chapter 4"));
    QTRY_VERIFY(paginated());
    for (int i = 0; i < 3; ++i)
        QVERIFY(fixture.turnPage(1));
    const auto number = [&] {
        const auto state = fixture.state();
        return state.value("rough_page").toInt(state.value("page").toInt() + 1)
                - state.value("main_first_page").toInt();
    };
    const auto origin = fixture.state().value("position");
    const int before = number();
    const int pixels = fixture.state().value("font_pixels").toInt();
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter0"));
    QVERIFY(fixture.press("chapter0"));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Chapter 1"));
    QTRY_VERIFY(paginated());
    QVERIFY(fixture.press("readingPage"));
    const auto label = [&] {
        return fixture.widget("scrubberReturn")->property("text").toString();
    };
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QTRY_COMPARE(label(), strings::get("reader.return_page").arg(before));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceLarger"));
    QVERIFY(fixture.press("appearanceLarger"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.state().value("font_pixels").toInt() > pixels);
    QTRY_VERIFY_WITH_TIMEOUT(paginated(), 10000);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QTRY_VERIFY(label() != strings::get("reader.return_to_passage"));
    const auto displayed = label();
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_COMPARE(fixture.state().value("position"), origin);
    QVERIFY(number() != before);
    QCOMPARE(displayed, strings::get("reader.return_page").arg(number()));
}

// Checks that Return to page is not offered on the page it leads to, also after a text size change.
void DesktopTests::returnHiddenOnItsPage()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QVERIFY(writeBook(fixture.directory.path(), "return.epub", test::engineBook(false, 3, 40)));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("return.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    const auto settled = [&] { return !fixture.state().value("busy").toBool(); };
    QTRY_VERIFY(settled());
    QVERIFY(fixture.turnPage(1));
    const auto origin = fixture.state().value("position").toString();
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Chapter 2"));
    QTRY_VERIFY(settled());
    // The menu and Stats show the same offer.
    const auto offered = [&](bool expected) {
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("navigationStats"));
        QTRY_COMPARE(fixture.visible("scrubberReturn"), expected);
        QVERIFY(fixture.press("navigationStats"));
        QTRY_VERIFY(fixture.visible("chapterGraph"));
        QTRY_COMPARE(fixture.visible("navigationLinkReturn"), expected);
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(!fixture.visible("readingMenuControlsTop"));
    };
    const auto check = [&](bool expected) {
        offered(expected);
        return !QTest::currentTestFailed();
    };
    QVERIFY(check(true));
    // Turn back to the page that the jump left.
    for (int i = 0; i < 100 && fixture.state().value("position").toString() != origin; ++i)
        QVERIFY(fixture.turnPage(-1));
    QCOMPARE(fixture.state().value("position").toString(), origin);
    QVERIFY(check(false));
    QVERIFY(fixture.turnPage(1));
    QVERIFY(check(true));

    const int pixels = fixture.state().value("font_pixels").toInt();
    QVERIFY(fixture.turnPage(-1));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("appearanceLarger"));
    for (int i = 0; i < 3; ++i)
        QVERIFY(fixture.press("appearanceLarger"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.state().value("font_pixels").toInt() > pixels);
    QTRY_VERIFY(settled());
    QVERIFY(check(false));
    // Page starts moved. The page with the passage is found again from both sides.
    QVERIFY(fixture.turnPage(-1));
    QVERIFY(check(true));
    QVERIFY(fixture.turnPage(1));
    QVERIFY(fixture.state().value("position").toString() != origin);
    QVERIFY(check(false));
    QVERIFY(fixture.turnPage(1));
    QVERIFY(check(true));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_COMPARE(fixture.state().value("position").toString(), origin);
}

void DesktopTests::navigationPageLabels_data()
{
    QTest::addColumn<bool>("publisherPages");
    QTest::newRow("default") << false;
    QTest::newRow("no-print-markers") << true;
}

// A book without a page list uses pages throughout navigation, search and bookmarks.
void DesktopTests::navigationPageLabels()
{
    QFETCH(bool, publisherPages);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["publisher_page_numbers"] = publisherPages;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    // Each chapter fits on one page. The fourth page starts the main text.
    auto files = test::engineBook(false, 5, 0);
    files["OEBPS/book.opf"].replace(
            "</package>", "<guide><reference type='text' href='c4.xhtml'/></guide></package>");
    QVERIFY(writeBook(fixture.directory.path(), "labels.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("labels.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_COMPARE(labelText(fixture, "graphChapterPosition"),
                 strings::get("stats.page_of").arg(1).arg(1));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_COMPARE(labelText(fixture, "chapter3Page"), QString("1"));
    QTRY_COMPARE(labelText(fixture, "contentsPosition"), QString("I"));
    QVERIFY(fixture.press("chapter3"));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Chapter 4"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto origin = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QCOMPARE(fixture.widget("scrubberReturn")->property("text").toString(),
             strings::get("reader.return_page").arg("I"));
    QVERIFY(fixture.press("readingMenuSearchOpen"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    QVERIFY(query);
    query->setText("Chapter 4");
    QVERIFY(fixture.press("searchSubmit"));
    QTRY_VERIFY(fixture.visible("searchResult0") && fixture.searchResultsReady());
    QCOMPARE(labelText(fixture, "searchOriginalLocation"),
             strings::get("search_panel.page_number").arg(1));
    auto *result = fixture.widget("searchResult0");
    QCOMPARE(result->accessibleName(),
             strings::get("search_panel.page_detail").arg(1).arg("Chapter 4"));
    const auto *caption = result->findChild<QLabel *>();
    QVERIFY(caption);
    QCOMPARE(caption->text(), strings::get("search_panel.page_chapter").arg(1).arg("Chapter 4"));
    QVERIFY(fixture.press("searchBack"));
    QTRY_VERIFY(!fixture.visible("search"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QVERIFY(fixture.press("chapter4"));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Chapter 5"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QCOMPARE(fixture.widget("scrubberReturn")->property("text").toString(),
             strings::get("reader.return_page").arg(1));
    // Turn back to the second jump's origin. The first jump still leads
    // somewhere else, and its label and action must agree.
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.turnPage(-1));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Chapter 4"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QCOMPARE(fixture.widget("scrubberReturn")->property("text").toString(),
             strings::get("reader.return_page").arg("I"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Chapter 1"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(!fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter3"));
    QVERIFY(fixture.press("chapter3"));
    QTRY_COMPARE(fixture.state().value("position"), origin);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());

    // Bookmarks and the removal dialog name the page in the same way.
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    if (fixture.visible("readingMenuBookmarks"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    if (!fixture.visible("readingMenuBookmarks"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    const auto pageOne = strings::get("search_panel.page_number").arg(1);
    QTRY_VERIFY(fixture.visible("bookmark0"));
    QTRY_VERIFY(fixture.widget("bookmark0")->accessibleName().startsWith(pageOne + ","));
    QVERIFY(fixture.press("bookmarkMore0"));
    QTRY_VERIFY(fixture.visible("bookmarkDelete"));
    QVERIFY(fixture.press("bookmarkDelete"));
    const auto described = [&] {
        for (auto *label : fixture.window.readerWindow()->findChildren<QLabel *>())
            if (label->isVisible() && label->text().contains(pageOne + " ·"))
                return true;
        return false;
    };
    QTRY_VERIFY(described());
    QVERIFY(fixture.press("keepBookmark"));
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
