#pragma once

#include <Qt>

namespace kobalt::pocketbook {
enum class PageKeys { Unknown, None, Side, Bottom };

inline int physicalPageKey(PageKeys layout, int direction)
{
    return (direction > 0) == (layout == PageKeys::Side) ? Qt::Key_F23 : Qt::Key_F24;
}

// Remote keys keep a fixed direction regardless of the physical button layout.
inline int remotePageDirection(int key)
{
    switch (key) {
    case Qt::Key_F21: // Remote Page Up
    case Qt::Key_Left:
    case Qt::Key_Up:
    case Qt::Key_VolumeUp:
        return -1;
    case Qt::Key_F22: // Remote Page Down
    case Qt::Key_Right:
    case Qt::Key_Down:
    case Qt::Key_VolumeDown:
        return 1;
    default:
        return 0;
    }
}

inline int readerPageDirection(PageKeys layout, int key)
{
    // Leave Page Up and Page Down to the PocketBook window. It identifies the physical
    // button before the reader looks up its saved action.
    switch (key) {
    case Qt::Key_F23:
    case Qt::Key_F24:
        return key == physicalPageKey(layout, 1) ? 1 : -1;
    default:
        return 0;
    }
}
} // namespace kobalt::pocketbook
