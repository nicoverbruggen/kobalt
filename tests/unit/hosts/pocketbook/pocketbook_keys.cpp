#include "hosts/pocketbook/page_keys.h"
#include "hosts/pocketbook/qpa/keys.h"

int main()
{
    using kobalt::pocketbook::remotePageDirection;
    using pocketbook::qtKey;
    // The 8BitDo Micro sends Left, Right, Page Up and Page Down as 105, 106, 104 and 109.
    for (int type : { EVT_KEYPRESS_EXT, EVT_KEYREPEAT_EXT, EVT_KEYRELEASE_EXT }) {
        if (qtKey(type, 105) != Qt::Key_Left || qtKey(type, 106) != Qt::Key_Right)
            qFatal("Extended arrows must retain their identity in editors");
        if (qtKey(type, 104) != Qt::Key_F21 || qtKey(type, 109) != Qt::Key_F22)
            qFatal("Remote page keys must stay distinct from arrows and physical buttons");
        // BOOX Tappy Multimedia mode reports Next Song and Previous Song.
        if (qtKey(type, 163) != qtKey(type, 109) || qtKey(type, 165) != qtKey(type, 104))
            qFatal("Track keys must follow remote Page Down and Page Up");
        if (qtKey(type, 164) != Qt::Key_unknown)
            qFatal("Play/Pause must not turn pages");
        for (int code : { 105, 104, 103, 115 })
            if (remotePageDirection(qtKey(type, code)) != -1)
                qFatal("Expected an extended previous key for %d", code);
        for (int code : { 106, 109, 108, 114 })
            if (remotePageDirection(qtKey(type, code)) != 1)
                qFatal("Expected an extended next key for %d", code);
        for (int code : { 19, 20, 24, 25, 57 })
            if (qtKey(type, code) != Qt::Key_unknown)
                qFatal("Keyboard input must not trigger native buttons");
    }
    for (int type : { EVT_KEYPRESS, EVT_KEYREPEAT, EVT_KEYRELEASE }) {
        if (qtKey(type, 163) != Qt::Key_unknown || qtKey(type, 165) != Qt::Key_unknown)
            qFatal("Only extended events carry Linux track keys");
        if (qtKey(type, 19) != Qt::Key_Left || qtKey(type, 24) != Qt::Key_PageUp
            || qtKey(type, 25) != Qt::Key_PageDown || qtKey(type, 105) != Qt::Key_unknown)
            qFatal("Native buttons must keep their InkView mappings");
    }
    if (qtKey(EVT_KEYPRESS, IV_KEY_PLUS) != Qt::Key_VolumeUp
        || qtKey(EVT_KEYPRESS, IV_KEY_MINUS) != Qt::Key_VolumeDown)
        qFatal("Volume keys must retain their identity");
    for (int key : { IV_KEY_PLUS, IV_KEY_UP, IV_KEY_LEFT })
        if (remotePageDirection(qtKey(EVT_KEYPRESS, key)) != -1)
            qFatal("Expected a previous page turn");
    for (int key : { IV_KEY_MINUS, IV_KEY_DOWN, IV_KEY_RIGHT })
        if (remotePageDirection(qtKey(EVT_KEYPRESS, key)) != 1)
            qFatal("Expected a next page turn");
    for (int key : { IV_KEY_PREV, IV_KEY_NEXT, IV_KEY_PREV2, IV_KEY_NEXT2, IV_KEY_OK, 0 })
        if (remotePageDirection(qtKey(EVT_KEYPRESS, key)) != 0)
            qFatal("Only remote navigation keys should turn pages directly");
}
