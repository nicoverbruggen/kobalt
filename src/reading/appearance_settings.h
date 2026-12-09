#pragma once
#include "reading/reading_density.h"
#include <QJsonObject>
#include <array>
#include <utility>

namespace kobalt {
inline constexpr auto defaultFontFace = "Libron";
inline constexpr int defaultLineSpacing = 150;
inline constexpr int maximumLineSpacing = 300;
inline constexpr int defaultVariableFontWeight = 450;
inline constexpr int defaultColumnSpacingPercent = 150;

namespace appearance {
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

inline constexpr auto softerDividersKey = "softer_dividers";
inline constexpr auto disableWarmthSwipesKey = "disable_warmth_swipes";
inline constexpr auto immediatelySaveHighlightKey = "immediately_save_highlight";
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

// Global generic-family fallbacks. An empty value keeps the bundled default.
inline constexpr std::array<const char *, 3> fallbackFontKeys{ "serif_font_face", "sans_font_face",
                                                               "monospace_font_face" };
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
// Defaults for a book without saved typography, in the current screen density.
QJsonObject bookDefaults(const QJsonObject &preferences);
void applyBookDefaults(QJsonObject &saved, const QJsonObject &defaults);
// Records only text. Global layout and reading position stay separate.
void rememberTextLayout(QJsonObject &preferences, const QJsonObject &state);
// Stores applied margins globally in 300 ppi units, independent of host density.
void rememberPageMargins(QJsonObject &preferences, const QJsonObject &state);
// Global layout takes precedence over legacy book values.
// Converts the legacy global Bionic Reading key unless Bold Reading is already set.
QJsonObject readerPreferences(const QJsonObject &global, const QJsonObject &book);
// Keeps global layout and removes retired inheritance keys.
QJsonObject globalPreferences(QJsonObject preferences);
QJsonObject cleanPreferences(QJsonObject preferences);
// The saved settings that decide how the book is laid out and drawn. A
// retained layout is reused only when all of them match.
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
inline constexpr std::array<const char *, 44> keys{ "line_spacing_version",
                                                    "font_pixels",
                                                    "line_spacing",
                                                    "paragraph_spacing",
                                                    "paragraph_indent",
                                                    "paragraph_indent_skip_opening",
                                                    "font_face",
                                                    "default_font_face",
                                                    "margin_pixels",
                                                    "top_margin_pixels",
                                                    "bottom_margin_pixels",
                                                    "text_alignment",
                                                    "bold_reading",
                                                    "weight_steps",
                                                    "font_weight",
                                                    "font_optical_size",
                                                    "hyphenation",
                                                    "dark_mode",
                                                    "hide_nonlinear_fragments",
                                                    "inpage_footnotes",
                                                    "beautifier_initials",
                                                    "beautifier_spacing",
                                                    "beautifier_indent",
                                                    "normalize_page_margins",
                                                    "reduce_chapter_spacing",
                                                    "normalize_text_colors",
                                                    "normalize_light_weights",
                                                    "normalize_blank_pages",
                                                    "normalize_wrapper_margins",
                                                    "normalize_body_font_size",
                                                    "serif_font_face",
                                                    "sans_font_face",
                                                    "monospace_font_face",
                                                    "vertical_justification",
                                                    "vertical_spacing_scope",
                                                    "column_spacing",
                                                    "columns",
                                                    "two_columns_landscape",
                                                    "chapter_starts_spread",
                                                    "column_spacing_percent",
                                                    "word_spacing",
                                                    "justification_tracking",
                                                    "hanging_punctuation",
                                                    "widows_orphans" };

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

// Copies every appearance key from `from` into `to`. A key that `from` does
// not have is removed from `to`, so the engine uses its own default for it.
void copy(QJsonObject &to, const QJsonObject &from);

// A partial edit. Missing keys leave the current requested values unchanged.
// Values are validated by the engine; unrelated book and navigation keys are ignored.
class Patch
{
public:
    Patch() = default;
    explicit Patch(const QJsonObject &fields);

    const QJsonObject &fields() const { return fields_; }

private:
    QJsonObject fields_;
};

// A complete appearance snapshot from an opened session or completed frame.
// Editing it retains every field not named by the patch. It carries no position.
class Requested
{
public:
    static Requested fromResolvedState(const QJsonObject &state);
    Requested edited(const Patch &patch) const;

    const QJsonObject &fields() const { return fields_; }

    void replaceIn(QJsonObject &state) const;

    bool operator==(const Requested &other) const { return fields_ == other.fields_; }

    bool operator!=(const Requested &other) const { return !(*this == other); }

private:
    explicit Requested(QJsonObject fields) : fields_(std::move(fields)) { }

    QJsonObject fields_;
};

// Stored input may omit fields or retain explicit null values. Do not fill them
// from a temporary appearance when making a checkpoint.
class SavedInput
{
public:
    SavedInput() = default;
    explicit SavedInput(const QJsonObject &record);
    void restoreIn(QJsonObject &record) const;

private:
    QJsonObject fields_;
};

// Captured with the pixels, never taken from an unfinished appearance request.
struct Displayed
{
    Requested settings;
    quint64 renderId;
};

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

// True when both objects have the same value, or no value, for every key.
bool same(const QJsonObject &a, const QJsonObject &b);
// The typography that Restore appearance defaults selects.
QJsonObject typographyDefaults();
// Reproducible typography for host-selected evaluation publications.
QJsonObject benchmarkTypography();
// A global default selects the override for new books, not Publisher Fonts.
// Existing saved book selections stay unchanged.
void applyFontDefault(QJsonObject &saved, const QJsonObject &preferences);
} // namespace appearance
} // namespace kobalt
