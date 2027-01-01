#include "ui/controls/rows/list_row.h"
#include "ui/controls/page_scrubber.h"
#include "ui/dialogs/choice_modal.h"
#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

void DesktopTests::fastSavedLists_data()
{
    QTest::addColumn<int>("mode");
    QTest::addColumn<bool>("adoptWhole");
    QTest::addColumn<bool>("reopenAccurate");
    QTest::newRow("fast") << 1 << false << false;
    QTest::newRow("fast-to-accurate") << 1 << false << true;
    QTest::newRow("hybrid-chapters") << 2 << false << false;
    QTest::newRow("hybrid-adopted") << 2 << true << false;
}

// Saved marks survive chapter eviction, reopening and Hybrid adoption.
void DesktopTests::fastSavedLists()
{
    QFETCH(int, mode);
    QFETCH(bool, adoptWhole);
    QFETCH(bool, reopenAccurate);
    renderingMode::setOverride(mode);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(60000);
    const auto previousPages = qgetenv("KOBALT_CHAPTER_PAGES");
    qputenv("KOBALT_CHAPTER_PAGES", "2");
    const auto restore = qScopeGuard([previousPages, quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
        if (previousPages.isNull())
            qunsetenv("KOBALT_CHAPTER_PAGES");
        else
            qputenv("KOBALT_CHAPTER_PAGES", previousPages);
    });
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.diagnostics.detailedStateReports = true;
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    const auto saveCapture = [&](const QString &name) {
        const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
        if (output.isEmpty())
            return true;
        QCoreApplication::processEvents();
        return QDir().mkpath(output)
                && fixture.window.readerWindow()->grab().save(output + '/' + name + ".png");
    };
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QTRY_VERIFY(fixture.widget("chapter1Page")
                && fixture.widget("chapter1Page")->property("text").toString().toInt() > 0);
    QVERIFY(saveCapture("fast-contents"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    advanceIntoBody(fixture);
    for (int i = 0; i < 3; ++i)
        QVERIFY(fixture.turnPage(1));
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.stored("bookmarks.json", "bookmarks").size(), 1);
    const auto bookmark = fixture.stored("bookmarks.json", "bookmarks").first().toObject();
    QVERIFY(!bookmark.value("chapter").toString().isEmpty());
    const auto savedPage = fixture.state().value("position");
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuAnnotate"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    const auto word = fixture.wordPoint();
    QVERIFY(word.x() >= 0);
    QVERIFY(fixture.selectWord(page, word));
    QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
    // The menu opens when the finger lifts.
    QTRY_VERIFY(fixture.visible("annotationSave"));
    QVERIFY(fixture.press("annotationSave"));
    QTRY_COMPARE(fixture.stored("highlights.json", "highlights").size(), 1);
    const auto highlight = fixture.stored("highlights.json", "highlights").first().toObject();
    QVERIFY(!highlight.value("chapter").toString().isEmpty());
    QTRY_VERIFY(!fixture.visible("annotationPopover"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuAnnotate"));
    QVERIFY(fixture.press("readingMenuAnnotate"));
    const auto jumpChapter = [&](int chapter) {
        const auto before = fixture.state().value("position");
        if (!fixture.visible("navigationChapters") && !fixture.press("readingPage"))
            return false;
        if (!fixture.press("navigationChapters"))
            return false;
        const auto target = QString("chapter%1").arg(chapter).toLatin1();
        for (int row = 0; row < 5 && !fixture.visible(target.constData()); ++row)
            if (!fixture.press("contentsNext"))
                return false;
        return fixture.visible(target.constData()) && fixture.press(target.constData())
                && QTest::qWaitFor([&] {
                       const auto state = fixture.state();
                       return !state.value("busy").toBool() && state.value("position") != before;
                   });
    };
    // More separate chapters than the retained-unit limit. The return
    // must work without relying on the original chapter document.
    for (int chapter = 2; chapter <= 8; ++chapter)
        QVERIFY(jumpChapter(chapter));
    QVERIFY(fixture.state().contains("book_fraction"));
    QVERIFY(fixture.state().value("position") != savedPage);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QTRY_VERIFY(fixture.visible("bookmark0") && fixture.widget("bookmark0")->isEnabled());
    auto *bookmarkRow = static_cast<ui::ListRow *>(fixture.widget("bookmark0"));
    QCOMPARE(bookmarkRow->titleLabel()->text(), bookmark.value("chapter").toString());
    QVERIFY(bookmarkRow->trailingLabel()->text().toInt() > 0);
    QVERIFY(saveCapture("fast-bookmarks"));
    if (!adoptWhole) {
        QVERIFY(fixture.bookmarkAction("bookmarkPin"));
        QTRY_VERIFY(fixture.visible("pinEditor"));
        QVERIFY(fixture.press("pinIcon_map"));
        QVERIFY(fixture.press("pinSave"));
        QTRY_VERIFY(!fixture.visible("pinEditor"));
    }
    QVERIFY(fixture.press("bookmark0"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("position"), savedPage);
    for (int chapter = 2; chapter <= 8; ++chapter)
        QVERIFY(jumpChapter(chapter));
    if (adoptWhole) {
        renderingMode::setBuildQuietMilliseconds(0);
        QVERIFY(fixture.turnPage(1));
        // Wait for the reader to offer the switch. Repeated turns after
        // the worker finishes can interrupt publication of the layout.
        QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("whole_book_ready").toBool(), 30000);
        QVERIFY(fixture.turnPage(-1));
        QVERIFY(!fixture.state().contains("book_fraction"));
    } else {
        // Destroy all engine documents. Reopening in the distant
        // chapter must still resolve the saved annotation's source.
        fixture.window.readerWindow()->close();
        QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
        if (reopenAccurate)
            renderingMode::setOverride(0);
        fixture.window.openBook(book);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QCOMPARE(fixture.state().contains("book_fraction"), !reopenAccurate);
        QVERIFY(fixture.press("readingPage"));
        QTRY_VERIFY(fixture.visible("pinnedBookmark0"));
        QTRY_VERIFY(fixture.widget("pinnedBookmark0")->isEnabled());
        QVERIFY(fixture.press("pinnedBookmark0"));
        QTRY_COMPARE(fixture.state().value("position"), savedPage);
        QVERIFY(jumpChapter(8));
    }
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.press("annotationsTab"));
    QTRY_VERIFY(fixture.visible("annotation0") && fixture.widget("annotation0")->isEnabled());
    auto *annotationRow = static_cast<ui::ListRow *>(fixture.widget("annotation0"));
    QCOMPARE(annotationRow->titleLabel()->text(), highlight.value("chapter").toString());
    // Rows resolve their pages on demand, after the row itself shows.
    QTRY_VERIFY(annotationRow->trailingLabel()->text().toInt() > 0);
    QVERIFY(saveCapture("fast-highlights"));
    const auto beforeJump = fixture.state();
    const auto returnPosition = beforeJump.value("position");
    const int returnPage = beforeJump.contains("book_fraction")
            ? beforeJump.value("rough_page").toInt()
            : beforeJump.value("page").toInt() + 1;
    if (!adoptWhole && !reopenAccurate)
        QVERIFY(returnPage > beforeJump.value("page").toInt() + 1);
    const int displayPage = returnPage - beforeJump.value("main_first_page").toInt();
    QVERIFY(displayPage > 0 && displayPage < returnPage);
    QVERIFY(fixture.press("annotation0"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("position"), highlight.value("start"));
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("scrubberReturn"));
    QVERIFY(saveCapture(QString("return-%1").arg(QTest::currentDataTag())));
    const auto returnLabel = strings::get("reader.return_page").arg(displayPage);
    QCOMPARE(fixture.widget("scrubberReturn")->property("text").toString(), returnLabel);
    QVERIFY(fixture.press("scrubberReturn"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("position"), returnPosition);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.press("annotationsTab"));
    QTRY_VERIFY(fixture.visible("annotation0"));
    QVERIFY(fixture.press("annotation0"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("position"), highlight.value("start"));
    page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    const auto returnedWord = fixture.wordPoint();
    QVERIFY(returnedWord.x() >= 0);
    QVERIFY(fixture.startAnnotation(page, returnedWord));
    QTRY_VERIFY(fixture.visible("annotationEdit"));
    QCOMPARE(fixture.stored("highlights.json", "highlights").first().toObject(), highlight);
}

// Contents and Stats show whole-book page estimates after a Fast chapter jump.
// Fast mode offers Finish only after the final page of the Type Tester.
void DesktopTests::fastBookEnd()
{
    renderingMode::setOverride(1);
    const auto previousPages = qgetenv("KOBALT_CHAPTER_PAGES");
    qputenv("KOBALT_CHAPTER_PAGES", "2");
    const auto restore = qScopeGuard([previousPages] {
        renderingMode::setOverride(-1);
        if (previousPages.isNull())
            qunsetenv("KOBALT_CHAPTER_PAGES");
        else
            qputenv("KOBALT_CHAPTER_PAGES", previousPages);
    });
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    for (int page = 0; page < 3 && !fixture.visible("chapter10"); ++page)
        QVERIFY(fixture.press("contentsNext"));
    QTRY_VERIFY(fixture.visible("chapter10"));
    const auto opening = fixture.state().value("position");
    QVERIFY(fixture.press("chapter10"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool()
                && fixture.state().value("position") != opening);
    for (int turns = 0; turns < 100; ++turns) {
        QVERIFY(!fixture.visible("finishBook"));
        const auto state = fixture.state();
        if (!state.value("continues_after").toBool()
            && state.value("next_page").toInt() == state.value("page").toInt())
            break;
        const auto position = state.value("position");
        test::skipPageTurnWindow();
        fixture.window.readerWindow()->pageButton(1);
        QTRY_VERIFY(!fixture.state().value("busy").toBool()
                    && fixture.state().value("position") != position);
    }
    const auto end = fixture.state();
    QVERIFY(!end.value("continues_after").toBool());
    QCOMPARE(end.value("next_page"), end.value("page"));
    QVERIFY(!fixture.visible("finishBook"));
    test::skipPageTurnWindow();
    fixture.window.readerWindow()->pageButton(1);
    QTRY_VERIFY(fixture.visible("finishBook"));
    QVERIFY(fixture.widget("markFinished")->isEnabled());
    const auto output = qEnvironmentVariable("KOBALT_TEST_CAPTURE_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QVERIFY(fixture.window.readerWindow()->grab().save(output + "/fast-finish.png"));
    }
    QVERIFY(fixture.press("stillReading"));
    QTRY_VERIFY(!fixture.visible("finishBook"));
}

void DesktopTests::engineMonitor()
{
    desktop::EngineMonitor monitor;
    monitor.show();
    const auto sink = monitor.observer();
    auto send = [&](const char *name, double time, QJsonObject fields = {}) {
        fields["event"] = QString::fromLatin1(name);
        fields["monotonic_ms"] = time;
        sink(fields);
    };
    send("render-queued", 1000, { { "render_id", 1 } });
    send("render-start", 1005, { { "render_id", 1 }, { "page_turn", true } });
    send("render-end", 1047, { { "render_id", 1 }, { "elapsed_ms", 42 } });
    send("engine-work-start", 1050,
         { { "work_id", 2 }, { "work", "Neighbour pages and chapters" } });
    send("engine-work-end", 1080,
         { { "work_id", 2 },
           { "work", "Neighbour pages and chapters" },
           { "elapsed_ms", 30 },
           { "completed", false },
           { "cached_pages", 3 },
           { "book_fraction", .4 } });
    send("page-turn-painted", 1085,
         { { "render_id", 1 }, { "elapsed_ms", 85 }, { "paint_ms", 4 } });
    send("monitor-memory", 1085, { { "rss_kib", 65536 }, { "peak_rss_kib", 70000 } });
    monitor.refresh();
    auto *table = monitor.findChild<QTableWidget *>("engineMonitorEvents");
    auto *summary = monitor.findChild<QLabel *>("engineMonitorSummary");
    auto *resources = monitor.findChild<QLabel *>("engineMonitorResources");
    QVERIFY(table && summary && resources);
    QCOMPARE(table->rowCount(), 3);
    QVERIFY(summary->text().contains("Last 42 ms"));
    QVERIFY(summary->text().contains("Interrupted 1"));
    QVERIFY(summary->text().contains("queue wait 5.0 ms"));
    QVERIFY(summary->text().contains("Input to paint 85 ms"));
    QVERIFY(resources->text().contains("64.0 MiB"));
    QVERIFY(resources->text().contains("40.0%"));
    send("operation-end", 1086,
         { { "operation_id", 3 },
           { "operation", "chapter-load" },
           { "elapsed_ms", 10 },
           { "interrupted", true } });
    send("operation-end", 1087,
         { { "operation_id", 4 }, { "operation", "engine-open" }, { "elapsed_ms", 10 } });
    monitor.refresh();
    QCOMPARE(table->item(0, 4)->text(), QStringLiteral("Ended"));
    QCOMPARE(table->item(1, 4)->text(), QStringLiteral("Interrupted"));
    auto *pause = monitor.findChild<QPushButton *>("engineMonitorPause");
    pause->click();
    send("image-load-end", 1090, { { "elapsed_ms", 2 } });
    monitor.refresh();
    QCOMPARE(table->rowCount(), 5);
    pause->click();
    for (int i = 0; i < 1100; ++i)
        send("image-load-end", 1100 + i, { { "elapsed_ms", 2 } });
    monitor.refresh();
    QCOMPARE(table->rowCount(), 150);
    QVERIFY(monitor.findChild<QLabel *>("engineMonitorStatus")
                    ->text()
                    .contains("76 events dropped"));
    monitor.findChild<QPushButton *>("engineMonitorClear")->click();
    QCOMPARE(table->rowCount(), 0);
    monitor.hide();
    send("image-load-end", 3000, { { "elapsed_ms", 2 } });
    monitor.refresh();
    QCOMPARE(table->rowCount(), 0);
    std::function<void(const QJsonObject &)> detached;
    {
        desktop::EngineMonitor other;
        other.show();
        detached = other.observer();
    }
    detached({ { "event", "render-start" }, { "render_id", 99 } });
}

void DesktopTests::engineMonitorSlowdown()
{
    const auto restore = qScopeGuard([] { setEngineSlowdownEnabled(false); });
    desktop::EngineMonitor monitor;
    monitor.show();
    auto *slow = monitor.findChild<QPushButton *>("engineMonitorSlowdown");
    QVERIFY(slow && !slow->isChecked());
    slow->click();
    QVERIFY(engineSlowdownEnabled());
    auto *range = monitor.findChild<QComboBox *>("engineMonitorRange");
    monitor.findChild<QPushButton *>("engineMonitorZoomIn")->click();
    QCOMPARE(range->currentData().toInt(), 5);
    monitor.findChild<QPushButton *>("engineMonitorZoomOut")->click();
    QCOMPARE(range->currentData().toInt(), 10);

    struct Result
    {
        std::atomic_bool done{ false };
        qint64 elapsed = 0, work = 0;
    };

    const auto run = [&](bool scoped, bool cancel) {
        auto result = std::make_shared<Result>();
        kobalt::qt::invoke(
                engineWorker(),
                [result, scoped, cancel] {
                    QElapsedTimer timer;
                    timer.start();
                    {
                        EngineSlowdownScope scope(scoped, [cancel, &timer, result] {
                            return cancel && timer.nsecsElapsed() > result->work * 3;
                        });
                        // A small fixed CPU workload makes the added delay observable.
                        // A nested chapter scope must not multiply it a second time.
                        EngineSlowdownScope nested(scoped);
                        while (timer.nsecsElapsed() < 2000000) { }
                        result->work = timer.nsecsElapsed();
                    }
                    result->elapsed = timer.nsecsElapsed();
                    result->done = true;
                },
                Qt::QueuedConnection);
        return result;
    };
    const auto scaled = run(true, false);
    QTRY_VERIFY(scaled->done.load());
    QVERIFY(scaled->elapsed >= scaled->work * 18);
    QVERIFY(scaled->elapsed < scaled->work * 80);
    const auto ordinary = run(false, false);
    QTRY_VERIFY(ordinary->done.load());
    QVERIFY(ordinary->elapsed < ordinary->work * 5);
    const auto cancelled = run(true, true);
    QTRY_VERIFY(cancelled->done.load());
    QVERIFY(cancelled->elapsed >= cancelled->work * 3);
    QVERIFY(cancelled->elapsed < cancelled->work * 10);
    monitor.hide();
    QVERIFY(!engineSlowdownEnabled());
    monitor.show();
    QVERIFY(!slow->isChecked());
}

void DesktopTests::engineMonitorReading()
{
    renderingMode::setOverride(1);
    const auto restore = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
        renderingMode::setOverride(-1);
    });
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    initializeDiagnostics(logs.path());
    setDiagnosticSystem(platform::processDiagnosticSystem());
    desktop::EngineMonitor monitor;
    monitor.show();
    setDiagnosticObserver(monitor.observer());
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy requested(&fixture.window, &desktop::Window::engineMonitorRequested);
    fixture.window.findChild<QAction *>("desktopEngineMonitor")->trigger();
    QCOMPARE(requested.count(), 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto position = fixture.state().value("position");
    fixture.window.readerWindow()->pageButton(1);
    QTRY_VERIFY(fixture.state().value("position") != position);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *table = monitor.findChild<QTableWidget *>("engineMonitorEvents");
    const auto has = [&](const QString &text) {
        monitor.refresh();
        for (int row = 0; row < table->rowCount(); ++row)
            if (table->item(row, 2)->text() == text)
                return true;
        return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(has("Page turn"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(has("Neighbour pages and chapters"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(has("Page estimates"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(has("engine-open"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!monitor.findChild<QLabel *>("engineMonitorResources")
                                      ->text()
                                      .contains("Process RSS Unavailable"),
                             10000);
    auto injectedDelay = std::make_shared<std::atomic<double>>(0);
    const auto monitorSink = monitor.observer();
    setDiagnosticObserver([monitorSink, injectedDelay](const QJsonObject &event) {
        monitorSink(event);
        if (event.value("event") == "render-end")
            injectedDelay->store(event.value("emulated_wait_ms").toDouble());
    });
    monitor.findChild<QPushButton *>("engineMonitorSlowdown")->click();
    const auto beforeSlowedTurn = fixture.state().value("position");
    fixture.window.readerWindow()->pageButton(1);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("position") != beforeSlowedTurn, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
    QVERIFY(injectedDelay->load() > 0);
    monitor.refresh();
    const auto capture = qgetenv("KOBALT_MONITOR_CAPTURE");
    if (!capture.isEmpty()) {
        QVERIFY(QDir().mkpath(QString::fromUtf8(capture)));
        QVERIFY(monitor.grab().save(QString::fromUtf8(capture) + "/engine-monitor.png"));
        QVERIFY(fixture.window.grab().save(QString::fromUtf8(capture) + "/reader.png"));
        auto *view = fixture.window.findChild<QMenu *>("desktopViewMenu");
        QVERIFY(view);
        view->popup(fixture.window.mapToGlobal(QPoint(20, 40)));
        QTRY_VERIFY(view->isVisible());
        QVERIFY(view->grab().save(QString::fromUtf8(capture) + "/engine-monitor-menu.png"));
        view->hide();
    }
    monitor.findChild<QPushButton *>("engineMonitorSlowdown")->click();
}

// A preset tile queued during reader work must not delay a newer turn.
void DesktopTests::backgroundStyleSamplesYieldToReader()
{
    QObject context;
    const auto release = std::make_shared<QSemaphore>();
    const auto parked = std::make_shared<std::atomic_bool>(false);
    qt::invoke(
            engineWorker(),
            [release, parked] {
                parked->store(true);
                release->acquire();
            },
            Qt::QueuedConnection);
    auto unblock = qScopeGuard([release] { release->release(); });
    QTRY_VERIFY(parked->load());
    StyleSampleRequest request;
    request.settings = styleSamplePageSettings({});
    request.key = "font_pixels";
    request.values = { request.settings.value("font_pixels") };
    request.page = styleSamplePageSize();
    request.thumbnail = { 120, 160 };
    request.crop = { 200, 200 };
    request.firstPageOnly = true;
    bool completed = false, yielded = false, readerRan = false;
    renderStyleSample(
            fixtureFonts(), request, &context, [&](StyleSample) { completed = true; },
            [&] { yielded = true; });
    qt::invoke(
            engineWorker(),
            [&] { qt::invoke(&context, [&] { readerRan = true; }, Qt::QueuedConnection); },
            Qt::QueuedConnection);
    release->release();
    unblock.dismiss();
    QTRY_VERIFY(readerRan);
    QTRY_VERIFY(yielded);
    QVERIFY(!completed);
    // Once the reader is idle the same request must still produce its tile.
    StyleSample result;
    renderStyleSample(
            fixtureFonts(), request, &context,
            [&](StyleSample sample) {
                result = std::move(sample);
                completed = true;
            },
            [&] { QFAIL("An idle sample yielded without newer reader work"); });
    QTRY_VERIFY(completed);
    QVERIFY(result.valid());
}

// New chapter jumps cancel adjacent previews, including the simulated Kobo delay.
void DesktopTests::fastConsecutiveChapterJumps()
{
    renderingMode::setOverride(1);
    QTemporaryDir logs;
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    const auto restore = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
        setEngineSlowdownEnabled(false);
        renderingMode::setOverride(-1);
    });

    struct Trace
    {
        std::atomic_bool preview{ false }, boundary{ false };
        std::atomic_int cancelled{ 0 };
        std::atomic<double> queued{ -1 }, waited{ -1 };
    };

    auto trace = std::make_shared<Trace>();
    setDiagnosticObserver([trace](const QJsonObject &event) {
        const auto name = event.value("event").toString();
        if (event.value("work") == "Adjacent page preview") {
            trace->preview = name == "engine-work-start";
            if (name == "engine-work-end") {
                if (trace->boundary && event.value("completed") == false)
                    ++trace->cancelled;
                trace->boundary = false;
            }
        }
        if (trace->preview && name == "operation-start"
            && event.value("operation") == "chapter-turn")
            trace->boundary = true;
        if (name == "render-queued") {
            trace->queued = event.value("monotonic_ms").toDouble();
            trace->waited = -1;
        }
        if (name == "render-start" && trace->queued >= 0)
            trace->waited = event.value("monotonic_ms").toDouble() - trace->queued.load();
    });
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    // Both neighbours of the one-page chapter need separate layouts. Only
    // one can be prepared, so at least one preview must load a chapter.
    auto files = test::engineBook(false, 3, 200);
    files["OEBPS/c2.xhtml"] = test::publisherHtml("<h1>Chapter 2</h1>");
    QVERIFY(writeBook(fixture.directory.path(), "boundary.epub", files));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.filePath("boundary.epub"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationSeek"));
    auto *navigator = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(navigator);
    QTRY_VERIFY(navigator->previewReady());
    setEngineSlowdownEnabled(true);
    for (int jump = 0; jump < 3; ++jump) {
        const int cancelled = trace->cancelled.load();
        navigator->chapterRequested(1);
        QTRY_VERIFY_WITH_TIMEOUT(trace->boundary.load(), 30000);
        QVERIFY(!fixture.state().value("busy").toBool());
        const auto position = fixture.state().value("position");
        trace->waited = -1;
        QVERIFY(fixture.press("navigationNext"));
        QTRY_VERIFY_WITH_TIMEOUT(trace->waited.load() >= 0, 10000);
        QVERIFY2(trace->waited.load() < 100,
                 "A cancelled adjacent preview delayed the next chapter jump");
        QVERIFY(trace->cancelled.load() > cancelled);
        QTRY_VERIFY_WITH_TIMEOUT(fixture.state().value("position") != position, 30000);
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.state().value("busy").toBool(), 30000);
        QVERIFY(navigator->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(navigator->previewReady(), 10000);
    }
}

// Keeps preview geometry stable during a jump and realigns the cards after a resize.
void DesktopTests::fastFirstNavigateJump()
{
    renderingMode::setOverride(1);
    const auto restore = qScopeGuard([] { renderingMode::setOverride(-1); });
    Fixture fixture;
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto cover = fixture.state().value("position").toString();
    fixture.window.readerWindow()->pageButton(1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(fixture.state().value("position").toString() != cover);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationSeek"));
    auto *navigator = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(navigator);
    QTRY_VERIFY(navigator->previewReady());

    class PreviewGeometryWatch : public QObject
    {
    public:
        ui::PageScrubber *navigator;
        QRect original;
        bool movedWhileLoading = false;

        bool eventFilter(QObject *, QEvent *event) override
        {
            if (event->type() == QEvent::Paint && !navigator->previewReady()
                && navigator->previewBounds() != original)
                movedWhileLoading = true;
            return false;
        }
    } watch;

    watch.navigator = navigator;
    navigator->installEventFilter(&watch);
    QVERIFY(!fixture.visible("scrubberReturn"));
    auto *caption = fixture.widget("previewChapterCaption");
    auto *band = fixture.widget("scrubberCaptionBackground");
    QVERIFY(caption && caption->isVisible());
    QVERIFY(band && band->isVisible());
    QVERIFY(caption->width() < band->width());
    QCOMPARE(band->grab().toImage().pixelColor(8, band->height() / 2),
             navigator->palette().color(QPalette::Base));
    for (const auto *button : { "navigationNext", "navigationPrevious" }) {
        watch.original = navigator->previewBounds();
        watch.movedWhileLoading = false;
        QVERIFY(fixture.press(button));
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QTRY_VERIFY(navigator->previewReady());
        QVERIFY(!watch.movedWhileLoading);
        QVERIFY(fixture.visible("scrubberReturn"));
    }

    ui::PageScrubber resized(nullptr);
    resized.resize(800, 1100);
    resized.setBook(1, 4, {}, { 300, 400 });
    resized.show();
    resized.showCurrentPage();
    auto *next = resized.findChild<QWidget *>("previewNextPage");
    QVERIFY(next && next->isVisible());
    const int oldWidth = resized.previewBounds().width();
    resized.beginNavigation();
    resized.setBook(2, 4, {}, { 400, 300 });
    resized.showCurrentPage();
    const auto center = resized.previewBounds();
    QVERIFY(center.width() != oldWidth);
    QCOMPARE(next->x(), center.right() + 1 + int(ui::metrics::scrubber::gap));

    // Two entries on one page remain separate stops. Neither the slider
    // nor the arrows may send an unresolved contents index.
    resized.setChapterBar(true);
    int target = -1;
    resized.chapterRequested = [&](int index) { target = index; };
    const QVector<ChapterLink> links{ { "Missing", {}, -1 },
                                      { "First", "a", 3 },
                                      { "Missing", {}, -1 },
                                      { "Second", "b", 3 },
                                      { "Missing", {}, -1 } };
    resized.setChapterPosition(1, links, "First", 30);
    auto *track = resized.findChild<QSlider *>("bookPositionIndicator");
    QVERIFY(track);
    QCOMPARE(track->maximum(), 1);
    QTest::mouseClick(track, Qt::LeftButton, Qt::NoModifier,
                      QPoint(track->width() - 2, track->height() / 2));
    QCOMPARE(target, 3);
    resized.setChapterPosition(3, links, "Second", 30);
    QTest::mouseClick(track, Qt::LeftButton, Qt::NoModifier, QPoint(2, track->height() / 2));
    QCOMPARE(target, 1);
    target = -1;
    auto *previous = resized.findChild<QPushButton *>("navigationPrevious");
    QVERIFY(previous);
    previous->click();
    QCOMPARE(target, 1);
}

void DesktopTests::fastLocateText()
{
    renderingMode::setOverride(1);
    const auto previous = qgetenv("KOBALT_CHAPTER_PAGES");
    const auto restore = qScopeGuard([previous] {
        renderingMode::setOverride(-1);
        if (previous.isNull())
            qunsetenv("KOBALT_CHAPTER_PAGES");
        else
            qputenv("KOBALT_CHAPTER_PAGES", previous);
    });
    qputenv("KOBALT_CHAPTER_PAGES", "2");
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto files = test::engineBook(false, 4, 35);
    files["OEBPS/c4.xhtml"].replace("</body>", "<p>Cartographer mapped it.</p></body>");
    QVERIFY(writeBook(fixture.directory.path(), "mapped.epub", files));
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(fixture.directory.path() + "/mapped.epub");
    QTRY_COMPARE(opened.count(), 1);
    auto result = std::make_shared<QPoint>(-2, -2);
    fixture.window.readerWindow()->automation().locateText("Cartographer",
                                                           [result](QPoint pos) { *result = pos; });
    QTRY_VERIFY_WITH_TIMEOUT(result->x() != -2, 15000);
    QVERIFY2(result->x() >= 0, "The scenario player could not locate a word in a later chapter");
}

void DesktopTests::fastKosyncChoice()
{
    renderingMode::setOverride(1);
    const auto previous = qgetenv("KOBALT_CHAPTER_PAGES");
    qputenv("KOBALT_CHAPTER_PAGES", "2");
    const auto restore = qScopeGuard([previous] {
        renderingMode::setOverride(-1);
        if (previous.isNull())
            qunsetenv("KOBALT_CHAPTER_PAGES");
        else
            qputenv("KOBALT_CHAPTER_PAGES", previous);
    });
    auto body = std::make_shared<QByteArray>("{}");
    Fixture fixture(false, false, false, true, false, false, [body](ReaderHostServices &services) {
        services.integrations.kosyncHttp = [body] {
            return std::make_unique<ChoiceProgressHttp>(body);
        };
    });
    QVERIFY(fixture.prepared);
    QVERIFY(storage::writeJson(fixture.paths.syncAccount(),
                               { { "schema", 1 },
                                 { "server", "https://fixture.invalid" },
                                 { "username", "reader" },
                                 { "key", QString(32, 'a') },
                                 { "device_id", "local" },
                                 { "automatic", false } }));
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.state().value("rough_pages").toInt() > 0);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter4"));
    QVERIFY(fixture.press("chapter4"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QVERIFY(fixture.turnPage(1));
    const auto remote = fixture.state().value("position").toString();
    const auto title = fixture.state().value("chapter_title").toString();
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter1"));
    QVERIFY(fixture.press("chapter1"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto local = fixture.state();
    QVERIFY(local.value("position").toString() != remote);
    QVERIFY(fixture.buildKosyncPage());
    *body = QJsonDocument(QJsonObject{ { "progress", remote },
                                       { "percentage", 0.7 },
                                       { "device", "Other reader" },
                                       { "device_id", "remote" },
                                       { "timestamp", 1794124800 } })
                    .toJson();
    fixture.window.readerWindow()->findChild<QPushButton *>("kosyncNow")->click();
    QPointer<ui::ChoiceModal> dialog;
    QTRY_VERIFY((dialog = dynamic_cast<ui::ChoiceModal *>(fixture.widget("kosyncChoice")))
                && dialog->primaryButton()->isEnabled());
    auto *view = dynamic_cast<reader::SyncChoiceView *>(fixture.widget("kosyncChoiceView"));
    QVERIFY(view);
    QCOMPARE(dialog->titleLabel()->text(), strings::get("kosync.ahead_title"));
    QCOMPARE(view->jump().toChapter, title);
    QCOMPARE(view->jump().pages, local.value("rough_pages").toInt());
    QCOMPARE(view->jump().here, local.value("rough_page").toInt() - 1);
    QVERIFY(view->jump().drawable() && view->jump().synced > view->jump().here);
    // The graph counts from the main text, as the menu does. The reader is on its first page.
    QCOMPARE(view->jump().hereText, strings::get("kosync.page_number").arg(1));
    QCOMPARE(view->jump().syncedText,
             strings::get("kosync.page_number").arg(view->jump().synced - view->jump().here + 1));
    QCOMPARE(fixture.state().value("position"), local.value("position"));
}

void DesktopTests::fastProgressSurfaces()
{
    renderingMode::setOverride(1);
    const auto previousPages = qgetenv("KOBALT_CHAPTER_PAGES");
    qputenv("KOBALT_CHAPTER_PAGES", "2");
    const auto restore = qScopeGuard([previousPages] {
        renderingMode::setOverride(-1);
        if (previousPages.isNull())
            qunsetenv("KOBALT_CHAPTER_PAGES");
        else
            qputenv("KOBALT_CHAPTER_PAGES", previousPages);
    });
    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.diagnostics.detailedStateReports = true;
    });
    QVERIFY(fixture.prepared);
    selectPreview(fixture, 1);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto coverPosition = fixture.state().value("position").toString();
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationSeek"));
    auto *navigator = dynamic_cast<ui::PageScrubber *>(fixture.widget("pageScrubber"));
    QVERIFY(navigator);
    QTRY_VERIFY(navigator->previewReady());
    QVERIFY(!fixture.visible("bookPosition"));
    QVERIFY(fixture.visible("bookPositionIndicator"));
    QVERIFY(!fixture.visible("previewPreviousPage"));
    auto *nextPage = fixture.widget("previewNextPage");
    QVERIFY(nextPage && nextPage->isVisible());
    const auto previousPreview = navigator->grab(navigator->previewBounds()).toImage();
    QVERIFY(fixture.click(nextPage, QPoint(10, nextPage->height() / 2)));
    QCOMPARE(navigator->grab(navigator->previewBounds()).toImage(), previousPreview);
    QVERIFY(navigator->selecting());
    QVERIFY(navigator->testAttribute(Qt::WA_OpaquePaintEvent));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Title Page"));
    QVERIFY(navigator->isVisible());
    QTRY_VERIFY(navigator->previewReady());
    const auto titlePosition = fixture.state().value("position");
    auto *previousPage = fixture.widget("previewPreviousPage");
    QVERIFY(previousPage && previousPage->isVisible());
    QVERIFY(fixture.click(previousPage,
                          QPoint(previousPage->width() - 10, previousPage->height() / 2)));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("position").toString(), coverPosition);
    QVERIFY(navigator->isVisible());
    QTRY_VERIFY(navigator->previewReady());
    // Swipes turn the same single page as the thumbnails, even across chapters.
    const auto middle = navigator->previewBounds().center();
    const QPoint travel(100, 0);
    QVERIFY(fixture.drag(navigator, middle + travel, middle - travel));
    QTRY_COMPARE(fixture.state().value("position"), titlePosition);
    QTRY_VERIFY(navigator->previewReady());
    const auto side = previousPage->geometry();
    QVERIFY(fixture.drag(navigator, QPoint(side.right() - 10, side.center().y()), middle));
    QTRY_COMPARE(fixture.state().value("position").toString(), coverPosition);
    QTRY_VERIFY(navigator->previewReady());
    QVERIFY(navigator->isVisible());
    QVERIFY(fixture.press("navigationNext"));
    QVERIFY(navigator->selecting());
    QVERIFY(navigator->testAttribute(Qt::WA_OpaquePaintEvent));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Title Page"));
    QVERIFY(navigator->isVisible());
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("chapter2"));
    QVERIFY(fixture.press("chapter2"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(fixture.state().value("rough_pages").toInt() > 0);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationChapters"));
    QVERIFY(fixture.press("navigationChapters"));
    QTRY_VERIFY(fixture.visible("contentsPosition"));
    const auto bounds = fixture.state();
    const int first = bounds.value("main_first_page").toInt();
    const int last = bounds.value("main_last_page").toInt();
    QVERIFY(first > 0); // Type Tester declares the start of its main text.
    QTRY_COMPARE(fixture.widget("contentsPosition")->property("text").toString(),
                 strings::get("stats.page_of")
                         .arg(fixture.state().value("rough_page").toInt() - first)
                         .arg(headerfooter::pageTotal(
                                 last - first + 1,
                                 fixture.state().value("rough_pages_estimated").toBool())));
    // The total of a book that is not counted is an estimate, with its mark.
    QVERIFY(fixture.state().value("rough_pages_estimated").toBool());
    QVERIFY(fixture.widget("contentsPosition")->property("text").toString().contains('~'));
    QVERIFY(fixture.press("contentsClose"));
    if (!fixture.visible("navigationStats"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("navigationStats"));
    QVERIFY(fixture.press("navigationStats"));
    QTRY_VERIFY(fixture.visible("graphBookFigure"));
    QTRY_COMPARE(fixture.widget("graphBookFigure")->property("text").toString().toInt(),
                 qMax(0, last + 2 - fixture.state().value("rough_page").toInt()));
    QVERIFY(fixture.press("navigationSeek"));
    QTRY_VERIFY(fixture.visible("bookPositionIndicator"));
    QTRY_VERIFY(navigator->previewReady());
    QVERIFY(!fixture.visible("bookPosition"));
    auto *track = fixture.widget("bookPositionIndicator");
    QVERIFY(!fixture.visible("scrubberZoomIn"));
    const auto chapterPosition = fixture.state().value("position").toString();
    QTest::mousePress(track, Qt::LeftButton, Qt::NoModifier, QPoint(1, track->height() / 2));
    QTest::mouseMove(track, QPoint(track->width() - 1, track->height() / 2));
    QCOMPARE(fixture.state().value("position").toString(), chapterPosition);
    QVERIFY(fixture.widget("previewChapterCaption")->accessibleName().startsWith("EPILOGUE"));
    QTest::mouseRelease(track, Qt::LeftButton, Qt::NoModifier,
                        QPoint(track->width() - 1, track->height() / 2));
    QTRY_VERIFY(fixture.state().value("chapter_title").toString().startsWith("Epilogue"));
    QTRY_VERIFY(navigator->previewReady());
    QVERIFY(fixture.click(track, QPoint(2, track->height() / 2)));
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Title Page"));
    QTRY_VERIFY(navigator->previewReady());
    const auto firstPosition = fixture.state().value("position").toString();
    const auto center = navigator->previewBounds().center();
    QVERIFY(fixture.drag(navigator, center + QPoint(0, 80), center - QPoint(0, 80)));
    QVERIFY(!fixture.state().value("busy").toBool());
    QCOMPARE(fixture.state().value("position").toString(), firstPosition);
    QVERIFY(fixture.press("navigationNext"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(fixture.state().value("chapter_title").toString().startsWith("Prologue"));
    QVERIFY(navigator->isVisible());
    QTRY_VERIFY(navigator->previewReady());
    QTRY_VERIFY(fixture.visible("navigationPrevious"));
    QVERIFY(fixture.press("navigationPrevious"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_COMPARE(fixture.state().value("chapter_title").toString(), QString("Title Page"));
}
