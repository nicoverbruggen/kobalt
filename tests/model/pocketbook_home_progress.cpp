#include "platforms/pocketbook/home_progress.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>

using kobalt::pocketbook::HomeProgress;

static void check(bool ok, const char *why)
{
    if (!ok)
        qFatal("%s", why);
}

// A close updates only the selected book and profile. Unmapped and concurrently
// changed passages must survive, even when Kobalt moved backward.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    const auto path = directory.filePath("explorer-3.db");
    const auto book = QStringLiteral("/mnt/ext1/books/Test.epub");
    HomeProgress missing(path, book, "default");
    check(!missing.capture() && !QFileInfo::exists(path),
          "Never create a missing firmware database");
    auto db = QSqlDatabase::addDatabase("QSQLITE");
    db.setDatabaseName(path);
    check(db.open(), "Create fixture");
    QSqlQuery q(db);
    for (const auto *sql :
         { "CREATE TABLE files(book_id,folder_id,storageid,filename)",
           "CREATE TABLE folders(id,storageid,name)", "CREATE TABLE profiles(id,name)",
           "CREATE TABLE books_settings(bookid,profileid,position,position_ts,cpage,npage,completed,completed_ts,opentime,favorite,PRIMARY KEY(bookid,profileid))",
           "INSERT INTO folders VALUES(8,1,'/mnt/ext1/books')",
           "INSERT INTO profiles VALUES(1,'default'),(2,'guest')",
           "INSERT INTO files VALUES(4,8,1,'Test.epub')",
           "INSERT INTO books_settings VALUES(4,1,'stock passage',12,9,20,0,3,6,1)" })
        check(q.exec(sql), sql);
    HomeProgress home(path, book, "default");
    check(home.capture() && home.save(4, 17, true),
          "Save an explicit finish without a mapped passage");
    check(q.exec("SELECT position,position_ts,cpage,npage,completed,favorite FROM books_settings")
                  && q.next() && q.value(0) == "stock passage" && q.value(1).toInt() == 12
                  && q.value(2).toInt() == 4 && q.value(3).toInt() == 17 && q.value(4).toBool()
                  && q.value(5).toBool(),
          "Keep the passage and unrelated firmware fields");
    q.finish();
    check(home.capture() && home.save(2, 17, false, "earlier passage"), "Publish a backward move");
    check(home.capture() && q.exec("UPDATE books_settings SET position='new stock passage'"),
          "Simulate PBReader moving after Kobalt opened");
    check(!home.save(12, 17, false, "old Kobalt passage"), "Respect concurrent stock progress");
    HomeProgress guest(path, book, "guest");
    check(guest.capture() && guest.save(0, 9, false), "Create settings for an existing profile");
    check(q.exec("SELECT count(*) FROM books_settings WHERE profileid=1 AND position='new stock passage' AND completed=0")
                  && q.next() && q.value(0).toInt() == 1,
          "Keep the other profile intact");
}
