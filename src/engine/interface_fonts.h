#pragma once

#include "assets/font_catalog.h"

namespace kobalt {
// Use the reader's verified font descriptions without touching its font manager.
QVector<ReadingFont> discoverInterfaceFonts(const EngineFontInputs &inputs);
} // namespace kobalt
