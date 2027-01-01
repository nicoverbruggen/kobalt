#include "render/page_content.h"
#include "platform/api/reader_root.h"
#include "render/tap_zones.h"
#include "render/highlight_paint.h"
#include "ui/style/theme.h"
#include "ui/style/qt_font.h"
#include "ui/controls/text.h"
#include "ui/controls/icons.h"
#include "reading_page.h"
#include "engine/links.h"
#include "engine/types.h"
#include "render/bookmark_paint.h"
#include "render/page_turn_paint.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/controls/indicators/battery_indicator.h"
#include "model/appearance.h"
#include "support/percentage_text.h"
#include "support/diagnostics.h"
#include "ui/input/input.h"
#include "render/image_damage.h"
#include "render/page_refresh_regions.h"
#include <QVariant>
#include "platform/api/display_refresh.h"
#include "platform/api/reader_refresh.h"
#include "platform/api/safe_area.h"
#include <QScreen>
#include <QGuiApplication>
#include <QWindow>
#include <QPainter>
#include <QPaintEvent>
#include <QPointer>
#include <QtMath>
#include <QtCore/qnumeric.h>
#include <QTransform>
#include <QTouchEvent>
#include <QMouseEvent>
#include <QHideEvent>
#include <utility>
#include <algorithm>
#include <cmath>

namespace kobalt {
namespace metrics = ui::metrics;
using platform::textRefresh;

namespace {
// Resolve overlapping targets once when reveal mode changes. Keep the outer
// ellipse as a vector path so its edge remains smooth.
QPainterPath footnoteOutline(const QRect &reference, const QVector<QRect> &rectangles,
                             const QVector<QRect> &footnotes, int padding)
{
    QPainterPath circle;
    const auto target = footnoteTarget(reference, padding);
    circle.addEllipse(target);
    QVector<PageLink> neighbors;
    int own = -1;
    for (const auto &rect : rectangles) {
        const bool note = footnotes.contains(rect);
        if (rect == reference)
            own = neighbors.size();
        else if (!QRectF(rect).intersects(target)
                 && !(note && footnoteTarget(rect, padding).intersects(target)))
            continue;
        neighbors.append({ {}, { rect }, note ? LinkKind::Footnote : LinkKind::Passage });
    }
    if (neighbors.size() <= 1 || own < 0)
        return circle;
    QRegion excluded;
    const auto bounds = target.toAlignedRect();
    for (int y = bounds.top(); y <= bounds.bottom(); ++y) {
        int start = -1;
        for (int x = bounds.left(); x <= bounds.right() + 1; ++x) {
            const int winner = x <= bounds.right()
                    ? linkAtPoint(neighbors, QPoint(x, y), "all", padding).index
                    : -1;
            const bool lost = winner >= 0 && winner != own;
            if (lost && start < 0)
                start = x;
            else if (!lost && start >= 0) {
                excluded += QRect(start, y, x - start, 1);
                start = -1;
            }
        }
    }
    QPainterPath cut;
    cut.addRegion(excluded);
    return circle.subtracted(cut);
}

using headerfooter::Content;
using headerfooter::Field;
constexpr auto stripDigits = ui::TextDigits::Tabular;

// The battery sits beside the text at a little below the text height.
qreal batteryBody(const QFont &font)
{
    return qRound(font.pixelSize() * .75);
}

int textWidth(const QFont &font, Field field, const QString &text)
{
    if (text.isEmpty())
        return 0;
    return headerfooter::pageCount(field) ? qCeil(ui::halfSpacedWidth(font, text, stripDigits))
                                          : ui::interfaceTextWidth(text, font, stripDigits);
}

int iconWidth(const QFont &font, const Content &content)
{
    if (!content.batteryIcon)
        return 0;
    return qCeil(ui::batteryWidth(batteryBody(font)))
            + (content.text.isEmpty() ? 0 : int(metrics::reading::batteryGap));
}

int contentWidth(const QFont &font, Field field, const Content &content, bool sleeping = false)
{
    if (sleeping && field == Field::Time)
        return font.pixelSize();
    const auto textFont = content.batteryIcon && !content.text.isEmpty()
            ? ui::batteryTextFont(font, batteryBody(font), ui::headerFooterTextWeight())
            : font;
    return textWidth(textFont, field, content.text) + iconWidth(font, content);
}

int bookmarkWidth(int span)
{
    return qRound(span * .036);
}

// The center can take all the free space, but if the fields compete it keeps
// up to a third of the page. The ribbon follows the space left for the right field.
struct CentreSlot
{
    int edge, width, rightRoom;
};

CentreSlot centreSlot(int span, int leftEdge, int right, int rightWidth, int centreWidth,
                      int ribbon)
{
    const int gap = metrics::reading::headerTextGap;
    const int rightEdge = right + (rightWidth ? rightWidth + gap : 0) + ribbon;
    const int width = qMax(qMin(centreWidth, span / 3), span - 2 * qMax(leftEdge, rightEdge));
    const int edge = (span - width) / 2;
    return { edge, width, qMax(0, edge - right - gap - ribbon) };
}

// Draws one slot within `bounds`, eliding its text when it does not fit.
void paintContent(QPainter &painter, const QRect &bounds, int baseline, Field field,
                  const Content &content, Qt::Alignment align, const QColor &ink,
                  const QColor &paper, bool sleeping)
{
    if (sleeping && field == Field::Time) {
        const int size = qMin(painter.font().pixelSize(), qMin(bounds.width(), bounds.height()));
        if (size <= 0)
            return;
        const int x = align & Qt::AlignRight ? bounds.right() + 1 - size
                : align & Qt::AlignHCenter   ? bounds.x() + (bounds.width() - size) / 2
                                             : bounds.x();
        ui::paintOpeningIcon(painter, ui::ControlIcon::Lock,
                             QRectF(x, bounds.y() + (bounds.height() - size) / 2.0, size, size),
                             ink);
        return;
    }
    if (content.empty() || bounds.width() <= 0)
        return;
    const QFont font = painter.font();
    auto textFont = content.batteryIcon && !content.text.isEmpty()
            ? ui::batteryTextFont(font, batteryBody(font), ui::headerFooterTextWeight())
            : font;
    const int icon = iconWidth(font, content);
    const int room = qMax(0, bounds.width() - icon);
    QString text = content.text;
    int width = textWidth(textFont, field, text);
    if (width > room) {
        text = ui::headerFooterText(content, textFont, room);
        width = ui::interfaceTextWidth(text, textFont, stripDigits);
        field = Field::Nothing;
    }
    const int total = width + icon;
    const int x = align & Qt::AlignRight ? bounds.right() + 1 - total
            : align & Qt::AlignHCenter   ? bounds.x() + (bounds.width() - total) / 2
                                         : bounds.x();
    painter.save();
    painter.setClipRect(bounds, Qt::IntersectClip);
    painter.setFont(textFont);
    if (!text.isEmpty()) {
        if (content.batteryIcon)
            ui::drawOpticalPrivateText(painter, QRect(x, bounds.y(), width, bounds.height()), text,
                                       Qt::AlignLeft, ui::headerFooterTextWeight(), {},
                                       stripDigits);
        else
            ui::drawHeaderFooterText(painter, QRect(x, bounds.y(), width, bounds.height()),
                                     baseline, text, headerfooter::pageCount(field));
    }
    if (content.batteryIcon) {
        const qreal height = batteryBody(font);
        const qreal left = x + total - ui::batteryWidth(height);
        ui::paintBattery(painter,
                         QRectF(left, bounds.y() + (bounds.height() - height) / 2.0,
                                height * int(metrics::panel::batteryBodyWidth)
                                        / int(metrics::panel::batteryBodyHeight),
                                height),
                         content.battery, content.charging, ink, paper);
    }
    painter.restore();
}
} // namespace

QString ReadingPage::headerText() const
{
    QString text;
    for (int slot = 0; slot < 3; ++slot) {
        const auto &content = slotContents[slot];
        const auto part = !content.text.isEmpty()             ? content.text
                : content.batteryIcon && content.battery >= 0 ? strings::percentage(content.battery)
                                                              : QString();
        if (part.isEmpty())
            continue;
        text = text.isEmpty() ? part : strings::get("reader.chapter_position").arg(text, part);
    }
    return text;
}

ReadingPage::Slots ReadingPage::stripSlots(bool footer) const
{
    // Cache only visible content. The live slots keep updating while hidden.
    if (hideStripText)
        return {};
    const int first = footer ? 3 : 0;
    return { slotContents[first], slotContents[first + 1], slotContents[first + 2] };
}

std::array<headerfooter::Field, 3> ReadingPage::stripFields(bool footer) const
{
    const int first = footer ? 3 : 0;
    return { chrome.slotFields[first], chrome.slotFields[first + 1], chrome.slotFields[first + 2] };
}

ReadingPage::SlotAppearance ReadingPage::stripAppearance(bool footer) const
{
    const int first = footer ? 3 : 0;
    return SlotAppearance{ { chrome.greyscale[first], chrome.greyscale[first + 1],
                             chrome.greyscale[first + 2] },
                           slotInset(first),
                           slotInset(first + 2) };
}

int ReadingPage::headerRightWidth() const
{
    if (slotContents[2].empty())
        return 0;
    QFont header = font();
    header.setPixelSize(headerTextPixels());
    return slotWidths(header, false, false).rightText;
}

// The ribbon hangs just left of the header's top-right slot and runs a
// little past the strip. Without a strip it is shorter and stays in the top
// margin. Its size follows the screen, so it is the same on every density.
QRect ReadingPage::ribbonRect() const
{
    const int ribbonWidth = bookmarkWidth(width());
    const int strip = topHeight();
    const int ribbonHeight = strip ? qRound(strip * 1.2) : qRound(height() * .032);
    const int rightWidth = showHeader() ? headerRightWidth() : 0;
    const int rightInset = rightWidth ? slotInset(2) : int(metrics::reading::headerSide);
    const int right =
            width() - rightInset - (rightWidth ? rightWidth + metrics::reading::headerTextGap : 0);
    return QRect(right - ribbonWidth, 0, ribbonWidth, ribbonHeight);
}

QRect ReadingPage::bookmarkCorner() const
{
    const int w = qCeil(width() * .33), h = kobalt::ui::px(120);
    return QRect(width() - w, 0, w, h);
}

int ReadingPage::topHeight() const
{
    return (showHeader() ? metrics::reading::stripHeight(chrome.headerSize, chrome.stripPadding)
                         : 0)
            + (progressAtTop() ? ui::metrics::reading::progressHeight : 0);
}

int ReadingPage::bottomHeight() const
{
    return (showFooter() ? metrics::reading::stripHeight(chrome.footerSize, chrome.stripPadding)
                         : 0)
            + (progressAtBottom() ? ui::metrics::reading::progressHeight : 0);
}

QRect ReadingPage::headerTextRect() const
{
    if (!showHeader())
        return {};
    const int top = progressAtTop() ? int(metrics::reading::progressHeight) : 0;
    return { 0, top, width(), topHeight() - top };
}

QRect ReadingPage::footerTextRect() const
{
    if (!showFooter())
        return {};
    const int bar = progressAtBottom() ? int(metrics::reading::progressHeight) : 0;
    return { 0, height() - bottomHeight(), width(), bottomHeight() - bar };
}

void ReadingPage::setCornerRadii(int top, int bottom)
{
    if (cornerTop == top && cornerBottom == bottom)
        return;
    cornerTop = top;
    cornerBottom = bottom;
    update();
}

int ReadingPage::slotSide(bool footer, int inset) const
{
    if (inset < 0)
        inset = metrics::reading::headerSide;
    const auto text = footer ? footerTextRect() : headerTextRect();
    if (text.isEmpty())
        return inset;
    const int distance = footer ? height() - text.bottom() - 1 : text.top();
    const int corner = cornerInset(footer ? cornerBottom : cornerTop, distance);
    return qMax<int>(inset, corner ? corner + metrics::reading::batteryGap : 0);
}

int ReadingPage::slotInset(int slot) const
{
    // A field can be cleared or temporarily blank while its alignment is saved.
    const bool aligned = chrome.alignToMargin[slot] && !slotContents[slot].empty();
    return slotSide(headerfooter::footerSlot(slot), aligned ? stripPageMargin : -1);
}

void ReadingPage::cancelHold(bool cancelTurn)
{
    if (cancelTurn) {
        stopPageAnimation();
        cancelAnimation();
        kobalt::platform::cancelRefreshAnimation(platform::readerRoot(this));
        animationDirection = 0;
    }
    clearRevealedPress();
    holdTimer.stop();
    tracking = false;
    setPressedHandle(-1);
    if (annotationGesture.finishDrag() && annotationDragFinished)
        annotationDragFinished(DragEnd::Cancelled);
    const bool active = brightnessGesture.active();
    brightnessGesture.cancel();
    if (active && lightFinished)
        lightFinished(false);
}

void ReadingPage::revealLinks(const QVector<QRect> &rectangles, const QVector<QRect> &footnotes)
{
    if (revealedLinks == rectangles && revealedFootnotes == footnotes)
        return;
    cancelHold();
    const bool circlesChanged = revealedFootnotes != footnotes;
    revealedFootnotes = footnotes;
    QRegion dirty;
    for (const auto &outline : revealedOutlines)
        dirty += outline;
    const bool wereShown = !revealedLinks.isEmpty();
    revealedLinks = rectangles;
    // Pad each link, then split the space where padded links meet so that
    // links on consecutive lines, as in a contents page, keep separate outlines.
    const int pad = metrics::links::revealPadding, gap = metrics::links::revealGap;
    revealedOutlines.clear();
    revealedCircles.clear();
    QVector<QRect> ordinary;
    for (const auto &r : rectangles) {
        if (footnotes.contains(r))
            revealedCircles.append(footnoteOutline(r, rectangles, footnotes, pad));
        else
            ordinary.append(r);
    }
    for (const auto &r : ordinary)
        revealedOutlines += r.adjusted(-pad, -pad, pad, pad);
    for (int i = 0; i < ordinary.size(); ++i)
        for (int j = i + 1; j < ordinary.size(); ++j) {
            if (!revealedOutlines[i].intersects(revealedOutlines[j]))
                continue;
            const QRect &a = ordinary[i], &b = ordinary[j];
            const int shared = qMin(a.bottom(), b.bottom()) - qMax(a.top(), b.top());
            const bool sameLine = 2 * shared > qMin(a.height(), b.height());
            const int first = (sameLine ? a.left() <= b.left() : a.top() <= b.top()) ? i : j,
                      second = first == i ? j : i;
            auto &before = revealedOutlines[first], &after = revealedOutlines[second];
            if (sameLine) {
                const int middle = (ordinary[first].right() + ordinary[second].left()) / 2;
                before.setRight(qMin(before.right(), middle - gap / 2));
                after.setLeft(qMax(after.left(), middle + gap - gap / 2));
            } else {
                const int middle = (ordinary[first].bottom() + ordinary[second].top()) / 2;
                before.setBottom(qMin(before.bottom(), middle - gap / 2));
                after.setTop(qMax(after.top(), middle + gap - gap / 2));
            }
        }
    // Showing or hiding the outlines repaints the whole page as one rectangle:
    // MediaTek refreshes each page rectangle on its own, which would flash
    // once per link. A change between two sets of links repaints only their outlines.
    if (circlesChanged || !footnotes.isEmpty() || rectangles.isEmpty() == wereShown) {
        update();
        return;
    }
    for (const auto &outline : revealedOutlines)
        dirty += outline;
    if (!dirty.isEmpty())
        update(dirty.translated(0, topHeight()));
}

void ReadingPage::clearRevealedPress()
{
    if (revealedPress.isEmpty())
        return;
    const auto dirty = revealedPress.boundingRect().toAlignedRect().adjusted(-2, -2, 2, 2);
    revealedPress = {};
    update(dirty.translated(0, topHeight()));
}

void ReadingPage::pressRevealedLink(QPoint point)
{
    if (point.y() < 0 || point.y() >= height() - topHeight() - bottomHeight())
        return;
    QVector<PageLink> links;
    for (const auto &rect : revealedLinks)
        links.append({ {},
                       { rect },
                       revealedFootnotes.contains(rect) ? LinkKind::Footnote : LinkKind::Passage });
    const auto hit =
            linkAtPoint(links, point, "all", int(metrics::links::revealPadding), ui::px(6));
    if (hit.index < 0)
        return;
    const int note = revealedFootnotes.indexOf(hit.bounds);
    if (note >= 0)
        revealedPress = revealedCircles[note];
    else {
        int ordinary = 0;
        for (int i = 0; i < hit.index; ++i)
            if (!revealedFootnotes.contains(revealedLinks[i]))
                ++ordinary;
        revealedPress.addRect(revealedOutlines[ordinary]);
    }
    update(revealedPress.boundingRect()
                   .toAlignedRect()
                   .adjusted(-2, -2, 2, 2)
                   .translated(0, topHeight()));
}

QRegion ReadingPage::annotationContour(const QVector<QRect> &rectangles, bool vertical)
{
    QVector<QRect> parts;
    for (auto rect : rectangles) {
        if (rect.isEmpty()) {
            continue;
        }
        if (vertical) {
            rect = QRect(rect.y(), rect.x(), rect.height(), rect.width());
        }
        parts.append(rect);
    }
    std::sort(parts.begin(), parts.end(), [](const QRect &a, const QRect &b) {
        return a.top() < b.top() || (a.top() == b.top() && a.left() < b.left());
    });
    QRegion region;
    for (const auto &rect : parts) {
        region += rect;
    }
    for (int i = 0; i < parts.size(); ++i) {
        const auto &a = parts[i];
        for (int j = i + 1; j < parts.size(); ++j) {
            const auto &b = parts[j];
            const int height = qMin(a.height(), b.height());
            if (b.top() - a.bottom() - 1 > a.height() / 2) {
                break;
            }
            const int left = qMax(a.left(), b.left()), right = qMin(a.right(), b.right());
            const int gap = b.top() - a.bottom() - 1;
            if (gap > 0 && right >= left && gap <= height / 2) {
                region += QRect(left, a.bottom() + 1, right - left + 1, gap);
            }
            const int top = qMax(a.top(), b.top()), bottom = qMin(a.bottom(), b.bottom());
            if (bottom < top) {
                continue;
            }
            const auto &first = a.left() <= b.left() ? a : b;
            const auto &last = a.left() <= b.left() ? b : a;
            const int horizontalGap = last.left() - first.right() - 1;
            if (horizontalGap > 0 && horizontalGap <= qMin(a.height(), b.height()) / 2) {
                region += QRect(first.right() + 1, top, horizontalGap, bottom - top + 1);
            }
        }
    }
    if (!vertical) {
        return region;
    }
    return QTransform(0, 1, 1, 0, 0, 0).map(region);
}

void ReadingPage::setAnnotationInputEnabled(bool enabled)
{
    if (annotationInputEnabled == enabled)
        return;
    cancelHold();
    annotationInputEnabled = enabled;
    if (!enabled)
        setAnnotationHandles({});
}

QRect ReadingPage::annotationHandleRect(bool start) const
{
    const QRect dot = annotationHandles.rect(start ? 0 : 1, pressedHandle);
    return dot.isEmpty() ? QRect() : dot.translated(0, topHeight());
}

void ReadingPage::setPressedHandle(int handle)
{
    if (pressedHandle == handle)
        return;
    const int radius = metrics::selection::handlePressedRadius + metrics::selection::outline;
    for (int i : { pressedHandle, handle })
        if (i >= 0 && annotationHandles[i].visible)
            update(QRect(annotationHandles[i].center - QPoint(radius, radius)
                                 + QPoint(0, topHeight()),
                         QSize(2 * radius + 1, 2 * radius + 1)));
    pressedHandle = handle;
}

QRegion ReadingPage::annotationHandleTapRegion() const
{
    return annotationHandles.region(metrics::selection::handleRadius, topHeight());
}

QRegion ReadingPage::annotationHandleHitRegion() const
{
    return annotationHandles.region(metrics::selection::handleHitRadius, topHeight());
}

void ReadingPage::setAnnotationHandles(const AnnotationGeometry &geometry, Qt::ArrowType endArrow)
{
    const QSize body(width(), height() - topHeight() - bottomHeight());
    const QRegion dirty = annotationHandles.layout(geometry, endArrow, body, annotationInputEnabled,
                                                   pressedHandle);
    damageAnnotations(dirty);
}

void ReadingPage::annotate(const QVector<QRect> &draft, const QVector<QRect> &saved,
                           const QVector<QRect> &candidate, bool vertical)
{
    if (draftAnnotations == draft && savedAnnotations == saved && candidateAnnotations == candidate
        && annotationVertical == vertical) {
        return;
    }
    QRegion dirty;
    for (const auto &set :
         { draftAnnotations, savedAnnotations, candidateAnnotations, draft, saved, candidate }) {
        for (const auto &rect : set) {
            dirty += rect.adjusted(-ui::px(6), -ui::px(6), ui::px(6), ui::px(6));
        }
    }
    if (draftAnnotations != draft || annotationVertical != vertical) {
        draftContour = annotationContour(draft, vertical);
        draftOutline = {};
        draftOutline.addRegion(draftContour);
        draftOutline = draftOutline.simplified();
    }
    dirty += draftContour;
    draftAnnotations = draft;
    savedAnnotations = saved;
    if (saved.isEmpty()) {
        setSavedHighlights({});
    }
    candidateAnnotations = candidate;
    candidateOutline = {};
    candidateOutline.addRegion(annotationContour(candidate, vertical));
    candidateOutline = candidateOutline.simplified();
    if (draft.isEmpty())
        setAnnotationHandles({});
    annotationVertical = vertical;
    damageAnnotations(dirty);
}

void ReadingPage::setSavedHighlights(const QVector<HighlightGeometry> &groups)
{
    if (annotationColorGroups == groups) {
        return;
    }
    QRegion dirty;
    for (const auto &tint : annotationTints) {
        dirty += tint.visible;
    }
    const QRegion previousColor = annotationColorRegion;
    annotationColorRegion = {};
    annotationColorGroups = groups;
    annotationTints.clear();
    QRegion covered;
    for (int i = groups.size() - 1; i >= 0; --i) {
        QRegion region;
        for (const auto &r : groups[i].rectangles) {
            region += r;
        }
        dirty += region;
        const auto color = kobalt::render::highlightTint(groups[i].color);
        const QRegion visible = region - covered;
        annotationTints.append({ groups[i], visible });
        covered += region;
        if (color.red() != color.green() || color.green() != color.blue()) {
            annotationColorRegion += visible;
        }
    }
    const QPoint offset = mapTo(window(), QPoint(0, topHeight()));
    auto *root = platform::readerRoot(this);
    platform::setAnnotationRegions(root, annotationColorRegion.translated(offset),
                                   (previousColor | annotationColorRegion).translated(offset));
    kobalt::platform::setPageRefreshColour(
            root, !annotationColorRegion.isEmpty() || pageHasColour(image));
    damageAnnotations(dirty);
}

void ReadingPage::damageAnnotations(const QRegion &dirty)
{
    if (installingAnnotationFrame) {
        annotationFrameDamage += dirty;
    } else if (!dirty.isEmpty()) {
        stopPageAnimation();
        animationFrame = {};
        const auto pageDamage = dirty.translated(0, topHeight());
        if (previewDirectDamage && platform::annotationDragging(platform::readerRoot(this)))
            previewDirectDamage(pageDamage.translated(mapTo(window(), QPoint())));
        // MTK refreshes each damage rectangle separately, even after one Qt paint.
        update(pageDamage.boundingRect());
    }
}

void ReadingPage::installAnnotationFrame(const QVector<QRect> &draft,
                                         const QVector<HighlightGeometry> &saved, bool vertical,
                                         const AnnotationGeometry *geometry, Qt::ArrowType endArrow)
{
    QVector<QRect> rectangles;
    for (const auto &group : saved) {
        rectangles += group.rectangles;
    }
    installingAnnotationFrame = true;
    annotate(draft, rectangles, {}, vertical);
    setSavedHighlights(saved);
    setAnnotationHandles(geometry ? *geometry : AnnotationGeometry{}, endArrow);
    installingAnnotationFrame = false;
}

void ReadingPage::mark(const QVector<QRect> &rectangles)
{
    QRegion dirty;
    for (const auto &r : selection)
        dirty += r;
    selection = rectangles;
    for (const auto &r : selection)
        dirty += r;
    if (!dirty.isEmpty())
        update(dirty.translated(0, topHeight()));
}

ReadingPage::ReadingPage(QWidget *parent, std::function<void()> cancelAnimation)
    : ReaderRefreshPage(parent), cancelAnimation(std::move(cancelAnimation))
{
    Q_ASSERT(this->cancelAnimation);
    pageTurnAnimation.setObjectName("pageTurn");
    pageTurnAnimation.setParent(this);
    pageTurnAnimation.setDuration(180);
    pageTurnAnimation.setEasingCurve(QEasingCurve::InOutSine);
    connect(&pageTurnAnimation, &QTimeLine::valueChanged, this, [this](qreal value) {
        if (pageAnimationStyle == pageTurn::Style::Sweep) {
            const int step = kobalt::render::pageSweepStep(value, animationSweepSize);
            if (step == animationStep)
                return;
            animationStep = step;
        }
        if (animationTo.size() == size())
            update();
        else
            update(QRect(0, topHeight(), width(), renderedBody.height()));
    });
    connect(&pageTurnAnimation, &QTimeLine::finished, this, [this] {
        previewSweepFinished = std::exchange(previewSweep, false);
        animationFrom = animationTo = {};
        update();
        if (pendingSweepInput) {
            QTimer::singleShot(0, this, [this] {
                if (!sweeping()) {
                    if (auto input = std::exchange(pendingSweepInput, {}))
                        input();
                }
            });
        }
    });
    setObjectName("readingPage");
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    textRefresh(this);
    holdTimer.setParent(this);
    holdTimer.setObjectName("readingPageHoldTimer");
    holdTimer.setSingleShot(true);
    holdTimer.setInterval(metrics::lookup::holdMilliseconds);
    connect(&holdTimer, &QTimer::timeout, this, [this] {
        // Replacing a draft or closing a panel cannot be undone on a late tap.
        // Wait for a move or release that confirms the hold in source time.
        if (pressTime && holdTarget == HoldTarget::Current && annotationInputEnabled
            && annotationDragStarted && canPreviewHold && !canPreviewHold())
            holdAction = HoldAction::Deferred;
        else
            triggerHold();
    });
}

void ReadingPage::triggerHold()
{
    if (!tracking || moved || consumed || !revealedLinks.isEmpty())
        return;
    consumed = true;
    brightnessGesture.cancel();
    if (holdTarget == HoldTarget::Stale) {
        holdAction = HoldAction::OnRelease;
        return;
    }
    if (imageHeld && imageHeld(origin.toPoint() - QPoint(0, topHeight())))
        return;
    if (annotationInputEnabled && annotationDragStarted) {
        QPointer<ReadingPage> guard(this);
        const bool dragging = annotationDragStarted(origin.toPoint() - QPoint(0, topHeight()), -1);
        if (guard) {
            annotationGesture.setDragging(dragging);
            if (!dragging) {
                holdTarget = HoldTarget::Stale;
                holdAction = HoldAction::OnRelease;
            }
        }
        return;
    }
    // A non-draggable lookup has no preview to show before release.
    holdAction = HoldAction::OnRelease;
}

void ReadingPage::setPanelBelowHeader(bool visible)
{
    if (panelBelowHeader == visible)
        return;
    panelBelowHeader = visible;
    refreshContent();
}

QRegion ReadingPage::takeStrongPageTurnDamage()
{
    const auto changed = pendingStrongPageTurnDamage();
    consumeStrongPageTurnDamage(changed);
    return changed.translated(mapTo(platform::readerRoot(this), QPoint()));
}

bool ReadingPage::takePreviewSweepFrame()
{
    const bool finished = std::exchange(previewSweepFinished, false);
    return previewSweep || finished;
}

bool ReadingPage::deferSweepInput(std::function<void()> input)
{
    if (!previewSweep || !sweeping())
        return false;
    pendingSweepInput = std::move(input);
    return true;
}

void ReadingPage::stopPageAnimation()
{
    previewSweep = previewSweepFinished = false;
    cancelSweepInput();
    if (pageTurnAnimation.state() != QTimeLine::NotRunning) {
        pageTurnAnimation.stop();
        update();
    }
    animationFrom = animationTo = {};
    animationStep = -1;
}

void ReadingPage::setViewportTransition(bool active)
{
    if (changingViewport == active)
        return;
    changingViewport = active;
    if (active) {
        cancelHold();
        annotationToggle.cancelTouch();
        annotationToggle.cancelRight();
    }
    update();
}

void ReadingPage::setPageAnimationStyle(pageTurn::Style style)
{
    if (pageAnimationStyle == style)
        return;
    pageAnimationStyle = style;
    stopPageAnimation();
    animationFrame = style != pageTurn::Style::Off && !renderedBody.isNull()
            ? snapshot().copy(0, topHeight(), width(), renderedBody.height())
            : QImage();
}

PageRefreshRegions ReadingPage::refreshRegions(const QImage &source)
{
    const auto key = source.cacheKey();
    for (const auto &entry : regionCache)
        if (entry.key == key)
            return entry.regions;
    // Keep the page shown and the one before it: a turn asks for both, twice.
    regionCache[1] = regionCache[0];
    regionCache[0] = { key, pageRefreshRegions(source) };
    return regionCache[0].regions;
}

bool ReadingPage::needsImageCleanup(bool colorDisplay)
{
    if (renderedBody.isNull())
        return true;
    const auto regions = refreshRegions(renderedBody);
    return colorDisplay ? !regions.colour.isEmpty() || !annotationColorRegion.isEmpty()
                        : !regions.mono.isEmpty();
}

QRegion ReadingPage::renderStrips(bool geometryChanged, qint64 paletteKey)
{
    const int weight = kobalt::ui::interfaceBaseWeight() + kobalt::ui::headerFooterAddedWeight();
    // Each strip draws the bar on its own edge, so only that strip follows
    // the progress.
    const HeaderState nextHeader{ stripSlots(false),
                                  stripFields(false),
                                  stripAppearance(false),
                                  showHeader(),
                                  progressAtTop(),
                                  progressAtTop() ? progressFraction : 0,
                                  progressAtTop() ? shownTicks() : QVector<double>{},
                                  panelBelowHeader,
                                  width(),
                                  headerTextPixels(),
                                  paletteKey,
                                  weight,
                                  font().family() };
    const FooterState nextFooter{ stripSlots(true),
                                  stripFields(true),
                                  stripAppearance(true),
                                  notice,
                                  showFooter(),
                                  progressAtBottom(),
                                  progressAtBottom() ? progressFraction : 0,
                                  progressAtBottom() ? shownTicks() : QVector<double>{},
                                  width(),
                                  footerTextPixels(),
                                  paletteKey,
                                  weight,
                                  font().family() };
    QRegion dirty;
    const QRect ribbon = bookmarked ? ribbonRect() : QRect();
    if (ribbon != renderedRibbon) {
        dirty += ribbon;
        dirty += renderedRibbon;
        renderedRibbon = ribbon;
        if (parentWidget() && y() > 0)
            parentWidget()->update(QRect(0, 0, parentWidget()->width(), y()));
    }
    if (geometryChanged || nextHeader != headerState) {
        auto next = renderStrip(topHeight(), [this](QPainter &p) { paintHeader(p); });
        dirty += kobalt::render::imageDamage(headerPixels, next);
        headerPixels = next;
        headerState = nextHeader;
    }
    if (std::exchange(deferChapterCount, false) && !geometryChanged && dirty.isEmpty()
        && nextFooter != footerState) {
        auto previous = footerState;
        for (int i = 0; i < 3; ++i) {
            auto &old = std::get<0>(previous)[i];
            const auto &next = std::get<0>(nextFooter)[i];
            if (std::get<1>(nextFooter)[i] == headerfooter::Field::ChapterPagesLeft && !old.empty()
                && !next.empty())
                old = next;
        }
        if (previous == nextFooter) {
            diagnostic("chapter-count-deferred", {}, false);
            return dirty;
        }
    }
    if (geometryChanged || nextFooter != footerState) {
        auto next = renderStrip(bottomHeight(), [this](QPainter &p) { paintFooter(p); });
        dirty += kobalt::render::imageDamage(footerPixels, next)
                         .translated(0, height() - bottomHeight());
        footerPixels = next;
        footerState = nextFooter;
    }
    return dirty;
}

void ReadingPage::refreshStrips()
{
    // Covered strips still need current pixels when the overlay closes.
    auto dirty = renderStrips(false, palette().cacheKey());
    if (stripsHidden())
        return;
    dirty &= visibleRegion();
    if (!dirty.isEmpty())
        update(dirty);
}

void ReadingPage::refreshContent(bool reading, bool now, PageTurnRefreshStrength strength,
                                 bool einkPreview, bool colourPreview)
{
    const auto colors = palette();
    const bool geometryChanged = renderedSize != size() || renderedTop != topHeight()
            || renderedBottom != bottomHeight();
    const bool softwareAnimation = pageAnimationStyle != pageTurn::Style::Off;
    // Both pages contribute. Turning away from a large illustration still needs a full update.
    const auto oldRegions = refreshRegions(renderedBody);
    const auto newRegions = refreshRegions(image);
    const auto *screen = window();
    const QPoint pageOffset = mapTo(screen, QPoint(0, topHeight()));
    const platform::PageRefreshContent pageContent{
        (oldRegions.colour | newRegions.colour).translated(pageOffset),
        (oldRegions.mono | newRegions.mono).translated(pageOffset),
        !annotationColorRegion.isEmpty() || pageHasColour(image)
    };
    const bool fullUpdate = einkPreview
            && (platform::screenCleanupPending(screen)
                || pageContent.needsFullUpdate(screen->rect(), colourPreview));
    const bool animatedTurn = !changingViewport && softwareAnimation && reading
            && animationDirection && !geometryChanged && renderedPalette == colors.cacheKey()
            && !animationFrame.isNull() && !fullUpdate;
    QImage outgoing;
    if (animatedTurn) {
        if (einkPreview)
            outgoing = snapshot();
        else if (animationFrame.size() != renderedBody.size())
            outgoing = animationFrame.copy(0, topHeight(), width(), renderedBody.height());
        else
            outgoing = animationFrame;
    }
    if (geometryChanged || renderedPalette != colors.cacheKey()
        || (!animatedTurn
            && (renderedBody.cacheKey() != image.cacheKey() || !annotationFrameDamage.isEmpty())))
        stopPageAnimation();
    using kobalt::platform::RefreshIntent;
    const bool pageTurn = reading && !geometryChanged;
    const bool textTurn = pageTurn && renderedPalette == colors.cacheKey()
            && pageTextOnly(renderedBody) && pageTextOnly(image);

    QRegion dirty((preparedFrom && preparedFrom == renderedBody.cacheKey()
                                   && renderedBody.size() == image.size()
                           ? preparedDamage
                           : kobalt::render::imageDamage(renderedBody, image))
                          .translated(0, topHeight()));
    // A white image can replace a placeholder without changing any body
    // pixels. Include the overlay in the damage even on a prepared turn.
    if (renderedBody.cacheKey() != image.cacheKey()) {
        auto next = pagePlaceholders(image);
        if (next != placeholders) {
            for (const auto &item : placeholders)
                if (!next.contains(item))
                    dirty += item.bounds.translated(0, renderedTop);
            for (const auto &item : next)
                if (!placeholders.contains(item))
                    dirty += item.bounds.translated(0, topHeight());
            placeholders = std::move(next);
        }
    }
    preparedFrom = 0;
    dirty += annotationFrameDamage.translated(0, topHeight());
    annotationFrameDamage = {};
    if (pageTurn && strength == PageTurnRefreshStrength::Strong)
        strongPageTurnDamage = dirty;
    else if (geometryChanged || renderedPalette != colors.cacheKey()
             || renderedBody.cacheKey() != image.cacheKey())
        strongPageTurnDamage = {};
    if (reading || !dirty.isEmpty() || renderedBody.cacheKey() != image.cacheKey())
        deferChapterCount = false;
    renderedBody = image;
    renderedIllustration = newRegions.illustration.translated(0, topHeight());
    dirty += renderStrips(geometryChanged, colors.cacheKey());
    renderedSize = size();
    renderedTop = topHeight();
    renderedBottom = bottomHeight();
    renderedPalette = colors.cacheKey();
    // Keep separate UI strips separate. Reading frames use one rectangle
    // for page turns and completed passage jumps.
    if (reading)
        dirty = dirty.boundingRect();
    const int turn = std::exchange(animationDirection, 0);
    using kobalt::platform::PageTurnRefresh;
    const auto turnRefresh = !pageTurn                    ? PageTurnRefresh::None
            : strength == PageTurnRefreshStrength::Strong ? PageTurnRefresh::Strong
                                                          : PageTurnRefresh::Standard;
    kobalt::platform::requestReadingRefresh(
            this,
            { textTurn ? RefreshIntent::ReadingText : RefreshIntent::ReadingPage, pageContent,
              turnRefresh, pageTurn && !softwareAnimation ? turn : 0 });
    if (softwareAnimation) {
        animationFrame = snapshot();
        if (!einkPreview)
            animationFrame = animationFrame.copy(0, topHeight(), width(), renderedBody.height());
        if (animatedTurn && outgoing.size() == animationFrame.size()) {
            stopPageAnimation();
            animationFrom = outgoing;
            animationTo = animationFrame;
            animationTurnDirection = turn;
            // Pace updates to the active display. Recheck on each turn because
            // Android can change refresh rate or move the window to a display.
            const auto *handle = window()->windowHandle();
            const auto *display = handle ? handle->screen() : QGuiApplication::primaryScreen();
            const qreal rate = display ? display->refreshRate() : 60;
            const int interval =
                    qMax(1, qRound(1000 / (std::isfinite(rate) && rate > 0 ? rate : 60)));
            animationSweepSize = einkPreview ? screen->size() : animationTo.size();
            pageTurnAnimation.setUpdateInterval(interval);
            pageTurnAnimation.setEasingCurve(einkPreview ? QEasingCurve::Linear
                                                         : QEasingCurve::InOutSine);
            pageTurnAnimation.setDuration(
                    einkPreview ? interval * pageTurn::sweepBandCount(animationSweepSize) : 180);
            previewSweep = einkPreview;
            pageTurnAnimation.start();
        }
    }
    // `now` paints and flushes before returning, without a trip through the event loop.
    if (geometryChanged) {
        if (now)
            repaint();
        else
            update();
    } else if (!dirty.isEmpty()) {
        if (now)
            repaint(dirty);
        else
            update(dirty);
    }
}

void ReadingPage::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    if (stripsBlank || pageTurnAnimation.state() == QTimeLine::NotRunning) {
        // Only a live paint of the illustration can request a panel update.
        // Header repaints, snapshots and animation frames keep their normal policy.
        const bool illustration =
                !renderedIllustration.isEmpty() && event->region().intersects(renderedIllustration);
        if (stripsBlank) {
            // The ribbon extends into the body. Paint the page underneath
            // it for the Zen menu, leaving the ribbon in sleep snapshots.
            painter.fillRect(event->rect(), pagePaper());
            paintBody(painter, illustration ? this : nullptr);
        } else {
            paintContents(painter, false, illustration ? this : nullptr);
        }
        return;
    }
    const auto paintSweep = [&] {
        render::paintPageTurn(painter, animationFrom, animationTo, pageTurnAnimation.currentValue(),
                              animationTurnDirection, pageAnimationStyle, animationSweepSize);
    };
    if (animationTo.size() == size()) {
        paintSweep();
        return;
    }
    const QRect body(0, topHeight(), width(), renderedBody.height());
    painter.save();
    painter.setClipRegion(QRegion(rect()) - QRegion(body), Qt::IntersectClip);
    paintContents(painter);
    painter.restore();
    painter.translate(0, topHeight());
    paintSweep();
}

QImage ReadingPage::stripSnapshot(bool footer) const
{
    auto strip = footer ? footerPixels : headerPixels;
    const int top = footer ? height() - bottomHeight() : 0;
    const QRect ribbon = renderedRibbon.translated(0, -top);
    if (!strip.isNull() && ribbon.intersects(strip.rect())) {
        QPainter painter(&strip);
        kobalt::render::paintBookmarkRibbon(painter, ribbon, palette().color(QPalette::WindowText));
    }
    return strip;
}

QImage ReadingPage::snapshot(bool sleeping) const
{
    QImage frame(size(), QImage::Format_RGB32);
    if (!frame.isNull()) {
        QPainter painter(&frame);
        paintContents(painter, sleeping);
    }
    return frame;
}

int ReadingPage::ReflowLayout::lineHeight() const
{
    return qMax(1, qRound(qMax(1, fontPixels) * qMax(minimumLineSpacing, lineSpacing) / 100.0));
}

void ReadingPage::ReflowLayout::paintText(QPainter &painter, const QRect &text,
                                          const QColor &ink) const
{
    const int count = qBound(1, columns, 2);
    const int gap = qMax(0, columnSpacing);
    const int columnWidth = (text.width() - (count - 1) * gap) / count;
    const int pixels = qMax(1, fontPixels);
    const int line = lineHeight();
    const int barHeight = qMax(1, pixels / 2);
    if (columnWidth <= 0)
        return;
    for (int column = 0; column < count; ++column) {
        const int left = text.left() + column * (columnWidth + gap);
        int row = 0;
        for (int y = text.top(); y + line <= text.bottom() + 1; y += line, ++row) {
            const int indent = row % 6 == 0 ? qMin(pixels, columnWidth / 4) : 0;
            const int length = row % 6 == 5 ? columnWidth * 3 / 4 : columnWidth - indent;
            painter.fillRect(left + indent, y + (line - barHeight) / 2, length, barHeight, ink);
        }
    }
}

namespace {
void paintImagePlaceholder(QPainter &painter, const QRect &area, bool failed, bool dark)
{
    const int line = metrics::reading::loadingOutline;
    const int side = qMin(area.width(), area.height());
    if (side < 4 * line)
        return;
    const int edge = dark ? 85 : 170;
    const int ink = dark ? 170 : 85;
    painter.save();
    painter.setClipRect(area, Qt::IntersectClip);
    ui::paintEdges(painter, area,
                   ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                   QColor(edge, edge, edge), line);
    const int padding = qMin(int(metrics::reading::loadingGap), side / 6);
    const int size = qMin(int(metrics::reading::loadingIcon), side - 2 * padding);
    QRect icon(0, 0, size, size);
    icon.moveCenter(area.center());
    ui::paintOpeningIcon(painter, failed ? ui::ControlIcon::Refresh : ui::ControlIcon::Image, icon,
                         QColor(ink, ink, ink));
    painter.restore();
}
} // namespace

int ReadingPage::imageRetryAt(QPoint bodyPoint) const
{
    for (const auto &item : placeholders)
        if (item.failedResource >= 0 && item.bounds.contains(bodyPoint))
            return item.failedResource;
    return -1;
}

void ReadingPage::paintBody(QPainter &painter, QWidget *illustrationTarget) const
{
    if (changingViewport) {
        const QRect body(0, topHeight(), width(), qMax(0, height() - topHeight() - bottomHeight()));
        const auto text = body.marginsRemoved(reflowLayout.margins);
        painter.save();
        painter.setClipRect(body);
        reflowLayout.paintText(painter, text, ui::dividerColor(this));
        painter.restore();
        // Marks and hit targets belong to the old page coordinates.
        return;
    }
    if (illustrationTarget) {
        painter.save();
        platform::prepareImagePaint(illustrationTarget, painter,
                                    platform::ImageSurface::Illustration);
    }
    painter.drawImage(0, topHeight(), renderedBody);
    if (illustrationTarget)
        painter.restore();
    for (const auto &item : placeholders)
        paintImagePlaceholder(painter, item.bounds.translated(0, topHeight()),
                              item.failedResource >= 0, ui::darkTheme(this));
    if (!savedAnnotations.isEmpty()) {
        auto tints = annotationTints;
        if (tints.isEmpty()) {
            QRegion region;
            for (const auto &r : savedAnnotations) {
                region += r;
            }
            tints.append({ { savedAnnotations, "gray" }, region });
        }
        const bool vertical = kobalt::render::verticalHighlights(renderedBody);
        for (const auto &tint : tints) {
            painter.save();
            painter.translate(0, topHeight());
            kobalt::render::paintHighlightMark(painter, tint.mark.rectangles, tint.visible,
                                               kobalt::render::highlightTint(tint.mark.color),
                                               tint.mark.style, ui::darkTheme(this), vertical);
            painter.restore();
        }
    }
    painter.save();
    painter.translate(0, topHeight());
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(palette().color(QPalette::WindowText), int(metrics::selection::outline)));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(draftOutline);
    painter.drawPath(candidateOutline);
    const QColor selectionInk = palette().color(QPalette::WindowText);
    const QPen barPen(selectionInk, ui::px(5), Qt::SolidLine, Qt::RoundCap);
    painter.setBrush(selectionInk);
    for (int i = 0; i < 2; ++i) {
        const auto &handle = annotationHandles[i];
        if (!handle.visible)
            continue;
        painter.setPen(barPen);
        painter.drawLine(handle.bar);
        painter.setPen(Qt::NoPen);
        const int radius = annotationHandles.radius(i, pressedHandle);
        painter.drawEllipse(handle.center, radius, radius);
        if (handle.arrow == Qt::NoArrow)
            continue;
        const int direction = handle.arrow == Qt::LeftArrow ? -1 : 1;
        const int half = ui::px(10);
        const QPoint tip = handle.center + QPoint(direction * half, 0);
        QPainterPath arrow;
        arrow.moveTo(handle.center - QPoint(direction * half, 0));
        arrow.lineTo(tip);
        arrow.moveTo(tip + QPoint(-direction * ui::px(8), -ui::px(8)));
        arrow.lineTo(tip);
        arrow.lineTo(tip + QPoint(-direction * ui::px(8), ui::px(8)));
        painter.strokePath(
                arrow, QPen(pagePaper(), ui::px(3), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    }
    painter.restore();
    if (!revealedCircles.isEmpty()) {
        painter.save();
        painter.setClipRect(
                QRect(0, topHeight(), width(), height() - topHeight() - bottomHeight()));
        painter.translate(0, topHeight());
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath fill;
        fill.setFillRule(Qt::WindingFill);
        for (const auto &circle : revealedCircles)
            fill.addPath(circle);
        const bool dark = ui::darkTheme(this);
        painter.setCompositionMode(dark ? QPainter::CompositionMode_Screen
                                        : QPainter::CompositionMode_Multiply);
        painter.fillPath(fill, ui::themeColors(dark).pressedPaper);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter.setPen(
                QPen(palette().color(QPalette::WindowText), int(metrics::links::revealOutline)));
        painter.setBrush(Qt::NoBrush);
        for (const auto &circle : revealedCircles)
            painter.drawPath(circle);
        painter.restore();
    }
    if (!revealedOutlines.isEmpty()) {
        QRegion linkRegion;
        for (const auto &r : revealedOutlines)
            linkRegion += r.translated(0, topHeight());
        const bool dark = ui::darkTheme(this);
        painter.save();
        // Tint the paper without covering the rendered text. The union keeps
        // the tint even where the rectangles of one link overlap.
        painter.setClipRegion(linkRegion);
        painter.setCompositionMode(dark ? QPainter::CompositionMode_Screen
                                        : QPainter::CompositionMode_Multiply);
        painter.fillRect(linkRegion.boundingRect(), ui::themeColors(dark).pressedPaper);
        painter.restore();
        const int outline = metrics::links::revealOutline;
        for (const auto &r : revealedOutlines)
            ui::paintEdges(painter, r.translated(0, topHeight()),
                           ui::Edges(Qt::TopEdge) | Qt::BottomEdge | Qt::LeftEdge | Qt::RightEdge,
                           palette().color(QPalette::WindowText), outline);
    }
    if (!revealedPress.isEmpty()) {
        painter.save();
        painter.setClipRect(
                QRect(0, topHeight(), width(), height() - topHeight() - bottomHeight()));
        painter.translate(0, topHeight());
        painter.setRenderHint(QPainter::Antialiasing);
        const bool dark = ui::darkTheme(this);
        painter.setCompositionMode(dark ? QPainter::CompositionMode_Screen
                                        : QPainter::CompositionMode_Multiply);
        painter.fillPath(revealedPress, dark ? QColor(65, 65, 65) : QColor(190, 190, 190));
        painter.restore();
    }
    painter.save();
    painter.setCompositionMode(QPainter::CompositionMode_Difference);
    for (const auto &r : selection)
        painter.fillRect(r.translated(0, topHeight()), Qt::white);
    painter.restore();
}

void ReadingPage::setStripTextHidden(bool hidden)
{
    if (hideStripText == hidden)
        return;
    hideStripText = hidden;
    refreshStrips();
}

void ReadingPage::setStripsHidden(bool hidden)
{
    if (stripsBlank == hidden)
        return;
    stripsBlank = hidden;
    update(QRect(0, 0, width(), topHeight()));
    update(renderedRibbon);
    update(QRect(0, height() - bottomHeight(), width(), bottomHeight()));
}

void ReadingPage::paintContents(QPainter &painter, bool sleeping, QWidget *illustrationTarget) const
{
    const int top = topHeight(), bottom = bottomHeight();
    const auto transform = painter.deviceTransform();
    const auto format = renderedBody.format();
    const bool opaqueBody = !changingViewport
            && (format == QImage::Format_RGB32 || format == QImage::Format_RGBX8888)
            && renderedBody.size() == QSize(width(), height() - top - bottom)
            && renderedBody.devicePixelRatio() == 1 && painter.opacity() == 1
            && painter.compositionMode() == QPainter::CompositionMode_SourceOver
            && !painter.hasClipping() && transform.type() <= QTransform::TxTranslate
            && transform.dx() == std::floor(transform.dx())
            && transform.dy() == std::floor(transform.dy());
    const auto paper = pagePaper();
    if (opaqueBody) {
        // The image supplies every body pixel, including in a fresh sleep snapshot.
        painter.fillRect(0, 0, width(), top, paper);
        painter.fillRect(0, height() - bottom, width(), bottom, paper);
    } else {
        painter.fillRect(rect(), paper);
    }
    paintBody(painter, illustrationTarget);
    if (sleeping) {
        painter.save();
        painter.setFont(font());
        painter.setPen(palette().color(QPalette::WindowText));
        paintHeader(painter, true);
        painter.translate(0, height() - bottom);
        paintFooter(painter, true);
        painter.restore();
    } else {
        painter.drawImage(0, 0, headerPixels);
        painter.drawImage(0, height() - bottom, footerPixels);
    }
    if (!changingViewport)
        kobalt::render::paintBookmarkRibbon(painter, renderedRibbon,
                                            palette().color(QPalette::WindowText));
}

bool ReadingPage::event(QEvent *event)
{
    if (changingViewport) {
        switch (event->type()) {
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
        case QEvent::TouchEnd:
        case QEvent::TouchCancel:
        case QEvent::MouseButtonPress:
        case QEvent::MouseMove:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
            event->accept();
            return true;
        default:
            break;
        }
    }
    if (event->type() == QEvent::TouchBegin || event->type() == QEvent::TouchUpdate
        || event->type() == QEvent::TouchEnd) {
        const QRect body(0, topHeight(), width(), height() - topHeight() - bottomHeight());
        const auto result = annotationToggle.touch(static_cast<QTouchEvent *>(event), body,
                                                   [this] { cancelHold(); });
        if (result != AnnotationToggleGesture::Result::Pass) {
            if (result == AnnotationToggleGesture::Result::Toggle && revealedLinks.isEmpty()
                && annotationRequested)
                annotationRequested();
            event->accept();
            return true;
        }
        const auto points = kobalt::ui::touchPositions(static_cast<QTouchEvent *>(event));
        if (event->type() == QEvent::TouchBegin) {
            if (points.size() == 1)
                beginPointer(points.first(), static_cast<QTouchEvent *>(event));
            else
                cancelHold();
        }
        if (points.size() != 1)
            cancelHold();
        if (tracking) {
            latest = points.first();
            QPointer<ReadingPage> guard(this);
            updatePointer(static_cast<QTouchEvent *>(event));
            if (!guard)
                return true;
        }
        if (!tracking || moved)
            holdTimer.stop();
        if (event->type() == QEvent::TouchEnd)
            finishGesture(static_cast<QTouchEvent *>(event));
        event->accept();
        return true;
    }
    if (event->type() == QEvent::TouchCancel) {
        annotationToggle.cancelTouch();
        cancelHold();
        event->accept();
        return true;
    }
    return QWidget::event(event);
}

void ReadingPage::beginPointer(QPointF point, const QInputEvent *event)
{
    cancelHold(!previewSweep);
    tracking = true;
    pressTime = quint32(event->timestamp());
    moved = consumed = false;
    holdAction = HoldAction::None;
    annotationGesture.press();
    holdTarget = HoldTarget::Current;
    // A hold begun on a placeholder cannot turn into a viewer or lookup
    // request if the image finishes loading under the finger.
    for (const auto &item : placeholders)
        if (item.bounds.contains(point.toPoint() - QPoint(0, topHeight())))
            holdTarget = HoldTarget::Stale;
    origin = latest = point;
    if (!revealedLinks.isEmpty()) {
        pressRevealedLink(point.toPoint() - QPoint(0, topHeight()));
        return;
    }
    if (annotationInputEnabled && annotationDragStarted) {
        const auto hit = annotationHandles.hit(point.toPoint() - QPoint(0, topHeight()));
        if (hit.boundary >= 0) {
            annotationGesture.press(hit);
            setPressedHandle(hit.boundary);
            return;
        }
    }
    brightnessGesture.begin(origin, size(), brightnessEdge, warmthEdge);
    holdTimer.start(event);
}

void ReadingPage::mousePressEvent(QMouseEvent *event)
{
    if (rightClickAnnotations && ui::isPointerMouse(event) && event->button() == Qt::RightButton) {
        cancelHold();
        origin = ui::mousePosition(event);
        annotationToggle.pressRight(event->buttons());
        event->accept();
        return;
    }
    annotationToggle.cancelRight();
    if (!kobalt::ui::isPointerMouse(event) || event->button() != Qt::LeftButton)
        return;
    beginPointer(kobalt::ui::mousePosition(event), event);
}

void ReadingPage::mouseMoveEvent(QMouseEvent *event)
{
    if (rightClickAnnotations && annotationToggle.trackingRight() && ui::isPointerMouse(event)) {
        annotationToggle.moveRight(event->buttons(), ui::mousePosition(event) - origin);
        event->accept();
        return;
    }
    if (!tracking || !kobalt::ui::isPointerMouse(event))
        return;
    latest = kobalt::ui::mousePosition(event);
    updatePointer(event);
}

void ReadingPage::mouseReleaseEvent(QMouseEvent *event)
{
    if (rightClickAnnotations && ui::isPointerMouse(event) && event->button() == Qt::RightButton) {
        const bool request =
                annotationToggle.releaseRight(event->buttons(), ui::mousePosition(event) - origin);
        if (request && revealedLinks.isEmpty() && annotationRequested) {
            annotationRequested();
        }
        event->accept();
        return;
    }
    annotationToggle.cancelRight();
    if (!tracking || !kobalt::ui::isPointerMouse(event) || event->button() != Qt::LeftButton)
        return;
    latest = kobalt::ui::mousePosition(event);
    QPointer<ReadingPage> guard(this);
    updatePointer(event);
    if (guard)
        finishGesture(event);
}

void ReadingPage::hideEvent(QHideEvent *event)
{
    setViewportTransition(false);
    annotationToggle.cancelTouch();
    annotationToggle.cancelRight();
    cancelHold();
    QWidget::hideEvent(event);
}

QColor ReadingPage::pagePaper() const
{
    return ui::themeColors(ui::darkTheme(this)).paper;
}

QImage ReadingPage::renderStrip(int height, const std::function<void(QPainter &)> &draw)
{
    if (!height)
        return {};
    QImage result(width(), height, QImage::Format_RGB32);
    result.fill(pagePaper());
    QPainter painter(&result);
    painter.setFont(font());
    painter.setPen(palette().color(QPalette::WindowText));
    draw(painter);
    return result;
}

// The centre slot is centred on the page, not in a third of it, so a long
// centre keeps its middle while the sides keep their own width. When the
// three do not fit, the sides give way first, down to a third each.
ReadingPage::SlotWidths ReadingPage::slotWidths(const QFont &font, bool footer, bool sleeping) const
{
    const int first = footer ? 3 : 0;
    // The sleep snapshot keeps the awake ribbon, so keep the clock's header space too.
    int widths[3];
    for (int slot = 0; slot < 3; ++slot)
        widths[slot] = contentWidth(font, chrome.slotFields[first + slot],
                                    slotContents[first + slot], sleeping && footer);
    const int left = slotInset(first), right = slotInset(first + 2);
    const int gap = metrics::reading::headerTextGap;
    // The bookmark ribbon hangs left of the top-right slot; keep text off it.
    const int ribbon = footer ? 0 : bookmarkWidth(width()) + gap;
    int leftRoom = width() - left - right, rightRoom = leftRoom - ribbon;
    int centreEdge = 0, centreWidth = 0;
    if (widths[1]) {
        const int leftEdge = left + (widths[0] ? widths[0] + gap : 0);
        const auto space = centreSlot(width(), leftEdge, right, widths[2], widths[1], ribbon);
        centreEdge = space.edge;
        centreWidth = space.width;
        leftRoom = space.edge - left - gap;
        rightRoom = space.rightRoom;
    } else if (widths[0] && widths[2] && widths[0] + widths[2] + gap > leftRoom - ribbon) {
        const int shared = leftRoom - ribbon - gap;
        // A long name can take an ellipsis. Keep the opposite page count intact.
        const auto name = [](Field field) {
            return field == Field::BookTitle || field == Field::Chapter || field == Field::Author;
        };
        const auto leftField = chrome.slotFields[first], rightField = chrome.slotFields[first + 2];
        if (name(leftField) && headerfooter::pageCount(rightField) && widths[2] <= shared)
            leftRoom = shared - widths[2];
        else if (name(rightField) && headerfooter::pageCount(leftField) && widths[0] <= shared)
            leftRoom = widths[0];
        else
            leftRoom = shared * widths[0] / (widths[0] + widths[2]);
        rightRoom = shared - leftRoom;
    }
    rightRoom = qMax(0, rightRoom);
    return { qMax(0, leftRoom), centreEdge, centreWidth, rightRoom, qMin(widths[2], rightRoom) };
}

void ReadingPage::paintSlots(QPainter &painter, const QRect &bounds, bool footer,
                             bool sleeping) const
{
    if (hideStripText)
        return;
    const int first = footer ? 3 : 0;
    const QFont font = painter.font();
    const auto space = slotWidths(font, footer, sleeping);
    const auto ink = palette().color(QPalette::WindowText), paper = pagePaper();
    const int baseline = ui::centeredTextBaseline(bounds, font);
    const auto drawSlot = [&](int slot, const QRect &box, Qt::Alignment align) {
        painter.save();
        if (chrome.greyscale[slot])
            painter.setOpacity(painter.opacity() * headerfooter::greyscaleOpacity);
        paintContent(painter, box, baseline, chrome.slotFields[slot], slotContents[slot], align,
                     ink, paper, sleeping);
        painter.restore();
    };
    drawSlot(first, QRect(slotInset(first), bounds.y(), space.left, bounds.height()),
             Qt::AlignLeft);
    if (space.centreWidth > 0)
        drawSlot(first + 1, QRect(space.centreEdge, bounds.y(), space.centreWidth, bounds.height()),
                 Qt::AlignHCenter);
    drawSlot(first + 2,
             QRect(width() - slotInset(first + 2) - space.right, bounds.y(), space.right,
                   bounds.height()),
             Qt::AlignRight);
}

void ReadingPage::paintHeader(QPainter &painter, bool sleeping) const
{
    QFont font = painter.font();
    font.setPixelSize(headerTextPixels());
    painter.setFont(font);
    if (showHeader())
        paintSlots(painter, headerTextRect(), false, sleeping);
    if (progressAtTop())
        paintBar(painter, metrics::reading::progressRuleEdge, true);
    if (panelBelowHeader)
        painter.fillRect(0, topHeight() - metrics::control::border, width(),
                         metrics::control::border, ui::dividerColor(this));
}

void ReadingPage::paintFooter(QPainter &painter, bool sleeping) const
{
    if (showFooter()) {
        QFont font = painter.font();
        font.setPixelSize(footerTextPixels());
        painter.setFont(font);
        const auto bounds = footerTextRect().translated(0, bottomHeight() - height());
        if (!notice.isEmpty()) {
            const int room = width() - 2 * slotSide(true);
            const auto text = ui::elideInterfaceText(notice, font, room);
            const int x = (bounds.width() - ui::interfaceTextWidth(text, font)) / 2;
            painter.save();
            painter.setClipRect(bounds, Qt::IntersectClip);
            ui::drawTextAtBaseline(painter, x, ui::centeredTextBaseline(bounds, font), text,
                                   ui::headerFooterTextWeight(), ui::TextDigits::Default);
            painter.restore();
        } else
            paintSlots(painter, bounds, true, sleeping);
    }
    if (progressAtBottom())
        paintBar(painter, bottomHeight() - metrics::reading::progressRuleEdge, false);
}

QVector<double> ReadingPage::shownTicks() const
{
    return chrome.progressTicks ? progressTicks : QVector<double>{};
}

void paintProgressBar(QPainter &painter, int span, int edge, bool atTop, qreal fraction,
                      const QVector<double> &ticks, const ProgressBarColors &colors)
{
    const int rule = metrics::reading::progressRuleHeight;
    const int fill = metrics::reading::progressFillHeight;
    const int gap = 2 * metrics::control::border;
    const int filled = qRound(span * fraction);
    const int ruleTop = atTop ? edge - rule : edge;
    const int fillTop = atTop ? edge : edge - fill;
    painter.fillRect(QRect(filled, ruleTop, span - filled, rule), colors.rest);
    painter.fillRect(QRect(0, ruleTop, filled, rule), colors.ink);
    painter.fillRect(QRect(0, fillTop, filled, fill), colors.ink);
    const int top = qMin(ruleTop, fillTop);
    for (const double tick : ticks) {
        const int x = qRound(span * tick) - gap / 2;
        painter.fillRect(QRect(x, top, gap, rule + fill), colors.paper);
    }
}

void ReadingPage::paintBar(QPainter &painter, int edge, bool atTop) const
{
    paintProgressBar(
            painter, width(), edge, atTop, progressFraction, shownTicks(),
            { palette().color(QPalette::WindowText), ui::themeColors(this).outline, pagePaper() });
}

void ReadingPage::updatePointer(const QInputEvent *event)
{
    if (holdAction == HoldAction::Deferred && !holdTimer.beforeThreshold(event)) {
        holdAction = HoldAction::None;
        QPointer<ReadingPage> guard(this);
        triggerHold();
        if (!guard || !tracking)
            return;
    }
    moved |= (latest - origin).manhattanLength() > metrics::lookup::moveTolerance;
    if (!revealedLinks.isEmpty()) {
        if (moved)
            clearRevealedPress();
        return;
    }
    if (moved)
        holdTimer.stop();
    if (annotationInputEnabled && annotationGesture.canStartDrag(moved, consumed)
        && annotationDragStarted) {
        QPointer<ReadingPage> guard(this);
        const bool dragging = annotationDragStarted(
                annotationGesture.target(origin.toPoint() - QPoint(0, topHeight())),
                annotationGesture.boundary());
        if (!guard)
            return;
        annotationGesture.setDragging(dragging);
        if (dragging) {
            consumed = true;
            brightnessGesture.cancel();
        }
    }
    if (annotationGesture.active()) {
        if (annotationDragMoved)
            annotationDragMoved(
                    annotationGesture.target(latest.toPoint() - QPoint(0, topHeight())));
        return;
    }
    const bool active = brightnessGesture.active();
    if ((!consumed || active) && brightnessGesture.move(latest)) {
        const bool warmth = brightnessGesture.edge() == kobalt::ui::BrightnessGesture::Edge::Right;
        if (!active && (!lightStarted || !lightStarted(warmth))) {
            brightnessGesture.cancel();
            return;
        }
        consumed = true;
        holdTimer.stop();
        if (lightChanged)
            lightChanged(brightnessGesture.moved(latest));
    }
}

void ReadingPage::finishGesture(const QInputEvent *event)
{
    QPointer<ReadingPage> guard(this);
    if (holdTimer.finish(event))
        triggerHold();
    if (!guard || !tracking)
        return;
    tracking = false;
    setPressedHandle(-1);

    // A navigation callback can destroy the reader.
    struct SourceTime
    {
        QPointer<ReadingPage> page;

        ~SourceTime()
        {
            if (page)
                page->gestureTime = 0;
        }
    } sourceTime{ this };

    gestureTime = pressTime;
    if (!revealedLinks.isEmpty()) {
        clearRevealedPress();
        if (!moved && !consumed && tapped)
            tapped(origin.toPoint());
        return;
    }
    // A timeout can start a selection before Qt delivers a queued release.
    // Only undo a stationary new selection. A handle drag has no hold threshold.
    const bool shortTap = !moved && holdTimer.beforeThreshold(event);
    if (holdAction == HoldAction::OnRelease) {
        if (!shortTap) {
            if (holdTarget == HoldTarget::Current && held)
                held(origin.toPoint() - QPoint(0, topHeight()));
            return;
        }
        consumed = false;
    }
    if (annotationGesture.finishDrag()) {
        brightnessGesture.cancel();
        const bool undo = shortTap && annotationGesture.boundary() < 0;
        if (annotationDragFinished)
            annotationDragFinished(undo ? DragEnd::ShortTap : DragEnd::Released);
        if (!guard || !undo)
            return;
        consumed = false;
    }
    const bool brightnessActive = brightnessGesture.active();
    brightnessGesture.cancel();
    if (brightnessActive && lightFinished)
        lightFinished(true);
    if (consumed)
        return;
    if (annotationGesture.endTapped(moved) && annotationEndHandleTapped
        && annotationEndHandleTapped())
        return;
    const auto delta = latest - origin;
    if (qAbs(delta.x()) >= qMax(100, width() / 10) && qAbs(delta.x()) > qAbs(delta.y()) * 1.5) {
        if (swiped)
            swiped(delta.x() < 0 ? 1 : -1);
    } else if (qAbs(delta.y()) >= qMax(48, height() / 12) && qAbs(delta.y()) > qAbs(delta.x()) * 1.5
               && tapZones::inMenuSwipeZone(origin.x() / qMax(1, width()))) {
        if (swipedForMenu)
            swipedForMenu(delta.y() < 0);
    } else if (!moved && tapped) {
        tapped(origin.toPoint());
    }
}
} // namespace kobalt
