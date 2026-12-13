#pragma once

namespace kobalt {
// Search, Annotate and Bookmarks are tabs only in Zen mode.
enum class NavigationDestination {
    Chapters,
    Seek,
    Text,
    Layout,
    Light,
    Stats,
    Search,
    Annotate,
    Bookmarks
};
} // namespace kobalt
