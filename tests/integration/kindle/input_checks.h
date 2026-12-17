#pragma once

class QString;

namespace kobalt {
class ReaderWindow;
class ReaderRefreshPage;

namespace kindle {
class Window;
bool checkLibraryInput(Window &window);
bool checkLibrarySleep(Window &window, const QString &book);
bool checkLibraryRescan(Window &window, const QString &book);
bool requestLibraryExit(Window &window);
bool openReaderSettings(ReaderWindow &reader);
bool checkReaderRotation(Window &window, ReaderRefreshPage &page);
bool checkReaderInput(Window &window);
} // namespace kindle
} // namespace kobalt
