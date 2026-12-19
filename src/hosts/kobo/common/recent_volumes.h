#pragma once
#include "book_protection.h"
#include "book_menu.h"
#include "publication/book_provider.h"
#include "local_book_path.h"
#include "native_cover_cache.h"
#include <QSet>
#include <QFileInfo>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>
#include <QVector>

namespace kobalt::nickel {
struct RecentVolume
{
    QString id, title, cover, stamp;
    BookRequest nativeRequest{};
};

// Use the same reading dates as My Books. Removing a book hides only this
// opening, so a later reading in either reader brings the book back.
inline QVector<RecentVolume> recentVolumes(const QSqlDatabase &database, const QString &current,
                                           QJsonObject &dismissed, int capacity,
                                           const QString &target = {}, bool allowNative = false,
                                           const QSet<QString> &skipped = {},
                                           const RememberedBooks &remembered = {})
{
    QVector<RecentVolume> books;
    if (!database.isOpen())
        return books;
    QSqlQuery query(database);
    query.setForwardOnly(true);
    QString sql =
            QStringLiteral("SELECT ContentID,Title,ImageId,DateLastRead,MimeType FROM content "
                           "WHERE ContentType=6 AND ReadStatus IN (1,2) AND DateLastRead<>'' "
                           "AND MimeType IN ('application/epub+zip','application/x-kobo-epub+zip') "
                           "AND COALESCE(Accessibility,0)<>6 AND COALESCE(adobe_location,'')='' "
                           "AND ContentID<>? AND ContentID NOT LIKE '%.txt.epub' ");
    sql += target.isEmpty() ? QStringLiteral("ORDER BY DateLastRead DESC, ContentID")
                            : QStringLiteral("AND ContentID=?");
    if (!query.prepare(sql))
        return books;
    query.addBindValue(current);
    if (!target.isEmpty())
        query.addBindValue(target);
    if (!query.exec())
        return books;
    BookProtectionSchema schema;
    while (books.size() < capacity && query.next()) {
        const auto id = query.value(0).toString();
        const auto stamp = query.value(3).toString();
        if (id.isEmpty() || skipped.contains(id) || dismissed.value(id).toString() == stamp)
            continue;
        const auto local = localReaderBookPath(id);
        const auto path = local.isEmpty() ? downloadedReaderBookPath(id) : local;
        if (path.isEmpty())
            continue;
        const QFileInfo file(path);
        if (!file.isFile() || !file.isReadable()) {
            // A cloud book may simply not be downloaded on this device.
            if (!local.isEmpty() && !file.exists())
                dismissed.insert(id, stamp);
            continue;
        }
        if (remembered && remembered(id, file))
            continue;
        const auto protection = bookProtection(database, id, schema);
        if (protection != BookProtection::None
            && !(allowNative && protection == BookProtection::Kobo))
            continue;
        dismissed.remove(id);
        const auto title = query.value(1).toString().trimmed();
        const auto image =
                nativeCoverPath(query.value(2).toString(), QStringLiteral("N3_LIBRARY_GRID"));
        books.append({ id, title.isEmpty() ? file.completeBaseName() : title, image, stamp });
        if (protection == BookProtection::Kobo)
            books.last().nativeRequest = { path, id, query.value(4).toString(),
                                           BookAccess::Native };
    }
    return books;
}
} // namespace kobalt::nickel
