#include "profile_database.h"
#include "profile_connection.h"
#include "reader_storage.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryFile>
#include <QUuid>
#include <QVariant>
#include <QVector>
#include <sys/statvfs.h>

namespace kobalt::storage {
namespace {
using profile::check;
using profile::failureCode;
using profile::repairedPath;

// Data is missing, or this cannot be ruled out.
constexpr char incomplete[] = "database-repair-incomplete";

// A database of its own, closed and removed at the end of the scope.
struct Database
{
    explicit Database(const QString &path) : name("kobalt-repair-" + QUuid::createUuid().toString())
    {
        db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=1500");
        db.setDatabaseName(path);
    }

    ~Database()
    {
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(name);
    }

    void run(const QString &statement)
    {
        QSqlQuery query(db);
        check(query.exec(statement), failureCode(query.lastError()));
    }

    QSqlDatabase db;
    const QString name;
};

// Counts the rows of a table in the order of its own tree, without an index.
// A tree that lost or repeats a page cannot return its rows in order, or
// SQLite reports it.
qint64 countRows(QSqlDatabase &db, const QString &table)
{
    QSqlQuery query(db);
    query.setForwardOnly(true);
    check(query.exec("SELECT rowid FROM main." + table + " NOT INDEXED ORDER BY rowid"),
          incomplete);
    qint64 rows = 0, last = 0;
    while (query.next()) {
        const qint64 row = query.value(0).toLongLong();
        check(!rows || row > last, incomplete);
        last = row;
        ++rows;
    }
    check(!query.lastError().isValid(), incomplete);
    return rows;
}

// Every index holds its own list of the table's rows. If one that can still be
// read has more rows than the table, the table lost some. An index that
// cannot be read is itself the damage, and says nothing about the table.
void checkIndexes(QSqlDatabase &db, const QString &table, qint64 rows)
{
    QStringList indexes;
    QSqlQuery list(db);
    check(list.exec("PRAGMA main.index_list(" + table + ')'), incomplete);
    while (list.next())
        // A partial index leaves out rows on purpose, so it cannot count them.
        if (!list.value(4).toBool())
            indexes.append(list.value(1).toString());
    check(!list.lastError().isValid() && !indexes.isEmpty(), incomplete);
    for (auto index : indexes) {
        QSqlQuery query(db);
        query.setForwardOnly(true);
        // COUNT(*) may use any index. SUM(1) uses the one that is named.
        const bool read = query.exec("SELECT SUM(1) FROM main." + table + " INDEXED BY \""
                                     + index.replace('"', "\"\"") + '"')
                && query.next();
        if (read)
            check(query.value(0).toLongLong() <= rows, incomplete);
        else
            check(qstrcmp(failureCode(query.lastError()), "invalid-database") == 0, incomplete);
    }
}

// The saved records are JSON. SQLite cannot tell whether a text is intact.
void checkRecords(QSqlDatabase &db, const QString &table)
{
    QSqlQuery query(db);
    query.setForwardOnly(true);
    check(query.exec("SELECT CAST(payload AS BLOB) FROM repaired." + table), incomplete);
    while (query.next())
        check(QJsonDocument::fromJson(query.value(0).toByteArray()).isObject(), incomplete);
    check(!query.lastError().isValid(), incomplete);
}

void copyTables(const QString &damaged, const QString &staged)
{
    Database source(damaged);
    check(source.db.open(), "database-open");
    // As in Profile::open(): replays the log of a crash without a -shm file.
    source.run("PRAGMA locking_mode=EXCLUSIVE");
    const auto tables = profile::profileTables(source.db);
    QSqlQuery attach(source.db);
    attach.prepare("ATTACH DATABASE ? AS repaired");
    attach.addBindValue(staged);
    check(attach.exec(), "database-open");
    source.run("PRAGMA repaired.synchronous=EXTRA");
    source.run("PRAGMA fullfsync=ON");
    QVector<qint64> counts;
    source.run("BEGIN");
    for (const auto &table : tables) {
        const qint64 rows = countRows(source.db, table);
        counts.append(rows);
        // The new table repeats the original's rules, so a row that breaks
        // them stops the repair.
        QSqlQuery copy(source.db);
        const bool inserted = copy.exec("INSERT INTO repaired." + table + " SELECT * FROM main."
                                        + table + " NOT INDEXED ORDER BY rowid");
        const bool storage =
                !inserted && qstrcmp(failureCode(copy.lastError()), "database-io") == 0;
        check(inserted, storage ? "database-write" : incomplete);
        QSqlQuery copied(source.db);
        check(copied.exec("SELECT COUNT(*) FROM repaired." + table) && copied.next()
                      && copied.value(0).toLongLong() == rows,
              incomplete);
        if (table == QLatin1String("book_state") || table == QLatin1String("profile_state"))
            checkRecords(source.db, table);
    }
    // Each list stores its own length.
    QSqlQuery lists(source.db);
    check(lists.exec("SELECT COUNT(*) FROM repaired.lists AS l WHERE row_count<>(SELECT COUNT(*) "
                     "FROM repaired.entries AS e WHERE e.book=l.book AND e.kind=l.kind)")
                  && lists.next() && lists.value(0).toInt() == 0,
          incomplete);
    lists.finish();
    source.run("COMMIT");
    // Last, because reading a damaged index fails the rest of a transaction.
    for (int i = 0; i < tables.size(); ++i)
        checkIndexes(source.db, tables[i], counts[i]);
}

void replaceDamaged(const QString &path, const std::function<bool()> &moveAside)
{
    bool present = false;
    for (const auto *suffix : { "", "-wal", "-journal", "-shm" })
        present |= QFileInfo::exists(path + QLatin1String(suffix));
    check(!present || moveAside(), "database-backup");
    profile::publishDatabase(repairedPath(path), path);
}

bool enoughSpace(const QString &path)
{
    struct statvfs info{};
    if (::statvfs(QFile::encodeName(QFileInfo(path).absolutePath()).constData(), &info) != 0)
        return true;
    // The copy, its rollback journal and some room for other files.
    const qint64 needed =
            2 * (QFileInfo(path).size() + QFileInfo(path + "-wal").size()) + 1024 * 1024;
    return double(info.f_bavail) * double(info.f_frsize) >= double(needed);
}
} // namespace

bool repairProfileDatabase(const QString &directory, const std::function<bool()> &moveAside,
                           QString *error)
{
    mainthread::BlockingOperation blockingOperation("profile-repair");
    const auto path = Paths{ directory }.database();
    closeProfile();
    QString code;
    const bool repaired = profile::guarded(&code, [&] {
        check(enoughSpace(path), "database-repair-space");
        QTemporaryFile stage(directory + "/.kobalt-db-init-XXXXXX");
        check(stage.open(), "database-open");
        const auto staged = stage.fileName();
        stage.close();
        profile::createSchema(staged);
        copyTables(path, staged);
        {
            Database result(staged);
            check(result.db.open(), "database-open");
            profile::profileTables(result.db);
            profile::verifyDatabase(result.db);
        }
        // From here a complete copy exists under a name that a restart finds.
        profile::publishDatabase(staged, repairedPath(path));
        replaceDamaged(path, moveAside);
    });
    diagnostic("profile-database-repair", { { "repaired", repaired }, { "error_code", code } },
               repaired ? DiagnosticSeverity::Warning : DiagnosticSeverity::Error);
    if (error)
        *error = code;
    return repaired;
}

bool finishProfileRepair(const QString &directory, const std::function<bool()> &moveAside)
{
    const auto path = Paths{ directory }.database();
    if (!QFileInfo::exists(repairedPath(path)))
        return true;
    mainthread::BlockingOperation blockingOperation("profile-repair");
    closeProfile();
    const bool finished = profile::guarded(nullptr, [&] { replaceDamaged(path, moveAside); });
    diagnostic("profile-database-repair-resumed", { { "finished", finished } },
               finished ? DiagnosticSeverity::Warning : DiagnosticSeverity::Error);
    return finished;
}
} // namespace kobalt::storage
