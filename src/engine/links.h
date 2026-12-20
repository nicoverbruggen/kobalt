#pragma once
#include <QString>
#include <QRect>
#include <QVector>
#include <limits>

namespace kobalt {
enum class LinkKind { None, Passage, Footnote, Website, Unavailable, Unresolved };

struct LinkLookup
{
    bool noteOnly = false;
    bool moreFootnotes = false;
};

struct PageLink
{
    QString source;
    QVector<QRect> rectangles;
    LinkKind kind = LinkKind::None;

    bool possibleFootnote() const
    {
        return kind == LinkKind::Footnote || kind == LinkKind::Unresolved;
    }

    bool tappable(const QString &mode) const
    {
        return mode == "all" || (mode == "footnotes" && possibleFootnote());
    }

    // Keep the same target before and after the reader checks the destination.
    bool circularTarget(const QRect &rect) const
    {
        return possibleFootnote() && rect.width() < rect.height();
    }
};

struct LinkHit
{
    int index = -1;
    QRect bounds;
};

inline QRectF footnoteTarget(const QRect &rect, int highlightPadding)
{
    const qreal diameter = rect.height() + 2 * highlightPadding;
    const auto center = QRectF(rect).center();
    return QRectF(center.x() - diameter / 2, center.y() - diameter / 2, diameter, diameter);
}

// Exact text wins over expanded targets, including text of a disabled link.
// Overlapping targets select the nearest text rectangle, including padded links.
inline LinkHit linkAtPoint(const QVector<PageLink> &links, QPoint point, const QString &mode,
                           int highlightPadding, int ordinaryPadding = 0)
{
    for (int i = 0; i < links.size(); ++i)
        for (const auto &rect : links[i].rectangles)
            if (rect.contains(point))
                return links[i].tappable(mode) ? LinkHit{ i, rect } : LinkHit{};
    LinkHit hit;
    qreal nearest = std::numeric_limits<qreal>::max();
    for (int i = 0; i < links.size(); ++i) {
        const auto &link = links[i];
        if (!link.tappable(mode))
            continue;
        for (const auto &rect : link.rectangles) {
            if (link.circularTarget(rect)) {
                const auto circle = footnoteTarget(rect, highlightPadding);
                const auto delta = QPointF(point) - circle.center();
                const qreal radius = circle.width() / 2;
                if (delta.x() * delta.x() + delta.y() * delta.y() > radius * radius)
                    continue;
            } else if (ordinaryPadding <= 0
                       || !rect.adjusted(-ordinaryPadding, -ordinaryPadding, ordinaryPadding,
                                         ordinaryPadding)
                                   .contains(point)) {
                continue;
            }
            const auto bounds = QRectF(rect);
            const qreal dx = point.x() - qBound(bounds.left(), qreal(point.x()), bounds.right());
            const qreal dy = point.y() - qBound(bounds.top(), qreal(point.y()), bounds.bottom());
            const qreal distance = dx * dx + dy * dy;
            if (distance < nearest) {
                nearest = distance;
                hit = { i, rect };
            }
        }
    }
    return hit;
}

struct LinkDetails
{
    LinkKind kind = LinkKind::None;
    QString label, target, html, error;
    // The chapter that contains the target, for passages and notes.
    QString chapter;
    bool vertical = false;
    // Only offered after confirmation when a different section lacks the requested anchor.
    QString sectionStart;
};
} // namespace kobalt
