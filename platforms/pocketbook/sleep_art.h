#pragma once

#include <QString>

namespace kobalt::pocketbook {
enum class ArtworkResult { Failed, Unchanged, Changed };

// Restore an older installation's bitmap only while it is still owned by Kobalt.
ArtworkResult restoreFirmwareArtwork(const QString &target, const QString &backup);
} // namespace kobalt::pocketbook
