#include "choice_labels.h"
#include "support/strings.h"

namespace kobalt::reader {
QString sessionTimeoutLabel(int minutes)
{
    return strings::get(QString("settings.session_timeout_%1").arg(minutes).toLatin1().constData());
}

QString navigationExplanation(pageNavigation::Mode mode)
{
    switch (mode) {
    case pageNavigation::Mode::TapsAndSwipes:
        return strings::get("settings.navigation_taps_and_swipes_description");
    case pageNavigation::Mode::TapsOnly:
        return strings::get("settings.navigation_taps_only_description");
    case pageNavigation::Mode::SwipesOnly:
        return strings::get("settings.navigation_swipes_only_description");
    case pageNavigation::Mode::ButtonsOnly:
        return strings::get("settings.navigation_buttons_only_description");
    }
    return {};
}

QString menuGestureLabel(pageNavigation::MenuGesture gesture)
{
    switch (gesture) {
    case pageNavigation::MenuGesture::Tap:
        return strings::get("settings.menu_gesture_tap");
    case pageNavigation::MenuGesture::SwipeUp:
        return strings::get("settings.menu_gesture_swipe_up");
    case pageNavigation::MenuGesture::SwipeDown:
        return strings::get("settings.menu_gesture_swipe_down");
    case pageNavigation::MenuGesture::TapOrSwipe:
        return strings::get("settings.menu_gesture_tap_or_swipe");
    }
    return {};
}

QString menuViewDescription(pageNavigation::MenuView mode)
{
    switch (mode) {
    case pageNavigation::MenuView::Seek:
        return strings::get("settings.menu_view_seek_description");
    case pageNavigation::MenuView::Stats:
        return strings::get("settings.menu_view_stats_description");
    case pageNavigation::MenuView::Minimal:
        return strings::get("settings.menu_view_minimal_description");
    case pageNavigation::MenuView::Standard:
        return strings::get("settings.menu_view_standard_description");
    }
    return {};
}

QString tappableLinksDescription(const QString &mode)
{
    return strings::get(mode == "footnotes"     ? "settings.tappable_links_footnotes_description"
                                : mode == "all" ? "settings.tappable_links_all_description"
                                                : "settings.tappable_links_off_description");
}

// Only the choices whose name does not say what they do get a description,
// so the pop-up also fits a landscape screen.
QString refreshExplanation(kobalt::ScreenRefresh mode)
{
    if (mode == kobalt::ScreenRefresh::Smart)
        return strings::get("settings.refresh_smart_description").arg(kobalt::smartRefreshTurns);
    if (mode == kobalt::ScreenRefresh::Manual)
        return strings::get("settings.refresh_manually_description");
    return {};
}

QString refreshLabel(kobalt::ScreenRefresh mode)
{
    switch (mode) {
    case kobalt::ScreenRefresh::Smart:
        return strings::get("settings.refresh_smart");
    case kobalt::ScreenRefresh::EveryPage:
        return strings::get("settings.refresh_every_page");
    case kobalt::ScreenRefresh::Chapter:
        return strings::get("settings.refresh_every_chapter");
    case kobalt::ScreenRefresh::Pages6:
        return strings::get("settings.refresh_every_pages").arg(6);
    case kobalt::ScreenRefresh::Pages10:
        return strings::get("settings.refresh_every_pages").arg(10);
    case kobalt::ScreenRefresh::Pages20:
        return strings::get("settings.refresh_every_pages").arg(20);
    case kobalt::ScreenRefresh::Manual:
        return strings::get("settings.refresh_manually");
    }
    return {};
}

} // namespace kobalt::reader
