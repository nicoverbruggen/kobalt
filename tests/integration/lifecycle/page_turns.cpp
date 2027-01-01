#include "hosts/pocketbook/page_keys.h"
#include "app/reader/navigation/bottom_navigation.h"
#include "app/reader/navigation/menu_progress_strip.h"
#include "app/reader/navigation/zen_stats_panel.h"
#include "platform/api/reader_refresh.h"
#include "reader_access.h"
#include "suite.h"
#include "fixture.h"
#include "publication/whole_book_memory.h"
#include "support/hostile_host.h"
#include <QResizeEvent>

using namespace lifecycle;

// A turn completed on wake must restart Nickel's reading clock before
// the reader turns another page. Time spent asleep does not count.
void ReaderLifecycleTests::sleepDuringTurnResumesReadingClock()
{
    qint64 now = 100000;
    bool suspended = false;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    host.utc = [&] { return now; };
    host.readingClock = [&] { return now; };
    host.configureServices = [&](ReaderHostServices &services) {
        services.lifecycle.suspended = [&] { return suspended; };
    };
    host.progress = std::make_shared<test::HostProgress>();
    const auto identity = QUrl::fromLocalFile(QFileInfo(textBook).absoluteFilePath()).toString();
    host.progress->current = { identity, "OEBPS/c1.xhtml", 100, 1, true };
    host.positions = nickel::positionCodec();
    CloseHost cleanup{ host };
    const auto gate = std::make_shared<QSemaphore>();
    const auto restore = qScopeGuard([&] {
        suspended = false;
        gate->release();
        engineActivity().pause(false);
    });
    host.open(textBook, nativeSize);
    QTRY_VERIFY_WITH_TIMEOUT(host.window(), 30000);
    auto *reader = host.window();
    reader->showFullScreen();
    QTRY_VERIFY(reader->readyForPresentation() && host.book()->readingActive());
    const auto initial = host.session()->state().value("position");
    test::skipPageTurnWindow();
    reader->pageButton(1);
    QTRY_VERIFY(reader->readyForPresentation()
                && host.session()->state().value("position") != initial);
    QTRY_VERIFY(!reader->pendingStorageSave());
    now += 9000;
    const auto before = host.session()->state().value("position");
    qt::invoke(engineWorker(), [gate] { gate->acquire(); }, Qt::QueuedConnection);
    test::skipPageTurnWindow();
    reader->pageButton(1);
    QVERIFY(host.session()->busy());
    suspended = true;
    engineActivity().pause(true);
    reader->sleepReader();
    reader->sleepViewReady();
    gate->release();
    QTRY_VERIFY(engineActivity().quiescent() && reader->flushBeforeStandby());
    QCOMPARE(host.book()->readingMilliseconds(), 9000);
    now += 20 * 60000;
    reader->prepareWake();
    suspended = false;
    engineActivity().pause(false);
    reader->wakeReader();
    QTRY_VERIFY(reader->readyForPresentation()
                && host.session()->state().value("position") != before);
    QTRY_VERIFY_WITH_TIMEOUT(host.book()->readingActive(), 1000);
    QCOMPARE(host.book()->sessionReadingMilliseconds(), 0);
    now += 5000;
    QCOMPARE(host.book()->sessionReadingMilliseconds(), 5000);
    QCOMPARE(host.book()->readingMilliseconds(), 14000);
}

// A thickness drag repaints only its slider row while the finger moves.
// After release, the new page and the font sample share one paint pass,
// so the display shows them in one update.
void ReaderLifecycleTests::pageTurnsResumeWhenReaderIsShownAfterSleep()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    // wakeReader() shows the reader full screen. Open it at the screen
    // size so the layout stays the same across wake. The offscreen
    // plugin resizes a full screen window to the screen; minimal keeps
    // the current size.
    const QSize screenSize = QGuiApplication::primaryScreen()->geometry().size();
    host.open(fixture(), screenSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    host.window()->setWindowFlags(Qt::Window);
    host.window()->setWindowModality(Qt::ApplicationModal);
    host.window()->showFullScreen();
    QTRY_COMPARE(host.window()->size(), screenSize);
    QTRY_COMPARE(QApplication::activeModalWidget(), host.window());
    QTRY_VERIFY(!host.session()->busy());
    host.session()->go(0);
    QTRY_VERIFY(!host.session()->busy() && host.session()->page() == 0);
    const auto position = [&] { return host.session()->state().value("position").toString(); };
    const auto start = position();
    QVERIFY(!start.isEmpty());
    host.window()->pageButton(1);
    QTRY_VERIFY(!host.session()->busy() && !position().isEmpty() && position() != start);
    const auto beforeSleep = position();
    host.window()->sleepReader();
    host.window()->pageButton(1);
    host.window()->pageButton(-1);
    QCOMPARE(position(), beforeSleep);
    host.window()->sleepViewReady();
    host.window()->wakeReader();
    QVERIFY(host.window()->isVisible());
    QTRY_COMPARE(host.window()->size(), screenSize);
    test::skipPageTurnWindow();
    host.window()->pageButton(1);
    QTRY_VERIFY(!host.session()->busy() && !position().isEmpty() && position() != beforeSleep);
    test::skipPageTurnWindow();
    host.window()->pageButton(-1);
    QTRY_VERIFY(!host.session()->busy() && position() == beforeSleep);
}

void ReaderLifecycleTests::readerAsPageOfAnotherWindow_data()
{
    QTest::addColumn<bool>("prepared");
    QTest::addColumn<bool>("changedRotation");
    QTest::newRow("fresh") << false << false;
    QTest::newRow("prepared") << true << false;
    QTest::newRow("prepared-different-controls") << true << true;
}

// Runs the reader as a page of another window's view stack, as Nickel
// holds it on Kobo: the window is not modal, and the reader keeps its
// refresh hints, takes page keys, sleeps, wakes and closes as a page.
void ReaderLifecycleTests::readerAsPageOfAnotherWindow()
{
    QFETCH(bool, prepared);
    QFETCH(bool, changedRotation);
    int requests = 0;
    // Declared before the fixture, so the fixture deletes the reader
    // before the window goes away.
    QWidget mainWindow;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    const QSize screenSize = QGuiApplication::primaryScreen()->geometry().size();
    mainWindow.setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    auto *layout = new QVBoxLayout(&mainWindow);
    layout->setContentsMargins({});
    auto *stack = new QStackedWidget(&mainWindow);
    layout->addWidget(stack);
    // Stands in for the view under the reader, such as Nickel's library.
    auto *underneath = new QWidget;
    stack->addWidget(underneath);
    QPointer<QWidget> window, search, light, brightness, progress, pin, bar;
    const QJsonObject theme;
    QPointer<QObject> firstObserver;
    std::function<bool()> firstHold;
    if (prepared) {
        auto services = desktop::readerHostServices();
        services.display.desktopUi = false;
        std::shared_ptr<reader::PreparedControls> controls;
        reader::prepareControls(controls, services.display, services.hardware,
                                services.integrations, changedRotation, &theme, stack);
        window = stack->findChild<QWidget *>("preparedReaderControls");
        QVERIFY(window && window->isHidden());
        search = window->findChild<QWidget *>("search");
        light = window->findChild<QWidget *>("lightPanel");
        brightness = window->findChild<QWidget *>("brightnessNotice");
        progress = window->findChild<QWidget *>("applyingProgress");
        pin = window->findChild<QWidget *>("pinnedBookmark0");
        bar = window->findChild<QWidget *>("bottomNavigation");
        QVERIFY(search && light && brightness && progress && pin && bar);
        QVERIFY(bar->isHidden());
        host.configureServices = [controls, stack, &firstObserver,
                                  &firstHold](ReaderHostServices &services) {
            services.hardware.observeBluetooth = [&](QObject *context,
                                                     std::function<void(BluetoothStatus)>) {
                firstObserver = context;
            };
            services.hardware.holdWifiOff = [&](QObject *, std::function<bool()> decision) {
                firstHold = std::move(decision);
            };
            services.display.parent = stack;
            services.display.preparedControls = controls;
        };
    }
    host.open(fixture(), screenSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = host.window();
    QPointer<QWidget> readerPage = reader;
    if (prepared) {
        QCOMPARE(window.data(), reader);
        QVERIFY(firstObserver && firstObserver->parent() == reader && firstHold);
        auto *attached = reader->findChild<QWidget *>("search");
        QVERIFY(attached);
        if (changedRotation) {
            QVERIFY(!search && !bar);
        } else {
            QCOMPARE(search.data(), attached);
            QCOMPARE(reader->findChild<QWidget *>("bottomNavigation"), bar.data());
        }
    }
    reader->setWindowFlags(Qt::Widget);
    reader->setWindowModality(Qt::NonModal);
    stack->addWidget(reader);
    stack->setCurrentWidget(reader);
    mainWindow.resize(screenSize);
    mainWindow.showFullScreen();
    QVERIFY(QTest::qWaitForWindowExposed(&mainWindow));
    QVERIFY(!reader->isWindow());
    QCOMPARE(reader->window(), &mainWindow);
    QVERIFY(!QApplication::activeModalWidget());
    QTRY_VERIFY(reader->isVisible());
    QTRY_COMPARE(reader->size(), screenSize);
    QTRY_VERIFY(!host.session()->busy());
    host.session()->go(0);
    QTRY_VERIFY(!host.session()->busy() && host.session()->page() == 0);

    const auto position = [&] { return host.session()->state().value("position").toString(); };
    // A hardware page key reaches the active window.
    const auto pressPageKey = [&](int key) {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(&mainWindow, &press);
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
        QCoreApplication::sendEvent(&mainWindow, &release);
    };

    // With no modal window open, the page takes the keys.
    const auto start = position();
    QVERIFY(!start.isEmpty());
    test::skipPageTurnWindow();
    pressPageKey(Qt::Key_PageDown);
    QTRY_VERIFY(!host.session()->busy() && !position().isEmpty() && position() != start);
    const auto turned = position();
    // The refresh hints stay on the reader, which panels and the display
    // adapters find as the reader's root.
    QVERIFY(platform::hasPageTurnHint(reader));
    QVERIFY(!platform::hasPageTurnHint(&mainWindow));
    QCOMPARE(platform::readerRoot(reader->findChild<QWidget *>("readingPage")), reader);
    test::skipPageTurnWindow();
    pressPageKey(Qt::Key_PageUp);
    QTRY_VERIFY(!host.session()->busy() && position() == start);

    // A modal window above takes the keys away from the page.
    {
        QWidget dialog;
        dialog.setWindowModality(Qt::ApplicationModal);
        dialog.show();
        QTRY_COMPARE(QApplication::activeModalWidget(), &dialog);
        test::skipPageTurnWindow();
        pressPageKey(Qt::Key_PageDown);
        QVERIFY(!host.session()->busy());
        QCOMPARE(position(), start);
    }
    QTRY_VERIFY(!QApplication::activeModalWidget());
    test::skipPageTurnWindow();
    pressPageKey(Qt::Key_PageDown);
    QTRY_VERIFY(!host.session()->busy() && position() == turned);

    // Sleep hides the reader page, never the window that holds it.
    reader->sleepReader();
    test::skipPageTurnWindow();
    pressPageKey(Qt::Key_PageDown);
    QCOMPARE(position(), turned);
    reader->sleepViewReady();
    QVERIFY(!reader->isVisible());
    QVERIFY(mainWindow.isVisible());
    QVERIFY(kobalt::platform::handoffRefresh(reader).sleepCleanAssigned);
    QVERIFY(!kobalt::platform::handoffRefresh(&mainWindow).sleepCleanAssigned);

    // Wake shows the page again, at the window's size.
    reader->prepareWake();
    reader->wakeReader();
    QVERIFY(reader->isVisible());
    QTRY_VERIFY(!kobalt::platform::handoffRefresh(reader).preparingWake);
    QCOMPARE(stack->currentWidget(), reader);
    QTRY_COMPARE(reader->size(), screenSize);
    QCOMPARE(position(), turned);
    test::skipPageTurnWindow();
    pressPageKey(Qt::Key_PageDown);
    QTRY_VERIFY(!host.session()->busy() && !position().isEmpty() && position() != turned);
    test::skipPageTurnWindow();
    pressPageKey(Qt::Key_PageUp);
    QTRY_VERIFY(!host.session()->busy() && position() == turned);

    // Closing hides the page. The window stays shown and decides what to
    // show next.
    int finishedCalls = 0;
    bool pageHiddenAtFinish = false;
    const bool reuse = prepared && !changedRotation;
    auto *nextPage = new QWidget;
    stack->addWidget(nextPage);
    QPointer<QWidget> oldPage = reader->findChild<QWidget *>("readingPage");
    QPointer<QWidget> toolbar = reader->findChild<QWidget *>("readingMenuReturn");
    QPointer<QPushButton> link, chapters, zen, recent;
    QPointer<reader::MenuProgressStrip> strip;
    QPointer<reader::ZenStatsPanel> stats;
    if (reuse) {
        // A launch from Home can replace the book before its position check.
        reader->homePositionPending = true;
        auto *query = reader->findChild<QLineEdit *>("searchQuery");
        QVERIFY(query);
        query->setText("only in the first book");
        QVERIFY(pin && reader->findChild<QWidget *>("pinnedBookmark0") == pin.data());
        pin->setProperty("bookmark_position", turned);
        pin->setToolTip("first book");
        pin->setAccessibleName("first book");
        pin->setEnabled(false);
        link = bar->findChild<QPushButton *>("navigationLinkReturn");
        chapters = bar->findChild<QPushButton *>("navigationChapters");
        zen = reader->findChild<QPushButton *>("zenStats");
        recent = reader->findChild<QPushButton *>("readingMenuRecentBooks");
        strip = static_cast<reader::MenuProgressStrip *>(
                reader->findChild<QWidget *>("readingMenuProgress"));
        stats = static_cast<reader::ZenStatsPanel *>(reader->findChild<QWidget *>("zenStatsPanel"));
        QVERIFY(link && chapters && zen && recent && strip && stats);
        auto *navigation = static_cast<reader::BottomNavigation *>(bar.data());
        navigation->setReturnLabel("Return to first", "old chapter");
        navigation->select(int(NavigationDestination::Chapters), true, true);
        strip->setPosition("123 of 456", 27, .27, { .25 }, 0);
        stats->setFigures({ { { { "123", "min" } }, "First book" } });
        zen->setChecked(true);
        recent->setChecked(true);
        QVERIFY(chapters->isChecked() && !link->text().isEmpty());
        QVERIFY(!stats->text().isEmpty() && !strip->accessibleName().isEmpty());
    }
    std::shared_ptr<reader::PreparedControls> parkedControls;
    QStringList resizedLabels;
    auto fixtureFinished = reader->finished;
    const auto finish = [&, fixtureFinished](std::unique_ptr<ReaderSession> session) {
        ++finishedCalls;
        if (reuse) {
            QVERIFY(session);
            // Large Print returns on hide, but must stay out of Qt's
            // stylesheet pass while it moves the reader to the next page.
            const auto scale = qApp->property("fontScale");
            const auto sheet = qApp->styleSheet();
            const auto restore = qScopeGuard([&] {
                qApp->setProperty("fontScale", scale);
                qApp->setStyleSheet(sheet);
            });
            test::HostileFontScale zoom;
            qApp->installEventFilter(&zoom);
            qApp->setProperty("fontScale", 1.5);
            nickel::ignoreNativeFontScale(reader);
            qApp->setStyleSheet(test::hostileHostSheet() + " QLabel { font-family: serif; }");
            QHash<QLabel *, int> sizes;
            for (auto *label : reader->findChildren<QLabel *>())
                sizes.insert(label, label->font().pixelSize());
            parkedControls = nickel::parkReader(reader, nextPage);
            QVERIFY(parkedControls);
            QTimer::singleShot(0, &mainWindow, [&] {
                pageHiddenAtFinish = readerPage && readerPage->isHidden();
                host.releaseParkedReader();
            });
            QCOMPARE(qApp->property("fontScale").toDouble(), 1.5);
            for (auto *label : reader->findChildren<QLabel *>())
                if (sizes.contains(label) && label->font().pixelSize() != sizes.value(label))
                    resizedLabels.append(label->objectName());
            return;
        }
        // Runs after the close event returns and before the fixture
        // deletes the reader, which it also posts.
        QTimer::singleShot(0, &mainWindow,
                           [&] { pageHiddenAtFinish = readerPage && readerPage->isHidden(); });
        fixtureFinished(std::move(session));
    };
    reader->finished = finish;
    reader->close();
    QTRY_COMPARE_WITH_TIMEOUT(finishedCalls, 1, 10000);
    QTRY_VERIFY(host.idle());
    QVERIFY2(resizedLabels.isEmpty(), qPrintable(resizedLabels.join(", ")));
    QVERIFY(pageHiddenAtFinish);
    QVERIFY(mainWindow.isVisible());
    if (!reuse) {
        QVERIFY(!readerPage);
        return;
    }
    QVERIFY(readerPage && search && toolbar && light);
    QVERIFY(!firstObserver && !firstHold());
    QVERIFY(!oldPage && bar && bar->isHidden());
    QVERIFY(link && link->text().isEmpty() && link->accessibleName().isEmpty());
    QVERIFY(chapters && !chapters->isChecked() && zen && !zen->isChecked());
    QVERIFY(recent && !recent->isChecked());
    QVERIFY(strip && strip->isHidden() && strip->accessibleName().isEmpty());
    QVERIFY(stats && stats->isHidden() && stats->text().isEmpty());
    QVERIFY(!platform::hasPageTurnHint(readerPage));
    auto services = desktop::readerHostServices();
    services.display.desktopUi = false;
    reader::prepareControls(parkedControls, services.display, services.hardware,
                            services.integrations, false, &theme, nextPage);
    QCOMPARE(window->findChild<QWidget *>("bottomNavigation"), bar.data());
    QVERIFY(bar->isHidden());
    host.configureServices = [parkedControls, nextPage](ReaderHostServices &services) {
        services.display.parent = nextPage;
        services.display.preparedControls = parkedControls;
    };
    host.open(textBook, screenSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QCOMPARE(host.window(), reader);
    QVERIFY(!reader->homePositionPending);
    QVERIFY(!firstHold());
    QCOMPARE(reader->findChild<QWidget *>("bottomNavigation"), bar.data());
    QCOMPARE(bar->findChild<QPushButton *>("navigationLinkReturn"), link.data());
    QCOMPARE(reader->findChild<QWidget *>("zenStatsPanel"), stats.data());
    QCOMPARE(reader->findChild<QWidget *>("readingMenuProgress"), strip.data());
    QVERIFY(link->text().isEmpty() && stats->text().isEmpty() && strip->isHidden());
    QCOMPARE(reader->findChild<QWidget *>("search"), search.data());
    QCOMPARE(reader->findChild<QWidget *>("lightPanel"), light.data());
    QVERIFY(light->isHidden());
    QCOMPARE(reader->findChild<QWidget *>("brightnessNotice"), brightness.data());
    QCOMPARE(reader->findChild<QWidget *>("applyingProgress"), progress.data());
    QCOMPARE(reader->findChild<QWidget *>("pinnedBookmark0"), pin.data());
    QVERIFY(pin && pin->isHidden() && pin->isEnabled());
    QVERIFY(!pin->property("bookmark_position").isValid());
    QVERIFY(pin->toolTip().isEmpty() && pin->accessibleName().isEmpty());
    QVERIFY(brightness && brightness->isHidden() && progress && progress->isHidden());
    QCOMPARE(reader->findChild<QWidget *>("readingMenuReturn"), toolbar.data());
    QVERIFY(reader->findChild<QWidget *>("readingPage"));
    stack->setCurrentWidget(nextPage);
    reader->show();
    QTRY_VERIFY(reader->isVisible() && !host.session()->busy());
    QVERIFY(search->isHidden());
    auto *query = reader->findChild<QLineEdit *>("searchQuery");
    QVERIFY(query && query->text().isEmpty());
    QVERIFY(reader->isEnabled() && toolbar->isEnabled());
    QCOMPARE(host.session()->page(), 0);
    // A surviving clicked connection from the first book would request the list twice.
    reader->openRecentBook = [](const QString &) { return false; };
    reader->recentBooks = [&](int, ReaderWindow::RecentBooksReady ready) {
        if (ready) {
            ++requests;
            ready({});
        }
    };
    auto *page = reader->findChild<QWidget *>("readingPage");
    QTest::mouseClick(page, Qt::LeftButton, {}, page->rect().center());
    QTRY_VERIFY(recent && recent->isVisible());
    recent->click();
    QCOMPARE(requests, 1);
    recent->click();
    QVERIFY(!recent->isChecked());
    QVERIFY(chapters && chapters->isVisible());
    auto *choices = reader->findChild<QWidget *>("choices");
    QVERIFY(choices);
    chapters->click();
    QTRY_VERIFY(chapters->isChecked() && choices->isVisible());
    chapters->click();
    QTRY_VERIFY(!chapters->isChecked() && choices->isHidden());
    // Recent Books binds the next book without a separate preparation pass.
    // Rebuilding the discarded Chapters panel must not retain the new page.
    QPointer<QWidget> oldChoices = choices;
    reader->finished = finish;
    reader->close();
    QTRY_VERIFY(host.idle());
    QVERIFY(readerPage && !oldChoices);
    host.open(fixture(), screenSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 3, 30000);
    QCOMPARE(host.window(), reader);
    QCOMPARE(reader->findChildren<QWidget *>("readingPage").size(), 1);
    QPointer<QWidget> lastPage = reader->findChild<QWidget *>("readingPage");
    QVERIFY(reader->findChild<QWidget *>("choices"));
    reader->show();
    QTRY_VERIFY(reader->isVisible() && !host.session()->busy());
    reader->finished = finish;
    reader->close();
    QTRY_VERIFY(host.idle());
    QVERIFY(readerPage && bar);
    QVERIFY(!lastPage);
}

void ReaderLifecycleTests::closeWithPendingBookmark()
{
    // Other tests can leave bookmarks that resolve to this page after reflow.
    QTemporaryDir root;
    QVERIFY(root.isValid());
    storage::Paths paths{ root.path() };
    paths.startup = root.path() + "/startup-session";
    paths.active = root.path() + "/active-session.json";
    paths.stateReport = root.path() + "/state.json";
    paths.sessionReport = root.path() + "/session.json";
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    // A page turn resolves the bookmark pages for this layout.
    QVERIFY(host.session()->turn(1));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    QTRY_VERIFY(!page->bookmarked);
    const auto corner = page->mapTo(canvas.surface(), page->bookmarkCorner().center());
    // A full add and remove proves that bookmark pages are resolved, so the
    // next tap is accepted instead of refused.
    QVERIFY(clickAt(canvas, corner));
    QTRY_VERIFY(page->bookmarked);
    QVERIFY(clickAt(canvas, corner));
    QTRY_VERIFY(!page->bookmarked);

    // Hold the worker so the click cannot finish adding the bookmark before
    // shutdown. Releasing it after shutdown must drop the reply safely.
    struct Release
    {
        ~Release() { engineActivity().pause(false); }
    } release;

    engineActivity().pause(true);
    QVERIFY(clickAt(canvas, corner));
    QVERIFY(!page->bookmarked);
    host.shutdown();
    engineActivity().pause(false);
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QVERIFY(host.idle());
    QVERIFY(!host.window());
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
}

void ReaderLifecycleTests::closeWithBookmarkDuringWholeBookLayout_data()
{
    QTest::addColumn<bool>("interrupt");
    QTest::newRow("in-flight") << true;
    QTest::newRow("completed-layout") << false;
}

// Close with a pending bookmark write during and after whole-book pagination.
void ReaderLifecycleTests::closeWithBookmarkDuringWholeBookLayout()
{
    QFETCH(bool, interrupt);
    const auto paths = testPaths();
    const auto path = QDir(paths.directory).filePath("songs.epub");
    QVERIFY(test::writeBook(paths.directory, "songs.epub", test::songbook(200)));
    renderingMode::setOverride(2);
    const auto mode = qScopeGuard([] { renderingMode::setOverride(-1); });
    const int quiet = renderingMode::buildQuietMilliseconds();
    renderingMode::setBuildQuietMilliseconds(60000);
    const auto restoreQuiet =
            qScopeGuard([quiet] { renderingMode::setBuildQuietMilliseconds(quiet); });
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(path, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.session()->turn(1));
    QTRY_VERIFY(!host.session()->busy());
    const auto checkpoint = host.session()->state().value("position").toString();
    QVERIFY(!checkpoint.isEmpty());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    auto *pins = reader::ReaderTestAccess(host.window()).pins();
    QTRY_VERIFY(pins->resolved());
    QVERIFY(pins->bookmarks().isEmpty());

    QSemaphore releaseWrite;
    storage::RecordWriter blocker;
    blocker.post(
            [&] {
                releaseWrite.acquire();
                return true;
            },
            {});
    const auto unblockWrite = qScopeGuard([&] { releaseWrite.release(); });
    QVERIFY(clickAt(canvas, page->mapTo(canvas.surface(), page->bookmarkCorner().center())));
    QTRY_COMPARE(pins->bookmarks().size(), 1);
    QVERIFY(pins->saving());
    const auto mark = pins->bookmarks().first();
    QVERIFY(!mark.localId.isEmpty() && !mark.position.isEmpty());

    auto *session = host.session();
    QVERIFY(session->layoutProgressPercent() < 100);

    struct LayoutGate
    {
        QSemaphore release;
        std::atomic_int progress{ 0 }, completed{ 0 };
        std::atomic_bool timedOut{ false };
    };

    const auto gate = std::make_shared<LayoutGate>();
    initializeDiagnostics(paths.directory + "/diagnostics", false);
    pauseDiagnostics(false);
    setDiagnosticObserver([gate](const QJsonObject &event) {
        if (event.value("event") == "full-document-ready")
            ++gate->completed;
    });
    const auto stopTrace = qScopeGuard([] {
        setDiagnosticObserver({});
        pauseDiagnostics(true);
    });
    // Match real page layout checks. The build also samples memory before it
    // starts and while parsing, so an arbitrary sample does not prove pagination.
    const auto pagesStarted =
            15 + 85 * (engineProgressPercent(OpeningStage::Pages, 0) * 99 / 100) / 100;
    const auto pagesEnded =
            15 + 85 * (engineProgressPercent(OpeningStage::Ready, 0) * 99 / 100) / 100;
    if (interrupt) {
        setMemorySampleProvider([gate, session, pagesStarted, pagesEnded] {
            if (!gate->progress.load()) {
                const int progress = session->layoutProgressPercent();
                if (progress >= pagesStarted && progress < pagesEnded
                    && !gate->progress.exchange(progress) && !gate->release.tryAcquire(1, 15000))
                    gate->timedOut = true;
            }
            return MemorySample{ 8 * 1024 * 1024, 4 * 1024 * 1024, -1 };
        });
    }
    const auto unblockLayout = qScopeGuard([&] {
        gate->release.release();
        if (interrupt)
            setMemorySampleProvider({});
    });

    renderingMode::setBuildQuietMilliseconds(0);
    // A visible provisional chapter count can already have requested a
    // quiet build. Requeue the current frame to pick up the shorter interval.
    session->requestPagination(true);
    session->pauseHybridTurnPreparation(true);
    session->pauseHybridTurnPreparation(false);
    if (interrupt) {
        QTRY_VERIFY_WITH_TIMEOUT(gate->progress.load() > 0, 10000);
        QCOMPARE(session->layoutProgressPercent(), gate->progress.load());
        QVERIFY(!session->state().value("whole_book_ready").toBool());
    } else {
        QTRY_VERIFY_WITH_TIMEOUT(session->state().value("whole_book_ready").toBool(), 10000);
        QCOMPARE(session->layoutProgressPercent(), 100);
    }
    QCOMPARE(session->state().value("position").toString(), checkpoint);
    QVERIFY(pins->saving());
    QPointer<ReaderWindow> oldWindow = host.window();
    host.window()->close();
    QCOMPARE(closed.count(), 0);
    gate->release.release();
    if (interrupt)
        setMemorySampleProvider({});
    releaseWrite.release();
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QVERIFY(!gate->timedOut.load());
    QVERIFY(!oldWindow && !host.session() && host.idle());
    QCOMPARE(gate->completed.load(), interrupt ? 0 : 1);

    host.open(path, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    auto *reopened = reader::ReaderTestAccess(host.window()).pins();
    QTRY_COMPARE(reopened->bookmarks().size(), 1);
    QCOMPARE(reopened->bookmarks().first().localId, mark.localId);
    QCOMPARE(reopened->bookmarks().first().anchor(), mark.anchor());
    QCOMPARE(host.session()->state().value("position").toString(), checkpoint);
}

void ReaderLifecycleTests::pageTurnTimingIgnoresNoopNavigation()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.session()->go(0));
    QTRY_VERIFY(!host.session()->busy());
    QTemporaryDir logs;
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    QJsonObject input, painted;
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == "page-turn-input")
            input = event;
        if (event.value("event") == "page-turn-painted")
            painted = event;
    });

    struct ResetDiagnostics
    {
        ~ResetDiagnostics()
        {
            setDiagnosticObserver({});
            pauseDiagnostics(true);
        }
    } resetDiagnostics;

    const auto start = host.session()->state().value("position").toString();
    QVERIFY(!start.isEmpty());
    host.window()->pageButton(-1);
    QVERIFY(!host.session()->busy());
    QCOMPARE(host.session()->state().value("position").toString(), start);
    // Real idle time before the input that turns: the diagnostics clocks
    // measure it and the check below must exclude it. 100 ms is well
    // above the 20 ms tolerance. The skip passes the duplicate-turn filter.
    test::skipPageTurnWindow();
    QTest::qWait(100);
    host.window()->pageButton(1);
    QTRY_VERIFY(!painted.isEmpty());
    const auto next = host.session()->state().value("position").toString();
    QVERIFY(!next.isEmpty() && next != start);
    // Both values use monotonic clocks. Rendering speed does not affect
    // this comparison; idle time before the real input must be excluded.
    const auto inputToPaint =
            painted.value("monotonic_ms").toDouble() - input.value("monotonic_ms").toDouble();
    QVERIFY(painted.value("elapsed_ms").toDouble() <= inputToPaint + 20);
}

void ReaderLifecycleTests::pageButtonsAfterTouchUseDeliveryTime()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    // Keep the input sequence in one chapter so its local page numbers are consecutive.
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(host.session()->go(0));
    QTRY_VERIFY(!host.session()->busy());
    QTemporaryDir logs;
    initializeDiagnostics(logs.path());
    pauseDiagnostics(false);
    QJsonObject input;
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == "page-turn-input")
            input = event;
    });

    struct ResetDiagnostics
    {
        ~ResetDiagnostics()
        {
            setDiagnosticObserver({});
            pauseDiagnostics(true);
        }
    } resetDiagnostics;

    auto *page = host.window()->findChild<QWidget *>("readingPage");
    QVERIFY(page);
    QTest::mouseClick(page, Qt::LeftButton, Qt::NoModifier,
                      QPoint(page->width() * 9 / 10, page->height() / 2));
    QTRY_VERIFY(!host.session()->busy() && host.session()->page() == 1);
    QVERIFY(input.value("source_ms").toDouble() > 0);
    test::skipPageTurnWindow();
    // Host callbacks, including Android buttons, have no Qt source time.
    host.window()->pageButton(1);
    QCOMPARE(input.value("source_ms").toDouble(), 0.0);
    QTRY_VERIFY(!host.session()->busy() && host.session()->page() == 2);
    test::skipPageTurnWindow();
    host.window()->pageButton(1);
    QTRY_VERIFY(!host.session()->busy() && host.session()->page() == 3);
}

void ReaderLifecycleTests::pageResizeDuringHold()
{
    int holds = 0;
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = host.window();
    Canvas canvas(reader, nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    auto *timer = page->findChild<QTimer *>("readingPageHoldTimer");
    QVERIFY(timer);
    const QPoint point = page->rect().center();
    const auto send = [&](QEvent::Type type, ulong timestamp) {
        QMouseEvent event(type, point, page->mapToGlobal(point), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        event.setTimestamp(timestamp);
        QApplication::sendEvent(page, &event);
    };
    page->imageHeld = [&](QPoint) {
        ++holds;
        return true;
    };

    // Android can report the same reader size while the keyboard closes.
    send(QEvent::MouseButtonPress, 1000);
    QVERIFY(timer->isActive());
    QResizeEvent repeat(reader->size(), reader->size());
    QApplication::sendEvent(reader, &repeat);
    QVERIFY(timer->isActive());
    send(QEvent::MouseButtonRelease, 1950);
    QCOMPARE(holds, 1);

    // The host can change the safe area without changing the window size.
    send(QEvent::MouseButtonPress, 3000);
    QVERIFY(timer->isActive());
    reader->refreshHostPresentation();
    QVERIFY(!timer->isActive());
    send(QEvent::MouseButtonRelease, 3950);
    QCOMPARE(holds, 1);

    send(QEvent::MouseButtonPress, 5000);
    QVERIFY(timer->isActive());
    reader->setFixedSize(nativeSize.transposed());
    QCOMPARE(reader->size(), nativeSize.transposed());
    QVERIFY(!timer->isActive());
    send(QEvent::MouseButtonRelease, 5950);
    QCOMPARE(holds, 1);
}

// Checks both page navigation and reflow while a contact is held.
void ReaderLifecycleTests::pageFrameDuringHold_data()
{
    QTest::addColumn<bool>("reflow");
    QTest::addColumn<bool>("samePosition");
    QTest::addColumn<bool>("backward");
    QTest::addColumn<bool>("touch");
    for (bool touch : { false, true }) {
        const QByteArray prefix = touch ? "touch-" : "mouse-";
        QTest::newRow((prefix + "page").constData()) << false << false << false << touch;
        QTest::newRow((prefix + "layout").constData()) << true << false << false << touch;
        QTest::newRow((prefix + "same-position-forward").constData())
                << false << true << false << touch;
        QTest::newRow((prefix + "same-position-backward").constData())
                << false << true << true << touch;
    }
}

// Checks that a new page or layout cannot turn an overlapping long hold into another page turn.
void ReaderLifecycleTests::pageFrameDuringHold()
{
    QFETCH(bool, reflow);
    QFETCH(bool, samePosition);
    QFETCH(bool, backward);
    QFETCH(bool, touch);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto files = test::engineBook();
    const QByteArray paragraphs = samePosition
            ? "<p>" + QByteArray("alpha ").repeated(20)
                    + "</p><div style=\"padding-bottom:4000px\">t</div><p>"
                    + QByteArray("reader ").repeated(60) + "</p>"
            : QByteArray("<p>Each page must have a distinct text position.</p>").repeated(320);
    files["OEBPS/c1.xhtml"] = test::publisherHtml(paragraphs);
    QVERIFY(test::writeBook(directory.path(), "held-frame.epub", files));
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(directory.filePath("held-frame.epub"), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    QVERIFY(host.session()->pages() > 4);
    const int origin = samePosition && !backward ? 1 : 2;
    QVERIFY(host.session()->go(origin));
    QTRY_VERIFY(!host.session()->busy());
    const QPoint point(page->width() * 9 / 10, page->height() / 2);
    QPointingDevice device("Held page touch", 1, QInputDevice::DeviceType::TouchScreen,
                           QPointingDevice::PointerType::Finger, QInputDevice::Capability::Position,
                           2, 0);
    const auto send = [&](QEvent::Type type, ulong timestamp) {
        if (touch) {
            const bool down = type == QEvent::MouseButtonPress;
            QEventPoint contact(0, down ? QEventPoint::Pressed : QEventPoint::Released, point,
                                page->mapToGlobal(point));
            QMutableEventPoint::setPosition(contact, point);
            QTouchEvent event(down ? QEvent::TouchBegin : QEvent::TouchEnd, &device, Qt::NoModifier,
                              { contact });
            event.setTimestamp(timestamp);
            QApplication::sendEvent(page, &event);
            return;
        }
        QMouseEvent event(type, point, page->mapToGlobal(point), Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                          Qt::NoModifier);
        event.setTimestamp(timestamp);
        QApplication::sendEvent(page, &event);
    };
    int imageLookups = 0;
    const auto imageHeld = page->imageHeld;
    page->imageHeld = [&](QPoint point) {
        ++imageLookups;
        return imageHeld(point);
    };
    const auto position = host.session()->state().value("position");
    const auto image = page->image.cacheKey();
    const auto layout = host.session()->layoutRevision();
    const auto previousFrame = host.session()->image().cacheKey();
    const auto publish = host.session()->updated;
    const auto restore = qScopeGuard([&] { host.session()->updated = publish; });
    bool pressed = false;
    host.session()->updated = [&] {
        // Deliver the press just before the replacement frame reaches the reader.
        // Rendering can take longer than the hold timer under instrumentation.
        if (!pressed && host.session()->image().cacheKey() != previousFrame) {
            pressed = true;
            send(QEvent::MouseButtonPress, 1000);
        }
        publish();
    };
    if (reflow) {
        auto appearance = host.session()->state();
        appearance["font_pixels"] = appearance.value("font_pixels").toInt() + 4;
        host.session()->editAppearance(kobalt::appearance::Patch(appearance));
    } else {
        QVERIFY(host.session()->go(samePosition ? (backward ? 1 : 2) : 3));
    }
    QTRY_VERIFY(pressed && !host.session()->busy() && page->image.cacheKey() != image);
    QCOMPARE(host.session()->layoutRevision() != layout, reflow);
    const auto destination = host.session()->page();
    if (!reflow)
        QCOMPARE(destination, samePosition ? (backward ? 1 : 2) : 3);
    if (samePosition)
        QCOMPARE(host.session()->state().value("position"), position);
    send(QEvent::MouseButtonRelease, 1709);
    QVERIFY(!host.session()->busy());
    QCOMPARE(imageLookups, 0);
    QCOMPARE(host.session()->page(), destination);
    auto *dictionary = host.window()->findChild<QWidget *>("dictionary");
    QVERIFY(!dictionary || !dictionary->isVisible());
    // A fresh short tap still turns the page, with no duplicate-filter masking.
    send(QEvent::MouseButtonPress, 2000);
    send(QEvent::MouseButtonRelease, 2085);
    QTRY_VERIFY(!host.session()->busy() && host.session()->page() == destination + 1);
}

// Checks decoded-image frames both before hold recognition and while the word-selection reply is queued.
void ReaderLifecycleTests::pageImageDuringHold_data()
{
    QTest::addColumn<QString>("stage");
    for (const auto *stage : { "before-threshold", "token-pending", "geometry-pending",
                               "dictionary-open", "selection-open", "opening-estimates" })
        QTest::newRow(stage) << QString(stage);
}

// Checks that a deferred image keeps the first lookup on unchanged text and never navigates.
void ReaderLifecycleTests::pageImageDuringHold()
{
    QFETCH(QString, stage);
    const bool openingEstimates = stage == "opening-estimates";
    if (openingEstimates)
        renderingMode::setOverride(1);
    const auto restoreMode = qScopeGuard([] { renderingMode::setOverride(-1); });
    const bool pendingSelection = stage == "token-pending";
    const bool delayedPublication =
            stage == "geometry-pending" || stage == "dictionary-open" || stage == "selection-open";
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto files = test::engineBook(true);
    files["OEBPS/c1.xhtml"] = test::publisherHtml(
            "<p style=\"margin:0;text-indent:0\">" + QByteArray("reader ").repeated(35)
            + "</p><p><img src=\"colors.png\" width=\"128\" height=\"64\"/></p>");
    // Local resources defer images above 256 KiB. Noise keeps this PNG
    // above that threshold without a network service or a sleep.
    QImage image(400, 400, QImage::Format_RGB32);
    quint32 noise = 1;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) {
            noise = noise * 1664525u + 1013904223u;
            image.setPixel(x, y, 0xff000000u | (noise & 0xffffffu));
        }
    files["OEBPS/colors.png"].clear();
    QBuffer buffer(&files["OEBPS/colors.png"]);
    QVERIFY(buffer.open(QIODevice::WriteOnly));
    QVERIFY(image.save(&buffer, "PNG"));
    QVERIFY(files["OEBPS/colors.png"].size() > 256 * 1024);
    QVERIFY(test::writeBook(directory.path(), "hold-image.epub", files));
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.preferences(), { { "highlight_help_seen", true } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };

    struct ResumeEngine
    {
        ~ResumeEngine() { engineActivity().pause(false); }
    } resume;

    host.configureServices = [](ReaderHostServices &) { engineActivity().pause(true); };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(directory.filePath("hold-image.epub"), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    QVERIFY(!host.session()->busy());
    QVERIFY(host.session()->resourceStats().value("pending_images").toInt() > 0);
    if (openingEstimates) {
        const auto position = host.session()->state().value("position");
        engineActivity().pause(false);
        QTRY_VERIFY_WITH_TIMEOUT(
                host.session()->resourceStats().value("pending_images").toInt() == 0
                        && host.session()->resourceStats().value("ready_images").toInt() > 0
                        && host.session()->totalWords() > 0,
                10000);
        QCOMPARE(host.session()->state().value("position"), position);
        return;
    }
    const auto imageKey = page->image.cacheKey();
    const auto sessionImageKey = host.session()->image().cacheKey();
    const auto layout = host.session()->layoutRevision();
    const auto position = host.session()->state().value("position");
    const QPoint point(page->width() / 2, page->topHeight() + 100);
    const auto send = [&](QEvent::Type type, ulong timestamp) {
        QMouseEvent event(type, point, page->mapToGlobal(point), Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                          Qt::NoModifier);
        event.setTimestamp(timestamp);
        QApplication::sendEvent(page, &event);
    };
    auto *dictionary = host.window()->findChild<QWidget *>("dictionary");
    QVERIFY(dictionary);
    bool started = false;
    const auto drag = page->annotationDragStarted;
    page->annotationDragStarted = [&](QPoint point, int boundary) {
        started = true;
        return drag(point, boundary);
    };
    const auto publish = host.session()->updated;

    struct RestoreNotification
    {
        ReaderSession *session;
        std::function<void()> previous;

        ~RestoreNotification() { session->updated = previous; }
    } restoreNotification{ host.session(), publish };

    bool tokenBoundaryReached = false, imageBeforeToken = false;
    if (pendingSelection) {
        host.session()->updated = [&] {
            if (host.session()->image().cacheKey() != sessionImageKey && !tokenBoundaryReached)
                imageBeforeToken = true;
            publish();
        };
        // This marker is queued before the held contact requests its token.
        // Publishing before the marker therefore proves the token is pending.
        host.session()->annotationTokenAt({},
                                          [&](AnnotationToken) { tokenBoundaryReached = true; });
    }
    QRect sheet, firstHandle, lastHandle;
    if (delayedPublication) {
        const auto releaseFrame = [&] {
            host.session()->updated = publish;
            publish();
        };
        if (stage == "selection-open")
            page->annotationRequested();
        // Keep the decoded frame off screen until the chosen input stage.
        // An estimate update can also publish the frame already in the session.
        host.session()->updated = [] { };
        engineActivity().pause(false);
        QTRY_VERIFY(host.session()->image().cacheKey() != sessionImageKey);
        QCOMPARE(page->image.cacheKey(), imageKey);
        engineActivity().pause(true);
        send(QEvent::MouseButtonPress, 1000);
        send(QEvent::MouseButtonRelease, 1709);
        QVERIFY(started);
        if (stage == "geometry-pending") {
            // A new draft changes the markup generation before its geometry
            // reply installs handles. Probe successive worker/GUI boundaries
            // until that observable state is reached, rather than counting replies.
            const auto generation = host.session()->markupGeneration();
            bool probed = false, geometryPending = false;
            const auto probe = [&](const auto &next, int remaining) -> void {
                host.session()->annotationTokenAt({}, [&, next, remaining](AnnotationToken) {
                    if (host.session()->markupGeneration() == generation && remaining > 0) {
                        next(next, remaining - 1);
                        return;
                    }
                    geometryPending = host.session()->markupGeneration() > generation
                            && page->annotationHandleRect(true).isEmpty()
                            && page->annotationHandleRect(false).isEmpty()
                            && !page->annotationContains(point - QPoint(0, page->topHeight()))
                            && !dictionary->isVisible();
                    if (geometryPending)
                        releaseFrame();
                    probed = true;
                });
            };
            probe(probe, 8);
            engineActivity().pause(false);
            QTRY_VERIFY(probed);
            QVERIFY2(geometryPending, "Image must arrive after draft creation and before geometry");
        } else {
            engineActivity().pause(false);
            if (stage == "dictionary-open") {
                QTRY_VERIFY(dictionary->isVisible());
                sheet = dictionary->geometry();
            } else {
                QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
                page->tapped(point);
                auto *actions = host.window()->findChild<QWidget *>("annotationPopover");
                QVERIFY(actions);
                QTRY_VERIFY(actions->isVisible());
                auto *card = actions->findChild<QWidget *>("modalCard");
                QVERIFY(card);
                sheet = card->geometry();
            }
            firstHandle = page->annotationHandleRect(true);
            lastHandle = page->annotationHandleRect(false);
            QVERIFY(!firstHandle.isEmpty() && !lastHandle.isEmpty());
            QCOMPARE(page->image.cacheKey(), imageKey);
            releaseFrame();
        }
    } else {
        send(QEvent::MouseButtonPress, 1000);
        if (pendingSelection) {
            QTRY_VERIFY(started);
            send(QEvent::MouseButtonRelease, 1709);
        }
        engineActivity().pause(false);
    }
    QTRY_VERIFY(page->image.cacheKey() != imageKey);
    if (pendingSelection) {
        QTRY_VERIFY(tokenBoundaryReached);
        QVERIFY2(imageBeforeToken, "Image must arrive before the queued token boundary");
    }
    QCOMPARE(host.session()->layoutRevision(), layout);
    QCOMPARE(host.session()->state().value("position"), position);
    if (!delayedPublication && !pendingSelection)
        send(QEvent::MouseButtonRelease, 1709);
    if (stage == "selection-open") {
        auto *actions = host.window()->findChild<QWidget *>("annotationPopover");
        QVERIFY(actions->isVisible());
        auto *card = actions->findChild<QWidget *>("modalCard");
        QVERIFY(card);
        QCOMPARE(card->geometry(), sheet);
    } else {
        QTRY_VERIFY(dictionary->isVisible());
        QCOMPARE(host.window()->findChild<QLabel *>("dictionaryWord")->text(), QString("reader"));
        if (stage == "dictionary-open")
            QCOMPARE(dictionary->geometry(), sheet);
    }
    if (!firstHandle.isEmpty()) {
        QCOMPARE(page->annotationHandleRect(true), firstHandle);
        QCOMPARE(page->annotationHandleRect(false), lastHandle);
    }
    QCOMPARE(host.session()->state().value("position"), position);
}

// Checks that a held word still opens the dictionary when idle layout renumbers the page.
void ReaderLifecycleTests::pageNumberDuringHold()
{
    const auto paths = testPaths();
    QVERIFY(storage::writeJson(paths.preferences(), { { "highlight_help_seen", true } }));
    QVERIFY(test::writeBook(profile, "hold.epub", test::lookupBook()));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(profile + "/hold.epub", nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    auto *dictionary = host.window()->findChild<QWidget *>("dictionary");
    QVERIFY(page && dictionary);
    QPoint point;
    for (int y = 10; point.isNull() && y < page->height() / 2; y += 20) {
        bool answered = false;
        host.session()->annotationTokenAt({ 150, y }, [&](AnnotationToken token) {
            if (!token.rectangles.isEmpty())
                point = token.rectangles.first().center();
            answered = true;
        });
        QTRY_VERIFY(answered);
    }
    QVERIFY(!point.isNull());
    const auto gate = std::make_shared<QSemaphore>();
    qt::invoke(engineWorker(), [gate] { gate->acquire(); }, Qt::QueuedConnection);
    const auto release = qScopeGuard([gate] { gate->release(); });
    QVERIFY(page->annotationDragStarted(point, -1));
    page->annotationDragFinished(ReadingPage::DragEnd::Released);
    reader::ReaderTestAccess(host.window()).renumberPage();
    QVERIFY(!dictionary->isVisible());
    gate->release();
    QTRY_VERIFY(dictionary->isVisible());
}

// A short release must turn the page even if the word preview is already visible.
void ReaderLifecycleTests::shortTapAfterHoldTimeout()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    auto *timer = page->findChild<QTimer *>("readingPageHoldTimer");
    QVERIFY(timer);
    QVERIFY(host.session()->go(2));
    QTRY_VERIFY(!host.session()->busy());
    for (bool waitForPreview : { true, false }) {
        const int before = host.session()->page();
        const QPoint point(page->width() * 3 / 4, page->height() / 2);
        const auto send = [&](QEvent::Type type, ulong timestamp) {
            QMouseEvent event(type, point, page->mapToGlobal(point), Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                              Qt::NoModifier);
            event.setTimestamp(timestamp);
            QApplication::sendEvent(page, &event);
        };
        const ulong down = waitForPreview ? 1000 : 2000;
        send(QEvent::MouseButtonPress, down);
        QVERIFY(timer->isActive());
        QTimerEvent timeout(timer->id());
        QCoreApplication::sendEvent(timer, &timeout);
        if (waitForPreview)
            QTRY_VERIFY(!page->annotationHandleRect(true).isEmpty());
        send(QEvent::MouseButtonRelease, down + 85);
        QVERIFY(page->annotationHandleHitRegion().isEmpty());
        QTRY_VERIFY(!host.session()->busy() && host.session()->page() == before + 1);
        auto *dictionary = host.window()->findChild<QWidget *>("dictionary");
        QVERIFY(!dictionary || !dictionary->isVisible());
    }
}

void ReaderLifecycleTests::pageGestureBurstIgnoresRapidTurns()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    // Keep the input sequence in one chapter so its local page numbers are consecutive.
    host.open(textBook, nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    auto *page = static_cast<ReadingPage *>(host.window()->findChild<QWidget *>("readingPage"));
    QVERIFY(page);
    QVERIFY(host.session()->pages() > 6);
    QVERIFY(host.session()->go(2));
    QTRY_VERIFY(!host.session()->busy());
    const QPoint forward(page->width() * 9 / 10, page->height() / 2);
    const QPoint center(page->width() / 2, page->height() / 2);
    // Call completed gestures in one GUI turn. The worker may finish, but
    // its callback cannot run until every input has reached the reader.
    page->tapped(forward);
    QVERIFY(host.session()->busy());
    for (int i = 0; i < 100; ++i)
        page->tapped(forward);
    QTRY_COMPARE(host.session()->page(), 3);
    QTRY_VERIFY(!host.session()->busy());
    test::skipPageTurnWindow();
    page->swiped(1);
    page->swiped(1);
    page->swiped(-1);
    QTRY_VERIFY(!host.session()->busy() && host.session()->page() == 4);
    test::skipPageTurnWindow();
    page->tapped(forward);
    page->tapped(forward);
    page->tapped(center);
    QTRY_COMPARE(host.session()->page(), 5);
    QTRY_VERIFY(!host.session()->busy());
    QTest::qWait(30);
    QCOMPARE(host.session()->page(), 5);
    // The rapid second turn was ignored; the menu tap still works.
    auto *settings = host.window()->findChild<QPushButton *>("readingMenuSettings");
    QVERIFY(settings);
    QTRY_VERIFY(settings->isVisible() && settings->isEnabled());
}

// Checks that the return header closes the book and that reopening it keeps the saved position.
void ReaderLifecycleTests::exitThroughReaderAndReopen()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened), closed(&host, &ReaderFixture::closed);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *exit = host.window()->findChild<QPushButton *>("readingMenuReturn");
    QVERIFY(exit);
    QTRY_VERIFY(exit->isVisible() && exit->isEnabled());
    QCOMPARE(exit->accessibleName(), strings::get("reader.exit"));
    auto *returnTitle = host.window()->findChild<QLabel *>("readingMenuReturnTitle");
    QVERIFY(returnTitle);
    QCOMPARE(returnTitle->text(), strings::get("reader.exit"));
    QVERIFY(click(canvas, exit));
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 1, 10000);
    QVERIFY(host.idle());
    QVERIFY(!host.session());
    QVERIFY(!host.window());
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    QVERIFY(host.session()->savedStateMatched());
    host.shutdown();
    QTRY_COMPARE_WITH_TIMEOUT(closed.count(), 2, 10000);
}

// Closing Settings guards the Settings button, which sits under the close
// cell, against the second half of a double tap. The guard judges a tap by
// when it was pressed, so a tap that only waited while a slow close held
// the GUI still opens Settings. QTest gives each event a timestamp and puts
// a double-click interval between two clicks.
void ReaderLifecycleTests::closeGuardUsesTapTime()
{
    ReaderFixture host(testPaths(), testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    QSignalSpy opened(&host, &ReaderFixture::opened);
    host.open(fixture(), nativeSize);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    Canvas canvas(host.window(), nativeSize);
    canvas.resize(900, 900);
    canvas.show();
    canvas.setUpdatesEnabled(true);
    QVERIFY(QTest::qWaitForWindowExposed(&canvas));
    QTRY_VERIFY(!host.session()->busy());
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    auto *open = host.window()->findChild<QPushButton *>("readingMenuSettings");
    QVERIFY(open);
    // Settings is built when it first opens.
    const auto settingsVisible = [&] {
        auto *settings = host.window()->findChild<QWidget *>("settingsPanel");
        return settings && settings->isVisible();
    };
    auto *top = host.window()->findChild<QWidget *>("readingMenuControlsTop");
    const auto closeSettings = [&] {
        if (!top->isVisible())
            QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
        QTRY_VERIFY(open->isVisible() && open->isEnabled());
        QVERIFY(click(canvas, open));
        QTRY_VERIFY(settingsVisible());
        auto *close = host.window()->findChild<QPushButton *>("settingsClose");
        QVERIFY(close);
        // The close cell covers the Settings button.
        const auto closeArea = QRect(close->mapTo(host.window(), QPoint()), close->size());
        const auto openCenter = open->mapTo(host.window(), open->rect().center());
        QVERIFY(closeArea.contains(openCenter));
        QVERIFY(click(canvas, close));
        QTRY_VERIFY(!settingsVisible() && !top->isVisible());
    };
    closeSettings();
    // Reopen the menu, then give the Settings tap the timestamp of the
    // second half of a double tap on the close cell.
    const auto firstCloseTime = QTest::lastMouseTimestamp;
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QTRY_VERIFY(top->isVisible());
    QTest::lastMouseTimestamp = firstCloseTime - QTest::mouseDoubleClickInterval;
    QVERIFY(click(canvas, open));
    QTest::qWait(ui::metrics::contents::closeGuardMilliseconds + 100);
    QVERIFY(!settingsVisible());
    QVERIFY(top->isVisible());
    closeSettings();
    const auto secondCloseTime = QTest::lastMouseTimestamp;
    QVERIFY(clickAt(canvas, QPoint(nativeSize.width() / 2, nativeSize.height() / 2)));
    QTRY_VERIFY(top->isVisible());
    // Pressed half a second after the close, before the guard timer ends.
    QTest::lastMouseTimestamp = secondCloseTime;
    QVERIFY(click(canvas, open));
    QTRY_VERIFY(settingsVisible());
}

void ReaderLifecycleTests::pocketBookPageButtons()
{
    using namespace kobalt::pocketbook;

    struct Window : QWidget
    {
        ReaderWindow *reader = nullptr;

        void keyPressEvent(QKeyEvent *event) override
        {
            const int direction = event->key() == Qt::Key_PageDown ? 1 : -1;
            reader->physicalPageButton(physicalPageKey(PageKeys::Side, direction), direction);
        }
    } window;

    const auto paths = testPaths();
    const QJsonObject actions{ { "page_upper", "previous" }, { "page_lower", "next" } };
    QVERIFY(storage::writeJson(paths.preferences(), { { pageButtons::preferenceKey, actions } }));
    ReaderFixture host(paths, testFonts, testPlaceholder);
    CloseHost cleanup{ host };
    host.configureServices = [&](ReaderHostServices &services) {
        services.display.parent = &window;
        services.hardware.pageButtons = [] { return true; };
        services.hardware.buttonControls = [] { return pageButtons::paging(); };
        services.hardware.pageButtonDirection = [](QKeyEvent *key) {
            return readerPageDirection(PageKeys::Side, key->key());
        };
    };
    host.open(fixture(), nativeSize);
    QTRY_VERIFY_WITH_TIMEOUT(host.window(), 30000);
    window.reader = host.window();
    window.resize(nativeSize);
    window.show();
    QTRY_VERIFY(window.reader->isVisible() && !host.session()->busy());
    const auto position = [&] { return host.session()->state().value("position").toString(); };
    const auto start = position();
    // With swapped actions the lower button advances and the upper button returns.
    test::skipPageTurnWindow();
    QTest::keyClick(&window, Qt::Key_PageUp);
    QTRY_VERIFY(!host.session()->busy() && position() != start);
    test::skipPageTurnWindow();
    QTest::keyClick(&window, Qt::Key_PageDown);
    QTRY_VERIFY(!host.session()->busy() && position() == start);

    // Remote Page Down and Page Up keep their directions even with swapped buttons.
    test::skipPageTurnWindow();
    window.reader->physicalPageButton(Qt::Key_F22, remotePageDirection(Qt::Key_F22));
    QTRY_VERIFY(!host.session()->busy() && position() != start);
    test::skipPageTurnWindow();
    window.reader->physicalPageButton(Qt::Key_F21, remotePageDirection(Qt::Key_F21));
    QTRY_VERIFY(!host.session()->busy() && position() == start);
}
