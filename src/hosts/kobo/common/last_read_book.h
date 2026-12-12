#pragma once
#include "support/qt_compat.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QVariantMap>
#include <QVariant>

namespace kobalt::nickel {
// Use Nickel's status when its stored percentage still describes an earlier reading.
inline int nativeSleepPercent(const QVariant &status, const QVariant &percent)
{
    bool ok = false;
    const int readingStatus = status.toInt(&ok);
    if (ok && !status.isNull()) {
        if (readingStatus == 2)
            return 100;
        if (readingStatus == 0)
            return 0;
    }
    const int value = percent.toInt(&ok);
    return ok && !percent.isNull() ? qBound(0, value, 100) : -1;
}

// Keep the on-disk [identity, timestamp] token. Nickel has already selected
// the volume. A different book or a missing timestamp cannot validate artwork.
inline QString powerBookToken(const QVariantMap &volume, const QString &book = {})
{
    const auto identity = volume.value("ContentID").toString();
    const auto stamp = volume.value("DateLastRead").toString();
    if (identity.isEmpty() || stamp.isEmpty() || (!book.isEmpty() && book != identity))
        return {};
    return QString::fromUtf8(
            QJsonDocument(qt::array({ identity, stamp })).toJson(QJsonDocument::Compact));
}
} // namespace kobalt::nickel
