#pragma once
#include "settings/typography.h"
#include "publication/location.h"
#include "publication/whole_book_memory.h"
#include "publication/opening_result.h"
#include "model/chapter.h"
#include "assets/font_catalog.h"
#include <QByteArray>
#include <QImage>
#include <QJsonObject>
#include <QMap>
#include <QPair>
#include <QRect>
#include <QSet>
#include "publication/resource_cache.h"
#include "platform/api/position_codec.h"
#include "engine/engine.h"
#include "engine/links.h"
#include "engine/types.h"
#include "engine/word_counts.h"
#include "support/reading_density.h"
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>
#include <vector>
#include <functional>
#include <utility>
#include <tuple>

class QThread;
class ldomXPointer;
class ldomXPointerEx;
class ldomXRange;
struct ldomNode;

namespace kobalt {
class ColumnView;
struct PageEstimateFraction;

namespace nickel {
class NickelPositionCodec;
struct NativePositionCache;
} // namespace nickel

struct EpubCfiCache;
struct OpenBook;
struct ReaderSource;
struct PageEstimateLayout;
class PageMap;

// All engine calls stay on one owning thread. Images own their pixels.
class EngineDocument final : public Engine
{
public:
    explicit EngineDocument(EngineFontInputs fonts);
    ~EngineDocument() override;

    const char *name() const override { return "crengine"; }

    bool initializeFonts() override;
    void prepareLayoutFonts() override;
    QStringList fontFaces() override;
    QVector<ReadingFont> fontCatalog() override;

    const EngineFontInputs &fontInputs() const override { return fonts_; }

    static bool supportedArchive(const QByteArray &bytes, QString *error,
                                 QSet<QString> *skippedFonts = nullptr);
    // The format of new page images in this process: Format_RGB32 (the
    // default) or Format_RGBX8888. Choose the one that the screen's backing
    // store can take without converting pixels. Pages drawn earlier keep
    // their format. Qt before 5.9 cannot reinterpret an image and keeps RGB32.
    static void setPageFormat(QImage::Format format);
    bool open(QByteArray bytes, QSize size, const QJsonObject &saved, QString *error,
              OpeningProgress progress = {}) override;
    bool openResources(std::shared_ptr<ResourceCache> resources, const QMap<QString, qint64> &sizes,
                       QSize size, const QJsonObject &saved, QString *error,
                       OpeningProgress progress = {}, OpeningResult *result = nullptr,
                       std::function<void()> coverReady = {}, std::function<void()> cacheReady = {},
                       std::function<bool()> cancelled = {}) override;
    bool rebindResources(const std::shared_ptr<ResourceCache> &resources,
                         const QMap<QString, qint64> &sizes) override;
    // Set before opening. CREngine keeps parsed books and their pages in
    // `directory`, keyed by the publication fingerprint and by `policy`, which
    // changes with the code that builds the parsed book. An empty directory
    // or fingerprint opens without the cache.
    void setDocumentCache(QString directory, QByteArray fingerprint, QByteArray policy,
                          qint64 bytes) override;

    // Set before opening. Previews inherit these bytes from their source document.
    void setUserStyleSheet(QByteArray css) override { userStyleSheet_ = std::move(css); }

    const QByteArray &userStyleSheet() const override { return userStyleSheet_; }

    // The last opening restored the parsed book from the cache without
    // reading its text from the publication.
    bool openedFromCache() const override { return openedFromCache_; }

    // Writes the parsed book and its pages to the cache, for the next opening.
    bool saveDocumentCache() override;
    bool saveDocumentCacheStep(int milliseconds) override;
    bool removeDocumentCache(bool allBooks) override;
    // Shared count, on the owning engine thread. Populates the Stats graph
    // from source anchors. Counts visible source text once, including
    // non-linear spine fragments; excludes SVG and ruby annotation text.
    // Cancellation discards the result. Completed counts use document-cache
    // properties, so reflow and cached reopening do not scan text again.
    DocumentWordCounts wordCounts(std::function<bool()> current = {}) override;

    WordRange mainWordRange(const QString &first, const QString &after,
                            const std::function<bool()> &current) override;

    qint64 totalWords() const override { return totalWords_; }

    QString resourceError() const override;
    bool resourcesCancelled() const override;
    QJsonObject resourceStats() const override;
    bool openPreview(Engine &source, QSize size, QString *error,
                     const appearance::Patch &fontEdit = {}) override;
    bool go(int page) override;
    // The page that `delta` page turns from `from` reach. When hiding is enabled,
    // skip other non-linear sections. Returns `from` at either end.
    int turnTarget(int from, int delta) const override;
    bool goTo(const QString &position, const QString &noteReference = {}) override;
    // Local screen holding a saved note character at the specified citation.
    int continuationPage(const QString &position, const QString &reference) const override;
    OpeningResult restoreSavedPosition(const QString &position,
                                       const QString &noteReference = {}) override;
    QString platformPosition(const PositionCodec &codec, QString *error) const override;
    bool goToPlatform(const PositionCodec &codec, const QString &location, QString *error) override;
    // Resolve a point CFI against the original EPUB and the loaded engine document.
    QString currentEpubCfi(const QString &path = {}) const;
    QString epubCfiAnchor(const QString &cfi, const QString &expectedPath, bool chapterOnly) const;
    // With a codec, an unknown anchor opens its chapter and an unknown chapter
    // opens the book. Without one, leave the position unchanged and report
    // Unavailable. *error explains why the exact position was not used.
    PositionTarget goToPlatformNearest(const PositionCodec &codec, const QString &location,
                                       QString *error) override;
    // Negative is before the current source anchor; positive is beyond it.
    int comparePosition(const QString &position, QString *error) const override;
    int describePosition(const QString &position, QString *chapter, int *page, QString *error,
                         const std::function<bool()> &current) override;
    int comparePlatformPosition(const PositionCodec &codec, const QString &location,
                                QString *error) override;
    // The shared location of an engine position. False when the position is
    // not in a spine item or is in generated content. *exact is false when
    // the location is the nearest one that the source has, for example for
    // a position inside whitespace.
    bool locationOf(const QString &position, Location *location,
                    bool *exact = nullptr) const override;
    // The engine position of a shared location, or empty when unresolved.
    QString positionOf(const Location &location, Restoration *restoration = nullptr) const override;
    // The page of each position in the current layout, or -1 where a
    // position no longer resolves.
    QVector<int> pagesOf(const QStringList &positions, bool rangeEndpoints = false,
                         QVector<int> *sourceOrder = nullptr,
                         std::function<bool()> current = {}) const override;
    // The start position of a page and its first words.
    QString pageStart(int page, QString *citation = nullptr) const override;
    QString pageExcerpt(int page) const override;
    WordSelection wordAt(QPoint point) override;
    QImage imageAt(QPoint point, const QString &resource = {}) override;
    AnnotationPageEdges annotationPageEdges() override;
    AnnotationToken annotationTokenAt(QPoint point) override;
    AnnotationToken annotationDragTokenAt(QPoint point, const QString &boundary,
                                          bool start) override;
    // Resolves and orders source boundaries without changing pagination or position.
    // `withContext` also reads the surrounding sentence, at most 600 characters.
    TextRange textRange(const QString &start, const QString &end,
                        bool withContext = false) override;
    // Indices of source ranges intersecting [start, end), in input order.
    // Invalid, empty and reversed ranges are ignored. Only source endpoints are compared.
    QVector<int> intersectingRanges(const QString &start, const QString &end,
                                    const QVector<QPair<QString, QString>> &ranges) override;
    // Crossed boundary edits retain both complete words using wordAt segmentation.
    TextRange annotationRange(const QString &start, const QString &end) override;
    // Complete token boundaries preserve explicit punctuation choices when reversed.
    // An equal pair resolves the token at a saved start, or before a saved end.
    TextRange annotationRange(const QString &startTokenStart, const QString &startTokenEnd,
                              const QString &endTokenStart, const QString &endTokenEnd,
                              bool endTokenPolicy = false, bool startTokenPolicy = false,
                              std::function<bool()> current = {}) override;
    QVector<PageLink> pageLinks() override;
    LinkDetails linkDetails(const QString &source, bool preview = true,
                            const std::function<bool()> &current = {},
                            LinkLookup lookup = {}) override;
    SearchBatch searchPage(const QString &query, int page) override;
    // Worker-only, incremental preparation. The cache belongs to this layout.
    bool prepareSearch() override;
    SearchBatch searchText(const QString &query, SearchCursor cursor, int maximum,
                           SearchScope scope = SearchScope::Book, const QString &origin = {},
                           bool details = true, std::function<bool()> current = {}) override;
    QVector<SearchHit> searchDetails(QVector<SearchHit> hits, SearchScope scope,
                                     const QString &origin) override;

    // Source-only current-page intersection. Does not resolve remote geometry.
    // Returns input indices in order; at most 2000 saved ranges plus one draft.
    QVector<int> visibleRanges(const QVector<QPair<QString, QString>> &ranges) override;
    // Check a changing draft without rebuilding the saved-range index.
    bool rangeVisible(const QString &start, const QString &end) override;
    // Text selection excludes images. Links also need their image hit regions.
    AnnotationGeometry annotationGeometry(const QString &start, const QString &end) override;
    QVector<QRect> rangeRects(const QString &start, const QString &end,
                              bool includeImages = false) override;
    // Bounded saved-range geometry for a preview. Keeps the exact reading bookmark.
    QVector<QVector<QRect>> pageRangeRects(int page,
                                           const QVector<QPair<QString, QString>> &ranges) override;
    bool setChapterMode(bool fast, const appearance::Patch &settings, QSize size,
                        OpeningProgress progress = {},
                        const std::function<bool()> &current = {}) override;
    bool applyAppearance(const appearance::Patch &patch, QSize size = {},
                         OpeningProgress progress = {}) override;
    // With the koblaze fork only, experimental. Loads the book again with
    // the text of the spine items from `first` to `last` only, counted from
    // zero in spine order. A negative `first` loads the whole book. Keeps
    // the settings. The reading position is kept when it is in the window.
    bool showSpineItems(int first, int last, QString *error = nullptr);
    // The paths of the spine items in spine order, and the index of the
    // spine item of a position, or -1.
    QStringList spineItems() const;
    QStringList spineLocationNames() const;
    bool validMainTextRange(const QString &first, const QString &after,
                            bool *deferred = nullptr) const override;
    QPair<QString, QString> mainTextHints(bool forFrame = false) const override;
    bool mainTextScanPending() const override;
    bool prepareChapterImages(const std::function<bool()> &current) override;
    bool prepareMainTextHints(const std::function<bool()> &current) override;
    QJsonObject mainTextHintRecord() const override;
    QString chapterBoundaryPosition(const QVector<ChapterLink> &links, int index,
                                    bool *deferred = nullptr) const override;
    QString afterChapter(const QVector<ChapterLink> &links, int index,
                         bool *deferred = nullptr) const override;
    int spineItemOf(const QString &position) const;
    // Turns `delta` pages. At an edge of the window it loads the next or the
    // previous spine item with its neighbors and continues there. False at
    // either end of the book. Without a window this is a plain page turn.
    bool turnInWindow(int delta) override;
    void prepareAhead(const std::function<bool()> &current = {}) override;

    bool continuesBefore() const override
    {
        return windowFirst_ >= 0 && (sliceFirst_ > 0 || adjacentSpineItem(-1) >= 0);
    }

    double bookFraction() const override;

    bool partOfBook() const override { return windowFirst_ >= 0 && spineItemCount_ > 0; }

    RoughPages roughPages() const override;
    QVector<int> wholeBookPages(const QStringList &positions,
                                const std::function<bool()> &current = {},
                                bool rangeEndpoints = false) const override;
    QVector<int> countedSpineBoundaryPages(const QString &first,
                                           const QString &after) const override;
    int wholeBookPageCount() const override;
    QVector<ChapterLink> wholeBookChapters() const override;
    void prepareWholeBookText(const QString &first, const QString &after,
                              const std::function<bool()> &current) override;
    void rememberWholeBookTicks(const QVector<double> &ticks, const QString &range) override;
    bool savedWholeBookTicks(const QString &range, QVector<double> *ticks) const override;
    QVector<int> bookPages(const QStringList &positions, const std::function<bool()> &current = {},
                           bool rangeEndpoints = false) const override;
    bool goToFraction(double fraction) override;
    qint64 chapterLoadMilliseconds() const override;
    bool refinePageEstimate(const std::function<bool()> &current = {}) override;
    FullDocument prepareFullDocument(const std::function<bool()> &current,
                                     bool cachedOnly = false) override;
    // Both are for the settings and the page size in force. A document or
    // a build for other settings is dropped by the next prepareFullDocument()
    // and counts as nothing here.
    bool fullDocumentReady() const override;
    bool prepareMatchingSpread() override;
    int preparedSpreadTurn(int direction, bool *continues = nullptr) const override;
    void prepareFullDocumentTurn(const std::function<bool()> &current = {}) override;
    bool fullDocumentStarted() const override;

    bool fullDocumentFailed() const override { return !fullFailed_.isEmpty(); }

    bool fullDocumentMemoryLimited() const override
    {
        return !fullFailed_.isEmpty() && fullMemoryLimited_;
    }

    bool wholeBookCached() override;

    bool continuesAfter() const override
    {
        return windowFirst_ >= 0
                && ((slices() && sliceEnd_ < spineItemText()) || adjacentSpineItem(1) >= 0);
    }

    // With the koblaze fork only, experimental. A spine item that is shown
    // alone is laid out in slices of about `pages` pages of text. A slice can
    // grow to reach a distant position or find a page to end on. Zero lays
    // out a spine item as a whole. Takes effect when a spine item is shown.
    void setChapterSlices(int pages)
    {
        pages = qMax(0, pages);
        if (pages != slicePages_) {
            slicePages_ = pages;
            sliceExtra_ = 0;
            sliceTarget_ = -1;
        }
    }

    // With the koblaze fork only. `interrupt` is asked after each block of
    // text while applyAppearance() lays out the book. When it returns true,
    // the layout stops, applyAppearance() returns false and
    // layoutInterrupted() is true. The book then has no valid layout until
    // resumeLayout() succeeds. With stock CREngine the layout always
    // finishes.
    void setLayoutInterrupt(std::function<bool()> interrupt) { interrupt_ = std::move(interrupt); }

    bool layoutInterrupted() const { return layoutInterrupted_; }

    // Lays out the book again after an interrupt and returns to the
    // reading position.
    bool resumeLayout();
    bool style(int pixels, int spacing) override;
    bool style(int pixels, int spacing, const QString &face, int margin) override;
    bool style(int pixels, int spacing, const QString &face, int margin,
               const QString &alignment) override;
    bool setWeight(int steps) override;
    bool setThickness(int steps) override;
    bool setHyphenation(const QString &mode) override;
    void setDarkMode(bool enabled) override;
    void resize(QSize size) override;
    QImage image(int page) override;
    PagePreview previewTurn(int direction, const QVector<QPair<QString, QString>> &ranges = {},
                            const std::function<bool()> &current = {},
                            const QStringList &bookmarkPositions = {},
                            bool adoptingFullDocument = false) override;
    // One screen that starts at the reading position instead of a page break. With
    // stayInChapter, it starts earlier near a chapter's end, so that a full screen stays in
    // the chapter. Without it, the text continues past the chapter to fill the screen.
    QImage imageFromAnchor(bool stayInChapter = true) override;
    bool retryImage(int index) override;
    bool loadNextImage(const std::function<bool()> &current = {}) override;
    void releaseImages(bool keepCurrentPage = false) override;
    void keepImagesAt(const QStringList &positions) override;
    // The resource names of the images on these screens of this document, as
    // pagesOf() numbers them: every column of a two-column screen.
    QSet<QString> imagesOnPages(const QVector<int> &pages);
    void releaseRetired() override;
    void dropSideDocuments() override;

    // Compares the cached images of two pages ahead of a turn between them.
    // Cache key of a page's cached image, or 0. Never draws.
    qint64 cachedImageKey(int page) const override { return cache_.value(page).cacheKey(); }

    void prepareDamage(int fromPage, int toPage) override;
    // The prepared rectangle for these two images, or false if there is none.
    bool preparedDamage(qint64 fromKey, qint64 toKey, QRect *damage) const override;
    int page() const override;
    int pages() const override;
    PageInfo pageInfo() const override;

    int fontSize() const override { return pixels_; }

    int spacing() const override { return spacing_; }

    int margin() const override { return margin_; }

    FontWeightAxis weightAxis() const override;
    FontOpticalSizeAxis opticalSizeAxis() const override;

    double opticalSize() const override { return opticalSize_; }

    bool setOpticalSize(double points) override;

    int thickness() const override { return weight_; }

    int weight() const override { return weightAxis().available() ? axisWeight_ : weight_; }

    QString fontFace() const override { return face_; }

    int embeddedFontCount() const override;
    // The face CREngine uses for the text at the reading position. With publisher
    // fonts this is the book's own face, which may be embedded in the book.
    QString textFontFace() const override;

    QString alignment() const override { return alignment_; }

    QSize viewport() const override { return size_; }

    // One alternate viewport, released with an idle book or changed typography.
    static constexpr size_t maxAlternateLayoutBytes = 4 * 1024 * 1024;
    size_t alternateLayoutBytes() const override;

    int cachedPages() const override { return cache_.size(); }

    QString position() const override;
    QString title() const override;
    QString author() const override;
    // Decodes the embedded or host cover in the requested order, within the
    // requested size and 4 million pixels. Empty means neither is usable.
    QImage coverImage(QSize maximumSize, const QString &preferredPath = {},
                      QString *usedPath = nullptr, bool preferEmbedded = false) const override;
    QVector<ChapterLink> landmarks() const override;
    QString printedPageLabel(const QString &position, bool exclusiveEnd = false,
                             bool *deferred = nullptr) override;
    QVector<ChapterLink> printedPages() const override;
    QVector<ChapterLink> chapters() const override;
    bool goToChapter(int index, const QString &position) override;
    void setChapters(QVector<ChapterLink> contents, QVector<ChapterLink> graph) override;
    QVector<ChapterLink> chapterGraph() const override;
    ChapterSelection chapterSelection(const QVector<ChapterLink> &links) const override;
    ChapterProgress chapterProgress() const override;
    ChapterProgress chapterPageCount(const std::function<bool()> &current = {}) const override;
    // The title of the chapter that contains `position`, chosen like the
    // header's chapter. Empty when the book has no usable contents.
    QString chapterTitle(const QString &position) const override;
    QImage drawTextSample(const TextSampleRequest &request) override;
    QJsonObject state() const override;
    QJsonObject settingsState() const override;

private:
    void restoreMainTextHints(const QJsonObject &record);
    bool ensureBoundaryToc() const;
    bool resolveTocFragments(int item) const;
    enum class AppearanceAction { Validate, Apply };
    bool updateAppearance(const appearance::Patch &patch, QSize size, OpeningProgress progress,
                          AppearanceAction action);

    const QString &chapterAnchor() const
    {
        return noteReference_.isEmpty() ? anchor_ : noteReference_;
    }

    // Sets the current and next entries of `links` around `position`.
    ChapterSelection chapterAround(const QVector<ChapterLink> &links,
                                   const QString &position) const;
    // The same for one exact place in the source.
    ChapterSelection chapterAt(const QVector<ChapterLink> &links,
                               const ldomXPointerEx &current) const;
    int chapterEndPage(const QVector<ChapterLink> &links, int next) const;
    ChapterSelection chapterSelectionAt(const QVector<ChapterLink> &links, const QString &position,
                                        int page) const;
    ChapterProgress chapterProgressAt(const QString &position, int page) const;
    QString linkDestination(ldomNode *target);
    void markKoboLinkDecorations();
    enum class PageNoteLayout { Chapters, WholeBook, Interrupted };
    PageNoteLayout pageNoteLayout();
    void markPageNotes();
    EngineFontInputs fonts_;
    mutable std::shared_ptr<EpubCfiCache> epubCfi_;
    friend class nickel::NickelPositionCodec;
    // The chapter files that NickelPositionCodec parsed last, released with
    // this document.
    mutable std::shared_ptr<nickel::NativePositionCache> nativePositions_;
    std::shared_ptr<ReaderSource> source_;
    // A replacement reads fresh resources but belongs to the same book.
    // Consumed by openSource(), before it touches the embedded font cache.
    std::shared_ptr<OpenBook> openingBook_;
    int openingBodyFontSize_ = -1;
    QJsonObject openingTimes_;
    std::unique_ptr<ColumnView> engine_;
    struct SearchText;
    std::shared_ptr<SearchText> searchText_;
    QString decodePosition(const PositionCodec &codec, const QString &location, QString *error);
    // The search in the text that this document has.
    SearchBatch searchLoaded(const QString &query, SearchCursor cursor, int maximum,
                             SearchScope scope, bool details,
                             const std::function<bool()> &current = {});
    QVector<SearchHit> searchDetailsLoaded(QVector<SearchHit> hits, SearchScope scope);
    // In chapter mode: the document that has the text of spine item `item`,
    // this one, the one opened ahead, or a new one opened ahead. Null when
    // it cannot open.
    EngineDocument *documentFor(int item, const std::function<bool()> &current = {});
    // False when the plain text of spine item `item` cannot contain `query`.
    // It can say true where the engine finds nothing.
    bool mayContain(int item, const QString &pattern) const;
    void labelChapterHit(SearchHit &hit) const;
    // The estimated page of the book that shows `position`, counted from
    // zero, from the page map. -1 until the map covers every spine item, or
    // when this document does not have the text of `position`.
    int estimatedBookPage(const QString &position) const;
    void ensureSearchText();

    struct SearchBounds
    {
        QString lower, upper;
        bool valid = false;
    };

    SearchBounds searchBounds(SearchScope scope, const QString &origin,
                              const std::function<bool()> &current = {});
    bool setSearchBounds(const SearchBounds &bounds);
    struct SourceIndex;
    friend struct ReaderSourceIndexProbe;
    friend struct DocumentCacheProbe;
    friend struct ReaderFootnoteProbe;
    friend struct ReaderFigureProbe;
    friend struct ReaderLocationProbe;
    mutable std::shared_ptr<SourceIndex> sourceIndex_;
    std::shared_ptr<SourceIndex> sourceIndex(const QStringList &positions,
                                             const std::function<bool()> &current = {}) const;
    EngineDocument *textDocument(int item);
    QVector<int> textOrder(const QString &anchor);
    bool validSelectionEndpoint(const QString &anchor);
    QPair<QString, QString> visibleEndpoints(const QString &start, const QString &end,
                                             bool validate = true);
    void appendRangeRects(ldomXRange &range, bool includeImages, QVector<QRect> &result);
    std::shared_ptr<SourceIndex> sourceRanges(const QVector<QPair<QString, QString>> &ranges) const;
    QPair<int, qint64> sourceIndexUsage() const;
    int columns_ = 1, columnSpacing_ = readingPixels(60), columnSpacingPercent_ = 0;
    bool twoColumnsLandscape_ = false, chapterStartsSpread_ = false;
    QSize size_;
    QString anchor_;
    // On a note continuation, anchor_ is the character in the note and this
    // is the body passage that distinguishes repeated citations.
    QString noteReference_;
    // A turn follows the displayed page. A jump or restored bookmark follows
    // the requested passage, even when it is halfway down that page.
    bool pageAnchor_ = false;
    QString fontResizePosition() const;
    std::function<bool()> interrupt_;
    bool layoutInterrupted_ = false;
    // The spine items that have their text, or -1 for the whole book.
    mutable QStringList spineNames_, spineLocations_;
    mutable QVector<int> spineOccurrences_;
    mutable QVector<ChapterLink> printedPages_, landmarks_;
    mutable QMap<int, QVector<int>> printedBySpine_;
    mutable QHash<int, QVector<int>> orderedPrintedMarkers_;
    int windowFirst_ = -1, windowLast_ = -1, spineItemCount_ = 0;
    // Keep traversed group boundaries after their rendered documents are evicted.
    mutable QMap<int, int> visitedUnits_;
    mutable quint64 visitedSource_ = 0;
    mutable qint64 visitedBudget_ = -1;
    // The pages of text in one slice, and the characters of the spine item
    // before the slice that has a layout.
    int slicePages_ = 0, sliceFirst_ = 0;
    // The characters of the spine item before the end of the slice. A slice
    // ends where a page starts with a new block, so that the next slice
    // continues on a full page. Extra text is laid out to find that page;
    // visiblePages_ is the number of pages before it, or 0 for all.
    int sliceEnd_ = 0, visiblePages_ = 0;
    // The end of a slice that must stop at the start of the slice after
    // it, when the reader goes backward without a recorded start.
    int sliceForcedEnd_ = 0;
    // How many times more extra text the layout takes, after a search that
    // found no clean end, and whether the last search found one.
    int sliceExtra_ = 0;
    // The place that the slice was laid out to reach, in characters of the
    // spine item, or -1. One layout then reaches a place far in the spine
    // item, instead of one slice after the other.
    int sliceTarget_ = -1;
    // Where the first line of the slice's first page starts below the top
    // of that page in the layout that cut the slice before it, or -1. The
    // same for the page that starts the next slice. Whether the slice
    // keeps the margin above its first block at the top of its first page:
    // see layoutSlice().
    int sliceTop_ = -1, sliceEndTop_ = -1;
    bool sliceKeepsMargin_ = true;
    bool sliceCut_ = true;
    bool sliceLookAheadHidden_ = false;
    // The characters that are laid out from the start of the slice.
    int sliceReach() const;
    // Finds the end of the slice again after sliceExtra_ grew, and returns
    // true, when the layout on screen already has every block up to there.
    bool keepsLayoutAtNewEnd();

    // The starts of the slices that the reader passed going forward, so
    // that going backward shows the same pages.
    // Going back lays out the slice up to the page that was left, so it does
    // not repeat the shorter layouts that failed to find a break.
    struct SliceStart
    {
        int first = 0, top = -1;
    };

    QVector<SliceStart> sliceHistory_;

    // A page that starts a block: a slice can start there. Its first
    // character and the top of its text, as in SliceStart.
    struct SliceRestart
    {
        int page = 0, first = 0, top = -1;
    };

    // The last such page from `below` down, over at most `pages` pages.
    SliceRestart sliceRestart(int below, int pages) const;
    // Records where the slices start before the next one, which starts at
    // `page` with the character `first`.
    void leaveSlice(int page, int first);
    // The same starts for the page map, which takes them when the next slice
    // has its layout, and the start of the slice that their pages count from.
    QVector<SliceRestart> slicePlaces_;
    int slicePlacesFrom_ = 0;
    // Lays out the slice before this one, up to and with the page `shown` of
    // this one. `edge` is the page there that starts this slice, or -1.
    bool layoutSliceBefore(int shown, int *edge);

    // True on the extra pages after the end of the slice. They are the
    // first pages of the next slice.
    bool pastSliceEnd() const { return slices() && visiblePages_ > 0 && page() >= visiblePages_; }

    // Lays out the next slice and stays on the same page of text. With
    // `current`, the layout stops when that says other work waits: the
    // slice that was shown comes back, with its pages.
    bool enterNextSlice(const std::function<bool()> &current = {});
    // The same for the slice before, when the reader goes back.
    bool enterPreviousSlice(const std::function<bool()> &current);
    bool replaceSlice(const std::function<bool()> &current, const std::function<bool()> &layout);
    // The direction of the turn that reached this page, or 0 after a jump.
    int lastTurn_ = 0;
    // Shows the slice that starts at `start` again, or the one after it that
    // has the place `before`.
    bool showSliceFrom(const SliceStart &start, int before);
    // How many pages after the start of the slice before it the last slice
    // started.
    int sliceMoved_ = 0;
    // Set while a slice is laid out ahead: true stops that layout.
    std::function<bool()> sliceInterrupt_;
    // Set while a slice is replaced: the old one can still come back.
    bool replacingSlice_ = false;
    // Native comparisons can opt into private geometry on one styled tree.
    // Keep the existing snapshot until device memory and latency are known.
    size_t sliceCandidateBytes_ = 0;
    // Finds the end of the slice after a layout. With `searched`, the pages
    // are those of the last search, which found none to end the slice at.
    void cutSlice(bool searched = false);
    // Lays out the next slice. With `target`, the layout reaches that place
    // where it can. With `shown`, the slice has that page of this one.
    bool advanceSlice(int target = -1, int shown = -1);
    // True when the page starts with the first text of a block.
    bool pageStartsBlock(int page, int *before) const;
    // How far below the top of the page its first text starts, or -1.
    int pageTextTop(int page) const;
    static bool lastCharacterExtendsBelow(ldomXPointerEx text, int top);
    // True when something before `block` shows on the page: the last line
    // of the text before it, or a block without text.
    bool earlierContentOnPage(ldomNode *block, int page) const;
    // True when the spine item of `node` is in the window. The fragment of a
    // spine item outside the window has no layout, but it still has a
    // rectangle at the end of the layout, which gives the last page.
    bool inWindow(ldomNode *node) const;
    // True when a contents entry can be ordered against a position: it has a
    // page, or it is outside the window or the slice.
    bool hasChapterPlace(const ChapterLink &link, const ldomXPointerEx &pointer) const;

    // True when the one spine item of the window is laid out in slices.
    bool slices() const
    {
        return slicePages_ > 0 && windowFirst_ >= 0 && windowFirst_ == windowLast_;
    }

    // The characters of text in one slice, for the current font and page.
    int sliceSize() const;
    int textHeight() const;
    void resizePage();
    // Asks for a new layout of the document for another slice.
    void relayout();
    // One neighbouring unit, prepared in the background or retained after
    // a crossing. Swapping it with the current unit keeps at most one spare
    // document. `aheadSettings_` and `aheadSize_` are what it
    // was opened with: after a change of settings it is not used.
    std::unique_ptr<EngineDocument> ahead_;
    // The build of the document of the whole book. It runs on its own
    // thread, but never while this thread uses the engine: the two hand the
    // engine to each other. A page turn parks the build at its next stop
    // check, and the next quiet moment lets it go on from there, so that no
    // work is lost.
    FullDocument prepareFullDocumentWith(const std::function<bool()> &current, bool cachedOnly,
                                         void (*start)(QThread *));
    void discardStaleBuilds(const QString &key);
    bool makeRoomForBuild(bool starting);
    bool startFullBuild(const QString &key, void (*start)(QThread *));
    FullDocument finishFullBuild(const QString &key);
    struct FullBuild;
    std::shared_ptr<FullBuild> building_;
    // The document of the whole book that prepareFullDocument() built, with
    // the page it was built for. `fullFailed_` holds the page for which the
    // whole book did not open, so that it is not tried again.
    std::unique_ptr<EngineDocument> full_;
    // The document of the whole book that was shown before a change of the
    // page size alone, with the appearance it was laid out for. The next
    // build lays out this document for the new page size and does not open
    // the book again, so the document keeps the layout of the old page size
    // as its alternate layout.
    std::unique_ptr<EngineDocument> resized_;
    QString resizedKey_;
    // Documents that this one replaced, until releaseRetired().
    std::vector<std::unique_ptr<EngineDocument>> retired_;
    // Gives `next`, another document of this book, what the page estimate,
    // search and links learned about the text. None of it depends on the
    // layout, so a change of appearance does not measure the book again.
    void carryBoundaries(EngineDocument &next) const;
    void carryTextKnowledge(EngineDocument &next) const;
    // Keeps `old`, which this document replaced, for releaseRetired().
    void retire(std::unique_ptr<EngineDocument> old);
    QString fullKey_, fullFailed_;
    bool fullMemoryLimited_ = false;
    // The layout whose build ran out of memory once, and got another try
    // after its decoded images were dropped.
    QString memoryRetried_;
    // Set while setChapterMode() applies an edit to the chapters because the
    // whole book does not fit in memory.
    bool wholeBookDeclined_ = false;
    // Whether the last openSource() of this document finished. A failed or
    // interrupted opening can leave a document without its markers.
    bool opened_ = false;
    // Whether the parsed-book cache has a file for this book and appearance.
    bool hasParsedCopy() const;
    // The page for which the parsed-book cache had no usable document.
    QString fullUncached_;
    // The appearance that wholeBookCached() last checked, and its answer.
    // Saving the book clears it.
    QString cachedCopyKey_;
    bool cachedCopy_ = false;
    QSize fullSize_;

    // Documents of other units that stay in memory after
    // the reader left them, so that a jump there needs no new load. Their
    // spine items hold at most `keptUnitBytes` bytes together. Over that,
    // the unit farthest from the page goes.
    struct KeptUnit
    {
        int first = -1;
        QJsonObject settings;
        QSize size;
        qint64 bytes = 0;
        std::unique_ptr<EngineDocument> document;
    };

    std::vector<KeptUnit> kept_;
    // Search and link previews can open another chapter while the next turn keeps its layout.
    KeptUnit lookupUnit_;
    EngineDocument *openLookupUnit(int item, const std::function<bool()> &current, int last = -1,
                                   bool borrowAhead = true);
    std::unique_ptr<EngineDocument> loadUnit(int first, const QJsonObject &settings,
                                             const std::function<bool()> &current, QString *error);
    void keepUnit(std::unique_ptr<EngineDocument> document, const QJsonObject &settings,
                  QSize size);
    // The kept document of the unit that starts at `first`, when it was
    // opened with `settings` for the page of this document.
    std::unique_ptr<EngineDocument> takeKept(int first, const QJsonObject &settings);
    // Opens another document of the same book with `settings`. Null when it
    // cannot open or `current` stops it.
    std::unique_ptr<EngineDocument> openSide(const QJsonObject &settings,
                                             const std::function<bool()> &current, QString *error);
    int aheadItem_ = -1;
    QJsonObject aheadSettings_;
    QSize aheadSize_;
    // The settings that open the window of spine items `first` to `last`.
    QJsonObject windowSettings(int first, int last) const;
    // Opens the next spine item in `ahead_` when the reader is in the last
    // slice.
    void prepareNextItem(const std::function<bool()> &current);
    void preparePreviousItem(const std::function<bool()> &current);
    bool matchesAhead(int first, int last) const;
    bool canPreviewAhead(int direction) const;
    const QVector<bool> &nonLinearSpineItems() const;
    int adjacentSpineItem(int direction) const;
    QPair<int, int> neighbouringUnit(int item, int direction) const;
    // Opens the unit that starts at spine item `item` in `ahead_`, or keeps
    // it when it is open there. The reader can then show it without a new
    // load. Also used to read a spine item that is not shown, such as the
    // target of a link. Null when it cannot open or `current` stops it.
    EngineDocument *openAhead(int item, const std::function<bool()> &current = {}, int last = -1,
                              QString *error = nullptr);
    // Set in a document that is opened ahead: true stops its layout.
    std::function<bool()> openInterrupt_;
    // Makes `ahead_` the document that is shown. False when it is not the
    // spine item `item` or its settings differ.
    bool adoptAhead(int first, int last);
    // A unit of work: the spine items that are loaded together. A long
    // spine item is a unit by itself and is laid out in slices. Short
    // ones that follow each other are one unit, up to about the text of
    // one slice, so that a book of many short chapters does not load a
    // document for each of them. unitFrom() starts a unit at `item`,
    // unitUntil() ends one there. Each spine item starts on a new page, so
    // the units do not change the pages.
    QPair<int, int> unitFrom(int item) const;
    QPair<int, int> unitUntil(int item) const;
    // Where a unit without pages gets a spine item added: after it, or
    // before it when the reader goes backward.
    int emptyUnitDirection_ = 1;
    // Loads the unit after or before the one that is shown.
    bool showNextUnit();
    bool showPreviousUnit();
    // The size in bytes of each spine item, from the directory of the
    // archive: nothing is read for it.
    const QVector<qint64> &spineBytes() const;
    // The bytes of spine items that make one unit.
    qint64 unitBudget() const;
    // For adoptAhead() only.
    EngineDocument &operator=(EngineDocument &&) = default;
    // The characters of the spine item, as the engine counts them.
    int spineItemText() const;
    // The characters of the spine item before a position, or -1.
    int textBefore(const QString &position) const;
    static int textBefore(const ldomXPointer &pointer);
    static int textBeforeBlock(ldomNode *block);
    // Gives the slice to the engine before a layout.
    void applySlice();
    // Lays out more of the slice until it ends at a page that starts a
    // block. False when the layout was stopped.
    bool extendSlice();
    // The page for the page estimate, and the map with the spine items and
    // this page.
    PageEstimateLayout estimateLayout() const;
    PageMap &pageMap() const;
    // Gives the pages of the text that has a layout to the page estimate.
    // Only after a layout that was not stopped.
    void observeLayout();
    // The same for a slice: the part of it that has no real pages yet.
    void observeSlice();
    // The page of the slice that starts at the character `before` of the
    // spine item, or -1. A page without text shares its count with the page
    // after it. The page that starts a block there comes first, as a slice
    // starts at one, and otherwise the last page with that count.
    int pageAtText(int before) const;

    // The part of a spine item that the page on the screen belongs to: its
    // item, its first and last engine character of `characters`, and the
    // page in its pages. A part is a slice, or a whole spine item.
    struct RoughPlace
    {
        int item = 0, first = 0, last = 1, characters = 1, page = 0, pages = 1;
    };

    RoughPlace roughPlace() const;
    RoughPlace roughPlace(int page) const;
    // After another slice took over the page at `from`: that page is now
    // `page`. The next page number follows from it when it was placed last.
    void movePlace(const RoughPlace &from, int page);
    // Whether the page number was last placed at `place`.
    bool placedAt(const RoughPlace &place) const;
    void setPlace(const RoughPlace &place);
    // A chapter that opens or gets another layout starts with its first slice.
    // The page that was placed last can come from a later one. It then has
    // another number in the slice that holds it now.
    void movePlaceToSlice();
    // Forgets the pages that the layout gave before a change of settings.
    void forgetObservedPages();
    // A digest of everything that decides the pages, from settingsState().
    QString layoutFontDigest() const;
    QString estimateKey(const QJsonObject &settings) const;
    // The same for slices of `slicePages` pages.
    QString estimateKey(const QJsonObject &settings, int slicePages) const;
    // The key of chapter ticks: the one of chapter mode, which the saved
    // record has, also in a document of the whole book.
    QString ticksKey() const;
    // The key of a prepared document of the whole book. Unlike estimateKey()
    // it also holds the settings that change pixels only: a document made
    // before dark mode changed must not be shown after it.
    QString fullDocumentKey(const QJsonObject &settings) const;
    // The saved page estimate. Outside chapter mode, the pages of a layout
    // of the whole book, for the next opening in chapter mode.
    QJsonObject pageEstimateRecord(const QJsonObject &settings) const;
    QJsonObject wholeBookEstimateRecord(const QJsonObject &settings) const;
    // The first page of each spine item from `first` to `last`. A spine
    // item without pages starts where the next one starts. Empty when
    // `current` stops it, which it asks between groups of spine items.
    Location spineStart(int item) const;
    QVector<int> spineItemStarts(int first, int last,
                                 const std::function<bool()> &current = {}) const;
    // Finds where each spine item starts in this layout of the whole book,
    // for wholeBookEstimateRecord(), so that a page turn does not wait for
    // it later.
    void findWholeBookStarts(const std::function<bool()> &current) const;
    // Continues from a saved page estimate when the book opens.
    void restorePageEstimate(const QJsonValue &saved);
    // Lays out the slice that starts at `first` characters. `top` is
    // where its first page starts its text in the layout that cut it, or -1.
    bool layoutSlice(int first, int forcedEnd = 0, int extra = 0, int top = -1, int target = -1);
    // Lays out the slice that holds `position` when it is another one.
    bool showSliceOf(const QString &position);
    // Lays out the slice that holds the character `before` of the spine item,
    // after the slices before it, as reading forward does.
    bool showSliceAt(int before);
    // Measure at most one spine item per idle step. True while chapters remain.
    bool measureChapterPlaces(const std::function<bool()> &current) const;
    double textFraction(int item, const QString &position, bool previous = false,
                        const std::function<bool()> &current = {}) const;
    // Cache the off-window positions that share this file. Return the next
    // index, or first when cancelled. Skip entries with exact page numbers.
    int cacheChapterTextFractions(int item, int first, int count,
                                  const std::function<const QString &(int)> &positionAt,
                                  const std::function<bool()> &current,
                                  const QVector<int> &exact = {}) const;
    QByteArray textFractionXhtml(int item, const std::function<bool()> &current) const;
    bool readTextFraction(int item, const QString &position, bool previous,
                          const std::function<bool()> &current, PageEstimateFraction &value) const;
    // The page in its chapter and the pages of the chapter from the
    // estimate of the pages, when only a part of the book has a layout.
    void estimateChapterPages(const QVector<ChapterLink> &links, ChapterSelection &result) const;
    QVector<int> chapterBookPages(const QStringList &positions,
                                  const std::function<bool()> &current = {},
                                  bool rangeEndpoints = false, QVector<int> result = {}) const;
    // True when the document was loaded without the fonts that the book
    // embeds: a reading font replaces them on every element, so they are
    // never drawn. Only for a part of a book, which loads again quickly
    // when the reader chooses the publisher's fonts.
    bool fontsSkipped_ = false;
    // True when the document was loaded without the marks of the
    // beautifier: no setting used them.
    bool beautifierSkipped_ = false;
    // How long the last window took to load and lay out.
    qint64 windowLoadMs_ = -1;
    // Loads the window that holds `position` when it is outside the window.
    bool adoptLayout(EngineDocument &next, const QString &place,
                     const std::function<bool()> &current);
    bool hasPageAt(const QString &position) const;
    bool showSpineItemOf(const QString &position);
    // Lays out the book. False when the layout was interrupted.
    bool renderLayout();
    QString nativeLocation_;
    QString cacheDirectory_;
    QByteArray cacheFingerprint_, cachePolicy_;
    QByteArray userStyleSheet_;
    // documentCachePolicy() for the user style sheet that shares its bytes
    // with `policySheet_`: the page estimate asks for it on every turn.
    mutable QByteArray policySheet_, policyBase_, policy_;
    QByteArray documentCachePolicy() const;
    int parserFormat() const;
    quint32 parsedBookChecksum(int format) const;
    qint64 cacheBytes_ = 0;
    bool openedFromCache_ = false;
    bool bypassDocumentCache_ = false;
    QVector<ChapterLink> contents_, graph_;
    // Native chapter metadata is separate from a graph derived from the DOM.
    bool externalChapters_ = false;
    qint64 totalWords_ = -1;
    WordRange rangeWords_;
    QPair<QString, QString> countedRange_;
    using ChapterPositions = QVector<ldomXPointerEx>;
    QVector<ChapterLink> chapterPages(QVector<ChapterLink> links,
                                      ChapterPositions *positions) const;
    QVector<ChapterLink> tocChapters(ChapterPositions *positions = nullptr,
                                     QVector<int> *pendingImages = nullptr) const;

    // Chapter entries resolved for one pagination: their pages, and the
    // entries with a page sorted by source position. Resolving every entry
    // again on each page turn delays the page by far more than drawing it.
    struct ChapterIndex
    {
        quint64 layout = 0;
        bool toc = false;
        QVector<ChapterLink> source, links;
        QVector<int> pendingImages;
        // Keep resolved DOM positions for this layout. Parsing indexed XPath
        // strings again walks sibling nodes in large single-file songbooks.
        std::shared_ptr<ChapterPositions> positions;
        // Progress can start at a heading just before the publisher's link.
        // Word counts still use the publisher's positions.
        std::shared_ptr<ChapterPositions> openingPositions;

        const ChapterPositions &progressPositions() const
        {
            return openingPositions ? *openingPositions : *positions;
        }

        // Indexes into `links`, in source order. Equal positions keep list order.
        QVector<int> order;
        // A sole contents entry in each spine item, or -1 for ambiguous items.
        QVector<int> spineChapters;
        // CREngine places an element position with a child offset before every
        // position inside that element, and an earlier child can also compare
        // before it. Such a list has no consistent order, so it is scanned.
        bool sorted = false;
    };

    mutable ChapterIndex contentsIndex_, graphIndex_;
    // Changes whenever the pages change, including a layout that CREngine
    // redoes by itself.
    quint64 layoutSignature() const;
    void prepareChapterIndexes(const EngineDocument &shown, const std::function<bool()> &current);
    // The place of each contents entry in the source, or nothing when stopped.
    QStringList chapterSourcePositions(const QVector<ChapterLink> &chapters,
                                       const std::function<bool()> &current) const;
    const ChapterIndex &chapterIndex(ChapterIndex &index, const QVector<ChapterLink> &source,
                                     bool toc) const;
    const ChapterIndex *chapterIndexFor(const QVector<ChapterLink> &links) const;
    ldomXPointerEx chapterOpeningHeading(const ChapterLink &link,
                                         const ldomXPointerEx &target) const;
    ldomXPointerEx chapterPosition(const QVector<ChapterLink> &links, int entry) const;
    QString face_ = defaultFontFace;
    QString defaultFace_ = defaultFontFace;
    std::array<QString, 3> fallbackFaces_;
    QString alignment_ = "left";
    int pixels_ = defaultFontPixels(), spacing_ = defaultLineSpacing, paragraphSpacing_ = -1,
        paragraphIndent_ = -1;
    bool skipOpeningIndent_ = true;
    int margin_ = defaultMarginPixels(), topMargin_ = defaultVerticalMarginPixels(margin_),
        bottomMargin_ = defaultVerticalMarginPixels(margin_);
    void configureFontParameters(const FontWeightAxis &axis, const FontOpticalSizeAxis &optical);
    void activateFontParameters() const;
    int renderWeight_ = 400;
    float renderOpticalSize_ = 0;
    // Capped at the measured crossover; no full-book text allocation is needed.
    static constexpr int fastShapingMinimum = 250000;
    // Measured on opens: slices of up to about 30 pages can cost a fifth more
    // with it, and a slice of 85 pages less than half.
    static constexpr int fastSliceShapingMinimum = 60000;
    int shapingText_ = 0;
    int shapingOverride_ = -1;
    bool fastShaping() const;
    void activateFastShaping() const;
    int axisWeight_ = defaultVariableFontWeight;
    double opticalSize_ = 0;
    int weight_ = 0;
    QString bionic_ = "off";
    bool beautifierInitials_ = false, beautifierSpacing_ = false, beautifierIndent_ = false;
    // The engine DOM version that parses this book and writes its positions.
    int domVersion_ = 0;
    QString hyphenation_ = "off";
    bool darkMode_ = false;
    QMap<std::tuple<quintptr, int, int>, bool> imageInversion_;
    bool hideNonlinearFragments_ = false;
    bool inpageFootnotes_ = false;
    bool keepFootnotesTogether_ = false;
    bool normalizePageMargins_ = true, reduceChapterSpacing_ = true;
    bool normalizeWrapperMargins_ = false;
    bool normalizeTextColors_ = false;
    bool normalizeLightWeights_ = false;
    bool normalizeBlankPages_ = false;
    bool normalizeBodyFontSize_ = false;
    // See ReaderSource::bodyFontSize.
    int bodyFontSize_ = 0;
    bool bodyFontStable_ = false;
    QString verticalSpacing_ = "off", verticalSpacingScope_ = "all";
    int wordSpacing_ = 100;
    int justificationTracking_ = 0;
    bool hangingPunctuation_ = false;
    bool smartJustification_ = false;
    int blockRenderingFlags() const;
    QString ruledLines_ = QStringLiteral("off"), ruledShade_ = QStringLiteral("medium"),
            ruledWidth_ = QStringLiteral("column");
    int ruledOffset_ = 0;
    QString widowsOrphans_ = "publisher";
    QSize alternateViewport_;
    int alternateColumns_ = 1, alternateColumnSpacing_ = 0, layoutPpi_ = 0;
    // Set for one change of the page size: it is refused when it cannot
    // swap to the alternate layout, before anything is laid out.
    bool swapOnly_ = false;
    QByteArray layoutCss_;
    QMap<int, QImage> cache_;
    qint64 retainedPageKey_ = 0;
    // The pages whose last draw showed a placeholder for an image that was
    // not loaded yet.
    QSet<int> placeholderPages_;
    // One retired page, owned only by this document. Never retain client images.
    QImage spareImage_;
    quint64 imageRevision_ = 0, imageReleases_ = 0;
    bool refreshImages();
    // Changed rectangle between two cached page images, by sorted cache keys.
    QMap<QPair<qint64, qint64>, QRect> damage_;

    // In the document of the whole book: the changed rectangle from the
    // chapter page on screen, `from`, to the page of this document that the
    // turn that adopts it shows, `to`. prepareFullDocumentTurn() makes it.
    // trim() keeps it, because the chapter image is not in `cache_`.
    struct AdoptionDamage
    {
        qint64 from = 0, to = 0;
        QRect rect;
    } adoptionDamage_;

    // The last input of estimateKey() and its key.
    mutable QJsonObject estimateKeyInput_;
    mutable QString estimateKeyValue_;

    // `widened` is the number of spine items that earlier tries added to a
    // window without pages.
    bool openSource(std::shared_ptr<ReaderSource> source, QSize size, const QJsonObject &saved,
                    QString *error, OpeningProgress progress = {}, OpeningResult *result = nullptr,
                    std::function<void()> coverReady = {}, QSet<QString> skippedFonts = {},
                    std::function<void()> cacheReady = {}, int widened = 0);
    void trim();
    void applyPublisherFontFallbacks();
    void applyStyleSheet();
    // The engine's root font size. Normalize body text size sets it so that
    // the book's body text has the reader's font size.
    int rootFontPixels() const;
    int bodyFontForReplacement() const;
    // Finds the body text size while Normalize body text size is on, and sets
    // the engine's root font and relative font sizes from it.
    QString bodyFontKey() const;
    void applyBodyFont();
    void measureBodyFont(bool relativeStylesReady = false);
    void configure(QSize size, const QJsonObject &saved);
};

// The factor for CREngine's limits on unpacked document records, from the
// memory of the device. A negative amount means that it is not known.
float unpackedStorageFactor(qint64 totalKib);
// wholeBookFitsBudget() with the device's memory now, where the decoded
// images of `resources` count as free. Purges as many of them as the book
// needs when it fits only that way.
bool wholeBookFitsMemory(qint64 spineBytes, ResourceCache *resources,
                         WholeBookMemoryBudget *budget);
// The spine item (its href) that a node of the document belongs to, or empty.
QString imageSpineItem(ldomNode *node);
bool wholeBookMemoryExceeded(const WholeBookMemoryBudget &budget, const MemorySample &sample,
                             qint64 startRssKib);
qint64 uncompressedMarkupBytes(const QMap<QString, qint64> &sizes);
// Sets the limits for the next document that is created.
void setUnpackedStorageLimit();
} // namespace kobalt
