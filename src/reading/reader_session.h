#pragma once
#include "engine/engine.h"
#include "model/appearance.h"
#include "model/reader_markup_range.h"
#include "settings/rendering_preference.h"
#include "support/reading_density.h"
#include "open_request.h"
#include "navigation_target.h"
#include "reading_progress.h"
#include "highlight_geometry.h"
#include "storage/custom_pins.h"
#include <QElapsedTimer>
#include <QFileInfo>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>

namespace kobalt {
struct BookRequest;
struct BookProvider;

struct PageSummary
{
    QString start, excerpt, chapter, printedPage;
    // Whole-book spread index for a prepared two-column chapter, or -1.
    int bookPage = -1;
};

// Where a passage is in the current layout.
struct PassagePage
{
    // The whole-book display index, or -1.
    int bookPage = -1;
    // The start of its page. Empty while its chapter is not loaded.
    QString start;
};

struct BookmarkLocations
{
    QVector<int> pages, order;
    // Whole-book display indexes, separate from the loaded layout pages.
    QVector<int> bookPages = {};
    QStringList chapters = {}, printedPages = {};
};

struct ReaderMarkupRequest
{
    QVector<ReaderMarkupRange> saved;
    QString draftStart, draftEnd;

    bool operator==(const ReaderMarkupRequest &other) const
    {
        return saved == other.saved && draftStart == other.draftStart && draftEnd == other.draftEnd;
    }
};

struct ReaderMarkupFrame
{
    // Geometry belongs to these exact raw pixels and this immutable request.
    // The request echo lets a closed draft discard only its own stale geometry.
    ReaderMarkupRequest request;
    quint64 generation = 0;
    qint64 imageKey = 0;
    QVector<HighlightGeometry> saved;
    AnnotationGeometry draft;
    int resolvedRanges = 0;
};

struct ReaderFrame
{
    quint64 renderId = 0;
    int turnDirection = 0;
    bool formattingWarning = false;
    QImage image;
    ReaderMarkupFrame markup;
    // Changed rectangle against the image with cache key `damageFrom`, if the
    // worker prepared it before this turn. `damageFrom` is 0 otherwise.
    QRect damage;
    qint64 damageFrom = 0;
    QJsonObject state, resources;
    QString title, author, error, resourceWarning;

    QString notice() const { return error.isEmpty() ? resourceWarning : error; }

    // Source identity of the painted page, independent of later slice preparation.
    QString pageStart, printedPage, printedPosition;
    qint64 totalWords = -1;
    WordRange mainWordRange;
    bool mainTextPagesEstimated = false;
    QString nativePosition, nativePositionError;
    QImage cover;
    QStringList fonts;
    QVector<ReadingFont> fontCatalog;
    QVector<ChapterLink> chapters, chapterGraph, printedPages, landmarks;
    // Where chapters start on the progress bar, from a layout of
    // the whole book only, so they never move. See captureChapters().
    QVector<double> chapterTicks;
    QVector<PageLink> links;
    ChapterSelection contentsSelection, graphSelection;
    ChapterProgress chapterPageCount;
};

enum class RenderReason { Appearance, EnableBionic, DisableBionic, PageLayout };

struct RenderProgress
{
    bool active = false;
    quint64 revision = 0;
    RenderReason reason = RenderReason::Appearance;
    OpeningStage stage = OpeningStage::Styles;
    int percent = 0;
    qint64 elapsedMilliseconds = 0;

    // Reflow styles and pagination share one bar; a phase change never empties it.
    int overallPercent() const
    {
        const int done = qBound(0, percent, 100);
        if (stage == OpeningStage::Styles)
            return done * 10 / 100;
        if (stage == OpeningStage::Pages)
            return 10 + done * 89 / 100;
        return stage == OpeningStage::Ready ? 99 : 0;
    }
};

// Where a platform position lies relative to the current page.
struct PositionComparison
{
    enum class Status {
        Compared, // direction is valid
        Failed, // the position cannot be placed; error says why
        Stale // the book moved or changed layout while comparing
    };
    Status status = Status::Failed;
    // Compared only: negative before, zero at, positive after the current position.
    int direction = 0;
    QString error;
};

struct SyncedPositionDescription
{
    PositionComparison comparison;
    QString chapter, printedPage;
    // Compared only: the whole-book page of the synced position, or -1.
    int page = -1;
};

// GUI-side settings and immutable frame copies. The worker owns engine access.
// After application shutdown joins that worker, remaining documents are released
// synchronously by their GUI-side owners.
class ReaderSession : public QObject
{
public:
    ReaderSession(EngineFontInputs fonts, QString placeholderFamily);
    // Queue discovery on the same worker that will open the first document.
    void prepareFonts();

    const EngineFontInputs &fontInputs() const { return fonts_; }

    const QString &placeholderFamily() const { return placeholderFamily_; }

    ~ReaderSession() override;
    // Call after deleting sessions and cancelling their resources.
    static void drain(std::function<void()> finished);

    // The callback runs on the opening worker so the host can read the
    // profile after a successful inspection, before returning to the GUI.
    // A source without resources could not be opened. Its failure says why.
    static void inspectFile(const BookProvider &provider, BookRequest request,
                            std::shared_ptr<SourceLease> lease,
                            std::function<void(std::shared_ptr<const InspectedSource>)> done);
    void open(OpenRequest request, std::function<void(OpeningResult)> finished,
              OpeningProgress progress = {}, std::function<void(QImage)> coverReady = {},
              std::function<void()> reusing = {});

    // Prepare the chapter after a single-page opening while the host paints.
    void prepareFirstTurn() { openingPipeline.prepareFirstTurn(); }

    // Release idle work after the first page paint or immediate menu input.
    void readerPresented();
    // A fresh facade prevents callbacks from the closed reader reaching a reopen.
    std::unique_ptr<ReaderSession> retained();
    // Debug mode, in place of retained() when the reader closes: drops the
    // book and removes its parsed-book cache. With `allBooks` it removes the
    // whole cache, also `documentCache` when the book opened without it, and
    // the preview tiles in `previews`. Runs on the engine worker, which the
    // close barrier drains.
    void evictDocumentCache(bool allBooks, const QString &documentCache, const QString &previews);
    void cancelSource();
    void revokeSource();

    QByteArray sourceHash() const { return fingerprint; }

    QByteArray syncDigest() const { return syncDigest_; }

    QByteArray syncFilenameDigest() const { return syncFilenameDigest_; }

    // The file name that filename matching hashes, for KOSync document metadata.
    QString syncPath() const { return syncPath_; }

    QString syncFilename() const { return syncFilename_; }

    // Whether the saved state passed to open belongs to this version of the book.
    bool savedStateMatched() const { return savedMatched; }

    // The last opening was a reload of the open book (OpenRequest::keepPosition).
    bool openedForReload() const { return reloadOpening; }

    bool recoveredOpeningPosition() const { return openingResult_.recoveredPosition; }

    bool nativePositionFallback() const { return openingResult_.nativePositionFallback; }

    QJsonObject resourceStats() const { return frame.resources; }

    void openPreview(const ReaderSession &source, QSize size, std::function<void(QString)> finished,
                     std::function<void(ReaderSession &)> firstEdit = {});
    // `chapterMode`: 1 shows the chapter only, 0 the whole book, -1 keeps
    // what is shown. hybridChapterMode goes to the chapter when the
    // appearance changes and keeps what is shown otherwise.
    static constexpr int hybridChapterMode = 2;
    void requestAppearance(const appearance::Requested &settings, QSize size = {},
                           int chapterMode = -1, bool stripsChanged = false);
    void editAppearance(const appearance::Patch &patch, QSize size = {});
    std::function<void()> updated;
    RenderProgress renderProgress() const;
    // Appearance and viewport work reports progress separately from frames.
    // Each revision starts a new elapsed time, including its wait for the worker.
    std::function<void()> renderProgressChanged;
    // A buffered request reached the first or final page without moving.
    std::function<void(int direction)> turnBoundary;
    // The engine drew the pages beside the current one and has nothing else
    // queued for this session. Work that may wait, such as preview tiles,
    // starts here instead of on a timer.
    std::function<void()> idle;
    bool style(int pixels, int spacing);
    bool style(int pixels, int spacing, const QString &face, int margin);
    bool style(int pixels, int spacing, const QString &face, int margin, const QString &alignment);
    bool setWeight(int steps);
    bool setThickness(int steps);
    void setDarkMode(bool enabled);
    bool setHyphenation(const QString &mode);
    bool setBookBeautifier(bool enabled);
    // Keep at most one turn behind the current turn. The latest direction wins.
    bool turn(int direction);
    bool canTurn() const;

    // The current frame can be ready before the buffered turn starts.
    bool hasPendingTurn() const { return navigator.hasPendingTurn(); }

    void cancelPendingTurn();
    // Suspend idle pagination and turn preparation while the reader is closing.
    void pauseHybridTurnPreparation(bool paused);
    void setPaginationTiming(renderingMode::Pagination timing);
    void setEditingAppearance(bool editing);
    void requestPagination(bool navigate = false);
    bool adoptWholeBookForNavigation();
    bool paginationDeferred() const;
    bool paginationPending() const;
    bool go(int page);
    bool goTo(const QString &anchor, bool keepLayout = false);
    // Goes to the entry `index` of chapters(). See Engine::goToChapter().
    bool goToChapter(int index);
    // Goes to about `fraction` of the whole book, from 0 to 1. With only a
    // part of the book laid out, the engine lays out the text there first.
    bool goToFraction(double fraction);
    bool goToNative(const QString &location, std::function<void(QString)> finished);
    bool goToSyncedPosition(const QString &position, std::function<void(QString)> finished);
    // Resolves chapter, page and source order without changing the displayed page.
    void describeSyncedPosition(const QString &position,
                                std::function<void(SyncedPositionDescription)> finished);
    void nativePosition(std::function<void(QString, QString)> finished);
    void compareNativePosition(const QString &location,
                               std::function<void(PositionComparison)> finished);

    // Source and pagination generation. Navigation within the same layout keeps it.
    int layoutProgressPercent() const { return scheduler.engine()->progress->percent(); }

    quint64 layoutRevision() const { return scheduler.layouts()->load(); }

    bool canReadLayout(quint64 revision) const
    {
        return layoutReady_ && scheduler.active() && layoutRevision() == revision;
    }

    // Milliseconds since the opening or the last new layout, which is a new
    // appearance or page size; -1 before the opening. The Book status field
    // shows how long the whole book took from there.
    qint64 layoutMilliseconds() const
    {
        if (layoutReadyMilliseconds_ >= 0)
            return layoutReadyMilliseconds_;
        return layoutClock_.isValid() ? layoutClock_.elapsed() : -1;
    }

    // Counts the openings and new layouts that restart that clock.
    quint64 layoutStarts() const { return layoutStarts_; }

    // Zero-based page of a saved passage in the layout a return jump will use.
    void returnPage(QString position, std::function<void(PassagePage)> finished);

    // Bookmark lookups on the engine thread. They report nothing when the
    // layout changed before they finished; the caller asks again.
    void bookmarkLocations(QStringList positions, std::function<void(BookmarkLocations)> finished,
                           bool rangeEndpoints = false, bool sourceOrder = true,
                           std::shared_ptr<std::atomic_bool> cancelled = {},
                           bool wantPrinted = true);
    // My Words needs the book page even if Hybrid adopts a prepared layout
    // during the lookup. Retry on the same open book when its pages are ready.
    void bookmarkPages(QStringList positions, std::function<void(QVector<int>)> finished,
                       bool rangeEndpoints = false);
    void bookmarkPageLabels(QStringList positions, std::function<void(BookmarkLocations)> finished,
                            bool rangeEndpoints = false, bool wantPrinted = true);
    void pageSummary(int page, std::function<void(QString position, QString excerpt)> finished);
    void pageSummary(int page, std::function<void(PageSummary)> finished);
    // Renders a bounded thumbnail with saved highlights without moving the reading position. Only
    // the latest request can finish; navigation, reflow and cancellation drop it.
    void previewPage(int page, QSize bounds, std::function<void(QImage)> finished);
    void previewPages(const QVector<int> &requested, QSize bounds,
                      std::function<void(int, QImage)> finished);
    void previewAdjacentPage(int direction, QSize bounds, QStringList bookmarkPositions,
                             std::function<void(QImage, bool)> finished);
    void cancelPagePreview();
    enum class PreviewPage { Layout, Text };

    struct AppearanceImage
    {
        QImage image;
        int cropTop = 0;
        bool sample = false;
        // Height needed to show the first line without lifting it.
        int uncroppedHeight = 0;
    };

    // Text may crop below an illustration or render a sample when no text fits.
    // Returns false when the page cannot be drawn now. A request that started
    // ends in exactly one call while the session lives: `finished` with the
    // page, or `dropped` when a newer preview, job or source replaced it.
    bool appearancePage(PreviewPage kind, int cropTop, int inset,
                        std::function<void(AppearanceImage)> finished,
                        std::function<void()> dropped = {});
    // One worker job resolves all eligible passages. Stale replies contain no indices.
    void intersectingRanges(const QString &start, const QString &end,
                            QVector<QPair<QString, QString>> ranges,
                            std::function<void(QVector<int>)> finished);
    void annotationPageEdges(std::function<void(AnnotationPageEdges)> finished);
    void annotationTokenAt(QPoint point, std::function<void(AnnotationToken)> finished,
                           const QString &boundary = {}, bool start = false);
    void annotationRange(const QString &startTokenStart, const QString &startTokenEnd,
                         const QString &endTokenStart, const QString &endTokenEnd,
                         std::function<void(TextRange)> finished, bool endTokenPolicy = false,
                         bool startTokenPolicy = false);
    void annotationRange(const QString &start, const QString &end,
                         std::function<void(TextRange)> finished);
    // `withContext` also reads the sentence around the range.
    void textRange(const QString &start, const QString &end,
                   std::function<void(TextRange)> finished, bool withContext = false);
    void wordAt(QPoint point, std::function<void(WordSelection)> finished);
    void imageAt(QPoint point, std::function<void(QImage)> finished, const QString &resource = {});
    // The engine worker polls current while opening a remote target.
    // Returns false when the lookup cannot start. A lookup that started
    // ends in exactly one call while the session lives: `finished` with the
    // details, or `dropped` when the page or the request is no longer
    // current. `noteOnly` is Engine::linkDetails' option of that name.
    bool linkDetails(const QString &source, std::function<void(LinkDetails)> finished,
                     std::function<bool()> current = {}, LinkLookup lookup = {},
                     std::function<void()> dropped = {});

    const QVector<PageLink> &pageLinks() const { return frame.links; }

    // Layout changes restart unfinished queries and completed deferred-detail queries.
    // Their first batch replaces prior results.
    // Explicit cancellation or a new source discards both running and queued searches.
    void search(const QString &query, std::function<void(SearchBatch)> finished,
                SearchScope scope = SearchScope::Book, const QString &origin = {},
                bool details = true, SearchOptions options = {});
    void searchDetails(QVector<SearchHit> hits, SearchScope scope, const QString &origin,
                       std::function<void(QVector<SearchHit>)> finished);
    void prepareSearch();
    void cancelSearch();
    void annotationGeometry(const QString &start, const QString &end,
                            std::function<void(AnnotationGeometry)> finished);
    void rangeRects(const QString &start, const QString &end,
                    std::function<void(QVector<QRect>)> finished);
    void rangeRects(QVector<QPair<QString, QString>> ranges,
                    std::function<void(QVector<QRect>)> finished);
    // Stable groups for independently colored ranges, resolved in one worker job.
    void rangeRectGroups(QVector<QPair<QString, QString>> ranges,
                         std::function<void(QVector<QVector<QRect>>)> finished);
    void resize(QSize size);

    quint64 renderId() const { return frame.renderId; }

    bool busy() const { return running; }

    // Whether the pages beside the current one are queued or being drawn,
    // after the session itself has reported its work done.
    bool preparingNeighbours() const { return openingPipeline.preparingNeighbours(); }

    // Preview and later reading-command errors. Initial opening failures are
    // delivered only through the typed completion result.
    QString error() const { return frame.error; }

    QString notice() const { return frame.notice(); }

    bool formattingWarning() const { return frame.formattingWarning; }

    bool wholeBookMemoryLimited() const
    {
        return frame.state.value("whole_book_memory_limited").toBool();
    }

    const storage::CustomPins &customPins() const { return customPins_; }

    void retryImage(int resource);

    int turnDirection() const { return frame.turnDirection; }

    QRect damage() const { return frame.damage; }

    qint64 damageFrom() const { return frame.damageFrom; }

    QImage image() const { return frame.image; }

    // Stores an immutable source snapshot without rendering or queuing work.
    // At most 2000 saved ranges and 4096 characters per anchor are accepted.
    // Invalid requests leave the prior snapshot and generation unchanged.
    quint64 setMarkup(const ReaderMarkupRequest &request);

    quint64 markupGeneration() const { return markupQueries.generation(); }

    const ReaderMarkupFrame &markup() const { return frame.markup; }

    // Prepare markup for an already captured image without rendering it again.
    // Completion runs while this session lives, false on busy or stale work.
    // Empty requests complete immediately. No updated notification is emitted.
    void captureMarkup(std::function<void(bool)> finished);

    QJsonObject state() const { return frame.state; }

    // The newest requested settings, including any whose frame is still rendering.
    appearance::Requested requestedAppearance() const
    {
        return appearance::Requested::fromResolvedState(desired);
    }

    appearance::Displayed displayedAppearance() const
    {
        return { appearance::Requested::fromResolvedState(frame.state), frame.renderId };
    }

    bool temporaryTypography() const { return !temporaryAppearance.isEmpty(); }

    appearance::SavedInput persistentAppearance() const;

    // Captured with the displayed frame, so sleep never waits for the engine worker.
    QString savedNativePosition(QString *error) const
    {
        *error = frame.nativePositionError;
        return frame.nativePosition;
    }

    int page() const { return frame.state.value("page").toInt(); }

    // The source position at the top of the page on screen. Unlike page(),
    // it stays the same when the next slice is laid out.
    QString pageStart() const { return frame.pageStart; }

    int benchmarkForwardTurns() const { return benchmarkForwardTurns_; }

    int benchmarkBackwardTurns() const { return benchmarkBackwardTurns_; }

    int pages() const { return frame.state.value("pages").toInt(); }

    // Display pages cover the whole book. Local pages still drive navigation and geometry.
    int bookPage() const
    {
        return frame.state.contains("book_fraction") ? frame.state.value("rough_page").toInt() - 1
                                                     : page();
    }

    int bookPages() const
    {
        return frame.state.contains("book_fraction") ? frame.state.value("rough_pages").toInt()
                                                     : pages();
    }

    // True while the pages of the book are an estimate.
    bool bookPagesEstimated() const
    {
        return frame.state.contains("book_fraction")
                && frame.state.value("rough_pages_estimated").toBool();
    }

    // The engine has more of the book after its last page: that page is not
    // the end of the book.
    bool continuesAfter() const { return frame.state.value("continues_after").toBool(); }

    // The percent of the book that is read. An engine with the text of only
    // a part of the book gives a rough estimate; otherwise it is the page
    // count of pageProgressPercent().
    // The same as a fraction from 0 to 1, for the progress bar.
    double progressFraction() const { return navigator.progressFraction(); }

    int progressPercent() const { return navigator.progressPercent(); }

    // The physical page numbers above also drive sync, completion and navigation.
    int firstMainPage() const;
    int lastMainPage() const;
    void setPublisherPageNumbers(bool enabled);

    // Keep the unit consistent throughout the book, even before its first print marker.
    bool publisherPagesEnabled() const
    {
        return usePublisherPageNumbers && !printedPages().isEmpty();
    }

    // Tells the engine, without waiting, which positions' images to keep
    // decoded longest, such as the bookmarks.
    void keepImagesAt(QStringList positions);
    void printedPageLabels(QStringList positions,
                           std::function<void(QHash<QString, QString>)> finished);
    QString navigationPrintedPage(int index, bool chapter);
    std::function<void()> printedLabelsChanged;

    QString currentPrintedPosition() const { return frame.printedPosition; }

    QString currentPrintedPage() const { return frame.printedPage; }

    QString displayPageLabel(int absolute, const QString &style) const;
    QString displayBookPosition(const QString &style) const;

    bool mainPagesEstimated() const { return frame.mainTextPagesEstimated || bookPagesEstimated(); }

    int mainPages() const { return navigator.mainPages(); }

    int mainPage() const { return navigator.mainPage(); }

    double mainProgress() const;
    // Where chapters start on the progress bar, on the same scale
    // as mainProgress(). Empty until the pages are counted exactly.
    QVector<double> chapterTicks() const;
    int mainPercent() const;

    // statsPercent in tenths of a percent, for one-decimal percentages.
    int statsPercentTenths(bool wholeVolume) const
    {
        return navigator.statsPercentTenths(wholeVolume);
    }

    int statsPercent(bool wholeVolume) const { return navigator.statsPercent(wholeVolume); }

    bool hasMainTextBoundary() const { return frame.state.value("main_text_bounded").toBool(); }

    QJsonObject mainTextMarks() const { return frame.state.value("main_text_marks").toObject(); }

    struct ChapterBoundaryAction
    {
        bool start, reset;
        std::function<bool()> apply;
    };

    void chapterBoundaryActions(int index,
                                std::function<void(QVector<ChapterBoundaryAction>)> finished);

    // The page a forward turn reaches, or page() on the last page of the text.
    int nextPage() const { return frame.state.value("next_page").toInt(page()); }

    int cachedPages() const { return frame.state.value("cached_pages").toInt(); }

    int fontSize() const { return desired.value("font_pixels").toInt(); }

    int spacing() const { return desired.value("line_spacing").toInt(); }

    void setScreenSize(QSize screen);

    int marginLimit() const
    {
        return maximumMarginDesign(screenSize.isEmpty() ? desiredSize : screenSize);
    }

    int margin() const { return desired.value("margin_pixels").toInt(); }

    int topMargin() const
    {
        return desired.value("top_margin_pixels").toInt(defaultVerticalMarginPixels(margin()));
    }

    int bottomMargin() const
    {
        return desired.value("bottom_margin_pixels").toInt(defaultVerticalMarginPixels(margin()));
    }

    bool setVerticalMargins(int margin);

    FontOpticalSizeAxis opticalSizeAxis() const
    {
        return fontOpticalSizeAxis(frame.fontCatalog, fontFace());
    }

    double opticalSize() const
    {
        return normalizedOpticalSize(opticalSizeAxis(),
                                     desired.value("font_optical_size").toDouble());
    }

    bool setOpticalSize(double points);

    FontWeightAxis weightAxis() const { return fontWeightAxis(frame.fontCatalog, fontFace()); }

    int thickness() const { return desired.value("weight_steps").toInt(); }

    int weight() const
    {
        const auto axis = weightAxis();
        return axis.available()
                ? qBound(axis.minimum,
                         desired.value("font_weight").toInt(defaultVariableFontWeight),
                         axis.maximum)
                : desired.value("weight_steps").toInt();
    }

    QString fontFace() const { return desired.value("font_face").toString(); }

    QString hyphenation() const { return desired.value("hyphenation").toString("off"); }

    QString alignment() const { return desired.value("text_alignment").toString(); }

    QString title() const { return sourceTitle_.isEmpty() ? frame.title : sourceTitle_; }

    QString author() const { return documentAuthor; }

    QImage coverThumbnail() const { return documentCover; }

    // Decodes on the engine worker. A cancelled or replaced source returns no image.
    void coverImage(QSize maximumSize, std::function<void(QImage)> finished,
                    QString preferredPath = {});
    void coverImage(QSize maximumSize, std::function<void(QImage, QFileInfo)> finished,
                    QString preferredPath, bool preferEmbedded = false);

    void sleepOverlay(const QStringList &directories, std::function<void(QImage)> finished);
    // Lists the wallpapers and decodes one image for each entry of `wanted`, a
    // file name or empty for a random one, on the engine worker.
    void sleepWallpapers(const QStringList &directories, const QStringList &wanted, QSize bound,
                         std::function<void(QStringList, QVector<QImage>)> finished);

    QString chapterTitle() const { return frame.state.value("chapter_title").toString(); }

    int chapterPage() const { return frame.state.value("chapter_page").toInt(); }

    int chapterPages() const { return frame.state.value("chapter_pages").toInt(); }

    const ChapterProgress &chapterPageCount() const { return frame.chapterPageCount; }

    QStringList fontFaces() const { return frame.fonts; }

    QVector<ReadingFont> fontCatalog() const { return frame.fontCatalog; }

    const QVector<ChapterLink> &landmarks() const { return frame.landmarks; }

    const QVector<ChapterLink> &printedPages() const { return frame.printedPages; }

    QVector<ChapterLink> chapters() const { return frame.chapters; }

    QVector<ChapterLink> chapterGraph() const { return frame.chapterGraph; }

    ChapterSelection contentsSelection() const { return frame.contentsSelection; }

    ChapterSelection graphSelection() const { return frame.graphSelection; }

    qint64 mainWords() const { return frame.mainWordRange.count(); }

    WordRange mainWordRange() const { return frame.mainWordRange; }

    qint64 totalWords() const { return frame.totalWords; }

private:
    friend struct ReaderLocationProbe;
    // Background pagination only offers a document. A foreground render
    // can adopt it after checking the requested layout and reading position.
    void showFullDocument(quint64 job);

    // The session owns the scheduler on the GUI thread. Engine jobs capture
    // shared inputs and generation counters, never a reference to the scheduler.
    class EngineScheduler
    {
    public:
        EngineScheduler(ReaderSession &owner, const EngineFontInputs &fonts);
        EngineScheduler(ReaderSession &owner, std::shared_ptr<Engine> retained);
        void stop();
        static void drain(std::function<void()> finished);

        const std::shared_ptr<Engine> &engine() const { return engine_; }

        const std::shared_ptr<SourceLease> &lease() const { return lease_; }

        bool active() const { return lease_ && !lease_->revoked(); }

        bool active(const std::shared_ptr<SourceLease> &source) const
        {
            return lease_ == source && active();
        }

        void borrowSource(const EngineScheduler &source);
        void endSource(SourceLease::End reason);

        quint64 revision() const { return revision_; }

        quint64 advance();
        void beginOpening(const std::shared_ptr<SourceLease> &source);
        void beginPreview();

        bool current(quint64 job) const { return revision_ == job && active(); }

        // Opening must deliver a cancellation even when the matching lease has ended.
        bool matches(quint64 job, const std::shared_ptr<SourceLease> &source) const
        {
            return revision_ == job && lease_ == source;
        }

        // Turns invalidate frame work but keep layout queries valid. Page
        // previews also have their own cancellation token within a frame.
        using Generation = std::shared_ptr<std::atomic<quint64>>;

        const Generation &frames() const { return frames_; }

        const Generation &layouts() const { return layouts_; }

        // A preview can outlive its session. Both threads check the same
        // request, frame and source without consulting the session.
        auto previewGuard() const
        {
            return [token = previews_, request = previews_->load(), latest = frames_,
                    job = revision_, lease = lease_] {
                return token->load() == request && latest->load() == job && !lease->revoked();
            };
        }

        void invalidateLayout() { layouts_->fetch_add(1); }

        void cancelPreview() { previews_->fetch_add(1); }

        bool currentLayout(quint64 job, const std::shared_ptr<SourceLease> &source) const
        {
            return layouts_->load() == job && active(source);
        }

        template <typename Work>
        static void enqueue(Work &&work, Qt::ConnectionType type = Qt::QueuedConnection);
        // An idle continuation must not reset the worker's quiet time.
        template <typename Work>
        static void enqueueIdle(Work &&work);
        template <typename Finished>
        static void deliver(Finished &&finished);

        enum class Stale { Empty, Skip };
        template <typename Result, typename Work, typename Current, typename Finished>
        void query(Work work, Current current, Finished finished, Stale stale = Stale::Empty);

    private:
        void cancelOwnedSource();

        ReaderSession &session;
        std::shared_ptr<Engine> engine_;
        std::shared_ptr<SourceLease> lease_;
        bool ownsLease_ = false;
        quint64 revision_ = 0;
        const Generation frames_ = std::make_shared<std::atomic<quint64>>(0);
        const Generation layouts_ = std::make_shared<std::atomic<quint64>>(0);
        const Generation previews_ = std::make_shared<std::atomic<quint64>>(0);
    };

    using Stale = EngineScheduler::Stale;

    // Opening and idle work share the session's source and frame. Only GUI
    // callbacks access the session. Worker jobs keep their own inputs alive.
    class BookOpeningPipeline
    {
        friend struct ReaderLocationProbe;

    public:
        explicit BookOpeningPipeline(ReaderSession &owner);

        void open(OpenRequest request, std::function<void(OpeningResult)> finished,
                  OpeningProgress progress, std::function<void(QImage)> coverReady,
                  std::function<void()> reusing);
        void resumeIdleWork(int direction, quint64 job);
        void prepareFirstTurn();

        bool preparingNeighbours() const { return *neighbourJobs > 0; }

        void resetPagination();
        void appearanceChanged();
        void pageTurned();
        void setPaginationTiming(renderingMode::Pagination timing);
        void setEditingAppearance(bool editing);
        bool paginationDeferred() const;
        bool paginationPending() const;
        void requestPagination(bool navigate);
        void pauseHybridTurnPreparation(bool paused);

    private:
        bool pausedForExit_ = false;
        enum class Build { CachedOnly, WhenQuiet, Immediate, Deferred };

        struct BackgroundWork
        {
            std::atomic<Build> build{ Build::CachedOnly };
            std::atomic_bool editing{ false };
            std::atomic_bool wordsPending{ false };
            std::atomic<quint64> paginationGeneration{ 0 };
        };

        static bool publishPageEstimate(Engine &engine, const std::function<bool()> &wanted,
                                        QPointer<ReaderSession> guard, quint64 job,
                                        const std::shared_ptr<SourceLease> &lease);
        // `requests` is engineWorkRequests() from when this step was queued:
        // work that was announced after that is in the queue behind this step,
        // or will be, and goes first.
        static void refinePageEstimate(std::shared_ptr<Engine> engine,
                                       const std::function<bool()> &current,
                                       QPointer<ReaderSession> guard, quint64 job,
                                       const std::shared_ptr<SourceLease> &lease, quint64 requests,
                                       const std::shared_ptr<BackgroundWork> &background);

        ReaderSession &session;
        // Only the GUI tracks turns and time. The worker checks the decision before
        // starting a build, including one from a parsed book.
        renderingMode::Pagination timing_ = renderingMode::Pagination::Default;
        int turns_ = 0;
        int remainingMs_ = 0;
        QTimer graceTimer_;
        void updateGracePeriod();
        // These flags are shared with idle work that can outlive this session.
        const std::shared_ptr<BackgroundWork> background_ = std::make_shared<BackgroundWork>();
        std::shared_ptr<std::atomic_int> neighbourJobs = std::make_shared<std::atomic_int>(0);
    };

    BookOpeningPipeline openingPipeline{ *this };

    storage::CustomPins customPins_;
    ReaderSession(std::shared_ptr<Engine> retainedEngine, QString placeholderFamily);
    EngineFontInputs fonts_;
    QString placeholderFamily_;
    EngineScheduler scheduler;
    ReaderFrame frame;
    int benchmarkForwardTurns_ = 0, benchmarkBackwardTurns_ = 0;
    void completeFrameMarkup(ReaderFrame result, quint64 job,
                             const std::shared_ptr<SourceLease> &lease,
                             std::function<void(ReaderFrame)> finished);

    // The GUI thread owns the requested markup. Workers receive snapshots,
    // and only the session can publish a result against the current frame.
    class MarkupQueryService
    {
    public:
        explicit MarkupQueryService(ReaderSession &owner) : session(owner) { }

        const ReaderMarkupRequest &request() const { return request_; }

        quint64 generation() const { return generation_; }

        void copyRequest(const MarkupQueryService &other)
        {
            request_ = other.request_;
            generation_ = other.generation_;
        }

        void bookmarkPageLabels(QStringList positions,
                                std::function<void(BookmarkLocations)> finished,
                                bool rangeEndpoints, bool wantPrinted);
        void bookmarkLocations(QStringList positions,
                               std::function<void(BookmarkLocations)> finished, bool rangeEndpoints,
                               bool sourceOrder, std::shared_ptr<std::atomic_bool> cancelled,
                               bool wantPrinted);
        void intersectingRanges(const QString &start, const QString &end,
                                QVector<QPair<QString, QString>> ranges,
                                std::function<void(QVector<int>)> finished);
        void annotationPageEdges(std::function<void(AnnotationPageEdges)> finished);
        void annotationTokenAt(QPoint point, std::function<void(AnnotationToken)> finished,
                               const QString &boundary, bool start);
        void annotationRange(const QString &startTokenStart, const QString &startTokenEnd,
                             const QString &endTokenStart, const QString &endTokenEnd,
                             std::function<void(TextRange)> finished, bool endTokenPolicy,
                             bool startTokenPolicy);
        void annotationRange(const QString &start, const QString &end,
                             std::function<void(TextRange)> finished);
        void textRange(const QString &start, const QString &end,
                       std::function<void(TextRange)> finished, bool withContext);
        void wordAt(QPoint point, std::function<void(WordSelection)> finished);
        void imageAt(QPoint point, std::function<void(QImage)> finished, const QString &resource);
        bool linkDetails(const QString &source, std::function<void(LinkDetails)> finished,
                         std::function<bool()> current, LinkLookup lookup,
                         std::function<void()> dropped);
        void completeFrameMarkup(ReaderFrame &&result, quint64 job,
                                 const std::shared_ptr<SourceLease> &lease,
                                 std::function<void(ReaderFrame)> finished);
        quint64 setMarkup(const ReaderMarkupRequest &request);
        void captureMarkup(std::function<void(bool)> finished);
        void annotationGeometry(const QString &start, const QString &end,
                                std::function<void(AnnotationGeometry)> finished);
        void rangeRects(const QString &start, const QString &end,
                        std::function<void(QVector<QRect>)> finished);
        void rangeRects(QVector<QPair<QString, QString>> ranges,
                        std::function<void(QVector<QRect>)> finished);
        void rangeRectGroups(QVector<QPair<QString, QString>> ranges,
                             std::function<void(QVector<QVector<QRect>>)> finished);

    private:
        template <typename Result, typename Work>
        void screenQuery(Work work, std::function<void(Result)> finished,
                         Stale stale = Stale::Empty);

        ReaderSession &session;
        ReaderMarkupRequest request_;
        quint64 generation_ = 0;
    };

    MarkupQueryService markupQueries{ *this };

    QString documentAuthor;
    QImage documentCover;
    OpeningResult openingResult_;
    QByteArray fingerprint;
    QByteArray syncDigest_;
    QByteArray syncFilenameDigest_;
    QString syncFilename_, syncPath_, sourceTitle_;
    bool savedMatched = false;
    bool reloadOpening = false;
    QString identity_;
    PositionCodec positions_;
    QJsonObject desired;
    int desiredChapterMode = -1;
    bool fullDocumentPending_ = false;
    bool adoptingFullDocument_ = false;
    bool viewportEditPending_ = false;
    QJsonObject temporaryAppearance;
    appearance::SavedInput originalAppearance;
    QSize screenSize, desiredSize;
    bool waitingForFirstPaint = false;
    bool running = false;
    bool turning = false;
    bool loadingImage = false;
    QVector<int> imageRetries;
    quint64 retryRevision = 0;
    bool preview_ = false;

    struct OpeningPreview
    {
        QSize size;
        QStringList faces;
        // A positive value is a pixel size. A negative value identifies a face
        // in the immutable source catalog. Zero opens with the source settings.
        std::atomic_int fontChoice{ 0 };
        appearance::Patch fontEdit() const;
    };

    std::shared_ptr<OpeningPreview> openingPreview_;
    bool retiring = false;
    bool usePublisherPageNumbers = false;
    bool layoutReady_ = false;
    RenderProgress renderProgress_;
    QElapsedTimer renderTimer;
    QElapsedTimer layoutClock_;
    // When a background build of the whole book was ready, or -1. Hybrid
    // shows that layout from the next turn; its time ends at the build.
    qint64 layoutReadyMilliseconds_ = -1;
    quint64 layoutStarts_ = 0;
    void beginRenderProgress(RenderReason reason);
    void clearRenderProgress();
    void loadImages();

    class DocumentNavigator
    {
    public:
        explicit DocumentNavigator(ReaderSession &owner) : session(owner) { }

        bool canTurn() const;
        void cancelPendingTurn();
        bool turn(int direction);
        bool go(int target);
        bool goToFraction(double fraction);
        bool goTo(const QString &anchor, bool keepLayout);
        bool goToChapter(int index);

        bool importPosition(const QString &location, bool native,
                            std::function<void(QString)> finished);
        void describeSyncedPosition(const QString &position,
                                    std::function<void(SyncedPositionDescription)> finished);
        void compareNativePosition(const QString &location,
                                   std::function<void(PositionComparison)> finished);
        void nativePosition(std::function<void(QString, QString)> finished);

        double progressFraction() const;
        int progressPercent() const;
        int firstMainPage() const;
        int lastMainPage() const;
        int mainPages() const;
        int mainPage() const;
        double mainProgress() const;
        int mainPercent() const;
        int statsPercentTenths(bool wholeVolume) const;
        int statsPercent(bool wholeVolume) const;

        QString navigationPrintedPage(int index, bool chapter);
        QString displayPageLabel(int absolute, const QString &style) const;
        QString displayBookPosition(const QString &style) const;

        // Dispatch consumes one destination. A turn buffered during rendering
        // waits for the event loop to compose the current frame.
        NavigationTarget takeTarget();

        void clearTarget() { target_ = {}; }

        bool hasPendingTurn() const { return pendingTurn != 0; }

        int takePendingTurn();

    private:
        ReaderSession &session;
        NavigationTarget target_;
        int pendingTurn = 0;
        QHash<int, QString> printedScreenLabels_, printedChapterLabels_;
        quint64 printedLayout_ = 0;
        bool printedWindow_ = false;
    };

    DocumentNavigator navigator{ *this };

    class DocumentSearchService
    {
    public:
        explicit DocumentSearchService(ReaderSession &owner) : session(owner) { }

        void search(const QString &query, std::function<void(SearchBatch)> finished,
                    SearchScope scope, const QString &origin, bool details, SearchOptions options);
        void resolveDetails(QVector<SearchHit> hits, SearchScope scope, const QString &origin,
                            std::function<void(QVector<SearchHit>)> finished);
        void prepare();
        void cancel();

        // Interrupt preserves the query so a new layout can restart it.
        void interrupt();
        void startPending();

    private:
        void prepareNext(quint64 job, std::shared_ptr<std::atomic_bool> cancelled);
        void searchNext(SearchCursor cursor, int count, quint64 job,
                        std::shared_ptr<std::atomic_bool> cancelled,
                        std::function<void(SearchBatch)> finished, bool reset);

        ReaderSession &session;
        std::shared_ptr<std::atomic_bool> cancelled_;

        struct SearchRequest
        {
            QString query;
            QString origin;
            SearchScope scope;
            bool withDetails;
            SearchOptions options;
            std::function<void(SearchBatch)> finished;

            explicit operator bool() const { return bool(finished); }
        };

        SearchRequest request_{};
    };

    DocumentSearchService searchService{ *this };

    void applyChapterMarks(const QJsonObject &marks);
    enum class RequestKind { Navigation, Reflow, ModeChange };
    void request(RequestKind kind = RequestKind::Navigation,
                 RenderReason reason = RenderReason::Appearance);
    void dispatch(bool pageTurn = false, std::function<void()> afterFrame = {});
};
} // namespace kobalt
