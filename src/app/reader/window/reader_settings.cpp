#include <QKeyEvent>
#include "reading/remaining_time.h"
#include "settings/preferences.h"
#include "render/page_content.h"
#include "reading/rendering_mode.h"
#include "model/sleep_settings.h"
#include "ui/controls/buttons/caption_button.h"
#include "ui/controls/icons.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "reader_p.h"
#include "support/percentage_text.h"
#include <QMoveEvent>
#include <QResizeEvent>
#include "ui/style/look.h"
#include "support/strings.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "platform/api/display_refresh.h"
#include "reading/appearance_settings.h"
#include "support/reading_density.h"
#include "settings/page_navigation.h"
#include "support/diagnostics.h"
#include "ui/style/metrics.h"
#include "ui/panel_timing.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/sleep_editor.h"
#include "app/reader/settings/sleep_gallery.h"
#include "assets/bundled_fonts.h"
#include <QCoreApplication>
#include <QFontDatabase>

namespace kobalt::reader {
namespace strings = kobalt::strings;
namespace metrics = kobalt::ui::metrics;
using kobalt::platform::textRefresh;
using kobalt::ui::buttonIcon;
using kobalt::ui::ControlIcon;

namespace {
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
        const auto battery = services.hardware.battery();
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
    using namespace kobalt::headerfooter;
    const auto &layout = page->chrome;
    for (int slot = 0; slot < slotCount; ++slot) {
        if (!(footerSlot(slot) ? layout.footerEnabled : layout.headerEnabled))
            continue;
        const auto field = layout.slotFields[slot];
        if (field == Field::ChapterTimeLeft || field == Field::BookTimeLeft || field == Field::Time
            || (batteryField(field) && !hideNativeStatus()))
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

bool Reader::countingPages() const
{
    return session->paginationPending() && !session->paginationDeferred();
}

bool Reader::menuShowsPagination() const
{
    return topControls && topControls->isVisible() && !zenMode() && !hideNativeStatus()
            && countingPages() && cachedCountHoldMilliseconds() == 0;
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
        const auto *dialog = navigationController->linkDialog();
        return isVisible() && !lifecycleHidden && !closing() && countingPages() && bookStatusShown()
                && !services.lifecycle.suspended() && !topControls->isVisible()
                && !settingsVisible() && !dictionaryPanel.shown() && !searchPanel.shown()
                && !linkPanel.shown() && !(dialog && dialog->isVisible());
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
            diagnostic("status-poll", {}, false);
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
    const auto chrome = kobalt::headerfooter::select(preferences, services.display.phoneLayout);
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
    if (appearanceEdit->panelOpen())
        appearanceEdit->mutate([viewport](ReaderSession &preview) { preview.resize(viewport); });
    updateAppearanceHeader();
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
    preferenceStore->persistApplied(before, next);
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
    if (next != preferences)
        applyPreferences(next);
    appearanceEdit->clearError();
    loadChrome();
    refresh();
    if (saved && headerFooterView->isVisible())
        saved();
}

void Reader::syncChromeControls()
{
    using namespace kobalt::headerfooter;
    // A changed field can start or end the need for the minute clock, and a
    // time-left field needs the reading pace.
    if (clockTimer && isVisible() && !services.lifecycle.suspended()) {
        startClock();
        if (paceNeeded())
            book->minuteTick();
    }
    // The Header and footer rows follow the layout once they exist.
    if (!appearancePanel)
        return;
    // The view shows and edits the layout in force.
    const auto &current = page->chrome;
    if (auto *view = chromeView()) {
        const auto values =
                chromeValues(view == fieldChooser ? ChromeFields::Chooser : ChromeFields::SlotMap);
        appearancePanel->syncSlots(current, values, page->progressFraction,
                                   session->chapterTicks());
        if (view == fieldChooser) {
            fieldChooser->debug = features::debugMode(preferences);
            const int slot = fieldChooser->slot();
            fieldChooser->open(slot, current.slotFields[slot], values, current.slotOptions(slot),
                               footerSlot(slot) ? page->footerTextPixels()
                                                : page->headerTextPixels());
        }
    }
    appearancePanel->syncHeaderFooter(current, customChrome(), chromePreset, customModified());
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
    if (services.display.desktopUi) {
        const bool phone = isPhoneScreen(size(), readingPpi.load());
        if (services.display.phoneLayout != phone) {
            services.display.phoneLayout = phone;
            if (appearancePanel)
                appearancePanel->showPhonePreset(phone);
            if (settingsEdit.hideTabLabelsOption.widget)
                settingsEdit.hideTabLabelsOption.widget->setVisible(!phone);
            loadChrome();
            if (choices.shown() && choosingTypography)
                showFontPicker();
        }
    }
    if (general) {
        auto *settings = general;
        const bool devicePreview =
                services.display.devicePreview && services.display.devicePreview();
        settings->showDictionaries(services.integrations.downloadableDictionaries
                                   && !devicePreview);
        settings->systemPage.showPowerManagement(wifiPowerSaverVisible());
    }
    progressSync->updateFeatures();
    updateMenuStatus(topControls->isVisible());
    resizeEvent(nullptr);
    refresh();
}

bool Reader::hideNativeStatus() const
{
    return services.display.desktopUi
            && !(services.display.devicePreview && services.display.devicePreview());
}

void Reader::openSettings()
{
    if (session->temporaryTypography())
        return;
    kobalt::ui::PanelTiming timing("settings");
    // Opening again keeps Settings that a close left on screen.
    textSizePanel = TextSizePanel::None;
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
    appearanceEdit->clearContinuation();
    if (services.integrations.showKobaltLibrary)
        panel->systemPage.setShowKobaltLibrary(services.integrations.showKobaltLibrary());
    settingsEdit.load(*panel, preferences, *session, services.display,
                      book->hideBookOnSleepScreen());
    radioConnections().refresh();
    panel->setConnectionsShown(radioConnections().available());
    timing.stage("prepare");
    // Keep the typography draft until Settings is applied.
    menu->hide();
    const bool showingTopControls = !topControls->isVisible();
    topControls->show();
    if (showingTopControls)
        topControls->raise();
    choices.hideIfBuilt();
    general->clearMessage();
    showMenuGesture();
    if (services.integrations.automaticBookOpening)
        panel->systemPage.setAutomaticOpening(services.integrations.automaticBookOpening());
    panel->forEachBuiltPage([this](SettingsPage section) { showSettingsPage(section); });
    panel->setZenLayout(zenMode());
    if (!zenMode())
        panel->selectPage(SettingsPage::Display);
    timing.stage("controls");
    fitSettings(true);
    openingSettings = false;
    general->show();
    general->raise();
    // A panel that was never shown measures its word-wrapped rows too tall,
    // so fit it again now that it shows. The first fit chose the list or a
    // section; nothing paints before the event loop runs.
    if (panel->takeFirstFit())
        fitSettings();
    timing.stage("fit");
    // open_ms, below, is the reader's refresh.
    refresh();
    timing.finish(general);
}

void Reader::restoreAppearanceDraft()
{
    settingsEdit.restoreDefaults(*general, bool(services.hardware.turnOffWifi));
    showMenuGesture();
    showSettingsFonts();
    showAdvancedText();
    showScreenRefresh();
}

void Reader::showSettingsPage(SettingsPage section)
{
    auto *panel = general;
    switch (section) {
    case SettingsPage::Display:
        showTextSizeRows();
        panel->displayPage.setColumns(settingsEdit.landscapeColumns);
        showRuledLines();
        showScreenRefresh();
        break;
    case SettingsPage::Controls:
        panel->controlsPage.showCaptions(preferences, services.hardware.pageButtons(),
                                         [this] { showNavigationBarButtons(); });
        break;
    case SettingsPage::Defaults: {
        panel->defaultsPage.resetRestoreButtons();
        textPresets->showSettings();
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
        break;
    case SettingsPage::Normalization:
        panel->showNormalization(panel->stylingPage.draft().normalization);
        break;
    case SettingsPage::Theming:
        panel->selectTheme(panel->selectedTheme, settingsEdit.theme);
        showSettingsFonts(section);
        showTextSizeRows();
        break;
    case SettingsPage::Kosync:
        progressSync->showSettings();
        break;
    case SettingsPage::Debug:
        panel->showDebugDetails();
        break;
    case SettingsPage::Zen:
        showZenSettings();
        break;
    case SettingsPage::Dictionaries:
    case SettingsPage::About:
    case SettingsPage::PowerSavings:
    case SettingsPage::Battery:
        break;
    }
}

void Reader::showAdvancedText(int changed)
{
    auto *panel = general;
    showRuledLines();
    if (panel->pageIsBuilt(SettingsPage::Normalization))
        panel->showNormalization(panel->stylingPage.draft().normalization);
    if (panel->pageIsBuilt(SettingsPage::Styling))
        panel->stylingPage.setCaptions(panel->stylingPage.draft().captions());
    stylingSamples.cancel();
    panel->invalidateStylingSamples(changed);
}

void Reader::showRuledLines()
{
    if (general->pageIsBuilt(SettingsPage::Display))
        general->displayPage.setRuledLines(
                StylingPage::ruledLinesLabel(general->stylingPage.draft().ruledLines).toUpper());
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
    // openAppearance fits the current page before showing the sheet.
    if (menu->isHidden() && !appearanceEdit->panelOpen())
        return;
    // Text and Layout hide Recent books. Measure the sheet before the next
    // navigation update, without reserving the reading menu's second row.
    if (navigation)
        navigation->updateStatusLayout(size(), false);
    const int top = navigation ? navigation->toolbarHeight() : int(metrics::panel::toolbarHeight);
    const int bottom = navigation ? navigation->contentBottom(size()) : height();
    // Leave space for the passage on short screens too. The sheet pages its controls.
    const bool sample = panels->currentIndex() == int(AppearancePage::Typography)
            && pageNeedsTextSample(appearanceEdit->current()->image());
    const int reserved = sample ? qMin(int(ui::px(320)), (bottom - top) * 9 / 20) : 0;
    const int height = menu->fitHeight(width(), bottom - top - reserved);
    menu->setGeometry(panelBounds(height));
}

ControlsPage *Reader::builtControls() const
{
    return general && general->pageIsBuilt(SettingsPage::Controls) ? &general->controlsPage
                                                                   : nullptr;
}

void Reader::openControl(ControlsPage::Row row)
{
    using Row = ControlsPage::Row;
    switch (row) {
    case Row::PageNavigation:
        openPageNavigation();
        break;
    case Row::HardwareButtons: {
        const auto buttons = buttonControls();
        if (!buttons.isEmpty())
            general->showButtonControls(buttons, preferences, [this](const QJsonObject &actions) {
                saveButtonControls(actions);
            });
        break;
    }
    case Row::TapZones:
        openTapZones();
        break;
    case Row::LongPress:
        openLongPressDuration();
        break;
    case Row::MenuView:
        openMenuView();
        break;
    case Row::TappableLinks:
        openTappableLinks();
        break;
    case Row::FootnoteDetection:
        openFootnoteDetection();
        break;
    case Row::AnnotationInteraction:
        openAnnotationInteraction();
        break;
    case Row::ChapterGroups:
        openChapterGroups();
        break;
    case Row::NavigationBar:
        openNavigationBarButtons();
        break;
    }
}

pageButtons::Buttons Reader::buttonControls() const
{
    auto buttons = services.hardware.buttonControls
            ? pageButtons::held(services.hardware.buttonControls(),
                                services.hardware.pageButtonsRotated
                                        && services.hardware.pageButtonsRotated())
            : pageButtons::Buttons{};
    for (auto &button : buttons) {
        QKeyEvent event(QEvent::KeyPress, button.key, Qt::NoModifier);
        const int nativeDirection = services.hardware.pageButtonDirection(&event);
        if (nativeDirection)
            button.defaultDirection = nativeDirection;
    }
    return buttons;
}

void Reader::saveButtonControls(const QJsonObject &actions)
{
    preferenceStore->persistApplied(
            qt::object({ { pageButtons::preferenceKey,
                           preferences.value(pageButtons::preferenceKey) } }),
            qt::object({ { pageButtons::preferenceKey, actions } }));
    refresh();
}

bool Reader::recentBooksEnabled() const
{
    return recentBooks && openRecentBook && features::enabled(preferences, features::RecentBooks);
}

bool Reader::settingsVisible() const
{
    return general && general->isVisible();
}

void Reader::saveMarksSort(const QString &order)
{
    dictionaryWords->setSortOrder(order);
    if (preferences.value("marks_sort") == order)
        return;
    auto next = preferences;
    next["marks_sort"] = order;
    applyPreferences(next);
}

void Reader::applyPreferences(const QJsonObject &next)
{
    preferenceStore->apply(next, session->state());
    if (general)
        general->clearMessage();
}

void Reader::applySettings()
{
    // Settings applies the choices in its own controls.
    if (closing() || !general || session->temporaryTypography() || appearanceEdit->applying())
        return;
    // Leaving an unanswered confirmation must not select or save defaults.
    general->dismissConfirmations();
    if (!appearanceEdit->beginSettingsSave())
        return;
    const auto next = settingsEdit.preferencesForSave(*general, preferences, services.display,
                                                      orientation->settings());
    const bool hideBook = general->systemPage.draft().hideBookOnSleep;
    const bool privacyChanged = hideBook != book->hideBookOnSleepScreen();
    // Home can take over sleep or power-off while the writer still has the draft.
    sleepController->setPendingHide(hideBook);
    if (privacyChanged && hideBook && services.lifecycle.sleepPrivacyChanged)
        services.lifecycle.sleepPrivacyChanged(book->identity(), true);
    const auto finish = [this, hideBook, privacyChanged, panel = QPointer<SettingsPanel>(general)](
                                const QJsonObject &applied, bool saved) {
        sleepController->setPendingHide(false);
        const bool saving = appearanceEdit->savingSettings();
        // A saving transition waits for this acknowledgement before its final book checkpoint.
        if (saving && saved && privacyChanged) {
            book->setHideBookOnSleepScreen(hideBook);
            if (!closing())
                book->queueCheckpoint();
        }
        // Only a successful reveal or an abandoned hide makes the book public again.
        if (privacyChanged && !book->hideBookOnSleepScreen()
            && services.lifecycle.sleepPrivacyChanged)
            services.lifecycle.sleepPrivacyChanged(book->identity(), false);
        if (!saving)
            return;
        if (saved && services.display.setSystemGrayscale)
            services.display.setSystemGrayscale(
                    applied.value(appearance::systemGrayscaleKey).toBool());
        if (closing() || !panel || panel != general) {
            appearanceEdit->cancelSettingsSave();
            return;
        }
        if (saved)
            PreferencesStore::logChanges(preferences, applied, settingsEdit.restoringDefaults);
        const bool reopen = appearanceEdit->destination() == AppearanceDestination::ReopenSettings;
        finishSettingsWrite(applied, saved);
        if (saved && reopen)
            rebuildForTextSize();
    };
    preferenceStore->saveDraft(next, session->state(), finish);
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
    dictionaryWords->setUseScreens(screens);
}

void Reader::finishSettingsWrite(const QJsonObject &next, bool saved)
{
    if (!saved) {
        showSettingsWriteError(WriteErrorChoice::ConfirmOrDiscard);
        appearanceEdit->cancelSettingsSave();
        if (exitPending())
            hostLifecycle->cancelExit();
        else
            refresh();
        return;
    }
    const bool zenChanged = zenMode() != next.value("zen_mode").toBool(false);
    if (zenChanged)
        flashAfterZenSwitch = true;
    const bool pageLabelsChanged =
            publisherPagesEnabled() != next.value("publisher_page_numbers").toBool();
    if (recentBooksEnabled() && !features::enabled(next, features::RecentBooks)
        && cancelRecentBooks)
        cancelRecentBooks();
    preferences = next;
    if (zenChanged && !zenMode() && services.hardware.menuRadios && topControls->isVisible())
        updateMenuStatus(true);
    updateReadingMenuTime();
    session->setPaginationTiming(renderingMode::pagination(preferences));
    page->setLongPressDuration(pageNavigation::longPressDuration(preferences));
    session->setPublisherPageNumbers(publisherPagesEnabled());
    if (pageLabelsChanged) {
        syncLocationUnits();
        pageScrubber->refreshPageLabels();
        if (publisherPagesEnabled()) {
            const auto positions = navigationController->historyPositions();
            if (!positions.isEmpty()) {
                BookGuard guard(this);
                session->printedPageLabels(
                        positions, [guard](const QHash<QString, QString> &labels) {
                            if (!guard || !guard->publisherPagesEnabled())
                                return;
                            guard->navigationController->updatePrintedPages(labels);
                            guard->syncNavigation();
                        });
            }
        }
    }
    const auto systemDraft = general ? general->systemPage.draft() : settingsEdit.detached.system;
    progressSync->applyFeaturePreference();
    if (!features::enabled(preferences, features::Words))
        dictionaryWords->disableSaving();
    if (!features::enabled(preferences, features::Annotations) && annotation->mode())
        leaveAnnotations();
    // Panels that are not built yet read these settings when they are.
    if (bookmarkList.built())
        bookmarkList->setSortOrder(preferences.value("marks_sort").toString("position"));
    if (auto *controls = builtControls())
        controls->showMenuView(preferences);
    showNavigationBarButtons();
    // Most edits apply as they are selected. Restore defaults and a face
    // that was unavailable when Settings opened can still need applying.
    if (!ui::interfaceFontsMatch(settingsEdit.theme.mainFace, settingsEdit.fonts.monoFace,
                                 settingsEdit.fonts.stripFace, settingsEdit.fonts.uiWeight,
                                 settingsEdit.fonts.stripWeight)
        || ui::tabIconColor(this)
                != displayIconColor(settingsEdit.theme.iconColor, hasColorDisplay(),
                                    services.hardware.brand, activePalette())
        || property("kobalt_icon_style").toInt() != int(settingsEdit.theme.icons)
        || property("kobalt_palette").toString() != activePalette())
        applyInterfaceFonts();
    if (dictionaryPanel.built()) {
        dictionaryPanel->setDefinitionFont(settingsEdit.fonts.dictionaryFace,
                                           settingsEdit.fonts.dictionarySize);
        dictionaryPanel->setDefinitionAlignment(settingsEdit.fonts.alignment());
        dictionaryPanel->setWebSearchProvider(systemDraft.webSearchProvider);
    }
    navigation->setStatusVisible(!hideNativeStatus());
    const auto chrome = kobalt::headerfooter::select(preferences, services.display.phoneLayout);
    chromePreset = chrome.preset;
    page->chrome = chrome.layout;
    syncChromeControls();
    applyEdgeLight();
    if (chapterGraph.built())
        chapterGraph->setDense(preferences.value("dense_stats_chart").toBool(false));
    appearanceEdit->applySettings(settingsEdit.bookPatch(preferences, general), bodySize());
    updateAppearanceHeader();
    // The option or Restore defaults can change the text size. refresh()
    // rebuilds the overlay once the reader is free.
    if (textSizeChanged())
        textSizeRebuildPending = true;
    refresh();
}

// Closes Settings as after a successful save, with the values that were saved
// last. Nothing is written, so this also works while storage fails.
void Reader::discardSettings()
{
    if (closing() || !settingsVisible() || appearanceEdit->applying())
        return;
    const auto saved = preferenceStore->discardUnsaved();
    const auto destination = appearanceEdit->destination();
    appearanceEdit->discard();
    appearanceEdit->request(destination);
    orientation->configure(saved);
    settingsEdit.load(*general, saved, *session, services.display, book->hideBookOnSleepScreen());
    // These two already changed the page, so the session has the new values.
    pendingDarkMode = -1;
    settingsEdit.darkOption.set(saved.value("dark_mode").toBool(false));
    settingsEdit.bionicOption.set(saved.value("bold_reading").toString("off") == "bold");
    if (appearanceEdit->beginSettingsSave())
        finishSettingsWrite(saved, true);
}

void Reader::setDenseGraph(bool dense)
{
    preferenceStore->persistApplied(
            qt::object({ { "dense_stats_chart", preferences.value("dense_stats_chart") } }),
            qt::object({ { "dense_stats_chart", dense } }));
    refresh();
}

void Reader::toggleZenStats()
{
    // The panel changes at once; the choice saves on the writer thread.
    const bool shown = !preferences.value("zen_stats").toBool(false);
    preferenceStore->persistApplied(qt::object({ { "zen_stats", !shown } }),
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
    if (general) {
        general->clearMessage();
    }
    // Apply at once and save afterwards, so the screen never waits for storage.
    preferenceStore->persistApplied(qt::object({ { "dark_mode", preferences.value("dark_mode") } }),
                                    qt::object({ { "dark_mode", enabled } }));
    pendingDarkMode = enabled;
    appearanceEdit->setDarkMode(enabled);
    refresh();
}

void Reader::applyBoldReading(bool enabled)
{
    if (session->temporaryTypography())
        return;
    const auto mode = enabled ? QStringLiteral("bold") : QStringLiteral("off");
    auto next = preferences;
    next["bold_reading"] = mode;
    applyPreferences(next);
    appearanceEdit->applyBoldReading(mode);
    if (general && general->pageIsBuilt(SettingsPage::Theming))
        showSettingsFonts(SettingsPage::Theming);
    refresh();
}

void Reader::applyAutomaticOpening(bool enabled)
{
    if (!services.integrations.automaticBookOpening
        || !services.integrations.setAutomaticBookOpening)
        return;
    if (general)
        general->systemPage.enableAutomaticOpening(false);
    services.integrations.setAutomaticBookOpening(enabled, [guard = BookGuard(this)](bool saved) {
        if (!guard)
            return;
        // A text size change can rebuild Settings meanwhile.
        const bool on = guard->services.integrations.automaticBookOpening();
        if (guard->general) {
            guard->general->systemPage.setAutomaticOpening(on);
            guard->general->systemPage.enableAutomaticOpening(true);
        } else {
            guard->settingsEdit.detached.system.automaticOpening = on;
        }
        if (!guard->general)
            return;
        if (!saved) {
            guard->general->showMessage(strings::get("native_ui.could_not_save_reader_preference"));
            return;
        }
        guard->general->clearMessage();
    });
}

void Reader::applyShowKobaltLibrary(bool enabled)
{
    if (!services.integrations.showKobaltLibrary || !services.integrations.setShowKobaltLibrary)
        return;
    if (general)
        general->systemPage.enableLibraryOption(false);
    services.integrations.setShowKobaltLibrary(
            enabled, [guard = BookGuard(this), enabled](bool saved) {
                if (!guard)
                    return;
                // A text size change can rebuild Settings meanwhile.
                const bool on = saved ? enabled : guard->services.integrations.showKobaltLibrary();
                if (saved)
                    guard->updateReturnButton();
                if (!guard->general) {
                    guard->settingsEdit.detached.system.showKobaltLibrary = on;
                    return;
                }
                guard->general->systemPage.setShowKobaltLibrary(on);
                guard->general->systemPage.enableLibraryOption(true);
                if (!saved) {
                    guard->general->showMessage(
                            strings::get("native_ui.could_not_save_reader_preference"));
                    return;
                }
                guard->general->clearMessage();
            });
}

bool PreparedControls::hasPreparedPalette(const QWidget *widget) const
{
    const auto it = palettes.constFind(widget);
    return it != palettes.constEnd() && it->widget && it->colors == widget->palette();
}

namespace {
bool applyControlTheme(QWidget *widget, const QPalette &colors, QWidget *root)
{
    // Native controls manage their own source colors and cached icons.
    for (auto *ancestor = widget; ancestor && ancestor != root; ancestor = ancestor->parentWidget())
        if (ui::WidgetTheme::usesNativeColors(ancestor))
            return false;
    ui::applyReaderPalette(widget, colors);
    textRefresh(widget);
    if (auto *button = qobject_cast<QPushButton *>(widget))
        kobalt::ui::refreshButtonIcon(button);
    return true;
}
} // namespace

static QVariantList controlThemeInputs(const QWidget *widget)
{
    QVariantList inputs;
    inputs << int(ui::WidgetTheme::local(widget));
    for (const auto *key :
         { "kobalt_palette", ui::softerDividersProperty, "kobalt_icon_style", "kobalt_icon_color" })
        inputs << widget->property(key);
    return inputs;
}

void PreparedControls::theme(const ReaderDisplay &display, ReaderBrand brand,
                             const QJsonObject &preferences)
{
    auto *root = this->root();
    const auto style = savedInterfaceStyle(preferences);
    const bool color = display.colorDisplay && display.colorDisplay();
    const auto paletteId = display.colorSchemes && color ? style.palette : QString();
    const bool dark = preferences.value("dark_mode").toBool();
    const bool softer = preferences.value(appearance::softerDividersKey).toBool();
    const int iconColor = int(displayIconColor(style.iconColor, color, brand, paletteId));
    const bool sameInputs = themeInputs == controlThemeInputs(root);
    root->setProperty("kobalt_palette", paletteId);
    ui::WidgetTheme::setDark(root, dark);
    root->setProperty(ui::softerDividersProperty, softer);
    root->setProperty("kobalt_icon_style", int(style.icons));
    root->setProperty("kobalt_icon_color", iconColor);
    const auto colors = ui::readerPalette(root->palette(), dark, paletteId, softer);
    // On return to Home the toolbar may have new children. Only restore
    // palettes that changed while the reader was attached to the book.
    const bool reuse = sameInputs && matchesTheme(root, colors);
    themeColors = colors;
    themeInputs = controlThemeInputs(root);
    // Keep the palettes on the prepared window. Looking up a dynamic Qt
    // property on every child was a substantial part of binding a book.
    // A replacement control can have the same address as a deleted one.
    const auto widgets = root->findChildren<QWidget *>();
    QHash<const QWidget *, PreparedPalette> next;
    next.reserve(widgets.size() + 1);
    if (!reuse || !hasPreparedPalette(root))
        ui::applyReaderPalette(root, colors);
    next.insert(root, { root, root->palette() });
    for (auto *widget : widgets) {
        if ((reuse && hasPreparedPalette(widget)) || applyControlTheme(widget, colors, root))
            next.insert(widget, { widget, widget->palette() });
    }
    palettes.swap(next);
}

bool PreparedControls::matchesTheme(const QWidget *reader, const QPalette &colors) const
{
    return themeColors == colors && themeInputs == controlThemeInputs(reader);
}

bool Reader::themeWidget(QWidget *widget, const QPalette &colors)
{
    // Reparenting under a host style sheet can replace a control's palette.
    if (reusePreparedTheme && services.display.preparedControls->hasPreparedPalette(widget))
        return false;
    return applyControlTheme(widget, colors, this);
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
    ui::WidgetTheme::setDark(this, dark);
    reusePreparedTheme = first && services.display.preparedControls->matchesTheme(this, colors);
    // Resetting the root palette propagates through the entire widget tree.
    // Preserve the staged palette when the host style has left it intact.
    const bool resetRoot =
            !reusePreparedTheme || !services.display.preparedControls->hasPreparedPalette(this);
    if (resetRoot)
        ui::applyReaderPalette(this, colors);
    textRefresh(this);
    const auto rootNs = theming.nsecsElapsed();
    int themed = 0;
    for (auto *widget : findChildren<QWidget *>())
        themed += themeWidget(widget, colors);
    update();
    if (first) {
        openingStages["theme_ms"] = theming.nsecsElapsed() / 1e6;
        openingStages["theme_root_ms"] = rootNs / 1e6;
        openingStages["theme_reused"] = reusePreparedTheme;
        openingStages["theme_root_reset"] = resetRoot;
        openingStages["themed_widgets"] = themed;
    }
}

int Reader::dictionaryWeight() const
{
    const auto &fonts = settingsEdit.fonts;
    // Compare the two user settings in outline steps. The UI renderer's
    // baseline and a variable font's weight axis are separate.
    if (!fonts.dictionaryFace.isEmpty() || session->thickness() <= fonts.uiWeight)
        return fonts.uiWeight;
    // Settings can show the preview before the new book frame arrives.
    const auto requested = session->requestedAppearance();
    return requested.fields().value("bold_reading").toString("off") == "off" ? session->thickness()
                                                                             : fonts.uiWeight;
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
            const auto requested = appearanceEdit->settingsAppearance();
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

void Reader::layoutResize()
{
    resizeDeferred = lifecycleHidden || services.lifecycle.suspended() || exitPending();
    if (!resizeDeferred)
        resizeText();
}

void Reader::resumeResize()
{
    if (resizeDeferred)
        layoutResize();
}

void Reader::resizeText(QSize viewport)
{
    if (!isVisible() || closing())
        return;
    resizeDeferred = false;
    if (viewport.isEmpty())
        viewport = bodySize();
    kobalt::diagnostic(
            "reader-resize-text",
            { { "viewport_width", viewport.width() },
              { "viewport_height", viewport.height() },
              { "target", appearanceEdit->preview() ? "preview" : "main" },
              { "main_busy", session->busy() },
              { "preview_busy", appearanceEdit->preview() && appearanceEdit->preview()->busy() },
              { "updates_enabled", updatesEnabled() },
              { "resize_pending", resizePending } },
            false);
    session->setScreenSize(size());
    if (auto *preview = appearanceEdit->preview())
        preview->setScreenSize(size());
    appearanceEdit->resize(viewport);
    kobalt::diagnostic(
            "reader-resize-refresh-return",
            { { "viewport_width", viewport.width() },
              { "viewport_height", viewport.height() },
              { "target", appearanceEdit->preview() ? "preview" : "main" },
              { "main_busy", session->busy() },
              { "preview_busy", appearanceEdit->preview() && appearanceEdit->preview()->busy() },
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
        appearanceEdit->request(index == 0 ? AppearanceDestination::Text
                                           : AppearanceDestination::Layout);
        applySettings();
    } else if (menu->isVisible()
               && (panels->currentIndex() == index
                   || (index == int(kobalt::reader::AppearancePage::Layout)
                       && panels->currentIndex()
                               != int(kobalt::reader::AppearancePage::Typography)))) {
        // The Layout tab closes the header and footer pages too.
        appearanceEdit->finishPreview();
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
    appearanceEdit->cancelDeferredApply();
    // Only the selected font is drawn here. Load the other faces when the
    // font picker opens, and do not read font files for the Layout panel.
    if (index == 0 && !session->fontFace().isEmpty())
        registerPickerFonts(session->fontFace());
    panels->setCurrentIndex(index);
    appearanceEdit->panelOpened(menu->isVisible());
    if (general)
        general->hide();
    choices.hideIfBuilt();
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

void Reader::updateAppearanceHeader()
{
    header->setGeometry(0, 0, width(), page->topHeight());
    header->setVisible(page->topHeight() > 0);
}

// Continues a Settings or panel apply that waited for the preview to open.
void Reader::resumeAppearanceApply()
{
    if (appearanceEdit->savingSettings())
        return;
    if (settingsVisible())
        applySettings();
    else
        appearanceEdit->finishPreview();
}

// The right edge also needs adjustable warmth and can be turned off separately.
void Reader::applyEdgeLight()
{
    page->brightnessEdge = preferences.value("edge_light_gestures").toBool(true)
            && services.hardware.lightAvailable();
    page->warmthEdge = page->brightnessEdge && warmthSupported
            && !preferenceCheckValue(preferences, PreferenceCheck::DisableWarmthSwipes);
    if (lightPopup) {
        lightPopup->setEdgeGesturesEnabled(page->brightnessEdge, page->warmthEdge);
    }
}

void Reader::openThemingChoice(ThemingPage::Row row)
{
    using Row = ThemingPage::Row;
    switch (row) {
    case Row::Icons:
        general->showThemeChoices(SettingsPanel::ThemeChoice::Icons, settingsEdit.theme,
                                  [this](const QString &id) {
                                      const auto icons = ui::iconStyleFromId(id);
                                      if (settingsEdit.theme.icons != icons) {
                                          settingsEdit.theme.icons = icons;
                                          markThemeCustom();
                                      }
                                  });
        break;
    case Row::IconColor:
        general->showThemeChoices(SettingsPanel::ThemeChoice::IconColor, settingsEdit.theme,
                                  [this](const QString &id) {
                                      const auto color = ui::iconColorFromId(id);
                                      if (settingsEdit.theme.iconColor != color) {
                                          settingsEdit.theme.iconColor = color;
                                          markThemeCustom();
                                      }
                                  });
        break;
    case Row::Palette:
        general->showThemeChoices(SettingsPanel::ThemeChoice::Palette, settingsEdit.theme,
                                  [this](const QString &id) {
                                      if (settingsEdit.theme.palette != id) {
                                          settingsEdit.theme.palette = id;
                                          if (id != "grayscale")
                                              settingsEdit.theme.iconColor = ui::IconColor::Default;
                                          markThemeCustom();
                                      }
                                  });
        break;
    case Row::UiFont:
        openSettingsFont("ui_font_face");
        break;
    case Row::MonoFont:
        openSettingsFont("ui_mono_font_face");
        break;
    case Row::UiWeight:
        general->showTextWeights(
                false, settingsEdit.fonts.uiWeight, ui::interfaceFont(),
                [this](int steps) {
                    if (settingsEdit.fonts.uiWeight != steps) {
                        settingsEdit.fonts.uiWeight = steps;
                        applyInterfaceFonts();
                    }
                    showSettingsFonts();
                    refresh();
                },
                dictionaryWeight());
        break;
    case Row::HeaderFooterFont:
        openSettingsFont("header_footer_font_face");
        break;
    case Row::HeaderFooterWeight: {
        auto sampleFont = ui::headerFooterFont(page->headerTextPixels());
        if (!settingsEdit.fonts.stripFace.isEmpty())
            sampleFont.setFamily(settingsEdit.fonts.stripFace);
        general->showTextWeights(true, settingsEdit.fonts.stripWeight, sampleFont,
                                 [this](int steps) {
                                     if (settingsEdit.fonts.stripWeight != steps) {
                                         settingsEdit.fonts.stripWeight = steps;
                                         applyInterfaceFonts();
                                     }
                                     showSettingsFonts();
                                     refresh();
                                 });
        break;
    }
    case Row::DictionaryFont:
        openSettingsFont("dictionary_font_face");
        break;
    case Row::DictionarySize: {
        const auto family = settingsEdit.fonts.dictionaryFace.isEmpty()
                ? bookFace()
                : settingsEdit.fonts.dictionaryFace;
        registerPickerFonts(family);
        general->showDictionaryFontSizes(
                settingsEdit.fonts.dictionarySize, family,
                !settingsEdit.fonts.dictionaryFace.isEmpty(),
                [this](int percent) {
                    settingsEdit.fonts.dictionarySize = percent;
                    showSettingsFonts();
                },
                dictionaryWeight());
        break;
    }
    case Row::DictionaryAlignment:
        general->showDictionaryAlignments(settingsEdit.fonts.dictionaryAlignment,
                                          [this](const QString &alignment) {
                                              settingsEdit.fonts.dictionaryAlignment = alignment;
                                              showSettingsFonts();
                                          });
        break;
    case Row::TextSize:
        openTextSizeDialog(true);
        break;
    }
}

void Reader::markThemeCustom()
{
    settingsEdit.customTheme = settingsEdit.theme;
    applyInterfaceFonts();
    general->selectTheme(QStringLiteral("custom"), settingsEdit.theme);
}

void Reader::applyTextSize()
{
    // Save the other drafts with the size. Keep the current panel until
    // the reader can replace it at the new size.
    if (settingsVisible()) {
        appearanceEdit->request(AppearanceDestination::ReopenSettings);
        applySettings();
    } else {
        rebuildForTextSize();
    }
}

bool Reader::textSizeChanged() const
{
    // A chosen size equal to the size in effect, such as 100% at the
    // standard platform size, changes nothing on screen.
    const int chosen = appearance::interfaceTextSize(preferences);
    return qRound(ui::textScale() * 100)
            != (chosen ? chosen : qRound(ui::platformTextScale() * 100));
}

void Reader::rebuildForTextSize()
{
    if (!textSizeRebuildPending)
        return;
    // A later save went back to the current size.
    if (!textSizeChanged()) {
        textSizeRebuildPending = false;
        return;
    }
    const bool reopenSettings = settingsVisible();
    if (overlayRebuildBlocked() || (reopenSettings && textSizePanel != TextSizePanel::Keep))
        return;
    textSizeRebuildPending = false;
    rebuildOverlay(reopenSettings);
}

bool Reader::overlayRebuildBlocked() const
{
    if (!canReload() || closingForReload || !isVisible() || lifecycleHidden
        || services.lifecycle.suspended() || book->deviceTransition() || session->busy()
        || session->temporaryTypography() || resizePending || resizeTimer.isActive()
        || appearanceEdit->applying() || appearanceEdit->queued() || appearanceEdit->finishPending()
        || appearanceEdit->panelOpen() || stylingSamples.busy())
        return true;
    // Navigate, a scrub of the page bar or a light swipe. The rebuild would
    // cancel the scrub, and a new light panel would reset the brightness.
    if (seekOpen || pageScrubber->selecting() || lightGestures->active())
        return true;
    // A selection, a lookup or a link that is still on its way.
    if (annotation->blocksRebuild() || dictionaryWords->lookupPending()
        || navigationController->linkPending() || revealingLinks)
        return true;
    return shutdownNotice || activityController->isOpen() || overlays.blocksRebuild(*this);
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
    const auto dark = ui::WidgetTheme::local(this);
    const bool builtInDarkTheme = themeReady && dark == ui::WidgetTheme::Mode::Dark;
    if (!builtInDarkTheme)
        ui::WidgetTheme::set(this, ui::WidgetTheme::Mode::Inherit);
    buildOverlay();
    if (!builtInDarkTheme)
        ui::WidgetTheme::set(this, dark);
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
            general->showOptionsPageWith(textSizeFromTheming
                                                 ? general->themingPage.textSizeAnchor()
                                                 : general->displayPage.textSizeAnchor());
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
    if (!exitPending() && !closing()) {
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
                int(displayIconColor(settingsEdit.theme.iconColor, hasColorDisplay(),
                                     services.hardware.brand, activePalette())));
    setProperty("kobalt_icon_style", int(settingsEdit.theme.icons));
    ui::setInterfaceFontFamily(settingsEdit.theme.mainFace);
    ui::setInterfaceMonoFontFamily(settingsEdit.fonts.monoFace);
    ui::setHeaderFooterFontFamily(settingsEdit.fonts.stripFace);
    ui::setInterfaceAddedWeight(settingsEdit.fonts.uiWeight);
    ui::setHeaderFooterAddedWeight(settingsEdit.fonts.stripWeight);
}

void Reader::applyInterfaceFonts()
{
    if (diagnosticsActive())
        diagnostic("interface-fonts-applied", QJsonObject(), DiagnosticSeverity::Activity);
    for (const auto &face :
         { settingsEdit.theme.mainFace, settingsEdit.fonts.monoFace, settingsEdit.fonts.stripFace })
        if (!face.isEmpty())
            registerPickerFonts(face);
    // Read the chosen faces now, so a later screen cannot find them unreadable.
    ui::keepPrivateInterfaceFamilies({ settingsEdit.theme.mainFace, settingsEdit.fonts.monoFace,
                                       settingsEdit.fonts.stripFace });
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
            settingsEdit.textSizePercent ? settingsEdit.textSizePercent : platformTextSizePercent();
    const auto caption = strings::localizedPercent(size).toUpper();
    general->displayPage.setTextSizeCaption(caption);
    general->themingPage.setTextSizeCaption(caption);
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
        settingsEdit.textSizePercent = percent;
        showTextSizeRows();
        // The new size builds Settings again, with the row that was tapped.
        // That waits for the Apply click to return.
        qt::later(0, bookContext.get(), [this] { applyTextSize(); });
    };
    prepareNewWidgets(dialog);
    const int platform = platformTextSizePercent();
    // Kobo's larger size is Large Print. Elsewhere only desktop and Android
    // report a larger size, which is their system text size.
    auto note = TextSizeDialog::DefaultNote::None;
    if (platform > 100)
        note = services.hardware.brand == ReaderBrand::Kobo
                ? TextSizeDialog::DefaultNote::LargePrint
                : TextSizeDialog::DefaultNote::SystemTextSize;
    dialog->open(settingsEdit.textSizePercent ? settingsEdit.textSizePercent : platform, platform,
                 note);
    overlays.raisePopups();
}

void Reader::showSettingsFonts()
{
    auto *panel = general;
    for (const auto section :
         { SettingsPage::System, SettingsPage::Theming, SettingsPage::Defaults })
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
        panel->systemPage.showChoices();
    } else if (section == SettingsPage::Theming) {
        panel->themingPage.showFonts(settingsEdit.fonts, settingsEdit.theme.mainFace, bookFace(),
                                     dictionaryWeight(), sample);
    } else if (section == SettingsPage::Defaults) {
        panel->defaultsPage.showFonts(settingsEdit.defaultFace, settingsEdit.fallbackFaces,
                                      fallbackFontDefaults(session->fontFaces()), sample);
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
    const auto selected = isDefault ? settingsEdit.defaultFace
            : isUi                  ? settingsEdit.theme.mainFace
            : isMono                ? settingsEdit.fonts.monoFace
            : isHeaderFooter        ? settingsEdit.fonts.stripFace
            : isDictionary          ? settingsEdit.fonts.dictionaryFace
                                    : settingsEdit.fallbackFaces.value(key).toString();
    auto fonts = session->fontCatalog();
    const auto nativeFamilies = services.display.fontFamilies();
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
                    settingsEdit.defaultFace = family;
                else if (isUi)
                    settingsEdit.theme.mainFace = family;
                else if (isMono)
                    settingsEdit.fonts.monoFace = family;
                else if (isHeaderFooter)
                    settingsEdit.fonts.stripFace = family;
                else if (isDictionary)
                    settingsEdit.fonts.dictionaryFace = family;
                else
                    settingsEdit.fallbackFaces[key] = family;
                if (isUi && family != selected)
                    markThemeCustom();
                else if ((isMono || isHeaderFooter) && family != selected)
                    applyInterfaceFonts();
                if (fromStripPanel && family != selected) {
                    preferenceStore->persistApplied(qt::object({ { key, preferences.value(key) } }),
                                                    qt::object({ { key, family } }));
                }
                showSettingsFonts();
                // The longer Default description can add a second page.
                if (isDictionary && selected.isEmpty() != family.isEmpty())
                    fitSettings();
                refresh();
            },
            settingsVisible() ? general->nitpicksPage.sideloadedFirst()
                              : preferences.value("sideloaded_fonts_first").toBool());
}
} // namespace kobalt::reader
