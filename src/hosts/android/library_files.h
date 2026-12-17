#pragma once
#include "library/library_store.h"
#include <QFile>
#include <QFileInfo>

namespace kobalt::android {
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
