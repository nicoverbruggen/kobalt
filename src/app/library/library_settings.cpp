#include "library_settings.h"
#include "library_sync.h"
#include "library_sleep.h"
#include "app/reader/settings/dialogs/control_choice.h"
#include "library_view.h"
#include "model/appearance.h"
#include "app/reader/settings/choice_labels.h"
#include "settings/features.h"
#include "settings/preferences.h"
#include "app/about/acknowledgments.h"
#include "app/reader/settings/dialogs/text_size_dialog.h"
#include "app/reader/settings/dialogs/swipe_limits_dialog.h"
#include "app/reader/settings/dialogs/tap_zones_dialog.h"
#include "app/reader/settings/sleep_gallery.h"
#include "engine/interface_fonts.h"
#include "reading/appearance_settings.h"
#include "settings/session_timeout.h"
#include "settings/text_presets.h"
#include "support/strings.h"
#include "support/percentage_text.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/dialogs/choice_sheet.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "ui/style/metrics.h"
#include "ui/controls/icons.h"
#include <utility>

namespace kobalt::library {
using namespace reader;

LibrarySettings::LibrarySettings(LibraryView &library, ReaderHostServices services,
                                 const EngineFontInputs &inputs, const QString &accountPath)
    : ui::Panel(&library),
      host(std::move(services)),
      preferences(library.readerPreferences()),
      accountPath(accountPath)
{
    setObjectName("librarySettings");
    hide();
    SettingsPanelInputs options;
    options.library = true;
    if (host.diagnostics.applyBooxRefresh) {
        options.askBooxRefresh = [this] {
            if (saving || activeModal())
                return;
            auto *dialog =
                    new ui::ChoiceModal(this,
                                        { strings::get("library.boox_refresh_confirm"),
                                          strings::get("settings.boox_refresh_title"),
                                          {},
                                          "booxRefreshPrompt" },
                                        { strings::get("common.cancel"), "booxRefreshCancel" },
                                        { strings::get("common.apply"), "booxRefreshConfirm" });
            dialog->setObjectName("booxRefresh");
            dialog->setDimmed(true);
            dialog->setGeometry(rect());
            dialog->dismissed = [dialog] {
                dialog->hide();
                dialog->deleteLater();
            };
            connect(dialog->secondaryButton(), &QPushButton::clicked, this, dialog->dismissed);
            connect(dialog->primaryButton(), &QPushButton::clicked, this, [this, dialog] {
                dialog->dismissed();
                apply(host.diagnostics.applyBooxRefresh);
            });
            dialog->show();
            dialog->raise();
            dialog->primaryButton()->setFocus();
        };
    }
    if (host.display.presentation) {
        const auto presentation = host.display.presentation(this);
        options.sleepScreenSupported = presentation && presentation->supportsSleepScreen();
    }
    options.window = this;
    options.providerIds = library.providerIds;
    options.keyboard = host.integrations.keyboard;
    options.checkForUpdate = library.checkForUpdate;
    options.updateChannel = library.updatePreference;
    options.brand = host.hardware.brand;
    options.colorDisplay = host.display.colorDisplay && host.display.colorDisplay();
    options.colorSchemes = host.display.colorSchemes;
    if (host.display.animationSupport)
        options.animationSupport = host.display.animationSupport();
    options.systemGrayscale = bool(host.display.setSystemGrayscale);
    options.screenRefreshSupported = host.display.canScheduleScreenRefresh();
    options.readingTimeoutSupported = bool(host.display.setReadingTimeout);
    options.strongPageTurnRefreshSupported = host.display.canUseStrongPageTurnRefresh();
    if (host.diagnostics.batteryReport)
        options.bindBattery = [this](BatteryView &view) { view.bind(host.diagnostics); };
    options.readerStandbySupported = host.lifecycle.readerStandbySupported;
    options.wifiPowerSaverSupported = bool(host.hardware.turnOffWifi);
    options.showNativeReaderOptions = host.integrations.showNativeReaderOptions;
    options.automaticBookOpeningSupported =
            host.integrations.automaticBookOpening && host.integrations.setAutomaticBookOpening;
    options.showKobaltLibrarySupported =
            host.integrations.showKobaltLibrary && host.integrations.setShowKobaltLibrary;
    options.lightSupported = host.hardware.lightAvailable && host.hardware.lightAvailable();
    if (options.lightSupported && host.hardware.light) {
        auto light = host.hardware.light(this);
        options.screenBrightness = light && light->hasSystemBrightness();
        options.warmthSupported = warmth = light && light->hasWarmth();
    }
    buttons = host.hardware.pageButtons && host.hardware.pageButtons();
    options.downloadableDictionaries = host.integrations.downloadableDictionaries
            && host.integrations.dictionary
            && !(host.display.devicePreview && host.display.devicePreview());
    panel = new SettingsPanel(this, options);
    fonts = discoverInterfaceFonts(inputs);
    for (const auto &font : fonts)
        families.append(font.family);
    auto migrated = preferences;
    appearance::migrateSlightlyLargerText(migrated, ui::platformTextScale());
    draft.load(*panel, migrated, migrated, families, fonts, host.display, false);
    if (options.automaticBookOpeningSupported)
        panel->systemPage.setAutomaticOpening(host.integrations.automaticBookOpening());
    if (options.showKobaltLibrarySupported)
        panel->systemPage.setShowKobaltLibrary(host.integrations.showKobaltLibrary());
    bind(options);
    // The justification sample uses a fixed passage and needs no open book.
    panel->stylingRequested = [this, inputs](StylingPage::Feature feature) {
        if (feature == StylingPage::Feature::Justification)
            stylingSamples.showJustification(*panel, inputs, draft.darkOption.checked());
    };
    panel->stylingHidden = [this] { stylingSamples.cancel(); };
    original = draft.preferencesForSave(*panel, preferences, host.display, {});
}

LibrarySettings::~LibrarySettings()
{
    // Detach the bindings before the draft goes away.
    sync.reset();
    sleepSettings.reset();
    delete panel;
}

void LibrarySettings::open()
{
    previewIconColor();
    fit();
    panel->show();
    show();
    raise();
    panel->closeButton->setFocus();
    fit();
}

void LibrarySettings::previewIconColor()
{
    const bool color = host.display.colorDisplay && host.display.colorDisplay();
    setProperty("kobalt_icon_color",
                int(displayIconColor(draft.theme.iconColor, color, host.hardware.brand,
                                     host.display.colorSchemes ? draft.theme.palette : QString())));
}

// Limit the preview to Settings. The shelf receives the saved palette after a successful write.
void LibrarySettings::previewTheme()
{
    const bool dark = draft.darkOption.checked();
    const auto paletteId = host.display.colorSchemes ? draft.theme.palette : QString();
    setProperty("kobalt_palette", paletteId);
    setProperty("kobalt_icon_style", int(draft.theme.icons));
    previewIconColor();
    setProperty(ui::softerDividersProperty, draft.softerDividersOption.checked());
    applyLibraryPalette(this, dark);
    stylingSamples.cancel();
    panel->invalidateStylingSamples();
}

void LibrarySettings::fit()
{
    panel->setGeometry(rect());
    panel->fitContent(size());
}

void LibrarySettings::resizeEvent(QResizeEvent *)
{
    fit();
    if (sleepSettings)
        sleepSettings->resize();
    if (credits)
        credits->setGeometry(rect());
    if (auto *modal = activeModal())
        modal->setGeometry(rect());
}

ui::ModalOverlay *LibrarySettings::activeModal() const
{
    // Qt keeps the last raised child at the end of the list.
    const auto layers = children();
    for (int i = layers.size() - 1; i >= 0; --i)
        if (auto *modal = dynamic_cast<ui::ModalOverlay *>(layers.at(i)))
            if (modal->isVisible())
                return modal;
    return nullptr;
}

void LibrarySettings::prepareForSleep()
{
    if (sync)
        sync->prepareForSleep();
}

void LibrarySettings::dismiss()
{
    if (saving)
        return;
    if (auto *modal = activeModal()) {
        if (modal->dismissed)
            modal->dismissed();
    } else if (sleepSettings && sleepSettings->dismiss()) {
        return;
    } else if (credits && credits->isVisible())
        credits->goBack();
    else
        panel->goBack();
}

void LibrarySettings::pageButton(int direction)
{
    if (auto *modal = activeModal())
        ui::turnVisiblePageControl(modal, direction);
    else if (sleepSettings && sleepSettings->visible())
        sleepSettings->turn(direction);
    else
        ui::turnVisiblePageControl(credits && credits->isVisible() ? static_cast<QWidget *>(credits)
                                                                   : panel,
                                   direction);
}

void LibrarySettings::finishForOpen(std::function<void(bool)> ready)
{
    if (auto previous = std::exchange(pendingOpen, std::move(ready)))
        previous(false);
    apply();
}

void LibrarySettings::apply(std::function<void()> afterSave)
{
    if (saving)
        return;
    auto next = draft.preferencesForSave(*panel, preferences, host.display, {});
    if (draft.restoringDefaults
        || next.value(appearance::interfaceTextSizeKey)
                != original.value(appearance::interfaceTextSizeKey))
        next.remove("slightly_larger_text");
    if (next == original) {
        auto ready = std::move(pendingOpen);
        closed();
        if (afterSave)
            afterSave();
        if (ready)
            ready(true);
        return;
    }
    saving = true;
    panel->setEnabled(false);
    const bool grayscaleChanged = host.display.setSystemGrayscale
            && next.value(appearance::systemGrayscaleKey)
                    != original.value(appearance::systemGrayscaleKey);
    const QPointer<LibrarySettings> guard(this);
    save(original, next, [guard, grayscaleChanged, afterSave](bool ok) {
        if (!guard)
            return;
        guard->saving = false;
        auto ready = std::move(guard->pendingOpen);
        if (ok) {
            if (grayscaleChanged)
                guard->host.display.setSystemGrayscale(guard->panel->systemPage.draft().grayscale);
            if (guard)
                guard->closed();
            if (afterSave)
                afterSave();
        } else {
            guard->panel->setEnabled(true);
            guard->saveFailed(afterSave);
        }
        if (ready)
            ready(ok);
    });
}

void LibrarySettings::saveFailed(std::function<void()> afterSave)
{
    auto *dialog = new ui::ChoiceModal(
            this,
            { strings::get("reader.settings_write_error_description"),
              strings::get("reader.settings_write_error"),
              {} },
            { strings::get("reader.discard_changes"), "librarySettingsDiscard" },
            { strings::get("closing.retry"), "librarySettingsRetry" });
    dialog->setDimmed(true);
    dialog->setGeometry(rect());
    dialog->dismissed = [dialog] {
        dialog->hide();
        dialog->deleteLater();
    };
    connect(dialog->secondaryButton(), &QPushButton::clicked, this, closed);
    connect(dialog->primaryButton(), &QPushButton::clicked, this, [this, dialog, afterSave] {
        dialog->dismissed();
        apply(afterSave);
    });
    dialog->show();
    dialog->raise();
    dialog->primaryButton()->setFocus();
}

void LibrarySettings::bind(SettingsPanelInputs &options)
{
    panel->onPageChanged(this, [this] { fit(); });
    panel->refitRequested = [this] { fit(); };
    connect(panel->closeButton, &QPushButton::clicked, this, [this] { apply(); });
    options.acknowledgmentsRequested = [this] {
        if (!credits) {
            credits = new Acknowledgments(this);
            credits->finished = [this] { credits->hide(); };
        }
        credits->setGeometry(rect());
        credits->open();
    };
    options.bindDisplay = [this](DisplayPage &page) {
        DisplayPage::Actions actions;
        actions.darkChanged = [this](bool) { previewTheme(); };
        actions.textSizeRequested = [this] { openTextSize(); };
        actions.readingTimeoutRequested = [this] {
            panel->showReadingTimeout(draft.readingTimeoutMinutes, [this](int minutes) {
                draft.readingTimeoutMinutes = minutes;
                panel->displayPage.setReadingTimeout(minutes);
            });
        };
        actions.columnsRequested = [this] {
            panel->showColumns(draft.landscapeColumns, draft.chapterSpread, draft.columnSpacing,
                               [this](bool landscape, bool chapters, int spacing) {
                                   draft.landscapeColumns = landscape;
                                   draft.chapterSpread = chapters;
                                   draft.columnSpacing = spacing;
                                   showPage(SettingsPage::Display);
                               });
        };
        actions.refreshRequested = [this] { refreshMode(false); };
        page.bind(this,
                  { draft.darkOption, draft.animationOption, draft.zenModeOption,
                    draft.bionicOption },
                  std::move(actions));
    };
    options.bindDictionaries = [this](DictionariesPage &page) {
        dictionaries.attach(page, dictionaryManager(), {}, host.integrations.syncNetwork,
                            host.integrations.dictionaryWifiFallback);
    };
    options.bindControls = [this](ControlsPage &page) {
        page.requested = [this](ControlsPage::Row row) { openControl(row); };
        page.updateButtonControls(heldButtonControls(host.hardware), preferences);
    };
    const auto changed = [this](int) {
        for (auto section : { SettingsPage::Styling, SettingsPage::Normalization })
            if (panel->pageIsBuilt(section))
                showPage(section);
    };
    options.bindStyling = [this, changed](StylingPage &page) {
        page.changed = changed;
        page.bindContent(draft.hideNonlinearOption, draft.inpageFootnotesOption);
        page.requested = [this](StylingPage::Feature feature) {
            panel->stylingPage.openChoice(*panel, feature, {});
        };
    };
    options.bindTheming = [this](ThemingPage &page) {
        page.bindOptions(draft.hideTabLabelsOption, draft.softerDividersOption,
                         host.display.phoneLayout);
        page.requested = [this](ThemingPage::Row row) { openTheme(row); };
    };
    options.defaults.library = true;
    options.defaults.fontRequested = [this](const QString &key) { openFont(key); };
    options.defaults.newBookTextRequested = [this] { newBookText(); };
    options.defaults.restoreConfirmed = [this](DefaultsPage::Restore which) {
        if (which == DefaultsPage::Restore::Presets)
            draft.restoringPresets = true;
        else if (which == DefaultsPage::Restore::Appearance) {
            draft.restoreDefaults(*panel, bool(host.hardware.turnOffWifi));
            previewTheme();
            panel->forEachBuiltPage([this](SettingsPage page) { showPage(page); });
            fit();
        }
    };
    options.bindKosync = [this](KosyncPage &page) {
        sync = std::make_unique<LibrarySync>(accountPath, host, *panel, page);
    };
    options.bindSystem = [this](SystemPage &page) {
        page.bindChoices(*panel, [this] { panel->systemPage.showChoices(); });
        page.showPowerManagement(bool(host.hardware.turnOffWifi));
        page.showDictionaryOptions(
                true, host.integrations.browserAvailable && host.integrations.browserAvailable());
        page.actions.sleepScreen = [this] {
            if (!sleepSettings)
                sleepSettings = std::make_unique<LibrarySleep>(
                        *this, host, preferences, [this] { showPage(SettingsPage::System); });
            sleepSettings->open();
        };
        page.actions.sessionTimeout = [this] { timeout(); };
        panel->automaticOpeningChosen = [this](bool on) {
            panel->systemPage.enableAutomaticOpening(false);
            host.integrations.setAutomaticBookOpening(
                    on, [guard = QPointer<LibrarySettings>(this)](bool ok) {
                        if (!guard)
                            return;
                        auto &system = guard->panel->systemPage;
                        system.setAutomaticOpening(guard->host.integrations.automaticBookOpening());
                        system.enableAutomaticOpening(true);
                        if (!ok)
                            guard->panel->showMessage(
                                    strings::get("native_ui.could_not_save_reader_preference"));
                    });
        };
        panel->showKobaltLibraryChosen = [this](bool on) {
            panel->systemPage.enableLibraryOption(false);
            host.integrations.setShowKobaltLibrary(
                    on, [guard = QPointer<LibrarySettings>(this), on](bool ok) {
                        if (!guard)
                            return;
                        auto &system = guard->panel->systemPage;
                        system.setShowKobaltLibrary(
                                ok ? on : guard->host.integrations.showKobaltLibrary());
                        system.enableLibraryOption(true);
                        if (!ok)
                            guard->panel->showMessage(
                                    strings::get("native_ui.could_not_save_reader_preference"));
                    });
        };
    };
    options.nitpicks.menuGesture = [this] { gesture(); };
    options.nitpicks.swipeLimits = [this] { swipeLimits(); };
    options.nitpicks.refreshStrength = [this] { refreshMode(true); };
    panel->bindReader(options, [this](SettingsPage page) { showPage(page); });
    panel->stylingPage.changed = changed;
}

void LibrarySettings::showPage(SettingsPage page)
{
    const auto sample = [this](ui::CaptionButton *button, const QString &family) {
        if (!family.isEmpty() && family != button->typefacePreview()) {
            for (const auto &font : fonts) {
                if (font.family != family)
                    continue;
                // Firmware 4 keeps the first face for each weight and slant.
                for (bool regular : { true, false })
                    for (const auto &file : font.files)
                        if (file.contains("Regular", Qt::CaseInsensitive) == regular)
                            ui::registerPrivateInterfaceFont(file, family);
            }
        }
        button->setTypefacePreview(family);
    };
    const int sizePercent =
            draft.textSizePercent ? draft.textSizePercent : qRound(ui::platformTextScale() * 100);
    const auto size = strings::localizedPercent(sizePercent).toUpper();
    switch (page) {
    case SettingsPage::Display:
        panel->displayPage.setTextSizeCaption(size);
        panel->displayPage.setReadingTimeout(draft.readingTimeoutMinutes);
        panel->displayPage.setColumns(draft.landscapeColumns);
        if (panel->displayPage.hasRefresh())
            panel->displayPage.setRefresh(host.display.canScheduleScreenRefresh(),
                                          refreshLabel(draft.screenRefreshMode).toUpper());
        break;
    case SettingsPage::Defaults: {
        const auto presets = textpresets::load(preferences);
        const auto choice = textpresets::newBookChoice(preferences);
        const auto *selected = textpresets::find(presets, choice);
        panel->defaultsPage.setNewBookText(
                selected ? selected->name
                         : strings::get(choice == "book" ? "settings.new_book_book_default"
                                                         : "settings.new_book_last_used"));
        panel->defaultsPage.showFonts(draft.defaultFace, draft.fallbackFaces,
                                      fallbackFontDefaults(families), sample);
        break;
    }
    case SettingsPage::Controls:
        panel->controlsPage.showCaptions(preferences, buttons);
        panel->updateFeatureOptions();
        break;
    case SettingsPage::Styling:
        panel->stylingPage.setCaptions(panel->stylingPage.draft().captions());
        break;
    case SettingsPage::Normalization:
        panel->showNormalization(panel->stylingPage.draft().normalization);
        break;
    case SettingsPage::System: {
        panel->updateFeatureOptions();
        panel->systemPage.showChoices();
        const auto design = sleep::design(preferences);
        QString caption;
        if (design != sleep::Design::Stock || host.lifecycle.showStockSleepScreen)
            caption = SleepGallery::label(design).toUpper();
        panel->systemPage.showSleep(sessionTimeoutLabel(sessionTimeout::minutes(preferences)),
                                    caption);
        break;
    }
    case SettingsPage::Nitpicks:
        panel->nitpicksPage.showGesture(menuGestureLabel(draft.menuGesture),
                                        draft.limits.brightness.limits()
                                                || (warmth && draft.limits.warmth.limits()));
        if (panel->nitpicksPage.hasRefreshStrength())
            panel->nitpicksPage.showRefreshStrength(host.display.canUseStrongPageTurnRefresh(),
                                                    draft.refreshStrength
                                                            == PageTurnRefreshStrength::Strong);
        break;
    case SettingsPage::Theming:
        panel->themingPage.setTextSizeCaption(size);
        panel->selectTheme(panel->selectedTheme, draft.theme);
        panel->themingPage.showFonts(draft.fonts, draft.theme.mainFace, dictionaryDefault(), 0,
                                     sample);
        break;
    default:
        break;
    }
}

void LibrarySettings::openTextSize()
{
    auto *dialog = new TextSizeDialog(this);
    dialog->cancelled = [dialog] { dialog->deleteLater(); };
    dialog->applied = [this, dialog](int percent) {
        dialog->deleteLater();
        draft.textSizePercent = percent;
        for (auto page : { SettingsPage::Display, SettingsPage::Theming })
            if (panel->pageIsBuilt(page))
                showPage(page);
    };
    const int platform = qRound(ui::platformTextScale() * 100);
    auto note = TextSizeDialog::DefaultNote::None;
    if (platform > 100)
        note = host.hardware.brand == ReaderBrand::Kobo
                ? TextSizeDialog::DefaultNote::LargePrint
                : TextSizeDialog::DefaultNote::SystemTextSize;
    dialog->open(draft.textSizePercent ? draft.textSizePercent : platform, platform, note);
}

void LibrarySettings::swipeLimits()
{
    auto *dialog = new SwipeLimitsDialog(this, warmth);
    dialog->cancelled = [dialog] { dialog->deleteLater(); };
    dialog->applied = [this, dialog](const SwipeLimitsDialog::Limits &limits) {
        dialog->deleteLater();
        draft.limits = limits;
        showPage(SettingsPage::Nitpicks);
    };
    dialog->open(draft.limits);
}

void LibrarySettings::choose(const QString &name, const QString &title, const QString &hint,
                             const QStringList &labels, int current,
                             std::function<void(int)> selected, const QStringList &descriptions)
{
    const auto sheet = ui::makeChoiceSheet(this, name, title, hint);
    panel->sheet = sheet.overlay;
    sheet.overlay->dismissed = [this] { panel->dismissSheet(); };
    for (int i = 0; i < labels.size(); ++i)
        sheet.list->add(name + "_" + QString::number(i), labels[i], descriptions.value(i));
    sheet.list->setCurrent(current);
    sheet.list->chosen = [this, selected](int index) {
        selected(index);
        panel->dismissSheet();
        showPage(panel->currentPage());
        fit();
    };
    ui::fitChoiceSheet(sheet.overlay, sheet.list);
    panel->presentSheet();
}

void LibrarySettings::newBookText()
{
    QStringList ids{ "book", "last" };
    QStringList labels{ strings::get("settings.new_book_book_default"),
                        strings::get("settings.new_book_last_used") };
    for (const auto &preset : textpresets::load(preferences)) {
        ids.append(preset.id);
        labels.append(preset.name);
    }
    choose("settingsTextForNewBooks", strings::get("settings.text_for_new_books_title"),
           strings::get("settings.new_book_text_heading"), labels,
           ids.indexOf(textpresets::newBookChoice(preferences)), [this, ids](int index) {
               preferences[textpresets::newBookKey] = ids[index];
               preferences[appearance::inheritTextLayoutKey] = ids[index] != "book";
           });
}

void LibrarySettings::timeout()
{
    QStringList labels, hints;
    for (int minutes : sessionTimeout::choices) {
        labels.append(sessionTimeoutLabel(minutes));
        hints.append(minutes ? QString()
                             : strings::get("settings.session_timeout_never_description"));
    }
    choose(
            "settingsSessionTimeout", strings::get("settings.session_timeout"),
            strings::get("settings.session_timeout_description"), labels,
            labels.indexOf(sessionTimeoutLabel(sessionTimeout::minutes(preferences))),
            [this](int index) {
                preferences[sessionTimeout::preferenceKey] = sessionTimeout::choices[index];
            },
            hints);
}

void LibrarySettings::gesture()
{
    QStringList labels;
    int current = 0;
    for (auto mode : pageNavigation::menuGestures) {
        if (draft.menuGesture == mode)
            current = labels.size();
        labels.append(mode == pageNavigation::MenuGesture::Tap
                              ? strings::get("settings.menu_gesture_tap_default")
                              : menuGestureLabel(mode));
    }
    choose("settingsMenuGesture", strings::get("settings.menu_gesture"),
           strings::get("settings.menu_gesture_hint"), labels, current,
           [this](int index) { draft.menuGesture = pageNavigation::menuGestures[index]; });
}

void LibrarySettings::refreshMode(bool strength)
{
    if (strength) {
        choose("settingsPageTurnRefreshStrength",
               strings::get("settings.page_turn_refresh_strength"), {},
               { strings::get("settings.refresh_strength_standard"),
                 strings::get("settings.refresh_strength_strong") },
               draft.refreshStrength == PageTurnRefreshStrength::Strong ? 1 : 0,
               [this](int index) {
                   draft.refreshStrength = index ? PageTurnRefreshStrength::Strong
                                                 : PageTurnRefreshStrength::Standard;
               },
               { strings::get("settings.refresh_strength_standard_description"),
                 strings::get("settings.refresh_strength_strong_description") });
        return;
    }
    QStringList labels, hints;
    for (auto mode : screenRefreshModes) {
        labels.append(refreshLabel(mode));
        hints.append(refreshExplanation(mode));
    }
    choose(
            "settingsScreenRefresh", strings::get("reader.refresh_the_screen"), {}, labels,
            labels.indexOf(refreshLabel(draft.screenRefreshMode)),
            [this](int index) { draft.screenRefreshMode = screenRefreshModes[index]; }, hints);
}

QString LibrarySettings::dictionaryDefault() const
{
    return draft.defaultFace.isEmpty() ? QString(defaultFontFace) : draft.defaultFace;
}

void LibrarySettings::openFont(const QString &key)
{
    draft.chooseFont(*panel, key, fonts, families,
                     host.display.fontFamilies ? host.display.fontFamilies() : families,
                     dictionaryDefault(), panel->nitpicksPage.sideloadedFirst(),
                     [this, key](const QString &, bool changed) {
                         if (key == "ui_font_face" && changed) {
                             draft.customTheme = draft.theme;
                             panel->selectTheme("custom", draft.theme);
                         }
                         for (auto page : { SettingsPage::Defaults, SettingsPage::Theming })
                             if (panel->pageIsBuilt(page))
                                 showPage(page);
                         fit();
                     });
}

void LibrarySettings::openTheme(ThemingPage::Row row)
{
    using Row = ThemingPage::Row;
    using Choice = ThemingPage::ThemeChoice;
    const auto refresh = [this] { showPage(SettingsPage::Theming); };
    switch (row) {
    case Row::Icons:
    case Row::IconColor:
    case Row::Palette:
        panel->showThemeChoices(row == Row::Icons             ? Choice::Icons
                                        : row == Row::Palette ? Choice::Palette
                                                              : Choice::IconColor,
                                draft.theme, [this, row](const QString &id) {
                                    if (row == Row::Icons)
                                        draft.theme.icons = ui::iconStyleFromId(id);
                                    else if (row == Row::IconColor)
                                        draft.theme.iconColor = ui::iconColorFromId(id);
                                    else {
                                        draft.theme.palette = id;
                                        if (id != "grayscale")
                                            draft.theme.iconColor = ui::IconColor::Default;
                                    }
                                    draft.customTheme = draft.theme;
                                    panel->selectTheme("custom", draft.theme);
                                    previewTheme();
                                });
        break;
    case Row::UiFont:
        openFont("ui_font_face");
        break;
    case Row::MonoFont:
        openFont("ui_mono_font_face");
        break;
    case Row::HeaderFooterFont:
        openFont("header_footer_font_face");
        break;
    case Row::DictionaryFont:
        openFont("dictionary_font_face");
        break;
    case Row::UiWeight:
        panel->showTextWeights(false, draft.fonts.uiWeight, ui::interfaceFont(),
                               [this, refresh](int steps) {
                                   draft.fonts.uiWeight = steps;
                                   refresh();
                               });
        break;
    case Row::HeaderFooterWeight:
        panel->showTextWeights(true, draft.fonts.stripWeight,
                               ui::headerFooterFont(ui::metrics::chrome::labelText),
                               [this, refresh](int steps) {
                                   draft.fonts.stripWeight = steps;
                                   refresh();
                               });
        break;
    case Row::DictionarySize:
        panel->showDictionaryFontSizes(
                draft.fonts.dictionarySize,
                draft.fonts.dictionaryFace.isEmpty() ? dictionaryDefault()
                                                     : draft.fonts.dictionaryFace,
                !draft.fonts.dictionaryFace.isEmpty(), [this, refresh](int percent) {
                    draft.fonts.dictionarySize = percent;
                    refresh();
                });
        break;
    case Row::DictionaryAlignment:
        panel->showDictionaryAlignments(draft.fonts.dictionaryAlignment,
                                        [this, refresh](const QString &alignment) {
                                            draft.fonts.dictionaryAlignment = alignment;
                                            refresh();
                                        });
        break;
    case Row::TextSize:
        openTextSize();
        break;
    }
}

void LibrarySettings::openControl(ControlsPage::Row row)
{
    using Row = ControlsPage::Row;
    namespace nav = pageNavigation;
    switch (row) {
    case Row::HardwareButtons:
        if (host.hardware.buttonControls)
            panel->showButtonControls(heldButtonControls(host.hardware), preferences,
                                      [this](const QJsonObject &actions) {
                                          preferences[pageButtons::preferenceKey] = actions;
                                          panel->controlsPage.updateButtonControls(
                                                  heldButtonControls(host.hardware), preferences);
                                      });
        return;
    case Row::TapZones: {
        auto *dialog = new TapZonesDialog(this, nav::tapLayout(preferences), draft.menuGesture,
                                          false, [this](tapZones::Layout layout) {
                                              nav::chooseTapLayout(preferences, layout);
                                              showPage(SettingsPage::Controls);
                                              panel->dismissSheet();
                                          });
        panel->sheet = dialog;
        dialog->dismissed = [this] { panel->dismissSheet(); };
        dialog->setGeometry(rect());
        panel->presentSheet();
        return;
    }
    default:
        panel->sheet = controlChoice(this, row, preferences, panel->featurePreferences, buttons,
                                     [this, row](const QString &key, const QJsonValue &value) {
                                         preferences[key] = value;
                                         if (key == pageNavigation::reverseSwipesKey)
                                             return;
                                         if (row == Row::MenuView) {
                                             preferences.remove("pin_stats");
                                             preferences.remove(pageNavigation::thumbnailsKey);
                                         }
                                         showPage(SettingsPage::Controls);
                                         panel->dismissSheet();
                                     });
        panel->sheet->dismissed = [this] { panel->dismissSheet(); };
        panel->presentSheet();
    }
}
} // namespace kobalt::library
