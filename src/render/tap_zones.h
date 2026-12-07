#pragma once
#include <QRectF>
#include <QVector>

namespace kobalt::tapZones {
enum class Layout { LeftRight, Reversed, TopBottom, OneHanded };
enum class Action { Previous, Menu, Next };
enum class MenuTap { Enabled, Disabled };
inline constexpr Layout layouts[] = { Layout::LeftRight, Layout::Reversed, Layout::TopBottom,
                                      Layout::OneHanded };

inline constexpr qreal menuSwipeInset = 1.0 / 3;

inline bool inMenuSwipeZone(qreal x)
{
    return x > menuSwipeInset && x < 1 - menuSwipeInset;
}

struct Region
{
    QRectF bounds;
    Action action;
};

struct Bounds
{
    qreal start;
    qreal end;
};

inline constexpr Bounds horizontalMenu{ .33, .67 };
inline constexpr Bounds verticalMenu{ .4, .6 };
inline constexpr qreal midpoint = .5;

inline Action sideAction(Layout layout, bool first)
{
    return first != (layout == Layout::Reversed) ? Action::Previous : Action::Next;
}

// Later regions cover earlier ones. The picker and hit test use the same boundaries.
inline QVector<Region> regions(Layout layout, MenuTap menuTap)
{
    if (layout == Layout::OneHanded) {
        QVector<Region> result{ { { 0, 0, 1, 1 }, Action::Next } };
        if (menuTap == MenuTap::Enabled)
            result.append(Region{ { horizontalMenu.start, verticalMenu.start,
                                    horizontalMenu.end - horizontalMenu.start,
                                    verticalMenu.end - verticalMenu.start },
                                  Action::Menu });
        return result;
    }

    const bool vertical = layout == Layout::TopBottom;
    const auto band = [vertical](qreal start, qreal end, Action action) {
        return Region{ vertical ? QRectF(0, start, 1, end - start)
                                : QRectF(start, 0, end - start, 1),
                       action };
    };
    if (menuTap == MenuTap::Disabled)
        return { band(0, midpoint, sideAction(layout, true)),
                 band(midpoint, 1, sideAction(layout, false)) };

    const auto menu = vertical ? verticalMenu : horizontalMenu;
    return { band(0, menu.start, sideAction(layout, true)),
             band(menu.start, menu.end, Action::Menu),
             band(menu.end, 1, sideAction(layout, false)) };
}

inline Action action(Layout layout, qreal x, qreal y, MenuTap menuTap)
{
    // Keep this allocation-free on the reading input path.
    if (layout == Layout::OneHanded) {
        return menuTap == MenuTap::Enabled && x > horizontalMenu.start && x < horizontalMenu.end
                        && y > verticalMenu.start && y < verticalMenu.end
                ? Action::Menu
                : Action::Next;
    }

    const bool vertical = layout == Layout::TopBottom;
    const qreal position = vertical ? y : x;
    if (menuTap == MenuTap::Disabled)
        return sideAction(layout, position < midpoint);

    const auto menu = vertical ? verticalMenu : horizontalMenu;
    if (position > menu.start && position < menu.end)
        return Action::Menu;
    return sideAction(layout, position <= menu.start);
}
} // namespace kobalt::tapZones
