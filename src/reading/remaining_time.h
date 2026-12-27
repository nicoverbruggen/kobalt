#pragma once
#include "support/strings.h"
#include <QJsonObject>

namespace kobalt::remainingTime {
inline constexpr auto preferenceKey = "time_remaining_format";

inline bool approximate(const QJsonObject &preferences)
{
    return preferences.value(preferenceKey).toString() == "approximate";
}

inline QString minuteDuration(qint64 milliseconds)
{
    const auto minutes = qMax<qint64>(1, milliseconds / 60000 + (milliseconds % 60000 >= 30000));
    return minutes < 60 ? strings::get("stats.duration_minutes").arg(minutes)
                        : strings::get("stats.duration_hours").arg(minutes / 60).arg(minutes % 60);
}

inline constexpr qint64 quarterHour = 15 * 60000;

inline QString approximateBookDuration(qint64 milliseconds)
{
    if (milliseconds <= 0)
        return {};
    if (milliseconds < quarterHour)
        return minuteDuration(milliseconds);
    const auto quarters =
            milliseconds / quarterHour + (milliseconds % quarterHour >= quarterHour / 2);
    const auto hours = quarters / 4;
    const auto minutes = quarters % 4 * 15;
    if (!hours)
        return strings::get("time_remaining.about_minutes").arg(minutes);
    if (minutes)
        return strings::get("time_remaining.about_hours_minutes").arg(hours).arg(minutes);
    return hours == 1 ? strings::get("time_remaining.about_hour")
                      : strings::get("time_remaining.about_hours").arg(hours);
}
} // namespace kobalt::remainingTime
