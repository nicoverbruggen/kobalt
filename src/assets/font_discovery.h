#pragma once

#include "font_catalog.h"

namespace kobalt {
// A verified single-face font can join the same family and precedence pass
// as a file inspected by FreeType. A lookup miss uses normal discovery.
struct FontDescription
{
    QString family;
    FontWeightAxis weight;
    FontOpticalSizeAxis opticalSize;
};

using FontLookup = std::function<FontDescription(const QString &)>;
QVector<ReadingFont> discoverReadingFonts(const FontSources &sources,
                                          const ReadingFontInspector &inspect,
                                          const FontLookup &lookup,
                                          QString (*registeredFamily)(FT_FaceRec_ *) = nullptr);
} // namespace kobalt
