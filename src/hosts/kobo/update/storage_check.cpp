#include "storage_check.h"
#include <QFile>
#include <QTemporaryDir>
#include <QUuid>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#ifdef KOBALT_OTA_PROBE
#  include "storage_faults.h"
#else
namespace kobalt::update::storageIO {
using ::fstatvfs;
using ::fsync;
using ::rename;
} // namespace kobalt::update::storageIO
#endif

namespace kobalt::update {
namespace {
bool onboardMounted(dev_t device)
{
    struct stat onboard;
    if (stat("/mnt/onboard", &onboard) != 0 || onboard.st_dev != device)
        return false;
    QFile mounts(QStringLiteral("/proc/self/mountinfo"));
    if (!mounts.open(QIODevice::ReadOnly))
        return false;
    // procfs files can report a size of zero even when they have content.
    for (;;) {
        const auto line = mounts.readLine();
        if (line.isEmpty())
            return false;
        const auto fields = line.split(' ');
        if (fields.value(4) == "/mnt/onboard" && fields.value(5).split(',').contains("rw"))
            return true;
    }
}
} // namespace

bool syncPath(const QByteArray &path)
{
    int fd = open(path.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return false;
    const bool ok = storageIO::fsync(fd) == 0;
    return close(fd) == 0 && ok;
}

State StorageCheck::check(quint64 required) const
{
    struct stat pinned, live;
    struct statvfs space;
    if (fstat(fd, &pinned) || lstat(path.constData(), &live) || live.st_dev != pinned.st_dev
        || live.st_ino != pinned.st_ino || storageIO::fstatvfs(fd, &space) || !space.f_frsize
        || (space.f_flag & ST_RDONLY))
        return State::StorageFailed;
    if (path.startsWith("/mnt/onboard/") && !onboardMounted(live.st_dev))
        return State::StorageFailed;

    // Leave space for directory entries, allocation rounding and the next boot.
    constexpr quint64 reserve = 4 * 1024 * 1024;
    const auto block = space.f_frsize;
    const auto blocks = required / block + (required % block != 0);
    const auto margin = 1 + (reserve - 1) / block;
    if (space.f_bavail < margin || blocks > space.f_bavail - margin)
        return State::NoSpace;
    return State::Done;
}

bool StorageCheck::probe() const
{
    QTemporaryDir dir(QFile::decodeName(path) + "/.check-XXXXXX");
    if (!dir.isValid())
        return false;
    const auto first = QFile::encodeName(dir.path() + "/write");
    const auto second = QFile::encodeName(dir.path() + "/read");
    const auto bytes = QUuid::createUuid().toRfc4122();
    QFile out(QFile::decodeName(first));
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.flush()
        || storageIO::fsync(out.handle()) != 0)
        return false;
    out.close();
    if (out.error() != QFile::NoError || storageIO::rename(first.constData(), second.constData())
        || !syncPath(QFile::encodeName(dir.path())))
        return false;
    QFile in(QFile::decodeName(second));
    if (!in.open(QIODevice::ReadOnly) || in.read(bytes.size() + 1) != bytes
        || in.error() != QFile::NoError)
        return false;
    in.close();
    return in.remove() && dir.remove() && storageIO::fsync(fd) == 0;
}

bool StorageCheck::finish() const
{
    return storageIO::fsync(fd) == 0 && check() == State::Done;
}
} // namespace kobalt::update
