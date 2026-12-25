#pragma once
#include "xhtml_scan.h"
#include <QJsonObject>
#include <QString>
#include <QMap>
#include <QVector>

// Estimated page counts for a book whose spine items do not all have a
// layout. They are for values that may be estimates: the rough page number,
// the page total and the percent of the book. They are never shown as exact
// page numbers.
//
// The work has three parts.
//
// 1. PageEstimateMeasurer reads the XHTML of each spine item once, in small
//    steps, and keeps for each block of text how wide its text is in units
//    of the font size, and what kind of block it is. That does not depend on
//    the font size or the page.
// 2. pageEstimateFeatures() counts, for one page size, the lines of each kind
//    of block and the blocks that add space: paragraphs, quotations, list
//    items, table rows and images. This is arithmetic only.
// 3. PageMap weighs those counts with a linear model. Its starting weights
//    come from a fit on a set of books. Each spine item or slice that gets a
//    real layout while the user reads gives its real page count, and the
//    weights move towards the book that is open.
namespace kobalt {
struct PageEstimateLayout
{
    // All in pixels: the body font size, the height of one line, the width
    // and height of the text area and the indent of a first line.
    double fontSize = 0, lineHeight = 0, width = 0, height = 0, indent = 0;

    bool valid() const { return fontSize > 0 && lineHeight > 0 && width > 0 && height > 0; }

    // Whole lines of body text on one page, at least one.
    double linesPerPage() const;
    bool operator==(const PageEstimateLayout &other) const;

    bool operator!=(const PageEstimateLayout &other) const { return !(*this == other); }
};

// The counts that the model weighs, for some blocks of one item. Line counts
// are in lines of body text. The image and the start counts are multiplied
// by the lines of one page, so that their weights are in pages.
struct PageEstimateFeatures
{
    enum Index {
        ProseLines,
        VerseLines,
        CellLines,
        HeadingLines,
        Paragraphs,
        Quotes,
        ListItems,
        Rows,
        Images,
        // One for each part that starts on a new page: a spine item, or a
        // slice of one. Its weight is the empty part of the last page.
        Starts,
        Count
    };

    double value[Count] = {};

    PageEstimateFeatures &operator+=(const PageEstimateFeatures &other);
};

// The counts of the blocks from `first` up to before `last`, without the
// count of starts. A negative `last` is the end of the item.
PageEstimateFeatures pageEstimateFeatures(const PageEstimateItem &item,
                                          const PageEstimateLayout &layout, int first = 0,
                                          int last = -1);

// Weights for PageEstimateFeatures. The result of a model is in lines.
struct PageEstimateModel
{
    double weight[PageEstimateFeatures::Count] = {};

    double lines(const PageEstimateFeatures &features) const;
    // The weights fitted on the reference books. See doc/engines/page-estimate.md.
    static PageEstimateModel reference();
    // How many lines of evidence the reference weights count as, for each
    // weight, when the open book corrects them.
    static const double *strength();
};

// Sums for a weighted least-squares fit of a model, drawn towards a prior
// model. Each observation weighs as much as its inverse size, so that a long
// spine item does not outweigh many short ones.
class PageEstimateFit
{
public:
    void add(const PageEstimateFeatures &features, double lines);
    // The model that fits the observations best, drawn towards `prior` by
    // `strength`, one value for each weight. Without observations, the prior.
    PageEstimateModel solve(const PageEstimateModel &prior, const double *strength) const;

    int observations() const { return count_; }

private:
    double a_[PageEstimateFeatures::Count][PageEstimateFeatures::Count] = {};
    double b_[PageEstimateFeatures::Count] = {};
    int count_ = 0;
};

// The saved part of the page estimate of one book: the corrected weights,
// the page numbers shown at the saved position and the real pages of the
// spine items that were read. It is the optional book-state field
// `page_estimate`; see doc/storage.md.
struct PageEstimateRecord
{
    // At most this many spine items with real pages, so that the record
    // stays small.
    static constexpr int maxRead = 500;

    PageEstimateModel model;
    // A digest of everything that decides the pages. The page numbers and
    // the read spine items are valid only for the same digest.
    QString layout;
    int spineItems = 0;
    // Total spreads in the whole-book layout. Chapter spreads can overlap them.
    int wholeSpreads = 0;
    // The shown page: its spine item, the first character of its slice, its
    // page in that part and the pages of the part, and the book page and the
    // page in the spine item that were shown there. A negative item means
    // none.
    int item = -1, first = 0, page = 0, partPages = 0, shown = 0, itemShown = 0;
    // The real pages of whole spine items, by item.
    QMap<int, int> read;
    // The kept estimate of each spine item, or empty. See
    // PageMap::keepFirstEstimate().
    QVector<double> kept;
    // At most this many parts, so that the record stays small.
    static constexpr int maxParts = 2000;

    // The parts of the read spine items that were laid out in several
    // slices: the first and last character of each and its real pages.
    // With them a book that was counted opens with its real page numbers.
    struct Part
    {
        int item = 0, first = 0, last = 0, characters = 0, pages = 0;
    };

    QVector<Part> parts;
    // True when the place and `read` come from a layout of the whole book.
    // The place is then in the whole spine item: its first character is 0
    // and its page counts from the start of the item.
    bool wholeBook = false;

    QJsonObject toJson() const;
    // Writes the place and the page numbers shown there, when they are set.
    void writePlace(QJsonObject &object) const;
    // False for a missing record or one that is not valid. Invalid parts of
    // the place or of the read spine items are left out.
    static bool fromJson(const QJsonValue &value, PageEstimateRecord *record);
};

// The estimated pages of a whole book, one spine item after the other. A
// spine item is one part, or several slices of `sliceCharacters`
// characters, each starting on a new page.
class PageMap
{
public:
    // Forgets everything. `bytes` is the size of each spine item, in spine
    // order. It gives an estimate for the items that are not measured yet.
    void reset(const QVector<qint64> &bytes);

    int items() const { return items_.size(); }

    // The first item without a measurement, or -1. `first` goes first.
    int nextUnmeasured(int first = -1) const;
    bool measured(int item) const;
    qint64 itemWords(int item) const;

    bool allMeasured() const { return measuredCount_ == items_.size(); }

    int measuredItems() const { return measuredCount_; }

    // True when every item is measured or has the real pages of all its
    // parts. Only then is the total more than a guess from the bytes.
    bool complete() const;

    void setMeasured(int item, const PageEstimateItem &measurement);
    // Takes the measurements of `other`, a map of the same book, for the
    // items that have none. They do not depend on the page.
    void takeMeasurements(const PageMap &other);

    // Sets the page. A new page or slice size forgets the observations,
    // because they were for the old one, and returns true. Slices of zero
    // characters lay out a spine item as a whole.
    bool setLayout(const PageEstimateLayout &layout, int sliceCharacters);

    const PageEstimateLayout &layout() const { return layout_; }

    void setPrior(const PageEstimateModel &prior);

    // A layout of the characters from `first` to `last` of `item` gave
    // `pages` pages. The characters are those of the engine; `characters` is
    // the engine's count for the whole item. A new observation replaces the
    // ones of the same item that it overlaps.
    void observe(int item, int first, int last, int characters, int pages);
    // The parts of an item that already have their pages. observedTo() gives
    // the character up to which parts cover the item without a gap, from a
    // part that starts at `first`, or `first` without one. Pages of the whole
    // item do not count: they have other `characters`. partAcross() gives the
    // start of the part that begins after `after` and goes on past `last`, or
    // -1.
    int observedTo(int item, int first, int characters) const;
    int partAcross(int item, int after, int last) const;

    // A place in an item where a part can start: its first character and the
    // pages from the start of another part to there.
    struct PartStart
    {
        int first = 0, pages = 0;
    };

    // Splits the observed parts at the places in `starts`, in order, whose
    // pages count from the part that starts at `first`. The pages stay the
    // same. Places without observed parts before them are left out.
    void splitParts(int item, int first, const QVector<PartStart> &starts);
    // The real pages of the spine items whose every part has a layout, or
    // that kept their restored pages.
    QMap<int, int> completeItems() const;
    // Gives the real pages of whole spine items, from an earlier reading. They
    // count as observations but do not change the weights, which already
    // contain them. A later layout of a part of such an item replaces them
    // there, and the restored pages stay the item's pages until every part
    // of the item has a layout.
    void restore(const QMap<int, int> &pages, int wholeSpreads = 0);

    int wholeSpreads() const { return wholeSpreads_; }

    // The parts of the spine items of completeItems() that have several.
    QVector<PageEstimateRecord::Part> completeParts() const;
    // Gives the parts of spine items from an earlier reading. They replace
    // what restore() gave for the same spine item.
    void restoreParts(const QVector<PageEstimateRecord::Part> &parts);

    int observations() const { return observed_.size(); }

    const PageEstimateModel &model() const { return model_; }

    // True when every spine item has the real pages of all its parts.
    bool counted() const { return counted_; }

    void keepFirstEstimate(bool keep)
    {
        keep_ = keep;
        ++generation_;
    }

    // Changes with everything that the saved record holds: the weights,
    // the real pages and the kept estimate.
    quint64 generation() const { return generation_; }

    // True while the numbers are the kept estimate.
    bool keeping() const { return keep_ && kept_ && !counted_; }

    // The kept estimate of each item, or empty when there is none yet.
    QVector<double> keptPages() const { return kept_ ? keptPages_ : QVector<double>(); }

    // Continues with the kept estimate of an earlier reading, for the same
    // page. Ignores one of another size.
    void restoreKept(const QVector<double> &pages);
    // The estimated pages of an item, of the items before `item`, and of
    // the part of `item` before its engine character `before`, of
    // `characters` in all. Zero when nothing is known yet.
    // With keepFirstEstimate(), the first complete estimate is kept as it
    // is, so that the numbers do not move while the user reads.
    // Observations replace it only when the whole book is counted. A new
    // page or a new prior starts again.
    double itemPages(int item) const;
    double pagesBefore(int item) const;
    double pagesBefore(int item, int before, int characters) const;
    double total() const;

private:
    struct Observed
    {
        int first = 0, last = 0, characters = 0, pages = 0;
        // The counts of the part, once its item is measured.
        PageEstimateFeatures features;
        bool ready = false;
        // False for restored pages, which the weights already contain.
        bool fit = true;
        // True for the restored pages of a whole item.
        bool restored = false;
    };

    struct Item
    {
        PageEstimateItem measurement;
        bool measured = false;
        // The counts of the whole item for the layout.
        PageEstimateFeatures features;
        qint64 bytes = 0;
        double pages = 0;
    };

    // The first block that ends after `fraction` of the text of the item.
    int blockAt(const Item &item, double fraction) const;
    // The estimated lines of a stretch of an item without an observation,
    // from `from` to `to` as fractions of its text, with the parts that
    // start in it.
    double gapLines(const Item &item, double from, double to) const;
    double estimate(int index, double fraction) const;
    // The same for an item without a measurement, from its bytes.
    double byteEstimate(int index, double fraction) const;
    // The items whose observed parts cover them without a gap.
    QMap<int, int> observedItems() const;
    // Erases an observation. The restored pages of a whole item stay in
    // `restoredPages_`.
    QMap<qint64, Observed>::iterator forget(QMap<qint64, Observed>::iterator it);
    void refit();
    void update();

    QVector<Item> items_;
    QVector<double> starts_;
    // By item and first character, in order.
    QMap<qint64, Observed> observed_;
    // The restored pages of the items that a layout of a part replaced, by
    // item. They count for the item until all its parts have a layout.
    QMap<int, int> restoredPages_;
    int wholeSpreads_ = 0;
    PageEstimateLayout layout_;
    PageEstimateModel prior_ = PageEstimateModel::reference(), model_ = prior_;
    int sliceCharacters_ = 0, measuredCount_ = 0;
    // Pages for one byte of the measured items, for the others.
    double pagesPerByte_ = 0;
    // The kept estimate: the pages of each item and where each starts.
    QVector<double> keptPages_, keptStarts_;
    bool keep_ = false, kept_ = false, counted_ = false, complete_ = false;
    quint64 generation_ = 0;
};

// Keeps a shown page number from moving backward while the user reads
// forward. The number comes from the page map; this only holds it when the
// map changes. A forward turn adds one, and at the start of a spine item the
// number may also move up to a larger value from the map. A backward turn
// takes one away. A jump shows the value from the map, also a smaller one.
class PageAnchor
{
public:
    enum Step { Same, Forward, Backward, Jump };

    int place(int estimate, Step step, bool itemStart);

    void reset() { shown_ = 0; }

    // Continues from a number shown earlier.
    void restore(int shown) { shown_ = qMax(0, shown); }

    int shown() const { return shown_; }

private:
    int shown_ = 0;
};
} // namespace kobalt
