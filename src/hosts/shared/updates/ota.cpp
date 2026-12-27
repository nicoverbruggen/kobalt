#include "ota.h"
#include "publication/zip_directory.h"
#include "publication/zip_resource.h"
#include "support/main_thread.h"
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <QStorageInfo>
#include <dirent.h>
#include <signal.h>
#include <sys/file.h>
#include <unistd.h>

namespace kobalt::readerota {
namespace {
constexpr qint64 mib = 1024 * 1024;

QString targetName(Target target)
{
    return target == Target::Kindle ? QStringLiteral("kindle") : QStringLiteral("pocketbook");
}

QString format(Target target)
{
    return targetName(target) + "-v1";
}

bool slotName(const QString &name)
{
    return name == "a" || name == "b";
}

struct Folder
{
    explicit Folder(const QString &path) : dir(opendir(QFile::encodeName(path))) { }

    ~Folder()
    {
        if (dir)
            closedir(dir);
    }

    Folder(const Folder &) = delete;
    Folder &operator=(const Folder &) = delete;

    bool lock() const { return dir && flock(dirfd(dir), LOCK_EX) == 0; }

    bool sync() const { return dir && fsync(dirfd(dir)) == 0; }

    DIR *dir;
};

// The state file is the only publication point. Never infer the active
// reader from directories left behind by a cancelled or interrupted write.
struct State
{
    QString current, pending;
    int build = 0, next = 0, writer = 0, trying = 0;
    QString boot;

    bool read(const Installation &app)
    {
        QFile file(app.directory() + "/state");
        if (!file.exists()) {
            build = app.base;
            // Do not reclaim an unknown directory or guess which runtime
            // last opened the profile if the journal has been lost.
            // QSaveFile may have left its first temporary file behind.
            for (const auto &name :
                 QDir(app.directory())
                         .entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
                if (!name.startsWith("state."))
                    return false;
            return true;
        }
        if (QFileInfo(file).isSymLink() || !file.open(QFile::ReadOnly) || file.size() > 1024)
            return false;
        const auto obj = QJsonDocument::fromJson(file.readAll()).object();
        current = obj["current"].toString();
        pending = obj["pending"].toString();
        build = obj["build"].toInt(-1);
        next = obj["next"].toInt(-1);
        boot = obj["boot"].toString();
        writer = obj["writer"].toInt(-1);
        trying = obj["trying"].toInt(-1);
        return obj["current"].isString() && obj["pending"].isString()
                && (current.isEmpty() ? build == app.base : slotName(current) && build > app.base)
                && (pending.isEmpty() ? next == 0 && writer == 0 && trying == 0
                                      : slotName(pending) && current != pending && next > build
                                    && writer > 0 && trying >= 0);
    }

    bool write(const Installation &app) const
    {
        mainthread::blocking("Publish reader update state");
        QSaveFile file(app.directory() + "/state");
        const auto bytes = QJsonDocument(QJsonObject{ { "current", current },
                                                      { "build", build },
                                                      { "pending", pending },
                                                      { "next", next },
                                                      { "writer", writer },
                                                      { "boot", boot },
                                                      { "trying", trying } })
                                   .toJson();
        return file.open(QFile::WriteOnly) && file.write(bytes) == bytes.size() && file.flush()
                && fsync(file.handle()) == 0 && file.commit() && Folder(app.directory()).sync();
    }

    void clearPending()
    {
        pending.clear();
        next = writer = trying = 0;
    }
};

// A PID alone can belong to a zombie or an unrelated process after reuse.
// Linux field 22 counts ticks since boot. The comm field can contain spaces
// and parentheses, so count fields from the final closing parenthesis.
QString processIdentity(int pid, Target target)
{
#ifdef Q_OS_LINUX
    // PocketBook replaces the running image. Use the thread-group leader for both
    // the owner and outside observers. Kindle launches a separate selector.
    // The executable can change during handoff. Its own view of /proc/PID/stat
    // can report the new image's start time instead of the leader's birth.
    const auto path = target == Target::PocketBook ? QStringLiteral("/proc/%1/task/%1/stat")
                                                   : QStringLiteral("/proc/%1/stat");
    QFile stat(path.arg(pid));
    if (!stat.open(QFile::ReadOnly))
        return {};
    const auto line = stat.read(4096);
    const auto end = line.lastIndexOf(')');
    const auto fields = line.mid(end + 2).split(' ');
    if (end < 0 || fields.size() < 20 || fields[0] == "Z" || fields[0] == "X")
        return {};
    bool valid = false;
    fields[19].toULongLong(&valid);
    if (!valid)
        return {};
    QFile file("/proc/sys/kernel/random/boot_id");
    const auto boot = file.open(QFile::ReadOnly) ? file.read(64).trimmed() : QByteArray();
    return QString::fromLatin1(boot + ':' + fields[19]);
#else
    Q_UNUSED(target);
    return QString::number(pid);
#endif
}

bool alive(int pid, const QString &identity, Target target)
{
    return pid > 0 && !identity.isEmpty() && (kill(pid, 0) == 0 || errno != ESRCH)
            && processIdentity(pid, target) == identity;
}

bool validPath(const QString &name)
{
    static const QRegularExpression invalid(QStringLiteral(R"([\\:*?"<>|\x00-\x1f])"));
    for (const auto &part : name.split('/'))
        if (part.isEmpty() || part.endsWith('.') || part.endsWith(' ')
            || invalid.match(part).hasMatch())
            return false;
    return true;
}

bool extract(QFile &archive, const QDir &dest, const Release &release, Target target,
             const Progress &progress)
{
    zip::Directory directory;
    if (!zip::readDirectory(archive, directory) || directory.count > 4096)
        return false;
    const auto &entries = directory.entries;
    const bool kindle = target == Target::Kindle;
    const QString prefix =
            kindle ? QStringLiteral("kobalt/") : QStringLiteral("applications/kobalt/");
    const QStringList roots = { "assets",        "bin", "bin-armhf", "plugins",
                                "plugins-armhf", "lib", "lib-armhf" };
    QSet<QString> files, folders{ dest.path() };
    ZipResourceIndex index;
    qint64 remaining = qMin<qint64>(512 * mib, QStorageInfo(dest).bytesAvailable() - 8 * mib);
    // Count only the payload we install. The USB launchers stay in place.
    QStringList payload;
    qint64 total = 0;
    int offset = 0;
    for (int i = 0; i < directory.count; ++i) {
        if (QThread::currentThread()->isInterruptionRequested() || entries.size() - offset < 46
            || zip::field<quint32>(entries, offset) != 0x02014b50)
            return false;
        const auto size = zip::field<quint32>(entries, offset + 24);
        const auto length = zip::field<quint16>(entries, offset + 28);
        const auto mode = zip::field<quint32>(entries, offset + 38) >> 16;
        const auto raw = entries.mid(offset + 46, length);
        offset += 46 + length + zip::field<quint16>(entries, offset + 30)
                + zip::field<quint16>(entries, offset + 32);
        if (offset > entries.size())
            return false;
        const auto name = QString::fromUtf8(raw);
        if (!name.startsWith(prefix) || name.endsWith('/'))
            continue;
        const auto path = name.mid(prefix.size());
        // The installed Kindle launcher and supervisor remain the bootstrap.
        if (kindle && path.startsWith("launcher/"))
            continue;
        const auto root = path.section('/', 0, 0);
        const bool allowed = kindle ? root == "assets" || path.startsWith("runtime/kindle-armhf/")
                        || path.startsWith("runtime/kindle-softfp/")
                                    : roots.contains(root);
        if (name.toUtf8() != raw || !validPath(path) || !allowed
            || ((mode & 0170000) && (mode & 0170000) != 0100000)
            || files.contains(path.toCaseFolded()) || total + size > remaining)
            return false;
        files.insert(path.toCaseFolded());
        payload.append(path);
        total += size;
    }
    if (offset != entries.size())
        return false;
    qint64 written = 0;
    if (progress)
        progress(UpdateStep::Unpack, 0, total);
    for (const auto &path : payload) {
        if (QThread::currentThread()->isInterruptionRequested())
            return false;
        ZipResource stream;
        QFile file(dest.filePath(path));
        if (!stream.open(archive, prefix + path, index, remaining) || stream.size() > remaining
            || !dest.mkpath(QFileInfo(file).path())
            || !file.open(QFile::WriteOnly | QFile::NewOnly))
            return false;
        for (auto part = path.lastIndexOf('/'); part >= 0; part = path.left(part).lastIndexOf('/'))
            folders.insert(dest.filePath(path.left(part)));
        while (stream.valid() && !stream.finished()) {
            const auto bytes = stream.next();
            if (QThread::currentThread()->isInterruptionRequested()
                || file.write(bytes) != bytes.size())
                return false;
            written += bytes.size();
            if (progress)
                progress(UpdateStep::Unpack, written, total);
        }
        if (!stream.valid() || file.size() != stream.size() || !file.flush()
            || ((path.endsWith("/kobalt") || (kindle && path.contains("/bin/kobalt-")))
                && !QFileInfo(file).isExecutable()
                && !file.setPermissions(file.permissions() | QFileDevice::ExeOwner))
            || fsync(file.handle()) != 0)
            return false;
        remaining -= stream.size();
    }
    if (progress)
        progress(UpdateStep::Install, 0, 0);
    for (const auto &folder : folders)
        if (QThread::currentThread()->isInterruptionRequested() || !Folder(folder).sync())
            return false;
    if (kindle) {
        for (const auto &abi : { "kindle-armhf", "kindle-softfp" }) {
            const QDir runtime(dest.filePath(QStringLiteral("runtime/") + abi));
            for (const auto &path :
                 { "bin/kobalt", "bin/qt.conf", "bin/kobalt-device-info", "bin/kobalt-power-bridge",
                   "bin/kobalt-repaint", "lib/libQt6Core.so.6", "plugins/platforms/libqkindle.so",
                   "plugins/sqldrivers/libqsqlite.so", "plugins/tls/libqopensslbackend.so" })
                if (QFileInfo(runtime.filePath(path)).size() <= 0)
                    return false;
        }
    } else {
        for (const QString &suffix : { QString(), QStringLiteral("-armhf") }) {
            for (const auto &path :
                 { "bin%1/kobalt", "bin%1/qt.conf", "lib%1/libQt6Core.so.6",
                   "plugins%1/platforms/libqpocketbook.so", "plugins%1/sqldrivers/libqsqlite.so",
                   "plugins%1/tls/libqopensslbackend.so" })
                if (QFileInfo(dest.filePath(QString::fromLatin1(path).arg(suffix))).size() <= 0)
                    return false;
        }
    }
    QFile file(dest.filePath("assets/manifest.json"));
    if (!file.open(QFile::ReadOnly) || file.size() > 65536)
        return false;
    const auto manifest = QJsonDocument::fromJson(file.readAll()).object();
#ifdef KOBALT_READER_TRIAL_CA
    constexpr bool trial = true;
#else
    constexpr bool trial = false;
#endif
    if (!trial && manifest["readerTrial"].toBool())
        return false;
    if (!kindle
        && (manifest["readerTrial"].toBool() != trial
            || manifest["pocketbookRestart"].toInt() != 1))
        return false;
    return manifest["readerOta"].toString() == format(target)
            && manifest["buildNumber"].toInt() == release.build
            && manifest["version"].toString() == release.version;
}
} // namespace

bool selectRelease(const QByteArray &json, UpdateChannel channel, int installed, Release &result,
                   Target target)
{
    result = {};
    const auto feed = QJsonDocument::fromJson(json).object();
    if (feed.isEmpty() || !feed["packages"].isObject() || channel == UpdateChannel::Trial)
        return false;
    static const QRegularExpression tag(QStringLiteral(
            "\\Av[0-9]+\\.[0-9]+(?:\\.[0-9]+)?(?:-(alpha|beta|RC|nightly)\\.[0-9]+)?\\z"));
    static const QRegularExpression digest(QStringLiteral("\\A[0-9a-f]{64}\\z"));
    for (const QString &suffix : { QString(), QStringLiteral("Beta"), QStringLiteral("Nightly") }) {
        if ((suffix == "Beta" && channel == UpdateChannel::Stable)
            || (suffix == "Nightly" && channel != UpdateChannel::Nightly))
            continue;
        const auto item = feed.value(targetName(target) + suffix).toObject();
        if (!item.contains("ota"))
            continue;
        const auto ota = item["ota"].toObject();
        if (ota["format"].toString() != format(target))
            continue;
        const auto version = item["version"].toString();
        const auto match = tag.match(version);
        const auto sha = item["sha256"].toString();
        const auto size = item["size"].toInteger();
        const auto build = ota["buildNumber"].toInt();
        const auto file = item["file"].toString();
        const auto variant = suffix.isEmpty() ? QString() : "-" + suffix.toLower();
        if (!match.hasMatch() || !digest.match(sha).hasMatch() || build < 1 || size <= 0
            || size > 256 * mib
            || file != "kobalt-" + targetName(target) + "-universal" + variant + "-" + sha + ".zip")
            return false;
        if (build <= qMax(installed, result.build)
            || (channel == UpdateChannel::Stable && !match.captured(1).isEmpty())
            || (channel != UpdateChannel::Nightly && match.captured(1) == "nightly"))
            continue;
        result = { version, build, size, sha.toLatin1(), file };
    }
    return true;
}

QString Installation::profile() const
{
    return home.filePath(target == Target::Kindle ? QStringLiteral("data")
                                                  : QStringLiteral("profile"));
}

QString Installation::directory() const
{
    return home.filePath(QStringLiteral(".ota-%1").arg(base));
}

QString Installation::runtime() const
{
    return slot.isEmpty() ? home.absolutePath() : directory() + "/" + slot;
}

bool selectRuntime(const Installation &base, QString &slot, int *build, bool restarting)
{
    mainthread::blocking("Select reader runtime at startup");
    slot.clear();
    if (build)
        *build = base.base;
    if (!QFileInfo::exists(base.directory()))
        return !restarting;
    QDeadlineTimer deadline(10000);
    bool waiting = false;
    while (!deadline.hasExpired()) {
        if (waiting)
            QThread::msleep(25);
        Folder folder(base.directory());
        State state;
        if (QFileInfo(base.directory()).isSymLink() || !folder.lock() || !state.read(base))
            return false;
        slot = state.current;
        if (build)
            *build = state.build;
        if (state.pending.isEmpty())
            return !restarting;
        if (restarting
            && (state.writer != getpid() || state.trying || state.current != base.slot
                || state.build != base.installed || !alive(state.writer, state.boot, base.target)))
            return false;
        if (!restarting && !state.trying && alive(state.writer, state.boot, base.target)) {
            if (state.writer == getpid())
                return true;
            // The socket closes before the writer process exits. Release the
            // directory lock and retry instead of launching the stale runtime.
            waiting = true;
            continue;
        }
        if (state.trying && !alive(state.trying, state.boot, base.target)) {
            state.clearPending();
            return state.write(base);
        }
        slot = state.pending;
        if (build)
            *build = state.next;
        if (state.trying)
            return true;
        state.boot = processIdentity(getpid(), base.target);
        state.trying = getpid();
        return !state.boot.isEmpty() && state.write(base);
    }
    return false;
}

// Manual installations can change the bootstrap build without changing the
// profile. Keep the last confirmed build with the profile, outside all slots.
bool checkProfile(const Installation &app, bool &record)
{
    QFile file(app.profile() + "/.reader-build");
    record = true;
    if (!file.exists())
        return true;
    if (QFileInfo(file).isSymLink() || !file.open(QFile::ReadOnly) || file.size() > 64) {
        qCritical("Cannot read the reader profile marker (.reader-build)");
        return false;
    }
    const auto numbers = file.readAll().split(' ');
    if (numbers.size() != 2) {
        qCritical("Invalid reader profile marker (.reader-build)");
        return false;
    }
    const int base = numbers.first().toInt(), build = numbers.last().toInt();
    if (base < 1 || build < base || app.installed < build
        || (base != app.base && (!app.slot.isEmpty() || app.base < build))) {
        qCritical("Reader build %d cannot open profile marked %d %d", app.installed, base, build);
        return false;
    }
    record = app.installed != build || app.base != base;
    return true;
}

namespace {
bool acceptRuntime(const Installation &app, bool &promoted)
{
    if (!QFileInfo::exists(app.directory()))
        return app.slot.isEmpty() && app.installed == app.base;
    Folder folder(app.directory());
    State state;
    if (QFileInfo(app.directory()).isSymLink() || !folder.lock() || !state.read(app))
        return false;
    if (state.current == app.slot)
        return state.build == app.installed && state.pending.isEmpty();
    // Two launches can race between exec and claimProfile. Only the owner
    // gets here, and it may differ from the first process that tried the slot.
    if (state.pending != app.slot || state.next != app.installed || !state.trying)
        return false;
    state.current = app.slot;
    state.build = app.installed;
    state.clearPending();
    promoted = state.write(app);
    return promoted;
}

bool removeSlot(QDir dir)
{
    if (QFileInfo(dir.path()).isSymLink())
        return false;
    if (!dir.exists())
        return true;
    for (const auto &file :
         dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
        if (QThread::currentThread()->isInterruptionRequested() || file.isSymLink())
            return false;
        if (file.isDir() ? !removeSlot(QDir(file.filePath())) : !QFile::remove(file.filePath()))
            return false;
    }
    return dir.rmdir(dir.absolutePath());
}

bool writableSlot(const Installation &app, State &state)
{
    Folder folder(app.directory());
    if (QFileInfo(app.directory()).isSymLink() || !folder.lock() || !state.read(app)
        || state.current != app.slot || state.build != app.installed || !state.pending.isEmpty())
        return false;
    return QFileInfo::exists(app.directory() + "/state") || state.write(app);
}

QString inactiveSlot(const Installation &app)
{
    return app.slot == "a" ? QStringLiteral("b") : QStringLiteral("a");
}
} // namespace

bool confirm(const Installation &app, bool *updated)
{
    mainthread::blocking("Confirm reader runtime before opening profile");
    if (updated)
        *updated = false;
    if (app.base < 1 || app.installed < app.base) {
        qCritical("Invalid reader build numbers (%d, %d)", app.base, app.installed);
        return false;
    }
    bool record = false;
    if (!checkProfile(app, record))
        return false;
    bool promoted = false;
    if (!record) {
        if (acceptRuntime(app, promoted))
            return true;
        qCritical("Reader runtime does not match the saved update state");
        return false;
    }
    const auto profile = app.profile();
    if (!app.home.mkpath(profile)) {
        qCritical("Cannot create the reader profile directory");
        return false;
    }
    const auto bytes = QByteArray::number(app.base) + " " + QByteArray::number(app.installed);
    QSaveFile file(profile + "/.reader-build");
    // Prepare the marker before promoting the runtime. Publish it only after
    // promotion. A crash between renames retries this build before DB access.
    const bool ready = file.open(QFile::WriteOnly) && file.write(bytes) == bytes.size()
            && file.flush() && fsync(file.handle()) == 0 && acceptRuntime(app, promoted)
            && file.commit() && Folder(profile).sync();
    if (!ready)
        qCritical(
                "Cannot confirm reader build %d. Check the update state and free space for .reader-build.",
                app.installed);
    if (updated)
        *updated = ready && promoted;
    return ready;
}

// Only the process that claimed this trial may abandon it. Once the journal
// has advanced, retry that runtime even if the profile marker write failed.
bool abortTrial(const Installation &trial, QString &previous)
{
    mainthread::blocking("Recover PocketBook runtime before opening profile");
    Folder folder(trial.directory());
    State state;
    if (QFileInfo(trial.directory()).isSymLink() || !folder.lock() || !state.read(trial)
        || state.trying != getpid() || !alive(state.trying, state.boot, trial.target)
        || state.pending != trial.slot || state.next != trial.installed)
        return false;
    previous = state.current;
    state.clearPending();
    return state.write(trial);
}

QString Installation::downloadPath() const
{
    return home.filePath(QStringLiteral(".ota-download.part"));
}

bool reclaim(const Installation &app)
{
    mainthread::blocking("Reclaim interrupted reader staging");
    // The profile owner runs one download at a time. Recover its space after a hard stop.
    const QFileInfo partial(app.downloadPath());
    if (partial.isSymLink()
        || (partial.exists() && (!partial.isFile() || !QFile::remove(partial.filePath()))))
        return false;
    State state;
    return !QFileInfo::exists(app.directory())
            || (writableSlot(app, state)
                && removeSlot(QDir(app.directory() + "/" + inactiveSlot(app))));
}

bool stage(const Installation &app, QFile &archive, const Release &release,
           const Progress &progress)
{
    mainthread::blocking("Stage reader update");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (release.build <= app.installed || archive.size() != release.size || !archive.seek(0))
        return false;
    if (progress)
        progress(UpdateStep::Verify, 0, release.size);
    while (!archive.atEnd()) {
        const auto chunk = archive.read(128 * 1024);
        if (chunk.isEmpty() || QThread::currentThread()->isInterruptionRequested())
            return false;
        hash.addData(chunk);
        if (progress)
            progress(UpdateStep::Verify, archive.pos(), release.size);
    }
    State state;
    if (hash.result().toHex() != release.sha256 || !app.home.mkpath(app.directory())
        || !writableSlot(app, state))
        return false;

    // The profile owner runs one download at a time. Never hold the journal
    // lock while extracting: another launcher may need to forward a book.
    QDir dest(app.directory() + "/" + inactiveSlot(app));
    if (!removeSlot(dest) || !dest.mkpath(".")
        || !extract(archive, dest, release, app.target, progress) || !Folder(app.home.path()).sync()
        || QThread::currentThread()->isInterruptionRequested())
        return false;
    if (!Folder(app.directory()).sync() || QThread::currentThread()->isInterruptionRequested())
        return false;
    // The Kindle supervisor selects the pending runtime after the reader exits.
    // PocketBook schedules it from the same process after a successful save.
    return app.target == Target::PocketBook || schedule(app, release.build);
}

bool schedule(const Installation &app, int build)
{
    mainthread::blocking("Schedule reader update");
    Folder folder(app.directory());
    State state;
    if (build <= app.installed || QFileInfo(app.directory()).isSymLink() || !folder.lock()
        || !state.read(app) || state.current != app.slot || state.build != app.installed
        || !state.pending.isEmpty() || QThread::currentThread()->isInterruptionRequested())
        return false;
    state.pending = inactiveSlot(app);
    state.next = build;
    state.writer = getpid();
    state.boot = processIdentity(getpid(), app.target);
    return !state.boot.isEmpty() && state.write(app);
}
} // namespace kobalt::readerota
