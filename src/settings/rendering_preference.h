#pragma once
#include "features.h"
#include <QJsonObject>
#include <QString>
#include <QStringList>

// Rendering in Settings: Accurate lays out the whole book before it opens.
// Hybrid opens with only the chapter on screen laid out, lays out the whole
// book in idle time and shows it from the next page turn. Fast is Hybrid
// without the whole book. Settings offers it only in debug mode; tests and
// the environment also select it. Settings can also apply the choice to the
// open book.
namespace kobalt::renderingMode {
inline constexpr auto preferenceKey = "rendering_mode";

enum class Mode { Fast, Accurate, Hybrid };

inline constexpr auto paginationKey = "hybrid_pagination";
enum class Pagination { Default, BatteryEfficient, Quick };

inline const QStringList &paginationValues()
{
    static const QStringList values{ "default", "battery_efficient", "quick" };
    return values;
}

inline Pagination pagination(const QJsonObject &preferences)
{
    const int index = paginationValues().indexOf(preferences.value(paginationKey).toString());
    return index < 0 ? Pagination::Default : Pagination(index);
}

// A missing or invalid value is Hybrid, and so is a saved "fast" outside
// debug mode.
inline Mode fromPreferences(const QJsonObject &preferences)
{
    // Settings offers Fast only in debug mode: Hybrid opens as fast and ends
    // with exact pages. Without debug mode, a saved "fast" stays in the
    // preferences and opens as Hybrid. Fast also remains for the override
    // and the environment.
    const auto value = preferences.value(preferenceKey).toString();
    if (value == QLatin1String("fast") && features::debugMode(preferences))
        return Mode::Fast;
    return value == QLatin1String("accurate") ? Mode::Accurate : Mode::Hybrid;
}

inline QString value(Mode mode)
{
    return mode == Mode::Accurate ? QStringLiteral("accurate")
            : mode == Mode::Fast  ? QStringLiteral("fast")
                                  : QStringLiteral("hybrid");
}
} // namespace kobalt::renderingMode
