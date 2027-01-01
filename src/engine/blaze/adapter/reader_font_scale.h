#pragma once

class ldomDocument;

namespace kobalt {
// The parsed-book property that keeps bodyFontSize() with the markers.
inline constexpr auto bodyFontProperty = "kobalt.body.font.urem256.v2";

// The size of the book's body text in 256ths of the default font, measured
// over the body text that markBodyAlignment() marked. Blaze resolves font
// sizes in this unit when the document has relative font sizes (see
// ldomDocument::setKoblazeRelativeFontSizes()), so the result is exact for
// styles computed that way. Returns 0 when the book has too little body text
// or no size shared by at least half of it. An unstable result depends
// on the current layout and must not be cached.
int bodyFontSize(ldomDocument *document, bool &stable);

bool validBodyFontSize(int size);

// The default font, in pixels, that gives body text of bodyFontSize() the
// size `pixels`, or the nearest size that Blaze's rounding allows.
int rootFontPixels(int pixels, int bodyFontSize);
} // namespace kobalt
