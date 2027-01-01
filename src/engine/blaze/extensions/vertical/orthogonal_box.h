// SPDX-License-Identifier: GPL-2.0-or-later
// Coordinates of a block whose writing mode crosses the one around it.
#pragma once

#include "fb2def.h"
#include "lvrend.h"
#include "lvtinydom.h"
#include "vertical_boxes.h"

namespace blaze {

// Converts between the axes inside the box and the axes of its parent. Only
// right-to-left columns mirror an axis.
struct OrthogonalBox
{
    int x, y, width, height;
    bool vertical;
    bool leftToRight;

    OrthogonalBox(ldomNode *node, RenderRectAccessor &fmt)
        : x(fmt.getX()), y(fmt.getY()), width(fmt.getWidth()), height(fmt.getHeight()),
          vertical(css_wm_is_vertical(resolveEffectiveWritingMode(node))),
          leftToRight(resolveEffectiveWritingMode(vertical ? node : node->getParentNode()) == css_wm_vertical_lr) {}

    static bool is(RenderRectAccessor &fmt) { return RENDER_RECT_HAS_FLAG(fmt, ORTHOGONAL_BOX); }

    lvRect toParent(lvRect r) const
    {
        // A glyph can lean past the end of its line. The box can end where its page
        // ends, so keep the glyph in the box.
        if (r.left < width && r.right > width)
            r.right = width;
        if (leftToRight)
            return lvRect(x + r.top, y + r.left, x + r.bottom, y + r.right);
        return vertical ? lvRect(x + height - r.bottom, y + r.left, x + height - r.top, y + r.right)
                        : lvRect(x + r.top, y + width - r.right, x + r.bottom, y + width - r.left);
    }
    lvPoint fromParent(const lvPoint &p) const
    {
        if (leftToRight)
            return lvPoint(p.y - y, p.x - x);
        return vertical ? lvPoint(p.y - y, height - 1 - (p.x - x))
                        : lvPoint(width - 1 - (p.y - y), p.x - x);
    }
};

// Whether the node is a cell of a table, and not a part of ruby text, which is laid
// out as a table too.
inline bool isTableCell(ldomNode *node)
{
    css_style_ref_t style = node->getStyle();
    if (style.isNull() || style->display != css_d_table_cell)
        return false;
    ldomNode *table = node->getParentNode();
    while (table && table->isElement() && table->getRendMethod() != erm_table)
        table = table->getParentNode();
    ldomNode *box = table && table->isElement() ? table->getParentNode() : nullptr;
    if (!box)
        return false;
    ldomNode *ruby = box->isElement() && box->getNodeId() == el_inlineBox ? box->getParentNode() : nullptr;
    return !ruby || ruby->getStyle().isNull() || ruby->getStyle()->display != css_d_ruby;
}

} // namespace blaze
