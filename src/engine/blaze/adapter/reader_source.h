#pragma once
#include "publication/page_estimate.h"
#include "publication/resource_cache.h"
#include <QCache>
#include <QHash>
#include <QJsonObject>
#include <atomic>
#include <lvstream.h>

namespace kobalt {
// Shared across layouts of one opening, including a parked whole-book build.
// No resource access, document nodes, page observations or borrowed entries.
struct OpenBook
{
    explicit OpenBook(quint64 id) : identity(id) { }

    const quint64 identity;
    QCache<int, QString> searchTexts{ 512 * 1024 };
    static constexpr int maxPlaces = 4096;
    QHash<QString, PageEstimateFraction> places;
};

// Private backing storage shared only by engine documents and their previews.
struct ReaderSource
{
    // A preview retains the publication storage even if its source document closes.
    // Containers must die before the buffers backing their streams.
    std::shared_ptr<ReaderSource> parent;
    // The full publication count also governs a preview of a font-free chapter.
    int embeddedFonts = -1;
    // -1 before checking the spine for in-page note bodies.
    int hasLinkedPageNotes = -1;
    // In 256ths of the root font. -1 allows a chapter to measure it.
    // An inherited zero keeps publisher sizes when no size dominates.
    int bodyFontSize = -1;
    // Only a complete document can supply the next opening's scale.
    // Keep this separate from the current window's provisional measurement.
    QJsonObject wholeBodyFont;
    QByteArray bytes;
    std::shared_ptr<ResourceCache> resources;
    QMap<QString, qint64> sizes;
    LVContainerRef container;

    QString mapPosition(const QString &position) const
    {
        return resources ? resources->mapPosition(position) : position;
    }

    bool singleDocument() const
    {
        return resources && resources->format() != ResourceCache::Format::Epub;
    }

    // True when `container` already cleans the content that it reads.
    bool contentContainer = false;
    // A number for this source and no other, also after it is destroyed.
    const quint64 identity = nextIdentity();
    std::shared_ptr<OpenBook> book;
    // A section preview renumbers its sole spine item to zero.
    int previewItem = -1;

    int bookItem(int item) const { return previewItem >= 0 ? previewItem : item; }

    QString bookPosition(const QString &position) const;

    static quint64 nextIdentity()
    {
        static std::atomic<quint64> next{ 1 };
        return next.fetch_add(1);
    }

    // The size in bytes of each spine item, in spine order. Filled when
    // first needed. They decide the spine items of a unit and give the
    // page estimate its sizes.
    QVector<qint64> spineBytes;
    // Positive and negative image-only chapter lookups survive chapter-window changes.
    QHash<QString, QString> chapterImages, previousChapterImages;
    bool deferChapterImages = false;
    bool chapterImageReadFailed = false;
    int chapterImageProbes = 0;

    struct TocAnchor
    {
        QString path, id, position;
    };

    struct TocFragments
    {
        QMultiHash<QString, int> ids;
        QVector<int> items;
    };

    // Keep confirmed paths when another chapter window skips a recovered item.
    QStringList selectedSpine;
    // The importer omits these flags if all choices match the manifest.
    QByteArray fallbackSlots;

    bool pendingFallback(int item) const
    {
        return item >= 0 && item < fallbackSlots.size() && fallbackSlots.at(item) == '?';
    }

    bool pendingFallbacks() const { return fallbackSlots.contains('?'); }

    bool retriedFallback(int item) const
    {
        return item >= 0 && item < fallbackSlots.size() && fallbackSlots.at(item) == 'R';
    }

    struct Boundaries
    {
        enum Status { Unchecked, Incomplete, Complete };

        // A text position includes its offset. The scan orders whole nodes.
        static QString orderKey(QString position)
        {
            if (position.endsWith(".0"))
                position.chop(2);
            return position;
        }

        Status status = Unchecked;
        QVector<TocAnchor> tocAnchors;
        QHash<QString, TocFragments> pendingTocFragments;
        QHash<QString, int> elementOrder;
        QPair<QString, QString> hints;
        QJsonObject record;
        bool tocPending = false;
    } boundaries;

    // EPUB spine flags, including fragments whose text the chapter window omitted.
    QVector<bool> nonLinearItems;

    // One entry per saved endpoint, shared by chapter windows for the same appearance.
    struct SelectionEndpoints
    {
        QString appearance;
        QCache<QString, bool> valid{ 4096 };
    };

    std::shared_ptr<SelectionEndpoints> selectionEndpoints;
    // Whether a linked target exists, checked on demand without loading its
    // chapter. Unknown or interrupted checks are not retained.
    enum class LinkTarget { Unknown, Missing, Passage, Footnote, Styled };
    // Whether a publisher sheet might set a note hint. The engine resolves the cascade.
    QCache<QString, bool> noteStyles{ 64 };
    static constexpr int maxLinkTargets = 4096;
    QHash<QString, LinkTarget> linkTargets;

    // The estimated pages of the book, for rough page numbers. They are for
    // the open book only and are not saved. A document prepared ahead
    // shares them with the document on the screen.
    struct PageEstimate
    {
        PageMap map;
        // The spine item that is being measured, and its XHTML.
        std::unique_ptr<PageEstimateMeasurer> measurer;
        LVStreamRef stream;
        int measuring = -1;
        // How many chapter positions have their place in the text measured,
        // for the book pages of the chapter lists.
        int chapterPlaces = 0;
        PageAnchor book, item;
        // The page that was placed last: its spine item, the first and the
        // last character of its slice, its page in that part and the pages
        // of the part.
        int lastItem = -1, lastFirst = -1, lastLast = -1, lastPage = -1, lastPages = 0;
        // The document that placed it. A preview or a search shares the
        // estimate and must not move the page on the screen.
        const void *lastDocument = nullptr;
        // True when the last placed page came from a layout of the whole
        // book. Its page then counts from the start of the spine item.
        bool lastWhole = false;
        // True when the last placed page came from the kept estimate.
        bool lastKept = false;
        // The estimateKey() of the settings that gave the observed pages.
        QString key;
        // A layout of the whole book: the first page of each spine item,
        // for the settings with the estimateKey() `wholeKey`, and its
        // record without the place, which does not change with the page.
        QString wholeKey;
        QVector<int> wholeStarts;
        QJsonObject wholeRecord;
        // The spine item that `wholeRecord` keeps its nearest spine items
        // around, in a book with more than the record holds.
        int wholeRecordItem = -1;
        // The record of chapter mode without the place, for the map
        // generation `recordGeneration`, the estimateKey() `recordKey` and
        // the spine item `recordItem`, which decides what a full record
        // leaves out.
        QJsonObject record;
        quint64 recordGeneration = 0;
        QString recordKey;
        int recordItem = -1;
        // Where top-level chapters start on the progress bar, measured in a
        // layout of the whole book for the estimateKey() `ticksKey` and the
        // main text marks `ticksRange`. Saved with the record.
        QVector<double> ticks;
        QString ticksKey, ticksRange;
    } pageEstimate;
};

// The spine item that a position names as DocFragment[n], counted from zero,
// or -1. atStart reports whether the position names the fragment itself at its start.
int spineItemIndex(const QString &position, bool *atStart = nullptr);
// The pages of one slice in chapter mode. Zero lays out three spine items
// as a whole.
int chapterSlicePages();
} // namespace kobalt
