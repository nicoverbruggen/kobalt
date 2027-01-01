#pragma once
#include <QFileInfo>

namespace kobalt {
inline QString documentTitle(const QString &path)
{
    const QFileInfo info(path);
    if (path.endsWith(".fb2.zip", Qt::CaseInsensitive))
        return info.fileName().left(info.fileName().size() - 8);
    return info.completeBaseName();
}
} // namespace kobalt
