#include "zip_resource.h"
#include "support/diagnostics.h"
#include <QFile>

namespace kobalt {
bool ZipResource::open(const QString &path, const QString &name, qint64 limit)
{
    ZipResourceIndex index;
    return open(path, name, index, limit);
}

bool ZipResource::open(const QString &path, const QString &name, ZipResourceIndex &index,
                       qint64 limit)
{
    clear();
    auto file = std::make_unique<QFile>(path);
    if (!file->open(QIODevice::ReadOnly)) {
        reportDescriptorExhaustion("book-open");
        return false;
    }
    if (!open(*file, name, index, limit))
        return false;
    ownedFile_ = std::move(file);
    return true;
}
} // namespace kobalt
