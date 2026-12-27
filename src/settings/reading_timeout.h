#pragma once
#include <QJsonObject>
#include <algorithm>
#include <array>

namespace kobalt::readingTimeout {
inline constexpr const char *preferenceKey = "reading_timeout_minutes";
inline constexpr int defaultMinutes = 2;
inline constexpr std::array<int, 5> choices = { 0, 2, 5, 15, 30 };

inline bool valid(const QJsonValue &value)
{
    return std::find(choices.begin(), choices.end(), value.toInt(-1)) != choices.end();
}

inline int minutes(const QJsonObject &preferences)
{
    const auto value = preferences.value(preferenceKey);
    return valid(value) ? value.toInt() : defaultMinutes;
}
} // namespace kobalt::readingTimeout
