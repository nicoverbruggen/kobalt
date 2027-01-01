#pragma once
#include <QString>

namespace kobalt::headerfooter {
// One slot's text, and a battery icon drawn after it when `batteryIcon` is set.
struct Content
{
    QString text;
    // The parts of a chapter or title with its page, so fitting can keep the page count.
    QString name, position;
    // A numeric count without the name, separator words or extra spaces.
    QString compactPosition;
    bool batteryIcon = false;
    int battery = -1;
    bool charging = false;

    bool empty() const { return text.isEmpty() && !batteryIcon; }

    bool operator==(const Content &other) const
    {
        return text == other.text && name == other.name && position == other.position
                && compactPosition == other.compactPosition && batteryIcon == other.batteryIcon
                && battery == other.battery && charging == other.charging;
    }

    bool operator!=(const Content &other) const { return !(*this == other); }
};
} // namespace kobalt::headerfooter
