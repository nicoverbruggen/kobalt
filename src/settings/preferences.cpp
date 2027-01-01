#include "preferences.h"
#include "features.h"
#include "header_footer_layout.h"
#include "page_navigation.h"
#include "page_refresh.h"
#include "rendering_preference.h"
#include "reading_timeout.h"
#include "session_timeout.h"
#include "text_presets.h"
#include "typography.h"
#include "web_search.h"
#include "model/sleep_settings.h"
#include "support/page_labels.h"
#include <utility>

namespace kobalt::appearance {
bool migrateSlightlyLargerText(QJsonObject &preferences, qreal platformScale)
{
    if (!preferences.contains(QLatin1String("slightly_larger_text")))
        return false;
    const bool applied =
            preferences.take(QLatin1String("slightly_larger_text")).toBool() && platformScale <= 1;
    if (applied && !preferences.contains(interfaceTextSizeKey))
        preferences[interfaceTextSizeKey] = 115;
    return true;
}

QJsonObject globalPreferences(QJsonObject preferences)
{
    if (preferences.contains("schema") && preferences.value("schema").toDouble(-1) != 1)
        return preferences;
    if (!preferences.contains("bold_reading") && preferences.contains("bionic_reading"))
        preferences["bold_reading"] = preferences.value("bionic_reading");
    preferences.remove("bionic_reading");
    if (preferences.contains("book_beautifier")) {
        const auto rules = beautifierSettings(preferences);
        for (const auto *key : beautifierKeys)
            preferences[key] = rules.value(key);
        preferences.remove("book_beautifier");
    }
    bool hasNormalization = preferences.contains("avoid_wasteful_styling")
            || preferences.contains(normalizationPresetKey);
    for (const auto *key : normalizationKeys)
        hasNormalization |= preferences.contains(key);
    if (hasNormalization) {
        const auto normalization = normalizationSettings(preferences);
        for (const auto *key : normalizationKeys)
            preferences[key] = normalization.value(key);
        preferences[normalizationPresetKey] = normalizationPreset(preferences);
        preferences.remove("avoid_wasteful_styling");
    }
    if (!preferences.contains("header_footer") && preferences.value(lastPresetKey).isString())
        preferences["header_footer"] = preferences.value(lastPresetKey);
    preferences.remove(lastPresetKey);
    preferences.remove(inheritHeaderFooterKey);
    preferences.remove("smooth_images");
    preferences.remove("heavier_interface_text");
    preferences.remove("native_hide_status_bar");
    preferences.remove("light_dark_mode_shortcut");
    preferences.remove("columns");
    preferences.remove("column_spacing");
    preferences.remove(pageNavigation::barVisibleKey);
    preferences.remove(pageNavigation::barButtonsKey);
    if (!preferences.contains(pageNavigation::menuViewKey)
        && (preferences.contains("pin_stats")
            || preferences.contains(pageNavigation::thumbnailsKey)))
        preferences[pageNavigation::menuViewKey] =
                pageNavigation::value(pageNavigation::menuView(preferences));
    preferences.remove("pin_stats");
    preferences.remove(pageNavigation::thumbnailsKey);
    features::normalize(preferences);
    return preferences;
}

QJsonObject cleanPreferences(QJsonObject preferences)
{
    preferences = globalPreferences(std::move(preferences));
    if (preferences.contains("schema") && preferences.value("schema").toDouble(-1) != 1)
        return preferences;
    preferences.remove("kobalt_sleep_screen");
    preferences.remove("highlight_help_seen");
    preferences.remove("show_recent_books");
    bool oldChrome = false;
    for (const auto *key : { "show_header", "show_footer", "show_clock", "show_progress_bar",
                             "header_text_size", "footer_text_size" })
        oldChrome = oldChrome || preferences.contains(key);
    if (oldChrome && !preferences.contains(headerfooter::presetKey)) {
        const auto layout = headerfooter::select(preferences);
        preferences[headerfooter::presetKey] = headerfooter::presetValue(layout.preset);
        if (layout.preset == headerfooter::Preset::Custom)
            preferences[headerfooter::customKey] = headerfooter::toJson(layout.layout);
        else {
            auto text = preferences.value(headerfooter::textKey).toObject();
            if (preferences.value("header_text_size") == QStringLiteral("small")
                && !text.contains("header_size") && !text.contains("header_font_size"))
                text["header_size"] = QStringLiteral("small");
            if (preferences.value("footer_text_size") == QStringLiteral("small")
                && !text.contains("footer_size") && !text.contains("footer_font_size"))
                text["footer_size"] = QStringLiteral("small");
            if (!text.isEmpty())
                preferences[headerfooter::textKey] = text;
        }
    }
    for (const auto *key : { "show_header", "show_footer", "show_clock", "show_progress_bar",
                             "header_text_size", "footer_text_size" })
        preferences.remove(key);
    for (const auto *key : { "dark_mode",
                             features::debugModeKey,
                             "hide_tab_labels",
                             softerDividersKey,
                             "publisher_page_numbers",
                             "sideloaded_fonts_first",
                             "playful_theme",
                             "save_looked_up_words",
                             disableReaderStandbyKey,
                             "inherit_text_layout",
                             "two_columns_landscape",
                             "chapter_starts_spread",
                             "page_animations",
                             systemGrayscaleKey,
                             systemGrayscaleConfirmedKey,
                             "edge_light_gestures",
                             "show_light_gesture_feedback",
                             tapHeaderFooterKey,
                             disableWarmthSwipesKey,
                             "show_opening_cover",
                             sleep::followOrientationKey,
                             "dense_stats_chart",
                             "hanging_punctuation",
                             "hide_nonlinear_fragments",
                             "inpage_footnotes",
                             "normalize_page_margins",
                             "reduce_chapter_spacing",
                             "minimal_annotation_mode",
                             immediatelySaveHighlightKey,
                             "smart_justification",
                             "keep_footnotes_together",
                             fineTypographyKey,
                             moreFootnotesKey,
                             "show_header",
                             "show_footer",
                             "show_clock",
                             "auto_rotate",
                             wifiPowerSaverKey,
                             "reverse_page_swipes" })
        if (preferences.contains(key) && !preferences.value(key).isBool())
            preferences.remove(key);
    for (const auto *key : beautifierKeys)
        if (preferences.contains(key) && !preferences.value(key).isBool())
            preferences.remove(key);
    const auto choice = [&](const char *key, const QStringList &values) {
        if (preferences.contains(key) && !values.contains(preferences.value(key).toString()))
            preferences.remove(key);
    };
    const auto legacyMenuSwipe = preferences.take("swipe_up_for_menu");
    if (legacyMenuSwipe.isBool() && !preferences.contains(pageNavigation::menuGestureKey)) {
        const auto gesture = legacyMenuSwipe.toBool() ? pageNavigation::MenuGesture::SwipeUp
                                                      : pageNavigation::MenuGesture::Tap;
        preferences[pageNavigation::menuGestureKey] = pageNavigation::value(gesture);
    }
    QStringList menuGestureValues;
    for (const auto gesture : pageNavigation::menuGestures)
        menuGestureValues.append(pageNavigation::value(gesture));
    choice(pageNavigation::menuGestureKey, menuGestureValues);
    choice("tappable_links", { "off", "footnotes", "all" });
    choice("annotation_interaction", { "toggle", "quick" });
    choice("bold_reading", { "off", "bold" });
    choice("widows_orphans", { "publisher", "avoid", "allow" });
    choice("ruled_lines", { "off", "solid", "dotted" });
    choice("ruled_lines_shade", appearance::ruledLinesShades());
    choice("ruled_lines_width", { "text", "column", "page" });
    if (preferences.contains("ruled_lines_offset")
        && preferences.value("ruled_lines_offset")
                != ruledLinesOffset(preferences.value("ruled_lines_offset")))
        preferences.remove("ruled_lines_offset");
    if (preferences.contains("vertical_justification"))
        preferences["vertical_justification"] =
                verticalSpacingMode(preferences.value("vertical_justification"));
    if (preferences.contains("vertical_spacing_scope"))
        preferences["vertical_spacing_scope"] =
                verticalSpacingScope(preferences.value("vertical_spacing_scope"));
    choice("marks_sort", { "position", "newest", "oldest" });
    choice("sleep_screen", { "stock", "cover", "page", "overlay" });
    choice("sleep_tile", { "card", "bookmark", "none" });
    choice(sleep::designKey, sleep::designValues());
    // The Custom screen and the moved statuses are objects; their fields fall
    // back to defaults one by one when read.
    for (const auto *key : { sleep::customKey, sleep::placesKey })
        if (preferences.contains(key) && !preferences.value(key).isObject())
            preferences.remove(key);
    if (preferences.contains(sleep::greetingKey)
        && (!preferences.value(sleep::greetingKey).isString()
            || preferences.value(sleep::greetingKey).toString().size() > sleep::greetingLength))
        preferences.remove(sleep::greetingKey);
    textpresets::clean(preferences);
    choice(menuReadingTimeKey, menuReadingTimes());
    choice("time_remaining_format", { "detailed", "approximate" });
    choice("stats_word_scope", { "main", "volume" });
    choice(secondaryNumberKey, secondaryNumberStyles());
    choice(headerfooter::percentageFormatKey, { "whole", "decimal" });
    choice(renderingMode::preferenceKey, { "hybrid", "fast", "accurate" });
    choice(renderingMode::paginationKey, renderingMode::paginationValues());
    if (preferences.contains(sessionTimeout::preferenceKey)
        && !sessionTimeout::valid(preferences.value(sessionTimeout::preferenceKey)))
        preferences.remove(sessionTimeout::preferenceKey);
    if (preferences.contains(readingTimeout::preferenceKey)
        && !readingTimeout::valid(preferences.value(readingTimeout::preferenceKey)))
        preferences.remove(readingTimeout::preferenceKey);
    choice("header_footer", { "default", "alternative_a", "alternative_b", "phone", "custom" });
    choice("ui_palette", { "grayscale", "blue", "sage", "sepia" });
    choice("default_menu_view", { "none", "seek", "stats", "minimal" });
    choice("chapter_groups", { "current", "all", "off" });
    choice("page_navigation", { "taps_and_swipes", "taps_only", "swipes_only", "buttons_only" });
    if (preferences.contains(pageNavigation::longPressKey)
        && preferences.value(pageNavigation::longPressKey)
                != pageNavigation::longPressDuration(preferences))
        preferences.remove(pageNavigation::longPressKey);
    choice("tap_zones", { "left_right", "reversed", "top_bottom", "one_handed" });
    choice("screen_refresh", { "smart", "1", "chapter", "6", "10", "20", "manual" });
    choice(pageTurnRefreshStrengthKey, { "standard", "strong" });
    for (const auto *key :
         { "default_font_face", "ui_font_face", "ui_mono_font_face", "header_footer_font_face",
           "dictionary_font_face", "serif_font_face", "sans_font_face", "monospace_font_face" })
        if (preferences.contains(key)
            && (!preferences.value(key).isString()
                || preferences.value(key).toString().size() > 512))
            preferences.remove(key);
    if (preferences.contains("orientation")) {
        const auto value = preferences.value("orientation");
        if (!value.isDouble() || (value != 1 && value != 2 && value != 4 && value != 8))
            preferences.remove("orientation");
    }
    if (preferences.contains("locked_orientation")) {
        const auto value = preferences.value("locked_orientation");
        if (!value.isDouble()
            || (value != 0 && value != 1 && value != 2 && value != 4 && value != 8))
            preferences.remove("locked_orientation");
    }
    const auto number = [&](const char *key, int minimum, int maximum) {
        const auto value = preferences.value(key);
        if (preferences.contains(key)
            && (!value.isDouble() || value.toDouble() < minimum || value.toDouble() > maximum
                || value.toDouble() != value.toInt()))
            preferences.remove(key);
    };
    number("column_spacing_percent", 100, 300);
    if (preferences.contains(interfaceTextSizeKey) && !interfaceTextSize(preferences))
        preferences.remove(interfaceTextSizeKey);
    if (preferences.contains("paragraph_spacing"))
        preferences["paragraph_spacing"] = paragraphSpacing(preferences.value("paragraph_spacing"));
    if (preferences.contains("paragraph_indent"))
        preferences["paragraph_indent"] = paragraphIndent(preferences.value("paragraph_indent"));
    if (preferences.contains("paragraph_indent_skip_opening")
        && !preferences.value("paragraph_indent_skip_opening").isBool())
        preferences.remove("paragraph_indent_skip_opening");
    number("dictionary_font_size", 80, 140);
    if (preferences.contains("dictionary_font_size")
        && !validDictionaryFontSize(preferences.value("dictionary_font_size").toInt()))
        preferences.remove("dictionary_font_size");
    if (!dictionaryTextAlignment(preferences.value("dictionary_alignment").toString())
        && preferences.value("dictionary_alignment") != QLatin1String("default"))
        preferences.remove("dictionary_alignment");
    if (websearch::providerIndex(preferences.value(websearch::preference).toString()) < 0)
        preferences.remove(websearch::preference);
    for (const auto *key : { "ui_added_weight", "header_footer_added_weight" }) {
        number(key, 0, 8);
        if (preferences.value(key).toInt() % 2 != 0)
            preferences.remove(key);
    }
    if (preferences.contains("word_spacing")
        && (!preferences.value("word_spacing").isDouble()
            || preferences.value("word_spacing").toDouble()
                    != preferences.value("word_spacing").toInt()
            || !validWordSpacing(preferences.value("word_spacing").toInt())))
        preferences.remove("word_spacing");
    if (preferences.contains("justification_tracking")
        && (!preferences.value("justification_tracking").isDouble()
            || preferences.value("justification_tracking").toDouble()
                    != preferences.value("justification_tracking").toInt()
            || !validTracking(preferences.value("justification_tracking").toInt())))
        preferences.remove("justification_tracking");
    return preferences;
}
} // namespace kobalt::appearance
