#include "suite.h"

#include "fixture.h"
#include "composition.h"
#include "support/strings.h"
#include "app/library/book_pages.h"
#include "ui/controls/rows/list_row.h"
#include "ui/controls/text_field.h"
#include <QDragEnterEvent>
#include <QMimeData>

using namespace desktop_tests;

namespace {
// The Library has its own canvas, separate from the reader's.
class LibraryCanvas
{
public:
    explicit LibraryCanvas(shell::StartScreen *start)
        : view(start->library()), canvas(start->libraryCanvas())
    {
    }

    QWidget *visible(const char *name) const
    {
        for (auto *widget : view->findChildren<QWidget *>(name))
            if (widget->isVisible())
                return widget;
        return nullptr;
    }

    bool press(const char *name) const
    {
        auto *target = visible(name);
        if (!target || !target->isEnabled())
            return false;
        const auto point = canvas->mapFromScene(target->mapTo(view, target->rect().center()));
        if (!canvas->viewport()->rect().contains(point))
            return false;
        QTest::mouseClick(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        return true;
    }

    bool swipe(bool forward) const
    {
        auto *pages = visible("libraryPages");
        if (!pages)
            return false;
        const auto point = [&](int eighths) {
            return canvas->mapFromScene(
                    pages->mapTo(view, QPoint(pages->width() * eighths / 8, pages->height() / 8)));
        };
        auto *surface = canvas->viewport();
        const auto from = point(forward ? 7 : 1), to = point(forward ? 1 : 7);
        if (!surface->rect().contains(from) || !surface->rect().contains(to))
            return false;
        QTest::mousePress(surface, Qt::LeftButton, Qt::NoModifier, from);
        QTest::mouseMove(surface, to);
        QTest::mouseRelease(surface, Qt::LeftButton, Qt::NoModifier, to);
        return true;
    }

    bool firstBook(bool hold = false) const
    {
        auto *pages = visible("libraryPages");
        if (!pages)
            return false;
        // Inside the first cover or list row of the six-inch portrait preview.
        const QPoint first(pages->width() / 8, pages->height() / 8);
        const auto point = canvas->mapFromScene(pages->mapTo(view, first));
        if (!canvas->viewport()->rect().contains(point))
            return false;
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        const bool ready = !hold || QTest::qWaitFor([&] { return visible("libraryBookMenu"); });
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        return ready;
    }

private:
    library::LibraryView *view;
    QGraphicsView *canvas;
};

bool returnToLibrary(Fixture &fixture)
{
    return fixture.press("readingPage")
            && QTest::qWaitFor([&] { return fixture.visible("readingMenuReturn"); })
            && fixture.press("readingMenuReturn")
            && QTest::qWaitFor([&] { return fixture.window.idle(); });
}

// Inject the selected directory at the host boundary, without a native picker.
void readdFolder(const storage::Paths &paths, const QString &shelf, const QString &other,
                 const QString &first, const QString &second)
{
    library::Store store(paths.directory, std::make_shared<library::LocalSource>());
    QVERIFY(store.available());
    const auto &saved = store.index();
    QCOMPARE(saved.settings.view, library::View::List);
    QCOMPARE(saved.settings.sort, library::Sort::Title);
    QVERIFY(saved.settings.hideFinished);
    QVERIFY(!saved.hasFolder(shelf) && saved.hasFolder(other));
    QVERIFY(!saved.books.contains(first) && saved.books.contains(second));

    shell::StartScreen start(desktop::readerHostServices().display.presentation, store,
                             [] { return 1.0; });
    start.resize(640, 800);
    start.show();
    QVERIFY(QTest::qWaitForWindowExposed(&start));
    QObject::connect(&start, &shell::StartScreen::addFolderRequested, &start,
                     [&] { store.addFolder({ shelf, "Shelf" }); });
    LibraryCanvas library(&start);
    QTRY_VERIFY(library.visible("libraryMore"));
    QVERIFY(library.press("libraryMore"));
    QVERIFY(library.press("libraryMoreFolders"));
    QVERIFY(library.press("libraryFoldersAdd"));
    QTRY_VERIFY(saved.hasFolder(shelf) && !store.scanning());
    QCOMPARE(saved.folders.size(), 2);
    QCOMPARE(saved.visibleCount(), 2);
    QVERIFY(saved.books.contains(first) && saved.books.contains(second));
    QVERIFY(library.press("libraryFoldersBack"));
}
} // namespace

// Searching from a later page replaces the hit targets and clearing restores the whole list.
void DesktopTests::librarySearch()
{
    Fixture fixture(false, false, true);
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(returnToLibrary(fixture));
    LibraryCanvas library(start);
    QTRY_VERIFY(library.visible("libraryViewList"));
    QSignalSpy requested(start, &shell::StartScreen::bookRequested);
    QString firstPage;
    for (const auto *mode : { "libraryViewGrid", "libraryViewList" }) {
        QVERIFY(library.press(mode));
        QTRY_VERIFY(library.visible("libraryNext"));
        auto *counter = qobject_cast<QLabel *>(library.visible("libraryPage"));
        QVERIFY(counter);
        firstPage = counter->text();
        QVERIFY(library.press("libraryNext"));
        QTRY_VERIFY(counter->text() != firstPage);
        const auto secondPage = counter->text();
        QVERIFY(library.swipe(false));
        QTRY_COMPARE(counter->text(), firstPage);
        QVERIFY(library.swipe(true));
        QTRY_COMPARE(counter->text(), secondPage);
        QVERIFY(!library.visible("libraryBookMenu"));
        QCOMPARE(requested.count(), 0);
    }
    auto *counter = qobject_cast<QLabel *>(library.visible("libraryPage"));
    QVERIFY(counter);
    QVERIFY(library.press("librarySort"));
    QVERIFY(library.press("librarySortSeries"));
    QTRY_COMPARE(counter->text(), firstPage);
    QVERIFY(library.firstBook(true));
    auto *header = library.visible("actionMenuHeader");
    QVERIFY(header);
    // Postcards from Tessel comes first by series, with its first volume at the top.
    QVERIFY2(header->accessibleName().contains("A Small Trouble in Tessel"),
             qPrintable(header->accessibleName()));
    QVERIFY(library.press("libraryBookMenuRemove"));
    auto *title = qobject_cast<QLabel *>(library.visible("modalTitle"));
    QVERIFY(title && title->text().contains("A Small Trouble in Tessel"));
    QVERIFY(library.press("libraryRemoveCancel"));
    QVERIFY(library.press("libraryNext"));
    QTRY_VERIFY(counter->text() != firstPage);
    QVERIFY(library.press("librarySort"));
    QVERIFY(library.press("librarySortTitle"));
    QTRY_COMPARE(counter->text(), firstPage);
    QVERIFY(library.press("libraryNext"));
    QTRY_VERIFY(counter->text() != firstPage);
    QVERIFY(library.press("librarySearch"));
    auto *query = qobject_cast<ui::TextField *>(library.visible("librarySearchQuery"));
    QVERIFY(query);
    query->setText("Neralis");
    auto *matches = qobject_cast<QLabel *>(library.visible("libraryMatches"));
    QVERIFY(matches);
    QCOMPARE(matches->text(), QString("5 matches"));
    auto *keys = library.visible("widgetKeyboard");
    auto *pages = dynamic_cast<library::BookPages *>(library.visible("libraryPages"));
    QVERIFY(keys && pages && pages->geometry().bottom() < keys->y());
    auto *done = qobject_cast<QPushButton *>(library.visible("widgetKeyboardDone"));
    QVERIFY(done);
    QCOMPARE(done->text(), QString("Show results"));
    const int preview = pages->height();
    QVERIFY(library.swipe(true));
    const int first = pages->firstBook();
    QVERIFY(first > 0);
    QVERIFY(library.press("widgetKeyboardDone"));
    QCOMPARE(query->text(), QString("Neralis"));
    QVERIFY(!keys->isVisible() && pages->height() > preview);
    QCOMPARE(pages->firstBook(), first);
    // Sorting starts a fresh page. All five matches now fit together.
    QVERIFY(library.press("librarySort"));
    QVERIFY(library.press("librarySortSeries"));
    QCOMPARE(pages->firstBook(), 0);
    QVERIFY(!library.visible("libraryNext"));
    QVERIFY(library.press("librarySort"));
    QVERIFY(library.press("librarySortTitle"));
    query->selectAll();
    QTest::keyClicks(query, "no such ");
    composeText(query, "title");
    QTest::keyClick(query, Qt::Key_Return);
    QCOMPARE(query->text(), QString("no such title"));
    QTRY_VERIFY(!library.visible("libraryNext"));
    QVERIFY(library.firstBook());
    QCOMPARE(requested.count(), 0);
    QVERIFY(library.press("libraryCloseSearch"));
    QTRY_VERIFY(library.visible("libraryNext"));
    QCOMPARE(counter->text(), firstPage);
    QVERIFY(query->text().isEmpty());

    // Closing search must discard even a first word that the keyboard hasn't committed.
    QVERIFY(library.press("librarySearch"));
    composeText(query, "Neralis");
    QCOMPARE(query->shownText(), QString("Neralis"));
    QVERIFY(query->text().isEmpty());
    QVERIFY(library.press("libraryCloseSearch"));
    QVERIFY(library.press("librarySearch"));
    QVERIFY(query->shownText().isEmpty());
    QVERIFY(library.press("widgetKeyboardDone"));
    QVERIFY(query->text().isEmpty());
    QVERIFY(!library.visible("libraryMatches"));
    QVERIFY(library.press("libraryCloseSearch"));

    // The author is absent from both the title and the file name. For "tre", the five
    // Astrel books precede Trevelyan's Type Tester and fill the first portrait page.
    for (const QString &term : { QString("Type Tester"), QString("fARBRIDGE"), QString("tre") }) {
        requested.clear();
        opened.clear();
        if (!library.visible("librarySearchQuery"))
            QVERIFY(library.press("librarySearch"));
        query = qobject_cast<ui::TextField *>(library.visible("librarySearchQuery"));
        QVERIFY(query);
        query->selectAll();
        QTest::keyClicks(query, term);
        QTest::keyClick(query, Qt::Key_Return);
        if (term == "tre") {
            QTRY_VERIFY(library.visible("libraryNext"));
            const auto before = counter->text();
            QVERIFY(library.swipe(true));
            QTRY_VERIFY(counter->text() != before);
            QVERIFY(!library.visible("libraryBookMenu"));
            QCOMPARE(requested.count(), 0);
        } else {
            QTRY_VERIFY(!library.visible("libraryNext"));
        }
        QVERIFY(library.firstBook());
        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(requested.first().first().toString(), book);
        QTRY_COMPARE(opened.count(), 1);
        QTRY_VERIFY(fixture.readingReady());
        QCOMPARE(fixture.state().value("book").toString(), QUrl::fromLocalFile(book).toString());
        QVERIFY(returnToLibrary(fixture));
        QTRY_VERIFY(library.visible("libraryPages"));
    }
}

void DesktopTests::libraryMetadataDirection_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<bool>("titleRtl");
    QTest::addColumn<bool>("authorRtl");
    QTest::newRow("publisher") << QString() << true << false;
    const auto directory = qEnvironmentVariable("KOBALT_W3C_PACKAGE_DIR");
    if (directory.isEmpty())
        return;
    const auto add = [&](const char *name, bool title, bool author) {
        QTest::newRow(name) << QDir(directory).filePath(QString::fromLatin1(name) + ".epub")
                            << title << author;
    };
    add("pkg-dir_rtl-root-ltr", true, false);
    add("pkg-dir_rtl-root-unset", true, false);
    add("pkg-dir_unset-root-rtl", true, true);
    add("pkg-dir-auto_root-rtl", false, true);
    add("pkg-dir-auto_root-unset", false, false);
    add("pkg-dir_unset-root-unset", false, false);
    add("pkg-dir_creator-rtl", false, true);
    add("pkg-dir_but_not_content", true, true);
    add("pkg-title-order", false, false);
}

void DesktopTests::libraryMetadataDirection()
{
    using namespace headerfooter;
    QFETCH(QString, input);
    QFETCH(bool, titleRtl);
    QFETCH(bool, authorRtl);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto layout = presetLayout(Preset::Default);
    layout.slotFields = { Field::BookTitle, Field::Nothing, Field::Author,
                          Field::Chapter,   Field::Nothing, Field::BookPage };
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[presetKey] = presetValue(Preset::Custom);
    preferences[customKey] = toJson(layout);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    auto files = test::publisherPackage("en", "CSS: مغامرة جديدة!",
                                        { { "text.xhtml", test::publisherHtml("<p>Text.</p>") } },
                                        "<itemref idref='text.xhtml'/>");
    auto &opf = files["book.opf"];
    opf.replace("<package ", "<package dir='rtl' ");
    opf.replace("</metadata>", "<dc:creator dir='auto'>Dave Cramer</dc:creator></metadata>");
    const auto path = fixture.directory.filePath("metadata.epub");
    if (input.isEmpty())
        QVERIFY(writeBook(fixture.directory.path(), "metadata.epub", files));
    else
        QVERIFY2(QFile::copy(input, path), qPrintable(input));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QTRY_VERIFY(!page->slotContents[0].text.isEmpty() && !page->slotContents[2].text.isEmpty());
    const auto checkTitle = [&](const QString &title) {
        QCOMPARE(title.isRightToLeft(), titleRtl);
        const int start = title.indexOf("CSS: ");
        if (start < 0)
            return;
        // Check the glyph positions in the interface font. A Latin prefix
        // still reads left to right on the right of a right-to-left title.
        const auto font = ui::interfaceFont(ui::metrics::chrome::labelText);
        const auto prefix = ui::privateTextRangeBounds(title, font, start, start + 3,
                                                       Qt::LayoutDirectionAuto, {});
        const auto name = ui::privateTextRangeBounds(title, font, start + 5, title.size() - 1,
                                                     Qt::LayoutDirectionAuto, {});
        QVERIFY(!prefix.isEmpty() && !name.isEmpty());
        QCOMPARE(prefix.center().x() > name.center().x(), titleRtl);
    };
    checkTitle(page->slotContents[0].text);
    QCOMPARE(page->slotContents[2].text.isRightToLeft(), authorRtl);
    if (input.endsWith("pkg-title-order.epub"))
        QCOMPARE(page->slotContents[0].text.toLower(), "pkg-title-order");
    // On a single-page book the first screen is also the last. Closing it
    // can ask whether to mark it finished before returning to the Library.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuReturn"));
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(fixture.window.idle() || fixture.visible("stillReading"));
    if (!fixture.window.idle())
        QVERIFY(fixture.press("stillReading"));
    QTRY_VERIFY(fixture.window.idle());
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    LibraryCanvas library(start);
    QTRY_VERIFY(library.visible("libraryPages"));
    QVERIFY(library.firstBook(true));
    auto *header = library.visible("actionMenuHeader");
    QVERIFY(header);
    QCOMPARE(header->accessibleName().isRightToLeft(), titleRtl);
    if (input.isEmpty()) {
        const auto text = header->accessibleName();
        QVERIFY(text.contains("Dave Cramer"));
        checkTitle(text.left(text.indexOf("Dave Cramer")).trimmed());
    }
}

// The finished filter hides only finished books. Marking unread resets progress but keeps bookmarks.
void DesktopTests::libraryBookStatus()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    const auto beginning = fixture.state().value("position");
    openPrologueBody(fixture);
    const auto marked = fixture.state().value("position");
    QVERIFY(marked != beginning);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page && fixture.click(page, page->bookmarkCorner().center()));
    QTRY_VERIFY(fixture.state().value("bookmarked").toBool());
    QVERIFY(returnToLibrary(fixture));
    LibraryCanvas library(start);
    QTRY_VERIFY(library.visible("libraryPages"));
    QVERIFY(library.firstBook(true));
    QVERIFY(library.press("libraryBookMenuMark"));
    QTRY_VERIFY(!library.visible("libraryBookMenu"));
    QVERIFY(library.press("librarySort"));
    QVERIFY(library.press("libraryHideFinished"));
    QTRY_VERIFY(!library.visible("librarySortSheet"));
    QSignalSpy requested(start, &shell::StartScreen::bookRequested);
    QVERIFY(library.firstBook());
    QCOMPARE(requested.count(), 0);
    QVERIFY(library.press("librarySort"));
    QVERIFY(library.press("libraryShowAll"));
    QTRY_VERIFY(!library.visible("librarySortSheet"));
    QVERIFY(library.firstBook(true));
    QVERIFY(!library.visible("libraryBookMenuMark"));
    QVERIFY(library.press("libraryBookMenuUnread"));
    QTRY_VERIFY(!library.visible("libraryBookMenu"));
    QVERIFY(library.firstBook(true));
    QVERIFY(!library.visible("libraryBookMenuUnread"));
    QVERIFY(library.press("libraryBookMenuOpen"));
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("position"), beginning);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("bookmark0") && fixture.widget("bookmark0")->isEnabled());
    QVERIFY(fixture.press("bookmark0"));
    QTRY_COMPARE(fixture.state().value("position"), marked);
    QTRY_VERIFY(fixture.state().value("bookmarked").toBool());
}

// Cancelling removal keeps the book. Confirming removes its entry but preserves the file and position.
void DesktopTests::libraryRemoveBook()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    const auto path = fixture.directory.filePath("reading.epub");
    QVERIFY(QFile::copy(book, path));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    openPrologueBody(fixture);
    const auto position = fixture.state().value("position");
    QVERIFY(!position.toString().isEmpty());
    QVERIFY(returnToLibrary(fixture));

    LibraryCanvas library(start);
    QSignalSpy removed(start, &shell::StartScreen::removeBookRequested);
    QTRY_VERIFY(library.visible("libraryPages"));
    QVERIFY(library.firstBook(true));
    QVERIFY(library.press("libraryBookMenuRemove"));
    QTRY_VERIFY(library.visible("libraryRemoveCancel"));
    // The same confirmation is shown for TXT, FB2 and other single books.
    for (const auto &message : { strings::get("library.remove_single_book_description"),
                                 strings::get("library.remove_copy_description") })
        QVERIFY(!message.contains("EPUB", Qt::CaseInsensitive));
    QVERIFY(library.press("libraryRemoveCancel"));
    QTRY_VERIFY(!library.visible("libraryRemoveCancel"));
    QCOMPARE(removed.count(), 0);
    QVERIFY(library.firstBook(true));
    QVERIFY(library.press("libraryBookMenuRemove"));
    QTRY_VERIFY(library.visible("libraryRemoveConfirm"));
    QVERIFY(library.press("libraryRemoveConfirm"));
    QTRY_COMPARE(removed.count(), 1);
    QCOMPARE(removed.first().first().toString(), path);
    QTRY_VERIFY(library.visible("libraryEmpty"));
    QVERIFY(QFileInfo::exists(path));
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(returnToLibrary(fixture));
    QTRY_VERIFY(!library.visible("libraryEmpty"));
    QVERIFY(library.firstBook());
    QTRY_COMPARE(opened.count(), 3);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("position"), position);
}

// A stale cover can be retried after the file returns without losing its saved place.
void DesktopTests::libraryMissingBook()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    const auto path = fixture.directory.filePath("missing.epub");
    const auto moved = fixture.directory.filePath("moved.epub");
    QVERIFY(QFile::copy(book, path));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    QSignalSpy failed(&fixture.window, &desktop::Window::bookFailed);
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(fixture.turnPage(1));
    const auto position = fixture.state().value("position");
    QVERIFY(returnToLibrary(fixture));
    QVERIFY(QFile::rename(path, moved));
    LibraryCanvas library(start);
    QTRY_VERIFY(library.visible("libraryPages"));
    QVERIFY(library.firstBook());
    QTRY_COMPARE(failed.count(), 1);
    QVERIFY(!failed.first().first().toString().isEmpty());
    QTRY_VERIFY(fixture.window.idle() && library.visible("libraryNoticeOk"));
    QCOMPARE(opened.count(), 1);
    QVERIFY(library.press("libraryNoticeOk"));
    QTRY_VERIFY(!library.visible("libraryNoticeOk"));
    QVERIFY(QFile::rename(moved, path));
    QVERIFY(library.firstBook());
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("position"), position);
    QCOMPARE(failed.count(), 1);
}

// Disabling the startup scan defers new books until Rescan. Removing a folder spares the other one.
void DesktopTests::libraryFolderRescan()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto shelf = directory.filePath("shelf");
    const auto other = directory.filePath("other");
    storage::Paths paths{ directory.filePath("profile") };
    QVERIFY(QDir().mkpath(paths.directory));
    QVERIFY(QDir().mkpath(shelf) && QDir().mkpath(other));
    const auto first = shelf + "/first.epub";
    const auto second = other + "/second.epub";
    QVERIFY(createBook(shelf, "first.epub"));
    library::Index seed;
    QVERIFY(seed.loadDatabase(paths.directory));
    QVERIFY(seed.addFolder({ shelf, "Shelf" }));
    QVERIFY(seed.addFolder({ other, "Other" }));
    QVERIFY(seed.saveDatabase(paths.directory));
    QString position;
    enum class Launch { Initial, Rescan, Restored };
    for (const auto launch : { Launch::Initial, Launch::Rescan, Launch::Restored }) {
        if (launch == Launch::Rescan)
            QVERIFY(QFile::copy(book, second));
        if (launch == Launch::Restored) {
            readdFolder(paths, shelf, other, first, second);
            if (QTest::currentTestFailed())
                return;
        }
        desktop::Window window(paths, fixtureFonts(), fixturePlaceholder());
        window.resize(920, 800);
        window.show();
        const auto close = qScopeGuard([&] { window.close(); });
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *start = window.findChild<shell::StartScreen *>();
        QVERIFY(start);
        QTRY_COMPARE(start->library()->size(), QSize(1072, 1448));
        QTRY_VERIFY(!start->library()->isScanning());
        LibraryCanvas library(start);
        QTRY_VERIFY(library.visible("libraryMore"));
        if (launch == Launch::Initial) {
            QVERIFY(library.press("libraryViewList"));
            QVERIFY(library.press("librarySort"));
            QVERIFY(library.press("librarySortTitle"));
            QVERIFY(library.press("librarySort"));
            QVERIFY(library.press("libraryHideFinished"));
        }
        auto *list = qobject_cast<QAbstractButton *>(library.visible("libraryViewList"));
        QVERIFY(list && list->isChecked());
        QVERIFY(library.press("libraryMore"));
        QVERIFY(library.press("libraryMoreFolders"));
        QTRY_VERIFY(library.visible("libraryFolders"));
        const auto count = [&](const char *name) {
            auto *row = dynamic_cast<ui::ListRow *>(library.visible(name));
            return row && row->accessoryValue().caption()
                    ? row->accessoryValue().caption()->text.toInt()
                    : -1;
        };
        QTRY_COMPARE(count("libraryFolder0"), 1);
        QTRY_VERIFY(!start->library()->isScanning());
        QCOMPARE(count("libraryFolder1"), launch == Launch::Restored ? 1 : 0);
        auto *check = qobject_cast<QAbstractButton *>(library.visible("libraryCheckAtStart"));
        QVERIFY(check);
        QCOMPARE(check->isChecked(), launch == Launch::Initial);
        if (launch == Launch::Initial) {
            QVERIFY(library.press("libraryCheckAtStart"));
            QTRY_VERIFY(!check->isChecked());
        }
        if (launch != Launch::Rescan) {
            QVERIFY(library.press("libraryFoldersBack"));
            QSignalSpy opened(&window, &desktop::Window::bookOpened);
            QVERIFY(library.firstBook());
            QTRY_COMPARE(opened.count(), 1);
            auto *reader = window.readerWindow();
            QVERIFY(reader);
            const auto state = [&] { return reader->automation().inspect(); };
            QTRY_VERIFY(!state().value("busy").toBool(true));
            QCOMPARE(state().value("book").toString(), QUrl::fromLocalFile(first).toString());
            if (launch == Launch::Initial) {
                const auto initial = state().value("position").toString();
                reader->pageButton(1);
                QTRY_VERIFY(!state().value("busy").toBool(true)
                            && state().value("position").toString() != initial);
                position = state().value("position").toString();
                QVERIFY(!position.isEmpty());
            } else {
                QCOMPARE(state().value("position").toString(), position);
            }
            window.close();
            QTRY_VERIFY(window.idle());
            continue;
        }
        QVERIFY(library.press("libraryFoldersRescan"));
        QTRY_COMPARE(count("libraryFolder1"), 1);
        QTRY_VERIFY(!start->library()->isScanning());
        QVERIFY(library.press("libraryFoldersBack"));
        QTRY_VERIFY(!library.visible("libraryFolders"));

        // Title order puts Native reader fixture before the more recently added Type Tester.
        QSignalSpy removedBook(start, &shell::StartScreen::removeBookRequested);
        QVERIFY(library.firstBook(true));
        QVERIFY(library.press("libraryBookMenuRemove"));
        QVERIFY(library.press("libraryRemoveConfirm"));
        QTRY_COMPARE(removedBook.count(), 1);
        QCOMPARE(removedBook.first().first().toString(), first);
        QVERIFY(QFileInfo::exists(first));
        QVERIFY(library.press("libraryMore"));
        QVERIFY(library.press("libraryMoreFolders"));
        QTRY_COMPARE(count("libraryFolder0"), 0);
        QCOMPARE(count("libraryFolder1"), 1);
        QVERIFY(library.press("libraryFoldersRescan"));
        QTRY_COMPARE(count("libraryFolder0"), 1);
        QTRY_VERIFY(!start->library()->isScanning());

        QSignalSpy removed(start, &shell::StartScreen::removeFolderRequested);
        QVERIFY(library.press("libraryFolderRemove0"));
        QTRY_COMPARE(removed.count(), 1);
        QCOMPARE(removed.first().first().toString(), shelf);
        QTRY_VERIFY(!library.visible("libraryFolder1"));
        QCOMPARE(count("libraryFolder0"), 1);
        QVERIFY(QFileInfo::exists(first) && QFileInfo::exists(second));
    }
}

// Only a single local book can enter the drop target and open from the Library.
void DesktopTests::libraryDrop()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    const auto path = fixture.directory.filePath("Dropped book.ePuB");
    QVERIFY(QFile::copy(book, path));
    const auto url = QUrl::fromLocalFile(path);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    QMimeData data;
    const auto enter = [&](const QList<QUrl> &urls) {
        data.setUrls(urls);
        QDragEnterEvent event(fixture.window.rect().center(), Qt::CopyAction, &data, Qt::LeftButton,
                              Qt::NoModifier);
        QApplication::sendEvent(&fixture.window, &event);
        return event.isAccepted();
    };
    QTRY_VERIFY(start->libraryShown() && fixture.window.isVisible());
    QVERIFY(fixture.window.acceptDrops());
    QVERIFY(!enter({ url, QUrl::fromLocalFile(book) }));
    QVERIFY(!enter({ QUrl("https://fixture.invalid/book.epub") }));
    QVERIFY(!enter({ QUrl::fromLocalFile(path + ".zip") }));
    for (const auto *suffix : { ".Md", ".MARKDOWN", ".txt", ".fb2", ".FB2.Zip", ".epub3" })
        QVERIFY(enter({ QUrl::fromLocalFile(path + suffix) }));
    QCOMPARE(opened.count(), 0);
    QVERIFY(enter({ url }));
    QDropEvent drop(fixture.window.rect().center(), Qt::CopyAction, &data, Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(&fixture.window, &drop);
    QVERIFY(drop.isAccepted());
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("book").toString(), url.toString());
    QVERIFY(returnToLibrary(fixture));
    LibraryCanvas library(start);
    QTRY_VERIFY(library.visible("libraryPages"));
    QVERIFY(library.firstBook());
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("book").toString(), url.toString());
    QVERIFY(returnToLibrary(fixture));
    QFile note(fixture.directory.filePath("Morning.Md"));
    QVERIFY(note.open(QIODevice::WriteOnly));
    QVERIFY(note.write("# Morning\n\nCoffee and a book.") > 0);
    note.close();
    const auto noteUrl = QUrl::fromLocalFile(note.fileName());
    QVERIFY(enter({ noteUrl }));
    QDropEvent noteDrop(fixture.window.rect().center(), Qt::CopyAction, &data, Qt::LeftButton,
                        Qt::NoModifier);
    QApplication::sendEvent(&fixture.window, &noteDrop);
    QVERIFY(noteDrop.isAccepted());
    QTRY_COMPARE(opened.count(), 3);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("book").toString(), noteUrl.toString());
}

// A saved word leads back to its passage both inside the book and from the Library.
void DesktopTests::libraryWordPassage()
{
    Fixture fixture(false, false, false, true, false, false, defineEveryWord);
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    const auto path = fixture.directory.filePath("words.epub");
    QVERIFY(QFile::copy(book, path));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    openPrologueBody(fixture);
    const auto originalPage = fixture.state().value("page");
    const auto point = fixture.wordPoint();
    QVERIFY(point.x() >= 0);
    QVERIFY(fixture.selectWord(fixture.widget("readingPage"), point));
    QTRY_VERIFY(fixture.visible("dictionary"));
    auto *save = qobject_cast<QPushButton *>(fixture.widget("dictionarySave"));
    QVERIFY(save);
    QTRY_VERIFY(save->isChecked());
    QVector<SavedWord> words;
    SavedWords store(fixture.paths.directory);
    store.load({}, [&](bool ok, QVector<SavedWord> rows) {
        if (ok)
            words = std::move(rows);
    });
    QTRY_COMPARE(words.size(), 1);
    const auto passage = words.first().position;
    QVERIFY(!passage.isEmpty());
    QVERIFY(fixture.dismissDictionary());
    QTRY_VERIFY(!fixture.visible("dictionary"));
    QVERIFY(fixture.turnPage(1));
    const auto later = fixture.state().value("position");
    QVERIFY(later.toString() != passage);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("wordsTab"));
    QVERIFY(fixture.press("wordsTab"));
    QTRY_VERIFY(fixture.visible("largeWord0"));
    QVERIFY(fixture.press("largeWord0"));
    QTRY_VERIFY(fixture.visible("wordPagePassage"));
    QVERIFY(fixture.press("wordPagePassage"));
    QTRY_VERIFY(fixture.readingReady());
    QTRY_COMPARE(fixture.state().value("position").toString(), passage);
    QCOMPARE(fixture.state().value("page"), originalPage);
    QVERIFY(!fixture.visible("wordPage") && !fixture.visible("bookmarkList"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(fixture.readingReady() && fixture.state().value("position") == later);
    QVERIFY(returnToLibrary(fixture));

    LibraryCanvas library(start);
    const auto openWord = [&] {
        return library.press("libraryMore") && library.press("libraryMoreWords")
                && QTest::qWaitFor([&] { return library.visible("myLargeWord0") != nullptr; })
                && library.press("myLargeWord0");
    };
    QTRY_VERIFY(library.visible("libraryMore"));
    QVERIFY(openWord());
    QTRY_VERIFY(library.visible("wordPagePassage"));
    QVERIFY(library.press("wordPagePassage"));
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(fixture.readingReady());
    QCOMPARE(fixture.state().value("book").toString(), QUrl::fromLocalFile(path).toString());
    QCOMPARE(fixture.state().value("position").toString(), passage);
    QVERIFY(returnToLibrary(fixture));

    // The same path now names a different publication.
    QVERIFY(QFile::rename(path, fixture.directory.filePath("previous.epub")));
    QVERIFY(createBook(fixture.directory.path(), "words.epub"));
    QTRY_VERIFY(library.visible("libraryMore"));
    QVERIFY(openWord());
    QTRY_VERIFY(library.visible("wordPageMissing"));
    QVERIFY(!library.visible("wordPagePassage") && !library.visible("wordPagePassageCell"));
}
