// SPDX-License-Identifier: GPL-2.0-or-later
#include "lvtinydom.h"
#include "koblaze.h"

#if BUILD_LITE!=1
#include "lvrend.h"
#include <algorithm>
#include <climits>

// A lookup by position and a draw both start at the root and visit every
// child of the node that holds the spine items, to compare its layout record
// with the wanted rows. The records of the spine items are spread over the
// whole record storage. In a book whose records do not all stay in memory,
// each walk reads most of them back from the cache file.
//
// The document keeps the rows of these children instead, 8 bytes for each,
// and the walk starts at the child that a binary search finds. It skips only
// children that the walk would reject on its first test, so it finds the same
// node. Any write to the layout record or the layout method of one of the
// children drops the rows, and the next lookup collects them again.

namespace {
// Fewer children than this are walked as before.
const int koblaze_min_children = 16;
bool koblaze_walk_all_spine_items = false;
}

void koblazeWalkAllSpineItems(bool all)
{
    koblaze_walk_all_spine_items = all;
}

void ldomDocument::koblazeDropChildRows( ldomNode * node )
{
    KoblazeChildRows & rows = _koblazeChildRows;
    if ( !rows.valid )
        return;
    if ( node ) {
        ldomNode * parent = node->getParentNode();
        if ( !parent || parent->getDataIndex() != rows.parent )
            return;
    }
    rows.valid = false;
}

const ldomDocument::KoblazeChildRows * ldomDocument::koblazeChildRowsOf( ldomNode * parent, int count )
{
    if ( count < koblaze_min_children || koblaze_walk_all_spine_items || !_rendered
            || _partial_rerendering_enabled )
        return NULL;
    KoblazeChildRows & rows = _koblazeChildRows;
    const lUInt32 flags = getRenderBlockRenderingFlags();
    if ( rows.valid && rows.parent == parent->getDataIndex()
            && (int)rows.ends.size() == count && rows.flags == flags )
        return rows.usable ? &rows : NULL;
    // One node only: the child of the root with the spine items.
    if ( parent->getParentNode() != getRootNode() )
        return NULL;
    if ( rows.valid && rows.parent != parent->getDataIndex() )
        return NULL;

    rows.valid = true;
    rows.parent = parent->getDataIndex();
    rows.flags = flags;
    // Legacy layout tests the margins too, and returns a block for a row
    // before it. Leave that walk alone.
    rows.usable = BLOCK_RENDERING(flags, ENHANCED);
    rows.drawable = rows.usable;
    rows.ends.assign( count, INT_MIN );
    rows.starts.assign( count, INT_MAX );
    rows.builds++;
    for ( int i = 0; i < count && rows.usable; i++ ) {
        ldomNode * child = parent->getChildNode( i );
        // A lookup and a draw return at once for these.
        if ( !child->isElement() )
            continue;
        lvdom_element_render_method method = child->getRendMethod();
        if ( method == erm_invisible )
            continue;
        if ( method == erm_inline ) {
            // An inline child has no rows of its own.
            rows.usable = false;
            break;
        }
        RenderRectAccessor fmt( child );
        rows.starts[i] = fmt.getY();
        rows.ends[i] = fmt.getY() + fmt.getHeight() + fmt.getBottomOverflow();
        // The draw handles floats and overflowing children in its own order.
        if ( fmt.getTopOverflow() != 0 || fmt.getBottomOverflow() != 0 || child->isFloatingBox() )
            rows.drawable = false;
    }
    if ( !rows.usable )
        return NULL;
    for ( int i = 1; i < count; i++ )
        rows.ends[i] = std::max( rows.ends[i], rows.ends[i - 1] );
    for ( int i = count - 2; i >= 0; i-- )
        rows.starts[i] = std::min( rows.starts[i], rows.starts[i + 1] );
    return &rows;
}

int ldomDocument::koblazeFirstChildFrom( ldomNode * parent, int count, int y )
{
    const KoblazeChildRows * rows = koblazeChildRowsOf( parent, count );
    if ( !rows )
        return 0;
    // The walk skips a child whose rows end at y or before.
    return (int)(std::upper_bound( rows->ends.begin(), rows->ends.end(), y ) - rows->ends.begin());
}

int ldomDocument::koblazeLastChildUpTo( ldomNode * parent, int count, int y )
{
    const KoblazeChildRows * rows = koblazeChildRowsOf( parent, count );
    if ( !rows )
        return count - 1;
    // The walk skips a child whose rows start after y.
    return (int)(std::upper_bound( rows->starts.begin(), rows->starts.end(), y ) - rows->starts.begin()) - 1;
}

void ldomDocument::koblazeChildrenInRows( ldomNode * parent, int count, int top, int bottom, int & first, int & last )
{
    const KoblazeChildRows * rows = koblazeChildRowsOf( parent, count );
    if ( !rows || !rows->drawable )
        return;
    first = (int)(std::upper_bound( rows->ends.begin(), rows->ends.end(), top ) - rows->ends.begin());
    last = (int)(std::lower_bound( rows->starts.begin(), rows->starts.end(), bottom ) - rows->starts.begin());
}
#endif
