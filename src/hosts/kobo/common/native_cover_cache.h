#pragma once
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>

namespace kobalt::nickel {
// Nickel names the two folders after Qt 4's string hash of the image id.
inline QString nativeCoverPath(const QString &imageId, const QString &variant)
{
    if (imageId.isEmpty() || imageId.contains('/') || imageId.contains(QChar::Null))
        return {};
    uint hash = 0;
    for (const char byte : imageId.toUtf8()) {
        hash = (hash << 4) + static_cast<unsigned char>(byte);
        hash ^= (hash & 0xf0000000) >> 23;
        hash &= 0x0fffffff;
    }
    return QStringLiteral("/mnt/onboard/.kobo-images/%1/%2/")
                   .arg(hash & 0xff)
                   .arg((hash & 0xff00) >> 8)
            + imageId + QStringLiteral(" - ") + variant + QStringLiteral(".parsed");
}

// Standalone books do not have a live Nickel volume. Only an exact match
// in the imported library can supply an image id.
inline QString libraryGridCover(const QSqlDatabase &database, const QString &identity)
{
    if (!database.isOpen() || identity.isEmpty())
        return {};
    QSqlQuery query(database);
    if (!query.prepare("SELECT ImageId FROM content WHERE ContentID = ? AND ContentType = 6"))
        return {};
    query.addBindValue(identity);
    if (!query.exec() || !query.next())
        return {};
    return nativeCoverPath(query.value(0).toString(), QStringLiteral("N3_LIBRARY_GRID"));
}
} // namespace kobalt::nickel
