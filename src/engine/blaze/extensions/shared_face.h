// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <hb.h>

namespace blaze {
// Moves a FreeType-backed font to a face that other sizes also use. HarfBuzz
// then shares the shaping plans and lookup caches between the sizes. The new
// font takes every metric from the original one, so glyphs keep the positions
// that FreeType gives them. hb_font_set_face() would replace those metrics.
// Call this after the load flags and the variations are set.
inline hb_font_t *onSharedFace(hb_font_t *original, hb_face_t *face)
{
    hb_font_t *font = hb_font_create(face);
    if (hb_font_is_immutable(font)) {
        hb_font_destroy(font);
        return original;
    }
    int x = 0, y = 0;
    hb_font_get_scale(original, &x, &y);
    hb_font_set_scale(font, x, y);
    unsigned xPpem = 0, yPpem = 0;
    hb_font_get_ppem(original, &xPpem, &yPpem);
    hb_font_set_ppem(font, xPpem, yPpem);
    hb_font_set_ptem(font, hb_font_get_ptem(original));
    unsigned count = 0;
    if (const int *coords = hb_font_get_var_coords_normalized(original, &count))
        hb_font_set_var_coords_normalized(font, coords, count);
    hb_font_set_parent(font, original);
    hb_font_set_funcs(font, hb_font_funcs_get_empty(), nullptr, nullptr);
    hb_font_destroy(original); // the parent reference keeps it
    return font;
}
} // namespace blaze
