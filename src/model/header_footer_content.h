#pragma once
#include <QString>

namespace kobalt::headerfooter {
// One slot's text, and a battery icon drawn after it when `batteryIcon` is set.
struct Content
{
    QString text;
    // Keep the combined chapter field's parts so fitting can preserve its page count.
    QString chapterTitle, chapterPosition;
    bool batteryIcon = false;
    int battery = -1;
    bool charging = false;

    bool empty() const { return text.isEmpty() && !batteryIcon; }

    bool operator==(const Content &other) const
    {
        return text == other.text && chapterTitle == other.chapterTitle
                && chapterPosition == other.chapterPosition && batteryIcon == other.batteryIcon
                && battery == other.battery && charging == other.charging;
    }

    bool operator!=(const Content &other) const { return !(*this == other); }
};
} // namespace kobalt::headerfooter
