#pragma once
#include "hosts/file_reader/controller.h"
#include "library/library_store.h"
#include <utility>

namespace kobalt::standalone {
// Android opens a cached file under a separate Library key. Let the controller
// resolve the saved identity of that file, as it does for Kobo's ContentID.
inline void recordLibraryProgress(const FileReaderController &controller, library::Store &store,
                                  QString &openedKey, const QString &openedPath)
{
    if (openedKey.isEmpty())
        return;
    const auto state = controller.savedState(openedPath);
    // setProgress notifies the Library immediately. Consume the key first,
    // even if the record is unavailable and the last known progress must stay.
    const auto key = std::exchange(openedKey, {});
    if (state.isEmpty())
        return;
    const auto progress = library::savedProgress(state);
    store.setProgress(key, progress.percent, progress.finished);
}

inline void recordLibraryProgress(const FileReaderController &controller, library::Store &store,
                                  QString &openedKey)
{
    recordLibraryProgress(controller, store, openedKey, openedKey);
}
} // namespace kobalt::standalone
