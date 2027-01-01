#include <QElapsedTimer>
#include "open_descriptor.h"
#include "storage/reader_storage.h"
#include "storage/profile_connection.h"
#include "storage/profile_database.h"
#include "storage/record_writer.h"
#include "storage/reading_history.h"
#include "storage/bookmark_store.h"
#include "model/sleep_settings.h"
#include "model/native_progress.h"
#include "reading/rendering_mode.h"
#ifndef KOBALT_TEST_NO_LIBRARY
#  include "library/library_index.h"
#endif
#include "support/qt_compat.h"
#include "support/diagnostics.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLockFile>
#include <QJsonArray>
#include <QSqlQuery>
#include <QSqlDatabase>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QVariant>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#include <atomic>
#include <thread>

using namespace kobalt;

namespace {
void require(bool condition, const char *message)
{
    if (!condition)
        qFatal("%s", message);
}

QByteArray bytes(const QString &path)
{
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "Read fixture");
    return file.readAll();
}

void write(const QString &path, const QByteArray &value)
{
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(value) == value.size(), "Write fixture");
}

void documentCacheMigration()
{
    QTemporaryDir root;
    require(root.isValid(), "Create the cache migration fixture");
    const storage::Paths paths{ root.path() };
    const auto active = paths.documentCache();
    const auto retired = root.filePath(".cache-blaze");
    const auto saved = root.filePath("reader-settings.json");
    write(saved, "saved-data");
    require(QDir().mkpath(retired + "/nested") && QDir().mkpath(active),
            "Create both legacy cache directories");
    write(active + "/old.cr3", "beta8");
    write(retired + "/nested/old.cr3", "beta9");
    require(QFile::link(saved, retired + "/outside"), "Create a cache symlink");
    const auto prepare = [&](const std::function<bool()> &cancelled = [] { return false; }) {
        bool ready = false;
        storage::runOnWriterThread(
                [&] { ready = storage::prepareDocumentCache(paths, cancelled); });
        return ready;
    };
    int checks = 0;
    require(!prepare([&] { return ++checks > 3; }),
            "An interrupted cleanup must not enable the cache");
    require(prepare(), "Resume document cache migration");
    require(QFile::link(saved, retired) && prepare() && !QFileInfo(retired).isSymLink(),
            "Retire a legacy cache symlink without following it");
    require(!QFileInfo::exists(active) && !QFileInfo::exists(retired)
                    && bytes(saved) == "saved-data",
            "Both cache trees must retire without touching the linked file");
    require(QDir().mkpath(active), "Recreate the active cache directory");
    write(active + "/new.cr3", "current-cache");
    require(prepare() && bytes(active + "/new.cr3") == "current-cache",
            "Restart must preserve initialized cache");
    require(QDir().mkpath(retired), "Recreate the beta 9 cache after a downgrade");
    write(retired + "/old.cr3", "beta9-downgrade");
    require(prepare() && !QFileInfo::exists(retired)
                    && bytes(active + "/new.cr3") == "current-cache",
            "Upgrade after a downgrade must only retire its obsolete cache");
    require(QDir(active).removeRecursively() && QFile::link(root.path(), active),
            "Replace the initialized cache with a symlink");
    require(!prepare() && bytes(saved) == "saved-data",
            "Do not use a symlink as an initialized cache directory");
}

// A read during a save must find the old or the new file, never a missing one.
void readWhileSaving()
{
#ifdef Q_OS_LINUX
    // The build folder can be a Mac folder that a container shares. A file there
    // can be missing for a moment while another thread replaces it.
    QTemporaryDir directory("/dev/shm/kobalt-XXXXXX");
#else
    QTemporaryDir directory;
#endif
    require(directory.isValid(), "Create the folder for repeated saves");
    const auto path = directory.filePath("saved.json");
    require(storage::writeJson(path, { { "schema", 1 } }), "Write the first file");
    std::atomic<bool> stop{ false };
    std::atomic<bool> saved{ true };
    std::thread writer([&] {
        while (!stop)
            if (!storage::writeJson(path, { { "schema", 1 } }))
                saved = false;
    });
    bool found = true;
    for (int i = 0; i < 3000 && found; ++i)
        found = storage::readJsonFile(path).status == storage::ReadStatus::Ok;
    stop = true;
    writer.join();
    require(saved, "A save failed while another thread read the file");
    require(found, "A read during a save did not find the file");
}

// Stands in for a change made while Kobalt was closed: the profile closes
// afterwards, so the next operation opens and checks the file again.
void execute(const QString &directory, const QString &sql)
{
    require(storage::profileTransaction(directory,
                                        [&](QSqlDatabase &db) {
                                            QSqlQuery query(db);
                                            return query.exec(sql);
                                        }),
            "SQL fixture");
    storage::closeProfile();
}

// Kobalt holds the profile file exclusively while it is open. Close it, as
// USB export does, before probing the file with another connection.
QVariant rawValue(const QString &directory, const QString &sql)
{
    storage::closeProfile();
    const auto name = QStringLiteral("profile-schema-probe");
    auto db = QSqlDatabase::addDatabase("QSQLITE", name);
    db.setDatabaseName(directory + "/kobalt.sqlite");
    require(db.open(), "Open raw schema fixture");
    QVariant result;
    {
        QSqlQuery query(db);
        require(query.exec(sql) && query.next(), "Query raw schema fixture");
        result = query.value(0);
    }
    db.close();
    db = QSqlDatabase();
    QSqlDatabase::removeDatabase(name);
    return result;
}

// A direct switch keeps the writer but still makes the previous book durable.
void profileBookSwitch()
{
    QTemporaryDir root;
    require(root.isValid(), "Temporary profile for book switches");
    const storage::Paths paths{ root.path() };
    const auto connection = [&] {
        QString name;
        require(storage::profileTransaction(paths.directory,
                                            [&](QSqlDatabase &db) {
                                                name = db.connectionName();
                                                return true;
                                            }),
                "Read the writer connection name");
        return name;
    };
    const auto first = connection();
    storage::RecordWriter writer;
    const QJsonObject book{ { "schema", 1 }, { "book", "switch" }, { "position", "saved" } };
    writer.post(
            [&] {
                storage::RoutineWrites routine;
                return storage::writeBookState(paths, "switch", book);
            },
            {});
    require(storage::prepareProfileSwitch() && !storage::profileHasUnsyncedWrites()
                    && connection() == first
                    && storage::readBookState(paths, "switch").object == book,
            "A switch drains and syncs queued writes on the same connection");
    storage::closeProfileAfterBook();
    require(connection() != first, "Ordinary close releases the connection");
    require(storage::prepareProfileSwitch(), "Keep the profile for a second book");
    storage::closeProfile(true);
    require(!QFileInfo::exists(paths.database() + "-wal") && !storage::prepareProfileSwitch(),
            "USB closes a retained profile and keeps it closed");
    storage::reopenProfile();
    require(storage::readBookState(paths, "switch").object == book,
            "USB handoff retains the saved position");
    storage::closeProfile();
}

void profileIntegrityChecks(const QString &logs)
{
    QTemporaryDir root;
    require(root.isValid(), "Temporary profile for integrity checks");
    const storage::Paths paths{ root.path() };
    int scans = 0;
    const bool writes = setDiagnosticFileWrites(false);
    initializeDiagnostics(logs, false);
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event").toString() == QStringLiteral("profile-integrity-check"))
            ++scans;
    });
    const auto open = [&] {
        return storage::profileTransaction(paths.directory, [](QSqlDatabase &) { return true; });
    };
    require(open() && scans == 1, "First profile open must check integrity");
    storage::closeProfileAfterBook();
    require(open() && scans == 1, "Ordinary book switch must reuse the integrity check");
    storage::closeProfileAfterBook();
#ifdef O_PATH
    const int pin = test::openDescriptor(paths.database());
    const int flags = ::fcntl(pin, F_GETFL);
    require(flags >= 0 && (flags & O_PATH), "Keep only a path handle between books");
    require(test::closeOnExec(pin), "Do not pass the profile pin to a child process");
#endif
    storage::closeProfile(true);
#ifdef O_PATH
    require(::fcntl(pin, F_GETFD) == -1, "USB releases the profile inode before export");
#endif
    storage::reopenProfile();
    require(open() && scans == 2, "USB handoff while closed must invalidate the check");
    storage::closeProfileAfterBook();
    const QString previous = paths.database() + ".old";
    require(QFile::rename(paths.database(), previous) && QFile::copy(previous, paths.database()),
            "Replace the closed profile");
    require(open() && scans == 3, "A replacement at the same path must be checked");

    require(storage::profileTransaction(paths.directory,
                                        [](QSqlDatabase &db) {
                                            QSqlQuery query(db);
                                            return query.exec("DROP TABLE saved_words")
                                                    && query.exec("PRAGMA user_version=3");
                                        }),
            "Prepare a version 3 profile");
    storage::closeProfileAfterBook();
    require(open() && scans == 5, "Migration must scan before and after the schema change");
    storage::closeProfileAfterBook();
    require(open() && scans == 5, "A clean close after migration can reuse the new check");
    require(!storage::profileTransaction(paths.directory, [](QSqlDatabase &) { return false; }),
            "Fail a profile operation");
    require(!storage::prepareProfileSwitch(), "A failed operation prevents connection reuse");
    require(open() && scans == 6, "A failed operation must invalidate the saved check");
    storage::closeProfileAfterBook();
    storage::closeProfile();
    require(open() && scans == 7, "Releasing profile ownership must invalidate a book close");

    storage::closeProfile(true);
    {
        const auto host = QStringLiteral("usb-host");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", host);
            db.setDatabaseName(paths.database());
            require(db.open(), "Open the exported test database");
            QSqlQuery query(db);
            require(query.exec("PRAGMA foreign_keys=OFF")
                            && query.exec("INSERT INTO lists VALUES('absent',1,1,1,'',0,0)"),
                    "Introduce a foreign key violation over USB");
        }
        QSqlDatabase::removeDatabase(host);
    }
    storage::reopenProfile();
    require(storage::inspectProfileDatabase(paths.directory)
                            == storage::ProfileDatabaseState::Corrupt
                    && scans == 8,
            "Detect invalid references after USB export");
    storage::closeProfile();
    setDiagnosticObserver({});
    setDiagnosticFileWrites(writes);
}

// A transient read error must not trigger a reset.
void profileReadError(const QString &logs, int failures)
{
    QTemporaryDir root;
    require(root.isValid(), "Temporary profile for a read error");
    const storage::Paths paths{ root.path() };
    require(storage::writeBookState(paths, "kept", { { "book", "kept" } }), "Write a profile");
    storage::closeProfile();
    const auto original = bytes(paths.database());
    int broken = 0, attempts = 0;
    const bool writes = setDiagnosticFileWrites(false);
    initializeDiagnostics(logs, false);
    setDiagnosticObserver([&](const QJsonObject &event) {
        if (event.value("event").toString() != QStringLiteral("profile-integrity-check"))
            return;
        if (++attempts > failures)
            return;
        // SQLite reads through its own descriptor. Make every read from it fail.
        struct stat file, open;
        const auto name = QFile::encodeName(paths.database());
        require(::stat(name.constData(), &file) == 0, "Find the open profile");
        const int unreadable = ::open(name.constData(), O_WRONLY);
        for (int descriptor = 3; descriptor < 256; ++descriptor)
            if (descriptor != unreadable && ::fstat(descriptor, &open) == 0
                && open.st_dev == file.st_dev && open.st_ino == file.st_ino
                && ::dup2(unreadable, descriptor) == descriptor)
                ++broken;
        ::close(unreadable);
    });
    storage::ProfileRecovery result;
    QElapsedTimer retry;
    retry.start();
    const bool prepared = storage::prepareProfile(paths, &result);
    setDiagnosticObserver({});
    setDiagnosticFileWrites(writes);
    storage::closeProfile();
    require(broken > 0, "Break the profile's descriptor");
    const int reads = std::min(failures + 1, 3);
    require(prepared && attempts >= reads && retry.elapsed() >= (reads - 1) * 200 - 5
                    && !result.failed(),
            "Retry the failed reads twice at 200 ms intervals");
    if (failures == 3) {
        require(result.database && result.needsNotice()
                        && bytes(root.filePath("backups/kobalt.sqlite.corrupted.bak")) == original,
                "Back up the unreadable file before opening an empty database");
        return;
    }
    require(attempts == reads && !result.database && !QFileInfo::exists(root.path() + "/backups"),
            "A read error was taken for a damaged database");
    result = {};
    require(storage::prepareProfile(paths, &result) && !result.recovered()
                    && storage::readBookState(paths, "kept").object.value("book") == "kept",
            "The profile did not open after the read error");
    storage::closeProfile();
}

// Overwrites the first page of a table or an index.
void breakPage(const QString &path, const QString &name)
{
    int page = 0, size = 0;
    const auto connection = QStringLiteral("break-page");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
        db.setDatabaseName(path);
        require(db.open(), "Open the database to damage");
        QSqlQuery query(db);
        require(query.exec("SELECT rootpage FROM sqlite_master WHERE name='" + name + "'")
                        && query.next(),
                "Find the page to damage");
        page = query.value(0).toInt();
        require(query.exec("PRAGMA page_size") && query.next(), "Read the page size");
        size = query.value(0).toInt();
    }
    QSqlDatabase::removeDatabase(connection);
    QFile file(path);
    require(file.open(QIODevice::ReadWrite) && file.seek(qint64(page - 1) * size)
                    && file.write(QByteArray(size, 'x')) == size,
            "Damage the page");
}

void damagedDatabase()
{
    using Problem = storage::ProfileRecovery::Problem;
    QTemporaryDir master;
    const storage::Paths filled{ master.path() };
    for (int i = 0; i < 300; ++i) {
        const auto book = QStringLiteral("book-%1").arg(i);
        require(storage::writeBookState(filled, book, { { "book", book }, { "page", i } }),
                "Write a book record");
    }
    // Every reader adds this partial index, which cannot count a whole table.
    require(ReadingHistory::openProfile(master.path()) != nullptr, "Open the reading history");
    storage::closeProfile();
    const auto fill = [&filled](const storage::Paths &paths) {
        require(QFile::copy(filled.database(), paths.database()), "Copy the filled database");
    };
    const auto complete = [](const storage::Paths &paths) {
        for (int i = 0; i < 300; ++i) {
            const auto read = storage::readBookState(paths, QStringLiteral("book-%1").arg(i));
            if (read.status != storage::ReadStatus::Ok || read.object.value("page").toInt() != i)
                return false;
        }
        return true;
    };
    const auto backup = [](const storage::Paths &paths) {
        return paths.directory + "/backups/kobalt.sqlite.corrupted.bak";
    };
    // The database itself and the folder for its journal must both be writable.
    for (const bool readOnlyFile : { false, true }) {
        QTemporaryDir root;
        const storage::Paths paths{ root.path() };
        fill(paths);
        const auto original = bytes(paths.database());
        const auto target = readOnlyFile ? paths.database() : root.path();
        const auto permissions = QFile::permissions(target);
        require(QFile::setPermissions(target,
                                      readOnlyFile
                                              ? QFileDevice::ReadOwner
                                              : QFileDevice::ReadOwner | QFileDevice::ExeOwner),
                "Block database or journal writes");
        storage::ProfileRecovery result;
        const bool prepared = storage::prepareProfile(paths, &result);
        require(QFile::setPermissions(target, permissions), "Restore profile permissions");
        require(!prepared && result.problem == Problem::Write && result.backups.isEmpty()
                        && !storage::profileDisabled(paths.directory)
                        && bytes(paths.database()) == original && !QFileInfo::exists(backup(paths)),
                "A blocked write triggered recovery of a healthy database");
        require(storage::prepareProfile(paths, &result) && !result.needsNotice() && complete(paths),
                "The profile could not reopen after writes resumed");
        storage::closeProfile();
    }
    for (const auto *name : { "sqlite_autoindex_book_state_1", "book_state" }) {
        QTemporaryDir root;
        const storage::Paths paths{ root.path() };
        fill(paths);
        breakPage(paths.database(), name);
        const auto damaged = bytes(paths.database());
        storage::ProfileRecovery result;
        require(storage::prepareProfile(paths, &result) && result.database && result.needsNotice()
                        && bytes(backup(paths)) == damaged && !complete(paths)
                        && storage::writeBookState(paths, "fresh", { { "book", "fresh" } }),
                "A damaged table or index must be backed up before starting fresh");
        storage::closeProfile();
        require(storage::prepareProfile(paths, &result) && !result.needsNotice()
                        && storage::readBookState(paths, "fresh").status == storage::ReadStatus::Ok,
                "The next opening reset a healthy profile");
        storage::closeProfile();
    }
    for (const bool current : { false, true }) {
        QTemporaryDir root;
        const storage::Paths paths{ root.path() };
        fill(paths);
        const auto pending = paths.database() + ".repaired";
        require(QFile::copy(paths.database(), pending), "Plant an older complete copy");
        const auto saved = bytes(pending);
        if (current) {
            require(storage::writeBookState(paths, "new", { { "book", "new" } }),
                    "Write newer data");
            storage::closeProfile();
        } else {
            require(QFile::remove(paths.database()), "Simulate an interrupted old repair");
            require(!storage::writeBookState(paths, "early", { { "book", "early" } }),
                    "A write skipped the pending copy");
        }
        storage::ProfileRecovery result;
        require(storage::prepareProfile(paths, &result) && result.database != current
                        && !QFileInfo::exists(pending)
                        && bytes(root.filePath("backups/kobalt.sqlite.repaired.bak")) == saved
                        && (storage::readBookState(paths, "new").status == storage::ReadStatus::Ok)
                                == current
                        && complete(paths) == current,
                "An unfinished repair replaced the current profile or was installed");
        storage::closeProfile();
    }
    {
        QTemporaryDir root;
        const storage::Paths paths{ root.path() };
        const auto folder = root.filePath("backups");
        fill(paths);
        breakPage(paths.database(), "book_state");
        const auto damaged = bytes(paths.database());
        require(QDir().mkpath(folder)
                        && QFile::setPermissions(folder,
                                                 QFileDevice::WriteOwner | QFileDevice::ExeOwner),
                "Prevent opening the backup directory for sync");
        storage::ProfileRecovery result;
        const bool prepared = storage::prepareProfile(paths, &result);
        QFile::setPermissions(
                folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        require(!prepared && result.problem == Problem::Backup
                        && storage::profileDisabled(paths.directory)
                        && bytes(paths.database()) == damaged && !QFileInfo::exists(backup(paths)),
                "A directory that cannot be synced allowed a fresh database");
    }
    {
        QTemporaryDir root;
        const storage::Paths paths{ root.path() };
        QLockFile lock(root.filePath(".kobalt-db-init.lock"));
        require(lock.tryLock(), "Prevent a fresh database after backup");
        const QByteArray damaged(4096, 'x');
        write(paths.database(), damaged);
        storage::ProfileRecovery result;
        require(!storage::prepareProfile(paths, &result) && result.problem == Problem::FreshDatabase
                        && !result.database && bytes(backup(paths)) == damaged
                        && !storage::profileDisabled(root.path()),
                "Failure after backup was reported as a failed backup or a fresh database");
    }
    for (bool interrupted : { false, true }) {
        QTemporaryDir root;
        const storage::Paths paths{ root.path() };
        const QByteArray damaged(4096, 'x');
        write(paths.database(), damaged);
        write(paths.database() + "-wal", "log");
        if (interrupted)
            write(storage::profile::backupMarker(root.path()), "{}");
        else
            write(root.filePath("backups"), "not a directory");
        storage::ProfileRecovery result;
        require(!storage::prepareProfile(paths, &result) && result.problem == Problem::Backup
                        && storage::profileDisabled(paths.directory)
                        && bytes(paths.database()) == damaged
                        && bytes(paths.database() + "-wal") == "log",
                "A failed backup did not disable the profile or lost a sidecar");
        storage::reopenProfile();
        require(!storage::prepareProfile(paths, &result)
                        && !storage::writeBookState(paths, "early", { { "book", "early" } }),
                "A disabled profile reopened after USB");
    }
    enum class Interrupted { BeforeMove, DatabaseMoved, HiddenWal, LinkedSource };
    for (const auto state : { Interrupted::BeforeMove, Interrupted::DatabaseMoved,
                              Interrupted::HiddenWal, Interrupted::LinkedSource }) {
        QTemporaryDir root;
        const storage::Paths paths{ root.path() };
        const QByteArray damaged(4096, 'x');
        write(paths.database(), damaged);
        write(paths.database() + "-wal", "log");
        const auto file = QFileInfo(paths.database()).fileName();
        const auto name = QDir(root.path()).relativeFilePath(backup(paths));
        const auto marker = storage::profile::backupMarker(root.path());
        require(QDir(root.path()).mkpath("backups")
                        && storage::writeJson(marker, { { "file", file }, { "backup", name } }),
                "Write the marker of an interrupted backup");
        const auto folder = root.filePath("backups");
        const auto permissions = QFile::permissions(folder);
        if (state == Interrupted::DatabaseMoved)
            require(QFile::rename(paths.database(), backup(paths)), "Move only the database");
        if (state == Interrupted::HiddenWal) {
            // Rollback restored the database, but the log is still in backups.
            require(QFile::rename(paths.database() + "-wal", backup(paths) + "-wal")
                            && QFile::setPermissions(folder, QFileDevice::ReadOwner),
                    "Prevent lookups in the backup directory");
        }
        if (state == Interrupted::LinkedSource) {
            const auto target = root.filePath("other.sqlite");
            require(QFile::rename(paths.database(), target)
                            && QFile::link(target, paths.database()),
                    "Replace the original database with a link");
        }
        storage::ProfileRecovery result;
        const bool prepared = storage::prepareProfile(paths, &result);
        if (state == Interrupted::HiddenWal)
            require(QFile::setPermissions(folder, permissions), "Restore backup directory access");
        if (state == Interrupted::BeforeMove) {
            require(prepared && result.database && !QFileInfo::exists(marker)
                            && bytes(backup(paths)) == damaged,
                    "A backup that moved nothing kept the profile disabled");
        } else {
            const auto database =
                    state == Interrupted::DatabaseMoved ? backup(paths) : paths.database();
            const auto wal = state == Interrupted::HiddenWal ? backup(paths) : paths.database();
            require(!prepared && result.problem == Problem::Backup && QFileInfo::exists(marker)
                            && storage::profileDisabled(paths.directory)
                            && bytes(database) == damaged && bytes(wal + "-wal") == "log",
                    "Recovery cleared an interrupted backup without verifying the files");
        }
        storage::closeProfile();
    }
    {
        // Damage that shows while a book is open is checked at the next opening.
        QTemporaryDir root;
        const storage::Paths paths{ root.path() };
        fill(paths);
        require(storage::prepareProfile(paths) && !storage::profileNeedsCheck(), "Open a profile");
        require(!storage::profileTransaction(root.path(),
                                             [](QSqlDatabase &) -> bool {
                                                 throw storage::profile::Failure{ QStringLiteral(
                                                         "invalid-database") };
                                             })
                        && storage::profileNeedsCheck(),
                "Damage during reading was forgotten");
        require(storage::prepareProfile(paths) && !storage::profileNeedsCheck() && complete(paths),
                "A healthy file stayed suspect");
        storage::closeProfile();
    }
    {
        // Without a writable storage, starting fresh cannot help.
        QTemporaryDir root;
        const storage::Paths paths{ root.path() };
        fill(paths);
        breakPage(paths.database(), "book_state");
        const auto folder = QFile::permissions(root.path());
        QFile::setPermissions(root.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        storage::ProfileRecovery result;
        const bool prepared = storage::prepareProfile(paths, &result);
        QFile::setPermissions(root.path(), folder);
        require(!prepared && result.problem == Problem::Backup,
                "Storage that cannot be written was taken for damaged data");
        storage::closeProfile();
    }
}

void bookStateBudget()
{
    const QJsonObject old{ { "id", "old" }, { "zoom", 2 } };
    const QJsonObject recent{ { "id", "recent" }, { "zoom", 3 } };
    const QJsonObject estimate{ { "version", 1 }, { "read", QJsonArray{ 0, 4 } } };
    const QJsonObject full{ { "position", "Café \"été\"" },
                            { "main_text_hints", QJsonObject{ { "version", 1 } } },
                            { "whole_body_font", QJsonObject{ { "urem256", 384 } } },
                            { "page_estimate", estimate },
                            { "image_views", QJsonArray{ old, recent } },
                            { "padding", "" } };
    // Set the budget in encoded bytes, including escaped and multibyte text.
    const auto check = [&](QJsonObject expected, int extra) {
        auto input = full;
        const auto size = QJsonDocument(expected).toJson(QJsonDocument::Compact).size();
        const QString padding(int(storage::maxJsonBytes - size + extra), 'x');
        input["padding"] = padding;
        expected["padding"] = padding;
        storage::trimBookState(input);
        require(input == expected, "Book checkpoint trimmed the wrong fields or zoom history");
    };
    check(full, -1);
    check(full, 0);
    auto kept = full;
    kept.remove("main_text_hints");
    check(kept, 0);
    kept.remove("whole_body_font");
    check(kept, 0);
    kept["page_estimate"] = QJsonObject{ { "version", 1 } };
    check(kept, 0);
    kept.remove("page_estimate");
    check(kept, 0);
    kept["image_views"] = QJsonArray{ recent };
    check(kept, 0);
    kept.remove("image_views");
    check(kept, 0);
    check(kept, 1); // The caller must still refuse an oversized essential record.
}

// A file at a new path starts with the record of the copy that was read last.
void movedBook()
{
    QTemporaryDir root;
    require(root.isValid(), "Temporary profile for moved books");
    const storage::Paths paths{ root.path() };
    const QByteArray content(64, 'a'), other(64, 'b');
    const auto record = [&](const QString &identity, const QByteArray &fingerprint,
                            const QString &position) {
        require(storage::writeBookState(paths, identity,
                                        { { "schema", 1 },
                                          { "book", identity },
                                          { "fingerprint", QString::fromLatin1(fingerprint) },
                                          { "position", position },
                                          { "dictionary_id", "words" },
                                          { "hide_book_on_sleep_screen", true } }),
                "Write a book record");
    };
    const auto session = [&](const QString &identity, qint64 observed) {
        require(storage::profileTransaction(
                        root.path(),
                        [&](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            query.prepare("INSERT INTO reading_sessions VALUES(?,?,?,?,'','','',"
                                          "?,?,1,'','','completed')");
                            query.addBindValue(identity);
                            query.addBindValue("file-" + QString::fromLatin1(content));
                            query.addBindValue(identity);
                            query.addBindValue(QString::fromLatin1(content));
                            query.addBindValue(observed - 1);
                            query.addBindValue(observed);
                            return query.exec();
                        }),
                "Write a reading session");
    };
    record("file:///old.epub", content, "old");
    record("file:///other.epub", other, "other");
    record("account-id", content, "account");
    auto moved = storage::readOpeningBookState(paths, "file:///moved.epub", content);
    require(moved.status == storage::ReadStatus::Ok
                    && moved.object.value("book") == "file:///moved.epub"
                    && moved.object.value("position") == "old"
                    && moved.object.value("dictionary_id") == "words"
                    && moved.object.value("hide_book_on_sleep_screen").toBool(),
            "A moved book did not keep its record");
    record("file:///moved.epub", content, "later");
    require(storage::readBookState(paths, "file:///old.epub").object.value("position") == "old",
            "Two copies share one record");
    require(storage::readOpeningBookState(paths, "file:///third.epub", content)
                            .object.value("position")
                    == "later",
            "A copy without reading history did not start from the newest record");
    session("file:///moved.epub", 10);
    session("file:///old.epub", 20);
    require(storage::readOpeningBookState(paths, "file:///fourth.epub", content)
                            .object.value("position")
                    == "old",
            "A copy did not start from the one that was read last");
    // Reset book leaves a short record, which has to stay.
    require(storage::writeBookState(paths, "file:///old.epub", { { "book", "file:///old.epub" } }),
            "Reset a book");
    require(!storage::readOpeningBookState(paths, "file:///old.epub", content)
                     .object.contains("position"),
            "A reset book took the place of another copy");
    require(storage::readOpeningBookState(paths, "new-account-id", content).status
                            == storage::ReadStatus::Missing
                    && storage::readOpeningBookState(paths, "file:///new.epub", QByteArray(64, 'c'))
                                    .status
                            == storage::ReadStatus::Missing,
            "Another book took a record that is not its own");
    // The longer identity leaves less space for optional page estimates.
    const QByteArray large(64, 'd');
    const QString shortName = "file:///a.epub";
    QJsonObject full{ { "schema", 1 },
                      { "book", shortName },
                      { "fingerprint", QString::fromLatin1(large) },
                      { "position", "kept" },
                      { "page_estimate", QJsonObject{ { "read", "" } } } };
    const int used = QJsonDocument(full).toJson(QJsonDocument::Compact).size();
    full["page_estimate"] = QJsonObject{ { "read", QString(storage::maxJsonBytes - used, 'x') } };
    require(storage::writeBookState(paths, shortName, full), "Write a full book record");
    const auto copy = storage::readOpeningBookState(paths, "file:///another/folder/a.epub", large);
    require(copy.status == storage::ReadStatus::Ok && copy.object.value("position") == "kept"
                    && !copy.object.value("page_estimate").toObject().contains("read")
                    && storage::readBookState(paths, shortName).object == full,
            "A longer path lost the reading position or changed the original book");
    full.remove("page_estimate");
    const QByteArray essential(64, 'e');
    full["fingerprint"] = QString::fromLatin1(essential);
    full["position"] = "";
    full["position"] = QString(
            storage::maxJsonBytes - QJsonDocument(full).toJson(QJsonDocument::Compact).size(), 'x');
    require(storage::writeBookState(paths, shortName, full), "Write a full record without hints");
    const QString destination = "file:///new/folder/a.epub";
    require(storage::readOpeningBookState(paths, destination, essential).status
                            == storage::ReadStatus::DatabaseError
                    && storage::readBookState(paths, destination).status
                            == storage::ReadStatus::Missing
                    && storage::readBookState(paths, shortName).object == full,
            "A failed copy looked like a new book or changed the original record");

    // A copy in another folder can keep its old key while the source still exists.
    const auto source = root.filePath("Novel.fb2");
    write(source, "original");
    const auto originalId = "file://" + source;
    record(originalId, other, "chapter");
    const QString copyId = "file:///books/Novel.fb2";
    const QByteArray copyHash(64, 'c');
    const auto copied = storage::recoverDocumentState(
            paths, copyId, copyHash, storage::readOpeningBookState(paths, copyId, copyHash),
            { "fb2" },
            [&](const QString &name) { return name == "Novel.fb2" ? other : QByteArray(); }, false);
    require(copied.object.value("position") == "chapter", "A copy missed its existing original");

    // A long-time favourite was reread and renamed before upgrading.
    // More recently added books should not displace it.
    const QString favourite = "file:///books/Favourite #1.fb2";
    record(favourite, content, "lake");
    for (int i = 0; i < 12; ++i)
        record(QString("file:///books/old-%1.fb2").arg(i), other, "old");
    session(favourite, 30);
    const auto renamed = QString("file:///books/lake.fb2");
    const QByteArray stable(64, 'f');
    const auto verified = storage::recoverDocumentState(
            paths, favourite, stable, storage::readBookState(paths, favourite), { "fb2" },
            [&](const QString &name) {
                return name == "Favourite #1.fb2" ? content : QByteArray();
            },
            true);
    require(verified.object.contains("document_fingerprint"), "Kobo filename lost its literal #");
    int checks = 0;
    const auto recover = [&](const QByteArray &legacy) {
        return storage::recoverDocumentState(
                paths, renamed, stable, storage::readOpeningBookState(paths, renamed, stable),
                { "fb2" },
                [&](const QString &name) {
                    ++checks;
                    if (name == "lake.fb2")
                        return QByteArray(64, '9');
                    require(name == "Favourite #1.fb2", "Check the last book read first");
                    return legacy;
                },
                true);
    };
    require(recover(large).status == storage::ReadStatus::Missing && checks == 1,
            "A different book triggered repeated content checks");
    const auto recovered = recover(content);
    require(recovered.object.value("position") == "lake" && checks == 2
                    && recovered.object.value("fingerprint") == QString::fromLatin1(content)
                    && recovered.object.value("document_fingerprint")
                            == QString::fromLatin1(stable),
            "A rename lost an older favourite");
    // Retry before the first checkpoint. The new filename cannot reproduce the old digest.
    const auto retried = recover(content);
    require(retried.status == storage::ReadStatus::Ok && retried.object.value("book") == renamed
                    && retried.object == recovered.object && checks == 2,
            "Retrying a renamed document lost its verified identity or position");
    require(storage::writeBookState(paths, renamed, retried.object), "Save after retry");
    require(storage::readOpeningBookState(paths, "file:///books/boat.fb2", stable)
                            .object.value("position")
                    == "lake",
            "A second rename required the original filename");
    storage::closeProfile();
}

// Migrated copies still use the content key when selecting the last passage read.
void movedContentKeyDocumentUsesRecentHistory()
{
    QTemporaryDir root;
    require(root.isValid(), "Temporary profile for content-key document history");
    const storage::Paths paths{ root.path() };
    const QByteArray content(64, 'c'), basename(64, 'b');
    const QString original = "file:///original.md";
    const QString olderCopy = "file:///copy.md";
    const auto writeCopy = [&](const QString &identity, const QString &position) {
        require(storage::writeBookState(paths, identity,
                                        { { "schema", 1 },
                                          { "book", identity },
                                          { "fingerprint", QString::fromLatin1(basename) },
                                          { "document_fingerprint", QString::fromLatin1(content) },
                                          { "uses_document_key", true },
                                          { "position", position } }),
                "Write a migrated content-key book state");
    };
    writeCopy(original, "recent passage");
    writeCopy(olderCopy, "stale passage");

    const auto read = [&](const QString &identity, const QString &position, qint64 utc) {
        ReadingHistory history(paths.directory, identity, content, {}, "Book", {},
                               [&] { return utc; });
        history.start(0, position);
        utc += 1000;
        history.stop(1000, position);
        require(history.save(), "Save content-key reading history");
    };
    read(olderCopy, "stale passage", 10000);
    read(original, "recent passage", 20000);

    const QString moved = "file:///moved.md";
    const auto reopened = storage::readOpeningBookState(paths, moved, content);
    require(reopened.status == storage::ReadStatus::Ok && reopened.object.value("book") == moved
                    && reopened.object.value("position") == "recent passage"
                    && reopened.object.value("fingerprint") == QString::fromLatin1(basename)
                    && reopened.object.value("document_fingerprint") == QString::fromLatin1(content)
                    && reopened.object.value("uses_document_key").toBool(),
            "A moved content-key document lost the most recently read passage or its keys");
    storage::closeProfile();
}

} // namespace

// Checks the SQLite profile: batched commits and rollback, JSON and beta 3 import, schema checks, backups of unusable files and the catalogue.
int main(int argc, char **argv)
{
    if (argc == 2)
        qputenv("TMPDIR", QByteArray(argv[1]));
    QCoreApplication app(argc, argv);
    using storage::ReadStatus;
    QTemporaryDir root;
    require(root.isValid(), "Temporary profile");
    {
        QTemporaryDir usbRoot;
        require(usbRoot.isValid(), "Temporary USB profile");
        const storage::Paths paths{ usbRoot.path() };
        storage::closeProfile(true);
        storage::closeProfile();
        require(!storage::drainWriterThread(), "Closing an unused profile started the worker");
        QString error;
        const auto transaction = [](QSqlDatabase &) { return true; };
        require(!storage::profileTransaction(paths.directory, transaction, &error)
                        && error == "storage-unavailable" && !QFileInfo::exists(paths.database()),
                "First database use during USB export accessed the profile");
        storage::reopenProfile();
        require(storage::profileTransaction(paths.directory, transaction, &error),
                "First database use after USB disconnect failed");
        storage::closeProfile();
    }
    readWhileSaving();
    profileBookSwitch();
    profileIntegrityChecks(root.path());
    profileReadError(root.path(), 1);
    profileReadError(root.path(), 2);
    profileReadError(root.path(), 3);
    bookStateBudget();
    movedBook();
    movedContentKeyDocumentUsesRecentHistory();
    damagedDatabase();
    {
        QTemporaryDir batchRoot;
        const storage::Paths batch{ batchRoot.path() };
        const QJsonObject oldBook{ { "schema", 1 },
                                   { "book", "batch-book" },
                                   { "position", "old" } };
        const QJsonObject newBook{ { "schema", 1 },
                                   { "book", "batch-book" },
                                   { "position", "new" } };
        const QJsonObject oldSpeed{ { "schema", 1 }, { "samples", 1 } };
        const QJsonObject newSpeed{ { "schema", 1 }, { "samples", 2 } };
        require(storage::writeBookState(batch, "batch-book", oldBook)
                        && storage::writeRecord(batch.directory, "reading-speed",
                                                batch.readingSpeed(), oldSpeed),
                "Batch baseline");
        ReadingHistory history(batch.directory, "batch-book", {}, {}, "Batch", "Author",
                               [] { return 1000; });
        history.start(0, "old");
        history.update(100, "new");
        auto snapshot = history.snapshot();
        bool saved = true;
        const auto writeBatch = [&](bool fail) {
            storage::runOnWriterThread([&] {
                storage::RoutineWrites routine;
                saved = storage::writeReadingActivity(
                        batch, "batch-book", newBook, newSpeed, [&](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            require(query.exec("PRAGMA synchronous") && query.next()
                                            && query.value(0).toInt() == 1,
                                    "Reading batch must use WAL NORMAL");
                            return snapshot.write(db) && !fail;
                        });
                snapshot.complete(saved);
            });
        };
        writeBatch(true);
        require(!saved && !history.savesSucceeded(), "Failed activity must retain its history");
        require(storage::readBookState(batch, "batch-book").object == oldBook
                        && storage::readRecord(batch.directory, "reading-speed",
                                               batch.readingSpeed())
                                        .object
                                == oldSpeed,
                "History failure must roll back position and speed");
        require(storage::profileTransaction(
                        batch.directory,
                        [](QSqlDatabase &db) {
                            QSqlQuery query(db);
                            return query.exec("SELECT count(*) FROM reading_sessions")
                                    && query.next() && query.value(0).toInt() == 0;
                        }),
                "Failed activity must roll back history too");
        writeBatch(false);
        require(saved && history.savesSucceeded() && storage::profileHasUnsyncedWrites(),
                "Retry commits the complete unsynced batch");
        require(storage::readBookState(batch, "batch-book").object == newBook
                        && storage::readRecord(batch.directory, "reading-speed",
                                               batch.readingSpeed())
                                        .object
                                == newSpeed,
                "Successful activity commits both records");
        storage::checkpointProfile();
        require(!storage::profileHasUnsyncedWrites(),
                "Lifecycle checkpoint syncs prior NORMAL commits");
        storage::closeProfile();
    }
    const storage::Paths paths{ root.path() };
    documentCacheMigration();
    require(paths.documentCache() == root.path() + "/.cache"
                    && storage::Paths{}.documentCache().isEmpty(),
            "Blaze uses the original Kobo cache directory");
    const QString identity = "file:///books/invented.epub";
    QJsonObject state;
    state["schema"] = 1;
    state["book"] = identity;
    state["position"] = QStringLiteral("/body/section[2]/p[4]/text().12");
    state["font_face"] = QStringLiteral("Publisher");
    state["font_pixels"] = 41;
    state["dictionary_id"] = QStringLiteral("custom-fr");
    state["nickel_progress"] = qt::object({ { "location", "native-position" }, { "percent", 24 } });
    state["future_optional"] = qt::array({ 1, false, qt::object({ { "note", "Preserve me" } }) });
    state["literal"] = QString(QChar(0xfeff)) + QString::fromUtf8("é") + QChar(0) + "tail";
    const QString markedField = QString(QChar(0xfeff)) + "field";
    state[markedField] = QString(2, QChar(0xfeff)) + "value";
    state["null"] = QJsonValue();
    require(storage::writeJson(paths.bookState(identity), state), "Legacy book fixture");
    const auto original = bytes(paths.bookState(identity));
    require(QDir().mkpath(paths.previews()), "Legacy preview directory");
    const auto legacyPreview = paths.previews() + '/' + QString(64, 'a') + ".png";
    QImage preview(16, 16, QImage::Format_RGB32);
    preview.fill(Qt::white);
    require(preview.save(legacyPreview, "PNG"), "Legacy preview fixture");
    const auto retiredInspection = root.filePath("reopen-layout.json");
    const QByteArray oldVerdict = R"({"version":1})";
    write(retiredInspection, oldVerdict);
    require(storage::prepareProfile(paths), "Import complete profile");
    require(QFileInfo::exists(retiredInspection) && bytes(retiredInspection) == oldVerdict,
            "Profile preparation moved or removed the retired inspection cache");
    require(!QFile::exists(legacyPreview), "Profile preparation left a legacy preview");
    require(storage::readBookState(paths, identity).object == state, "Imported state changed");
    const auto backup =
            root.path() + "/migration-backup/" + QFileInfo(paths.bookState(identity)).fileName();
    require(!QFile::exists(paths.bookState(identity)) && bytes(backup) == original,
            "Import backup changed");
    auto edited = state;
    edited["position"] = QStringLiteral("/body/p[50]");
    require(storage::writeBookState(paths, identity, edited), "Save database checkpoint");
    execute(root.path(),
            "CREATE TRIGGER unchanged_checkpoint BEFORE UPDATE ON book_state BEGIN SELECT RAISE(ABORT,'unchanged'); END");
    require(storage::writeBookState(paths, identity, edited),
            "Unchanged JSON checkpoint rewrote its row");
    execute(root.path(), "DROP TRIGGER unchanged_checkpoint");
    edited["position"] = QStringLiteral("/body/p[51]");
    require(storage::writeBookState(paths, identity, edited), "Update one JSON checkpoint");
    require(rawValue(root.path(), "SELECT count(*) FROM book_state").toInt() == 1
                    && rawValue(root.path(), "SELECT revision FROM book_state").toInt() == 2,
            "Book state is not one JSON row per book");
    write(paths.bookState(identity), original);
    require(storage::readBookState(paths, identity).object == edited,
            "Stale JSON replaced a newer checkpoint");
    auto choice = edited;
    choice["position"] = "/stale";
    choice["dictionary_id"] = "chosen";
    require(storage::writeBookDictionaryChoice(paths, identity, choice),
            "Save a dictionary choice");
    auto selected = edited;
    selected["dictionary_id"] = "chosen";
    require(storage::readBookState(paths, identity).object == selected,
            "Dictionary choice replaced the reading position");
    require(storage::writeBookCheckpoint(paths, identity, edited)
                    && storage::writeReadingActivity(paths, identity, edited, {}, {}),
            "Save reading snapshots that predate the dictionary choice");
    require(storage::readBookState(paths, identity).object == selected,
            "A stale position snapshot replaced the selected dictionary");
    require(storage::writeBookDictionaryChoice(paths, identity, edited)
                    && storage::writeBookCheckpoint(paths, identity, selected)
                    && storage::readBookState(paths, identity).object == edited,
            "A stale position snapshot restored a cleared dictionary choice");
    {
        // Either snapshot can be full when a dictionary choice and a checkpoint overlap.
        auto full = edited;
        full.remove("dictionary_id");
        full["page_estimate"] =
                QJsonObject{ { "version", 1 },
                             { "read", QJsonArray{ QJsonArray{ 0, 15, 20, 34, 41, 52 } } } };
        full["extra"] = "";
        const auto room =
                storage::maxJsonBytes - QJsonDocument(full).toJson(QJsonDocument::Compact).size();
        full["extra"] = QString(room, 'x');
        auto expected = selected;
        expected["extra"] = full.value("extra");
        expected["page_estimate"] = QJsonObject{ { "version", 1 } };
        require(storage::writeBookState(paths, identity, full),
                "Fill a book record with an estimate");
        require(storage::writeBookDictionaryChoice(paths, identity, choice)
                        && storage::readBookState(paths, identity).object == expected,
                "A full stored estimate blocked a dictionary change");
        full["position"] = "/body/p[52]";
        expected["position"] = full.value("position");
        require(storage::writeReadingActivity(paths, identity, full, {}, {})
                        && storage::readBookState(paths, identity).object == expected,
                "A full activity snapshot lost the new position or dictionary choice");
        full["dictionary_id"] = "another";
        expected["dictionary_id"] = "another";
        require(storage::writeBookDictionaryChoice(paths, identity, full)
                        && storage::readBookState(paths, identity).object == expected,
                "A full reader snapshot blocked a dictionary change");
    }
    {
        // A native unread reset is the exception: the reader's record
        // replaces the stored one, so the choice comes from the reader's record.
        const ReadingProgress reading{ identity, "native-position", 1000, 1, true };
        auto stored = edited;
        stored["dictionary_id"] = "chosen";
        stored["nickel_progress"] = reading.json();
        require(storage::writeBookState(paths, identity, stored),
                "Save a book in progress with a dictionary choice");
        auto unread = reading;
        unread.status = 0;
        unread.location.clear();
        unread.modified = 0;
        auto reset = qt::object({ { "book", identity }, { "nickel_progress", unread.json() } });
        require(storage::writeBookCheckpoint(paths, identity, reset)
                        && storage::readBookState(paths, identity).object == reset,
                "An unread reset kept the stored dictionary choice over the reader's record");
        require(storage::writeBookState(paths, identity, stored), "Restore the book in progress");
        reset["dictionary_id"] = "chosen";
        require(storage::writeBookCheckpoint(paths, identity, reset)
                        && storage::readBookState(paths, identity).object == reset,
                "An unread reset lost the reader's dictionary choice");
    }
    require(storage::writeBookState(paths, identity, qt::object({ { "book", identity } }))
                    && storage::readBookState(paths, identity).object
                            == qt::object({ { "book", identity } }),
            "Mark unread retained old settings or position");
    execute(root.path(),
            "CREATE TRIGGER fail_checkpoint BEFORE UPDATE ON book_state BEGIN SELECT RAISE(ABORT,'test'); END");
    require(!storage::writeBookState(paths, identity, edited)
                    && storage::readBookState(paths, identity).object
                            == qt::object({ { "book", identity } }),
            "Failed write changed state");
    execute(root.path(), "DROP TRIGGER fail_checkpoint");
    auto oversized = edited;
    oversized["large"] = QString(int(storage::maxJsonBytes), 'x');
    require(!storage::writeBookState(paths, identity, oversized)
                    && storage::readBookState(paths, identity).object
                            == qt::object({ { "book", identity } }),
            "Oversized book state replaced saved data");
    QTemporaryDir invalidPayload;
    require(storage::writeBookState(storage::Paths{ invalidPayload.path() }, identity, state),
            "Initialize damaged JSON fixture");
    execute(invalidPayload.path(), "UPDATE book_state SET payload='{broken'");
    require(storage::readBookState(storage::Paths{ invalidPayload.path() }, identity).status
                            == ReadStatus::Invalid
                    && !storage::writeBookState(storage::Paths{ invalidPayload.path() }, identity,
                                                edited),
            "Damaged database JSON was overwritten");
    const auto broken = paths.bookState("broken");
    write(broken, "{ invalid");
    require(storage::readBookState(paths, "broken").status == ReadStatus::Invalid
                    && !storage::writeBookState(paths, "broken",
                                                qt::object({ { "book", "broken" } }))
                    && bytes(broken) == "{ invalid",
            "Malformed input was replaced");
    const auto future = paths.bookState("future");
    require(storage::writeJson(future, qt::object({ { "book", "future" }, { "schema", 99 } })),
            "Future fixture");
    const auto futureBytes = bytes(future);
    require(storage::readBookState(paths, "future").status == ReadStatus::Unsupported
                    && !storage::writeBookState(paths, "future",
                                                qt::object({ { "book", "future" } }))
                    && bytes(future) == futureBytes,
            "Future book format was changed");
    require(storage::writeJson(paths.preferences(),
                               qt::object({ { "bionic_reading", "bold" },
                                            { "smooth_images", true },
                                            { "last_header_footer", "alternative_b" },
                                            { "inherit_header_footer", true },
                                            { "heavier_interface_text", true },
                                            { "native_hide_status_bar", false },
                                            { "pin_stats", true },
                                            { "hide_tab_labels", true },
                                            { "columns", 2 },
                                            { "column_spacing", 20 },
                                            { "word_spacing", 17 },
                                            { "private_optional", "keep" } })),
            "Settings fixture");
    const auto clean = storage::readPreferences(paths.preferences());
    require(clean.status == ReadStatus::Ok && clean.object.value("schema") == 1
                    && clean.object.value("bold_reading").toString() == "bold"
                    && clean.object.value("header_footer").toString() == "alternative_b"
                    && clean.object.value("default_menu_view").toString() == "stats"
                    && clean.object.value("hide_tab_labels") == true
                    && clean.object.value("private_optional").toString() == "keep"
                    && !clean.object.contains("word_spacing")
                    && !clean.object.contains("smooth_images")
                    && !clean.object.contains("bionic_reading")
                    && !clean.object.contains("native_hide_status_bar")
                    && !clean.object.contains("pin_stats") && !clean.object.contains("columns"),
            "Settings cleanup lost intent");
    require(storage::readJson(paths.preferences()) == clean.object,
            "Clean settings were not persisted");
    // Only the final compact UTF-8 bytes decide if a settings file fits.
    {
        const auto path = paths.directory + "/bounded-preferences.json";
        auto object = clean.object;
        const auto fill = [&] {
            object["padding"] = QString::fromUtf8("é");
            const auto used = QJsonDocument(object).toJson(QJsonDocument::Compact).size();
            object["padding"] =
                    object["padding"].toString() + QString(storage::maxSettingsBytes - used, 'x');
            return QJsonDocument(object).toJson(QJsonDocument::Compact);
        };
        const auto exact = fill();
        require(exact.size() == storage::maxSettingsBytes && storage::writePreferences(path, object)
                        && storage::readPreferencesOnly(path).object == object,
                "A full compact settings file must survive reload");
        object["padding"] = object["padding"].toString() + 'x';
        require(!storage::writePreferences(path, object) && bytes(path) == exact,
                "An oversized preference edit replaced the old settings");
        object = {};
        const auto legacy = fill();
        write(path, legacy);
        require(storage::readPreferences(path).status == ReadStatus::Ok && bytes(path) == legacy,
                "A growing settings migration replaced a readable legacy file");
    }
    const auto known = qt::object({ { "old", true }, { "choice", 1 } });
    auto withNewField = known;
    withNewField["future"] = 7;
    auto savedPreferences = clean.object;
    savedPreferences["private_optional"] = withNewField;
    require(storage::writePreferences(paths.preferences(), savedPreferences)
                    && storage::updatePreferences(
                            paths.preferences(), qt::object({ { "private_optional", known } }),
                            qt::object(
                                    { { "private_optional", qt::object({ { "choice", 2 } }) } })),
            "Apply an edit based on earlier settings");
    require(storage::readJson(paths.preferences()).value("private_optional").toObject()
                    == qt::object({ { "choice", 2 }, { "future", 7 } }),
            "Editing an older settings snapshot lost a new field or restored a removed one");
    for (bool enabled : { false, true }) {
        require(storage::writePreferences(paths.preferences(),
                                          qt::object({ { "turn_off_wifi_on_open", enabled } }))
                        && storage::readPreferences(paths.preferences())
                                        .object.value("turn_off_wifi_on_open")
                                == QJsonValue(enabled),
                "Wi-Fi power saver choice did not survive a reload");
    }
    require(storage::writeJson(paths.preferences(),
                               qt::object({ { "schema", 1 }, { "turn_off_wifi_on_open", 1 } })),
            "Wi-Fi power saver fixture");
    require(!storage::readPreferences(paths.preferences()).object.contains("turn_off_wifi_on_open")
                    && !storage::readJson(paths.preferences()).contains("turn_off_wifi_on_open"),
            "Invalid Wi-Fi power saver setting was not removed");
    // Rendering: a file from an older build has no choice and opens as Fast.
    // A saved choice survives the round trip with the other preferences.
    require(storage::writeJson(paths.preferences(),
                               qt::object({ { "schema", 1 }, { "dark_mode", true } })),
            "Rendering fixture");
    const auto older = storage::readPreferences(paths.preferences());
    require(older.status == ReadStatus::Ok && !older.object.contains(renderingMode::preferenceKey)
                    && renderingMode::fromPreferences(older.object) == renderingMode::Mode::Hybrid,
            "Preferences without Rendering did not use Hybrid");
    for (const auto mode : { renderingMode::Mode::Accurate, renderingMode::Mode::Fast,
                             renderingMode::Mode::Hybrid }) {
        auto next = older.object;
        next[renderingMode::preferenceKey] = renderingMode::value(mode);
        require(storage::writePreferences(paths.preferences(), next),
                "Rendering choice was not saved");
        const auto saved = storage::readPreferences(paths.preferences()).object;
        // A saved Fast opens as Hybrid: Settings does not offer it for now.
        const auto opens = mode == renderingMode::Mode::Fast ? renderingMode::Mode::Hybrid : mode;
        require(renderingMode::fromPreferences(saved) == opens
                        && saved.value(renderingMode::preferenceKey).toString()
                                == renderingMode::value(mode)
                        && saved.value("dark_mode") == true,
                "Rendering choice did not round-trip with the other preferences");
    }
    require(storage::writeJson(paths.preferences(),
                               qt::object({ { "schema", 1 },
                                            { "rendering_mode", "chapter" },
                                            { "hybrid_pagination", "unknown" } })),
            "Invalid rendering fixture");
    const auto invalid = storage::readPreferences(paths.preferences()).object;
    require(!invalid.contains(renderingMode::paginationKey)
                    && renderingMode::pagination(invalid) == renderingMode::Pagination::Default,
            "Invalid page counting choice must fall back to Default");
    require(!invalid.contains(renderingMode::preferenceKey), "Invalid Rendering value was kept");
    write(paths.preferences(), "{\"schema\":99,\"new_option\":true}");
    const auto settingsBytes = bytes(paths.preferences());
    require(storage::readPreferences(paths.preferences()).status == ReadStatus::Unsupported
                    && !storage::writePreferences(paths.preferences(), {})
                    && bytes(paths.preferences()) == settingsBytes,
            "Future settings were overwritten");
    QTemporaryDir interrupted;
    const storage::Paths retry{ interrupted.path() };
    require(storage::readRecord(retry.directory, "initialize", {}).status == ReadStatus::Missing,
            "Initialize retry profile");
    require(storage::writeJson(retry.bookState(identity), state), "Interrupted import fixture");
    execute(retry.directory,
            "CREATE TRIGGER fail_import BEFORE INSERT ON book_state BEGIN SELECT RAISE(ABORT,'test'); END");
    require(storage::readBookState(retry, identity).status == ReadStatus::DatabaseError
                    && QFile::exists(retry.bookState(identity)),
            "Failed import removed its source");
    execute(retry.directory, "DROP TRIGGER fail_import");
    write(retry.directory + "/migration-backup", "Blocked archive");
    require(storage::readBookState(retry, identity).object == state
                    && QFile::exists(retry.bookState(identity)),
            "Archive failure prevented a committed import");
    require(storage::writeBookState(retry, identity, edited), "Edit after interrupted archive");
    require(QFile::remove(retry.directory + "/migration-backup")
                    && storage::readBookState(retry, identity).object == edited
                    && !QFile::exists(retry.bookState(identity)),
            "Retry imported stale data or failed to finish cleanup");
    write(retry.directory + "/unknown.json", "Do not touch");
    require(storage::prepareProfile(retry)
                    && bytes(retry.directory + "/unknown.json") == "Do not touch",
            "Cleanup changed an unrecognized file");
    require(QDir().mkpath(retry.directory + "/diagnostics"), "Diagnostic directory fixture");
    write(retry.directory + "/diagnostics/events.jsonl", "New session\n");
    write(retry.directory + "/events.jsonl", "Previous session\n");
    require(storage::prepareProfile(retry) && !QFile::exists(retry.directory + "/events.jsonl")
                    && bytes(retry.directory + "/diagnostics/events.jsonl") == "New session\n"
                    && bytes(retry.directory + "/migration-backup/diagnostics/events.jsonl")
                            == "Previous session\n",
            "Startup log prevented cleanup or replaced previous diagnostics");
    QTemporaryDir beta3;
    const storage::Paths oldPaths{ beta3.path() };
    qputenv("KOBALT_ANNOTATIONS_SQLITE", "0");
    BookmarkStore oldMarks(oldPaths.annotations(), "native-beta3", {}, "Invented book");
    const Bookmark mark{ "/body/p[3]", "First chapter", "An invented passage",
                         QDateTime::currentDateTimeUtc() };
    oldMarks.setBookmarks({ mark });
    require(oldMarks.save(), "Beta 3 bookmark fixture");
    qputenv("KOBALT_ANNOTATIONS_SQLITE", "1");
    require(storage::writeJson(oldPaths.bookState("native-beta3"),
                               qt::object({ { "schema", 1 },
                                            { "book", "native-beta3" },
                                            { "position", mark.position },
                                            { "font_pixels", 39 } })),
            "Beta 3 reading fixture");
    require(storage::prepareProfile(oldPaths) && !QFile::exists(oldMarks.folder()),
            "Beta 3 profile cleanup");
    require(storage::profileTransaction(beta3.path(),
                                        [&](QSqlDatabase &db) {
                                            QSqlQuery query(db);
                                            return query.exec("PRAGMA user_version") && query.next()
                                                    && query.value(0).toInt() == 4;
                                        }),
            "Beta 3 migration did not create SQLite schema version 4");
    BookmarkStore newMarks(oldPaths.annotations(), "native-beta3", {}, "Invented book",
                           oldPaths.database());
    require(newMarks.load() && newMarks.bookmarks().size() == 1
                    && newMarks.bookmarks().first().position == mark.position
                    && storage::readBookState(oldPaths, "native-beta3").object.value("font_pixels")
                            == 39
                    && storage::prepareProfile(oldPaths),
            "Beta 3 bookmark or settings lost on retry");
    // One old file that cannot be imported stays where it is. The other books still open.
    const auto damaged = oldPaths.annotations() + "/interrupted";
    require(QDir().mkpath(damaged), "Interrupted folder fixture");
    storage::ProfileRecovery partial;
    require(storage::prepareProfile(oldPaths, &partial),
            "One damaged old file blocked the profile");
    require(!partial.failed() && !partial.recovered() && partial.skipped.size() == 1
                    && partial.skipped.first().endsWith("interrupted") && QDir(damaged).exists()
                    && storage::readBookState(oldPaths, "native-beta3").object.value("position")
                            == mark.position,
            "A damaged old file was lost, not reported, or changed a healthy book");
    storage::ProfileRecovery again;
    require(partial.importFailed && storage::prepareProfile(oldPaths, &again)
                    && again.skipped.size() == 1 && !again.importFailed,
            "The notice about a damaged old file is missing or returns at each start");
    require(QDir(damaged).removeRecursively(), "Remove the interrupted folder");
    QTemporaryDir editions;
    const storage::Paths editionPaths{ editions.path() };
    const QString editedIdentity = "file:///books/changed.epub";
    qputenv("KOBALT_ANNOTATIONS_SQLITE", "0");
    for (const char version : { 'a', 'b' }) {
        BookmarkStore old(editionPaths.annotations(), editedIdentity, QByteArray(64, version),
                          "Changed book");
        auto entry = mark;
        entry.excerpt = version == 'a' ? "Newest saved edition" : "Older saved edition";
        old.setBookmarks({ entry });
        require(old.save(), "Edition fixture");
        // Alphabetical traversal imports the newer source first.
        struct utimbuf stamp{ 1600000000, version == 'a' ? 1600000200 : 1600000100 };
        require(::utime(QFile::encodeName(old.folder() + "/bookmarks.json").constData(), &stamp)
                        == 0,
                "Set edition chronology");
    }
    qputenv("KOBALT_ANNOTATIONS_SQLITE", "1");
    require(storage::prepareProfile(editionPaths), "Import saved editions");
    BookmarkStore changed(editionPaths.annotations(), editedIdentity, QByteArray(64, 'c'),
                          "Changed book", editionPaths.database());
    require(changed.load() && changed.bookmarks().size() == 1
                    && changed.bookmarks().first().excerpt == "Newest saved edition",
            "Bulk migration chose an edition by traversal order instead of source chronology");
    QTemporaryDir unsupportedDatabase;
    execute(unsupportedDatabase.path(), "PRAGMA user_version=1");
    const auto unsupportedBytes = bytes(unsupportedDatabase.path() + "/kobalt.sqlite");
    require(storage::readBookState(storage::Paths{ unsupportedDatabase.path() }, "new").status
                            == ReadStatus::DatabaseError
                    && bytes(unsupportedDatabase.path() + "/kobalt.sqlite") == unsupportedBytes,
            "Unsupported SQLite schema was changed");
    QTemporaryDir partialDatabase;
    execute(partialDatabase.path(), "DROP TABLE library_folders");
    const auto partialBytes = bytes(partialDatabase.path() + "/kobalt.sqlite");
    require(storage::readBookState(storage::Paths{ partialDatabase.path() }, "new").status
                            == ReadStatus::DatabaseError
                    && bytes(partialDatabase.path() + "/kobalt.sqlite") == partialBytes,
            "Partial schema was repaired or replaced");
    QTemporaryDir futureDatabase;
    execute(futureDatabase.path(), "PRAGMA user_version=5");
    const auto futureDatabaseBytes = bytes(futureDatabase.path() + "/kobalt.sqlite");
    require(storage::readBookState(storage::Paths{ futureDatabase.path() }, "new").status
                            == ReadStatus::DatabaseError
                    && bytes(futureDatabase.path() + "/kobalt.sqlite") == futureDatabaseBytes,
            "Future SQLite schema was changed");
    {
        // Profile preparation moves unusable saved data into backups/ and
        // starts again from defaults. The backups keep the original bytes.
        QTemporaryDir recovery;
        const storage::Paths recover{ recovery.path() };
        const QString backups = recovery.path() + "/backups/";
        execute(recovery.path(), "PRAGMA user_version=5");
        write(recover.preferences(), "{\"schema\":1,");
        write(recover.syncAccount(), "{\"schema\":3,\"server\":\"https://sync.invented\"}");
        const auto settingsBytes = bytes(recover.preferences());
        const auto accountBytes = bytes(recover.syncAccount());
        const auto databaseBytes = bytes(recover.database());
        storage::ProfileRecovery result;
        require(storage::prepareProfile(recover, &result) && result.settings && result.syncAccount
                        && result.database && !result.failed() && result.backups.size() == 3,
                "Unusable saved data was not moved aside");
        require(bytes(backups + "reader-settings.json.corrupted.bak") == settingsBytes
                        && bytes(backups + "kosync.json.bak") == accountBytes
                        && bytes(backups + "kobalt.sqlite.bak") == databaseBytes,
                "A backup changed the original bytes or got the wrong name");
        const auto defaults = storage::readJsonFile(recover.preferences());
        require(defaults.status == ReadStatus::Ok
                        && defaults.object
                                == QJsonObject{ { "schema", 1 },
                                                { "sleep_defaults_migrated", true } }
                        && sleep::mode(defaults.object) == sleep::Mode::Cover
                        && sleep::tile(defaults.object) == sleep::Tile::Bookmark
                        && !QFile::exists(recover.syncAccount()),
                "Recovery did not start again from defaults");
        require(storage::writeBookState(recover, "fresh", { { "book", "fresh" } }),
                "The new database is not usable");
        const QByteArray basicAccount =
                R"({"schema":2,"server":"https://sync.invented","username":"reader","key":"Basic cmVhZGVyOnNlY3JldA==","device_id":"fixture","automatic":true})";
        write(recover.syncAccount(), basicAccount);
        result = {};
        require(storage::prepareProfile(recover, &result) && !result.recovered()
                        && bytes(recover.syncAccount()) == basicAccount,
                "Supported account schema was moved aside");
        // A second failure keeps the first backup and preserves the log.
        storage::closeProfile();
        write(recover.preferences(), "[]");
        write(recover.database(), QByteArray(4096, 'x'));
        write(recover.database() + "-wal", "log");
        write(recover.database() + "-journal", "journal");
        write(recover.database() + "-shm", "shared");
        result = {};
        require(storage::prepareProfile(recover, &result) && result.settings && result.database
                        && bytes(backups + "reader-settings.json.corrupted.bak") == settingsBytes
                        && bytes(backups + "reader-settings.json.corrupted.2.bak") == "[]",
                "A second backup replaced the first");
        require(bytes(backups + "kobalt.sqlite.corrupted.bak") == QByteArray(4096, 'x')
                        && bytes(backups + "kobalt.sqlite.corrupted.bak-wal") == "log"
                        && bytes(backups + "kobalt.sqlite.corrupted.bak-journal") == "journal"
                        && bytes(backups + "kobalt.sqlite.corrupted.bak-shm") == "shared",
                "A damaged database was not moved aside");
        storage::closeProfile();
        // Settings without a schema are older settings, not damaged ones.
        write(recover.preferences(), "{\"dark_mode\":true}");
        result = {};
        require(storage::prepareProfile(recover, &result) && !result.settings
                        && storage::readPreferences(recover.preferences()).object.value("dark_mode")
                                == true,
                "Older settings were moved aside");
        storage::closeProfile();
        // A backup that cannot be written leaves the original in place.
        QTemporaryDir blocked;
        const storage::Paths stuck{ blocked.path() };
        write(blocked.path() + "/backups", "not a folder");
        write(stuck.preferences(), "{");
        result = {};
        require(!storage::prepareProfile(stuck, &result)
                        && result.problem == storage::ProfileRecovery::Problem::Storage
                        && !result.settings && bytes(stuck.preferences()) == "{",
                "A failed backup was not reported, or moved the original");
        // A folder that cannot be synced still holds the backup, so its name is reported.
        QTemporaryDir unsynced;
        const storage::Paths moved{ unsynced.path() };
        const auto folder = unsynced.path() + "/backups";
        write(moved.preferences(), "{");
        require(QDir().mkpath(folder)
                        && QFile::setPermissions(folder,
                                                 QFileDevice::WriteOwner | QFileDevice::ExeOwner),
                "Make the backup folder unreadable");
        result = {};
        const bool prepared = storage::prepareProfile(moved, &result);
        QFile::setPermissions(
                folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        storage::closeProfile();
        require(prepared && result.settings && result.backups.size() == 1
                        && bytes(unsynced.path() + '/' + result.backups.first()) == "{",
                "Damaged settings were moved without naming the backup");
        // A file that cannot be read stops preparation without changes.
        QTemporaryDir unreadable;
        const storage::Paths locked{ unreadable.path() };
        write(locked.preferences(), "{\"schema\":1}");
        require(QFile::setPermissions(locked.preferences(), QFileDevice::WriteOwner),
                "Make settings unreadable");
        result = {};
        require(!storage::prepareProfile(locked, &result)
                        && result.problem == storage::ProfileRecovery::Problem::Storage
                        && !QFileInfo::exists(unreadable.path() + "/backups"),
                "Unreadable settings were not reported, or were moved");
        QFile::setPermissions(locked.preferences(),
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        storage::closeProfile();
    }

#ifndef KOBALT_TEST_NO_LIBRARY
    QTemporaryDir catalogue;
    const QByteArray legacyCatalogue = R"({"schema":1,
        "folders":[{"key":"/invented","label":"Invented books"}],
        "books":[{"key":"/invented/river.epub","folder":"/invented","name":"river.epub",
                  "title":"The Copper River","author":"Robin Example","series_index":2.5,
                  "opened":1792849147000,"percent":43,"mark":"finished"}],
        "settings":{"sort":"author","hide_finished":true,"view":"list","cover_size":"small",
                    "check_at_start":false}})";
    write(catalogue.filePath("library.json"), legacyCatalogue);
    library::Index imported;
    require(imported.loadDatabase(catalogue.path()), "Import legacy catalogue");
    const auto book = imported.books.value("/invented/river.epub");
    require(book.key == "/invented/river.epub" && book.folder == "/invented"
                    && book.name == "river.epub" && book.title == "The Copper River"
                    && book.author == "Robin Example" && book.seriesIndex == 2.5
                    && book.opened == 1792849147000 && book.percent == 43
                    && book.mark == library::Book::Mark::Finished && !book.finished && !book.hidden
                    && book.cover.isEmpty() && book.series.isEmpty() && book.size == 0
                    && book.modified == 0 && book.added == 0 && book.metadata == 0
                    && imported.settings.sort == library::Sort::Author
                    && imported.settings.hideFinished && !imported.settings.checkAtStart
                    && imported.settings.coverSize == library::CoverSize::Small
                    && imported.settings.view == library::View::List
                    && !QFile::exists(catalogue.path() + "/library.json")
                    && bytes(catalogue.filePath("migration-backup/library.json"))
                            == legacyCatalogue,
            "Catalogue import changed books or preferences");
    imported.books[book.key].percent = 81;
    require(imported.saveDatabase(catalogue.path()), "Save catalogue update");
    library::Index reopened;
    require(reopened.loadDatabase(catalogue.path()) && reopened.books.value(book.key).percent == 81,
            "Catalogue update lost");
    execute(catalogue.path(),
            "CREATE TRIGGER unchanged_book BEFORE INSERT ON library_books BEGIN SELECT RAISE(ABORT,'duplicate'); END");
    require(reopened.saveDatabase(catalogue.path()), "Unchanged catalogue rewrote every book");
    execute(catalogue.path(), "DROP TRIGGER unchanged_book");
    reopened.books.clear();
    require(reopened.saveDatabase(catalogue.path()), "Remove catalogue book");
    require(imported.loadDatabase(catalogue.path()) && imported.books.isEmpty(),
            "Removed book reimported");
    execute(catalogue.path(), "PRAGMA user_version=99");
    const auto databaseBytes = bytes(catalogue.path() + "/kobalt.sqlite");
    require(!imported.loadDatabase(catalogue.path())
                    && bytes(catalogue.path() + "/kobalt.sqlite") == databaseBytes,
            "Future database was modified");

#endif
    return 0;
}
