#include "ui/controls/rows/list_row.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/paged_text.h"
#include "ui/controls/loading.h"
#include "suite.h"

#include "fixture.h"
#include "composition.h"
#include "settings/page_navigation.h"
#include "settings/preferences.h"
#include "settings/text_presets.h"
#include "model/sleep_settings.h"
#include <QLineEdit>
#include "hosts/shared/library_progress.h"
#include <QCheckBox>
#include <utility>

using namespace desktop_tests;

void DesktopTests::startup()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto *screens = fixture.window.findChild<QComboBox *>("desktopScreenPicker");
    QCOMPARE(screens->count(), 4);
    QCOMPARE(screens->currentIndex(), 1);
    auto *devices = fixture.window.findChild<QMenu *>("desktopDeviceMenu");
    QVERIFY(devices);
    QCOMPARE(devices->actions().size(), screens->count());
    QCOMPARE(
            fixture.window.findChild<QComboBox *>("desktopResolutionPicker")->currentData().toInt(),
            300);
    QCOMPARE(fixture.window.findChild<QComboBox *>("desktopTextSizePicker")->currentData().toInt(),
             100);
    QVERIFY(!fixture.window.readerWindow());
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start && start->libraryShown());
    QVERIFY(start->library()->findChild<QPushButton *>("libraryOpenBook")->isVisible());
    QVERIFY(!start->findChild<QWidget *>("androidIntro"));
}

// Switch while the final checkpoint fails. Retry must be reachable through the canvas.
void DesktopTests::libraryDirectSwitch_data()
{
    QTest::addColumn<QString>("replacement");
    for (const auto *name : { "success", "failure", "superseded", "reopen", "reload" })
        QTest::newRow(name) << QString::fromLatin1(name);
}

void DesktopTests::libraryDirectSwitch()
{
    QFETCH(QString, replacement);
    Fixture fixture;
    QVERIFY(fixture.prepared);
    const auto first = QFileInfo(book).absoluteFilePath();
    const auto other = fixture.directory.filePath("other.epub");
    const auto last = fixture.directory.filePath("last.epub");
    if (replacement != "failure")
        QVERIFY(QFile::copy(book, other));
    if (replacement == "superseded")
        QVERIFY(QFile::copy(book, last));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    QSignalSpy failed(&fixture.window, &desktop::Window::bookFailed);
    fixture.window.openBook(first);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QPointer<ReaderWindow> old = fixture.window.readerWindow();
    QVERIFY(old);
    const auto sql = [&](const QString &statement) {
        return storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
            return QSqlQuery(db).exec(statement);
        });
    };
    QVERIFY(sql("CREATE TRIGGER refuse_switch BEFORE UPDATE ON book_state "
                "BEGIN SELECT RAISE(ABORT,'test'); END"));
    const auto cleanup = qScopeGuard([&] { sql("DROP TRIGGER IF EXISTS refuse_switch"); });
    const auto before = fixture.state().value("percent").toInt();
    openPrologueBody(fixture);
    const int percent = fixture.state().value("percent").toInt();
    QVERIFY(percent > before);
    const auto position = fixture.state().value("position");
    auto *frame = fixture.window.findChild<QLabel *>("desktopReloadFrame");
    QVERIFY(frame);
    if (replacement == "reload") {
        auto *size = fixture.window.findChild<QComboBox *>("desktopTextSizePicker");
        QVERIFY(size);
        size->setCurrentIndex(size->findData(size->currentData().toInt() == 125 ? 100 : 125));
        QVERIFY(frame->isVisible());
        QVERIFY(old->reloadRequested());
    }
    fixture.window.openBook(other);
    if (replacement == "reload")
        QVERIFY(!frame->isVisible());
    if (replacement == "superseded")
        fixture.window.openBook(last);
    if (replacement == "reopen")
        fixture.window.openBook(first);
    const auto retry = [&] {
        return old ? old->findChild<QPushButton *>("closeSaveRetry") : nullptr;
    };
    QTRY_VERIFY(retry() && retry()->isVisible());
    QCOMPARE(opened.count(), 1);
    QCOMPARE(failed.count(), 0);
    QVERIFY(sql("DROP TRIGGER refuse_switch"));
    auto *canvas = fixture.window.findChild<QGraphicsView *>();
    const auto finish = qScopeGuard([&] {
        if (auto *button = retry(); button && button->isVisible())
            button->click();
    });
    QVERIFY(canvas && canvas->isVisible());
    QVERIFY(!frame->isVisible());
    QVERIFY(old->updatesEnabled());
    QVERIFY(fixture.click(retry()));
    QTRY_VERIFY(!old);
    if (replacement == "failure") {
        QTRY_COMPARE(failed.count(), 1);
        QTRY_VERIFY(fixture.window.idle());
        QCOMPARE(opened.count(), 1);
    } else {
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
        const auto expected = replacement == "reopen" ? first
                : replacement == "superseded"         ? last
                                                      : other;
        QCOMPARE(fixture.state().value("book").toString(),
                 QUrl::fromLocalFile(expected).toString());
        if (replacement == "reopen")
            QCOMPARE(fixture.state().value("position"), position);
        QCOMPARE(failed.count(), 0);
    }
    const auto recorded = [&] {
        library::Index index;
        index.loadDatabase(fixture.directory.path());
        return index.books.value(first).percent;
    };
    QTRY_COMPARE(recorded(), percent);
}

void DesktopTests::libraryRecentBooks()
{
    const auto recent = [](const auto &request) {
        struct Reply
        {
            bool ready = false;
            QVector<ReaderWindow::RecentBook> books;
        };
        auto reply = std::make_shared<Reply>();
        request(5, [reply](const auto &books) {
            reply->books = books;
            reply->ready = true;
        });
        if (!QTest::qWaitFor([&] { return reply->ready; }))
            QTest::qFail("Recent books did not respond", __FILE__, __LINE__);
        return reply->books;
    };
    Fixture fixture;
    QVERIFY(fixture.prepared);
    const auto first = QFileInfo(book).absoluteFilePath();
    const auto other = fixture.directory.filePath("other.epub");
    QVERIFY(QFile::copy(book, other));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(first);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    auto *reader = fixture.window.readerWindow();
    QVERIFY(reader && reader->recentBooks && reader->openRecentBook);
    QVERIFY(reader->recentBooksEnabled());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuRecentBooks"));
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(fixture.visible("recentBooksPanel"));
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(!fixture.visible("recentBooksPanel"));
    // Settings closes the typeface list, and the button returns with the menu.
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_VERIFY(fixture.visible("choices"));
    QVERIFY(!fixture.visible("readingMenuRecentBooks"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QTRY_VERIFY(fixture.visible("settingsPanel"));
    QVERIFY(!fixture.visible("choices"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    if (!fixture.visible("readingMenuSettings"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuRecentBooks"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(recent(reader->recentBooks).isEmpty());
    QVERIFY(!reader->openRecentBook(first));
    QVERIFY(!reader->openRecentBook(other));
    openPrologueBody(fixture);
    const auto position = fixture.state().value("position");
    fixture.window.openBook(other);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    reader = fixture.window.readerWindow();
    QVERIFY(reader->recentBooksEnabled());
    // A changed capacity supersedes the warmup. A second request for the same
    // width joins the pending lookup and replaces its callback.
    const auto superseded = std::make_shared<bool>(false);
    const auto stale = [superseded](const auto &) { *superseded = true; };
    reader->recentBooks(1, stale);
    reader->recentBooks(5, stale);
    const auto choices = recent(reader->recentBooks);
    QCOMPARE(choices.size(), 1);
    QCOMPARE(choices.first().key, first);
    QVERIFY(!choices.first().title.isEmpty());
    reader->cancelRecentBooks();
    QVERIFY(!reader->openRecentBook(first));
    // Reopening must deliver the same shelf before returning to the event loop.
    auto cached = std::make_shared<QVector<ReaderWindow::RecentBook>>();
    reader->recentBooks(5, [cached](const auto &books) { *cached = books; });
    QCOMPARE(cached->size(), 1);
    QCOMPARE(cached->first().key, first);
    QCOMPARE(cached->first().cover.cacheKey(), choices.first().cover.cacheKey());

    // A cancelled save must leave no destination behind.
    const auto sql = [&](const QString &statement) {
        return storage::profileTransaction(fixture.paths.directory, [&](QSqlDatabase &db) {
            return QSqlQuery(db).exec(statement);
        });
    };
    QVERIFY(sql("CREATE TRIGGER refuse_recent BEFORE UPDATE ON book_state "
                "BEGIN SELECT RAISE(ABORT,'test'); END"));
    const auto cleanup = qScopeGuard([&] { sql("DROP TRIGGER IF EXISTS refuse_recent"); });
    openPrologueBody(fixture);
    QVERIFY(fixture.turnPage(1));
    QVERIFY(fixture.state().value("position") != position);
    QVERIFY(reader->openRecentBook(first));
    QVERIFY(!reader->openRecentBook(first));
    QPushButton *stay = nullptr;
    QTRY_VERIFY((stay = reader->findChild<QPushButton *>("closeSaveReturn")) && stay->isVisible());
    QVERIFY(sql("DROP TRIGGER refuse_recent"));
    QVERIFY(fixture.click(stay));
    QTRY_VERIFY(reader->canReload());
    QCOMPARE(opened.count(), 2);
    QCOMPARE(recent(reader->recentBooks).size(), 1);
    const auto switchFromOther = reader->openRecentBook;
    const auto choicesFromOther = reader->recentBooks;
    if (!fixture.visible("readingMenuSettings"))
        QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuRecentBooks"));
    QVERIFY(fixture.press("readingMenuRecentBooks"));
    QTRY_VERIFY(fixture.visible("recentBooksPanel"));
    QTRY_VERIFY(fixture.visible("recentBook0") && fixture.widget("recentBook0")->isEnabled());
    for (const auto *name : { "recentBook1", "recentBook2", "recentBook3", "recentBook4" })
        QVERIFY(!fixture.visible(name));

    // Observe the next reader before its first paint. The book must populate the
    // drawer without a tap, and the first tap must reuse those decoded covers.
    struct Preparation
    {
        int capacity = 0;
        QVector<ReaderWindow::RecentBook> books;
    };

    auto prepared = std::make_shared<Preparation>();
    const auto observe =
            connect(&fixture.window, &desktop::Window::bookOpened, &fixture.window, [&] {
                auto *next = fixture.window.readerWindow();
                const auto request = next->recentBooks;
                next->recentBooks = [prepared, request](int count,
                                                        ReaderWindow::RecentBooksReady ready) {
                    request(count, [prepared, count, ready](const auto &books) {
                        prepared->capacity = count;
                        prepared->books = books;
                        if (ready)
                            ready(books);
                    });
                };
            });
    // Saving and releasing a reader must not expose the Library in between.
    auto *held = fixture.window.findChild<QLabel *>("desktopReloadFrame");
    auto *shelf = fixture.window.findChild<shell::StartScreen *>()->libraryCanvas();
    QVERIFY(held && shelf);
    bool exposedShelf = false;
    PaintCounter switching([&](QObject *widget, const QRegion &) {
        if (widget == shelf->viewport() && !held->isVisible())
            exposedShelf = true;
    });
    qApp->installEventFilter(&switching);
    QVERIFY(fixture.press("recentBook0"));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 3, 30000);
    qApp->removeEventFilter(&switching);
    QVERIFY(!exposedShelf);
    QVERIFY(!held->isVisible());
    disconnect(observe);
    QCOMPARE(fixture.state().value("book").toString(), QUrl::fromLocalFile(first).toString());
    QCOMPARE(fixture.state().value("position"), position);
    QVERIFY(recent(choicesFromOther).isEmpty());
    QVERIFY(!*superseded);
    QVERIFY(!switchFromOther(first));
    reader = fixture.window.readerWindow();
    QVERIFY(!fixture.visible("recentBooksPanel"));
    QVERIFY(reader->recentBooksEnabled());
    QTRY_COMPARE(prepared->books.size(), 1);
    QCOMPARE(prepared->books.first().key, other);
    const auto cover = prepared->books.first().cover.cacheKey();
    auto immediate = std::make_shared<bool>(false);
    reader->recentBooks(prepared->capacity, [immediate, cover](const auto &books) {
        *immediate = books.size() == 1 && books.first().cover.cacheKey() == cover;
    });
    QVERIFY(*immediate);
    const auto previous = recent(reader->recentBooks);
    QCOMPARE(previous.size(), 1);
    QCOMPARE(previous.first().key, other);
    QVERIFY(QFile::remove(other));
    const auto unavailable = std::make_shared<bool>(false);
    reader->recentBookUnavailable = [unavailable] { *unavailable = true; };
    QVERIFY(reader->openRecentBook(other));
    QTRY_VERIFY(*unavailable);
    QCOMPARE(fixture.window.readerWindow(), reader);
    QCOMPARE(opened.count(), 3);
    QVERIFY(recent(reader->recentBooks).isEmpty());
    QVERIFY(!reader->openRecentBook(other));
    QVERIFY(reader->canReload());
    QVERIFY(QFile::copy(book, other));
    // Restoring a missing file alone must not put it back in the drawer.
    QVERIFY(recent(reader->recentBooks).isEmpty());
    fixture.window.openBook(other);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 4, 30000);
    fixture.window.openBook(first);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 5, 30000);
    reader = fixture.window.readerWindow();
    QTRY_VERIFY(reader && reader->canReload());
    // A late first-paint lookup must not steal the drawer's reply, even
    // when the width has changed since the drawer made its request.
    auto foreground = std::make_shared<bool>(false);
    reader->recentBooks(1, [foreground](const auto &books) { *foreground = books.size() == 1; });
    reader->recentBooks(5, {});
    QTRY_VERIFY(*foreground);
    QCOMPARE(recent(reader->recentBooks).size(), 1);
    QVERIFY(sql("CREATE TRIGGER refuse_recent BEFORE UPDATE ON book_state "
                "BEGIN SELECT RAISE(ABORT,'test'); END"));
    QVERIFY(fixture.turnPage(1));
    QVERIFY(reader->openRecentBook(other));
    QPushButton *retry = nullptr;
    QTRY_VERIFY((retry = reader->findChild<QPushButton *>("closeSaveRetry")) && retry->isVisible());
    QVERIFY(QFile::remove(other));
    QVERIFY(sql("DROP TRIGGER refuse_recent"));
    QVERIFY(fixture.click(retry));
    QTRY_VERIFY(fixture.window.idle());
    QCOMPARE(opened.count(), 5);
}

// Retry the same update setting without leaving the dialog after storage recovers.
void DesktopTests::libraryUpdateRetry()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start && start->libraryShown());
    auto *view = start->library();
    const auto path = fixture.paths.preferences();
    QTRY_VERIFY(view->isVisible() && view->width() > 600);
    const auto &preference = view->updatePreference;
    preference.setAutomatic(true);
    preference.write(UpdateChannel::Beta);
    QVERIFY(storage::drainWriterThread());
    const auto saved = [&] { return storage::readPreferences(path).object; };
    QVERIFY(saved().value("automatic_update_checks").toBool());
    QCOMPARE(saved().value("update_channel").toString(), QString("beta"));
    const auto select = [start](const char *name, bool checked = false) {
        auto *button = start->library()->findChild<QAbstractButton *>(name);
        QTRY_VERIFY2(button && button->isVisible(), name);
        if (checked)
            QVERIFY2(button->isChecked(), name);
        button->click();
    };
    const auto update = [&] {
        select("libraryMore");
        select("libraryMoreSettings");
        select("settingsAbout");
        select("manageUpdates");
    };
    for (const bool automatic : { true, false }) {
        update();
        const auto choose = [&] {
            select(automatic ? "automaticUpdateChecks" : "updateChannels");
            select(automatic ? "automaticUpdatesOff" : "updateNightly");
        };
        BlockedFile block(path);
        QVERIFY(block.active());
        choose();
        QTRY_VERIFY(view->findChild<QPushButton *>("libraryNoticeOk"));
        QVERIFY(block.restore());
        QCOMPARE(preference.automatic(), automatic);
        QCOMPARE(preference.read(), UpdateChannel::Beta);
        select("libraryNoticeOk");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        choose();
        QVERIFY(storage::drainWriterThread());
        QVERIFY(!saved().value("automatic_update_checks").toBool(true));
        QCOMPARE(saved().value("update_channel").toString(),
                 automatic ? QString("beta") : QString("nightly"));
        select("closeUpdateSettings");
        QVERIFY(start->dismissModal());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    // A successful retry supersedes an earlier failure before either callback runs.
    {
        BlockedFile block(path);
        QVERIFY(block.active());
        preference.setAutomatic(true);
        QVERIFY(storage::drainWriterThread());
        QVERIFY(block.restore());
        preference.setAutomatic(false);
        QVERIFY(storage::drainWriterThread());
        QCoreApplication::sendPostedEvents(start);
        QVERIFY(!preference.automatic());
        QVERIFY(!view->findChild<QPushButton *>("libraryNoticeOk"));
    }
    // A run of failures must restore the last saved value, not an earlier draft.
    BlockedFile block(path);
    QVERIFY(block.active());
    preference.write(UpdateChannel::Beta);
    preference.write(UpdateChannel::Nightly);
    preference.write(UpdateChannel::Beta);
    QVERIFY(storage::drainWriterThread());
    QVERIFY(block.restore());
    QTRY_VERIFY(view->findChild<QPushButton *>("libraryNoticeOk"));
    QCOMPARE(preference.read(), UpdateChannel::Nightly);
    select("libraryNoticeOk");
    QTRY_VERIFY(!view->findChild<QWidget *>("libraryNoticeOk"));

    // Both About screens must pick up changes made in the other one.
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuSettings"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsAbout"));
    QVERIFY(revealSettingsOption(fixture, "manageUpdates"));
    QVERIFY(fixture.press("manageUpdates"));
    QTRY_VERIFY(fixture.visible("updateChannels"));
    QVERIFY(fixture.press("updateChannels"));
    QTRY_VERIFY(fixture.visible("updateNightly"));
    QVERIFY(fixture.widget("updateNightly")->property("checked").toBool());
    QVERIFY(fixture.press("updateBeta"));
    QTRY_VERIFY(fixture.visible("automaticUpdateChecks"));
    QVERIFY(fixture.press("automaticUpdateChecks"));
    QTRY_VERIFY(fixture.visible("automaticUpdatesOff"));
    QVERIFY(fixture.widget("automaticUpdatesOff")->property("checked").toBool());
    QVERIFY(fixture.press("automaticUpdatesDaily"));
    QTRY_VERIFY(fixture.visible("closeUpdateSettings"));
    QVERIFY(fixture.press("closeUpdateSettings"));
    QTRY_VERIFY(!fixture.visible("updateSettings"));
    QVERIFY(fixture.press("settingsClose"));
    QTRY_VERIFY(fixture.readingReady());
    QTRY_COMPARE(saved().value("update_channel").toString(), QString("beta"));
    QTRY_VERIFY(saved().value("automatic_update_checks").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuReturn"));
    QVERIFY(fixture.press("readingMenuReturn"));
    QTRY_VERIFY(fixture.window.idle() && start->libraryShown());
    update();
    select("updateChannels");
    select("updateBeta", true);
    select("automaticUpdateChecks");
    select("automaticUpdatesDaily", true);
    select("closeUpdateSettings");
    QVERIFY(start->dismissModal());
}

// A second close must neither read the book again nor update the Library twice.
void DesktopTests::libraryProgressOnClose()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    storage::Paths paths{ directory.path() };
    const auto key = directory.filePath("shelf.epub");
    const auto cached = directory.filePath("cached.epub");
    QVERIFY(QFile::copy(book, key));
    QString openedKey = key;
    QStringList lookups;
    int changes = 0;
    ReaderLifecycleController controller(paths, fixtureFonts(), fixturePlaceholder(),
                                         desktop::readerHostServices,
                                         [](Qt::ScreenOrientation) { });
    controller.setIdentity([&](const QString &path) {
        lookups.append(path);
        return "content-id:" + path;
    });
    library::Store store(paths.directory, std::make_shared<library::LocalSource>());
    QVERIFY(store.addBook(key));
    store.changed = [&](library::Store::Change change) {
        QCOMPARE(change, library::Store::Change::Books);
        ++changes;
        QVERIFY(openedKey.isEmpty());
    };

    const auto identity = "content-id:" + cached;
    QVERIFY(storage::writeBookState(
            paths, identity,
            { { "book", identity }, { "percent", 73 }, { "finished_position", "end" } }));
    shell::recordLibraryProgress(controller, store, openedKey, cached);
    QCOMPARE(lookups, QStringList{ cached });
    QCOMPARE(changes, 1);
    QCOMPARE(store.index().books.value(key).percent, 73);
    QVERIFY(store.index().books.value(key).finished);
    shell::recordLibraryProgress(controller, store, openedKey, cached);
    QCOMPARE(lookups.size(), 1);
    QCOMPARE(changes, 1);

    // Local files use the Library key as the path, still with the host's identity.
    openedKey = key;
    const auto local = "content-id:" + key;
    QVERIFY(storage::writeBookState(paths, local, { { "book", local }, { "percent", 12 } }));
    shell::recordLibraryProgress(controller, store, openedKey);
    QCOMPARE(lookups.last(), key);
    QCOMPARE(changes, 2);
    QCOMPARE(store.index().books.value(key).percent, 12);
    QVERIFY(!store.index().books.value(key).finished);

    // A cached book with a newer record format cannot open or report progress.
    store.changed = {};
    store.setProgress(key, 63, false);
    QVERIFY(QFile::copy(book, cached));
    QVERIFY(storage::profileTransaction(paths.directory, [](QSqlDatabase &db) {
        return QSqlQuery(db).exec("UPDATE book_state SET format=2");
    }));
    QSignalSpy failed(&controller, &ReaderLifecycleController::failed);
    controller.open(cached, QSize(600, 800), key);
    QTRY_VERIFY(controller.idle());
    QCOMPARE(failed.count(), 1);
    QCOMPARE(storage::readBookState(paths, identity).status, storage::ReadStatus::Unsupported);
    openedKey = key;
    shell::recordLibraryProgress(controller, store, openedKey, cached);
    QVERIFY(openedKey.isEmpty());
    QCOMPARE(store.index().books.value(key).percent, 63);
}

// Measure synchronous Store notifications separately from paints and the scan timer.
void DesktopTests::libraryScanWork()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    library::Index seed;
    QVERIFY(seed.loadDatabase(directory.path()));
    const auto incoming = directory.filePath("incoming");
    seed.addFolder({ incoming, "Incoming" });
    QVERIFY(writeBook(incoming, "0.epub", test::epub({ { "book.xhtml", "<p>Page</p>" } })));
    for (int i = 1; i < 64; ++i)
        QVERIFY(QFile::copy(incoming + "/0.epub", incoming + QString("/%1.epub").arg(i)));
    // Unavailable folders keep their cached books. Every folder has one hidden book.
    for (int i = 0; i < 16; ++i) {
        const auto folder = directory.filePath(QString("offline-%1").arg(i));
        seed.addFolder({ folder, QString::number(i) });
        for (int j = 0; j < 128; ++j) {
            library::Book entry;
            entry.folder = folder;
            entry.key = folder + '/' + QString::number(j);
            entry.title = "Book " + QString::number(j);
            entry.hidden = j == 0;
            entry.added = i * 128 + j;
            seed.books.insert(entry.key, entry);
        }
    }
    QVERIFY(seed.saveDatabase(directory.path()));
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    shell::StartScreen start(desktop::readerHostServices().display.presentation, store);
    start.resize(1072, 1448);
    start.show();
    auto *view = start.library();
    QTRY_VERIFY(view->isVisible());
    auto *counter = view->findChild<QLabel *>("libraryPage");
    QVERIFY(counter && counter->isVisible());
    const auto initial = counter->text();
    view->pageButton(1);
    QVERIFY(counter->text() != initial);

    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    initializeDiagnostics(logs.path(), false);
    pauseDiagnostics(false);
    const bool writes = setDiagnosticFileWrites(false);
    int layouts = 0;
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event") == "operation-start"
            && event.value("operation") == "library-list-layout")
            ++layouts;
    });
    const auto stop = qScopeGuard([writes] {
        setDiagnosticObserver({});
        setDiagnosticFileWrites(writes);
        pauseDiagnostics(true);
    });
    QElapsedTimer elapsed;
    elapsed.start();
    view->findChild<QPushButton *>("libraryViewGrid")->click();
    qInfo("Library settings: layouts=%d us=%lld", layouts,
          static_cast<long long>(elapsed.nsecsElapsed() / 1000));
    QCOMPARE(layouts, 1);
    QCOMPARE(counter->text(), initial);

    view->findChild<QPushButton *>("libraryMore")->click();
    view->findChild<QPushButton *>("libraryMoreFolders")->click();
    const auto count = [view](int i) {
        auto *row = dynamic_cast<ui::ListRow *>(
                view->findChild<QWidget *>(QString("libraryFolder%1").arg(i)));
        return row && row->accessoryValue().caption()
                ? row->accessoryValue().caption()->text.toInt()
                : -1;
    };
    QCOMPARE(count(0), 0);
    QCOMPARE(count(1), 127);
    const auto update = store.changed;
    int scanLayouts = 0;
    qint64 nanoseconds = 0;
    store.changed = [&](library::Store::Change change) {
        const auto before = count(0);
        layouts = 0;
        elapsed.restart();
        update(change);
        nanoseconds += elapsed.nsecsElapsed();
        scanLayouts += layouts;
        if (store.scanning())
            QCOMPARE(count(0), before);
    };
    store.scan();
    QTRY_VERIFY_WITH_TIMEOUT(!store.scanning(), 10000);
    store.changed = update;
    qInfo("Library scan: books=%d accepted=%d folders=%d layouts=%d us=%lld",
          int(seed.books.size()), store.found(), int(seed.folders.size()), scanLayouts,
          static_cast<long long>(nanoseconds / 1000));
    QCOMPARE(store.found(), 64);
    QCOMPARE(count(0), 64);
    QCOMPARE(count(1), 127);
    store.scan();
    store.removeFolder(incoming);
    QCOMPARE(count(0), 127);
    QTRY_VERIFY_WITH_TIMEOUT(!store.scanning(), 10000);
    QCOMPARE(store.index().visibleCount(), 16 * 127);
    QCOMPARE(scanLayouts, 1);
}

// Checks a first start without an index: no intro screen or root Back, the single-book picker and a first-folder scan.
void DesktopTests::libraryOnboarding()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    library::Store store(directory.path(), std::make_shared<library::LocalSource>());
    const auto path = storage::Paths{ directory.path() }.preferences();
    QVERIFY(storage::writePreferences(path, { { "disable_words", true } }));
    qreal scale = 1;
    shell::StartScreen start(desktop::readerHostServices().display.presentation, store,
                             [&] { return scale; });
    start.resize(640, 800);
    start.show();
    QVERIFY(start.libraryShown());
    QVERIFY(!start.dismissModal());
    auto *view = start.library();
    QVERIFY(!view->findChild<QPushButton *>("libraryBack"));
    QVERIFY(!view->findChild<QWidget *>("librarySort")->isVisible());
    QVERIFY(!view->findChild<QPushButton *>("libraryViewGrid")->isVisible());
    QVERIFY(!view->findChild<QPushButton *>("libraryLeave"));
    QSignalSpy open(&start, &shell::StartScreen::libraryOpenRequested);
    view->findChild<QPushButton *>("libraryOpenBook")->click();
    QTRY_COMPARE(open.count(), 1);
    QVERIFY(start.libraryShown());
    QVERIFY(QDir().mkpath(directory.path() + "/books"));
    QVERIFY(QFile::copy(book, directory.path() + "/books/first.epub"));
    connect(&start, &shell::StartScreen::addFolderRequested, &start,
            [&] { store.addFolder({ directory.path() + "/books", "Books" }); });
    view->findChild<QPushButton *>("libraryChooseFolder")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!store.index().folders.isEmpty() && !store.scanning(), 10000);
    QCOMPARE(store.index().visibleCount(), 1);
    QVERIFY(!view->findChild<QWidget *>("libraryEmpty")->isVisible());
    QVERIFY(view->findChild<QPushButton *>("librarySort")->isVisible());
    QVERIFY(start.libraryShown());

    // The Library uses its profile until the host supplies settings on return from the reader.
    view->findChild<QPushButton *>("libraryMore")->click();
    QVERIFY(!view->findChild<QPushButton *>("libraryMoreWords"));
    QVERIFY(start.dismissModal());
    SavedWords words(directory.path());
    SavedWord word;
    word.book = word.word = "example";
    word.context = "An example sentence.";
    word.definition = "<p><b>Bold</b>, <i>italic</i>, <b><i>both</i></b>.</p>";
    bool saved = false;
    words.record(word, [&](bool ok) { saved = ok; });
    QTRY_VERIFY(saved);
    const QJsonObject current{ { "default_font_face", "NV Ancizar Serif" },
                               { "dictionary_font_face", "Amaron" } };
    start.applyLibraryTheme(current, engineFontInputs(*assets, {}, {}));
    // Use the private renderer's selected font bytes, not just the QFont family name.
    for (const auto &entry : { qMakePair(QString("Libron"), QString("Libron")),
                               qMakePair(QString("NV Ancizar Serif"), QString("NV_Ancizar_Serif")),
                               qMakePair(QString("Amaron"), QString("Amaron")) }) {
        for (const auto *style : { "Regular", "Bold", "Italic", "BoldItalic" }) {
            const QString variant = QString::fromLatin1(style);
            QFont font(entry.first);
            font.setBold(variant.contains("Bold"));
            font.setItalic(variant.contains("Italic"));
            const auto face =
                    assets->file("fonts/ebook-core/" + entry.second + '-' + variant + ".ttf");
            // The same file under a name of its own must draw the same letters.
            const auto name = entry.first + ' ' + variant + " file";
            QVERIFY2(ui::registerPrivateInterfaceFont(face, name), qPrintable(face));
            QFont reference(name);
            const auto drawn = ui::renderPrivateText("Reading", font).image;
            QVERIFY(!drawn.isNull());
            QVERIFY2(drawn == ui::renderPrivateText("Reading", reference).image, qPrintable(face));
        }
    }
    scale = 1.25;
    start.applyTextSize();
    view = start.library();
    view->findChild<QPushButton *>("libraryMore")->click();
    auto *openWords = view->findChild<QPushButton *>("libraryMoreWords");
    QVERIFY(openWords && openWords->isVisible());
    // An unreadable word list must not look like a load that never finishes.
    const auto sql = [&](const QString &statement) {
        return storage::profileTransaction(
                directory.path(), [&](QSqlDatabase &db) { return QSqlQuery(db).exec(statement); });
    };
    QVERIFY(sql("ALTER TABLE saved_words RENAME TO unavailable_words"));
    openWords->click();
    auto *message = view->findChild<QLabel *>("wordListEmpty");
    QVERIFY(message);
    QTRY_COMPARE(message->text(), strings::get("words.update_failed"));
    QVERIFY(message->isVisible());
    QVERIFY(sql("ALTER TABLE unavailable_words RENAME TO saved_words"));
    QVERIFY(start.dismissModal());
    view->findChild<QPushButton *>("libraryMore")->click();
    openWords = view->findChild<QPushButton *>("libraryMoreWords");
    QVERIFY(openWords && openWords->isVisible());
    openWords->click();
    auto *layout = view->findChild<QPushButton *>("myWordsLayout");
    QVERIFY(layout && layout->isVisible());
    QCOMPARE(layout->accessibleName(), strings::get("words.show_list"));
    QTRY_VERIFY(view->findChild<QWidget *>("myLargeWord0"));
    auto *largeWord = static_cast<ui::ListRow *>(view->findChild<QWidget *>("myLargeWord0"));
    QVERIFY(largeWord->isVisible());
    QCOMPARE(largeWord->titleLabel()->font().family(), QString("NV Ancizar Serif"));
    QCOMPARE(largeWord->accessibleName(), word.word);
    largeWord->setFocus(Qt::TabFocusReason);
    QTRY_VERIFY(largeWord->hasFocus());
    for (int step = 0; step < 32 && !layout->hasFocus(); ++step) {
        auto *focused = view->focusWidget();
        QVERIFY(focused && focused->hasFocus());
        QTest::keyClick(focused, Qt::Key_Tab, Qt::ShiftModifier);
    }
    QVERIFY(layout->hasFocus());
    QTest::keyClick(layout, Qt::Key_Space);
    QCOMPARE(layout->accessibleName(), strings::get("words.show_grid"));
    QTest::keyClick(layout, Qt::Key_Space);
    QCOMPARE(layout->accessibleName(), strings::get("words.show_list"));

    largeWord->setFocus(Qt::TabFocusReason);
    QVERIFY(largeWord->hasFocus());
    QTest::keyClick(largeWord, Qt::Key_Space);
    QTRY_VERIFY(view->findChild<QWidget *>("wordPage")->isVisible());
    auto *definition =
            dynamic_cast<ui::PagedText *>(view->findChild<QWidget *>("wordPageDefinition"));
    QVERIFY(definition && definition->isVisible());
    QCOMPARE(definition->textFont().family(), QString("Amaron"));
    // My Words and the open word fill the Library after a rotation or a resize.
    const auto windowSize = start.size();
    start.resize(windowSize.width() - 100, windowSize.height() - 150);
    QCoreApplication::processEvents();
    QCOMPARE(view->findChild<QWidget *>("myWords")->geometry(), view->rect());
    QCOMPARE(view->findChild<QWidget *>("wordPage")->geometry(), view->rect());
    start.resize(windowSize);
    QCoreApplication::processEvents();
    auto *remove = view->findChild<QPushButton *>("wordPageRemove");
    auto *back = view->findChild<QPushButton *>("wordPageBack");
    QVERIFY(remove && remove->isVisible() && back && back->hasFocus());
    QTest::keyClick(back, Qt::Key_Tab);
    QVERIFY(remove->hasFocus());
    QTest::keyClick(remove, Qt::Key_Space);
    auto *cancel = view->findChild<QPushButton *>("keepWord");
    auto *confirm = view->findChild<QPushButton *>("confirmRemoveWord");
    QVERIFY(cancel && cancel->hasFocus() && confirm);
    QTest::keyClick(cancel, Qt::Key_Tab);
    QVERIFY(confirm->hasFocus());
    QTest::keyClick(confirm, Qt::Key_Tab);
    QVERIFY(cancel->hasFocus());
    QTest::keyClick(cancel, Qt::Key_Space);
    QTRY_VERIFY(!view->findChild<QWidget *>("removeWord"));
    QVERIFY(remove->hasFocus());
    QTest::keyClick(remove, Qt::Key_Tab);
    QVERIFY(back->hasFocus());
    // The question closes with the page it covers.
    QTest::keyClick(remove, Qt::Key_Space);
    QVERIFY(view->findChild<QWidget *>("removeWord"));
    auto *wordPage = view->findChild<QWidget *>("wordPage");
    wordPage->hide();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    largeWord->setFocus(Qt::TabFocusReason);
    QTest::keyClick(largeWord, Qt::Key_Space);
    QTRY_VERIFY(wordPage->isVisible());
    QVERIFY2(!view->findChild<QWidget *>("removeWord"), "The old question returned with the page");
    remove->setFocus(Qt::TabFocusReason);
    QTest::keyClick(back, Qt::Key_Space);
    QVERIFY(largeWord->hasFocus());
    layout->click();
    QCOMPARE(layout->accessibleName(), strings::get("words.show_grid"));
    QTRY_VERIFY(view->findChild<QWidget *>("myWord0"));
    auto *row = static_cast<ui::ListRow *>(view->findChild<QWidget *>("myWord0"));
    QCOMPARE(row->detailLabel()->font().family(), QString("NV Ancizar Serif"));
    QCOMPARE(row->captionLabel()->font().family(), QString("Amaron"));
    QVERIFY(row->isVisible() && !largeWord->isVisible());

    layout->click();
    largeWord->setFocus(Qt::TabFocusReason);
    QTest::keyClick(largeWord, Qt::Key_Space);
    QTRY_VERIFY(back->hasFocus());
    QTest::keyClick(back, Qt::Key_Tab);
    QTest::keyClick(remove, Qt::Key_Space);
    cancel = view->findChild<QPushButton *>("keepWord");
    confirm = view->findChild<QPushButton *>("confirmRemoveWord");
    QVERIFY(cancel && cancel->hasFocus() && confirm);
    QTest::keyClick(cancel, Qt::Key_Tab);
    QVERIFY(confirm->hasFocus());
    QTest::keyClick(confirm, Qt::Key_Space);
    QTRY_VERIFY(!largeWord->isVisible());
    scale = 1;
    start.applyTextSize();
}

// Checks that opening a book adds it to the Library once, keeps its cover and returns to the Library on close.
void DesktopTests::library()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    const auto libraryBooks = [&fixture] {
        library::Index index;
        index.loadDatabase(fixture.directory.path());
        return index.books;
    };
    QVERIFY(start->libraryShown());
    QTRY_COMPARE(start->library()->size(), QSize(1072, 1448));
    QVERIFY(start->library()->findChild<QWidget *>("libraryEmpty")->isVisible());
    // Menu, Finder and dropped paths use this same entry point.
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    QVERIFY(start->libraryShown());
    QTRY_VERIFY_WITH_TIMEOUT(libraryBooks().size() == 1, 5000);
    QVERIFY(libraryBooks().first().opened > 0);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 30000);
    fixture.window.readerWindow()->close();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window.idle(), 30000);
    QCOMPARE(libraryBooks().size(), 1);
    // Its cover is saved and the cover grid draws it. The library itself and
    // the drawing for a missing cover are gray; the fixture's cover is tan.
    const auto cover = libraryBooks().first().cover;
    QVERIFY(!cover.isEmpty());
    QVERIFY(!QImage(fixture.directory.path() + "/library-covers/" + cover).isNull());
    const auto pages = start->library()
                               ->findChild<QWidget *>("libraryPages")
                               ->grab()
                               .toImage()
                               .convertToFormat(QImage::Format_RGB32);
    int colored = 0;
    for (int y = 0; y < pages.height(); y += 4)
        for (int x = 0; x < pages.width(); x += 4) {
            const QRgb pixel = pages.pixel(x, y);
            colored += qAbs(qRed(pixel) - qBlue(pixel)) > 12;
        }
    QVERIFY2(colored > 200, "The cover grid did not draw the book's cover");

    // Library is the root, not a page above an intro screen.
    QVERIFY(!start->dismissModal());
    QVERIFY(start->libraryShown());
}

// Checks that a new book inherits text settings, and that marking a book unread resets it but keeps its marks.
void DesktopTests::libraryTextInheritance()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto original = fixture.state();
    openPrologueBody(fixture);
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("navigationText"));
    QVERIFY(fixture.press("appearanceFont"));
    QTRY_VERIFY(fixture.visible("fontChoice0"));
    QVERIFY(fixture.press("fontChoice0"));
    QVERIFY(fixture.press("fontClose"));
    QTRY_VERIFY(fixture.state().value("preview_ready").toBool()
                && !fixture.state().value("preview_busy").toBool());
    QVERIFY(fixture.press("appearanceLarger"));
    QTRY_VERIFY(fixture.state().value("preview_ready").toBool()
                && !fixture.state().value("preview_busy").toBool());
    QVERIFY(fixture.press("appearanceLooser"));
    QTRY_VERIFY(!fixture.state().value("preview_busy").toBool());
    QVERIFY(fixture.press("alignJustify"));
    QTRY_VERIFY(!fixture.state().value("preview_busy").toBool());
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(!fixture.visible("readingMenuPanel") && !fixture.state().value("busy").toBool());
    const auto first = fixture.state();
    QVERIFY(first.value("font_pixels").toInt() > original.value("font_pixels").toInt());
    const auto other = fixture.directory.path() + "/unopened-book.epub";
    QVERIFY(copyAsOtherBook(book, other));
    fixture.window.openBook(other);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto inherited = fixture.state();
    for (const auto *key : { "font_face", "font_pixels", "line_spacing", "text_alignment" })
        QCOMPARE(inherited.value(key), first.value(key));
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());

    // A previously read book has both a position and a distinct override.
    const auto identity = first.value("book").toString();
    auto saved = storage::readBookState(fixture.paths, identity).object;
    QVERIFY(!saved.value("position").toString().isEmpty());
    saved["font_pixels"] = first.value("font_pixels").toInt() + 12;
    QVERIFY(storage::writeBookState(fixture.paths, identity, saved));
    const auto fingerprint = saved.value("fingerprint").toString().toLatin1();
    BookmarkStore bookmarks(fixture.paths.annotations(), identity, fingerprint, "Reader fixture",
                            fixture.paths.database());
    bookmarks.setBookmarks({ { saved.value("position").toString(), "Prologue", "Saved bookmark",
                               QDateTime::currentDateTimeUtc() } });
    QVERIFY(bookmarks.save());
    HighlightStore highlights(fixture.paths.annotations(), identity, fingerprint, "Reader fixture",
                              fixture.paths.database());
    highlights.setHighlights({ { "kept-highlight", original.value("position").toString(),
                                 saved.value("position").toString(), "Saved highlight", "Prologue",
                                 QDateTime::currentDateTimeUtc() } });
    QVERIFY(highlights.save());
    const auto preferences = storage::readJson(fixture.paths.preferences());
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start && start->libraryShown());
    start->library()->markBook(book, library::Book::Mark::Unread);
    QCOMPARE(storage::readBookState(fixture.paths, identity).object,
             QJsonObject({ { "book", identity } }));
    QCOMPARE(storage::readJson(fixture.paths.preferences()), preferences);
    QVERIFY(bookmarks.load() && bookmarks.bookmarks().size() == 1);
    QVERIFY(highlights.load() && highlights.highlights().size() == 1);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 3);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    const auto restarted = fixture.state();
    QCOMPARE(restarted.value("page").toInt(), 0);
    for (const auto *key : { "font_face", "font_pixels", "line_spacing", "text_alignment" })
        QCOMPARE(restarted.value(key), first.value(key));
    // A second preset can have the same typography. Keep the name chosen
    // for new books when the first book is opened again.
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    auto prefs = storage::readJson(fixture.paths.preferences());
    auto presets = textpresets::examples();
    auto duplicate = presets.first();
    duplicate.id = "preset-duplicate";
    duplicate.name = "Same text";
    duplicate.example = false;
    presets.prepend(duplicate);
    textpresets::store(prefs, presets);
    prefs[textpresets::newBookKey] = "kobalt";
    QVERIFY(storage::writeJson(fixture.paths.preferences(), prefs));
    const auto fresh = fixture.directory.path() + "/preset-book.epub";
    QVERIFY(copyAsOtherBook(book, fresh));
    for (const int opening : { 4, 5 }) {
        fixture.window.openBook(fresh);
        QTRY_COMPARE(opened.count(), opening);
        QTRY_VERIFY(!fixture.state().value("busy").toBool());
        QVERIFY(fixture.press("readingPage"));
        QVERIFY(fixture.press("navigationText"));
        QTRY_VERIFY(fixture.visible("textPresetToggle"));
        QCOMPARE(fixture.widget("textPresetToggle")->accessibleDescription(),
                 strings::get("text_presets.example_kobalt"));
        fixture.window.readerWindow()->close();
        QTRY_VERIFY(fixture.window.idle());
        // Once saved, the book keeps its own preset if the default changes.
        prefs = storage::readJson(fixture.paths.preferences());
        prefs[textpresets::newBookKey] = duplicate.id;
        QVERIFY(storage::writeJson(fixture.paths.preferences(), prefs));
    }
}

void DesktopTests::libraryGridRows()
{
    // 37 books. Medium covers make 4 by 3 on both previews, four pages.
    // On the 7-inch, Small makes 5 by 4 (two pages) and Large 3 by 2 (seven).
    Fixture fixture(false, false, true, true);
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    auto *picker = fixture.window.findChild<QComboBox *>("desktopScreenPicker");
    QVERIFY(start && picker);
    start->showLibrary();
    auto *view = start->library();
    auto *canvas = start->libraryCanvas();
    auto *counter = view->findChild<QLabel *>("libraryPage");
    QVERIFY(counter);
    const auto pages = [](int count) {
        return strings::get("navigation.page_count").arg(1).arg(count);
    };
    for (const int preset : { 1, 2 }) {
        picker->setCurrentIndex(preset);
        QTRY_VERIFY(view->isVisible() && view->size() == canvas->sceneRect().size().toSize()
                    && view->width() == (preset == 1 ? 1072 : 1264));
        QTRY_COMPARE(counter->text(), pages(4));
    }
    const auto chooseCover = [view](const char *name) {
        view->findChild<QPushButton *>("librarySort")->click();
        auto *choice = view->findChild<QAbstractButton *>(name);
        QVERIFY(choice && choice->isVisible());
        choice->click();
    };
    chooseCover("libraryCoverSmall");
    QTRY_COMPARE(counter->text(), pages(2));
    chooseCover("libraryCoverLarge");
    QTRY_COMPARE(counter->text(), pages(7));
}

// At every interface text size, up to 125%, the scan caption fits
// beside the progress squares at the six-inch width. Where it does not
// fit, it hides them and shows in full.
void DesktopTests::libraryScanningCaption()
{
    Fixture fixture(false, false, true, true);
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    auto *textSize = fixture.window.findChild<QComboBox *>("desktopTextSizePicker");
    QVERIFY(start && textSize);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(1);
    for (const int percent : { 125, 100 }) {
        textSize->setCurrentIndex(textSize->findData(percent));
        start->showLibrary();
        auto *view = start->library();
        auto *canvas = start->libraryCanvas();
        QTRY_VERIFY(view->isVisible() && view->size() == canvas->sceneRect().size().toSize()
                    && view->width() == 1072);
        view->setScanning(true, 17);
        auto *progress = dynamic_cast<ui::LoadingIndicator *>(
                view->findChild<QWidget *>("libraryScanProgress"));
        auto *sort = view->findChild<QPushButton *>("librarySort");
        QVERIFY(progress && sort);
        QTRY_VERIFY(progress->isRunning());
        QVERIFY(progress->isVisible());
        QVERIFY(sort->isVisible());
        if (percent == 100) {
            view->setScanning(false, 17);
            continue;
        }
        // A view just wide enough for the caption leaves no room for
        // the squares.
        const auto caption = strings::get("library.scanning").arg(17).toUpper();
        const int full = ui::interfaceTextWidth(caption, ui::captionFont());
        const int inset = ui::metrics::chrome::inset;
        const int wide = view->width();
        view->resize(view->width() - sort->width() + full + 2 * inset + ui::px(12), view->height());
        QVERIFY(sort->width() < wide);
        QVERIFY(!progress->isVisible());
        // The caption's ink starts at the inset and spans its full width.
        const auto image = sort->grab().toImage().convertToFormat(QImage::Format_RGB32);
        // The sort button is disabled while scanning, but the caption is
        // a heading and keeps the theme's ink. Ink is any pixel nearer to
        // that color than to the paper.
        const auto &colors = ui::themeColors(sort);
        const int label = qGray(colors.ink.rgb());
        const int edge = (label + qGray(colors.paper.rgb())) / 2;
        int first = -1, last = -1, darkest = 255;
        for (int x = 0; x < image.width(); ++x)
            for (int y = 0; y < image.height(); ++y) {
                const int gray = qGray(image.pixel(x, y));
                darkest = std::min(darkest, gray);
                if (gray < edge) {
                    if (first < 0)
                        first = x;
                    last = x;
                }
            }
        QVERIFY2(std::abs(darkest - label) <= 8, "the scanning caption must use the theme's ink");
        QVERIFY2(first >= inset - ui::px(4) && first <= inset + ui::px(8),
                 "the caption must start at the inset, without progress squares");
        QVERIFY2(last - first + 1 >= full - ui::px(8), "the scan caption was elided");
        view->setScanning(false, 17);
        view->resize(wide, view->height());
    }
}

void DesktopTests::libraryHold()
{
    // Holding a book opens its menu in every view, through the canvas as
    // the Mac app delivers the press.
    Fixture fixture(false, false, true, true);
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    start->showLibrary();
    auto *view = start->library();
    auto *canvas = start->libraryCanvas();
    QTRY_VERIFY(view->isVisible()
                && view->geometry().bottomRight() + QPoint(1, 1)
                        == canvas->sceneRect().bottomRight().toPoint()
                && view->width() > 600);
    auto *pages = view->findChild<QWidget *>("libraryPages");
    QVERIFY(pages);
    for (const char *mode : { "libraryViewGrid", "libraryViewList", "libraryViewHome" }) {
        view->findChild<QPushButton *>(mode)->click();
        // The first book: the top left of the pages, inside its cover or row.
        const QPoint inPages(pages->width() / 8, pages->height() / 8);
        const QPoint point = canvas->mapFromScene(QPointF(pages->mapTo(view, inPages)));
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        // A resting finger drifts a few points; the hold must survive that.
        const QPoint drift = point + QPoint(4, 3);
        QMouseEvent move(QEvent::MouseMove, drift, canvas->viewport()->mapToGlobal(drift),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas->viewport(), &move);
        QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QWidget *>("libraryBookMenu"), 2000);
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, drift);
        QVERIFY(view->dismiss());
        QTRY_VERIFY(!view->findChild<QWidget *>("libraryBookMenu"));
    }
    // Switching views closes the sort choices.
    view->findChild<QPushButton *>("libraryViewGrid")->click();
    view->findChild<QPushButton *>("librarySort")->click();
    auto *sheet = view->findChild<QWidget *>("librarySortSheet");
    QVERIFY(sheet && sheet->isVisible());
    view->findChild<QPushButton *>("libraryViewList")->click();
    QVERIFY(!sheet->isVisible());
}

void DesktopTests::settingsKeepIndependentMargins()
{
    Fixture fixture(false);
    QVERIFY(fixture.prepared);
    const auto path = fixture.paths.preferences();
    QVERIFY(storage::writeJson(path, { { "schema", 1 } }));
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 30000);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    auto *page = static_cast<ReadingPage *>(fixture.widget("readingPage"));
    QVERIFY(page);
    QVERIFY(fixture.click(page, page->bookmarkCorner().center()));
    QTRY_COMPARE(fixture.state().value("bookmark_count").toInt(), 1);
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("readingMenuBookmarks"));
    QVERIFY(fixture.press("readingMenuBookmarks"));
    QVERIFY(fixture.press("marksSort"));

    // The reader opened without saved margins. Another writer sets one first.
    const QJsonObject independent{ { "margin_pixels", 73 }, { "extra", 7 } };
    const QJsonObject edit{ { appearance::pageMarginsKey, independent } };
    QVERIFY(storage::updatePreferences(path, {}, edit));
    QVERIFY(fixture.press("marksSort_newest"));
    QTRY_COMPARE(storage::readJson(path).value("marks_sort").toString(), QString("newest"));
    const auto margins = storage::readJson(path).value(appearance::pageMarginsKey).toObject();
    QCOMPARE(margins.value("margin_pixels").toInt(), 73);
    QCOMPARE(margins.value("extra").toInt(), 7);
}

void DesktopTests::settingsKeepPendingLibrarySort()
{
    Fixture fixture(false, false, true);
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start);
    start->showLibrary();
    auto *view = start->library();
    auto submit = view->settingsChanged;
    library::Settings pending;
    bool chosen = false;
    // Let the Reader load the old settings before the Library saves its choice.
    view->settingsChanged = [&](const library::Settings &settings) {
        pending = settings;
        chosen = true;
    };
    auto *sort = view->findChild<QPushButton *>("librarySort");
    QVERIFY(sort && sort->isVisible());
    sort->click();
    auto *author = view->findChild<QAbstractButton *>("librarySortAuthor");
    QVERIFY(author && author->isVisible());
    author->click();
    QVERIFY(chosen && pending.sort == library::Sort::Author);
    view->settingsChanged = submit;

    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 1);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    submit(pending);
    const auto savedSort = [&] {
        return storage::readJson(fixture.paths.preferences())
                .value("library")
                .toObject()
                .value("sort")
                .toString();
    };
    QTRY_COMPARE(savedSort(), QString("author"));
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(revealSettingsOption(fixture, "settingsDarkMode"));

    // Delay an independent edit until the reader has queued its change.
    // The new Library field is absent from both snapshots held by the reader.
    QSemaphore entered, release;
    storage::RecordWriter other;
    auto unblock = qScopeGuard([&] { release.release(); });
    const auto path = fixture.paths.preferences();
    other.post(
            [&entered, &release, path] {
                entered.release();
                if (!release.tryAcquire(1, 5000))
                    return false;
                return storage::updatePreferences(
                        path, {}, { { "library", QJsonObject{ { "extra", 42 } } } });
            },
            {});
    QTRY_VERIFY(entered.available() > 0);
    QVERIFY(fixture.press("settingsDarkMode"));
    QTRY_VERIFY(ui::darkTheme(fixture.window.readerWindow()));
    QVERIFY(!storage::readJson(path).value("dark_mode").toBool());
    QVERIFY(fixture.press("settingsClose"));
    QVERIFY(fixture.window.readerWindow()->pendingStorageSave());
    release.release();
    QTRY_VERIFY(storage::readJson(path).value("dark_mode").toBool());
    QCOMPARE(savedSort(), QString("author"));
    QTRY_VERIFY(!fixture.visible("settingsPanel"));
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    fixture.window.readerWindow()->close();
    QTRY_VERIFY(fixture.window.idle());
    QVERIFY(storage::updatePreferences(path, {}, { { "zen_mode", true } }));
    fixture.window.openBook(book);
    QTRY_COMPARE(opened.count(), 2);
    QTRY_VERIFY(!fixture.state().value("busy").toBool());
    QTRY_VERIFY(fixture.state().value("dark_mode").toBool());
    QCOMPARE(savedSort(), QString("author"));
    QCOMPARE(storage::readJson(path).value("library").toObject().value("extra").toInt(), 42);

    // Use a menu change so closing does not also save a Settings draft.
    QVERIFY(fixture.press("readingPage"));
    QTRY_VERIFY(fixture.visible("zenStats"));
    other.post(
            [&entered, &release] {
                entered.release();
                return release.tryAcquire(1, 5000);
            },
            {});
    QTRY_VERIFY(entered.available() == 2);
    QVERIFY(fixture.press("zenStats"));
    QTRY_VERIFY(fixture.visible("zenStatsPanel"));
    auto *reader = fixture.window.readerWindow();
    QVERIFY(reader && reader->pendingStorageSave());
    reader->close();
    QTRY_VERIFY(!fixture.visible("zenStatsPanel"));
    QCOMPARE(fixture.window.readerWindow(), reader);
    QVERIFY(reader->pendingStorageSave());
    QVERIFY(!storage::readJson(path).value("zen_stats").toBool());
    release.release();
    QTRY_VERIFY(fixture.window.idle());
    QVERIFY(storage::readJson(path).value("zen_stats").toBool());
}

void DesktopTests::libraryAtStart()
{
    // A damaged legacy catalogue still needs to be recoverable after dismissal and restart.
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const storage::Paths paths{ directory.path() };
    QVERIFY(storage::writePreferences(paths.preferences(), { { "dark_mode", true } }));
    QFile legacy(directory.filePath("library.json"));
    const QByteArray damaged = "{ damaged";
    QVERIFY(legacy.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    QCOMPARE(legacy.write(damaged), damaged.size());
    legacy.close();
    for (int attempt = 0; attempt < 2; ++attempt) {
        {
            library::Store store(directory.path(), std::make_shared<library::LocalSource>());
            shell::StartScreen start(desktop::readerHostServices().display.presentation, store,
                                     [] { return 1.0; });
            start.resize(640, 800);
            start.show();
            QVERIFY(QTest::qWaitForWindowExposed(&start));
            auto *view = start.library();
            auto *ok = view->findChild<QPushButton *>("libraryNoticeOk");
            QVERIFY(ok && ok->isVisible());
            const auto labels = view->findChildren<QLabel *>();
            QVERIFY(std::any_of(labels.cbegin(), labels.cend(), [](const QLabel *label) {
                return label->isVisible()
                        && label->text() == strings::get("error.saved_data_unavailable");
            }));
            ok->click();
            QTRY_VERIFY(!view->findChild<QWidget *>("libraryNoticeOk"));
            QVERIFY(start.libraryShown() && !start.dismissModal());
            QSignalSpy requested(&start, &shell::StartScreen::libraryOpenRequested);
            auto *open = view->findChild<QPushButton *>("libraryOpenBook");
            QVERIFY(open && open->isVisible());
            open->click();
            QTRY_COMPARE(requested.count(), 1);
        }
        QVERIFY(legacy.open(QIODevice::ReadOnly));
        QCOMPARE(legacy.readAll(), damaged);
        legacy.close();
        QVERIFY(storage::readPreferences(paths.preferences()).object.value("dark_mode").toBool());
    }

    // Once there is a library, a fresh start opens on it.
    Fixture fixture(false, false, true, false);
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start && start->libraryShown());
    QVERIFY(!start->dismissModal());
    QVERIFY(start->libraryShown());
}

void DesktopTests::libraryGlobalSettings()
{
    class RetryWifi final : public SyncNetwork
    {
    public:
        bool connected() const override { return online; }

        void prepare(bool, std::function<void(bool)> done) override
        {
            done(std::exchange(online, true));
        }

        void cancel() override { }

        bool online = false;
    };

    Fixture fixture(false, false, false, true, false, false, [](ReaderHostServices &services) {
        services.integrations.syncNetwork = [] { return std::make_unique<RetryWifi>(); };
        services.integrations.kosyncHttp = [] {
            return std::make_unique<ChoiceProgressHttp>(
                    std::make_shared<QByteArray>(R"({"authorized":"OK"})"));
        };
    });
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start && start->libraryShown());
    auto *view = start->library();
    QTRY_VERIFY(view->isVisible() && view->width() > 600);
    const auto click = [view](const char *name) {
        for (auto *button : view->findChildren<QAbstractButton *>(name))
            if (button->isVisible() && button->isEnabled()) {
                button->click();
                return;
            }
        QFAIL(name);
    };
    click("libraryMore");
    click("libraryMoreSettings");
    click("settingsKosync");
    const auto edit = [&](const char *field, const QString &text) {
        click(field);
        QPointer<QLineEdit> input = view->findChild<QLineEdit *>("kosyncInput");
        QVERIFY(input);
        input->clear();
        composeText(input, text);
        click("kosyncEditSave");
        QTRY_VERIFY(!input);
    };
    edit("kosyncServer", "https://fixture.invalid");
    edit("kosyncUsername", "reader");
    click("kosyncPassword");
    QPointer<QLineEdit> revealed = view->findChild<QLineEdit *>("kosyncInput");
    QVERIFY(revealed);
    revealed->setText("test-password");
    click("kosyncPasswordReveal");
    QCOMPARE(revealed->echoMode(), QLineEdit::Normal);
    QVERIFY(!view->canCaptureForSleep());
    auto *sleep = fixture.window.findChild<QAction *>("desktopSleep");
    QVERIFY(sleep && sleep->isEnabled());
    sleep->trigger();
    sleep->trigger();
    QVERIFY(!revealed || !revealed->isVisible());
    QTRY_VERIFY(!revealed);
    edit("kosyncPassword", "test-password");
    click("kosyncLogin");
    // Cancelling Wi-Fi leaves the draft ready to submit again.
    auto *login = view->findChild<QAbstractButton *>("kosyncLogin");
    QVERIFY(login && login->isVisible() && login->isEnabled());
    auto *status = view->findChild<QLabel *>("kosyncStatus");
    QVERIFY(status);
    QCOMPARE(status->text(), strings::get("kosync.no_connection"));
    click("kosyncLogin");
    auto *finish = view->findChild<QAbstractButton *>("kosyncStart");
    QTRY_VERIFY(finish && finish->isVisible());
    click("kosyncStart");
    auto *now = view->findChild<QAbstractButton *>("kosyncNow");
    QVERIFY(now && !now->isEnabled());
    click("kosyncDeviceOptions");
    edit("kosyncDeviceName", "Library reader");
    QTRY_COMPARE(storage::readJson(fixture.paths.syncAccount()).value("device_name").toString(),
                 QString("Library reader"));
    click("kosyncBack");
    click("kosyncAutomatic");
    QTRY_VERIFY(view->findChild<QWidget *>("kosyncAutomaticPopup"));
    click("kosyncManualSmartSync");
    QTRY_VERIFY(!storage::readJson(fixture.paths.syncAccount()).value("automatic").toBool());
    click("kosyncAutomatic");
    click("kosyncAutomaticOn");
    QTRY_VERIFY(storage::readJson(fixture.paths.syncAccount()).value("automatic").toBool());
    click("settingsSystem");
    click("settingsSleepScreen");
    auto *grid = view->findChild<QWidget *>("sleepGalleryGrid");
    QVERIFY(grid);
    QTRY_VERIFY(grid->isVisible() && grid->width() > 100);
    auto *previous = view->findChild<QAbstractButton *>("sleepGalleryPrevious");
    QVERIFY(previous);
    while (previous->isEnabled())
        previous->click();
    click("sleepGalleryNext");
    click("sleepGalleryNext");
    const QPoint night(grid->width() * 3 / 4, grid->height() * 3 / 4);
    QTest::mousePress(grid, Qt::LeftButton, Qt::NoModifier, night);
    QTRY_VERIFY(view->findChild<QWidget *>("sleepGreeting"));
    QTest::mouseRelease(grid, Qt::LeftButton, Qt::NoModifier, night);
    auto *greeting = view->findChild<QLineEdit *>("sleepGreetingInput");
    QVERIFY(greeting);
    greeting->setText("Night ");
    composeText(greeting, "test");
    click("sleepGreetingSave");
    QTRY_VERIFY(!view->findChild<QWidget *>("sleepGreeting"));
    click("sleepGalleryPrevious");
    const QPoint seal(grid->width() / 4, grid->height() * 3 / 4);
    QTest::mousePress(grid, Qt::LeftButton, Qt::NoModifier, seal);
    QTRY_VERIFY(view->findChild<QWidget *>("sleepArrange"));
    QTest::mouseRelease(grid, Qt::LeftButton, Qt::NoModifier, seal);
    auto *only = view->findChild<QAbstractButton *>("sleepArrangeBookOnly");
    QVERIFY(only && !only->isEnabled());
    click("sleepEditorDone");
    click("sleepGalleryPrevious");
    QTest::mouseClick(grid, Qt::LeftButton, Qt::NoModifier,
                      QPoint(grid->width() * 3 / 4, grid->height() / 4));
    QTRY_VERIFY(view->findChild<QWidget *>("sleepEditor"));
    click("sleepEditorBackdropNext");
    click("sleepEditorDone");
    QVERIFY(start->dismissModal());
    click("settingsClose");
    QTRY_VERIFY(!view->findChild<QWidget *>("settingsPanel"));
    QVERIFY(view->canCaptureForSleep());
    const auto saved = storage::readPreferencesOnly(fixture.paths.preferences()).object;
    QVERIFY(sleep::design(saved) == sleep::Design::Custom);
    QVERIFY(saved.contains(sleep::customKey));
    QCOMPARE(saved.value(sleep::greetingKey).toString(), QString("Night test"));

    auto account = storage::readJson(fixture.paths.syncAccount());
    account["last_sync"] = "2026-01-01T10:00:00Z";
    QVERIFY(storage::writeJson(fixture.paths.syncAccount(), account));
    click("libraryMore");
    click("libraryMoreSettings");
    click("settingsKosync");
    auto *last = view->findChild<QLabel *>("kosyncLastSync");
    const auto never = strings::get("kosync.last_synced").arg(strings::get("kosync.never"));
    QVERIFY(last && last->text() != never);
    click("kosyncDeviceOptions");
    click("kosyncMatching");
    click("kosyncFilename");
    click("kosyncBack");
    QCOMPARE(last->text(), never);
    // A direct open bypasses the Library menu, even with Sync on screen.
    click("settingsDisplay");
    click("settingsDarkMode");
    click("settingsKosync");
    QSignalSpy applied(start, &shell::StartScreen::libraryThemeApplied);
    QPointer<QWidget> accountPage = view->findChild<QWidget *>("librarySettings");
    QVERIFY(accountPage);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QVERIFY(!accountPage);
    QVERIFY(!applied.isEmpty() && applied.first().first().toBool());
    QVERIFY(fixture.state().value("dark_mode").toBool());
}

// Check that a Library edit survives a failed save without replacing a concurrent update.
void DesktopTests::librarySettings()
{
    int refreshes = 0;
    Fixture fixture(false, false, false, true, false, false, [&](ReaderHostServices &services) {
        services.diagnostics.applyBooxRefresh = [&] { ++refreshes; };
    });
    QVERIFY(fixture.prepared);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start && start->libraryShown());
    auto *view = start->library();
    QTRY_VERIFY(view->isVisible() && view->width() > 600);
    const auto path = fixture.paths.preferences();
    const auto read = [&] { return storage::readPreferences(path).object; };
    const auto before = read();
    const auto click = [&view](const char *name) {
        for (auto *button : view->findChildren<QAbstractButton *>(name))
            if (button->isVisible() && button->isEnabled()) {
                button->click();
                return;
            }
        QFAIL(name);
    };
    const auto open = [&] {
        click("libraryMore");
        click("libraryMoreSettings");
        QTRY_VERIFY(view->findChild<QWidget *>("settingsPanel"));
        QVERIFY(!fixture.window.readerWindow());
    };
    open();
    click("settingsDefaults");
    auto *reset = view->findChild<QAbstractButton *>("settingsRestoreBookDefaults");
    QVERIFY(reset && !reset->isEnabled());
    click("settingsDefaultFont");
    auto *font = view->findChild<QWidget *>("settingsFontPopup");
    QVERIFY(font && font->isVisible());
    QVERIFY(start->dismissModal());
    click("settingsRestoreDefaults");
    QVERIFY(start->dismissModal());
    click("settingsSystem");
    auto *privacy = view->findChild<QAbstractButton *>("settingsHideBookOnSleepScreen");
    QVERIFY(privacy && !privacy->isEnabled());
    click("settingsTheming");
    QVERIFY(start->dismissModal());
    QVERIFY(view->findChild<QAbstractButton *>("settingsTheming")->isVisible());
    click("settingsStyling");
    auto *mode = view->findChild<QAbstractButton *>("settingsJustification");
    QVERIFY(mode && mode->isHidden() && !mode->isEnabled());
    click("settingsSystem");
    click("settingsDebugMode");
    click("settingsControls");
    click("settingsStyling");
    click("settingsJustification");
    auto *sample = view->findChild<QWidget *>("settingsStylingPreview");
    QVERIFY(sample && sample->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(sample->property("sample_ready").toBool(), 10000);
    const auto classic = sample->grab().toImage();
    click("settingsJustification_smart");
    QTRY_VERIFY(sample->grab().toImage() != classic);
    click("settingsJustification_classic");
    QTRY_COMPARE(sample->grab().toImage(), classic);
    click("settingsJustificationClose");
    click("settingsDisplay");
    click("settingsDarkMode");
    QTRY_VERIFY(ui::darkTheme(view->findChild<QWidget *>("settingsPanel")));
    click("settingsStyling");
    click("settingsJustification");
    sample = view->findChild<QWidget *>("settingsStylingPreview");
    QVERIFY(sample);
    QTRY_VERIFY_WITH_TIMEOUT(sample->property("sample_ready").toBool(), 10000);
    // Check the paper inside the sample, independent of the surrounding sheet.
    const auto paper = [](const QImage &image) {
        const auto center = image.rect().center();
        return qGray(image.copy(QRect(center, QSize(32, 32)))
                             .scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                             .pixel(0, 0));
    };
    QVERIFY(paper(classic) > 127 && paper(sample->grab().toImage()) < 128);
    click("settingsJustificationClose");
    click("settingsSystem");
    click("settingsDebugMode");
    QVERIFY(mode->isHidden());
    click("settingsDisplay");
    click("settingsDarkMode");
    click("settingsColumnsSettings");
    QVERIFY(start->dismissModal());
    QVERIFY(view->findChild<QWidget *>("settingsPanel")->isVisible());
    QVERIFY(start->dismissModal());
    QTRY_VERIFY(!view->findChild<QWidget *>("settingsPanel"));
    QCOMPARE(read(), before);

    open();
    click("settingsDarkMode");
    BlockedFile discard(path);
    QVERIFY(discard.active());
    click("settingsClose");
    QTRY_VERIFY(view->findChild<QAbstractButton *>("librarySettingsDiscard"));
    QVERIFY(discard.restore());
    click("librarySettingsDiscard");
    QTRY_VERIFY(!view->findChild<QWidget *>("settingsPanel"));
    QCOMPARE(read(), before);
    QVERIFY(!ui::darkTheme(view));

    open();
    click("settingsSearch");
    auto *query = view->findChild<QLineEdit *>("settingsSearchQuery");
    QVERIFY(query);
    query->setText("page navigation");
    QTRY_VERIFY(view->findChild<QAbstractButton *>("settingsSearchResult0")
                && view->findChild<QAbstractButton *>("settingsSearchResult0")->isVisible());
    click("settingsSearchResult0");
    click("settingsPageNavigation");
    click("navigation_swipes_only");
    QTRY_VERIFY(!view->findChild<QWidget *>("settingsPageNavigationPopup"));
    click("settingsTapZones");
    click("settingsTapZones_reversed");
    click("settingsPageNavigation");
    auto *swipes = view->findChild<QAbstractButton *>("navigation_swipes_only");
    QVERIFY(swipes && swipes->isChecked());
    click("reverseSwipeDirection");
    QVERIFY(start->dismissModal());
    click("settingsTapZones");
    click("settingsTapZones_one_handed");
    QCOMPARE(read().value("page_navigation"), before.value("page_navigation"));
    QCOMPARE(read().value("tap_zones"), before.value("tap_zones"));
    click("settingsDefaults");
    click("settingsTextForNewBooks");
    click("settingsTextForNewBooks_0");
    click("settingsDisplay");
    click("settingsDarkMode");
    view->updatePreference.setAutomatic(true);
    QVERIFY(storage::drainWriterThread());
    BlockedFile block(path);
    QVERIFY(block.active());
    click("settingsSystem");
    auto *refresh = view->findChild<QAbstractButton *>("settingsSystemBooxRefresh");
    QVERIFY(refresh);
    refresh->click();
    click("booxRefreshConfirm");
    QTRY_VERIFY(view->findChild<QAbstractButton *>("librarySettingsRetry"));
    QCOMPARE(refreshes, 0);
    QVERIFY(block.restore());
    click("librarySettingsRetry");
    QTRY_VERIFY(!view->findChild<QWidget *>("settingsPanel"));
    QCOMPARE(refreshes, 1);
    QVERIFY(read().value("dark_mode").toBool());
    QVERIFY(read().value(pageNavigation::reverseSwipesKey).toBool());
    QCOMPARE(read().value("tap_zones"), QJsonValue("one_handed"));
    QCOMPARE(read().value("page_navigation"), QJsonValue("taps_and_swipes"));
    QCOMPARE(textpresets::newBookChoice(read()), QString("book"));
    QVERIFY(read().value("automatic_update_checks").toBool());
    QVERIFY(view->readerPreferences().value("dark_mode").toBool());
    open();
    auto *dark = view->findChild<QAbstractButton *>("settingsDarkMode");
    QVERIFY(dark && dark->isChecked());
    click("settingsSystem");
    click("settingsTheming");
    click("settingsIconColor");
    click("settingsIconColor_color");
    QCOMPARE(ui::tabIconColor(dark), ui::IconColor::Variety);
    click("settingsThemingTextSize");
    click("uiTextSizeLarger");
    click("uiTextSizeApply");
    const auto caption = [view](const char *name) {
        auto *row = dynamic_cast<ui::CaptionButton *>(view->findChild<QPushButton *>(name));
        return row ? row->caption() : QString();
    };
    QTRY_VERIFY(caption("settingsThemingTextSize").contains("105"));
    QVERIFY(start->dismissModal());
    click("settingsDisplay");
    QCOMPARE(caption("settingsTextSize"), caption("settingsThemingTextSize"));
    click("settingsClose");
    QTRY_VERIFY(!start->library()->findChild<QWidget *>("settingsPanel"));
    QCOMPARE(start->library()->readerPreferences().value(appearance::interfaceTextSizeKey).toInt(),
             105);
    QVERIFY(!fixture.window.readerWindow());
    QVERIFY(!start->dismissModal());
    view = start->library();
    open();
    QCOMPARE(ui::tabIconColor(view->findChild<QWidget *>("settingsDisplay")),
             ui::IconColor::Variety);
    click("settingsClose");
    QTRY_VERIFY(!view->findChild<QWidget *>("settingsPanel"));

    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    fixture.window.openBook(book);
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 10000);
    QTRY_VERIFY(fixture.readingReady());
    QVERIFY(fixture.state().value("dark_mode").toBool());
    QVERIFY(fixture.press("readingPage"));
    QVERIFY(fixture.press("readingMenuSettings"));
    QVERIFY(fixture.press("settingsDefaults"));
    QVERIFY(revealSettingsOption(fixture, "settingsRestoreBookDefaults"));
    QVERIFY(fixture.widget("settingsRestoreBookDefaults")->isEnabled());
}

// The Library canvas paints the About credits and routes Back without opening a reader.
void DesktopTests::libraryAbout()
{
    Fixture fixture;
    QVERIFY(fixture.prepared);
    QSignalSpy opened(&fixture.window, &desktop::Window::bookOpened);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start && start->libraryShown());
    auto *view = start->library();
    QTRY_VERIFY(view->isVisible() && view->width() > 600);
    view->findChild<QPushButton *>("libraryMore")->click();
    view->findChild<QPushButton *>("libraryMoreSettings")->click();
    view->findChild<QPushButton *>("settingsAbout")->click();
    auto *about = view->findChild<QWidget *>("librarySettings");
    QTRY_VERIFY(about && about->isVisible());
    QVERIFY(!fixture.window.readerWindow());
    QCoreApplication::processEvents();
    start->libraryCanvas()->viewport()->repaint();
    about->findChild<QPushButton *>("openAcknowledgments")->click();
    auto *credits = about->findChild<QWidget *>("acknowledgments");
    QTRY_VERIFY(credits && credits->isVisible());
    auto *firstProject = credits->findChild<QPushButton *>("acknowledgment0");
    QVERIFY(firstProject);
    QTRY_VERIFY(firstProject->updatesEnabled());
    QVERIFY(credits->rect().contains(firstProject->geometry()));
    auto *creditPage = credits->findChild<QLabel *>("acknowledgmentsPage");
    auto *creditNext = credits->findChild<QPushButton *>("acknowledgmentsNext");
    QVERIFY(creditPage && creditNext);
    QSet<QString> seen;
    while (!seen.contains(creditPage->text())) {
        seen.insert(creditPage->text());
        int visibleProjects = 0;
        for (auto *row : credits->findChildren<QPushButton *>())
            if (row->isVisible() && dynamic_cast<ui::ListRow *>(row)) {
                ++visibleProjects;
                QTRY_VERIFY(row->updatesEnabled());
                QVERIFY(credits->rect().contains(row->geometry()));
            }
        QVERIFY(visibleProjects > 0);
        if (!creditNext->isVisible() || !creditNext->isEnabled())
            break;
        QVERIFY(seen.size() < 30);
        creditNext->click();
    }
    credits->findChild<QPushButton *>("acknowledgment0")->click();
    auto *license = credits->findChild<QWidget *>("licenseText");
    QTRY_VERIFY(license->isVisible() && license->updatesEnabled());
    QVERIFY(start->dismissModal());
    QVERIFY(credits->isVisible());
    QVERIFY(!license->isVisible());
    QVERIFY(start->dismissModal());
    QVERIFY(!credits->isVisible());
    QVERIFY(about->isVisible());
    QVERIFY(start->dismissModal());
    QVERIFY(!about->isVisible());
    QVERIFY(start->libraryShown());
    QVERIFY(!start->dismissModal());
    QCOMPARE(opened.count(), 0);
}

// Checks that keys and preview page buttons page the Library grid and list, but not behind its menu or a notice.
void DesktopTests::libraryPageButtons()
{
    Fixture fixture(false, false, true);
    QVERIFY(fixture.prepared);
    fixture.window.findChild<QComboBox *>("desktopScreenPicker")->setCurrentIndex(2);
    auto *start = fixture.window.findChild<shell::StartScreen *>();
    QVERIFY(start && start->libraryShown());
    auto *library = start->library();
    QTRY_VERIFY(library->isVisible() && library->size() == QSize(1264, 1680));
    fixture.window.activateWindow();
    for (const auto *mode : { "libraryViewGrid", "libraryViewList" }) {
        library->findChild<QPushButton *>(mode)->click();
        auto *counter = library->findChild<QLabel *>("libraryPage");
        QVERIFY(counter && counter->isVisible());
        const auto initial = counter->text();
        fixture.window.setFocus();
        QTest::keyClick(&fixture.window, Qt::Key_PageDown);
        QTRY_VERIFY(counter->text() != initial);
        QTest::keyClick(&fixture.window, Qt::Key_PageUp);
        QTRY_COMPARE(counter->text(), initial);
        auto *next = fixture.window.findChild<QPushButton *>("desktopDeviceNext");
        auto *previous = fixture.window.findChild<QPushButton *>("desktopDevicePrevious");
        QVERIFY(next && previous);
        QTRY_VERIFY(next->isVisible() && previous->isVisible() && next->isEnabled()
                    && previous->isEnabled());
        QTest::mouseClick(next, Qt::LeftButton);
        QTRY_VERIFY(counter->text() != initial);
        QTest::mouseClick(previous, Qt::LeftButton);
        QTRY_COMPARE(counter->text(), initial);
        library->findChild<QPushButton *>("libraryMore")->click();
        library->pageButton(1);
        QCOMPARE(counter->text(), initial);
        QVERIFY(library->dismiss());
        library->showNotice("Notice", "Hardware buttons must not page behind this notice.");
        library->pageButton(1);
        QCOMPARE(counter->text(), initial);
        QVERIFY(library->dismiss());
    }
}
