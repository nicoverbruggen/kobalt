#include "ui/controls/page_scrubber.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks the primary-view tour that the light gallery captures, in both themes and reader sizes.
void ScreenshotTests::primaryViews_data()
{
    screenshotVariants();
}

void ScreenshotTests::primaryViews()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark, false, true);
    QVERIFY(fixture.prepared);
    selectPreview(fixture, preset);
    const auto name = screenshotVariant(preset, dark);
    auto *start = fixture.window.findChild<standalone::StartScreen *>();
    QTRY_VERIFY(start && start->libraryShown());
    // The portrait phone keeps its 60-pixel camera band above the Library.
    QTRY_COMPARE(start->library()->size(), librarySize(preset));
    QVERIFY(capture(fixture, name + "-library-home"));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    QVERIFY(capture(fixture, name + "-reading"));
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY(fixture.state().value("bookmarked").toBool());
    fixBookmarkDates(fixture);
    if (QTest::currentTestFailed())
        return;
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    const auto scene = [&](const char *action, const char *visible, const char *suffix) {
        if (!fixture.press(action))
            return false;
        if (!QTest::qWaitFor(
                    [&] {
                        return fixture.visible(visible) && fixture.widget(visible)->isEnabled();
                    },
                    5000))
            return false;
        return capture(fixture, name + '-' + suffix);
    };
    QVERIFY(scene("readingPage", "readingMenuSettings", "menu"));
    if (phonePreset(preset)) {
        QCOMPARE(fixture.state().value("header_footer_preset").toString(), QString("phone"));
        QVERIFY(!page->chrome.header());
        // Narrow screens show tab icons only; a phone in landscape has room for labels.
        for (const auto *tab : { "navigationChapters", "navigationSeek", "navigationText",
                                 "navigationLayout", "navigationStats" })
            QCOMPARE(fixture.widget(tab)->property("labels_hidden").toBool(), preset == 3);
    }

    QVERIFY(fixture.press("navigationSeek"));
    auto *navigator = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(navigator);
    QTRY_VERIFY(navigator->previewReady());
    QVERIFY(capture(fixture, name + "-navigate"));
    QVERIFY(fixture.press("navigationSeek"));
    QVERIFY(scene("navigationChapters", "contents", "chapters"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    advanceIntoBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(scene("navigationStats", "chapterGraph", "stats"));
    QVERIFY(fixture.press("navigationStats"));
    QVERIFY(scene("navigationText", "appearanceFont", "text"));
    QVERIFY(scene("appearanceFont", "choices", "fonts"));
    QVERIFY(fixture.press("fontClose"));
    QVERIFY(scene("navigationLayout", "headerFooter", "layout"));
    // The Layout controls exist once Layout has opened.
    QCOMPARE(!fixture.widget("headerFooterPreset_phone")->isHidden(), phonePreset(preset));
    // The customization sheet and its size sliders fit on one page on a Clara BW.
    if (QByteArray(QTest::currentDataTag()) == "1-light") {
        QVERIFY(fixture.press("headerFooter"));
        QTRY_VERIFY(fixture.visible("headerFooterView"));
        QVERIFY(fixture.visible("headerFooterClose"));
        QVERIFY(!fixture.visible("headerFooterNext"));
        QVERIFY(fixture.press("headerFooterClose"));
        QTRY_VERIFY(fixture.visible("headerFooter"));
    }
    // A phone in landscape has no room for a readable page; a six-inch screen in portrait has.
    if (preset == 5)
        QTRY_VERIFY(!fixture.visible("appearancePreview"));
    if (preset == 1)
        QTRY_VERIFY(fixture.visible("appearancePreview"));
    marginPreviewTour(fixture,
                      [&](const QString &suffix) { return capture(fixture, name + '-' + suffix); });
    if (QTest::currentTestFailed())
        return;
    QVERIFY(scene("readingMenuSettings", "settingsPanel", "settings"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel") && !fixture.state().value("busy").toBool());
    if (!fixture.visible("readingMenuBookmarks"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(scene("readingMenuBookmarks", "bookmarkList", "bookmarks"));
    QVERIFY(fixture.press("bookmarkListClose"));
    if (!fixture.visible("readingMenuSearchOpen"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(scene("readingMenuSearchOpen", "searchQuery", "search-empty"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    QVERIFY(query);
    QVERIFY(fixture.press("searchScope"));
    QVERIFY(fixture.press("searchScope3"));
    query->setText("Trevelyan");
    QVERIFY(fixture.press("searchSubmit"));
    auto *searchStatus = qobject_cast<QLabel *>(fixture.widget("searchStatus"));
    QVERIFY(searchStatus);
    QTRY_COMPARE(searchStatus->text(), strings::get("search_panel.search_complete"));
    QTRY_VERIFY(fixture.searchResultsReady());
    QVERIFY(fixture.widget("searchResult0")->accessibleName().contains("Trevelyan"));
    QVERIFY(capture(fixture, name + "-search"));
    QVERIFY(fixture.press("searchOptions"));
    QVERIFY(fixture.press("searchWholeWords"));
    QVERIFY(capture(fixture, name + "-search-options"));
    QVERIFY(fixture.press("searchOptionsCancel"));
    QVERIFY(fixture.press("searchNext"));
    QTRY_VERIFY(fixture.searchResultsReady());
    const auto results = fixture.widget("search")->findChildren<QPushButton *>(
            QRegularExpression("^searchResult[0-9]+$"));
    const auto first = std::find_if(results.cbegin(), results.cend(),
                                    [](auto *row) { return row->isVisible(); });
    QVERIFY(first != results.cend());
    QVERIFY(fixture.click(*first));
    QTRY_VERIFY(!fixture.state().value("busy").toBool() && !fixture.visible("search"));
    QVERIFY(capture(fixture, name + "-search-match"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(capture(fixture, name + "-search-return-menu"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(fixture.visible("searchOriginal") && fixture.searchResultsReady());
    QVERIFY(capture(fixture, name + "-search-restored"));
    QVERIFY(fixture.press("searchBack"));
    if (!fixture.visible("readingMenuSearchOpen"))
        QVERIFY(fixture.press("readingPage"));
    QVERIFY(scene("readingMenuSearchOpen", "searchPreviousResults", "search-previous"));
    QVERIFY(fixture.press("searchPreviousResults"));
    QTRY_VERIFY(fixture.searchResultsReady());
    QCOMPARE(query->text(), QString("Trevelyan"));
    QVERIFY(fixture.press("searchBack"));
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    const auto word = fixture.wordPoint();
    QVERIFY(word.x() >= 0);
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    // The menu opens when the finger lifts.
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(capture(fixture, name + "-annotation-actions"));
    QVERIFY(fixture.press("annotationStyle_shaded"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    captureReturnPressed(fixture, name);
}
