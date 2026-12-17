#pragma once

#include "model/tap_layout.h"
#include <QJsonObject>

namespace kobalt::pageNavigation {
enum class BarButtons { Pages, Chapters };
inline constexpr BarButtons barButtonsModes[] = { BarButtons::Chapters, BarButtons::Pages };
inline constexpr auto barButtonsKey = "navigation_bar_buttons";
inline constexpr auto barVisibleKey = "show_navigation_bar";
inline constexpr auto thumbnailsKey = "show_navigation_thumbnails";
enum class MenuView { Minimal, Standard, Seek, Stats };
inline constexpr MenuView menuViews[] = { MenuView::Minimal, MenuView::Standard, MenuView::Seek,
                                          MenuView::Stats };
inline constexpr auto menuViewKey = "default_menu_view";
inline constexpr auto recentBooksKey = "show_recent_books";

inline bool showRecentBooks(const QJsonObject &preferences)
{
    return preferences.value(recentBooksKey).toBool(false);
}

inline QString value(MenuView mode)
{
    switch (mode) {
    case MenuView::Seek:
        return QStringLiteral("seek");
    case MenuView::Stats:
        return QStringLiteral("stats");
    case MenuView::Minimal:
        return QStringLiteral("minimal");
    case MenuView::Standard:
        // Keep the saved value of the former Default style.
        return QStringLiteral("none");
    }
    return {};
}

inline MenuView menuView(const QJsonObject &preferences)
{
    if (preferences.contains(menuViewKey)) {
        for (const auto view : menuViews) {
            if (preferences.value(menuViewKey) == value(view)) {
                return view;
            }
        }
        return MenuView::Minimal;
    }
    // Older profiles can still request a specific panel.
    if (preferences.value("pin_stats").toBool(false)) {
        return MenuView::Stats;
    }
    return preferences.value(thumbnailsKey).toBool(false) ? MenuView::Seek : MenuView::Minimal;
}

inline QString value(BarButtons mode)
{
    return mode == BarButtons::Chapters ? QStringLiteral("chapters") : QStringLiteral("pages");
}

inline BarButtons barButtons(const QJsonObject &preferences)
{
    return preferences.value(barButtonsKey) == value(BarButtons::Pages) ? BarButtons::Pages
                                                                        : BarButtons::Chapters;
}
enum class Mode { TapsAndSwipes, TapsOnly, SwipesOnly, ButtonsOnly };
inline constexpr Mode modes[] = { Mode::TapsAndSwipes, Mode::TapsOnly, Mode::SwipesOnly,
                                  Mode::ButtonsOnly };
inline constexpr auto preferenceKey = "page_navigation";
inline constexpr auto reverseSwipesKey = "reverse_page_swipes";

inline QString value(Mode mode)
{
    switch (mode) {
    case Mode::TapsAndSwipes:
        return QStringLiteral("taps_and_swipes");
    case Mode::TapsOnly:
        return QStringLiteral("taps_only");
    case Mode::SwipesOnly:
        return QStringLiteral("swipes_only");
    case Mode::ButtonsOnly:
        return QStringLiteral("buttons_only");
    }
    return {};
}

inline constexpr auto longPressKey = "long_press_duration_ms";
inline constexpr int longPressDurations[] = { 500, 750, 1000, 1500 };

inline int longPressDuration(const QJsonObject &preferences)
{
    const int saved = preferences.value(longPressKey).toInt();
    for (const int duration : longPressDurations)
        if (saved == duration)
            return duration;
    return longPressDurations[0];
}

inline constexpr auto tapPreferenceKey = "tap_zones";
enum class MenuGesture { Tap, SwipeUp, SwipeDown, TapOrSwipe };
inline constexpr MenuGesture menuGestures[] = { MenuGesture::Tap, MenuGesture::SwipeUp,
                                                MenuGesture::SwipeDown, MenuGesture::TapOrSwipe };
inline constexpr auto menuGestureKey = "menu_gesture";

inline QString value(MenuGesture gesture)
{
    switch (gesture) {
    case MenuGesture::Tap:
        return QStringLiteral("tap");
    case MenuGesture::SwipeUp:
        return QStringLiteral("swipe_up");
    case MenuGesture::SwipeDown:
        return QStringLiteral("swipe_down");
    case MenuGesture::TapOrSwipe:
        return QStringLiteral("tap_or_swipe");
    }
    return {};
}

inline MenuGesture menuGesture(const QJsonObject &preferences)
{
    const auto saved = preferences.value(menuGestureKey);
    for (const auto gesture : menuGestures)
        if (saved == value(gesture))
            return gesture;
    return MenuGesture::Tap;
}

inline tapZones::MenuTap menuTap(MenuGesture gesture)
{
    return gesture == MenuGesture::Tap || gesture == MenuGesture::TapOrSwipe
            ? tapZones::MenuTap::Enabled
            : tapZones::MenuTap::Disabled;
}

inline QString tapValue(tapZones::Layout layout)
{
    switch (layout) {
    case tapZones::Layout::LeftRight:
        return QStringLiteral("left_right");
    case tapZones::Layout::Reversed:
        return QStringLiteral("reversed");
    case tapZones::Layout::TopBottom:
        return QStringLiteral("top_bottom");
    case tapZones::Layout::OneHanded:
        return QStringLiteral("one_handed");
    }
    return {};
}

inline tapZones::Layout tapLayout(const QJsonObject &preferences)
{
    for (const auto layout : tapZones::layouts)
        if (preferences.value(tapPreferenceKey) == tapValue(layout))
            return layout;
    return tapZones::Layout::LeftRight;
}

// A profile can move to a host without page buttons. Keep touch navigation usable there.
inline Mode mode(const QJsonObject &preferences, bool pageButtons)
{
    const auto saved = preferences.value(preferenceKey);
    for (const auto choice : modes) {
        if (saved == value(choice) && (choice != Mode::ButtonsOnly || pageButtons)) {
            if (tapLayout(preferences) == tapZones::Layout::OneHanded
                && (choice == Mode::TapsOnly || choice == Mode::ButtonsOnly))
                return Mode::TapsAndSwipes;
            return choice;
        }
    }
    return Mode::TapsAndSwipes;
}

inline bool taps(Mode mode)
{
    return mode == Mode::TapsAndSwipes || mode == Mode::TapsOnly;
}

inline bool swipes(Mode mode)
{
    return mode == Mode::TapsAndSwipes || mode == Mode::SwipesOnly;
}
} // namespace kobalt::pageNavigation
