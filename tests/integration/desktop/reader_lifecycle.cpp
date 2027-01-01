#include "suite.h"

#include "fixture.h"
#include "dictionaries/stardict.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "support/dictionary_fixture.h"
#include "hosts/shared/canvas.h"
#include "hosts/shared/start_screen.h"
#include "storage/profile_connection.h"
#include <QCheckBox>
#include <QSemaphore>
#include <QLockFile>

using namespace desktop_tests;

// The embedded reader prepares dictionaries once, reuses controls and releases the window on USB.
void DesktopTests::readerReusesEmbeddedControls()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(writeBook(directory.path(), "first.epub", test::songbook(12)));
    QVERIFY(writeBook(directory.path(), "next.epub", test::songbook(18)));
    const auto dictionaries = directory.filePath("dictionaries");
    test::dictionary::singleEntry(dictionaries + "/Fixture", "en", "quartz", "<p>Mineral</p>");
    FolderDictionaryScan scan(dictionaries);
    FolderDictionaries live(scan);
    int prepared = 0;
    live.choicesChanged = [&] { ++prepared; };
    const auto dictionary = [&scan] { return std::make_unique<FolderDictionaries>(scan); };
    shell::WidgetCanvas canvas(nullptr, QGraphicsItem::NoCache);
    canvas.resize(600, 800);
    canvas.setContent(new QWidget);
    canvas.show();
    canvas.fitContent();
    ReaderLifecycleController controller(
            storage::Paths{ directory.path() }, fixtureFonts(), fixturePlaceholder(),
            [&] {
                auto host = desktop::readerHostServices();
                host.integrations.dictionary = dictionary;
                host.lifecycle.firstPagePainted = [&](std::function<void()> accepted) {
                    scan.startOnce();
                    accepted();
                };
                host.display.parent = canvas.content;
                host.lifecycle.suspended = [] { return false; };
                return host;
            },
            [](Qt::ScreenOrientation) {}, nullptr, {}, {}, nullptr,
            ReaderLifecycleController::Startup::OpeningBook);
    const auto drain = qScopeGuard([&] {
        controller.closeForShutdown();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Embedded controller did not drain", __FILE__, __LINE__);
    });
    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { controller.window()->show(); });
    controller.open(directory.filePath("first.epub"), canvas.pixelSize());
    QTRY_VERIFY_WITH_TIMEOUT(controller.reading(), 10000);
    QTRY_COMPARE(prepared, 1);
    QCOMPARE(live.lookup(controller.path(), "quartz").html, "<p>Mineral</p>");
    QCOMPARE(prepared, 1);
    QPointer<ReaderWindow> reader = controller.window();
    QPointer<QWidget> page = reader->findChild<QWidget *>("readingPage");
    QPointer<QWidget> settings = reader->findChild<QWidget *>("readingMenuSettings");
    QVERIFY(page && settings);
    QTRY_VERIFY(page->isVisible());
    reader->returnHome = [] { QFAIL("Stale Home handler"); };
    reader->automation().scriptedPageButton(1);
    QTRY_VERIFY(reader->automation().inspect().value("page").toInt() > 0);
    controller.close();
    QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
    QVERIFY(!controller.window() && !page);
    QVERIFY(reader && reader->isHidden() && settings);
    QVERIFY(!reader->returnHome);
    // Files added without a storage handoff wait for the next scan.
    test::dictionary::singleEntry(dictionaries + "/Fixture", "fr", "mot", "<p>Word</p>");
    controller.open(directory.filePath("next.epub"), canvas.pixelSize());
    QTRY_VERIFY_WITH_TIMEOUT(controller.reading(), 10000);
    QCOMPARE(dictionary()->choices().size(), 1);
    QCOMPARE(prepared, 1);
    QCOMPARE(controller.window(), reader.data());
    QCOMPARE(reader->findChild<QWidget *>("readingMenuSettings"), settings.data());
    QVERIFY(!reader->returnHome);
    page = reader->findChild<QWidget *>("readingPage");
    QVERIFY(page && page->isVisible());
    QCOMPARE(reader->automation().inspect().value("page").toInt(-1), 0);
    controller.requestClose(ReaderLifecycleController::CloseReason::Usb);
    QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
    QVERIFY(!page && !settings && !reader);
}

void DesktopTests::reloadGivesWay_data()
{
    QTest::addColumn<bool>("replaced");
    QTest::newRow("recent-book-after-cancelled-reload") << false;
    QTest::newRow("another-book-during-reload") << true;
}

// A reload that was cancelled, or that another book replaces, must not open the old book again.
void DesktopTests::reloadGivesWay()
{
    QFETCH(bool, replaced);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const storage::Paths paths{ directory.path() };
    const auto first = directory.filePath("first.epub");
    const auto other = directory.filePath("other.epub");
    QVERIFY(writeBook(directory.path(), "first.epub", test::songbook(12)));
    QVERIFY(writeBook(directory.path(), "other.epub", test::songbook(18)));
    library::Store store(paths.directory, std::make_shared<library::LocalSource>());
    QVERIFY(store.addBook(first) && store.addBook(other));
    store.setOpened(other);
    store.setOpened(first);
    ReaderLifecycleController controller(
            paths, fixtureFonts(), fixturePlaceholder(),
            [] {
                auto services = desktop::readerHostServices();
                services.lifecycle.suspended = [] { return false; };
                return services;
            },
            [](Qt::ScreenOrientation) {});
    const auto drain = qScopeGuard([&] {
        controller.closeForShutdown();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Reload controller did not drain", __FILE__, __LINE__);
    });
    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { controller.window()->show(); });
    QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
    QSignalSpy closed(&controller, &ReaderLifecycleController::closed);
    controller.open(first, { 600, 800 }, first);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(controller.window()->canReload());
    controller.enableRecentBooks(store);
    QVERIFY(controller.reload({ 700, 800 }));
    if (replaced) {
        // Android closes the window like this when Open With names another book.
        controller.cancelReload();
        controller.window()->close();
    } else {
        controller.window()->sleepReader();
        QVERIFY(!controller.window()->reloadRequested());
        controller.window()->prepareWake();
        controller.window()->wakeReader();
        QTRY_VERIFY(controller.window()->canReload());
        QVector<ReaderWindow::RecentBook> choices;
        controller.window()->recentBooks(5, [&](const auto &books) { choices = books; });
        QTRY_COMPARE(choices.size(), 1);
        QVERIFY(controller.window()->openRecentBook(other));
    }
    QTRY_VERIFY_WITH_TIMEOUT(closed.count() || opened.count() > 1, 10000);
    QCOMPARE(opened.count(), 1);
    QCOMPARE(closed.count(), 1);
    if (!replaced)
        QCOMPARE(controller.takeRecentBook(store), other);
}

// Cancelling and replacing an opening keeps only the latest request's passage.
void DesktopTests::readerOpeningPassageFollowsRequest()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    storage::Paths paths{ directory.path() };
    ReaderLifecycleController controller(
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
    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { controller.window()->show(); });
    QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
    const QSize pixels(600, 800);
    const auto position = [&] {
        return controller.window()->automation().inspect().value("position").toString();
    };

    QVERIFY(writeBook(directory.path(), "original.epub", test::songbook(12)));
    const auto original = directory.filePath("original.epub");
    controller.open(original, pixels);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(!position().isEmpty());
    const auto beginning = position();
    controller.window()->automation().scriptedPageButton(1);
    QTRY_VERIFY(!position().isEmpty() && position() != beginning);
    const auto abandoned = position();
    controller.window()->automation().scriptedPageButton(1);
    QTRY_VERIFY(!position().isEmpty() && position() != abandoned);
    const auto requested = position();
    controller.close();
    QTRY_VERIFY(controller.idle());

    const auto first = directory.filePath("first.epub");
    const auto skipped = directory.filePath("skipped.epub");
    const auto replacement = directory.filePath("replacement.epub");
    QVERIFY(QFile::copy(original, first));
    QVERIFY(copyAsOtherBook(original, skipped));
    QVERIFY(QFile::copy(original, replacement));
    // The Library need not read a whole document to offer My Words. Verify
    // the edition on the inspected file before moving to a saved passage.
    QFile note(directory.filePath("changed.md"));
    QVERIFY(note.open(QIODevice::WriteOnly));
    QVERIFY(note.write("# A different edition\n") > 0);
    note.close();
    QSignalSpy failed(&controller, &ReaderLifecycleController::failed);
    controller.open(note.fileName(), pixels, {}, false, requested, {}, "old-edition");
    QTRY_VERIFY(controller.idle());
    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.takeFirst().first().toString(), strings::get("words.passage_missing"));
    QCOMPARE(opened.count(), 1);
    controller.open(first, pixels, {}, false, abandoned, {}, "abandoned-edition");
    controller.open(skipped, pixels);
    controller.open(replacement, pixels, {}, false, requested);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QCOMPARE(controller.path(), replacement);
    QTRY_COMPARE(position(), requested);

    // Replacing an opening with an ordinary book open must clear its passage.
    controller.close();
    QTRY_VERIFY(controller.idle());
    controller.open(first, pixels, {}, false, abandoned);
    controller.open(skipped, pixels);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 3, 10000);
    QCOMPARE(controller.path(), skipped);
    QTRY_COMPARE(position(), beginning);
}

// The Library starts fresh only after the damaged database is backed up.
void DesktopTests::damagedDatabaseStartsFresh()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const storage::Paths paths{ directory.path() };
    QVERIFY(writeBook(directory.path(), "book.epub", test::songbook(4)));
    QFile database(paths.database());
    const QByteArray damaged(8192, 'x');
    QVERIFY(database.open(QIODevice::WriteOnly) && database.write(damaged) == damaged.size());
    database.close();
    ReaderLifecycleController controller(
            paths, fixtureFonts(), fixturePlaceholder(),
            [] { return desktop::readerHostServices(); }, [](Qt::ScreenOrientation) {});
    const auto drain = qScopeGuard([&] {
        controller.close();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Opening controller did not drain", __FILE__, __LINE__);
    });
    using Problem = storage::ProfileRecovery::Problem;
    QCOMPARE(controller.problem(), Problem::None);
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    QVERIFY(store.available());
    store.addFolder({ directory.path(), "Books" });
    QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
    QFile backup(directory.filePath("backups/kobalt.sqlite.corrupted.bak"));
    QVERIFY(backup.open(QIODevice::ReadOnly));
    QCOMPARE(backup.readAll(), damaged);

    // A second failure happens while the Library already owns a catalogue.
    shell::StartScreen start(desktop::readerHostServices().display.presentation, store);
    start.bindOpening(controller);
    store.finishScan();
    store.save();
    QVERIFY(!storage::profileTransaction(directory.path(), [](QSqlDatabase &) -> bool {
        throw storage::profile::Failure{ QStringLiteral("invalid-database") };
    }));
    storage::closeProfile();
    QVERIFY(database.open(QIODevice::WriteOnly) && database.write(damaged) == damaged.size());
    database.close();
    QLockFile lock(directory.filePath(".kobalt-db-init.lock"));
    QVERIFY(lock.tryLock());
    QSignalSpy replaced(&controller, &ReaderLifecycleController::databaseReplaced);
    QSignalSpy failed(&controller, &ReaderLifecycleController::failed);
    for (int attempt = 1; attempt <= 2; ++attempt) {
        controller.open(directory.filePath("book.epub"), QSize(600, 800));
        QTRY_COMPARE(failed.count(), attempt);
        QTRY_VERIFY(controller.idle());
        QCOMPARE(controller.problem(), Problem::FreshDatabase);
        QCOMPARE(replaced.count(), 0);
    }
    lock.unlock();
    controller.open(directory.filePath("book.epub"), QSize(600, 800));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QCOMPARE(replaced.count(), 1);
    store.save();
    library::Index reloaded;
    QVERIFY(reloaded.loadDatabase(directory.path()));
    QVERIFY(reloaded.hasFolder(directory.path()));
    QTemporaryDir other;
    QVERIFY(other.isValid());
    store.addFolder({ other.path(), "Other" });
    store.save();
    QVERIFY(reloaded.loadDatabase(directory.path()));
    QVERIFY(reloaded.hasFolder(other.path()));
}

void DesktopTests::libraryRecoveryNotice_data()
{
    QTest::addColumn<bool>("libraryFirst");
    QTest::newRow("library first") << true;
    QTest::newRow("book first") << false;
}

// The Library or the reader names what was reset, whichever opens first, and only once.
void DesktopTests::libraryRecoveryNotice()
{
    QFETCH(bool, libraryFirst);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const storage::Paths paths{ directory.path() };
    QVERIFY(writeBook(directory.path(), "book.epub", test::songbook(4)));
    QFile database(paths.database());
    QVERIFY(database.open(QIODevice::WriteOnly) && database.write(QByteArray(8192, 'x')) == 8192);
    database.close();
    ReaderLifecycleController controller(
            paths, fixtureFonts(), fixturePlaceholder(),
            [] { return desktop::readerHostServices(); }, [](Qt::ScreenOrientation) {});
    const auto drain = qScopeGuard([&] {
        controller.close();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Opening controller did not drain", __FILE__, __LINE__);
    });
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    // As on Kobo: the first scan falls back from a preferred folder that does not exist.
    store.setFixedFolder({ directory.path(), "Books" }, directory.filePath("preferred"));
    QVERIFY(!store.fixedFolderSelected());
    qreal textScale = 1;
    const auto resetScale = qScopeGuard([] { ui::setLargeText(1); });
    shell::StartScreen start(desktop::readerHostServices().display.presentation, store,
                             [&] { return textScale; });
    start.resize(600, 800);
    start.show();
    const auto ok = [&] {
        auto *button = start.library()->findChild<QPushButton *>("libraryNoticeOk");
        return button && button->isVisible() ? button : nullptr;
    };
    const auto shows = [&](const char *key) {
        for (const auto *label : start.library()->findChildren<QLabel *>())
            if (label->isVisible() && label->text().contains(strings::get(key)))
                return true;
        return false;
    };
    start.bindOpening(controller);
    QTRY_VERIFY(ok());
    QVERIFY(shows("recovery.title") && shows("recovery.backups"));
    // The first scan picks the folder and discards the old rows, but keeps the notice.
    store.scan();
    QTRY_VERIFY_WITH_TIMEOUT(!store.scanning(), 10000);
    QTRY_VERIFY(store.index().restrictedFolder.isEmpty());
    QVERIFY(store.fixedFolderSelected());
    QCoreApplication::processEvents();
    QVERIFY(ok() && shows("recovery.title"));
    // A new view shows the notice again.
    textScale = 1.25;
    start.applyTextSize();
    QTRY_VERIFY(ok() && shows("recovery.title"));
    // Another error takes its place. The notice returns after it.
    start.showLibraryError(strings::get("opening.damaged"));
    QTRY_VERIFY(ok() && shows("opening.failed") && shows("opening.damaged"));
    ok()->click();
    QTRY_VERIFY(ok() && shows("recovery.title"));
    if (libraryFirst) {
        ok()->click();
        QTRY_VERIFY(!ok());
        start.showLibrary();
        QVERIFY(!ok());
    }

    QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
    connect(&controller, &ReaderLifecycleController::opened, &controller, [&] {
        start.releaseOpening();
        controller.window()->show();
    });
    start.showOpening();
    controller.open(directory.filePath("book.epub"), QSize(600, 800));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    auto *reader = controller.window();
    QTRY_VERIFY(reader->readyForPresentation());
    if (libraryFirst) {
        QCoreApplication::processEvents();
        QVERIFY(!reader->findChild<QWidget *>("recoveryNotice"));
    } else {
        QTRY_VERIFY(reader->findChild<QPushButton *>("recoveryNoticeConfirm"));
        reader->findChild<QPushButton *>("recoveryNoticeConfirm")->click();
    }
    controller.close();
    QTRY_VERIFY_WITH_TIMEOUT(controller.idle(), 10000);
    start.showLibrary();
    QVERIFY(!ok());
}

void DesktopTests::readerCloseDuringSaveFailure_data()
{
    QTest::addColumn<QString>("action");
    for (const auto *name :
         { "retry", "shutdown", "usb", "usb-deadline", "usb-then-shutdown", "usb-after-error",
           "shutdown-after-error", "usb-saved", "usb-after-quit" })
        QTest::newRow(name) << QString::fromLatin1(name);
}

// Only an ordinary Library close may wait for Retry when the final checkpoint fails.
void DesktopTests::readerCloseDuringSaveFailure()
{
    QFETCH(QString, action);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    storage::Paths paths{ directory.path() };
    bool readerVisible = false, pageVisible = false;
    ReaderLifecycleController controller(
            paths, fixtureFonts(), fixturePlaceholder(),
            [&] {
                auto services = desktop::readerHostServices();
                services.lifecycle.suspended = [] { return false; };
                services.lifecycle.readerVisible = [&](bool visible, bool page) {
                    readerVisible = visible;
                    pageVisible = page;
                };
                return services;
            },
            [](Qt::ScreenOrientation) {});
    const auto sql = [&](const QString &statement) {
        return storage::profileTransaction(
                paths.directory, [&](QSqlDatabase &db) { return QSqlQuery(db).exec(statement); });
    };
    const auto drain = qScopeGuard([&] {
        if (!controller.idle()) {
            sql("DROP TRIGGER IF EXISTS refuse_library_checkpoint");
            controller.closeForShutdown();
            if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
                QTest::qFail("Library controller did not drain", __FILE__, __LINE__);
        }
    });
    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { controller.window()->show(); });
    QSignalSpy closed(&controller, &ReaderLifecycleController::closed);
    controller.open(book, QSize(600, 800));
    QTRY_VERIFY_WITH_TIMEOUT(controller.reading() && controller.window()->readyForPresentation(),
                             10000);
    QPointer<ReaderWindow> reader = controller.window();
    QVERIFY(readerVisible && pageVisible);
    reader->checkpoint();
    const auto before = controller.savedState(book).value("position").toString();
    QVERIFY(!before.isEmpty());
    QVERIFY(sql("CREATE TRIGGER refuse_library_checkpoint BEFORE UPDATE ON book_state "
                "BEGIN SELECT RAISE(ABORT,'test'); END"));
    reader->automation().scriptedPageButton(1);
    const auto position = [&] {
        return reader->automation().inspect().value("position").toString();
    };
    QTRY_VERIFY(!position().isEmpty() && position() != before && reader->readyForPresentation());
    const auto after = position();
    const auto retry = [&] {
        return reader ? reader->findChild<QPushButton *>("closeSaveRetry") : nullptr;
    };
    if (action == "usb-after-quit") {
        QVERIFY(!reader->exitPending());
        reader->close();
        QVERIFY(reader->exitPending());
        QTRY_VERIFY(retry() && retry()->isVisible());
        retry()->click();
        QTRY_VERIFY(reader->findChild<QPushButton *>("closeSaveQuit"));
        QVERIFY(sql("DROP TRIGGER refuse_library_checkpoint"));
        // Simulate USB arriving as the accepted Quit returns the book to the host.
        connect(&controller, &ReaderLifecycleController::retiring, &controller, [&] {
            controller.requestClose(ReaderLifecycleController::CloseReason::Usb);
            QVERIFY(controller.window());
        });
        reader->findChild<QPushButton *>("closeSaveQuit")->click();
        QTRY_COMPARE(closed.count(), 1);
        QVERIFY(!reader);
        QCOMPARE(controller.savedState(book).value("position").toString(), before);
        return;
    }
    if (action.endsWith("-after-error")) {
        controller.close();
        QTRY_VERIFY(retry() && retry()->isVisible());
        QCOMPARE(closed.count(), 0);
    }
    if (action == "usb-saved" || action == "usb-deadline") {
        QTRY_VERIFY(!reader->pendingStorageSave());
        QCOMPARE(controller.savedState(book).value("position").toString(), before);
        QVERIFY(sql("DROP TRIGGER refuse_library_checkpoint"));
    }
    if (action.startsWith("shutdown"))
        controller.closeForShutdown();
    else if (action.startsWith("usb"))
        controller.requestClose(ReaderLifecycleController::CloseReason::Usb);
    else
        controller.close();

    auto *deadline = reader ? reader->findChild<QTimer *>("usbSaveDeadline") : nullptr;
    const bool bounded = deadline && deadline->isActive()
            && deadline->interval() == ReaderWindow::usbSaveMilliseconds;
    if (action == "usb-then-shutdown") {
        QVERIFY(bounded);
        controller.closeForShutdown();
        QCOMPARE(reader->findChildren<QTimer *>("transitionMappingDeadline").size(), 1);
        QVERIFY(deadline->isActive());
    }
    if (action == "usb-deadline") {
        // Storage works again. Expire the deadline before the queued position
        // reply, so only the deadline can prevent a successful checkpoint.
        QVERIFY(bounded);
        QVERIFY(QMetaObject::invokeMethod(deadline, "timeout", Qt::DirectConnection));
    }
    QTRY_VERIFY(controller.idle() || (retry() && retry()->isVisible()));
    if (action == "retry") {
        QCOMPARE(closed.count(), 0);
        QVERIFY(retry() && retry()->isVisible());
        QVERIFY(sql("DROP TRIGGER refuse_library_checkpoint"));
        retry()->click();
        QTRY_VERIFY(controller.idle());
    }
    QVERIFY(controller.idle());
    QVERIFY(!readerVisible && !pageVisible);
    QCOMPARE(bounded, action.startsWith("usb"));
    QCoreApplication::processEvents();
    QCOMPARE(closed.count(), 1);
    QVERIFY(!reader);
    QCOMPARE(controller.savedState(book).value("position").toString(),
             action == "retry" || action == "usb-saved" ? after : before);
}

// Count standby on the page and exclude explicit sleep and time in the menu.
void DesktopTests::readerReadingClock()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    storage::Paths paths{ directory.path() };
    library::Store store(paths.directory, std::make_shared<library::LocalSource>());
    QVERIFY(storage::updatePreferences(paths.preferences(), {},
                                       { { "menu_reading_time", "session" } }));
    qint64 boot = 100000;
    SafeArea area{ 110, 0, 80 };
    ReaderLifecycleController controller(
            paths, fixtureFonts(), fixturePlaceholder(),
            [&area] {
                auto services = desktop::readerHostServices();
                services.display.safeArea = [&area](QSize) { return area; };
                services.lifecycle.suspended = [] { return false; };
                services.display.devicePreview = [] { return true; };
                return services;
            },
            [](Qt::ScreenOrientation) {});
    controller.setReadingClock([&] { return boot; });
    const auto drain = qScopeGuard([&] {
        controller.close();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("Reading clock controller did not drain", __FILE__, __LINE__);
    });
    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { controller.window()->show(); });
    controller.open(book, QSize(800, 1600));
    QTRY_VERIFY_WITH_TIMEOUT(controller.reading() && controller.window()->readyForPresentation(),
                             10000);
    auto *reader = controller.window();
    const auto elapsed = [&] {
        return reader->automation().inspect().value("session_reading_ms").toInteger();
    };
    boot += 6 * 60000;
    QCOMPARE(elapsed(), 6 * 60000);
    reader->sleepReader(true);
    QVERIFY(reader->asleep());
    boot += 10 * 60000;
    reader->prepareWake();
    reader->wakeReader();
    QCOMPARE(elapsed(), 6 * 60000);
    boot += 1000;
    QCOMPARE(elapsed(), 6 * 60000 + 1000);

    auto *page = reader->findChild<QWidget *>("readingPage");
    auto *message = reader->findChild<QLabel *>("menuSession");
    QVERIFY(page && message);
    QTest::mouseClick(page, Qt::LeftButton, {}, page->rect().center());
    QTRY_VERIFY(reader->findChild<QWidget *>("readingMenuControlsTop")->isVisible());
    QVERIFY(message->isHidden());
    QVERIFY(message->text().isEmpty());
    boot += 60000;
    QCOMPARE(elapsed(), 6 * 60000 + 1000);

    // Only a host with a switch route offers Recent books. Reading time is independent.
    auto *settings = reader->findChild<QPushButton *>("readingMenuSettings");
    QVERIFY(settings);
    for (bool enabled : { false, true }) {
        if (enabled)
            controller.enableRecentBooks(store);
        settings->click();
        auto *panel = reader->findChild<QWidget *>("settingsPanel");
        QVERIFY(panel && panel->isVisible());
        auto *controls = panel->findChild<QPushButton *>("settingsControls");
        QVERIFY(controls && controls->isVisible());
        controls->click();
        QVERIFY(!panel->findChild<QWidget *>("settingsRecentBooks"));
        auto *close = panel->findChild<QPushButton *>("settingsClose");
        QVERIFY(close);
        if (!close->isVisible()) {
            auto *back = panel->findChild<QPushButton *>("settingsBack");
            QVERIFY(back && back->isVisible());
            back->click();
        }
        QVERIFY(close->isVisible());
        close->click();
        QTRY_VERIFY(!panel->isVisible() && !reader->pendingStorageSave());
        if (!settings->isVisible())
            QTest::mouseClick(page, Qt::LeftButton, {}, page->rect().center());
        QTRY_VERIFY(settings->isVisible());
        QCOMPARE(reader->recentBooksEnabled(), enabled);
        auto *recent = reader->findChild<QPushButton *>("readingMenuRecentBooks");
        QVERIFY(recent);
        QCOMPARE(recent->isVisible(), enabled);
        if (enabled) {
            // On a phone, Library sits above five actions without manual sync.
            auto *back = reader->findChild<QWidget *>("readingMenuReturn");
            auto *search = reader->findChild<QPushButton *>("readingMenuSearchOpen");
            QVERIFY(back && back->isVisible() && search && search->isVisible());
            QCOMPARE(recent->width(), reader->width() / 5);
            QCOMPARE(recent->x(), 0);
            QCOMPARE(recent->y(), back->geometry().bottom() + 1);
            QCOMPARE(search->x(), recent->geometry().right() + 1);
            QCOMPARE(search->y(), recent->y());
            auto *battery = reader->findChild<QWidget *>("menuBattery");
            QVERIFY(battery && battery->isVisible());
            QCOMPARE(back->y(), area.top);
            const auto body = page->geometry();
            const auto initial = recent->y();
            area.cutoutLeft = 360;
            area.cutoutRight = 440;
            reader->refreshHostPresentation();
            QTRY_VERIFY(back->y() < area.top);
            QVERIFY(back->geometry().right() < area.cutoutLeft);
            QVERIFY(battery->x() >= area.cutoutRight);
            QVERIFY(recent->y() >= area.top && recent->y() < initial);
            QCOMPARE(page->geometry(), body);
            const auto fullBack = back->geometry();
            const auto fullBattery = battery->geometry();
            const auto actions = recent->geometry();
            area.cutoutLeft = 32;
            area.cutoutRight = 112;
            reader->refreshHostPresentation();
            QTRY_COMPARE(back->geometry(), fullBack.translated(area.cutoutRight, 0));
            QCOMPARE(battery->geometry(), fullBattery);
            QCOMPARE(recent->geometry(), actions);

            area.cutoutLeft = 688;
            area.cutoutRight = 768;
            reader->refreshHostPresentation();
            QTRY_COMPARE(back->geometry(), fullBack);
            QCOMPARE(battery->geometry(), fullBattery.translated(-112, 0));
            QCOMPARE(recent->geometry(), actions);

            area.cutoutLeft = 184;
            area.cutoutRight = 616;
            reader->refreshHostPresentation();
            QTRY_VERIFY(back->width() < fullBack.width());
            QCOMPARE(back->y(), fullBack.y());
            QVERIFY(back->geometry().right() < area.cutoutLeft);
            QVERIFY(battery->width() < fullBattery.width());
            QVERIFY(battery->x() >= area.cutoutRight);
            QVERIFY(message->x() >= area.cutoutRight);
            QVERIFY(message->geometry().right() < battery->x());
            QCOMPARE(recent->geometry(), actions);
            QCOMPARE(page->geometry(), body);
            // The back arrow still has a divider when its label disappears.
            const auto cell = back->grab().toImage();
            const int y = cell.height() / 2;
            QVERIFY(cell.pixel(cell.width() - 1, y) != cell.pixel(cell.width() - 5, y));

            // Even the icons would be covered. Restore the labels below the notch.
            area.cutoutLeft = 35;
            area.cutoutRight = 765;
            reader->refreshHostPresentation();
            QTRY_COMPARE(back->y(), area.top);
            QCOMPARE(back->width(), fullBack.width());
            QCOMPARE(battery->width(), fullBattery.width());
            QCOMPARE(recent->y(), initial);
            QCOMPARE(page->geometry(), body);
        }
        QVERIFY(message->isHidden());
        QVERIFY(message->text().isEmpty());
        QCOMPARE(elapsed(), 6 * 60000 + 1000);
        QCOMPARE(storage::readJson(paths.preferences()).value("menu_reading_time"),
                 QJsonValue("session"));
    }
}

void DesktopTests::readerHistorySourceKeys_data()
{
    QTest::addColumn<bool>("shutdown");
    QTest::newRow("back") << false;
    QTest::newRow("shutdown") << true;
}

// Recover interrupted history and cancel a switch after the previous book closed.
void DesktopTests::readerHistorySourceKeys()
{
    QFETCH(bool, shutdown);
    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    library::Index index;
    QVERIFY(index.loadDatabase(paths.directory));
    for (const auto *key : { "content://library/first", "content://library/second" }) {
        auto &entry = index.books[key];
        entry.key = key;
        entry.opened = 1;
    }
    const QString imported = directory.path() + "/imported.epub";
    QVERIFY(QFile::copy(book, imported));
    index.books[imported].key = imported;
    QVERIFY(index.saveDatabase(paths.directory));

    struct Provider final : library::Source
    {
        std::atomic<bool> granted{ true };
        std::atomic<int> pauseAfter{ 0 };
        QSemaphore started, resume, completed;

        bool canRead(const library::Book &entry) override
        {
            if (pauseAfter > 0 && --pauseAfter == 0) {
                started.release();
                resume.tryAcquire(1, 10000);
                completed.release();
            }
            if (entry.key.startsWith("content:"))
                return granted && entry.key == "content://library/first";
            return Source::canRead(entry);
        }

        bool list(const library::Folder &, QVector<library::Entry> &,
                  const std::atomic<bool> &) override
        {
            return false;
        }

        std::unique_ptr<QIODevice> open(const library::Entry &) override { return {}; }
    };

    auto provider = std::make_shared<Provider>();
    library::Store store(paths.directory, provider);
    QTemporaryDir other;
    QVERIFY(other.isValid());
    library::Store unrelated(other.path(), std::make_shared<library::LocalSource>());
    {
        ReadingHistory interrupted(paths.directory, "old-book", {}, {}, "Old", "Author");
        interrupted.start(0, "/body");
        interrupted.update(100, "/body/p[2]");
        QVERIFY(interrupted.save());
    }
    const auto value = [&](const QString &statement) {
        QVariant result;
        const bool ok = storage::profileTransaction(paths.directory, [&](QSqlDatabase &db) {
            QSqlQuery query(db);
            if (!query.exec(statement) || !query.next())
                return false;
            result = query.value(0);
            return true;
        });
        if (!ok)
            QTest::qFail("Cannot inspect controller history", __FILE__, __LINE__);
        return result;
    };
    ReaderLifecycleController controller(
            paths, engineFontInputs(*assets, {}, {}), placeholderFontFamily(*assets, *copies),
            [] {
                auto services = desktop::readerHostServices();
                services.lifecycle.suspended = [] { return false; };
                return services;
            },
            [](Qt::ScreenOrientation) {});
    const auto drain = qScopeGuard([&] {
        controller.close();
        if (!QTest::qWaitFor([&] { return controller.idle(); }, 10000))
            QTest::qFail("History controller did not drain", __FILE__, __LINE__);
    });
    connect(&controller, &ReaderLifecycleController::opened, &controller,
            [&] { controller.window()->show(); });
    QSignalSpy opened(&controller, &ReaderLifecycleController::opened);
    controller.open(book, QSize(600, 800), "content://library/first");
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(controller.window()->readyForPresentation());
    QCOMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='interrupted'").toInt(), 1);
    QCOMPARE(value("SELECT active_ms FROM reading_sessions WHERE identity='old-book'").toLongLong(),
             qint64(100));
    const QString second = directory.path() + "/second.epub";
    QVERIFY(QFile::copy(book, second));
    controller.open(second, QSize(600, 800), "content://library/second");
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 10000);
    QTRY_VERIFY(controller.window()->readyForPresentation());

    // A provider key identifies a Library entry even when the reader opens
    // a local cached copy. A different profile must never supply targets.
    controller.enableRecentBooks(unrelated);
    QVERIFY(!controller.window()->recentBooks && !controller.window()->openRecentBook);
    QVERIFY(!controller.window()->recentBooksEnabled());
    controller.enableRecentBooks(store);
    QVector<ReaderWindow::RecentBook> choices;
    controller.window()->recentBooks(5, [&](const auto &books) { choices = books; });
    QTRY_COMPARE(choices.size(), 1);
    QCOMPARE(choices.first().key, QStringLiteral("content://library/first"));
    provider->granted = false;
    controller.window()->recentBooks(5, [&](const auto &books) { choices = books; });
    QTRY_VERIFY(choices.isEmpty());
    provider->granted = true;
    controller.window()->recentBooks(5, [&](const auto &books) { choices = books; });
    QTRY_COMPARE(choices.size(), 1);
    const auto first = choices.first().key;
    store.setMark(first, library::Book::Mark::Unread);
    QVERIFY(!controller.window()->openRecentBook(first));
    store.setOpened(imported);
    store.setOpened(first);

    // A row of local imports can hide a document whose grant was temporarily lost.
    provider->granted = false;
    choices.clear();
    controller.window()->recentBooks(5, [&](const auto &books) { choices = books; });
    QTRY_COMPARE(choices.size(), 1);
    QCOMPARE(choices.first().key, imported);
    provider->granted = true;
    choices.clear();
    controller.window()->recentBooks(5, [&](const auto &books) { choices = books; });
    QTRY_VERIFY(!choices.isEmpty());
    QCOMPARE(choices.size(), 2);
    QVERIFY(choices.first().key == first || choices.last().key == first);
    store.setMark(imported, library::Book::Mark::Unread);

    const auto unblock = qScopeGuard([&] { provider->resume.release(2); });
    provider->pauseAfter = 1;
    bool stale = false;
    controller.window()->recentBooks(5, [&](const auto &) { stale = true; });
    QTRY_COMPARE(provider->started.available(), 1);
    provider->started.acquire();
    controller.window()->cancelRecentBooks();
    provider->resume.release();
    {
        mainthread::AllowBlocking allow("simulated Library shutdown");
        store.finishScan();
    }
    QVERIFY(provider->completed.tryAcquire());
    QCoreApplication::processEvents();
    QVERIFY(!stale);

    // Block the second check after closing. Shutdown must drain the
    // retained engine before releasing storage. Back can keep it.
    choices.clear();
    controller.window()->recentBooks(5, [&](const auto &books) { choices = books; });
    QTRY_COMPARE(choices.size(), 1);
    provider->pauseAfter = 2;
    QSignalSpy closed(&controller, &ReaderLifecycleController::closed);
    QVERIFY(controller.window()->openRecentBook(first));
    QTRY_COMPARE(provider->started.available(), 1);
    provider->started.acquire();
    if (shutdown) {
        controller.closeForShutdown();
        QCOMPARE(closed.count(), 0);
        QTRY_COMPARE(closed.count(), 1);
    } else {
        controller.close();
    }
    QVERIFY(controller.idle());
    QCOMPARE(closed.count(), 1);
    provider->resume.release();
    {
        mainthread::AllowBlocking allow("simulated Library shutdown");
        store.finishScan();
    }
    QCoreApplication::processEvents();
    QCOMPARE(closed.count(), 1);
    QTRY_VERIFY(controller.idle());
    QCOMPARE(
            value("SELECT COUNT(*) FROM reading_sessions WHERE source_key='content://library/first' AND status='completed'")
                    .toInt(),
            1);
    QCOMPARE(
            value("SELECT COUNT(*) FROM reading_sessions WHERE source_key='content://library/second' AND status='completed'")
                    .toInt(),
            1);
    QCOMPARE(value("SELECT COUNT(*) FROM reading_sessions WHERE status='active'").toInt(), 0);
}
