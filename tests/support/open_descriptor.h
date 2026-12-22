#pragma once

#include <QFile>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kobalt::test {
inline bool closeOnExec(int fd)
{
    const int flags = ::fcntl(fd, F_GETFD);
    return flags >= 0 && (flags & FD_CLOEXEC);
}

// Find the descriptor that keeps a fixture's inode alive between operations.
inline int openDescriptor(const QString &path)
{
    struct stat expected{}, current{};
    if (::stat(QFile::encodeName(path).constData(), &expected) != 0)
        return -1;
    const auto limit = ::sysconf(_SC_OPEN_MAX);
    for (int fd = 0; fd < limit; ++fd) {
        if (::fstat(fd, &current) == 0 && current.st_dev == expected.st_dev
            && current.st_ino == expected.st_ino)
            return fd;
    }
    return -1;
}
} // namespace kobalt::test
