#pragma once
#include "dictionaries/stardict.h"

namespace kobalt::nickel {
// Nickel and the Library share the same folder and storage handoff.
inline FolderDictionaryScan &dictionaryScan()
{
    static FolderDictionaryScan scan(QStringLiteral(KOBALT_CONFIG_DIR "/dictionaries"));
    return scan;
}
} // namespace kobalt::nickel
