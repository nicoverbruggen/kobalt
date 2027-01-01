#pragma once
#include "settings/preferences.h"
#include "support/strings.h"
#include "ui/controls/icons.h"
#include <QJsonObject>
#include <array>
#include <cstddef>

namespace kobalt::reader {

enum class PreferenceCheck : std::size_t {
    TapHeaderFooter,
    DisableWarmthSwipes,
    ImmediatelySaveHighlight,
    IgnoreInactiveReadingTime,
    NeverAskToFinish,
    FineTypography,
    KeepFootnotesTogether,
    Count
};

enum class PreferenceCheckRestore {
    Keep,
    ResetToDefault,
};

// Plain Settings checkboxes backed directly by a boolean preference key.
// Capability checks (such as warmth support) and confirmed actions stay
// explicit at the panel and reader call sites.
struct PreferenceCheckSpec
{
    PreferenceCheck id;
    const char *key;
    bool defaultValue;
    PreferenceCheckRestore restore;
    const char *objectName;
    const char *labelKey;
    const char *descriptionKey;
    ui::ControlIcon icon;
};

inline constexpr std::size_t preferenceCheckCount =
        static_cast<std::size_t>(PreferenceCheck::Count);

inline constexpr std::array<PreferenceCheckSpec, preferenceCheckCount> preferenceCheckSpecs{ {
        { PreferenceCheck::TapHeaderFooter, appearance::tapHeaderFooterKey, false,
          PreferenceCheckRestore::ResetToDefault, "settingsTapHeaderFooter",
          strings::key("settings.tap_header_footer"),
          strings::key("settings.tap_header_footer_description"), ui::ControlIcon::TextTSlash },
        { PreferenceCheck::DisableWarmthSwipes, appearance::disableWarmthSwipesKey, false,
          PreferenceCheckRestore::Keep, "settingsDisableWarmthSwipes",
          strings::key("settings.disable_warmth_swipes"),
          strings::key("settings.disable_warmth_swipes_description"), ui::ControlIcon::Light },
        { PreferenceCheck::ImmediatelySaveHighlight, appearance::immediatelySaveHighlightKey, false,
          PreferenceCheckRestore::Keep, "settingsImmediatelySaveHighlight",
          strings::key("settings.immediately_save_highlight"),
          strings::key("settings.immediately_save_highlight_description"),
          ui::ControlIcon::Annotate },
        { PreferenceCheck::IgnoreInactiveReadingTime, "ignore_inactive_reading_time", true,
          PreferenceCheckRestore::ResetToDefault, "settingsIgnoreInactiveReadingTime",
          strings::key("settings.ignore_inactive_reading_time"),
          strings::key("settings.ignore_inactive_reading_time_description"),
          ui::ControlIcon::Clock },
        { PreferenceCheck::NeverAskToFinish, "never_ask_to_finish", false,
          PreferenceCheckRestore::ResetToDefault, "settingsNeverAskToFinish",
          strings::key("settings.never_ask_to_finish"),
          strings::key("settings.never_ask_to_finish_description"), ui::ControlIcon::Flag },
        { PreferenceCheck::FineTypography, appearance::fineTypographyKey, false,
          PreferenceCheckRestore::ResetToDefault, "settingsFineTypography",
          strings::key("settings.fine_typography"),
          strings::key("settings.fine_typography_description"), ui::ControlIcon::Typography },
        { PreferenceCheck::KeepFootnotesTogether, "keep_footnotes_together", false,
          PreferenceCheckRestore::ResetToDefault, "settingsKeepFootnotesTogether",
          strings::key("settings.keep_footnotes_together"),
          strings::key("settings.keep_footnotes_together_description"), ui::ControlIcon::Link },
} };

constexpr bool preferenceCheckSpecsOrdered()
{
    for (std::size_t index = 0; index < preferenceCheckCount; ++index)
        if (static_cast<std::size_t>(preferenceCheckSpecs[index].id) != index)
            return false;
    return true;
}

static_assert(preferenceCheckSpecsOrdered(), "PreferenceCheck specs must match enum order");

inline constexpr const PreferenceCheckSpec &preferenceCheckSpec(PreferenceCheck id)
{
    return preferenceCheckSpecs[static_cast<std::size_t>(id)];
}

inline bool preferenceCheckValue(const QJsonObject &preferences, PreferenceCheck id)
{
    const auto &spec = preferenceCheckSpec(id);
    return preferences.value(spec.key).toBool(spec.defaultValue);
}

} // namespace kobalt::reader
