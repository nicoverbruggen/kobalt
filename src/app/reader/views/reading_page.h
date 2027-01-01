#pragma once
#include <utility>
#include "app/reader/annotations/annotation_gestures.h"
#include "app/reader_refresh_page.h"
#include "app/reader_refresh_preview.h"
#include <QPainterPath>
#include "ui/style/metrics.h"
#include "reading/header_footer.h"
#include "render/page_refresh_regions.h"
#include "render/page_content.h"
#include "render/screen_refresh.h"
#include "model/page_turn_animation.h"
#include "reading/highlight_geometry.h"
#include "ui/input/brightness_gesture.h"
#include <QWidget>
#include <QImage>
#include "ui/input/hold_timer.h"
#include <QPointer>
#include <QRegion>
#include <QTimeLine>
#include <QTimer>
#include <array>
#include <functional>
#include <tuple>
class QPainter;

namespace kobalt {
struct AnnotationGeometry;

struct ProgressBarColors
{
    QColor ink, rest, paper;
};

// The progress bar across `span`: a rule on the outer side of `edge`, ink up
// to the reading position and `rest` after it, with a fill against the read
// part on the inner side, toward the text. Each chapter tick cuts a gap
// through rule and fill. The page and the header and footer map both paint it.
void paintProgressBar(QPainter &painter, int span, int edge, bool atTop, qreal fraction,
                      const QVector<double> &ticks, const ProgressBarColors &colors);

class ReadingPage : public ReaderRefreshPage, public ReaderRefreshPreview
{
public:
    QImage image;
    int animationDirection = 0;
    void setPageAnimationStyle(pageTurn::Style style);

    struct ReflowLayout
    {
        int fontPixels = 40, lineSpacing = 150;
        QMargins margins;
        int columns = 1, columnSpacing = 0;

        int lineHeight() const;
        void paintText(QPainter &painter, const QRect &text, const QColor &ink) const;
    };

    ReflowLayout reflowLayout;
    // Show estimated text lines while the replacement page is laid out.
    void setViewportTransition(bool active);

    bool viewportTransition() const { return changingViewport; }

    const QImage &headerImage() const { return headerPixels; }

    // Leaves the header and footer bands blank without changing the page's
    // layout. Zen mode's reading menu uses it while it is open.
    void setStripsHidden(bool hidden);

    bool stripsHidden() const { return stripsBlank; }

    // Independent of the Zen menu, which also covers the progress bar and ribbon.
    void setStripTextHidden(bool hidden);

    bool stripTextHidden() const { return hideStripText; }

    const QImage &footerImage() const { return footerPixels; }

    // What the header and footer show. `notice`, such as an error, replaces
    // the footer's slots while it is set. It never adds a footer, because
    // that would change the page height.
    headerfooter::Layout chrome = headerfooter::presetLayout(headerfooter::Preset::Default);
    std::array<headerfooter::Content, headerfooter::slotCount> slotContents;
    int stripPageMargin = 0;
    QString notice;
    qreal progressFraction = 0;
    // Chapter starts on the progress bar, from 0 to 1.
    QVector<double> progressTicks;

    bool showHeader() const { return chrome.header(); }

    bool showFooter() const { return chrome.footer(); }

    bool progressAtTop() const
    {
        return headerfooter::progressEdge(chrome) == headerfooter::BarEdge::Top;
    }

    // Chapter starts to draw, when the layout asks for ticks.
    QVector<double> shownTicks() const;

    bool progressAtBottom() const
    {
        return headerfooter::progressEdge(chrome) == headerfooter::BarEdge::Bottom;
    }

    int headerTextPixels() const
    {
        return ui::metrics::reading::textPixels(chrome.headerSize, false);
    }

    int footerTextPixels() const
    {
        return ui::metrics::reading::textPixels(chrome.footerSize, true);
    }

    // The header's accessible text: its slots from left to right.
    QString headerText() const;
    void setPanelBelowHeader(bool visible);
    int topHeight() const override;
    int bottomHeight() const override;

    qint64 imageKey() const override { return image.cacheKey(); }

    QImage bodyImage() const override { return image; }

    QRect headerTextRect() const;
    // The footer's text line, in page coordinates. Empty without a footer.
    QRect footerTextRect() const;
    // Rounded screen corners that touch the page's top or bottom edge.
    void setCornerRadii(int top, int bottom);
    // The space beside a strip's slot text. It grows to keep the text clear of
    // a rounded screen corner.
    int slotSide(bool footer, int inset = -1) const;
    // The ribbon that marks a bookmarked page, and the corner that toggles it.
    bool bookmarked = false;
    QRect ribbonRect() const;
    QRect bookmarkCorner() const;
    std::function<void(QPoint)> held;
    // An image hold takes precedence over text selection, including annotation mode.
    std::function<bool(QPoint)> imageHeld;
    int imageRetryAt(QPoint bodyPoint) const;

    void setLongPressDuration(int ms)
    {
        if (holdTimer.interval() != ms)
            holdTimer.setInterval(ms);
    }

    // Ends the current touch: no lookup, tap, swipe or light change follows.
    void cancelHold(bool cancelTurn = true);

    // Invalidates the held text/image, not the contact. Source time decides at
    // release: a long hold is consumed; a short tap or a swipe can still complete.
    void invalidateHoldTarget()
    {
        holdTarget = HoldTarget::Stale;
        holdTimer.stopTimeout();
    }

    // A vertical drag along the left edge changes brightness and one along
    // the right edge changes warmth, when each edge is enabled. `lightStarted`
    // receives true for warmth and may refuse the drag.
    bool brightnessEdge = true, warmthEdge = false;
    bool rightClickAnnotations = false;
    std::function<bool(bool)> lightStarted;
    std::function<void(double)> lightChanged;
    std::function<void(bool)> lightFinished;
    static QRegion annotationContour(const QVector<QRect> &rectangles, bool vertical = false);
    void setAnnotationInputEnabled(bool enabled);
    void setAnnotationHandles(const AnnotationGeometry &geometry,
                              Qt::ArrowType endArrow = Qt::NoArrow);
    QRect annotationHandleRect(bool start) const;
    QRegion annotationHandleHitRegion() const;
    // The full tap targets, even when the dots are drawn smaller.
    QRegion annotationHandleTapRegion() const;
    std::function<bool()> canPreviewHold;
    // Boundary -1 starts a new drag; 0 and 1 move the source start and end.
    std::function<bool(QPoint, int)> annotationDragStarted;
    std::function<void(QPoint)> annotationDragMoved;
    enum class DragEnd { Released, Cancelled, ShortTap };
    std::function<void(DragEnd)> annotationDragFinished;
    std::function<bool()> annotationEndHandleTapped;

    bool annotationContains(QPoint point) const { return draftContour.contains(point); }

    void annotate(const QVector<QRect> &draft, const QVector<QRect> &saved,
                  const QVector<QRect> &candidate = {}, bool vertical = false);
    void setSavedHighlights(const QVector<HighlightGeometry> &groups);
    // Install destination markup without queuing a separate overlay paint.
    // refreshContent consumes its old and new damage with the page image.
    void installAnnotationFrame(const QVector<QRect> &draft,
                                const QVector<HighlightGeometry> &saved, bool vertical = false,
                                const AnnotationGeometry *geometry = nullptr,
                                Qt::ArrowType endArrow = Qt::NoArrow);
    void mark(const QVector<QRect> &rectangles);
    void revealLinks(const QVector<QRect> &rectangles, const QVector<QRect> &footnotes = {});
    std::function<void(QPoint)> tapped;
    std::function<void(int)> swiped;
    std::function<void(bool upward)> swipedForMenu;

    // Available only while a completed input gesture calls tapped or swiped.
    quint32 gestureTimestamp() const { return gestureTime; }

    std::function<void()> annotationRequested;
    ReadingPage(QWidget *parent, std::function<void()> cancelAnimation);
    // Copy the cached page and chrome without widget layout or backing-store work.
    QImage snapshot(bool sleeping = false) const;
    bool needsImageCleanup(bool colorDisplay);
    // Cached chrome with the bookmark ribbon, without copying the page body.
    QImage stripSnapshot(bool footer) const override;
    void refreshContent(bool reading = false, bool now = false,
                        PageTurnRefreshStrength strength = PageTurnRefreshStrength::Standard,
                        bool einkPreview = false, bool colourPreview = true);
    bool deferChapterCount = false;
    void refreshStrips();

    bool sweeping() const override { return pageTurnAnimation.state() == QTimeLine::Running; }

    bool takePreviewSweepFrame() override;
    bool deferSweepInput(std::function<void()> input);

    void cancelSweepInput() override { pendingSweepInput = {}; }

    QRegion takeStrongPageTurnDamage() override;

    // The toolbar can be rebuilt while this page remains on screen.
    void setRefreshControls(QWidget *toolbar) { refreshControls = toolbar; }

    bool isRefreshToolbar(const QObject *object) const override
    {
        return refreshControls && refreshControls.data() == object;
    }

    bool refreshControlsVisible() const override
    {
        return refreshControls && refreshControls->isVisible();
    }

    // BOOX may prepare its canvas after the reader's post-turn refresh.
    QRegion pendingStrongPageTurnDamage() const override { return strongPageTurnDamage; }

    void consumeStrongPageTurnDamage(const QRegion &damage) override
    {
        strongPageTurnDamage -= damage;
    }

    // Set before refreshContent when the engine prepared the changed rectangle
    // from the image with this cache key to `image`. 0 means not prepared.
    QRect preparedDamage;
    qint64 preparedFrom = 0;

protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    std::function<void()> cancelAnimation;
    void stopPageAnimation();
    pageTurn::Style pageAnimationStyle = pageTurn::Style::Off;
    QTimeLine pageTurnAnimation;
    std::function<void()> pendingSweepInput;
    bool previewSweep = false, previewSweepFinished = false;
    QImage animationFrame, animationFrom, animationTo;
    QSize animationSweepSize;
    int animationTurnDirection = 0, animationStep = -1;
    // Text weight and family changes draw the strips again.
    using Slots = std::array<headerfooter::Content, 3>;
    using SlotAppearance = std::tuple<std::array<bool, 3>, int, int>;
    using HeaderState =
            std::tuple<Slots, std::array<headerfooter::Field, 3>, SlotAppearance, bool, bool, qreal,
                       QVector<double>, bool, int, int, qint64, int, QString>;
    using FooterState =
            std::tuple<Slots, std::array<headerfooter::Field, 3>, SlotAppearance, QString, bool,
                       bool, qreal, QVector<double>, int, int, qint64, int, QString>;
    Slots stripSlots(bool footer) const;
    std::array<headerfooter::Field, 3> stripFields(bool footer) const;
    SlotAppearance stripAppearance(bool footer) const;
    int slotInset(int slot) const;

    struct SlotWidths
    {
        int left, centreEdge, centreWidth, right, rightText;
    };

    SlotWidths slotWidths(const QFont &font, bool footer, bool sleeping) const;
    void paintSlots(QPainter &painter, const QRect &bounds, bool footer,
                    bool sleeping = false) const;
    bool panelBelowHeader = false;
    bool stripsBlank = false;
    bool hideStripText = false;
    int cornerTop = 0, cornerBottom = 0;
    HeaderState headerState;
    FooterState footerState;
    QImage renderedBody, headerPixels, footerPixels;
    QVector<ImagePlaceholder> placeholders;
    QPointer<QWidget> refreshControls;
    QRegion strongPageTurnDamage;

    // The refresh regions of the last two page images, by image cache key, so
    // a turn reads each page's region metadata once. A null image has key 0
    // and no regions, as the empty entries do.
    struct RegionEntry
    {
        qint64 key = 0;
        PageRefreshRegions regions;
    };

    std::array<RegionEntry, 2> regionCache;
    PageRefreshRegions refreshRegions(const QImage &source);
    QSize renderedSize;
    qint64 renderedPalette = 0;
    int renderedTop = -1, renderedBottom = -1;
    QRect renderedRibbon, renderedIllustration;
    QImage renderStrip(int height, const std::function<void(QPainter &)> &draw);
    QRegion renderStrips(bool geometryChanged, qint64 paletteKey);
    void paintHeader(QPainter &painter, bool sleeping = false) const;
    void paintBar(QPainter &painter, int edge, bool atTop) const;
    void paintFooter(QPainter &painter, bool sleeping = false) const;
    QColor pagePaper() const;
    void paintContents(QPainter &painter, bool sleeping = false,
                       QWidget *illustrationTarget = nullptr) const;
    void paintBody(QPainter &painter, QWidget *illustrationTarget) const;
    bool changingViewport = false;
    int headerRightWidth() const;
    ui::HoldTimer holdTimer;
    enum class HoldTarget { Current, Stale };
    HoldTarget holdTarget = HoldTarget::Stale;
    enum class HoldAction { None, Deferred, OnRelease };
    HoldAction holdAction = HoldAction::None;
    QVector<QRect> selection, revealedLinks, draftAnnotations, savedAnnotations,
            candidateAnnotations;
    QRegion draftContour, annotationColorRegion;
    QPainterPath draftOutline, candidateOutline;

    AnnotationHandles annotationHandles;
    // The handle under the finger, drawn larger until the press ends; -1 for none.
    int pressedHandle = -1;
    void setPressedHandle(int handle);
    bool annotationInputEnabled = false;
    AnnotationSelectionGesture annotationGesture;
    AnnotationToggleGesture annotationToggle;
    void beginPointer(QPointF point, const QInputEvent *event);
    void triggerHold();
    bool annotationVertical = false, installingAnnotationFrame = false;
    QRegion annotationFrameDamage;
    void damageAnnotations(const QRegion &dirty);
    QVector<HighlightGeometry> annotationColorGroups;

    struct PaintedHighlight
    {
        HighlightGeometry mark;
        QRegion visible;
    };

    QVector<PaintedHighlight> annotationTints;
    QVector<QRect> revealedOutlines, revealedFootnotes;
    QVector<QPainterPath> revealedCircles;
    QPainterPath revealedPress;
    void pressRevealedLink(QPoint point);
    void clearRevealedPress();
    bool tracking = false, moved = false, consumed = false;
    QPointF origin, latest;
    kobalt::ui::BrightnessGesture brightnessGesture;
    void updatePointer(const QInputEvent *event);
    void finishGesture(const QInputEvent *event);
    quint32 pressTime = 0, gestureTime = 0;
};

} // namespace kobalt
