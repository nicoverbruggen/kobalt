#pragma once
#include "settings/page_navigation.h"
#include "settings/page_refresh.h"

namespace kobalt::reader {
QString sessionTimeoutLabel(int minutes);
QString navigationExplanation(pageNavigation::Mode mode);
QString menuGestureLabel(pageNavigation::MenuGesture gesture);
QString menuViewDescription(pageNavigation::MenuView mode);
QString tappableLinksDescription(const QString &mode);
QString refreshExplanation(kobalt::ScreenRefresh mode);
QString refreshLabel(kobalt::ScreenRefresh mode);
} // namespace kobalt::reader
