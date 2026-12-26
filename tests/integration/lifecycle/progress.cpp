#include "suite.h"
#include "fixture.h"
#include "ui/controls/widget_traits.h"

using namespace lifecycle;

void ReaderLifecycleTests::progressChoiceKeepAndGo_data()
{
    QTest::addColumn<bool>("go");
    QTest::addColumn<bool>("sameTimestamp");
    QTest::addColumn<bool>("roundTrip");
    QTest::addColumn<bool>("closeBook");
    QTest::newRow("keep") << false << false << false << false;
    QTest::newRow("go") << true << false << false << false;
    QTest::newRow("equal-time-keep") << false << true << false << false;
    QTest::newRow("equal-time-go") << true << true << false << false;
    QTest::newRow("offset-round-trip") << false << true << true << false;
    QTest::newRow("offset-round-trip-close") << false << true << true << true;
    QTest::newRow("equal-time-keep-close") << false << true << false << true;
}

void ReaderLifecycleTests::progressChoiceKeepAndGo()
{
    QFETCH(bool, go);
    QFETCH(bool, sameTimestamp);
    QFETCH(bool, roundTrip);
    QFETCH(bool, closeBook);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress = std::make_shared<test::HostProgress>();
    host.progress->current = { identity,
                               roundTrip ? "OEBPS/c1.xhtml#kobo.1.1:105" : "OEBPS/c1.xhtml", 100, 1,
                               true };
    host.positions = nickel::positionCodec();
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.session()->go(0));
    QTRY_VERIFY(!host.session()->busy());
    host.progress->publish(host.progress->current);
    const int initialReads = host.progress->reads;
    host.window()->progressTick();
    QCOMPARE(host.progress->reads, initialReads + 1);
    QVERIFY(!host.book()->pendingProgress());
    QVERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
    QString mappingError;
    const auto precise = host.session()->savedNativePosition(&mappingError);
    QVERIFY2(mappingError.isEmpty(), qPrintable(mappingError));
    if (roundTrip) {
        const auto anchor = host.session()->state().value("position").toString();
        host.progress->publish({ identity, "OEBPS/c1.xhtml#kobo.1.1:0", 100, 1, true });
        if (closeBook) {
            host.window()->close();
            QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 3000);
            QCOMPARE(host.progress->writes, 1);
            QCOMPARE(host.progress->current.location, precise);
            return;
        }
        host.window()->progressTick();
        QCoreApplication::processEvents();
        QVERIFY(!host.book()->pendingProgress());
        QVERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
        QCOMPARE(host.session()->state().value("position").toString(), anchor);
        return;
    }
    // Another device saved a position later in the book.
    const ReadingProgress synced{ identity, "OEBPS/c3.xhtml#kobo.8.1:7", sameTimestamp ? 100 : 200,
                                  1, true };
    if (closeBook) {
        QVERIFY(clickAt(canvas, host.window()->rect().center()));
        QTRY_VERIFY(panelVisible(host.window(), "readingMenuReturn"));
    }
    host.progress->publish(synced);
    if (closeBook)
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuReturn")));
    else
        host.window()->progressTick();
    QWidget *card = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((card = host.window()->findChild<QWidget *>("syncedPosition"))
                                     && card->isVisible(),
                             10000);
    auto *message = card->findChild<QLabel *>("syncedPositionMessage");
    QVERIFY(message);
    QCOMPARE(message->text(), strings::get("sync.after"));
    const int before = host.session()->page();
    QPointer<QPushButton> goButton = card->findChild<QPushButton *>("goToSyncedPosition");
    auto *choice = go ? goButton.data() : card->findChild<QPushButton *>("keepPosition");
    QVERIFY(choice);
    QVERIFY(click(canvas, choice));
    if (closeBook) {
        QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 3000);
        QCOMPARE(host.progress->writes, 1);
        QCOMPARE(host.progress->current.location, precise);
        return;
    }
    if (!go) {
        // Keep retires the prompt before Qt deletes it. A late Go signal
        // must not start an import or move the reader to the synced page.
        QVERIFY(goButton && !goButton->isVisible());
        QVERIFY(!host.session()->busy());
        goButton->click();
        QVERIFY(!host.session()->busy());
    }
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
    QTRY_VERIFY(!host.session()->busy());
    if (go)
        QVERIFY(host.session()->page() > before);
    else
        QCOMPARE(host.session()->page(), before);
    // The choice is remembered: the same saved position does not ask again.
    host.progress->publish(synced);
    const int reads = host.progress->reads;
    host.window()->progressTick();
    QCOMPARE(host.progress->reads, reads + 1);
    QVERIFY(!host.book()->pendingProgress());
    QVERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
}

// A newer synced position waits for the current panel or save error to close.
void ReaderLifecycleTests::progressChoiceWaitsForSettings_data()
{
    QTest::addColumn<QString>("panel");
    QTest::newRow("settings") << QString("settings");
    QTest::newRow("image") << QString("image");
    QTest::newRow("save-error") << QString("save-error");
}

void ReaderLifecycleTests::progressChoiceWaitsForSettings()
{
    QFETCH(QString, panel);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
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
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    host.window()->progressTick();
    QPushButton *close = nullptr;
    if (panel == "save-error") {
        host.progress->failFinish = true;
        host.window()->close();
        QTRY_VERIFY(host.window()
                    && (close = host.window()->findChild<QPushButton *>("closeSaveReturn")));
        host.progress->failFinish = false;
        QCOMPARE(host.progress->finishAttempts, 1);
    } else if (panel == "image") {
        auto *viewer =
                static_cast<ImageViewer *>(host.window()->findChild<QWidget *>("imageViewer"));
        QVERIFY(viewer);
        viewer->open();
        QImage picture(200, 200, QImage::Format_RGB32);
        picture.fill(Qt::white);
        viewer->setImage(picture);
        close = viewer->findChild<QPushButton *>("imageClose");
    } else {
        auto *page = host.window()->findChild<QWidget *>("readingPage");
        QVERIFY(page);
        QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
        QTRY_VERIFY(host.window()->findChild<QWidget *>("readingMenuControlsTop")->isVisible());
        QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuSettings")));
        close = host.window()->findChild<QPushButton *>("settingsClose");
    }
    QTRY_VERIFY(close && close->isVisible());
    // Leave the platform notification pending until the reader can show the choice.
    host.progress->publish({ identity, "OEBPS/c3.xhtml#kobo.8.1:7", 200, 1, true });
    host.window()->progressTick();
    QVERIFY(host.progress->changed);
    QVERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
    QVERIFY(click(canvas, close));
    // Settings closes directly to reading.
    if (panel == "settings") {
        auto *top = host.window()->findChild<QWidget *>("readingMenuControlsTop");
        QTRY_VERIFY(!top->isVisible());
    }
    // The reader asks without another progress check.
    QWidget *card = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((card = host.window()->findChild<QWidget *>("syncedPosition"))
                                     && card->isVisible(),
                             10000);
    auto *keep = card->findChild<QPushButton *>("keepPosition");
    QVERIFY(keep);
    QVERIFY(click(canvas, keep));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
}

// Checks that a newer synced position waits while the bookmark list or the menu covers the page.
void ReaderLifecycleTests::progressChoiceWaitsForBookmarks()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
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
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    host.window()->progressTick();
    auto *page = host.window()->findChild<QWidget *>("readingPage");
    auto *top = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    auto *list = host.window()->findChild<QWidget *>("bookmarkList");
    QVERIFY(page && top && list);
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(top->isVisible());
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("readingMenuBookmarks")));
    QTRY_VERIFY(list->isVisible());
    // The platform reports a newer position while Bookmarks is open.
    host.progress->publish({ identity, "OEBPS/c3.xhtml#kobo.8.1:7", 200, 1, true });
    host.window()->progressTick();
    QVERIFY(host.progress->changed);
    QVERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
    QVERIFY(click(canvas, host.window()->findChild<QPushButton *>("bookmarkListClose")));
    QTRY_VERIFY(!list->isVisible());
    // The menu still covers the page, so the choice keeps waiting.
    QVERIFY(top->isVisible());
    host.window()->progressTick();
    QVERIFY(host.progress->changed);
    QVERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->rect().center())));
    QTRY_VERIFY(!top->isVisible());
    // The reader asks without another progress check.
    QWidget *card = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((card = host.window()->findChild<QWidget *>("syncedPosition"))
                                     && card->isVisible(),
                             10000);
    auto *keep = card->findChild<QPushButton *>("keepPosition");
    QVERIFY(keep);
    QVERIFY(click(canvas, keep));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
}

void ReaderLifecycleTests::finishedSyncWithoutPositionKeepsLocalReading()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    auto paths = testPaths();
    paths.directory = root.path();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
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
    QTRY_VERIFY(!host.session()->busy());
    const auto original = host.session()->state().value("position");
    host.progress->publish({ identity, {}, 200, 2, true });
    host.window()->progressTick();
    QWidget *card = nullptr;
    QTRY_VERIFY((card = host.window()->findChild<QWidget *>("syncedPosition"))
                && card->isVisible());
    auto *message = card->findChild<QLabel *>("syncedPositionMessage");
    QVERIFY(message);
    QCOMPARE(message->text(), strings::get("sync.finished"));
    host.window()->sleepReader();
    QVERIFY(!card->isVisible());
    host.window()->sleepViewReady();
    host.window()->wakeReader();
    host.window()->progressTick();
    QTRY_VERIFY(card->isVisible());
    QCOMPARE(host.session()->state().value("position"), original);
    auto *go = card->findChild<QPushButton *>("goToSyncedPosition");
    QVERIFY(go);
    QVERIFY(go->isHidden());
    auto *keep = card->findChild<QPushButton *>("keepPosition");
    QVERIFY(keep);
    QVERIFY(ui::WidgetTraits::isPrimaryAction(keep));
    QVERIFY(click(canvas, keep));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
    QCOMPARE(host.session()->state().value("position"), original);
    host.progress->publish(host.progress->current);
    const int reads = host.progress->reads;
    host.window()->progressTick();
    QCOMPARE(host.progress->reads, reads + 1);
    QVERIFY(!host.book()->pendingProgress());
    QVERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
    QCOMPARE(host.session()->state().value("position"), original);
}

void ReaderLifecycleTests::progressChoiceForOlderAlert()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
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
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.session()->go(0));
    QTRY_VERIFY(!host.session()->busy());
    host.progress->publish({ identity, "OEBPS/c2.xhtml#kobo.5.1:3", 200, 1, true });
    host.window()->progressTick();
    QWidget *card = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((card = host.window()->findChild<QWidget *>("syncedPosition"))
                                     && card->isVisible(),
                             10000);
    // A newer position arrives while the first alert is open. Keeping the
    // first one must not accept the newer one, so the reader asks again.
    // A tick while the engine is busy hides the alert until the next tick,
    // so tick only when it is idle.
    QPointer<QWidget> first(card);
    // Positions no other test has accepted, so neither counts as already chosen.
    host.progress->publish({ identity, "OEBPS/c3.xhtml#kobo.12.1:3", 300, 1, true });
    QTRY_VERIFY(!host.session()->busy());
    host.window()->progressTick();
    QTRY_VERIFY(first && first->isVisible());
    auto *keep = first->findChild<QPushButton *>("keepPosition");
    QVERIFY(keep);
    QVERIFY(click(canvas, keep));
    QTRY_VERIFY(!first);
    QTRY_VERIFY_WITH_TIMEOUT((card = host.window()->findChild<QWidget *>("syncedPosition"))
                                     && card->isVisible(),
                             10000);
    auto *keepNewer = card->findChild<QPushButton *>("keepPosition");
    QVERIFY(keepNewer);
    QVERIFY(click(canvas, keepNewer));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
}

void ReaderLifecycleTests::progressChoiceUnavailablePosition_data()
{
    QTest::addColumn<QString>("location");
    QTest::addColumn<bool>("tryToGo");
    QTest::newRow("try-to-go") << QString("OEBPS/missing.xhtml#kobo.1.1:0") << true;
    QTest::newRow("keep-local") << QString("epubcfi(/6/9998!/4/2)") << false;
}

void ReaderLifecycleTests::progressChoiceUnavailablePosition()
{
    QFETCH(QString, location);
    QFETCH(bool, tryToGo);
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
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
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    const int before = host.session()->page();
    // A saved position the book cannot place still offers the choice, and
    // going there reports that it is unavailable instead of moving.
    host.progress->publish({ identity, location, 200, 1, true });
    host.window()->progressTick();
    QWidget *card = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((card = host.window()->findChild<QWidget *>("syncedPosition"))
                                     && card->isVisible(),
                             10000);
    auto *message = card->findChild<QLabel *>("syncedPositionMessage");
    QVERIFY(message);
    QCOMPARE(message->text(), strings::get("sync.unlocated"));
    auto *go = card->findChild<QPushButton *>("goToSyncedPosition");
    QVERIFY(go);
    auto *keep = card->findChild<QPushButton *>("keepPosition");
    QVERIFY(keep);
    if (tryToGo) {
        QVERIFY(click(canvas, go));
        QTRY_COMPARE_WITH_TIMEOUT(message->text(), strings::get("sync.position_unavailable"),
                                  10000);
        QTRY_VERIFY(keep->isEnabled());
        QVERIFY(go->isHidden());
        QCOMPARE(keep->text(), strings::get("common.ok"));
        QVERIFY(ui::WidgetTraits::isPrimaryAction(keep));
    }
    QCOMPARE(host.session()->page(), before);
    QVERIFY(click(canvas, keep));
    QTRY_VERIFY(!host.window()->findChild<QWidget *>("syncedPosition"));
    QSignalSpy closed(&host, &ReaderFixture::closed);
    host.window()->close();
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QCOMPARE(host.progress->writeAttempts, 0);
    QCOMPARE(host.progress->current.location, location);
}

// Checks that the footer, progress bar, Stats, sleep snapshot and saved book percent agree at the first, a middle and the last page, and that a book marked as finished sleeps at 100%.
void ReaderLifecycleTests::progressPercentagesAgree_data()
{
    QTest::addColumn<int>("position");
    QTest::newRow("first") << 0;
    QTest::newRow("middle") << 1;
    QTest::newRow("last") << 2;
    QTest::newRow("finished") << 3;
    QTest::newRow("scoped-native-sleep") << 4;
    QTest::newRow("back-matter-native-sleep") << 5;
}

void ReaderLifecycleTests::progressPercentagesAgree()
{
    QFETCH(int, position);
    QTemporaryDir profile;
    auto paths = testPaths();
    paths.directory = profile.path();
    QVERIFY(storage::writeJson(paths.preferences(), { { sleep::preferenceKey, "page" } }));
    auto presentation = std::make_shared<test::SleepPresentationState>();
    ReaderFixture host(paths, testFonts, testPlaceholder);
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    if (position >= 4) {
        host.progress = std::make_shared<test::HostProgress>();
        host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
        host.positions = nickel::positionCodec();
    }
    host.configureServices = [presentation](ReaderHostServices &services) {
        services.display.presentation = [presentation](QWidget *) {
            return std::make_unique<test::HostPresentation>(presentation);
        };
    };
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(nativeSize);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    if (position >= 4) {
        const bool backMatter = position == 5;
        bool applied = false;
        host.session()->chapterBoundaryActions(backMatter ? 0 : 1, [&](const auto &actions) {
            for (const auto &action : actions)
                if (action.start == !backMatter && !action.reset)
                    applied = action.apply();
        });
        QTRY_VERIFY(applied && !host.session()->busy());
        QVERIFY(host.session()->goToChapter(1));
        QTRY_VERIFY(!host.session()->busy());
        QVERIFY(host.session()->turn(1));
        QTRY_VERIFY(!host.session()->busy() && host.session()->bookPages() > 7);
        const int page = host.session()->bookPage();
        const int pages = host.session()->bookPages();
        QVERIFY(page > 0 && page < pages - 1);
        if (backMatter)
            QVERIFY(page > host.session()->lastMainPage());
        else
            QVERIFY(page > host.session()->firstMainPage());
        const int main = backMatter ? 100
                                    : pageProgressPercent(page - host.session()->firstMainPage(),
                                                          host.session()->mainPages());
        const int volume = pageProgressPercent(page, pages);
        QVERIFY(main != volume);
        for (bool whole : { false, true }) {
            if (whole) {
                auto *page = host.window()->findChild<QWidget *>("readingPage");
                QVERIFY(page);
                QTest::mouseClick(page, Qt::LeftButton, {}, page->rect().center());
                auto *stats = host.window()->findChild<QPushButton *>("navigationStats");
                QVERIFY(stats);
                stats->click();
                auto *scope = host.window()->findChild<QPushButton *>("graphWordScope");
                QVERIFY(scope && scope->isVisible());
                scope->click();
                auto *option = host.window()->findChild<QAbstractButton *>("statsWordVolume");
                QVERIFY(option && option->isVisible());
                option->click();
                QTRY_COMPARE(host.window()->findChild<QLabel *>("graphBookPercent")->text(),
                             strings::percentage(volume));
            }
            QTRY_VERIFY(host.window()->readyForPresentation());
            const int expected = whole ? volume : main;
            QCOMPARE(host.window()->powerScreenSnapshot().percent, expected);
            QString mappingError;
            const auto anchor = host.session()->savedNativePosition(&mappingError);
            QVERIFY2(mappingError.isEmpty(), qPrintable(mappingError));
            const int writes = host.progress->writes;
            host.window()->sleepReader();
            QCOMPARE(host.progress->writes, writes + 1);
            QCOMPARE(host.progress->current.status, 1);
            QCOMPARE(host.progress->percent, double(expected));
            QCOMPARE(host.progress->current.location, anchor);
            host.window()->wakeReader();
            QTRY_VERIFY(!host.session()->busy());
        }
        return;
    }
    const double target = position == 0 ? 0.0 : position == 2 ? 1.0 : position == 3 ? 0.95 : 0.15;
    QVERIFY(host.session()->goToFraction(target));
    QTRY_VERIFY(!host.session()->busy() && host.session()->bookPages() > 7);
    const int pageIndex = host.session()->bookPage();
    const int pages = host.session()->bookPages();
    if (position == 0)
        QCOMPARE(pageIndex, 0);
    else if (position == 2)
        QCOMPARE(pageIndex, pages - 1);
    else
        QVERIFY(pageIndex > 0 && pageIndex < pages - 1);
    // Nickel's count: the page on screen is read, and the result rounds down.
    const int percent = int(100 * (pageIndex + 1) / pages);
    auto *page = dynamic_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    QTRY_COMPARE(page->slotContents[5].text, strings::percentage(percent));
    QCOMPARE(page->progressFraction, double(pageIndex + 1) / pages);
    page->tapped(page->rect().center());
    auto *stats = host.window()->findChild<QPushButton *>("navigationStats");
    QVERIFY(stats);
    stats->click();
    auto *graph = host.window()->findChild<QWidget *>("chapterGraph");
    QTRY_VERIFY(graph && graph->isVisible());
    auto *bookPercent = graph->findChild<QLabel *>("graphBookPercent");
    QVERIFY(bookPercent);
    QCOMPARE(bookPercent->text(), strings::percentage(percent));
    stats->click();
    QTRY_VERIFY(!graph->isVisible());
    QTRY_VERIFY(host.window()->readyForPresentation());
    // A book marked as finished is done; the reading views keep the page.
    if (position == 3) {
        host.book()->markFinished();
        QVERIFY(host.book()->finishedHere());
    }
    const int sleepPercent = position == 3 ? 100 : percent;
    QVERIFY(position != 3 || percent < 100);
    const auto snapshot = host.window()->powerScreenSnapshot();
    QVERIFY(!snapshot.image.isNull());
    QCOMPARE(snapshot.percent, sleepPercent);
    QCOMPARE(snapshot.progress,
             strings::get("sleep.percent_read").arg(strings::percentArgument(sleepPercent)));
    host.window()->checkpoint();
    QCOMPARE(storage::readBookState(paths, identity).object.value("percent").toInt(-1), percent);
}
