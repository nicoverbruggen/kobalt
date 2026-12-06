#pragma once

class QString;

namespace kobalt {
class ReadingPage;

namespace kindle {
class Window;
bool checkLibraryInput(Window &window);
bool checkLibrarySleep(Window &window, const QString &book);
bool requestLibraryExit(Window &window);
bool checkReaderRotation(Window &window, ReadingPage &page);
bool checkReaderInput(Window &window, ReadingPage &page);
} // namespace kindle
} // namespace kobalt
