#include "settings_draft.h"
#include "header_footer_style.h"
#include "engine/font_defaults.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "assets/font_catalog.h"
#include "model/page_turn_animation.h"
#include "reading/appearance_settings.h"
#include "reading/reader_session.h"
#include "settings/features.h"
#include "settings/preferences.h"
#include "settings/text_presets.h"

namespace kobalt::reader {
namespace {
bool interfaceFontFits(const QVector<ReadingFont> &catalog, const QString &family)
{
    if (family.isEmpty())
        return true;
    for (const auto &font : catalog)
        if (font.family == family)
            return fitsInterfaceFont(font);
    return true;
}

} // namespace

void SettingsDraft::loadTheme(const QJsonObject &preferences, const ReaderSession &session)
{
    loadTheme(preferences, session.fontFaces(), session.fontCatalog());
}

void SettingsDraft::loadTheme(const QJsonObject &preferences, const QStringList &available,
                              const QVector<ReadingFont> &catalog)
{
    customTheme = customInterfaceStyle(preferences);
    fonts = ThemingPage::Fonts::load(preferences, available);
    for (auto *face : { &customTheme.mainFace, &fonts.monoFace, &fonts.stripFace })
        if (!available.contains(*face) || !interfaceFontFits(catalog, *face))
            face->clear();
    const auto savedTheme = savedThemeId(preferences);
    theme = savedTheme == "custom" ? customTheme : themePreset(savedTheme);
    if (!available.contains(theme.mainFace))
        theme.mainFace.clear();
}

void SettingsDraft::load(SettingsPanel &panel, const QJsonObject &preferences,
                         const ReaderSession &session, const ReaderDisplay &display, bool hideBook)
{
    load(panel, preferences, session.state(), session.fontFaces(), session.fontCatalog(), display,
         hideBook);
}

void SettingsDraft::load(SettingsPanel &panel, const QJsonObject &preferences,
                         const QJsonObject &state, const QStringList &available,
                         const QVector<ReadingFont> &catalog, const ReaderDisplay &display,
                         bool hideBook)
{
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
    loadTheme(preferences, available, catalog);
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
    readingTimeoutMinutes = readingTimeout::minutes(preferences);
    refreshStrength =
            pageTurnRefreshStrength(preferences.value(pageTurnRefreshStrengthKey).toString());
}

void SettingsDraft::restoreDefaults(SettingsPanel &panel, bool canTurnOffWifi)
{
    restoringDefaults = true;
    // The last confirmation decides the book's text. A later book reset
    // can still override the text without undoing appearance or margins.
    restoringBook = false;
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
    readingTimeoutMinutes = readingTimeout::defaultMinutes;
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
    if (display.setReadingTimeout)
        next[readingTimeout::preferenceKey] = readingTimeoutMinutes;
    if (display.canUseStrongPageTurnRefresh())
        next[pageTurnRefreshStrengthKey] = pageTurnRefreshStrengthValue(refreshStrength);
    if (restoringPresets)
        textpresets::store(next, textpresets::restoreExamples(textpresets::load(next)));
    if (restoringDefaults) {
        const auto chrome = selectHeaderFooter({}, display.phoneLayout, panel.brand());
        next[headerfooter::presetKey] = headerfooter::presetValue(chrome.preset);
        next[headerfooter::textKey] = headerfooter::textSettings(chrome.layout);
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
    settings["keep_footnotes_together"] = preferences.value("keep_footnotes_together").toBool();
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
    if (restoringDefaults) {
        const auto defaults = kobalt::appearance::typographyDefaults();
        for (auto it = defaults.begin(); it != defaults.end(); ++it)
            settings[it.key()] = it.value();
    }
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
    return appearance::Patch(settings);
}

QStringList fallbackFontDefaults(const QStringList &families)
{
    return { QString(defaultFontFace),
             families.contains(publisherSansFontFace) ? QString(publisherSansFontFace)
                                                      : QString("IBM Plex Sans"),
             QString(monospaceFontFace) };
}

void SettingsDraft::chooseFont(SettingsPanel &panel, const QString &key,
                               QVector<ReadingFont> catalog, const QStringList &available,
                               const QStringList &nativeFamilies, const QString &bookFace,
                               bool sideloadedFirst,
                               std::function<void(const QString &, bool)> changed)
{
    const bool isDefault = key == "default_font_face";
    const bool isUi = key == "ui_font_face", isMono = key == "ui_mono_font_face",
               isHeaderFooter = key == "header_footer_font_face",
               isDictionary = key == "dictionary_font_face";
    int index = -1;
    for (int family = 0; family < int(appearance::fallbackFontKeys.size()); ++family)
        if (key == appearance::fallbackFontKeys[family])
            index = family;
    if (!isDefault && !isUi && !isMono && !isHeaderFooter && !isDictionary && index < 0)
        return;
    const QStringList titles{ strings::get("settings.serif_font"),
                              strings::get("settings.sans_font"),
                              strings::get("settings.mono_font") };
    const auto selected = isDefault ? defaultFace
            : isUi                  ? theme.mainFace
            : isMono                ? fonts.monoFace
            : isHeaderFooter        ? fonts.stripFace
            : isDictionary          ? fonts.dictionaryFace
                                    : fallbackFaces.value(key).toString();

    for (int row = catalog.size() - 1; row >= 0; --row)
        if (catalog[row].origin == FontOrigin::BuiltIn
            && !nativeFamilies.contains(catalog[row].family, Qt::CaseInsensitive))
            catalog.removeAt(row);
    // Keep oversized sideloaded fonts in the list so the sheet can explain
    // why they are unavailable for the interface.
    const bool interfaceChoice = isUi || isMono || isHeaderFooter;
    if (interfaceChoice)
        for (int row = catalog.size() - 1; row >= 0; --row)
            if (!fitsInterfaceFont(catalog[row]) && catalog[row].origin != FontOrigin::Sideloaded)
                catalog.removeAt(row);
    catalog = orderedReadingFonts(std::move(catalog), { selected });
    catalog.prepend({ QString(), {}, FontOrigin::Recommended, {}, {} });
    panel.showFontChoices(
            isDefault                ? strings::get("reader.default_font")
                    : isUi           ? strings::get("settings.ui_font")
                    : isMono         ? strings::get("settings.ui_mono_font")
                    : isHeaderFooter ? strings::get("settings.header_footer_font")
                    : isDictionary   ? strings::get("settings.dictionary_font")
                                     : titles[index],
            catalog, selected,
            isDefault
                    ? strings::get("reader.publisher_fonts")
                    : strings::get("settings.font_default_value")
                              .arg(fontDisplayName(
                                      isUi                     ? QString("IBM Plex Sans")
                                              : isMono         ? QString("IBM Plex Mono")
                                              : isHeaderFooter ? ui::defaultHeaderFooterFontFamily()
                                              : isDictionary
                                              ? bookFace
                                              : fallbackFontDefaults(available)[index])),
            interfaceChoice,
            [this, key, selected, isDefault, isUi, isMono, isHeaderFooter, isDictionary,
             changed](const QString &family) {
                if (isDefault)
                    defaultFace = family;
                else if (isUi)
                    theme.mainFace = family;
                else if (isMono)
                    fonts.monoFace = family;
                else if (isHeaderFooter)
                    fonts.stripFace = family;
                else if (isDictionary)
                    fonts.dictionaryFace = family;
                else
                    fallbackFaces[key] = family;
                changed(family, family != selected);
            },
            sideloadedFirst);
}
} // namespace kobalt::reader
