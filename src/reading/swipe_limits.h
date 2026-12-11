#pragma once
#include <QJsonObject>
#include <QJsonValue>
#include <QtGlobal>

// The lowest and highest level that one edge swipe reaches, for brightness
// and for warmth, in percent. A swipe stops at a limit. A swipe that starts
// at a limit, or past it, can go beyond it. So with a lowest brightness of
// 1%, one swipe down stops at 1% and the light stays on; a second swipe down
// turns it off.
namespace kobalt::swipeLimits {
inline constexpr int minimum = 0, maximum = 100;
// The handles of the limits slider stay this far apart.
inline constexpr int gap = 1;
inline constexpr auto brightnessLowestKey = "brightness_swipe_lowest",
                      brightnessHighestKey = "brightness_swipe_highest",
                      warmthLowestKey = "warmth_swipe_lowest",
                      warmthHighestKey = "warmth_swipe_highest";

struct Range
{
    int lowest = minimum, highest = maximum;

    bool operator==(const Range &other) const
    {
        return lowest == other.lowest && highest == other.highest;
    }

    bool operator!=(const Range &other) const { return !(*this == other); }

    // Both ends at 0% and 100% leave the swipe as it was.
    bool limits() const { return *this != Range{}; }
};

struct Limits
{
    Range brightness, warmth;

    bool operator==(const Limits &other) const
    {
        return brightness == other.brightness && warmth == other.warmth;
    }

    bool operator!=(const Limits &other) const { return !(*this == other); }

    bool limits() const { return brightness.limits() || warmth.limits(); }
};

// Puts both ends in the range and the gap between them. The lowest end
// gives way to the highest.
inline Range valid(int lowest, int highest)
{
    const int high = qBound(minimum + gap, highest, maximum);
    return { qBound(minimum, lowest, high - gap), high };
}

inline Range read(const QJsonObject &preferences, const char *lowestKey, const char *highestKey)
{
    const auto number = [&](const char *key, int fallback) {
        const auto value = preferences.value(key);
        return value.isDouble() ? qRound(value.toDouble()) : fallback;
    };
    return valid(number(lowestKey, minimum), number(highestKey, maximum));
}

inline Limits read(const QJsonObject &preferences)
{
    return { read(preferences, brightnessLowestKey, brightnessHighestKey),
             read(preferences, warmthLowestKey, warmthHighestKey) };
}

// Writes only the ends that differ from 0% and 100%, and removes the others.
inline void write(QJsonObject &preferences, const Limits &limits)
{
    const auto end = [&](const char *key, int value, int standard) {
        if (value == standard)
            preferences.remove(key);
        else
            preferences[key] = value;
    };
    end(brightnessLowestKey, limits.brightness.lowest, minimum);
    end(brightnessHighestKey, limits.brightness.highest, maximum);
    end(warmthLowestKey, limits.warmth.lowest, minimum);
    end(warmthHighestKey, limits.warmth.highest, maximum);
}

// The level a swipe from `start` towards `target` reaches. A limit stops the
// swipe only when it starts on the near side of that limit.
inline int limit(int start, int target, const Range &range)
{
    if (start > range.lowest)
        target = qMax(target, range.lowest);
    if (start < range.highest)
        target = qMin(target, range.highest);
    return target;
}
} // namespace kobalt::swipeLimits
