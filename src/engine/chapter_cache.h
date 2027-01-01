#pragma once
#include <QString>

namespace kobalt {
// Engine worker only. An empty temporary path looks up a completed conversion.
QString chapterCacheFile(const QString &directory, const QByteArray &digest,
                         const QString &temporary, qint64 size);
} // namespace kobalt
