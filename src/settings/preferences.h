#pragma once
#include <QJsonObject>
#include <QStringList>
#include <Qt>
#include <array>

namespace kobalt::appearance {
// The interface text size the reader chose, in percent: 100 to 125 in steps
// of 5. Missing means the platform's size. Replaces the retired
// "slightly_larger_text" Boolean, which was 115%.
inline constexpr auto interfaceTextSizeKey = "interface_text_size";
inline constexpr int minimumInterfaceTextSize = 100, maximumInterfaceTextSize = 125,
                     interfaceTextSizeStep = 5;

inline bool validInterfaceTextSize(int percent)
{
    return percent >= minimumInterfaceTextSize && percent <= maximumInterfaceTextSize
            && percent % interfaceTextSizeStep == 0;
}

// Slightly larger text was 115%, but only at the platform's standard text
// size: a larger platform size took precedence. Replaces the retired key with
// the size it gave, or with no choice, so the platform's size applies.
// Returns whether `preferences` changed.
bool migrateSlightlyLargerText(QJsonObject &preferences, qreal platformScale);

// The chosen size, or 0 when the reader has not chosen one.
inline int interfaceTextSize(const QJsonObject &preferences)
{
    const auto value = preferences.value(interfaceTextSizeKey);
    return value.isDouble() && value.toDouble() == value.toInt()
                    && validInterfaceTextSize(value.toInt())
            ? value.toInt()
            : 0;
}

inline constexpr auto menuReadingTimeKey = "menu_reading_time";

inline const QStringList &menuReadingTimes()
{
    static const QStringList modes{ "session", "today", "off" };
    return modes;
}

inline constexpr auto wifiPowerSaverKey = "turn_off_wifi_on_open";
inline constexpr bool wifiPowerSaverDefault = true;
inline constexpr auto disableReaderStandbyKey = "disable_reader_standby";
inline constexpr auto systemGrayscaleKey = "system_grayscale";
inline constexpr auto systemGrayscaleConfirmedKey = "system_grayscale_confirmed";
inline constexpr auto softerDividersKey = "softer_dividers";
inline constexpr auto tapHeaderFooterKey = "tap_header_footer";
inline constexpr auto disableWarmthSwipesKey = "disable_warmth_swipes";
inline constexpr auto immediatelySaveHighlightKey = "immediately_save_highlight";
// The Text panel offers quarter-point text sizes and line spacing below 100%.
// It changes only the controls: books and presets keep such values without it.
inline constexpr auto fineTypographyKey = "fine_typography";
inline constexpr auto moreFootnotesKey = "more_footnotes";
inline constexpr std::array<int, 4> dictionaryFontSizes{ 80, 100, 120, 140 };

inline bool validDictionaryFontSize(int percent)
{
    for (int size : dictionaryFontSizes)
        if (size == percent)
            return true;
    return false;
}

inline Qt::Alignment dictionaryTextAlignment(const QString &id)
{
    if (id == "left")
        return Qt::AlignLeft | Qt::AlignAbsolute;
    if (id == "center")
        return Qt::AlignHCenter;
    if (id == "right")
        return Qt::AlignRight | Qt::AlignAbsolute;
    return {};
}

// Global layout choices. Legacy book values are read only during migration.
inline constexpr std::array<const char *, 8> layoutKeys{ "header_footer",    "show_header",
                                                         "show_footer",      "header_text_size",
                                                         "footer_text_size", "show_clock",
                                                         "orientation",      "auto_rotate" };
// Legacy keys retained for migration.
inline constexpr auto lastPresetKey = "last_header_footer";
inline constexpr auto inheritTextLayoutKey = "inherit_text_layout";
inline constexpr auto inheritHeaderFooterKey = "inherit_header_footer";
inline constexpr auto lastTextLayoutKey = "last_text_layout";
inline constexpr std::array<const char *, 9> typographyKeys{
    "font_face",    "font_pixels", "line_spacing",      "line_spacing_version", "text_alignment",
    "weight_steps", "font_weight", "font_optical_size", "hyphenation"
};
inline constexpr std::array<const char *, 3> marginKeys{ "margin_pixels", "top_margin_pixels",
                                                         "bottom_margin_pixels" };
inline constexpr auto pageMarginsKey = "page_margins";

// Keeps global layout and removes retired inheritance keys.
QJsonObject globalPreferences(QJsonObject preferences);
QJsonObject cleanPreferences(QJsonObject preferences);
} // namespace kobalt::appearance
