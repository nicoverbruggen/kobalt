#pragma once
#include <QJsonObject>
#include <array>
#include <utility>

namespace kobalt {
inline constexpr auto defaultFontFace = "Libron";
inline constexpr int defaultLineSpacing = 150;
// Saved values can always use the full range. The Text panel offers less than
// normalMinimumLineSpacing only with appearance::fineTypographyKey on.
inline constexpr int minimumLineSpacing = 80;
inline constexpr int normalMinimumLineSpacing = 100;
inline constexpr int maximumLineSpacing = 300;
inline constexpr int defaultVariableFontWeight = 450;
inline constexpr int defaultColumnSpacingPercent = 150;

namespace appearance {
// Global generic-family fallbacks. An empty value keeps the bundled default.
inline constexpr std::array<const char *, 3> fallbackFontKeys{ "serif_font_face", "sans_font_face",
                                                               "monospace_font_face" };

// The saved settings that decide how the book is laid out and drawn. A
// retained layout is reused only when all of them match.
inline constexpr std::array<const char *, 50> keys{ "line_spacing_version",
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
                                                    "smart_justification",
                                                    "keep_footnotes_together",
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
                                                    "ruled_lines",
                                                    "ruled_lines_shade",
                                                    "ruled_lines_width",
                                                    "ruled_lines_offset",
                                                    "widows_orphans" };

// Copies every appearance key from `from` into `to`. A key that `from` does
// not have is removed from `to`, so the engine uses its own default for it.
inline void copy(QJsonObject &to, const QJsonObject &from)
{
    for (const auto *key : keys)
        to[key] = from.value(key);
}

// True when both objects have the same value, or no value, for every key.
inline bool same(const QJsonObject &a, const QJsonObject &b)
{
    for (const auto *key : keys)
        if (a.value(key) != b.value(key))
            return false;
    return true;
}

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

inline Patch::Patch(const QJsonObject &fields)
{
    copy(fields_, fields);
}

inline Requested Requested::fromResolvedState(const QJsonObject &state)
{
    QJsonObject fields;
    copy(fields, state);
    return Requested(std::move(fields));
}

inline Requested Requested::edited(const Patch &patch) const
{
    auto fields = fields_;
    for (auto it = patch.fields().begin(); it != patch.fields().end(); ++it)
        fields[it.key()] = it.value();
    return Requested(std::move(fields));
}

inline void Requested::replaceIn(QJsonObject &state) const
{
    copy(state, fields_);
}

inline SavedInput::SavedInput(const QJsonObject &record)
{
    copy(fields_, record);
}

inline void SavedInput::restoreIn(QJsonObject &record) const
{
    copy(record, fields_);
}
} // namespace appearance
} // namespace kobalt
