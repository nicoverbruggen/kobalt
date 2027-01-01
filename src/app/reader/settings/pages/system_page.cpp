#include "system_page.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/settings_rows.h"
#include "settings/features.h"
#include "settings/preferences.h"
#include "settings/rendering_preference.h"
#include "settings/web_search.h"
#include "support/strings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/word_icons.h"
#include <QVBoxLayout>
#include <utility>

namespace kobalt::reader {
using settingsRows::section;
using settingsRows::settingsOption;
using ui::listAction;

void SystemPage::Draft::loadPreferences(const QJsonObject &preferences, PowerSupport power)
{
    webSearchProvider = QLatin1String(
            websearch::provider(preferences.value(websearch::preference).toString()).id);
    rendering = renderingMode::value(renderingMode::fromPreferences(preferences));
    pagination = renderingMode::paginationValues().at(int(renderingMode::pagination(preferences)));
    saveWords = preferences.value("save_looked_up_words").toBool(true);
    debug = features::debugMode(preferences);
    // Outside debug mode, show Hybrid but keep a previously saved Faster
    // until the user chooses a renderer or restores defaults.
    preserveHiddenFast = !debug
            && preferences.value(renderingMode::preferenceKey).toString() == QLatin1String("fast");
    grayscale = preferences.value(appearance::systemGrayscaleKey).toBool();
    grayscaleConfirmed = preferences.value(appearance::systemGrayscaleConfirmedKey).toBool();
    if (power.wifiPowerSaver)
        wifiPowerSaver = preferences.value(appearance::wifiPowerSaverKey)
                                 .toBool(appearance::wifiPowerSaverDefault);
    if (power.readerStandby)
        disableStandby = preferences.value(appearance::disableReaderStandbyKey).toBool(false);
}

void SystemPage::Draft::applyToPreferences(QJsonObject &next, PowerSupport power) const
{
    next[websearch::preference] = webSearchProvider;
    next[renderingMode::preferenceKey] = preserveHiddenFast ? QStringLiteral("fast") : rendering;
    next[renderingMode::paginationKey] = pagination;
    next["save_looked_up_words"] = saveWords;
    next[features::debugModeKey] = debug;
    if (power.wifiPowerSaver)
        next[appearance::wifiPowerSaverKey] = wifiPowerSaver;
    if (power.readerStandby)
        next[appearance::disableReaderStandbyKey] = disableStandby;
}

void SystemPage::setDraft(Draft value)
{
    initial = value;
    if (grayscaleOption)
        grayscaleOption->setChecked(value.grayscale);
    if (showKobaltLibraryOption)
        showKobaltLibraryOption->setChecked(value.showKobaltLibrary);
    showPowerDraft();
    if (!debugModeOption)
        return;
    hideBookOnSleepOption->setChecked(value.hideBookOnSleep);
    automaticOpeningOption->setChecked(value.automaticOpening);
    saveWordsOption->setChecked(value.saveWords);
    debugModeOption->setChecked(value.debug);
}

SystemPage::Draft SystemPage::draft() const
{
    auto value = initial;
    if (grayscaleOption)
        value.grayscale = grayscaleOption->isChecked();
    if (wifiPowerSaverOption)
        value.wifiPowerSaver = wifiPowerSaverOption->isChecked();
    if (disableStandbyOption)
        value.disableStandby = disableStandbyOption->isChecked();
    if (!debugModeOption)
        return value;
    value.debug = debugModeOption->isChecked();
    value.hideBookOnSleep = hideBookOnSleepOption->isChecked();
    value.automaticOpening = automaticOpeningOption->isChecked();
    value.saveWords = saveWordsOption->isChecked();
    return value;
}

void SystemPage::restoreDefaults(bool wifiSupported)
{
    auto value = draft();
    if (wifiSupported)
        value.wifiPowerSaver = appearance::wifiPowerSaverDefault;
    value.saveWords = true;
    value.grayscale = false;
    value.pagination = QStringLiteral("default");
    value.rendering = renderingMode::value(renderingMode::Mode::Hybrid);
    value.preserveHiddenFast = false;
    setDraft(value);
}

bool SystemPage::debugMode() const
{
    return debugModeOption ? debugModeOption->isChecked() : initial.debug;
}

void SystemPage::setAutomaticOpening(bool on)
{
    initial.automaticOpening = on;
    if (automaticOpeningOption)
        automaticOpeningOption->setChecked(on);
}

void SystemPage::enableAutomaticOpening(bool enabled)
{
    if (automaticOpeningOption)
        automaticOpeningOption->setEnabled(enabled);
}

void SystemPage::setShowKobaltLibrary(bool on)
{
    initial.showKobaltLibrary = on;
    if (showKobaltLibraryOption)
        showKobaltLibraryOption->setChecked(on);
}

void SystemPage::confirmGrayscale()
{
    initial.grayscaleConfirmed = true;
    grayscaleOption->setChecked(true);
}

void SystemPage::focusGrayscale()
{
    grayscaleOption->setFocus();
}

void SystemPage::confirmDisableStandby()
{
    disableStandbyOption->setChecked(true);
}

void SystemPage::focusAutomaticOpening()
{
    automaticOpeningOption->setFocus();
}

void SystemPage::enableLibraryOption(bool enabled)
{
    if (showKobaltLibraryOption)
        showKobaltLibraryOption->setEnabled(enabled);
}

void SystemPage::focusStandby()
{
    disableStandbyOption->setFocus();
}

void SystemPage::showPowerManagement(bool visible)
{
    if (wifiPowerSaverOption)
        wifiPowerSaverOption->setVisible(visible);
}

void SystemPage::showFeatures(const QStringList &labels, const QStringList &hidden, bool words)
{
    if (!disabledFeaturesButton)
        return;
    // Search indexes the description, never the current selection in the caption.
    disabledFeaturesButton->setAccessibleDescription(labels.join(", "));
    disabledFeaturesButton->setCaption(
            hidden.isEmpty() ? strings::get("settings.hidden_features_none") : hidden.join(", "));
    saveWordsOption->setVisible(words);
}

void SystemPage::showDictionaryOptions(bool hasStore, bool browserAvailable)
{
    // Words are kept in the profile database; the JSON diagnostic backend has none.
    saveWordsOption->setVisible(hasStore);
    if (!browserAvailable) {
        webSearchProviderButton->setEnabled(false);
        webSearchProviderButton->setDescription(strings::get("link_panel.browser_unavailable"));
    }
}

void SystemPage::bindChoices(SettingsPanel &panel, const std::function<void()> &changed)
{
    actions.debugChanged = [this, changed](bool on) {
        if (on && initial.preserveHiddenFast) {
            initial.preserveHiddenFast = false;
            initial.rendering = renderingMode::value(renderingMode::Mode::Fast);
            changed();
        }
        if (!on && initial.rendering == QLatin1String("fast")) {
            initial.rendering = renderingMode::value(renderingMode::Mode::Hybrid);
            changed();
        }
    };
    actions.webSearchProvider = [this, &panel, changed] {
        panel.showWebSearchProviders(initial.webSearchProvider, [this, changed](const QString &id) {
            initial.webSearchProvider = id;
            changed();
        });
    };
    actions.pagination = [this, &panel] {
        panel.showPagination(initial.pagination, [this](const QString &mode) {
            initial.pagination = mode;
            paginationButton->setCaption(SettingsPanel::paginationLabel(mode).toUpper());
        });
    };
    actions.rendering = [this, &panel, changed] {
        panel.showRenderingModes(initial.rendering, [this, changed](const QString &mode) {
            initial.preserveHiddenFast = false;
            initial.rendering = mode;
            changed();
        });
    };
}

QString SystemPage::renderingModeLabel(const QString &mode)
{
    return strings::get(mode == "accurate"       ? "settings.rendering_accurate"
                                : mode == "fast" ? "settings.rendering_fast"
                                                 : "settings.rendering_hybrid");
}

void SystemPage::showChoices()
{
    webSearchProviderButton->setCaption(
            strings::get(websearch::provider(initial.webSearchProvider).label).toUpper());
    renderingButton->setCaption(renderingModeLabel(initial.rendering).toUpper());
}

bool SystemPage::sleepScreenEnabled() const
{
    return sleepScreenButton->isEnabled();
}

void SystemPage::showSleep(const QString &timeout, const QString &design)
{
    sessionTimeoutButton->setCaption(timeout.toUpper());
    if (sleepScreenEnabled())
        sleepScreenButton->setCaption(design);
}

void SystemPage::build(QWidget *systemPage, const SettingsPanelInputs &inputs, const Router &router)
{
    systemPage->setObjectName("settingsSystemOptions");
    auto *systemRows = new QVBoxLayout(systemPage);
    systemRows->setContentsMargins(0, 0, 0, 0);
    systemRows->setSpacing(0);
    if (inputs.showNativeReaderOptions || inputs.systemGrayscale)
        section(systemPage, systemRows, "settingsSystemIntegrationHeading",
                strings::get("settings.section_system_integration"));
    automaticOpeningOption =
            settingsOption(systemPage, "settingsAutomaticBookOpening",
                           strings::get(inputs.brand == ReaderBrand::PocketBook
                                                ? "pocketbook.default_reader"
                                                : "settings.automatic_book_opening"),
                           inputs.brand == ReaderBrand::PocketBook
                                   ? strings::get("pocketbook.default_reader_description")
                                   : inputs.automaticBookOpeningSupported
                                   ? strings::get("settings.automatic_book_opening_description")
                                   : strings::get("settings.unsupported_description"));
    automaticOpeningOption->setEnabled(inputs.automaticBookOpeningSupported);
    automaticOpeningOption->setVisible(inputs.showNativeReaderOptions);
    automaticOpeningOption->setLeadingIcon(ui::ControlIcon::Dictionary);
    systemRows->addWidget(automaticOpeningOption);
    if (inputs.automaticBookOpeningSupported) {
        // Turning automatic opening off sends every later book to Kobo's
        // reader, so ask first.
        QObject::connect(automaticOpeningOption, &QCheckBox::clicked, systemPage,
                         [this, choose = router.automaticOpening](bool checked) {
                             // An unanswered confirmation must never turn the choice off.
                             if (!checked)
                                 automaticOpeningOption->setChecked(true);
                             choose(checked);
                         });
    }
    if (inputs.showKobaltLibrarySupported && inputs.showNativeReaderOptions) {
        showKobaltLibraryOption =
                settingsOption(systemPage, "settingsShowKobaltLibrary",
                               strings::get("settings.show_kobalt_library"),
                               strings::get(inputs.brand == ReaderBrand::PocketBook
                                                    ? "pocketbook.show_kobalt_library_description"
                                                    : "settings.show_kobalt_library_description"));
        showKobaltLibraryOption->setLeadingIcon(ui::ControlIcon::Grid);
        showKobaltLibraryOption->setChecked(initial.showKobaltLibrary);
        systemRows->addWidget(showKobaltLibraryOption);
        QObject::connect(showKobaltLibraryOption, &QCheckBox::clicked, systemPage,
                         router.libraryVisibility);
    }
    if (inputs.systemGrayscale) {
        grayscaleOption = settingsOption(systemPage, "settingsSystemGrayscale",
                                         strings::get("settings.system_grayscale"),
                                         strings::get("settings.system_grayscale_description"));
        grayscaleOption->setLeadingIcon(ui::ControlIcon::Image);
        systemRows->addWidget(grayscaleOption);
        QObject::connect(grayscaleOption, &QCheckBox::clicked, systemPage,
                         [this, confirm = router.confirmGrayscale](bool checked) {
                             if (checked && !initial.grayscaleConfirmed) {
                                 grayscaleOption->setChecked(false);
                                 confirm();
                             }
                         });
    }
    section(systemPage, systemRows, "settingsSystemVisibilityHeading",
            strings::get("settings.section_feature_visibility"));
    disabledFeaturesButton =
            listAction(systemPage, systemRows, "settingsDisabledFeatures",
                       strings::get("settings.hidden_features"), router.hiddenFeatures);
    section(systemPage, systemRows, "settingsSystemInterfaceHeading",
            strings::get("settings.section_user_interface"));
    auto *themingButton = listAction(systemPage, systemRows, "settingsTheming",
                                     strings::get("settings.theming"), router.theming);
    themingButton->setDescription(strings::get("settings.theming_description"),
                                  ui::CaptionButton::DescriptionStyle::Compact);
    auto *nitpicks = listAction(systemPage, systemRows, "settingsNitpicks",
                                strings::get("settings.section_nitpicks"), router.nitpicks);
    nitpicks->setDescription(strings::get("settings.nitpicks_description"),
                             ui::CaptionButton::DescriptionStyle::Compact);
    nitpicks->setIconVisible(true);
    ui::buttonIcon(nitpicks, ui::ControlIcon::Advanced);
    section(systemPage, systemRows, "settingsSystemSleepHeading",
            strings::get("settings.section_sleep"));
    sleepScreenButton = listAction(systemPage, nullptr, "settingsSleepScreen",
                                   strings::get("settings.sleep_screen"), [this] {
                                       if (actions.sleepScreen)
                                           actions.sleepScreen();
                                   });
    sleepScreenButton->setEnabled(inputs.sleepScreenSupported);
    if (!inputs.sleepScreenSupported)
        sleepScreenButton->setCaption(strings::get("settings.unsupported_caption"));
    sleepScreenButton->setVisible(inputs.brand != ReaderBrand::PocketBook);
    systemRows->addWidget(sleepScreenButton);
    sessionTimeoutButton = listAction(systemPage, nullptr, "settingsSessionTimeout",
                                      strings::get("settings.session_timeout"), [this] {
                                          if (actions.sessionTimeout)
                                              actions.sessionTimeout();
                                      });
    systemRows->addWidget(sessionTimeoutButton);
    hideBookOnSleepOption =
            settingsOption(systemPage, "settingsHideBookOnSleepScreen",
                           strings::get("settings.hide_book_on_sleep_screen"),
                           strings::get("settings.hide_book_on_sleep_screen_description"));
    hideBookOnSleepOption->setEnabled(inputs.sleepScreenSupported && !inputs.library);
    hideBookOnSleepOption->setLeadingIcon(ui::ControlIcon::EyeClosed);
    hideBookOnSleepOption->setVisible(inputs.brand != ReaderBrand::PocketBook);
    systemRows->addWidget(hideBookOnSleepOption);
    auto *power =
            listAction(systemPage, systemRows, "settingsPowerSavings",
                       strings::get("settings.section_power_savings"), router.powerSavings, true);
    power->setDescription(strings::get("settings.power_savings_description"),
                          ui::CaptionButton::DescriptionStyle::Compact);
    power->setIconVisible(true);
    ui::buttonIcon(power, ui::ControlIcon::Lightning);
    section(systemPage, systemRows, "settingsSystemDictionaryHeading",
            strings::get("settings.section_dictionary_ui"));
    webSearchProviderButton = listAction(
            systemPage, systemRows, "settingsWebSearchProvider",
            strings::get("settings.web_search_provider"),
            [this] {
                if (actions.webSearchProvider)
                    actions.webSearchProvider();
            },
            true);
    webSearchProviderButton->setDescription(
            strings::get("settings.web_search_provider_description"));
    saveWordsOption =
            settingsOption(systemPage, "settingsSaveWords", strings::get("settings.save_words"),
                           strings::get("settings.save_words_description"));
    saveWordsOption->setLeadingIcon(ui::wordIcons::MyWords);
    systemRows->addWidget(saveWordsOption);
    section(systemPage, systemRows, "settingsSystemDeveloperHeading",
            strings::get("settings.section_developer"));
    renderingButton = listAction(systemPage, systemRows, "settingsRendering",
                                 strings::get("settings.rendering"), [this] {
                                     if (actions.rendering)
                                         actions.rendering();
                                 });
    if (inputs.askBooxRefresh) {
        auto *refresh =
                listAction(systemPage, systemRows, "settingsSystemBooxRefresh",
                           strings::get("settings.boox_refresh"), inputs.askBooxRefresh, true);
        refresh->setDescription(strings::get("settings.boox_refresh_description"));
        refresh->setIconVisible(true);
        ui::buttonIcon(refresh, ui::ControlIcon::Refresh);
        refresh->setCaption(strings::get("settings.asks_first"));
    }
    debugModeOption =
            settingsOption(systemPage, "settingsDebugMode", strings::get("settings.debug_mode"),
                           strings::get(inputs.library ? "library.debug_mode_description"
                                                       : "settings.debug_mode_description"));
    debugModeOption->setLeadingIcon(ui::ControlIcon::Debug);
    systemRows->addWidget(debugModeOption);
    QObject::connect(debugModeOption, &QCheckBox::toggled, systemPage,
                     [this, showDebug = router.showDebug](bool on) {
                         showDebug();
                         if (actions.debugChanged)
                             actions.debugChanged(on);
                     });
    for (const auto &[button, icon] :
         { std::pair{ disabledFeaturesButton, ui::ControlIcon::Hidden },
           std::pair{ sleepScreenButton, ui::ControlIcon::MoonStars },
           std::pair{ sessionTimeoutButton, ui::ControlIcon::ClockCountdown },
           std::pair{ themingButton, ui::ControlIcon::Palette },
           std::pair{ webSearchProviderButton, ui::ControlIcon::Globe },
           std::pair{ renderingButton, ui::ControlIcon::Cpu } }) {
        button->setIconVisible(true);
        ui::buttonIcon(button, icon);
    }
    systemRows->addStretch(1);
}

void SystemPage::showPowerDraft()
{
    if (wifiPowerSaverOption)
        wifiPowerSaverOption->setChecked(initial.wifiPowerSaver);
    if (disableStandbyOption)
        disableStandbyOption->setChecked(initial.disableStandby);
    if (paginationButton)
        paginationButton->setCaption(SettingsPanel::paginationLabel(initial.pagination).toUpper());
}

void SystemPage::buildPower(QWidget *page, const SettingsPanelInputs &inputs,
                            const std::function<void()> &openBattery,
                            const std::function<void()> &confirmStandby)
{
    page->setObjectName("settingsPowerOptions");
    auto *rows = new QVBoxLayout(page);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    if (openBattery) {
        section(page, rows, "settingsPowerBatteryHeading", strings::get("settings.power_battery"));
        auto *battery = listAction(page, rows, "settingsBatteryInformation",
                                   strings::get("settings.battery_information"), openBattery);
        battery->setDescription(strings::get("settings.battery_information_description"),
                                ui::CaptionButton::DescriptionStyle::Compact);
        battery->setIconVisible(true);
        ui::buttonIcon(battery, ui::ControlIcon::Battery);
    }
    if (openBattery || inputs.readerStandbySupported)
        section(page, rows, "settingsPowerOptimizationsHeading",
                strings::get("settings.power_optimizations"));
    if (inputs.wifiPowerSaverSupported) {
        wifiPowerSaverOption = settingsOption(
                page, "settingsWifiPowerSaver", strings::get("settings.wifi_power_saver"),
                strings::get("settings.wifi_power_saver_description"));
        wifiPowerSaverOption->setLeadingIcon(ui::ControlIcon::WifiHigh);
        rows->addWidget(wifiPowerSaverOption);
    }
    paginationButton = listAction(page, rows, "settingsPagination",
                                  strings::get("settings.pagination"), [this] {
                                      if (actions.pagination)
                                          actions.pagination();
                                  });
    paginationButton->setIconVisible(true);
    ui::buttonIcon(paginationButton, ui::ControlIcon::Cpu);
    if (inputs.readerStandbySupported) {
        section(page, rows, "settingsPowerStandbyHeading", strings::get("settings.power_standby"));
        disableStandbyOption =
                settingsOption(page, "settingsDisableReaderStandby",
                               strings::get("settings.disable_reader_standby"),
                               strings::get("settings.disable_reader_standby_description"));
        disableStandbyOption->setLeadingIcon(ui::ControlIcon::Coffee);
        rows->addWidget(disableStandbyOption);
        QObject::connect(disableStandbyOption, &QCheckBox::clicked, page,
                         [this, confirm = confirmStandby](bool checked) {
                             if (!checked)
                                 return;
                             // An unanswered confirmation must never enable the preference.
                             disableStandbyOption->setChecked(false);
                             confirm();
                         });
    }
    rows->addStretch(1);
    showPowerDraft();
}

} // namespace kobalt::reader
