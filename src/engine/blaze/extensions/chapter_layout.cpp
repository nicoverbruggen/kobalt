// SPDX-License-Identifier: GPL-2.0-or-later
#include "lvdocview.h"

#if BUILD_LITE!=1
#include "lvtinydom.h"
#include "fb2def.h"
#include "lvpagesplitter.h"
#include "lvrend.h"
#include "vertical/vertical_boxes.h"
#include <algorithm>

lvdom_element_render_method ldomDocument::koblazeSourceMethod( ldomNode * node, lvdom_element_render_method method ) const
{
    if ( method == erm_invisible && _koblazeChangedMethodsKnown ) {
        const auto & history = _koblazeChangedMethods;
        const size_t item = node->getDataIndex() >> 4;
        if ( item < history.indexed.size() && history.indexed[item] != KoblazeSavedLayout::unchanged )
            return (lvdom_element_render_method)history.indexed[item];
        const auto found = history.sparse.find( node->getDataIndex() );
        if ( found != history.sparse.end() )
            return (lvdom_element_render_method)found->second;
    }
    return method;
}

void ldomDocument::koblazeChangeRendMethod( ldomNode * node, lvdom_element_render_method method )
{
    auto & history = _koblazeChangedMethods;
    if ( history.indexed.empty() )
        history.sparse.emplace( node->getDataIndex(), (lUInt8)node->getRendMethod() );
    else {
        const size_t item = node->getDataIndex() >> 4;
        if ( item >= history.indexed.size() ) {
            if ( auto * candidate = koblazeCandidate() )
                candidate->rejected = true;
            return;
        }
        if ( history.indexed[item] == KoblazeSavedLayout::unchanged )
            history.indexed[item] = (lUInt8)node->getRendMethod();
    }
    node->setRendMethod( method );
}

bool ldomDocument::koblazeRelayout()
{
    if ( !_koblazeChangedMethodsKnown )
        return false;
    auto & history = _koblazeChangedMethods;
    for ( const auto & change : history.sparse )
        getTinyNode( change.first )->setRendMethod( (lvdom_element_render_method)change.second );
    history.sparse.clear();
    for ( size_t i = 0; i < history.indexed.size(); ++i ) {
        if ( history.indexed[i] == KoblazeSavedLayout::unchanged )
            continue;
        ldomNode * node = &_elemList[i >> TNC_PART_SHIFT][i & TNC_PART_MASK];
        node->setRendMethod( (lvdom_element_render_method)history.indexed[i] );
        history.indexed[i] = KoblazeSavedLayout::unchanged;
    }
    if ( !koblazeCandidate() )
        std::vector<lUInt8>().swap(history.indexed);
    // A full render clears these with the styles.
    _renderedBlockCache.clear();
    resetNodeNumberingProps();
    _koblazeRelayout = true;
    return true;
}

void ldomDocument::KoblazeSavedLayout::writeRect( size_t item, const lvdomElementFormatRec * rect )
{
    // RenderRectAccessor can write from its destructor during cancellation.
    // Never allocate or throw here. The next safe stop check sees rejection.
    if ( rejected || item >= index.size() ) {
        rejected = true;
        return;
    }
    int & slot = index[item];
    if ( slot > 0 ) {
        if ( rect )
            rects[slot - 1] = *rect;
        else
            rects[slot - 1].clear();
    }
    else if ( !rect )
        slot = -1;
    else if ( rects.size() < rects.capacity() ) {
        rects.push_back(*rect);
        slot = (int)rects.size();
    }
    else
        rejected = true;
}

bool ldomDocument::koblazeSaveLayout( size_t candidateBytes )
{
    if ( _koblazeSavedLayout || !_rendered || _partial_rerendering_enabled || _pagesData.error() )
        return false;
    const size_t count = size_t(_elemCount) + 1;
    size_t records = 0;
    if ( candidateBytes ) {
        // Keep the original history by moving it and charge the fixed-size
        // replacement, both indexes and the copy of the displayed pages.
        // Relayout reuses the active page buffer without growing it.
        if ( !_koblazeChangedMethodsKnown || _koblazeSliceLast <= 0 )
            return false;
        const size_t base = sizeof(KoblazeSavedLayout) + _pagesData.size()
                + count * (sizeof(int) + 2 * sizeof(lUInt8));
        if ( candidateBytes <= base )
            return false;
        records = std::min(count, (candidateBytes - base) / sizeof(lvdomElementFormatRec));
        if ( !records )
            return false;
    }
    std::unique_ptr<KoblazeSavedLayout> saved( new KoblazeSavedLayout(_pagesData.size()) );
    if ( candidateBytes ) {
        saved->index.resize(count);
        saved->methods.assign(count, KoblazeSavedLayout::unchanged);
        saved->rects.reserve(records);
    }
    else {
        saved->rects.resize(count);
        saved->methods.resize(count);
        for ( int i = 0; i <= _elemCount; ++i ) {
            ldomNode * node = &_elemList[i >> TNC_PART_SHIFT][i & TNC_PART_MASK];
            if ( !node->isElement() )
                continue;
            node->getRenderData(saved->rects[i]);
            saved->methods[i] = (lUInt8)node->getRendMethod();
        }
    }
    saved->pages << _pagesData;
    if ( saved->pages.error() )
        return false;
    saved->header = _hdr;
    saved->elements = _elemCount;
    saved->texts = _textCount;
    saved->sliceFirst = _koblazeSliceFirst;
    saved->sliceLast = _koblazeSliceLast;
    saved->spineItemChars = _koblazeSpineItemChars;
    saved->sliceNextEnd = _koblazeSliceNextEnd;
    saved->sliceHasFloats = _koblazeSliceHasFloats;
    saved->keepAfter = _koblazeSliceKeepAfter;
    saved->keepStartMargin = _koblazeKeepSliceStartMargin;
    saved->hadStartMargin = _koblazeSliceHadStartMargin;
    saved->firstBlock = _koblazeFirstBlock;
    saved->keepEnd = _koblazeKeepEnd;
    saved->keepNext = _koblazeKeepNext;
    if ( candidateBytes ) {
        // Copy the original methods into bounded storage before switching.
        // A second candidate can follow an accepted one without a relayout.
        SliceMethods next;
        next.indexed.assign(count, KoblazeSavedLayout::unchanged);
        if ( !_koblazeChangedMethods.indexed.empty() ) {
            if ( _koblazeChangedMethods.indexed.size() != count )
                return false;
            std::copy(_koblazeChangedMethods.indexed.begin(), _koblazeChangedMethods.indexed.end(),
                      next.indexed.begin());
        }
        for ( const auto & change : _koblazeChangedMethods.sparse ) {
            const size_t item = change.first >> 4;
            if ( item >= count )
                return false;
            next.indexed[item] = change.second;
        }
        saved->changedMethods = std::move(_koblazeChangedMethods);
        _koblazeChangedMethods = std::move(next);
    }
    else
        saved->changedMethods = _koblazeChangedMethods;
    saved->changedMethodsKnown = _koblazeChangedMethodsKnown;
    _koblazeSavedLayout = std::move(saved);
    return true;
}

bool ldomDocument::koblazeAcceptLayout()
{
    if ( !_koblazeSavedLayout || _koblazeSavedLayout->rejected
            || _koblazeSavedLayout->elements != _elemCount || _koblazeSavedLayout->texts != _textCount )
        return false;
    std::unique_ptr<KoblazeSavedLayout> saved = std::move(_koblazeSavedLayout);
    if ( saved->index.empty() )
        return true;
    // Switch back to the ordinary stores before writing through node APIs.
    for ( int i = 0; i <= _elemCount; ++i ) {
        const int slot = saved->index[i];
        const lUInt8 method = saved->methods[i];
        if ( !slot && method == KoblazeSavedLayout::unchanged )
            continue;
        ldomNode * node = &_elemList[i >> TNC_PART_SHIFT][i & TNC_PART_MASK];
        if ( slot > 0 )
            node->setRenderData(saved->rects[slot - 1]);
        else if ( slot < 0 )
            node->clearRenderData();
        if ( method != KoblazeSavedLayout::unchanged )
            node->setRendMethod((lvdom_element_render_method)method);
    }
    return true;
}

bool ldomDocument::koblazeRestoreLayout( LVRendPageList * pages )
{
    std::unique_ptr<KoblazeSavedLayout> saved = std::move(_koblazeSavedLayout);
    // A layout with the same styles adds no nodes. Do not put geometry on
    // another tree.
    if ( !saved || saved->elements != _elemCount || saved->texts != _textCount )
        return false;
    clearRendBlockCache();
    resetNodeNumberingProps();
    koblazeDropChildRows();
    _koblazeChapterWritingModes.clear();
    for ( auto & style : saved->styles ) {
        if ( style.second.isNull() ) {
            // No style had been assigned. Zero is the empty index. Interning
            // a null style would compare absent records on the next restore.
            _styles.release(getNodeStyleIndex(style.first));
            setNodeStyleIndex(style.first, 0);
        }
        else
            setNodeStyle( style.first, style.second );
    }
    if ( saved->index.empty() ) {
        for ( int i = 0; i <= _elemCount; ++i ) {
            ldomNode * node = &_elemList[i >> TNC_PART_SHIFT][i & TNC_PART_MASK];
            if ( !node->isElement() )
                continue;
            node->setRenderData(saved->rects[i]);
            node->setRendMethod((lvdom_element_render_method)saved->methods[i]);
        }
    }
    _koblazeChangedMethods = std::move(saved->changedMethods);
    _koblazeChangedMethodsKnown = saved->changedMethodsKnown;
    _koblazeRelayout = false;
    _koblazeSliceFirst = saved->sliceFirst;
    _koblazeSliceLast = saved->sliceLast;
    _koblazeSpineItemChars = saved->spineItemChars;
    _koblazeSliceNextEnd = saved->sliceNextEnd;
    _koblazeSliceHasFloats = saved->sliceHasFloats;
    _koblazeSliceKeepAfter = saved->keepAfter;
    _koblazeKeepSliceStartMargin = saved->keepStartMargin;
    _koblazeSliceHadStartMargin = saved->hadStartMargin;
    _koblazeFirstBlock = saved->firstBlock;
    _koblazeKeepEnd = saved->keepEnd;
    _koblazeKeepNext = saved->keepNext;
    _pagesData.swap(saved->pages);
    _hdr = saved->header;
    _nodeStyleHash = 0;
    _doc_rendering_hash = _hdr.getRenderingHash();
    _pagesData.setPos(0);
    pages->clear();
    if ( !pages->deserialize(_pagesData) ) {
        _rendered = false;
        return false;
    }
    _rendered = true;
    _toc_from_cache_valid = false;
    m_toc.invalidatePageNumbers();
    m_pagemap.invalidatePageInfo();
    return true;
}

int ldomDocument::koblazeTextLength( ldomNode * node )
{
    const lUInt32 key = node->getDataIndex();
    std::unordered_map<lUInt32, int>::const_iterator known = _koblazeTextLengths.find(key);
    if ( known != _koblazeTextLengths.end() )
        return known->second;
    int length = 0;
    if ( node->isText() ) {
        length = node->getText().length();
    }
    else {
        const int count = node->getChildCount();
        for ( int i = 0; i < count; i++ )
            length += koblazeTextLength( node->getChildNode(i) );
    }
    _koblazeTextLengths[key] = length;
    return length;
}

int ldomDocument::koblazeTextBefore( ldomNode * root, ldomNode * target )
{
    int before = 0;
    for ( ldomNode * node = target; node != root; ) {
        ldomNode * parent = node->getParentNode();
        if ( !parent )
            return -1;
        const int count = parent->getChildCount();
        std::vector<int> & prefix = _koblazeTextPrefixes[parent->getDataIndex()];
        if ( (int)prefix.size() != count ) {
            // The characters before each child. A layout can add boxes, so
            // a list of another size is counted again.
            prefix.assign(count, 0);
            int sum = 0;
            for ( int i = 0; i < count; i++ ) {
                prefix[i] = sum;
                sum += koblazeTextLength( parent->getChildNode(i) );
            }
        }
        const int index = node->getNodeIndex();
        if ( index < 0 || index >= count )
            return -1;
        before += prefix[index];
        node = parent;
    }
    return before;
}

// A block without text, such as an image, has no characters to place it by:
// it sits at the count of the text before it. At the border of two slices
// that count is in both. Such a block belongs to the slice that ends at it,
// so that it is laid out once: a slice starts with a block that has text.
bool ldomDocument::koblazeEmptyBlockInSlice( int start ) const
{
    if ( _koblazeSliceFirst <= 0 )
        return start <= _koblazeSliceLast;
    return start > _koblazeSliceFirst && start <= _koblazeSliceLast;
}

// A table adds its lines to the pages without the flow, so the page break
// rules after it come from the block before the table. When the block before
// the slice is a table, the block before that table is laid out too.
bool ldomDocument::koblazeTableEndsSliceAfter( ldomNode * node, int end )
{
    ldomNode * next = NULL;
    for ( ldomNode * n = node; n && !next && n->getNodeId() != el_DocFragment; n = n->getParentNode() ) {
        ldomNode * parent = n->getParentNode();
        if ( !parent )
            return false;
        const int count = parent->getChildCount();
        for ( int i = n->getNodeIndex() + 1; i < count && !next; i++ ) {
            ldomNode * child = parent->getChildNode(i);
            if ( koblazeTextLength(child) > 0 && !child->isElement() )
                return false;
            if ( child->isElement() && child->getRendMethod() != erm_invisible )
                next = child;
        }
    }
    // The first block in it, through containers.
    while ( next && next->getRendMethod() == erm_block ) {
        ldomNode * first = NULL;
        const int count = next->getChildCount();
        for ( int i = 0; i < count && !first; i++ ) {
            ldomNode * child = next->getChildNode(i);
            if ( koblazeTextLength(child) > 0 && !child->isElement() )
                return false;
            if ( child->isElement() && child->getRendMethod() != erm_invisible )
                first = child;
        }
        next = first;
    }
    return next && next->getRendMethod() == erm_table
            && end + koblazeTextLength(next) == _koblazeSliceFirst;
}

int ldomDocument::koblazeChapterWritingMode( ldomNode * chapter )
{
    const auto found = _koblazeChapterWritingModes.find( chapter->getDataIndex() );
    if ( found != _koblazeChapterWritingModes.end() )
        return found->second;
    const int mode = blaze::chapterWritingMode( chapter );
    _koblazeChapterWritingModes.emplace( chapter->getDataIndex(), mode );
    return mode;
}

// lvrend.cpp: the page-break-after of a block, through the containers it
// ends.
css_page_break_t getPageBreakAfter( ldomNode * el );

bool ldomDocument::koblazeEnterBlock( ldomNode * node, bool spineItem, bool container )
{
    if ( _koblazeSliceLast <= 0 || spineItem )
        return true;
    // Use the same offsets as saved passages. Hidden blocks and floats
    // are not always visited by the main flow.
    ldomNode * body = node;
    for ( ldomNode * parent = node->getParentNode(); parent; parent = parent->getParentNode() ) {
        if ( parent->getNodeId() == el_DocFragment )
            break;
        if ( parent->getRendMethod() != erm_block )
            return true;
        body = parent;
    }
    if ( body->getNodeId() != el_body || !body->getParentNode() ||
            body->getParentNode()->getNodeId() != el_DocFragment )
        return true;
    const int length = koblazeTextLength(node);
    if ( node == body && length > _koblazeSpineItemChars )
        _koblazeSpineItemChars = length;
    const int start = koblazeTextBefore(body, node);
    if ( node->getNodeId() == el_floatBox && node->isFloatingBox() )
        _koblazeSliceHasFloats = true;
    // A block that avoids a page break after it keeps its last lines with
    // the first lines of the block after it. When the slice ends in such a
    // block, the block after it is laid out too. Without it, the page
    // splitter keeps the lines of the block together, which can move all
    // of them to the next page, and the pages before the end differ from
    // the whole spine item's.
    const bool keptWithLast = _koblazeSliceKeepAfter && start >= _koblazeSliceLast
            && start == _koblazeKeepEnd
            && ( _koblazeKeepNext || ( !node->getStyle().isNull()
                                       && node->getStyle()->page_break_before == css_pb_avoid ) );
    // The end of the slice at which a block that is left out comes in: a
    // block with text when the end is after its start, an empty one at it.
    const auto leaveOut = [&] {
        if ( start >= _koblazeSliceLast )
            _koblazeSliceNextEnd = std::min( _koblazeSliceNextEnd, start + (length > 0 ? 1 : 0) );
        return false;
    };
    // A block that is only here to keep the last one in place can bring in
    // the block after it once the slice ends inside it.
    if ( keptWithLast )
        _koblazeSliceNextEnd = std::min( _koblazeSliceNextEnd, start + 1 );
    if ( container ) {
        if ( keptWithLast )
            return true;
        // A container with text in the slice is entered, and its blocks are
        // placed by their source offsets. Containers outside the slice are left out as
        // a whole, with its margins and page breaks.
        if ( length > 0 && start + length > _koblazeSliceFirst && start < _koblazeSliceLast )
            return true;
        if ( length == 0 && koblazeEmptyBlockInSlice(start) )
            return true;
        // The container that ends where the slice starts holds the block
        // before the slice. See below.
        if ( length > 0 && _koblazeSliceFirst > 0 && start + length == _koblazeSliceFirst )
            return true;
        // An empty container, such as a rule, that starts where the slice
        // starts is the block before the slice too.
        if ( length == 0 && _koblazeSliceFirst > 0 && start == _koblazeSliceFirst
                && !_koblazeFirstBlock )
            return true;
        if ( length > 0 && _koblazeSliceFirst > 0 && start + length < _koblazeSliceFirst
                && koblazeTableEndsSliceAfter(node, start + length) )
            return true;
    }
    if ( container )
        return leaveOut();
    const bool inside = keptWithLast
            || ( length > 0 ? start >= _koblazeSliceFirst && start < _koblazeSliceLast
                            : koblazeEmptyBlockInSlice(start) );
    if ( inside ) {
        _koblazeKeepEnd = start + length;
        _koblazeKeepNext = getPageBreakAfter(node) == css_pb_avoid;
    }
    if ( inside && !_koblazeFirstBlock && _koblazeSliceFirst > 0 )
        _koblazeFirstBlock = node;
    // An indivisible orthogonal container can cover the slice boundary.
    // Keep it as a predecessor for margin collapse and page breaks.
    if (!inside && !_koblazeFirstBlock && start < _koblazeSliceFirst
            && start + length > _koblazeSliceFirst && node->getRendMethod() == erm_block) {
        RenderRectAccessor rect(node);
        if (RENDER_RECT_HAS_FLAG(rect, ORTHOGONAL_BOX))
            return true;
    }
    // The space above the first block of the slice depends on the block
    // before it: their margins collapse. That block is laid out too, so
    // that the first page is the page of the whole spine item. Its lines
    // are not added to the pages: see koblazeSkipLinesUntil().
    if ( !inside && !_koblazeFirstBlock && _koblazeSliceFirst > 0
            && ( length > 0 ? start + length == _koblazeSliceFirst : start == _koblazeSliceFirst ) )
        return true;
    if ( !inside && !_koblazeFirstBlock && _koblazeSliceFirst > 0 && length > 0
            && start + length < _koblazeSliceFirst && koblazeTableEndsSliceAfter(node, start + length) )
        return true;
    return inside || leaveOut();
}

// Layout snapshots live only as long as their document. They retain immutable
// styles and node geometry; text, resources and the DOM are shared. Fonts are
// resolved through the normal cache-loading path when restoring a layout.
bool ldomDocument::retainLayout(size_t maxBytes)
{
    clearAlternateLayout();
    if (!_rendered || _partial_rerendering_enabled || _pagesData.error())
        return false;
    const size_t base = sizeof(LayoutSnapshot) + _pagesData.size();
    if (base > maxBytes || size_t(_elemCount + 1) > (maxBytes - base) / sizeof(LayoutNode))
        return false;
    std::unique_ptr<LayoutSnapshot> snapshot(new LayoutSnapshot(_pagesData.size()));
    snapshot->nodes.reserve(_elemCount + 1);
    snapshot->bytes = base + size_t(_elemCount + 1) * sizeof(LayoutNode);
    std::set<css_style_rec_t *> styles;
    for (int i = 0; i <= _elemCount; ++i) {
        ldomNode *node = &_elemList[i >> TNC_PART_SHIFT][i & TNC_PART_MASK];
        if (!node->isElement())
            continue;
        LayoutNode entry;
        entry.node = node;
        entry.parent = node->getParentNode() ? node->getParentNode()->getDataIndex() : 0;
        entry.name = node->getNodeId();
        entry.children = node->getChildCount();
        node->getRenderData(entry.rect);
        // Snapshots own a style reference, not another node index reference.
        entry.style = _styles.get(getNodeStyleIndex(node->getDataIndex()));
        entry.method = node->getRendMethod();
        // Account for unique retained styles, including their variable data.
        if (!entry.style.isNull() && styles.insert(entry.style.get()).second) {
            SerialBuf style(1024, false);
            entry.style->serialize(style);
            snapshot->bytes += sizeof(css_style_rec_t) + style.size();
            if (style.error() || snapshot->bytes > maxBytes)
                return false;
        }
        snapshot->nodes.push_back(entry);
    }
    snapshot->pages << _pagesData;
    if (snapshot->pages.error())
        return false;
    snapshot->header = _hdr;
    snapshot->maxBytes = maxBytes;
    snapshot->elements = _elemCount;
    snapshot->texts = _textCount;
    _alternateLayout = std::move(snapshot);
    return true;
}

bool ldomDocument::swapLayout(LVRendPageList *pages)
{
    if (!_alternateLayout || !_rendered || _partial_rerendering_enabled)
        return false;
    LayoutSnapshot &snapshot = *_alternateLayout;
    if (snapshot.elements != _elemCount || snapshot.texts != _textCount) {
        clearAlternateLayout();
        return false;
    }
    // A render can add auto-boxes. Do not apply geometry to a different tree.
    for (const LayoutNode &entry : snapshot.nodes) {
        ldomNode *node = entry.node;
        if (!node->isElement() || node->getNodeId() != entry.name ||
            node->getChildCount() != entry.children ||
            (node->getParentNode() ? node->getParentNode()->getDataIndex() : 0) != entry.parent) {
            clearAlternateLayout();
            return false;
        }
    }
    // Capture the departing layout before changing any geometry. Both snapshots
    // fit the same cap; two exist only during this exchange.
    std::unique_ptr<LayoutSnapshot> target = std::move(_alternateLayout);
    retainLayout(target->maxBytes);
    clearRendBlockCache();
    resetNodeNumberingProps();
    for (LayoutNode &entry : target->nodes) {
        entry.node->setRenderData(entry.rect);
        // The cache loader rebuilds font references from empty node indices.
        clearNodeStyle(entry.node->getDataIndex());
        entry.node->setStyle(entry.style);
        entry.node->setRendMethod(entry.method);
    }
    _koblazeChangedMethods.clear();
    _koblazeChangedMethodsKnown = false;
    if (!updateLoadedStyles(true)) {
        clearAlternateLayout();
        _rendered = false;
        return false;
    }
    _pagesData.swap(target->pages);
    _hdr = target->header;
    _nodeStyleHash = 0;
    _doc_rendering_hash = _hdr.getRenderingHash();
    _pagesData.setPos(0);
    pages->clear();
    if (!pages->deserialize(_pagesData)) {
        clearAlternateLayout();
        _rendered = false;
        return false;
    }
    _toc_from_cache_valid = false;
    m_toc.invalidatePageNumbers();
    m_pagemap.invalidatePageInfo();
    setCacheFileStale(true);
    return true;
}
#endif

bool LVDocView::swapLayout() {
    if (!m_doc || !m_doc->swapLayout(&m_pages))
        return false;
    m_section_bounds_valid = false;
    _posIsSet = false;
    clearImageCache();
    return true;
}

bool LVDocView::koblazeSaveLayout( size_t candidateBytes ) {
    return m_doc && m_is_rendered && m_doc->koblazeSaveLayout(candidateBytes);
}

bool LVDocView::koblazeRestoreLayout() {
    if (!m_doc || !m_doc->koblazeRestoreLayout(&m_pages))
        return false;
    m_section_bounds_valid = false;
    _posIsSet = false;
    clearImageCache();
    m_is_rendered = true;
    return true;
}
