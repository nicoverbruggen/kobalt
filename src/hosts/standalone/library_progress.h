#pragma once
#include "reader.h"
#include "library/library_store.h"
#include <utility>

namespace kobalt::standalone {
// Android opens a cached file under a separate Library key. Let the controller
// resolve the saved identity of that file, as it does for Kobo's ContentID.
inline void recordLibraryProgress(const ReaderController &controller, library::Store &store,
                                  QString &openedKey, const QString &openedPath)
{
    if (openedKey.isEmpty())
        return;
    const auto progress = library::savedProgress(controller.savedState(openedPath));
    // setProgress notifies the Library immediately. Consume the key first.
    store.setProgress(std::exchange(openedKey, {}), progress.percent, progress.finished);
}

inline void recordLibraryProgress(const ReaderController &controller, library::Store &store,
                                  QString &openedKey)
{
    recordLibraryProgress(controller, store, openedKey, openedKey);
}
} // namespace kobalt::standalone
