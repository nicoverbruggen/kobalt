#pragma once

namespace kobalt {
class ReadingPage;

namespace kindle {
class Window;
bool checkLibraryInput(Window &window);
bool requestLibraryExit(Window &window);
bool checkReaderInput(Window &window, ReadingPage &page);
} // namespace kindle
} // namespace kobalt
