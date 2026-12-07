#include "render/page_content.h"
#include "platform/api/reader_root.h"
#include "render/tap_zones.h"
#include "render/highlight_paint.h"
#include "ui/style/theme.h"
#include "support/qt_font.h"
#include "ui/controls/text.h"
#include "ui/controls/icons.h"
#include "reading_page.h"
#include "engine/links.h"
#include "engine/types.h"
#include "render/bookmark_paint.h"
#include "render/page_turn_paint.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/controls/panels.h"
#include "support/percentage_text.h"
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
#include <QPointer>
#include <QtMath>
#include <QtCore/qnumeric.h>
#include <QTransform>
#include <QTouchEvent>
#include <QMouseEvent>
#include <QTextBoundaryFinder>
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

// Draws one slot within `bounds`, eliding its text when it does not fit.
void paintContent(QPainter &painter, const QRect &bounds, Field field, const Content &content,
                  Qt::Alignment align, const QColor &ink, const QColor &paper, bool sleeping)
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
    const auto textFont = content.batteryIcon && !content.text.isEmpty()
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
        else if (headerfooter::pageCount(field))
            ui::drawHalfSpaced(painter, x, bounds, text, ui::headerFooterTextWeight(), stripDigits);
        else
            ui::drawInterfaceText(painter, QRect(x, bounds.y(), width, bounds.height()), text,
                                  Qt::AlignLeft | Qt::AlignVCenter, ui::headerFooterTextWeight(),
                                  {}, stripDigits);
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
    QFont header = font();
    header.setPixelSize(headerTextPixels());
    return qMin(contentWidth(header, chrome.slotFields[2], slotContents[2]), width() / 3);
}

// The ribbon hangs just left of the header's top-right slot and runs a
// little past the strip. Without a strip it is shorter and stays in the top
// margin. Its size follows the screen, so it is the same on every density.
QRect ReadingPage::ribbonRect() const
{
    const int ribbonWidth = qRound(width() * .036);
    const int strip = topHeight();
    const int ribbonHeight = strip ? qRound(strip * 1.2) : qRound(height() * .032);
    const int rightWidth = showHeader() ? headerRightWidth() : 0;
    const int rightInset = rightWidth && chrome.alignToMargin[2]
            ? slotInset(2)
            : int(metrics::reading::headerSide);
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
    return slotSide(headerfooter::footerSlot(slot),
                    chrome.alignToMargin[slot] ? stripPageMargin : -1);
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
    if (std::exchange(annotationDragging, false) && annotationDragFinished)
        annotationDragFinished(true);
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
    const int index = start ? 0 : 1;
    const auto &handle = annotationHandles[index];
    if (!handle.visible)
        return {};
    // A held handle is drawn larger, so its repaint covers that size.
    const int radius = annotationHandleRadius(index);
    return QRect(handle.center - QPoint(radius, radius) + QPoint(0, topHeight()),
                 QSize(2 * radius + 1, 2 * radius + 1));
}

int ReadingPage::annotationHandleRadius(int index) const
{
    const auto &handle = annotationHandles[index];
    const int radius = index == pressedHandle || handle.arrow != Qt::NoArrow
            ? int(metrics::selection::handlePressedRadius)
            : int(metrics::selection::handleRadius);
    return radius - handle.radiusReduction;
}

QRect ReadingPage::annotationHandlePaintRect(int index) const
{
    const auto &handle = annotationHandles[index];
    if (!handle.visible)
        return {};
    const int padding = ui::px(4);
    const auto bar = QRect(handle.bar.p1(), handle.bar.p2())
                             .normalized()
                             .translated(0, topHeight())
                             .adjusted(-padding, -padding, padding, padding);
    return annotationHandleRect(index == 0).united(bar);
}

QRegion ReadingPage::annotationHandleRegion(int radius) const
{
    QRegion region;
    for (const auto &handle : annotationHandles) {
        if (handle.visible) {
            const QPoint center = handle.center + QPoint(0, topHeight());
            const int extent = handle.arrow == Qt::NoArrow
                    ? radius
                    : qMax(radius, int(metrics::selection::handlePressedRadius));
            region += QRegion(
                    QRect(center - QPoint(extent, extent), QSize(2 * extent + 1, 2 * extent + 1)),
                    QRegion::Ellipse);
        }
    }
    return region;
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
    return annotationHandleRegion(metrics::selection::handleRadius);
}

QRegion ReadingPage::annotationHandleHitRegion() const
{
    return annotationHandleRegion(metrics::selection::handleHitRadius);
}

void ReadingPage::setAnnotationHandles(const AnnotationGeometry &geometry, Qt::ArrowType endArrow)
{
    QRegion dirty;
    for (int i = 0; i < 2; ++i) {
        const auto &edge = i == 0 ? geometry.start : geometry.end;
        auto &handle = annotationHandles[i];
        AnnotationHandle next;
        next.visible = annotationInputEnabled && edge.visible && !geometry.rectangles.isEmpty();
        if (next.visible) {
            next.arrow = i == 1 ? endArrow : Qt::NoArrow;
            const auto corner = i == 0 ? edge.first : edge.last;
            const auto span = (i == 0 ? edge.last : edge.first) - corner;
            const int length = span.manhattanLength();
            const auto inward = span / qMax(1, length);
            next.center = corner - inward * ui::px(6);
            next.bar = QLine(edge.first, edge.last);
            // Use the size of the text edge, including in vertical writing.
            next.radiusReduction = qBound(0, (ui::px(55) - length) / 4, ui::px(4));
            const int extent = next.arrow == Qt::NoArrow
                    ? int(metrics::selection::handleRadius)
                    : int(metrics::selection::handlePressedRadius);
            next.center.setX(qBound(extent, next.center.x(), qMax(extent, width() - extent - 1)));
            next.center.setY(
                    qBound(extent, next.center.y(),
                           qMax(extent, height() - topHeight() - bottomHeight() - extent - 1)));
            next.target = (edge.first + edge.last) / 2 - edge.outward * ui::px(4);
        }
        if (handle.visible == next.visible && handle.center == next.center
            && handle.target == next.target && handle.bar == next.bar && handle.arrow == next.arrow
            && handle.radiusReduction == next.radiusReduction)
            continue;
        dirty += annotationHandlePaintRect(i).translated(0, -topHeight());
        handle = next;
        dirty += annotationHandlePaintRect(i).translated(0, -topHeight());
    }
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
    root->setProperty("reader_annotation_regions",
                      QVariant::fromValue(annotationColorRegion.translated(offset)));
    root->setProperty(
            "reader_annotation_repairs",
            QVariant::fromValue(root->property("reader_annotation_repairs").value<QRegion>()
                                | (previousColor | annotationColorRegion).translated(offset)));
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
        if (previewDirectDamage
            && platform::readerRoot(this)->property("reader_annotation_drag").toBool())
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
    : QWidget(parent), cancelAnimation(std::move(cancelAnimation))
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
    connect(&holdTimer, &QTimer::timeout, this, [this] { triggerHold(); });
}

void ReadingPage::triggerHold()
{
    if (!tracking || moved || consumed || !revealedLinks.isEmpty())
        return;
    consumed = true;
    brightnessGesture.cancel();
    if (holdTarget == HoldTarget::Stale)
        return;
    if (imageHeld && imageHeld(origin.toPoint() - QPoint(0, topHeight())))
        return;
    if (annotationInputEnabled && annotationDragStarted) {
        QPointer<ReadingPage> guard(this);
        const bool dragging = annotationDragStarted(origin.toPoint() - QPoint(0, topHeight()), -1);
        if (guard)
            annotationDragging = dragging;
        return;
    }
    if (held)
        held(origin.toPoint() - QPoint(0, topHeight()));
}

void ReadingPage::setPanelBelowHeader(bool visible)
{
    if (panelBelowHeader == visible)
        return;
    panelBelowHeader = visible;
    refreshContent();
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

void ReadingPage::setReflowText(const QString &text)
{
    wordLengths.clear();
    QTextBoundaryFinder words(QTextBoundaryFinder::Word, text);
    int start = -1;
    do {
        const auto reasons = words.boundaryReasons();
        if ((reasons & QTextBoundaryFinder::EndOfItem) && start >= 0) {
            const auto word = text.mid(start, words.position() - start);
            wordLengths.append(qMax(1, int(word.toUcs4().size())));
            start = -1;
        }
        if (reasons & QTextBoundaryFinder::StartOfItem)
            start = words.position();
    } while (words.toNextBoundary() >= 0 && wordLengths.size() < 64);
    // The sample arrives while the placeholder is shown.
    if (changingViewport)
        update();
}

void ReadingPage::setViewportTransition(bool active)
{
    if (changingViewport == active)
        return;
    changingViewport = active;
    if (active) {
        cancelHold();
        multipleTouch = annotationTouch = rightPressed = rightMoved = false;
        touchOrigins.clear();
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
    if (geometryChanged || nextHeader != headerState) {
        auto next = renderStrip(topHeight(), [this](QPainter &p) { paintHeader(p); });
        dirty += kobalt::render::imageDamage(headerPixels, next);
        headerPixels = next;
        headerState = nextHeader;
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
    preparedFrom = 0;
    dirty += annotationFrameDamage.translated(0, topHeight());
    annotationFrameDamage = {};
    if (pageTurn && strength == PageTurnRefreshStrength::Strong)
        strongPageTurnDamage = dirty;
    else if (geometryChanged || renderedPalette != colors.cacheKey()
             || renderedBody.cacheKey() != image.cacheKey())
        strongPageTurnDamage = {};
    renderedBody = image;
    dirty += renderStrips(geometryChanged, colors.cacheKey());
    const QRect ribbon = bookmarked ? ribbonRect() : QRect();
    if (ribbon != renderedRibbon) {
        dirty += ribbon;
        dirty += renderedRibbon;
        renderedRibbon = ribbon;
        if (parentWidget() && y() > 0)
            parentWidget()->update(QRect(0, 0, parentWidget()->width(), y()));
    }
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

void ReadingPage::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    // Paper over the header and footer while Zen mode's menu is open. The
    // menu's groups lie over the rest of the page.
    const auto paintCovers = [&] {
        if (!stripsBlank)
            return;
        const auto paper = pagePaper();
        painter.fillRect(0, 0, width(), topHeight(), paper);
        painter.fillRect(0, height() - bottomHeight(), width(), bottomHeight(), paper);
    };
    if (pageTurnAnimation.state() == QTimeLine::NotRunning) {
        paintContents(painter);
        paintCovers();
        return;
    }
    const auto paintSweep = [&] {
        render::paintPageTurn(painter, animationFrom, animationTo, pageTurnAnimation.currentValue(),
                              animationTurnDirection, pageAnimationStyle, animationSweepSize);
    };
    if (animationTo.size() == size()) {
        paintSweep();
        paintCovers();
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
    return qMax(1, qRound(qMax(1, fontPixels) * qMax(100, lineSpacing) / 100.0));
}

void ReadingPage::ReflowLayout::paintText(QPainter &painter, const QRect &text,
                                          const QVector<int> &words, const QColor &ink) const
{
    const int count = qBound(1, columns, 2);
    const int gap = qMax(0, columnSpacing);
    const int columnWidth = (text.width() - (count - 1) * gap) / count;
    const int pixels = qMax(1, fontPixels);
    const int line = lineHeight();
    const int barHeight = qMax(1, pixels / 2);
    if (columnWidth > 0) {
        int word = 0;
        const int space = qMax(1, qRound(pixels * .33));
        for (int column = 0; column < count; ++column) {
            const int left = text.left() + column * (columnWidth + gap);
            int row = 0;
            for (int y = text.top(); y + line <= text.bottom() + 1; y += line, ++row) {
                const int barTop = y + (line - barHeight) / 2;
                if (words.isEmpty()) {
                    const int indent = row % 6 == 0 ? qMin(pixels, columnWidth / 4) : 0;
                    const int length = row % 6 == 5 ? columnWidth * 3 / 4 : columnWidth - indent;
                    painter.fillRect(QRect(left + indent, barTop, length, barHeight), ink);
                    continue;
                }
                int x = 0;
                while (x < columnWidth) {
                    const int length = qBound(1, qRound(words[word] * pixels * .45), columnWidth);
                    if (x && x + length > columnWidth)
                        break;
                    painter.fillRect(QRect(left + x, barTop, length, barHeight), ink);
                    x += length + space;
                    word = (word + 1) % words.size();
                }
            }
        }
    }
}

void ReadingPage::paintBody(QPainter &painter) const
{
    if (changingViewport) {
        const QRect body(0, topHeight(), width(), qMax(0, height() - topHeight() - bottomHeight()));
        const auto text = body.marginsRemoved(reflowLayout.margins);
        painter.save();
        painter.setClipRect(body);
        reflowLayout.paintText(painter, text, wordLengths, ui::dividerColor(this));
        painter.restore();
        // Marks and hit targets belong to the old page coordinates.
        return;
    }
    painter.drawImage(0, topHeight(), renderedBody);
    if (!savedAnnotations.isEmpty()) {
        auto tints = annotationTints;
        if (tints.isEmpty()) {
            QRegion region;
            for (const auto &r : savedAnnotations) {
                region += r;
            }
            tints.append({ { savedAnnotations, "gray" }, region });
        }
        for (const auto &tint : tints) {
            painter.save();
            painter.translate(0, topHeight());
            kobalt::render::paintHighlightMark(painter, tint.mark.rectangles, tint.visible,
                                               kobalt::render::highlightTint(tint.mark.color),
                                               tint.mark.style, ui::darkTheme(this));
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
        const int radius = annotationHandleRadius(i);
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

void ReadingPage::setStripsHidden(bool hidden)
{
    if (stripsBlank == hidden)
        return;
    stripsBlank = hidden;
    update(QRect(0, 0, width(), topHeight()));
    update(QRect(0, height() - bottomHeight(), width(), bottomHeight()));
}

void ReadingPage::paintContents(QPainter &painter, bool sleeping) const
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
    paintBody(painter);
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

bool ReadingPage::annotationCenter(QPointF point) const
{
    const QRect body(0, topHeight(), width(), height() - topHeight() - bottomHeight());
    return QRectF(body.left() + body.width() / 3., body.top() + body.height() / 3.,
                  body.width() / 3., body.height() / 3.)
            .contains(point);
}

bool ReadingPage::annotationTouchEvent(QTouchEvent *event)
{
    const auto contacts = ui::touchContacts(event);
    if (event->type() == QEvent::TouchBegin) {
        touchClock.start();
        touchOrigins.clear();
        multipleTouch = false;
        annotationTouch = true;
    }
    int active = 0;
    for (const auto &contact : contacts) {
        if (!touchOrigins.contains(contact.id)) {
            if (touchClock.elapsed() > 150 || !annotationCenter(contact.position)) {
                annotationTouch = false;
            }
            if (touchOrigins.size() < 3) {
                touchOrigins.insert(contact.id, contact.position);
            }
        }
        if ((contact.position - touchOrigins.value(contact.id)).manhattanLength()
            > metrics::lookup::moveTolerance) {
            annotationTouch = false;
        }
        if (!contact.released) {
            ++active;
        }
    }
    if (touchOrigins.size() > 1 && !multipleTouch) {
        multipleTouch = true;
        if (active != 2) {
            annotationTouch = false;
        }
        cancelHold();
    }
    if (touchOrigins.size() > 2 || touchClock.elapsed() > 350) {
        annotationTouch = false;
    }
    // A first contact alone is still eligible when the second arrives shortly after it.
    if (!multipleTouch && touchOrigins.size() == 1 && event->type() == QEvent::TouchBegin) {
        annotationTouch = annotationCenter(contacts.first().position);
    }
    if (!multipleTouch) {
        return false;
    }
    if (event->type() == QEvent::TouchEnd || active == 0) {
        const bool request = annotationTouch;
        multipleTouch = annotationTouch = false;
        touchOrigins.clear();
        if (request && revealedLinks.isEmpty() && annotationRequested) {
            annotationRequested();
        }
    }
    event->accept();
    return true;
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
        if (annotationTouchEvent(static_cast<QTouchEvent *>(event))) {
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
            updatePointer();
        }
        if (!tracking || moved)
            holdTimer.stop();
        if (event->type() == QEvent::TouchEnd) {
            QPointer<ReadingPage> guard(this);
            if (holdTimer.finish(static_cast<QTouchEvent *>(event)))
                triggerHold();
            if (!guard)
                return true;
            finishGesture();
        }
        event->accept();
        return true;
    }
    if (event->type() == QEvent::TouchCancel) {
        multipleTouch = annotationTouch = false;
        touchOrigins.clear();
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
    annotationEndHandlePressed = false;
    holdTarget = HoldTarget::Current;
    origin = latest = point;
    if (!revealedLinks.isEmpty()) {
        pressRevealedLink(point.toPoint() - QPoint(0, topHeight()));
        return;
    }
    annotationDragOffset = {};
    annotationPointerBoundary = -1;
    if (annotationInputEnabled) {
        int nearest = -1;
        qreal distance = qreal(metrics::selection::handleHitRadius)
                * int(metrics::selection::handleHitRadius);
        const QPoint body = point.toPoint() - QPoint(0, topHeight());
        for (int i = 0; i < 2; ++i) {
            const auto &handle = annotationHandles[i];
            const QPoint delta = body - handle.center;
            const qreal squared = QPoint::dotProduct(delta, delta);
            if (handle.visible && squared <= distance) {
                nearest = i;
                distance = squared;
            }
        }
        if (nearest >= 0 && annotationDragStarted) {
            const auto &handle = annotationHandles[nearest];
            annotationDragOffset = body - handle.target;
            // Resolve a press as a drag only after movement. The larger hit
            // area overlaps nearby words, which must still accept taps.
            annotationPointerBoundary = nearest;
            const int radius = handle.arrow == Qt::NoArrow
                    ? int(metrics::selection::handleRadius)
                    : int(metrics::selection::handlePressedRadius);
            annotationEndHandlePressed = nearest == 1 && distance <= radius * radius;
            setPressedHandle(nearest);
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
        rightPressed = event->buttons() == Qt::RightButton;
        rightMoved = false;
        event->accept();
        return;
    }
    rightPressed = false;
    if (!kobalt::ui::isPointerMouse(event) || event->button() != Qt::LeftButton)
        return;
    beginPointer(kobalt::ui::mousePosition(event), event);
}

void ReadingPage::mouseMoveEvent(QMouseEvent *event)
{
    if (rightClickAnnotations && rightPressed && ui::isPointerMouse(event)) {
        rightMoved |= event->buttons() != Qt::RightButton
                || (ui::mousePosition(event) - origin).manhattanLength()
                        > metrics::lookup::moveTolerance;
        event->accept();
        return;
    }
    if (!tracking || !kobalt::ui::isPointerMouse(event))
        return;
    latest = kobalt::ui::mousePosition(event);
    updatePointer();
}

void ReadingPage::mouseReleaseEvent(QMouseEvent *event)
{
    if (rightClickAnnotations && ui::isPointerMouse(event) && event->button() == Qt::RightButton) {
        const bool request = rightPressed && !rightMoved && event->buttons() == Qt::NoButton
                && (ui::mousePosition(event) - origin).manhattanLength()
                        <= metrics::lookup::moveTolerance;
        rightPressed = false;
        if (request && revealedLinks.isEmpty() && annotationRequested) {
            annotationRequested();
        }
        event->accept();
        return;
    }
    rightPressed = false;
    if (!kobalt::ui::isPointerMouse(event) || event->button() != Qt::LeftButton)
        return;
    latest = kobalt::ui::mousePosition(event);
    updatePointer();
    QPointer<ReadingPage> guard(this);
    if (holdTimer.finish(event))
        triggerHold();
    if (!guard)
        return;
    finishGesture();
}

void ReadingPage::hideEvent(QHideEvent *event)
{
    setViewportTransition(false);
    multipleTouch = annotationTouch = rightPressed = false;
    touchOrigins.clear();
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
void ReadingPage::paintSlots(QPainter &painter, const QRect &bounds, bool footer,
                             bool sleeping) const
{
    const int first = footer ? 3 : 0;
    const QFont font = painter.font();
    int widths[3];
    for (int slot = 0; slot < 3; ++slot)
        widths[slot] = contentWidth(font, chrome.slotFields[first + slot],
                                    slotContents[first + slot], sleeping);
    const int left = slotInset(first), right = slotInset(first + 2);
    const int gap = metrics::reading::headerTextGap;
    // The bookmark ribbon hangs left of the top-right slot; keep text off it.
    const int ribbon = footer ? 0 : qRound(width() * .036) + gap;
    int leftRoom = width() - left - right, rightRoom = leftRoom - ribbon;
    QRect centre;
    if (widths[1]) {
        int edge = qMax(left + (widths[0] ? widths[0] + gap : 0),
                        right + (widths[2] ? widths[2] + gap : 0) + ribbon);
        int centreWidth = width() - 2 * edge;
        const int least = qMin(widths[1], width() / 3);
        if (centreWidth < least) {
            centreWidth = least;
            edge = (width() - centreWidth) / 2;
        }
        centre = QRect(edge, bounds.y(), centreWidth, bounds.height());
        leftRoom = edge - left - gap;
        rightRoom = edge - right - gap - ribbon;
    } else if (widths[0] && widths[2] && widths[0] + widths[2] + gap > leftRoom - ribbon) {
        const int shared = leftRoom - ribbon - gap;
        leftRoom = shared * widths[0] / (widths[0] + widths[2]);
        rightRoom = shared - leftRoom;
    }
    const auto ink = palette().color(QPalette::WindowText), paper = pagePaper();
    const auto drawSlot = [&](int slot, const QRect &box, Qt::Alignment align) {
        painter.save();
        if (chrome.greyscale[slot])
            painter.setOpacity(painter.opacity() * headerfooter::greyscaleOpacity);
        paintContent(painter, box, chrome.slotFields[slot], slotContents[slot], align, ink, paper,
                     sleeping);
        painter.restore();
    };
    drawSlot(first, QRect(left, bounds.y(), qMax(0, leftRoom), bounds.height()), Qt::AlignLeft);
    if (!centre.isEmpty())
        drawSlot(first + 1, centre, Qt::AlignHCenter);
    drawSlot(first + 2,
             QRect(width() - right - qMax(0, rightRoom), bounds.y(), qMax(0, rightRoom),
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
            ui::drawInterfaceText(painter, bounds, ui::elideInterfaceText(notice, font, room),
                                  Qt::AlignCenter, ui::headerFooterTextWeight());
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

void paintProgressBar(QPainter &painter, int left, int span, int edge, bool atTop, qreal fraction,
                      const QVector<double> &ticks, const ProgressBarColors &colors)
{
    const int rule = metrics::reading::progressRuleHeight;
    const int fill = metrics::reading::progressFillHeight;
    const int gap = 2 * metrics::control::border;
    const int filled = qRound(span * fraction);
    const int ruleTop = atTop ? edge - rule : edge;
    const int fillTop = atTop ? edge : edge - fill;
    painter.fillRect(QRect(left + filled, ruleTop, span - filled, rule), colors.rest);
    painter.fillRect(QRect(left, ruleTop, filled, rule), colors.ink);
    painter.fillRect(QRect(left, fillTop, filled, fill), colors.ink);
    const int top = qMin(ruleTop, fillTop);
    for (const double tick : ticks) {
        const int x = left + qRound(span * tick) - gap / 2;
        painter.fillRect(QRect(x, top, gap, rule + fill), colors.paper);
    }
}

void ReadingPage::paintBar(QPainter &painter, int edge, bool atTop) const
{
    paintProgressBar(
            painter, 0, width(), edge, atTop, progressFraction, shownTicks(),
            { palette().color(QPalette::WindowText), ui::themeColors(this).outline, pagePaper() });
}

void ReadingPage::updatePointer()
{
    moved |= (latest - origin).manhattanLength() > metrics::lookup::moveTolerance;
    if (!revealedLinks.isEmpty()) {
        if (moved)
            clearRevealedPress();
        return;
    }
    if (moved)
        holdTimer.stop();
    if (annotationInputEnabled && annotationPointerBoundary >= 0 && !annotationDragging && !consumed
        && moved && annotationDragStarted) {
        annotationDragging = annotationDragStarted(origin.toPoint() - QPoint(0, topHeight())
                                                           - annotationDragOffset,
                                                   annotationPointerBoundary);
        if (annotationDragging) {
            consumed = true;
            brightnessGesture.cancel();
        }
    }
    if (annotationDragging) {
        if (annotationDragMoved)
            annotationDragMoved(latest.toPoint() - QPoint(0, topHeight()) - annotationDragOffset);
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

void ReadingPage::finishGesture()
{
    holdTimer.stop();
    if (!tracking)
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
    if (std::exchange(annotationDragging, false)) {
        brightnessGesture.cancel();
        if (annotationDragFinished)
            annotationDragFinished(false);
        return;
    }
    const bool brightnessActive = brightnessGesture.active();
    brightnessGesture.cancel();
    if (brightnessActive && lightFinished)
        lightFinished(true);
    if (consumed)
        return;
    if (!moved && annotationEndHandlePressed && annotationEndHandleTapped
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
