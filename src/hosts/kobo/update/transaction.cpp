// Offline package transaction for the core. The caller must stop the reader, close
// its profile writer and exclude USB access before starting this worker process.
// Only the core may populate releases/incoming from a verified package.
#include "transaction.h"
#include "download.h"
#include "stage.h"
#include <QCryptographicHash>
#include <QTemporaryFile>
#include <QUuid>
#include <QJsonDocument>
#include <QDir>
#include <QList>
#include <QFile>
#include <sys/file.h>
#include <algorithm>
#include <iterator>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kobalt::update {
namespace {
// The bootstrap enters recovery from a plugin constructor, before dynamic
// initialization of objects in other translation units is guaranteed.
constexpr char snapshot[] = "userdata_backup";

// Beta 10 and earlier kept the reader profile directly in .adds/kobalt. Only
// these entries belong to it. Dictionaries, sleep images, config.json and
// diagnostics stay at the root, where the reader still reads them.
constexpr const char *legacyProfile[] = {
    "reader-settings.json",  "kobalt.sqlite", "kobalt.sqlite-wal",  "kobalt.sqlite-shm",
    "kobalt.sqlite-journal", "kosync.json",   "reading-speed.json", "last-boot.json",
    "userstyle.css",         "annotations",   "custom-pins",        "backups",
    "migration-backup",
};
// Caches and a lock of the legacy profile. The reader rebuilds them.
constexpr const char *legacyDisposable[] = { ".blaze-cache-v1", ".cache-blaze",
                                             ".reading-history.lock" };
// Published inside the new profile while the root still holds the originals.
constexpr char legacyPending[] = ".legacy-profile-pending";
constexpr char legacyBackup[] = "backups/legacy-profile";

struct Transaction
{
    Transaction(const QByteArray &root, const Progress &progress)
        : releases(root + "/releases"),
          current(releases + "/current"),
          incoming(releases + "/incoming"),
          rollback(releases + "/rollback"),
          trial(releases + "/.trial"),
          data(root + "/userdata"),
          progress(progress)
    {
    }

    const Progress &progress;
    QByteArray releases, current, incoming, rollback, trial, data;
    Result result{ State::Done, {} };
    bool prepare(const std::function<bool()> &available = {});
    bool update(UpdateChannel channel, Operation operation, const QString &confirmation,
                const std::function<bool()> &available);
    bool recover();
    bool migrateProfile();
    bool finishMigration();
    bool startReader();
    bool accept(const QByteArray &token);
};

bool failure(const QByteArray &path)
{
    std::fprintf(stderr, "%s: %s\n", path.constData(), std::strerror(errno));
    return false;
}

bool syncPath(const QByteArray &path)
{
    int fd = open(path.constData(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0)
        return failure(path);
    bool ok = fsync(fd) == 0 || failure(path);
    return close(fd) == 0 ? ok : failure(path);
}

QByteArray parent(const QByteArray &path)
{
    const int slash = path.lastIndexOf('/');
    return slash < 0 ? QByteArray(".") : path.left(slash);
}

enum class Kind { Missing, Directory, File, Invalid };

Kind kind(const QByteArray &path)
{
    struct stat info;
    if (lstat(path.constData(), &info) != 0)
        return errno == ENOENT ? Kind::Missing : Kind::Invalid;
    if (S_ISREG(info.st_mode))
        return Kind::File;
    return S_ISDIR(info.st_mode) ? Kind::Directory : Kind::Invalid;
}

bool move(const QByteArray &from, const QByteArray &to)
{
    if (kind(to) != Kind::Missing)
        return false;
    if (rename(from.constData(), to.constData()) != 0)
        return failure(from);
    return syncPath(parent(to)) && (parent(from) == parent(to) || syncPath(parent(from)));
}

// Enumerate with readdir: an unreadable directory must fail the snapshot, even
// when it happens to be the last directory in a profile.
bool copyTree(const QByteArray &from, const QByteArray &to, const std::function<bool()> &available = {})
{
    if (available && !available())
        return false;
    if (kind(from) == Kind::File) {
        QFile source(QFile::decodeName(from)), target(QFile::decodeName(to));
        if (kind(to) != Kind::Missing || !source.open(QIODevice::ReadOnly) || !target.open(QIODevice::WriteOnly))
            return false;
        QByteArray buffer(64 * 1024, '\0');
        while (!available || available()) {
            const auto n = source.read(buffer.data(), buffer.size());
            if (n == 0)
                return target.flush() && fsync(target.handle()) == 0;
            if (n < 0 || target.write(buffer.constData(), n) != n)
                return false;
        }
        return false;
    }
    if (kind(from) != Kind::Directory || mkdir(to.constData(), 0700))
        return false;
    DIR *dir = opendir(from.constData());
    if (!dir)
        return failure(from);
    bool ok = true;
    while (ok) {
        errno = 0;
        const auto *entry = readdir(dir);
        if (!entry) {
            ok = errno == 0 || failure(from);
            break;
        }
        const QByteArray name(entry->d_name);
        if (name != "." && name != "..")
            ok = copyTree(from + '/' + name, to + '/' + name, available);
    }
    closedir(dir);
    return ok && syncPath(to);
}

bool discard(const QByteArray &path)
{
    if (kind(path) == Kind::Missing)
        return true;
    return kind(path) == Kind::Directory && QDir(QFile::decodeName(path)).removeRecursively()
            && syncPath(parent(path));
}

bool contains(const char *const *begin, const char *const *end, const QByteArray &name)
{
    return std::any_of(begin, end, [&](const char *entry) { return name == entry; });
}

// Per-book JSON files of the oldest betas, named by the SHA-256 of the identity.
bool legacyBookState(const QByteArray &name)
{
    if (name.size() != 64 + 5 || !name.endsWith(".json"))
        return false;
    return std::all_of(name.begin(), name.begin() + 64,
                       [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

bool legacyProfileEntry(const QByteArray &name)
{
    return contains(std::begin(legacyProfile), std::end(legacyProfile), name)
            || legacyBookState(name);
}

bool legacyDisposableEntry(const QByteArray &name)
{
    return contains(std::begin(legacyDisposable), std::end(legacyDisposable), name);
}

// Lists the names in a directory first, so callers can move entries out of it.
bool entries(const QByteArray &path, QList<QByteArray> &names)
{
    DIR *dir = opendir(path.constData());
    if (!dir)
        return failure(path);
    bool ok = true;
    while (true) {
        errno = 0;
        const auto *entry = readdir(dir);
        if (!entry) {
            ok = errno == 0 || failure(path);
            break;
        }
        const QByteArray name(entry->d_name);
        if (name != "." && name != "..")
            names.append(name);
    }
    closedir(dir);
    return ok;
}

bool removeEntry(const QByteArray &path)
{
    if (kind(path) != Kind::File)
        return discard(path);
    if (unlink(path.constData()) != 0)
        return failure(path);
    return syncPath(parent(path));
}

bool Transaction::prepare(const std::function<bool()> &available)
{
    const QByteArray scratch = releases + "/.preparing";
    if (kind(trial) != Kind::Missing || kind(current) != Kind::Directory
        || kind(current + "/package") != Kind::Directory || kind(incoming) != Kind::Directory
        || kind(incoming + "/package") != Kind::Directory || kind(data) != Kind::Directory
        || kind(current + '/' + snapshot) != Kind::Missing)
        return false;
    if (!discard(releases + "/.recovered") || !discard(scratch) || mkdir(scratch.constData(), 0700))
        return false;
    if (progress)
        progress(Phase::Backup, 0, 0);
    if (!copyTree(data, scratch + '/' + snapshot, available) || !syncPath(scratch)
        || (available && !available()) || !discard(rollback))
        return false;
    // From here every exit before acceptance is recoverable by inspecting the
    // completed renames. The old package moves back last during recovery.
    if (move(scratch, trial)) {
        if (progress)
            progress(Phase::Install, 0, 0);
        if (move(current, rollback) && move(trial + '/' + snapshot, rollback + '/' + snapshot)
            && move(incoming, current))
            return true;
    }
    // A rename can succeed before its directory sync fails. Keep the reader
    // stopped until the bootstrap reconciles the published trial.
    if (kind(trial) == Kind::Missing)
        return false;
    result.state = State::Restart;
    return true;
}

bool Transaction::update(UpdateChannel channel, Operation operation, const QString &confirmation,
                         const std::function<bool()> &available)
{
    if (kind(trial) != Kind::Missing || kind(current) != Kind::Directory
        || kind(current + "/version") != Kind::File)
        return false;
    QFile installed(QFile::decodeName(current + "/version"));
    if (!installed.open(QIODevice::ReadOnly) || installed.size() > 128)
        return false;
    const auto version = QString::fromLatin1(installed.readAll().trimmed());
    QFile metadata(QFile::decodeName(current + "/manifest.json"));
    int installedBuild = 0;
    if (metadata.exists()) {
        if (!metadata.open(QIODevice::ReadOnly) || metadata.size() > 1024 * 1024)
            return false;
        const auto document = QJsonDocument::fromJson(metadata.readAll());
        installedBuild = packageBuildNumber(document.object());
        if (!document.isObject() || installedBuild < 0)
            return false;
    }
    kobalt::update::Download client((QT_VERSION >> 16), available);
#ifdef KOBALT_OTA_FIXTURE
    client.useDeviceFixture();
#endif
    kobalt::update::Package release;
    QString error;
    if (!client.check(version, release, error, channel, installedBuild)) {
        result.retryDownload = operation == Operation::Update && client.transferFailed();
        result.detail = error;
        return false;
    }
    if (release.tag.isEmpty()) {
        result.state = State::Current;
        return true;
    }
    const QString digest = release.tag + '/' + QString::number(release.size) + '/'
            + QString::fromLatin1(release.sha256.toHex());
    if (operation == Operation::Check) {
        const auto label = release.buildNumber
                ? QStringLiteral("%1 (build %2)").arg(release.tag).arg(release.buildNumber)
                : release.tag;
        result = { State::Available, label, digest };
        return true;
    }
    if (!confirmation.isEmpty() && confirmation != digest) {
        result.detail = QStringLiteral("The available update changed. Check for updates again.");
        return false;
    }
    QTemporaryFile archive(QFile::decodeName(releases + "/.archive-XXXXXX"));
    if (!archive.open())
        return false;
    if (!client.fetch(archive, error, progress)) {
        result.detail = error;
        result.retryDownload = client.transferFailed();
        return false;
    }
    if (!discard(incoming)
        || !kobalt::update::stagePackage(archive, QFile::decodeName(releases), release,
                                         installedBuild, error, progress, available)) {
        result.detail = error;
        return false;
    }
    if ((available && !available()) || !prepare(available))
        return false;
    result = { State::Restart, release.tag };
    return true;
}

bool Transaction::recover()
{
    if (kind(trial) == Kind::Missing)
        return true;
    if (kind(trial) != Kind::Directory)
        return false;
    const Kind previous = kind(rollback);
    if (previous != Kind::Directory && previous != Kind::Missing)
        return false;
    if (previous == Kind::Directory) {
        if (kind(current) == Kind::Directory && !move(current, trial + "/failed-release"))
            return false;
        const auto backup = rollback + '/' + snapshot;
        const Kind saved = kind(backup);
        if (saved != Kind::Directory && saved != Kind::Missing)
            return false;
        if (saved == Kind::Directory) {
            if (kind(data) == Kind::Directory && !move(data, trial + "/failed-profile"))
                return false;
            if (!move(backup, data))
                return false;
        }
        if (kind(data) != Kind::Directory || !move(rollback, current))
            return false;
    }
    if (kind(current + "/package") != Kind::Directory || kind(data) != Kind::Directory)
        return false;
    // Publish the decision with one rename before cleaning up the failed trial.
    return discard(releases + "/.recovered") && move(trial, releases + "/.recovered");
}

// Run once, before the split reader can open the legacy database. Copy only
// the legacy profile entries and publish the directory after the last file is
// synced. An interrupted copy leaves all originals in place and the next boot
// repeats it. The originals stay until finishMigration().
bool Transaction::migrateProfile()
{
    if (kind(data) != Kind::Missing)
        return kind(data) == Kind::Directory;
    const QByteArray scratch = releases + "/.legacy-profile";
    if (!discard(scratch) || mkdir(scratch.constData(), 0700))
        return false;
    const auto base = parent(data);
    QList<QByteArray> names;
    if (!entries(base, names))
        return false;
    for (const auto &name : names) {
        if (!legacyProfileEntry(name))
            continue;
        const QByteArray dest = name == "reader-settings.json" ? QByteArray("settings.json") : name;
        if (!copyTree(base + '/' + name, scratch + '/' + dest))
            return false;
    }
    const bool leftovers = std::any_of(names.begin(), names.end(), [](const QByteArray &name) {
        return legacyProfileEntry(name) || legacyDisposableEntry(name);
    });
    if (leftovers) {
        QFile pending(QFile::decodeName(scratch + '/' + legacyPending));
        if (!pending.open(QIODevice::WriteOnly) || fsync(pending.handle()) != 0)
            return false;
    }
    return syncPath(scratch) && move(scratch, data);
}

// The reader calls this once it has shown a page from the migrated profile.
// Move the originals into the profile's backups and remove the legacy caches.
// Every step can repeat, so an interrupted cleanup finishes on a later call.
bool Transaction::finishMigration()
{
    const QByteArray pending = data + '/' + legacyPending;
    if (kind(pending) == Kind::Missing)
        return true;
    if (kind(pending) != Kind::File)
        return false;
    const auto base = parent(data);
    QList<QByteArray> names;
    if (!entries(base, names))
        return false;
    const bool moving = std::any_of(names.begin(), names.end(), legacyProfileEntry);
    // Prepare the folders before the first change, so a blocked path changes nothing.
    const QByteArray backups = data + "/backups", target = data + '/' + legacyBackup;
    if (moving) {
        for (const auto &folder : { backups, target }) {
            if (kind(folder) == Kind::Missing) {
                if (mkdir(folder.constData(), 0700) != 0)
                    return failure(folder);
                if (!syncPath(parent(folder)))
                    return false;
            }
            if (kind(folder) != Kind::Directory)
                return false;
        }
    }
    for (const auto &name : names) {
        if (!legacyProfileEntry(name))
            continue;
        // Never replace a file already kept, for example one a user restored.
        QByteArray to = target + '/' + name;
        for (int copy = 2; kind(to) != Kind::Missing; ++copy)
            to = target + '/' + name + '.' + QByteArray::number(copy);
        if (!move(base + '/' + name, to))
            return false;
    }
    for (const auto &name : names) {
        if (legacyDisposableEntry(name) && !removeEntry(base + '/' + name))
            return false;
    }
    if (unlink(pending.constData()) != 0)
        return failure(pending);
    return syncPath(data);
}

// The core calls this before constructing anything from the reader package.
// A new core process which sees an unfinished attempt cannot reuse its token.
bool Transaction::startReader()
{
    if (kind(trial) == Kind::Missing) {
        if (!migrateProfile())
            return false;
        result.state = State::Current;
        return true;
    }
    if (kind(trial) != Kind::Directory)
        return false;
    const QByteArray attempt = trial + "/attempt";
    if (kind(attempt) == Kind::Missing && kind(current) == Kind::Directory
        && kind(current + "/package") == Kind::Directory && kind(rollback) == Kind::Directory
        && kind(rollback + '/' + snapshot) == Kind::Directory && kind(incoming) == Kind::Missing
        && kind(trial + "/failed-release") == Kind::Missing) {
        const auto token = QUuid::createUuid().toString().toLatin1();
        // Even a partial marker means startup must recover on the next attempt.
        const int fd = open(attempt.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (fd < 0)
            return failure(attempt);
        const bool written =
                write(fd, token.constData(), token.size()) == token.size() && fsync(fd) == 0;
        const bool closed = close(fd) == 0;
        if (!written || !closed || !syncPath(trial))
            return false;
        result = { State::Trial, QString::fromLatin1(token) };
        return true;
    }
    if (!recover())
        return false;
    result.state = State::Recovered;
    return true;
}

bool Transaction::accept(const QByteArray &token)
{
    if (token.size() != 38 || kind(trial) != Kind::Directory
        || kind(trial + "/attempt") != Kind::File)
        return false;
    QFile attempt(QFile::decodeName(trial + "/attempt"));
    if (!attempt.open(QIODevice::ReadOnly) || attempt.read(39) != token)
        return false;
    return kind(trial) == Kind::Directory && kind(rollback) == Kind::Directory
            && kind(rollback + '/' + snapshot) == Kind::Directory && kind(incoming) == Kind::Missing
            && kind(current + "/package") == Kind::Directory
            && kind(trial + "/failed-profile") == Kind::Missing && discard(releases + "/.accepted")
            && move(trial, releases + "/.accepted");
}
} // namespace

Result transact(const QString &root, Operation operation, const QString &confirmation,
                const std::function<bool()> &storageAvailable, const Progress &progress,
                UpdateChannel channel)
{
    const auto base = QFile::encodeName(QDir(root).absolutePath());
    Transaction tx(base, progress);
    if (kind(base) != Kind::Directory || kind(tx.releases) != Kind::Directory)
        return { State::Failed, QStringLiteral("Missing Kobo release directory") };
    const int fd = open(tx.releases.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (fd < 0)
        return { State::Failed, QStringLiteral("Cannot open Kobo release directory") };
    bool ok = false;
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
        switch (operation) {
        case Operation::Check:
        case Operation::Update:
            ok = tx.update(channel, operation, confirmation, storageAvailable);
            break;
        case Operation::Prepare:
            ok = tx.prepare(storageAvailable);
            break;
        case Operation::Start:
            ok = tx.startReader();
            break;
        case Operation::Recover:
            ok = tx.recover();
            break;
        case Operation::Accept:
            ok = tx.accept(confirmation.toLatin1());
            break;
        case Operation::FinishMigration:
            ok = tx.finishMigration();
            break;
        }
    }
    close(fd);
    if (!ok) {
        tx.result.state = State::Failed;
        if (tx.result.detail.isEmpty())
            tx.result.detail = QStringLiteral("Kobo package transaction failed");
    }
    return tx.result;
}
} // namespace kobalt::update
