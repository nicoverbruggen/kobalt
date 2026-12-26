#include "column_view.h"
#include "document_cache.h"
#include "stop_point.h"
#include "engine_document.h"
#include "engine/engine_activity.h"
#include "reader_locations.h"
#include "reader_render_callback.h"
#include "reader_source.h"
#include "publication/page_estimate.h"
#include <algorithm>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <climits>
#include <cmath>
#include <fb2def.h>
#include <lvdocview.h>
#include <lvrend.h>
#if __has_include(<koblaze.h>)
#  include <koblaze.h>
#endif

// Layout of one spine item in slices, with the koblaze fork. See
// EngineDocument::setChapterSlices().
namespace kobalt {
namespace {
#ifndef KOBLAZE_TEXT_LENGTHS
// The text nodes below `node` in document order, until `target`.
bool countText(ldomNode *node, ldomNode *target, int &count)
{
    for (int i = 0; i < node->getChildCount(); ++i) {
        auto *child = node->getChildNode(i);
        if (child == target)
            return true;
        if (child->isText())
            count += child->getText().length();
        else if (countText(child, target, count))
            return true;
    }
    return false;
}
#endif

bool hasFloatFootprint(ldomNode *block)
{
    RenderRectAccessor rect(block);
    if (RENDER_RECT_HAS_FLAG(rect, FINAL_FOOTPRINT_AS_SAVED_FLOAT_IDS)) {
        int count;
        lUInt32 ids[5];
        rect.getInvolvedFloatIds(count, ids);
        return count > 0;
    }
    int left, topLeft, right, topRight, minLeft, minRight;
    rect.getTopRectsExcluded(left, topLeft, right, topRight);
    rect.getNextFloatMinYs(minLeft, minRight);
    return topLeft > 0 || topRight > 0 || minLeft > 0 || minRight > 0;
}

// The part of a position after the DocFragment of its spine item.
QString pathInSpineItem(const QString &position)
{
    static const QRegularExpression fragment(QStringLiteral("^/body(?:\\[1\\])?/DocFragment[^/]*"));
    auto path = position;
    path.remove(fragment);
    return path;
}

// Keeps the read spine items nearest to `item`, at most as many as a
// record holds.
void keepNearestRead(QMap<int, int> &read, int item)
{
    while (read.size() > PageEstimateRecord::maxRead) {
        const int first = read.firstKey(), last = read.lastKey();
        if (item - first > last - item)
            read.remove(first);
        else
            read.remove(last);
    }
}

// A character that the layout leaves out at the start of a line. The parser
// has already turned a run of collapsible white space into one space.
bool collapsesAtLineStart(ldomNode *text, lChar32 c)
{
    switch (text->getParentNode()->getStyle()->white_space) {
    case css_ws_normal:
    case css_ws_nowrap:
        return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
    case css_ws_pre_line:
        // A line break stays and starts a line of its own.
        return c == ' ' || c == '\t';
    default:
        // pre, pre-wrap and break-spaces keep every space.
        return false;
    }
}

enum class Lead { Blank, Shown, Reached };

// What `node` shows before `target` at `offset`, in document order. The
// page start of a block names its first shown character, which can be after
// a leading space, an empty inline element or hidden text.
Lead leadBefore(ldomNode *node, ldomNode *target, int offset)
{
    if (node->isText()) {
        const auto text = node->getText();
        const int end = node == target ? qBound(0, offset, int(text.length())) : text.length();
        for (int i = 0; i < end; ++i) {
            if (!collapsesAtLineStart(node, text[i]))
                return Lead::Shown;
        }
        return node == target ? Lead::Reached : Lead::Blank;
    }
    // A place after the first child of an element is after what that child shows.
    if (node == target)
        return offset == 0 ? Lead::Reached : Lead::Shown;
    bool holdsTarget = false;
    for (auto *parent = target->getParentNode(); parent && !holdsTarget;
         parent = parent->getParentNode())
        holdsTarget = parent == node;
    if (!holdsTarget && node->getRendMethod() == erm_invisible)
        return Lead::Blank;
    // An image, a line break, generated content or a box takes room on the
    // first line, or is a line of its own.
    const lUInt16 id = node->getNodeId();
    if (node->getRendMethod() != erm_inline || node->isImage() || id == el_img || id == el_image
        || id == el_br || id == el_pseudoElem || id == el_inlineBox || id == el_floatBox)
        return Lead::Shown;
    for (int i = 0; i < int(node->getChildCount()); ++i) {
        const auto lead = leadBefore(node->getChildNode(i), target, offset);
        if (lead != Lead::Blank)
            return lead;
    }
    return Lead::Blank;
}

// Whether `block` shows nothing before `pointer`, so that a page that starts
// at the pointer starts the block.
bool startsAtFirstShown(ldomNode *block, const ldomXPointer &pointer)
{
    auto *target = pointer.getNode();
    for (int i = 0; i < int(block->getChildCount()); ++i) {
        const auto lead = leadBefore(block->getChildNode(i), target, pointer.getOffset());
        if (lead != Lead::Blank)
            return lead == Lead::Reached;
    }
    return false;
}

} // namespace

int EngineDocument::sliceSize() const
{
    const double font = qMax(8, pixels_);
    const double width = qMax(100, size_.width() - 2 * margin_);
    const double height = qMax(100, textHeight());
    // Typical values: a character is half the font size wide, and a line is
    // a fifth higher than the line spacing says.
    const double page = (width / (font / 2)) * (height / (font * spacing_ / 100.0 * 1.2));
    return qMax(2000, int(slicePages_ * page));
}

const QVector<qint64> &EngineDocument::spineBytes() const
{
    auto &bytes = source_->spineBytes;
    if (bytes.size() != spineItemCount_ || bytes.isEmpty()) {
        bytes.clear();
        for (const auto &href : spineItems()) {
            const lString32 name = Utf8ToUnicode(href.toUtf8().constData());
            // The directory of the archive has the size. Opening the item
            // would read and clean all of its text.
            if (const auto *info = source_->container->GetObjectInfo(name)) {
                bytes.append(qint64(info->GetSize()));
                continue;
            }
            auto stream = source_->container->OpenStream(name.c_str(), LVOM_READ);
            bytes.append(stream.isNull() ? 0 : qint64(stream->GetSize()));
        }
    }
    return bytes;
}

qint64 EngineDocument::unitBudget() const
{
    // The text of a slice, with the markup around it.
    return qint64(sliceSize()) * 2;
}

QPair<int, int> EngineDocument::unitFrom(int item) const
{
    const auto &bytes = spineBytes();
    const qint64 budget = unitBudget();
    int last = item;
    qint64 sum = bytes.value(item);
    while (sum < budget && last + 1 < bytes.size() && last - item < 15
           && sum + bytes[last + 1] <= budget) {
        sum += bytes[++last];
    }
    return { item, last };
}

QPair<int, int> EngineDocument::unitUntil(int item) const
{
    const auto &bytes = spineBytes();
    const qint64 budget = unitBudget();
    int first = item;
    qint64 sum = bytes.value(item);
    while (sum < budget && first > 0 && item - first < 15 && sum + bytes[first - 1] <= budget)
        sum += bytes[--first];
    return { first, item };
}

PageEstimateLayout EngineDocument::estimateLayout() const
{
    PageEstimateLayout layout;
    const int columns = qMax(1, columns_);
    const double width = size_.width() - 2 * margin_;
    layout.fontSize = pixels_;
    layout.lineHeight = pixels_ * spacing_ / 100.0;
    layout.width = qMax(1.0, (width - (columns - 1) * columnSpacing_) / columns);
    layout.height = qMax(1, textHeight()) * columns;
    layout.indent = paragraphIndent_ >= 0 ? pixels_ * paragraphIndent_ / 100.0 : pixels_;
    return layout;
}

PageMap &EngineDocument::pageMap() const
{
    auto &estimate = source_->pageEstimate;
    if (estimate.map.items() != spineItemCount_) {
        // The same sizes as the units, read once.
        estimate.map.keepFirstEstimate(true);
        estimate.map.reset(spineBytes());
        estimate.measurer.reset();
        estimate.stream = LVStreamRef();
        estimate.measuring = -1;
    }
    // A new page gives other page numbers. They start again from the
    // estimate. The size of a slice here is the nominal one: a slice that
    // was laid out observes its real end.
    if (estimate.map.setLayout(estimateLayout(), slicePages_ > 0 ? sliceSize() : 0)) {
        estimate.book.reset();
        estimate.item.reset();
        estimate.lastItem = -1;
    }
    return estimate.map;
}

void EngineDocument::forgetObservedPages()
{
    if (windowFirst_ < 0 || spineItemCount_ <= 0 || !source_)
        return;
    auto &estimate = source_->pageEstimate;
    if (estimate.map.items() != spineItemCount_)
        return;
    // Some settings change the pages but not the page of estimateLayout(),
    // such as the font. Others, such as the colors, do not change the pages,
    // and the observations stay. An empty page forgets the observations, and
    // the next pageMap() sets the real page again.
    const auto key = estimateKey(settingsState());
    if (key == estimate.key)
        return;
    estimate.key = key;
    estimate.map.setLayout(PageEstimateLayout(), 0);
}

void EngineDocument::observeLayout()
{
    // Laying out a whole book fills the word and glyph caches of every font
    // face it uses. Reading needs the words of a few pages, which a page draw
    // shapes again in about a millisecond. A preview has no window either,
    // but it lays out one section. The faces keep their fast shaping
    // verdicts, so the pages draw with the shaping that laid them out.
#if __has_include(<koblaze.h>)
    if (windowFirst_ < 0 && source_ && !source_->parent && engine_ && fontMan) {
        koblazeKeepShapingVerdicts(true);
        fontMan->clearGlyphCache();
        koblazeKeepShapingVerdicts(false);
    }
#endif
    // A document that is still opening has no spine item count yet. Its
    // pages are observed when the opening ends.
    if (windowFirst_ < 0 || spineItemCount_ <= 0 || !source_ || !engine_ || pages() <= 0)
        return;
    auto &map = pageMap();
    source_->pageEstimate.key = estimateKey(settingsState());
    if (slices()) {
        observeSlice();
        return;
    }
    // Each spine item of the window as a whole.
    const auto first = spineItemStarts(windowFirst_, windowLast_);
    for (int i = 0; i < first.size(); ++i) {
        const int end = i + 1 < first.size() ? first[i + 1] : pages();
        if (first[i] >= 0 && end >= first[i])
            map.observe(windowFirst_ + i, 0, 1, 1, end - first[i]);
    }
}

int EngineDocument::pageAtText(int before) const
{
    // The next slice starts after the last visible page. That page can have
    // the same text before it, when it shows only an image.
    if (visiblePages_ > 0 && before == sliceEnd_)
        return visiblePages_;
    const int count = visiblePages_ > 0 ? visiblePages_ : pages();
    int low = 0, high = count;
    // The first page that starts at or after `before`.
    while (low < high) {
        const int middle = low + (high - low) / 2;
        if (textBefore(pageStart(middle)) >= before)
            high = middle;
        else
            low = middle + 1;
    }
    int found = -1;
    for (int page = low; page < count; ++page) {
        // A slice starts at a block. The first character that shows on its
        // page can come later, after white space that does not show.
        int start = 0;
        if (pageStartsBlock(page, &start) && start == before)
            return page;
        if (textBefore(pageStart(page)) > before)
            break;
        found = page;
    }
    return found;
}

void EngineDocument::observeSlice()
{
    // Work ahead can take several layouts and stop between them. It counts
    // the slice that it ends with.
    if (replacingSlice_)
        return;
    auto &map = source_->pageEstimate.map;
    const int item = windowFirst_, text = spineItemText();
    // The page numbers count the pages before each slice, so a part of the
    // page map has to start where a slice starts.
    QVector<PageMap::PartStart> places;
    for (const auto &place : std::exchange(slicePlaces_, {}))
        places.append({ place.first, place.page });
    map.splitParts(item, slicePlacesFrom_, places);
    // The slice ends where cutSlice() ended it, which can be far after its
    // nominal size. The extra pages after the end belong to the next slice.
    // A spine item without text, such as a cover image, is one slice that
    // holds the whole item.
    const int shown = visiblePages_ > 0 ? visiblePages_ : pages();
    if (sliceEnd_ <= sliceFirst_) {
        if (text <= 0)
            map.observe(item, sliceFirst_, sliceEnd_, text, shown);
        return;
    }
    // A slice can start before the end of the one that was read before it,
    // or go on into one that was read earlier. Count only the pages between
    // them: a part that overlaps another one replaces it, and its pages
    // would be lost.
    const auto counted = map.observedRange(item, sliceFirst_, text);
    int first = counted.last, page = 0;
    if (first >= sliceEnd_)
        return;
    if (first > sliceFirst_) {
        page = pageAtText(first);
        if (page < 0) {
            // Only replace the whole part if the slice includes its start.
            if (counted.first < sliceFirst_)
                return;
            first = sliceFirst_;
            page = 0;
        }
    }
    int last = sliceEnd_, end = shown;
    if (const int other = map.partAcross(item, first, last); other > first) {
        const int at = pageAtText(other);
        if (at <= page)
            return;
        last = other;
        end = at;
    }
    map.observe(item, first, last, text, end - page);
    // A long slice counts as several, so that a place in it that is off the
    // screen later still has nearly its real page. A page without text shares
    // its start with the page after it, so no part starts there.
    QVector<PageMap::PartStart> starts;
    for (int at = page + slicePages_; at < end - slicePages_ / 2; at += slicePages_) {
        const int before = textBefore(pageStart(at));
        int next = textBefore(pageStart(at + 1));
        pageStartsBlock(at + 1, &next);
        if (before > first && before < last && next > before)
            starts.append({ before, at - page });
    }
    if (!starts.isEmpty())
        map.splitParts(item, first, starts);
}

QVector<int> EngineDocument::spineItemStarts(int first, int last,
                                             const std::function<bool()> &current) const
{
    // A large book has hundreds of spine items. Each group takes a moment,
    // and `current` can park the work between groups.
    static constexpr int group = 32;
    const auto items = spineLocationNames();
    last = qMin(last, int(items.size()) - 1);
    if (!engine_)
        return {};
    // The fragment of each spine item, from one walk over the fragments.
    // positionOf() would walk them again for every spine item.
    QHash<QString, ldomNode *> fragments;
    if (auto *root = engine_->getDocument()->nodeFromXPath(U"/body")) {
        for (int i = 0; i < root->getChildCount(); ++i) {
            auto *node = root->getChildNode(i);
            if (!node->isElement() || !node->isNodeName("DocFragment"))
                continue;
            const auto href = enginelocation::spineHref(node);
            if (!fragments.contains(href))
                fragments.insert(href, node);
        }
    }
    // The fragments are already resolved. Making a path for each and looking
    // it up in the bookmark index would walk the same siblings twice.
    QVector<int> starts(qMax(0, last - first + 1), -1);
    for (int i = last; i >= first; --i) {
        if ((last - i) % group == 0) {
            engineActivity().checkpoint();
            if (current && !current())
                return {};
        }
        auto *fragment = items[i].isEmpty() ? nullptr : fragments.value(items[i]);
        if (!fragment || !enginelocation::body(fragment))
            continue;
        int page = engine_->placedPage(ldomXPointer(fragment, 0));
        // An empty item starts where the next one starts.
        if (page < 0)
            page = i < last ? starts[i - first + 1] : pages();
        starts[i - first] = page;
    }
    return starts;
}

static QString estimateDigest(const QJsonObject &key)
{
    return QString::fromLatin1(
            QCryptographicHash::hash(QJsonDocument(key).toJson(QJsonDocument::Compact),
                                     QCryptographicHash::Sha1)
                    .toHex()
                    .left(16));
}

QString EngineDocument::estimateKey(const QJsonObject &settings) const
{
    return estimateKey(settings, slicePages_);
}

QString EngineDocument::estimateKey(const QJsonObject &settings, int slicePages) const
{
    auto key = settings;
    // These do not change the pages. The outline thickness, the text colors
    // and ruled lines change pixels only.
    for (const auto *name : { "position", "language", "dark_mode", "imported_native_location",
                              "weight_steps", "normalize_text_colors", "ruled_lines",
                              "ruled_lines_shade", "ruled_lines_width", "ruled_lines_offset" })
        key.remove(name);
    key["viewport"] = QString("%1x%2").arg(size_.width()).arg(size_.height());
    key["slice_pages"] = slicePages;
    if (slicePages > 0)
        key["slice_offsets"] = 1;
    key["registered_fonts"] = layoutFontDigest();
    key["parser_format"] = parserFormat();
    key["rendering_policy"] = QString::fromLatin1(KOBALT_RENDERING_POLICY);
    key["policy"] = QString::fromUtf8(documentCachePolicy());
    // Every turn asks for the key with the same settings. Hash them only
    // when they change.
    if (key == estimateKeyInput_)
        return estimateKeyValue_;
    estimateKeyValue_ = estimateDigest(key);
    estimateKeyInput_ = std::move(key);
    return estimateKeyValue_;
}

QString EngineDocument::fullDocumentKey(const QJsonObject &settings) const
{
    QJsonObject pixels;
    for (const auto *name : { "dark_mode", "weight_steps", "normalize_text_colors", "ruled_lines",
                              "ruled_lines_shade", "ruled_lines_width", "ruled_lines_offset" })
        pixels[QLatin1String(name)] = settings.value(QLatin1String(name));
    return estimateKey(settings) + QLatin1Char('|')
            + QString::fromUtf8(QJsonDocument(pixels).toJson(QJsonDocument::Compact));
}

namespace {
// The optional record fields of chapter ticks, for the record's layout only.
// Measured ticks are saved even when there are none, so the book does not
// measure them again when it opens.
void writeTicks(QJsonObject &record, const QVector<double> &ticks, const QString &key,
                const QString &range)
{
    if (key.isEmpty() || record.value("layout").toString() != key)
        return;
    QJsonArray values;
    for (const double tick : ticks)
        values.append(std::round(tick * 1000000) / 1000000);
    record["chapter_ticks"] = values;
    record["chapter_ticks_range"] = range;
}
} // namespace

QJsonObject EngineDocument::pageEstimateRecord(const QJsonObject &settings) const
{
    if (windowFirst_ < 0)
        return wholeBookEstimateRecord(settings);
    if (spineItemCount_ <= 0 || !source_ || source_->parent || !engine_)
        return {};
    // Places the page first, so that the record holds the page on screen.
    const auto rough = roughPages();
    const auto &map = pageMap();
    if (map.total() <= 0)
        return {};
    auto &estimate = source_->pageEstimate;
    const auto key = estimateKey(settings);
    // Everything but the place changes only with the map. A page turn
    // makes the rest again only in another spine item, which decides what
    // a full record leaves out.
    if (estimate.record.isEmpty() || estimate.recordGeneration != map.generation()
        || estimate.recordKey != key || estimate.recordItem != estimate.lastItem) {
        PageEstimateRecord record;
        record.model = map.model();
        record.layout = key;
        record.spineItems = spineItemCount_;
        record.read = map.completeItems();
        record.wholeSpreads = map.wholeSpreads();
        if (map.keeping())
            record.kept = map.keptPages();
        // The parts of the spine items that stay in the record, the nearest
        // to the reading position first.
        auto parts = map.completeParts();
        std::stable_sort(parts.begin(), parts.end(),
                         [&](const PageEstimateRecord::Part &a, const PageEstimateRecord::Part &b) {
                             return qAbs(a.item - estimate.lastItem)
                                     < qAbs(b.item - estimate.lastItem);
                         });
        for (const auto &part : parts) {
            if (record.parts.size() >= PageEstimateRecord::maxParts)
                break;
            if (record.read.contains(part.item))
                record.parts.append(part);
        }
        std::stable_sort(record.parts.begin(), record.parts.end(),
                         [](const PageEstimateRecord::Part &a, const PageEstimateRecord::Part &b) {
                             return a.item != b.item ? a.item < b.item : a.first < b.first;
                         });
        keepNearestRead(record.read, estimate.lastItem);
        estimate.record = record.toJson();
        estimate.recordGeneration = map.generation();
        estimate.recordKey = key;
        estimate.recordItem = estimate.lastItem;
    }
    PageEstimateRecord place;
    place.item = estimate.lastItem;
    place.first = estimate.lastFirst;
    place.page = estimate.lastPage;
    place.partPages = estimate.lastPages;
    // While the reader shows percentages, the number held for the page, such
    // as one restored at the open. None after a turn.
    place.shown = estimate.book.shown();
    place.itemShown = rough.itemPage;
    auto result = estimate.record;
    place.writePlace(result);
    const auto &ticks = source_->pageEstimate;
    writeTicks(result, ticks.ticks, ticks.ticksKey, ticks.ticksRange);
    return result;
}

void EngineDocument::findWholeBookStarts(const std::function<bool()> &current) const
{
    const int slicePages = chapterSlicePages();
    if (slicePages <= 0 || slicePages_ > 0 || spineItemCount_ <= 0 || !source_ || source_->parent
        || !engine_ || pages() <= 0)
        return;
    auto &estimate = source_->pageEstimate;
    const auto key = estimateKey(settingsState(), slicePages);
    if (estimate.wholeKey == key)
        return;
    auto starts = spineItemStarts(0, spineItemCount_ - 1, current);
    if (starts.size() != spineItemCount_)
        return;
    estimate.wholeStarts = std::move(starts);
    estimate.wholeRecord = {};
    estimate.wholeKey = key;
}

QJsonObject EngineDocument::wholeBookEstimateRecord(const QJsonObject &settings) const
{
    // A layout of the whole book has the real pages of every spine item.
    // The record holds them for chapter mode, so that the book opens there
    // with its counted pages. The key is the one of chapter mode.
    const int slicePages = chapterSlicePages();
    if (slicePages <= 0 || slicePages_ > 0 || spineItemCount_ <= 0 || !source_ || source_->parent
        || !engine_ || pages() <= 0)
        return {};
    auto &estimate = source_->pageEstimate;
    const auto key = estimateKey(settings, slicePages);
    // Hybrid finds the starts while it builds the whole book. More
    // accurate finds them here, once.
    if (estimate.wholeKey != key)
        findWholeBookStarts({});
    const auto &starts = estimate.wholeStarts;
    if (estimate.wholeKey != key || starts.size() != spineItemCount_)
        return {};
    PageEstimateRecord record;
    const int item =
            spineItemCount_ == 1 ? 0 : qBound(0, spineItemOf(position()), spineItemCount_ - 1);
    // The part that does not change with the page is made once. A book
    // with more spine items than the record holds keeps those nearest to
    // the page.
    const bool nearest = spineItemCount_ > PageEstimateRecord::maxRead;
    if (estimate.wholeRecord.isEmpty() || (nearest && estimate.wholeRecordItem != item)) {
        record.model = pageMap().model();
        record.layout = key;
        record.spineItems = spineItemCount_;
        record.wholeBook = true;
        if (columns_ == 2)
            record.wholeSpreads = pages();
        for (int i = 0; i < starts.size(); ++i) {
            const int end = i + 1 < starts.size() ? starts[i + 1] : pages();
            if (starts[i] >= 0 && end >= starts[i])
                record.read.insert(i, end - starts[i]);
        }
        keepNearestRead(record.read, item);
        estimate.wholeRecord = record.toJson();
        estimate.wholeRecordItem = item;
    }
    auto result = estimate.wholeRecord;
    const int pageInItem = page() - starts[item];
    const int end = item + 1 < starts.size() ? starts[item + 1] : pages();
    const int itemPages = starts[item] >= 0 ? end - starts[item] : -1;
    if (pageInItem >= 0 && pageInItem < itemPages) {
        record.item = item;
        record.page = pageInItem;
        record.partPages = itemPages;
        record.shown = page() + 1;
        record.itemShown = pageInItem + 1;
        record.writePlace(result);
    }
    const auto &ticks = source_->pageEstimate;
    writeTicks(result, ticks.ticks, ticks.ticksKey, ticks.ticksRange);
    return result;
}

void EngineDocument::restorePageEstimate(const QJsonValue &saved)
{
    PageEstimateRecord record;
    if (windowFirst_ < 0 || !source_ || !engine_ || !PageEstimateRecord::fromJson(saved, &record))
        return;
    auto &map = pageMap();
    // The corrected weights are the starting point of this reading.
    map.setPrior(record.model);
    if (record.spineItems != spineItemCount_)
        return;
    const auto key = estimateKey(settingsState());
    if (record.layout != key) {
        if (!acceptLegacyEpubCache || source_->markdown())
            return;
        auto previous = estimateKeyInput_;
        previous["parser_format"] = legacyEpubCacheFormat;
        if (record.layout != estimateDigest(previous))
            return;
        record.layout = key;
    }
    map.restore(record.read, record.wholeSpreads);
    map.restoreParts(record.parts);
    map.restoreKept(record.kept);
    auto &estimate = source_->pageEstimate;
    estimate.key = record.layout;
    // Chapter ticks of the same layout, from a session that had the whole book.
    estimate.ticks.clear();
    estimate.ticksKey.clear();
    estimate.ticksRange.clear();
    if (const auto values = saved.toObject().value("chapter_ticks"); values.isArray()) {
        for (const auto &tick : values.toArray())
            if (tick.isDouble() && tick.toDouble() > 0 && tick.toDouble() < 1)
                estimate.ticks.append(tick.toDouble());
        estimate.ticksKey = record.layout;
        estimate.ticksRange = saved.toObject().value("chapter_ticks_range").toString();
    }
    if (record.item < 0)
        return;
    // The whole book and the chapter can pair their columns differently.
    // Let the chapter place its own page within the item. At the book end
    // its first column can also precede the last whole-book screen.
    const bool wholeSpread = record.wholeBook && columns_ == 2;
    if (!wholeSpread || record.shown != record.wholeSpreads)
        estimate.book.restore(record.shown);
    if (!wholeSpread)
        estimate.item.restore(record.itemShown);
    estimate.lastDocument = this;
    estimate.lastItem = record.item;
    estimate.lastFirst = record.first;
    // The record does not hold the end of the slice. A turn from the saved
    // page counts as a turn inside the slice.
    estimate.lastLast = INT_MAX;
    estimate.lastPage = record.page;
    estimate.lastPages = record.partPages;
    estimate.lastWhole = record.wholeBook;
}

bool EngineDocument::refinePageEstimate(const std::function<bool()> &current)
{
    if (current && !current())
        return true;
    if (windowFirst_ < 0 || spineItemCount_ <= 0 || !source_ || !engine_)
        return false;
    auto &map = pageMap();
    auto &estimate = source_->pageEstimate;
    // A book opened again can have every item measured already.
    progress->setEstimateProgress(map.measuredItems(), map.items());
    if (!estimate.measurer) {
        // The spine item on the screen goes first: its slices place the
        // observations.
        const int item = map.nextUnmeasured(windowFirst_);
        if (item < 0)
            return measureChapterPlaces(current);
        const auto href = spineItems().value(item);
        estimate.stream = source_->container->OpenStream(
                Utf8ToUnicode(href.toUtf8().constData()).c_str(), LVOM_READ);
        estimate.measurer.reset(new PageEstimateMeasurer);
        estimate.measuring = item;
    }
    const int part = pageEstimatePart;
    QByteArray chunk;
    bool last = true;
    if (!estimate.stream.isNull()) {
        chunk.resize(part);
        lvsize_t read = 0;
        if (estimate.stream->Read(chunk.data(), part, &read) != LVERR_OK)
            read = 0;
        chunk.resize(int(read));
        last = read == 0 || estimate.stream->GetPos() >= estimate.stream->GetSize();
    }
    estimate.measurer->feed(chunk, last);
    if (estimate.measurer->done()) {
        map.setMeasured(estimate.measuring, estimate.measurer->item());
        estimate.measurer.reset();
        estimate.stream = LVStreamRef();
        estimate.measuring = -1;
    }
    return !map.allMeasured() || measureChapterPlaces(current);
}

bool EngineDocument::measureChapterPlaces(const std::function<bool()> &current) const
{
    auto &done = source_->pageEstimate.chapterPlaces;
    const auto list = chapters();
    const auto graph = chapterGraph();
    const int total = list.size() + graph.size();
    const auto positionAt = [&](int i) -> const QString & {
        return i < list.size() ? list[i].position : graph[i - list.size()].position;
    };
    // Read at most one file per idle step. Several TOC entries can share it.
    while (done < total) {
        if (current && !current())
            return true;
        const auto &position = positionAt(done);
        const int item = spineItemIndex(position);
        if (item < 0 || item >= spineItemCount_ || (item >= windowFirst_ && item <= windowLast_)
            || source_->textFractions.contains(position)) {
            ++done;
            continue;
        }
        const int end = cacheChapterTextFractions(item, done, total, positionAt, current);
        if (end == done)
            return true;
        done = end;
        break;
    }
    return done < total;
}

EngineDocument::RoughPlace EngineDocument::roughPlace() const
{
    return roughPlace(page());
}

EngineDocument::RoughPlace EngineDocument::roughPlace(int page) const
{
    RoughPlace place;
    place.item = windowFirst_;
    place.page = page;
    place.pages = pages();
    if (slices()) {
        const int text = spineItemText();
        place.characters = qMax(1, text);
        place.first = sliceFirst_;
        place.last = text > 0 ? qMax(sliceFirst_, sliceEnd_) : place.characters;
        // The pages after the end of the slice show the start of the next
        // slice. Place them there, so that the same page has the same place
        // before and after the next slice gets its layout.
        if (visiblePages_ > 0) {
            if (place.page >= visiblePages_) {
                place.first = sliceEnd_;
                place.last =
                        qBound(sliceEnd_,
                               sliceForcedEnd_ > 0 ? sliceForcedEnd_ : sliceFirst_ + sliceReach(),
                               place.characters);
                place.page -= visiblePages_;
                place.pages -= visiblePages_;
            } else {
                place.pages = visiblePages_;
            }
        }
        return place;
    }
    const auto items = spineLocationNames();
    if (windowFirst_ != windowLast_)
        place.item = qBound(windowFirst_, spineItemOf(position()), windowLast_);
    QStringList starts;
    for (const int index : { place.item, place.item + 1 }) {
        Location start;
        start.href = items.value(index);
        starts.append(index <= windowLast_ ? positionOf(start) : QString());
    }
    const auto bounds = pagesOf(starts);
    const int start = qMax(0, bounds.value(0, 0));
    const int end = bounds.value(1, -1) > start ? bounds[1] : pages();
    place.page -= start;
    place.pages = end - start;
    return place;
}

bool EngineDocument::placedAt(const RoughPlace &place) const
{
    const auto &estimate = source_->pageEstimate;
    return estimate.lastDocument == this && !estimate.lastWhole && estimate.lastItem == place.item
            && estimate.lastFirst == place.first && estimate.lastPage == place.page;
}

void EngineDocument::setPlace(const RoughPlace &place)
{
    auto &estimate = source_->pageEstimate;
    estimate.lastFirst = place.first;
    estimate.lastLast = place.last;
    estimate.lastPage = place.page;
    estimate.lastPages = place.pages;
}

void EngineDocument::movePlace(const RoughPlace &from, int page)
{
    // Another slice can hold the page that was placed last. The next page
    // number still follows from that page, so give it its place in this slice.
    if (placedAt(from))
        setPlace(roughPlace(page));
}

void EngineDocument::movePlaceToSlice()
{
    auto &estimate = source_->pageEstimate;
    if (!slices() || estimate.lastDocument != this || estimate.lastWhole
        || estimate.lastItem != windowFirst_ || estimate.lastFirst <= sliceFirst_)
        return;
    const int start = pageAtText(estimate.lastFirst);
    if (start < 0)
        return;
    RoughPlace from;
    from.item = estimate.lastItem;
    from.first = estimate.lastFirst;
    from.page = estimate.lastPage;
    movePlace(from, start + from.page);
}

Engine::RoughPages EngineDocument::roughPages() const
{
    RoughPages rough;
    if (windowFirst_ < 0 || spineItemCount_ <= 0 || !source_ || !engine_ || pages() <= 0)
        return rough;
    auto &map = pageMap();
    if (map.total() <= 0)
        return rough;
    const auto place = roughPlace();
    // The page comes from the map: the pages before the spine item, the
    // pages before the part in the item and the page in the part. Where
    // everything before the page has a layout, this is the real page.
    const double inItem = map.pagesBefore(place.item, place.first, place.characters);
    const double before = map.pagesBefore(place.item) + inItem;
    auto &estimate = source_->pageEstimate;
    // How the page follows the page that was placed last.
    using Step = PageAnchor::Step;
    Step step = Step::Jump;
    const auto order = [](int item, int first) { return (qint64(item) << 32) | quint32(first); };
    const qint64 here = order(place.item, place.first),
                 there = order(estimate.lastItem, estimate.lastFirst);
    if (estimate.lastItem < 0) {
        step = Step::Jump;
    } else if (estimate.lastWhole) {
        // The book opens where a layout of the whole book saved its page.
        // That page counts in the whole spine item, not in a slice.
        step = place.item == estimate.lastItem ? Step::Same : Step::Jump;
    } else if (here == there) {
        step = place.page == estimate.lastPage        ? Step::Same
                : place.page == estimate.lastPage + 1 ? Step::Forward
                : place.page == estimate.lastPage - 1 ? Step::Backward
                                                      : Step::Jump;
    } else if (here > there && place.page == 0 && estimate.lastPage == estimate.lastPages - 1) {
        // Also past spine items without pages, and to a later slice that is
        // not the next one.
        step = Step::Forward;
    } else if (here < there && place.item >= estimate.lastItem - 1 && estimate.lastPage == 0
               && place.page == place.pages - 1) {
        step = Step::Backward;
    }
    // A forward turn adds one. The map can give more than that at the start
    // of a spine item, after an earlier spine item got its real pages, and
    // after a turn that passed text without a layout, such as slices
    // without a page.
    if (estimate.lastKept && !map.keeping()) {
        // The book got its real pages: the numbers start again from them.
        estimate.item.reset();
        estimate.book.reset();
    }
    estimate.lastKept = map.keeping();
    const bool newItem = place.item != estimate.lastItem;
    const bool passed = !newItem && place.first > estimate.lastLast;
    rough.itemPage = estimate.item.place(qRound(inItem) + place.page + 1,
                                         newItem ? Step::Jump : step, passed);
    rough.itemPages = qMax(1, qRound(map.itemPages(place.item)));
    rough.itemPagesEstimated = !map.counted();
    if (map.keeping()) {
        // The totals are an estimate that stays as it is. A spine item with
        // more pages than its estimate repeats its last number.
        rough.itemPage = qMin(rough.itemPage, rough.itemPages);
        estimate.item.restore(rough.itemPage);
    } else {
        rough.itemPages = qMax(rough.itemPage, rough.itemPages);
    }
    if (map.complete()) {
        rough.page = estimate.book.place(qRound(before) + place.page + 1, step, newItem || passed);
        rough.pagesEstimated = !map.counted();
        if (map.keeping()) {
            // The page stays in the pages of its spine item, so that it
            // never passes the total.
            const int first = qRound(map.pagesBefore(place.item)) + 1;
            const int last =
                    qMax(first, qRound(map.pagesBefore(place.item) + map.itemPages(place.item)));
            rough.page = qBound(first, rough.page, last);
            estimate.book.restore(rough.page);
            rough.pages = qMax(last, qRound(map.total()));
        } else {
            rough.pages = qMax(rough.page, qRound(map.total()));
        }
    } else if (step != Step::Same) {
        // Until every spine item is measured or counted, the total is a
        // guess from the bytes, and the reader shows percentages. The first
        // page number after that comes from the map.
        estimate.book.reset();
    }
    if (fullDocumentReady()) {
        const auto anchor = engine_->getPageBookmark(page()).toString();
        auto &whole = *full_->engine_;
        auto exact = whole.getDocument()->createXPointer(anchor);
        // A heading hidden in the whole book has no page. Keep the page from the map.
        const int screen = whole.placedPage(exact);
        if (screen >= 0) {
            rough.page = screen + 1;
            rough.pages = full_->pages();
            rough.pagesEstimated = false;
            // Turns and checkpoints follow the first column, even when reading
            // the last spread shows the whole-book total below.
            if (map.wholeSpreads() > 0)
                estimate.book.restore(rough.page);
        }
    }
    // The last chapter spread can end one column past the whole-book screen
    // containing its first column. It still shows the end of the book.
    if (map.wholeSpreads() > 0) {
        if (windowLast_ + 1 == spineItemCount_ && page() + 1 == pages()
            && (!slices() || sliceEnd_ >= spineItemText()))
            rough.page = map.wholeSpreads();
        if (rough.page > 0) {
            rough.pages = map.wholeSpreads();
            rough.pagesEstimated = false;
            rough.page = qMin(rough.page, rough.pages);
        }
    }
    estimate.lastDocument = this;
    estimate.lastWhole = false;
    estimate.lastItem = place.item;
    estimate.lastFirst = place.first;
    estimate.lastLast = place.last;
    estimate.lastPage = place.page;
    estimate.lastPages = place.pages;
    return rough;
}

double EngineDocument::bookFraction() const
{
    if (windowFirst_ < 0 || spineItemCount_ <= 0)
        return -1;
    const auto rough = roughPages();
    if (rough.pages > 0)
        return qBound(0.0, double(rough.page) / rough.pages, 1.0);
    // Without a total: the bytes of the whole book before the page. In its
    // spine item, the characters before the page.
    const auto &bytes = spineBytes();
    if (!source_ || !engine_ || pages() <= 0 || bytes.size() != spineItemCount_)
        return double(windowFirst_) / spineItemCount_;
    const auto place = roughPlace();
    qint64 total = 0, before = 0;
    for (int i = 0; i < bytes.size(); ++i) {
        total += bytes[i];
        if (i < place.item)
            before += bytes[i];
    }
    if (total <= 0)
        return double(windowFirst_) / spineItemCount_;
    const double inPart = place.pages > 0 ? double(place.page) / place.pages : 0;
    const double inItem = (place.first + (place.last - place.first) * inPart) / place.characters;
    return qBound(0.0, (before + bytes.value(place.item) * qBound(0.0, inItem, 1.0)) / total, 1.0);
}

int EngineDocument::spineItemText() const
{
#if __has_include(<koblaze.h>)
    return engine_ ? engine_->getDocument()->getKoblazeSpineItemChars() : 0;
#else
    return 0;
#endif
}

int EngineDocument::textBefore(const ldomXPointer &pointer)
{
    auto *target = pointer.getNode();
    auto *fragment = target;
    while (fragment && !fragment->isNodeName("DocFragment"))
        fragment = fragment->getParentNode();
    // The engine counts the text of the body. The styles of the spine item
    // are text beside it.
    auto *body = fragment ? enginelocation::body(fragment) : nullptr;
    if (!body)
        return -1;
    int count = 0;
#ifdef KOBLAZE_TEXT_LENGTHS
    // The engine remembers the text of each node. Counting it again for
    // every position takes longer than the layout of a slice.
    auto *document = body->getDocument();
    if (target != fragment && target != body) {
        count = document->koblazeTextBefore(body, target);
        if (count < 0)
            return -1;
    }
    if (target->isText())
        count += qBound(0, pointer.getOffset(), document->koblazeTextLength(target));
#else
    if (target != fragment && target != body && !countText(body, target, count))
        return -1;
    if (target->isText())
        count += qBound(0, pointer.getOffset(), int(target->getText().length()));
#endif
    return count;
}

int EngineDocument::textBeforeBlock(ldomNode *block)
{
    ldomXPointer origin(block, 0);
    // A generated box needs the normalized path to reach its first source child.
    if (block->isBoxingNode(true))
        return textBefore(block->getDocument()->createXPointer(origin.toString()));
    return textBefore(origin);
}

int EngineDocument::textBefore(const QString &position) const
{
    if (!engine_)
        return -1;
    return textBefore(
            engine_->getDocument()->createXPointer(Utf8ToUnicode(position.toUtf8().constData())));
}

int EngineDocument::estimatedBookPage(const QString &position) const
{
    if (windowFirst_ < 0 || !source_ || !engine_)
        return -1;
    auto &map = pageMap();
    if (!map.complete())
        return -1;
    const auto pointer =
            engine_->getDocument()->createXPointer(Utf8ToUnicode(position.toUtf8().constData()));
    auto *fragment = pointer.getNode();
    while (fragment && !fragment->isNodeName("DocFragment"))
        fragment = fragment->getParentNode();
    auto *body = fragment ? enginelocation::body(fragment) : nullptr;
    const int before = textBefore(pointer);
    if (!body || before < 0)
        return -1;
    const int item = int(spineLocationNames().indexOf(enginelocation::spineHref(fragment)));
    // The characters of the item end with its last text.
    auto *last = body;
    while (last && last->isElement() && last->getChildCount() > 0)
        last = last->getChildNode(last->getChildCount() - 1);
    int characters = before;
    if (last && last->isText()) {
        ldomXPointer end(last, int(last->getText().length()));
        characters = qMax(before, textBefore(end));
    }
    if (item < 0)
        return -1;
    return qMax(0, int(map.pagesBefore(item) + map.pagesBefore(item, before, qMax(1, characters))));
}

void EngineDocument::applySlice()
{
#if __has_include(<koblaze.h>)
    if (!engine_)
        return;
    visiblePages_ = 0;
    sliceLookAheadHidden_ = false;
    if (!slices()) {
        engine_->getDocument()->setKoblazeLayoutSlice(0, 0);
        return;
    }
    // A forced end is where the next slice starts: nothing after it is laid
    // out.
    engine_->getDocument()->setKoblazeLayoutSlice(
            sliceFirst_, sliceForcedEnd_ > 0 ? sliceForcedEnd_ : sliceFirst_ + sliceReach(),
            sliceForcedEnd_ <= 0);
#  ifdef KOBLAZE_SLICE_START_MARGIN
    engine_->getDocument()->setKoblazeSliceStartMargin(sliceKeepsMargin_);
#  endif
#endif
}

void EngineDocument::relayout()
{
    // The blocks outside the last slice have no layout method. The engine
    // gives those methods back and keeps the styles. When it cannot, the
    // new slice needs the styles again.
#ifdef KOBLAZE_RELAYOUT
    if (engine_->getDocument()->koblazeRelayout())
        return;
#endif
    engine_->getDocument()->forceReinitStyles();
}

int EngineDocument::sliceReach() const
{
    // A third more than the slice, to find a page that starts a block, and
    // twice as much more for each search that found none.
    const int size = sliceSize();
    const qint64 wanted = qMax(size, sliceTarget_ - sliceFirst_);
    const int doubled = qMin(sliceExtra_, 12);
    qint64 ahead = qint64(size / 3) << doubled;
    // The text after a far place grows with the slice, so that a few
    // searches reach the end of the spine item.
    if (doubled > 0)
        ahead = qMax(ahead, (wanted / 4) << (doubled - 1));
    return int(qMin<qint64>(wanted + ahead, INT_MAX / 2));
}

int EngineDocument::pageTextTop(int page) const
{
    if (!engine_ || page < 0 || page >= pages())
        return -1;
    const auto pointer = engine_->getDocument()->createXPointer(
            Utf8ToUnicode(pageStart(page).toUtf8().constData()));
    const auto *list = engine_->getPageList();
    const int column = engine_->firstColumn(page);
    if (pointer.isNull() || !list || column < 0 || column >= list->length())
        return -1;
    return pointer.toPoint().y - (*list)[column]->start;
}

bool EngineDocument::pageStartsBlock(int page, int *before) const
{
    const auto position = pageStart(page);
    const auto pointer =
            engine_->getDocument()->createXPointer(Utf8ToUnicode(position.toUtf8().constData()));
    // A column with only decoration can borrow a bookmark from another
    // column. Cutting at that bookmark would repeat or omit the decoration.
    if (pointer.isNull() || engine_->getBookmarkPage(pointer, true) != engine_->firstColumn(page))
        return false;
    auto *block = pointer.getNode();
    while (block && (block->isText() || block->getRendMethod() != erm_final))
        block = block->getParentNode();
    if (!block || block->isNodeName("DocFragment"))
        return false;
#ifdef KOBLAZE_TEXT_LENGTHS
    // A block without text, such as an image, belongs to the slice that
    // ends at it. A slice starts with a block that has text.
    if (engine_->getDocument()->koblazeTextLength(block) <= 0)
        return false;
#endif
    // A slice holds whole blocks of the text flow. A table, a float or
    // another such block is laid out as one, so a slice cannot start in it.
    auto *child = block;
    for (auto *parent = block->getParentNode(); parent && !parent->isNodeName("DocFragment");
         child = parent, parent = parent->getParentNode()) {
        // Restarting with only the tail of a flex row changes wrapping and
        // alignment. A slice may start at the first item in the container.
        const auto style = parent->getStyle();
        if (css_is_flex(style->display)) {
            // A forward column with automatic height and no row gap uses
            // ordinary block flow. Its later children can begin a slice.
            const bool plainColumn = style->flex_direction == 1 && !style->justify_content
                    && style->height.type == css_val_unspecified
                    && style->min_height.type == css_val_unspecified
                    && style->max_height.type == css_val_unspecified && !style->row_gap.value;
            if (!plainColumn) {
                for (int i = 0; i < child->getNodeIndex(); ++i) {
                    auto *sibling = parent->getChildNode(i);
                    if (sibling->isElement() && sibling->getRendMethod() != erm_invisible)
                        return false;
                }
            }
        }
        if (parent->getRendMethod() != erm_block || parent->isFloatingBox())
            return false;
    }
    // A paragraph can start at the top of a page while the float beside
    // it started on the preceding page. Keep the float and paragraph in
    // the same layout so that the text wraps around the same rectangle.
    if (hasFloatFootprint(block))
        return false;
    // The bookmark for a floating first letter names the original text.
    // Restarting at that text changes the space above the generated float.
    if (auto *letter = pointer.getNode()->getFirstLetterPseudoElem()) {
        for (auto *box = letter; box && box != block; box = box->getParentNode()) {
            if (box->isFloatingBox())
                return false;
        }
    }
    // The page start names the first shown character of the block. A
    // leading space, as in `<p>\nText`, comes before it and is not shown.
    // The slice starts with the block and its space, so that the block is
    // laid out whole.
    const int start = textBeforeBlock(block);
    if (start < 0)
        return false;
    const int shown = textBefore(pointer);
    if (shown < start || (shown > start && !startsAtFirstShown(block, pointer)))
        return false;
    if (earlierContentOnPage(block, page))
        return false;
    *before = start;
    return true;
}

bool EngineDocument::lastCharacterExtendsBelow(ldomXPointerEx text, int top)
{
    text.setOffset(qMax(0, int(text.getNode()->getText().length()) - 1));
    lvRect rect;
    return text.getRect(rect) && rect.bottom > top;
}

bool EngineDocument::earlierContentOnPage(ldomNode *block, int page) const
{
    // Page starts and block rectangles use document y in both writing modes.
    // Drawing a vertical page maps that coordinate to screen x.
    const auto *list = engine_->getPageList();
    const int index = engine_->firstColumn(page);
    if (!list || index < 0 || index >= list->length())
        return false;
    const int top = list->get(index)->start;
    // A container can start this page with a border or padding before its
    // first text block. Starting the slice at that text would omit the space.
    lvRect first;
    block->getAbsRect(first);
    for (auto *parent = block->getParentNode(); parent && !parent->isNodeName("DocFragment");
         parent = parent->getParentNode()) {
        lvRect box;
        parent->getAbsRect(box);
        if (box.top >= top && box.top < first.top)
            return true;
    }
    // The page can start a little below the top of the last line before the
    // block. That line is then on the page, and the page start names the
    // block.
    ldomXPointerEx previous(block, 0);
    if (previous.prevVisibleText()) {
        // The slice lays out the preceding block to collapse its bottom
        // margin. Preserve any float that affected that block's lines.
        auto previousBlock = previous;
        if (previousBlock.ensureFinal() && hasFloatFootprint(previousBlock.getNode()))
            return true;
        // A table can consume the following block's margin on the preceding
        // page. Starting a new layout here would add that margin a second time.
        for (auto *node = previous.getNode(); node && !node->isNodeName("DocFragment");
             node = node->getParentNode()) {
            if (node->getRendMethod() != erm_table)
                continue;
            if (first.top <= top)
                return true;
            // The last text of a table is in its last cell, but another cell
            // of the last row can end lower.
            lvRect table;
            node->getAbsRect(table);
            if (table.bottom > top)
                return true;
        }
        if (lastCharacterExtendsBelow(previous, top))
            return true;
    }
#ifdef KOBLAZE_TEXT_LENGTHS
    // A block without text just before `block`, such as a rule drawn by a
    // ::before pseudo element, has the same text count. The engine puts it
    // in the slice before, so the page must not show it.
    auto *document = engine_->getDocument();
    for (auto *node = block; node && !node->isNodeName("DocFragment");
         node = node->getParentNode()) {
        for (int i = node->getNodeIndex() - 1; i >= 0; --i) {
            auto *sibling = node->getParentNode()->getChildNode(i);
            if (!sibling->isElement() || sibling->getRendMethod() == erm_invisible) {
                if (document->koblazeTextLength(sibling) > 0)
                    return false;
                continue;
            }
            lvRect rect;
            sibling->getAbsRect(rect);
            if (rect.height() > 0 && rect.bottom > top)
                return true;
            // Nothing before a block with text can be on this page. Its box
            // can still reach here below its text, with a CSS height.
            if (document->koblazeTextLength(sibling) > 0)
                return false;
        }
    }
#endif
    return false;
}

void EngineDocument::cutSlice(bool searched)
{
    visiblePages_ = 0;
    sliceEnd_ = 0;
    sliceEndTop_ = -1;
    sliceCut_ = true;
    if (!engine_ || !slices())
        return;
    const int text = spineItemText();
    const int laidOutEnd = sliceForcedEnd_ > 0 ? sliceForcedEnd_ : sliceFirst_ + sliceReach();
    sliceEnd_ = qMin(laidOutEnd, text);
    // A forced end and the end of the spine item need no search.
    if (sliceForcedEnd_ > 0 || text <= laidOutEnd)
        return;
    const int laidOut = engine_->getPageCount();
    // The last page that starts a block, in the later half of the pages. The
    // slice ends there when that is past the place that it must show.
    const int half = qMax(1, laidOut / 2);
    // The layout stops on its last page, so what comes after that page cannot
    // move a heading from the page before it. Keep a full page between them.
    int page = laidOut > 3 ? laidOut - 2 : laidOut - 1;
    const auto cutAbove = [&](int target) {
        for (; page >= half; --page) {
            int before = 0;
            if (pageStartsBlock(page, &before) && before > sliceFirst_) {
                if (before <= target)
                    return false;
                // Before the look-ahead pages are hidden: pages() then ends here.
                sliceEndTop_ = pageTextTop(page);
#ifdef KOBLAZE_TEXT_LENGTHS
                // Text beyond the cut can change the height of the page beside a
                // tall float. Show that page after the next slice has laid it out.
                sliceLookAheadHidden_ = engine_->getDocument()->koblazeSliceHasFloats();
#endif
                visiblePages_ = page;
                sliceEnd_ = before;
                return true;
            }
            if (target >= 0 && textBefore(pageStart(page)) <= target)
                return false;
        }
        return false;
    };
    if (!searched && cutAbove(sliceTarget_))
        return;
#ifdef KOBLAZE_TEXT_LENGTHS
    // A regular rhythm of paragraphs can put every page break inside a
    // paragraph. Show the pages well before the short last page of the
    // layout. This is a limit on visible pages, never a new slice start.
    if (columns_ == 1 && laidOut >= 8 && sliceExtra_ < 12
        && !engine_->getDocument()->koblazeSliceHasFloats()
        && !engine_->getPageList()->hasNonLinearFlows()) {
        // In vertical text the length of a box comes from everything in it.
        // Stay further away from a box that has only a part of its content.
        const bool vertical =
                engine_->isVerticalText() || engine_->getPageList()->hasMixedWritingModes();
        int last = vertical ? laidOut / 2 : laidOut - 4;
        int before = textBefore(pageStart(last));
        // A page without text shares its count with the page after it.
        // The slice then ends one page earlier, where the count is its own.
        // The page counts of the slices are lost otherwise.
        while (last > 1 && textBefore(pageStart(last + 1)) == before)
            before = textBefore(pageStart(--last));
        if (before > qMax(sliceFirst_, sliceTarget_) && before < laidOutEnd
            && textBefore(pageStart(last + 1)) > before) {
            sliceCut_ = false;
            visiblePages_ = last;
            sliceEnd_ = before;
            sliceLookAheadHidden_ = true;
            return;
        }
    }
#endif
    // Without a page that starts a block the slice ends where the layout
    // ends, on a short page.
    sliceCut_ = !searched && cutAbove(-1);
}

EngineDocument::SliceRestart EngineDocument::sliceRestart(int below, int pages) const
{
    for (int page = below; page >= qMax(1, below - pages); --page) {
        int before = 0;
        if (pageStartsBlock(page, &before) && before > sliceFirst_)
            return { page, before, pageTextTop(page) };
    }
    return {};
}

void EngineDocument::leaveSlice(int page, int first)
{
    // Going back can lay out the slice before during the turn. Give a long
    // slice several starts, so that it lays out a part of the pages.
    QVector<SliceStart> starts;
    QVector<SliceRestart> places{ { page, first, -1 } };
    while (page > 2 * slicePages_) {
        const auto start = sliceRestart(page - slicePages_, slicePages_);
        if (!start.page)
            break;
        starts.prepend({ start.first, start.top });
        places.prepend(start);
        page = start.page;
    }
    starts.prepend({ sliceFirst_, sliceTop_ });
    sliceHistory_ += starts;
    slicePlacesFrom_ = sliceFirst_;
    slicePlaces_ = places;
}

bool EngineDocument::layoutSliceBefore(int shown, int *edge)
{
    // Lay out from the recorded start past the page `shown` of this slice, as
    // reading forward does. A layout that ends where this slice starts can
    // break the pages before it at other places.
    const auto start = sliceHistory_.takeLast();
    const auto first = pageStart(0);
    const int before = sliceFirst_;
    const int target = textBefore(pageStart(qMin(shown, pages() - 1)));
    const int reach = qMax(sliceFirst_, target);
    for (int extra = 0;; extra = sliceExtra_ + 1) {
        if (!layoutSlice(start.first, 0, extra, start.top, reach))
            return false;
        // Find the page by the text before it. The position of a page with
        // only line breaks can be on the page before in this layout.
        *edge = pageAtText(before);
        if (*edge < 0) {
            const ldomXPointerEx pointer(engine_->getDocument()->createXPointer(
                    Utf8ToUnicode(first.toUtf8().constData())));
            *edge = pointer.isNull() ? -1 : engine_->placedPage(pointer);
        }
        // Without a later page that starts a block, the slice can end before
        // the page that has to be in it. Look further ahead.
        const int visible = visiblePages_ > 0 ? visiblePages_ : pages();
        if (*edge < 0 || *edge + shown <= visible || sliceEnd_ >= spineItemText()
            || sliceExtra_ >= 12)
            return true;
    }
}

bool EngineDocument::keepsLayoutAtNewEnd()
{
    // One block can be longer than the slice, such as a table that holds a
    // whole chapter. A layout with a later end is then the layout that is
    // there, and the search for a page to end the slice at fails again.
    if (sliceForcedEnd_ > 0 || !sliceKeepsMargin_ || layoutInterrupted_ || !engine_
        || engine_->getDocument()->koblazeSliceEndChangesLayout(sliceFirst_ + sliceReach()))
        return false;
    applySlice();
    cutSlice(true);
    return true;
}

bool EngineDocument::extendSlice()
{
    // Extend immediately only when there are no safe pages to show.
    while (slices() && !sliceCut_ && !visiblePages_ && sliceExtra_ < 12) {
        ++sliceExtra_;
        if (keepsLayoutAtNewEnd())
            continue;
        cache_.clear();
        relayout();
        engine_->requestRender();
        if (!renderLayout())
            return false;
    }
    return true;
}

bool EngineDocument::layoutSlice(int first, int forcedEnd, int extra, int top, int target)
{
    EngineSlowdownScope slowdown(true, sliceInterrupt_);
    if (!engine_ || !slices())
        return false;
    QElapsedTimer timer;
    timer.start();
    sliceFirst_ = qMax(0, first);
    sliceForcedEnd_ = forcedEnd > sliceFirst_ ? forcedEnd : 0;
    sliceTop_ = sliceFirst_ > 0 ? top : -1;
    sliceTarget_ = target > sliceFirst_ ? target : -1;
    sliceKeepsMargin_ = true;
    OpeningCallback callback(engine_, {}, sliceInterrupt_);
    const auto layout = [&] {
        sliceExtra_ = extra;
        searchText_.reset();
        sourceIndex_.reset();
        cache_.clear();
        damage_.clear();
        relayout();
        engine_->requestRender();
        return renderLayout() && extendSlice();
    };
    if (!layout())
        return false;
#ifdef KOBLAZE_SLICE_START_MARGIN
    // After a block that avoids a page break after it, such as a heading
    // taller than a page at a large text size, the margin above the first
    // block is not discarded at the page break. The whole spine item keeps
    // it on the page before when it fits there, and moves it to this page
    // otherwise. The layout that cut the slice has this page as the whole
    // spine item has it: show the slice's first page the same way.
    if (sliceTop_ >= 0 && engine_->getDocument()->koblazeSliceHadStartMargin()
        && pageTextTop(0) != sliceTop_) {
        sliceKeepsMargin_ = false;
        if (!layout())
            return false;
        if (pageTextTop(0) != sliceTop_) {
            sliceKeepsMargin_ = true;
            if (!layout())
                return false;
        }
    }
#endif
    observeLayout();
    engineSlowdownPause();
    windowLoadMs_ = timer.elapsed();
    return true;
}

bool EngineDocument::advanceSlice(int target, int shown)
{
    // A page inside a paragraph cannot start an independent layout.
    // Grow from the same origin so that line and page breaks stay put.
    if (!sliceCut_ && visiblePages_) {
        // Blaze lays out whole paragraphs. Two successive limits can land
        // in the same one, leaving the same pages visible.
        const int previous = visiblePages_;
        const int end = sliceEnd_;
        // Start at the last visible page that starts a block, and go on past
        // the pages that were visible. A page that stays on the screen has to
        // be in the next slice too.
        const int below = shown >= 0 ? qMin(shown, visiblePages_ - 1) : visiblePages_ - 1;
        const auto start = sliceRestart(below, 4 * slicePages_);
        if (start.page) {
            sliceMoved_ = start.page;
            leaveSlice(start.page, start.first);
            return layoutSlice(start.first, 0, 0, start.top,
                               qMax(target, end + qMax(0, end - start.first) / 2));
        }
        sliceMoved_ = 0;
        sliceTarget_ = qMax(sliceTarget_, target);
        do {
            ++sliceExtra_;
            if (keepsLayoutAtNewEnd()) {
                if (!extendSlice())
                    return false;
                observeLayout();
            } else if (!layoutSlice(sliceFirst_, 0, sliceExtra_, sliceTop_, sliceTarget_))
                return false;
        } while (!sliceCut_ && visiblePages_ > 0 && visiblePages_ <= previous);
        return true;
    }
    // A slice with a forced end shows all its pages.
    sliceMoved_ = visiblePages_ > 0 ? visiblePages_ : pages();
    leaveSlice(sliceMoved_, sliceEnd_);
    return layoutSlice(sliceEnd_, 0, 0, sliceEndTop_, target);
}

bool EngineDocument::enterNextSlice(const std::function<bool()> &current)
{
    const bool grow = slices() && !sliceCut_ && visiblePages_ > 0;
    if (grow ? page() + 2 < visiblePages_ : !pastSliceEnd())
        return false;
    // After a turn back, the page before is due and not the one after.
    if (current && lastTurn_ < 0 && page() < visiblePages_)
        return false;
    return replaceSlice(current, [this] { return advanceSlice(-1, page()); });
}

bool EngineDocument::enterPreviousSlice(const std::function<bool()> &current)
{
    // The reader goes back and is at the start of the slice. Lay out the
    // slice before it now, up to and with the page on screen, so that the
    // turn does not wait for it.
    if (!slices() || lastTurn_ >= 0 || page() > 1 || sliceFirst_ <= 0 || sliceHistory_.isEmpty())
        return false;
    return replaceSlice(current, [this] {
        int edge = -1;
        const bool done = layoutSliceBefore(page() + 1, &edge) && edge >= 0;
        sliceMoved_ = -edge;
        return done;
    });
}

bool EngineDocument::replaceSlice(const std::function<bool()> &current,
                                  const std::function<bool()> &layout)
{
    const int shown = page();
    const auto shownPlace = roughPlace();
    const bool placed = placedAt(shownPlace);
    // The reader stays on this page, so the last turn is still the last one.
    const QScopedValueRollback<int> turned(lastTurn_);
    // The pages are the same in both slices, so the page on screen moves by
    // the pages between the two starts. When the new slice does not have it
    // among its pages, find it by its place.
    const QString place = pageStart(shown);
    const auto show = [&] {
        const int moved = shown - sliceMoved_;
        const int visible = visiblePages_ > 0 ? visiblePages_ : pages();
        if (!(moved >= 0 && (moved < visible || moved + 1 < pages()) ? go(moved) : goTo(place)))
            return false;
        if (placed)
            setPlace(roughPlace());
        return true;
    };
#if defined(KOBLAZE_SAVED_LAYOUT) && defined(KOBLAZE_CANCEL_CHECK)
    // The reader still has pages of this slice to turn to. When other work
    // waits, the layout of the next slice stops and this slice comes back.
    const int first = sliceFirst_, end = sliceEnd_, visible = visiblePages_,
              forced = sliceForcedEnd_, extra = sliceExtra_, top = sliceTop_, endTop = sliceEndTop_,
              target = sliceTarget_;
    const bool cut = sliceCut_, lookAheadHidden = sliceLookAheadHidden_,
               keepsMargin = sliceKeepsMargin_;
    const auto history = sliceHistory_;
    const qint64 loadMs = windowLoadMs_;
    // What is known about the pages of this slice comes back with it: the
    // turn that stopped the layout need not draw them again.
    decltype(cache_) images;
    decltype(damage_) damage;
    decltype(sourceIndex_) sourceIndex;
    decltype(searchText_) searchText;
    if (current && engine_->koblazeSaveLayout()) {
        images = cache_;
        damage = damage_;
        sourceIndex = sourceIndex_;
        searchText = searchText_;
        bool done = false;
        {
            const StopCheck check(current);
            sliceInterrupt_ = [&current] {
                return stopRequested(const_cast<void *>(static_cast<const void *>(&current)));
            };
            replacingSlice_ = true;
            // Finding the page by its place can take another layout.
            done = layout() && show();
            replacingSlice_ = false;
            sliceInterrupt_ = nullptr;
        }
        if (done) {
            engine_->getDocument()->koblazeDropSavedLayout();
            observeLayout();
            return true;
        }
    } else {
        if (layout() && show())
            return true;
        // resumeLayout() goes on with a layout that was stopped.
        if (layoutInterrupted_)
            return false;
    }
    sliceFirst_ = first;
    sliceEnd_ = end;
    sliceForcedEnd_ = forced;
    sliceExtra_ = extra;
    sliceTarget_ = target;
    sliceTop_ = top;
    sliceEndTop_ = endTop;
    sliceKeepsMargin_ = keepsMargin;
    sliceCut_ = cut;
    sliceHistory_ = history;
    slicePlaces_.clear();
    windowLoadMs_ = loadMs;
    if (engine_->koblazeRestoreLayout()) {
        engine_->groupColumns(hideNonlinearFragments_, chapterStartsSpread_);
        visiblePages_ = visible;
        sliceLookAheadHidden_ = lookAheadHidden;
        cache_ = images;
        damage_ = damage;
        sourceIndex_ = sourceIndex;
        searchText_ = searchText;
        layoutInterrupted_ = false;
        go(shown);
    } else {
        // The layout could not come back: lay out the slice again. This
        // does not stop.
        if (!layoutSlice(first, forced, extra, top, target))
            return false;
        go(qBound(0, shown, qMax(0, pages() - 1)));
    }
    if (placed)
        setPlace(shownPlace);
    return false;
#else
    Q_UNUSED(current);
    return layout() && show();
#endif
}

void EngineDocument::prepareAhead(const std::function<bool()> &current)
{
    if (!enterNextSlice(current) && (!current || current()))
        enterPreviousSlice(current);
    if (!current || current()) {
        if (page() == 0 && windowFirst_ > 0 && (!slices() || sliceFirst_ == 0))
            preparePreviousItem(current);
        else
            prepareNextItem(current);
    }
}

bool EngineDocument::showSliceOf(const QString &position)
{
    if (!slices())
        return true;
    const int before = textBefore(position);
    if (before < 0)
        return true;
    movePlaceToSlice();
    const auto pointer = [&](const QString &place) {
        return ldomXPointerEx(
                engine_->getDocument()->createXPointer(Utf8ToUnicode(place.toUtf8().constData())));
    };
    // The page of the position, or -1. Pages after the end of the slice can
    // be incomplete, so a position there belongs to the next slice.
    const auto placed = [&] {
        const auto target = pointer(position);
        return target.isNull() ? -1 : engine_->placedPage(target);
    };
    const auto shown = [&] { return visiblePages_ > 0 ? visiblePages_ : pages(); };
    // The text before a slice has no layout in it, and neither has an empty
    // element there. Both can seem to be on the first page.
    const auto startsEarlier = [&] {
        const int page = placed();
        if (sliceFirst_ == 0 || page > 0)
            return false;
        const auto start = pointer(pageStart(0)), target = pointer(position);
        if (page < 0 || start.isNull())
            return true;
        if (start.compare(target) <= 0)
            return false;
        // The page starts at the text of its first block. A position on that
        // block itself, such as the id of a heading, is on the same page.
        auto *block = start.getNode();
        while (block && (block->isText() || block->getRendMethod() != erm_final))
            block = block->getParentNode();
        return block != target.getNode();
    };
    if (before >= sliceFirst_ && before < sliceEnd_ && placed() >= 0 && placed() < shown()
        && !startsEarlier())
        return true;
    if (!showSliceAt(before))
        return false;
    // A block belongs to the slice in which it starts. A position late in
    // a block that started earlier is in the slice before. A place without
    // text just before this slice, such as a rule, can be there or here. Only
    // the layout of the slice before tells.
    if (startsEarlier() && !sliceHistory_.isEmpty()) {
        const auto previous = sliceHistory_.takeLast();
        if (!layoutSlice(previous.first, 0, 0, previous.top, before))
            return false;
    }
    const int page = placed();
    if ((page < 0 || page >= shown()) && sliceEnd_ < spineItemText())
        return showSliceAt(sliceEnd_);
    return true;
}

bool EngineDocument::showSliceAt(int before)
{
    // Only slices that start where reading forward from the start of the
    // spine item starts them give the pages of the whole book. Start from
    // the nearest such slice before the position: a recorded one, the one
    // on screen or the first, and lay out the slices after it in order.
    // On the extra pages after the end of the slice, the position belongs
    // to the next slice, so that its page is a whole page.
    auto starts = sliceHistory_;
    starts.append({ sliceFirst_, sliceTop_ });
    while (!starts.isEmpty() && starts.last().first > before)
        starts.removeLast();
    const auto start = starts.isEmpty() ? SliceStart{} : starts.takeLast();
    sliceHistory_ = starts;
    if (start.first != sliceFirst_ && !layoutSlice(start.first, 0, 0, start.top, before))
        return false;
    while (before >= sliceEnd_ && sliceEnd_ < spineItemText()) {
        // The slice after this one reaches the place in one layout.
        // A page that was placed in this slice, such as the saved one when
        // the book opens, can be in the next one.
        RoughPlace placed;
        placed.item = windowFirst_;
        placed.first = sliceFirst_;
        placed.page = source_->pageEstimate.lastPage;
        if (!advanceSlice(before))
            return false;
        if (placed.page >= sliceMoved_)
            movePlace(placed, placed.page - sliceMoved_);
    }
    return true;
}

bool EngineDocument::showSliceFrom(const SliceStart &start, int before)
{
    // showSliceAt() forgets the starts after the place that it shows. From an
    // early place it would lay out all text up to `before` in one slice.
    if (start.first >= 0 && start.first <= before && start.first != sliceFirst_
        && start.first != sliceEnd_) {
        sliceHistory_.append({ sliceFirst_, sliceTop_ });
        while (!sliceHistory_.isEmpty() && sliceHistory_.last().first >= start.first)
            sliceHistory_.removeLast();
        if (!layoutSlice(start.first, 0, 0, start.top, before))
            return false;
    }
    return showSliceAt(before);
}

double EngineDocument::textFraction(int item, const QString &position, bool previous,
                                    const std::function<bool()> &current) const
{
    const QString key = previous ? QStringLiteral("previous:") + position : position;
    const auto known = source_->textFractions.constFind(key);
    if (known != source_->textFractions.cend())
        return known.value();
    // The contents of a spine item without a layout point to its start, a
    // path without elements. That place needs no read of its XHTML.
    if (!previous && pathInSpineItem(position).section('.', 0, 0).isEmpty()) {
        source_->textFractions.insert(key, 0);
        source_->textWordPrefixes.insert(position, 0);
        return 0;
    }
    if (source_->textFractions.size() > 4096) {
        source_->textFractions.clear();
        source_->textWordPrefixes.clear();
    }
    qint64 words = -1;
    const double fraction = readTextFraction(item, position, previous, current, &words);
    if (current && !current())
        return -1;
    if (!previous && words >= 0)
        source_->textWordPrefixes.insert(position, words);
    source_->textFractions.insert(key, fraction);
    return fraction;
}

QByteArray EngineDocument::textFractionXhtml(int item, const std::function<bool()> &current) const
{
    const auto href = spineItems().value(item);
    if (href.isEmpty())
        return {};
    auto stream = source_->container->OpenStream(Utf8ToUnicode(href.toUtf8().constData()).c_str(),
                                                 LVOM_READ);
    if (stream.isNull())
        return {};
    QByteArray xhtml(int(stream->GetSize()), Qt::Uninitialized);
    int offset = 0;
    while (offset < xhtml.size()) {
        if (current && !current())
            return {};
        lvsize_t read = 0;
        if (stream->Read(xhtml.data() + offset, qMin(pageEstimatePart, int(xhtml.size()) - offset),
                         &read)
            != LVERR_OK)
            return {};
        if (!read)
            break;
        offset += int(read);
    }
    xhtml.resize(offset);
    return xhtml;
}

int EngineDocument::cacheChapterTextFractions(int item, int first, int count,
                                              const std::function<const QString &(int)> &positionAt,
                                              const std::function<bool()> &current,
                                              const QVector<int> &exact) const
{
    bool stopped = false;
    std::function<bool()> active;
    if (current) {
        active = [&] {
            stopped = stopped || !current();
            return !stopped;
        };
    }
    // Keep the pending paths bounded on books with long TOCs.
    constexpr int maxPlaces = 256;
    int end = first + 1;
    while (end < count && end - first < maxPlaces && spineItemIndex(positionAt(end)) == item)
        ++end;
    if (end == first + 1) {
        textFraction(item, positionAt(first), false, active);
        return stopped ? first : end;
    }
    QStringList keys;
    QVector<PageEstimatePosition> paths;
    QStringList starts;
    int firstFilePosition = first;
    int startsBeforeFile = 0;
    QSet<QString> seen;
    for (int i = first; i < end; ++i) {
        if (!exact.isEmpty() && exact.at(i) >= 0)
            continue;
        const auto &position = positionAt(i);
        if (seen.contains(position))
            continue;
        seen.insert(position);
        if (source_->textFractions.contains(position))
            continue;
        const auto path = pathInSpineItem(position);
        if (path.section('.', 0, 0).isEmpty()) {
            // A bare fragment needs no XHTML.
            starts.append(position);
            continue;
        }
        if (keys.isEmpty()) {
            firstFilePosition = i;
            startsBeforeFile = starts.size();
        }
        keys.append(position);
        paths.append({ path, false });
    }
    const auto makeRoom = [&](int additional) {
        if (source_->textFractions.size() + additional <= 4096)
            return;
        // Keep cache hits in this group. They were omitted from the XML walk.
        const auto keepGroup = [&](auto &cache) {
            for (auto it = cache.begin(); it != cache.end();) {
                if (seen.contains(it.key()))
                    ++it;
                else
                    it = cache.erase(it);
            }
        };
        keepGroup(source_->textFractions);
        keepGroup(source_->textWordPrefixes);
    };
    QVector<PageEstimateFraction> values;
    if (!paths.isEmpty()) {
        const auto xhtml = textFractionXhtml(item, active);
        if (active && !active())
            return first;
        if (xhtml.isNull()) {
            // Bare fragments before the failed read were resolved without I/O.
            // Leave subsequent positions available to reopen the file.
            end = firstFilePosition + 1;
            keys = keys.mid(0, 1);
            starts = starts.mid(0, startsBeforeFile);
            values.append(PageEstimateFraction{});
        } else {
            values = pageEstimateTextFractions(xhtml, paths, active);
        }
    }
    if (active && !active())
        return first;
    makeRoom(keys.size() + starts.size());
    for (const auto &position : starts) {
        source_->textFractions.insert(position, 0);
        source_->textWordPrefixes.insert(position, 0);
    }
    for (int i = 0; i < keys.size(); ++i) {
        source_->textFractions.insert(keys[i], values[i].fraction);
        if (values[i].wordsBefore >= 0)
            source_->textWordPrefixes.insert(keys[i], values[i].wordsBefore);
    }
    return end;
}

double EngineDocument::readTextFraction(int item, const QString &position, bool previous,
                                        const std::function<bool()> &current,
                                        qint64 *wordsBefore) const
{
    const auto xhtml = textFractionXhtml(item, current);
    if (xhtml.isNull() || (current && !current()))
        return -1;
    return pageEstimateTextFraction(xhtml, pathInSpineItem(position), previous, wordsBefore,
                                    current);
}

QVector<int> EngineDocument::bookPages(const QStringList &positions,
                                       const std::function<bool()> &current,
                                       bool rangeEndpoints) const
{
    if (!engine_)
        return QVector<int>(positions.size(), -1);
    if (windowFirst_ < 0) {
        auto pages = pagesOf(positions, rangeEndpoints, nullptr, current);
        for (int &page : pages)
            if (page >= 0)
                ++page;
        return pages;
    }
    if (columns_ == 2 && fullDocumentReady()) {
        auto exact = full_->bookPages(positions, current, rangeEndpoints);
        if (!exact.contains(-1))
            return exact;
        // Publisher CSS can hide a chapter passage in the whole document.
        return chapterBookPages(positions, current, rangeEndpoints, std::move(exact));
    }
    return chapterBookPages(positions, current, rangeEndpoints);
}

QVector<int> EngineDocument::wholeBookPages(const QStringList &positions,
                                            const std::function<bool()> &current,
                                            bool rangeEndpoints) const
{
    if (windowFirst_ < 0)
        return bookPages(positions, current, rangeEndpoints);
    if (fullDocumentReady())
        return full_->bookPages(positions, current, rangeEndpoints);
    return {};
}

QVector<int> EngineDocument::countedSpineBoundaryPages(const QString &first,
                                                       const QString &after) const
{
    // Two spine items can share a spread, so per-item counts do not identify
    // the exact page of both sides of a boundary in two-column reading.
    if (windowFirst_ < 0 || columns_ != 1 || !source_)
        return {};
    const auto &map = pageMap();
    if (!map.counted())
        return {};
    const auto boundary = [&map](const QString &position, bool end) {
        bool atStart = false;
        const int item = spineItemIndex(position, &atStart);
        if (!atStart || item < 0 || item >= map.items())
            return -1;
        const int before = qRound(map.pagesBefore(item));
        if (end)
            return before > 0 ? before : -1;
        return map.itemPages(item) > 0 ? before + 1 : -1;
    };
    return { boundary(first, false), boundary(after, true) };
}

int EngineDocument::wholeBookPageCount() const
{
    if (windowFirst_ < 0)
        return pages();
    return fullDocumentReady() ? full_->pages() : 0;
}

void EngineDocument::prepareWholeBookText(const QString &first, const QString &after,
                                          const std::function<bool()> &current)
{
    // The whole book can reuse the publisher's source positions. It still
    // counts its own words because chapter mode can give different totals.
    if (windowFirst_ < 0 || !fullDocumentReady())
        return;
    full_->mainTextHints();
    full_->mainWordRange(first, after, current);
}

QVector<ChapterLink> EngineDocument::wholeBookChapters() const
{
    if (windowFirst_ < 0)
        return chapters();
    return fullDocumentReady() ? full_->chapters() : QVector<ChapterLink>{};
}

void EngineDocument::rememberWholeBookTicks(const QVector<double> &ticks, const QString &range)
{
    if (!source_)
        return;
    auto &estimate = source_->pageEstimate;
    estimate.ticks = ticks;
    estimate.ticksKey = ticksKey();
    estimate.ticksRange = range;
}

bool EngineDocument::savedWholeBookTicks(const QString &range, QVector<double> *ticks) const
{
    if (!source_)
        return false;
    const auto &estimate = source_->pageEstimate;
    if (estimate.ticksRange != range || estimate.ticksKey != ticksKey())
        return false;
    *ticks = estimate.ticks;
    return true;
}

QString EngineDocument::ticksKey() const
{
    return estimateKey(settingsState(), slicePages_ > 0 ? slicePages_ : chapterSlicePages());
}

QVector<int> EngineDocument::chapterBookPages(const QStringList &positions,
                                              const std::function<bool()> &current,
                                              bool rangeEndpoints, QVector<int> result) const
{
    if (result.isEmpty())
        result.fill(-1, positions.size());
    if (spineItemCount_ <= 0 || !source_ || pages() <= 0)
        return result;
    auto &map = pageMap();
    const bool known = map.complete() && map.total() > 0;
    // Contents and the Stats graph already have pages and DOM positions for this
    // layout. Resolving their paths again can evict the entire bookmark index.
    // Only the local pages are reusable. The book estimate can change between turns.
    const ChapterIndex *chapters = nullptr;
    if (known && !rangeEndpoints) {
        for (const auto *index : { &contentsIndex_, &graphIndex_ }) {
            if (index->positions && index->links.size() == positions.size()
                && index->layout == layoutSignature()
                && std::equal(positions.cbegin(), positions.cend(), index->links.cbegin(),
                              [](const QString &position, const ChapterLink &link) {
                                  return position == link.position;
                              })) {
                chapters = index;
                break;
            }
        }
    }
    const int last = qMax(1, qRound(map.total()));
    const auto items = spineLocationNames();
    // The pages of the spine items of the window, for a unit of several.
    QVector<int> itemStarts;
    if (!slices()) {
        QStringList starts;
        for (int item = windowFirst_; item <= windowLast_ + 1; ++item) {
            Location start;
            start.href = items.value(item);
            starts.append(item <= windowLast_ ? positionOf(start) : QString());
        }
        itemStarts = pagesOf(starts);
        if (itemStarts.size() == starts.size())
            itemStarts.last() = pages();
    }
    int prefetchedEnd = 0;
    for (int i = 0; i < positions.size(); ++i) {
        if (current && !current())
            return {};
        if (result[i] >= 0)
            continue;
        QString position = positions[i];
        int item = spineItemIndex(position);
        if (item < 0 || item >= spineItemCount_)
            continue;
        if (!known) {
            result[i] = 0;
            continue;
        }
        bool exclusive = rangeEndpoints && i % 2 == 1;
        if (exclusive && item >= windowFirst_ && item <= windowLast_) {
            ldomXPointerEx pointer(engine_->getDocument()->createXPointer(
                    Utf8ToUnicode(position.toUtf8().constData())));
            if (!pointer.isNull() && pointer.prevVisibleChar(false)) {
                position = QString::fromUtf8(UnicodeToUtf8(pointer.toString()).c_str());
                item = spineItemIndex(position);
                exclusive = false;
            }
        }
        // Text with a layout counts as roughPages() does: the pages before
        // its part, then the pages of the layout.
        double pages = -1;
        if (item >= windowFirst_ && item <= windowLast_) {
            const int page =
                    chapters ? chapters->links[i].page : pagesOf({ position }).value(0, -1);
            if (slices()) {
                const int before =
                        chapters ? textBefore(chapters->positions->at(i)) : textBefore(position);
                const int characters = qMax(1, spineItemText());
                if (exclusive && before == 0 && item > 0)
                    pages = qRound(map.pagesBefore(item)) - 1;
                else if (page >= 0 && before >= sliceFirst_ && before < sliceEnd_)
                    pages = qRound(map.pagesBefore(item)
                                   + map.pagesBefore(item, sliceFirst_, characters))
                            + page;
                else if (before >= 0)
                    // Outside the slice the spine item has its text but no
                    // layout. Its characters place the text without a read
                    // of the XHTML, in the unit of the page map.
                    pages = std::floor(map.pagesBefore(item)
                                       + map.pagesBefore(item, before, characters));
            } else if (page >= 0 && itemStarts.size() > item - windowFirst_ + 1) {
                const int start = qMax(0, itemStarts[item - windowFirst_]);
                pages = qRound(map.pagesBefore(item)) + qMax(0, page - start);
            }
        }
        // Other text counts from its XHTML.
        if (pages < 0) {
            if (i >= prefetchedEnd && (item < windowFirst_ || item > windowLast_)
                && !source_->textFractions.contains(position)) {
                prefetchedEnd = cacheChapterTextFractions(
                        item, i, positions.size(),
                        [&](int n) -> const QString & { return positions.at(n); }, current, result);
                if (prefetchedEnd == i)
                    return {};
            }
            double fraction = qMax(0.0, textFraction(item, position, false, current));
            if (exclusive && fraction == 0 && item > 0) {
                // The first character of a chapter excludes that whole chapter.
                pages = qRound(map.pagesBefore(item)) - 1;
            } else {
                if (exclusive)
                    fraction = qMax(0.0, textFraction(item, position, true, current));
                exclusive = false;
                pages = std::floor(map.pagesBefore(item)
                                   + map.pagesBefore(item, qRound(fraction * 1000000), 1000000));
            }
        } else {
            exclusive = false;
        }
        if (map.keeping() && !exclusive) {
            // As in roughPages(): the page stays in the pages of its spine
            // item.
            const int first = qRound(map.pagesBefore(item));
            pages = qBound(
                    double(first), pages,
                    double(qMax(first, qRound(map.pagesBefore(item) + map.itemPages(item)) - 1)));
        }
        result[i] = qBound(1, int(pages) + 1, last);
    }
    return result;
}

bool EngineDocument::goToFraction(double fraction)
{
    fraction = qBound(0.0, fraction, 1.0);
    if (!engine_)
        return false;
    if (windowFirst_ < 0)
        return pages() > 0 && go(qBound(0, int(fraction * pages()), pages() - 1));
    if (spineItemCount_ <= 0 || !source_)
        return false;
    // The spine item at the fraction, and the part of it, by the estimated
    // pages, or by the bytes before the book is measured.
    auto &map = pageMap();
    const auto &bytes = spineBytes();
    const bool measured = map.total() > 0;
    const auto size = [&](int item) {
        return measured ? map.itemPages(item) : double(bytes.value(item));
    };
    double total = 0;
    for (int item = 0; item < spineItemCount_; ++item)
        total += size(item);
    double target = fraction * total;
    int item = 0;
    while (item + 1 < spineItemCount_ && target >= size(item)) {
        target -= size(item);
        ++item;
    }
    double inItem = size(item) > 0 ? qBound(0.0, target / size(item), 1.0) : 0;
    if (measured) {
        // The pages of a spine item are not spread evenly over its text.
        double low = 0, high = 1;
        for (int step = 0; step < 20; ++step) {
            const double middle = (low + high) / 2;
            (map.pagesBefore(item, qRound(middle * 1000000), 1000000) < target ? low : high) =
                    middle;
        }
        inItem = low;
    }
    if (item < windowFirst_ || item > windowLast_) {
        const auto unit = slicePages_ > 0
                ? unitFrom(item)
                : qMakePair(qMax(0, item - 1), qMin(spineItemCount_ - 1, item + 1));
        if (!showSpineItems(unit.first, unit.second))
            return false;
    }
    if (slices()) {
        const int character = int(inItem * spineItemText());
        if (!showSliceAt(character))
            return false;
        // The last page of the slice that starts at or before the character.
        const int shown = visiblePages_ > 0 ? visiblePages_ : pages();
        int page = 0, end = shown;
        while (page + 1 < end) {
            const int middle = page + (end - page) / 2;
            const int before = textBefore(pageStart(middle));
            if (before < 0 || before > character)
                end = middle;
            else
                page = middle;
        }
        return go(page);
    }
    Location start, next;
    start.href = spineLocationNames().value(item);
    next.href = spineLocationNames().value(item + 1);
    const auto bounds =
            pagesOf({ positionOf(start), item < windowLast_ ? positionOf(next) : QString() });
    const int first = qMax(0, bounds.value(0, 0));
    const int end = bounds.value(1, -1) > first ? bounds[1] : pages();
    return go(qBound(0, first + int(inItem * (end - first)), qMax(0, pages() - 1)));
}

void EngineDocument::estimateChapterPages(const QVector<ChapterLink> &links,
                                          ChapterSelection &result) const
{
    // A chapter can start or end in text that has no layout. Its pages
    // then come from the estimate, as the page numbers of the book do.
    // Until the estimate has a total, the pages of the layout stay.
    if (windowFirst_ < 0 || result.current < 0)
        return;
    QStringList positions{ anchor_, links[result.current].position };
    if (result.next >= 0)
        positions.append(links[result.next].position);
    // Chapter progress counts the spreads of the chapter on screen, even
    // when a prepared whole book pairs those columns differently.
    const auto pages = chapterBookPages(positions);
    if (pages.size() != positions.size() || pages[0] <= 0 || pages[1] <= 0)
        return;
    const int first = qMin(pages[0], pages[1]);
    int last = qRound(pageMap().total());
    if (result.next >= 0) {
        const auto &next = links[result.next];
        const bool shared = next.page >= 0 && chapterEndPage(links, result.next) > next.page;
        last = pages[2] > 0 ? pages[2] - (shared ? 0 : 1) : pages[0];
    }
    last = qMax(first, last);
    result.pages = last - first + 1;
    result.page = qBound(1, pages[0] - first + 1, result.pages);
}
} // namespace kobalt
