#pragma once
#include "model/appearance.h"
#include <QStringList>

namespace kobalt::appearance {
inline constexpr std::array<const char *, 3> beautifierKeys{ "beautifier_initials",
                                                             "beautifier_spacing",
                                                             "beautifier_indent" };

inline QJsonObject beautifierSettings(const QJsonObject &settings)
{
    QJsonObject result;
    const bool legacy = settings.contains("book_beautifier");
    const bool enabled = settings.value("book_beautifier").toBool(false);
    for (const auto *key : beautifierKeys)
        result[key] = (!legacy || enabled) && settings.value(key).toBool(legacy && enabled);
    return result;
}

inline constexpr auto normalizationPresetKey = "book_normalization_preset";
// Recommended turns on the first three rules; Full turns on all of them.
inline constexpr std::array<const char *, 10> normalizationKeys{
    "normalize_body_font_size", "normalize_page_margins",  "reduce_chapter_spacing",
    "beautifier_initials",      "beautifier_spacing",      "beautifier_indent",
    "normalize_text_colors",    "normalize_light_weights", "normalize_blank_pages",
    "normalize_wrapper_margins"
};
QJsonObject normalizationSettings(const QJsonObject &settings);
QString normalizationPreset(const QJsonObject &settings);
QJsonObject normalizationPresetSettings(const QString &preset);

// Preserve the Boolean used by early development builds of page filling.
inline QString verticalSpacingMode(const QJsonValue &value)
{
    if (value.isBool())
        return value.toBool() ? QStringLiteral("expand") : QStringLiteral("off");
    const auto mode = value.toString();
    return mode == "expand" || mode == "center" ? mode : QStringLiteral("off");
}

inline QString verticalSpacingScope(const QJsonValue &value)
{
    return value.toString() == "protection" ? QStringLiteral("protection") : QStringLiteral("all");
}

// Rules below the lines of text: "off", "solid" or "dotted".
inline QString ruledLines(const QJsonValue &value)
{
    const auto style = value.toString();
    return style == "solid" || style == "dotted" ? style : QStringLiteral("off");
}

// From light to dark, in the order of render::RuledLines::Shade.
inline QStringList ruledLinesShades()
{
    return { "lightest", "light", "medium", "dark", "black" };
}

inline QString ruledLinesShade(const QJsonValue &value)
{
    const auto shade = value.toString();
    return ruledLinesShades().contains(shade) ? shade : QStringLiteral("medium");
}

// The words of each line, the column between the margins, or the whole page.
inline QString ruledLinesWidth(const QJsonValue &value)
{
    const auto width = value.toString();
    return width == "text" || width == "page" ? width : QStringLiteral("column");
}

inline constexpr int maximumRuledLinesOffset = 3;

// How far ruled lines move away from the text, in points.
inline int ruledLinesOffset(const QJsonValue &value)
{
    const int points = value.toInt();
    return points >= 0 && points <= maximumRuledLinesOffset ? points : 0;
}

inline constexpr int minimumWordSpacing = 80;
inline constexpr int maximumWordSpacing = 120;

inline bool validWordSpacing(int percent)
{
    return percent >= minimumWordSpacing && percent <= maximumWordSpacing;
}

// -1 keeps publisher spacing; other values are percentages of the text size.
inline int paragraphSpacing(const QJsonValue &value)
{
    const int percent = value.toInt(-1);
    return value.isDouble() && value.toDouble() == percent && percent >= 0 && percent <= 200
            ? percent
            : -1;
}

// -1 keeps publisher indentation; zero removes it.
inline int paragraphIndent(const QJsonValue &value)
{
    const int percent = value.toInt(-1);
    return value.isDouble() && value.toDouble() == percent && percent >= 0 && percent <= 300
            ? percent
            : -1;
}

inline bool validTracking(int percent)
{
    return percent == 0 || percent == 5 || percent == 15;
}

inline bool validWidowsOrphans(const QString &mode)
{
    return mode == "publisher" || mode == "avoid" || mode == "allow";
}

// Converts the old double-scaled spacing once, preserving its approximate height.
inline void migrateLineSpacing(QJsonObject &saved)
{
    if (saved.value("line_spacing_version").toInt() >= 1) {
        return;
    }
    if (!saved.value("line_spacing").isDouble()) {
        return;
    }
    const int old = qBound(100, saved.value("line_spacing").toInt(122), 180);
    saved["line_spacing"] = old == 122 ? 150 : qMin(maximumLineSpacing, (old * old + 50) / 100);
    saved["line_spacing_version"] = 1;
}
} // namespace kobalt::appearance
