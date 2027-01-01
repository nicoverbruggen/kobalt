#include "stop_point.h"
#include "publication/xhtml_scan.h"
#include "column_view.h"
#include "support/qt_compat.h"
#include "engine_document.h"
#include "reader_locations.h"
#include "reader_source.h"
#include "engine/engine_activity.h"
#include <lvdocview.h>
#include <QTextBoundaryFinder>
#include <QSet>
#include <QHash>
#include <vector>
#include <algorithm>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QXmlStreamReader>

namespace kobalt {
namespace {
QString qstring(const lString32 &s)
{
    return QString::fromUtf8(UnicodeToUtf8(s).c_str());
}

lString32 cre(const QString &s)
{
    return Utf8ToUnicode(s.toUtf8().constData());
}

// The bottom of a line for docToWindowPoint(). A page break in a tall table row can fall in
// the leading below the text, so the line box of the last line can end on the next page.
int lineBottomOnPage(ColumnView &view, int top, int bottom)
{
    const auto *pages = view.getPageList();
    const int screen = view.getCurPage();
    const int first = view.firstColumn(screen);
    for (int page = first; page < first + view.columnCount(screen); ++page) {
        const int end = pages->get(page)->start + pages->get(page)->height;
        if (top >= pages->get(page)->start && top < end)
            return qMin(bottom, end);
    }
    return bottom;
}

bool validTextEndpoint(ldomXPointerEx point)
{
    return !point.isNull() && point.isText() && point.getOffset() >= 0
            && point.getOffset() <= point.getNode()->getText().length() && point.isVisible();
}

QString fragmentAnchor(int item)
{
    return QStringLiteral("/body/DocFragment[%1]").arg(item + 1);
}

struct PageTextRange
{
    ldomXPointerEx start, end;
};

PageTextRange noteTextRange(ColumnView &view, const LVPageFootNoteInfo &note)
{
    auto *doc = view.getDocument();
    ldomXPointerEx start(
            doc->createXPointer(lvPoint(0, note.start), PT_DIR_SCAN_FORWARD_LOGICAL_FIRST));
    ldomXPointerEx end(
            doc->createXPointer(lvPoint(view.columnWidth(), note.start + note.height - 1),
                                PT_DIR_SCAN_BACKWARD_LOGICAL_LAST));
    if (end.isText() && end.getOffset() < end.getNode()->getText().length())
        end.setOffset(end.getOffset() + 1);
    return { start, end };
}

QVector<PageTextRange> pageTextRanges(ColumnView &view)
{
    auto *doc = view.getDocument();
    const int current = view.getCurPage();
    QVector<PageTextRange> ranges;
    const auto append = [&](ldomXPointerEx start, ldomXPointerEx end) {
        if (!start.isNull() && !end.isNull() && start.compare(end) < 0)
            ranges.append({ start, end });
    };
    append(ldomXPointerEx(view.getPageBookmark(current)),
           current + 1 < view.getPageCount() ? ldomXPointerEx(view.getPageBookmark(current + 1))
                                             : ldomXRange(doc->getRootNode(), true).getEnd());
    // Notes can come from another source section. Resolve only the fragments
    // drawn on this screen, so a long note does not format remote text.
    for (int column = 0; column < view.columnCount(current); ++column) {
        const auto &page = *view.getPageList()->operator[](view.firstColumn(current) + column);
        for (int i = 0; i < page.footnotes.length(); ++i) {
            const auto range = noteTextRange(view, page.footnotes[i]);
            append(range.start, range.end);
        }
    }
    std::sort(ranges.begin(), ranges.end(), [](const PageTextRange &a, const PageTextRange &b) {
        return a.start.compare(b.start) < 0;
    });
    QVector<PageTextRange> merged;
    for (const auto &range : ranges) {
        if (merged.isEmpty() || merged.last().end.compare(range.start) < 0) {
            merged.append(range);
        } else if (merged.last().end.compare(range.end) < 0) {
            merged.last().end = range.end;
        }
    }
    return merged;
}

// Collapse whitespace in search context, but keep one space at an edge that
// had one. The match joins its context without guessing at word boundaries.
QString contextText(ldomXRange &range, bool beforeMatch)
{
    const auto text = qstring(range.getRangeText());
    auto result = text.simplified();
    if (result.isEmpty())
        return result;
    // getRangeText inserts a delimiter only between two text fragments. At
    // the match edge one fragment is outside the range, so check for a visible
    // <br> with the same one-character step used for word selection.
    bool atBreak = false;
    if (range.getStart().getNode() != range.getEnd().getNode()) {
        auto edge = beforeMatch ? range.getEnd() : range.getStart();
        atBreak =
                beforeMatch ? !edge.prevVisibleChar(true, true) : !edge.nextVisibleChar(true, true);
    }
    if (text.at(0).isSpace() || (!beforeMatch && atBreak))
        result.prepend(' ');
    if (text.at(text.size() - 1).isSpace() || (beforeMatch && atBreak))
        result.append(' ');
    return result;
}
} // namespace

// Engine pointers belong to one document and one rendered DOM. Reflow can
// change boxing nodes, so even source-only comparisons use the layout epoch.
struct EngineDocument::SourceIndex
{
    struct Position
    {
        ldomXPointerEx pointer;
        int page[2] = { -2, -2 }; // Normal anchor and exclusive passage end.
        int textEndpoint = -1;

        bool selectable()
        {
            if (textEndpoint < 0)
                textEndpoint = !pointer.isNull() && pointer.isText() && pointer.getOffset() >= 0
                        && pointer.getOffset() <= pointer.getNode()->getText().length()
                        && pointer.isVisible();
            return textEndpoint;
        }
    };

    struct Range
    {
        int start, end, input;
    };

    struct Node
    {
        int range, left = -1, right = -1, maximumEnd;
    };

    // A lookup document is temporary. Keep only the source order of verified
    // text positions, never its nodes. Bound both the path and key storage.
    QCache<QString, QVector<int>> textOrders{ 512 * 1024 };
    std::shared_ptr<ReaderSource::SelectionEndpoints> selectionEndpoints;
    quint64 layout = 0;
    qint64 retainedBytes = 0;
    QHash<QString, int> lookup;
    std::vector<Position> positions;
    QVector<QPair<QString, QString>> ranges;
    QVector<Range> compiled;
    QVector<Node> tree;
    bool ordered = true;
    int root = -1;

    int buildTree(QVector<int> &order, int first, int last)
    {
        if (first == last)
            return -1;
        const int middle = first + (last - first) / 2;
        const int node = tree.size();
        tree.append({ order[middle], -1, -1, compiled[order[middle]].end });
        const int left = buildTree(order, first, middle),
                  right = buildTree(order, middle + 1, last);
        tree[node].left = left;
        tree[node].right = right;
        for (const int child : { left, right }) {
            if (child >= 0
                && positions[tree[node].maximumEnd].pointer.compare(
                           positions[tree[child].maximumEnd].pointer)
                        < 0)
                tree[node].maximumEnd = tree[child].maximumEnd;
        }
        return node;
    }

    void query(int node, const ldomXPointerEx &first, const ldomXPointerEx &last,
               QVector<int> &result) const
    {
        if (node < 0 || positions[tree[node].maximumEnd].pointer.compare(first) <= 0)
            return;
        const auto &entry = compiled[tree[node].range];
        query(tree[node].left, first, last, result);
        if (positions[entry.start].pointer.compare(last) >= 0)
            return;
        if (first.compare(positions[entry.end].pointer) < 0)
            result.append(entry.input);
        query(tree[node].right, first, last, result);
    }

    QVector<int> intersections(const ldomXPointerEx &first, const ldomXPointerEx &last) const
    {
        QVector<int> result;
        if (ordered && !(first.isElement() && first.getOffset() > 0)
            && !(last.isElement() && last.getOffset() > 0)) {
            query(root, first, last, result);
            std::sort(result.begin(), result.end());
        } else {
            for (const auto &range : compiled)
                if (positions[range.start].pointer.compare(last) < 0
                    && first.compare(positions[range.end].pointer) < 0)
                    result.append(range.input);
        }
        return result;
    }
};

QPair<int, qint64> EngineDocument::sourceIndexUsage() const
{
    if (!sourceIndex_)
        return {};
    const auto &index = *sourceIndex_;
    return { int(index.positions.size()),
             index.retainedBytes + qint64(index.ranges.capacity()) * sizeof(QPair<QString, QString>)
                     + qint64(index.compiled.capacity()) * sizeof(SourceIndex::Range)
                     + qint64(index.tree.capacity()) * sizeof(SourceIndex::Node) };
}

std::shared_ptr<EngineDocument::SourceIndex>
EngineDocument::sourceIndex(const QStringList &anchors, const std::function<bool()> &current) const
{
    // Allow room for highlight endpoints, bookmarks and a changing draft.
    // The byte budget includes UTF-16 key payloads, pointer records and a
    // conservative hash allocation allowance. Range/tree arrays have their
    // separate fixed 2001-entry bound and fit in the reserved 256 KiB.
    constexpr int maximumPositions = 8192;
    constexpr qint64 maximumBytes = 4 * 1024 * 1024 - 256 * 1024;
    const auto layout = layoutSignature();
    if (!sourceIndex_ || sourceIndex_->layout != layout) {
        sourceIndex_ = std::make_shared<SourceIndex>();
        sourceIndex_->layout = layout;
    }
    auto index = sourceIndex_;
    QSet<QString> missing;
    qint64 missingBytes = 0;
    const auto collect = [&] {
        missing.clear();
        missingBytes = 0;
        int processed = 0;
        for (const auto &anchor : anchors) {
            if (processed++ % 64 == 0 && current && !current())
                return false;
            if (!index->lookup.contains(anchor) && !missing.contains(anchor)) {
                missing.insert(anchor);
                missingBytes +=
                        sizeof(SourceIndex::Position) + 96 + qint64(anchor.size()) * sizeof(QChar);
            }
        }
        return true;
    };
    if (!collect())
        return {};
    if (index->positions.size() + size_t(missing.size()) > maximumPositions
        || index->retainedBytes + missingBytes > maximumBytes) {
        // Replace the whole cache, including its interval tree. Its integer
        // references must never survive eviction of their source positions.
        index = std::make_shared<SourceIndex>();
        index->layout = layout;
        if (!collect())
            return {};
        if (missing.size() <= maximumPositions && missingBytes <= maximumBytes)
            sourceIndex_ = index;
        else
            sourceIndex_.reset(); // Oversized caller data is used only for this call.
    }
    index->positions.reserve(index->positions.size() + missing.size());
    auto *doc = engine_->getDocument();
    int processed = 0;
    for (const auto &anchor : missing) {
        if (processed++ % 64 == 0) {
            engineActivity().checkpoint();
            if (current && !current())
                return {};
        }
        SourceIndex::Position entry;
        if (!anchor.isEmpty())
            entry.pointer = ldomXPointerEx(doc->createXPointer(cre(source_->mapPosition(anchor))));
        // Do not keep a caller's oversized QString allocation alive when its
        // logical key is short. Range snapshots share these compact key copies.
        index->lookup.insert(QString(anchor.constData(), anchor.size()),
                             int(index->positions.size()));
        index->positions.push_back(std::move(entry));
        index->retainedBytes +=
                sizeof(SourceIndex::Position) + 96 + qint64(anchor.size()) * sizeof(QChar);
    }
    return index;
}

bool EngineDocument::inWindow(ldomNode *node) const
{
    if (windowFirst_ < 0)
        return true;
    while (node && !node->isNodeName("DocFragment"))
        node = node->getParentNode();
    if (!node)
        return false;
    const int item = node->getNodeIndex();
    return item >= windowFirst_ && item <= windowLast_;
}

QVector<int> EngineDocument::pagesOf(const QStringList &positions, bool rangeEndpoints,
                                     QVector<int> *sourceOrder, std::function<bool()> current) const
{
    QVector<int> pages;
    if (sourceOrder)
        sourceOrder->fill(-1, positions.size());
    if (!engine_) {
        pages.fill(-1, positions.size());
        return pages;
    }
    if (current && !current())
        return {};
    const auto index = sourceIndex(positions, current);
    if (!index)
        return {};
    QVector<int> resolved;
    resolved.reserve(positions.size());
    for (int i = 0; i < positions.size(); ++i) {
        if (i % 64 == 0) {
            engineActivity().checkpoint();
            if (current && !current())
                return {};
        }
        const int positionIndex = index->lookup.value(positions[i]);
        resolved.append(positionIndex);
        auto &entry = index->positions[positionIndex];
        const bool exclusive = rangeEndpoints && i % 2 == 1;
        // A live continuation shares its source pointer with the original
        // text and other citations. Never cache its screen as the source page.
        if (!exclusive && !noteReference_.isEmpty() && positions[i] == anchor_) {
            pages.append(page());
            continue;
        }
        // Passage ends are exclusive. Locate their preceding character so a
        // boundary exactly at the next page does not add an empty final page.
        if (entry.page[exclusive] == -2) {
            if (current && !current())
                return {};
            auto pointer = entry.pointer;
            if (exclusive && !pointer.isNull())
                pointer.prevVisibleChar(false);
            // In a slice, textBefore() counts the start of the next spine item
            // as 0, inside a slice that starts at 0, so check the window first.
            bool inSlice = pointer.isNull() || inWindow(pointer.getNode());
            // An image-only spine item fits in one slice. Its bookmark has
            // page coordinates but no character offset inside a text range.
            if (inSlice && slices() && !pointer.isNull() && spineItemText() > 0) {
                // The pages after the end of the slice show the start of
                // the next slice until that slice has its layout. Text on
                // them is on those pages.
                const bool lookAhead = visiblePages_ > 0 && !sliceLookAheadHidden_;
                const int end = lookAhead
                        ? qMin(spineItemText(),
                               sliceForcedEnd_ > 0 ? sliceForcedEnd_ : sliceFirst_ + sliceReach())
                        : sliceEnd_;
                const int before = textBefore(pointer);
                // The layout holds each block that starts before its end as
                // a whole, so the text of the last block runs past the end.
                int blockStart = before;
                if (lookAhead) {
                    auto *block = pointer.getNode();
                    while (block && (block->isText() || block->getRendMethod() != erm_final))
                        block = block->getParentNode();
                    if (block && !block->isNodeName("DocFragment")) {
                        const int start = textBeforeBlock(block);
                        if (start >= 0)
                            blockStart = start;
                    }
                }
                inSlice = before >= sliceFirst_ && blockStart < end;
            }
            entry.page[exclusive] = inSlice ? engine_->placedPage(pointer) : -1;
        }
        pages.append(entry.page[exclusive]);
    }
    if (sourceOrder) {
        QVector<int> indices;
        for (int i = 0; i < positions.size(); ++i)
            if (!index->positions[resolved[i]].pointer.isNull())
                indices.append(i);
        std::stable_sort(indices.begin(), indices.end(), [&](int a, int b) {
            return index->positions[resolved[a]].pointer.compare(
                           index->positions[resolved[b]].pointer)
                    < 0;
        });
        for (int rank = 0; rank < indices.size(); ++rank)
            (*sourceOrder)[indices[rank]] = rank;
    }
    return current && !current() ? QVector<int>() : pages;
}

QString EngineDocument::pageStart(int page, QString *citation) const
{
    if (citation)
        citation->clear();
    if (!engine_ || page < 0 || page >= pages())
        return {};
    ldomXPointer reference;
    auto start = engine_->readingBookmark(page, citation ? &reference : nullptr);
    if (citation && !reference.isNull())
        *citation = qstring(reference.toString());
    return qstring(start.toString());
}

QString EngineDocument::pageExcerpt(int page) const
{
    if (!engine_ || page < 0 || page >= pages())
        return {};
    const auto &first = *engine_->getPageList()->get(engine_->firstColumn(page));
    QString excerpt;
    if (!first.height && first.footnotes.length()) {
        // A continuation can share a spread with the next page of prose.
        // Begin at the visible note fragment, not the next body paragraph.
        for (int i = 0; i < first.footnotes.length() && excerpt.size() < 200; ++i) {
            auto span = noteTextRange(*engine_, first.footnotes[i]);
            if (span.start.isNull() || span.end.isNull() || span.start.compare(span.end) >= 0)
                continue;
            excerpt += ' ';
            excerpt += qstring(ldomXRange(span.start, span.end).getRangeText());
        }
    } else
        excerpt = qstring(engine_->getPageText(false, page));
    excerpt = excerpt.simplified().left(200);
    // Half a surrogate pair cannot be stored.
    if (!excerpt.isEmpty() && excerpt.at(excerpt.size() - 1).isHighSurrogate())
        excerpt.chop(1);
    return excerpt;
}

namespace {
AnnotationToken sourceWord(ColumnView *engine, QSize size, ldomXPointerEx hit,
                           bool annotation = false, bool geometry = true)
{
    AnnotationToken result;
    if (hit.isNull() || !hit.isText() || !hit.isVisible()) {
        return result;
    }
    // Collect a bounded window in this rendered block, retaining a pointer for
    // every UTF-16 unit. Stop at hard breaks but keep inline words together.
    auto previous = [](ldomXPointerEx &p) { return p.prevVisibleChar(true, true); };
    auto next = [](ldomXPointerEx &p) {
        if (!p.nextVisibleChar(true, true))
            return false;
        if (p.getOffset() == p.getNode()->getText().length())
            return p.nextVisibleChar(true, true);
        return true;
    };
    if (hit.getOffset() >= hit.getNode()->getText().length() && !previous(hit))
        return result;
    auto first = hit;
    for (int i = 0; i < 256; ++i) {
        auto p = first;
        if (!previous(p))
            break;
        first = p;
    }
    QString text;
    QVector<ldomXPointerEx> positions;
    int offset = -1;
    auto cursor = first;
    for (int count = 0; count < 513; ++count) {
        const auto nodeText = cursor.getNode()->getText();
        if (cursor.getOffset() < 0 || cursor.getOffset() >= nodeText.length())
            break;
        if (cursor == hit)
            offset = text.size();
        const char32_t character = nodeText[cursor.getOffset()];
        // A discretionary hyphen is layout, not part of the dictionary key.
        if (character != 0xad) {
            const auto piece = kobalt::qt::character(character);
            text += piece;
            for (int i = 0; i < piece.size(); ++i)
                positions.append(cursor);
        }
        if (!next(cursor))
            break;
    }
    if (offset < 0 || offset >= text.size())
        return result;
    auto scalar = [&text](int at) {
        const auto points = text.mid(at, 2).toUcs4();
        return points.isEmpty() ? char32_t(0) : char32_t(points.first());
    };
    auto prior = [&text](int at) {
        --at;
        if (at > 0 && text.at(at).isLowSurrogate() && text.at(at - 1).isHighSurrogate()) {
            --at;
        }
        return at;
    };
    auto following = [&text](int at) { return at + (text.at(at).isHighSurrogate() ? 2 : 1); };
    auto wordBounds = [&] {
        QTextBoundaryFinder words(QTextBoundaryFinder::Word, text);
        words.setPosition(offset);
        if (!words.isAtBoundary() && words.toPreviousBoundary() < 0)
            return qMakePair(-1, -1);
        const int begin = words.position();
        // Qt can delimit a letter and its marks without classifying it as a word.
        // Use that segment for lookup and highlighting in unsegmented scripts.
        const bool letter = QChar::isLetter(scalar(begin));
        if (!letter && !(words.boundaryReasons() & QTextBoundaryFinder::StartOfItem))
            return qMakePair(-1, -1);
        const int end = words.toNextBoundary();
        if (end <= offset || end - begin > 256
            || (!letter && !(words.boundaryReasons() & QTextBoundaryFinder::EndOfItem)))
            return qMakePair(-1, -1);
        return qMakePair(begin, end);
    };
    const auto bounds = wordBounds();
    const bool punctuation = annotation && bounds.first < 0 && QChar::isPunct(scalar(offset));
    int begin = bounds.first, end = bounds.second;
    if (punctuation) {
        begin = offset;
        end = following(offset);
        while (begin > 0 && QChar::isPunct(scalar(prior(begin)))) {
            begin = prior(begin);
        }
        while (end < text.size() && QChar::isPunct(scalar(end))) {
            end = following(end);
        }
    } else if (begin < 0) {
        return result;
    }
    if (end - begin > 256) {
        return result;
    }
    // Do not silently truncate a word at the bounded window's edges.
    auto before = first;
    auto after = positions.back();
    if ((begin == 0 && previous(before)) || (end == text.size() && next(after)))
        return result;
    auto startPointer = positions[begin], endPointer = positions[end - 1];
    endPointer.setOffset(endPointer.getOffset() + 1);
    if (geometry) {
        ldomXRange range(startPointer, endPointer);
        LVArray<lvRect> rectangles;
        range.getSegmentRects(rectangles);
        for (int i = 0; i < rectangles.length(); ++i) {
            const auto &r = rectangles[i];
            lvPoint top(r.left, r.top);
            lvPoint bottom(r.right, lineBottomOnPage(*engine, r.top, r.bottom));
            if (!engine->docToWindowPoint(top) || !engine->docToWindowPoint(bottom, true))
                continue;
            const QRect rect(qMin(top.x, bottom.x), qMin(top.y, bottom.y), qAbs(bottom.x - top.x),
                             qAbs(bottom.y - top.y));
            const auto clipped = rect.intersected(QRect(QPoint(), size));
            if (clipped.isEmpty())
                continue;
            result.rectangles.append(clipped);
        }
    }
    result.punctuation = punctuation;
    result.text = text.mid(begin, end - begin);
    result.start = qstring(startPointer.toString());
    result.end = qstring(endPointer.toString());
    if (annotation && !punctuation) {
        auto opening = [&scalar](int at) {
            const auto c = scalar(at);
            const auto category = QChar::category(c);
            return category == QChar::Punctuation_Open
                    || category == QChar::Punctuation_InitialQuote || c == '\'' || c == '"';
        };
        auto closing = [&scalar](int at) {
            const auto c = scalar(at);
            const auto category = QChar::category(c);
            return QChar::isPunct(c) && category != QChar::Punctuation_Open
                    && category != QChar::Punctuation_InitialQuote;
        };
        int outerStart = begin, outerEnd = end;
        while (outerStart > 0 && opening(prior(outerStart))) {
            outerStart = prior(outerStart);
        }
        while (outerEnd < text.size() && closing(outerEnd)) {
            outerEnd = following(outerEnd);
        }
        // Never expose a boundary truncated by the bounded source window.
        if (outerStart < begin && !(outerStart == 0 && previous(before))) {
            result.startBeforePunctuation = qstring(positions[outerStart].toString());
        }
        if (outerEnd > end && !(outerEnd == text.size() && next(after))) {
            auto pointer = positions[outerEnd - 1];
            pointer.setOffset(pointer.getOffset() + 1);
            result.endAfterPunctuation = qstring(pointer.toString());
        }
    }
    return result;
}

bool sentenceTerminal(char32_t c)
{
    return c == '.' || c == '!' || c == '?' || c == 0x3002 || c == 0xff01 || c == 0xff1f
            || c == 0x061f || c == 0x06d4 || c == 0x0964 || c == 0x0965;
}

bool ambiguousPeriod(const QString &text, int position, bool blockEnd)
{
    if (position <= 0 || text[position] != '.') {
        return false;
    }
    int begin = position;
    while (begin > 0
           && (text[begin - 1].isLetterOrNumber() || text[begin - 1].isMark()
               || text[begin - 1] == '.')) {
        --begin;
    }
    const auto word = text.mid(begin, position - begin).toLower();
    static const QSet<QString> abbreviations = { "mr", "mrs", "ms",  "dr",  "prof", "st",  "sr",
                                                 "jr", "vs",  "etc", "fig", "inc",  "e.g", "i.e" };
    if (text[position - 1].isDigit()) {
        // A decimal point or a leading list number does not finish a sentence.
        return (position + 1 < text.size() && text[position + 1].isDigit())
                || text.left(begin).trimmed().isEmpty();
    }
    int next = position + 1;
    while (next < text.size() && text[next].isSpace())
        ++next;
    if (word == "no")
        return next < text.size() ? text[next].isDigit() || text[begin].isUpper() : !blockEnd;
    if (word.normalized(QString::NormalizationForm_C).size() == 1)
        return next < text.size() || !blockEnd;
    return word.contains('.') || abbreviations.contains(word);
}

QChar openingFor(QChar closing)
{
    switch (closing.unicode()) {
    case ')':
        return '(';
    case ']':
        return '[';
    case '}':
        return '{';
    case 0x201d:
        return QChar(0x201c);
    case 0x2019:
        return QChar(0x2018);
    case 0x300d:
        return QChar(0x300c);
    case 0x300f:
        return QChar(0x300e);
    case 0xff09:
        return QChar(0xff08);
    case 0x00bb:
        return QChar(0x00ab);
    case '"':
        return '"';
    case '\'':
        return '\'';
    default:
        return {};
    }
}

struct SentenceContext
{
    QString text;
    QVector<ldomXPointerEx> positions;
    int wordStart = -1, wordEnd = -1;
    bool blockStart = false, blockEnd = false;
};

SentenceContext sentenceContext(ColumnView *engine, const WordSelection &word,
                                const std::function<bool()> &current, int followingLimit = 512)
{
    SentenceContext result;
    auto *doc = engine->getDocument();
    ldomXPointerEx end(doc->createXPointer(cre(word.end)));
    auto hit = end;
    if (!hit.prevVisibleChar(true)) {
        return {};
    }
    // Context is temporary and bounded. A truncated leading sentence is never
    // treated as complete. Keep source pointers for every UTF-16 text unit.
    const ldomXPointerEx wordPointer(doc->createXPointer(cre(word.start)));
    auto first = hit;
    auto &blockStart = result.blockStart;
    for (int i = 0; i < 8192; ++i) {
        if (i % 128 == 0) {
            engineActivity().checkpoint();
            if (current && !current()) {
                return {};
            }
        }
        auto before = first;
        if (!before.prevVisibleChar(true)) {
            blockStart = true;
            break;
        }
        first = before;
    }
    auto &text = result.text;
    auto &positions = result.positions;
    auto &wordStart = result.wordStart;
    auto &wordEnd = result.wordEnd;
    auto &blockEnd = result.blockEnd;
    auto cursor = first;
    for (int i = 0; i < 16384; ++i) {
        if (i % 128 == 0) {
            engineActivity().checkpoint();
            if (current && !current()) {
                return {};
            }
        }
        const auto source = cursor.getNode()->getText();
        if (cursor.getOffset() < 0 || cursor.getOffset() >= source.length()) {
            break;
        }
        if (cursor == wordPointer) {
            wordStart = text.size();
        }
        const auto c = source[cursor.getOffset()];
        if (c != 0xad) {
            const auto piece = qt::character(c);
            text += piece;
            for (int n = 0; n < piece.size(); ++n) {
                positions.append(cursor);
            }
        }
        auto after = cursor;
        after.setOffset(after.getOffset() + 1);
        if (after == end) {
            wordEnd = text.size();
        }
        if (wordEnd >= 0 && text.size() - wordEnd > followingLimit) {
            break;
        }
        if (!cursor.nextVisibleChar(true)) {
            blockEnd = true;
            break;
        }
        if (cursor.getOffset() == cursor.getNode()->getText().length()
            && !cursor.nextVisibleChar(true)) {
            blockEnd = true;
            break;
        }
    }
    if (wordStart < 0 || wordEnd < 0 || wordEnd >= text.size()) {
        return {};
    }
    return result;
}

QString sentenceEnding(ColumnView *engine, QSize size, const TextRange &range,
                       const std::function<bool()> &current)
{
    auto *doc = engine->getDocument();
    ldomXPointerEx start(doc->createXPointer(cre(range.start))),
            end(doc->createXPointer(cre(range.end)));
    auto hit = end;
    if (!hit.prevVisibleChar(true)) {
        return {};
    }
    const auto word = sourceWord(engine, size, hit, true, false);
    if (word.punctuation || word.end != range.end || word.endAfterPunctuation.isEmpty()) {
        return {};
    }
    const auto context = sentenceContext(engine, word, current);
    const auto &text = context.text;
    const auto &positions = context.positions;
    const int wordStart = context.wordStart, wordEnd = context.wordEnd;
    const bool blockStart = context.blockStart, blockEnd = context.blockEnd;
    if (wordStart < 0 || wordEnd < 0) {
        return {};
    }
    const auto suffix = qstring(
            ldomXRange(end, ldomXPointerEx(doc->createXPointer(cre(word.endAfterPunctuation))))
                    .getRangeText());
    const auto marks = suffix.toUcs4();
    if (marks.isEmpty() || !sentenceTerminal(marks.first()) || suffix.contains(QChar(0x2026))
        || suffix.contains("..")) {
        return {};
    }
    if (ambiguousPeriod(text, wordEnd, blockEnd)) {
        return {};
    }
    QTextBoundaryFinder sentences(QTextBoundaryFinder::Sentence, text);
    sentences.setPosition(wordStart);
    int sentenceStart = sentences.isAtBoundary() ? wordStart : sentences.toPreviousBoundary();
    if (sentenceStart < 0 || (sentenceStart == 0 && !blockStart)) {
        return {};
    }
    // Do not mistake an abbreviation or an initial for the preceding sentence.
    int preceding = sentenceStart - 1;
    while (preceding >= 0
           && (text[preceding].isSpace() || text[preceding] == '"' || text[preceding] == '\'')) {
        --preceding;
    }
    if (preceding >= 0 && ambiguousPeriod(text, preceding, blockEnd)) {
        return {};
    }
    sentences.setPosition(wordEnd);
    const int sentenceEnd = sentences.toNextBoundary();
    if (sentenceEnd < 0 || (sentenceEnd == text.size() && !blockEnd)) {
        return {};
    }
    const auto tail = text.mid(wordEnd, sentenceEnd - wordEnd).trimmed();
    if (tail != suffix) {
        return {};
    }
    // Find the sentence's first annotation word, including CJK/Thai boundaries,
    // rather than assuming that words are separated by spaces.
    int firstWord = sentenceStart;
    while (firstWord < wordStart && (text[firstWord].isSpace() || text[firstWord].isPunct())) {
        ++firstWord;
    }
    if (firstWord >= positions.size() || start.compare(positions[firstWord]) > 0) {
        return {};
    }
    int included = 0;
    while (included < suffix.size() && sentenceTerminal(suffix[included].unicode())) {
        ++included;
    }
    // Only unmatched openers inside the bounded selected context can justify
    // closers. This includes a quotation spanning sentences, but an earlier
    // completed quotation cannot supply an opener.
    QVector<QChar> opened;
    for (int i = 0; i < wordEnd; ++i) {
        if (start.compare(positions[i]) > 0) {
            continue;
        }
        const auto c = text[i];
        if ((c == '\'' || c == QChar(0x2019)) && i > 0 && i + 1 < text.size()
            && text[i - 1].isLetterOrNumber() && text[i + 1].isLetterOrNumber()) {
            continue;
        }
        const auto match = openingFor(c);
        if (!match.isNull() && !opened.isEmpty() && opened.back() == match) {
            opened.removeLast();
        } else if (c == '(' || c == '[' || c == '{' || c == QChar(0x201c) || c == QChar(0x2018)
                   || c == QChar(0x300c) || c == QChar(0x300e) || c == QChar(0xff08)
                   || c == QChar(0x00ab) || c == '"' || c == '\'') {
            opened.append(c);
        }
    }
    for (; included < suffix.size(); ++included) {
        const auto opening = openingFor(suffix[included]);
        if (opening.isNull() || opened.isEmpty() || opened.back() != opening) {
            break;
        }
        opened.removeLast();
    }
    if (included <= 0 || wordEnd + included > positions.size()) {
        return {};
    }
    auto pointer = positions[wordEnd + included - 1];
    pointer.setOffset(pointer.getOffset() + 1);
    return qstring(pointer.toString());
}

struct SentenceOpening
{
    QString start, completeEnd;
};

SentenceOpening sentenceOpening(ColumnView *engine, QSize size, const TextRange &range,
                                const std::function<bool()> &current)
{
    auto *doc = engine->getDocument();
    const ldomXPointerEx start(doc->createXPointer(cre(range.start)));
    const auto word = sourceWord(engine, size, start, true, false);
    if (word.punctuation || word.start != range.start || word.startBeforePunctuation.isEmpty()) {
        return {};
    }
    const auto context = sentenceContext(engine, word, current, 8192);
    if (context.wordStart < 0 || context.wordEnd < 0) {
        return {};
    }
    QTextBoundaryFinder sentences(QTextBoundaryFinder::Sentence, context.text);
    sentences.setPosition(context.wordStart);
    const int beginning =
            sentences.isAtBoundary() ? context.wordStart : sentences.toPreviousBoundary();
    if (beginning < 0 || (beginning == 0 && !context.blockStart)) {
        return {};
    }
    int firstWord = beginning;
    while (firstWord < context.wordStart
           && (context.text[firstWord].isSpace() || context.text[firstWord].isPunct())) {
        ++firstWord;
    }
    if (firstWord != context.wordStart) {
        return {};
    }
    sentences.setPosition(context.wordEnd);
    const int sentenceEnd = sentences.toNextBoundary();
    if (sentenceEnd < 0 || (sentenceEnd == context.text.size() && !context.blockEnd)) {
        return {};
    }
    int terminal = sentenceEnd - 1;
    while (terminal >= context.wordEnd
           && (context.text[terminal].isSpace() || !openingFor(context.text[terminal]).isNull())) {
        --terminal;
    }
    while (terminal >= context.wordEnd && sentenceTerminal(context.text[terminal].unicode())) {
        --terminal;
    }
    ++terminal;
    if (terminal < context.wordEnd || terminal >= context.positions.size()
        || !sentenceTerminal(context.text[terminal].unicode())) {
        return {};
    }
    auto lastHit = context.positions[terminal];
    if (!lastHit.prevVisibleChar(true)) {
        return {};
    }
    const auto lastWord = sourceWord(engine, size, lastHit, true, false);
    if (lastWord.punctuation || lastWord.text.isEmpty()) {
        return {};
    }
    const QString rawEnd = lastWord.end;
    const auto provisionalText =
            qstring(ldomXRange(
                            ldomXPointerEx(doc->createXPointer(cre(word.startBeforePunctuation))),
                            ldomXPointerEx(doc->createXPointer(cre(rawEnd))))
                            .getRangeText())
                    .simplified();
    const TextRange provisional{ word.startBeforePunctuation, rawEnd, provisionalText };
    const auto complete = sentenceEnding(engine, size, provisional, current);
    if (complete.isEmpty()) {
        return {};
    }
    const ldomXPointerEx openingStart(doc->createXPointer(cre(word.startBeforePunctuation)));
    QVector<QChar> opened;
    for (int i = 0; i < context.text.size(); ++i) {
        if (i % 128 == 0) {
            engineActivity().checkpoint();
            if (current && !current()) {
                return {};
            }
        }
        if (context.positions[i].compare(openingStart) < 0) {
            continue;
        }
        const auto c = context.text[i];
        if ((c == '\'' || c == QChar(0x2019)) && i > 0 && i + 1 < context.text.size()
            && context.text[i - 1].isLetterOrNumber() && context.text[i + 1].isLetterOrNumber()) {
            continue;
        }
        const auto match = openingFor(c);
        if (!match.isNull() && !opened.isEmpty() && opened.back() == match) {
            opened.removeLast();
            if (opened.isEmpty() && i >= context.wordStart) {
                auto pairedEnd = context.positions[i];
                pairedEnd.setOffset(pairedEnd.getOffset() + 1);
                const ldomXPointerEx completeEnd(doc->createXPointer(cre(complete)));
                return { word.startBeforePunctuation,
                         pairedEnd.compare(completeEnd) > 0 ? qstring(pairedEnd.toString())
                                                            : complete };
            }
        } else if (c == '(' || c == '[' || c == '{' || c == QChar(0x201c) || c == QChar(0x2018)
                   || c == QChar(0x300c) || c == QChar(0x300e) || c == QChar(0xff08)
                   || c == QChar(0x00ab) || c == '"' || c == '\'') {
            opened.append(c);
        }
    }
    return {};
}

} // namespace

WordSelection EngineDocument::wordAt(QPoint point)
{
    if (!engine_ || !QRect(QPoint(), size_).contains(point)) {
        return {};
    }
    auto result = sourceWord(
            engine_.get(), size_,
            ldomXPointerEx(engine_->getNodeByPoint(lvPoint(point.x(), point.y()), true)));
    for (const auto &rect : result.rectangles) {
        if (rect.contains(point)) {
            return result;
        }
    }
    return {};
}

AnnotationPageEdges EngineDocument::annotationPageEdges()
{
    AnnotationPageEdges result;
    if (!engine_ || pages() <= 0)
        return result;
    auto *doc = engine_->getDocument();
    const ldomXPointerEx first(engine_->getPageBookmark(page()));
    const ldomXPointerEx last = page() + 1 < engine_->getPageCount()
            ? ldomXPointerEx(engine_->getPageBookmark(page() + 1))
            : ldomXRange(doc->getRootNode(), true).getEnd();
    if (first.isNull() || last.isNull())
        return result;
    result.columns = columns_;
    QString firstPosition, lastPosition;
    auto find = [&](ldomXPointerEx cursor, bool forward) {
        AnnotationToken punctuation;
        for (int n = 0; n < 8192; ++n) {
            if (n % 64 == 0)
                engineActivity().checkpoint();
            if (cursor.isText() && cursor.compare(first) >= 0 && cursor.compare(last) < 0) {
                const auto text = cursor.getNode()->getText();
                const int offset = cursor.getOffset();
                if (offset >= 0 && offset < text.length() && !QChar::isSpace(text[offset])) {
                    auto token = sourceWord(engine_.get(), size_, cursor, true);
                    if (!token.text.isEmpty() && !token.rectangles.isEmpty()) {
                        if (forward) {
                            firstPosition = qstring(cursor.toString());
                        } else if (lastPosition.isEmpty()) {
                            auto end = cursor;
                            end.setOffset(offset + 1);
                            lastPosition = qstring(end.toString());
                        }
                        if (forward || !token.punctuation)
                            return token;
                        // Extend onto the last word, while keeping the physical
                        // page edge after its punctuation. Punctuation-only pages
                        // retain their selectable endpoint when no word exists.
                        if (punctuation.text.isEmpty())
                            punctuation = token;
                    }
                }
            }
            if (!(forward ? cursor.nextVisibleChar(false) : cursor.prevVisibleChar(false)))
                break;
            if (cursor.compare(first) < 0 || cursor.compare(last) >= 0)
                break;
        }
        return punctuation;
    };
    result.first = find(first, true);
    auto tail = last;
    if (tail.prevVisibleChar(false))
        result.last = find(tail, false);
    if (!result.first.text.isEmpty() && !result.last.text.isEmpty()) {
        const auto geometry = annotationGeometry(firstPosition, lastPosition);
        result.start = geometry.start;
        result.end = geometry.end;
        result.vertical = geometry.vertical;
        const auto sameSection = [&](ldomXPointerEx before, ldomXPointerEx after) {
            const auto section = [](ldomNode *node) {
                for (; node; node = node->getParentNode())
                    if (node->isNodeName("DocFragment") || node->isNodeName("section")
                        || node->isNodeName("article"))
                        return node;
                return static_cast<ldomNode *>(nullptr);
            };
            if (section(before.getNode()) != section(after.getNode()))
                return false;
            // A table-of-contents chapter can begin inside one spine document.
            std::vector<LVTocItem *> pending{ engine_->getDocument()->getToc() };
            while (!pending.empty()) {
                auto *item = pending.back();
                pending.pop_back();
                if (!item)
                    continue;
                const ldomXPointerEx marker(item->getXPointer());
                if (!marker.isNull() && marker.compare(before) > 0 && marker.compare(after) <= 0)
                    return false;
                for (int i = 0; i < item->getChildCount(); ++i)
                    pending.push_back(item->getChild(i));
            }
            return true;
        };
        const auto continuation = [&](bool forward) {
            // A prior slice has source text even though its pages are absent.
            const bool beforeSlice = !forward && page() == 0 && slices() && sliceFirst_ > 0;
            const bool afterSlice =
                    forward && page() + 1 >= pages() && slices() && sliceEnd_ < spineItemText();
            if (forward ? page() + 1 >= pages() && !afterSlice : page() == 0 && !beforeSlice)
                return false;
#ifdef KOBLAZE_SOURCE_TEXT
            const KoblazeSourceText sourceText(beforeSlice || afterSlice ? doc : nullptr);
#endif
            ldomXPointerEx edge(doc->createXPointer(cre(forward ? lastPosition : firstPosition)));
            auto adjacent = forward ? last : edge;
            if (!forward && !adjacent.prevVisibleChar(false))
                return false;
            for (int n = 0; n < 8192; ++n) {
                if (n % 64 == 0)
                    engineActivity().checkpoint();
                if (adjacent.isText() && adjacent.isVisible()) {
                    const auto text = adjacent.getNode()->getText();
                    const int offset = adjacent.getOffset();
                    if (offset >= 0 && offset < text.length() && !QChar::isSpace(text[offset])) {
                        if (!beforeSlice && !afterSlice
                            && engine_->getBookmarkPage(adjacent) != page() + (forward ? 1 : -1))
                            return false;
                        return forward ? sameSection(edge, adjacent) : sameSection(adjacent, edge);
                    }
                }
                if (!(forward ? adjacent.nextVisibleChar(false) : adjacent.prevVisibleChar(false)))
                    break;
            }
            return false;
        };
        result.continuesBefore = continuation(false);
        result.continuesAfter = continuation(true);
    }
    return result;
}

AnnotationToken EngineDocument::annotationTokenAt(QPoint point)
{
    if (!engine_ || !QRect(QPoint(), size_).contains(point)) {
        return {};
    }
    const ldomXPointerEx hit(engine_->getNodeByPoint(lvPoint(point.x(), point.y()), true));
    auto result = sourceWord(engine_.get(), size_, hit, true);
    for (const auto &rect : result.rectangles) {
        if (rect.contains(point)) {
            return result;
        }
    }
    // A space belongs to the preceding word when marking text. Verify the
    // actual whitespace cell first, so margins and paragraph gaps stay empty.
    auto space = hit;
    for (int candidate = 0; candidate < 2 && !space.isNull() && space.isText(); ++candidate) {
        const auto text = space.getNode()->getText();
        const int offset = space.getOffset();
        if (offset >= 0 && offset < text.length() && QChar::isSpace(text[offset])) {
            auto end = space;
            end.setOffset(offset + 1);
            bool contains = false;
            for (const auto &rect : rangeRects(qstring(space.toString()), qstring(end.toString())))
                contains |= rect.contains(point);
            if (contains) {
                auto before = space;
                for (int n = 0; n < 256 && before.prevVisibleChar(true); ++n) {
                    const auto value = before.getNode()->getText();
                    if (before.getOffset() < 0 || before.getOffset() >= value.length())
                        return {};
                    const auto character = value[before.getOffset()];
                    if (!QChar::isSpace(character) && !QChar::isPunct(character))
                        return sourceWord(engine_.get(), size_, before, true);
                }
                return {};
            }
        }
        if (!space.prevVisibleChar(true))
            break;
    }
    return {};
}

AnnotationToken EngineDocument::annotationDragTokenAt(QPoint point, const QString &boundary,
                                                      bool start)
{
    auto token = annotationTokenAt(point);
    if (boundary.isEmpty() || !engine_ || !QRect(QPoint(), size_).contains(point))
        return token;
    const auto crossedEdge = [&](const AnnotationToken &word) {
        if (word.text.isEmpty())
            return false;
        const auto geometry = annotationGeometry(word.start, word.end);
        const auto &edge = start ? geometry.start : geometry.end;
        const QPoint middle = (edge.first + edge.last) / 2;
        const QPoint delta = point - middle;
        const int beyond = QPoint::dotProduct(delta, edge.outward);
        const bool onLine = edge.outward.x() != 0 ? point.y() >= qMin(edge.first.y(), edge.last.y())
                        && point.y() <= qMax(edge.first.y(), edge.last.y())
                                                  : point.x() >= qMin(edge.first.x(), edge.last.x())
                        && point.x() <= qMax(edge.first.x(), edge.last.x());
        return edge.visible && beyond >= 0 && onLine;
    };
    if (token.text.isEmpty()) {
        // At a line end the pointer must pass the last glyph, into the margin.
        // CREngine's selection hit mode finds the adjacent text there. Keep
        // ordinary taps strict and reject hits outside the word's actual line.
        ldomXPointerEx hit(engine_->getNodeByPoint(lvPoint(point.x(), point.y()), false, true));
        token = sourceWord(engine_.get(), size_, hit, true);
        if (!crossedEdge(token)) {
            token = {};
            for (int n = 0; n < 256 && hit.isText(); ++n) {
                if (!(start ? hit.nextVisibleChar(true) : hit.prevVisibleChar(true)))
                    break;
                const auto text = hit.getNode()->getText();
                const int offset = hit.getOffset();
                if (offset >= 0 && offset < text.length() && !QChar::isSpace(text[offset])) {
                    const auto adjacent = sourceWord(engine_.get(), size_, hit, true);
                    if (crossedEdge(adjacent))
                        token = adjacent;
                    break;
                }
            }
        }
        if (token.text.isEmpty())
            return {};
    }
    auto *doc = engine_->getDocument();
    const auto endpoints = visibleEndpoints(start ? token.start : token.end, boundary);
    if (endpoints.second.isEmpty())
        return {};
    ldomXPointerEx current(doc->createXPointer(cre(endpoints.second)));
    ldomXPointerEx candidate(doc->createXPointer(cre(start ? token.start : token.end)));
    if (current.isNull() || candidate.isNull())
        return {};
    const int order = candidate.compare(current);
    if (start ? order >= 0 : order <= 0)
        return token;
    // Expanding requires crossing the word's far edge, including on RTL and
    // vertical lines. Entering its whitespace or near half is not enough.
    if (crossedEdge(token))
        return token;
    // Pointer events can skip a narrow space. Keep the last complete word
    // even when the pointer has already entered the following word.
    ldomXPointerEx adjacent(doc->createXPointer(cre(start ? token.end : token.start)));
    if (!start && !adjacent.prevVisibleChar(true))
        return {};
    for (int n = 0; n < 256 && adjacent.isText(); ++n) {
        const auto text = adjacent.getNode()->getText();
        const int offset = adjacent.getOffset();
        if (offset >= 0 && offset < text.length() && !QChar::isSpace(text[offset])
            && !QChar::isPunct(text[offset])) {
            const auto complete = sourceWord(engine_.get(), size_, adjacent, true);
            ldomXPointerEx completed(
                    doc->createXPointer(cre(start ? complete.start : complete.end)));
            if (!completed.isNull()
                && (start ? completed.compare(current) < 0 : completed.compare(current) > 0))
                return complete;
            return {};
        }
        if (!(start ? adjacent.nextVisibleChar(true) : adjacent.prevVisibleChar(true)))
            break;
    }
    return {};
}

TextRange EngineDocument::annotationRange(const QString &startTokenStart,
                                          const QString &startTokenEnd,
                                          const QString &endTokenStart, const QString &endTokenEnd,
                                          bool endTokenPolicy, bool startTokenPolicy,
                                          std::function<bool()> current)
{
    if (!engine_) {
        return {};
    }
    auto *doc = engine_->getDocument();
#ifdef KOBLAZE_SOURCE_TEXT
    const KoblazeSourceText sourceText(slices() ? doc : nullptr);
#endif
    auto token = [&](const QString &start, const QString &end, bool exclusiveEnd) {
        if (start != end) {
            return textRange(start, end);
        }
        if (start.isEmpty() || start.size() > 4096) {
            return TextRange();
        }
        const auto anchor = source_->mapPosition(start);
        auto *unit = windowFirst_ >= 0 ? textDocument(spineItemIndex(anchor)) : this;
        if (!unit)
            return TextRange();
        auto *tokenDoc = unit->engine_->getDocument();
        const KoblazeSourceText tokenSource(unit->slices() ? tokenDoc : nullptr);
        ldomXPointerEx pointer(tokenDoc->createXPointer(cre(anchor)));
        if (!validTextEndpoint(pointer) || (exclusiveEnd && !pointer.prevVisibleChar(true)))
            return TextRange();
        const auto word = sourceWord(unit->engine_.get(), size_, pointer, true, false);
        return TextRange{ word.start, word.end, word.text };
    };
    const auto first = token(startTokenStart, startTokenEnd, false);
    const auto last = token(endTokenStart, endTokenEnd, true);
    if (first.text.isEmpty() || last.text.isEmpty()) {
        return {};
    }
    const int firstItem = spineItemIndex(first.start), lastItem = spineItemIndex(last.start);
    if (windowFirst_ >= 0
        && (qMin(firstItem, lastItem) < windowFirst_ || qMax(firstItem, lastItem) > windowLast_)) {
        if (firstItem == lastItem) {
            auto *unit = textDocument(firstItem);
            return unit ? unit->annotationRange(first.start, first.end, last.start, last.end,
                                                endTokenPolicy, startTokenPolicy, current)
                        : TextRange();
        }
        const bool forward = firstItem < lastItem;
        QString start = forward ? first.start : last.start, end = forward ? last.end : first.end;
        const QString chosenStart = start, chosenEnd = end;
        const bool expandStart = forward ? startTokenPolicy : endTokenPolicy;
        const bool expandEnd = forward ? endTokenPolicy : startTokenPolicy;
        if (expandStart) {
            auto *unit = textDocument(qMin(firstItem, lastItem));
            if (!unit)
                return {};
            const KoblazeSourceText source(unit->slices() ? unit->engine_->getDocument() : nullptr);
            const auto opening =
                    sentenceOpening(unit->engine_.get(), size_, { start, end, {} }, current);
            if (!opening.start.isEmpty())
                start = opening.start;
        }
        if (expandEnd) {
            auto *unit = textDocument(qMax(firstItem, lastItem));
            if (!unit)
                return {};
            const KoblazeSourceText source(unit->slices() ? unit->engine_->getDocument() : nullptr);
            const auto ending =
                    sentenceEnding(unit->engine_.get(), size_,
                                   { fragmentAnchor(qMax(firstItem, lastItem)), end, {} }, current);
            if (!ending.isEmpty())
                end = ending;
        }
        auto result = textRange(start, end);
        result.chosenStart = chosenStart;
        result.chosenEnd = chosenEnd;
        result.sentenceStartPolicy = expandStart;
        result.sentenceEndPolicy = expandEnd;
        return result;
    }
    ldomXPointerEx a(doc->createXPointer(cre(first.start))),
            b(doc->createXPointer(cre(last.start)));
    const bool forward = a.compare(b) <= 0;
    auto result = forward ? textRange(first.start, last.end) : textRange(last.start, first.end);
    result.chosenStart = result.start;
    result.chosenEnd = result.end;
    result.sentenceStartPolicy = forward ? startTokenPolicy : endTokenPolicy;
    result.sentenceEndPolicy = forward ? endTokenPolicy : startTokenPolicy;
    const auto opening = result.sentenceStartPolicy
            ? sentenceOpening(engine_.get(), size_, result, current)
            : SentenceOpening();
    auto effective = result;
    if (!opening.start.isEmpty()) {
        effective.start = opening.start;
    }
    if (result.sentenceEndPolicy) {
        const auto expanded = sentenceEnding(engine_.get(), size_, effective, current);
        if (!expanded.isEmpty()) {
            effective.end = expanded;
        }
    }
    if (!opening.start.isEmpty()) {
        const ldomXPointerEx required(doc->createXPointer(cre(opening.completeEnd))),
                actual(doc->createXPointer(cre(effective.end)));
        if (required.compare(actual) > 0) {
            // Reject the provisional opener and recompute the end without it.
            effective.start = result.start;
            effective.end = result.end;
            if (result.sentenceEndPolicy) {
                const auto expanded = sentenceEnding(engine_.get(), size_, effective, current);
                if (!expanded.isEmpty()) {
                    effective.end = expanded;
                }
            }
        }
    }
    const auto text = textRange(effective.start, effective.end);
    result.start = text.start;
    result.end = text.end;
    result.text = text.text;
    return result;
}

TextRange EngineDocument::annotationRange(const QString &rawStart, const QString &rawEnd)
{
    if (!engine_ || rawStart.isEmpty() || rawEnd.isEmpty() || rawStart.size() > 4096
        || rawEnd.size() > 4096) {
        return {};
    }
    const auto start = source_->mapPosition(rawStart);
    const auto end = source_->mapPosition(rawEnd);
    auto *doc = engine_->getDocument();
#ifdef KOBLAZE_SOURCE_TEXT
    const KoblazeSourceText sourceText(slices() ? doc : nullptr);
#endif
    if (windowFirst_ >= 0) {
        const int a = spineItemIndex(start), b = spineItemIndex(end);
        if (qMin(a, b) < windowFirst_ || qMax(a, b) > windowLast_) {
            if (a == b) {
                auto *unit = textDocument(a);
                return unit ? unit->annotationRange(start, end) : TextRange();
            }
            if (a < b)
                return textRange(start, end);
            return annotationRange(start, start, end, end);
        }
    }
    ldomXPointerEx a(doc->createXPointer(cre(start))), b(doc->createXPointer(cre(end)));
    if (a.isNull() || b.isNull() || !a.isText() || !b.isText()) {
        return {};
    }
    if (a.getOffset() < 0 || a.getOffset() > a.getNode()->getText().length() || b.getOffset() < 0
        || b.getOffset() > b.getNode()->getText().length()) {
        return {};
    }
    if (a.compare(b) < 0) {
        return textRange(start, end);
    }
    // A reversed end points just after the earlier word. Move inside it before
    // applying the same Qt segmentation used by visible word hit testing.
    if (!b.prevVisibleChar(true)) {
        return {};
    }
    const auto first = sourceWord(engine_.get(), size_, b, true, false);
    const auto last = sourceWord(engine_.get(), size_, a, true, false);
    if (first.text.isEmpty() || last.text.isEmpty()) {
        return {};
    }
    return textRange(first.start, last.end);
}

EngineDocument *EngineDocument::textDocument(int item)
{
    if (windowFirst_ < 0 || (item >= windowFirst_ && item <= windowLast_))
        return this;
    return openLookupUnit(item, {}, item, false);
}

QVector<int> EngineDocument::textOrder(const QString &anchor)
{
    if (anchor.isEmpty() || anchor.size() > 4096)
        return {};
    const int item = spineItemIndex(anchor);
    if (item < 0 || item >= spineItemCount_)
        return {};
    const auto index = sourceIndex({});
    if (auto *known = index->textOrders.object(anchor))
        return *known;
    auto *unit = textDocument(item);
    if (!unit)
        return {};
    auto *doc = unit->engine_->getDocument();
    const KoblazeSourceText sourceText(unit->slices() ? doc : nullptr);
    ldomXPointerEx point(doc->createXPointer(cre(anchor)));
    QVector<int> order;
    if (validTextEndpoint(point)) {
        order.append(point.getOffset());
        for (auto *node = point.getNode(); node; node = node->getParentNode())
            order.append(node->getNodeIndex());
        std::reverse(order.begin(), order.end());
        order.prepend(item);
    }
    index->textOrders.insert(anchor, new QVector<int>(order),
                             96 + anchor.size() * sizeof(QChar) + order.size() * sizeof(int));
    return order;
}

TextRange EngineDocument::textRange(const QString &rawStart, const QString &rawEnd,
                                    bool withContext)
{
    if (!engine_ || rawStart.isEmpty() || rawEnd.isEmpty() || rawStart.size() > 4096
        || rawEnd.size() > 4096) {
        return {};
    }
    const auto start = source_->mapPosition(rawStart);
    const auto end = source_->mapPosition(rawEnd);
    if (windowFirst_ >= 0) {
        const int a = spineItemIndex(start), b = spineItemIndex(end);
        const int first = qMin(a, b), last = qMax(a, b);
        if (first >= 0 && (first < windowFirst_ || last > windowLast_)) {
            if (last >= spineItemCount_)
                return {};
            if (first == last) {
                auto *unit = textDocument(first);
                return unit ? unit->textRange(start, end, withContext) : TextRange();
            }
            TextRange result;
            result.start = a < b ? start : end;
            result.end = a < b ? end : start;
            QStringList parts, contexts;
            int length = 0;
            for (int item = first; item <= last; ++item) {
                engineActivity().checkpoint();
                auto *unit = textDocument(item);
                if (!unit)
                    return {};
                auto *doc = unit->engine_->getDocument();
                const KoblazeSourceText sourceText(unit->slices() ? doc : nullptr);
                auto fragment = doc->createXPointer(cre(fragmentAnchor(item)));
                if (fragment.isNull())
                    return {};
                ldomXRange bounds(fragment.getNode(), true);
                ldomXPointerEx from = bounds.getStart(), to = bounds.getEnd();
                if (item == first) {
                    from = ldomXPointerEx(doc->createXPointer(cre(result.start)));
                    if (!validTextEndpoint(from))
                        return {};
                    result.start = qstring(from.toString());
                }
                if (item == last) {
                    to = ldomXPointerEx(doc->createXPointer(cre(result.end)));
                    if (!validTextEndpoint(to))
                        return {};
                    result.end = qstring(to.toString());
                }
                const QString part = qstring(ldomXRange(from, to).getRangeText()).simplified();
                if (!part.isEmpty()) {
                    length += part.size() + (parts.isEmpty() ? 0 : 1);
                    if (length > 256 * 1024)
                        return {};
                    parts << part;
                }
                if (withContext) {
                    if (item == first)
                        from.thisSentenceStart();
                    if (item == last)
                        to.thisSentenceEnd();
                    if (item != first && item != last)
                        contexts << part;
                    else
                        contexts << qstring(ldomXRange(from, to).getRangeText()).simplified();
                }
            }
            result.text = parts.join(' ');
            if (result.text.isEmpty())
                return {};
            if (withContext) {
                result.context = contexts.join(' ').simplified();
                if (result.context.size() > 600) {
                    const int center = qMax(0, int(result.context.indexOf(result.text)))
                            + result.text.size() / 2;
                    const int from = qBound(0, center - 300, int(result.context.size()) - 600);
                    result.context = (from ? QStringLiteral("…") : QString())
                            + result.context.mid(from, 600)
                            + (from + 600 < result.context.size() ? QStringLiteral("…")
                                                                  : QString());
                }
            }
            return result;
        }
    }
    auto *doc = engine_->getDocument();
#ifdef KOBLAZE_SOURCE_TEXT
    const KoblazeSourceText sourceText(slices() ? doc : nullptr);
#endif
    ldomXPointerEx a(doc->createXPointer(cre(start))), b(doc->createXPointer(cre(end)));
    if (a.isNull() || b.isNull() || !a.isText() || !b.isText() || a == b) {
        return {};
    }
    if (a.getOffset() < 0 || a.getOffset() > a.getNode()->getText().length() || b.getOffset() < 0
        || b.getOffset() > b.getNode()->getText().length() || !a.isVisible() || !b.isVisible()) {
        return {};
    }
    if (a.compare(b) > 0) {
        std::swap(a, b);
    }
    ldomXRange range(a, b);
    const auto text = qstring(range.getRangeText()).simplified();
    if (text.isEmpty() || text.size() > 256 * 1024) {
        return {};
    }
    TextRange result{ qstring(a.toString()), qstring(b.toString()), text };
    if (withContext) {
        ldomXPointerEx first(a), last(b);
        first.thisSentenceStart();
        last.thisSentenceEnd();
        if (first.compare(a) <= 0 && last.compare(b) >= 0) {
            auto sentence = qstring(ldomXRange(first, last).getRangeText()).simplified();
            // A long sentence keeps the part around the range.
            constexpr int limit = 600;
            if (sentence.size() > limit) {
                const int at = qMax(0, int(sentence.indexOf(text)));
                const int from = qBound(0, at + int(text.size()) / 2 - limit / 2,
                                        int(sentence.size()) - limit);
                sentence = QString(from > 0 ? QStringLiteral("…") : QString())
                        + sentence.mid(from, limit)
                        + (from + limit < sentence.size() ? QStringLiteral("…") : QString());
            }
            result.context = sentence;
        }
    }
    return result;
}

QVector<int> EngineDocument::intersectingRanges(const QString &start, const QString &end,
                                                const QVector<QPair<QString, QString>> &ranges)
{
    QVector<int> result;
    if (!engine_) {
        return result;
    }
    if (windowFirst_ >= 0) {
        const auto first = textOrder(source_->mapPosition(start));
        const auto last = textOrder(source_->mapPosition(end));
        const auto before = [](const QVector<int> &left, const QVector<int> &right) {
            return std::lexicographical_compare(left.cbegin(), left.cend(), right.cbegin(),
                                                right.cend());
        };
        if (first.isEmpty() || last.isEmpty() || !before(first, last))
            return {};
        for (int i = 0; i < ranges.size(); ++i) {
            if (i % 64 == 0)
                engineActivity().checkpoint();
            const auto from = source_->mapPosition(ranges[i].first);
            const auto to = source_->mapPosition(ranges[i].second);
            const int a = spineItemIndex(from), b = spineItemIndex(to);
            if (b < first.front() || a > last.front() || a > b)
                continue;
            const auto left = textOrder(from), right = textOrder(to);
            if (!left.isEmpty() && !right.isEmpty() && before(left, right) && before(left, last)
                && before(first, right))
                result.append(i);
        }
        return result;
    }
    auto *doc = engine_->getDocument();
#ifdef KOBLAZE_SOURCE_TEXT
    const KoblazeSourceText sourceText(slices() ? doc : nullptr);
#endif
    auto resolve = [this, doc](const QString &anchor) {
        ldomXPointerEx pointer;
        if (anchor.isEmpty() || anchor.size() > 4096) {
            return pointer;
        }
        pointer = ldomXPointerEx(doc->createXPointer(cre(source_->mapPosition(anchor))));
        if (pointer.isNull() || !pointer.isText() || pointer.getOffset() < 0
            || pointer.getOffset() > pointer.getNode()->getText().length()
            || !pointer.isVisible()) {
            return ldomXPointerEx();
        }
        return pointer;
    };
    const auto first = resolve(start), last = resolve(end);
    if (first.isNull() || last.isNull() || first.compare(last) >= 0) {
        return result;
    }
    const auto index = sourceRanges(ranges);
    for (const int i : index->intersections(first, last)) {
        auto &a = index->positions[index->lookup.value(ranges[i].first)];
        auto &b = index->positions[index->lookup.value(ranges[i].second)];
        // Visibility accepts normalized element ranges. Saving a passage has
        // always required forward, visible text endpoints, so filter candidates
        // with that stricter contract before reporting an overlap.
        if (a.selectable() && b.selectable() && a.pointer.compare(b.pointer) < 0)
            result.append(i);
    }
    return result;
}

std::shared_ptr<EngineDocument::SourceIndex>
EngineDocument::sourceRanges(const QVector<QPair<QString, QString>> &ranges) const
{
    auto index = sourceIndex_;
    if (!index || index->layout != layoutSignature() || index->ranges != ranges) {
        QStringList anchors;
        anchors.reserve(ranges.size() * 2);
        bool oversized = ranges.size() > 2001;
        for (const auto &range : ranges) {
            if (range.first.size() <= 4096 && range.second.size() <= 4096)
                anchors << range.first << range.second;
            else
                oversized = true;
        }
        index = sourceIndex(anchors);
        if (oversized)
            sourceIndex_.reset(); // Do not retain unbounded range arrays or invalid key payloads.
        index->ranges.clear();
        index->ranges.reserve(ranges.size());
        for (const auto &range : ranges) {
            const auto start = index->lookup.constFind(range.first),
                       end = index->lookup.constFind(range.second);
            index->ranges.append({ start == index->lookup.cend() ? range.first : start.key(),
                                   end == index->lookup.cend() ? range.second : end.key() });
        }
        index->compiled.clear();
        index->compiled.reserve(ranges.size());
        index->tree.clear();
        index->tree.reserve(ranges.size());
        index->ordered = true;
        for (int i = 0; i < ranges.size(); ++i) {
            if (i % 64 == 0)
                engineActivity().checkpoint();
            const auto &range = ranges[i];
            if (range.first.isEmpty() || range.second.isEmpty() || range.first.size() > 4096
                || range.second.size() > 4096)
                continue;
            int start = index->lookup.value(range.first), end = index->lookup.value(range.second);
            const auto &a = index->positions[start].pointer, &b = index->positions[end].pointer;
            if (a.isNull() || b.isNull())
                continue;
            const int direction = a.compare(b);
            if (direction == 0)
                continue;
            if (direction > 0)
                std::swap(start, end);
            if (index->positions[start].pointer.compare(index->positions[end].pointer) >= 0)
                continue;
            // Element child offsets do not have an antisymmetric source order
            // in CREngine. Preserve the original scan for these uncommon inputs.
            if ((a.isElement() && a.getOffset() > 0) || (b.isElement() && b.getOffset() > 0))
                index->ordered = false;
            index->compiled.append({ start, end, i });
        }
        QVector<int> order;
        order.reserve(index->compiled.size());
        for (int i = 0; i < index->compiled.size(); ++i)
            order.append(i);
        if (index->ordered) {
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
                return index->positions[index->compiled[a].start].pointer.compare(
                               index->positions[index->compiled[b].start].pointer)
                        < 0;
            });
            index->root = index->buildTree(order, 0, order.size());
        }
    }
    return index;
}

bool EngineDocument::validSelectionEndpoint(const QString &original)
{
    const auto anchor = source_->mapPosition(original);
    if (anchor.isEmpty() || anchor.size() > 4096)
        return false;
    const auto index = sourceIndex({});
    if (!index->selectionEndpoints) {
        const auto appearance = estimateKey(settingsState(), 0);
        if (!source_->selectionEndpoints || source_->selectionEndpoints->appearance != appearance) {
            source_->selectionEndpoints = std::make_shared<ReaderSource::SelectionEndpoints>();
            source_->selectionEndpoints->appearance = appearance;
        }
        index->selectionEndpoints = source_->selectionEndpoints;
    }
    auto &cache = index->selectionEndpoints->valid;
    if (const auto *valid = cache.object(anchor))
        return *valid;
    auto *unit = textDocument(spineItemIndex(anchor));
    if (!unit)
        return false; // An interrupted or unavailable lookup can be retried.
    auto *doc = unit->engine_->getDocument();
    const KoblazeSourceText sourceText(unit->slices() ? doc : nullptr);
    const bool valid = validTextEndpoint(ldomXPointerEx(doc->createXPointer(cre(anchor))));
    cache.insert(QString(anchor.constData(), anchor.size()), new bool(valid));
    return valid;
}

// Remote fragments have no text nodes in the displayed document. Once a remote
// text endpoint is verified, its empty fragment has the same order relative
// to every visible character. It supplies a clipping boundary, never a caret.
QPair<QString, QString> EngineDocument::visibleEndpoints(const QString &first, const QString &last,
                                                         bool validate)
{
    const auto start = source_->mapPosition(first);
    const auto end = source_->mapPosition(last);
    if (windowFirst_ < 0)
        return { start, end };
    const int a = spineItemIndex(start), b = spineItemIndex(end);
    if (a < 0 || b < 0)
        return { start, end };
    if (qMax(a, b) < windowFirst_ || qMin(a, b) > windowLast_ || qMax(a, b) >= spineItemCount_)
        return {};
    const bool crossesWindow = qMin(a, b) < windowFirst_ || qMax(a, b) > windowLast_;
    auto project = [&](const QString &anchor, int item) {
        if (validate && crossesWindow && !validSelectionEndpoint(anchor))
            return QString();
        return item >= windowFirst_ && item <= windowLast_ ? anchor : fragmentAnchor(item);
    };
    return { project(start, a), project(end, b) };
}

QVector<int> EngineDocument::visibleRanges(const QVector<QPair<QString, QString>> &ranges)
{
    if (ranges.isEmpty() || ranges.size() > 2001 || !engine_ || pages() <= 0)
        return {};
    auto projected = ranges;
    if (windowFirst_ >= 0)
        for (auto &range : projected)
            range = visibleEndpoints(range.first, range.second, false);
    const auto index = sourceRanges(projected);
    QVector<int> result;
    for (const auto &span : pageTextRanges(*engine_))
        result += index->intersections(span.start, span.end);
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    if (windowFirst_ >= 0) {
        // Filter by the current page before opening any remote chapter. Group
        // cold endpoints by item, so every needed chapter is opened at most once.
        QMap<int, QSet<QString>> needed;
        for (int i : result) {
            const auto &range = ranges[i];
            if (range != projected[i]) {
                needed[spineItemIndex(range.first)].insert(range.first);
                needed[spineItemIndex(range.second)].insert(range.second);
            }
        }
        QSet<QString> invalid;
        for (const auto &anchors : needed) {
            engineActivity().checkpoint();
            for (const auto &anchor : anchors)
                if (!validSelectionEndpoint(anchor))
                    invalid.insert(anchor);
        }
        result.erase(std::remove_if(result.begin(), result.end(),
                                    [&](int i) {
                                        return invalid.contains(ranges[i].first)
                                                || invalid.contains(ranges[i].second);
                                    }),
                     result.end());
    }
    return result;
}

bool EngineDocument::rangeVisible(const QString &start, const QString &end)
{
    if (!engine_ || pages() <= 0 || start.isEmpty() || end.isEmpty() || start.size() > 4096
        || end.size() > 4096)
        return false;
    auto *doc = engine_->getDocument();
    const auto endpoints = visibleEndpoints(start, end);
    if (endpoints.first.isEmpty() || endpoints.second.isEmpty())
        return false;
    ldomXPointerEx a(doc->createXPointer(cre(endpoints.first))),
            b(doc->createXPointer(cre(endpoints.second)));
    if (a.isNull() || b.isNull())
        return false;
    if (a.compare(b) > 0)
        std::swap(a, b);
    if (a.compare(b) >= 0)
        return false;
    for (const auto &span : pageTextRanges(*engine_))
        if (a.compare(span.end) < 0 && span.start.compare(b) < 0)
            return true;
    return false;
}

AnnotationGeometry EngineDocument::annotationGeometry(const QString &start, const QString &end)
{
    AnnotationGeometry result;
    if (!engine_ || pages() <= 0 || start.isEmpty() || end.isEmpty() || start.size() > 4096
        || end.size() > 4096) {
        return result;
    }
    auto *doc = engine_->getDocument();
    const auto endpoints = visibleEndpoints(start, end);
    if (endpoints.first.isEmpty() || endpoints.second.isEmpty())
        return result;
    ldomXPointerEx a(doc->createXPointer(cre(endpoints.first))),
            b(doc->createXPointer(cre(endpoints.second)));
    if (a.isNull() || b.isNull()) {
        return result;
    }
    if (a.compare(b) > 0) {
        std::swap(a, b);
    }
    if (a.compare(b) == 0) {
        return result;
    }
    result.rectangles = rangeRects(start, end);
    result.vertical = engine_->verticalScreen(page());
    const auto spans = pageTextRanges(*engine_);
    const auto endpoint = [&](ldomXPointerEx pointer, bool ending) {
        SelectionEndpoint edge;
        if (!pointer.isText() || pointer.getOffset() < 0
            || pointer.getOffset() > pointer.getNode()->getText().length()) {
            return edge;
        }
        if (ending) {
            if (!pointer.prevVisibleChar(false) || pointer.compare(a) < 0) {
                return edge;
            }
        } else if (pointer.getOffset() == pointer.getNode()->getText().length()) {
            if (!pointer.nextVisibleChar(false) || pointer.compare(b) >= 0) {
                return edge;
            }
        }
        // Compare source anchors before resolving caret geometry: remote ends must
        // not format another chapter merely to discover they are not visible here.
        const bool onPage =
                std::any_of(spans.cbegin(), spans.cend(), [&](const PageTextRange &span) {
                    return pointer.compare(span.start) >= 0 && pointer.compare(span.end) < 0;
                });
        if (!onPage || !pointer.isVisible())
            return edge;
        lvRect box;
        int context = RECT_CTX_NONE;
        // Inside a box with another writing mode, find the edge along its own lines.
        ldomNode *crossing = nullptr;
        if (!pointer.getBoxRect(box, true, false, &context, crossing) || box.height() <= 0) {
            return edge;
        }
        if (!crossing)
            box.bottom = lineBottomOnPage(*engine_, box.top, box.bottom);
        const bool rtl = (context & RECT_CTX_IS_RTL) != 0;
        const bool right = ending != rtl;
        const int x = right ? box.right : box.left;
        const auto place = [&](int x, int y) {
            lvRect point(x, y, x, y);
            if (crossing)
                crossing->rectToAbs(point);
            return point.topLeft();
        };
        const int center = box.top + box.height() / 2;
        lvPoint first = place(x, box.top), last = place(x, box.bottom), middle = place(x, center);
        lvPoint inside = place(x + (right ? -1 : 1), center);
        // Any side of a crossing box can be at the end of the page.
        const bool atEnd = crossing != nullptr;
        if (!engine_->docToWindowPoint(first, atEnd) || !engine_->docToWindowPoint(last, true)
            || !engine_->docToWindowPoint(middle, atEnd)
            || !engine_->docToWindowPoint(inside, atEnd)) {
            return edge;
        }
        const auto onScreen = [&](const lvPoint &point) {
            return point.x >= 0 && point.y >= 0 && point.x <= size_.width()
                    && point.y <= size_.height();
        };
        if (!onScreen(first) || !onScreen(last)) {
            return edge;
        }
        const QPoint normal(middle.x - inside.x, middle.y - inside.y);
        if (normal.manhattanLength() != 1) {
            return edge;
        }
        edge.first = QPoint(first.x, first.y);
        edge.last = QPoint(last.x, last.y);
        edge.outward = normal;
        edge.visible = edge.first != edge.last;
        return edge;
    };
    result.start = endpoint(a, false);
    result.end = endpoint(b, true);
    return result;
}

QVector<QVector<QRect>>
EngineDocument::pageRangeRects(int target, const QVector<QPair<QString, QString>> &ranges)
{
    QVector<QVector<QRect>> result;
    if (!engine_ || target < 0 || target >= pages() || ranges.isEmpty() || ranges.size() > 2000)
        return result;
    result.resize(ranges.size());
    const int column = target == engine_->getCurPage() ? engine_->getCurPage(true)
                                                       : engine_->firstColumn(target);
    ColumnView::ScopedColumn restore(*engine_, column);
    int remaining = 65536;
    for (const int index : visibleRanges(ranges)) {
        engineActivity().checkpoint();
        if (remaining <= 0)
            break;
        auto rectangles = rangeRects(ranges[index].first, ranges[index].second);
        if (rectangles.size() > remaining)
            rectangles.resize(remaining);
        remaining -= rectangles.size();
        result[index] = std::move(rectangles);
    }
    return result;
}

QVector<QRect> EngineDocument::rangeRects(const QString &start, const QString &end,
                                          bool includeImages)
{
    QVector<QRect> result;
    if (!engine_)
        return result;
    auto *doc = engine_->getDocument();
    const auto endpoints = includeImages ? qMakePair(start, end) : visibleEndpoints(start, end);
    if (endpoints.first.isEmpty() || endpoints.second.isEmpty())
        return result;
    ldomXPointerEx a(doc->createXPointer(cre(endpoints.first))),
            b(doc->createXPointer(cre(endpoints.second)));
    if (a.isNull() || b.isNull())
        return result;
    // Resolve geometry only for visible main text and note fragments. Image
    // link ranges keep their existing engine behavior.
    const auto spans =
            includeImages ? QVector<PageTextRange>{ { a, b } } : pageTextRanges(*engine_);
    if (!includeImages && a.compare(b) > 0)
        std::swap(a, b);
    for (const auto &span : spans) {
        auto first = a, last = b;
        if (!includeImages) {
            if (first.compare(span.start) < 0)
                first = span.start;
            if (last.compare(span.end) > 0)
                last = span.end;
            if (first.compare(last) >= 0)
                continue;
        }
        ldomXRange range(first, last);
        appendRangeRects(range, includeImages, result);
    }
    return result;
}

void EngineDocument::appendRangeRects(ldomXRange &range, bool includeImages, QVector<QRect> &result)
{
    LVArray<lvRect> rectangles;
    range.getSegmentRects(rectangles, includeImages);
    for (int i = 0; i < rectangles.length(); ++i) {
        const auto &r = rectangles[i];
        lvPoint top(r.left, r.top);
        lvPoint bottom(r.right, lineBottomOnPage(*engine_, r.top, r.bottom));
        if (!engine_->docToWindowPoint(top) || !engine_->docToWindowPoint(bottom, true))
            continue;
        const auto clipped = QRect(qMin(top.x, bottom.x), qMin(top.y, bottom.y),
                                   qAbs(bottom.x - top.x), qAbs(bottom.y - top.y))
                                     .intersected(QRect(QPoint(), size_));
        if (!clipped.isEmpty())
            result.append(clipped);
    }
}

namespace {
constexpr lUInt32 searchFlags = LDOM_FIND_TEXT_MATCH_ACROSS_TEXT_NODES
        | LDOM_FIND_TEXT_COLLAPSE_CONSECUTIVE_SPACES | LDOM_FIND_TEXT_NORMALIZE_CANONICAL
        | LDOM_FIND_TEXT_NORMALIZE_COMPATIBILITY | LDOM_FIND_TEXT_IGNORE_FORMAT_CONTROL_CHARS
        | LDOM_FIND_TEXT_FOLD_SPACES | LDOM_FIND_TEXT_FOLD_APOSTROPHES
        | LDOM_FIND_TEXT_FOLD_HYPHENS;
}

struct EngineDocument::SearchText
{
    struct Run
    {
        int start, length;
        ldomNode *node;
        int offset;

        ldomXPointerEx at(int index) const
        {
            return ldomXPointerEx(node, offset + (index - start));
        }
    };

    struct Block
    {
        QString text;
        QVector<Run> runs;

        QVector<Run>::const_iterator runAt(int index) const
        {
            return std::upper_bound(runs.cbegin(), runs.cend(), index,
                                    [](int value, const Run &run) { return value < run.start; })
                    - 1;
        }

        ldomXPointerEx at(int index) const { return runAt(index)->at(index); }

        QPair<ldomXPointerEx, ldomXPointerEx> sourceRange(int first, int last) const
        {
            auto run = runAt(first);
            auto start = run->at(first);
            auto end = run->at(qMin(last, run->start + run->length - 1));
            // Each run has consecutive source offsets. Normalization can reorder runs.
            for (++run; run != runs.cend() && run->start <= last; ++run) {
                const auto left = run->at(run->start);
                const auto right = run->at(qMin(last, run->start + run->length - 1));
                if (left.compare(start) < 0)
                    start = left;
                if (right.compare(end) > 0)
                    end = right;
            }
            end.setOffset(end.getOffset() + 1);
            return { start, end };
        }
    };

    quint64 layout = 0;
    ldomXPointerEx next, end;
    QVector<Block> blocks;
    bool done = false;
    bool matchCase = false;
    QString query, pattern, origin;
    SearchScope scope = SearchScope::Book;
    SearchBounds bounds;
    QVector<ChapterLink> scopeChapters;
    ldomXPointerEx lower, upper;
};

void EngineDocument::ensureSearchText()
{
    const auto layout = layoutSignature();
    if (searchText_ && searchText_->layout == layout)
        return;
    searchText_ = std::make_shared<SearchText>();
    auto &cache = *searchText_;
    cache.layout = layout;
    ldomXRange range(engine_->getDocument()->getRootNode(), true);
    cache.next = range.getStart();
    cache.end = range.getEnd();
}

bool EngineDocument::prepareSearch()
{
    if (!engine_)
        return true;
    ensureSearchText();
    auto &cache = *searchText_;
    QElapsedTimer budget;
    budget.start();
    while (!cache.done && budget.elapsed() < 8) {
        lString32 text;
        LVArray<ldomSearchOrigin> origins;
        if (!ldomPrepareSearchBlock(cache.next, cache.end, text, origins, searchFlags,
                                    !cache.matchCase)) {
            cache.done = true;
            break;
        }
        SearchText::Block block;
        block.text.reserve(text.length());
        // Most text maps one-to-one. Only node boundaries, normalization expansions
        // and skipped characters need another run; never retain one pointer per letter.
        for (int i = 0; i < text.length(); ++i) {
            const auto ch = text[i];
            const auto &origin = origins[i];
            const auto append = [&](QChar unit) {
                const int at = block.text.size();
                if (!block.runs.isEmpty() && block.runs.last().node == origin.node
                    && block.runs.last().offset + block.runs.last().length == origin.offset)
                    ++block.runs.last().length;
                else
                    block.runs.append({ at, 1, origin.node, origin.offset });
                block.text.append(unit);
            };
            if (ch > 0xffff) {
                append(QChar(QChar::highSurrogate(ch)));
                append(QChar(QChar::lowSurrogate(ch)));
            } else {
                append(QChar(ushort(ch)));
            }
        }
        cache.blocks.append(std::move(block));
        cache.done = cache.next.compare(cache.end) >= 0;
    }
    return cache.done;
}

EngineDocument::SearchBounds EngineDocument::searchBounds(SearchScope scope, const QString &origin,
                                                          const std::function<bool()> &current)
{
    if (scope == SearchScope::Book)
        return { {}, {}, true };
    ensureSearchText();
    auto &cache = *searchText_;
    if (cache.scope == scope && cache.origin == origin && cache.bounds.valid
        && (scope != SearchScope::Chapter
            || cache.scopeChapters.constData() == contents_.constData()))
        return cache.bounds;
    // Search keeps its original page when the reader follows a result.
    // Resolve the bounds in the layout that contains that page.
    const int item = spineItemIndex(origin);
    auto *document = this;
    if (windowFirst_ >= 0 && slicePages_ > 0 && item >= 0) {
        document =
                item >= windowFirst_ && item <= windowLast_ ? this : openLookupUnit(item, current);
        if (document && document->slices()) {
            const int before = document->textBefore(origin);
            if (before < document->sliceFirst_ || before >= document->sliceEnd_) {
                if (document == this)
                    document = openLookupUnit(item, current);
                if (document && !document->showSliceOf(origin))
                    document = nullptr;
            }
        }
    }
    if (!document)
        return {};
    auto *view = document->engine_.get();
    ldomXPointerEx position(view->getDocument()->createXPointer(cre(origin)));
    if (position.isNull())
        return {};
    SearchBounds bounds{ {}, {}, true };
    if (scope == SearchScope::Chapter) {
        cache.scopeChapters = contents_;
        if (document != this)
            document->setChapters(contents_, graph_);
        const auto links = document->chapters();
        const auto selected = document->chapterAround(links, origin);
        const auto boundary = [&](int entry) {
            auto anchor = document->chapterPosition(links, entry);
            return anchor.isNull() ? links[entry].position : qstring(anchor.toString());
        };
        if (selected.current >= 0)
            bounds.lower = boundary(selected.current);
        if (selected.next >= 0)
            bounds.upper = boundary(selected.next);
    } else {
        const int page = view->getBookmarkPage(position);
        // A citation and its note-only continuations share one break in
        // the body text. A zero-height column has no reliable bookmark.
        const auto *columns = view->getPageList();
        int next = view->firstColumn(page) + view->columnCount(page);
        while (next < columns->length() && !columns->get(next)->height
               && columns->get(next)->footnotes.length())
            ++next;
        QString boundary;
        if (next < columns->length())
            boundary = qstring(view->getPageBookmark(next, true, true).toString());
        else if (document->windowLast_ >= 0 && document->windowLast_ + 1 < spineItemCount_)
            boundary = QString("/body[1]/DocFragment[%1].0").arg(document->windowLast_ + 2);
        else if (scope == SearchScope::After)
            return {};
        if (scope == SearchScope::Before)
            bounds.upper = boundary;
        else
            bounds.lower = boundary;
    }
    cache.scope = scope;
    cache.origin = origin;
    cache.bounds = bounds;
    return bounds;
}

bool EngineDocument::setSearchBounds(const SearchBounds &bounds)
{
    if (!bounds.valid)
        return false;
    ensureSearchText();
    auto *doc = engine_->getDocument();
    ldomXRange all(doc->getRootNode(), true);
    auto &cache = *searchText_;
    const auto resolve = [&](const QString &anchor, bool lower) -> ldomXPointerEx {
        if (!anchor.isEmpty()) {
            const int item = spineItemIndex(anchor);
            if (windowFirst_ < 0 || item < 0 || (item >= windowFirst_ && item <= windowLast_))
                return ldomXPointerEx(doc->createXPointer(cre(anchor)));
            lower = item < windowFirst_;
        }
        return lower ? all.getStart() : all.getEnd();
    };
    cache.lower = resolve(bounds.lower, true);
    cache.upper = resolve(bounds.upper, false);
    return !cache.lower.isNull() && !cache.upper.isNull() && cache.lower.compare(cache.upper) < 0;
}

QVector<SearchHit> EngineDocument::searchDetailsLoaded(QVector<SearchHit> hits, SearchScope scope)
{
    const auto &cache = *searchText_;
    auto *doc = engine_->getDocument();
    // Each step within visible text changes only the code-point offset. Keep
    // the character walk for crossing nodes and for a scope ending inside the run.
    const auto skipInNode = [&](ldomXPointerEx &point, int count, bool backward) {
        const int offset = point.getOffset();
        if (!point.isText() || offset < 0 || !point.isVisible())
            return 0;
        const int available = backward ? offset : point.getNode()->getText().length() - offset;
        const int steps = qMin(count, available);
        if (steps <= 0)
            return 0;
        auto next = point;
        next.setOffset(backward ? offset - steps : offset + steps);
        if (scope != SearchScope::Book
            && (backward ? next.compare(cache.lower) < 0 : next.compare(cache.upper) > 0))
            return 0;
        point = next;
        return steps;
    };
    for (auto &hit : hits) {
        ldomXPointerEx start(doc->createXPointer(cre(hit.start)));
        ldomXPointerEx end(doc->createXPointer(cre(hit.end)));
        if (start.isNull() || end.isNull())
            continue;
        ldomXRange match(start, end);
        auto before = start, after = end;
        for (int n = skipInNode(before, 48, true); n < 48; ++n) {
            auto previous = before;
            if (!previous.prevVisibleChar(true)
                || (scope != SearchScope::Book && previous.compare(cache.lower) < 0))
                break;
            before = previous;
        }
        for (int n = skipInNode(after, 96, false); n < 96; ++n) {
            auto next = after;
            if (!next.nextVisibleChar(true)
                || (scope != SearchScope::Book && next.compare(cache.upper) > 0))
                break;
            after = next;
        }
        ldomXRange prefix(before, start), suffix(end, after);
        hit = { hit.start,
                hit.end,
                contextText(prefix, true),
                qstring(match.getRangeText()).simplified(),
                contextText(suffix, false),
                engine_->getBookmarkPage(start) };
    }
    return hits;
}

static bool searchWordCharacter(const QString &text, int index)
{
    if (index < 0 || index >= text.size())
        return false;
    if (text.at(index).isLowSurrogate() && index && text.at(index - 1).isHighSurrogate())
        --index;
    uint ch = text.at(index).unicode();
    if (text.at(index).isHighSurrogate() && index + 1 < text.size()
        && text.at(index + 1).isLowSurrogate())
        ch = QChar::surrogateToUcs4(text.at(index), text.at(index + 1));
    return QChar::isLetterOrNumber(ch) || QChar::isMark(ch)
            || QChar::category(ch) == QChar::Punctuation_Connector;
}

SearchBatch EngineDocument::searchLoaded(const QString &query, SearchCursor cursor, int maximum,
                                         SearchScope scope, bool details,
                                         const std::function<bool()> &current)
{
    SearchBatch result;
    result.cursor = cursor;
    if (current && !current())
        return result;
    if (!engine_ || query.isEmpty() || query.size() > 256 || maximum <= 0) {
        result.done = true;
        return result;
    }
    ensureSearchText();
    auto &cache = *searchText_;
    if (cache.matchCase != cursor.options.matchCase) {
        // Keep the scope bounds, but rebuild the normalized text in worker batches.
        cache.matchCase = cursor.options.matchCase;
        cache.blocks.clear();
        cache.next = ldomXRange(engine_->getDocument()->getRootNode(), true).getStart();
        cache.done = false;
        cache.query.clear();
    }
    if (cache.query != query) {
        cache.query = query;
        cache.pattern = qstring(ldomFoldSearchPattern(cre(query), searchFlags, !cache.matchCase));
    }

    if (cache.pattern.isEmpty()) {
        result.done = true;
        return result;
    }
    // Search origins are text offsets. Reuse the path to the last text node
    // while scanning this batch, including for the other end of a match.
    ldomNode *lastTextNode = nullptr;
    QString textPrefix;
    const auto anchorFor = [&](ldomXPointerEx &point) {
        auto *node = point.getNode();
        if (!point.isText() || point.getOffset() < 0)
            return qstring(point.toString());
        if (node != lastTextNode) {
            textPrefix = qstring(ldomXPointer(node, -1).toString()) + QLatin1Char('.');
            lastTextNode = node;
        }
        return textPrefix + QString::number(point.getOffset());
    };
    QElapsedTimer budget;
    budget.start();
    while (budget.elapsed() < 8 && result.hits.size() < maximum) {
        if (current && !current())
            break;
        if (cursor.block >= cache.blocks.size()) {
            if (cache.done) {
                result.done = true;
                break;
            }
            prepareSearch();
            if (current && !current())
                break;
            if (cursor.block >= cache.blocks.size())
                break;
        }
        const auto &block = cache.blocks[cursor.block];
        if (block.text.isEmpty()
            || (scope != SearchScope::Book
                && block.at(block.text.size() - 1).compare(cache.lower) < 0)) {
            ++cursor.block;
            cursor.offset = 0;
            continue;
        }
        if (scope != SearchScope::Book && block.at(0).compare(cache.upper) >= 0) {
            result.done = true;
            break;
        }
        const int found = block.text.indexOf(cache.pattern, cursor.offset, Qt::CaseSensitive);
        if (found < 0) {
            ++cursor.block;
            cursor.offset = 0;
            continue;
        }
        // CREngine's literal search includes overlapping matches.
        cursor.offset = found + 1;
        if (cursor.options.wholeWords
            && (searchWordCharacter(block.text, found - 1)
                || searchWordCharacter(block.text, found + cache.pattern.size())))
            continue;
        auto range = block.sourceRange(found, found + cache.pattern.size() - 1);
        auto &start = range.first;
        auto &end = range.second;
        if (scope != SearchScope::Book
            && (start.compare(cache.lower) < 0 || end.compare(cache.upper) > 0))
            continue;
        SearchHit hit{ anchorFor(start), anchorFor(end), {}, {}, {}, -1 };
        if (hit.start == cursor.previousStart && hit.end == cursor.previousEnd)
            continue;
        cursor.previousStart = hit.start;
        cursor.previousEnd = hit.end;
        if (details) {
            hit = searchDetailsLoaded({ hit }, scope).first();
            lastTextNode = nullptr;
        }
        result.hits.append(std::move(hit));
    }
    result.cursor = cursor;
    // Progress is deliberately coarse; computing page geometry for empty text is expensive.
    result.nextPage = cache.done && cursor.block >= cache.blocks.size() ? pages() : 0;
    return result;
}

namespace {
// Ignore spaces for this preliminary check: adjacent text nodes can acquire
// or lose a space when the engine lays them out.
QString searchKey(const QString &text)
{
    return qstring(ldomFoldSearchPattern(cre(text), searchFlags))
            .simplified()
            .remove(QLatin1Char(' '));
}

// Separates the runs of text between tags in a chapter search key. XML
// text cannot hold it.
const QChar searchSegmentBreak(0x1);

// The searchable text of a chapter: the runs of text between tags, each
// folded, joined by searchSegmentBreak. An empty key cannot rule out a
// match.
QString chapterSearchKey(const QByteArray &xhtml)
{
    QXmlStreamReader xml(xhtml);
    useXhtmlEntities(xml);
    QString key, run;
    bool marksJoinRuns = false;
    const auto finish = [&] {
        const auto folded = searchKey(run);
        run.clear();
        if (folded.isEmpty())
            return;
        if (!key.isEmpty()) {
            // The search puts combining marks in canonical order across text
            // nodes, so a run that starts with one can change the folded text
            // of the run before it. Runs folded apart cannot show that.
            const uint first = folded.at(0).isHighSurrogate() && folded.size() > 1
                    ? uint(QChar::surrogateToUcs4(folded.at(0), folded.at(1)))
                    : uint(folded.at(0).unicode());
            if (QChar::combiningClass(first) != 0)
                marksJoinRuns = true;
            key += searchSegmentBreak;
        }
        key += folded;
    };
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::EntityReference)
            return QStringLiteral("");
        if (token == QXmlStreamReader::Characters)
            run += xml.text().toString();
        else if (token == QXmlStreamReader::StartElement || token == QXmlStreamReader::EndElement)
            finish();
    }
    finish();
    // The renderer accepts some markup and named entities beyond strict XML.
    // Only a complete parse can rule out a match in this chapter.
    return xml.hasError() || marksJoinRuns ? QStringLiteral("") : key;
}

// Whether `pattern` can be visible text made of the runs of `key`. It can
// lie in one run, or start at the end of a run and go on at the start of
// later ones. CSS can hide the runs between those, so any run can be left
// out.
bool searchKeyMayHold(const QString &key, const QString &pattern)
{
    if (key.contains(pattern))
        return true;
    const int length = pattern.size();
    // The lengths of the starts of `pattern` that end a run.
    QVector<bool> started(length, false);
    int begin = 0;
    while (begin < key.size()) {
        const int separator = key.indexOf(searchSegmentBreak, begin);
        const int end = separator < 0 ? int(key.size()) : separator;
        const int size = end - begin;
        const auto matches = [&](int offset, int queryOffset, int count) {
            return std::equal(key.constData() + begin + offset,
                              key.constData() + begin + offset + count,
                              pattern.constData() + queryOffset);
        };
        QVector<int> reached;
        for (int matched = 1; matched < length; ++matched) {
            if (!started[matched])
                continue;
            const int rest = length - matched;
            if (size >= rest) {
                if (matches(0, matched, rest))
                    return true;
            } else if (matches(0, matched, size)) {
                reached.append(matched + size);
            }
        }
        for (int matched = 1; matched < length && matched <= size; ++matched)
            if (matches(size - matched, 0, matched))
                started[matched] = true;
        for (const int matched : reached)
            started[matched] = true;
        begin = end + 1;
    }
    return false;
}

} // namespace

bool EngineDocument::mayContain(int item, const QString &pattern) const
{
    if (item < 0 || item >= spineItemCount_)
        return false;
    // Only the parsed chapter can rule out a hit when a fallback is still possible.
    if (source_->pendingFallback(item))
        return true;
    auto &texts = source_->book->searchTexts;
    const int key = source_->bookItem(item);
    // CSS can hide intervening text nodes, joining visible parts of a word.
    if (const auto *text = texts.object(key))
        return text->isEmpty() || searchKeyMayHold(*text, pattern);
    const auto href = source_->selectedSpine.value(item);
    auto stream = source_->container->OpenStream(Utf8ToUnicode(href.toUtf8().constData()).c_str(),
                                                 LVOM_READ);
    QByteArray bytes;
    if (!stream.isNull() && stream->GetSize() < 64 * 1024 * 1024) {
        bytes.resize(int(stream->GetSize()));
        lvsize_t read = 0;
        if (stream->Read(bytes.data(), bytes.size(), &read) != LVERR_OK
            || read != stream->GetSize())
            bytes.clear();
    }
    const auto text = bytes.isEmpty() ? QString() : chapterSearchKey(bytes);
    const qint64 cost = sizeof(QString) + qint64(text.capacity()) * sizeof(QChar);
    if (!bytes.isEmpty() && cost <= texts.maxCost())
        texts.insert(key, new QString(text), int(cost));
    return text.isEmpty() || searchKeyMayHold(text, pattern);
}

EngineDocument *EngineDocument::documentFor(int item, const std::function<bool()> &current)
{
    if (current && !current())
        return nullptr;
    if (item >= windowFirst_ && item <= windowLast_)
        return this;
    if (ahead_ && item >= ahead_->windowFirst_ && item <= ahead_->windowLast_) {
        auto settings = windowSettings(ahead_->windowFirst_, ahead_->windowLast_);
        settings.remove("position");
        if (settings == aheadSettings_ && size_ == aheadSize_
            && ahead_->userStyleSheet_ == userStyleSheet_)
            return ahead_.get();
    }
    return openAhead(item, current);
}

// A page of a layout of a part of the book means nothing to the reader.
// The hit gets the title of its chapter, and an estimated page of the book
// once the page map has one.
void EngineDocument::labelChapterHit(SearchHit &hit) const
{
    hit.page = estimatedBookPage(hit.start);
    hit.chapter = chapterTitle(hit.start);
}

// In chapter mode a search of the book goes through the spine items in
// book order. Search opens one extra unit at a time and skips chapters
// whose plain text rules out the query.
SearchBatch EngineDocument::searchText(const QString &query, SearchCursor cursor, int maximum,
                                       SearchScope scope, const QString &origin, bool details,
                                       std::function<bool()> current)
{
    SearchBatch result;
    result.cursor = cursor;
    if (!engine_ || query.isEmpty() || query.size() > 256 || maximum <= 0) {
        result.done = true;
        return result;
    }
    if (current && !current())
        return result;
    const auto bounds = searchBounds(scope, origin, current);
    if (!bounds.valid) {
        result.done = !current || current();
        return result;
    }
    if (cursor.useWholeBook && fullDocumentReady()) {
        if (full_->setSearchBounds(bounds))
            return full_->searchLoaded(query, cursor, maximum, scope, details, current);
        result.done = true;
        return result;
    }
    cursor.useWholeBook = false;
    if (windowFirst_ < 0 || slicePages_ <= 0) {
        if (setSearchBounds(bounds))
            return searchLoaded(query, cursor, maximum, scope, details, current);
        result.done = true;
        return result;
    }
    const int firstItem = spineItemIndex(bounds.lower);
    bool atStart = false;
    const int upperItem = spineItemIndex(bounds.upper, &atStart);
    const int endItem =
            upperItem < 0 ? spineItemCount_ : qMin(spineItemCount_, upperItem + (atStart ? 0 : 1));
    const auto pattern = searchKey(query);
    cursor.item = qMax(cursor.item, firstItem);
    QElapsedTimer budget;
    budget.start();
    while (cursor.item < endItem && result.hits.size() < maximum && budget.elapsed() < 8) {
        if (current && !current())
            break;
        const bool loaded = cursor.item >= windowFirst_ && cursor.item <= windowLast_;
        if (!loaded && cursor.block == 0 && cursor.offset == 0
            && !mayContain(cursor.item, pattern)) {
            ++cursor.item;
            continue;
        }
        const bool sameWindow = cursor.firstItem < 0
                || (cursor.firstItem == windowFirst_ && cursor.lastItem == windowLast_);
        // Search may move through the slices. Keep both the displayed slice
        // and the one prepared for the next turn at their reading positions.
        auto *document = this;
        if (!loaded || !sameWindow || slices()) {
            const int first = cursor.firstItem >= 0 ? cursor.firstItem : cursor.item;
            const int last = cursor.lastItem >= 0 ? cursor.lastItem : unitFrom(first).second;
            document = openLookupUnit(first, current, qMin(last, endItem - 1));
        }
        if (!document) {
            if (current && !current())
                break;
            ++cursor.item;
            cursor.firstItem = cursor.lastItem = -1;
            cursor.block = cursor.offset = cursor.slice = 0;
            cursor.layoutStart = cursor.lastHit = -1;
            cursor.lastHitEnd.clear();
            continue;
        }
        if (document->slices()
            && (cursor.slice < document->sliceFirst_ || cursor.slice >= document->sliceEnd_
                || (cursor.layoutStart >= 0 && cursor.layoutStart != document->sliceFirst_))) {
            // The details of a hit can leave another slice in this document.
            const SliceStart start{ cursor.layoutStart, cursor.layoutTop };
            const int place = qMax(cursor.slice, cursor.lastHit);
            bool shown = false;
            try {
                const StopCheck check(current);
                document->sliceInterrupt_ = [&check] { return check.requested(); };
                shown = document->showSliceFrom(start, place);
            } catch (const KoblazeRenderCancelled &) {
                shown = false;
            }
            document->sliceInterrupt_ = nullptr;
            if (!shown) {
                // Stopped for other work: the document may hold half a
                // layout. The next call opens it again.
                if (document == lookupUnit_.document.get())
                    lookupUnit_ = {};
                break;
            }
        }
        if (document->slices()) {
            // The slice can still start at another place than before. Search it
            // from its start, and leave out the hits already found.
            if (cursor.layoutStart >= 0 && cursor.layoutStart != document->sliceFirst_) {
                cursor.block = cursor.offset = 0;
                cursor.previousStart.clear();
                cursor.previousEnd.clear();
            }
            cursor.layoutStart = document->sliceFirst_;
            cursor.layoutTop = document->sliceTop_;
        }
        // The items of that document from this one on, before the next
        // that the search reaches in another document.
        int last = document->windowLast_;
        if (document != this && cursor.item < windowFirst_)
            last = qMin(last, windowFirst_ - 1);
        SearchCursor local;
        local.options = cursor.options;
        local.block = cursor.block;
        local.offset = cursor.offset;
        local.previousStart = cursor.previousStart;
        local.previousEnd = cursor.previousEnd;
        SearchBatch batch;
        if (document->setSearchBounds(bounds))
            batch = document->searchLoaded(query, local, maximum - result.hits.size(), scope,
                                           details, current);
        else
            batch.done = true;
        for (auto &hit : batch.hits) {
            const int item = spineItemIndex(hit.start);
            if (item < cursor.item || item > last)
                continue;
            if (document->slices()) {
                const int before = document->textBefore(hit.start);
                // A growing slice still contains the text already searched.
                if (before < qMax(cursor.slice, document->sliceFirst_) || before < cursor.lastHit)
                    continue;
                // Folding can give two matches the same start, as for "ss"
                // in Großstadt. Compare the ends only for such ties.
                if (before == cursor.lastHit
                    && document->textBefore(hit.end) <= document->textBefore(cursor.lastHitEnd))
                    continue;
                // A part also lays out some text of the next part. Its hits are
                // for that part: when the search goes on after them, a longer
                // layout of this part would lose them.
                if (before >= document->sliceEnd_
                    && document->sliceEnd_ < document->spineItemText()) {
                    batch.done = true;
                    break;
                }
                cursor.lastHit = before;
                cursor.lastHitEnd = hit.end;
            }
            // Deferred rows get their page and chapter in searchDetails().
            if (details)
                document->labelChapterHit(hit);
            result.hits.append(std::move(hit));
        }
        cursor.block = batch.cursor.block;
        cursor.offset = batch.cursor.offset;
        cursor.previousStart = batch.cursor.previousStart;
        cursor.previousEnd = batch.cursor.previousEnd;
        cursor.firstItem = document->windowFirst_;
        cursor.lastItem = document->windowLast_;
        if (batch.done && document->slices() && document->sliceEnd_ < document->spineItemText()) {
            // The next part of the same spine item.
            cursor.slice = document->sliceEnd_;
            if (document->sliceCut_) {
                cursor.layoutStart = document->sliceEnd_;
                cursor.layoutTop = document->sliceEndTop_;
            }
            cursor.previousStart.clear();
            cursor.previousEnd.clear();
            cursor.block = cursor.offset = 0;
            if (budget.elapsed() >= 8)
                break;
        } else if (batch.done) {
            cursor.item = last + 1;
            cursor.firstItem = cursor.lastItem = -1;
            cursor.block = cursor.offset = cursor.slice = 0;
            cursor.layoutStart = cursor.lastHit = -1;
            cursor.lastHitEnd.clear();
        } else if (budget.elapsed() >= 8) {
            break;
        }
    }
    result.cursor = cursor;
    result.done = cursor.item >= endItem;
    if (result.done)
        lookupUnit_ = {};
    result.nextPage = result.done ? pages() : 0;
    return result;
}

QVector<SearchHit> EngineDocument::searchDetails(QVector<SearchHit> hits, SearchScope scope,
                                                 const QString &origin)
{
    if (!engine_ || hits.isEmpty())
        return {};
    const auto bounds = searchBounds(scope, origin);
    if (!bounds.valid)
        return {};
    if (fullDocumentReady() && full_->setSearchBounds(bounds))
        return full_->searchDetailsLoaded(std::move(hits), scope);
    if (windowFirst_ < 0 || slicePages_ <= 0)
        return setSearchBounds(bounds) ? searchDetailsLoaded(std::move(hits), scope)
                                       : QVector<SearchHit>();
    QVector<SearchHit> result;
    for (const auto &hit : hits) {
        const int item = spineItemIndex(hit.start);
        auto *document =
                item >= windowFirst_ && item <= windowLast_ ? this : openLookupUnit(item, {});
        // A long spine item has a layout for one part at a time, and only
        // that part has the text around a hit. Another document shows the
        // part of the hit: the one on screen keeps its part.
        if (document && document->slices()) {
            const int before = document->textBefore(hit.start);
            if (before < document->sliceFirst_ || before >= document->sliceEnd_) {
                if (document == this)
                    document = openLookupUnit(item, {});
                if (document && document->slices() && !document->showSliceAt(before))
                    document = nullptr;
            }
        }
        auto found = document && document->setSearchBounds(bounds)
                ? document->searchDetailsLoaded({ hit }, scope)
                : QVector<SearchHit>();
        for (auto &one : found)
            document->labelChapterHit(one);
        result += found;
    }
    return result;
}

SearchBatch EngineDocument::searchPage(const QString &query, int number)
{
    SearchBatch result;
    result.nextPage = number + 1;
    result.done = !engine_ || number < 0 || number + 1 >= pages() || query.isEmpty()
            || query.size() > 256;
    if (!engine_ || number < 0 || number >= pages() || query.isEmpty() || query.size() > 256)
        return result;
    auto *doc = engine_->getDocument();
    ldomXPointerEx start(engine_->getPageBookmark(number));
    ldomXPointerEx end = number + 1 < pages() ? ldomXPointerEx(engine_->getPageBookmark(number + 1))
                                              : ldomXRange(doc->getRootNode(), true).getEnd();
    if (start.isNull() || end.isNull())
        return result;
    // Include the query's tail past the next page boundary. Search still owns
    // only matches beginning on this page, so wrapped phrases appear once.
    // Extra code points cover canonical decomposition and case folding.
    auto extended = end;
    for (int remaining = query.size() * 4 + 16; remaining > 0;) {
        auto next = extended;
        if (!next.nextVisibleChar(true))
            break;
        extended = next;
        const auto text = extended.getNode()->getText();
        if (extended.getOffset() >= text.length())
            continue;
        const char32_t c = text[extended.getOffset()];
        if (c != 0xad && !QChar::isSpace(c))
            --remaining;
    }
    ldomXRange range(start, extended);
    ldomXRangeList matches;
    // Compatibility normalization matches ligatures such as "ﬁ" to "fi". Folding
    // hyphens and skipping format controls matches "e‑mail" (a non-breaking
    // hyphen) and words split by zero-width characters as typed.
    const auto flags = LDOM_FIND_TEXT_MATCH_ACROSS_TEXT_NODES
            | LDOM_FIND_TEXT_COLLAPSE_CONSECUTIVE_SPACES | LDOM_FIND_TEXT_NORMALIZE_CANONICAL
            | LDOM_FIND_TEXT_NORMALIZE_COMPATIBILITY | LDOM_FIND_TEXT_IGNORE_FORMAT_CONTROL_CHARS
            | LDOM_FIND_TEXT_FOLD_SPACES | LDOM_FIND_TEXT_FOLD_APOSTROPHES
            | LDOM_FIND_TEXT_FOLD_HYPHENS;
    range.findText(cre(query), true, false, matches, 101, 0, -1, false, false, flags);
    for (int i = 0; i < matches.length(); ++i) {
        auto &match = *matches[i];
        const int page = engine_->getBookmarkPage(match.getStart());
        if (page != number)
            continue;
        if (result.hits.size() == 100) {
            result.limited = result.done = true;
            break;
        }
        auto before = match.getStart(), after = match.getEnd();
        for (int n = 0; n < 48; ++n)
            if (!before.prevVisibleChar(true))
                break;
        for (int n = 0; n < 96; ++n)
            if (!after.nextVisibleChar(true))
                break;
        ldomXRange prefix(before, match.getStart()), suffix(match.getEnd(), after);
        result.hits.append({ qstring(match.getStart().toString()),
                             qstring(match.getEnd().toString()), contextText(prefix, true),
                             qstring(match.getRangeText()).simplified(), contextText(suffix, false),
                             page });
    }
    return result;
}
} // namespace kobalt
