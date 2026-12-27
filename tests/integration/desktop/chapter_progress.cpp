#include "app/reader/settings/dialogs/settings_font_sheet.h"
#include "ui/controls/options/radio_list.h"
#include "ui/controls/options/described_option.h"
#include "suite.h"
#include "app/reader/settings/settings_panel.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::headerFooterChapterOpening_data()
{
    QTest::addColumn<int>("mode");
    QTest::addColumn<bool>("publisherPages");
    QTest::newRow("accurate") << 0 << false;
    QTest::newRow("hybrid") << 2 << false;
    QTest::newRow("publisher-pages") << 0 << true;
}

// The first normal turn onto a chapter heading updates both header fields.
void DesktopTests::headerFooterChapterOpening()
{
    using namespace headerfooter;
    QFETCH(bool, publisherPages);
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    auto layout = presetLayout(Preset::Default);
    layout.slotFields[0] = Field::Chapter;
    layout.slotFields[2] = Field::ChapterPage;
    layout.slotFields[4] = Field::BookPage;
    layout.uppercase[0] = false;
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["publisher_page_numbers"] = publisherPages;
    preferences[presetKey] = presetValue(Preset::Custom);
    preferences[customKey] = toJson(layout);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));

    auto files = test::publisherPackage(
            "en", "Chapter opening",
            { { "text.xhtml",
                test::publisherHtml("<h2 id='old'>Chapter 2</h2><p>Old chapter text.</p>"
                                    "<h2 style='page-break-before:always'>Chapter 3</h2>"
                                    "<p id='next'>Opening paragraph.</p>"
                                    "<p style='page-break-before:always'>Second page.</p>") },
              { "nav.xhtml",
                test::publisherHtml("<nav epub:type='toc'><ol>"
                                    "<li><a href='text.xhtml#old'>Chapter 2</a></li>"
                                    "<li><a href='text.xhtml#next'>Chapter 3</a></li>"
                                    "</ol></nav><nav epub:type='page-list'><ol>"
                                    "<li><a href='text.xhtml#old'>42</a></li></ol></nav>") } },
            "<itemref idref='text.xhtml'/>");
    files["book.opf"].replace("id=\"nav.xhtml\"", "id=\"nav.xhtml\" properties=\"nav\"");
    QVERIFY(writeBook(fixture.directory.path(), "opening.epub", files));

    QFETCH(int, mode);
    renderingMode::setOverride(mode);
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("opening.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QTRY_COMPARE(page->slotContents[0].text, QString("Chapter 2"));
    QCOMPARE(fixture.state().contains("book_fraction"), mode == 2);
    if (mode == 0)
        QTRY_COMPARE(page->slotContents[2].text, QString("1 / 1"));
    for (const int step : { 1, 2 }) {
        const auto before = fixture.state().value("position");
        test::skipPageTurnWindow();
        fixture.window.readerWindow()->pageButton(1);
        QTRY_VERIFY(fixture.state().value("position") != before
                    && !fixture.state().value("busy").toBool());
        QCOMPARE(page->slotContents[0].text, QString("Chapter 3"));
        if (mode == 2 && page->slotContents[2].text == strings::get("header_footer.calculating")) {
            const auto position = fixture.state().value("position");
            QVERIFY(fixture.press("readingPage"));
            QTRY_VERIFY(fixture.visible("navigationLayout"));
            QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("whole_book_ready").toBool(), 30000);
            QVERIFY(fixture.press("readingPage"));
            QCOMPARE(fixture.state().value("position"), position);
        }
        QTRY_COMPARE(page->slotContents[2].text, QString("%1 / 2").arg(step));
        if (publisherPages)
            QCOMPARE(page->slotContents[4].text, QString("42"));
        QCOMPARE(page->slotContents[0].text, QString("Chapter 3"));
    }
}

void DesktopTests::headerFooterChapterMode_data()
{
    QTest::addColumn<int>("preset");
    QTest::addColumn<bool>("dark");
    QTest::newRow("1-light") << 1 << false;
    QTest::newRow("1-large") << 1 << false;
}

// In chapter mode the page fields show rough page numbers with their
// totals, and the time fields show the page turn and the chapter load.
// KOBALT_CHAPTER_PAGE_CAPTURES names a folder for the reader at a
// chapter start, in its middle and after the next chapter starts.
void DesktopTests::headerFooterChapterMode()
{
    using namespace headerfooter;
    QFETCH(int, preset);
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    QCOMPARE(ui::textScale(), largeTextVariant() ? 1.25 : 1.0);
    auto layout = presetLayout(Preset::Default);
    layout.slotFields = { Field::BookTitle, Field::PageTurnTime,    Field::BookPage,
                          Field::Chapter,   Field::ChapterLoadTime, Field::ChapterPage };
    // Default sets its center header slot in uppercase, which would read 12 MS.
    layout.uppercase[1] = false;
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[presetKey] = presetValue(Preset::Custom);
    preferences[customKey] = toJson(layout);
    // Debug mode: the field list offers both performance times.
    preferences["debug_mode"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    selectPreview(fixture, preset);
    renderingMode::setOverride(1);
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    // A page and its total.
    // A total that is an estimate has a mark before it.
    const QRegularExpression pageForm("^(\\d+) / ~?(\\d+)$");
    const QRegularExpression timeForm("^\\d+ ms$");
    // The chapter title no longer carries the load time.
    QVERIFY2(!page->slotContents[3].text.contains(QStringLiteral(" · ")),
             qPrintable(page->slotContents[3].text));
    QVERIFY2(timeForm.match(page->slotContents[4].text).hasMatch(),
             qPrintable(page->slotContents[4].text));

    struct Shown
    {
        int book = 0, books = 0, chapter = 0, chapters = 0;
    };

    const auto shown = [&] {
        Shown result;
        const auto bookPage = pageForm.match(page->slotContents[2].text);
        const auto chapterPage = pageForm.match(page->slotContents[5].text);
        if (bookPage.hasMatch() && chapterPage.hasMatch()) {
            result = { bookPage.captured(1).toInt(), bookPage.captured(2).toInt(),
                       chapterPage.captured(1).toInt(), chapterPage.captured(2).toInt() };
        }
        return result;
    };
    const QString folder = qEnvironmentVariable("KOBALT_CHAPTER_PAGE_CAPTURES");
    const auto save = [&](const QString &name) {
        if (folder.isEmpty())
            return true;
        QCoreApplication::processEvents();
        auto *surface = fixture.window.readerWindow();
        QImage pixels(surface->size(), QImage::Format_ARGB32_Premultiplied);
        pixels.fill(Qt::transparent);
        surface->render(&pixels);
        pixels.setDotsPerMeterX(qRound(300 / 0.0254));
        pixels.setDotsPerMeterY(qRound(300 / 0.0254));
        return QDir().mkpath(folder)
                && pixels.save(folder + '/' + screenshotVariant(preset, dark) + '-' + name
                               + ".png");
    };
    const auto turn = [&] {
        const auto before = page->slotContents[2].text;
        test::skipPageTurnWindow();
        fixture.window.readerWindow()->pageButton(1);
        return QTest::qWaitFor(
                [&] {
                    return !fixture.state().value("busy").toBool()
                            && page->slotContents[2].text != before;
                },
                5000);
    };
    // The first frame can precede the idle page estimate. Rendering
    // being idle does not mean that the page totals have arrived.
    QTRY_VERIFY2_WITH_TIMEOUT(
            shown().books > 0 && shown().chapters > 0,
            qPrintable(page->slotContents[2].text + " | " + page->slotContents[5].text), 30000);
    auto current = shown();
    QCOMPARE(current.chapter, 1);
    // On to the first chapter that is long enough for the turns below.
    for (int step = 0; step < 200 && (current.chapter != 1 || current.chapters < 8); ++step) {
        QVERIFY(turn());
        const auto next = shown();
        QVERIFY(next.book > current.book);
        current = next;
    }
    QCOMPARE(current.chapter, 1);
    QVERIFY(current.book <= current.books && current.chapter <= current.chapters);
    QVERIFY(save("chapter-start"));
    // Forward turns inside the chapter add one page to both numbers.
    for (int step = 0; step < 5; ++step) {
        QVERIFY(turn());
        const auto next = shown();
        QCOMPARE(next.book, current.book + 1);
        QCOMPARE(next.chapter, current.chapter + 1);
        current = next;
    }
    // After a turn the header shows how long it took.
    QVERIFY2(timeForm.match(page->slotContents[1].text).hasMatch(),
             qPrintable(page->slotContents[1].text));
    QVERIFY(!page->slotContents[3].text.contains(QStringLiteral(" ms")));
    QVERIFY(save("chapter-middle"));
    // On to the start of the next chapter. The book page never goes back.
    for (int step = 0; step < 200; ++step) {
        QVERIFY(turn());
        const auto next = shown();
        QVERIFY(next.book > current.book);
        current = next;
        if (current.chapter == 1)
            break;
    }
    QCOMPARE(current.chapter, 1);
    QVERIFY(save("next-chapter"));
    // In debug mode the field list offers both times at its end. The list
    // pages by height, so the two rows can fall on two pages.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationLayout"));
    QVERIFY(fixture.press("navigationLayout"));
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    QVERIFY(fixture.press("headerFooterSlot1"));
    QTRY_VERIFY(fixture.visible("headerFooterChooser"));
    for (const auto field : { Field::PageTurnTime, Field::ChapterLoadTime }) {
        const auto name = "headerFooterField_" + fieldValue(field);
        for (int turns = 0; !fixture.visible(qPrintable(name)) && turns < 10; ++turns)
            QVERIFY(fixture.press("headerFooterFieldsNext"));
        auto *row = qobject_cast<QCheckBox *>(fixture.widget(qPrintable(name)));
        QVERIFY(row && row->isVisible());
        QCOMPARE(row->text(), fieldLabel(field));
        QVERIFY(save("field-list-" + fieldValue(field)));
    }
    QVERIFY(fixture.press("headerFooterFieldsClose"));
}

// A chapter split across EPUB files keeps its chapter count through Hybrid adoption.
void DesktopTests::hybridFooterAfterMarginReflow()
{
    using namespace headerfooter;
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    auto layout = presetLayout(Preset::Default);
    layout.slotFields[1] = Field::BookStatus;
    layout.slotFields[3] = Field::BookPage;
    layout.slotFields[4] = Field::ChapterPage;
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[presetKey] = presetValue(Preset::Custom);
    preferences[customKey] = toJson(layout);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));

    const auto paragraphs = [](int count) {
        const QByteArray text =
                "<p>The reader keeps a place within the chapter while the book reflows. "
                "Each paragraph marks another point within the same section.</p>";
        return test::publisherHtml(text.repeated(count));
    };
    auto files = test::publisherPackage(
            "en", "Split Chapter",
            { { "first.xhtml", paragraphs(12) },
              { "middle.xhtml", paragraphs(85) },
              { "continuation.xhtml", paragraphs(16) },
              { "later.xhtml", paragraphs(160) },
              { "last.xhtml", paragraphs(12) },
              { "nav.xhtml",
                test::publisherHtml("<nav epub:type='toc'><ol>"
                                    "<li><a href='first.xhtml'>First</a></li>"
                                    "<li><a href='middle.xhtml'>Middle</a></li>"
                                    "<li><a href='last.xhtml'>Last</a></li>"
                                    "</ol></nav>") } },
            "<itemref idref='first.xhtml'/><itemref idref='middle.xhtml'/>"
            "<itemref idref='continuation.xhtml'/><itemref idref='later.xhtml'/>"
            "<itemref idref='last.xhtml'/>");
    files["book.opf"].replace("id=\"nav.xhtml\"", "id=\"nav.xhtml\" properties=\"nav\"");
    QVERIFY(writeBook(fixture.directory.path(), "split.epub", files));

    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(500);
    const auto restore = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("split.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY(!fixture.visible("contents") && !fixture.state().value("busy").toBool());
    const auto atContinuation = [&] {
        return fixture.state().value("position").toString().contains("/DocFragment[3]/");
    };
    for (int step = 0; step < 100 && !atContinuation(); ++step)
        QVERIFY(fixture.turnPage(1));
    QVERIFY(atContinuation());

    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    const auto chapterCount = [page] { return page->slotContents[4].text; };
    const auto before = fixture.state();
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationLayout"));
    QVERIFY(fixture.press("navigationLayout"));
    QTRY_VERIFY(fixture.visible("appearanceNarrower"));
    QVERIFY(fixture.press("appearanceNarrower"));
    QTRY_VERIFY(previewSettled(fixture));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && fixture.state().value("margin_pixels") != before.value("margin_pixels"));
    QCOMPARE(fixture.state().value("position"), before.value("position"));
    if (!fixture.state().value("whole_book_ready").toBool())
        QCOMPARE(chapterCount(), strings::get("header_footer.calculating"));

    // The strip is visible, but there is no whole-book progress to poll yet.
    auto *timer = fixture.window.readerWindow()->findChild<QTimer *>("bookStatusTimer");
    QVERIFY(timer && !timer->isActive());
    renderingMode::setBuildQuietMilliseconds(0);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationLayout"));
    auto *status = fixture.widget("menuSession");
    QVERIFY(status && status->accessibleName() != strings::get("reader.counting_pages"));
    // Neither the unresolved chapter field nor opening the menu cancels the
    // grace period. The count must still finish without a turn.
    QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("whole_book_ready").toBool(), 30000);
    QVERIFY(fixture.press("readingPage"));
    QCOMPARE(fixture.state().value("position"), before.value("position"));
    const auto chapter = chapterCount();
    const auto book = page->slotContents[3].text;
    const QRegularExpression count(QStringLiteral("^(\\d+) / (\\d+)$"));
    const auto atPassage = count.match(chapter);
    QVERIFY2(atPassage.hasMatch(), qPrintable(chapter));
    QVERIFY(atPassage.captured(1).toInt() > 1);
    QVERIFY(fixture.turnPage(1));
    const auto afterTurn = count.match(chapterCount());
    QVERIFY2(afterTurn.hasMatch(), qPrintable(chapterCount()));
    QCOMPARE(afterTurn.captured(1).toInt(), atPassage.captured(1).toInt() + 1);
    QCOMPARE(afterTurn.captured(2), atPassage.captured(2));
    QVERIFY(fixture.turnPage(-1));
    QCOMPARE(chapterCount(), chapter);
    QCOMPARE(page->slotContents[3].text, book);
    QCOMPARE(fixture.state().value("position"), before.value("position"));
}

// Opening Chapters starts Hybrid pagination and returns the status label when it finishes.
void DesktopTests::menuCountsPagesWithoutTurn()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QVERIFY(test::writeBook(fixture.directory.path(), "menu-count.epub", test::songbook(300)));
    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(1500);
    const auto restore = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("menu-count.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto position = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    auto *label = qobject_cast<QLabel *>(fixture.widget("menuSession"));
    QVERIFY(label && label->isVisible());
    QVERIFY(label->text().isEmpty());
    QCOMPARE(label->accessibleName(), strings::get("reader.counting_pages"));
    const auto status = label->grab();
    const auto ink = returnInkBounds(status.toImage(), status.rect(), false);
    QVERIFY(!ink.isEmpty());
    QVERIFY(ink.right() < ui::metrics::panel::bluetoothIconSize * status.devicePixelRatio());
    const int expectedHeight =
            qRound(ui::metrics::panel::batteryBodyHeight * status.devicePixelRatio());
    QVERIFY(qAbs(ink.height() - expectedHeight) <= qCeil(2 * status.devicePixelRatio()));
    auto *timer = fixture.window.readerWindow()->findChild<QTimer *>("bookStatusTimer");
    QVERIFY(!timer || !timer->isActive());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(!label->isVisible());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(label->isVisible());
    QVERIFY(fixture.press("navigationChapters"));
    QVERIFY(label->isVisible());

    struct Visibility : QObject
    {
        int shows = 0;

        bool eventFilter(QObject *, QEvent *event) override
        {
            shows += event->type() == QEvent::Show;
            return false;
        }
    } visibility;

    label->installEventFilter(&visibility);
    const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(fixture.window.readerWindow()->grab().save(output + "/counting-pages.png"));
    }
    QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("whole_book_ready").toBool(), 60000);
    QCOMPARE(fixture.state().value("position"), position);
    QTRY_VERIFY_WITH_TIMEOUT(!label->isVisible(), 10000);
    QCOMPARE(visibility.shows, 0);
}

// The Book status field shows the last turn time and fast with the
// background layout's progress in Hybrid, then full with how long the
// whole book took. It follows the build every 5 seconds while it is in a
// shown header or footer, and only then.
void DesktopTests::headerFooterBookStatus()
{
    using namespace headerfooter;
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QVERIFY(test::writeBook(fixture.directory.path(), "links.epub", test::linkBook()));
    const auto path = fixture.directory.filePath("links.epub");
    auto layout = presetLayout(Preset::Default);
    layout.slotFields.fill(Field::Nothing);
    layout.slotFields[1] = Field::BookStatus;
    layout.uppercase[1] = false;
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[presetKey] = presetValue(Preset::Custom);
    preferences[customKey] = toJson(layout);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(0);
    const auto restore = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = fixture.window.readerWindow();
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    const auto status = [page] { return page->slotContents[1].text; };
    auto *timer = reader->findChild<QTimer *>("bookStatusTimer");
    QVERIFY(timer && timer->isActive());
    QCOMPARE(timer->interval(), 5000);
    // A website prompt covers the strip before the reader starts the count.
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto website = fixture.linkPoint(path, "website");
    QVERIFY(website.x() >= 0);
    QVERIFY(fixture.hold(page, website));
    QTRY_VERIFY(fixture.visible("browserConfirmation"));
    QTRY_VERIFY(!timer->isActive());
    QVERIFY(fixture.press("linkNo"));
    QTRY_VERIFY(timer->isActive());

    // Keep the build at its first reported percentage until the status
    // timer has had a chance to show it.
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    const auto gate = std::make_shared<EngineGate>();
    auto *worker = engineWorkerForIdle()->thread();
    auto *gui = QThread::currentThread();
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    setDiagnosticObserver([gate, worker, gui](const QJsonObject &event) {
        if (event.value("event") == "operation-start" && event.value("operation") == "engine-open"
            && QThread::currentThread() != worker && QThread::currentThread() != gui
            && !gate->entered.exchange(true))
            gate->release.acquire();
    });
    const auto releaseBuild = qScopeGuard([gate] {
        gate->release.release();
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    for (int turn = 0; turn < 3; ++turn)
        QVERIFY(fixture.turnPage(1));
    QTRY_VERIFY_WITH_TIMEOUT(gate->entered.load(), 10000);
    const QRegularExpression progress(
            QStringLiteral("^turn: \\d+ms \\| layout: fast \\(([1-9]|[1-9]\\d)%\\)$"));
    QTRY_VERIFY_WITH_TIMEOUT(progress.match(status()).hasMatch(), 10000);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!timer->isActive());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(timer->isActive());
    gate->release.release();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("whole_book_ready").toBool(), 30000);
    for (int turn = 0; turn < 10 && fixture.state().contains("book_fraction"); ++turn)
        QVERIFY(fixture.turnPage(turn % 2 ? -1 : 1));
    QVERIFY2(QRegularExpression(
                     QStringLiteral("^turn: \\d+ms \\| layout: full \\(\\d+(\\.\\d)?s\\)$"))
                     .match(status())
                     .hasMatch(),
             qPrintable(status()));
    QVERIFY(!timer->isActive());
    reader->close();
    QTRY_VERIFY(fixture.window.idle());

    // Select the first Book status field while the menu covers the strip.
    layout.slotFields[1] = Field::BookPage;
    preferences[customKey] = toJson(layout);
    preferences["debug_mode"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    QVERIFY(test::writeBook(fixture.directory.path(), "songs.epub", test::songbook(60)));
    gate->entered = false;
    fixture.window.openBook(fixture.directory.filePath("songs.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    reader = fixture.window.readerWindow();
    timer = reader->findChild<QTimer *>("bookStatusTimer");
    QVERIFY(!timer || !timer->isActive());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLayout"));
    QVERIFY(fixture.press("headerFooter"));
    QVERIFY(fixture.press("headerFooterSlot1"));
    for (int i = 0; i < 10 && !fixture.visible("headerFooterField_book_status"); ++i)
        QVERIFY(fixture.press("headerFooterFieldsNext"));
    QVERIFY(fixture.press("headerFooterField_book_status"));
    QTRY_VERIFY(!fixture.visible("headerFooterChooser"));
    QVERIFY(fixture.press("headerFooterClose"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY_WITH_TIMEOUT(gate->entered.load(), 10000);
    timer = reader->findChild<QTimer *>("bookStatusTimer");
    QVERIFY(timer && timer->isActive());
}

// The visible chapter count needs the whole layout when the contents omit the notes.
void DesktopTests::headerFooterChapterCountsWithoutMenu()
{
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    const auto vertical = [](const QByteArray &body) {
        return "<html xmlns='http://www.w3.org/1999/xhtml' xml:lang='ja'><head>"
               "<style>body{writing-mode:vertical-rl}</style></head><body>"
                + body + "</body></html>";
    };
    test::EpubPackage package("Vertical Japanese with notes", "ja");
    package.version = "3.0";
    package.spine = { "vertical.xhtml", "notes.xhtml" };
    package.spineAttributes = "page-progression-direction='rtl'";
    auto files = test::epub(
            { { "vertical.xhtml",
                vertical(QByteArray("<p>これは縦書きの日本語です。</p>").repeated(60)) },
              { "notes.xhtml", vertical("<p>これは注です。</p>") },
              { "nav.xhtml",
                "<html xmlns='http://www.w3.org/1999/xhtml' "
                "xmlns:epub='http://www.idpf.org/2007/ops'><body><nav epub:type='toc'><ol>"
                "<li><a href='vertical.xhtml'>縦書き</a></li></ol></nav></body></html>" } },
            package);
    files["book.opf"].replace("id='nav-xhtml'", "id='nav-xhtml' properties='nav'");
    QVERIFY(writeBook(fixture.directory.path(), "vertical-notes.epub", files));
    const auto path = qEnvironmentVariable("KOBALT_CHAPTER_COUNT_BOOK",
                                           fixture.directory.filePath("vertical-notes.epub"));
    const auto requested = qEnvironmentVariable("KOBALT_CHAPTER_COUNT_POSITION");
    renderingMode::setOverride(2);
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path, requested);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    const auto position = fixture.state().value("position");
    QVERIFY2(requested.isEmpty() || position.toString().startsWith(requested),
             qPrintable(position.toString()));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("whole_book_ready").toBool(), 15000);
    QTRY_VERIFY(QRegularExpression(QStringLiteral("\\d+"))
                        .match(page->slotContents[3].text)
                        .hasMatch());
    QCOMPARE(fixture.state().value("position"), position);
}

// In Hybrid, a book reopened without its whole-book layout shows its
// estimated pages without a page turn. Once the whole book is laid out,
// the exact count shows without a turn too.
void DesktopTests::headerFooterCountsWithoutTurn()
{
    using namespace headerfooter;
    Fixture fixture;
    QVERIFY(fixture.prepared);
    // Fewer spine items than a whole-book record holds, so that the
    // whole book gives every item its exact pages.
    QVERIFY(test::writeBook(fixture.directory.path(), "songs.epub", test::songbook(300)));
    const auto path = fixture.directory.filePath("songs.epub");
    auto layout = presetLayout(Preset::Default);
    layout.slotFields[3] = Field::BookPage;
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[presetKey] = presetValue(Preset::Custom);
    preferences[customKey] = toJson(layout);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    renderingMode::setOverride(2);
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    const QRegularExpression pageForm(QStringLiteral("^\\d+ / ~?\\d+$"));
    const auto settled = [&fixture] { return !fixture.state().value("busy").toBool(); };
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 300000);
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QTRY_VERIFY_WITH_TIMEOUT(settled(), 300000);
    QTest::keyClick(&fixture.window, Qt::Key_PageDown);
    QTRY_VERIFY2_WITH_TIMEOUT(pageForm.match(page->slotContents[3].text).hasMatch(),
                              qPrintable(page->slotContents[3].text), 300000);
    QVERIFY2(fixture.state().contains("book_fraction"), "The whole book was laid out already");
    // Close before the whole book is laid out, then open the book again.
    fixture.window.readerWindow()->close();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 300000);
    fixture.window.openBook(path);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 300000);
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    const auto shown = [page] { return page->slotContents[3].text; };
    QStringList seen{ shown() };
    QElapsedTimer waited;
    waited.start();
    while (waited.elapsed() < 120000 && !pageForm.match(shown()).hasMatch()) {
        if (seen.last() != shown())
            seen.append(shown());
        QTest::qWait(50);
    }
    seen.append(shown());
    QVERIFY2(pageForm.match(shown()).hasMatch(), qPrintable(seen.join(" / ")));
    // Reading starts the build of the whole book. Once it is laid out,
    // the page field shows the exact count without another turn.
    // Turns keep the count going, as in Book status, until the build is
    // ready. The turn after that would show the whole book.
    QElapsedTimer sinceTurn;
    sinceTurn.start();
    waited.restart();
    QTest::keyClick(&fixture.window, Qt::Key_PageDown);
    const QRegularExpression exact(QStringLiteral("^\\d+ / \\d+$"));
    while (waited.elapsed() < 120000 && !exact.match(shown()).hasMatch()) {
        if (sinceTurn.elapsed() > 3000 && settled()) {
            QTest::keyClick(&fixture.window, Qt::Key_PageDown);
            sinceTurn.restart();
        }
        QTest::qWait(50);
    }

    waited.restart();
    while (waited.elapsed() < 30000 && !exact.match(shown()).hasMatch()) {
        if (seen.last() != shown())
            seen.append(shown());
        QTest::qWait(50);
    }
    seen.append(shown());
    qInfo() << "Page field after reopening:" << seen;
    QVERIFY2(exact.match(shown()).hasMatch(), qPrintable(seen.join(" / ")));
    // The count came before a turn showed the whole book.
    QVERIFY(fixture.state().contains("book_fraction"));
}

// Hiding Layout also hides the Header and footer sheet, also before any
// slot was opened, when the field chooser does not exist yet.
void DesktopTests::headerFooterSheetHidesWithLayout()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLayout"));
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    auto *reader = fixture.window.readerWindow();
    QVERIFY(!reader->findChild<QWidget *>("headerFooterChooser"));
    // The Layout sheet is the reader's child that holds the Header and
    // footer row.
    auto *layout = fixture.widget("headerFooter");
    while (layout && layout->parentWidget() != reader)
        layout = layout->parentWidget();
    QVERIFY(layout);
    layout->hide();
    QTRY_VERIFY(!fixture.visible("headerFooterView"));
}

void DesktopTests::headerFooterDismissal_data()
{
    bookmarks_data();
}

void DesktopTests::headerFooterDismissal()
{
    QFETCH(bool, dark);
    Fixture fixture(dark);
    QVERIFY(fixture.prepared);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(0);
    fixture.window.resize(1000, 1600);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationLayout"));
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    QVERIFY(fixture.press("stripFontPicker"));
    QTRY_VERIFY(fixture.visible("settingsFontPopup"));
    QVERIFY(!fixture.visible("settingsPanel"));
    auto *list = static_cast<ui::RadioList *>(fixture.widget("settingsFontChoices"));
    ui::DescribedOption *option = nullptr;
    for (auto *row : list->options()) {
        if (row->isVisible() && row->isEnabled() && !kobalt::reader::fontChoiceFamily(row).isEmpty()
            && kobalt::reader::fontChoiceFamily(row) != ui::headerFooterFont().family()) {
            option = row;
            break;
        }
    }
    QVERIFY(option);
    const auto family = kobalt::reader::fontChoiceFamily(option);
    QVERIFY(fixture.click(option));
    QTRY_VERIFY(!fixture.visible("settingsFontPopup") && fixture.visible("headerFooterView"));
    QTRY_COMPARE(ui::headerFooterFont().family(), family);
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                         .value("header_footer_font_face")
                         .toString(),
                 family);
    QVERIFY(fixture.press("headerFooterClose"));
    QTRY_VERIFY(!fixture.visible("headerFooterView"));
    QVERIFY(fixture.press("headerFooter"));
    QTRY_VERIFY(fixture.visible("headerFooterView"));
    QVERIFY(previewBodyLineCount(fixture.widget("headerFooterCustomMap")) >= 2);
    QVERIFY(fixture.press("stripFontPicker"));
    QTRY_VERIFY(fixture.visible("settingsFontPopup"));
    auto *selected = static_cast<ui::RadioList *>(fixture.widget("settingsFontChoices"));
    QVERIFY(std::any_of(selected->options().cbegin(), selected->options().cend(), [&](auto *row) {
        return row->isChecked() && kobalt::reader::fontChoiceFamily(row) == family;
    }));
    QVERIFY(fixture.press("settingsFontChoice0"));
    QTRY_COMPARE(ui::headerFooterFont().family(), ui::defaultHeaderFooterFontFamily());
    QTRY_COMPARE(storage::readJson(fixture.paths.preferences())
                         .value("header_footer_font_face")
                         .toString(),
                 QString());
    QVERIFY(fixture.visible("headerFooterView"));
    const auto position = fixture.state().value("position");

    auto *screenshot = fixture.window.findChild<QPushButton *>("desktopScreenshot");
    QVERIFY(screenshot && screenshot->isVisible());
    {
        // Exercise the real toolbar click without writing to the user's
        // Desktop. Use the same capture method with a temporary directory.
        const QSignalBlocker blocked(screenshot);
        QTest::mouseClick(screenshot, Qt::LeftButton);
    }
    QVERIFY(fixture.visible("headerFooterView"));
    QTemporaryDir captures;
    QVERIFY(captures.isValid());
    QString error;
    const auto captured = fixture.window.saveScreenshot(captures.path(), &error);
    QVERIFY2(!captured.isEmpty(), qPrintable(error));
    QVERIFY(!QImage(captured).isNull());
    QVERIFY(fixture.visible("headerFooterView"));
    auto *frame = fixture.window.findChild<QWidget *>("desktopPreviewToolbar");
    QTest::mouseClick(frame, Qt::LeftButton, Qt::NoModifier, QPoint(1, 1));
    QVERIFY(fixture.visible("headerFooterView"));
    QTest::mouseClick(&fixture.window, Qt::LeftButton, Qt::NoModifier, QPoint(1, 1));
    QVERIFY(fixture.visible("headerFooterView"));

    auto *view = fixture.widget("headerFooterView");
    QCOMPARE(view->geometry(), fixture.window.readerWindow()->rect());
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(fixture.press("headerFooterPreset_alternative_a"));
    QTRY_COMPARE(fixture.state().value("header_footer_preset").toString(),
                 QString("alternative_a"));
    QVERIFY(fixture.visible("headerFooterView"));
    QVERIFY(fixture.press("headerFooterClose"));
    QTRY_VERIFY(!fixture.visible("headerFooterView"));
    QVERIFY(fixture.visible("headerFooter"));
}
