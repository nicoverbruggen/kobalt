#pragma once
#include "settings/rendering_preference.h"

namespace kobalt::renderingMode {
// The mode that the next book opens in. An override from setOverride() wins.
// Then KOBALT_CHAPTER_MODE in the environment: 1 is Fast, 2 is Hybrid, any
// other value is Accurate. Then the preference.
Mode effective(Mode preferred);

// True when the books that open from now on count their real pages in idle
// time.
bool countsInBackground();

// Hybrid starts the build of the whole book only after this long without
// input, so that its start does not meet a page turn. Tests set a short
// time.
int buildQuietMilliseconds();
void setBuildQuietMilliseconds(int milliseconds);

// Selects the mode of the books that open from now on. Hosts call it with the
// saved preferences before they open a book.
void apply(const QJsonObject &preferences);

// For tests and the benchmark: 2 is Hybrid, 1 is Fast, 0 is Accurate, -1
// removes the override.
void setOverride(int mode);
} // namespace kobalt::renderingMode
