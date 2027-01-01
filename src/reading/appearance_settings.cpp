#include "appearance_settings.h"
#include "settings/features.h"
#include "settings/header_footer_layout.h"
#include "settings/rendering_preference.h"
#include "settings/text_presets.h"
#include "support/qt_compat.h"

namespace kobalt::appearance {
QJsonObject readerPreferences(const QJsonObject &global, const QJsonObject &book)
{
    auto result = globalPreferences(global);
    if (!result.contains("bold_reading") && result.contains("bionic_reading")) {
        result["bold_reading"] = result.value("bionic_reading");
    }
    result.remove("bionic_reading");
    result.remove("smooth_images");
    result.remove("heavier_interface_text");
    bool globalChrome = false;
    for (const auto *key : { "header_footer", "show_header", "show_footer", "header_text_size",
                             "footer_text_size", "show_clock" }) {
        globalChrome = globalChrome || result.contains(key);
    }
    const bool globalRotation = result.contains("orientation") || result.contains("auto_rotate");
    for (const auto *key : layoutKeys) {
        const bool rotation = qstrcmp(key, "orientation") == 0 || qstrcmp(key, "auto_rotate") == 0;
        if (!result.contains(key) && book.contains(key)
            && !(rotation ? globalRotation : globalChrome))
            result[key] = book.value(key);
    }
    return result;
}

QJsonObject bookDefaults(const QJsonObject &preferences, int marginLimit)
{
    auto defaults = typographyDefaults();
    const auto normalization = normalizationSettings(preferences);
    for (const auto *key : normalizationKeys)
        defaults[key] = normalization.value(key);
    defaults.remove("font_face");
    applyFontDefault(defaults, preferences);
    defaults["smart_justification"] = features::smartJustification(preferences);
    defaults["keep_footnotes_together"] = preferences.value("keep_footnotes_together").toBool();
    defaults["vertical_justification"] =
            verticalSpacingMode(preferences.value("vertical_justification"));
    defaults["vertical_spacing_scope"] =
            verticalSpacingScope(preferences.value("vertical_spacing_scope"));
    defaults["two_columns_landscape"] = preferences.value("two_columns_landscape").toBool(false);
    defaults["chapter_starts_spread"] = preferences.value("chapter_starts_spread").toBool(false);
    defaults["column_spacing_percent"] = qBound(
            100, preferences.value("column_spacing_percent").toInt(defaultColumnSpacingPercent),
            300);
    // Prefer the global physical margins. Before migration, the last text
    // snapshot supplies the user's latest margins and their original density.
    const auto margins = preferences.value(pageMarginsKey).toObject();
    const auto legacy = preferences.value(lastTextLayoutKey).toObject();
    const int legacyPpi = qMax(1, legacy.value("reading_ppi").toInt(readingPpi.load()));
    for (const auto *key : marginKeys) {
        const int design = margins.value(key).toInt(
                legacy.value(key).isDouble()
                        ? qRound(legacy.value(key).toDouble() * 300 / legacyPpi)
                        : marginDesign(defaults.value(key).toInt()));
        defaults[key] = readingPixels(qBound(0, design, marginLimit));
    }
    defaults["inpage_footnotes"] = preferences.value("inpage_footnotes").toBool(false);
    defaults["word_spacing"] = preferences.value("word_spacing").toInt(100);
    defaults["paragraph_spacing"] = paragraphSpacing(preferences.value("paragraph_spacing"));
    defaults["paragraph_indent"] = paragraphIndent(preferences.value("paragraph_indent"));
    defaults["paragraph_indent_skip_opening"] =
            preferences.value("paragraph_indent_skip_opening").toBool(true);
    defaults["justification_tracking"] = preferences.value("justification_tracking").toInt(0);
    defaults["hanging_punctuation"] = preferences.value("hanging_punctuation").toBool(false);
    defaults["ruled_lines"] = ruledLines(preferences.value("ruled_lines"));
    defaults["ruled_lines_shade"] = ruledLinesShade(preferences.value("ruled_lines_shade"));
    defaults["ruled_lines_width"] = ruledLinesWidth(preferences.value("ruled_lines_width"));
    defaults["ruled_lines_offset"] = ruledLinesOffset(preferences.value("ruled_lines_offset"));
    defaults["widows_orphans"] = preferences.value("widows_orphans").toString("publisher");
    const auto newBook = textpresets::newBookChoice(preferences);
    if (newBook == "book")
        return defaults;
    if (newBook != "last") {
        const auto presets = textpresets::load(preferences);
        if (const auto *preset = textpresets::find(presets, newBook)) {
            const auto chosen = textpresets::values(*preset);
            for (auto it = chosen.begin(); it != chosen.end(); ++it)
                defaults[it.key()] = it.value();
        }
        return defaults;
    }
    auto last = preferences.value(lastTextLayoutKey).toObject();
    migrateLineSpacing(last);
    const int ppi = last.value("reading_ppi").toInt(readingPpi.load());
    for (const auto *key : typographyKeys) {
        const auto value = last.value(key);
        if (value.type() == defaults.value(key).type()) {
            defaults[key] = value;
        }
    }
    if (ppi > 0 && ppi != readingPpi.load()) {
        if (last.value("font_pixels").isDouble())
            defaults["font_pixels"] = qRound(
                    qBound(0.0, last.value("font_pixels").toDouble() * readingPpi.load() / ppi,
                           double(maximumFontPixels())));
    }
    return defaults;
}

void applyBookDefaults(QJsonObject &saved, const QJsonObject &defaults)
{
    bool hasTypography = false;
    for (const auto *key : typographyKeys) {
        hasTypography = hasTypography || saved.contains(key);
    }
    if (!hasTypography) {
        for (const auto *key : typographyKeys) {
            saved[key] = defaults.value(key);
        }
    }
    applyFontDefault(saved, defaults);
    for (const auto *key : marginKeys)
        saved[key] = defaults.value(key);
    const auto normalization = normalizationSettings(defaults);
    for (const auto *key : normalizationKeys)
        saved[key] = normalization.value(key);
    saved.remove("avoid_wasteful_styling");
    saved.remove("book_beautifier");
    // Settings choices replace stale book values.
    saved["smart_justification"] = defaults.value("smart_justification").toBool();
    saved["keep_footnotes_together"] = defaults.value("keep_footnotes_together").toBool();
    saved["columns"] = 1;
    saved["vertical_justification"] = verticalSpacingMode(defaults.value("vertical_justification"));
    saved["vertical_spacing_scope"] =
            verticalSpacingScope(defaults.value("vertical_spacing_scope"));
    saved["two_columns_landscape"] = defaults.value("two_columns_landscape").toBool(false);
    saved["chapter_starts_spread"] = defaults.value("chapter_starts_spread").toBool(false);
    saved["column_spacing_percent"] =
            defaults.value("column_spacing_percent").toInt(defaultColumnSpacingPercent);
    saved["inpage_footnotes"] = defaults.value("inpage_footnotes").toBool(false);
    saved["word_spacing"] = defaults.value("word_spacing").toInt(100);
    saved["paragraph_spacing"] = paragraphSpacing(defaults.value("paragraph_spacing"));
    saved["paragraph_indent"] = paragraphIndent(defaults.value("paragraph_indent"));
    saved["paragraph_indent_skip_opening"] =
            defaults.value("paragraph_indent_skip_opening").toBool(true);
    saved["justification_tracking"] = defaults.value("justification_tracking").toInt(0);
    saved["hanging_punctuation"] = defaults.value("hanging_punctuation").toBool(false);
    saved["ruled_lines"] = ruledLines(defaults.value("ruled_lines"));
    saved["ruled_lines_shade"] = ruledLinesShade(defaults.value("ruled_lines_shade"));
    saved["ruled_lines_width"] = ruledLinesWidth(defaults.value("ruled_lines_width"));
    saved["ruled_lines_offset"] = ruledLinesOffset(defaults.value("ruled_lines_offset"));
    saved["widows_orphans"] = defaults.value("widows_orphans").toString("publisher");
}

void rememberTextLayout(QJsonObject &preferences, const QJsonObject &state)
{
    QJsonObject last;
    for (const auto *key : typographyKeys) {
        if (state.contains(key)) {
            last[key] = state.value(key);
        }
    }
    if (last.isEmpty()) {
        return;
    }
    last["reading_ppi"] = readingPpi.load();
    preferences[lastTextLayoutKey] = last;
}

QJsonObject layoutMemory(const QJsonObject &state)
{
    QJsonObject memory, margins;
    rememberTextLayout(memory, state);
    for (const auto *key : marginKeys) {
        if (!state.value(key).isDouble())
            continue;
        const int pixels = qMax(0, state.value(key).toInt());
        margins[key] = sliderMarginDesign(pixels);
    }
    if (!margins.isEmpty())
        memory[pageMarginsKey] = margins;
    return memory;
}

QJsonObject mergeLayoutMemory(QJsonObject preferences, const QJsonObject &memory,
                              const QJsonObject &previousMargins)
{
    // Text describes one complete layout. Each margin can change independently.
    if (memory.contains(lastTextLayoutKey))
        preferences[lastTextLayoutKey] = memory.value(lastTextLayoutKey);
    const auto changes = memory.value(pageMarginsKey).toObject();
    if (!changes.isEmpty()) {
        auto margins = preferences.value(pageMarginsKey).toObject();
        for (auto it = changes.begin(); it != changes.end(); ++it) {
            if (it.value() != previousMargins.value(it.key())
                || !margins.value(it.key()).isDouble())
                margins[it.key()] = it.value();
        }
        preferences[pageMarginsKey] = margins;
    }
    return preferences;
}

void applyFontDefault(QJsonObject &saved, const QJsonObject &preferences)
{
    // Global fallbacks also replace stale values in an existing book's state.
    for (const auto *key : fallbackFontKeys)
        saved[key] = preferences.value(key).toString();
    const auto face = preferences.value("default_font_face").toString(defaultFontFace);
    // Publisher is an empty override. The renderer still needs a concrete fallback.
    saved["default_font_face"] = face.isEmpty() ? QString(defaultFontFace) : face;
    if (!saved.contains("font_face"))
        saved["font_face"] = face;
}

void applyBenchmarkLayout(QJsonObject &preferences)
{
    using namespace headerfooter;
    auto layout = presetLayout(Preset::Default);
    layout.slotFields = { Field::Nothing, Field::Chapter,  Field::Nothing,
                          Field::Nothing, Field::BookPage, Field::Nothing };
    preferences[renderingMode::preferenceKey] = renderingMode::value(renderingMode::Mode::Accurate);
    preferences[presetKey] = presetValue(Preset::Custom);
    preferences[customKey] = toJson(layout);
    preferences.remove(textKey);
    // A printed page can span several turns on the device.
    preferences["publisher_page_numbers"] = false;
}

QJsonObject benchmarkTypography()
{
    return qt::object({ { "font_face", QString() },
                        { "default_font_face", QStringLiteral("Libron") },
                        { "font_pixels", defaultFontPixels() },
                        { "line_spacing", 144 },
                        { "line_spacing_version", 1 },
                        { "margin_pixels", readingPixels(60) },
                        { "top_margin_pixels", readingPixels(60) },
                        { "bottom_margin_pixels", readingPixels(60) },
                        { "text_alignment", QStringLiteral("publisher") },
                        { "weight_steps", 0 },
                        { "font_weight", 400 },
                        { "font_optical_size", 0 },
                        { "bold_reading", "off" },
                        { "hyphenation", QStringLiteral("off") },
                        { "dark_mode", false } });
}

QJsonObject typographyDefaults()
{
    return qt::object(
            { { "font_face", QString::fromLatin1(defaultFontFace) },
              { "font_pixels", defaultFontPixels() },
              { "line_spacing", defaultLineSpacing },
              { "line_spacing_version", 1 },
              { "margin_pixels", defaultMarginPixels() },
              { "top_margin_pixels", defaultVerticalMarginPixels(defaultMarginPixels()) },
              { "bottom_margin_pixels", defaultVerticalMarginPixels(defaultMarginPixels()) },
              { "text_alignment", QStringLiteral("left") },
              { "weight_steps", 0 },
              { "font_weight", defaultVariableFontWeight },
              { "font_optical_size", 0 },
              { "hyphenation", QStringLiteral("off") } });
}
} // namespace kobalt::appearance
