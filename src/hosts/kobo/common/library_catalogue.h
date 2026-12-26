#pragma once
#include "book_menu.h"
#include "last_read_book.h"
#include "local_book_path.h"
#include "native_cover_cache.h"
#include "native_recent.h"
#include "nickel_database.h"
#include "reader_host_services.h"
#include "library/book_metadata.h"
#include "library/library_store.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>

namespace kobalt::nickel {
inline QImage librarySleepCover(const QString &fullPath, const QString &thumbnail, QSize screen)
{
    const QFileInfo full(fullPath);
    if (!fullPath.isEmpty() && full.isFile() && !full.isSymLink()) {
        const auto cover = readNativeSleepCover(fullPath, screen);
        if (!cover.isNull())
            return cover;
    }
    return thumbnail.isEmpty() ? QImage() : library::readShelfCover(thumbnail);
}

// The scanner and the file filter share one connection for this worker's lifetime.
inline NickelDatabase &libraryDatabase()
{
    thread_local NickelDatabase database;
    return database;
}

inline QVector<library::Scanner::HostBook> catalogueBooks(const QSqlDatabase &database,
                                                          const QString &root, bool allowNative,
                                                          const std::atomic_bool &cancelled)
{
    QVector<library::Scanner::HostBook> books;
    if (!database.isOpen())
        return books;
    QSqlQuery query(database);
    query.setForwardOnly(true);
    if (!query.exec("SELECT ContentID,Title,Attribution,ImageId,MimeType,ReadStatus,"
                    "DateLastRead,___PercentRead,Series,SeriesNumber FROM content "
                    "WHERE ContentType=6 AND MimeType IN "
                    "('application/epub+zip','application/x-kobo-epub+zip') "
                    "AND ContentID NOT LIKE '%.txt.epub' "
                    "AND COALESCE(Accessibility,0)<>6 AND COALESCE(adobe_location,'')=''"))
        return books;
    BookProtectionSchema schema;
    while (!cancelled && query.next()) {
        const auto id = query.value(0).toString();
        const auto local = localReaderBookPath(id);
        const auto path = local.isEmpty() ? downloadedReaderBookPath(id) : local;
        if (!local.isEmpty()) {
            const auto &formats = BookProviders::builtIn();
            const auto *format = formats.resolve({ local });
            if (format && format != formats.resolve({ local, id, query.value(4).toString() }))
                continue;
        }
        if (path.isEmpty() || QDir::cleanPath(path) != path
            || (!local.isEmpty()
                && (!local.startsWith(root + '/')
                    || local.mid(root.size()).contains(QLatin1String("/.")))))
            continue;
        const QFileInfo file(path);
        if (!file.isFile() || !file.isReadable() || file.isSymLink())
            continue;
        const auto protection = bookProtection(database, id, schema);
        if (protection != BookProtection::None
            && !(allowNative && protection == BookProtection::Kobo))
            continue;
        library::Scanner::HostBook match;
        auto &book = match.book;
        book.nativeId = id;
        book.nativeImageId = query.value(3).toString();
        book.key = path;
        book.folder = root;
        book.name = file.fileName();
        book.size = file.size();
        book.modified = file.lastModified().toMSecsSinceEpoch();
        book.added = book.modified;
        book.title = query.value(1).toString().trimmed();
        book.author = query.value(2).toString().trimmed();
        book.series = query.value(8).toString();
        book.seriesIndex = query.value(9).toDouble();
        book.finished = query.value(5).toInt() == 2;
        if (query.value(5).toInt() != 0) {
            const auto time = QDateTime::fromString(query.value(6).toString(), Qt::ISODate);
            book.opened = time.isValid() ? time.toMSecsSinceEpoch() : 1;
            book.percent = qMax(0, nativeSleepPercent(query.value(5), query.value(7)));
        }
        const auto cover = nativeCoverPath(book.nativeImageId, QStringLiteral("N3_LIBRARY_GRID"));
        if (!cover.isEmpty()) {
            const QFileInfo thumbnail(cover);
            if (thumbnail.isFile() && !thumbnail.isSymLink() && thumbnail.size() <= 128 * 1024)
                match.coverPath = cover;
        }
        if (protection == BookProtection::Kobo) {
            // Metadata matching only. Nickel still checks access on every open.
            const BookRequest request{ path, id, query.value(4).toString(), BookAccess::Native };
            match.allowSystemReader = true;
            match.supported = [request] { return bookProviders().resolve(request) != nullptr; };
        }
        books.append(std::move(match));
    }
    if (query.lastError().isValid())
        books.clear();
    return books;
}

inline void configureLibraryCatalogue(library::Store &store)
{
    if (!recentOpeningAvailable())
        return;
    const bool allowNative = readerBrand() == ReaderBrand::Kobo;
    store.setHostCatalogue([allowNative](const std::atomic_bool &cancelled) {
        return catalogueBooks(libraryDatabase().connection(), QStringLiteral("/mnt/onboard"),
                              allowNative, cancelled);
    });
}
} // namespace kobalt::nickel
