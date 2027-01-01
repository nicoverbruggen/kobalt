#include "nitpicks_page.h"
#include "reading/remaining_time.h"
#include "settings/header_footer_layout.h"
#include "settings/preferences.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/settings_rows.h"
#include "support/page_labels.h"
#include "support/strings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include <QVBoxLayout>
#include <utility>

namespace kobalt::reader {
using settingsRows::section;
using settingsRows::settingsOption;
using ui::listAction;

void NitpicksPage::bind(const Actions &reader, SettingsPanel &panel)
{
    actions.reader = reader;
    actions.secondaryNumbers = [this, &panel] {
        panel.showSecondaryNumbers(values.secondaryNumbers, [this](const QString &style) {
            values.secondaryNumbers = style;
            showFormats();
        });
    };
    actions.percentageFormat = [this, &panel] {
        panel.showPercentageFormats(values.percentageFormat, [this](const QString &format) {
            values.percentageFormat = format;
            showFormats();
        });
    };
    actions.menuReadingTime = [this, &panel] {
        panel.showMenuReadingTime(values.menuReadingTime, [this](const QString &mode) {
            values.menuReadingTime = mode;
            showFormats();
        });
    };
    actions.timeRemainingFormat = [this, &panel] {
        panel.showTimeRemainingFormats(values.timeRemainingFormat, [this](const QString &format) {
            values.timeRemainingFormat = format;
            showFormats();
        });
    };
}

void NitpicksPage::load(const QJsonObject &preferences)
{
    Draft value;
    value.publisherPages = preferences.value("publisher_page_numbers").toBool();
    value.sideloadedFirst = preferences.value("sideloaded_fonts_first").toBool();
    value.hideOpeningCover = !preferences.value("show_opening_cover").toBool(true);
    value.menuReadingTime = preferences.value(appearance::menuReadingTimeKey).toString("session");
    value.timeRemainingFormat =
            remainingTime::approximate(preferences) ? "approximate" : "detailed";
    value.secondaryNumbers =
            preferences.value(secondaryNumberKey).toString(secondaryNumberStyles().first());
    value.percentageFormat = headerfooter::decimalPercentages(preferences) ? "decimal" : "whole";
    for (const auto &spec : preferenceCheckSpecs)
        value.checks[static_cast<std::size_t>(spec.id)] =
                preferenceCheckValue(preferences, spec.id);
    setDraft(value);
}

void NitpicksPage::setDraft(Draft value)
{
    values = value;
    if (!sideloadedFontsFirstOption)
        return;
    publisherPageOption->setChecked(value.publisherPages);
    sideloadedFontsFirstOption->setChecked(value.sideloadedFirst);
    openingCoverOption->setChecked(value.hideOpeningCover);
    for (std::size_t index = 0; index < preferenceCheckCount; ++index)
        preferenceChecks[index]->setChecked(value.checks[index]);
    // A prepared page can be built before any book's settings have been loaded.
    if (!value.timeRemainingFormat.isEmpty())
        showFormats();
}

NitpicksPage::Draft NitpicksPage::draft() const
{
    if (!sideloadedFontsFirstOption)
        return values;
    auto value = values;
    value.publisherPages = publisherPageOption->isChecked();
    value.sideloadedFirst = sideloadedFontsFirstOption->isChecked();
    value.hideOpeningCover = openingCoverOption->isChecked();
    for (std::size_t index = 0; index < preferenceCheckCount; ++index)
        value.checks[index] = preferenceChecks[index]->isChecked();
    return value;
}

bool NitpicksPage::sideloadedFirst() const
{
    return sideloadedFontsFirstOption ? sideloadedFontsFirstOption->isChecked()
                                      : values.sideloadedFirst;
}

void NitpicksPage::Draft::applyToPreferences(QJsonObject &next) const
{
    next["publisher_page_numbers"] = publisherPages;
    next["sideloaded_fonts_first"] = sideloadedFirst;
    next["show_opening_cover"] = !hideOpeningCover;
    next[appearance::menuReadingTimeKey] = menuReadingTime;
    next[remainingTime::preferenceKey] = timeRemainingFormat;
    next[secondaryNumberKey] = secondaryNumbers;
    next[headerfooter::percentageFormatKey] = percentageFormat;
    for (const auto &spec : preferenceCheckSpecs)
        next[spec.key] = checks[static_cast<std::size_t>(spec.id)];
}

void NitpicksPage::restoreDefaults()
{
    auto value = draft();
    value.publisherPages = false;
    value.sideloadedFirst = false;
    value.menuReadingTime = "session";
    value.timeRemainingFormat = "detailed";
    value.percentageFormat = "whole";
    for (const auto &spec : preferenceCheckSpecs)
        if (spec.restore == PreferenceCheckRestore::ResetToDefault)
            value.checks[static_cast<std::size_t>(spec.id)] = spec.defaultValue;
    setDraft(value);
}

void NitpicksPage::showGesture(const QString &label, bool limitsActive)
{
    if (menuGestureButton)
        menuGestureButton->setCaption(label.toUpper());
    if (swipeLimitsButton)
        swipeLimitsButton->setCaption(
                strings::get(limitsActive ? "common.on" : "common.off").toUpper());
}

void NitpicksPage::showFormats()
{
    menuReadingTimeButton->setCaption(
            SettingsPanel::menuReadingTimeLabel(values.menuReadingTime).toUpper());
    secondaryNumbersButton->setCaption(
            SettingsPanel::secondaryNumberLabel(values.secondaryNumbers).toUpper());
    percentageFormatButton->setCaption(
            SettingsPanel::percentageFormatLabel(values.percentageFormat).toUpper());
    timeRemainingFormatButton->setCaption(
            SettingsPanel::timeRemainingFormatLabel(values.timeRemainingFormat).toUpper());
}

void NitpicksPage::showRefreshStrength(bool visible, bool strong)
{
    refreshStrengthButton->setVisible(visible);
    refreshStrengthButton->setCaption(strings::get(strong ? "settings.refresh_strength_strong"
                                                          : "settings.refresh_strength_standard")
                                              .toUpper());
}

ui::DescribedOption *NitpicksPage::addPreferenceCheck(QWidget *page, QBoxLayout *rows,
                                                      PreferenceCheck id,
                                                      const QString &descriptionOverride)
{
    const auto &spec = preferenceCheckSpec(id);
    auto *option = settingsOption(page, spec.objectName, strings::get(spec.labelKey),
                                  descriptionOverride.isEmpty() ? strings::get(spec.descriptionKey)
                                                                : descriptionOverride);
    option->setLeadingIcon(spec.icon);
    rows->addWidget(option);
    preferenceChecks[static_cast<std::size_t>(id)] = option;
    return option;
}

void NitpicksPage::build(QWidget *page, bool lightSupported, bool warmthSupported,
                         bool strengthSupported)
{
    page->setObjectName("settingsNitpicksOptions");
    auto *rows = new QVBoxLayout(page);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    section(page, rows, "settingsNitpicksControlsHeading", strings::get("settings.controls"));
    menuGestureButton = listAction(page, rows, "settingsMenuGesture",
                                   strings::get("settings.menu_gesture"), [this] {
                                       if (actions.reader.menuGesture)
                                           actions.reader.menuGesture();
                                   });
    menuGestureButton->setIconVisible(true);
    ui::buttonIcon(menuGestureButton, ui::ControlIcon::Swipe);
    addPreferenceCheck(page, rows, PreferenceCheck::TapHeaderFooter);
    if (lightSupported) {
        swipeLimitsButton = listAction(page, rows, "settingsSwipeLimits",
                                       strings::get("settings.swipe_limits"), [this] {
                                           if (actions.reader.swipeLimits)
                                               actions.reader.swipeLimits();
                                       });
        swipeLimitsButton->setIconVisible(true);
        ui::buttonIcon(swipeLimitsButton, ui::ControlIcon::Light);
    }
    auto *disableWarmthSwipes = addPreferenceCheck(
            page, rows, PreferenceCheck::DisableWarmthSwipes,
            warmthSupported ? QString() : strings::get("settings.unsupported_description"));
    disableWarmthSwipes->setEnabled(warmthSupported);
    addPreferenceCheck(page, rows, PreferenceCheck::ImmediatelySaveHighlight);
    if (strengthSupported) {
        refreshStrengthButton =
                listAction(page, rows, "settingsPageTurnRefreshStrength",
                           strings::get("settings.page_turn_refresh_strength"), [this] {
                               if (actions.reader.refreshStrength)
                                   actions.reader.refreshStrength();
                           });
        refreshStrengthButton->setIconVisible(true);
        ui::buttonIcon(refreshStrengthButton, ui::ControlIcon::Refresh);
    }
    section(page, rows, "settingsNitpicksProgressHeading",
            strings::get("settings.nitpicks_progress"));
    addPreferenceCheck(page, rows, PreferenceCheck::IgnoreInactiveReadingTime);
    auto *neverAsk = addPreferenceCheck(page, rows, PreferenceCheck::NeverAskToFinish);
    auto finishStyle = neverAsk->presentation();
    finishStyle.wrapLabel = true;
    neverAsk->setPresentation(finishStyle);
    menuReadingTimeButton = listAction(page, rows, "settingsMenuReadingTime",
                                       strings::get("settings.menu_reading_time"), [this] {
                                           if (actions.menuReadingTime)
                                               actions.menuReadingTime();
                                       });
    timeRemainingFormatButton = listAction(page, nullptr, "settingsTimeRemainingFormat",
                                           strings::get("settings.time_remaining_format"), [this] {
                                               if (actions.timeRemainingFormat)
                                                   actions.timeRemainingFormat();
                                           });
    rows->addWidget(timeRemainingFormatButton);
    percentageFormatButton = listAction(page, nullptr, "settingsPercentageFormat",
                                        strings::get("settings.percentage_format"), [this] {
                                            if (actions.percentageFormat)
                                                actions.percentageFormat();
                                        });
    rows->addWidget(percentageFormatButton);
    section(page, rows, "settingsNitpicksPageNumbersHeading",
            strings::get("settings.nitpicks_page_numbers"));
    secondaryNumbersButton = listAction(page, nullptr, "settingsSecondaryNumbers",
                                        strings::get("settings.secondary_numbers"), [this] {
                                            if (actions.secondaryNumbers)
                                                actions.secondaryNumbers();
                                        });
    rows->addWidget(secondaryNumbersButton);
    publisherPageOption = settingsOption(
            page, "settingsPublisherPageNumbers", strings::get("settings.publisher_page_numbers"),
            strings::get("settings.publisher_page_numbers_description"));
    auto publisherPageStyle = publisherPageOption->presentation();
    publisherPageStyle.wrapLabel = true;
    publisherPageOption->setPresentation(publisherPageStyle);
    publisherPageOption->setLeadingIcon(ui::ControlIcon::Books);
    rows->addWidget(publisherPageOption);
    section(page, rows, "settingsNitpicksStartupHeading",
            strings::get("settings.nitpicks_startup"));
    openingCoverOption =
            settingsOption(page, "settingsHideOpeningCover", strings::get("settings.opening_cover"),
                           strings::get("settings.opening_cover_description"));
    auto openingCoverStyle = openingCoverOption->presentation();
    openingCoverStyle.wrapLabel = true;
    openingCoverOption->setPresentation(openingCoverStyle);
    openingCoverOption->setLeadingIcon(ui::ControlIcon::Image);
    rows->addWidget(openingCoverOption);
    section(page, rows, "settingsNitpicksTypographyHeading",
            strings::get("settings.nitpicks_typography"));
    sideloadedFontsFirstOption = settingsOption(
            page, "settingsSideloadedFontsFirst", strings::get("settings.sideloaded_fonts_first"),
            strings::get("settings.sideloaded_fonts_first_description"));
    sideloadedFontsFirstOption->setLeadingIcon(ui::ControlIcon::Typography);
    // Keep Typography together when the group fits on one page.
    sideloadedFontsFirstOption->setProperty("keepWithNext", true);
    rows->addWidget(sideloadedFontsFirstOption);
    auto *fineTypography = addPreferenceCheck(page, rows, PreferenceCheck::FineTypography);
    auto fineTypographyStyle = fineTypography->presentation();
    fineTypographyStyle.wrapLabel = true;
    fineTypography->setPresentation(fineTypographyStyle);
    fineTypography->setProperty("keepWithNext", true);
    addPreferenceCheck(page, rows, PreferenceCheck::KeepFootnotesTogether);
    for (const auto &[button, icon] :
         { std::pair{ menuReadingTimeButton, ui::ControlIcon::Clock },
           std::pair{ timeRemainingFormatButton, ui::ControlIcon::Clock },
           std::pair{ percentageFormatButton, ui::ControlIcon::Percent },
           std::pair{ secondaryNumbersButton, ui::ControlIcon::ChapterTree } }) {
        button->setIconVisible(true);
        ui::buttonIcon(button, icon);
    }
    rows->addStretch(1);
    setDraft(values);
}

} // namespace kobalt::reader
