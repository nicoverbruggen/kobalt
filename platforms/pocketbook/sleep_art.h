#pragma once

#include <QImage>
#include <QString>

namespace kobalt::pocketbook {
enum class ArtworkResult { Failed, Unchanged, Changed };

// Worker only. A null image restores the owner's original file. The backup
// belongs under Kobalt's profile and survives a restart during either change.
ArtworkResult updateFirmwareArtwork(const QString &target, const QString &backup,
                                    const QImage &image, bool color);
} // namespace kobalt::pocketbook
