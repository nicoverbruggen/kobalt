#include <iterator>
#include "reading/appearance_settings.h"
#include "settings/page_navigation.h"
#include "settings/features.h"
#include "reading/opening_job.h"
#include "reading/sleep_status.h"
#include "settings/session_timeout.h"
#include "settings/reading_timeout.h"
#include "reading/remaining_time.h"
#include "reading/header_footer.h"
#include "reading/rendering_mode.h"
#include "support/qt_compat.h"
#include "ui/style/scale.h"
#include "check.h"
#include <QJsonArray>
#include <cstdio>
#include <utility>

using namespace kobalt;

// Checks appearance settings: defaults, invalid values, migrations, global and book precedence, new-book inheritance, which changes need a new layout and how an opening merges the saved book state.
int main()
{
    {
        const auto original = qt::object({ { "font_pixels", 40 },
                                           { "line_spacing", 150 },
                                           { "position", "chapter-one" },
                                           { "unknown", 7 } });
        const auto request = appearance::Requested::fromResolvedState(original);
        const auto changed = request.edited(appearance::Patch(qt::object(
                { { "font_pixels", 45 }, { "position", "chapter-two" }, { "unknown", 9 } })));
        require(changed.fields().value("font_pixels").toInt() == 45
                        && changed.fields().value("line_spacing").toInt() == 150
                        && request.fields().value("font_pixels").toInt() == 40,
                "A partial appearance edit lost another requested field or changed its source");
        auto checkpoint = original;
        changed.replaceIn(checkpoint);
        require(checkpoint.value("position").toString() == "chapter-one"
                        && checkpoint.value("unknown").toInt() == 7,
                "Appearance edits must not carry positions or unrelated record fields");
        const appearance::SavedInput saved(qt::object(
                { { "font_pixels", QJsonValue(QJsonValue::Null) }, { "position", "stored" } }));
        saved.restoreIn(checkpoint);
        require(checkpoint.contains("font_pixels") && checkpoint.value("font_pixels").isNull()
                        && !checkpoint.contains("line_spacing")
                        && checkpoint.value("position").toString() == "chapter-one"
                        && checkpoint.value("unknown").toInt() == 7,
                "Persisted appearance must preserve null and absent keys without moving the book");
    }
    require(pageNavigation::longPressDuration({}) == 500,
            "Existing profiles must keep the original reading-page hold duration");
    for (const auto &invalid : { QJsonValue(600), QJsonValue("750"), QJsonValue(750.5) }) {
        const auto clean =
                appearance::cleanPreferences({ { pageNavigation::longPressKey, invalid } });
        require(!clean.contains(pageNavigation::longPressKey)
                        && pageNavigation::longPressDuration(clean) == 500,
                "Invalid hold duration did not fall back to 500 ms");
    }
    require(!QJsonObject().value(pageNavigation::reverseSwipesKey).toBool(),
            "Old profiles must retain normal swipe direction");
    for (const bool reversed : { false, true }) {
        const auto preferences =
                appearance::cleanPreferences({ { pageNavigation::reverseSwipesKey, reversed },
                                               { "page_navigation", "taps_only" },
                                               { "future_option", 42 } });
        require(preferences.value(pageNavigation::reverseSwipesKey).toBool() == reversed
                        && pageNavigation::mode(preferences, true) == pageNavigation::Mode::TapsOnly
                        && preferences.value("future_option").toInt() == 42,
                "Swipe direction cleanup changed navigation mode or lost preferences");
        require(appearance::same({}, preferences), "Swipe direction invalidated book layout");
    }
    for (const auto &invalid : { QJsonValue("true"), QJsonValue(1), QJsonValue() })
        require(!appearance::cleanPreferences({ { pageNavigation::reverseSwipesKey, invalid } })
                         .contains(pageNavigation::reverseSwipesKey),
                "Invalid swipe direction did not fall back to normal");
    require(sleep::design({}) == sleep::Design::Bookmark,
            "Missing sleep preferences changed the default bookmark");
    {
        QJsonObject preferences;
        sleep::setDesign(preferences, sleep::Design::Custom);
        auto custom = sleep::custom(preferences);
        require(!sleep::randomStatus(preferences),
                "Existing Custom screens must keep their status");
        custom.same = false;
        custom.sleep = { sleep::Mode::Wallpaper, sleep::Design::Random, "cover.jpg" };
        custom.off = { sleep::Mode::Page, sleep::Design::Caption, {} };
        sleep::setCustom(preferences, custom);
        preferences = appearance::cleanPreferences(preferences);
        const auto saved = sleep::custom(preferences);
        require(saved.sleep == custom.sleep && saved.off == custom.off && !saved.same
                        && sleep::randomStatus(preferences)
                        && !sleep::randomStatus(preferences, true),
                "Random status changed a saved background or the separate power-off screen");
        for (const auto choice : sleep::customStatuses) {
            const auto next = sleep::pickStatus(choice);
            require(sleep::eligibleStatus(next) && next != choice,
                    "Random status repeated or picked an unavailable status");
            auto look = sleep::look(preferences, false, choice);
            const bool visible = choice != sleep::Design::Random && choice != sleep::Design::Cover;
            require(sleep::eligibleStatus(choice) == visible && look.mode == sleep::Mode::Wallpaper
                            && look.design == (visible ? choice : sleep::Design::Bookmark)
                            && look.tile == sleep::tileFor(look.design),
                    "Random status lost the wallpaper or resolved to the wrong indicator");
        }
        require(sleep::look(preferences, true).design == sleep::Design::Caption
                        && sleep::uses(preferences, sleep::Mode::Wallpaper)
                        && !sleep::uses(preferences, sleep::Mode::Cover),
                "Random status changed the separate power-off indicator or backdrop preparation");
        custom.same = true;
        sleep::setCustom(preferences, custom);
        require(sleep::randomStatus(preferences, true),
                "Power-off did not follow the sleeping status");
        sleep::setDesign(preferences, sleep::Design::Letter);
        require(!sleep::randomStatus(preferences)
                        && sleep::look(preferences).design == sleep::Design::Letter,
                "A saved Custom status affected another gallery preset");
    }
    for (const auto mode : sleep::modes) {
        for (const auto tile : sleep::tiles) {
            const QJsonObject legacy{ { sleep::preferenceKey, sleep::value(mode) },
                                      { sleep::tileKey, sleep::value(tile) } };
            const auto migrated = appearance::cleanPreferences(legacy);
            require(sleep::mode(migrated) == mode && sleep::tile(migrated) == tile,
                    "Legacy sleep preferences changed their backdrop or indicator");
            for (const auto design : sleep::designs) {
                auto preferences = legacy;
                sleep::setDesign(preferences, design);
                preferences = appearance::cleanPreferences(preferences);
                require(sleep::design(preferences) == design,
                        "A gallery selection did not survive preference cleanup");
                require(appearance::same({}, preferences),
                        "A sleep design invalidated the reading layout");
                // An older release knows only the backdrop and indicator keys.
                preferences[sleep::preferenceKey] = sleep::value(mode);
                preferences[sleep::tileKey] = sleep::value(tile);
                const auto pair = sleep::legacyPair(design, tile);
                const bool compatible = pair.first == mode
                        && (design == sleep::Design::Stock || design == sleep::Design::Page
                            || design == sleep::Design::Overlay || pair.second == tile);
                require(sleep::design(preferences)
                                == (compatible ? design : sleep::legacyDesign(mode, tile)),
                        "A change made by an older release was ignored");
            }
        }
    }
    for (const auto &invalid : { QJsonValue("unknown"), QJsonValue(true), QJsonValue(1) }) {
        const auto clean = appearance::cleanPreferences({ { sleep::designKey, invalid },
                                                          { sleep::preferenceKey, "page" },
                                                          { sleep::tileKey, "none" } });
        require(!clean.contains(sleep::designKey) && sleep::design(clean) == sleep::Design::Page
                        && sleep::tile(clean) == sleep::Tile::None,
                "Invalid sleep design lost the legacy selection");
    }
    {
        // Custom: one look while sleeping and charging, another when powered off.
        const auto defaults = sleep::custom({});
        require(defaults.same && defaults.sleep.backdrop == sleep::Mode::Cover
                        && defaults.sleep.status == sleep::Design::Bookmark
                        && defaults.off == defaults.sleep,
                "A missing Custom screen must default to the cover with the bookmark");
        sleep::Custom custom;
        custom.same = false;
        custom.sleep = { sleep::Mode::Wallpaper, sleep::Design::Seal, QStringLiteral("waves.png") };
        custom.off = { sleep::Mode::Page, sleep::Design::Cover, {} };
        QJsonObject preferences;
        sleep::setCustom(preferences, custom);
        sleep::setDesign(preferences, sleep::Design::Custom);
        preferences = appearance::cleanPreferences(preferences);
        const auto read = sleep::custom(preferences);
        require(sleep::design(preferences) == sleep::Design::Custom && !read.same
                        && read.sleep == custom.sleep && read.off == custom.off,
                "A Custom screen did not survive preference cleanup");
        const auto sleeping = sleep::look(preferences), off = sleep::look(preferences, true);
        require(sleeping.design == sleep::Design::Seal && sleeping.mode == sleep::Mode::Wallpaper
                        && sleeping.tile == sleep::Tile::None,
                "Custom sleep did not resolve to its status and backdrop");
        require(off.design == sleep::Design::Cover && off.mode == sleep::Mode::Page
                        && off.tile == sleep::Tile::None,
                "Custom power off did not use its own look");
        require(sleep::uses(preferences, sleep::Mode::Page)
                        && sleep::uses(preferences, sleep::Mode::Wallpaper)
                        && !sleep::uses(preferences, sleep::Mode::Cover),
                "Custom must prepare exactly the backdrops it shows");
        // An older Kobalt reads the cover with the bookmark.
        require(sleep::savedMode(preferences) == sleep::Mode::Cover
                        && sleep::savedTile(preferences) == sleep::Tile::Bookmark,
                "Custom must leave a valid legacy screen for older releases");
        custom.same = true;
        sleep::setCustom(preferences, custom);
        require(sleep::look(preferences, true).design == sleep::Design::Seal,
                "The same screen must also show when powered off");
        auto layer = sleep::layer(qt::object({ { "background", "photo" },
                                               { "status", "night" },
                                               { "wallpaper", "../escape.png" } }));
        require(layer.backdrop == sleep::Mode::Cover && layer.status == sleep::Design::Bookmark
                        && layer.wallpaper.isEmpty(),
                "Invalid Custom fields must fall back one by one");
        for (const auto &wrong : { QJsonValue("custom"), QJsonValue(3) })
            require(!appearance::cleanPreferences(qt::object({ { sleep::customKey, wrong },
                                                               { sleep::placesKey, wrong } }))
                             .contains(sleep::customKey),
                    "A Custom screen that is not an object must be removed");
        sleep::Layer start;
        require(sleep::asLayer(sleep::Design::Page, sleep::Tile::Card, start)
                        && start.backdrop == sleep::Mode::Page
                        && start.status == sleep::Design::Card
                        && !sleep::asLayer(sleep::Design::Night, sleep::Tile::Bookmark, start),
                "Custom must start from presets that are a backdrop with one status");
    }
    {
        // Positions: the book's own place wins over the global one.
        QJsonObject global, book;
        sleep::setPlace(global, sleep::Design::Seal, sleep::Place::TopLeft);
        sleep::setPlace(global, sleep::Design::Pill, sleep::Place::Bottom);
        sleep::setPlace(global, sleep::Design::Card, sleep::Place::Left);
        require(global.size() == 1, "Default and invalid places must not be saved");
        const auto preferences = qt::object({ { sleep::placesKey, global } });
        require(sleep::place(preferences, {}, sleep::Design::Seal) == sleep::Place::TopLeft
                        && sleep::place(preferences, {}, sleep::Design::Medallion)
                                == sleep::Place::Default,
                "A moved status must keep its place");
        book[sleep::value(sleep::Design::Seal)] = sleep::value(sleep::Place::BottomRight);
        require(sleep::place(preferences, book, sleep::Design::Seal) == sleep::Place::BottomRight,
                "The book's own place must win over the global one");
        const sleep::Look pageBookmark{ sleep::Design::Page, sleep::Mode::Page,
                                        sleep::Tile::Bookmark };
        require(sleep::statusDesign(pageBookmark) == sleep::Design::Bookmark,
                "Reading page must move its bookmark");
        for (const auto design : sleep::designs)
            for (const auto option : sleep::places(design))
                require(sleep::savedPlace(
                                qt::object({ { sleep::value(design), sleep::value(option) } }),
                                design)
                                == option,
                        "A place did not survive saving");
    }
    require(sleep::followsReading({}), "Sleep screens must follow reading orientation by default");
    for (bool follow : { false, true }) {
        const auto clean =
                appearance::cleanPreferences({ { sleep::followOrientationKey, follow } });
        require(sleep::followsReading(clean) == follow, "Sleep orientation choice was lost");
    }
    for (const QJsonValue &invalid : { QJsonValue("false"), QJsonValue(0), QJsonValue() }) {
        const auto clean =
                appearance::cleanPreferences({ { sleep::followOrientationKey, invalid } });
        require(!clean.contains(sleep::followOrientationKey) && sleep::followsReading(clean),
                "Invalid sleep orientation must use the default");
    }
    for (const int length : { 0, sleep::greetingLength, sleep::greetingLength + 1 }) {
        const auto clean = appearance::cleanPreferences(
                { { sleep::greetingKey, QString(length, QLatin1Char('a')) } });
        require(clean.contains(sleep::greetingKey) == (length <= sleep::greetingLength),
                "Sleep greeting length limit changed");
    }
    require(!appearance::cleanPreferences({ { sleep::greetingKey, true } })
                     .contains(sleep::greetingKey),
            "A non-text sleep greeting was accepted");

    require(!appearance::bookDefaults({}).value("inpage_footnotes").toBool(),
            "Page notes must be opt-in for existing profiles");
    for (bool enabled : { false, true }) {
        const auto preferences = appearance::cleanPreferences(
                { { "inpage_footnotes", enabled }, { "future_option", 42 } });
        require(preferences.value("inpage_footnotes") == QJsonValue(enabled)
                        && preferences.value("future_option").toInt() == 42,
                "Page-note preferences did not survive normalization");
        auto saved = qt::object({ { "inpage_footnotes", !enabled }, { "font_pixels", 40 } });
        appearance::applyBookDefaults(saved, appearance::bookDefaults(preferences));
        require(saved.value("inpage_footnotes") == QJsonValue(enabled),
                "A stale book snapshot replaced the global page-note choice");
        auto other = saved;
        other["inpage_footnotes"] = !enabled;
        require(!appearance::same(saved, other), "Page-note edits reused a stale layout");
        QJsonObject inherited;
        appearance::rememberTextLayout(inherited, saved);
        require(!inherited.value(appearance::lastTextLayoutKey)
                         .toObject()
                         .contains("inpage_footnotes"),
                "Page notes leaked into text preset inheritance");
    }
    for (const auto &invalid : { QJsonValue("true"), QJsonValue(1), QJsonValue() })
        require(!appearance::cleanPreferences({ { "inpage_footnotes", invalid } })
                         .contains("inpage_footnotes"),
                "Invalid page-note setting did not use the disabled default");

    for (const auto *mode : { "current", "all", "off" }) {
        const auto cleaned = appearance::cleanPreferences(
                { { "chapter_groups", mode }, { "future_option", 42 } });
        require(cleaned.value("chapter_groups").toString() == mode
                        && cleaned.value("future_option").toInt() == 42,
                "Chapter group cleanup lost a saved choice or an unknown field");
        require(appearance::same({}, cleaned), "Chapter expansion invalidated the book layout");
    }
    for (const auto &invalid : { QJsonValue("invalid"), QJsonValue(true), QJsonValue(1) })
        require(!appearance::cleanPreferences({ { "chapter_groups", invalid } })
                         .contains("chapter_groups"),
                "Invalid chapter group choice did not fall back to Current section");
    require(!headerfooter::decimalPercentages({}),
            "Older preferences did not retain whole percentages");
    for (const auto *format : { "whole", "decimal" }) {
        const auto preferences = appearance::cleanPreferences(
                { { headerfooter::percentageFormatKey, format }, { "future_option", 42 } });
        require(preferences.value(headerfooter::percentageFormatKey).toString() == format
                        && preferences.value("future_option").toInt() == 42,
                "Percentage format cleanup lost saved preferences");
        require(headerfooter::decimalPercentages(preferences) == (QString(format) == "decimal"),
                "Percentage format loaded incorrectly");
        require(appearance::same({}, preferences), "Percentage format invalidated book layout");
    }
    for (const auto &invalid :
         { QJsonValue("unknown"), QJsonValue(true), QJsonValue(1), QJsonValue(),
           QJsonValue(QJsonObject()), QJsonValue(QJsonArray()) }) {
        require(!headerfooter::decimalPercentages(
                        { { headerfooter::percentageFormatKey, invalid } }),
                "Invalid percentage format did not use whole percentages");
        const auto preferences = appearance::cleanPreferences(
                { { headerfooter::percentageFormatKey, invalid }, { "future_option", 42 } });
        require(!preferences.contains(headerfooter::percentageFormatKey)
                        && !headerfooter::decimalPercentages(preferences)
                        && preferences.value("future_option").toInt() == 42,
                "Percentage format cleanup lost the default or an unknown field");
    }

    require(!remainingTime::approximate({}), "Older preferences did not retain detailed estimates");
    for (const auto *format : { "detailed", "approximate" }) {
        const auto preferences = appearance::cleanPreferences(
                { { remainingTime::preferenceKey, format }, { "future_option", 42 } });
        require(preferences.value(remainingTime::preferenceKey).toString() == format
                        && preferences.value("future_option").toInt() == 42,
                "Time format cleanup lost saved preferences");
        require(remainingTime::approximate(preferences) == (QString(format) == "approximate"),
                "Time format loaded incorrectly");
        require(appearance::same({}, preferences), "Time format invalidated the book layout");
    }
    for (const auto &invalid :
         { QJsonValue("unknown"), QJsonValue(true), QJsonValue(1), QJsonValue() }) {
        const auto preferences =
                appearance::cleanPreferences({ { remainingTime::preferenceKey, invalid } });
        require(!preferences.contains(remainingTime::preferenceKey)
                        && !remainingTime::approximate(preferences),
                "Invalid time format did not fall back to detailed estimates");
    }

    {
        // Rendering is Hybrid without a choice. The test override wins, then
        // KOBALT_CHAPTER_MODE, then the preference.
        using renderingMode::Mode;
        require(renderingMode::fromPreferences({}) == Mode::Hybrid,
                "Preferences without Rendering did not use Hybrid");
        for (const auto mode : { Mode::Hybrid, Mode::Fast, Mode::Accurate }) {
            const auto preferences = appearance::cleanPreferences(
                    { { renderingMode::preferenceKey, renderingMode::value(mode) },
                      { "future_option", 42 } });
            // Settings does not offer Fast for now. Its saved value stays
            // and opens as Hybrid.
            const auto opens = mode == Mode::Fast ? Mode::Hybrid : mode;
            require(renderingMode::fromPreferences(preferences) == opens
                            && preferences.value(renderingMode::preferenceKey).toString()
                                    == renderingMode::value(mode)
                            && preferences.value("future_option").toInt() == 42,
                    "Rendering cleanup lost a saved choice or an unknown field");
            require(appearance::same({}, preferences), "Rendering invalidated the book layout");
        }
        for (const auto &invalid : { QJsonValue("chapter"), QJsonValue(true), QJsonValue(1) }) {
            const auto preferences =
                    appearance::cleanPreferences({ { renderingMode::preferenceKey, invalid } });
            require(!preferences.contains(renderingMode::preferenceKey)
                            && renderingMode::fromPreferences(preferences) == Mode::Hybrid,
                    "Invalid Rendering did not fall back to Hybrid");
        }
        const auto pinned = qgetenv("KOBALT_CHAPTER_MODE");
        qunsetenv("KOBALT_CHAPTER_MODE");
        require(renderingMode::effective(Mode::Fast) == Mode::Fast
                        && renderingMode::effective(Mode::Hybrid) == Mode::Hybrid
                        && renderingMode::effective(Mode::Accurate) == Mode::Accurate,
                "Without an override the preference must choose the mode");
        qputenv("KOBALT_CHAPTER_MODE", "2");
        require(renderingMode::effective(Mode::Accurate) == Mode::Hybrid,
                "KOBALT_CHAPTER_MODE=2 must be Hybrid");
        renderingMode::apply({});
        require(renderingMode::countsInBackground(), "Hybrid must count pages in the background");
        qputenv("KOBALT_CHAPTER_MODE", "1");
        require(renderingMode::effective(Mode::Accurate) == Mode::Fast,
                "KOBALT_CHAPTER_MODE=1 must win over Accurate");
        qputenv("KOBALT_CHAPTER_MODE", "0");
        require(renderingMode::effective(Mode::Fast) == Mode::Accurate,
                "KOBALT_CHAPTER_MODE=0 must win over Fast");
        renderingMode::setOverride(1);
        require(renderingMode::effective(Mode::Accurate) == Mode::Fast
                        && !renderingMode::countsInBackground(),
                "The test override must win over the environment");
        renderingMode::setOverride(-1);
        require(renderingMode::effective(Mode::Fast) == Mode::Accurate,
                "Removing the override must return to the environment");
        if (pinned.isEmpty())
            qunsetenv("KOBALT_CHAPTER_MODE");
        else
            qputenv("KOBALT_CHAPTER_MODE", pinned);
    }

    for (int i = 0; i < int(std::size(features::keys)); ++i) {
        const auto feature = features::Feature(i);
        require(features::enabled({}, feature), "A feature was hiddenFeatures by default");
        for (const auto &invalid : { QJsonValue("true"), QJsonValue(1), QJsonValue() }) {
            const auto clean = appearance::cleanPreferences({ { features::keys[i], invalid } });
            require(features::enabled(clean, feature), "Invalid feature flag hid a feature");
        }
    }
    for (const auto *mode : { "pages", "chapters" }) {
        const auto saved = appearance::cleanPreferences(
                { { "navigation_bar_buttons", mode }, { "default_menu_view", "seek" } });
        require(!saved.contains("navigation_bar_buttons")
                        && saved.value("default_menu_view") == "seek",
                "Retiring the button action changed the Navigate menu choice");
    }
    const auto hiddenFeatures =
            appearance::cleanPreferences({ { "disable_navigate", true },
                                           { "disable_stats", true },
                                           { "disable_annotations", true },
                                           { "disable_bookmarks", true },
                                           { "disable_words", true },
                                           { "disable_highlight_links", true },
                                           { "tappable_links", "all" },
                                           { "save_looked_up_words", false },
                                           { "default_menu_view", "stats" },
                                           { "dense_stats_chart", true },
                                           { "navigation_bar_buttons", "pages" },
                                           { "minimal_annotation_mode", true },
                                           { "marks_sort", "newest" },
                                           { "future_option", 42 } });
    require(pageNavigation::menuView(appearance::cleanPreferences({}))
                    == pageNavigation::MenuView::Minimal,
            "New profiles did not default to the minimal menu");
    const auto standardMenu = appearance::cleanPreferences({ { "default_menu_view", "none" } });
    require(pageNavigation::menuView(standardMenu) == pageNavigation::MenuView::Standard,
            "The former Default menu choice did not become Standard");
    require(hiddenFeatures.value("default_menu_view") == "minimal"
                    && !hiddenFeatures.contains("navigation_bar_buttons")
                    && !hiddenFeatures.contains("dense_stats_chart")
                    && !hiddenFeatures.contains("minimal_annotation_mode")
                    && !hiddenFeatures.contains("marks_sort")
                    && !hiddenFeatures.contains("save_looked_up_words")
                    && !features::enabled(hiddenFeatures, features::HighlightLinks)
                    && hiddenFeatures.value("tappable_links") == "all"
                    && hiddenFeatures.value("future_option").toInt() == 42,
            "Hidden features retained incompatible options or lost unrelated preferences");
    for (bool hideActivity : { false, true }) {
        auto saved = appearance::cleanPreferences(
                { { "disable_stats", true }, { "disable_activity", hideActivity } });
        require(!features::enabled(saved, features::Activity),
                "Activity was available while Stats was hidden");
        saved["disable_stats"] = false;
        require(features::enabled(saved, features::Activity) == !hideActivity,
                "Showing Stats lost the saved Activity choice");
    }
    // My Words shares the bookmarks' sort order, so it keeps the order alone.
    const auto wordsShown = appearance::cleanPreferences({ { "disable_annotations", true },
                                                           { "disable_bookmarks", true },
                                                           { "marks_sort", "newest" } });
    require(wordsShown.value("marks_sort") == "newest",
            "Hiding bookmarks and annotations dropped the order My Words still uses");
    require(appearance::same({}, hiddenFeatures), "Hiding features invalidated book layout");

    for (bool shown : { false, true }) {
        const auto preferences = appearance::cleanPreferences(
                { { "light_dark_mode_shortcut", shown }, { "optional", "keep" } });
        require(!preferences.contains("light_dark_mode_shortcut")
                        && preferences.value("optional") == "keep",
                "Light shortcut cleanup kept the retired choice or lost an optional field");
        require(appearance::same({}, preferences),
                "Light shortcut visibility invalidated the book layout");
    }
    for (const auto &invalid : { QJsonValue("true"), QJsonValue(1), QJsonValue() })
        require(!appearance::cleanPreferences({ { "light_dark_mode_shortcut", invalid } })
                         .value("light_dark_mode_shortcut")
                         .toBool(false),
                "Invalid Light shortcut preference did not default to hidden");
    require(!appearance::cleanPreferences({}).value("light_dark_mode_shortcut").toBool(false),
            "Older preferences enabled the Light shortcut");

    require(readingTimeout::minutes({}) == 2, "Older preferences lost the reading timeout");
    for (int minutes : { 0, 2, 5, 15, 30 }) {
        const auto preferences = appearance::cleanPreferences(
                { { readingTimeout::preferenceKey, minutes }, { "optional", "keep" } });
        require(preferences.value(readingTimeout::preferenceKey).toInt(-1) == minutes
                        && readingTimeout::minutes(preferences) == minutes
                        && preferences.value("optional").toString() == "keep",
                "Reading timeout cleanup lost a supported choice or an optional field");
        require(appearance::same({}, preferences), "Reading timeout invalidated the book layout");
    }
    for (const auto &invalid : { QJsonValue(-1), QJsonValue(3), QJsonValue(5.5), QJsonValue("0"),
                                 QJsonValue(true), QJsonValue() }) {
        const auto preferences =
                appearance::cleanPreferences({ { readingTimeout::preferenceKey, invalid } });
        require(!preferences.contains(readingTimeout::preferenceKey)
                        && readingTimeout::minutes(preferences) == 2,
                "Invalid reading timeout did not fall back to two minutes");
    }

    require(sessionTimeout::minutes({}) == 15,
            "Older preferences lost the default session timeout");
    for (const auto minutes : sessionTimeout::choices) {
        const auto preferences = appearance::cleanPreferences(
                { { sessionTimeout::preferenceKey, minutes }, { "optional", "keep" } });
        require(sessionTimeout::minutes(preferences) == minutes
                        && preferences.value("optional").toString() == "keep",
                "Session timeout cleanup lost a supported choice or an optional field");
        require(sessionTimeout::milliseconds(preferences) == qint64(minutes) * 60000,
                "Session timeout did not convert minutes safely");
        require(appearance::same({}, preferences), "Session timeout invalidated the book layout");
    }
    for (const auto &invalid : { QJsonValue(-1), QJsonValue(16), QJsonValue(15.5), QJsonValue("60"),
                                 QJsonValue(true), QJsonValue() }) {
        const auto preferences =
                appearance::cleanPreferences({ { sessionTimeout::preferenceKey, invalid } });
        require(!preferences.contains(sessionTimeout::preferenceKey)
                        && sessionTimeout::minutes(preferences) == 15,
                "Invalid session timeout did not fall back to fifteen minutes");
    }
    for (bool hidden : { false, true }) {
        const auto cleaned = appearance::cleanPreferences(
                { { "native_hide_status_bar", hidden }, { "private_optional", "keep" } });
        require(!cleaned.contains("native_hide_status_bar")
                        && cleaned.value("private_optional").toString() == "keep",
                "Retired desktop status preference survived cleanup or removed an unrelated setting");
    }
    using pageNavigation::MenuGesture;
    for (const bool enabled : { false, true }) {
        const auto migrated = appearance::cleanPreferences(
                { { "swipe_up_for_menu", enabled }, { "future_option", 42 } });
        require(pageNavigation::menuGesture(migrated)
                                == (enabled ? MenuGesture::SwipeUp : MenuGesture::Tap)
                        && !migrated.contains("swipe_up_for_menu")
                        && migrated.value("future_option").toInt() == 42
                        && appearance::cleanPreferences(migrated) == migrated,
                "The old menu gesture did not migrate once and preserve other preferences");
    }
    for (const auto gesture : pageNavigation::menuGestures) {
        const auto saved = appearance::cleanPreferences(
                { { pageNavigation::menuGestureKey, pageNavigation::value(gesture) },
                  { "swipe_up_for_menu", true } });
        require(pageNavigation::menuGesture(saved) == gesture
                        && !saved.contains("swipe_up_for_menu"),
                "The old menu gesture overrode a saved choice");
    }
    for (const auto &invalid : { QJsonValue(), QJsonValue("unknown"), QJsonValue(true) }) {
        const auto cleaned =
                appearance::cleanPreferences({ { pageNavigation::menuGestureKey, invalid } });
        require(!cleaned.contains(pageNavigation::menuGestureKey)
                        && pageNavigation::menuGesture(cleaned) == MenuGesture::Tap,
                "A missing or invalid menu gesture did not fall back to Tap");
    }

    require(!appearance::cleanPreferences({}).contains("tappable_links"),
            "Older settings gained an explicit direct-tap choice");
    for (const auto *mode : { "off", "footnotes", "all" })
        require(appearance::cleanPreferences({ { "tappable_links", mode } })
                                .value("tappable_links")
                                .toString()
                        == mode,
                "Cleaning settings lost a supported direct-tap choice");
    for (const auto &invalid : { QJsonValue("unknown"), QJsonValue(true), QJsonValue(1) })
        require(!appearance::cleanPreferences({ { "tappable_links", invalid } })
                         .contains("tappable_links"),
                "Invalid direct-tap preference did not fall back to the default");

    for (bool show : { false, true }) {
        const auto cleaned = appearance::cleanPreferences({ { "schema", 1 },
                                                            { "show_light_gesture_feedback", show },
                                                            { "edge_light_gestures", true },
                                                            { "future_option", 42 } });
        require(cleaned.value("show_light_gesture_feedback").toBool() == show
                        && cleaned.value("edge_light_gestures").toBool()
                        && cleaned.value("future_option").toInt() == 42
                        && cleaned.value("schema").toInt() == 1,
                "Light feedback cleanup changed independent preferences or schema");
        require(appearance::same({}, cleaned), "Light feedback invalidated the book layout");
    }
    require(appearance::cleanPreferences({}).value("show_light_gesture_feedback").toBool(true),
            "Old preferences no longer default to visible feedback");
    for (const auto &invalid :
         { QJsonValue(), QJsonValue(0), QJsonValue("false"), QJsonValue(QJsonArray{}) })
        require(appearance::cleanPreferences({ { "show_light_gesture_feedback", invalid } })
                        .value("show_light_gesture_feedback")
                        .toBool(true),
                "Invalid feedback preference did not use visible feedback");

    for (bool show : { false, true }) {
        const auto cleaned = appearance::cleanPreferences(
                { { "schema", 1 }, { "show_opening_cover", show }, { "future_option", 42 } });
        require(cleaned.value("show_opening_cover").toBool() == show
                        && cleaned.value("schema").toInt() == 1
                        && cleaned.value("future_option").toInt() == 42,
                "Opening cover cleanup lost the choice, schema or unrelated fields");
        require(appearance::same({}, cleaned), "Opening cover choice invalidated book layout");
        const auto merged =
                appearance::readerPreferences(cleaned, { { "show_opening_cover", !show } });
        require(merged.value("show_opening_cover").toBool() == show,
                "A book snapshot overrode the global opening cover choice");
    }
    require(appearance::cleanPreferences({}).value("show_opening_cover").toBool(true),
            "Old preferences no longer default to the opening cover");
    for (const auto &invalid :
         { QJsonValue(), QJsonValue(0), QJsonValue("false"), QJsonValue(QJsonArray{}) })
        require(appearance::cleanPreferences({ { "show_opening_cover", invalid } })
                        .value("show_opening_cover")
                        .toBool(true),
                "Invalid opening cover preference did not use the cover default");

    for (bool show : { false, true })
        require(!appearance::cleanPreferences({ { "show_recent_books", show } })
                         .contains("show_recent_books"),
                "Retired Recent books option survived preference cleanup");

    const auto dictionary =
            appearance::cleanPreferences(qt::object({ { "dictionary_font_face", "Libron" },
                                                      { "dictionary_font_size", 120 },
                                                      { "private_optional", "keep" } }));
    require(dictionary.value("dictionary_font_face").toString() == "Libron"
                    && dictionary.value("dictionary_font_size").toInt() == 120
                    && dictionary.value("private_optional").toString() == "keep",
            "Dictionary preferences lost saved values");
    for (const auto &size : { QJsonValue(0), QJsonValue(110), QJsonValue(120.5),
                              QJsonValue(QStringLiteral("120")), QJsonValue(true) })
        require(!appearance::cleanPreferences(qt::object({ { "dictionary_font_size", size } }))
                         .contains("dictionary_font_size"),
                "Invalid dictionary size survived preference cleanup");
    require(!appearance::cleanPreferences(qt::object({ { "dictionary_font_face", 12 } }))
                     .contains("dictionary_font_face"),
            "Invalid dictionary font survived preference cleanup");
    require(appearance::same({}, dictionary),
            "Dictionary UI preferences invalidated the book layout");
    // Appearance settings decide the layout. The list must stay complete, because a
    // missing key would let a retained layout survive a changed setting.
    require(appearance::keys.size() == 49, "The appearance keys changed without this check");
    require(appearance::bookDefaults({}).value("paragraph_indent").toInt() == -1,
            "Paragraph indentation no longer defaults to Publisher");
    for (int percent : { -1, 0, 100, 300 }) {
        const auto defaults = appearance::bookDefaults(
                { { "paragraph_indent", percent }, { "inherit_text_layout", false } });
        QJsonObject book{ { "font_pixels", 40 }, { "paragraph_indent", 200 } };
        appearance::applyBookDefaults(book, defaults);
        require(book.value("paragraph_indent").toInt(-2) == percent,
                "A saved book replaced the global paragraph indentation");
        QJsonObject remembered;
        appearance::rememberTextLayout(remembered, book);
        require(!remembered.value(appearance::lastTextLayoutKey)
                         .toObject()
                         .contains("paragraph_indent"),
                "Global paragraph indentation entered text inheritance");
    }
    for (const auto &invalid : { QJsonValue(), QJsonValue(true), QJsonValue("100"), QJsonValue(-2),
                                 QJsonValue(301), QJsonValue(1.5) })
        require(appearance::paragraphIndent(invalid) == -1,
                "Invalid paragraph indentation did not use Publisher");
    require(!appearance::same({ { "paragraph_indent", 0 } }, { { "paragraph_indent", 100 } }),
            "Paragraph indentation reused a stale layout");
    const auto openingDefault = appearance::bookDefaults({});
    const auto restricted = appearance::bookDefaults({ { "smart_justification", true } });
    require(appearance::same(openingDefault, restricted),
            "A saved Smart choice bypassed the debug gate");
    const auto smart =
            appearance::bookDefaults({ { "debug_mode", true }, { "smart_justification", true } });
    QJsonObject justifiedBook;
    appearance::applyBookDefaults(justifiedBook, smart);
    require(justifiedBook.value("smart_justification") == QJsonValue(true)
                    && !appearance::same(openingDefault, smart),
            "Smart justification reused a Classic layout");
    appearance::applyBookDefaults(justifiedBook, openingDefault);
    require(justifiedBook.value("smart_justification") == QJsonValue(false),
            "Saved book overrode the default justification");
    const auto indentEveryParagraph =
            appearance::bookDefaults({ { "paragraph_indent_skip_opening", false } });
    require(openingDefault.value("paragraph_indent_skip_opening") == QJsonValue(true)
                    && indentEveryParagraph.value("paragraph_indent_skip_opening")
                            == QJsonValue(false)
                    && !appearance::same(openingDefault, indentEveryParagraph),
            "The opening indent choice did not change the default layout identity");
    require(appearance::bookDefaults({}).value("paragraph_spacing").toInt() == -1,
            "Paragraph spacing no longer defaults to Publisher");
    for (int percent : { -1, 0, 50, 200 }) {
        const auto global = appearance::bookDefaults(
                { { "paragraph_spacing", percent }, { "inherit_text_layout", false } });
        QJsonObject book{ { "font_pixels", 40 }, { "paragraph_spacing", 100 } };
        appearance::applyBookDefaults(book, global);
        require(book.value("paragraph_spacing").toInt(-2) == percent,
                "A book-specific gap replaced the global paragraph spacing");
        QJsonObject remembered;
        appearance::rememberTextLayout(remembered, book);
        require(!remembered.value(appearance::lastTextLayoutKey)
                         .toObject()
                         .contains("paragraph_spacing"),
                "Global paragraph spacing entered text inheritance");
    }
    for (const auto &invalid :
         { QJsonValue(), QJsonValue(true), QJsonValue("50"), QJsonValue(201), QJsonValue(0.5) })
        require(appearance::paragraphSpacing(invalid) == -1,
                "Invalid paragraph spacing did not use Publisher");
    require(!appearance::same({ { "paragraph_spacing", 0 } }, { { "paragraph_spacing", 50 } }),
            "Paragraph gap reused a stale layout");

    const QJsonObject fillOn{ { "vertical_justification", "expand" } },
            fillOff{ { "vertical_justification", "off" } };
    require(!appearance::same(fillOn, fillOff), "Vertical fill reused a retained layout");
    auto copiedFill = fillOff;
    appearance::copy(copiedFill, fillOn);
    require(copiedFill.value("vertical_justification").toString() == "expand",
            "Preview copy lost vertical fill");
    const auto fill = appearance::bookDefaults({ { "vertical_justification", true } });
    auto oldBook = QJsonObject{ { "vertical_justification", false } };
    appearance::applyBookDefaults(oldBook, fill);
    require(oldBook.value("vertical_justification").toString() == "expand",
            "global vertical fill was lost to book settings");
    appearance::applyBookDefaults(oldBook, appearance::bookDefaults({}));
    require(oldBook.value("vertical_justification").toString() == "off",
            "missing vertical fill did not default off");
    const auto invalidFill = appearance::cleanPreferences(
            { { "vertical_justification", "yes" }, { "future_option", 42 } });
    require(invalidFill.value("vertical_justification").toString() == "off"
                    && invalidFill.value("future_option").toInt() == 42,
            "vertical fill validation changed unknown preferences");
    for (const auto &mode : { QString("off"), QString("expand"), QString("center") }) {
        const auto cleaned = appearance::cleanPreferences(
                { { "vertical_justification", mode }, { "vertical_spacing_scope", "protection" } });
        require(cleaned.value("vertical_justification").toString() == mode
                        && cleaned.value("vertical_spacing_scope").toString() == "protection",
                "Vertical mode or scope was lost");
    }
    require(appearance::verticalSpacingMode(true) == "expand"
                    && appearance::verticalSpacingMode(false) == "off",
            "Legacy Boolean page filling did not migrate");
    require(appearance::verticalSpacingScope("invalid") == "all",
            "Invalid spacing scope did not default to all pages");
    require(!appearance::same({ { "vertical_spacing_scope", "all" } },
                              { { "vertical_spacing_scope", "protection" } }),
            "Changing the spacing scope reused an old appearance");
    const auto from = qt::object({ { "font_pixels", 40 },
                                   { "line_spacing", QJsonValue(QJsonValue::Null) },
                                   { "font_face", "Libron" },
                                   { "dark_mode", true },
                                   { "hide_nonlinear_fragments", true },
                                   { "normalize_page_margins", false },
                                   { "show_header", false } });
    auto to = qt::object({ { "font_pixels", 30 },
                           { "margin_pixels", 12 },
                           { "hyphenation", "on" },
                           { "page_animations", true } });
    appearance::copy(to, from);
    require(to.value("font_pixels").toInt() == 40 && to.value("font_face").toString() == "Libron"
                    && to.value("dark_mode").toBool()
                    && to.value("hide_nonlinear_fragments").toBool()
                    && to.contains("normalize_page_margins")
                    && !to.value("normalize_page_margins").toBool(),
            "Copy lost an appearance value");
    // A null value stays null, and a key the source lacks is removed, so the
    // engine applies its own default instead of an old value.
    require(to.contains("line_spacing") && to.value("line_spacing").isNull(),
            "Copy changed a null value");
    require(!to.contains("margin_pixels") && !to.contains("hyphenation"),
            "Copy kept a value the source does not have");
    // Settings outside the appearance keys belong to other owners.
    require(to.value("page_animations").toBool() && !to.contains("show_header"),
            "Copy touched a setting it does not own");

    require(appearance::same(to, from), "Copied settings do not compare equal");
    for (bool enabled : { false, true }) {
        const auto global = appearance::cleanPreferences({ { "book_beautifier", enabled },
                                                           { "beautifier_initials", true },
                                                           { "beautifier_spacing", false },
                                                           { "beautifier_indent", false } });
        QJsonObject stale{ { "book_beautifier", !enabled }, { "beautifier_spacing", true } };
        appearance::applyBookDefaults(stale, appearance::bookDefaults(global));
        require(!stale.contains("book_beautifier")
                        && stale.value("beautifier_initials").toBool() == enabled
                        && !stale.value("beautifier_spacing").toBool()
                        && !stale.value("beautifier_indent").toBool(),
                "Global beautifier did not replace a stale book snapshot");
    }
    const auto directRules = appearance::bookDefaults({ { "beautifier_initials", true } });
    require(directRules.value("beautifier_initials").toBool()
                    && !directRules.value("beautifier_spacing").toBool()
                    && !directRules.value("beautifier_indent").toBool(),
            "A checked rule required the retired master switch");
    for (const auto *key : appearance::beautifierKeys)
        require(!appearance::bookDefaults({}).value(key).toBool(), "A rule was enabled by default");
    const auto invalidBeautifier = appearance::beautifierSettings(appearance::cleanPreferences(
            { { "book_beautifier", "yes" }, { "beautifier_initials", "no" } }));
    require(!invalidBeautifier.value("book_beautifier").toBool()
                    && !invalidBeautifier.value("beautifier_initials").toBool(),
            "Invalid beautifier settings did not use safe defaults");
    for (const auto &value : { QJsonValue(), QJsonValue("true"), QJsonValue(1), QJsonValue(false) })
        require(!appearance::normalizationSettings({ { "normalize_text_colors", value } })
                         .value("normalize_text_colors")
                         .toBool(),
                "Missing or invalid color normalization did not default off");
    const auto recommended = appearance::normalizationPresetSettings("recommended");
    const auto full = appearance::normalizationPresetSettings("full");
    require(appearance::normalizationPreset({}) == "recommended"
                    && appearance::normalizationSettings({})
                            == appearance::normalizationSettings(recommended),
            "Recommended changed the existing defaults");
    for (const auto *key : appearance::normalizationKeys)
        require(full.value(key).toBool(), "Full did not enable every rule");
    auto oldFull = full;
    oldFull.remove("normalize_text_colors");
    const auto preservedFull = appearance::cleanPreferences(oldFull);
    require(!preservedFull.value("normalize_text_colors").toBool()
                    && appearance::normalizationPreset(preservedFull) == "custom",
            "An old Full selection enabled the new opt-in color rule");
    auto fullBeforeLightWeights = full;
    fullBeforeLightWeights.remove("normalize_light_weights");
    const auto preservedLightWeights = appearance::cleanPreferences(fullBeforeLightWeights);
    require(!preservedLightWeights.value("normalize_light_weights").toBool()
                    && preservedLightWeights.value("normalize_text_colors").toBool()
                    && appearance::normalizationPreset(preservedLightWeights) == "custom",
            "An old Full selection enabled the new light weight rule");
    auto fullBeforeBlankPages = full;
    fullBeforeBlankPages.remove("normalize_blank_pages");
    const auto preservedBlankPages = appearance::cleanPreferences(fullBeforeBlankPages);
    require(!preservedBlankPages.value("normalize_blank_pages").toBool()
                    && preservedBlankPages.value("normalize_light_weights").toBool()
                    && appearance::normalizationPreset(preservedBlankPages) == "custom",
            "An old Full selection enabled the new blank page rule");
    auto fullBeforeWrapperMargins = full;
    fullBeforeWrapperMargins.remove("normalize_wrapper_margins");
    const auto preservedWrapperMargins = appearance::cleanPreferences(fullBeforeWrapperMargins);
    require(!preservedWrapperMargins.value("normalize_wrapper_margins").toBool()
                    && preservedWrapperMargins.value("normalize_blank_pages").toBool()
                    && appearance::normalizationPreset(preservedWrapperMargins) == "custom",
            "An old Full selection enabled the new wrapper margin rule");
    // Body text size is on by default, so a selection saved before the rule
    // existed gains it and keeps its preset.
    for (const auto &preset : { recommended, full }) {
        auto before = preset;
        before.remove("normalize_body_font_size");
        before.remove(appearance::normalizationPresetKey);
        const auto upgraded = appearance::cleanPreferences(before);
        require(upgraded.value("normalize_body_font_size").toBool()
                        && appearance::normalizationPreset(upgraded)
                                == preset.value(appearance::normalizationPresetKey).toString(),
                "An old preset did not gain the body text size rule");
    }
    auto bodyFontSizeOff = recommended;
    bodyFontSizeOff["normalize_body_font_size"] = false;
    bodyFontSizeOff.remove(appearance::normalizationPresetKey);
    const auto keptOff = appearance::cleanPreferences(bodyFontSizeOff);
    require(!keptOff.value("normalize_body_font_size").toBool()
                    && appearance::normalizationPreset(keptOff) == "custom",
            "A turned-off body text size rule did not stay off");
    for (bool enabled : { false, true }) {
        const auto migrated = appearance::cleanPreferences({ { "avoid_wasteful_styling", enabled },
                                                             { "beautifier_spacing", true },
                                                             { "unknown_preference", 17 } });
        require(!migrated.contains("avoid_wasteful_styling")
                        && migrated.value("normalize_page_margins").toBool() == enabled
                        && migrated.value("reduce_chapter_spacing").toBool() == enabled
                        && migrated.value("beautifier_spacing").toBool()
                        && migrated.value("unknown_preference").toInt() == 17
                        && appearance::normalizationPreset(migrated) == "custom",
                "Legacy styling choices were not preserved");
        require(appearance::cleanPreferences(migrated) == migrated,
                "Normalization migration was not stable");
    }
    const auto split = appearance::cleanPreferences(
            { { "avoid_wasteful_styling", false }, { "normalize_page_margins", true } });
    require(split.value("normalize_page_margins").toBool()
                    && !split.value("reduce_chapter_spacing").toBool(),
            "An explicit margin rule was overwritten by the legacy switch");
    auto normalizationCustom = recommended;
    normalizationCustom[appearance::normalizationPresetKey] = "custom";
    require(appearance::normalizationPreset(appearance::cleanPreferences(normalizationCustom))
                    == "custom",
            "Explicit Custom was replaced by a matching preset");
    auto empty = normalizationCustom;
    for (const auto *key : appearance::normalizationKeys)
        empty[key] = false;
    QJsonObject staleRules = full;
    appearance::applyBookDefaults(staleRules, appearance::bookDefaults(empty));
    for (const auto *key : appearance::normalizationKeys)
        require(!staleRules.value(key).toBool(),
                "A stale book retained a global normalization rule");
    for (const auto *key : appearance::normalizationKeys) {
        auto changed = recommended;
        changed[key] = !recommended.value(key).toBool();
        require(!appearance::same(changed, recommended),
                "A normalization rule reused an old layout");
        auto copied = recommended;
        appearance::copy(copied, changed);
        require(copied.value(key) == changed.value(key), "Preview lost a normalization rule");
    }
    const auto advanced = qt::object({ { "word_spacing", 93 },
                                       { "justification_tracking", 5 },
                                       { "hanging_punctuation", true },
                                       { "ruled_lines", "dotted" },
                                       { "ruled_lines_shade", "dark" },
                                       { "ruled_lines_width", "page" },
                                       { "ruled_lines_offset", 2 },
                                       { "widows_orphans", "avoid" } });
    auto advancedBook = qt::object({ { "font_pixels", 40 },
                                     { "word_spacing", 120 },
                                     { "justification_tracking", 15 },
                                     { "ruled_lines", "solid" },
                                     { "widows_orphans", "allow" } });
    appearance::applyBookDefaults(advancedBook, appearance::bookDefaults(advanced));
    require(advancedBook.value("word_spacing").toInt() == 93
                    && advancedBook.value("justification_tracking").toInt() == 5
                    && advancedBook.value("widows_orphans").toString() == "avoid"
                    && advancedBook.value("ruled_lines").toString() == "dotted"
                    && advancedBook.value("ruled_lines_shade").toString() == "dark"
                    && advancedBook.value("ruled_lines_width").toString() == "page"
                    && advancedBook.value("ruled_lines_offset").toInt() == 2
                    && advancedBook.value("hanging_punctuation").toBool(),
            "An existing book replaced global advanced text settings");
    appearance::applyBookDefaults(advancedBook, appearance::bookDefaults({}));
    require(advancedBook.value("word_spacing").toInt() == 100
                    && advancedBook.value("justification_tracking").toInt() == 0
                    && advancedBook.value("widows_orphans").toString() == "publisher"
                    && advancedBook.value("ruled_lines").toString() == "off"
                    && advancedBook.value("ruled_lines_shade").toString() == "medium"
                    && advancedBook.value("ruled_lines_width").toString() == "column"
                    && advancedBook.value("ruled_lines_offset").toInt(-1) == 0
                    && !advancedBook.value("hanging_punctuation").toBool(),
            "Missing global settings retained stale advanced text choices");
    for (const auto *key :
         { "word_spacing", "justification_tracking", "hanging_punctuation", "ruled_lines",
           "ruled_lines_shade", "ruled_lines_width", "ruled_lines_offset", "widows_orphans" }) {
        auto changedAdvanced = from;
        changedAdvanced[key] = advanced.value(key);
        require(!appearance::same(changedAdvanced, from), "Advanced text reused a retained layout");
        auto copy = from;
        appearance::copy(copy, changedAdvanced);
        require(copy.value(key) == advanced.value(key), "Preview copy lost advanced text");
    }
    for (const auto &invalid : { QJsonValue("true"), QJsonValue(1), QJsonValue() })
        require(!appearance::cleanPreferences({ { "hanging_punctuation", invalid } })
                         .value("hanging_punctuation")
                         .toBool(),
                "Invalid hanging punctuation preference did not default to Off");
    for (const auto &invalid : { QJsonValue("wavy"), QJsonValue(true), QJsonValue() }) {
        const auto cleaned = appearance::cleanPreferences({ { "ruled_lines", invalid },
                                                            { "ruled_lines_shade", invalid },
                                                            { "ruled_lines_width", invalid },
                                                            { "ruled_lines_offset", invalid } });
        const auto defaults = appearance::bookDefaults(cleaned);
        require(cleaned.isEmpty() && defaults.value("ruled_lines").toString() == "off"
                        && defaults.value("ruled_lines_shade").toString() == "medium"
                        && defaults.value("ruled_lines_width").toString() == "column"
                        && defaults.value("ruled_lines_offset").toInt(-1) == 0,
                "Invalid ruled lines preferences did not use the defaults");
    }
    for (const auto *key : { "top_margin_pixels", "bottom_margin_pixels" }) {
        auto vertical = from;
        vertical[key] = 36;
        require(!appearance::same(vertical, from), "Vertical margin changes reused an old layout");
        auto copied = from;
        appearance::copy(copied, vertical);
        require(copied.value(key).toInt() == 36, "Appearance copy lost a vertical margin");
    }
    auto publisher = from;
    publisher["normalize_page_margins"] = true;
    require(!appearance::same(publisher, from), "Publisher spacing reused an old layout");
    auto bionic = from;
    bionic["bold_reading"] = QStringLiteral("bold");
    require(!appearance::same(bionic, from), "Bionic mode changes reused an old layout");
    auto bionicCopy = from;
    appearance::copy(bionicCopy, bionic);
    require(bionicCopy.value("bold_reading").toString() == "bold",
            "Appearance copy lost Bionic mode");
    auto optical = from;
    optical["font_optical_size"] = 12;
    require(!appearance::same(optical, from), "Optical size reused an old layout");
    auto axis = from;
    axis["font_weight"] = 450;
    require(!appearance::same(axis, from), "Variable weight reused an old layout");
    auto changed = to;
    changed["weight_steps"] = 1;
    require(!appearance::same(changed, from), "A changed key compared equal");
    auto missing = from;
    missing.remove("line_spacing");
    require(!appearance::same(missing, from), "A missing key compared equal to a null one");
    auto other = from;
    other["show_header"] = true;
    require(appearance::same(other, from), "A setting outside the keys changed the comparison");

    for (const auto &entry : { std::pair<int, int>{ 100, 100 },
                               { 120, 144 },
                               { 122, 150 },
                               { 140, 196 },
                               { 150, 225 },
                               { 173, 299 },
                               { 174, 300 },
                               { 180, 300 } }) {
        auto legacy =
                qt::object({ { "line_spacing", entry.first }, { "position", "chapter#saved" } });
        appearance::migrateLineSpacing(legacy);
        require(legacy.value("line_spacing").toInt() == entry.second
                        && legacy.value("position").toString() == "chapter#saved",
                "Legacy spacing migration lost the approximate height or reading position");
        const auto migrated = legacy;
        appearance::migrateLineSpacing(legacy);
        require(legacy == migrated, "Spacing migration ran twice");
    }
    for (const auto &value :
         { QJsonValue(), QJsonValue(QJsonValue::Null), QJsonValue(QStringLiteral("invalid")) }) {
        auto saved = qt::object({ { "line_spacing", value } });
        appearance::migrateLineSpacing(saved);
        require(saved.value("line_spacing") == value,
                "Missing or invalid spacing was converted to a number");
    }
    QJsonObject fresh;
    appearance::applyFontDefault(fresh,
                                 qt::object({ { "default_font_face", "NV Ancizar Serif" } }));
    require(fresh["font_face"].toString() == "NV Ancizar Serif"
                    && fresh["default_font_face"].toString() == "NV Ancizar Serif",
            "New books did not use the custom default");
    fresh["font_face"] = QStringLiteral("");
    appearance::applyFontDefault(fresh, {});
    require(fresh["font_face"].toString().isEmpty()
                    && fresh["default_font_face"].toString() == defaultFontFace,
            "Default changes replaced Publisher Fonts");
    fresh["font_face"] = QStringLiteral("NV Literata");
    appearance::applyFontDefault(fresh,
                                 qt::object({ { "default_font_face", "NV Ancizar Serif" } }));
    require(fresh["font_face"].toString() == "NV Literata",
            "Default changes replaced an explicit book font");
    const auto publisherDefault = qt::object(
            { { "default_font_face", "" }, { appearance::inheritTextLayoutKey, false } });
    auto publisherBook = appearance::bookDefaults(publisherDefault);
    require(publisherBook.value("font_face").toString() == "" && publisherBook.contains("font_face")
                    && publisherBook.value("default_font_face").toString() == defaultFontFace,
            "Publisher default did not preserve publisher fonts with the normal fallback");
    QJsonObject unopened;
    appearance::applyBookDefaults(unopened, publisherBook);
    require(unopened.value("font_face").toString().isEmpty(),
            "New book lost the Publisher default");
    auto explicitBook = qt::object({ { "font_face", "NV Literata" } });
    appearance::applyBookDefaults(explicitBook, publisherBook);
    require(explicitBook.value("font_face").toString() == "NV Literata",
            "Publisher default replaced an existing book's explicit font");
    auto inheritedPublisher = publisherDefault;
    inheritedPublisher[appearance::inheritTextLayoutKey] = true;
    inheritedPublisher[appearance::lastTextLayoutKey] =
            qt::object({ { "font_face", "NV Literata" } });
    require(appearance::bookDefaults(inheritedPublisher).value("font_face").toString()
                    == "NV Literata",
            "Publisher default overrode enabled text inheritance");
    require(appearance::globalPreferences(publisherDefault).value("default_font_face")
                    == QJsonValue(""),
            "Publisher default was removed from existing global preferences");
    for (const auto *key : appearance::fallbackFontKeys) {
        auto changed = from;
        changed[key] = QStringLiteral("Personal Font");
        require(!appearance::same(changed, from),
                "Fallback changes did not invalidate the retained layout");
        auto defaults = appearance::bookDefaults(qt::object({ { key, "Personal Font" } }));
        auto existing = qt::object({ { "font_face", "" }, { key, "Old Font" } });
        appearance::applyBookDefaults(existing, defaults);
        require(existing.value(key).toString() == "Personal Font"
                        && existing.value("font_face").toString().isEmpty(),
                "Existing book did not take the global fallback without replacing Publisher Fonts");
        appearance::applyBookDefaults(existing, appearance::bookDefaults({}));
        require(existing.value(key).toString().isEmpty(),
                "Removed global fallback survived in saved book state");
    }
    auto newDefault = from;
    newDefault["default_font_face"] = QStringLiteral("NV Ancizar Serif");
    require(!appearance::same(newDefault, from), "Default changes did not invalidate the layout");

    auto hidden = from;
    hidden["hide_nonlinear_fragments"] = false;
    require(!appearance::same(hidden, from),
            "Non-linear paging changes did not invalidate the retained model");

    const auto global = qt::object({ { "show_clock", true },
                                     { "header_text_size", "small" },
                                     { "bold_reading", "bold" },
                                     { "page_animations", true } });
    const auto book = qt::object({ { "show_clock", false },
                                   { "header_text_size", "large" },
                                   { "bold_reading", "off" } });
    const auto preferences = appearance::readerPreferences(global, book);
    require(preferences["show_clock"].toBool()
                    && preferences["header_text_size"].toString() == "small",
            "Book layout replaced global settings");
    require(preferences["bold_reading"].toString() == "bold",
            "Book state overrode global Bionic reading");
    const auto persistedGlobal = appearance::globalPreferences(preferences);
    require(persistedGlobal["show_clock"].toBool()
                    && persistedGlobal["header_text_size"].toString() == "small"
                    && persistedGlobal["page_animations"].toBool(),
            "Global save lost shared layout or overflow settings");
    for (const auto *mode : { "bold", "off", "synthetic" }) {
        const auto legacy = qt::object({ { "bionic_reading", mode }, { "page_animations", true } });
        const auto migrated = appearance::readerPreferences(legacy, book);
        require(migrated.value("bold_reading").toString() == mode
                        && !migrated.contains("bionic_reading")
                        && migrated.value("page_animations").toBool(),
                "Legacy global Bionic reading did not migrate to Bold reading");
        require(appearance::readerPreferences(migrated, book) == migrated,
                "Bold reading migration changed an existing choice");
        const auto persisted = appearance::globalPreferences(migrated);
        require(persisted.value("bold_reading").toString() == mode
                        && !persisted.contains("bionic_reading"),
                "Global save lost migrated Bold reading or kept the legacy key");
    }
    for (const auto &value :
         { QJsonValue(QStringLiteral("bold")), QJsonValue(QStringLiteral("off")),
           QJsonValue(QJsonValue::Null), QJsonValue(QStringLiteral("invalid")) }) {
        const auto legacyMode = value.toString() == "bold" ? "off" : "bold";
        const auto existing =
                qt::object({ { "bold_reading", value }, { "bionic_reading", legacyMode } });
        const auto migrated = appearance::readerPreferences(existing, book);
        require(migrated.value("bold_reading") == value && !migrated.contains("bionic_reading"),
                "Legacy Bionic reading replaced an explicit Bold reading choice");
    }
    // Migrate the last preset once. A shared preset replaces stale book choices.
    const auto last = qt::object({ { appearance::lastPresetKey, "alternative_b" } });
    require(appearance::readerPreferences(last, {}).value("header_footer").toString()
                            == "alternative_b"
                    && appearance::readerPreferences(last,
                                                     qt::object({ { "orientation", "portrait" } }))
                                    .value("header_footer")
                                    .toString()
                            == "alternative_b",
            "A new book did not start with the last preset");
    require(appearance::readerPreferences(last, qt::object({ { "header_footer", "default" } }))
                                    .value("header_footer")
                                    .toString()
                            == "alternative_b"
                    && appearance::readerPreferences(last, qt::object({ { "show_clock", false } }))
                                    .value("header_footer")
                                    .toString()
                            == "alternative_b"
                    && !appearance::readerPreferences({}, {}).contains("header_footer"),
            "A stale book replaced shared header and footer settings");
    const auto custom =
            qt::object({ { "header_footer", "custom" }, { appearance::lastPresetKey, "default" } });
    require(appearance::globalPreferences(custom) == qt::object({ { "header_footer", "custom" } }),
            "A global save lost the shared preset or kept the retired last preset");
    require(appearance::globalPreferences(qt::object({ { "header_footer", "default" } }))
                    == qt::object({ { "header_footer", "default" } }),
            "A global save lost the default header and footer choice");
    const auto sharedOrientation = qt::object({ { "orientation", 2 }, { "auto_rotate", true } });
    require(appearance::readerPreferences(
                    sharedOrientation,
                    qt::object({ { "orientation", 1 }, { "auto_rotate", false } }))
                    == sharedOrientation,
            "A stale book replaced shared rotation");
    require(appearance::readerPreferences({}, sharedOrientation) == sharedOrientation,
            "An existing book's rotation could not migrate to shared settings");
    require(!appearance::readerPreferences(qt::object({ { "orientation", 2 } }), sharedOrientation)
                     .contains("auto_rotate"),
            "An old book enabled automatic rotation over a global orientation lock");
    auto locked = sharedOrientation;
    locked["locked_orientation"] = 8;
    require(appearance::cleanPreferences(locked) == locked,
            "Cleaning settings must preserve the exact lock independently of the mode");
    for (const auto &invalid :
         { QJsonValue(true), QJsonValue(-1), QJsonValue(3), QJsonValue(1.5), QJsonValue("8") }) {
        locked["locked_orientation"] = invalid;
        require(appearance::cleanPreferences(locked) == sharedOrientation,
                "An invalid lock must keep the chosen rotation mode");
    }
    require(!appearance::readerPreferences({}, qt::object({ { "bionic_reading", "bold" } }))
                            .contains("bold_reading")
                    && !appearance::readerPreferences({}, {}).contains("bold_reading"),
            "A book-specific legacy setting or a fresh profile enabled global Bold reading");
    for (const auto density : { 212, 227, 265, 300 }) {
        readingPpi.store(density);
        require(defaultFontPixels() == quarterPointPixels(44),
                "Default text size is not 11 points");
        require(minimumFontPixels() == quarterPointPixels(24)
                        && maximumFontPixels() == quarterPointPixels(192),
                "Engine size limits do not match the 6 to 48 point controls");
    }
    // Every press of plus or minus gives other pixels, up to the end of the
    // range, and the size it shows is the size read back from those pixels.
    for (const int density : { 100, 144, 167, 212, 213, 227, 265, 287, 288, 300, 320, 450, 600 }) {
        readingPpi.store(density);
        for (int size = 24; size <= 192; size += 4)
            require(pixelQuarterPoints(quarterPointPixels(size)) == size,
                    "A whole point size read back as another size");
        for (int size = 24; density >= 144 && size <= 192; size += 2)
            require(pixelQuarterPoints(quarterPointPixels(size)) == size,
                    "A half point size read back as another size");
        for (int size = 24; density >= 288 && size <= 192; ++size)
            require(pixelQuarterPoints(quarterPointPixels(size)) == size,
                    "A quarter point size read back as another size");
        for (const bool fine : { false, true }) {
            // Books can hold any pixel size, also one that no step gives.
            for (int pixels = minimumFontPixels(); pixels <= maximumFontPixels(); ++pixels) {
                const int size = pixelQuarterPoints(pixels);
                for (const int direction : { -1, 1 }) {
                    const int limit = direction > 0 ? maximumFontPixels() : minimumFontPixels();
                    const int next = steppedQuarterPoints(size, direction, fine);
                    const int nextPixels = quarterPointPixels(next);
                    require(pixels == limit || (nextPixels - pixels) * direction > 0,
                            "A size step kept the same pixels or went the wrong way");
                    require(next >= minimumQuarterPoints && next <= maximumQuarterPoints
                                    && pixelQuarterPoints(nextPixels) == next,
                            "The size changed when it was read back");
                }
            }
        }
        // Fine steps skip no size that this screen can show, below 288 ppi.
        if (density <= 288) {
            int size = minimumQuarterPoints, steps = 0;
            for (int next; (next = steppedQuarterPoints(size, 1, true)) != size; size = next)
                ++steps;
            require(size == maximumQuarterPoints
                            && steps == maximumFontPixels() - minimumFontPixels(),
                    "Fine steps left out a pixel size");
        }
    }
    readingPpi.store(300);
    // The normal steps: half a point, and one point from 32 pt.
    require(steppedQuarterPoints(44, 1, false) == 46 && steppedQuarterPoints(44, -1, false) == 42
                    && steppedQuarterPoints(126, 1, false) == 128
                    && steppedQuarterPoints(128, 1, false) == 132
                    && steppedQuarterPoints(130, -1, false) == 126
                    && steppedQuarterPoints(192, 1, false) == 192
                    && steppedQuarterPoints(24, -1, false) == 24,
            "The normal text size steps changed");
    // A saved 8.75 pt returns to the normal sizes on the next press.
    require(steppedQuarterPoints(35, 1, false) == 36 && steppedQuarterPoints(35, -1, false) == 34
                    && steppedQuarterPoints(35, 1, true) == 36
                    && steppedQuarterPoints(36, -1, true) == 35
                    && steppedQuarterPoints(128, 1, true) == 129,
            "A quarter point size steps to the wrong size");
    // The one-time conversion of old line spacing leaves current values alone.
    for (const int spacing : { 80, 90, 99 }) {
        auto current = qt::object({ { "line_spacing", spacing }, { "line_spacing_version", 1 } });
        appearance::migrateLineSpacing(current);
        require(current.value("line_spacing").toInt() == spacing,
                "The line spacing conversion changed a current value");
        current["font_pixels"] = quarterPointPixels(35);
        QJsonObject remembered;
        appearance::rememberTextLayout(remembered, current);
        const auto next = appearance::bookDefaults(remembered);
        require(next.value("line_spacing").toInt() == spacing
                        && next.value("font_pixels").toInt() == quarterPointPixels(35),
                "A new book did not take over the last fine text choices");
    }
    require(!appearance::cleanPreferences(qt::object({ { "fine_typography", "yes" } }))
                            .contains("fine_typography")
                    && appearance::cleanPreferences(qt::object({ { "fine_typography", true } }))
                               .value("fine_typography")
                               .toBool(),
            "Settings cleanup did not check the fine typography choice");
    readingPpi.store(300);
    // Both orientations use the physical short edge, before reserving the strips.
    require(maximumMarginDesign({ 1440, 1920 }) == 360 && maximumMarginDesign({ 1920, 1440 }) == 360
                    && maximumMarginDesign({ 1072, 1448 }) == 267
                    && maximumMarginDesign({ 1264, 1680 }) == 315,
            "The margin limit must round down to a whole button step");
    const auto copied = qt::object({ { appearance::pageMarginsKey,
                                       qt::object({ { "margin_pixels", 330 },
                                                    { "top_margin_pixels", 330 },
                                                    { "bottom_margin_pixels", 330 } }) } });
    const auto wide = appearance::bookDefaults(copied, 360);
    const auto memory = appearance::layoutMemory(wide).value(appearance::pageMarginsKey).toObject();
    const auto narrow = appearance::bookDefaults(copied, 267);
    for (const auto *key : appearance::marginKeys)
        require(wide.value(key).toInt() == 330 && memory.value(key).toInt() == 330
                        && narrow.value(key).toInt() == 267,
                "A copied margin must keep its physical size up to the receiving screen's limit");
    readingPpi.store(212);
    require(maximumMarginDesign({ 758, 1024 }) == 267
                    && appearance::bookDefaults(copied, 267).value("margin_pixels").toInt() == 189,
            "The margin limit must use the reading density");
    readingPpi.store(167);
    const auto rounded = appearance::layoutMemory(appearance::bookDefaults(copied, 267))
                                 .value(appearance::pageMarginsKey)
                                 .toObject();
    for (const auto *key : appearance::marginKeys)
        require(rounded.value(key).toInt() == 267,
                "Rounding on a low-density reader raised the saved margin above its limit");
    readingPpi.store(300);
    require(verticalMarginLimitPixels(421, 46, 150) == 86
                    && verticalMarginLimitPixels(421, 60, 150) == 48
                    && verticalMarginLimitPixels(421, 60, 200) == 0,
            "Vertical margins must leave room for three lines when the page is tall enough");
    auto inherited = appearance::typographyDefaults();
    inherited["columns"] = 2;
    inherited["column_spacing"] = 45;
    inherited["font_face"] = QStringLiteral("NV Literata");
    inherited["font_pixels"] = 60;
    inherited["line_spacing"] = 175;
    inherited["margin_pixels"] = 60;
    inherited["top_margin_pixels"] = 30;
    inherited["bottom_margin_pixels"] = 36;
    inherited["text_alignment"] = QStringLiteral("justify");
    inherited["font_weight"] = 550;
    inherited["weight_steps"] = 2;
    inherited["font_optical_size"] = 12;
    inherited["hyphenation"] = QStringLiteral("on");
    inherited["position"] = QStringLiteral("chapter#last");
    inherited["dark_mode"] = true;
    inherited["header_footer"] = QStringLiteral("alternative_a");
    auto nextBook = appearance::layoutMemory(inherited);
    {
        auto saved = nextBook;
        saved["another_setting"] = true;
        auto margins = saved.value(appearance::pageMarginsKey).toObject();
        margins["extra"] = 7;
        saved[appearance::pageMarginsKey] = margins;
        const auto change = qt::object(
                { { "top_margin_pixels", readingPixels(48) }, { "position", "elsewhere" } });
        const auto merged = appearance::mergeLayoutMemory(saved, appearance::layoutMemory(change));
        margins["top_margin_pixels"] = 48;
        saved[appearance::pageMarginsKey] = margins;
        require(merged == saved, "A partial margin edit lost other preferences or copied position");
        const auto snapshot = appearance::layoutMemory(change);
        require(snapshot
                        == qt::object({ { appearance::pageMarginsKey,
                                          qt::object({ { "top_margin_pixels", 48 } }) } }),
                "A queued margin snapshot included unrelated settings");
    }
    require(nextBook.value(appearance::lastTextLayoutKey).toObject().size() == 10,
            "Last text style included unrelated layout or book state");
    auto initial = appearance::bookDefaults(nextBook);
    for (const auto *key : appearance::typographyKeys) {
        require(initial.value(key) == inherited.value(key),
                "New book lost inherited typography or margins");
    }
    require(!initial.contains("position") && !initial.contains("dark_mode")
                    && !initial.contains("header_footer"),
            "New book inherited unrelated book state");
    QJsonObject blank;
    appearance::applyBookDefaults(blank, initial);
    require(blank.value("font_face") == inherited.value("font_face"),
            "Empty saved state ignored inherited font");
    auto own = qt::object({ { "font_pixels", 40 }, { "position", "chapter#own" } });
    appearance::applyBookDefaults(own, initial);
    require(own.value("font_pixels").toInt() == 40 && own.value("margin_pixels").toInt() == 60
                    && own.value("position").toString() == "chapter#own",
            "Shared margins replaced a book's text style or did not apply");
    auto globalColumns =
            appearance::bookDefaults(qt::object({ { "two_columns_landscape", true },
                                                  { "chapter_starts_spread", true },
                                                  { "column_spacing_percent", 200 },
                                                  { appearance::inheritTextLayoutKey, false } }));
    auto savedColumns = qt::object(
            { { "font_pixels", 40 }, { "columns", 2 }, { "column_spacing_percent", 100 } });
    appearance::applyBookDefaults(savedColumns, globalColumns);
    require(savedColumns.value("columns").toInt() == 1
                    && savedColumns.value("two_columns_landscape").toBool()
                    && savedColumns.value("chapter_starts_spread").toBool()
                    && savedColumns.value("column_spacing_percent").toInt() == 200,
            "Saved book columns overrode the global landscape policy");
    appearance::applyBookDefaults(savedColumns, appearance::bookDefaults({}));
    require(!savedColumns.value("chapter_starts_spread").toBool()
                    && !savedColumns.value("two_columns_landscape").toBool()
                    && savedColumns.value("columns").toInt() == 1
                    && savedColumns.value("column_spacing_percent").toInt() == 150,
            "Disabling global columns retained a book override");
    require(!nextBook.value(appearance::lastTextLayoutKey).toObject().contains("columns")
                    && !nextBook.value(appearance::lastTextLayoutKey)
                                .toObject()
                                .contains("column_spacing"),
            "New-book inheritance retained global display choices");
    nextBook[appearance::inheritTextLayoutKey] = false;
    auto fixed = appearance::bookDefaults(nextBook);
    require(fixed.value("font_pixels").toInt() == defaultFontPixels()
                    && fixed.value("font_face").toString() == defaultFontFace
                    && !fixed.value("two_columns_landscape").toBool()
                    && fixed.value("margin_pixels").toInt() == 60,
            "Disabling text inheritance did not restore new-book defaults");
    nextBook["default_font_face"] = QStringLiteral("NV Ancizar Serif");
    require(appearance::bookDefaults(nextBook).value("font_face").toString() == "NV Ancizar Serif",
            "Disabling inheritance ignored the user's default font");
    nextBook[appearance::inheritTextLayoutKey] = true;
    readingPpi.store(212);
    initial = appearance::bookDefaults(nextBook);
    require(initial.value("font_pixels").toInt() == 42
                    && initial.value("margin_pixels").toInt() == 42
                    && initial.value("top_margin_pixels").toInt() == 21
                    && initial.value("bottom_margin_pixels").toInt() == 25
                    && initial.value("line_spacing").toInt() == 175,
            "Inherited pixel values did not follow the screen density");
    readingPpi.store(300);
    auto disabledChrome = last;
    disabledChrome[appearance::inheritHeaderFooterKey] = false;
    require(appearance::readerPreferences(disabledChrome, {}).value("header_footer").toString()
                            == "alternative_b"
                    && appearance::readerPreferences(
                               disabledChrome, qt::object({ { "header_footer", "alternative_a" } }))
                                    .value("header_footer")
                                    .toString()
                            == "alternative_b"
                    && !appearance::globalPreferences(disabledChrome)
                                .contains(appearance::inheritHeaderFooterKey),
            "Retired header/footer inheritance changed shared layout");
    auto legacyMargins = qt::object({ { appearance::lastTextLayoutKey,
                                        qt::object({ { "reading_ppi", 212 },
                                                     { "margin_pixels", 42 },
                                                     { "top_margin_pixels", 21 },
                                                     { "bottom_margin_pixels", 25 } }) } });
    initial = appearance::bookDefaults(legacyMargins);
    require(initial.value("margin_pixels").toInt() == 59
                    && initial.value("top_margin_pixels").toInt() == 30
                    && initial.value("bottom_margin_pixels").toInt() == 35,
            "Legacy margins did not migrate from the original screen density");
    legacyMargins[appearance::pageMarginsKey] = qt::object({ { "margin_pixels", -5 },
                                                             { "top_margin_pixels", 999 },
                                                             { "bottom_margin_pixels", 12 } });
    initial = appearance::bookDefaults(legacyMargins, 267);
    require(initial.value("margin_pixels").toInt() == 0
                    && initial.value("top_margin_pixels").toInt() == 267
                    && initial.value("bottom_margin_pixels").toInt() == 12,
            "Shared margins did not override legacy values within slider bounds");
    const auto retired =
            qt::object({ { "smooth_images", false }, { "heavier_interface_text", false } });
    require(appearance::globalPreferences(retired).isEmpty()
                    && appearance::readerPreferences(retired, {}).isEmpty(),
            "Retired settings survived global preference loading or saving");
    const auto defaults = appearance::typographyDefaults();
    require(defaults.value("font_face").toString() == defaultFontFace
                    && defaults.value("font_pixels").toInt() == defaultFontPixels()
                    && defaults.value("line_spacing").toInt() == defaultLineSpacing
                    && defaults.value("margin_pixels").toInt() == defaultMarginPixels()
                    && defaults.value("top_margin_pixels").toInt() == defaultVerticalMarginDesign
                    && defaults.value("bottom_margin_pixels").toInt() == defaultVerticalMarginDesign
                    && defaults.value("text_alignment").toString() == "left"
                    && defaults.value("weight_steps").toInt() == 0
                    && defaults.value("font_weight").toInt() == 450
                    && defaults.value("hyphenation").toString() == "off",
            "Typography defaults changed");
    require(!defaults.contains("dark_mode") && !defaults.contains("smooth_images")
                    && !defaults.contains("bold_reading") && !defaults.contains("columns")
                    && !defaults.contains("column_spacing") && defaults.size() == 12,
            "Restoring typography must not change display choices");
    readingPpi.store(212);
    require(appearance::typographyDefaults().value("font_pixels").toInt() == defaultFontPixels(),
            "Default text size did not follow the screen density");
    readingPpi.store(300);
    const auto benchmark = appearance::benchmarkTypography();
    require(benchmark.size() == 15 && benchmark.value("font_face").toString().isEmpty()
                    && benchmark.value("font_pixels").toInt() == defaultFontPixels()
                    && benchmark.value("margin_pixels").toInt() == 60
                    && benchmark.value("top_margin_pixels").toInt() == 60
                    && benchmark.value("line_spacing").toInt() == 144
                    && !benchmark.value("dark_mode").toBool()
                    && benchmark.value("hyphenation").toString() == "off",
            "Benchmark typography changed");
    readingPpi.store(212);
    require(appearance::benchmarkTypography().value("font_pixels").toInt() == defaultFontPixels(),
            "Benchmark profile did not follow screen density");
    {
        // The saved state of the book that is opening.
        const auto saved = qt::object({ { "fingerprint", "abc" },
                                        { "position", "chapter-two" },
                                        { "font_pixels", 44 },
                                        { "line_spacing", 150 },
                                        { "line_spacing_version", 1 },
                                        { "dark_mode", true },
                                        { "bold_reading", true },
                                        { "word_spacing", 120 },
                                        { "widows_orphans", true },
                                        { "imported_native_location", "native" } });
        OpeningJob job;
        job.saved = saved;
        job.nativeLocation = "host-location";

        struct Start
        {
            bool restart;
            QString initial;
        };

        const auto merge = [](OpeningJob &job, bool savedMatches) {
            OpeningState state;
            state.savedMatches = savedMatches;
            mergeSavedState(job, state);
            return Start{ state.restart, state.initial };
        };
        auto start = merge(job, true);
        require(job.saved.value("position").toString() == "chapter-two"
                        && job.saved.value("font_pixels").toInt() == 44
                        && job.saved.value("fingerprint").toString() == "abc"
                        && job.saved.value("dark_mode").toBool()
                        && job.saved.value("imported_native_location").toString() == "native",
                "A matching saved state lost its position, typography or display choices");
        require(!start.restart && start.initial.isEmpty(),
                "A saved position must win over the host position");

        // Another version of the book keeps only what does not depend on its text.
        job.saved = saved;
        start = merge(job, false);
        require(!job.saved.contains("position") && !job.saved.contains("font_pixels")
                        && !job.saved.contains("fingerprint")
                        && !job.saved.contains("imported_native_location"),
                "A saved state of another book version kept its position or typography");
        require(job.saved.value("dark_mode").toBool() && job.saved.value("bold_reading").toBool()
                        && job.saved.value("word_spacing").toInt() == 120
                        && job.saved.value("widows_orphans").toBool(),
                "A saved state of another book version lost its display choices");
        for (const auto *key : appearance::normalizationKeys)
            require(job.saved.value(key).isBool(),
                    "A merged saved state must carry every normalization rule");
        require(!start.restart && start.initial == "host-location",
                "An opening without a saved position must start at the host position");

        // Book defaults come before the pinned appearance, so the pin wins.
        job.saved = saved;
        job.appearanceDefaults = appearance::bookDefaults({});
        job.appearanceDefaults["margin_pixels"] = 70;
        job.pinnedAppearance = qt::object(
                { { "font_pixels", 52 }, { "margin_pixels", 30 }, { "dark_mode", false } });
        start = merge(job, true);
        require(job.saved.value("font_pixels").toInt() == 52
                        && job.saved.value("margin_pixels").toInt() == 30
                        && !job.saved.value("dark_mode").toBool()
                        && job.saved.value("position").toString() == "chapter-two",
                "A pinned appearance must replace saved and default values and keep the position");
        job.pinnedAppearance = {};
        job.saved = saved;
        start = merge(job, true);
        require(job.saved.value("margin_pixels").toInt() == 70
                        && job.saved.value("font_pixels").toInt() == 44,
                "Book defaults must set the margins and keep saved typography");

        // An old line spacing is converted while merging.
        job.appearanceDefaults = {};
        job.saved = qt::object({ { "position", "chapter-two" }, { "line_spacing", 122 } });
        start = merge(job, true);
        require(job.saved.value("line_spacing").toInt() == 150
                        && job.saved.value("line_spacing_version").toInt() == 1,
                "An opening must migrate the old line spacing");

        // A finished book and a host restart both begin at the start.
        job.saved = saved;
        job.saved["finished_position"] = "the-end";
        start = merge(job, true);
        require(start.restart && start.initial.isEmpty()
                        && !job.saved.contains("imported_native_location")
                        && job.saved.value("position").toString() == "chapter-two",
                "A finished book must restart, drop the imported location and keep its position");
        job.saved = qt::object({ { "imported_native_location", "native" } });
        job.restartAtStart = true;
        start = merge(job, false);
        require(start.restart && start.initial.isEmpty()
                        && !job.saved.contains("imported_native_location"),
                "A host restart must ignore the host position");
        // A reload keeps the reader's place in a finished book.
        job.saved = saved;
        job.saved["finished_position"] = "the-end";
        job.keepPosition = true;
        start = merge(job, true);
        require(!start.restart && job.saved.value("position").toString() == "chapter-two",
                "A reload must not restart a finished book");
        job.restartAtStart = false;
        job.keepPosition = false;
    }
    {
        // Slightly larger text was 115%, but only at the standard platform
        // size. Off, a missing key and a larger platform size leave the size
        // to the platform. An explicit size wins over the old option.
        const auto key = appearance::interfaceTextSizeKey;
        const auto legacy = [](bool value) {
            return appearance::cleanPreferences(qt::object({ { "slightly_larger_text", value } }));
        };
        require(legacy(true).value("slightly_larger_text").toBool(),
                "Loading settings dropped Slightly larger text before the platform size was known");
        auto on = legacy(true);
        require(appearance::migrateSlightlyLargerText(on, 1) && on.value(key).toInt() == 115
                        && !on.contains("slightly_larger_text")
                        && appearance::interfaceTextSize(on) == 115,
                "Slightly larger text did not become 115% interface text");
        require(!appearance::migrateSlightlyLargerText(on, 1),
                "Migrated settings were migrated again");
        auto largePrint = legacy(true);
        require(appearance::migrateSlightlyLargerText(largePrint, 1.25) && !largePrint.contains(key)
                        && !largePrint.contains("slightly_larger_text"),
                "Slightly larger text under a larger platform size chose a size");
        auto off = legacy(false);
        require(appearance::migrateSlightlyLargerText(off, 1) && !off.contains(key)
                        && !off.contains("slightly_larger_text")
                        && appearance::interfaceTextSize(off) == 0
                        && appearance::interfaceTextSize(appearance::cleanPreferences({})) == 0,
                "Slightly larger text off or missing chose an interface text size");
        auto chosen = appearance::cleanPreferences(
                qt::object({ { "slightly_larger_text", true }, { key, 120 } }));
        require(appearance::migrateSlightlyLargerText(chosen, 1) && chosen.value(key).toInt() == 120
                        && !chosen.contains("slightly_larger_text"),
                "Slightly larger text replaced a chosen interface text size");
        for (const auto &value : { QJsonValue(95), QJsonValue(130), QJsonValue(112),
                                   QJsonValue(110.5), QJsonValue("110"), QJsonValue(true) })
            require(!appearance::cleanPreferences(qt::object({ { key, value } })).contains(key),
                    "An invalid interface text size was kept");
        for (int size = 100; size <= 125; size += 5)
            require(appearance::interfaceTextSize(qt::object({ { key, size } })) == size,
                    "A valid interface text size was not read");

        // The platform's size is the default; a chosen size overrides it.
        ui::setLargeText(1);
        ui::setInterfaceTextSize(0);
        require(ui::textScale() == 1 && ui::interfaceTextSize() == 0,
                "The standard platform size did not give 100% interface text");
        ui::setLargeText(1.3);
        require(ui::textScale() == 1.25, "Large Print did not give 125% interface text");
        ui::setLargeText(1.5);
        require(ui::platformTextScale() == 1.25 && ui::textScale() == 1.25
                        && ui::iconPx(100) == ui::px(110),
                "A platform request above 125% was not capped at 125%");
        ui::setInterfaceTextSize(110);
        require(ui::textScale() == 1.1 && ui::interfaceTextSize() == 110,
                "A chosen interface text size did not override the platform's");
        ui::setInterfaceTextSize(0);
        require(ui::textScale() == 1.25, "Clearing the chosen size kept it");
        ui::setInterfaceTextSize(150);
        require(ui::textScale() == 1.25 && ui::interfaceTextSize() == 0,
                "An interface text size above 125% was applied");
        ui::setLargeText(1);
        ui::setInterfaceTextSize(0);
    }
    std::puts("PASS: appearance keys, copy, comparison and typography defaults");
    return 0;
}
