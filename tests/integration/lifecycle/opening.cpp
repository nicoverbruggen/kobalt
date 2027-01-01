#include "suite.h"
#include "fixture.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "reading/appearance_settings.h"

using namespace lifecycle;

// Back during the moved copy's first layout preserves the old checkpoint.
void ReaderLifecycleTests::cancelMovedBookDuringPagination()
{
    const auto paths = testPaths();
    const auto original = QDir(paths.directory).filePath("original.epub");
    const auto moved = QDir(paths.directory).filePath("moved.epub");
    QVERIFY(test::writeBook(paths.directory, "original.epub", test::songbook(100)));
    renderingMode::setOverride(0);
    const auto mode = qScopeGuard([] { renderingMode::setOverride(-1); });

    ReaderLifecycleController controller(
            paths, testFonts, testPlaceholder,
            [] {
                auto services = desktop::readerHostServices();
                services.lifecycle.suspended = [] { return false; };
                return services;
            },
            [](Qt::ScreenOrientation) {});
    const auto drain = qScopeGuard([&] {
        if (!controller.idle())
            controller.closeForShutdown();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Opening controller did not drain", __FILE__, __LINE__);
    });
    controller.setDocumentCacheDirectory({});
    QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
    QSignalSpy closed(&controller, &ReaderLifecycleController::closed);
    QSignalSpy failed(&controller, &ReaderLifecycleController::failed);
    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { controller.window()->show(); });
    const auto position = [&] {
        return controller.window()->automation().inspect().value("position").toString();
    };
    controller.open(original, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!position().isEmpty());
    const auto first = position();
    controller.window()->automation().scriptedPageButton(1);
    QTRY_VERIFY(!position().isEmpty() && position() != first);
    const auto checkpoint = position();
    controller.close();
    QTRY_COMPARE(closed.count(), 1);
    const auto originalState = controller.savedState(original);
    QCOMPARE(originalState.value("position").toString(), checkpoint);
    const auto lastBook = controller.lastBook();
    QCOMPARE(lastBook.value("path").toString(), original);
    QVERIFY(QFile::rename(original, moved));

    bool sawPagination = false;
    bool cancel = true;
    connect(&controller, &ReaderLifecycleController::openingProgress, &controller,
            [&](int, OpeningStage stage) {
                if (stage != OpeningStage::Pages || sawPagination)
                    return;
                sawPagination = true;
                if (cancel)
                    controller.close();
            });
    opened.clear();
    controller.open(moved, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 2, 30000);
    QVERIFY(sawPagination);
    QVERIFY(controller.idle());
    QVERIFY(!controller.window());
    QCOMPARE(opened.count(), 0);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(controller.savedState(original), originalState);
    const auto alias = controller.savedState(moved);
    QVERIFY(alias.isEmpty() || alias.value("position").toString() == checkpoint);
    QCOMPARE(storage::readRecord(paths.directory, "last-book", paths.directory + "/last-book.json",
                                 256 * 1024)
                     .object,
             lastBook);

    cancel = false;
    sawPagination = false;
    controller.open(moved, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QVERIFY(sawPagination);
    QTRY_COMPARE(position(), checkpoint);
    QVERIFY(controller.reading());
    QCOMPARE(failed.count(), 0);
    controller.close();
    QTRY_COMPARE(closed.count(), 3);
    QCOMPARE(opened.count(), 1);
    QCOMPARE(controller.savedState(moved).value("position").toString(), checkpoint);
}

// A turn across a layout boundary counts once and either page can be restored by anchor.
void ReaderLifecycleTests::benchmarkChapterNavigation()
{
    renderingMode::setOverride(1);
    const auto restoreMode = qScopeGuard([] { renderingMode::setOverride(-1); });
    const auto paths = testPaths();
    const QJsonObject preferences{
        { "two_columns_landscape", true },
        { "publisher_page_numbers", true },
        { "header_footer", "custom" },
        { "header_footer_custom", QJsonObject{ { "bottom_center", "time" } } },
        { "header_footer_text", QJsonObject{ { "footer_size", "off" } } }
    };
    QVERIFY(storage::writeJson(paths.preferences(), preferences));
    const auto original = storage::readPreferences(paths.preferences()).object;
    const QSize landscape(1024, 758);
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.benchmarkTypography = true;
    host.open(fixture(), landscape);
    QTRY_VERIFY_WITH_TIMEOUT(host.window(), 30000);
    auto *reader = host.window();
    reader->show();
    const auto state = [&] { return reader->automation().benchmarkState(); };
    const auto idle = [&] { return !state().value("busy").toBool(true); };
    const auto anchor = [&] { return state().value("page_start").toString(); };
    QTRY_VERIFY(idle());
    // The temporary typography keeps the benchmark in one column, even in landscape.
    QCOMPARE(host.session()->state().value("columns").toInt(), 1);
    auto *page = dynamic_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    QVERIFY(page && page->showFooter());
    QCOMPARE(page->chrome.slotFields[4], headerfooter::Field::BookPage);
    QTRY_VERIFY(!page->slotContents[4].text.isEmpty());
    const auto first = anchor();
    QVERIFY(!first.isEmpty());
    QCOMPARE(state().value("full_document"), QJsonValue(false));
    QVERIFY(!state().value("continues_before").toBool(true));
    QVERIFY(state().value("continues_after").toBool());
    const int last = state().value("pages").toInt() - 1;
    QVERIFY(reader->automation().benchmarkCommand(3, last));
    QTRY_VERIFY(idle() && state().value("page").toInt(-1) == last);
    const auto before = anchor();
    QVERIFY(reader->automation().benchmarkCommand(1, 0));
    QTRY_VERIFY(idle() && state().value("forward_turns").toInt() == 1);
    const auto next = anchor();
    QVERIFY(!next.isEmpty() && next != before);
    QVERIFY(state().value("continues_before").toBool());
    QVERIFY(reader->automation().benchmarkCommand(2, 0));
    QTRY_VERIFY(idle() && state().value("backward_turns").toInt() == 1);
    QCOMPARE(anchor(), before);
    QVERIFY(!reader->automation().benchmarkCommand(5, 0, QString()));
    QVERIFY(reader->automation().benchmarkCommand(5, 0, next));
    QTRY_VERIFY(idle() && anchor() == next);
    QVERIFY(host.session()->goToFraction(1));
    QTRY_VERIFY(idle() && !state().value("continues_after").toBool(true)
                && state().value("next_page") == state().value("page"));
    QVERIFY(reader->automation().benchmarkCommand(4, 0));
    QTRY_VERIFY(idle() && anchor() == first);
    QCOMPARE(state().value("forward_turns").toInt(), 1);
    QCOMPARE(state().value("backward_turns").toInt(), 1);

    host.shutdown();
    QTRY_VERIFY(host.idle());
    QCOMPARE(storage::readPreferences(paths.preferences()).object, original);
    auto benchmark = preferences;
    appearance::applyBenchmarkLayout(benchmark);
    QCOMPARE(renderingMode::fromPreferences(benchmark), renderingMode::Mode::Accurate);
    renderingMode::setOverride(-1);
    renderingMode::apply(benchmark);
    host.open(fixture(), landscape);
    QTRY_VERIFY_WITH_TIMEOUT(host.window(), 30000);
    reader = host.window();
    reader->show();
    QTRY_VERIFY(idle());
    QVERIFY(!host.session()->state().contains("book_fraction"));
    QCOMPARE(state().value("full_document"), QJsonValue(true));
    QVERIFY(reader->automation().benchmarkCommand(5, 0, next));
    QTRY_VERIFY(idle() && anchor() == next);
    auto *wholeBook = dynamic_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    QVERIFY(wholeBook && wholeBook->showFooter());
    QTRY_VERIFY(!wholeBook->footerImage().isNull());
    const auto footer = wholeBook->footerImage();
    const auto number = wholeBook->slotContents[4].text;
    QVERIFY(reader->automation().benchmarkCommand(1, 0));
    QTRY_VERIFY(idle() && state().value("forward_turns").toInt() == 1);
    QTRY_VERIFY(wholeBook->slotContents[4].text != number);
    QTRY_VERIFY(wholeBook->footerImage() != footer);
    const auto wholeBookPage = anchor();

    host.shutdown();
    QTRY_VERIFY(host.idle());
    renderingMode::setOverride(2);
    host.open(fixture(), landscape);
    QTRY_VERIFY_WITH_TIMEOUT(host.window(), 30000);
    reader = host.window();
    reader->show();
    QTRY_VERIFY(idle());
    QVERIFY(host.session()->state().contains("book_fraction"));
    QVERIFY(reader->automation().benchmarkCommand(5, 0, wholeBookPage));
    QTRY_VERIFY(idle() && anchor() == wholeBookPage);
    QCOMPARE(state().value("forward_turns").toInt(), 0);
    QCOMPARE(state().value("backward_turns").toInt(), 0);
}

void ReaderLifecycleTests::developmentOptions_data()
{
    QTest::addColumn<int>("action");
    QTest::addColumn<bool>("available");
    QTest::addColumn<bool>("succeeds");
    QTest::newRow("unsupported") << -1 << false << false;
    QTest::newRow("unavailable-book") << 0 << false << false;
    QTest::newRow("failed") << 0 << true << false;
    QTest::newRow("new-position") << 0 << true << true;
    QTest::newRow("duplicate") << 1 << true << true;
    QTest::newRow("older-position") << 2 << true << true;
    QTest::newRow("finished") << 3 << true << true;
    QTest::newRow("save-failure") << 4 << true << true;
}

// Checks host-controlled availability, typed simulation actions and failed results.
void ReaderLifecycleTests::developmentOptions()
{
    QFETCH(int, action);
    QFETCH(bool, available);
    QFETCH(bool, succeeds);
    QString queriedIdentity;
    ReadingProgress received;
    int calls = 0;
    auto selected = ProgressSimulation::NewPosition;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        if (action < 0)
            return;
        services.diagnostics.progressDescription = "Host progress simulation";
        services.diagnostics.progressAvailable = [&](const QString &identity) {
            queriedIdentity = identity;
            return available;
        };
        services.diagnostics.simulateProgress = [&](ProgressSimulation kind,
                                                    const ReadingProgress &progress) {
            ++calls;
            selected = kind;
            received = progress;
            return succeeds;
        };
    };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QVERIFY(openSettings(host, "settingsAbout"));
    auto *entry = host.window()->findChild<QPushButton *>("settingsDebugProgress");
    if (action < 0) {
        QVERIFY(!entry);
        return;
    }
    QVERIFY(entry);
    entry->click();
    auto *card = host.window()->findChild<QWidget *>("progressDebug");
    QVERIFY(card);
    QCOMPARE(queriedIdentity, host.book()->identity());
    auto hasMessage = [&](const QString &message) {
        for (auto *label : card->findChildren<QLabel *>())
            if (label->text() == message)
                return true;
        return false;
    };
    QVERIFY(hasMessage("Host progress simulation"));
    const char *names[] = { "debugNewPosition", "debugDuplicate", "debugStale", "debugFinished",
                            "debugSaveFailure" };
    const ProgressSimulation kinds[] = { ProgressSimulation::NewPosition,
                                         ProgressSimulation::Duplicate,
                                         ProgressSimulation::OlderPosition,
                                         ProgressSimulation::Finished,
                                         ProgressSimulation::SaveFailure };
    for (const auto *name : names) {
        auto *button = card->findChild<QPushButton *>(name);
        QVERIFY(button);
        QCOMPARE(button->isEnabled(), available);
    }
    const auto expected = host.book()->readProgress();
    card->findChild<QPushButton *>(names[action])->click();
    QCOMPARE(calls, available ? 1 : 0);
    if (!available)
        return;
    QCOMPARE(selected, kinds[action]);
    QCOMPARE(received.book, expected.book);
    QCOMPARE(received.location, expected.location);
    QCOMPARE(received.modified, expected.modified);
    QCOMPARE(received.status, expected.status);
    if (succeeds) {
        QTRY_VERIFY(!host.window()->findChild<QWidget *>("progressDebug"));
    } else {
        QVERIFY(hasMessage(
                strings::get("reader.the_simulation_failed_no_successful_update_was_reported")));
    }
}

void ReaderLifecycleTests::developmentStateReports_data()
{
    QTest::addColumn<bool>("details");
    QTest::addColumn<bool>("continuous");
    QTest::newRow("ordinary") << false << false;
    QTest::newRow("detailed") << true << false;
    QTest::newRow("continuous") << false << true;
    QTest::newRow("continuous-detailed") << true << true;
}

// Checks opt-in routine and detailed reports without disabling lifecycle snapshots.
void ReaderLifecycleTests::developmentStateReports()
{
    QFETCH(bool, details);
    QFETCH(bool, continuous);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.diagnostics.detailedStateReports = details;
        services.diagnostics.continuousStateReports = continuous;
    };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(host.window()->readyForPresentation());
    QTRY_VERIFY(!host.session()->busy());
    // Opening always takes a snapshot. Drain it before checking whether
    // the later progress choice produces an opt-in routine report.
    QTRY_VERIFY(QFile::exists(testPaths().stateReport));
    QTRY_VERIFY(!host.window()->pendingStorageSave());
    QVERIFY(QFile::remove(testPaths().stateReport));
    host.progress->publish({ identity, "OEBPS/c3.xhtml#kobo.8.1:7", 200, 1, true });
    host.window()->progressTick();
    QPushButton *keep = nullptr;
    QTRY_VERIFY((keep = host.window()->findChild<QPushButton *>("keepPosition"))
                && keep->isVisible());
    QVERIFY(click(canvas, keep));
    QTRY_VERIFY(!host.window()->pendingStorageSave());
    QCOMPARE(QFile::exists(testPaths().stateReport), continuous);
    host.window()->checkpoint();
    QTRY_VERIFY(!host.window()->pendingStorageSave());
    const auto report = storage::readJson(testPaths().stateReport);
    QVERIFY(report.contains("page"));
    QCOMPARE(report.contains("links"), details);
    QCOMPARE(report.contains("word_counts"), details);
    QCOMPARE(report.contains("reading_estimates"), details);
}
