#pragma once

#include "lvfntman.h"

// Metadata for a global, single-face font. The typeface string belongs to the
// inspected face or to the host's static table. No font file is kept open.
struct LVFontMetadata {
    struct Axis {
        bool present;
        float minimum, maximum;
    };
    const char *typeface;
    bool monospace, italic, emojis, math, smallCaps;
    Axis weight, opticalSize, italicAxis, slant, width;
};

// Name used when registering a static width variant or a variable family.
lString8 familyName(FT_FaceRec_ *face);
LVFontMetadata describeFontFace(const LVFontFace &face);
std::shared_ptr<const LVFontFace> makeFontFace(const lString8 &path, const LVFontMetadata &info);
