#pragma once
#include "library/library_store.h"
#include "publication/book_provider.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>

namespace kobalt::android {
inline QString libraryCachePath(const QString &appData, const library::Book &book)
{
    const auto hash = QCryptographicHash::hash(book.key.toUtf8(), QCryptographicHash::Sha1).toHex();
    // A provider URI can be opaque. Preserve the suffix from the folder listing.
    const auto suffix = BookProviders::builtIn().resolve({ book.name })
            ? QFileInfo(book.name).suffix().toLower()
            : QStringLiteral("epub");
    return appData + "/library-cache/" + QString::fromLatin1(hash) + '.' + suffix;
}

inline bool removeLibraryBook(library::Store &store, const QString &key, const QString &appData)
{
    const auto &books = store.index().books;
    const auto book = books.constFind(key);
    if (book == books.constEnd())
        return true;
    // Only the activity's private imports belong to Kobalt. A folder book
    // stays in its provider even when the user removes its Library entry.
    if (book->folder.isEmpty()) {
        const QFileInfo file(key);
        const auto imports = QFileInfo(appData + "/books").canonicalFilePath();
        if (!imports.isEmpty() && QFileInfo(file.absolutePath()).canonicalFilePath() == imports
            && file.exists() && !QFile::remove(key))
            return false;
    }
    store.removeBook(key);
    return true;
}
} // namespace kobalt::android
