#include "ui/controls/page_scrubber.h"
#include "suite.h"

#include "fixture.h"
#include "composition.h"

using namespace desktop_tests;

void DesktopTests::bookmarks_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

// Checks custom icons first, built-in choices, theme changes and removed-icon placeholders.
void DesktopTests::resourceFolders_data()
{
    screenshotVariants();
}

void DesktopTests::resourceFolders()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkResourceFolders(preset, dark);
}

void DesktopTests::customPinnedBookmarks_data()
{
    screenshotVariants();
}

void DesktopTests::customPinnedBookmarks()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkCustomPinnedBookmarks(preset, dark);
}

// Checks pinning, editing, icon pages, the shortcut bar, pin limits, jumps and removal.
void DesktopTests::pinnedBookmarks_data()
{
    screenshotVariants();
}

void DesktopTests::pinnedBookmarks()
{
    QFETCH(int, preset);
    QFETCH(bool, dark);
    checkPinnedBookmarks(preset, dark);
}

void DesktopTests::bookmarkActionsOnReopen_data()
{
    QTest::addColumn<bool>("dismiss");
    QTest::newRow("keep-open") << false;
    QTest::newRow("dismiss") << true;
}

// A saved bookmark resolves while the action menu is open or after the reader dismissed it.
void DesktopTests::bookmarkActionsOnReopen()
{
    QFETCH(bool, dismiss);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());

    // Open the menu before the event loop delivers the saved bookmark's page.
    connect(&fixture.window, &desktop::Window::bookOpened, &fixture.window, [&] {
        QCOMPARE(fixture.state().value("bookmark_count").toInt(), 1);
        QVERIFY(fixture.state().value("bookmark_pages").toArray().isEmpty());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("readingMenuBookmarks"));
        QVERIFY(fixture.press("annotationMore"));
        QVERIFY(fixture.visible("bookmarkPagesPending"));
        QVERIFY(!fixture.widget("bookmarkPagesPending")->isEnabled());
        if (dismiss)
            QVERIFY(fixture.click(fixture.widget("bookmarkActions"), QPoint(5, 5)));
    });
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.state().value("bookmarked").toBool());
    if (dismiss) {
        QVERIFY(!fixture.visible("bookmarkActions"));
        return;
    }
    QVERIFY(fixture.visible("bookmarkRemoveCurrent"));
    QVERIFY(fixture.press("bookmarkRemoveCurrent"));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 0);
}

// A failed bookmark save clears the ribbon and reports the error. A second tap saves exactly once.
void DesktopTests::bookmarkSaveRetry()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    openPrologueBody(fixture);
    const auto position = fixture.state().value("position");
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && !page->bookmarked);
    const auto sql = [&](const QString &statement) {
        return storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
            return QSqlQuery(db).exec(statement);
        });
    };
    QVERIFY(sql("CREATE TRIGGER refuse_bookmark BEFORE INSERT ON entries "
                "BEGIN SELECT RAISE(ABORT,'bookmark'); END"));
    const auto cleanup = qScopeGuard([&] { sql("DROP TRIGGER IF EXISTS refuse_bookmark"); });
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY(fixture.visible("bookmarkErrorConfirm"));
    QCOMPARE(labelText(fixture, "bookmarkErrorMessage"), strings::get("bookmarks.save_failed"));
    QCOMPARE(fixture.state().value("position"), position);
    QCOMPARE(fixture.state().value("bookmark_count").toInt(), 0);
    QVERIFY(!page->bookmarked);
    QVERIFY(fixture.stored("bookmarks.json", "bookmarks").isEmpty());
    QVERIFY(fixture.press("bookmarkErrorConfirm"));
    QTRY_VERIFY(!fixture.visible("bookmarkError"));
    QVERIFY(sql("DROP TRIGGER refuse_bookmark"));
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
    QTRY_VERIFY(page->bookmarked);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("position"), position);
    QCOMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    QTRY_VERIFY(fixture.state().value("bookmarked").toBool());
}

void DesktopTests::bookmarks()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    // The list shows the bookmark at once; its save follows on a writer thread.
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
    auto original = fixture.stored("bookmarks.json", "bookmarks");
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("bookmarkMore0"));
    QVERIFY(fixture.widget("annotationMore")->isVisible());
    QVERIFY(fixture.widget("annotationMore")->isEnabled());
    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("bookmarkRemoveCurrent"));
    QCOMPARE(qobject_cast<QPushButton *>(fixture.widget("bookmarkRemoveCurrent"))->text(),
             strings::get("bookmarks.remove_current"));
    QCOMPARE(fixture.widget("bookmarkActions")->findChildren<QPushButton *>().size(), 1);
    QVERIFY(!fixture.visible("annotationExportHtml"));
    const auto removePageIcon = fixture.widget("annotationMore")->grab().toImage();
    QVERIFY(fixture.press("bookmarkRemoveCurrent"));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 0);
    QTRY_VERIFY(!page->bookmarked);
    QTRY_VERIFY(fixture.widget("annotationMore")->grab().toImage() != removePageIcon);
    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("bookmarkAddCurrent"));
    QCOMPARE(qobject_cast<QPushButton *>(fixture.widget("bookmarkAddCurrent"))->text(),
             strings::get("bookmarks.add_current"));
    QCOMPARE(fixture.widget("bookmarkActions")->findChildren<QPushButton *>().size(), 1);
    QVERIFY(fixture.press("bookmarkAddCurrent"));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    QTRY_VERIFY(page->bookmarked);
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
    original = fixture.stored("bookmarks.json", "bookmarks");
    QVERIFY(fixture.press("annotationsTab"));
    QVERIFY(fixture.press("annotationMore"));
    QTRY_VERIFY(fixture.visible("annotationExportHtml"));
    QVERIFY(!fixture.widget("annotationExportHtml")->isEnabled());
    QVERIFY(!fixture.widget("annotationExportMarkdown")->isEnabled());
    QVERIFY(fixture.click(fixture.widget("annotationActions"), QPoint(5, 5)));
    QTRY_VERIFY(!fixture.widget("annotationActions"));
    QVERIFY(fixture.press("bookmarksTab"));
    QVERIFY(fixture.bookmarkAction("bookmarkDelete"));
    QTRY_VERIFY(fixture.visible("removeBookmark"));
    QCOMPARE(fixture.stored("bookmarks.json", "bookmarks"), original);
    QVERIFY(fixture.press("keepBookmark"));
    QTRY_VERIFY(!fixture.visible("removeBookmark"));
    QCOMPARE(fixture.stored("bookmarks.json", "bookmarks"), original);
    QVERIFY(fixture.bookmarkAction("bookmarkDelete"));
    QTRY_VERIFY(fixture.visible("confirmRemoveBookmark"));
    QVERIFY(fixture.press("confirmRemoveBookmark"));
    QTRY_VERIFY(!fixture.visible("removeBookmark"));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 0);
    QTRY_VERIFY(fixture.stored("bookmarks.json", "bookmarks").isEmpty());
    QVERIFY(!page->bookmarked);
    QVERIFY(fixture.visible("bookmarkListEmpty"));
    QVERIFY(fixture.press("bookmarkListClose"));
    if (!fixture.visible("readingMenuReturn"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuReturn"));
    // Closing the list intentionally guards Exit against the release
    // of the tap that dismissed it. The guard compares press times, and
    // QTest clicks are 500 ms apart, more than the guard interval.
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(fixture.window.idle());
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("bookmark_count").toInt(), 0);
}

// Checks saving, editing and removing annotations through the reader, and both export formats to the default folder and a picker.
void DesktopTests::annotations_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<bool>("pickerExport");
    QTest::addColumn<bool>("markdownExport");
    QTest::newRow("light-default-html") << false << false << false;
    QTest::newRow("dark-default-markdown") << true << false << true;
    QTest::newRow("light-picker-markdown") << false << true << true;
    QTest::newRow("dark-picker-html") << true << true << false;
}

void DesktopTests::bookmarkMerge()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    for (int index = 0; index < 2; ++index) {
        QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
        QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), index + 1);
        if (!index) {
            const int before = fixture.state().value("page").toInt();
            QVERIFY(fixture.turnPage(1));
            QTRY_VERIFY(!fixture.state().value("busy").toBool()
                        && fixture.state().value("page").toInt() > before);
        }
    }
    const int originalSize = fixture.state().value("font_pixels").toInt();
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationText"));
    QVERIFY(fixture.press("navigationText"));
    QTRY_VERIFY(fixture.visible("textSize"));
    auto *size = qobject_cast<QSlider *>(fixture.widget("textSize"));
    QVERIFY(size);
    // Tap the first stop, clear of the widget edge after preview scaling.
    const QPoint minimum(ui::metrics::control::sliderInset, size->rect().center().y());
    QVERIFY(fixture.click(size, minimum));
    QCOMPARE(size->value(), size->minimum());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(fixture.state().value("font_pixels").toInt() < originalSize);
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
    QTRY_VERIFY(fixture.state().value("bookmarked").toBool());
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 0);
    QTRY_VERIFY(fixture.stored("bookmarks.json", "bookmarks").isEmpty());
}

// Checks that returning from a bookmark jump restores the exact position from each default menu view, then hides the return.
void DesktopTests::bookmarkReturn_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<QString>("menuView");
    QTest::addColumn<QString>("detour");
    for (bool dark : { false, true }) {
        const auto theme = dark ? "dark" : "light";
        for (const auto &mode : { "none", "stats", "seek" })
            QTest::newRow(qPrintable(QString("%1-%2").arg(mode, theme)))
                    << dark << QString(mode) << QString();
        for (const auto &tab : { "Stats", "Chapters" })
            QTest::newRow(qPrintable(QString("default-via-%1-%2").arg(tab, theme)))
                    << dark << QString("none") << QString("navigation%1").arg(tab);
    }
}

void DesktopTests::bookmarkReturn()
{
    QFETCH(bool, dark);
    QFETCH(QString, menuView);
    QFETCH(QString, detour);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["default_menu_view"] = menuView;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    const auto destination = fixture.state().value("position");
    for (int i = 0; i < 4; ++i) {
        const int previous = fixture.state().value("page").toInt();
        QVERIFY(fixture.turnPage(1));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QTRY_VERIFY(fixture.state().value("page").toInt() > previous);
    }
    const auto origin = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.press("bookmark0"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("position"), destination);
    QVERIFY(fixture.press("readingPage"));
    if (!detour.isEmpty()) {
        QVERIFY(fixture.press(qPrintable(detour)));
        QTRY_VERIFY(fixture.visible(detour == "navigationStats" ? "chapterGraph" : "choices"));
    }
    if (menuView != "seek")
        QVERIFY(fixture.press("navigationSeek"));
    auto *scrubber = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(scrubber);
    QTRY_VERIFY(scrubber->previewReady());
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    const auto used = fixture.widget("scrubberReturn")->property("text").toString();
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("position"), origin);
    QVERIFY(fixture.press("readingPage"));
    // The return is used up. What remains is the jump to the prologue
    // from Chapters, back to the page the book opened on.
    if (!fixture.visible("pageScrubber"))
        QVERIFY(fixture.press("navigationSeek"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QCOMPARE(fixture.widget("scrubberReturn")->property("text").toString(),
             strings::get("reader.return_page").arg("I"));
    QVERIFY(used != strings::get("reader.return_page").arg("I"));
}

// Checks that a pin name typed before sleep is still in the editor after waking, and can be saved.
void DesktopTests::bookmarkPinEditorSurvivesSleep()
{
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(fixture.readingReady());
    openPrologueBody(fixture);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.bookmarkAction("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinName"));
    const QPointer<QLineEdit> input = qobject_cast<QLineEdit *>(fixture.widget("pinName"));
    input->setText("Typed before sleep");
    auto *reader = fixture.window.readerWindow();
    reader->sleepReader();
    reader->sleepViewReady();
    QTRY_VERIFY(!reader->isVisible());
    reader->prepareWake();
    reader->wakeReader();
    QTRY_VERIFY(fixture.visible("bookmarkList"));
    QVERIFY(fixture.visible("pinEditor"));
    QVERIFY(input);
    QCOMPARE(input->text(), QStringLiteral("Typed before sleep"));
    composeText(input, " and after");
    QVERIFY(fixture.press("pinSave"));
    QTRY_VERIFY(!fixture.visible("pinEditor"));
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks")
                         .first()
                         .toObject()
                         .value("name")
                         .toString(),
                 QStringLiteral("Typed before sleep and after"));
    // Leaving Bookmarks still closes an editor that is open.
    QVERIFY(fixture.bookmarkAction("bookmarkPin"));
    QTRY_VERIFY(fixture.visible("pinEditor"));
    fixture.widget("bookmarkList")->hide();
    QVERIFY(!fixture.visible("pinEditor"));
}
