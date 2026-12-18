#pragma once
#include "transaction.h"
#include <QByteArray>

namespace kobalt::update {
// The caller holds the lock on this open releases directory for the transaction.
class StorageCheck
{
public:
    StorageCheck(int fd, const QByteArray &path) : fd(fd), path(path) { }

    State check(quint64 required = 0) const;
    bool probe() const;
    bool finish() const;

private:
    int fd;
    QByteArray path;
};

bool syncPath(const QByteArray &path);
} // namespace kobalt::update
