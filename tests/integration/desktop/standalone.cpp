#include "suite.h"

#include "fixture.h"
#include <QCheckBox>
#include <QSemaphore>

using namespace desktop_tests;

// Cancelling and replacing an opening keeps only the latest request's passage.
void DesktopTests::standaloneOpeningPassageFollowsRequest()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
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
    connect(&controller, &standalone::ReaderController::opened, &controller,
            [&] { controller.window()->show(); });
    QSignalSpy opened(&controller, &standalone::ReaderController::opened);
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
    QVERIFY(QFile::copy(original, skipped));
    QVERIFY(QFile::copy(original, replacement));
    // The Library need not read a whole document to offer My Words. Verify
    // the edition on the inspected file before moving to a saved passage.
    QFile note(directory.filePath("changed.md"));
    QVERIFY(note.open(QIODevice::WriteOnly));
    QVERIFY(note.write("# A different edition\n") > 0);
    note.close();
    QSignalSpy failed(&controller, &standalone::ReaderController::failed);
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

void DesktopTests::standaloneCloseDuringSaveFailure_data()
{
    QTest::addColumn<QString>("action");
    for (const auto *name :
         { "retry", "shutdown", "usb", "usb-deadline", "usb-then-shutdown", "usb-after-error",
           "shutdown-after-error", "usb-saved", "usb-after-quit" })
        QTest::newRow(name) << QString::fromLatin1(name);
}

// Only an ordinary Library close may wait for Retry when the final checkpoint fails.
void DesktopTests::standaloneCloseDuringSaveFailure()
{
    QFETCH(QString, action);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    storage::Paths paths{ directory.path() };
    bool readerVisible = false, pageVisible = false;
    standalone::ReaderController controller(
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
    connect(&controller, &standalone::ReaderController::opened, &controller,
            [&] { controller.window()->show(); });
    QSignalSpy closed(&controller, &standalone::ReaderController::closed);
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
        connect(&controller, &standalone::ReaderController::retiring, &controller, [&] {
            controller.requestClose(standalone::ReaderController::CloseReason::Usb);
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
        controller.requestClose(standalone::ReaderController::CloseReason::Usb);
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
void DesktopTests::standaloneReadingClock()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    storage::Paths paths{ directory.path() };
    library::Store store(paths.directory, std::make_shared<library::LocalSource>());
    QVERIFY(storage::updatePreferences(paths.preferences(), {},
                                       { { "menu_reading_time", "session" } }));
    qint64 boot = 100000;
    standalone::ReaderController controller(
            paths, fixtureFonts(), fixturePlaceholder(),
            [] {
                auto services = desktop::readerHostServices();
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
    connect(&controller, &standalone::ReaderController::opened, &controller,
            [&] { controller.window()->show(); });
    controller.open(book, QSize(600, 800));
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
    QTRY_VERIFY(message->isVisible()
                && message->text() == strings::get("reader.session_minutes").arg(6));
    boot += 60000;
    QCOMPARE(elapsed(), 6 * 60000 + 1000);

    // The shortcut and reading time have independent visibility settings.
    auto *settings = reader->findChild<QPushButton *>("readingMenuSettings");
    QVERIFY(settings);
    for (int step = 0; step < 3; ++step) {
        const bool enabled = step == 1;
        if (enabled)
            controller.enableRecentBooks(store);
        settings->click();
        auto *panel = reader->findChild<QWidget *>("settingsPanel");
        QVERIFY(panel && panel->isVisible());
        auto *controls = panel->findChild<QPushButton *>("settingsControls");
        QVERIFY(controls && controls->isVisible());
        controls->click();
        auto *option = panel->findChild<QCheckBox *>("settingsRecentBooks");
        QVERIFY(option);
        if (step == 0) {
            // Hosts with no switch route must not offer the preference.
            QVERIFY(option->isHidden());
        } else {
            QCOMPARE(option->isChecked(), !enabled);
            option->click();
            QCOMPARE(option->isChecked(), enabled);
        }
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
        if (enabled) {
            // At 600 by 800, Library sits above five actions without manual sync.
            auto *back = reader->findChild<QWidget *>("readingMenuReturn");
            auto *recent = reader->findChild<QPushButton *>("readingMenuRecentBooks");
            auto *search = reader->findChild<QPushButton *>("readingMenuSearchOpen");
            QVERIFY(back && back->isVisible() && search && search->isVisible());
            QVERIFY(recent && recent->isVisible());
            QCOMPARE(recent->width(), reader->width() / 5);
            QCOMPARE(recent->x(), 0);
            QCOMPARE(recent->y(), back->geometry().bottom() + 1);
            QCOMPARE(search->x(), recent->geometry().right() + 1);
            QCOMPARE(search->y(), recent->y());
            auto *battery = reader->findChild<QWidget *>("menuBattery");
            QVERIFY(battery && battery->isVisible());
            QVERIFY(message->x() > back->geometry().right());
            QVERIFY(message->geometry().right() < battery->x());
            QVERIFY(message->geometry().bottom() < recent->y());
            // In this narrow layout there is no room for the full sentence.
            QVERIFY(message->width() < message->sizeHint().width());
            const auto paintsTime = [message] {
                const auto text = message->text();
                const auto withTime = message->grab().toImage();
                message->clear();
                const auto blank = message->grab().toImage();
                message->setText(text);
                return withTime != blank;
            };
            const QSize narrow = message->size();
            QVERIFY(!paintsTime());
            message->resize(message->sizeHint().width(), narrow.height());
            QVERIFY(paintsTime());
            message->resize(narrow);
            QVERIFY(!paintsTime());
        }
        QVERIFY(message->isVisible());
        QCOMPARE(message->text(), strings::get("reader.session_minutes").arg(6));
        QCOMPARE(elapsed(), 6 * 60000 + 1000);
        QCOMPARE(storage::readJson(paths.preferences()).value("menu_reading_time"),
                 QJsonValue("session"));
    }
}

void DesktopTests::standaloneHistorySourceKeys_data()
{
    QTest::addColumn<bool>("shutdown");
    QTest::newRow("back") << false;
    QTest::newRow("shutdown") << true;
}

// Recover interrupted history and cancel a switch after the previous book closed.
void DesktopTests::standaloneHistorySourceKeys()
{
    QFETCH(bool, shutdown);
    QTemporaryDir directory;
    storage::Paths paths{ directory.path() };
    library::Index index;
    QVERIFY(index.loadDatabase(paths.directory));
    QVERIFY(storage::updatePreferences(paths.preferences(), {}, { { "show_recent_books", true } }));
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
    standalone::ReaderController controller(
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
    connect(&controller, &standalone::ReaderController::opened, &controller,
            [&] { controller.window()->show(); });
    QSignalSpy opened(&controller, &standalone::ReaderController::opened);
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
    QSignalSpy closed(&controller, &standalone::ReaderController::closed);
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
