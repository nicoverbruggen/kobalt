#pragma once
#include <QString>

namespace kobalt {
// Per-book capabilities. Transport limits affect what can leave the device,
// never what the reader may save in the local profile.
struct AnnotationSyncPolicy
{
    bool syncColors = false;
    bool syncBookmarks = false;
    int passageBytes = 0;
    int bookmarkNameBytes = 0;

    bool acceptsPassage(const QString &value) const
    {
        // Each UTF-16 unit needs at most three UTF-8 bytes.
        return !passageBytes || value.size() <= passageBytes / 3
                || (value.size() <= passageBytes && value.toUtf8().size() <= passageBytes);
    }

    bool acceptsName(const QString &value) const
    {
        return !bookmarkNameBytes || value.toUtf8().size() <= bookmarkNameBytes;
    }
};
} // namespace kobalt
