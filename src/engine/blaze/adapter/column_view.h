#pragma once
#include <lvdocview.h>
#include "engine/blaze/extensions/page_spacing.h"
#include <QRect>
#include <QtGlobal>
#include <algorithm>
#include <memory>
#include <vector>

namespace kobalt {
// CREngine gives (-1, -1) for a position without layout. A negative margin can
// also place content above the first page, so the sign of y does not tell.
inline bool hasLayout(const ldomXPointer &pointer)
{
    lvRect rect;
    return !pointer.isNull() && pointer.getRect(rect);
}

// Keep CREngine's pagination at one column. Public page numbers refer to whole
// screens, while source anchors remain the engine's original document positions.
class ColumnView final : public LVDocView
{
public:
    ColumnView() : LVDocView(32, true) { }

    struct CallbackTarget
    {
        ColumnView *view;
    };

    ~ColumnView() override
    {
        callbackTarget_->view = nullptr;
        setCallback(nullptr);
    }

    // Callback guards follow the view when its owner moves, and can detach
    // safely when a failed opening destroys the view before the guard exits.
    const std::shared_ptr<CallbackTarget> &callbackTarget() const { return callbackTarget_; }

    void setColumns(int count) { columns = count; }

    int columnWidth() const { return width + 2 * overflow; }

    void setHangingPunctuation(bool enabled) { hangingPunctuation = enabled; }

    int columnOffset(int column)
    {
        return (columns > 1 ? sideMargin - overflow : 0)
                + (rightToLeft() ? columns - 1 - column : column) * (width + gutter);
    }

    // The area of the text, on the surface that drawColumn() draws to.
    QRect textColumn() const
    {
        const int left = columns > 1 ? overflow : margins.left;
        return { left, margins.top, columnWidth() - 2 * left,
                 viewportHeight - margins.top - margins.bottom };
    }

    void setColumnSpacing(int pixels) { spacing = pixels; }

    void resizePage(int w, int h, lvRect value)
    {
        margins = value;
        viewportWidth = w;
        viewportHeight = h;
        // Side margins belong to the screen; spacing separates the text columns.
        // Hanging punctuation also needs paper inside each engine viewport.
        // Share the gutter evenly and keep the text width and origins unchanged.
        // CREngine clamps its viewport to 80 pixels. Reduce whitespace first
        // on small screens so its text geometry still matches our columns.
        const int minimumWidth = 80;
        sideMargin = qMin(margins.left, qMax(0, (w - minimumWidth * columns) / 2));
        const int available = qMax(minimumWidth * columns, w - 2 * sideMargin);
        gutter = columns > 1 ? qMin(spacing, (available - minimumWidth * columns) / (columns - 1))
                             : 0;
        width = columns > 1 ? qMax(1, (available - gutter * (columns - 1)) / columns) : w;
        // CREngine gives these side margins to each paragraph as its usable overflow.
        // Its render context includes them, so a
        // changed allowance lays the book out again, and a cached or retained layout
        // with the same allowance is reused.
        overflow = hangingPunctuation && columns > 1 ? qMin(sideMargin, gutter / 2) : 0;
        LVDocView::setPageMargins(
                columns > 1 ? lvRect(overflow, margins.top, overflow, margins.bottom) : margins);
        LVDocView::Resize(columnWidth(), h);
    }

    // A non-linear flow must be reachable on its own screen when ordinary
    // turns skip it. A short last screen has an empty trailing column.
    void groupColumns(bool separateFlows, bool chapterStartsSpread)
    {
        screenStarts.clear();
        auto *pages = getPageList();
        // Check the finished layout once. For nonnegative heights and ordered
        // page ends, the first end past y is FindNearestPage(y, 0).
        orderedPageEnds = pages->length() > 0;
        int previousEnd = 0;
        for (int i = 0; i < pages->length(); ++i) {
            const auto *page = pages->get(i);
            if (page->height < 0 || page->start + page->height < previousEnd)
                orderedPageEnds = false;
            previousEnd = page->start + page->height;
        }
        if (columns == 1 || (!separateFlows && !chapterStartsSpread))
            return;
        separateFlows = separateFlows && pages->hasNonLinearFlows();
        const auto startsChapter = chapterStartsSpread ? chapterColumns() : std::vector<bool>();
        if (!separateFlows && startsChapter.empty())
            return;
        for (int first = 0; first < pages->length();) {
            screenStarts.push_back(first);
            const auto flow = pages->get(first)->flow;
            int end = first + 1;
            while (end < pages->length() && end - first < columns
                   && (!separateFlows || pages->get(end)->flow == flow)
                   && (startsChapter.empty() || !startsChapter[end]))
                ++end;
            first = end;
        }
    }

    int getPageCount()
    {
        return screenStarts.empty() ? (LVDocView::getPageCount() + columns - 1) / columns
                                    : int(screenStarts.size());
    }

    // Inspect a physical column without changing the reading bookmark. A page
    // with only decoration can have its nearest text on a different spread.
    class ScopedColumn
    {
        ColumnView &view;
        int originalColumn;
        bool moved;

    public:
        ScopedColumn(ColumnView &view, int column)
            : view(view),
              originalColumn(view.LVDocView::getCurPage(true)),
              moved(column != originalColumn)
        {
            if (moved)
                view.LVDocView::goToPage(column, true, false);
        }

        ~ScopedColumn()
        {
            if (moved)
                view.LVDocView::goToPage(originalColumn, true, false);
        }
    };

    int firstColumn(int screen) const
    {
        if (screenStarts.empty())
            return screen * columns;
        return screen >= 0 && screen < int(screenStarts.size()) ? screenStarts[screen] : -1;
    }

    int columnCount(int screen)
    {
        const int first = firstColumn(screen);
        if (first < 0)
            return 0;
        const int end =
                screen + 1 < getPageCount() ? firstColumn(screen + 1) : LVDocView::getPageCount();
        return end - first;
    }

    int screenOfColumn(int column) const
    {
        if (column < 0 || screenStarts.empty())
            return column < 0 ? -1 : column / columns;
        return int(std::upper_bound(screenStarts.begin(), screenStarts.end(), column)
                   - screenStarts.begin())
                - 1;
    }

    int getCurPage(bool internal = false)
    {
        const int page = LVDocView::getCurPage(true);
        return internal ? page : screenOfColumn(page);
    }

    bool goToPage(int page, bool internal = false, bool updateBookmark = true, bool regulate = true)
    {
        return LVDocView::goToPage(internal ? page : firstColumn(page), true, updateBookmark,
                                   regulate);
    }

    ldomXPointer getPageBookmark(int page, bool precise = true, bool internal = false)
    {
        return LVDocView::getPageBookmark(internal ? page : firstColumn(page), precise, true);
    }

    // A continuation has no body height. Its body position is shared with
    // the next page, so save a character from the displayed note instead.
    ldomXPointer readingBookmark(int screen, ldomXPointer *reference = nullptr)
    {
        const int column = firstColumn(screen);
        const auto &page = *getPageList()->get(column);
        if (!page.height) {
            for (int i = 0; i < page.footnotes.length(); ++i) {
                const auto &note = page.footnotes[i];
                for (int y = note.start; y < note.start + note.height; ++y) {
                    auto pointer = getDocument()->createXPointer(lvPoint(0, y),
                                                                 PT_DIR_SCAN_FORWARD_LOGICAL_FIRST);
                    lvRect rect;
                    if (!pointer.isNull() && pointer.isText() && pointer.getRect(rect)
                        && rect.top >= note.start && rect.top < note.start + note.height) {
                        if (reference)
                            *reference = noteReference(column, pointer);
                        return pointer;
                    }
                }
            }
        }
        return getPageBookmark(screen);
    }

    // Only a saved continuation has a referring passage. Plain source positions
    // (including search and Contents) belong to the note's original chapter.
    int noteColumn(const ldomXPointer &pointer, const ldomXPointer &reference)
    {
        const int first = placedColumn(reference);
        lvRect rect;
        if (first < 0 || pointer.isNull() || !pointer.getRect(rect))
            return -1;
        auto *pages = getPageList();
        for (int column = first; column < pages->length(); ++column) {
            const auto &page = *pages->get(column);
            for (int i = 0; i < page.footnotes.length(); ++i) {
                const auto &note = page.footnotes[i];
                if (rect.top >= note.start && rect.top < note.start + note.height)
                    return column;
            }
            // The final fragment can share a column with the following prose.
            if (column > first && page.height)
                break;
        }
        return -1;
    }

    int getBookmarkPage(ldomXPointer pointer, bool internal = false)
    {
        const int page = LVDocView::getBookmarkPage(pointer, true);
        return internal ? page : screenOfColumn(page);
    }

    // On an existing layout, keep an unplaced anchor distinct from page zero.
    // getBookmarkPage() would look up the same coordinates a second time.
    int placedColumn(const ldomXPointer &pointer)
    {
        lvRect rect;
        if (pointer.isNull() || !pointer.getRect(rect))
            return -1;
        const int y = qMax(0, rect.top);
        auto *pages = getPageList();
        if (!orderedPageEnds)
            return pages->FindNearestPage(y, 0);
        return qMin(pages->length() - 1, blaze::spacingPage(*pages, 0, y));
    }

    int placedPage(const ldomXPointer &pointer) { return screenOfColumn(placedColumn(pointer)); }

    int getPageFlow(int page) { return LVDocView::getPageFlow(firstColumn(page)); }

    lString32 getPageText(bool wrap, int page = -1)
    {
        if (page < 0)
            page = getCurPage();
        lString32 text;
        for (int i = 0; i < columnCount(page); ++i) {
            if (i)
                text += U"\n";
            text += LVDocView::getPageText(wrap, firstColumn(page) + i);
        }
        return text;
    }

    bool verticalScreen(int screen)
    {
        return verticalPage(*getPageList()->get(firstColumn(screen)));
    }

    void drawColumn(LVDrawBuf &buffer, int page, int column)
    {
        const int physical =
                column < columnCount(page) ? firstColumn(page) + column : LVDocView::getPageCount();
        LVDocView::Draw(buffer, -1, physical, false, false);
    }

    ldomXPointer getNodeByPoint(lvPoint point, bool strict = false, bool selection = false)
    {
        const int screen = getCurPage();
        const int first = firstColumn(screen);
        const int count = columnCount(screen);
        for (int column = 0; column < count; ++column) {
            const auto &page = *getPageList()->operator[](first + column);
            const int left = columns > 1 ? columnOffset(column) + overflow : margins.left;
            const int right = columns > 1 ? left + width : viewportWidth - margins.right;
            if (point.x < left || point.x >= right)
                continue;
            if (!page.footnotes.length())
                continue;
            const bool vertical = verticalPage(page);
            int edge = noteEdge(page, left, vertical);
            for (int i = 0; i < page.footnotes.length(); ++i) {
                const auto &note = page.footnotes[i];
                const int offset = page.writing_mode == css_wm_vertical_lr ? point.x - edge
                        : vertical                                         ? edge - 1 - point.x
                                                                           : point.y - edge;
                if (offset >= 0 && offset < note.height)
                    return getDocument()->createXPointer(
                            lvPoint(vertical ? point.y - margins.top : point.x - left,
                                    note.start + offset),
                            PT_DIR_EXACT, strict);
                edge += vertical && page.writing_mode != css_wm_vertical_lr ? -note.height
                                                                            : note.height;
            }
        }
        if (columns == 1)
            return LVDocView::getNodeByPoint(point, strict, selection);
        point.x -= sideMargin;
        const int physical = qBound(0, (point.x + gutter / 2) / (width + gutter), columns - 1);
        const int local = point.x - physical * (width + gutter);
        if (local < -overflow || local >= width + overflow)
            return {};
        const int column = rightToLeft() ? columns - 1 - physical : physical;
        const int target = first + column;
        if (column >= count)
            return {};
        ScopedColumn restore(*this, target);
        point.x = local + overflow;
        return LVDocView::getNodeByPoint(point, strict, selection);
    }

    bool docToWindowPoint(lvPoint &point, bool bottom = false, bool fit = false)
    {
        // Page notes use their source coordinates in the DOM, but the engine
        // draws their fragments at the bottom or left of each referencing page.
        const int screen = getCurPage();
        const int first = firstColumn(screen);
        const int count = columnCount(screen);
        for (int column = 0; column < count; ++column) {
            const auto &page = *getPageList()->operator[](first + column);
            if (!page.footnotes.length())
                continue;
            const int left = columns > 1 ? columnOffset(column) + overflow : margins.left;
            const bool vertical = verticalPage(page);
            int edge = noteEdge(page, left, vertical);
            for (int i = 0; i < page.footnotes.length(); ++i) {
                const auto &note = page.footnotes[i];
                if (point.y >= note.start
                    && (point.y < note.start + note.height
                        || (bottom && point.y == note.start + note.height))) {
                    const int offset = point.y - note.start;
                    if (vertical) {
                        const int x = page.writing_mode == css_wm_vertical_lr ? edge + offset
                                                                              : edge - offset;
                        point = lvPoint(x, margins.top + point.x);
                    } else {
                        point = lvPoint(left + point.x, edge + offset);
                    }
                    return true;
                }
                edge += vertical && page.writing_mode != css_wm_vertical_lr ? -note.height
                                                                            : note.height;
            }
        }
        if (columns == 1)
            return LVDocView::docToWindowPoint(point, bottom, fit);
        const int target = getPageList()->FindNearestPage(point.y - (bottom ? 1 : 0), 0);
        if (target < first || target >= first + count)
            return false;
        ScopedColumn restore(*this, target);
        if (!LVDocView::docToWindowPoint(point, bottom, fit))
            return false;
        point.x += columnOffset(target - first);
        return true;
    }

    void getCurrentPageLinks(ldomXRangeList &list) override
    {
        if (columns == 1) {
            LVDocView::getCurrentPageLinks(list);
            return;
        }
        list.clear();
        const int screen = getCurPage();
        const int first = firstColumn(screen);
        const int count = columnCount(screen);
        for (int i = 0; i < count; ++i) {
            ScopedColumn restore(*this, first + i);
            ldomXRangeList links;
            LVDocView::getCurrentPageLinks(links);
            for (int j = 0; j < links.length(); ++j)
                list.add(new ldomXRange(*links[j]));
        }
    }

private:
    // Find the link on the preceding body column. A nearby line can wrap
    // away from the citation when the reader changes type size.
    ldomXPointer noteReference(int column, const ldomXPointer &note)
    {
        auto *pages = getPageList();
        const int boundary = pages->get(column)->start;
        while (column > 0 && !pages->get(column)->height)
            --column;
        ScopedColumn restore(*this, column);
        ldomXRangeList links;
        LVDocView::getCurrentPageLinks(links);
        for (int i = 0; i < links.length(); ++i) {
            const auto href = links[i]->getHRef();
            if (href.empty() || href[0] != '#')
                continue;
            const auto id = DecodeHTMLUrlString(href.substr(1));
            auto *target =
                    getDocument()->getNodeById(getDocument()->findAttrValueIndex(id.c_str()));
            for (auto *node = note.getNode(); node; node = node->getParentNode())
                if (node == target)
                    return links[i]->getStart();
        }
        // A nested note or a continuation in a sibling block may have no
        // direct link. Keep the last body line that preceded the break.
        return boundary > 0 ? getDocument()->createXPointer(lvPoint(0, boundary - 1),
                                                            PT_DIR_SCAN_BACKWARD_LOGICAL_FIRST)
                            : ldomXPointer();
    }

    std::vector<bool> chapterColumns()
    {
        auto *pages = getPageList();
        std::vector<bool> starts(pages->length());
        auto mark = [&](const ldomXPointer &anchor) {
            const int column = placedColumn(anchor);
            // Use the actual split chosen by the paginator. Ignore ordinary
            // page overflow, including headings that happen to wrap to the top.
            if (column <= 0 || column >= pages->length() || starts[column]
                || !(pages->get(column - 1)->flags & RN_PAGE_ENDS_AT_FORCED_BREAK))
                return;
            // A break earlier on this same page may belong to something else.
            // The chapter must start before the first text on the physical page.
            auto first = LVDocView::getPageBookmark(column, true, true);
            if (!first.isNull() && ldomXPointerEx(anchor).compare(ldomXPointerEx(first)) <= 0)
                starts[column] = true;
        };
        auto *document = getDocument();
        if (auto *body = document->nodeFromXPath(U"/body")) {
            for (int i = 0; i < body->getChildCount(); ++i) {
                auto *fragment = body->getChildNode(i);
                if (fragment->isElement() && fragment->isNodeName("DocFragment"))
                    mark(ldomXPointer(fragment, 0));
            }
        }
        // A publisher can put several chapters in one EPUB spine item.
        std::vector<LVTocItem *> pending{ document->getToc() };
        while (!pending.empty()) {
            auto *entry = pending.back();
            pending.pop_back();
            if (!entry)
                continue;
            mark(entry->getXPointer());
            for (int i = 0; i < entry->getChildCount(); ++i)
                pending.push_back(entry->getChild(i));
        }
        return starts;
    }

    bool verticalPage(const LVRendPageInfo &page)
    {
        return getPageList()->hasMixedWritingModes() ? css_wm_is_vertical(page.writing_mode)
                                                     : isVerticalText();
    }

    int noteEdge(const LVRendPageInfo &page, int left, bool vertical) const
    {
        int extent = 0;
        for (int i = 0; i < page.footnotes.length(); ++i)
            extent += page.footnotes[i].height;
        if (page.writing_mode == css_wm_vertical_lr)
            return (columns > 1 ? left + width : viewportWidth - margins.right) - extent;
        return vertical ? left + extent : viewportHeight - margins.bottom - extent;
    }

    bool rightToLeft()
    {
        return getDocument()
                && getDocument()->getProps()->getStringDef("doc.page-progression-direction")
                == U"rtl";
    }

    std::vector<int> screenStarts;
    bool orderedPageEnds = false;
    int columns = 1, width = 1, gutter = 0, spacing = 0, overflow = 0;
    bool hangingPunctuation = false;
    int viewportWidth = 1, viewportHeight = 1, sideMargin = 0;
    const std::shared_ptr<CallbackTarget> callbackTarget_ =
            std::make_shared<CallbackTarget>(CallbackTarget{ this });
    lvRect margins;
};
} // namespace kobalt
