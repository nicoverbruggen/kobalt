// Offline package transaction for the core. The caller must stop the reader, close
// its profile writer and exclude USB access before starting this worker process.
// Only the core may populate releases/incoming from a verified package.
#include "transaction.h"
#include "download.h"
#include "stage.h"
#include "storage_check.h"
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QThread>
#include <QTemporaryFile>
#include <QUuid>
#include <QJsonDocument>
#include <QDir>
#include <QList>
#include <QFile>
#include <QSaveFile>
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

    QByteArray releases, current, incoming, rollback, trial, data;
    const Progress &progress;
    Result result{ State::Done, {} };
    int releaseFd = -1;
    quint64 backupBytes = 0;
    bool spaceFor(quint64 bytes);
    bool preflight(quint64 archiveBytes, const std::function<bool()> &available);
    bool readyToRestart(const std::function<bool()> &available, const QString &ticket);
    bool prepare(const std::function<bool()> &available = {});
    bool update(UpdateChannel channel, Operation operation, const QString &confirmation,
                const std::function<bool()> &available);
    bool recover();
    bool migrateProfile();
    bool copyProfile(const QByteArray &scratch);
    bool finishMigration();
    bool startReader();
    bool accept(const QByteArray &token);
};

bool failure(const QByteArray &path)
{
    std::fprintf(stderr, "%s: %s\n", path.constData(), std::strerror(errno));
    return false;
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
bool copyTree(const QByteArray &from, const QByteArray &to,
              const std::function<bool()> &available = {}, quint64 *size = nullptr)
{
    if (available && !available())
        return false;
    struct stat info;
    if (lstat(from.constData(), &info))
        return false;
    if (size) {
        const auto bytes = S_ISREG(info.st_mode) ? quint64(info.st_size) : 0;
        if (bytes > UINT64_MAX - *size)
            return false;
        *size += bytes;
    }
    if (S_ISREG(info.st_mode)) {
        if (size)
            return true;
        QFile source(QFile::decodeName(from)), target(QFile::decodeName(to));
        if (kind(to) != Kind::Missing || !source.open(QIODevice::ReadOnly)
            || !target.open(QIODevice::WriteOnly))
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
    if (!S_ISDIR(info.st_mode) || (!size && mkdir(to.constData(), 0700)))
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
            ok = copyTree(from + '/' + name, to + '/' + name, available, size);
    }
    return closedir(dir) == 0 && ok && (size || syncPath(to));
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

bool Transaction::spaceFor(quint64 bytes)
{
    const State status = bytes > UINT64_MAX - backupBytes
            ? State::NoSpace
            : StorageCheck(releaseFd, releases).check(backupBytes + bytes);
    if (status != State::Done)
        result.state = status;
    return status == State::Done;
}

bool Transaction::preflight(quint64 archiveBytes, const std::function<bool()> &available)
{
    if (progress)
        progress(Phase::Storage, 0, 0);
    if ((available && !available()) || kind(trial) != Kind::Missing || kind(data) != Kind::Directory
        || kind(current + "/package") != Kind::Directory
        || StorageCheck(releaseFd, releases).check() == State::StorageFailed) {
        result.state = State::StorageFailed;
        return false;
    }
    // An interrupted download, unpack or backup can consume the space needed to retry.
    // The offline Prepare operation owns an already staged incoming release.
    if (!discard(releases + "/.preparing") || (available && !available())
        || (archiveBytes && !discard(incoming))) {
        result.state = State::StorageFailed;
        return false;
    }
    // Count the same files the snapshot will copy. The ZIP only gives us
    // the expanded package size once its manifest has been read.
    if (!copyTree(data, {}, available, &backupBytes) || (available && !available())) {
        result.state = State::StorageFailed;
        return false;
    }
    if (!spaceFor(archiveBytes))
        return false;
    if (!StorageCheck(releaseFd, releases).probe()) {
        result.state = State::StorageFailed;
        return false;
    }
    return !available || available();
}

bool Transaction::readyToRestart(const std::function<bool()> &available, const QString &ticket)
{
    const bool ready = (!available || available()) && kind(trial) == Kind::Directory
            && kind(trial + "/attempt") == Kind::Missing
            && kind(current + "/package") == Kind::Directory && kind(incoming) == Kind::Missing
            && kind(rollback + "/package") == Kind::Directory
            && kind(rollback + '/' + snapshot) == Kind::Directory && kind(data) == Kind::Directory;
    if (!ready || (available && !available()))
        return false;
    // Optional, like the last-book cache. The trial directory is new for each
    // installation and leaves this name on either acceptance or rollback.
    if (!ticket.isEmpty() && ticket.size() <= 84) {
        QSaveFile file(QFile::decodeName(trial + "/return-book"));
        const auto bytes = ticket.toLatin1();
        if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size())
            file.commit();
    }
    return (!available || available()) && StorageCheck(releaseFd, releases).finish()
            && (!available || available());
}

bool Transaction::prepare(const std::function<bool()> &available)
{
    const QByteArray scratch = releases + "/.preparing";
    if (kind(trial) != Kind::Missing || kind(current) != Kind::Directory
        || kind(current + "/package") != Kind::Directory || kind(incoming) != Kind::Directory
        || kind(incoming + "/package") != Kind::Directory || kind(data) != Kind::Directory
        || kind(current + '/' + snapshot) != Kind::Missing)
        return false;
    if ((available && !available()) || !spaceFor(0))
        return false;
    if (!discard(releases + "/.recovered") || mkdir(scratch.constData(), 0700))
        return false;
    if (progress)
        progress(Phase::Backup, 0, 0);
    if (!copyTree(data, scratch + '/' + snapshot, available) || !syncPath(scratch)) {
        result.state = State::StorageFailed;
        return false;
    }
    backupBytes = 0;
    if ((available && !available()) || !spaceFor(0) || !discard(rollback)
        || (available && !available()))
        return false;

    // A rename can succeed even when its directory sync fails. Once the trial
    // may exist, keep Kobalt closed and leave recovery to the next normal boot.
    if (!move(scratch, trial)) {
        if (kind(trial) != Kind::Missing)
            result.state = State::RecoveryRequired;
        return false;
    }
    if (progress)
        progress(Phase::Install, 0, 0);
    const auto permitted = [&] { return !available || available(); };
    if (!permitted() || !move(current, rollback) || !permitted()
        || !move(trial + '/' + snapshot, rollback + '/' + snapshot) || !permitted()
        || !move(incoming, current) || !readyToRestart(available, {})) {
        result.state = State::RecoveryRequired;
        return false;
    }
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
#  ifdef KOBALT_OTA_PROBE
    client.useFixture(qgetenv("KOBALT_TEST_PORT").toUShort());
#  else
    client.useDeviceFixture();
#  endif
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
    if (!preflight(release.size, available))
        return false;
    // Keep both temporary paths under the directory preflight reclaims after
    // a process exit. Never guess which files belong to us by their names.
    const QByteArray scratch = releases + "/.preparing";
    if (mkdir(scratch.constData(), 0700)) {
        result.state = State::StorageFailed;
        return false;
    }
    QTemporaryFile archive(QFile::decodeName(scratch + "/.archive-XXXXXX"));
    if (!archive.open())
        return false;
    if (!client.fetch(archive, error, progress)) {
        result.detail = error;
        result.retryDownload = client.transferFailed();
        return false;
    }
    if ((available && !available())
        || !kobalt::update::stagePackage(archive, QFile::decodeName(scratch), release,
                                         installedBuild, error, progress, available,
                                         [this](qint64 bytes) { return spaceFor(bytes); })) {
        result.detail = error;
        return false;
    }
    if ((available && !available()) || !archive.remove() || !move(scratch + "/incoming", incoming)
        || rmdir(scratch.constData()) != 0) {
        result.state = State::StorageFailed;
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
    if (previous == Kind::Directory && kind(rollback + "/package") != Kind::Directory)
        return false;
    // Once the trial ran, userdata can belong to a newer schema. A missing
    // backup is safe only after recovery moved the failed profile aside
    // and restored the snapshot. Check before moving either live directory.
    if (kind(trial + "/attempt") != Kind::Missing) {
        const bool restored = kind(trial + "/failed-release") == Kind::Directory
                && kind(trial + "/failed-profile") == Kind::Directory
                && kind(data) == Kind::Directory;
        if (previous == Kind::Missing) {
            if (!restored)
                return false;
        } else if (!restored && kind(rollback + '/' + snapshot) != Kind::Directory) {
            return false;
        }
    } else if (previous == Kind::Missing && kind(trial + '/' + snapshot) != Kind::Directory
               && kind(trial + "/failed-release") != Kind::Directory
               && kind(trial + "/failed-profile") != Kind::Directory) {
        // Before the first boot, rollback can be absent while the snapshot
        // is still in .trial or after recovery put the old release back.
        // Otherwise current may be the untested reader with no fallback.
        return false;
    }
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
    if (copyProfile(scratch))
        return true;
    // A partial copy would keep the space that a full drive needs.
    discard(scratch);
    return false;
}

bool Transaction::copyProfile(const QByteArray &scratch)
{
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
        // Recovery would move the live release aside. Keep it in place
        // if the fallback disappeared between the restart check and boot.
        if (kind(rollback + "/package") != Kind::Directory)
            return false;
        const auto token = QUuid::createUuid().toString().toLatin1();
        // Even a partial marker means startup must recover on the next attempt.
        const int fd = open(attempt.constData(),
                            O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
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

bool lockReleases(int fd, Operation operation, const std::function<bool()> &available)
{
    // A failed acceptance triggers a reboot and rollback. Give a busy lock
    // one second on the reader worker, but keep other operations fail-fast.
    QElapsedTimer wait;
    wait.start();
    while (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (operation != Operation::Accept || (errno != EWOULDBLOCK && errno != EINTR)
            || wait.elapsed() >= 1000 || (available && !available()))
            return false;
        QThread::msleep(25);
    }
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
    const auto unavailable = operation == Operation::Update ? State::StorageFailed : State::Failed;
    if (kind(base) != Kind::Directory || kind(tx.releases) != Kind::Directory)
        return { unavailable, QStringLiteral("Missing Kobo release directory") };
    const int fd = open(tx.releases.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return { unavailable, QStringLiteral("Cannot open Kobo release directory") };
    bool ok = false;
    if (lockReleases(fd, operation, storageAvailable)) {
        tx.releaseFd = fd;
        switch (operation) {
        case Operation::Check:
        case Operation::Update:
            ok = tx.update(channel, operation, confirmation, storageAvailable);
            break;
        case Operation::Prepare:
            ok = tx.preflight(0, storageAvailable) && tx.prepare(storageAvailable);
            break;
        case Operation::VerifyRestart:
            ok = tx.readyToRestart(storageAvailable, confirmation);
            break;
        case Operation::Start:
            ok = tx.startReader();
            break;
        case Operation::Recover:
            ok = tx.recover();
            break;
        case Operation::Uninstall:
            // Once recovery has moved either directory, finish restoring the
            // release and its profile before an installer can replace the snapshot.
            if (kind(tx.data) != Kind::Directory
                || kind(tx.trial + "/failed-release") != Kind::Missing
                || kind(tx.trial + "/failed-profile") != Kind::Missing)
                ok = tx.recover();
            else
                ok = discard(tx.trial);
            break;
        case Operation::Accept:
            ok = (!storageAvailable || storageAvailable())
                    && StorageCheck(fd, tx.releases).check() != State::StorageFailed
                    && tx.accept(confirmation.toLatin1());
            if (ok && (!storageAvailable || storageAvailable())) {
                const auto path = tx.releases + "/.accepted/return-book";
                QFile file(QFile::decodeName(path));
                if (kind(path) == Kind::File && file.open(QIODevice::ReadOnly) && file.size() <= 84)
                    tx.result.returnTicket = QString::fromLatin1(file.read(85));
            }
            break;
        case Operation::FinishMigration:
            ok = tx.finishMigration();
            break;
        }
    }
    if (close(fd) != 0
        && (tx.result.state == State::Restart || operation == Operation::VerifyRestart))
        return { State::RecoveryRequired, {} };
    if (!ok && tx.result.state == State::Done) {
        tx.result.state = State::Failed;
        if (tx.result.detail.isEmpty())
            tx.result.detail = QStringLiteral("Kobo package transaction failed");
    }
    return tx.result;
}
} // namespace kobalt::update
