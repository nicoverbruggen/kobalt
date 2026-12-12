#include <QKeyEvent>
#include "reading/remaining_time.h"
#include "render/page_content.h"
#include "reading/rendering_mode.h"
#include "reading/sleep_screen.h"
#include "ui/controls/buttons.h"
#include "ui/controls/icons.h"
#include "ui/style/theme.h"
#include "reader_p.h"
#include "support/percentage_text.h"
#include <QMoveEvent>
#include <QResizeEvent>
#include "ui/style/look.h"
#include "support/strings.h"
#include "support/percentage_text.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "platform/api/display_refresh.h"
#include "reading/appearance_settings.h"
#include "dictionaries/web_search.h"
#include "reading/reading_density.h"
#include "reading/page_navigation.h"
#include "support/diagnostics.h"
#include "ui/style/metrics.h"
#include "ui/panel_timing.h"
#include "storage/reader_storage.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/sleep_editor.h"
#include "app/reader/settings/sleep_gallery.h"
#include "app/reader/settings/style_illustrations.h"
#include "assets/bundled_fonts.h"
#include <QCoreApplication>
#include <QRegularExpression>
#include <QFontDatabase>

namespace kobalt::reader {
namespace strings = kobalt::strings;
using namespace kobalt::storage;
namespace metrics = kobalt::ui::metrics;
using kobalt::platform::textRefresh;
using kobalt::ui::buttonIcon;
using kobalt::ui::ControlIcon;

namespace {
// A user changed these reader settings. Each changed key is one
// `setting-changed` event, so a surprising behavior can be traced back to a
// tap. Values are logged for true/false, numbers and short lowercase choice
// tokens such as "bold" or "smart". Other text, such as font names, is logged
// by key only: logs keep no input text. Text the user types, such as the
// sleep greeting, is logged by key only even when it looks like a token. A key the file did not hold yet is
// skipped: the first save of Settings writes every key, mostly defaults the
// reader never touched. Later saves compare every key.
void logSettingChanges(const QJsonObject &previous, const QJsonObject &next, bool defaults = false)
{
    const auto loggable = [](const QJsonValue &value) {
        static const QRegularExpression token(QStringLiteral("^[a-z0-9_-]{1,32}$"));
        return value.isBool() || value.isDouble()
                || (value.isString() && token.match(value.toString()).hasMatch());
    };
    const QStringList typed = { QString::fromLatin1(kobalt::sleep::greetingKey) };
    for (auto it = next.begin(); it != next.end(); ++it) {
        const auto before = previous.value(it.key());
        const auto after = it.value();
        if (before == after)
            continue;
        if (before.isUndefined())
            continue;
        QJsonObject fields;
        fields["setting"] = it.key();
        const bool values = !typed.contains(it.key());
        if (values && loggable(before))
            fields["previous"] = before;
        if (values && loggable(after))
            fields["value"] = after;
        if (defaults)
            fields["restore_defaults"] = true;
        kobalt::diagnostic("setting-changed", fields, kobalt::DiagnosticSeverity::Activity);
    }
}

QStringList fallbackFontDefaults(const QStringList &families)
{
    return { QString(defaultFontFace),
             families.contains(publisherSansFontFace) ? QString(publisherSansFontFace)
                                                      : QString("IBM Plex Sans"),
             QString(monospaceFontFace) };
}
} // namespace

kobalt::headerfooter::Values Reader::chromeValues(ChromeFields fields)
{
    kobalt::headerfooter::Values values;
    values.title = session->title();
    values.author = session->author();
    values.chapter = session->chapterTitle().isEmpty() ? strings::get("reader.reading")
                                                       : session->chapterTitle();
    values.chapterPage = session->chapterPage();
    values.chapterPages = session->chapterPages();
    values.page = session->page() + 1;
    values.pages = session->pages();
    // Until the whole layout is ready, a spine item gives the chapter count
    // if the contents show that the two cover the same range.
    const auto &state = session->state();
    const auto &chapter = session->chapterPageCount();
    const bool chapterPending = chapter.paging == ChapterProgress::Paging::Pending
            && renderingMode::countsInBackground();
    values.chapterPagesPending = chapterPending && !state.value("whole_book_failed").toBool();
    if (state.contains("book_fraction") && state.value("rough_pages").toInt() > 0
        && state.value("rough_item_pages").toInt() > 0) {
        values.page = state.value("rough_page").toInt();
        values.pages = state.value("rough_pages").toInt();
        values.pagesEstimated = state.value("rough_pages_estimated").toBool();
        if (chapter.paging == ChapterProgress::Paging::Exact) {
            values.chapter = chapter.title;
            values.chapterPage = chapter.page;
            values.chapterPages = chapter.pages;
        } else if (chapterPending) {
            values.chapterPage = values.chapterPages = 0;
        } else {
            values.chapterPage = state.value("rough_item_page").toInt();
            values.chapterPages = state.value("rough_item_pages").toInt();
            values.chapterPagesEstimated = state.value("rough_item_pages_estimated").toBool();
        }
    } else if (state.contains("book_fraction")) {
        values.page = values.pages = values.chapterPage = values.chapterPages = 0;
        values.percentTenths = int(session->progressFraction() * 1000);
        const int itemPages = session->state().value("rough_item_pages").toInt();
        if (itemPages > 0 && !chapterPending)
            values.chapterPercentTenths =
                    int(1000LL * qBound(1, state.value("rough_item_page").toInt(), itemPages)
                        / itemPages);
    }
    if (values.pages > 0) {
        values.page = session->mainPage() + 1;
        values.pages = session->mainPages();
        values.pagesEstimated = session->mainPagesEstimated();
        if (values.page <= 0 || values.page > values.pages)
            values.matterPage =
                    session->displayPageLabel(session->bookPage(), secondaryNumberStyle());
    }
    values.useScreens = publisherPagesEnabled();
    values.printedPage = currentPrintedPage();
    values.deviceStatus = !hideNativeStatus();
    // The chooser previews every field. The slot map also previews assigned
    // fields in disabled strips, which it draws dimmed.
    bool needsClock = fields == ChromeFields::Chooser, needsBattery = needsClock;
    const auto &layout = page->chrome;
    for (int slot = 0; !(needsClock && needsBattery) && slot < headerfooter::slotCount; ++slot) {
        const bool shown = headerfooter::footerSlot(slot)
                ? layout.footerEnabled && page->notice.isEmpty()
                : layout.headerEnabled;
        if (!shown && fields == ChromeFields::Reading)
            continue;
        const auto field = layout.slotFields[slot];
        needsClock |= field == headerfooter::Field::Time;
        needsBattery |= batteryField(field);
    }
    if (needsClock)
        values.time = clockText();
    if (needsBattery && values.deviceStatus) {
        const auto battery = services.battery();
        values.battery = battery.percent;
        values.charging = battery.charging;
    }
    const auto estimates = book->estimates();
    values.chapterMilliseconds = estimates.chapterMilliseconds;
    values.bookMilliseconds = estimates.bookMilliseconds;
    values.learningPace = estimates.learningPace;
    values.approximateTime = remainingTime::approximate(preferences);
    values.decimalPercentages = headerfooter::decimalPercentages(preferences);
    values.pageTurnMilliseconds = pageTurnMilliseconds;
    if (state.contains("chapter_load_ms"))
        values.chapterLoadMilliseconds = qint64(state.value("chapter_load_ms").toDouble());
    values.wholeBook = !state.contains("book_fraction");
    values.wholeBookFailed = !values.wholeBook && state.value("whole_book_failed").toBool();
    // Fast lays out a chapter at a time and never the whole book.
    values.wholeBookPercent = values.wholeBook || !renderingMode::countsInBackground()
            ? -1
            : session->layoutProgressPercent();
    // The time of the whole book is taken when it first shows after the
    // opening or a new layout.
    if (session->layoutStarts() != statusLayout) {
        statusLayout = session->layoutStarts();
        statusWholeBookMilliseconds = -1;
    }
    if (values.wholeBook && statusWholeBookMilliseconds < 0 && !session->busy())
        statusWholeBookMilliseconds = session->layoutMilliseconds();
    values.wholeBookMilliseconds = values.wholeBook ? statusWholeBookMilliseconds : -1;
    return values;
}

kobalt::headerfooter::Layout Reader::customChrome() const
{
    // Until Custom has a layout of its own, it starts from the layout in force.
    return kobalt::headerfooter::customLayout(preferences, page->chrome);
}

bool Reader::customModified() const
{
    using namespace kobalt::headerfooter;
    const auto saved = preferences.value(customKey);
    const auto standard = presetLayout(Preset::Default);
    const auto custom = fromJson(saved.toObject(), standard);
    return saved.isObject()
            && (custom.slotFields != standard.slotFields || custom.uppercase != standard.uppercase
                || custom.progressBar != standard.progressBar
                || custom.progressBarTop != standard.progressBarTop
                || custom.progressTicks != standard.progressTicks);
}

bool Reader::chromeTicks() const
{
    using kobalt::headerfooter::Field;
    for (int slot = 0; slot < headerfooter::slotCount; ++slot) {
        const auto field = page->chrome.slotFields[slot];
        if (field == Field::ChapterTimeLeft || field == Field::BookTimeLeft)
            return true;
        if ((field == Field::Time || (batteryField(field) && !hideNativeStatus()))
            && (headerfooter::footerSlot(slot) ? page->chrome.footerEnabled
                                               : page->chrome.headerEnabled))
            return true;
    }
    return false;
}

bool Reader::bookStatusShown() const
{
    using namespace kobalt::headerfooter;
    const auto &layout = page->chrome;
    for (int slot = 0; slot < slotCount; ++slot)
        if (layout.slotFields[slot] == Field::BookStatus
            && (footerSlot(slot) ? layout.footerEnabled : layout.headerEnabled))
            return true;
    return false;
}

bool Reader::menuShowsPagination() const
{
    return topControls && topControls->isVisible() && !zenMode() && !hideNativeStatus()
            && session->paginationPending() && cachedCountHoldMilliseconds() == 0;
}

qint64 Reader::cachedCountHoldMilliseconds() const
{
    if (!paginationClock.isValid() || !session->state().value("whole_book_cached").toBool())
        return 0;
    return qMax<qint64>(0, cachedCountQuietMilliseconds - paginationClock.elapsed());
}

void Reader::syncStatusTimer()
{
    const auto needed = [this] {
        return isVisible() && !lifecycleHidden && !closing && !services.suspended()
                && bookStatusShown();
    };
    if (!needed()) {
        if (statusTimer)
            statusTimer->stop();
        return;
    }
    if (!statusTimer) {
        statusTimer = new QTimer(this);
        statusTimer->setInterval(5000);
        statusTimer->setObjectName("bookStatusTimer");
        connect(statusTimer, &QTimer::timeout, this, [this, needed] {
            if (!needed()) {
                statusTimer->stop();
                return;
            }
            // Panels over the page draw their own status; the strips wait.
            if (topControls->isVisible() || settingsVisible() || dictionaryPanel.shown()
                || searchPanel.shown() || linksActive())
                return;
            const auto before = page->slotContents;
            showChapterText();
            // Like a clock tick, it changes the strips, not the book page.
            if (page->slotContents != before)
                page->refreshContent();
        });
    }
    if (!statusTimer->isActive())
        statusTimer->start();
}

void Reader::loadChrome()
{
    const auto chrome = kobalt::headerfooter::select(preferences, services.phoneLayout);
    chromePreset = chrome.preset;
    const int top = page->topHeight(), bottom = page->bottomHeight();
    page->chrome = chrome.layout;
    showChapterText();
    syncChromeControls();
    if (top == page->topHeight() && bottom == page->bottomHeight())
        return;
    // The strips changed height, so the book gets a new viewport. With a
    // panel open the preview takes it, and closing the panel applies it.
    const QSize viewport = bodySize();
    if (appearanceEdit.panelOpen())
        mutateAppearance([viewport](ReaderSession &preview) { preview.resize(viewport); });
    header->setGeometry(0, 0, width(), page->topHeight());
    header->setVisible(page->topHeight() > 0);
}

void Reader::applyStripText(const kobalt::headerfooter::Layout &layout)
{
    using namespace kobalt::headerfooter;
    if (session->temporaryTypography()) {
        syncChromeControls();
        return;
    }
    const auto before = qt::object({ { textKey, preferences.value(textKey) },
                                     { presetKey, preferences.value(presetKey) } });
    auto text = preferences.value(textKey).toObject();
    const auto sizes = textSettings(layout);
    for (auto it = sizes.begin(); it != sizes.end(); ++it)
        text[it.key()] = it.value();
    const auto next = qt::object({ { textKey, text }, { presetKey, presetValue(chromePreset) } });
    if (before == next)
        return;
    persistAppliedSetting(before, next);
    loadChrome();
    refresh();
}

void Reader::saveChrome(kobalt::headerfooter::Preset preset,
                        const kobalt::headerfooter::Layout *custom, std::function<void()> saved)
{
    auto next = preferences;
    if (!next.value(kobalt::headerfooter::textKey).isObject())
        next[kobalt::headerfooter::textKey] = kobalt::headerfooter::textSettings(page->chrome);
    next[kobalt::headerfooter::presetKey] = kobalt::headerfooter::presetValue(preset);
    if (custom)
        next[kobalt::headerfooter::customKey] = kobalt::headerfooter::toJson(*custom);
    const auto finish = [this, saved = std::move(saved)](const QJsonObject &applied, bool ok) {
        if (!ok) {
            syncChromeControls();
            appearanceEdit.setError(strings::get("reader.could_not_save_reader_settings"));
            refresh();
            return;
        }
        preferences = applied;
        appearanceEdit.clearError();
        loadChrome();
        refresh();
        if (saved && headerFooterView->isVisible())
            saved();
    };
    if (next == preferences)
        finish(next, true);
    else
        writePreferences(next, finish);
}

void Reader::syncChromeControls()
{
    using namespace kobalt::headerfooter;
    // A changed field can start or end the need for the minute clock, and a
    // time-left field needs the reading pace.
    if (clockTimer && isVisible() && !services.suspended()) {
        startClock();
        if (paceNeeded())
            book->minuteTick();
    }
    // The Header and footer rows follow the layout once they exist.
    if (!appearanceBuilt)
        return;
    // The view shows and edits the layout in force.
    const auto &current = page->chrome;
    if (auto *view = chromeView()) {
        const auto values =
                chromeValues(view == fieldChooser ? ChromeFields::Chooser : ChromeFields::SlotMap);
        kobalt::reader::SlotContents contents;
        for (int slot = 0; slot < slotCount; ++slot)
            contents[slot] = content(current.slotFields[slot], values, current.uppercase[slot]);
        const char *hint = "header_footer.custom_hint";
        if (!current.headerEnabled && !current.footerEnabled)
            hint = "header_footer.both_off_hint";
        else if (!current.headerEnabled)
            hint = "header_footer.header_off_hint";
        else if (!current.footerEnabled)
            hint = "header_footer.footer_off_hint";
        slotHint->setText(strings::get(hint));
        slotMap->setSlots(current, contents);
        slotMap->setProgress(page->progressFraction, session->chapterTicks());
        if (view == fieldChooser) {
            fieldChooser->debug = features::debugMode(preferences);
            const int slot = fieldChooser->slot();
            fieldChooser->open(slot, current.slotFields[slot], values, current.slotOptions(slot),
                               footerSlot(slot) ? page->footerTextPixels()
                                                : page->headerTextPixels());
        }
    }
    const auto custom = customChrome();
    const bool modified = customModified();
    for (auto *card : presetCards) {
        auto configuration =
                card->preset() == Preset::Custom ? custom : presetLayout(card->preset());
        configuration.headerSize = configuration.footerSize = smallSize;
        configuration.headerEnabled = configuration.footerEnabled = true;
        card->setLayout(configuration);
        card->setModified(card->preset() == Preset::Custom && modified);
        card->setChecked(card->preset() == chromePreset);
    }
    headerSizeControl->setSize(current.headerSize, current.headerEnabled);
    footerSizeControl->setSize(current.footerSize, current.footerEnabled);
    paddingControl->setSize(current.stripPadding, true);
    for (auto *button : progressBarButtons)
        button->setChecked(button->property("bar_edge").toInt()
                           == int(kobalt::headerfooter::progressEdge(current)));
    if (progressTicksButton) {
        progressTicksButton->setChecked(current.progressTicks);
        // Ticks need a bar to sit on.
        progressTicksButton->setEnabled(current.progressBar);
    }
    // A modified Custom layout carries a star, as on its card.
    const bool starred = chromePreset == Preset::Custom && modified;
    headerFooterRow->setText(
            starred ? strings::get("header_footer.preset.modified").arg(presetLabel(chromePreset))
                    : presetLabel(chromePreset));
    headerFooterRow->setAccessibleName(
            strings::get("header_footer.slot_value")
                    .arg(strings::get("header_footer.title"),
                         starred ? strings::get("header_footer.preset.modified_name")
                                           .arg(presetLabel(chromePreset))
                                 : presetLabel(chromePreset)));
}

QWidget *Reader::chromeView() const
{
    if (fieldChooser && fieldChooser->isVisible())
        return fieldChooser;
    if (headerFooterView && headerFooterView->isVisible())
        return headerFooterView;
    return nullptr;
}

void Reader::openHeaderFooterView()
{
    if (session->temporaryTypography() || !menu->isVisible())
        return;
    if (fieldChooser)
        fieldChooser->hide();
    headerFooterView->show();
    syncChromeControls();
    headerFooterView->raise();
    refresh();
}

void Reader::closeChromeViews()
{
    if (!chromeView())
        return;
    if (fieldChooser)
        fieldChooser->hide();
    headerFooterView->hide();
    refresh();
}

void Reader::openFieldChooser(int slot)
{
    if (session->temporaryTypography() || !menu->isVisible())
        return;
    const auto &current = page->chrome;
    auto *chooser = ensureFieldChooser();
    chooser->debug = features::debugMode(preferences);
    chooser->open(slot, current.slotFields[slot], chromeValues(ChromeFields::Chooser),
                  current.slotOptions(slot),
                  slot < 3 ? page->headerTextPixels() : page->footerTextPixels());
    headerFooterView->hide();
    chooser->show();
    chooser->raise();
    refresh();
}

// A choice or the close cell returns to Header and footer.
void Reader::closeFieldChooser()
{
    if (!fieldChooser || !fieldChooser->isVisible())
        return;
    fieldChooser->hide();
    headerFooterView->show();
    syncChromeControls();
    headerFooterView->raise();
    refresh();
}

void Reader::refreshHostPresentation()
{
    if (services.desktopUi) {
        const bool phone = isPhoneScreen(size(), readingPpi.load());
        if (services.phoneLayout != phone) {
            services.phoneLayout = phone;
            for (auto *card : presetCards)
                if (card->preset() == headerfooter::Preset::Phone)
                    card->setVisible(phone);
            if (hideTabLabelsOption.widget)
                hideTabLabelsOption.widget->setVisible(!phone);
            loadChrome();
            if (choices.shown() && choosingTypography)
                showFontPicker();
        }
    }
    if (general) {
        auto *settings = general;
        const bool devicePreview = services.devicePreview && services.devicePreview();
        settings->showDictionaries(services.downloadableDictionaries && !devicePreview);
        settings->showPowerManagement(wifiPowerSaverVisible());
    }
    updateKosyncFeatures();
    updateMenuStatus(topControls->isVisible());
    resizeEvent(nullptr);
    refresh();
}

bool Reader::hideNativeStatus() const
{
    return services.desktopUi && !(services.devicePreview && services.devicePreview());
}

void Reader::openSettings()
{
    if (session->temporaryTypography())
        return;
    kobalt::ui::PanelTiming timing("settings");
    // Opening again keeps Settings that a close left on screen.
    settingsHideForTextSize = false;
    ensureSettings();
    auto *panel = general;
    timing.stage("build");
    openingSettings = true;
    session->cancelPendingTurn();
    hideRevealedLinks(false);
    dismissLookup();
    closeSearch();
    lightPopup->hide();
    chapterGraph.hideIfBuilt();
    bookmarkList.hideIfBuilt();
    if (acknowledgments)
        acknowledgments->hide();
    appearanceEdit.clearContinuation();
    restoringDefaults = false;
    restoringPresets = false;
    restoringBook = false;
    for (const auto *key : appearance::fallbackFontKeys) {
        const auto family = preferences.value(key).toString();
        settingsFontFaces[key] = session->fontFaces().contains(family) ? family : QString();
    }
    settingsDefaultFontFace = preferences.value("default_font_face").toString(defaultFontFace);
    if (!settingsDefaultFontFace.isEmpty()
        && !session->fontFaces().contains(settingsDefaultFontFace))
        settingsDefaultFontFace = defaultFontFace;
    loadThemeSettings();
    settingsDictionaryFontFace = preferences.value("dictionary_font_face").toString();
    settingsDictionaryFontSize = preferences.value("dictionary_font_size").toInt(100);
    settingsDictionaryAlignment = preferences.value("dictionary_alignment").toString("default");
    settingsWebSearchProvider = QLatin1String(
            websearch::provider(preferences.value(websearch::preference).toString()).id);
    settingsTimeRemainingFormat =
            remainingTime::approximate(preferences) ? "approximate" : "detailed";
    settingsSecondaryNumbers = secondaryNumberStyle();
    settingsPercentageFormat = headerfooter::decimalPercentages(preferences) ? "decimal" : "whole";
    settingsRenderingMode = renderingMode::value(renderingMode::fromPreferences(preferences));
    panel->selectTheme(interfaceTheme(), themeDraft);
    publisherPageOption.set(preferences.value("publisher_page_numbers").toBool());
    sideloadedFontsFirstOption.set(preferences.value("sideloaded_fonts_first").toBool());
    hideTabLabelsOption.set(preferences.value("hide_tab_labels").toBool(false));
    settingsInterfaceTextSize = appearance::interfaceTextSize(preferences);
    softerDividersOption.set(preferences.value(appearance::softerDividersKey).toBool());
    saveWordsOption.set(preferences.value("save_looked_up_words").toBool(true));
    zenModeOption.set(preferences.value("zen_mode").toBool(false));
    hideBookOnSleepOption.set(book->hideBookOnSleepScreen());
    if (services.turnOffWifi)
        wifiPowerSaverOption.set(preferences.value(wifiPowerSaverKey).toBool(false));
    if (services.readerStandbySupported)
        disableStandbyOption.set(preferences.value(disableReaderStandbyKey).toBool(false));
    for (auto *face : { &themeDraft.mainFace, &settingsMonoFace, &settingsStripFace,
                        &settingsDictionaryFontFace })
        if (!session->fontFaces().contains(*face))
            face->clear();
    debugModeOption.set(features::debugMode(preferences));
    panel->showDebug(debugModeOption.checked());
    radioConnections().refresh();
    panel->setConnectionsShown(radioConnections().available());
    timing.stage("prepare");
    // Keep the typography draft until Settings is applied.
    menu->hide();
    const bool showingTopControls = !topControls->isVisible();
    topControls->show();
    if (showingTopControls)
        topControls->raise();
    bottomControls->hide();
    choices.hideIfBuilt();
    settingsError->clear();
    settingsError->hide();
    darkOption.set(session->state().value("dark_mode").toBool(false));
    openingCoverOption.set(!preferences.value("show_opening_cover").toBool(true));
    settingsMenuGesture = pageNavigation::menuGesture(preferences);
    settingsSwipeLimits = swipeLimits::read(preferences);
    showMenuGesture();
    for (auto &binding : preferenceCheckBindings)
        binding.load(preferences);
    panel->featurePreferences = preferences;
    panel->updateFeatureOptions();
    inpageFootnotesOption.set(session->state().value("inpage_footnotes").toBool(false));
    hideNonlinearOption.set(session->state().value("hide_nonlinear_fragments").toBool(false));
    settingsVerticalSpacing =
            appearance::verticalSpacingMode(session->state().value("vertical_justification"));
    settingsVerticalSpacingScope =
            appearance::verticalSpacingScope(session->state().value("vertical_spacing_scope"));
    settingsLandscapeColumns = preferences.value("two_columns_landscape").toBool(false);
    settingsChapterSpread = preferences.value("chapter_starts_spread").toBool(false);
    settingsColumnSpacing =
            preferences.value("column_spacing_percent").toInt(defaultColumnSpacingPercent);
    settingsWordSpacing = session->state().value("word_spacing").toInt(100);
    settingsParagraphSpacing = appearance::paragraphSpacing(preferences.value("paragraph_spacing"));
    settingsParagraphIndent = appearance::paragraphIndent(preferences.value("paragraph_indent"));
    settingsSkipOpeningIndent = preferences.value("paragraph_indent_skip_opening").toBool(true);
    settingsBeautifier = appearance::normalizationSettings(preferences);
    settingsBeautifier[appearance::normalizationPresetKey] =
            appearance::normalizationPreset(preferences);
    settingsTracking = session->state().value("justification_tracking").toInt(0);
    settingsHangingPunctuation = session->state().value("hanging_punctuation").toBool(false);
    settingsWidowsOrphans = session->state().value("widows_orphans").toString("publisher");
    animationOption.set(services.softwarePageAnimations
                                ? pageTurn::selected(preferences) == pageTurn::Style::Sweep
                                : preferences.value("page_animations").toBool(false));
    bionicOption.set(session->state().value("bold_reading").toString("off") == "bold");
    edgeLightOption.set(preferences.value("edge_light_gestures").toBool(true));
    lightGestureFeedbackOption.set(preferences.value("show_light_gesture_feedback").toBool(true));
    minimalAnnotationOption.set(minimalAnnotationMode());
    if (services.automaticBookOpening)
        automaticOpeningOption.set(services.automaticBookOpening());
    if (services.standaloneMode)
        standaloneModeOption.set(services.standaloneMode());
    screenRefreshMode = kobalt::screenRefresh(preferences.value("screen_refresh").toString());
    refreshStrength =
            pageTurnRefreshStrength(preferences.value(pageTurnRefreshStrengthKey).toString());
    for (int index = 0; index < settingsPages->count(); ++index) {
        const auto section = SettingsPage(index);
        if (panel->pageIsBuilt(section))
            showSettingsPage(section);
    }
    panel->setZenLayout(zenMode());
    if (!zenMode())
        settingsPages->setCurrentIndex(int(SettingsPage::Display));
    timing.stage("controls");
    fitSettings(true);
    openingSettings = false;
    general->show();
    general->raise();
    // A panel that was never shown measures its word-wrapped rows too tall,
    // so fit it again now that it shows. The first fit chose the list or a
    // section; nothing paints before the event loop runs.
    if (!settingsPagesShown.contains(settingsPages->currentWidget())) {
        settingsPagesShown.insert(settingsPages->currentWidget());
        fitSettings();
    }
    timing.stage("fit");
    // open_ms, below, is the reader's refresh.
    refresh();
    timing.finish(general);
}

void Reader::showSettingsPage(SettingsPage section)
{
    auto *panel = general;
    switch (section) {
    case SettingsPage::Display:
        showTextSizeRows();
        panel->columnsButton->setCaption(strings::get(settingsLandscapeColumns
                                                              ? "settings.two_in_landscape"
                                                              : "settings.single_column")
                                                 .toUpper());
        showScreenRefresh();
        break;
    case SettingsPage::Controls:
        showPageNavigation();
        showTapZones();
        panel->longPressButton->setCaption(
                strings::get("header_footer.milliseconds")
                        .arg(pageNavigation::longPressDuration(preferences))
                        .toUpper());
        showTappableLinks();
        showAnnotationInteraction();
        showNavigationBarButtons();
        showChapterGroups();
        showMenuView();
        break;
    case SettingsPage::Defaults: {
        resetDefaults->setText(strings::get("reader.restore_appearance_defaults"));
        resetDefaults->setEnabled(true);
        auto *resetPresets = general->resetPresets;
        resetPresets->setText(strings::get("text_presets.restore"));
        resetPresets->setEnabled(true);
        auto *resetBook = general->resetBook;
        resetBook->setText(strings::get("reader.restore_book_defaults"));
        resetBook->setEnabled(true);
        showTextPresetSettings();
        showSettingsFonts(section);
        break;
    }
    case SettingsPage::Styling:
        showAdvancedText();
        break;
    case SettingsPage::System:
        showSleepScreen();
        panel->updateFeatureOptions();
        showSettingsFonts(section);
        break;
    case SettingsPage::Nitpicks:
        showMenuGesture();
        showScreenRefresh();
        showSettingsFonts(section);
        break;
    case SettingsPage::Normalization:
        panel->showNormalization(settingsBeautifier);
        break;
    case SettingsPage::Theming:
        panel->selectTheme(panel->selectedTheme, themeDraft);
        showSettingsFonts(section);
        showTextSizeRows();
        break;
    case SettingsPage::Kosync:
        kosyncPage->setAccount(kosyncClient->server(), kosyncClient->username(),
                               kosyncClient->signedIn(), kosyncClient->automatic(),
                               kosyncClient->serverSystemLabel());
        kosyncPage->setLastSync(kosyncClient->lastSync());
        kosyncPage->setFilenameMatching(kosyncClient->filenameMatching());
        kosyncPage->setSendMetadata(kosyncClient->sendMetadata());
        kosyncPage->setDeviceName(kosyncClient->customDeviceName(),
                                  kosyncClient->defaultDeviceName());
        kosyncPage->setStatus(kosyncMessage, syncCoordinator->busy());
        break;
    case SettingsPage::Debug:
        showDebugSettings();
        break;
    case SettingsPage::Zen:
        showZenSettings();
        break;
    case SettingsPage::Dictionaries:
    case SettingsPage::About:
        break;
    }
}

void Reader::showAdvancedText(int changed)
{
    auto *panel = general;
    if (!panel->beautifierButton)
        return;
    if (panel->pageIsBuilt(SettingsPage::Normalization))
        panel->showNormalization(settingsBeautifier);
    const auto preset = appearance::normalizationPreset(settingsBeautifier);
    panel->beautifierButton->setCaption(
            strings::get(("settings.normalization_" + preset).toUtf8().constData()).toUpper());
    panel->wordSpacingButton->setCaption(strings::percentage(settingsWordSpacing));
    panel->paragraphSpacingButton->setCaption(
            strings::get("settings.paragraph_adjustments_value")
                    .arg(SettingsPanel::paragraphSpacingLabel(settingsParagraphSpacing),
                         SettingsPanel::paragraphSpacingLabel(settingsParagraphIndent))
                    .toUpper());
    const QString tracking = settingsTracking == 15 ? "more"
            : settingsTracking == 5                 ? "subtle"
                                                    : "off";
    panel->trackingButton->setCaption(
            strings::get(("settings.justification_tracking_" + tracking).toUtf8().constData())
                    .toUpper());
    panel->hangingPunctuationButton->setCaption(
            strings::get(settingsHangingPunctuation ? "common.on" : "common.off").toUpper());
    panel->widowsOrphansButton->setCaption(
            strings::get(("settings.widows_orphans_" + settingsWidowsOrphans).toUtf8().constData())
                    .toUpper());
    panel->verticalSpacingButton->setCaption(
            strings::get(
                    ("settings.vertical_spacing_" + settingsVerticalSpacing).toUtf8().constData())
                    .toUpper());
    cancelStylingSamples();
    panel->invalidateStylingSamples(changed);
}

void Reader::cancelStylingSamples()
{
    for (auto &render : stylingSampleRenders)
        if (render)
            render->store(true);
}

int Reader::stylingChoice(int feature) const
{
    using Feature = SettingsPanel::AdvancedText;
    switch (Feature(feature)) {
    case Feature::ParagraphSpacing:
    case Feature::WordSpacing:
        return 0;
    case Feature::Tracking:
        return settingsTracking == 15 ? 2 : settingsTracking == 5 ? 1 : 0;
    case Feature::HangingPunctuation:
        return settingsHangingPunctuation ? 1 : 0;
    case Feature::Pagination:
        return settingsWidowsOrphans == "allow" ? 2 : settingsWidowsOrphans == "avoid" ? 1 : 0;
    case Feature::VerticalSpacing:
        return settingsVerticalSpacing == "expand"    ? 2
                : settingsVerticalSpacing == "center" ? 1
                                                      : 0;
    }
    return 0;
}

void Reader::renderStylingSamples(int requested)
{
    auto *panel = general;
    if (!settingsVisible() || panel->settingsPages->currentIndex() != int(SettingsPage::Styling)
        || page->image.isNull())
        return;
    using Feature = SettingsPanel::AdvancedText;
    // The sample uses the book's typography with the Styling choices made so
    // far, which are applied to the book only when Settings closes.
    auto settings = styleSampleSettings(session->state());
    settings["dark_mode"] = darkOption.checked();
    settings["word_spacing"] = settingsWordSpacing;
    settings["paragraph_spacing"] = settingsParagraphSpacing;
    settings["paragraph_indent"] = settingsParagraphIndent;
    for (const auto *key : appearance::normalizationKeys)
        settings[key] = settingsBeautifier.value(key);
    settings["justification_tracking"] = settingsTracking;
    settings["hanging_punctuation"] = settingsHangingPunctuation;
    settings["widows_orphans"] = settingsWidowsOrphans;
    settings["vertical_justification"] = settingsVerticalSpacing;
    settings["vertical_spacing_scope"] = settingsVerticalSpacingScope;
    for (const auto *key : appearance::fallbackFontKeys)
        settings[key] = settingsFontFaces.value(key).toString();
    const auto size = page->image.size();
    const int margin = settings.value("margin_pixels").toInt();
    const auto textPage = panel->stylingTextPageSize(size, margin);
    // Crops keep a little paper beside the text.
    const int side = qMin(margin, int(ui::px(16)));
    const int top = settings.value("top_margin_pixels").toInt();
    auto crop = panel->stylingCropSize(textPage, margin);
    crop = QSize(qMin(textPage.width(), crop.width() + 2 * side),
                 qMin(textPage.height() - top, crop.height()));
    const QPoint cropOrigin(margin - side, top);

    const struct
    {
        Feature feature;
        const char *key;
        QVector<QJsonValue> values;
    } requests[] = {
        { Feature::WordSpacing, "word_spacing", { settingsWordSpacing } },
        { Feature::ParagraphSpacing, "paragraph_spacing", { settingsParagraphSpacing } },
        { Feature::Tracking, "justification_tracking", { 0, 5, 15 } },
        { Feature::HangingPunctuation, "hanging_punctuation", { false, true } },
        { Feature::Pagination,
          "widows_orphans",
          { QStringLiteral("publisher"), QStringLiteral("avoid"), QStringLiteral("allow") } },
        { Feature::VerticalSpacing,
          "vertical_justification",
          { QStringLiteral("off"), QStringLiteral("center"), QStringLiteral("expand") } },
    };

    registerPickerFonts(QString::fromLatin1(defaultFontFace));
    for (const auto &entry : requests) {
        const int feature = int(entry.feature);
        if (feature != requested)
            continue;
        const bool spacing = entry.feature == Feature::WordSpacing
                || entry.feature == Feature::Tracking
                || entry.feature == Feature::HangingPunctuation;
        StyleSampleRequest request;
        request.key = entry.key;
        request.values = entry.values;
        const bool vertical = entry.feature == Feature::VerticalSpacing;
        if (spacing) {
            // Spacing depends on the font, so these samples use the book's typography.
            request.settings = settings;
            // Tracking only acts on justified lines, so its sample is justified.
            if (entry.feature == Feature::Tracking)
                request.settings["text_alignment"] = QStringLiteral("justify");
            request.page = textPage;
        } else {
            request.settings = styleSamplePageSettings(settings);
            request.page = styleSamplePageSize();
        }
        if (entry.feature == Feature::ParagraphSpacing) {
            // Use the layout sample's opening paragraphs with room beside
            // the text to see first-line indentation and continuation lines.
            request.settings["font_pixels"] = readingPixels(30);
            request.settings["paragraph_indent"] = settingsParagraphIndent;
            request.settings["paragraph_indent_skip_opening"] = settingsSkipOpeningIndent;
            const int margin = readingPixels(96), paper = readingPixels(64);
            request.settings["margin_pixels"] = margin;
            request.cropOrigin = { margin - paper, styleSampleReadingArea().top() };
            request.crop = { request.page.width() - 2 * margin + 2 * paper, readingPixels(640) };
        }
        if (entry.feature == Feature::HangingPunctuation) {
            // A fixed sample includes hyphens and closing quotes at the text edge.
            // Keep both guides and enough paper to show the overhang.
            const qreal ratio = qMax<qreal>(1, panel->devicePixelRatio());
            const auto samplePixels = [ratio](int pixels) {
                return qRound(readingPixels(pixels) * ratio);
            };
            request.settings["text_alignment"] = QStringLiteral("justify");
            request.settings["hyphenation"] = QStringLiteral("on");
            request.settings["font_face"] = QString(defaultFontFace);
            request.settings["font_pixels"] = samplePixels(40);
            request.settings["line_spacing"] = 130;
            request.settings["line_spacing_version"] = 1;
            request.settings["margin_pixels"] = samplePixels(48);
            request.settings["top_margin_pixels"] = 0;
            request.page = { samplePixels(650), samplePixels(1000) };
            request.cropOrigin = { 0, 0 };
            request.crop = { request.page.width(), samplePixels(300) };
            request.marginGuides = true;
            request.cropRatio = ratio;
        }
        if (entry.feature != Feature::Tracking)
            request.thumbnail = panel->stylingPageSize(request.page, vertical);
        if (vertical) {
            request.readingArea = styleSampleReadingArea();
            request.detail = panel->stylingEdgeSize(request.page);
        }
        if (spacing && entry.feature != Feature::HangingPunctuation) {
            request.crop = crop;
            request.cropOrigin = cropOrigin;
        }
        if (entry.feature == Feature::Pagination || vertical) {
            panel->setStylingSample(entry.feature, drawStyleIllustration(request));
            continue;
        }
        auto &render = stylingSampleRenders[feature];
        if (render)
            render->store(true);
        // The same request in the same orientation shows its earlier result
        // at once, without the engine.
        const bool landscape = width() > height();
        const auto key = styleSampleKey(session->fontInputs(), request);
        StyleSample cached;
        if (stylingSampleCache.find(landscape, key, &cached)) {
            render.reset();
            panel->setStylingSample(entry.feature, cached);
            continue;
        }
        panel->setStylingSample(entry.feature, {});
        render = request.cancelled = std::make_shared<std::atomic_bool>(false);
        ++stylingSamplesPending;
        renderStyleSample(session->fontInputs(), request, this,
                          [this, panel, entry = entry.feature, cancelled = render, landscape,
                           key](StyleSample sample) {
                              --stylingSamplesPending;
                              if (cancelled->load() || !sample.valid())
                                  return;
                              stylingSampleCache.insert(landscape, key, sample);
                              panel->setStylingSample(entry, sample);
                          });
    }
}

void Reader::fitSettings(bool opening)
{
    if (!general || (!opening && !settingsVisible()))
        return;
    // Settings uses the regular status bar even when opened from the Zen menu.
    // The menu still owns navigation during the first fit, before the panel shows.
    const int top = navigation ? navigation->statusHeight(false)
                               : int(metrics::panel::toolbarHeight - metrics::chrome::actionHeight);
    const int panelHeight = general->fitContent(QSize(width(), height() - top));
    general->setGeometry(0, top, width(), panelHeight);
}

void Reader::fitAppearance()
{
    const int top = navigation ? navigation->toolbarHeight() : int(metrics::panel::toolbarHeight);
    const int bottom = navigation ? navigation->contentBottom(size()) : height();
    // Leave space for the passage on short screens too. The sheet pages its controls.
    const bool sample = panels->currentIndex() == int(AppearancePage::Typography)
            && pageNeedsTextSample(appearanceSession()->image());
    const int reserved = sample ? qMin(int(ui::px(320)), (bottom - top) * 9 / 20) : 0;
    const int height = menu->fitHeight(width(), bottom - top - reserved);
    menu->setGeometry(panelBounds(height));
}

pageButtons::Buttons Reader::buttonControls() const
{
    auto buttons = services.buttonControls
            ? pageButtons::held(services.buttonControls(),
                                services.pageButtonsRotated && services.pageButtonsRotated())
            : pageButtons::Buttons{};
    for (auto &button : buttons) {
        QKeyEvent event(QEvent::KeyPress, button.key, Qt::NoModifier);
        const int nativeDirection = services.pageButtonDirection(&event);
        if (nativeDirection)
            button.defaultDirection = nativeDirection;
    }
    return buttons;
}

void Reader::saveButtonControls(const QJsonObject &actions)
{
    persistAppliedSetting(qt::object({ { pageButtons::preferenceKey,
                                         preferences.value(pageButtons::preferenceKey) } }),
                          qt::object({ { pageButtons::preferenceKey, actions } }));
    refresh();
}

bool Reader::settingsVisible() const
{
    return general && general->isVisible();
}

// The change applies before this runs. A failed write is rare: the change
// stays for this session and Settings shows the error.
void Reader::persistAppliedSetting(const QJsonObject &before, const QJsonObject &next)
{
    logSettingChanges(before, next);
    for (auto it = next.begin(); it != next.end(); ++it)
        preferences[it.key()] = it.value();
    ++appliedSettingWrites;
    QPointer<Reader> guard(this);
    preferencesWriter.post([path = book->paths().preferences(), before,
                            next] { return storage::updatePreferences(path, before, next); },
                           [guard](bool saved) {
                               qt::invoke(
                                       QCoreApplication::instance(),
                                       [guard, saved] {
                                           if (!guard)
                                               return;
                                           --guard->appliedSettingWrites;
                                           saves::settled();
                                           if (!saved)
                                               guard->showSettingsWriteError();
                                       },
                                       Qt::QueuedConnection);
                           });
}

void Reader::saveMarksSort(const QString &order)
{
    if (wordList)
        wordList->setSortOrder(order);
    if (preferences.value("marks_sort") == order)
        return;
    auto next = preferences;
    next["marks_sort"] = order;
    // A failed save puts back the order that is on disk.
    savePreferences(next, [this](bool saved) {
        if (saved)
            return;
        const auto restored = preferences.value("marks_sort").toString("position");
        if (bookmarkList.built())
            bookmarkList->setSortOrder(restored);
        if (wordList)
            wordList->setSortOrder(restored);
    });
}

storage::RecordWriter::Write Reader::preferenceWrite(const QJsonObject &next) const
{
    const auto before = appearance::globalPreferences(preferences);
    auto global = appearance::globalPreferences(next);
    // ReadingBook saves margin edits. Other settings can still have the opening values.
    appearance::rememberTextLayout(global, session->state());
    if (global == before)
        return {};
    return [path = book->paths().preferences(), before, global] {
        return storage::updatePreferences(path, before, global);
    };
}

void Reader::recordPreferenceChanges(const QJsonObject &next)
{
    logSettingChanges(preferences, next, restoringDefaults);
}

void Reader::writePreferences(const QJsonObject &next, PreferencesWritten done)
{
    auto write = preferenceWrite(next);
    if (!write) {
        recordPreferenceChanges(next);
        done(next, true);
        return;
    }
    // Known exception: a settings change waits for its write, so the caller
    // can undo exactly that change when the write fails, and Settings never
    // shows a save in progress. It happens on a tap in Settings, not on a
    // page turn.
    mainthread::AllowBlocking allow("settings write");
    if (!preferencesWriter.writeNow(std::move(write))) {
        showSettingsWriteError();
        done(next, false);
        return;
    }
    recordPreferenceChanges(next);
    done(next, true);
}

void Reader::applySettings()
{
    // Settings applies the choices in its own controls.
    if (!general || session->temporaryTypography())
        return;
    // Leaving an unanswered confirmation must not select or save defaults.
    general->dismissRestore();
    general->dismissStandbyConfirmation();
    general->dismissAutomaticOpeningConfirmation();
    general->dismissStandaloneModeConfirmation();
    // Apply the draft and these settings once its preview has opened.
    if (appearanceEdit.queued()
        && appearanceEdit.previewState() == AppearanceEditSession::PreviewState::Opening) {
        appearanceEdit.deferApply();
        return;
    }
    auto next = preferences;
    next["default_font_face"] = settingsDefaultFontFace;
    next["ui_font_face"] = customTheme.mainFace;
    next["ui_mono_font_face"] = settingsMonoFace;
    next["header_footer_font_face"] = settingsStripFace;
    next["dictionary_font_face"] = settingsDictionaryFontFace;
    next["dictionary_font_size"] = settingsDictionaryFontSize;
    next["dictionary_alignment"] = settingsDictionaryAlignment;
    next[websearch::preference] = settingsWebSearchProvider;
    next["ui_added_weight"] = settingsUiWeight;
    next["header_footer_added_weight"] = settingsStripWeight;
    next["ui_palette"] = customTheme.palette;
    next["ui_icon_color"] = ui::iconColorId(customTheme.iconColor);
    next["ui_icon_style"] = ui::iconStyleId(customTheme.icons);
    next.remove("ui_colorful_icons");
    next["ui_theme"] = general->selectedTheme;
    next.remove("playful_theme");
    next["publisher_page_numbers"] = publisherPageOption.checked();
    next["sideloaded_fonts_first"] = sideloadedFontsFirstOption.checked();
    if (settingsMenuGesture != pageNavigation::MenuGesture::Tap
        || preferences.contains(pageNavigation::menuGestureKey))
        next[pageNavigation::menuGestureKey] = pageNavigation::value(settingsMenuGesture);
    swipeLimits::write(next, settingsSwipeLimits);
    for (const auto &binding : preferenceCheckBindings)
        binding.apply(next);
    next["hide_tab_labels"] = hideTabLabelsOption.checked();
    // A chosen size is kept, also when it equals the platform's size, so it
    // stays when the platform's size changes. Restore defaults clears it.
    if (settingsInterfaceTextSize)
        next[appearance::interfaceTextSizeKey] = settingsInterfaceTextSize;
    else
        next.remove(appearance::interfaceTextSizeKey);
    next[appearance::softerDividersKey] = softerDividersOption.checked();
    next[features::debugModeKey] = debugModeOption.checked();
    next["save_looked_up_words"] = saveWordsOption.checked();
    next["zen_mode"] = zenModeOption.checked();
    if (services.turnOffWifi)
        next[wifiPowerSaverKey] = wifiPowerSaverOption.checked();
    if (services.readerStandbySupported)
        next[disableReaderStandbyKey] = disableStandbyOption.checked();
    next[remainingTime::preferenceKey] = settingsTimeRemainingFormat;
    next[secondaryNumberKey] = settingsSecondaryNumbers;
    next[headerfooter::percentageFormatKey] = settingsPercentageFormat;
    next[renderingMode::preferenceKey] = settingsRenderingMode;
    for (const auto *key : appearance::fallbackFontKeys)
        next[key] = settingsFontFaces.value(key).toString();
    next["bold_reading"] = bionicOption.checked() ? QStringLiteral("bold") : QStringLiteral("off");
    next["dark_mode"] = darkOption.checked();
    for (const auto *key : features::keys)
        next[key] = general->featurePreferences.value(key).toBool(false);
    next["hide_nonlinear_fragments"] = hideNonlinearOption.checked();
    next["inpage_footnotes"] = inpageFootnotesOption.checked();
    next["vertical_justification"] = settingsVerticalSpacing;
    next["vertical_spacing_scope"] = settingsVerticalSpacingScope;
    next.remove("columns");
    next["two_columns_landscape"] = settingsLandscapeColumns;
    next["chapter_starts_spread"] = settingsChapterSpread;
    next["column_spacing_percent"] = settingsColumnSpacing;
    next["word_spacing"] = settingsWordSpacing;
    next["paragraph_spacing"] = settingsParagraphSpacing;
    next["paragraph_indent"] = settingsParagraphIndent;
    next["paragraph_indent_skip_opening"] = settingsSkipOpeningIndent;
    for (const auto *key : appearance::normalizationKeys)
        next[key] = settingsBeautifier.value(key);
    next[appearance::normalizationPresetKey] = appearance::normalizationPreset(settingsBeautifier);
    next.remove("avoid_wasteful_styling");
    next["justification_tracking"] = settingsTracking;
    next["hanging_punctuation"] = settingsHangingPunctuation;
    next["widows_orphans"] = settingsWidowsOrphans;
    if (services.softwarePageAnimations)
        next[pageTurn::preferenceKey] = pageTurn::value(
                animationOption.checked() ? pageTurn::Style::Sweep : pageTurn::Style::Off);
    else
        next["page_animations"] = animationOption.checked();
    next["edge_light_gestures"] = edgeLightOption.checked();
    next["show_light_gesture_feedback"] = lightGestureFeedbackOption.checked();
    next["show_opening_cover"] = !openingCoverOption.checked();
    next.remove(pageNavigation::barVisibleKey);
    next["minimal_annotation_mode"] = minimalAnnotationOption.checked();
    if (services.canScheduleScreenRefresh())
        next["screen_refresh"] = kobalt::screenRefreshValue(screenRefreshMode);
    if (services.canUseStrongPageTurnRefresh())
        next[pageTurnRefreshStrengthKey] = pageTurnRefreshStrengthValue(refreshStrength);
    if (restoringPresets)
        textpresets::store(next, textpresets::restoreExamples(textpresets::load(next)));
    if (restoringDefaults) {
        next[kobalt::headerfooter::presetKey] = kobalt::headerfooter::presetValue(
                services.phoneLayout ? kobalt::headerfooter::Preset::Phone
                                     : kobalt::headerfooter::Preset::Default);
        next[kobalt::headerfooter::textKey] =
                kobalt::headerfooter::textSettings(kobalt::headerfooter::presetLayout(
                        services.phoneLayout ? kobalt::headerfooter::Preset::Phone
                                             : kobalt::headerfooter::Preset::Default));
    }
    const auto rotation = orientation->settings();
    for (auto it = rotation.begin(); it != rotation.end(); ++it)
        next[it.key()] = it.value();
    next = appearance::cleanPreferences(next);
    writePreferences(next, [this](const QJsonObject &applied, bool saved) {
        finishSettingsWrite(applied, saved);
    });
}

void Reader::syncLocationUnits()
{
    // Panels that are built later take the setting then.
    const bool screens = publisherPagesEnabled();
    if (bookmarkList.built())
        bookmarkList->useScreens = screens;
    if (searchPanel.built())
        searchPanel->useScreens = screens;
    pageScrubber->useScreens = screens;
    if (wordList)
        wordList->useScreens = screens;
}

void Reader::finishSettingsWrite(const QJsonObject &next, bool saved)
{
    if (!saved) {
        bionicOption.set(
                session->requestedAppearance().fields().value("bold_reading").toString("off")
                == "bold");
        minimalAnnotationOption.set(minimalAnnotationMode());
        settingsError->setText(strings::get("reader.could_not_save_reader_settings"));
        settingsError->show();
        appearanceEdit.cancelNavigation();
        refresh();
        return;
    }
    if (zenMode() != next.value("zen_mode").toBool(false))
        flashAfterZenSwitch = true;
    const bool pageLabelsChanged =
            publisherPagesEnabled() != next.value("publisher_page_numbers").toBool();
    preferences = next;
    updateReadingMenuTime();
    page->setLongPressDuration(pageNavigation::longPressDuration(preferences));
    session->setPublisherPageNumbers(publisherPagesEnabled());
    if (pageLabelsChanged) {
        syncLocationUnits();
        pageScrubber->refreshPageLabels();
        if (publisherPagesEnabled()) {
            QStringList positions;
            for (const auto &visit : linkHistory)
                positions.append(visit.position);
            if (!searchOriginal.isEmpty())
                positions.append(searchOriginal);
            if (!positions.isEmpty()) {
                QPointer<Reader> guard(this);
                session->printedPageLabels(
                        positions, [guard](const QHash<QString, QString> &labels) {
                            if (!guard || !guard->publisherPagesEnabled())
                                return;
                            for (auto &visit : guard->linkHistory)
                                if (labels.contains(visit.position))
                                    visit.printedPage = labels.value(visit.position);
                            if (labels.contains(guard->searchOriginal))
                                guard->searchOriginalPrintedPage =
                                        labels.value(guard->searchOriginal);
                            guard->syncNavigation();
                        });
            }
        }
    }
    const bool hideBook = hideBookOnSleepOption.checked();
    if (hideBook != book->hideBookOnSleepScreen()) {
        book->setHideBookOnSleepScreen(hideBook);
        if (services.sleepPrivacyChanged)
            services.sleepPrivacyChanged(book->identity(), hideBook);
        QJsonObject snapshot;
        book->checkpoint(&snapshot, true);
    }
    if (!features::enabled(preferences, features::Kosync)) {
        cancelKosync();
        kosyncClient->cancel();
        syncCoordinator->resetProgress();
        hideKosyncOpening();
    }
    if (!features::enabled(preferences, features::Words)) {
        ++savedLookupEpoch;
        lookupSnapshot = {};
        if (dictionaryPanel.built())
            dictionaryPanel->setSaved(false, false);
        if (wordNotice)
            wordNotice->hide();
    }
    if (!features::enabled(preferences, features::Annotations) && annotationMode)
        leaveAnnotations();
    // Panels that are not built yet read these settings when they are.
    if (bookmarkList.built())
        bookmarkList->setSortOrder(preferences.value("marks_sort").toString("position"));
    showMenuView();
    showNavigationBarButtons();
    // Most edits apply as they are selected. Restore defaults and a face
    // that was unavailable when Settings opened can still need applying.
    if (!ui::interfaceFontsMatch(themeDraft.mainFace, settingsMonoFace, settingsStripFace,
                                 settingsUiWeight, settingsStripWeight)
        || ui::tabIconColor(this)
                != displayIconColor(themeDraft.iconColor, hasColorDisplay(), services.brand,
                                    activePalette())
        || property("kobalt_icon_style").toInt() != int(themeDraft.icons)
        || property("kobalt_palette").toString() != activePalette())
        applyInterfaceFonts();
    if (dictionaryPanel.built()) {
        dictionaryPanel->setDefinitionFont(settingsDictionaryFontFace, settingsDictionaryFontSize);
        dictionaryPanel->setDefinitionAlignment(
                appearance::dictionaryTextAlignment(settingsDictionaryAlignment));
        dictionaryPanel->setWebSearchProvider(settingsWebSearchProvider);
    }
    navigation->setStatusVisible(!hideNativeStatus());
    const auto chrome = kobalt::headerfooter::select(preferences, services.phoneLayout);
    chromePreset = chrome.preset;
    page->chrome = chrome.layout;
    syncChromeControls();
    applyEdgeLight();
    if (chapterGraph.built())
        chapterGraph->setDense(preferences.value("dense_stats_chart").toBool(false));
    const auto requested = appearanceEdit.edited() && appearanceEdit.ready()
            ? appearanceEdit.preview()->requestedAppearance()
            : session->displayedAppearance().settings;
    QJsonObject settings;
    settings["default_font_face"] =
            settingsDefaultFontFace.isEmpty() ? QString(defaultFontFace) : settingsDefaultFontFace;
    for (const auto *key : appearance::fallbackFontKeys)
        settings[key] = preferences.value(key).toString();
    settings["dark_mode"] = darkOption.checked();
    settings["hide_nonlinear_fragments"] = hideNonlinearOption.checked();
    settings["inpage_footnotes"] = inpageFootnotesOption.checked();
    settings["vertical_justification"] = preferences.value("vertical_justification");
    settings["vertical_spacing_scope"] = preferences.value("vertical_spacing_scope");
    settings["columns"] = 1;
    settings["two_columns_landscape"] = preferences.value("two_columns_landscape");
    settings["chapter_starts_spread"] = preferences.value("chapter_starts_spread");
    settings["column_spacing_percent"] = settingsColumnSpacing;
    settings["word_spacing"] = settingsWordSpacing;
    settings["paragraph_spacing"] = settingsParagraphSpacing;
    settings["paragraph_indent"] = settingsParagraphIndent;
    settings["paragraph_indent_skip_opening"] = settingsSkipOpeningIndent;
    for (const auto *key : appearance::normalizationKeys)
        settings[key] = settingsBeautifier.value(key);
    settings["justification_tracking"] = settingsTracking;
    settings["hanging_punctuation"] = settingsHangingPunctuation;
    settings["widows_orphans"] = settingsWidowsOrphans;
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
    renderingMode::apply(preferences);
    const auto rendering = renderingMode::effective(renderingMode::fromPreferences(preferences));
    session->requestAppearance(requested.edited(appearance::Patch(settings)), bodySize(),
                               rendering == renderingMode::Mode::Accurate ? 0
                                       : rendering == renderingMode::Mode::Hybrid
                                       ? ReaderSession::hybridChapterMode
                                       : 1);
    applyingText = session->busy();
    if (appearanceEdit.destination() == AppearanceDestination::None)
        appearanceEdit.request(AppearanceDestination::Controls);
    appearanceEdit.beginApply(!session->busy() && appearanceEdit.edited() && appearanceEdit.ready()
                                      ? kobalt::reader::AppearanceEditSession::Retention::Reuse
                                      : kobalt::reader::AppearanceEditSession::Retention::Release);
    header->setGeometry(0, 0, width(), page->topHeight());
    header->setVisible(page->topHeight() > 0);
    // The option or Restore defaults can change the text size. refresh()
    // rebuilds the overlay once the reader is free.
    if (textSizeChanged())
        textSizeRebuildPending = true;
    refresh();
}

void Reader::setDenseGraph(bool dense)
{
    persistAppliedSetting(
            qt::object({ { "dense_stats_chart", preferences.value("dense_stats_chart") } }),
            qt::object({ { "dense_stats_chart", dense } }));
    refresh();
}

void Reader::toggleZenStats()
{
    // The panel changes at once; the choice saves on the writer thread.
    const bool shown = !preferences.value("zen_stats").toBool(false);
    persistAppliedSetting(qt::object({ { "zen_stats", !shown } }),
                          qt::object({ { "zen_stats", shown } }));
    syncNavigation();
}

void Reader::applyDarkMode(bool enabled)
{
    // A page that is still rendering keeps its mode; the next refresh puts
    // the box back.
    if (pendingDarkMode >= 0 || session->busy() || session->temporaryTypography()) {
        refresh();
        return;
    }
    if (settingsError) {
        settingsError->clear();
        settingsError->hide();
    }
    // Apply at once and save afterwards, so the screen never waits for storage.
    persistAppliedSetting(qt::object({ { "dark_mode", preferences.value("dark_mode") } }),
                          qt::object({ { "dark_mode", enabled } }));
    pendingDarkMode = enabled;
    session->setDarkMode(enabled);
    if (appearanceEdit.preview())
        appearanceEdit.preview()->setDarkMode(enabled);
    refresh();
}

void Reader::applyBoldReading(bool enabled)
{
    if (session->temporaryTypography())
        return;
    const auto mode = enabled ? QStringLiteral("bold") : QStringLiteral("off");
    auto next = preferences;
    next["bold_reading"] = mode;
    writePreferences(next, [this, mode](const QJsonObject &applied, bool saved) {
        if (!saved) {
            bionicOption.set(
                    session->requestedAppearance().fields().value("bold_reading").toString("off")
                    == "bold");
            return;
        }
        preferences = applied;
        // The mode can apply after a text size rebuild that left Settings unbuilt.
        if (settingsError) {
            settingsError->clear();
            settingsError->hide();
        }
        session->editAppearance(appearance::Patch(qt::object({ { "bold_reading", mode } })));
        // Keep a pending typography draft in the same mode, including a preview
        // that has not finished opening yet.
        if (appearanceEdit.preview()) {
            mutateAppearance([mode](ReaderSession &preview) {
                preview.editAppearance(appearance::Patch(qt::object({ { "bold_reading", mode } })));
            });
        }
        refresh();
    });
}

void Reader::applyAutomaticOpening(bool enabled)
{
    if (!services.automaticBookOpening || !services.setAutomaticBookOpening)
        return;
    if (automaticOpeningOption.widget)
        automaticOpeningOption.widget->setEnabled(false);
    services.setAutomaticBookOpening(enabled, [guard = QPointer<Reader>(this)](bool saved) {
        if (!guard)
            return;
        guard->automaticOpeningOption.set(guard->services.automaticBookOpening());
        if (guard->automaticOpeningOption.widget)
            guard->automaticOpeningOption.widget->setEnabled(true);
        // A text size change can rebuild Settings meanwhile.
        if (!guard->settingsError)
            return;
        if (!saved) {
            guard->settingsError->setText(
                    strings::get("native_ui.could_not_save_reader_preference"));
            guard->settingsError->show();
            return;
        }
        guard->settingsError->clear();
        guard->settingsError->hide();
    });
}

void Reader::applyStandaloneMode(bool enabled)
{
    if (!services.standaloneMode || !services.setStandaloneMode)
        return;
    // A saved choice restarts the device, which applies it.
    services.setStandaloneMode(enabled, [guard = QPointer<Reader>(this), enabled](bool saved) {
        if (!guard)
            return;
        if (!saved) {
            guard->standaloneModeOption.set(guard->services.standaloneMode());
            // A text size change can rebuild Settings meanwhile.
            if (guard->settingsError) {
                guard->settingsError->setText(
                        strings::get("native_ui.could_not_save_reader_preference"));
                guard->settingsError->show();
            }
            return;
        }
        guard->standaloneModeOption.set(enabled);
        if (guard->settingsError) {
            guard->settingsError->setText(strings::get("native_ui.restarting_device"));
            guard->settingsError->show();
        }
    });
}

namespace {
constexpr auto preparedPalette = "kobalt_prepared_palette";

bool applyControlTheme(QWidget *widget, const QPalette &colors, QWidget *root)
{
    // Native controls manage their own source colors and cached icons.
    for (auto *ancestor = widget; ancestor && ancestor != root; ancestor = ancestor->parentWidget())
        if (ancestor->property("reader_native_colors").toBool())
            return false;
    ui::applyReaderPalette(widget, colors);
    textRefresh(widget);
    if (auto *button = qobject_cast<QPushButton *>(widget))
        kobalt::ui::refreshButtonIcon(button);
    return true;
}
} // namespace

void PreparedControls::theme(const ReaderHostServices &host, const QJsonObject &preferences)
{
    auto *root = holder.get();
    const auto style = savedInterfaceStyle(preferences);
    const bool color = host.colorDisplay && host.colorDisplay();
    const auto paletteId = host.colorSchemes && color ? style.palette : QString();
    const bool dark = preferences.value("dark_mode").toBool();
    const bool softer = preferences.value(appearance::softerDividersKey).toBool();
    const int iconColor = int(displayIconColor(style.iconColor, color, host.brand, paletteId));
    root->setProperty("kobalt_palette", paletteId);
    root->setProperty("reader_dark", dark);
    root->setProperty(ui::softerDividersProperty, softer);
    root->setProperty("kobalt_icon_style", int(style.icons));
    root->setProperty("kobalt_icon_color", iconColor);
    const auto colors = ui::readerPalette(root->palette(), dark, paletteId, softer);
    themeColors = colors;
    ui::applyReaderPalette(root, colors);
    for (auto *widget : root->findChildren<QWidget *>()) {
        if (applyControlTheme(widget, colors, root))
            widget->setProperty(preparedPalette, widget->palette());
    }
}

bool PreparedControls::matchesTheme(const QWidget *reader, const QPalette &colors) const
{
    if (themeColors != colors)
        return false;
    for (const auto *key : { "reader_dark", "kobalt_palette", ui::softerDividersProperty,
                             "kobalt_icon_style", "kobalt_icon_color" })
        if (holder->property(key) != reader->property(key))
            return false;
    return true;
}

void Reader::themeWidget(QWidget *widget, const QPalette &colors)
{
    // Reparenting under a host style sheet can replace a control's palette.
    if (reusePreparedTheme) {
        const auto prepared = widget->property(preparedPalette);
        if (prepared.isValid() && prepared.value<QPalette>() == widget->palette())
            return;
    }
    applyControlTheme(widget, colors, this);
}

void Reader::applyTheme(bool dark)
{
    const auto paletteId = activePalette();
    const bool softer = preferences.value(appearance::softerDividersKey).toBool();
    if (themeReady && darkTheme == dark && property("kobalt_palette").toString() == paletteId
        && ui::softerDividers(this) == softer)
        return;
    // The first theme is part of showing the reader.
    const bool first = !themeReady;
    QElapsedTimer theming;
    theming.start();
    themeReady = true;
    darkTheme = dark;
    // Theme this window only. Nickel keeps its own palette when we close.
    setProperty("kobalt_palette", paletteId);
    setProperty(ui::softerDividersProperty, softer);
    const auto colors = ui::readerPalette(palette(), dark, paletteId, softer);
    themePalette = colors;
    setProperty("reader_dark", dark);
    reusePreparedTheme = first && services.preparedControls->matchesTheme(this, colors);
    ui::applyReaderPalette(this, colors);
    textRefresh(this);
    for (auto *widget : findChildren<QWidget *>())
        themeWidget(widget, colors);
    update();
    if (first)
        openingStages["theme_ms"] = theming.nsecsElapsed() / 1e6;
}

// Resolve the displayed book face and retain its bytes for GUI text. Publisher
// faces use the current text face, with the configured reading default as fallback.
QString Reader::bookFace()
{
    QString face = session->fontFace();
    if (face.isEmpty())
        face = session->state().value("text_font_face").toString();
    bool loadable = false;
    for (const auto &font : session->fontCatalog())
        loadable |= font.family == face;
    if (!loadable) {
        face = session->state().value("default_font_face").toString(kobalt::defaultFontFace);
        if (!session->fontFaces().contains(face))
            face = QString::fromLatin1(kobalt::defaultFontFace);
    }
    registerPickerFonts(face);
    return face;
}

void Reader::registerPickerFonts(const QString &family)
{
    // Private text uses these faces without adding them to Qt's font database. Adding
    // a font there and removing it when the reader closes makes Qt rebuild the
    // whole database on the next text it draws, Nickel's Home included. On the
    // Mac that rebuild was about 100 ms of a 125 ms close.
    const auto registerFont = [](const QString &path, const QString &family) {
        ui::registerPrivateInterfaceFont(path, family);
    };
    // Match the engine's source precedence so duplicate sideloads cannot
    // replace a bundled face in private text.
    // Qt 5.2 on firmware 4 keeps the first face it sees for a weight and
    // slant. A bold face whose PANOSE weight says "medium" is filed under
    // normal weight there, so register each family's regular face first.
    for (const auto &font : session->fontCatalog()) {
        if (!family.isEmpty() && font.family != family)
            continue;
        if (family.isEmpty() && font.origin == FontOrigin::Interface) {
            const auto requested = appearanceEdit.edited() && appearanceEdit.ready()
                    ? appearanceEdit.preview()->requestedAppearance()
                    : session->displayedAppearance().settings;
            if (font.family != supplementalFontFamily(session->state().value("language").toString())
                && font.family
                        != preferences.value("default_font_face").toString(kobalt::defaultFontFace)
                && font.family != requested.fields().value("font_face").toString())
                continue;
        }
        for (const auto &file : font.files)
            if (file.contains("Regular", Qt::CaseInsensitive))
                registerFont(file, font.family);
        for (const auto &file : font.files)
            if (!file.contains("Regular", Qt::CaseInsensitive))
                registerFont(file, font.family);
    }
}

void Reader::resizeText(QSize viewport)
{
    if (!isVisible() || closing)
        return;
    if (viewport.isEmpty())
        viewport = bodySize();
    kobalt::diagnostic(
            "reader-resize-text",
            { { "viewport_width", viewport.width() },
              { "viewport_height", viewport.height() },
              { "target", appearanceEdit.preview() ? "preview" : "main" },
              { "main_busy", session->busy() },
              { "preview_busy", appearanceEdit.preview() && appearanceEdit.preview()->busy() },
              { "updates_enabled", updatesEnabled() },
              { "resize_pending", resizePending } },
            false);
    // The chapter preview is the visible page while editing. Reflow the
    // whole book once when applying the final size and appearance.
    bool resizedPreview = false;
    if (appearanceEdit.panelOpen()) {
        if (viewport != appearanceViewport) {
            mutateAppearance([viewport](ReaderSession &preview) { preview.resize(viewport); },
                             viewport);
            resizedPreview = true;
        }
    } else
        session->resize(viewport);
    applyingText = session->busy();
    if (!resizedPreview)
        refresh();
    kobalt::diagnostic(
            "reader-resize-refresh-return",
            { { "viewport_width", viewport.width() },
              { "viewport_height", viewport.height() },
              { "target", appearanceEdit.preview() ? "preview" : "main" },
              { "main_busy", session->busy() },
              { "preview_busy", appearanceEdit.preview() && appearanceEdit.preview()->busy() },
              { "updates_enabled", updatesEnabled() },
              { "resize_pending", resizePending } },
            false);
}

void Reader::selectPanel(int index)
{
    session->cancelPendingTurn();
    lightPopup->hide();
    chapterGraph.hideIfBuilt();
    if (settingsVisible()) {
        appearanceEdit.request(index == 0 ? AppearanceDestination::Text
                                          : AppearanceDestination::Layout);
        applySettings();
    } else if (menu->isVisible()
               && (panels->currentIndex() == index
                   || (index == int(kobalt::reader::AppearancePage::Layout)
                       && panels->currentIndex()
                               != int(kobalt::reader::AppearancePage::Typography)))) {
        // The Layout tab closes the header and footer pages too.
        finishPreview();
    } else
        openPanel(index);
}

void Reader::openPanel(int index)
{
    if (session->temporaryTypography())
        return;
    if (session->busy())
        return;
    ensureAppearance();
    session->cancelPendingTurn();
    appearanceEdit.cancelDeferredApply();
    // Only the selected font is drawn here. Load the other faces when the
    // font picker opens, and do not read font files for the Layout panel.
    if (index == 0 && !session->fontFace().isEmpty())
        registerPickerFonts(session->fontFace());
    panels->setCurrentIndex(index);
    if (!menu->isVisible() && !appearanceEdit.preview()) {
        warmAttemptGeneration = 0;
    }
    appearanceEdit.setPanelOpen(true);
    appearanceViewport = bodySize();
    appearanceEdit.cancelNavigation();
    if (general)
        general->hide();
    choices.hideIfBuilt();
    bottomControls->hide();
    topControls->show();
    // Finish layout while hidden so showing the panel does not invalidate
    // its previous position in the reading area. Include variable-font rows.
    syncAppearanceControls(false);
    if (navigation)
        menu->setGeometry(navigation->panelBounds(size(), menu->height()));
    menu->show();
    if (navigation)
        navigation->stackPanel(menu);
    else
        menu->raise();
    menu->layout()->activate();
    refresh();
}

void Reader::schedulePreviewWarm()
{
    if (!appearanceEdit.panelOpen() || !menu->isVisible() || settingsVisible()
        || appearanceEdit.preview() || session->busy() || lifecycleHidden || exitPending)
        return;
    const quint64 panelGeneration = appearanceEdit.panelGeneration();
    if (warmAttemptGeneration == panelGeneration || warmScheduledGeneration == panelGeneration)
        return;
    warmScheduledGeneration = panelGeneration;
    QTimer::singleShot(0, this, [this, panelGeneration] {
        if (warmScheduledGeneration == panelGeneration)
            warmScheduledGeneration = 0;
        if (appearanceEdit.panelGeneration() != panelGeneration || !appearanceEdit.panelOpen()
            || !menu->isVisible() || settingsVisible() || appearanceEdit.preview()
            || session->busy() || lifecycleHidden || exitPending)
            return;
        warmAttemptGeneration = panelGeneration;
        appearanceEdit.open(
                *session, bodySize(), [this] { refresh(); },
                [this] {
                    if (!appearanceEdit.edited() && !appearanceEdit.ready()) {
                        appearanceEdit.resetPreview();
                        appearanceEdit.clearError();
                        return;
                    }
                    if (exitPending || appearanceEdit.finishPending()
                        || appearanceEdit.externalDestination())
                        resumeAppearanceApply();
                    else
                        refresh();
                });
    });
}

void Reader::mutateAppearance(std::function<void(ReaderSession &)> operation, QSize viewport)
{
    diagnostic("appearance-preview-request", {}, false);
    appearanceViewport = viewport.isEmpty() ? bodySize() : viewport;
    appearanceEdit.mutate(
            *session, appearanceViewport, [this] { refresh(); },
            [this] {
                diagnostic("appearance-preview-opened",
                           { { "ready", appearanceEdit.ready() },
                             { "failed", !appearanceEdit.error().isEmpty() } },
                           false);
                if (exitPending || appearanceEdit.finishPending()
                    || appearanceEdit.externalDestination())
                    resumeAppearanceApply();
                else
                    refresh();
            },
            std::move(operation));
    refresh();
}

void Reader::finishPreview()
{
    if (session->temporaryTypography())
        return;
    if (!appearanceEdit.panelOpen())
        return;
    if (appearanceEdit.preview() && !appearanceEdit.edited()) {
        appearanceEdit.resetPreview();
        appearanceEdit.clearError();
    }
    if (appearanceEdit.preview() && !appearanceEdit.ready() && !appearanceEdit.error().isEmpty()) {
        // A failed preview has no settings to apply. Dismiss it without
        // trapping the reader now that panels have no Cancel action.
        orientation->configure(preferences);
        appearanceEdit.resetPreview();
        appearanceEdit.setPanelOpen(false);
        appearanceEdit.cancelDeferredApply();
        choices.hideIfBuilt();
        menu->hide();
        if (appearanceEdit.destination() == AppearanceDestination::Reading) {
            topControls->hide();
            bottomControls->hide();
        } else
            showControls();
        if (!appearanceEdit.panelDestination())
            appearanceEdit.clearDestination();
        refresh();
        return;
    }
    // Finish opening the draft before applying it to the reading session.
    if (appearanceEdit.preview() && !appearanceEdit.ready()) {
        appearanceEdit.deferApply();
        return;
    }
    appearanceEdit.cancelDeferredApply();
    auto next = preferences;
    const auto rotation = orientation->settings();
    for (auto it = rotation.begin(); it != rotation.end(); ++it)
        next[it.key()] = it.value();
    if (next == preferences) {
        finishPreviewWrite(next, true);
        return;
    }
    writePreferences(next, [this](const QJsonObject &applied, bool saved) {
        finishPreviewWrite(applied, saved);
    });
}

void Reader::finishPreviewWrite(const QJsonObject &next, bool saved)
{
    if (!saved) {
        appearanceEdit.cancelNavigation();
        appearanceEdit.setError(strings::get("reader.could_not_save_reader_settings"));
        refresh();
        return;
    }
    preferences = next;
    appearanceEdit.clearError();
    const QSize viewport = bodySize();
    if (appearanceEdit.ready())
        session->requestAppearance(appearanceEdit.preview()->requestedAppearance(), viewport);
    else if (session->image().size() != viewport)
        session->requestAppearance(session->displayedAppearance().settings, viewport);
    header->setGeometry(0, 0, width(), page->topHeight());
    header->setVisible(page->topHeight() > 0);
    if (appearanceEdit.destination() == AppearanceDestination::None)
        appearanceEdit.request(AppearanceDestination::Controls);
    applyingText = session->busy();
    appearanceEdit.beginApply();
    refresh();
}

// Continues a Settings or panel apply that waited for the preview to open.
void Reader::resumeAppearanceApply()
{
    if (settingsVisible())
        applySettings();
    else
        finishPreview();
}

// The right edge also needs adjustable warmth and can be turned off separately.
void Reader::applyEdgeLight()
{
    page->brightnessEdge =
            preferences.value("edge_light_gestures").toBool(true) && services.lightAvailable();
    page->warmthEdge = page->brightnessEdge && warmthSupported
            && !preferenceCheckValue(preferences, PreferenceCheck::DisableWarmthSwipes);
    if (lightPopup) {
        lightPopup->setEdgeGesturesEnabled(page->brightnessEdge, page->warmthEdge);
    }
}

QString Reader::interfaceTheme() const
{
    return savedThemeId(preferences);
}

bool Reader::interfaceFontFits(const QString &family) const
{
    if (family.isEmpty())
        return true;
    for (const auto &font : session->fontCatalog())
        if (font.family == family)
            return fitsInterfaceFont(font);
    return true;
}

void Reader::loadThemeSettings()
{
    customTheme = customInterfaceStyle(preferences);
    settingsMonoFace = preferences.value("ui_mono_font_face").toString();
    settingsStripFace = preferences.value("header_footer_font_face").toString();
    settingsUiWeight = preferences.value("ui_added_weight").toInt();
    settingsStripWeight = preferences.value("header_footer_added_weight").toInt(2);
    for (auto *face : { &customTheme.mainFace, &settingsMonoFace, &settingsStripFace })
        if (!session->fontFaces().contains(*face) || !interfaceFontFits(*face))
            face->clear();
    const auto savedTheme = interfaceTheme();
    themeDraft = savedTheme == "custom" ? customTheme : themePreset(savedTheme);
}

void Reader::markThemeCustom()
{
    customTheme = themeDraft;
    applyInterfaceFonts();
    general->selectTheme(QStringLiteral("custom"), themeDraft);
}

void Reader::applyTextSize()
{
    // Settings applies and saves its drafts with the option, as when it
    // closes. The save marks the rebuild pending. The apply closes Settings,
    // so the rebuild opens it again.
    const bool reopenSettings = settingsVisible();
    if (reopenSettings)
        applySettings();
    rebuildForTextSize(reopenSettings);
}

bool Reader::textSizeChanged() const
{
    // A chosen size equal to the size in effect, such as 100% at the
    // standard platform size, changes nothing on screen.
    const int chosen = appearance::interfaceTextSize(preferences);
    return qRound(ui::textScale() * 100)
            != (chosen ? chosen : qRound(ui::platformTextScale() * 100));
}

void Reader::rebuildForTextSize(bool reopenSettings)
{
    if (!textSizeRebuildPending)
        return;
    // A later save went back to the current size.
    if (!textSizeChanged()) {
        textSizeRebuildPending = false;
        return;
    }
    // A later attempt waits until Settings has closed again.
    if (overlayRebuildBlocked() || (!reopenSettings && settingsVisible()))
        return;
    textSizeRebuildPending = false;
    rebuildOverlay(reopenSettings);
}

bool Reader::overlayRebuildBlocked() const
{
    if (!canReload() || closingForReload || !isVisible() || lifecycleHidden || services.suspended()
        || exportRunning || book->deviceTransition() || session->busy()
        || session->temporaryTypography() || resizePending || resizeTimer.isActive()
        || appearanceEdit.applying() || appearanceEdit.queued() || appearanceEdit.finishPending()
        || appearanceEdit.panelOpen() || stylingSamplesPending > 0)
        return true;
    // Navigate, a scrub of the page bar or a light swipe. The rebuild would
    // cancel the scrub, and a new light panel would reset the brightness.
    if (seekOpen || pageScrubber->selecting() || lightGestureActive)
        return true;
    // A selection, a lookup or a link that is still on its way.
    if (annotationDrag.phase != AnnotationDrag::Phase::Idle || annotationDrag.requestPending
        || annotationSaving || lookupPending || linkPending || revealingLinks)
        return true;
    // Prompts about the book keep their state in their widgets.
    if (syncDialog || finishDialog || kosyncDialog || closeSaveError || shutdownNotice
        || noteEditor)
        return true;
    // Any open dialog, sheet or panel but Settings itself. The passive
    // notices hide on their own timers, without a refresh, so they never hold
    // the rebuild back.
    for (const auto *widget : popups())
        if (widget && widget != busyNotice && widget != brightnessNotice
            && widget != annotationModeNotice && widget->isVisible())
            return true;
    for (const QWidget *widget : std::initializer_list<const QWidget *>{
                 sleepGallery, sleepEditor, greetingEditor, textPresetGallery, textPresetEditor,
                 textPresetActions, activityWelcome, acknowledgments, dictionaryPanel.built(),
                 linkPanel.built(), searchPanel.built(), bookmarkList.built(), chapterGraph.built(),
                 lightPopup, choices.built() })
        if (widget && widget->isVisible())
            return true;
    if (activityOpen())
        return true;
    // Also a dialog that no member follows.
    for (const auto *child : findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if (child != busyNotice && child->isVisible()
            && dynamic_cast<const ui::ModalOverlay *>(child))
            return true;
    return false;
}

void Reader::rebuildOverlay(bool reopenSettings)
{
    DiagnosticOperation timing("reader-overlay-rebuild");
    const bool controlsShown = reopenSettings || topControls->isVisible();
    // Nothing paints until the new overlay is in place. The whole swap runs
    // in this call, without the event loop.
    // Nothing turns updates off while a rebuild can start; see
    // overlayRebuildBlocked().
    Q_ASSERT(updatesEnabled());
    const bool updates = updatesEnabled();
    setUpdatesEnabled(false);
    rebuildingOverlay = true;
    reusePreparedTheme = false;
    tearDownOverlay();
    ui::setInterfaceTextSize(appearance::interfaceTextSize(preferences));
    // The window's font and looks hold text sizes, which the new widgets inherit.
    setFont(ui::interfaceFont());
    ui::styleRoot(this);
    ui::restyleTree(this);
    page->setFont(ui::headerFooterFont());
    // The new sheet gives the window and the page its own colors back.
    QSet<QWidget *> before;
    if (themeReady) {
        ui::applyReaderPalette(this, themePalette);
        textRefresh(this);
    }
    for (auto *widget : findChildren<QWidget *>()) {
        before.insert(widget);
        if (themeReady)
            themeWidget(widget, themePalette);
    }
    // As ensureAppearance() does: dark controls take their colors as they are
    // built, light ones need the full palette pass.
    const auto dark = property("reader_dark");
    const bool builtInDarkTheme = themeReady && dark.toBool();
    if (!builtInDarkTheme)
        setProperty("reader_dark", QVariant());
    buildOverlay();
    if (!builtInDarkTheme)
        setProperty("reader_dark", dark);
    QVector<QWidget *> added;
    for (auto *widget : findChildren<QWidget *>())
        if (!before.contains(widget)) {
            widget->ensurePolished();
            added.append(widget);
        }
    for (auto *widget : added) {
        if (themeReady)
            themeWidget(widget, themePalette);
        else
            textRefresh(widget);
    }
    rebuildingOverlay = false;
    controlsStale = true;
    placeOverlays();
    // State that only the old widgets held.
    updateMenuStatus(true);
    if (wifiReported)
        menuWifi->setStatus(lastWifi.enabled, lastWifi.connected, lastWifi.strength);
    if (bluetoothReported)
        menuBluetooth->setStatus(lastBluetooth.enabled, lastBluetooth.connected);
    // The panels over the page take the reader's state for them when they
    // are built again; see OverlayPiece.
    syncBookmarks();
    syncAnnotationControls();
    updateLinkReturn();
    refreshRenderNotice();
    updateOrientationBlock();
    if (controlsShown)
        showControls();
    if (reopenSettings) {
        openSettings();
        if (settingsVisible()) {
            if (textSizeFromTheming)
                general->openTheming();
            else
                general->openDisplay();
            fitSettings();
            // Settings paints in the next frame. Lay out now, or it paints once
            // at its old geometry and again when the layout runs.
            settleWidgets();
            // The layout can change the height of wrapped rows. Cut the
            // option pages again from the final rows, or Settings refits and
            // paints a second time after this frame.
            fitSettings();
            general->showOptionsPageWith(textSizeFromTheming ? general->themingTextSizeButton
                                                             : general->textSizeButton);
        }
    }
    page->refreshStrips();
    requestFlash("text-size");
    refresh();
    // The steps above ask for layouts too. Run them before the window paints
    // again, so that its next frame is complete and no second frame follows.
    settleWidgets();
    setUpdatesEnabled(updates);
}

void Reader::settleWidgets()
{
    // New widgets and widgets placed while hidden still have events on their
    // way. Each widget posts a polish request when it is made, and a button
    // asks for a layout when it handles it. Showing or painting sends the
    // move and resize events of a widget placed while hidden. Delivered after
    // the next frame, they lay out and paint a second one. Deliver them now.
    // A parent's layout can ask its children to lay out again, so a second
    // pass takes those.
    for (int pass = 0; pass < 2; ++pass) {
        for (auto *widget : findChildren<QWidget *>()) {
            if (widget->isWindow())
                continue;
            QCoreApplication::sendPostedEvents(widget, QEvent::PolishRequest);
            if (widget->testAttribute(Qt::WA_PendingMoveEvent)) {
                widget->setAttribute(Qt::WA_PendingMoveEvent, false);
                QMoveEvent move(widget->pos(), widget->pos());
                QCoreApplication::sendEvent(widget, &move);
            }
            if (widget->testAttribute(Qt::WA_PendingResizeEvent)) {
                widget->setAttribute(Qt::WA_PendingResizeEvent, false);
                QResizeEvent resize(widget->size(), QSize());
                QCoreApplication::sendEvent(widget, &resize);
            }
        }
        QCoreApplication::sendPostedEvents(this, QEvent::LayoutRequest);
        for (auto *widget : findChildren<QWidget *>())
            QCoreApplication::sendPostedEvents(widget, QEvent::LayoutRequest);
    }
    // A widget shown while the window's updates are off posts itself a later
    // update. With updates still off it drops it here; the frame that
    // follows covers the whole window, so it would only paint again.
    if (!updatesEnabled())
        for (auto *widget : findChildren<QWidget *>())
            QCoreApplication::sendPostedEvents(widget, QEvent::UpdateLater);
}

bool Reader::closeForReload()
{
    if (!canReload())
        return false;
    closingForReload = true;
    // Keep the last frame until the host covers it. Closing Settings and
    // disabling the controls would otherwise paint.
    setUpdatesEnabled(false);
    close();
    if (!exitPending && !closing) {
        abandonReload();
        return false;
    }
    return true;
}

void Reader::showReloadStep()
{
    if (!closingForReload)
        return;
    if (!updatesEnabled()) {
        // The screen still shows the frame from before the close. Everything
        // behind the step changed since, so the whole screen draws again.
        requestFlash("reload-step");
        setUpdatesEnabled(true);
        // Callers show their step first. Draw it in one frame now, before a
        // flush from elsewhere can send the old pixels to the screen.
        paintPendingNow();
    }
    if (reloadInterrupted)
        reloadInterrupted();
}

void Reader::resumeReloadFreeze()
{
    if (!closingForReload || !updatesEnabled() || lifecycleHidden)
        return;
    // A step was answered and the close goes on. Keep that frame until the
    // host covers it.
    repaint();
    setUpdatesEnabled(false);
}

void Reader::paintPendingNow()
{
    // Draw what is queued in one frame, now, and leave nothing queued that
    // would publish the same pixels again. A repaint() would draw the whole
    // window and still leave the queued request to flush a second time.
    // Where Qt queues the frame with the platform window instead, nothing
    // paints here and the frame follows from the event loop as usual.
    for (auto *widget : findChildren<QWidget *>())
        QCoreApplication::sendPostedEvents(widget, QEvent::UpdateLater);
    QCoreApplication::sendPostedEvents(this, QEvent::UpdateLater);
    QCoreApplication::sendPostedEvents(window(), QEvent::UpdateRequest);
}

void Reader::abandonReload()
{
    if (!closingForReload)
        return;
    // Sleep or a cancelled step ends the reload. Paint as usual again, without
    // a frame of its own: sleep or the step's own close draws next.
    if (!updatesEnabled())
        setUpdatesEnabled(true);
    if (reloadInterrupted)
        reloadInterrupted();
    closingForReload = false;
}

void Reader::applyThemeFonts()
{
    reusePreparedTheme = false;
    setProperty("kobalt_icon_color",
                int(displayIconColor(themeDraft.iconColor, hasColorDisplay(), services.brand,
                                     activePalette())));
    setProperty("kobalt_icon_style", int(themeDraft.icons));
    ui::setInterfaceFontFamily(themeDraft.mainFace);
    ui::setInterfaceMonoFontFamily(settingsMonoFace);
    ui::setHeaderFooterFontFamily(settingsStripFace);
    ui::setInterfaceAddedWeight(settingsUiWeight);
    ui::setHeaderFooterAddedWeight(settingsStripWeight);
}

void Reader::applyInterfaceFonts()
{
    if (diagnosticsActive())
        diagnostic("interface-fonts-applied", QJsonObject(), DiagnosticSeverity::Activity);
    for (const auto &face : { themeDraft.mainFace, settingsMonoFace, settingsStripFace })
        if (!face.isEmpty())
            registerPickerFonts(face);
    // Read the chosen faces now, so a later screen cannot find them unreadable.
    ui::keepPrivateInterfaceFamilies({ themeDraft.mainFace, settingsMonoFace, settingsStripFace });
    const int previousStripWeight = ui::headerFooterAddedWeight();
    const int previousUiWeight = ui::interfaceWeight();
    const auto previousUi = ui::interfaceFont().family(),
               previousStrip = ui::headerFooterFont().family(),
               previousMono = ui::chromeFont().family();
    // Apply the palette before the fonts. A new palette replaces the colors
    // that style sheets gave each widget. A new interface font then changes
    // the reader's sheet, and its one repolish gives those colors back.
    const auto previousPalette = property("kobalt_palette").toString();
    if (themeReady)
        applyTheme(darkTheme);
    applyThemeFonts();
    if (previousUi == ui::interfaceFont().family() && previousMono == ui::chromeFont().family()) {
        const bool weightChanged = previousUiWeight != ui::interfaceWeight();
        if (previousStrip != ui::headerFooterFont().family()
            || previousStripWeight != ui::headerFooterAddedWeight()) {
            ui::restyle(page);
            page->setFont(ui::headerFooterFont());
            page->refreshStrips();
            syncChromeControls();
        }
        // Without a new font nothing repolishes below, so a new palette would
        // keep the text colors it put over the sheets' colors.
        if (property("kobalt_palette").toString() != previousPalette || weightChanged)
            ui::refreshInterfaceText(this);
        if (weightChanged)
            fitSettings();
        return;
    }
    // Restyling takes a while on a Kobo, so a notice with a bar shows first.
    // The work runs on this thread, so the bar is painted by hand: empty before
    // the widgets restyle, half full before the reader's sheet repolishes the
    // whole window, which is most of the work.
    const bool notice = isVisible();
    const auto text = strings::get("reader.applying_theme");
    const auto showProgress = [this, &text](int percent) {
        const auto changed = busyNotice->progressUpdateRect(percent, text);
        busyNotice->setDelayedProgress(true, 1000, percent, text);
        if (changed.isValid())
            window()->repaint(changed);
    };
    if (notice) {
        showProgress(0);
        busyNotice->repaint();
    }
    setFont(ui::interfaceFont());
    ui::restyleTree(this);
    if (notice)
        showProgress(50);
    page->setFont(ui::headerFooterFont());
    ui::refreshInterfaceText(this);
    fitSettings();
    if (notice)
        busyNotice->setDelayedProgress(false, 0, 0);
}

int Reader::platformTextSizePercent() const
{
    return qRound(ui::platformTextScale() * 100);
}

void Reader::showTextSizeRows()
{
    const int size =
            settingsInterfaceTextSize ? settingsInterfaceTextSize : platformTextSizePercent();
    const auto caption = strings::localizedPercent(size).toUpper();
    for (auto *row : { general->textSizeButton, general->themingTextSizeButton })
        if (row)
            row->setCaption(caption);
}

void Reader::openTextSizeDialog(bool theming)
{
    if (!general || (textSizeDialog && textSizeDialog->isVisible()))
        return;
    // A closed dialog can still wait for its deletion.
    delete textSizeDialog.data();
    textSizeFromTheming = theming;
    auto *dialog = new TextSizeDialog(this);
    textSizeDialog = dialog;
    // The dialog hides before it calls back. It goes after the call.
    dialog->cancelled = [dialog] { dialog->deleteLater(); };
    dialog->applied = [this, dialog](int percent) {
        dialog->deleteLater();
        settingsInterfaceTextSize = percent;
        showTextSizeRows();
        // The new size builds Settings again, with the row that was tapped.
        // That waits for the Apply click to return.
        qt::later(0, this, [this] { applyTextSize(); });
    };
    prepareNewWidgets(dialog);
    const int platform = platformTextSizePercent();
    // Kobo's larger size is Large Print. Elsewhere only desktop and Android
    // report a larger size, which is their system text size.
    auto note = TextSizeDialog::DefaultNote::None;
    if (platform > 100)
        note = services.brand == ReaderBrand::Kobo ? TextSizeDialog::DefaultNote::LargePrint
                                                   : TextSizeDialog::DefaultNote::SystemTextSize;
    dialog->open(settingsInterfaceTextSize ? settingsInterfaceTextSize : platform, platform, note);
    raisePopups();
}

void Reader::showSettingsFonts()
{
    auto *panel = general;
    for (const auto section : { SettingsPage::System, SettingsPage::Theming, SettingsPage::Nitpicks,
                                SettingsPage::Defaults })
        if (panel->pageIsBuilt(section))
            showSettingsFonts(section);
}

void Reader::showSettingsFonts(SettingsPage section)
{
    auto *panel = general;
    const auto sample = [this](ui::CaptionButton *button, const QString &family) {
        if (button->typefacePreview() != family)
            registerPickerFonts(family);
        button->setTypefacePreview(family);
    };
    if (section == SettingsPage::System) {
        panel->webSearchProviderButton->setCaption(
                strings::get(websearch::provider(settingsWebSearchProvider).label).toUpper());
        panel->renderingButton->setCaption(
                SettingsPanel::renderingModeLabel(settingsRenderingMode).toUpper());
    } else if (section == SettingsPage::Nitpicks) {
        panel->secondaryNumbersButton->setCaption(
                SettingsPanel::secondaryNumberLabel(settingsSecondaryNumbers).toUpper());
        panel->percentageFormatButton->setCaption(
                SettingsPanel::percentageFormatLabel(settingsPercentageFormat).toUpper());
        panel->timeRemainingFormatButton->setCaption(
                SettingsPanel::timeRemainingFormatLabel(settingsTimeRemainingFormat).toUpper());
    } else if (section == SettingsPage::Theming) {
        const auto dictionaryDefault = bookFace();
        const auto dictionaryFace = settingsDictionaryFontFace.isEmpty()
                ? dictionaryDefault
                : settingsDictionaryFontFace;
        panel->dictionaryFontButton->setCaption(
                (settingsDictionaryFontFace.isEmpty()
                         ? strings::get("settings.font_default_value")
                                   .arg(fontDisplayName(dictionaryDefault))
                         : fontDisplayName(settingsDictionaryFontFace))
                        .toUpper());
        sample(panel->dictionaryFontButton, dictionaryFace);
        panel->dictionaryFontSizeButton->setCaption(
                SettingsPanel::dictionaryFontSizeLabel(settingsDictionaryFontSize).toUpper());
        panel->dictionaryAlignmentButton->setCaption(
                SettingsPanel::dictionaryAlignmentLabel(settingsDictionaryAlignment).toUpper());
        panel->setTextWeights(settingsUiWeight, settingsStripWeight);
        panel->uiFontButton->setCaption(
                (themeDraft.mainFace.isEmpty()
                         ? strings::get("settings.font_default_value").arg("IBM Plex Sans")
                         : fontDisplayName(themeDraft.mainFace))
                        .toUpper());
        panel->uiMonoFontButton->setCaption(
                (settingsMonoFace.isEmpty()
                         ? strings::get("settings.font_default_value").arg("IBM Plex Mono")
                         : fontDisplayName(settingsMonoFace))
                        .toUpper());
        panel->headerFooterFontButton->setCaption(
                (settingsStripFace.isEmpty()
                         ? strings::get("settings.font_default_value")
                                   .arg(fontDisplayName(ui::defaultHeaderFooterFontFamily()))
                         : fontDisplayName(settingsStripFace))
                        .toUpper());
        sample(panel->uiFontButton,
               themeDraft.mainFace.isEmpty() ? QStringLiteral("IBM Plex Sans")
                                             : themeDraft.mainFace);
        sample(panel->uiMonoFontButton,
               settingsMonoFace.isEmpty() ? QStringLiteral("IBM Plex Mono") : settingsMonoFace);
        sample(panel->headerFooterFontButton,
               settingsStripFace.isEmpty() ? ui::defaultHeaderFooterFontFamily()
                                           : settingsStripFace);
    } else if (section == SettingsPage::Defaults) {
        sample(panel->defaultFontButton, settingsDefaultFontFace);
        panel->defaultFontButton->setCaption((settingsDefaultFontFace.isEmpty()
                                                      ? strings::get("reader.publisher_fonts")
                                                      : fontDisplayName(settingsDefaultFontFace))
                                                     .toUpper());
        const auto defaults = fallbackFontDefaults(session->fontFaces());
        int index = 0;
        for (auto *button :
             { panel->serifFontButton, panel->sansFontButton, panel->monoFontButton }) {
            const auto family =
                    settingsFontFaces.value(appearance::fallbackFontKeys[index]).toString();
            button->setCaption((family.isEmpty() ? strings::get("settings.font_default_value")
                                                           .arg(fontDisplayName(defaults[index]))
                                                 : fontDisplayName(family))
                                       .toUpper());
            sample(button, family.isEmpty() ? defaults[index] : family);
            ++index;
        }
    }
}

void Reader::openSettingsFont(const QString &key)
{
    const bool isDefault = key == "default_font_face";
    const bool isUi = key == "ui_font_face", isMono = key == "ui_mono_font_face",
               isHeaderFooter = key == "header_footer_font_face",
               isDictionary = key == "dictionary_font_face";
    int index = -1;
    for (int family = 0; family < int(appearance::fallbackFontKeys.size()); ++family)
        if (key == appearance::fallbackFontKeys[family])
            index = family;
    const bool fromStripPanel = isHeaderFooter && !settingsVisible() && headerFooterView
            && headerFooterView->isVisible();
    if ((!isDefault && !isUi && !isMono && !isHeaderFooter && !isDictionary && index < 0)
        || (!settingsVisible() && !fromStripPanel))
        return;
    ensureSettings();
    auto *panel = general;
    const QStringList titles{ strings::get("settings.serif_font"),
                              strings::get("settings.sans_font"),
                              strings::get("settings.mono_font") };
    const auto selected = isDefault ? settingsDefaultFontFace
            : isUi                  ? themeDraft.mainFace
            : isMono                ? settingsMonoFace
            : isHeaderFooter        ? settingsStripFace
            : isDictionary          ? settingsDictionaryFontFace
                                    : settingsFontFaces.value(key).toString();
    auto fonts = session->fontCatalog();
    const auto nativeFamilies = services.fontFamilies();
    for (int row = fonts.size() - 1; row >= 0; --row)
        if (fonts[row].origin == FontOrigin::BuiltIn
            && !nativeFamilies.contains(fonts[row].family, Qt::CaseInsensitive))
            fonts.removeAt(row);
    // Interface families stay in memory. Larger ones are left out, except
    // custom fonts, which show why they cannot be chosen.
    const bool interfaceChoice = isUi || isMono || isHeaderFooter;
    if (interfaceChoice)
        for (int row = fonts.size() - 1; row >= 0; --row)
            if (!fitsInterfaceFont(fonts[row]) && fonts[row].origin != FontOrigin::Sideloaded)
                fonts.removeAt(row);
    fonts = orderedReadingFonts(std::move(fonts), { selected });
    fonts.prepend({ QString(), {}, FontOrigin::Recommended, {}, {} });
    panel->showFontChoices(
            isDefault                ? strings::get("reader.default_font")
                    : isUi           ? strings::get("settings.ui_font")
                    : isMono         ? strings::get("settings.ui_mono_font")
                    : isHeaderFooter ? strings::get("settings.header_footer_font")
                    : isDictionary   ? strings::get("settings.dictionary_font")
                                     : titles[index],
            fonts, selected,
            isDefault
                    ? strings::get("reader.publisher_fonts")
                    : strings::get("settings.font_default_value")
                              .arg(fontDisplayName(
                                      isUi                     ? QString("IBM Plex Sans")
                                              : isMono         ? QString("IBM Plex Mono")
                                              : isHeaderFooter ? ui::defaultHeaderFooterFontFamily()
                                              : isDictionary
                                              ? bookFace()
                                              : fallbackFontDefaults(session->fontFaces())[index])),
            interfaceChoice,
            [this, key, selected, isDefault, isUi, isMono, isHeaderFooter, isDictionary,
             fromStripPanel](const QString &family) {
                if (isDefault)
                    settingsDefaultFontFace = family;
                else if (isUi)
                    themeDraft.mainFace = family;
                else if (isMono)
                    settingsMonoFace = family;
                else if (isHeaderFooter)
                    settingsStripFace = family;
                else if (isDictionary)
                    settingsDictionaryFontFace = family;
                else
                    settingsFontFaces[key] = family;
                if (isUi && family != selected)
                    markThemeCustom();
                else if ((isMono || isHeaderFooter) && family != selected)
                    applyInterfaceFonts();
                if (fromStripPanel && family != selected) {
                    persistAppliedSetting(qt::object({ { key, preferences.value(key) } }),
                                          qt::object({ { key, family } }));
                }
                showSettingsFonts();
                refresh();
            },
            settingsVisible() ? sideloadedFontsFirstOption.checked()
                              : preferences.value("sideloaded_fonts_first").toBool());
}
} // namespace kobalt::reader
