#include "ui/controls/page_scrubber.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// The six-inch reader in the light theme, at 100% and at 150% interface
// text. The "-large" tag makes the Fixture pick 150%.
// Checks that Hybrid rendering builds the whole book in a quiet moment and switches on a page turn that idle time prepared.
void DesktopTests::hybridCountsPages()
{
    using namespace headerfooter;
    for (const int mode : { 2, 1 }) {
        Fixture fixture(false);
        QVERIFY(fixture.prepared);
        auto layout = presetLayout(Preset::Default);
        layout.slotFields = { Field::BookTitle, Field::Nothing, Field::BookPage,
                              Field::Chapter,   Field::Nothing, Field::ChapterPage };
        auto preferences = storage::readJson(fixture.paths.preferences());
        preferences[presetKey] = presetValue(Preset::Custom);
        preferences[customKey] = toJson(layout);
        QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
        renderingMode::setOverride(mode);
        // A quiet time that the test can wait for.
        const int quiet = renderingMode::buildQuietMilliseconds();
        renderingMode::setBuildQuietMilliseconds(400);
        const auto restore = qScopeGuard([quiet] {
            renderingMode::setOverride(-1);
            renderingMode::setBuildQuietMilliseconds(quiet);
        });
        QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
        auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
        QVERIFY(page);
        const auto estimated = [&] { return page->slotContents[2].text.contains('~'); };
        // The cover uses its own label while the main-text count is estimated.
        QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("rough_pages_estimated").toBool(), 10000);
        QTRY_VERIFY(page->slotContents[2].text.contains("I"));
        for (int turn = 0; turn < 4; ++turn) {
            const auto before = fixture.state().value("position").toString();
            test::skipPageTurnWindow();
            fixture.window.readerWindow()->pageButton(1);
            const bool turned = QTest::qWaitFor(
                    [&] {
                        return !fixture.state().value("busy").toBool()
                                && fixture.state().value("position").toString() != before;
                    },
                    5000);
            QVERIFY2(turned,
                     qPrintable(QString("mode %1 turn %2: busy %3, chapter mode %4, page %5 "
                                        "of %6, at %7")
                                        .arg(mode)
                                        .arg(turn)
                                        .arg(fixture.state().value("busy").toBool())
                                        .arg(fixture.state().contains("book_fraction"))
                                        .arg(fixture.state().value("page").toInt())
                                        .arg(fixture.state().value("pages").toInt())
                                        .arg(before)));
        }
        if (mode == 2) {
            // The build starts only after a quiet moment. Quick page
            // turns do not start it: the reader stays in the chapter.
            // The engine worker sends some of these events.
            std::atomic_bool ready{ false };
            std::atomic_int preparedTurns{ 0 };
            QMutex swapMutex;
            QJsonObject swapRender;
            QTemporaryDir logs;
            QVERIFY(logs.isValid());
            initializeDiagnostics(logs.path());
            pauseDiagnostics(false);
            setDiagnosticObserver([&](const QJsonObject &event) {
                const auto name = event.value("event").toString();
                if (name == QLatin1String("full-document-ready"))
                    ready = true;
                if (name == QLatin1String("engine-work-end")
                    && event.value("work") == QLatin1String("Whole-book turn")
                    && event.value("completed").toBool())
                    ++preparedTurns;
                if (name == QLatin1String("render-end")
                    && event.value("book_fraction").toDouble() < 0) {
                    QMutexLocker lock(&swapMutex);
                    if (swapRender.isEmpty())
                        swapRender = event;
                }
            });
            const auto quietLog = qScopeGuard([] {
                setDiagnosticObserver({});
                pauseDiagnostics(true);
            });
            const auto turnOne = [&] {
                const auto before = fixture.state().value("position").toString();
                test::skipPageTurnWindow();
                fixture.window.readerWindow()->pageButton(1);
                return QTest::qWaitFor(
                        [&] {
                            return !fixture.state().value("busy").toBool()
                                    && fixture.state().value("position").toString() != before;
                        },
                        5000);
            };
            for (int turn = 0; turn < 6; ++turn)
                QVERIFY(turnOne());
            QVERIFY(!ready);
            QVERIFY(fixture.state().contains("book_fraction"));
            // Left alone, the reader builds the whole book. The switch
            // rides on the next page turn: that turn still turns one
            // page, and from then on the reader shows the document of
            // the whole book.
            if (!fixture.visible("navigationChapters"))
                QVERIFY(fixture.press("readingPage"));
            QVERIFY(fixture.press("navigationChapters"));
            QTRY_VERIFY(fixture.visible("contentsPosition"));
            QTRY_VERIFY_WITH_TIMEOUT(ready, 15000);
            QVERIFY(fixture.visible("contentsPosition"));
            QVERIFY(fixture.press("contentsClose"));
            QVERIFY(fixture.state().contains("book_fraction"));
            // The turn that is already on its way when the document
            // becomes ready stays in the chapter; the one after it
            // switches. Idle time prepares the switch before each turn.
            bool whole = false;
            for (int turn = 0; turn < 3 && !whole; ++turn) {
                QTRY_VERIFY_WITH_TIMEOUT(preparedTurns > turn, 10000);
                QVERIFY(turnOne());
                whole = !fixture.state().contains("book_fraction");
            }
            QVERIFY(whole);
            {
                // The switch drew no page and found the changed
                // rectangle that idle time prepared.
                QMutexLocker lock(&swapMutex);
                QVERIFY(!swapRender.isEmpty());
                QVERIFY2(swapRender.value("image_cached").toBool(),
                         QJsonDocument(swapRender).toJson().constData());
                QVERIFY2(swapRender.value("damage_prepared").toBool(),
                         QJsonDocument(swapRender).toJson().constData());
            }
            QTRY_VERIFY2(!estimated(), qPrintable(page->slotContents[2].text));
            QVERIFY(!fixture.state().value("rough_pages_estimated").toBool());
            QVERIFY(!page->slotContents[5].text.contains('~'));
            QCOMPARE(opened.count(), 1);
            // The next turn is an ordinary turn of the whole book.
            const int shown = fixture.state().value("page").toInt();
            test::skipPageTurnWindow();
            fixture.window.readerWindow()->pageButton(1);
            QTRY_COMPARE_WITH_TIMEOUT(fixture.state().value("page").toInt(), shown + 1, 5000);
            // Two searches immediately after the switch must use the new
            // query and navigate to its result. The phrases are in
            // different chapters of Type Tester.
            for (const auto *text : { "kerning", "characteristically brief" }) {
                if (!fixture.visible("readingMenuSearchOpen"))
                    QVERIFY(fixture.press("readingPage"));
                QTRY_VERIFY(fixture.visible("readingMenuSearchOpen"));
                QVERIFY(fixture.press("readingMenuSearchOpen"));
                QTRY_VERIFY(fixture.visible("searchQuery"));
                auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
                QVERIFY(query);
                query->setText(QString::fromLatin1(text));
                QVERIFY(fixture.press("searchSubmit"));
                auto *status = qobject_cast<QLabel *>(fixture.widget("searchStatus"));
                QVERIFY(status);
                QTRY_VERIFY_WITH_TIMEOUT(!status->text().contains("Searching", Qt::CaseInsensitive),
                                         30000);
                const auto before = fixture.state().value("position").toString();
                QVERIFY(fixture.pressSearchResult());
                QTRY_VERIFY_WITH_TIMEOUT(
                        !fixture.state().value("busy").toBool() && !fixture.visible("search")
                                && fixture.state().value("position").toString() != before,
                        10000);
                QVERIFY(!fixture.state().contains("book_fraction"));
            }
            // Another text size in the menu goes back to the chapter
            // instead of laying out the whole book again.
            const int size = fixture.state().value("font_pixels").toInt();
            QVERIFY(fixture.press("readingPage"));
            QTRY_VERIFY(fixture.visible("navigationText"));
            QVERIFY(fixture.press("navigationText"));
            QTRY_VERIFY(fixture.visible("appearanceLarger"));
            QVERIFY(fixture.press("appearanceLarger"));
            QVERIFY(fixture.press("readingPage"));
            QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool()
                                             && fixture.state().value("font_pixels").toInt() > size,
                                     30000);
            QVERIFY(fixture.state().contains("book_fraction"));
            QTRY_VERIFY_WITH_TIMEOUT(estimated(), 10000);
        } else {
            // Fast never counts: the idle work ends and the mark stays.
            QTest::qWait(100);
            QVERIFY2(estimated(), qPrintable(page->slotContents[2].text));
        }
    }
}

// Search stays open while Hybrid replaces estimated book pages with exact ones.
void DesktopTests::hybridSearchPages_data()
{
    QTest::addColumn<int>("columns");
    QTest::addColumn<int>("before");
    QTest::addColumn<bool>("visitBeforeCount");
    QTest::newRow("portrait") << 1 << 4 << false;
    QTest::newRow("odd") << 2 << 3 << false;
    QTest::newRow("even") << 2 << 4 << false;
    QTest::newRow("visiting-hit") << 1 << 4 << true;
}

void DesktopTests::hybridSearchPages()
{
    QFETCH(int, columns);
    QFETCH(int, before);
    QFETCH(bool, visitBeforeCount);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setOverride(2);
    renderingMode::setBuildQuietMilliseconds(2500);
    const auto restore = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    QVERIFY(writeBook(fixture.directory.path(), "pairs.epub", columnPairsBook(before)));
    if (columns == 2) {
        auto prefs = storage::readJson(fixture.paths.preferences());
        prefs["two_columns_landscape"] = true;
        QVERIFY(storage::writeJson(fixture.paths.preferences(), prefs));
        fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(2);
        fixture.window.findChild<QAction *>("desktopRotateDevice")->trigger();
    }
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("pairs.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("columns").toInt(), columns);
    const auto position = [&] { return fixture.state().value("position").toString(); };
    const QRegularExpression third("DocFragment\\[2\\]/body(?:\\[1\\])?/p\\[3\\]");
    for (int i = 0; i < 9 && !third.match(position()).hasMatch(); ++i) {
        const auto prior = position();
        test::skipPageTurnWindow();
        fixture.window.readerWindow()->pageButton(1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool() && position() != prior);
    }
    QVERIFY(third.match(position()).hasMatch());
    const auto start = position();
    if (!fixture.visible("readingMenuControlsTop"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSearchOpen"));
    QVERIFY(fixture.press("readingMenuSearchOpen"));
    QTRY_VERIFY(fixture.visible("searchQuery"));
    auto *query = qobject_cast<QLineEdit *>(fixture.widget("searchQuery"));
    QVERIFY(query);
    query->setText("Second 6.");
    QVERIFY(fixture.press("searchSubmit"));
    QTRY_VERIFY(fixture.visible("searchResult0") && fixture.searchResultsReady());
    QVERIFY(!fixture.state().value("whole_book_ready").toBool());
    auto visitHit = [&] {
        QVERIFY(fixture.pressSearchResult());
        QTRY_VERIFY(!fixture.state().value("busy").toBool() && position() != start);
    };
    if (visitBeforeCount)
        visitHit();
    renderingMode::setBuildQuietMilliseconds(0);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("whole_book_ready").toBool(), 15000);
    const auto origin = [&] {
        return fixture.widget("searchOriginalLocation")->property("text").toString();
    };
    const auto result = [&] { return fixture.widget("searchResult0")->accessibleName(); };
    const auto expectedOrigin = QString("Page %1").arg((before + 2) / columns + 1);
    const auto expectedHit = QString("Page %1: Second 6.").arg((before + 6) / columns + 1);
    if (!visitBeforeCount) {
        QTRY_COMPARE(origin(), expectedOrigin);
        QTRY_COMPARE(result(), expectedHit);
        QCOMPARE(query->text(), QString("Second 6."));
        QCOMPARE(position(), start);
        visitHit();
    }
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(fixture.visible("searchOriginal") && fixture.searchResultsReady());
    QTRY_COMPARE(origin(), expectedOrigin);
    QTRY_COMPARE(result(), expectedHit);
    QVERIFY(fixture.press("searchOriginal"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool() && !fixture.visible("search"));
    QCOMPARE(fixture.state().value("rough_page").toInt(fixture.state().value("page").toInt() + 1),
             (before + 2) / columns + 1);
}

// Checks that every two-column turn in Hybrid shows the next two columns,
// also where the whole book pairs the columns otherwise than the chapter.
void DesktopTests::hybridColumnPairs_data()
{
    QTest::addColumn<int>("before");
    QTest::newRow("odd") << 3;
    QTest::newRow("even") << 4;
}

void DesktopTests::hybridColumnPairs()
{
    QFETCH(int, before);
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    QVERIFY(writeBook(fixture.directory.path(), "column-pairs.epub", columnPairsBook(before)));
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences["two_columns_landscape"] = true;
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(400);
    const auto restore = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(2);
    auto *rotate = fixture.window.findChild<QAction *>("desktopRotateDevice");
    QVERIFY(rotate);
    rotate->trigger();
    std::atomic_bool ready{ false };
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == QLatin1String("full-document-ready"))
            ready = true;
    });
    const auto quietLog = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.path() + "/column-pairs.epub");
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QTRY_COMPARE(fixture.state().value("columns").toInt(), 2);
    // The paragraph that starts the screen, counted in the second chapter.
    const auto column = [&] {
        const auto position = fixture.state().value("position").toString();
        const auto match =
                QRegularExpression(R"(DocFragment\[2\]/body(?:\[1\])?/p\[(\d+)\])").match(position);
        return match.hasMatch() ? match.captured(1).toInt() : -1;
    };
    const auto turn = [&] {
        const auto previous = fixture.state().value("position").toString();
        test::skipPageTurnWindow();
        fixture.window.readerWindow()->pageButton(1);
        return QTest::qWaitFor(
                [&] {
                    return !fixture.state().value("busy").toBool()
                            && fixture.state().value("position").toString() != previous;
                },
                5000);
    };
    for (int screen = 0; screen < 8 && column() != 1; ++screen)
        QVERIFY(turn());
    QVERIFY2(column() == 1, qPrintable(fixture.state().value("position").toString()));
    // The whole book is built for a reader who turned three pages.
    QVERIFY(turn());
    QCOMPARE(column(), 3);
    QVERIFY(fixture.state().contains("book_fraction"));
    // The worker reports the layout before the reader can adopt it.
    // Turning before the reader receives it cancels that update.
    QTRY_VERIFY_WITH_TIMEOUT(ready && fixture.state().value("whole_book_ready").toBool(), 15000);
    QVERIFY(fixture.state().contains("book_fraction"));
    for (int screen = 0; screen < 5; ++screen) {
        const int first = column();
        QVERIFY(turn());
        QVERIFY2(column() == first + 2,
                 qPrintable(QString("turn %1 went from paragraph %2 to %3, chapter mode %4")
                                    .arg(screen)
                                    .arg(first)
                                    .arg(column())
                                    .arg(fixture.state().contains("book_fraction"))));
        // Matching pairs switch on the first turn. Shifted pairs stay in the chapter.
        const bool whole = !fixture.state().contains("book_fraction");
        QCOMPARE(whole, before % 2 == 0);
    }
}

void DesktopTests::hybridReopensCounted_data()
{
    QTest::addColumn<int>("slicePages");
    QTest::addColumn<bool>("suspend");
    QTest::newRow("whole-chapters") << 0 << false;
    QTest::newRow("slices") << 2 << false;
    QTest::newRow("suspended-whole-chapters") << 0 << true;
    QTest::newRow("suspended-slices") << 2 << true;
}

void DesktopTests::hybridNavigateHandoff_data()
{
    QTest::addColumn<bool>("alreadyReady");
    QTest::addColumn<bool>("turn");
    QTest::addColumn<bool>("touch");
    QTest::newRow("while-counting") << false << false << false;
    QTest::newRow("default-after-count") << true << false << false;
    QTest::newRow("thumbnail") << false << true << true;
    QTest::newRow("page-button") << false << true << false;
}

// Navigate adopts the finished layout without a turn and scrubs without moving the reader.
void DesktopTests::hybridNavigateHandoff()
{
    QFETCH(bool, alreadyReady);
    QFETCH(bool, turn);
    QFETCH(bool, touch);
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    if (touch || alreadyReady) {
        // An older profile can still contain the retired page jump setting.
        auto preferences = storage::readJson(fixture.paths.preferences());
        if (touch)
            preferences["navigation_bar_buttons"] = "pages";
        if (alreadyReady)
            preferences["default_menu_view"] = "seek";
        QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    }
    renderingMode::setOverride(2);
    const auto quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(alreadyReady ? 400 : 2500);
    const auto restore = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *reader = fixture.window.readerWindow();
    for (int i = 0; i < 4; ++i) {
        const auto before = fixture.state().value("position");
        test::skipPageTurnWindow();
        reader->pageButton(1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool()
                    && fixture.state().value("position") != before);
    }
    if (alreadyReady)
        QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("whole_book_ready").toBool(), 15000);
    QVERIFY(fixture.state().contains("book_fraction"));
    auto origin = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    if (!alreadyReady)
        QVERIFY(fixture.press("navigationSeek"));
    auto *navigate = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(navigate);
    if (!alreadyReady) {
        QTRY_VERIFY(navigate->previewReady());
        QVERIFY(fixture.visible("bookPositionIndicator"));
        if (!turn) {
            // A chapter drag that spans the handoff must not commit a stale
            // chapter or move the newly available whole-book slider.
            auto *track = fixture.widget("bookPositionIndicator");
            QTest::mousePress(track, Qt::LeftButton, Qt::NoModifier,
                              QPoint(track->width() - 2, track->height() / 2));
            QVERIFY(fixture.widget("previewChapterCaption")
                            ->accessibleName()
                            .startsWith("EPILOGUE"));
            QCOMPARE(fixture.state().value("position"), origin);
        }
    }
    if (turn) {
        if (touch) {
            auto *next = fixture.widget("previewNextPage");
            QVERIFY(next && next->isVisible());
            QVERIFY(fixture.click(next, { 10, next->height() / 2 }));
        } else {
            test::skipPageTurnWindow();
            reader->pageButton(1);
        }
        QTRY_VERIFY(!fixture.state().value("busy").toBool()
                    && fixture.state().value("position") != origin);
        origin = fixture.state().value("position");
        QVERIFY(navigate->isVisible());
        QTRY_VERIFY(navigate->previewReady());
    }
    renderingMode::setBuildQuietMilliseconds(0);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().contains("book_fraction"), 15000);
    QCOMPARE(fixture.state().value("position"), origin);
    QVERIFY(navigate->isVisible());
    QTRY_VERIFY(navigate->previewReady());
    QVERIFY(!fixture.visible("bookPositionIndicator"));
    if (!turn && !alreadyReady) {
        auto *track = fixture.widget("bookPositionIndicator");
        QTest::mouseRelease(track, Qt::LeftButton, Qt::NoModifier,
                            QPoint(track->width() - 2, track->height() / 2));
        QVERIFY(!fixture.state().value("busy").toBool());
        QCOMPARE(fixture.state().value("position"), origin);
    }
    QVERIFY(fixture.visible("bookPosition"));
    const int readingPage = fixture.state().value("page").toInt();
    const auto readingPosition = fixture.state().value("position");
    QCOMPARE(navigate->selectedPage(), readingPage);
    reader->pageButton(1);
    QTRY_COMPARE(navigate->selectedPage(), readingPage + 1);
    QTRY_VERIFY(navigate->previewReady());
    QCOMPARE(fixture.state().value("position"), readingPosition);
    auto *slider = navigate->slider();
    QVERIFY(fixture.click(slider, { slider->width() * 3 / 4, slider->height() / 2 }));
    QTRY_VERIFY(navigate->selectedPage() > readingPage + 1 && navigate->previewReady());
    QCOMPARE(fixture.state().value("position"), readingPosition);
}

// Closing releases the layout. Hybrid restores whole-book page numbers
// from disk, even when the saved page is past the first slice.
void DesktopTests::hybridReopensCounted()
{
    using namespace headerfooter;
    QFETCH(int, slicePages);
    QFETCH(bool, suspend);
    const auto previousPages = qgetenv("KOBALT_CHAPTER_PAGES");
    if (slicePages > 0)
        qputenv("KOBALT_CHAPTER_PAGES", QByteArray::number(slicePages));
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    auto layout = presetLayout(Preset::Default);
    layout.slotFields = { Field::BookTitle, Field::Nothing, Field::BookPage,
                          Field::Chapter,   Field::Nothing, Field::ChapterPage };
    auto preferences = storage::readJson(fixture.paths.preferences());
    preferences[presetKey] = presetValue(Preset::Custom);
    preferences[customKey] = toJson(layout);
    QVERIFY(storage::writeJson(fixture.paths.preferences(), preferences));
    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(400);
    const auto restore = qScopeGuard([quiet, previousPages] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
        if (previousPages.isNull())
            qunsetenv("KOBALT_CHAPTER_PAGES");
        else
            qputenv("KOBALT_CHAPTER_PAGES", previousPages);
    });
    // The worker finishes the layout before it prepares the next turn.
    // Turning on the first notification can cancel that preparation.
    const auto ready = std::make_shared<std::atomic_bool>(false);
    const auto prepared = std::make_shared<std::atomic_int>(0);
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    setDiagnosticObserver([ready, prepared](const QJsonObject &event) {
        if (event.value("event") == QLatin1String("full-document-ready"))
            *ready = true;
        if (event.value("event") == QLatin1String("engine-work-end")
            && event.value("work") == QLatin1String("Whole-book turn")
            && event.value("completed").toBool())
            ++*prepared;
    });
    const auto quietLog = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    const auto turnOne = [&] {
        const auto before = fixture.state().value("position").toString();
        test::skipPageTurnWindow();
        fixture.window.readerWindow()->pageButton(1);
        return QTest::qWaitFor(
                [&] {
                    return !fixture.state().value("busy").toBool()
                            && fixture.state().value("position").toString() != before;
                },
                5000);
    };
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    // Into the middle of a chapter of more than one slice.
    for (int turn = 0; turn < 8; ++turn)
        QVERIFY(turnOne());
    QTRY_VERIFY_WITH_TIMEOUT(ready->load(), 15000);
    bool whole = false;
    for (int turn = 0; turn < 3 && !whole; ++turn) {
        QTRY_VERIFY_WITH_TIMEOUT(prepared->load() > turn, 10000);
        QVERIFY(turnOne());
        whole = !fixture.state().contains("book_fraction");
    }
    QVERIFY(whole);
    // Past the first slice of the chapter, which ends after the nominal
    // slice size.
    for (int turn = 0; turn < 2; ++turn)
        QVERIFY(turnOne());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    // The book page and the chapter page of the whole book, here and on
    // the next pages.
    const int more = 5;
    QStringList bookPages{ page->slotContents[2].text }, chapterPages{ page->slotContents[5].text };
    for (int turn = 0; turn < more; ++turn) {
        QVERIFY(turnOne());
        bookPages.append(page->slotContents[2].text);
        chapterPages.append(page->slotContents[5].text);
    }
    for (int turn = 0; turn < more; ++turn) {
        const auto before = fixture.state().value("position").toString();
        test::skipPageTurnWindow();
        fixture.window.readerWindow()->pageButton(-1);
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool()
                                         && fixture.state().value("position").toString() != before,
                                 5000);
    }
    QCOMPARE(page->slotContents[2].text, bookPages.first());
    QVERIFY2(!bookPages.first().contains('~'), qPrintable(bookPages.first()));

    const auto position = fixture.state().value("position").toString();
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    if (suspend) {
        qApp->applicationStateChanged(Qt::ApplicationSuspended);
        qApp->applicationStateChanged(Qt::ApplicationActive);
    }
    QSignalSpy reopened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(reopened.count(), 1, 30000);
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    // The restored chapter must report the same position and page numbers.
    QCOMPARE(fixture.state().value("position").toString(), position);
    QVERIFY(fixture.state().contains("book_fraction"));
    QCOMPARE(page->slotContents[2].text, bookPages[0]);
    QCOMPARE(page->slotContents[5].text, chapterPages[0]);
    for (int turn = 1; turn < bookPages.size(); ++turn) {
        QVERIFY(turnOne());
        QVERIFY(fixture.state().contains("book_fraction"));
        QCOMPARE(page->slotContents[2].text, bookPages[turn]);
        QCOMPARE(page->slotContents[5].text, chapterPages[turn]);
    }
    // The turns went into a slice that starts inside the chapter, so the page
    // in the slice comes before the page in the chapter.
    if (slicePages > 0) {
        const int inChapter = chapterPages.last().section(' ', 0, 0).toInt();
        QVERIFY2(fixture.state().value("page").toInt() + 1 < inChapter,
                 qPrintable(chapterPages.last()));
    }
}
