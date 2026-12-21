#include "settings_draft.h"
#include "assets/font_catalog.h"
#include "model/page_turn_animation.h"
#include "reading/appearance_settings.h"
#include "reading/header_footer.h"
#include "reading/reader_session.h"
#include "settings/features.h"
#include "settings/preferences.h"
#include "settings/text_presets.h"

namespace kobalt::reader {
namespace {
bool interfaceFontFits(const ReaderSession &session, const QString &family)
{
    if (family.isEmpty())
        return true;
    for (const auto &font : session.fontCatalog())
        if (font.family == family)
            return fitsInterfaceFont(font);
    return true;
}

} // namespace

void SettingsDraft::loadTheme(const QJsonObject &preferences, const ReaderSession &session)
{
    customTheme = customInterfaceStyle(preferences);
    const auto available = session.fontFaces();
    fonts = ThemingPage::Fonts::load(preferences, available);
    for (auto *face : { &customTheme.mainFace, &fonts.monoFace, &fonts.stripFace })
        if (!available.contains(*face) || !interfaceFontFits(session, *face))
            face->clear();
    const auto savedTheme = savedThemeId(preferences);
    theme = savedTheme == "custom" ? customTheme : themePreset(savedTheme);
    if (!available.contains(theme.mainFace))
        theme.mainFace.clear();
}

void SettingsDraft::load(SettingsPanel &panel, const QJsonObject &preferences,
                         const ReaderSession &session, const ReaderDisplay &display, bool hideBook)
{
    const auto state = session.state();
    const auto available = session.fontFaces();
    restoringDefaults = false;
    restoringPresets = false;
    restoringBook = false;
    for (const auto *key : appearance::fallbackFontKeys) {
        const auto family = preferences.value(key).toString();
        fallbackFaces[key] = available.contains(family) ? family : QString();
    }
    defaultFace = preferences.value("default_font_face").toString(defaultFontFace);
    if (!defaultFace.isEmpty() && !available.contains(defaultFace))
        defaultFace = defaultFontFace;
    loadTheme(preferences, session);
    panel.selectTheme(savedThemeId(preferences), theme);
    panel.nitpicksPage.load(preferences);
    hideTabLabelsOption.set(preferences.value("hide_tab_labels").toBool(false));
    textSizePercent = appearance::interfaceTextSize(preferences);
    softerDividersOption.set(preferences.value(appearance::softerDividersKey).toBool());
    auto systemDraft = panel.systemPage.draft();
    systemDraft.loadPreferences(preferences, panel.powerSupport());
    systemDraft.hideBookOnSleep = hideBook;
    zenModeOption.set(preferences.value("zen_mode").toBool(false));
    panel.systemPage.setDraft(systemDraft);
    panel.refreshDebugTab();
    darkOption.set(state.value("dark_mode").toBool(false));
    menuGesture = pageNavigation::menuGesture(preferences);
    limits = swipeLimits::read(preferences);
    panel.featurePreferences = preferences;
    panel.updateFeatureOptions();
    inpageFootnotesOption.set(state.value("inpage_footnotes").toBool(false));
    hideNonlinearOption.set(state.value("hide_nonlinear_fragments").toBool(false));
    panel.stylingPage.setDraft(StylingPage::Draft::load(state, preferences));
    landscapeColumns = preferences.value("two_columns_landscape").toBool(false);
    chapterSpread = preferences.value("chapter_starts_spread").toBool(false);
    columnSpacing = preferences.value("column_spacing_percent").toInt(defaultColumnSpacingPercent);
    animationOption.set(display.softwarePageAnimations
                                ? pageTurn::selected(preferences) == pageTurn::Style::Sweep
                                : preferences.value("page_animations").toBool(false));
    bionicOption.set(state.value("bold_reading").toString("off") == "bold");
    panel.controlsPage.setDraft(ControlsPage::Draft::load(preferences));
    screenRefreshMode = kobalt::screenRefresh(preferences.value("screen_refresh").toString());
    refreshStrength =
            pageTurnRefreshStrength(preferences.value(pageTurnRefreshStrengthKey).toString());
}

void SettingsDraft::restoreDefaults(SettingsPanel &panel, bool canTurnOffWifi)
{
    restoringDefaults = true;
    inpageFootnotesOption.set(false);
    customTheme = {};
    theme = {};
    fonts = {};
    panel.selectTheme(QStringLiteral("classic"), theme);
    panel.nitpicksPage.restoreDefaults();
    limits = {};
    hideTabLabelsOption.set(false);
    textSizePercent = 0;
    softerDividersOption.set(false);
    zenModeOption.set(false);
    panel.systemPage.restoreDefaults(canTurnOffWifi);
    for (const auto *key : appearance::fallbackFontKeys)
        fallbackFaces[key] = QString();
    darkOption.set(false);
    animationOption.set(false);
    bionicOption.set(false);
    panel.stylingPage.restoreDefaults();
    screenRefreshMode = kobalt::ScreenRefresh::Smart;
    refreshStrength = kobalt::PageTurnRefreshStrength::Standard;
}

void SettingsDraft::detach(SettingsPanel &panel)
{
    detached = panel.detachForRebuild();
    for (auto *check : { &hideTabLabelsOption, &softerDividersOption, &hideNonlinearOption,
                         &inpageFootnotesOption })
        check->unbind();
}

void SettingsDraft::attach(SettingsPanel &panel) const
{
    panel.controlsPage.setDraft(detached.controls);
    panel.stylingPage.setDraft(detached.styling);
    panel.systemPage.setDraft(detached.system);
    panel.nitpicksPage.setDraft(detached.nitpicks);
}

QJsonObject SettingsDraft::preferencesForSave(const SettingsPanel &panel,
                                              const QJsonObject &preferences,
                                              const ReaderDisplay &display,
                                              const QJsonObject &rotation) const
{
    auto next = preferences;
    next["default_font_face"] = defaultFace;
    next["ui_font_face"] = customTheme.mainFace;
    fonts.applyToPreferences(next);
    const auto system = panel.systemPage.draft();
    system.applyToPreferences(next, panel.powerSupport());
    if (display.setSystemGrayscale) {
        next[appearance::systemGrayscaleKey] = system.grayscale;
        if (system.grayscale && system.grayscaleConfirmed)
            next[appearance::systemGrayscaleConfirmedKey] = true;
    }
    next["ui_palette"] = customTheme.palette;
    next["ui_icon_color"] = ui::iconColorId(customTheme.iconColor);
    next["ui_icon_style"] = ui::iconStyleId(customTheme.icons);
    next.remove("ui_colorful_icons");
    next["ui_theme"] = panel.selectedTheme;
    next.remove("playful_theme");
    panel.nitpicksPage.draft().applyToPreferences(next);
    if (menuGesture != pageNavigation::MenuGesture::Tap
        || preferences.contains(pageNavigation::menuGestureKey))
        next[pageNavigation::menuGestureKey] = pageNavigation::value(menuGesture);
    swipeLimits::write(next, limits);
    next["hide_tab_labels"] = hideTabLabelsOption.checked();
    // A chosen size is kept, also when it equals the platform's size, so it
    // stays when the platform's size changes. Restore defaults clears it.
    if (textSizePercent)
        next[appearance::interfaceTextSizeKey] = textSizePercent;
    else
        next.remove(appearance::interfaceTextSizeKey);
    next[appearance::softerDividersKey] = softerDividersOption.checked();
    next["zen_mode"] = zenModeOption.checked();
    for (const auto *key : appearance::fallbackFontKeys)
        next[key] = fallbackFaces.value(key).toString();
    next["bold_reading"] = bionicOption.checked() ? QStringLiteral("bold") : QStringLiteral("off");
    next["dark_mode"] = darkOption.checked();
    for (const auto *key : features::keys)
        next[key] = panel.featurePreferences.value(key).toBool(false);
    next["hide_nonlinear_fragments"] = hideNonlinearOption.checked();
    next["inpage_footnotes"] = inpageFootnotesOption.checked();
    panel.stylingPage.draft().applyToPreferences(next);
    next.remove("columns");
    next["two_columns_landscape"] = landscapeColumns;
    next["chapter_starts_spread"] = chapterSpread;
    next["column_spacing_percent"] = columnSpacing;
    if (display.softwarePageAnimations)
        next[pageTurn::preferenceKey] = pageTurn::value(
                animationOption.checked() ? pageTurn::Style::Sweep : pageTurn::Style::Off);
    else
        next["page_animations"] = animationOption.checked();
    panel.controlsPage.draft().applyToPreferences(next);
    if (display.canScheduleScreenRefresh())
        next["screen_refresh"] = kobalt::screenRefreshValue(screenRefreshMode);
    if (display.canUseStrongPageTurnRefresh())
        next[pageTurnRefreshStrengthKey] = pageTurnRefreshStrengthValue(refreshStrength);
    if (restoringPresets)
        textpresets::store(next, textpresets::restoreExamples(textpresets::load(next)));
    if (restoringDefaults) {
        const auto preset =
                display.phoneLayout ? headerfooter::Preset::Phone : headerfooter::Preset::Default;
        next[headerfooter::presetKey] = headerfooter::presetValue(preset);
        next[headerfooter::textKey] =
                headerfooter::textSettings(headerfooter::presetLayout(preset));
    }
    for (auto it = rotation.begin(); it != rotation.end(); ++it)
        next[it.key()] = it.value();
    return appearance::cleanPreferences(next);
}

appearance::Patch SettingsDraft::bookPatch(const QJsonObject &preferences,
                                           const SettingsPanel *panel) const
{
    QJsonObject settings;
    settings["default_font_face"] = defaultFace.isEmpty() ? QString(defaultFontFace) : defaultFace;
    for (const auto *key : appearance::fallbackFontKeys)
        settings[key] = preferences.value(key).toString();
    settings["dark_mode"] = darkOption.checked();
    settings["hide_nonlinear_fragments"] = hideNonlinearOption.checked();
    settings["inpage_footnotes"] = inpageFootnotesOption.checked();
    (panel ? panel->stylingPage.draft() : detached.styling).applyToBook(settings, preferences);
    settings["columns"] = 1;
    settings["two_columns_landscape"] = preferences.value("two_columns_landscape");
    settings["chapter_starts_spread"] = preferences.value("chapter_starts_spread");
    settings["column_spacing_percent"] = columnSpacing;
    settings["bold_reading"] =
            bionicOption.checked() ? QStringLiteral("bold") : QStringLiteral("off");
    if (restoringBook) {
        // The text a new book starts with now: Text for new books and the
        // default font decide it. Margins and Styling are global. Same as
        // last book is usually this book, so it restores Book default.
        auto source = preferences;
        if (textpresets::newBookChoice(source) == "last")
            source[textpresets::newBookKey] = QStringLiteral("book");
        const auto defaults = kobalt::appearance::bookDefaults(source);
        for (const auto *key : kobalt::appearance::typographyKeys)
            if (defaults.contains(key))
                settings[key] = defaults.value(key);
    }
    if (restoringDefaults) {
        const auto defaults = kobalt::appearance::typographyDefaults();
        for (auto it = defaults.begin(); it != defaults.end(); ++it)
            settings[it.key()] = it.value();
    }
    return appearance::Patch(settings);
}
} // namespace kobalt::reader
