#pragma once

// Only the desktop probe links these overrides. Exercise the worker's real
// error paths without filling the disk or changing a mount.
namespace kobalt::update::storageIO {
inline int fstatvfs(int fd, struct statvfs *space)
{
    if (::fstatvfs(fd, space) != 0)
        return -1;
    const auto fault = qgetenv("KOBALT_TEST_FAULT");
    if (fault == "read-only")
        space->f_flag |= ST_RDONLY;
    struct stat stale;
    if (fault == "full"
        || (fault == "retry"
            && (!::fstatat(fd, "incoming/stale", &stale, 0)
                || !::fstatat(fd, ".preparing/stale", &stale, 0)))) {
        space->f_bavail = 0;
    } else if (fault == "small") {
        space->f_frsize = 1;
        space->f_bavail = 4 * 1024 * 1024 + 4096;
    }
    return 0;
}

inline int rename(const char *from, const char *to)
{
    const auto fault = qgetenv("KOBALT_TEST_FAULT");
    if (fault == "rename") {
        errno = EIO;
        return -1;
    }
    if (fault == "corrupt" && ::truncate(from, 0) != 0)
        qFatal("Could not truncate test file");
    return ::rename(from, to);
}

inline int fsync(int fd)
{
    if (qgetenv("KOBALT_TEST_FAULT") == "sync") {
        errno = EIO;
        return -1;
    }
    return ::fsync(fd);
}
} // namespace kobalt::update::storageIO
