// SPDX-License-Identifier: GPL-2.0-or-later
// Included after FlowState in lvrend.cpp.
//
// A block whose writing mode crosses the one around it is laid out on its own,
// like a float, and placed as one box that no page break divides. Its stored
// x and y use the axes of the parent. Its width and height, and everything
// inside it, use its own axes. See blaze::OrthogonalBox for the conversion.

// The node being measured from outside, so that measuring it does not recurse.
static thread_local ldomNode * orthogonalMeasured = NULL;

// Restores the previous node also when a cancelled layout leaves with an exception.
struct MeasuredScope
{
    ldomNode * outer;
    explicit MeasuredScope( ldomNode * node ) : outer(orthogonalMeasured) { orthogonalMeasured = node; }
    ~MeasuredScope() { orthogonalMeasured = outer; }
    MeasuredScope( const MeasuredScope & ) = delete;
    MeasuredScope & operator=( const MeasuredScope & ) = delete;
};

static bool isOrthogonalBox( ldomNode * node )
{
    RenderRectAccessor fmt( node );
    return blaze::OrthogonalBox::is(fmt);
}

// Whether nothing around the node declares a writing mode, but its chapter is laid out
// vertically because all its text is vertical.
static bool isInUndeclaredVerticalChapter( ldomNode * node )
{
    ldomNode * chapter = node->getParentNode();
    if ( !chapter || blaze::resolveEffectiveWritingMode(chapter) != css_wm_inherit )
        return false;
    while ( chapter->getNodeId() != el_DocFragment && chapter->getParentNode() )
        chapter = chapter->getParentNode();
    return css_wm_is_vertical(chapter->getDocument()->koblazeChapterWritingMode(chapter));
}

// Finding the best size takes several layouts for each level of crossing boxes. Deep
// nesting would take too long, so deeper boxes are laid out once, at full length.
static bool isNestedTooDeep( ldomNode * node )
{
    const int most = node->getStyle()->display == css_d_table_cell ? 3 : 4; // cells need more layouts
    int changes = 0;
    bool vertical = css_wm_is_vertical(blaze::resolveEffectiveWritingMode(node));
    for ( node = node->getParentNode(); node && node->isElement(); node = node->getParentNode() ) {
        css_style_ref_t style = node->getStyle();
        if ( style.isNull() || style->writing_mode == css_wm_inherit
                || css_wm_is_vertical(style->writing_mode) == vertical )
            continue;
        vertical = !vertical;
        changes++;
    }
    return changes > most;
}

static bool crossesWritingMode( ldomNode * node, bool parent_is_vertical )
{
    if ( !node->isElement() )
        return false;
    const int m = node->getRendMethod();
    if ( m != erm_block && m != erm_final && m != erm_table )
        return false;
    css_style_ref_t style = node->getStyle();
    if ( style.isNull() || style->writing_mode == css_wm_inherit
            || css_wm_is_vertical(style->writing_mode) == parent_is_vertical )
        return false;
    // A chapter keeps pages of its own. A table cell needs the row's layout.
    const lUInt16 id = node->getNodeId();
    if ( id == el_DocFragment || id == el_html || id == el_body || style->display == css_d_table_cell )
        return false;
    return parent_is_vertical || !isInUndeclaredVerticalChapter(node);
}

// Whether the lines of a table cell cross the rows of its table. Rows and row
// groups have no writing mode of their own, but their cells inherit it.
static bool crossesTableWritingMode( ldomNode * cell )
{
    const int m = cell->getRendMethod();
    if ( m != erm_block && m != erm_final )
        return false;
    ldomNode * table = cell->getParentNode();
    while ( table && table->isElement() && table->getRendMethod() != erm_table )
        table = table->getParentNode();
    if ( !table || !table->isElement() )
        return false;
    const bool vertical = css_wm_is_vertical(blaze::resolveEffectiveWritingMode(cell));
    return vertical != css_wm_is_vertical(blaze::resolveEffectiveWritingMode(table))
            && !(vertical && isInUndeclaredVerticalChapter(table));
}

// Forget an earlier layout of the block at another size.
static void clearOrthogonalLayout( ldomNode * node )
{
    if ( !node->isElement() )
        return;
    node->getDocument()->getRendBlockCache().remove( node );
    RenderRectAccessor fmt( node );
    fmt.clear();
    fmt.push();
    for ( int i=0; i<(int)node->getChildCount(); i++ )
        clearOrthogonalLayout( node->getChildNode(i) );
}

// The space that every line in the block leaves free. Returns -1 when something
// inside depends on the line length in another way. The box itself has no size here.
static int spareLineLength( ldomNode * node, ldomNode * box )
{
    if ( !node->isElement() )
        return INT_MAX;
    const int m = node->getRendMethod();
    if ( m == erm_invisible )
        return INT_MAX;
    css_style_ref_t style = node->getStyle();
    const bool vertical = css_wm_is_vertical(blaze::resolveEffectiveWritingMode(node));
    for ( const css_length_t & size : { vertical ? style->height : style->width,
                                        vertical ? style->min_height : style->min_width,
                                        vertical ? style->max_height : style->max_width } )
        if ( node != box && size.type != css_val_unspecified )
            return -1;
    if ( node->isFloatingBox() )
        return -1;
    int spare = INT_MAX;
    if ( m == erm_block && !css_is_flex(style->display) ) {
        for ( int i=0; i<(int)node->getChildCount(); i++ ) {
            ldomNode * child = node->getChildNode(i);
            spare = std::min( spare, child->isElement() && isOrthogonalBox(child) ? -1 : spareLineLength(child, box) );
        }
        return spare;
    }
    if ( m != erm_final )
        return -1;
    RenderRectAccessor fmt( node );
    LFormattedTextRef text;
    node->renderFinalBlock( text, &fmt, fmt.getInnerWidth() );
    if ( text->GetFloatCount() > 0 || text->GetOversizedInlineBoxCount() > 0 )
        return -1;
    const int indent = std::max( 0, lengthToPx(node, style->text_indent, fmt.getInnerWidth()) );
    for ( int i=0; i<text->GetLineCount(); i++ ) {
        // The width of a vertical line can be its thickness.
        const formatted_line_t * line = text->GetLineInfo(i);
        int used = vertical ? line->inline_end - line->x : line->width;
        // The last italic glyph leans past the end of its line.
        if ( !vertical && line->word_count > 0 ) {
            const formatted_word_t & last = line->words[line->word_count - 1];
            const src_text_fragment_t * src = text->GetSrcInfo( last.src_text_index );
            if ( src && !(src->flags & LTEXT_SRC_IS_OBJECT) && src->t.font && ((LVFont *)src->t.font)->getItalic() )
                used += ((LVFont *)src->t.font)->getSize() / 4;
        }
        spare = std::min( spare, fmt.getInnerWidth() - used - (i == 0 ? indent : 0) );
    }
    return std::max( 0, spare );
}

// Text that is much longer than the room needs no trial layout.
static bool isTooLongFor( ldomNode * node, int length, int thickness )
{
    const int em = node->getFont()->getSize();
    return em > 0 && node->getDocument()->koblazeTextLength(node) > 4 * (length / em + 1) * (thickness / em + 1);
}

// The room for a block along the columns of a vertical chapter.
static int mainFlowColumnRoom( FlowState * flow, ldomNode * node, int container_width )
{
    int room = flow->getPageHeight() - flow->getCurrentAbsoluteX();
    for ( ldomNode * n = node->getParentNode(); n && n->isElement(); n = n->getParentNode() ) {
        CSSLogical sides((css_writing_mode_t)(n->getStyle()->writing_mode == css_wm_inherit
                ? flow->getWritingMode() : blaze::resolveEffectiveWritingMode(n)));
        room -= measureBorder(n, sides.brdIE()) + lengthToPx(n, n->getStyle()->padding[sides.padIE()], container_width);
    }
    return room;
}

// The part of a page that the margins before and after the box leave to it.
static int roomBetweenMargins( ldomNode * node, int page, const CSSLogical & axes, int container_width )
{
    css_style_ref_t style = node->getStyle();
    const int margins = lengthToPx(node, style->margin[axes.marBS()], container_width)
                      + lengthToPx(node, style->margin[axes.marBE()], container_width);
    return std::max( page / 2, page - std::max(0, margins) );
}

// Lay out the block in `available` space along its own lines. With `styled`, the
// author's size applies. Returns false when it takes more than `inline_room` along
// the lines of the parent.
static bool layoutOrthogonalBox( ldomNode * node, int inline_room, int available, bool styled, int direction,
                                 lUInt32 flags, LVRendPageContext & context )
{
    css_style_ref_t style = node->getStyle();
    const int mode = blaze::resolveEffectiveWritingMode(node);
    const bool vertical = css_wm_is_vertical(mode);
    CSSLogical own((css_writing_mode_t)mode);
    // The border box for an author's size, with the given sides of the padding and border.
    const auto borderBox = [&]( const css_length_t & size, int base, int padding, int border, int padding2, int border2 ) {
        int px = lengthToPx(node, size, base);
        if ( style->box_sizing == css_bs_content_box && style->display != css_d_table )
            px += lengthToPx(node, style->padding[padding], available) + measureBorder(node, border)
                + lengthToPx(node, style->padding[padding2], available) + measureBorder(node, border2);
        return px;
    };
    const auto lineLength = [&]( const css_length_t & size ) {
        return borderBox(size, available, own.padIS(), own.brdIS(), own.padIE(), own.brdIE());
    };
    const css_length_t & size = vertical ? style->height : style->width;
    const css_length_t & shortest = vertical ? style->min_height : style->min_width;
    const css_length_t & limit = vertical ? style->max_height : style->max_width;
    const bool natural = !styled || size.type == css_val_unspecified;
    const bool measured = natural && !isTooLongFor(node, available, inline_room) && !isNestedTooDeep(node);
    int length = natural ? 0 : lineLength(size);
    const auto measure = [&]( int & longest, int & minimum ) {
        MeasuredScope scope( node );
        getRenderedWidths(node, longest, minimum, direction, true, flags);
        // Spacing rules can make a line slightly longer than this measurement.
        const int extra = node->getFont()->getSize() / 2;
        longest += extra;
        minimum += extra;
    };
    if ( measured && style->display == css_d_table_cell ) {
        // Do not break a word in a cell while the page has room for it.
        int longest = 0, minimum = 0;
        measure( longest, minimum );
        ldomDocument * doc = node->getDocument();
        const int most = (vertical ? doc->getPageHeight() : doc->getPageWidth()) * 7 / 8;
        available = std::max( available, std::min(minimum, most) );
    }
    if ( limit.type != css_val_unspecified )
        available = std::min( available, lineLength(limit) );
    if ( natural || length > available )
        length = available;
    const auto layout = [&]( LVRendPageContext & target ) {
        clearOrthogonalLayout( node );
        RenderRectAccessor fmt( node );
        RENDER_RECT_SET_FLAG(fmt, ORTHOGONAL_BOX);
        fmt.push();
        renderBlockElement( target, node, 0, 0, length, 0, 0, direction );
    };
    if ( measured ) {
        // End the box at its longest line. Measure the content when a trial layout
        // cannot tell where that is.
        LVRendPageContext trial( NULL, context.getPageHeight(), 0, false );
        layout( trial );
        const int spare = spareLineLength( node, node );
        if ( spare >= 0 && spare < length ) {
            length -= spare;
        }
        else {
            int longest = 0, minimum = 0;
            measure( longest, minimum );
            length = std::min( longest, available );
        }
    }
    if ( shortest.type != css_val_unspecified )
        length = std::max( length, std::min(available, lineLength(shortest)) );
    layout( context );
    RenderRectAccessor fmt( node );
    if ( fmt.getHeight() > inline_room )
        return false;
    // The border goes around the whole box, also where the author's size leaves room.
    if ( RENDER_RECT_HAS_FLAG(fmt, VERTICAL_USED_INLINE_SIZE_SET) ) {
        fmt.setVerticalUsedInlineSize( fmt.getWidth() );
        fmt.push();
    }
    // The author's width of a vertical box is the room for its columns. The layout of
    // a horizontal box already used the height.
    if ( vertical && style->width.type != css_val_unspecified && style->display < css_d_table ) {
        const int across = borderBox(style->width, inline_room, own.padBS(), own.brdBS(), own.padBE(), own.brdBE());
        fmt.setHeight( std::max(fmt.getHeight(), std::min(across, inline_room)) );
        fmt.push();
    }
    return true;
}

// Lay out a block that crosses the writing mode inside a table cell. It ends one line before
// the page does, so that it can move to a page break between the lines of the other cells.
// Returns false outside a cell, and when it takes more than `inline_room`. While measuring,
// the other cells of the row need part of that room.
static bool layoutOrthogonalBlockInCell( ldomNode * node, int inline_room, int available, bool measuring,
                                         int direction, lUInt32 flags, LVRendPageContext & context )
{
    ldomNode * cell = node->getParentNode();
    while ( cell && cell->isElement() && cell->getStyle()->display != css_d_table_cell )
        cell = cell->getParentNode();
    if ( !cell || !cell->isElement() )
        return false;
    const int em = node->getFont()->getSize();
    if ( measuring )
        inline_room -= 4 * em * ((int)cell->getParentNode()->getChildCount() - 1);
    return layoutOrthogonalBox( node, inline_room, available - 2 * em, true, direction, flags, context );
}

// Notes and sections outside the reading order need the main flow's own handling.
static bool isOutsideReadingOrder( ldomNode * node )
{
    css_style_ref_t style = node->getStyle();
    return !style.isNull() && (STYLE_HAS_CR_HINT(style, NON_LINEAR) || STYLE_HAS_CR_HINT(style, FOOTNOTE_INPAGE)
                               || STYLE_HAS_CR_HINT(style, EXTEND_FOOTNOTE_INPAGE));
}

// Whether a block inside the node is a note or asks for a page break. A box stays on
// one page, so it can do neither.
static bool needsMainFlow( ldomNode * node )
{
    if ( node->getRendMethod() != erm_block )
        return false;
    for ( int i=0; i<(int)node->getChildCount(); i++ ) {
        ldomNode * child = node->getChildNode(i);
        if ( !child->isElement() || child->getRendMethod() == erm_invisible )
            continue;
        css_style_ref_t style = child->getStyle();
        if ( !style.isNull() && (CssPageBreak2Flags(style->page_break_before) == RN_SPLIT_ALWAYS
                                 || CssPageBreak2Flags(style->page_break_after) == RN_SPLIT_ALWAYS) )
            return true;
        if ( isOutsideReadingOrder(child) || needsMainFlow(child) )
            return true;
    }
    return false;
}

// Place a block that crosses the writing mode of the flow. Returns false when it
// has to keep its own pages.
static bool renderOrthogonalBox( FlowState * flow, ldomNode * enode, int x, int container_width, lUInt32 flags )
{
    if ( !crossesWritingMode(enode, flow->isVertical()) )
        return false;
    ldomDocument * doc = enode->getDocument();
    const bool in_vertical = flow->isVertical();
    css_style_ref_t style = enode->getStyle();
    CSSLogical outer((css_writing_mode_t)flow->getWritingMode());
    const int inline_start = lengthToPx(enode, style->margin[outer.marIS()], container_width);
    const int inline_end = lengthToPx(enode, style->margin[outer.marIE()], container_width);
    if ( flow->isMainFlow() && (isOutsideReadingOrder(enode) || needsMainFlow(enode)) )
        return false;
    // In a horizontal list there is no room above a vertical item for its marker.
    if ( flow->isMainFlow() && !in_vertical && style->display == css_d_list_item_block
            && style->list_style_type != css_lst_none && style->list_style_position == css_lsp_outside )
        return false;
    // The container width of a vertical chapter is not the length of its columns.
    const int inline_room = in_vertical && flow->isMainFlow() ? mainFlowColumnRoom(flow, enode, container_width) : container_width;
    const int block_room = roomBetweenMargins(enode, in_vertical ? doc->getPageWidth() : flow->getPageHeight(),
                                              outer, container_width);
    if ( flow->isMainFlow() && isTooLongFor(enode, block_room, inline_room) )
        return false;
    std::unique_ptr<LVRendPageContext> context;
    context.reset( new LVRendPageContext(NULL, flow->getPageHeight(), 0, false) );
    bool fits = !flow->isMainFlow() && layoutOrthogonalBlockInCell(enode, inline_room - inline_start - inline_end,
                                                                   block_room, false, flow->getDirection(), flags, *context);
    // A box that is too large at the author's size can still fit at its natural size.
    const css_length_t & size = in_vertical ? style->width : style->height;
    for ( bool styled = size.type != css_val_unspecified && !isNestedTooDeep(enode); !fits; styled = false ) {
        context.reset( new LVRendPageContext(NULL, flow->getPageHeight(), 0, false) );
        fits = layoutOrthogonalBox(enode, inline_room - inline_start - inline_end, block_room, styled,
                                   flow->getDirection(), flags, *context);
        if ( fits || !styled )
            break;
    }
    if ( !fits && flow->isMainFlow() ) {
        clearOrthogonalLayout( enode );
        return false;
    }
    // A container was entered for the part of it in the chapter slice. As a box it has
    // one place, where it starts. Other blocks were already checked, and checking
    // changes which block comes next.
    if ( flow->isMainFlow() && enode->getRendMethod() == erm_block && !doc->koblazeEnterBlock(enode, false, false) ) {
        doc->koblazeChangeRendMethod(enode, erm_invisible);
        return true;
    }
    RenderRectAccessor fmt( enode );
    const int inline_size = fmt.getHeight();
    const int block_size = fmt.getWidth();
    int shift = inline_start;
    const css_length_t & start = style->margin[outer.marIS()];
    const css_length_t & end = style->margin[outer.marIE()];
    const bool auto_start = start.type == css_val_unspecified && start.value == css_generic_auto;
    const bool auto_end = end.type == css_val_unspecified && end.value == css_generic_auto;
    if ( auto_start && inline_size < inline_room )
        shift = auto_end ? (inline_room - inline_size) / 2 : inline_room - inline_size - inline_end;
    flow->clearFloats( css_c_both );
    flow->advancePastCarriedInitialLetter();
    flow->addVerticalMargin( enode, lengthToPx(enode, style->margin[outer.marBS()], container_width),
                             CssPageBreak2Flags(style->page_break_before), true );
    fmt.setX( x + shift );
    fmt.setY( flow->getCurrentRelativeY() );
    fmt.push();
    // Pushes the margin, which can move the box. Only lines of text move for vertical
    // justification, so a page with a box keeps its spacing.
    flow->addContentLine( block_size, RN_SPLIT_BOTH_AUTO, block_size );
    lString32Collection * links = context->getLinkIds();
    for ( int n=0; n<links->length(); n++ )
        flow->getPageContext()->addLink( links->at(n) );
    flow->addVerticalMargin( enode, lengthToPx(enode, style->margin[outer.marBE()], container_width),
                             CssPageBreak2Flags(style->page_break_after) );
    return true;
}

// Lay out a table cell that crosses its table. Afterwards its width is the
// height that the row needs, and its height is the width of the column.
static void layoutOrthogonalCell( ldomNode * cell, int column_width, int direction, lUInt32 flags, LVRendPageContext & context )
{
    ldomDocument * doc = cell->getDocument();
    const bool vertical = css_wm_is_vertical(blaze::resolveEffectiveWritingMode(cell));
    const css_length_t size = vertical ? cell->getStyle()->height : cell->getStyle()->width;
    const int page = vertical ? doc->getPageHeight() : doc->getPageWidth();
    // Longer lines need a narrower column. Leave room for the borders of the table,
    // so that the row still fits on a page.
    if ( isTooLongFor(cell, page / 2, column_width) || isNestedTooDeep(cell)
            || !layoutOrthogonalBox(cell, column_width, page / 2, size.type != css_val_percent, direction, flags, context) )
        layoutOrthogonalBox( cell, column_width, page * 7 / 8, false, direction, flags, context );
}

// Lay out a caption that crosses its table. Afterwards its width is the height
// that it takes in the table. Returns false for any other caption.
static bool layoutOrthogonalCaption( ldomNode * caption, int table_width, int direction, lUInt32 flags, LVRendPageContext & context )
{
    ldomNode * table = caption->getParentNode();
    if ( !crossesWritingMode(caption, css_wm_is_vertical(blaze::resolveEffectiveWritingMode(table))) )
        return false;
    ldomDocument * doc = caption->getDocument();
    const bool vertical = css_wm_is_vertical(blaze::resolveEffectiveWritingMode(caption));
    LVRendPageContext own( NULL, context.getPageHeight(), 0, false );
    layoutOrthogonalBox( caption, table_width, (vertical ? doc->getPageHeight() : doc->getPageWidth()) / 2, true,
                         direction, flags, own );
    return true;
}

// The space that a crossing block takes along the lines of its parent, for shrink-to-fit
// widths. Returns -1 for any other node.
static int measureOrthogonalBox( ldomNode * node, bool ignore_margin, int direction, lUInt32 flags )
{
    ldomNode * parent = node->getParentNode();
    if ( node == orthogonalMeasured || !parent )
        return -1;
    css_style_ref_t style = node->getStyle();
    if ( style.isNull() )
        return -1;
    ldomDocument * doc = node->getDocument();
    LVRendPageContext context( NULL, doc->getPageHeight(), 0, false );
    if ( style->display == css_d_table_cell ) {
        if ( !crossesTableWritingMode(node) || isNestedTooDeep(node) )
            return -1;
        // Leave half of the page to the other columns, when longer lines can do that.
        const int across = css_wm_is_vertical(blaze::resolveEffectiveWritingMode(node))
                ? doc->getPageWidth() : doc->getPageHeight();
        layoutOrthogonalCell( node, across / 2, direction, flags, context );
        return RenderRectAccessor( node ).getHeight();
    }
    if ( style->writing_mode == css_wm_inherit )
        return -1;
    const bool in_vertical = css_wm_is_vertical(blaze::resolveEffectiveWritingMode(parent));
    if ( !crossesWritingMode(node, in_vertical) || isNestedTooDeep(node) )
        return -1;
    CSSLogical outer((css_writing_mode_t)blaze::resolveEffectiveWritingMode(parent));
    const int block_room = roomBetweenMargins(node, in_vertical ? doc->getPageWidth() : doc->getPageHeight(), outer, 0);
    const int most = in_vertical ? doc->getPageHeight() : doc->getPageWidth();
    if ( !layoutOrthogonalBlockInCell(node, most, block_room, true, direction, flags, context) )
        layoutOrthogonalBox( node, most, block_room, true, direction, flags, context );
    RenderRectAccessor fmt( node );
    int size = fmt.getHeight();
    if ( !ignore_margin ) {
        size += lengthToPx(node, style->margin[outer.marIS()], 0) + lengthToPx(node, style->margin[outer.marIE()], 0);
    }
    return size;
}

// While it exists, drawing uses the axes of a crossing box, with its corner as
// the origin.
struct OrthogonalDrawing
{
    LVDrawBuf & buf;
    void * outer;
    draw_extra_info_t info;

    OrthogonalDrawing( LVDrawBuf & drawbuf, ldomNode * node, RenderRectAccessor & fmt,
                       int & x0, int & y0, int & dx, int & dy, int & doc_x, int & doc_y )
        : buf(drawbuf), outer(drawbuf.GetDrawExtraInfo())
    {
        memset( &info, 0, sizeof(info) );
        if ( outer )
            info = *(draw_extra_info_t *)outer;
        const int width = fmt.getWidth();
        const int height = fmt.getHeight();
        if ( css_wm_is_vertical(blaze::resolveEffectiveWritingMode(node)) ) {
            info.writing_mode = blaze::resolveEffectiveWritingMode(node);
            info.vert_column_clip_left = x0 + doc_x;
            info.vert_column_clip_right = x0 + doc_x + height;
            info.box_inline_size = width;
            x0 = y0 + doc_y;
            y0 = 0;
        }
        else {
            lvRect clip;
            buf.GetClipRect( &clip );
            const int right = info.vert_column_clip_right ? info.vert_column_clip_right : clip.right;
            const int top = x0 + doc_x;
            x0 = info.writing_mode == css_wm_vertical_lr
                    ? info.vert_column_clip_left + y0 + doc_y : right - (y0 + doc_y) - width;
            y0 = top;
            info.writing_mode = css_wm_horizontal_tb;
            info.vert_column_clip_right = 0;
            info.box_inline_size = 0;
        }
        info.justification_page = NULL; // the box moves as a whole
        dx = width;
        dy = height;
        doc_x = doc_y = 0;
        buf.SetDrawExtraInfo( &info );
    }
    ~OrthogonalDrawing() { buf.SetDrawExtraInfo( outer ); }
};
