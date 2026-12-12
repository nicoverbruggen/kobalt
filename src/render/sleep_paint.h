#pragma once

#include "sleep_frame.h"

namespace kobalt::sleep {
// Sample a captured reader overlay without copying or scaling its pixels.
// A missing or translucent capture cannot rule out an image underneath it.
bool needsImageCleanup(const QImage &frame, bool colorDisplay);

// Safe fallback when the book or its chosen design is unavailable.
Snapshot privateSnapshot(QSize size, bool dark = false, bool followReading = false);

// Where a cover fits in `size` without cropping, centred.
QRect coverArea(QSize cover, QSize size);

// Fit without cropping and keep the unused screen area black.
QImage coverBackground(const QImage &cover, QSize size);

// Fit the artwork to the page without changing its aspect ratio.
void drawOverlay(QImage &page, const QImage &overlay);

// Keep the design and anonymous reading statistics, discarding all book pixels
// and identifying metadata. Stock needs a Kobalt fallback to cover Nickel's image.
// A Custom screen keeps its status over the neutral backdrop; its wallpaper
// and PNG are left out.
Snapshot privateSnapshot(QSize size, const QJsonObject &preferences, Snapshot source = {},
                         bool followReading = false, bool poweredOff = false,
                         Design picked = Design::Bookmark);
} // namespace kobalt::sleep
