#include "open_descriptor.h"
#include "hosts/pocketbook/exit_request.h"
#include "hosts/pocketbook/home_progress.h"
#include "hosts/pocketbook/home_return.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QDateTime>
#include <QFile>
#include <QDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTimer>

using kobalt::pocketbook::HomeProgress;

static void check(bool ok, const char *why)
{
    if (!ok)
        qFatal("%s", why);
}

// A notice shown before the reader window exists must not keep the task alive.
static void checkExitRequest(QCoreApplication &app)
{
    const kobalt::pocketbook::ExitRequest request(app);
    QTimer::singleShot(1000, &app, [] { QCoreApplication::exit(1); });
    QCoreApplication::postEvent(&app, new QEvent(QEvent::Close));
    check(app.exec() == 0, "The firmware can end the task while a start notice is shown");
}

static void checkHomeReturn()
{
    using Return = kobalt::pocketbook::HomeReturn;
    Return home;
    for (bool enabled : { false, true }) {
        home.setOrigin(Return::Origin::PocketBook);
        check(!home.toLibrary(enabled), "A cancelled Home launch goes back to PocketBook");
        home.setOrigin(Return::Origin::Library);
        check(home.toLibrary(enabled), "A cancelled shelf launch goes back to the shelf");
        home.setOrigin(Return::Origin::Reader);
        check(home.toLibrary(enabled) == enabled,
              "Back and cancelled Recent switches use the Library setting");
    }
    check(!home.take(true, 0, false), "A write alone must not send a reader to Home");
    home.request();
    check(!home.take(false, 0, false), "Let the reader finish its save first");
    check(!home.take(true, 1, false), "Wait for the last firmware marker write");
    check(home.take(true, 0, false) && home.parked(), "Return the idle task to Home");
    check(!home.take(true, 0, false), "Send the task to Home only once");
    home.activate();
    check(!home.parked(), "The task switcher can resume the same instance");
    home.launchDuringRead(true);
    home.request();
    check(!home.pending() && !home.take(true, 0, false),
          "Applications during a save must survive the later retirement");
    home.activate();
    home.launchDuringRead(true);
    home.activate(); // The reader cancelled the exit.
    home.launchDuringRead(false);
    home.request();
    check(home.pending() && !home.take(false, 0, false), "A retiring reader intends to go Home");
    home.launchDuringRead(false);
    check(!home.pending() && !home.take(true, 0, false),
          "Applications during retirement must stay in front when the reader closes");
    home.activate();
    home.request();
    check(!home.take(true, 1, false), "A second close waits for its own writes");
    home.activate();
    check(!home.take(true, 0, false), "An incoming book supersedes the pending Home request");
    home.request();
    check(!home.take(true, 0, true) && !home.parked(), "USB and shutdown supersede Home");
    home.request(true);
    check(!home.take(false, 1, false, true), "Keep the live page until publication finishes");
    check(home.take(false, 0, false, true) && home.parked(), "Park a live reader without closing");
    home.activate();
    home.request(true);
    home.launchDuringRead(false);
    check(!home.take(false, 0, false, true), "A new launch supersedes a live Home request");
}

static void checkHistory(QSqlDatabase db, const QString &path, const QString &root,
                         const QString &fixture)
{
    using namespace kobalt::library;
    QSqlQuery query(db);
    const auto run = [&](const QString &sql) { check(query.exec(sql), "History fixture SQL"); };
    run("ALTER TABLE files ADD COLUMN id INTEGER");
    run("CREATE TABLE books_impl(id INTEGER PRIMARY KEY,title TEXT,hidden INTEGER)");
    run("INSERT INTO books_impl VALUES(21,'First',0),(22,'Second',0),(23,'Missing',0),"
        "(24,'Hidden',1),(25,'Current',0),(26,'Guest',0),(27,'PDF',0),(28,'Notes',0)");
    run("INSERT INTO folders VALUES(9,1,'" + root + "/Books/Series'),(10,2,'" + root + "/card')");
    run("INSERT INTO files VALUES(21,9,1,'first.epub',1),(22,10,2,'second.epub3',2),"
        "(23,9,1,'gone.epub',3),(24,9,1,'hidden.epub',4),(25,9,1,'current.epub',5),"
        "(26,9,1,'guest.epub',6),(27,9,1,'wrong.pdf',7),(28,9,1,'notes.md',8)");
    run("INSERT INTO books_settings(bookid,profileid,opentime) VALUES"
        "(21,1,1),(22,1,2),(22,2,2),(23,1,3),(24,1,4),(25,1,5),(26,2,6),(27,1,7),(28,1,8)");
    const auto folder = root + "/Books/Series";
    const auto first = folder + "/first.epub", second = root + "/card/second.epub3";
    const auto current = folder + "/current.epub";
    const auto profile = root + "/kobalt";
    const auto thumbs = root + "/system/cover_chache/2";
    check(QDir().mkpath(thumbs) && QDir().mkpath(profile) && QDir().mkpath(root + "/card")
                  && QDir().mkpath(folder),
          "Create storage and firmware cache");
    // The EPUB has an embedded cover, but PocketBook has no thumbnail for it.
    check(QFile::copy(fixture, first), "Copy Type Tester");
    for (const auto &file : { second, current, folder + "/hidden.epub", folder + "/guest.epub",
                              folder + "/wrong.pdf", folder + "/notes.md" }) {
        QFile book(file);
        check(book.open(QIODevice::WriteOnly), "Create book");
    }
    TransferCatalog transfer;
    HomeProgress::addTransferCaches(transfer, path, profile, root);
    TransferCatalog::Entry entry, hidden;
    transfer.lookup(first, entry);
    transfer.lookup(folder + "/hidden.epub", hidden);
    const QFileInfo original(first);
    const auto cached = [&] {
        return transfer.cachedCover(first, original.size(),
                                    original.lastModified().toMSecsSinceEpoch());
    };
    check(entry.title == "First" && hidden.hidden && cached().isNull(),
          "Use firmware titles and skip hidden books without extracting a cover");
    HomeProgress notes(path, folder + "/notes.md", "default");
    check(!notes.capture() && !notes.observed().valid && !notes.save(1, 2, false),
          "A Library-only book never shares PocketBook progress");
    QImage cover(24, 36, QImage::Format_RGB32);
    cover.fill(Qt::black);
    check(cover.save(thumbs + "/second.epub3.png"), "Create a cached thumbnail");
    const auto source = [&](const QString &user) {
        return HomeProgress(path, current, user).recentSource(profile, root, root + "/card");
    };
    Index index;
    std::atomic_bool cancelled{ false };
    const auto list = [&](int count, const QString &target = {}, const QString &user = "default") {
        index = {};
        return source(user).load(index, current, target, count, cancelled);
    };
    const auto row = list(5);
    check(row.size() == 2 && row.front().first == second && row.last().first == first
                  && row.front().second.size() == cover.size()
                  && index.books[second].title == "Second",
          "Use firmware order and thumbnails, excluding other profiles and unavailable books");
    check(!row.last().second.isNull() && index.books[first].displayTitle() == "First",
          "Use embedded artwork and keep the firmware title when the thumbnail is missing");
    const QDir cache(profile + "/cache/previews/recent-covers");
    const auto previews = cache.entryList({ "*.preview" }, QDir::Files);
    check(previews.size() == 1, "Cache only the embedded cover");
    const auto preview = cache.filePath(previews.first());
    check(QImage(preview).size() == row.last().second.size(), "Store the extracted thumbnail");
    // Give the cached image a distinct size so a fresh extraction cannot pass this check.
    check(cover.save(preview, "PNG") && list(5).last().second.size() == cover.size(),
          "Reuse the on-disk thumbnail across requests");
    const auto native = root + "/system/cover_chache/1/Books/Series/first.epub.png";
    check(entry.cover == native && cached().size() == cover.size(),
          "Transfers reuse the firmware thumbnail path and existing recent cover");
    check(QDir().mkpath(QFileInfo(native).absolutePath()) && cover.scaled(16, 24).save(native)
                  && list(5).last().second.size() == QSize(16, 24),
          "Prefer a new firmware thumbnail over the cached EPUB cover");
    check(QFile::resize(native, 0) && QFile::resize(preview, 0)
                  && list(5).last().second.size() == row.last().second.size()
                  && QFileInfo(preview).size() > 0,
          "Rebuild a damaged cover when the firmware thumbnail is also unreadable");
    const auto selection = list(1, first);
    check(selection.size() == 1 && selection.first().second.isNull(),
          "Skip cover decoding when checking a tap");
    check(QFile::remove(thumbs + "/second.epub3.png"), "Remove the card thumbnail");
    const auto plain = list(1);
    check(plain.size() == 1 && plain.first().second.isNull()
                  && index.books[second].displayTitle() == "Second",
          "Keep the title when neither source provides artwork");
    check(list(1).size() == 1 && list(1, second).size() == 1, "Limit the row and recheck a tap");
    source("default").dismiss(index.books.value(second));
    check(list(5).size() == 1 && list(1, second).isEmpty(), "Removal survives a new request");
    check(list(5, {}, "guest").size() == 2, "Dismissals are profile specific");
    run("SELECT opentime FROM books_settings WHERE bookid=22 AND profileid=1");
    check(query.next() && query.value(0).toInt() == 2, "Leave PocketBook history unchanged");
    query.finish();
    run("UPDATE books_settings SET opentime=10 WHERE bookid=22 AND profileid=1");
    check(list(5).size() == 2, "Opening the book again restores it");
    check(QFile::remove(second) && list(1, second).isEmpty() && list(1).first().first == first,
          "A missing card book cannot be selected and a previous book fills the slot");
    check(QFile::resize(first, 0) && list(1).first().second.isNull(),
          "A replaced book cannot reuse the previous cover");
    cancelled = true;
    check(list(5).isEmpty(), "Cancel the background lookup");
}

// A close updates only the selected book and profile. Unmapped and concurrently
// changed passages must survive, even when Kobalt moved backward.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    checkHomeReturn();
    checkExitRequest(app);
    QTemporaryDir directory;
    const auto path = directory.filePath("explorer-3.db");
    const auto book = directory.filePath("books/Test.epub");
    check(argc == 2 && QDir().mkpath(directory.filePath("books")) && QFile::copy(argv[1], book),
          "Create a readable book for the live session");
    check(HomeProgress::supportsFileName("Book.EPUB")
                  && HomeProgress::supportsFileName("Book.epub3")
                  && !HomeProgress::supportsFileName(".hidden.epub")
                  && !HomeProgress::supportsFileName("notes.md")
                  && !HomeProgress::supportsFileName("path/book.epub"),
          "PocketBook launches use only the firmware EPUB associations");
    {
        HomeProgress missing(path, book, "default");
        check(!missing.capture() && !QFileInfo::exists(path),
              "Never create a missing firmware database");
    }
    auto db = QSqlDatabase::addDatabase("QSQLITE");
    db.setDatabaseName(path);
    check(db.open(), "Create fixture");
    QSqlQuery q(db);
    for (const auto *sql :
         { "CREATE TABLE files(book_id,folder_id,storageid,filename)",
           "CREATE TABLE folders(id,storageid,name)", "CREATE TABLE profiles(id,name)",
           "CREATE TABLE books_settings(bookid,profileid,position,position_ts,cpage,npage,completed,completed_ts,opentime,favorite,PRIMARY KEY(bookid,profileid))",
           "INSERT INTO profiles VALUES(1,'default'),(2,'guest')",
           "INSERT INTO files VALUES(4,8,1,'Test.epub')",
           "INSERT INTO books_settings VALUES(4,1,'previous passage',12,9,20,0,3,6,1)" })
        check(q.exec(sql), sql);
    check(q.prepare("INSERT INTO folders VALUES(8,1,?)"), "Prepare the book folder");
    q.addBindValue(directory.filePath("books"));
    check(q.exec(), "Add the book folder");
    // Home captures the book before the reader opens its own descriptor.
    int descriptor = -1;
    HomeProgress::Resume resume;
    {
        HomeProgress snapshot(path, book, "default");
        check(snapshot.capture(), "Capture the Home row");
        descriptor = kobalt::test::openDescriptor(book);
        check(descriptor >= 0, "Keep the book inode alive before the reader opens");
        check(kobalt::test::closeOnExec(descriptor),
              "Do not pass the Home snapshot to a child process");
        check(q.exec("UPDATE books_settings SET position='stock passage'"), "Move in PBReader");
        resume = snapshot.checkResume("default");
    }
    check(resume.valid && resume.moved && kobalt::test::openDescriptor(book) == descriptor,
          "The proposed resume keeps the inode alive after the original snapshot closes");
    resume.moved.reset();
    struct stat current{};
    check(::fstat(descriptor, &current) == -1, "Release the book with its last snapshot");
    HomeProgress home(path, book, "default");
    check(home.capture() && home.save(4, 17, true),
          "Save an explicit finish without a mapped passage");
    check(q.exec("SELECT position,position_ts,cpage,npage,completed,favorite FROM books_settings")
                  && q.next() && q.value(0) == "stock passage" && q.value(1).toInt() == 12
                  && q.value(2).toInt() == 4 && q.value(3).toInt() == 17 && q.value(4).toBool()
                  && q.value(5).toBool(),
          "Keep the passage and unrelated firmware fields");
    q.finish();
    check(home.observed().status == 2 && home.observed().modified == 12,
          "A finish without a mapped passage advances only the status");
    check(home.save(2, 17, false, "earlier passage"), "Publish a backward move without reopening");
    const auto earlier = home.observed();
    check(earlier.status == 1 && earlier.location == "earlier passage" && earlier.modified > 12,
          "A committed move advances the stock baseline");
    check(home.save(3, 17, false) && home.observed() == earlier,
          "An unmapped page keeps the last exported position and timestamp");
    check(home.checkResume("default").valid && !home.checkResume("default").moved
                  && !home.checkResume("guest").valid,
          "Resume a live book only in the same profile");
    check(q.exec("UPDATE books_settings SET opentime=opentime+1"),
          "Simulate tapping the same cover on PocketBook Home");
    const auto tapped = home.checkResume("default");
    check(tapped.valid && !tapped.moved && home.observed() == earlier && home.save(4, 17, false),
          "Resume without reopening and checkpoint against the new opening time");
    check(q.exec("UPDATE books_settings SET opentime=opentime+1,position_ts=position_ts+1")
                  && !home.checkResume("default").valid && !home.save(5, 17, false),
          "An opening time change must not hide a changed position timestamp");
    check(q.exec("UPDATE books_settings SET position='new stock passage', position_ts=8, cpage=1"),
          "Simulate PBReader moving backward after the last export");
    const auto backward = home.checkResume("default");
    check(backward.valid && backward.moved && backward.moved->observed().modified == 8
                  && backward.moved->observed().location == "new stock passage",
          "Offer an exact move even with an older timestamp");
    check(!home.save(12, 17, false, "old Kobalt passage"), "Respect concurrent stock progress");
    check(home.observed() == earlier && !home.save(13, 17, false, "another stale passage"),
          "A refused export must not acknowledge the external edit");
    check(backward.moved->checkResume("default").valid
                  && !backward.moved->checkResume("default").moved,
          "The imported row can resume unchanged");
    check(q.exec("UPDATE books_settings SET position='later',position_ts=42"), "Move forward");
    const auto forward = backward.moved->checkResume("default");
    check(forward.valid && forward.moved && forward.moved->observed().location == "later"
                  && !backward.moved->save(3, 17, false),
          "Protect an edit during import");
    check(q.exec("UPDATE books_settings SET position=NULL") && !home.checkResume("default").valid,
          "An erased native position requires a fresh inspection");
    check(q.exec("UPDATE books_settings SET position='new stock passage',position_ts=8")
                  && backward.moved->save(1, 17, false),
          "After import the next checkpoint uses the new baseline");
    HomeProgress guest(path, book, "guest");
    check(guest.capture() && guest.save(0, 9, false), "Create settings for an existing profile");
    check(guest.save(1, 9, false, "guest passage"), "Update a row inserted by this opening");
    check(q.exec("SELECT count(*) FROM books_settings WHERE profileid=1 AND position='new stock passage' AND completed=0")
                  && q.next() && q.value(0).toInt() == 1,
          "Keep the other profile intact");
    q.finish();
    check(guest.checkResume("guest").valid && QFile::rename(book, book + ".old")
                  && QFile::copy(argv[1], book) && !guest.checkResume("guest").valid
                  && !guest.save(2, 9, false, "stale"),
          "A replaced book requires a fresh inspection even with the same path and size");
    checkHistory(db, path, directory.path(), QString::fromLocal8Bit(argv[1]));
}
