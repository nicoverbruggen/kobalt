#include "suite.h"

#include "fixture.h"

using namespace desktop_tests;

// Checks that a second controller in the same process does not recover the first one's active reading session.
void DesktopTests::sameProcessReadersDoNotRecoverEachOther()
{
    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    const auto services = [] {
        auto result = desktop::readerHostServices();
        result.lifecycle.suspended = [] { return false; };
        return result;
    };
    standalone::ReaderController first(paths, engineFontInputs(*assets, {}, {}),
                                       placeholderFontFamily(*assets, *copies), services,
                                       [](Qt::ScreenOrientation) { });
    standalone::ReaderController second(paths, engineFontInputs(*assets, {}, {}),
                                        placeholderFontFamily(*assets, *copies), services,
                                        [](Qt::ScreenOrientation) { });
    const auto drain = qScopeGuard([&] {
        second.close();
        first.close();
        if (!QTest::qWaitFor([&] { return first.idle() && second.idle(); }, 10000))
            QTest::qFail("Readers did not drain", __FILE__, __LINE__);
    });
    connect(&first, &standalone::ReaderController::opened, &first, [&] { first.window()->show(); });
    connect(&second, &standalone::ReaderController::opened, &second,
            [&] { second.window()->show(); });
    QSignalSpy firstOpened(&first, &standalone::ReaderController::opened);
    QSignalSpy secondOpened(&second, &standalone::ReaderController::opened);
    first.open(book, QSize(600, 800), "first-window");
    QTRY_COMPARE_WITH_TIMEOUT(firstOpened.count(), 1, 10000);
    QTRY_VERIFY(first.window()->readyForPresentation());
    // Put an active interval on disk before testing recovery ownership.
    first.window()->checkpoint();
    second.open(book, QSize(600, 800), "second-window");
    QTRY_COMPARE_WITH_TIMEOUT(secondOpened.count(), 1, 10000);
    QTRY_VERIFY(second.window()->readyForPresentation());
    int live = 0;
    QVERIFY(storage::profileTransaction(paths.directory, [&](QSqlDatabase &db) {
        QSqlQuery query(db);
        if (!query.exec(
                    "SELECT COUNT(*) FROM reading_sessions WHERE source_key='first-window' AND status='active'")
            || !query.next())
            return false;
        live = query.value(0).toInt();
        return true;
    }));
    QCOMPARE(live, 1);
}

// Checks that a standalone host with a parsed-book folder saves the book
// when the reader closes and that the next opening builds the whole book
// from there. The menu shows the hourglass while the book is laid out,
// but not for a quick load from the cache.
void DesktopTests::standaloneReopensParsedBook()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    storage::Paths paths{ directory.path() };
    // Hybrid saves only the whole book, once a page turn has shown it.
    renderingMode::setOverride(2);
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(400);
    const auto restoreMode = qScopeGuard([quiet] {
        renderingMode::setOverride(-1);
        renderingMode::setBuildQuietMilliseconds(quiet);
    });
    // The engine worker sends these events.
    std::atomic_int built{ 0 }, fromCache{ 0 }, wholeRenders{ 0 }, saves{ 0 }, savedBooks{ 0 };
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    setDiagnosticObserver([&](const QJsonObject &event) {
        const auto name = event.value("event").toString();
        if (name == QLatin1String("full-document-ready")) {
            ++(event.value("from_cache").toBool() ? fromCache : built);
        } else if (name == QLatin1String("render-end")
                   && event.value("book_fraction").toDouble() < 0) {
            ++wholeRenders;
        } else if (name == QLatin1String("document-cache-save")) {
            ++saves;
            if (event.value("saved").toBool())
                ++savedBooks;
        }
    });
    const auto quietLog = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    const auto services = [] {
        auto result = desktop::readerHostServices();
        result.lifecycle.suspended = [] { return false; };
        // The device status row, where the hourglass shows.
        result.display.devicePreview = [] { return true; };
        return result;
    };
    // Opens the book and the menu, waits for the whole book, shows it and
    // closes. Reports whether the menu showed the hourglass.
    const auto read = [&](bool &counted) {
        standalone::ReaderController controller(paths, fixtureFonts(), fixturePlaceholder(),
                                                services, [](Qt::ScreenOrientation) { });
        controller.setDocumentCacheDirectory(paths.documentCache());
        QSignalSpy opened(&controller, &standalone::ReaderController::opened);
        connect(&controller, &standalone::ReaderController::opened, &controller,
                [&] { controller.window()->show(); });
        const int whole = built + fromCache;
        controller.open(book, QSize(600, 800));
        if (!QTest::qWaitFor([&] { return opened.count() == 1; }, 30000)) {
            qWarning("The book did not open");
            return false;
        }
        auto *page = controller.window()->findChild<QWidget *>("readingPage");
        if (!page) {
            qWarning("No reading page");
            return false;
        }
        QTest::mouseClick(page, Qt::LeftButton, {}, page->rect().center());
        auto *menu = controller.window()->findChild<QWidget *>("readingMenuSettings");
        if (!QTest::qWaitFor([&] { return menu && menu->isVisible(); }, 3000)) {
            qWarning("The menu did not open");
            return false;
        }
        auto *label = controller.window()->findChild<QLabel *>("menuSession");
        counted = false;
        if (!QTest::qWaitFor(
                    [&] {
                        counted = counted || (label && !label->accessibleName().isEmpty());
                        return built + fromCache > whole;
                    },
                    15000)) {
            qWarning("The whole book was not ready");
            return false;
        }
        QTest::mouseClick(page, Qt::LeftButton, {}, page->rect().center());
        const int rendersBefore = wholeRenders;
        for (int turn = 0; turn < 3 && wholeRenders == rendersBefore; ++turn) {
            test::skipPageTurnWindow();
            controller.window()->pageButton(1);
            if (QTest::qWaitFor([&] { return wholeRenders > rendersBefore; }, 3000))
                break;
        }
        if (wholeRenders == rendersBefore) {
            qWarning("The reader did not show the whole book");
            return false;
        }
        const int savesBefore = saves;
        // Leave the book as a reader does. The controller's own close is
        // for shutdown and does not keep the book.
        controller.window()->close();
        if (!QTest::qWaitFor([&] { return controller.idle() && saves > savesBefore; }, 30000)) {
            qWarning("No save after closing");
            return false;
        }
        return true;
    };
    bool counted = false;
    QVERIFY(read(counted));
    QCOMPARE(built.load(), 1);
    QCOMPARE(fromCache.load(), 0);
    QCOMPARE(savedBooks.load(), 1);
    QVERIFY(counted);
    QVERIFY(read(counted));
    QCOMPARE(built.load(), 1);
    QCOMPARE(fromCache.load(), 1);
    QVERIFY(!counted);
}

// A cold direct launch runs once the current loading screen has painted.
void DesktopTests::directOpeningWaitsForPaint()
{
    QTemporaryDir directory;
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    standalone::StartScreen start(desktop::readerHostServices().display.presentation, store,
                                  [] { return 1; });
    start.resize(640, 800);
    int opens = 0;
    const auto key = QFileInfo(book).absoluteFilePath();
    QVERIFY(store.addBook(key));
    start.showOpening(key);
    QVERIFY(!start.openingThumbnail().isNull());
    const auto entry = store.index().books.value(key);
    start.library()->cacheCover(entry, QImage(1024, 1024, QImage::Format_RGB32));
    start.showOpening(key);
    QVERIFY(start.openingThumbnail().isNull());
    start.afterOpeningPaint([&] { ++opens; });
    QCoreApplication::processEvents();
    QCOMPARE(opens, 0);
    // Replacing a pending launch drops the callback with the old splash.
    start.showOpening(key + ".unknown");
    QVERIFY(start.openingThumbnail().isNull());
    start.afterOpeningPaint([&] { ++opens; });
    start.show();
    QTRY_COMPARE(opens, 1);
    start.repaint();
    QCoreApplication::processEvents();
    QCOMPARE(opens, 1);
}

void DesktopTests::openingProgressStages_data()
{
    QTest::addColumn<bool>("cached");
    QTest::newRow("engine") << false;
    QTest::newRow("shelf") << true;
}

// The opening bar moves in three steps: text, layout and window.
void DesktopTests::openingProgressStages()
{
    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    standalone::ReaderController controller(
            paths, fixtureFonts(), fixturePlaceholder(),
            [] {
                auto services = desktop::readerHostServices();
                services.lifecycle.suspended = [] { return false; };
                return services;
            },
            [](Qt::ScreenOrientation) {});
    const auto drain = qScopeGuard([&] {
        controller.close();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Opening controller did not drain", __FILE__, __LINE__);
    });
    // The host chooses the resource folders on the GUI thread. Opening
    // those folders must wait for the book's worker job.
    const auto resourcesOnWorker = std::make_shared<std::atomic_bool>(false);
    controller.setOpeningResources([resourcesOnWorker](OpenRequest &request) {
        QCOMPARE(QThread::currentThread(), qApp->thread());
        QCOMPARE(request.path, book);
        request.resources = [factory = std::move(request.resources), resourcesOnWorker](
                                    const auto &sizes, const auto &font, auto rejected) {
            resourcesOnWorker->store(QThread::currentThread() == engineWorkerState()->thread);
            return factory(sizes, font, std::move(rejected));
        };
    });
    QVector<int> progress;
    // The window step gets an event-loop pass before presentation, so a
    // host that sends paints from its event loop can show it.
    bool windowStepPassed = false, passedBeforeOpened = false;
    connect(&controller, &standalone::ReaderController::openingProgress, &controller,
            [&](int percent) {
                progress.append(percent);
                if (percent == openingBarWindow)
                    QTimer::singleShot(0, &controller, [&] { windowStepPassed = true; });
            });
    QSignalSpy opened(&controller, &standalone::ReaderController::opened);
    connect(&controller, &standalone::ReaderController::opened, &controller,
            [&] { passedBeforeOpened = windowStepPassed; });
    QFETCH(bool, cached);
    QSignalSpy covers(&controller, &standalone::ReaderController::openingCover);
    QImage thumbnail;
    if (cached) {
        thumbnail = QImage(240, 160, QImage::Format_RGB32);
        thumbnail.fill(Qt::red);
    }
    controller.open(book, QSize(600, 800), {}, false, {}, thumbnail);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QVERIFY(resourcesOnWorker->load());
    QCOMPARE(covers.size(), cached ? 0 : 1);
    if (!cached)
        QVERIFY(!qvariant_cast<QImage>(covers.first().first()).isNull());
    const auto png =
            QByteArray::fromBase64(controller.lastBook().value("cover").toString().toLatin1());
    const auto recent = QImage::fromData(png);
    QVERIFY(!recent.isNull());
    QVERIFY(recent.width() <= 120 && recent.height() <= 180);
    if (cached) {
        QCOMPARE(recent.size(), QSize(120, 80));
        QCOMPARE(recent.pixelColor(10, 10), QColor(Qt::red));
    }
    QVERIFY(progress.contains(openingBarEngine) && progress.contains(openingBarWindow));
    QVERIFY(passedBeforeOpened);
    // A quick engine moves the bar only when the text is parsed and when
    // the layout is done.
    QCOMPARE(openingProgressPercent(OpeningStage::Text, 50, 0), 0);
    QCOMPARE(openingProgressPercent(OpeningStage::Pages, 50, 0), openingBarText);
    QCOMPARE(openingProgressPercent(OpeningStage::Ready, 0, 0), openingBarEngine);
    // A slow engine fills each step in coarse parts, never the next step.
    const auto slow = openingSlowEngineMilliseconds;
    QCOMPARE(openingProgressPercent(OpeningStage::Content, 0, slow), 0);
    QCOMPARE(openingProgressPercent(OpeningStage::Text, 50, slow), 16);
    QCOMPARE(openingProgressPercent(OpeningStage::Pages, 50, slow), 50);
    QCOMPARE(openingProgressPercent(OpeningStage::Pages, 100, slow), 58);
    QCOMPARE(openingProgressPercent(OpeningStage::Ready, 100, slow), openingBarEngine);
    QVERIFY(openingBarText < openingBarEngine && openingBarEngine < openingBarWindow);
    QCOMPARE(progress.last(), 100);
    QCOMPARE(progress.count(100), 1);
    QVERIFY(std::is_sorted(progress.cbegin(), progress.cend()));
    auto *reader = controller.window();
    QVERIFY(reader);
    reader->show();
    QVERIFY(platform::screenCleanupPending(reader));
    platform::takeScreenCleanup(reader);
    reader->hide();
    reader->show();
    QVERIFY(!platform::screenCleanupPending(reader));
}
