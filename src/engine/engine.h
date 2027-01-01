#pragma once
#include "assets/font_catalog.h"
#include "font_defaults.h"
#include "links.h"
#include "query.h"
#include "types.h"
#include "word_counts.h"
#include "platform/api/position_codec.h"
#include "publication/location.h"
#include "publication/opening_result.h"
#include "publication/resource_cache.h"
#include "model/appearance.h"
#include "model/chapter.h"
#include <QByteArray>
#include <QImage>
#include <QJsonObject>
#include <QMap>
#include <QPair>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>

namespace kobalt {
class LayoutProgress
{
public:
    int percent() const { return percent_.load(); }

    bool estimateComplete() const { return estimateComplete_.load(); }

    void reset()
    {
        percent_ = 0;
        estimateComplete_ = false;
    }

    void setEstimateProgress(int measured, int items);
    void setBuildProgress(int percent);

private:
    std::atomic_int percent_{ 0 };
    std::atomic_bool estimateComplete_{ false };
};

// One open book in one rendering engine. The application reaches an engine
// only through this interface. All calls stay on the engine worker thread.
// A position is a string that only the engine that made it can read; a
// Location is the form that every engine and saved data share.
class Engine
{
public:
    // A reader keeps its progress when a prepared layout replaces its document.
    const std::shared_ptr<LayoutProgress> progress = std::make_shared<LayoutProgress>();

    Engine &operator=(Engine &&) { return *this; }

    virtual ~Engine() = default;
    // The name of the engine, for cache identity and for code that still
    // needs one specific engine.
    virtual const char *name() const = 0;

    virtual bool initializeFonts() = 0;

    // Prime the book-independent font data needed to identify a layout.
    virtual void prepareLayoutFonts() { fontCatalog(); }

    virtual QStringList fontFaces() = 0;
    virtual QVector<ReadingFont> fontCatalog() = 0;
    virtual const EngineFontInputs &fontInputs() const = 0;
    virtual bool open(QByteArray bytes, QSize size, const QJsonObject &saved, QString *error,
                      OpeningProgress progress = {}) = 0;
    virtual bool openResources(std::shared_ptr<ResourceCache> resources,
                               const QMap<QString, qint64> &sizes, QSize size,
                               const QJsonObject &saved, QString *error,
                               OpeningProgress progress = {}, OpeningResult *result = nullptr,
                               std::function<void()> coverReady = {},
                               std::function<void()> cacheReady = {},
                               std::function<bool()> cancelled = {}) = 0;
    virtual bool rebindResources(const std::shared_ptr<ResourceCache> &resources,
                                 const QMap<QString, qint64> &sizes) = 0;
    // Set before opening. CREngine keeps parsed books and their pages in
    // `directory`, keyed by the publication fingerprint and by `policy`, which
    // changes with the code that builds the parsed book. An empty directory
    // or fingerprint opens without the cache.
    virtual void setDocumentCache(QString directory, QByteArray fingerprint, QByteArray policy,
                                  qint64 bytes) = 0;
    // Set before opening. Previews inherit these bytes from their source document.
    virtual void setUserStyleSheet(QByteArray css) = 0;
    virtual const QByteArray &userStyleSheet() const = 0;
    // The last opening restored the parsed book from the cache without
    // reading its text from the publication.
    virtual bool openedFromCache() const = 0;
    // Writes the parsed book and its pages to the cache, for the next opening.
    virtual bool saveDocumentCache() = 0;

    // Writes part of the parsed-book cache, for at most `milliseconds`. True
    // when nothing is left to write, also when there is no cache to write.
    virtual bool saveDocumentCacheStep(int milliseconds)
    {
        Q_UNUSED(milliseconds);
        return true;
    }

    // Debug mode: destroys every document of this book, then removes the
    // book's entries from the parsed-book cache, or the whole cache with
    // `allBooks`. The engine shows nothing afterwards; the reader closes.
    virtual bool removeDocumentCache(bool allBooks)
    {
        Q_UNUSED(allBooks);
        return false;
    }

    // Shared count, on the owning engine thread. Populates the Stats graph
    // from source anchors. Counts visible source text once, including
    // non-linear spine fragments; excludes SVG and ruby annotation text.
    // Cancellation discards the result. Completed counts use document-cache
    // properties, so reflow and cached reopening do not scan text again.
    virtual DocumentWordCounts wordCounts(std::function<bool()> current = {}) = 0;
    virtual qint64 totalWords() const = 0;

    virtual WordRange mainWordRange(const QString &first, const QString &after,
                                    const std::function<bool()> &)
    {
        return first.isEmpty() && after.isEmpty() ? WordRange{ 0, totalWords() } : WordRange{};
    }

    virtual QString resourceError() const = 0;
    // Whether resourceError() only says that a read stopped because its
    // reading session closed, after the document itself finished opening.
    // New access for the same book clears it.
    virtual bool resourcesCancelled() const = 0;
    virtual QJsonObject resourceStats() const = 0;
    virtual bool openPreview(Engine &source, QSize size, QString *error,
                             const appearance::Patch &fontEdit = {}) = 0;
    virtual bool go(int page) = 0;
    // The page that `delta` page turns from `from` reach. When hiding is enabled,
    // skip other non-linear sections. Returns `from` at either end.
    virtual int turnTarget(int from, int delta) const = 0;
    virtual bool goTo(const QString &position, const QString &noteReference = {}) = 0;
    // Local screen holding a saved note character at the specified citation.
    virtual int continuationPage(const QString &position, const QString &reference) const = 0;
    virtual OpeningResult restoreSavedPosition(const QString &position,
                                               const QString &noteReference = {}) = 0;

    // Goes to the entry `index` of chapters(), which has `position`. An
    // engine that loads the text of a part of the book can know the exact
    // place of the entry only after it loads the text there.
    virtual bool goToChapter(int index, const QString &position)
    {
        Q_UNUSED(index);
        return goTo(position);
    }

    virtual QString platformPosition(const PositionCodec &codec, QString *error) const = 0;
    virtual bool goToPlatform(const PositionCodec &codec, const QString &location,
                              QString *error) = 0;
    // Where goToPlatformNearest opened: the saved position, the start of its
    // chapter or the start of the book.
    enum class PositionTarget { Exact, Chapter, Book, Unavailable };
    // With a codec, an unknown anchor opens its chapter and an unknown chapter
    // opens the book. Without one, leave the position unchanged and report
    // Unavailable. *error explains why the exact position was not used.
    virtual PositionTarget goToPlatformNearest(const PositionCodec &codec, const QString &location,
                                               QString *error) = 0;
    // Negative is before the current source anchor; positive is beyond it.
    virtual int comparePosition(const QString &position, QString *error) const = 0;
    // Describes a remote passage in whole-book coordinates without moving the reader.
    virtual int describePosition(const QString &position, QString *chapter, int *page,
                                 QString *error, const std::function<bool()> &current) = 0;
    virtual int comparePlatformPosition(const PositionCodec &codec, const QString &location,
                                        QString *error) = 0;
    // The shared location of an engine position. False when the position is
    // not in a spine item or is in generated content. *exact is false when
    // the location is the nearest one that the source has, for example for
    // a position inside whitespace.
    virtual bool locationOf(const QString &position, Location *location,
                            bool *exact = nullptr) const = 0;
    // The engine position of a shared location, or empty when unresolved.
    virtual QString positionOf(const Location &location,
                               Restoration *restoration = nullptr) const = 0;
    // The page of each position in the current layout, or -1 where a
    // position no longer resolves.
    virtual QVector<int> pagesOf(const QStringList &positions, bool rangeEndpoints = false,
                                 QVector<int> *sourceOrder = nullptr,
                                 std::function<bool()> current = {}) const = 0;
    // The start position of a page and its first words.
    // A continuation starts in the note, but takes its label from the citation.
    virtual QString pageStart(int page, QString *citation = nullptr) const = 0;
    virtual QString pageExcerpt(int page) const = 0;
    virtual WordSelection wordAt(QPoint point) = 0;
    virtual QImage imageAt(QPoint point, const QString &resource = {}) = 0;
    virtual AnnotationPageEdges annotationPageEdges() = 0;
    virtual AnnotationToken annotationTokenAt(QPoint point) = 0;
    virtual AnnotationToken annotationDragTokenAt(QPoint point, const QString &boundary,
                                                  bool start) = 0;
    // Resolves and orders source boundaries without changing pagination or position.
    // `withContext` also reads the surrounding sentence, at most 600 characters.
    virtual TextRange textRange(const QString &start, const QString &end,
                                bool withContext = false) = 0;
    // Indices of source ranges intersecting [start, end), in input order.
    // Invalid, empty and reversed ranges are ignored. Only source endpoints are compared.
    virtual QVector<int> intersectingRanges(const QString &start, const QString &end,
                                            const QVector<QPair<QString, QString>> &ranges) = 0;
    // Crossed boundary edits retain both complete words using wordAt segmentation.
    virtual TextRange annotationRange(const QString &start, const QString &end) = 0;
    // Complete token boundaries preserve explicit punctuation choices when reversed.
    // An equal pair resolves the token at a saved start, or before a saved end.
    virtual TextRange annotationRange(const QString &startTokenStart, const QString &startTokenEnd,
                                      const QString &endTokenStart, const QString &endTokenEnd,
                                      bool endTokenPolicy = false, bool startTokenPolicy = false,
                                      std::function<bool()> current = {}) = 0;
    virtual QVector<PageLink> pageLinks() = 0;
    // With `noteOnly`, the caller only asks whether the link opens a note.
    // A link that is not a note then comes back as a passage without a
    // target, and a chapter that is not loaded stays that way when the link
    // and the markup of its target already give the answer.
    virtual LinkDetails linkDetails(const QString &source, bool preview = true,
                                    const std::function<bool()> &current = {},
                                    LinkLookup lookup = {}) = 0;
    virtual SearchBatch searchPage(const QString &query, int page) = 0;
    // Worker-only, incremental preparation. The cache belongs to this layout.
    virtual bool prepareSearch() = 0;
    virtual SearchBatch searchText(const QString &query, SearchCursor cursor, int maximum,
                                   SearchScope scope = SearchScope::Book,
                                   const QString &origin = {}, bool details = true,
                                   std::function<bool()> current = {}) = 0;
    virtual QVector<SearchHit> searchDetails(QVector<SearchHit> hits, SearchScope scope,
                                             const QString &origin) = 0;
    // Source-only current-page intersection. Does not resolve remote geometry.
    // Returns input indices in order; at most 2000 saved ranges plus one draft.
    virtual QVector<int> visibleRanges(const QVector<QPair<QString, QString>> &ranges) = 0;
    // Check a changing draft without rebuilding the saved-range index.
    virtual bool rangeVisible(const QString &start, const QString &end) = 0;
    // Text selection excludes images. Links also need their image hit regions.
    virtual AnnotationGeometry annotationGeometry(const QString &start, const QString &end) = 0;
    virtual QVector<QRect> rangeRects(const QString &start, const QString &end,
                                      bool includeImages = false) = 0;
    // Bounded saved-range geometry for a preview. Keeps the exact reading bookmark.
    virtual QVector<QVector<QRect>>
    pageRangeRects(int page, const QVector<QPair<QString, QString>> &ranges) = 0;
    virtual bool setChapterMode(bool fast, const appearance::Patch &settings, QSize size,
                                OpeningProgress progress = {},
                                const std::function<bool()> &current = {}) = 0;
    virtual bool applyAppearance(const appearance::Patch &patch, QSize size = {},
                                 OpeningProgress progress = {}) = 0;
    virtual bool style(int pixels, int spacing) = 0;
    virtual bool style(int pixels, int spacing, const QString &face, int margin) = 0;
    virtual bool style(int pixels, int spacing, const QString &face, int margin,
                       const QString &alignment) = 0;
    virtual bool setWeight(int steps) = 0;
    virtual bool setThickness(int steps) = 0;
    virtual bool setHyphenation(const QString &mode) = 0;
    virtual void setDarkMode(bool enabled) = 0;
    virtual void resize(QSize size) = 0;
    virtual QImage image(int page) = 0;
    // The current page or one normal turn beside it, without moving the
    // reading document. An empty image means no preview is available.
    virtual PagePreview previewTurn(int direction,
                                    const QVector<QPair<QString, QString>> &ranges = {},
                                    const std::function<bool()> &current = {},
                                    const QStringList &bookmarkPositions = {},
                                    bool adoptingFullDocument = false) = 0;
    // One screen that starts at the reading position instead of a page break. With
    // stayInChapter, it starts earlier near a chapter's end, so that a full screen stays in
    // the chapter. Without it, the text continues past the chapter to fill the screen.
    virtual QImage imageFromAnchor(bool stayInChapter = true) = 0;
    virtual bool retryImage(int index) = 0;
    virtual bool loadNextImage(const std::function<bool()> &current = {}) = 0;
    // Drop decoded resources and alternate layouts. A retained book can keep
    // the finished page in its normal page cache until the next opening.
    virtual void releaseImages(bool keepCurrentPage = false) = 0;

    // The images on the pages of these positions, such as bookmarks, are the
    // last decoded images to be dropped when memory is short.
    virtual void keepImagesAt(const QStringList &positions) { Q_UNUSED(positions); }

    // Destroys the documents that a page turn or a change of appearance
    // replaced. Their teardown can write the parsed-book cache, so it waits
    // for idle time instead of holding up the turn.
    virtual void releaseRetired() { }

    // Alternate layouts and neighbours still use the old publication lease.
    virtual void dropSideDocuments() { }

    // Compares the cached images of two pages ahead of a turn between them.
    // Cache key of a page's cached image, or 0. Never draws.
    virtual qint64 cachedImageKey(int page) const = 0;
    virtual void prepareDamage(int fromPage, int toPage) = 0;
    // The prepared rectangle for these two images, or false if there is none.
    virtual bool preparedDamage(qint64 fromKey, qint64 toKey, QRect *damage) const = 0;
    virtual int page() const = 0;
    virtual int pages() const = 0;
    // The page numbers of the reading position, each with its state. An
    // engine without a layout of the whole book reports the book values as
    // pending or estimated. Never starts a layout.
    virtual PageInfo pageInfo() const = 0;
    // An engine that has the text of only some spine items says whether
    // the book continues before its first page and after its last page.
    virtual bool continuesBefore() const = 0;
    virtual bool continuesAfter() const = 0;
    // The part of the book before the end of the page, from 0 to 1, as a
    // rough estimate, when the engine has the text of only a part of the
    // book. Negative when the page numbers cover the whole book.
    virtual double bookFraction() const = 0;

    // True when bookFraction() is not negative, without the estimate.
    virtual bool partOfBook() const { return bookFraction() >= 0; }

    // Rough page numbers for an engine with the text of only a part of the
    // book: the page in the book and in the spine item, counted from one,
    // and the pages of each. They come from an estimate of each spine item,
    // corrected by the pages of the text that has a layout. While the user
    // reads forward, the page does not move backward. All zero when the page
    // numbers of the engine cover the whole book.
    struct RoughPages
    {
        int page = 0, pages = 0, itemPage = 0, itemPages = 0;
        // False when the total is counted: every spine item of the book, or
        // every part of the spine item, had a layout.
        bool pagesEstimated = true, itemPagesEstimated = true;
    };

    QJsonObject mainTextMarks;
    // A window can show the current chapter before scanning the rest of the EPUB.
    bool deferOpeningScans = false;

    virtual bool prepareChapterImages(const std::function<bool()> &) { return true; }

    virtual bool mainTextScanPending() const { return false; }

    virtual bool prepareMainTextHints(const std::function<bool()> &) { return true; }

    // Set deferred when a source fragment is temporarily unavailable.
    virtual QString chapterBoundaryPosition(const QVector<ChapterLink> &links, int index,
                                            bool * = nullptr) const
    {
        return links[index].position;
    }

    // Null means unresolved. An empty, non-null end includes the last spine item.
    virtual QString afterChapter(const QVector<ChapterLink> &links, int index,
                                 bool * = nullptr) const
    {
        const int depth = links[index].depth;
        while (++index < links.size())
            if (links[index].depth <= depth && !links[index].position.isEmpty())
                return links[index].position;
        return QStringLiteral("");
    }

    virtual bool validMainTextRange(const QString &first, const QString &after,
                                    bool *deferred = nullptr) const = 0;

    // During frame capture, both saved marks can make the publication defaults unnecessary.
    virtual QPair<QString, QString> mainTextHints(bool /* forFrame */ = false) const { return {}; }

    // Publisher boundaries are source positions, independent of manual marks and layout.
    virtual QJsonObject mainTextHintRecord() const { return {}; }

    virtual RoughPages roughPages() const = 0;

    // The page of the book, counted from one, of each position anywhere in
    // the book: the real page for an engine with a layout of the whole
    // book, and the page from the estimate otherwise, the same number that
    // roughPages() gives for the page on screen. Zero where the page is not
    // known yet, such as before the estimate has a total, and -1 where a
    // position does not resolve. With rangeEndpoints, each odd entry is an
    // exclusive end and names its preceding character. Never lays out text.
    virtual QVector<int> bookPages(const QStringList &positions,
                                   const std::function<bool()> &current = {},
                                   bool rangeEndpoints = false) const = 0;

    // The same pages from a layout of the whole book only: the shown one, or
    // a prepared one that waits to be shown. Empty when there is none, so
    // a caller never gets an estimate. Never lays out text.
    virtual QVector<int> wholeBookPages(const QStringList &positions,
                                        const std::function<bool()> &current = {},
                                        bool rangeEndpoints = false) const
    {
        return partOfBook() ? QVector<int>{} : bookPages(positions, current, rangeEndpoints);
    }

    // Exact pages recoverable from a counted spine map without the whole layout.
    // A start names the first page of its item. An exclusive end names the
    // last page before its item. Unset or unresolved boundaries return -1.
    virtual QVector<int> countedSpineBoundaryPages(const QString &, const QString &) const
    {
        return {};
    }

    // The page count of that layout, or 0 when there is none.
    virtual int wholeBookPageCount() const { return partOfBook() ? 0 : pages(); }

    // Finds the main text and counts its words in that layout ahead of time,
    // so the turn that shows it does not. A part of the book calls this once
    // the layout is ready.
    virtual void prepareWholeBookText(const QString &first, const QString &after,
                                      const std::function<bool()> &current)
    {
        Q_UNUSED(first);
        Q_UNUSED(after);
        Q_UNUSED(current);
    }

    // The contents of that layout, whose positions resolve in it. A part of
    // the book has placeholders for the entries of spine items it has not
    // laid out.
    virtual QVector<ChapterLink> wholeBookChapters() const
    {
        return partOfBook() ? QVector<ChapterLink>{} : chapters();
    }

    // Chapter ticks measured in a layout of the whole book, kept with the
    // saved page estimate so that a book that opens again shows them before
    // it has that layout. `range` names the main text they were measured
    // for. True when ticks, possibly none, were measured for the same range
    // and layout; `ticks` then holds them.
    virtual void rememberWholeBookTicks(const QVector<double> &ticks, const QString &range)
    {
        Q_UNUSED(ticks);
        Q_UNUSED(range);
    }

    virtual bool savedWholeBookTicks(const QString &range, QVector<double> *ticks) const
    {
        Q_UNUSED(range);
        Q_UNUSED(ticks);
        return false;
    }

    // Goes to about `fraction` of the whole book, from 0 to 1. An engine
    // with the text of only a part of the book lays out the text there
    // first.
    virtual bool goToFraction(double fraction) = 0;

    // How long the engine took to load and lay out the spine items or the
    // part of a spine item that it has now. Negative when the engine has the
    // whole book.
    virtual qint64 chapterLoadMilliseconds() const { return -1; }

    // Does a small step of the background work that makes the rough page
    // numbers more precise. Never writes storage. True while work remains.
    virtual bool refinePageEstimate(const std::function<bool()> & = {}) { return false; }

    // Hybrid rendering: one try to build the document of the whole book in
    // the background, beside the part that is shown. The parsed-book cache
    // makes it quick when the book was whole before. `current` false stops
    // the try, and a later call starts again. Ready means that
    // setChapterMode(false, ...) with the same appearance shows that
    // document at once, on the same page. `cachedOnly` gives up as soon as
    // the book has to be parsed: the reader asks that right after a book
    // opens, before the user has settled on an appearance.
    enum class FullDocument { None, Stopped, Ready };

    virtual FullDocument prepareFullDocument(const std::function<bool()> &current,
                                             bool cachedOnly = false)
    {
        Q_UNUSED(current);
        Q_UNUSED(cachedOnly);
        return FullDocument::None;
    }

    // True while a document from prepareFullDocument() waits to be shown.
    virtual bool fullDocumentReady() const { return false; }

    // After a numbered jump, can the prepared layout show the same spread?
    virtual bool prepareMatchingSpread() { return true; }

    // The whole-book screen for an adopting turn. -1 uses the ordinary turn
    // from the adopted position. Set *continues to false if a switch would
    // repeat or skip a column and the turn must stay in the chapter.
    virtual int preparedSpreadTurn(int, bool *continues = nullptr) const
    {
        if (continues)
            *continues = true;
        return -1;
    }

    // Prepares the forward turn that shows the document from
    // prepareFullDocument(): that document goes to the page on screen and
    // draws the page after it, with the changed rectangle against the page
    // on screen, the targets of its links and its place in the contents.
    // Only the hidden document changes. Nothing is drawn on screen and the
    // page on screen stays the same. A turn in the chapter moves the page
    // on screen; the next call prepares again from there. Stops between its
    // steps when `current` is false. The turn does what is left.
    virtual void prepareFullDocumentTurn(const std::function<bool()> &current = {})
    {
        Q_UNUSED(current);
    }

    // True once the build of that document has started.
    virtual bool fullDocumentStarted() const { return false; }

    // True when the last build for the appearance in force gave no usable
    // book. It is not tried again until the appearance changes.
    virtual bool fullDocumentFailed() const { return false; }

    // True when the whole-book layout was declined or aborted because the
    // book exceeds the device's available memory budget and Fast mode
    // fallback is in use.
    virtual bool fullDocumentMemoryLimited() const { return false; }

    // True when the parsed-book cache holds the whole book for the
    // appearance in force, so prepareFullDocument() loads it instead of
    // laying the book out.
    virtual bool wholeBookCached() { return false; }

    // Turns `delta` pages. Past the first or the last page that the engine
    // has, it loads the spine item there and continues. False at an end of
    // the book.
    virtual bool turnInWindow(int delta) = 0;
    // Called after a page is handed over, while the user reads it. An
    // engine that lays out a part of the text at a time prepares the next
    // part here, so that the turn into it does not wait. The page on screen
    // stays the same page.
    // `current` is false once other work waits, such as a tap. Work that
    // the reader does not need yet then stops at once and is dropped.
    virtual void prepareAhead(const std::function<bool()> &current = {}) = 0;
    virtual int fontSize() const = 0;
    virtual int spacing() const = 0;
    virtual int margin() const = 0;
    virtual FontWeightAxis weightAxis() const = 0;
    virtual FontOpticalSizeAxis opticalSizeAxis() const = 0;
    virtual double opticalSize() const = 0;
    virtual bool setOpticalSize(double points) = 0;
    virtual int thickness() const = 0;
    virtual int weight() const = 0;
    virtual QString fontFace() const = 0;
    virtual int embeddedFontCount() const = 0;
    // The face CREngine uses for the text at the reading position. With publisher
    // fonts this is the book's own face, which may be embedded in the book.
    virtual QString textFontFace() const = 0;
    virtual QString alignment() const = 0;
    virtual QSize viewport() const = 0;
    virtual size_t alternateLayoutBytes() const = 0;
    virtual int cachedPages() const = 0;
    virtual QString position() const = 0;
    virtual QString title() const = 0;
    virtual QString author() const = 0;
    // Decodes the embedded or host cover in the requested order, within the
    // requested size and 4 million pixels. Empty means neither is usable.
    virtual QImage coverImage(QSize maximumSize, const QString &preferredPath = {},
                              QString *usedPath = nullptr, bool preferEmbedded = false) const = 0;
    virtual QVector<ChapterLink> landmarks() const = 0;
    virtual QString printedPageLabel(const QString &position, bool exclusiveEnd = false,
                                     bool *deferred = nullptr) = 0;
    virtual QVector<ChapterLink> printedPages() const = 0;
    virtual QVector<ChapterLink> chapters() const = 0;
    virtual void setChapters(QVector<ChapterLink> contents, QVector<ChapterLink> graph) = 0;
    virtual QVector<ChapterLink> chapterGraph() const = 0;
    virtual ChapterSelection chapterSelection(const QVector<ChapterLink> &links) const = 0;
    virtual ChapterProgress chapterProgress() const = 0;

    // The displayed chapter keeps its own page geometry. Page labels can use
    // the prepared whole book before the reader adopts that layout.
    virtual ChapterProgress chapterPageCount(const std::function<bool()> & = {}) const
    {
        return {};
    }

    // The title of the chapter that contains `position`, chosen like the
    // header's chapter. Empty when the book has no usable contents.
    virtual QString chapterTitle(const QString &position) const = 0;

    // Draws `request` in gray: white paper, black ink. Null when the engine
    // cannot draw text samples.
    virtual QImage drawTextSample(const TextSampleRequest &request)
    {
        Q_UNUSED(request);
        return {};
    }

    virtual QJsonObject state() const = 0;
    // state() without the page estimate, which costs more to make. Enough
    // to compare the settings.
    virtual QJsonObject settingsState() const = 0;
};

// Creates the Blaze adapter used by the reader.
std::unique_ptr<Engine> createEngine(EngineFontInputs fonts);

// 1 (Fast) and 2 (Hybrid) open chapters. Only Hybrid expects a second
// whole-book pass. 0 opens the whole book immediately.
// The application sets it through renderingMode in reading/rendering_mode.h.
// -1, the default, leaves the choice to the environment.
void setChapterModeOverride(int mode);
} // namespace kobalt
