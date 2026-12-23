#pragma once
#include "../extensions/vertical/lvlogical.h"
#include "../extensions/vertical/vertical_boxes.h"
#include <lvtinydom.h>

namespace kobalt {

// Finds the sides of a node's margins and paddings in its writing mode.
// The space before a paragraph is above horizontal text and to the right of vertical text.
inline CSSLogical blockAxes(ldomNode *node)
{
    return CSSLogical(node->getStyle().isNull()
                              ? css_wm_horizontal_tb
                              : css_writing_mode_t(blaze::resolveEffectiveWritingMode(node)));
}

} // namespace kobalt
