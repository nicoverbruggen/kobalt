// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef BLAZE_VERTICAL_BOXES_H
#define BLAZE_VERTICAL_BOXES_H

#include "lvtextfm.h"
#include "lvtinydom.h"

namespace blaze {

int resolveEffectiveWritingMode(ldomNode *enode);
int chapterWritingMode(ldomNode *chapter);
int mainWritingMode(ldomNode *enode);
int resolveEffectiveDrawWritingMode(ldomNode *enode, LVDrawBuf &drawbuf);
bool shouldDebugForkVerticalBoxNode(ldomNode *enode);
// The width that a page leaves to an image in vertical text. A cell of a table
// takes its own borders and padding from it, because its row stays on one page.
int verticalImageRoom(ldomNode *image);

bool shouldStartForkVerticalImageLineOnFreshPage(bool is_vertical, LFormattedTextRef txform,
                                                 const formatted_line_t *line);
bool isForkVerticalSingleImageLine(bool is_vertical, LFormattedTextRef txform,
                                   const formatted_line_t *line);
void DrawBorderVertical(ldomNode *enode, LVDrawBuf & drawbuf,
                        int x0, int y0, int doc_x, int doc_y, RenderRectAccessor fmt);
void DrawBackgroundColorVertical(LVDrawBuf & drawbuf, ldomNode *enode,
                                 int x0, int y0, int doc_x, int doc_y, RenderRectAccessor fmt, lUInt32 bg_color, int debug_padding);
lvRect verticalBackgroundImageRect(ldomNode *enode, LVDrawBuf &drawbuf, int x0, int y0,
                                   int doc_x, int doc_y, int block_size);
void DrawBackgroundImageVertical(ldomNode *enode, LVDrawBuf & drawbuf, int x0, int y0,
                                 int doc_x, int doc_y, int width, int height);

} // namespace blaze

#endif
