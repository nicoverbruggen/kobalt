#include "page_estimate.h"
#include <QJsonArray>
#include <QSet>
#include <algorithm>
#include <climits>
#include <cmath>

namespace kobalt {
namespace {
// The text of a line takes this much more room than the advance table says:
// book faces are wider than the table, and a line is not filled to its end.
constexpr double textRoom = 1.15 / 0.97;

// The lines of evidence that the reference weights count as. A weight of
// lines is drawn towards its reference as if 1000 lines of the open book
// confirmed it. The weights of block counts and of pages need fewer.
const double referenceStrength[PageEstimateFeatures::Count] = { 1000, 1000, 1000, 30, 1000,
                                                                30,   30,   30,   5,  50 };
} // namespace

double PageEstimateLayout::linesPerPage() const
{
    return valid() ? qMax(1.0, std::floor(height / lineHeight)) : 1;
}

bool PageEstimateLayout::operator==(const PageEstimateLayout &other) const
{
    return fontSize == other.fontSize && lineHeight == other.lineHeight && width == other.width
            && height == other.height && indent == other.indent;
}

PageEstimateFeatures &PageEstimateFeatures::operator+=(const PageEstimateFeatures &other)
{
    for (int i = 0; i < Count; ++i)
        value[i] += other.value[i];
    return *this;
}

PageEstimateFeatures pageEstimateFeatures(const PageEstimateItem &item,
                                          const PageEstimateLayout &layout, int first, int last)
{
    PageEstimateFeatures features;
    if (!layout.valid())
        return features;
    using F = PageEstimateFeatures;
    auto &value = features.value;
    const double page = layout.linesPerPage();
    const int end = last < 0 ? item.blocks.size() : qMin(last, int(item.blocks.size()));
    for (int i = qMax(0, first); i < end; ++i) {
        const auto &block = item.blocks[i];
        value[F::Quotes] += block.quotes;
        value[F::ListItems] += block.listItems;
        value[F::Rows] += block.rows;
        switch (block.kind) {
        case PageEstimateBlock::Image:
            value[F::Images] += page;
            continue;
        case PageEstimateBlock::Rule:
            value[F::ProseLines] += 1;
            continue;
        default:
            break;
        }
        const double available =
                qMax(layout.fontSize * 4, layout.width - block.depth * 2 * layout.fontSize);
        double text = block.width * textRoom * layout.fontSize;
        if (block.kind != PageEstimateBlock::Line)
            text += layout.indent;
        const double lines = qMax(1.0, std::ceil(text / available)) * block.scale;
        switch (block.kind) {
        case PageEstimateBlock::Text:
            value[F::ProseLines] += lines;
            value[F::Paragraphs] += 1;
            break;
        case PageEstimateBlock::Line:
            value[F::VerseLines] += lines;
            break;
        case PageEstimateBlock::Cell:
            value[F::CellLines] += lines;
            break;
        case PageEstimateBlock::Heading:
            value[F::HeadingLines] += lines;
            break;
        default:
            break;
        }
    }
    return features;
}

double PageEstimateModel::lines(const PageEstimateFeatures &features) const
{
    double sum = 0;
    for (int i = 0; i < PageEstimateFeatures::Count; ++i)
        sum += weight[i] * features.value[i];
    return sum;
}

PageEstimateModel PageEstimateModel::reference()
{
    // Fitted with the survey in tests/unit/publication/page_estimate.cpp (--fit) on
    // 22 Standard Ebooks. In order: lines of prose, verse, table cells and
    // headings, then for each paragraph, quotation, list item and table row,
    // and in pages for each image and each start on a new page.
    PageEstimateModel model;
    const double weights[PageEstimateFeatures::Count] = { 1.035, 1.061, 0.644, 4.966, -0.227,
                                                          3.937, 0.821, 2.572, 0.423, 0.425 };
    for (int i = 0; i < PageEstimateFeatures::Count; ++i)
        model.weight[i] = weights[i];
    return model;
}

const double *PageEstimateModel::strength()
{
    return referenceStrength;
}

void PageEstimateFit::add(const PageEstimateFeatures &features, double lines)
{
    const double weight = 1 / qMax(1.0, lines);
    for (int i = 0; i < PageEstimateFeatures::Count; ++i) {
        b_[i] += weight * features.value[i] * lines;
        for (int j = 0; j < PageEstimateFeatures::Count; ++j)
            a_[i][j] += weight * features.value[i] * features.value[j];
    }
    ++count_;
}

PageEstimateModel PageEstimateFit::solve(const PageEstimateModel &prior,
                                         const double *strength) const
{
    if (!count_)
        return prior;
    constexpr int n = PageEstimateFeatures::Count;
    double m[n][n + 1];
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j)
            m[i][j] = a_[i][j];
        m[i][i] += strength[i];
        m[i][n] = b_[i] + strength[i] * prior.weight[i];
    }
    // Gaussian elimination with partial pivoting. The prior keeps the
    // matrix positive definite.
    for (int i = 0; i < n; ++i) {
        int pivot = i;
        for (int r = i + 1; r < n; ++r) {
            if (std::fabs(m[r][i]) > std::fabs(m[pivot][i]))
                pivot = r;
        }
        if (pivot != i) {
            for (int c = 0; c <= n; ++c)
                std::swap(m[i][c], m[pivot][c]);
        }
        if (std::fabs(m[i][i]) < 1e-12)
            return prior;
        for (int r = 0; r < n; ++r) {
            if (r == i)
                continue;
            const double factor = m[r][i] / m[i][i];
            for (int c = i; c <= n; ++c)
                m[r][c] -= factor * m[i][c];
        }
    }
    PageEstimateModel model;
    for (int i = 0; i < n; ++i)
        model.weight[i] = m[i][n] / m[i][i];
    return model;
}

void PageMap::reset(const QVector<qint64> &bytes)
{
    items_ = QVector<Item>(bytes.size());
    for (int i = 0; i < bytes.size(); ++i)
        items_[i].bytes = qMax<qint64>(0, bytes[i]);
    observed_.clear();
    restoredPages_.clear();
    wholeSpreads_ = 0;
    measuredCount_ = 0;
    model_ = prior_;
    kept_ = false;
    update();
}

int PageMap::nextUnmeasured(int first) const
{
    if (first >= 0 && first < items_.size() && !items_[first].measured)
        return first;
    for (int i = 0; i < items_.size(); ++i) {
        if (!items_[i].measured)
            return i;
    }
    return -1;
}

qint64 PageMap::itemWords(int item) const
{
    return item >= 0 && item < items_.size() && items_[item].measured
                    && items_[item].measurement.parsed
            ? items_[item].measurement.words
            : -1;
}

bool PageMap::complete() const
{
    // A compatible saved estimate already covers every item. The new
    // measurements still supply word counts and observations.
    return complete_ || keeping();
}

void PageMap::setMeasured(int item, const PageEstimateItem &measurement)
{
    if (item < 0 || item >= items_.size())
        return;
    auto &entry = items_[item];
    measuredCount_ += !entry.measured;
    entry.measurement = measurement;
    entry.measured = true;
    entry.features = pageEstimateFeatures(measurement, layout_);
    // Observations of the item before its measurement have no counts yet.
    const auto key = qint64(item) << 32;
    for (auto it = observed_.lowerBound(key); it != observed_.end() && it.key() >> 32 == item; ++it)
        it->ready = false;
    refit();
}

void PageMap::takeMeasurements(const PageMap &other)
{
    if (other.items_.size() != items_.size())
        return;
    bool changed = false;
    for (int i = 0; i < items_.size(); ++i) {
        const auto &from = other.items_[i];
        auto &item = items_[i];
        if (!from.measured || item.measured)
            continue;
        item.measurement = from.measurement;
        item.measured = true;
        item.features = pageEstimateFeatures(item.measurement, layout_);
        ++measuredCount_;
        // Observations of the item before its measurement have no counts yet.
        const auto key = qint64(i) << 32;
        for (auto it = observed_.lowerBound(key); it != observed_.end() && it.key() >> 32 == i;
             ++it)
            it->ready = false;
        changed = true;
    }
    if (changed)
        refit();
}

bool PageMap::setLayout(const PageEstimateLayout &layout, int sliceCharacters)
{
    sliceCharacters = qMax(0, sliceCharacters);
    if (layout == layout_ && sliceCharacters == sliceCharacters_)
        return false;
    layout_ = layout;
    sliceCharacters_ = sliceCharacters;
    observed_.clear();
    restoredPages_.clear();
    wholeSpreads_ = 0;
    kept_ = false;
    for (auto &item : items_) {
        if (item.measured)
            item.features = pageEstimateFeatures(item.measurement, layout_);
    }
    refit();
    return true;
}

void PageMap::setPrior(const PageEstimateModel &prior)
{
    prior_ = prior;
    kept_ = false;
    refit();
}

void PageMap::observe(int item, int first, int last, int characters, int pages)
{
    if (item < 0 || item >= items_.size() || pages < 0)
        return;
    if (characters <= 0)
        first = 0, last = characters = 1;
    Observed observed;
    observed.first = qBound(0, first, characters);
    observed.last = qBound(observed.first, last, characters);
    observed.characters = characters;
    observed.pages = pages;
    // A part without pages, such as an empty spine item, has no last page
    // whose empty end the weights could learn.
    observed.fit = pages > 0;
    // A slice laid out after a change of the slices can overlap older ones.
    const double from = double(observed.first) / characters;
    const double to = double(observed.last) / characters;
    const auto key = qint64(item) << 32;
    for (auto it = observed_.lowerBound(key); it != observed_.end() && it.key() >> 32 == item;) {
        const double otherFrom = double(it->first) / it->characters;
        const double otherTo = double(it->last) / it->characters;
        if (otherFrom < to && from < otherTo)
            it = forget(it);
        else
            ++it;
    }
    observed_.insert((qint64(item) << 32) | quint32(observed.first), observed);
    refit();
}

PageMap::ObservedRange PageMap::observedRange(int item, int at, int characters) const
{
    const auto key = qint64(item) << 32;
    // A resumed search can start inside a part counted by a longer layout.
    auto it = observed_.upperBound(key | quint32(at));
    if (it == observed_.cbegin())
        return { at, at };
    --it;
    if (it.key() >> 32 != item || it->characters != characters || it->last <= at)
        return { at, at };
    ObservedRange range{ it->first, it->last };
    for (++it; it != observed_.cend() && it.key() >> 32 == item && it->first == range.last
         && it->characters == characters;
         ++it)
        range.last = it->last;
    return range;
}

int PageMap::partAcross(int item, int after, int last) const
{
    const auto key = qint64(item) << 32;
    for (auto it = observed_.upperBound(key | quint32(after));
         it != observed_.cend() && it.key() >> 32 == item && it->first < last; ++it) {
        if (it->last > last)
            return it->first;
    }
    return -1;
}

void PageMap::splitParts(int item, int first, const QVector<PartStart> &starts)
{
    const auto key = qint64(item) << 32;
    bool changed = false;
    // The pages from `first` to the part at `it`.
    int pages = 0, to = first;
    auto it = observed_.find(key | quint32(first));
    for (const auto &start : starts) {
        while (it != observed_.end() && it.key() >> 32 == item && it->first == to
               && it->last <= start.first) {
            pages += it->pages;
            to = it->last;
            ++it;
        }
        if (it == observed_.end() || it.key() >> 32 != item || it->first != to)
            break;
        const int before = start.pages - pages;
        if (start.first <= to || before < 0 || before > it->pages)
            continue;
        auto rest = *it;
        it->last = rest.first = start.first;
        it->pages = before;
        rest.pages -= before;
        it->ready = rest.ready = false;
        it->fit = it->fit && it->pages > 0;
        rest.fit = rest.fit && rest.pages > 0;
        pages += before;
        to = start.first;
        it = observed_.insert(key | quint32(start.first), rest);
        changed = true;
    }
    if (changed)
        refit();
}

QMap<int, int> PageMap::completeItems() const
{
    auto result = observedItems();
    for (auto it = restoredPages_.cbegin(); it != restoredPages_.cend(); ++it) {
        if (!result.contains(it.key()))
            result.insert(it.key(), it.value());
    }
    return result;
}

QMap<qint64, PageMap::Observed>::iterator PageMap::forget(QMap<qint64, Observed>::iterator it)
{
    if (it->restored)
        restoredPages_.insert(int(it.key() >> 32), it->pages);
    return observed_.erase(it);
}

QMap<int, int> PageMap::observedItems() const
{
    QMap<int, int> result;
    int item = -1, pages = 0;
    // The part of the item that the parts so far cover without a gap, or
    // negative after a gap.
    double covered = 0;
    const auto finish = [&] {
        if (item >= 0 && covered >= 1 - 1e-9)
            result.insert(item, pages);
    };
    for (auto it = observed_.cbegin(); it != observed_.cend(); ++it) {
        const int index = int(it.key() >> 32);
        if (index != item) {
            finish();
            item = index;
            pages = 0;
            covered = 0;
        }
        if (covered < 0)
            continue;
        if (double(it->first) / it->characters > covered + 1e-9) {
            covered = -1;
            continue;
        }
        covered = qMax(covered, double(it->last) / it->characters);
        pages += it->pages;
    }
    finish();
    return result;
}

void PageMap::restoreKept(const QVector<double> &pages)
{
    if (pages.isEmpty() || pages.size() != items_.size())
        return;
    keptPages_ = pages;
    keptStarts_.resize(pages.size() + 1);
    keptStarts_[0] = 0;
    for (int i = 0; i < pages.size(); ++i)
        keptStarts_[i + 1] = keptStarts_[i] + qMax(0.0, pages[i]);
    kept_ = true;
    ++generation_;
}

void PageMap::restore(const QMap<int, int> &pages, int wholeSpreads)
{
    wholeSpreads_ = wholeSpreads;
    for (auto it = pages.cbegin(); it != pages.cend(); ++it) {
        if (it.key() < 0 || it.key() >= items_.size() || it.value() < 0)
            continue;
        // These pages replace what parts of the item showed so far.
        const qint64 first = qint64(it.key()) << 32;
        auto part = observed_.lowerBound(first);
        // A chapter pairs columns from its own start. Keep its observed parts when
        // the whole book supplies a count that includes a shared spread.
        if (wholeSpreads > 0 && part != observed_.end() && part.key() >> 32 == it.key()
            && !part->restored) {
            restoredPages_.insert(it.key(), it.value());
            continue;
        }
        for (; part != observed_.end() && part.key() >> 32 == it.key();)
            part = observed_.erase(part);
        Observed observed;
        observed.last = observed.characters = 1;
        observed.pages = it.value();
        observed.fit = false;
        observed.restored = true;
        observed_.insert(qint64(it.key()) << 32, observed);
    }
    refit();
}

QVector<PageEstimateRecord::Part> PageMap::completeParts() const
{
    QVector<PageEstimateRecord::Part> result;
    const auto complete = completeItems();
    for (auto it = observed_.cbegin(); it != observed_.cend(); ++it) {
        const int item = int(it.key() >> 32);
        // A spine item with one part is whole: its pages are enough.
        if (!complete.contains(item) || (it->first == 0 && it->last == it->characters))
            continue;
        result.append({ item, it->first, it->last, it->characters, it->pages });
    }
    return result;
}

void PageMap::restoreParts(const QVector<PageEstimateRecord::Part> &parts)
{
    QSet<int> replaced;
    for (const auto &part : parts) {
        if (part.item < 0 || part.item >= items_.size() || part.characters <= 0 || part.first < 0
            || part.last <= part.first || part.last > part.characters || part.pages < 0)
            continue;
        const auto key = qint64(part.item) << 32;
        if (!replaced.contains(part.item)) {
            replaced.insert(part.item);
            for (auto it = observed_.lowerBound(key);
                 it != observed_.end() && it.key() >> 32 == part.item;)
                it = forget(it);
        }
        Observed observed;
        observed.first = part.first;
        observed.last = part.last;
        observed.characters = part.characters;
        observed.pages = part.pages;
        observed.fit = false;
        observed_.insert(key | quint32(part.first), observed);
    }
    if (!replaced.isEmpty())
        refit();
}

int PageMap::blockAt(const Item &item, double fraction) const
{
    // The first block that starts at or after the fraction. A block starts
    // where the block before it ends.
    const auto &blocks = item.measurement.blocks;
    if (fraction <= 0)
        return 0;
    if (fraction >= 1)
        return blocks.size();
    const double target = fraction * item.measurement.characters;
    int low = 0, high = blocks.size();
    while (low < high) {
        const int middle = (low + high) / 2;
        const double start = middle > 0 ? blocks[middle - 1].end : 0;
        if (start < target)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}

double PageMap::gapLines(const Item &item, double from, double to) const
{
    if (to <= from + 1e-9)
        return 0;
    // The parts that start in the stretch, each on a new page: the spine
    // item, or its slices. The stretch starts at the start of the item or
    // where an observed part ends, which is a slice start too. The slices
    // are counted in engine characters; the measured ones are close.
    int starts = from <= 0 ? 1 : 0;
    if (sliceCharacters_) {
        const double characters = qMax<qint32>(1, item.measurement.characters);
        starts = qMax(1, int(std::ceil((to - from) * characters / sliceCharacters_ - 1e-9)));
    }
    const double start = model_.weight[PageEstimateFeatures::Starts] * layout_.linesPerPage();
    // The counts of the whole item are ready.
    const auto features = from <= 0 && to >= 1
            ? item.features
            : pageEstimateFeatures(item.measurement, layout_, blockAt(item, from),
                                   blockAt(item, to));
    return model_.lines(features) + starts * start;
}

double PageMap::estimate(int index, double fraction) const
{
    const auto &item = items_[index];
    const auto key = qint64(index) << 32;
    auto it = observed_.lowerBound(key);
    // A spine item without text, images or rules has no page in a layout.
    if (it == observed_.end() || it.key() >> 32 != index) {
        if (item.measurement.parsed && item.measurement.blocks.isEmpty())
            return 0;
    }
    // The observed parts count with their real pages, and only the stretches
    // between them count with the model. Where the observed parts reach the
    // result is exact: a stretch without a gap adds nothing.
    double pages = 0, lines = 0, cursor = 0;
    // True when a part before `fraction` has no observation.
    bool gap = false;
    for (; it != observed_.end() && it.key() >> 32 == index; ++it) {
        const double first = double(it->first) / it->characters;
        const double last = double(it->last) / it->characters;
        if (first >= fraction)
            break;
        if (first > cursor + 1e-9) {
            gap = true;
            lines += gapLines(item, cursor, first);
        }
        if (last <= fraction + 1e-9)
            pages += it->pages;
        else
            pages += it->pages * (fraction - first) / qMax(1e-9, last - first);
        cursor = qMax(cursor, qMin(last, fraction));
    }
    if (fraction > cursor + 1e-9) {
        gap = true;
        lines += gapLines(item, cursor, fraction);
    }
    pages += qMax(0.0, lines) / layout_.linesPerPage();
    // An item takes at least one page, unless its every part was observed:
    // an empty spine item has none.
    return fraction >= 1 && gap ? qMax(1.0, pages) : pages;
}

void PageMap::refit()
{
    if (!layout_.valid()) {
        model_ = prior_;
        update();
        return;
    }
    const double page = layout_.linesPerPage();
    PageEstimateFit fit;
    for (auto it = observed_.begin(); it != observed_.end(); ++it) {
        const auto &item = items_[int(it.key() >> 32)];
        if (!item.measured || !it->fit)
            continue;
        if (!it->ready) {
            const double first = double(it->first) / it->characters;
            const double last = double(it->last) / it->characters;
            it->features = pageEstimateFeatures(item.measurement, layout_, blockAt(item, first),
                                                blockAt(item, last));
            it->features.value[PageEstimateFeatures::Starts] = page;
            it->ready = true;
        }
        fit.add(it->features, it->pages * page);
    }
    // The pull of a weight in pages is the same at every font size.
    double strength[PageEstimateFeatures::Count];
    for (int i = 0; i < PageEstimateFeatures::Count; ++i)
        strength[i] = PageEstimateModel::strength()[i];
    strength[PageEstimateFeatures::Images] *= page * page;
    strength[PageEstimateFeatures::Starts] *= page * page;
    model_ = fit.solve(prior_, strength);
    update();
}

void PageMap::update()
{
    ++generation_;
    // An item that kept its restored pages has them, until all its parts
    // have a layout.
    const auto observed = restoredPages_.isEmpty() ? QMap<int, int>() : observedItems();
    const auto restored = [&](int item) {
        return observed.contains(item) ? -1 : restoredPages_.value(item, -1);
    };
    // The items without a measurement take the pages per byte of the
    // measured ones, or else of the observed parts.
    double pages = 0, bytes = 0;
    for (int i = 0; i < items_.size(); ++i) {
        if (items_[i].measured && layout_.valid()) {
            const int kept = restored(i);
            items_[i].pages = kept >= 0 ? kept : estimate(i, 1);
            pages += items_[i].pages;
            bytes += items_[i].bytes;
        }
    }
    if (bytes <= 0) {
        for (auto it = observed_.cbegin(); it != observed_.cend(); ++it) {
            const double part = double(it->last - it->first) / it->characters;
            pages += it->pages;
            bytes += items_[int(it.key() >> 32)].bytes * part;
        }
    }
    pagesPerByte_ = bytes > 0 ? pages / bytes : 0;
    starts_.resize(items_.size() + 1);
    starts_[0] = 0;
    for (int i = 0; i < items_.size(); ++i) {
        if (!items_[i].measured || !layout_.valid()) {
            const int kept = restored(i);
            items_[i].pages = kept >= 0 ? kept : byteEstimate(i, 1);
        }
        starts_[i + 1] = starts_[i] + items_[i].pages;
    }
    const auto complete = completeItems();
    counted_ = !items_.isEmpty() && complete.size() == items_.size();
    complete_ = !items_.isEmpty();
    for (int i = 0; i < items_.size() && complete_ && !allMeasured(); ++i)
        complete_ = items_[i].measured || complete.contains(i);
    if (!kept_ && complete_ && layout_.valid()) {
        // Use the record's precision from the first display. Rounding each
        // item only on save can move the total by a page on reopening.
        QVector<double> firstEstimate;
        firstEstimate.reserve(items_.size());
        for (const auto &item : items_)
            firstEstimate.append(std::round(item.pages * 100) / 100);
        restoreKept(firstEstimate);
    }
}

double PageMap::byteEstimate(int index, double fraction) const
{
    // The observed parts count with their real pages, also an empty item
    // with none. The parts between them count with their bytes.
    const double itemPages = items_[index].bytes * pagesPerByte_;
    const auto key = qint64(index) << 32;
    double pages = 0, cursor = 0;
    // True when a part before `fraction` has no observation.
    bool gap = false;
    for (auto it = observed_.lowerBound(key); it != observed_.end() && it.key() >> 32 == index;
         ++it) {
        const double first = double(it->first) / it->characters;
        const double last = double(it->last) / it->characters;
        if (first >= fraction)
            break;
        if (first > cursor + 1e-9) {
            gap = true;
            pages += (first - cursor) * itemPages;
        }
        if (last <= fraction + 1e-9)
            pages += it->pages;
        else
            pages += it->pages * (fraction - first) / qMax(1e-9, last - first);
        cursor = qMax(cursor, qMin(last, fraction));
    }
    if (fraction > cursor + 1e-9) {
        gap = true;
        pages += (fraction - cursor) * itemPages;
    }
    // An item takes at least one page, unless its every part was observed.
    return fraction >= 1 && gap && pagesPerByte_ > 0 ? qMax(1.0, pages) : pages;
}

double PageMap::itemPages(int item) const
{
    if (item < 0 || item >= items_.size())
        return 0;
    return keeping() ? keptPages_[item] : items_[item].pages;
}

double PageMap::pagesBefore(int item) const
{
    if (item < 0 || item >= items_.size())
        return 0;
    return keeping() ? keptStarts_[item] : starts_[item];
}

double PageMap::pagesBefore(int item, int before, int characters) const
{
    if (item < 0 || item >= items_.size() || characters <= 0 || before <= 0)
        return 0;
    const double fraction = qBound(0.0, double(before) / characters, 1.0);
    if (keeping())
        return keptPages_[item] * fraction;
    if (!items_[item].measured || !layout_.valid())
        return byteEstimate(item, fraction);
    return estimate(item, fraction);
}

double PageMap::total() const
{
    if (keeping())
        return keptStarts_.last();
    return starts_.isEmpty() ? 0 : starts_.last();
}

namespace {
bool integer(const QJsonValue &value, int low, int high, int *result)
{
    if (!value.isDouble())
        return false;
    const double number = value.toDouble();
    if (!std::isfinite(number) || number != std::floor(number) || number < low || number > high)
        return false;
    *result = int(number);
    return true;
}
} // namespace

QJsonObject PageEstimateRecord::toJson() const
{
    QJsonArray weights;
    for (const double weight : model.weight)
        weights.append(std::round(weight * 10000) / 10000);
    // Runs of spine items that follow each other: the first item, then the
    // pages of each.
    QJsonArray runs, run;
    int next = -1;
    for (auto it = read.cbegin(); it != read.cend(); ++it) {
        if (it.key() != next) {
            if (!run.isEmpty())
                runs.append(run);
            run = QJsonArray();
            run.append(it.key());
        }
        run.append(it.value());
        next = it.key() + 1;
    }
    if (!run.isEmpty())
        runs.append(run);
    QJsonObject object;
    object["version"] = 1;
    object["weights"] = weights;
    object["layout"] = layout;
    object["spine_items"] = spineItems;
    if (wholeSpreads > 0)
        object["whole_spreads"] = wholeSpreads;
    writePlace(object);
    if (!runs.isEmpty())
        object["read"] = runs;
    if (!parts.isEmpty()) {
        // One run for each spine item: the item, its characters, then the
        // first character, the last character and the pages of each part.
        QJsonArray runs, run;
        int item = -1;
        for (const auto &part : parts) {
            if (part.item != item) {
                if (!run.isEmpty())
                    runs.append(run);
                run = QJsonArray();
                run.append(part.item);
                run.append(part.characters);
                item = part.item;
            }
            run.append(part.first);
            run.append(part.last);
            run.append(part.pages);
        }
        if (!run.isEmpty())
            runs.append(run);
        object["parts"] = runs;
    }
    if (!kept.isEmpty() && kept.size() <= maxRead) {
        QJsonArray pages;
        for (const double value : kept)
            pages.append(std::round(value * 100) / 100);
        object["kept"] = pages;
    }
    if (wholeBook)
        object["whole_book"] = true;
    return object;
}

void PageEstimateRecord::writePlace(QJsonObject &object) const
{
    if (item < 0 || shown <= 0 || itemShown <= 0)
        return;
    QJsonArray place;
    place.append(item);
    place.append(first);
    place.append(page);
    place.append(partPages);
    object["place"] = place;
    object["page"] = shown;
    object["item_page"] = itemShown;
}

bool PageEstimateRecord::fromJson(const QJsonValue &value, PageEstimateRecord *record)
{
    const auto object = value.toObject();
    int version = 0;
    if (!integer(object.value("version"), 1, 1, &version))
        return false;
    const auto weights = object.value("weights").toArray();
    if (weights.size() != PageEstimateFeatures::Count)
        return false;
    PageEstimateRecord result;
    for (int i = 0; i < PageEstimateFeatures::Count; ++i) {
        const double weight = weights[i].toDouble(NAN);
        if (!weights[i].isDouble() || !std::isfinite(weight) || std::fabs(weight) > 1000)
            return false;
        result.model.weight[i] = weight;
    }
    result.layout = object.value("layout").toString().left(64);
    if (!integer(object.value("spine_items"), 0, 1000000, &result.spineItems))
        result.spineItems = 0;
    integer(object.value("whole_spreads"), 1, 10000000, &result.wholeSpreads);
    const auto place = object.value("place").toArray();
    int item = -1, first = 0, page = 0, partPages = 0, shown = 0, itemShown = 0;
    if (place.size() == 4 && integer(place[0], 0, 1000000, &item)
        && integer(place[1], 0, INT_MAX, &first) && integer(place[2], 0, 1000000, &page)
        && integer(place[3], 1, 1000000, &partPages) && page < partPages
        && integer(object.value("page"), 1, 10000000, &shown)
        && integer(object.value("item_page"), 1, 10000000, &itemShown)) {
        result.item = item;
        result.first = first;
        result.page = page;
        result.partPages = partPages;
        result.shown = shown;
        result.itemShown = itemShown;
    }
    for (const auto &entry : object.value("read").toArray()) {
        const auto run = entry.toArray();
        int start = 0;
        if (run.size() < 2 || !integer(run[0], 0, 1000000, &start))
            continue;
        for (int i = 1; i < run.size() && result.read.size() < maxRead; ++i) {
            int pages = 0;
            if (!integer(run[i], 0, 1000000, &pages))
                break;
            result.read.insert(start + i - 1, pages);
        }
    }
    for (const auto &entry : object.value("parts").toArray()) {
        const auto run = entry.toArray();
        int item = 0, characters = 0;
        if (run.size() < 5 || run.size() % 3 != 2 || !integer(run[0], 0, 1000000, &item)
            || !integer(run[1], 1, INT_MAX, &characters))
            continue;
        QVector<Part> parts;
        for (int i = 2; i + 2 < run.size(); i += 3) {
            Part part;
            part.item = item;
            part.characters = characters;
            if (!integer(run[i], 0, characters, &part.first)
                || !integer(run[i + 1], part.first + 1, characters, &part.last)
                || !integer(run[i + 2], 0, 1000000, &part.pages)) {
                parts.clear();
                break;
            }
            parts.append(part);
        }
        if (result.parts.size() + parts.size() <= maxParts)
            result.parts += parts;
    }
    const auto kept = object.value("kept").toArray();
    if (kept.size() <= maxRead) {
        for (const auto &entry : kept) {
            const double pages = entry.toDouble(NAN);
            if (!entry.isDouble() || !std::isfinite(pages) || pages < 0 || pages > 1000000) {
                result.kept.clear();
                break;
            }
            result.kept.append(pages);
        }
    }
    result.wholeBook = object.value("whole_book").toBool();
    *record = result;
    return true;
}

int PageAnchor::place(int estimate, Step step, bool itemStart)
{
    estimate = qMax(1, estimate);
    if (shown_ <= 0 || step == Jump) {
        shown_ = estimate;
    } else if (step == Forward) {
        shown_ = itemStart ? qMax(shown_ + 1, estimate) : shown_ + 1;
    } else if (step == Backward) {
        shown_ = qMax(1, shown_ - 1);
    }
    return shown_;
}
} // namespace kobalt
