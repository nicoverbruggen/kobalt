// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <hb.h>
#include <memory>

namespace blaze {
// HarfBuzz's FreeType backend loads the outline on a vertical origin miss.
// Keep more of those origins for large vertical fonts. The sub-font delegates
// every other metric to the same parent that supplies the cache misses.
class VerticalOrigins
{
public:
    static constexpr unsigned capacity = 2048;

    hb_font_t *font(hb_font_t *parent)
    {
        if (table && hb_font_get_parent(table->child) == parent
            && table->serial == hb_font_get_serial(parent))
            return table->child;

        clear();
        unsigned coords = 0;
        hb_font_get_var_coords_normalized(parent, &coords);
        if (coords || hb_font_is_synthetic(parent))
            return parent;
        table.reset(new Table(parent));
        if (hb_font_is_immutable(table->child)) {
            clear();
            return parent;
        }
        return table->child;
    }

    void clear() { table.reset(); }

private:
    struct Entry
    {
        hb_codepoint_t glyph = ~hb_codepoint_t(0);
        hb_position_t x = 0, y = 0;
    };

    static hb_bool_t origin(hb_font_t *font, void *data, hb_codepoint_t glyph, hb_position_t *x,
                            hb_position_t *y, void *)
    {
        auto &entry = static_cast<Entry *>(data)[glyph % capacity];
        if (entry.glyph != glyph) {
            if (!hb_font_get_glyph_v_origin(hb_font_get_parent(font), glyph, x, y))
                return false;
            entry = { glyph, *x, *y };
        }
        *x = entry.x;
        *y = entry.y;
        return true;
    }

    struct Table
    {
        explicit Table(hb_font_t *parent)
            : child(hb_font_create_sub_font(parent)), serial(hb_font_get_serial(parent))
        {
            auto *funcs = hb_font_funcs_create();
            hb_font_funcs_set_glyph_v_origin_func(funcs, origin, nullptr, nullptr);
            hb_font_set_funcs(child, funcs, entries, nullptr);
            hb_font_funcs_destroy(funcs);
        }

        ~Table() { hb_font_destroy(child); }

        hb_font_t *child;
        unsigned serial;
        Entry entries[capacity];
    };

    std::unique_ptr<Table> table;
};
} // namespace blaze
