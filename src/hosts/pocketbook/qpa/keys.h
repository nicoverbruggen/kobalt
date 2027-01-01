#pragma once

#include <Qt>
#include <inkview.h>

namespace pocketbook {
// Extended InkView events carry Linux EV_KEY codes. Never fall back to IV_KEY
// for unknown codes: for example, Linux R and IV_KEY_LEFT are both 19.
inline int extendedKey(int code)
{
    switch (code) {
    case 103:
        return Qt::Key_Up;
    case 104: // Page Up
    case 165: // Previous Song
        return Qt::Key_F21;
    case 105:
        return Qt::Key_Left;
    case 106:
        return Qt::Key_Right;
    case 108:
        return Qt::Key_Down;
    case 109: // Page Down
    case 163: // Next Song
        return Qt::Key_F22;
    case 114:
        return Qt::Key_VolumeDown;
    case 115:
        return Qt::Key_VolumeUp;
    default:
        return Qt::Key_unknown;
    }
}

inline int qtKey(int type, int key)
{
    if (type == EVT_KEYPRESS_EXT || type == EVT_KEYRELEASE_EXT || type == EVT_KEYREPEAT_EXT)
        return extendedKey(key);
    switch (key) {
    case IV_KEY_PREV:
    case IV_KEY_PREV2:
        return Qt::Key_PageUp;
    case IV_KEY_NEXT:
    case IV_KEY_NEXT2:
        return Qt::Key_PageDown;
    case IV_KEY_PLUS:
        return Qt::Key_VolumeUp;
    case IV_KEY_MINUS:
        return Qt::Key_VolumeDown;
    case IV_KEY_LEFT:
        return Qt::Key_Left;
    case IV_KEY_RIGHT:
        return Qt::Key_Right;
    case IV_KEY_UP:
        return Qt::Key_Up;
    case IV_KEY_DOWN:
        return Qt::Key_Down;
    case IV_KEY_OK:
        return Qt::Key_Return;
    case IV_KEY_MENU:
        return Qt::Key_Menu;
    case IV_KEY_BACK:
        return Qt::Key_Escape;
    default:
        return Qt::Key_unknown;
    }
}
} // namespace pocketbook
