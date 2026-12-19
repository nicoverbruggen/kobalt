#pragma once

class QString;

namespace kobalt {
class ReaderWindow;
class ReaderRefreshPage;
struct ReaderIntegrations;

namespace kindle {
class Window;
void checkFolderDictionary(Window &window, const QString &profile,
                           const ReaderIntegrations &integrations);
bool checkLibraryInput(Window &window);
bool checkLibrarySleep(Window &window, const QString &book);
bool checkLibraryRescan(Window &window, const QString &book);
bool requestLibraryExit(Window &window);
bool openReaderSettings(ReaderWindow &reader);
bool checkReaderRotation(Window &window, ReaderRefreshPage &page);
bool checkReaderInput(Window &window);
} // namespace kindle
} // namespace kobalt
