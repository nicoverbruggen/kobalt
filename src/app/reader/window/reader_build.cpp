#include <algorithm>
#include "platform/api/reader_root.h"
#include "render/page_content.h"
#include "ui/controls/text.h"
#include "ui/controls/buttons.h"
#include "ui/controls/icons.h"
#include "ui/controls/sliders.h"
#include "ui/controls/panels.h"
#include "ui/dialogs/modals.h"
#include "ui/style/theme.h"
#include "storage/annotation_database.h"
#include "reading/rendering_mode.h"
#include "assets/bundled_fonts.h"
#include "reader_p.h"
#include "app/about/about_page.h"
#include "dictionaries/manager.h"
#include "dictionaries/web_search.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "platform/api/display_refresh.h"
#include "support/diagnostics.h"
#include "ui/style/metrics.h"
#include "ui/panel_timing.h"
#include "storage/reader_storage.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/sleep_editor.h"
#include "app/reader/settings/sleep_gallery.h"
#include "render/page_refresh_regions.h"
#include "reading/appearance_settings.h"
#include "reading/page_navigation.h"
#include <QApplication>
#include <QGridLayout>
#include <QPainter>
#include <QMap>
#include <QHBoxLayout>
#include <QSlider>
#include <QScreen>
#include <QVBoxLayout>
#include <utility>

namespace kobalt::reader {
namespace strings = kobalt::strings;
using namespace kobalt::storage;
namespace metrics = kobalt::ui::metrics;
using kobalt::Choice;
using kobalt::ChoiceScreen;
using kobalt::platform::textRefresh;
using kobalt::ui::buttonIcon;
using kobalt::ui::ControlIcon;
using kobalt::ui::makeButton;
using kobalt::ui::SettingSlider;

template <class T, class... Args>
static T *takeControl(T *&prepared, QWidget *reader, Args &&...args);

namespace {
class BookmarkTray final : public ui::Panel
{
public:
    explicit BookmarkTray(QWidget *parent) : ui::Panel(parent)
    {
        setAttribute(Qt::WA_OpaquePaintEvent, false);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        if (testAttribute(Qt::WA_OpaquePaintEvent)) {
            painter.fillRect(rect(), ui::themeColors(this).paper);
            ui::paintEdges(painter, rect(), ui::Edges(Qt::LeftEdge),
                           palette().color(QPalette::WindowText), metrics::control::border);
        }
        painter.setRenderHint(QPainter::Antialiasing);
        const int padding = ui::px(12);
        QMap<int, QVector<QRect>> columns;
        for (auto *button : findChildren<QPushButton *>(QString(), Qt::FindDirectChildrenOnly))
            if (!button->isHidden())
                columns[button->x()].append(button->geometry());
        for (const auto &buttons : columns) {
            QRect content;
            for (const auto &button : buttons)
                content |= button;
            const qreal inset = int(metrics::control::border) / 2.0;
            const auto bounds =
                    QRectF(content.adjusted(-padding, -2 * padding, padding, 2 * padding))
                            .adjusted(inset, inset, -inset, -inset);
            painter.setPen(QPen(palette().color(QPalette::WindowText), metrics::control::border));
            painter.setBrush(ui::themeColors(this).paper);
            painter.drawRoundedRect(bounds, bounds.width() / 2, bounds.width() / 2);
            painter.setPen(QPen(ui::dividerColor(this), metrics::control::border));
            const qreal dividerInset = bounds.width() / 4;
            for (int row = 1; row < buttons.size(); ++row) {
                const qreal y = (buttons[row - 1].bottom() + 1 + buttons[row].top()) / 2.0;
                painter.drawLine(QPointF(bounds.left() + dividerInset, y),
                                 QPointF(bounds.right() - dividerInset, y));
            }
        }
    }
};

class ReturnTitle final : public ui::InterfaceLabel
{
public:
    using ui::InterfaceLabel::InterfaceLabel;

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto *button = qobject_cast<QPushButton *>(parentWidget());
        // A large interface scale can leave the button only the arrow's cell.
        if (button && button->width() <= int(metrics::chrome::cellWidth))
            return;
        QPainter painter(this);
        painter.setFont(font());
        const bool pressed = button && button->isEnabled() && button->isDown();
        const auto colors = button ? button->palette() : palette();
        painter.setPen(!isEnabled()
                               ? ui::labelInk(this)
                               : colors.color(pressed ? QPalette::Window : QPalette::WindowText));
        const auto bounds = contentsRect().adjusted(margin(), margin(), -margin(), -margin());
        // Font line boxes include padding above and below the visible letters.
        ui::drawOpticalText(painter, bounds.translated(0, metrics::chrome::returnTitleOffset),
                            text(), true);
    }
};

class ReturnButton final : public ui::Button
{
public:
    ReturnButton(const QString &caption, QWidget *parent) : ui::Button(caption, parent)
    {
        QImage mask(glyph, glyph, QImage::Format_ARGB32_Premultiplied);
        mask.fill(Qt::transparent);
        QPainter painter(&mask);
        ui::controlIcon(ControlIcon::Back, Qt::black).paint(&painter, mask.rect());
        painter.end();
        for (int y = 0; y < mask.height(); ++y)
            for (int x = 0; x < mask.width(); ++x)
                if (qAlpha(mask.pixel(x, y)))
                    arrowInk |= QRect(x, y, 1, 1);
    }

    int labelStart(const QFont &captionFont) const
    {
        const int arrowLeft = (int(metrics::chrome::cellWidth) - glyph) / 2;
        return arrowLeft + arrowInk.right() + 1 + int(metrics::chrome::returnLabelGap)
                - ui::interfaceInkBounds(text(), captionFont).left();
    }

    QSize sizeHint() const override
    {
        ensurePolished();
        const auto content = layout() ? layout()->sizeHint() : QSize();
        return { content.width(), qMax(content.height(), int(metrics::chrome::actionHeight)) };
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const bool pressed = isEnabled() && isDown();
        const auto paper = palette().color(QPalette::Window);
        const auto ink = ui::labelInk(this);
        painter.fillRect(rect(), pressed ? ink : paper);
        // Zen mode shows the arrow alone, centered in its cell.
        const bool arrowOnly = property("reader_arrow_only").toBool();
        const QRect iconCell =
                arrowOnly ? rect() : QRect(0, 0, metrics::chrome::cellWidth, height());
        if (property("reader_return_divider").toBool())
            ui::paintEdges(painter, rect(), Qt::RightEdge, palette().color(QPalette::Mid));
        const auto *title = findChild<QLabel *>("readingMenuReturnTitle");
        qreal letterOffset = 0;
        if (title && !arrowOnly && !title->text().isEmpty()) {
            const auto word = ui::interfaceInkBounds(title->text(), title->font());
            const auto first = ui::interfaceInkBounds(title->text().left(1), title->font());
            letterOffset = (first.top() + first.bottom() - word.top() - word.bottom()) / 2.0;
        }
        const int top = qRound((height() - 1) / 2.0 + letterOffset
                               - (arrowInk.top() + arrowInk.bottom()) / 2.0)
                + int(metrics::chrome::returnArrowOffset);
        const QRect bounds((iconCell.width() - glyph) / 2, top, glyph, glyph);
        if (arrowOnly) {
            const int side = metrics::chrome::cellIcon;
            ui::paintStyledIcon(painter, ui::widgetIconStyle(this), ControlIcon::Back,
                                QRect((width() - side) / 2, (height() - side) / 2, side, side),
                                pressed ? paper : ink);
        } else {
            ui::controlIcon(ControlIcon::Back, pressed ? paper : ink).paint(&painter, bounds);
        }
    }

private:
    const int glyph = metrics::chrome::backIcon;
    QRect arrowInk;
};

kobalt::ui::Button *iconButton(QWidget *parent, QBoxLayout *layout, const char *name,
                               const QString &label, ControlIcon icon)
{
    auto *button = new kobalt::ui::Button({}, parent);
    button->setObjectName(name);
    button->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(button);
    button->setAccessibleName(label);
    button->setToolTip(label);
    kobalt::ui::iconAction(button, icon, label);
    button->setFixedWidth(metrics::control::iconButtonWidth);
    return button;
}
} // namespace

ChapterHeader::ChapterHeader(QWidget *parent) : QPushButton(parent)
{
    setObjectName("readingMenu");
    kobalt::ui::setTreeLook(this, kobalt::ui::Look().minimumHeight(0).padded(0));
    setUpdatesEnabled(false);
    // The page handles taps on the strip, including the bookmark corner.
    // On firmware 4 a touch on this button never became a click.
    setAttribute(Qt::WA_TransparentForMouseEvents);
}

Reader::Reader(std::unique_ptr<kobalt::ReadingBook> openedBook,
               kobalt::ReaderOrientation *orientation, kobalt::ReaderHostServices hostServices)
    : ReaderWindow(hostServices.parent,
                   hostServices.parent ? Qt::WindowFlags(Qt::Widget) : hostServices.windowFlags),
      services(std::move(hostServices)),
      book(std::move(openedBook)),
      session(book->session()),
      orientation(orientation)
{
    Q_ASSERT(services.complete());
    ui::retryFailedPrivateInterfaceFonts();
    annotationDraft = std::make_unique<AnnotationDraft>(
            *session, [this] { return !lifecycleHidden && !services.suspended(); });
    if (services.annotationExporter)
        annotationExporter = services.annotationExporter(this);
    building.start();
    // Qt 5.2 leaves default-constructed timers looking valid.
    openingStarted.invalidate();
    showing.invalidate();
    turnStarted.invalidate();
    setObjectName("readerWindow");
    setProperty("kobalt_touch_window", true);
    // Panels and display adapters find the reader's refresh hints here.
    kobalt::platform::markReaderRoot(this);
    setAttribute(Qt::WA_DeleteOnClose);
    // Member timers belong to the window, so a check of its children finds them.
    for (auto *timer : { &kosyncOpeningGrace, &renderNoticeTimer, &resizeTimer, &annotationModeHide,
                         &annotationReopen, &brightnessHide, &lightFeedback, &cachedCountShown })
        timer->setParent(this);
    presentation = services.presentation(this);
    Q_ASSERT(presentation);
    presentation->inputResumed = [this] {
        if (syncCoordinator)
            syncCoordinator->resume();
    };
    dictionary = services.dictionary();
    if (services.downloadableDictionaries)
        dictionary = std::make_unique<kobalt::DictionaryManager>(
                book->paths().directory + "/dictionaries", std::move(dictionary));
    if (!book->dictionaryChoice().isEmpty()) {
        QString error;
        dictionary->select(book->identity(), book->dictionaryChoice(), &error);
    }
    setWindowModality(Qt::ApplicationModal);
    // A damaged settings file still falls back to the defaults, as a
    // missing one does, but the diagnostics say which it was.
    const auto savedSettings = kobalt::storage::readPreferences(book->paths().preferences());
    if (savedSettings.status != kobalt::storage::ReadStatus::Ok
        && savedSettings.status != kobalt::storage::ReadStatus::Missing)
        kobalt::diagnostic("settings-unreadable",
                           { { "status", kobalt::storage::readStatusName(savedSettings.status) } },
                           false);
    preferences = appearance::readerPreferences(savedSettings.object, book->layoutPreferences());
    // Saved with the remembered layout below.
    appearance::migrateSlightlyLargerText(preferences, ui::platformTextScale());
    ui::setInterfaceTextSize(appearance::interfaceTextSize(preferences));
    if (kobalt::annotationDatabaseEnabled())
        savedWords = std::make_unique<kobalt::SavedWords>(book->paths().directory);
    session->setPublisherPageNumbers(publisherPagesEnabled());
    const auto markLayout = [this] {
        const auto key = layoutKey();
        return publisherPagesEnabled() && !key.isEmpty() ? key + "/printed" : key;
    };
    bookmarks = std::make_unique<kobalt::BookmarkSession>(
            *session, markLayout, book->paths().annotations(), book->identity(),
            book->fingerprint(), session->title(), book->paths().database());
    highlights = std::make_unique<kobalt::HighlightSession>(
            *session, markLayout, book->paths().annotations(), book->identity(),
            book->fingerprint(), session->title(), book->paths().database());
    // New bookmarks and annotations show the time the reader shows.
    const auto utcNow = [this] { return localDateTime().toUTC(); };
    bookmarks->utcNow = utcNow;
    highlights->utcNow = utcNow;
    highlights->changed = [this] {
        syncMarkupRequest();
        annotationFrame.clear();
        if (bookmarkList.shown() && bookmarkList->annotationsShown()) {
            const bool ready = highlights->resolved() || highlights->sync();
            bookmarkList->showAnnotations(ready ? annotationRows() : QVector<BookmarkRow>(),
                                          !ready);
        }
        if (!annotationSaving) {
            refresh();
        }
    };
    highlights->saved = [this] {
        if (noteEditor && noteEditor->saving())
            noteEditor->saved();
    };
    // A highlight save on the writer thread failed and the saved list is back.
    highlights->saveFailed = [this] {
        if (noteEditor && noteEditor->saving()) {
            noteEditor->setError(strings::get("annotations.note_save_failed"));
            if (!exitPending)
                return;
        }
        kobalt::qt::later(0, this, [this] {
            if (exitPending) {
                failExit(closeRequest, strings::get("annotations.change_not_saved"));
                return;
            }
            showHighlightError();
        });
    };
    bookmarks->changed = [this] {
        if (bookmarkList.shown() && bookmarkList->bookmarksShown()) {
            bookmarkList->showBookmarks(bookmarkRows());
        }
        refresh();
    };
    bookmarks->added = [this] {
        page->bookmarked = true;
        pageScrubber->setCurrentPageBookmarked(true);
        if (bookmarks->resolved()) {
            pageScrubber->setBookmarkedPages(bookmarks->pages());
        }
        page->refreshContent();
        if (bookmarkList.shown() && bookmarkList->bookmarksShown()) {
            bookmarkList->showBookmarks(bookmarkRows());
        }
        saveSoon();
    };
    bookmarks->failed = [this] {
        kobalt::qt::later(0, this, [this] {
            if (exitPending) {
                failExit(closeRequest, bookmarks->error());
                return;
            }
            showBookmarkError();
        });
    };
    // Choose the text weight before the first font is used.
    kobalt::ui::setInterfaceWeight(kobalt::ui::heavierTextSteps);
    loadThemeSettings();
    settingsDictionaryFontFace = preferences.value("dictionary_font_face").toString();
    settingsDictionaryFontSize = preferences.value("dictionary_font_size").toInt(100);
    settingsDictionaryAlignment = preferences.value("dictionary_alignment").toString("default");
    for (auto *face : { &themeDraft.mainFace, &settingsMonoFace, &settingsStripFace,
                        &settingsDictionaryFontFace }) {
        if (!session->fontFaces().contains(*face))
            face->clear();
        if (!face->isEmpty())
            registerPickerFonts(*face);
    }
    applyThemeFonts();
    // Set only our window; native Nickel controls keep their own font.
    setFont(kobalt::ui::interfaceFont());
    kobalt::ui::keepInterfaceUnhinted(this);
    ui::styleRoot(this);
    QElapsedTimer part;
    part.start();
    const auto built = [this, &part](const char *name) {
        openingStages[QString("build_%1_ms").arg(QLatin1String(name))] = part.nsecsElapsed() / 1e6;
        part.restart();
    };
    buildReadingPage();
    built("reading_page");
    startClockTimer();
    // The light belongs to the window. The overlay rebuilds only its panel.
    light = services.light(this);
    Q_ASSERT(light);
    warmthSupported = services.lightAvailable() && light->initialize() && light->hasWarmth();
    buildNoticeTimers();
    // Set up KOSync and the book's dictionary language before binding Settings.
    buildKosync();
    if (services.downloadableDictionaries)
        static_cast<kobalt::DictionaryManager *>(dictionary.get())
                ->setLanguage(session->state().value("language").toString());
    built("kosync");
    connectLightGestures();
    buildOverlay(built);
    if (savedWords) {
        savedWords->relocate(wordsBook(), wordsSource(), session->title(), session->author());
        savedWords->changed = [this] { reloadWords(); };
    }
    textRefresh(this);
    for (auto *widget : findChildren<QWidget *>())
        textRefresh(widget);
    connect(header, &QPushButton::clicked, this, [this] {
        if (topControls->isVisible()) {
            flashAfterMenu = true;
            dismissControls();
        } else
            showControls();
    });
    // Keep the displayed page untouched while a turn renders. Refreshing
    // at request time sends the old page to the panel a second time.
    this->session->updated = [this] { refresh(); };
    this->session->renderProgressChanged = [this] {
        if (session->renderProgress().active) {
            book->pauseLocalPace();
        }
        refreshRenderNotice();
    };
    this->session->turnBoundary = [this](int direction) { turnPage(direction, 0, false); };
    this->session->printedLabelsChanged = [this] {
        if (pageScrubber->isVisible())
            pageScrubber->refreshPageLabels();
        if (choices.shown())
            choices->refreshPageLabels();
    };
    if (!prepareControlsUpfront())
        this->session->settled = [this] { preparePanels(); };
    // Kobo's Qt 5 does not resize a full-screen window when the screen
    // turns. A reader inside another window follows that window's layout.
    connect(QGuiApplication::primaryScreen(), &QScreen::geometryChanged, this,
            [this](const QRect &geometry) {
                if (isWindow() && isVisible() && !closing)
                    setGeometry(geometry);
            });
    resize(QGuiApplication::primaryScreen()->size());
    prepareSleepImages();
    book->onPositionSaved([this](const QString &position, quint64 epoch) {
        if (sleepSave == SleepSave::Idle || epoch != wakePositionEpoch || lifecycleHidden || closing
            || exitPending || position.isEmpty() || position == sleepSavePosition)
            return;
        // The newer position is on storage. Retire the wake prompt; Nickel still
        // owns any uncommitted time and any write already in flight.
        if (sleepSave == SleepSave::Failed && closeSaveError)
            closeSaveError->dismissed();
        sleepSave = SleepSave::Idle;
    });
    book->onCheckpointFailed([this] { localSaveDue = true; });
    connectPageInput();
    openingStages["build_ms"] = building.nsecsElapsed() / 1e6;
    kobalt::platform::setReaderRefreshWindow(this);
    qApp->installEventFilter(this);
    // Remember this book's layout as the last layout in the shared profile.
    if ((savedSettings.status == kobalt::storage::ReadStatus::Ok
         || savedSettings.status == kobalt::storage::ReadStatus::Missing)
        && !session->temporaryTypography()) {
        auto global = appearance::globalPreferences(preferences);
        appearance::rememberTextLayout(global, session->state());
        appearance::rememberPageMargins(global, session->state());
        if (global != savedSettings.object) {
            // The shared settings must be on disk before the reader uses them.
            // The window is not shown yet, so no input can arrive.
            mainthread::AllowBlocking allow("remembered layout before reader input");
            if (!kobalt::storage::updatePreferences(book->paths().preferences(),
                                                    savedSettings.object, global))
                kobalt::diagnostic("last-appearance-unsaved", {},
                                   kobalt::DiagnosticSeverity::Error);
        }
    }
    startDeviceObservers();
}

void Reader::prepareSleepImages()
{
    prepareSleepCover();
    loadTodayReading();
    if (sleep::uses(preferences, sleep::Mode::Overlay))
        prepareSleepOverlay();
    prepareSleepWallpapers();
}

kobalt::reader::Connections &Reader::radioConnections()
{
    if (!connections)
        connections = new kobalt::reader::Connections(this, services);
    return *connections;
}

void Reader::startDeviceObservers()
{
    startClock();
    if (services.observeBluetooth)
        services.observeBluetooth(this, [this](BluetoothStatus state) {
            radioConnections().bluetoothChanged(state);
            lastBluetooth = state;
            bluetoothReported = true;
            if (menuBluetooth->setStatus(state.enabled, state.connected) && topControls->isVisible()
                && !lifecycleHidden)
                syncNavigation();
        });
    // With the Wi-Fi power saver, the host's own background requests must not
    // turn Wi-Fi back on while this book is open, for example after a wake.
    if (services.holdWifiOff)
        services.holdWifiOff(this, [this] { return !closing && wifiPowerSaverApplies(); });
    if (services.observeWifi)
        services.observeWifi(this, [this](WifiStatus state) {
            radioConnections().wifiChanged(state);
            wifiConnected = state.connected;
            lastWifi = state;
            wifiReported = true;
            if (menuWifi->setStatus(state.enabled, state.connected, state.strength)
                && topControls->isVisible() && !lifecycleHidden)
                syncNavigation();
        });
    const auto battery = services.battery();
    lowBattery = !battery.charging && !battery.fullyCharged && battery.percent >= 0
            && battery.percent <= 5;
    if (services.observeBattery) {
        services.observeBattery(this, [this] {
            const auto battery = services.battery();
            lowBattery = !battery.charging && !battery.fullyCharged && battery.percent >= 0
                    && battery.percent <= 5;
            updateSleepBattery(battery);
            updateBatteryIndicators(battery);
        });
    }
    // Android can suspend the app without hiding the embedded reader widget.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this] {
        observeReading();
        if (services.suspended())
            book->checkpointReadingHistory();
    });
}

void Reader::buildOverlay(const std::function<void(const char *)> &built)
{
    const auto step = [&built](const char *name) {
        if (built)
            built(name);
    };
    prepareControls(services.preparedControls, services, orientation->automaticAvailable());
    buildLinkReturn();
    buildToolbar();
    step("toolbar");
    buildBottomControls();
    step("bottom_controls");
    appearanceLayout = buildMenu();
    step("menu");
    buildPinnedBookmarks();
    syncLocationUnits();
    step("overlays");
    buildNotices();
    step("notices");
    // The Sync button follows the account that buildKosync() read.
    updateKosyncToolbar();
    configureNavigation();
    // Bind the book while the loading screen still covers the reader.
    if (prepareControlsUpfront()) {
        preparePanelsNow();
        ensureAppearance();
        ensureSettings();
        step("panels");
    }
    menu->hide();
    topControls->hide();
    bottomControls->hide();
}

void Reader::tearDownOverlay()
{
    // Stop the work whose results land in overlay widgets.
    ++searchEpoch;
    pendingSearchHit = {};
    session->cancelSearch();
    if (searchPanel.built())
        searchPanel->stop();
    // The results go with the search panel. rebuildOverlay() updates the
    // Return button, which keeps the passage history.
    returnToSearchResults = false;
    cancelStylingSamples();
    session->cancelPagePreview();
    pageScrubber->cancel();
    seekOpen = false;
    if (textPresetPreviewRender)
        textPresetPreviewRender->store(true);
    ++imageRequest;
    ++savedLookupEpoch;
    ++chapterActionRequest;
    dismissKosyncEditors();
    if (connections)
        connections->dismiss();
    // Callbacks that overlay widgets run as they hide or go.
    if (appearancePreview)
        appearancePreview->followPanel(nullptr, {});
    if (general) {
        general->stylingHidden = {};
        general->hidden = {};
        general->modesSwitched = {};
    }
    lightPopup->changed = {};
    pageScrubber->printedLabel = {};
    pageScrubber->cancelled = {};
    // The checkboxes go, their values stay for the next Settings.
    for (auto &binding : preferenceCheckBindings)
        binding.check.unbind();
    for (auto *check : { &darkOption,
                         &animationOption,
                         &edgeLightOption,
                         &lightGestureFeedbackOption,
                         &automaticOpeningOption,
                         &minimalAnnotationOption,
                         &publisherPageOption,
                         &sideloadedFontsFirstOption,
                         &hideTabLabelsOption,
                         &zenModeOption,
                         &saveWordsOption,
                         &softerDividersOption,
                         &wifiPowerSaverOption,
                         &disableStandbyOption,
                         &standaloneModeOption,
                         &hideNonlinearOption,
                         &inpageFootnotesOption,
                         &bionicOption,
                         &hideBookOnSleepOption,
                         &openingCoverOption,
                         &debugModeOption })
        check->unbind();
    // Dialogs first, so that none outlives the panel it belongs to. A widget
    // that a parent in this list deletes leaves the list on its own.
    QVector<QPointer<QWidget>> overlay;
    for (QWidget *widget : std::initializer_list<QWidget *>{
                 settingsSheet,
                 fontDefaultDialog,
                 textSizeDialog,
                 swipeLimitsDialog,
                 linkDialog,
                 debugDialog,
                 evictionDialog,
                 refreshPopup,
                 wordScopePopup,
                 sleepPopup,
                 sleepGallery,
                 sleepEditor,
                 greetingEditor,
                 textPresetGallery,
                 textPresetEditor,
                 textPresetActions,
                 pageNavigationPopup,
                 tapZonesPopup,
                 longPressPopup,
                 navigationBarPopup,
                 menuViewPopup,
                 tappableLinksPopup,
                 chapterGroupsPopup,
                 annotationInteractionPopup,
                 menuGesturePopup,
                 marksActions,
                 removeDialog,
                 customReplaceDialog,
                 annotationErrorDialog,
                 settingsWriteErrorDialog,
                 formattingWarningDialog,
                 memoryLimitWarningDialog,
                 activityWelcome,
                 activityView,
                 kosyncPage ? kosyncPage->editorDialog.data() : nullptr,
                 bookmarkList.built() ? bookmarkList->pinDialog() : nullptr,
                 bookmarkList.built() ? bookmarkList->pinHelpDialog() : nullptr,
                 general,
                 acknowledgments,
                 fieldChooser,
                 headerFooterView,
                 appearancePreview,
                 linkDiscovery,
                 menu,
                 topControls,
                 bottomControls,
                 pageScrubber,
                 linkReturn,
                 lightPopup,
                 chapterGraph.built(),
                 choices.built(),
                 pinnedBookmarks,
                 bookmarkList.built(),
                 wordNotice,
                 dictionaryPanel.built(),
                 linkPanel.built(),
                 searchPanel.built(),
                 imageViewer.built(),
                 busyNotice,
                 brightnessNotice,
                 annotationModeNotice,
                 annotationPopover.built() })
        if (widget)
            overlay.append(widget);
    // ~Navigation restores the toolbar buttons that it restyled, so it goes
    // while they are still there.
    navigation.reset();
    greetingKeyboard.reset();
    textPresetKeyboard.reset();

    for (const auto &widget : overlay)
        if (widget)
            widget->hide();
    // Deleting a widget can still emit its signals, such as a stack's page
    // change. Nothing may call back into the reader while its pointers are
    // cleared.
    for (const auto &widget : overlay) {
        if (!widget)
            continue;
        disconnect(widget, nullptr, this, nullptr);
        for (auto *child : widget->findChildren<QObject *>())
            disconnect(child, nullptr, this, nullptr);
    }

    // Settings and its controls.
    general = nullptr;
    settingsHideForTextSize = false;
    kosyncPage = nullptr;
    settingsPages = nullptr;
    settingsError = nullptr;
    resetDefaults = nullptr;
    refreshButton = refreshStrengthButton = nullptr;
    sleepScreenButton = sessionTimeoutButton = nullptr;
    pageNavigationButton = tapZonesButton = navigationBarButton = chapterGroupsButton = nullptr;
    menuViewButton = tappableLinksButton = annotationInteractionButton = nullptr;
    settingsPagesShown.clear();
    // Text and Layout, which ensureAppearance() builds again when they open.
    appearanceBuilt = false;
    appearanceLayout = {};
    appearancePreview = nullptr;
    textPresetSection = nullptr;
    fontButton = nullptr;
    sizeSlider = opticalSizeSlider = weightSlider = variableWeightSlider = nullptr;
    spacingSlider = marginSlider = verticalMarginSlider = bookSlider = nullptr;
    weightControls.clear();
    alignmentButtons.clear();
    hyphenButtons.clear();
    rotationButtons.clear();
    autoRotateOption = lockRotationOption = nullptr;
    headerFooterRow = nullptr;
    slotMap = nullptr;
    slotHint = nullptr;
    presetCards.clear();
    headerSizeControl = footerSizeControl = paddingControl = nullptr;
    progressBarButtons.clear();
    progressTicksButton = nullptr;
    headerFooterView = nullptr;
    fieldChooser = nullptr;
    fieldChooserEdit = {};
    menu = nullptr;
    panels = nullptr;
    previewLabel = nullptr;
    choosingTypography = false;
    // The menu and its bars.
    topControls = nullptr;
    bottomControls = nullptr;
    toolbarComposition = {};
    toolbarButtons = {};
    topActions.clear();
    menuClock = nullptr;
    menuSession = nullptr;
    menuBattery = nullptr;
    menuBluetooth = nullptr;
    menuWifi = nullptr;
    pageScrubber = nullptr;
    chapterButton = nullptr;
    linkReturn = nullptr;
    lightPopup = nullptr;
    chapterGraph.reset();
    choices.reset();
    pinnedBookmarks = nullptr;
    pinnedButtons.clear();
    acknowledgments = nullptr;
    linkDiscovery = nullptr;
    linkDiscoveryHint = linkDiscoveryExit = nullptr;
    // The views over the page and the notices.
    bookmarkList.reset();
    wordList = allWords = nullptr;
    wordPage = nullptr;
    wordNotice = nullptr;
    dictionaryPanel.reset();
    linkPanel.reset();
    searchPanel.reset();
    imageViewer.reset();
    busyNotice = nullptr;
    brightnessNotice = nullptr;
    annotationModeNotice = nullptr;
    annotationPopover.reset();

    for (const auto &widget : overlay)
        delete widget.data();
}

void Reader::buildReadingPage()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    page = new kobalt::ReadingPage(this, services.cancelAnimation);
    page->setLongPressDuration(pageNavigation::longPressDuration(preferences));
    page->rightClickAnnotations = services.rightClickAnnotations;
    layout->addWidget(page, 1);
    page->setFont(kobalt::ui::headerFooterFont());
    ui::setTreeLook(page, ui::Look().typeface(ui::Face::HeaderFooter));
    page->held = [this](QPoint point) {
        if (beginAnnotationDrag(point, -1))
            finishAnnotationDrag(false);
    };
    page->imageHeld = [this](QPoint point) {
        if (session->busy() || lifecycleHidden || closing || exitPending || exportRunning
            || annotationSaving || services.suspended() || book->deviceTransition()
            || appearanceEdit.panelOpen() || settingsVisible() || searchPanel.shown()
            || linksActive() || !pageImageAtPoint(page->image, point))
            return false;
        // Small image-only note references keep their link/selection behavior.
        for (const auto &link : session->pageLinks())
            if (link.kind == LinkKind::Footnote)
                for (const auto &rect : link.rectangles)
                    if (rect.contains(point))
                        return false;
        dismissControls();
        dismissLookup();
        clearAnnotationDraft();
        openImagePreview(point);
        return true;
    };
    header = new ChapterHeader(page);
    const auto chrome = kobalt::headerfooter::select(preferences, services.phoneLayout);
    chromePreset = chrome.preset;
    page->chrome = chrome.layout;
}

QWidget *Reader::buildDictionaryPanel()
{
    dictionaryPanel.adopt(
            takeControl(services.preparedControls->dictionary, this, services.keyboard));
    dictionaryPanel->cardSizeChanged = [this](bool expanded) { rememberReadingCardSize(expanded); };
    dictionaryPanel->setDefinitionFont(settingsDictionaryFontFace, settingsDictionaryFontSize);
    dictionaryPanel->setDefinitionAlignment(
            appearance::dictionaryTextAlignment(settingsDictionaryAlignment));
    dictionaryPanel->setWebSearchProvider(preferences.value(websearch::preference).toString());
    dictionaryPanel->setLanguage(session->state().value("language").toString());
    dictionaryPanel->dismissed = [this] { dismissDictionary(); };
    dictionaryPanel->requested = [this](const QString &query) {
        if (lifecycleHidden || services.suspended() || closing)
            return;
        dictionaryVisit = { query, dictionary->lookup(book->identity(), query) };
        showDictionaryVisit();
    };
    dictionaryPanel->nestedRequested = [this](const QString &query) {
        if (lifecycleHidden || services.suspended() || closing || dictionaryVisit.query.isEmpty()
            || query == dictionaryVisit.query)
            return;
        dictionaryVisit.page = dictionaryPanel->definitionPage();
        dictionaryVisit.definitionWord = dictionaryPanel->definitionWord();
        dictionaryHistory.append(std::move(dictionaryVisit));
        dictionaryVisit = { query, dictionary->lookup(book->identity(), query) };
        showDictionaryVisit();
    };
    dictionaryPanel->backRequested = [this] {
        if (dictionaryHistory.isEmpty() || lifecycleHidden || services.suspended() || closing)
            return;
        dictionaryVisit = dictionaryHistory.takeLast();
        showDictionaryVisit(false);
    };
    dictionaryPanel->searchRequested = [this](const QString &query) { openSearch(query); };
    dictionaryPanel->webSearchAvailable = [this] { return services.browserAvailable(); };
    dictionaryPanel->webSearchRequested = [this](const QUrl &url) {
        if (closing || lifecycleHidden || services.suspended())
            return;
        if (!services.browserAvailable() || !services.openBrowser(url, this, BrowserMode::Modal))
            showAnnotationError(strings::get("link_panel.browser_unavailable"),
                                strings::get("dictionary_panel.search_web"),
                                "dictionaryBrowserError");
    };
    dictionaryPanel->chosen = [this](const QString &id) {
        if (lifecycleHidden || services.suspended() || closing)
            return;
        const auto previous = dictionaryPanel->shownDictionary();
        QString error;
        if (!dictionary->select(book->identity(), id, &error)) {
            kobalt::DictionaryResult result;
            result.error = error;
            dictionaryVisit.result = result;
            dictionaryVisit.page = 0;
            dictionaryVisit.definitionWord = {};
            showDictionaryVisit(false);
            return;
        }
        book->saveDictionaryChoice(id, [this, previous](bool saved) {
            if (!saved) {
                if (!previous.isEmpty()) {
                    QString ignored;
                    dictionary->select(book->identity(), previous, &ignored);
                }
                showSettingsWriteError();
                return;
            }
            if (!dictionaryPanel.shown() || lifecycleHidden || closing)
                return;
            dictionaryVisit.result = dictionary->lookup(book->identity(), dictionaryVisit.query);
            dictionaryVisit.page = 0;
            dictionaryVisit.definitionWord = {};
            showDictionaryVisit();
        });
    };
    if (savedWords)
        dictionaryPanel->saveToggled = [this](bool save) { saveLookedUpWord(save); };
    return dictionaryPanel.built();
}

QWidget *Reader::buildLinkPanel()
{
    linkPanel.adopt(takeControl(services.preparedControls->link, this));
    linkPanel->cardSizeChanged = [this](bool expanded) { rememberReadingCardSize(expanded); };
    linkPanel->dismissed = [this] {
        dismissLookup();
        updateLinkReturn();
    };
    linkPanel->navigate = [this](const QString &target) { goToPassage(target); };
    return linkPanel.built();
}

void Reader::buildLinkReturn()
{
    linkReturn = new kobalt::ui::BackButton(strings::get("reader.return_to_passage"), this);
    linkReturn->setObjectName("linkReturn");
    ui::setLook(linkReturn, ui::looks::outlined().minimumHeight(0).padded(0));
    linkReturn->setFixedSize(metrics::links::returnWidth, metrics::links::returnHeight);
    linkReturn->hide();
    connect(linkReturn, &QPushButton::clicked, this, [this] {
        if (this->session->busy() || lifecycleHidden || closing || services.suspended())
            return;
        if (returnToSearchResults) {
            openSearch();
            return;
        }
        if (linkHistory.isEmpty())
            return;
        dismissLookup();
        dismissControls();
        returningFromLink = true;
        this->session->goTo(linkHistory.last().position);
        refresh();
    });
}

QWidget *Reader::buildSearchPanel()
{
    searchPanel.adopt(takeControl(services.preparedControls->search, this, services.keyboard));
    searchPanel->requested = [this](const QString &query) {
        const auto epoch = ++searchEpoch;
        QPointer<Reader> guard(this);
        this->session->search(
                query,
                [guard, epoch](kobalt::SearchBatch batch) {
                    if (!guard || guard->searchEpoch != epoch || guard->lifecycleHidden)
                        return;
                    guard->searchPanel->append(batch, guard->session->pages());
                },
                searchPanel->scope(), searchOriginal, false);
    };
    searchPanel->detailsRequested =
            [this](QVector<kobalt::SearchHit> hits,
                   std::function<void(QVector<kobalt::SearchHit>)> finished) {
                const auto epoch = searchEpoch;
                QPointer<Reader> guard(this);
                this->session->searchDetails(
                        std::move(hits), searchPanel->scope(), searchOriginal,
                        [guard, epoch, finished](QVector<kobalt::SearchHit> resolved) {
                            if (guard && guard->searchEpoch == epoch && !guard->lifecycleHidden) {
                                if (!guard->publisherPagesEnabled())
                                    for (auto &hit : resolved)
                                        hit.printedPage.clear();
                                finished(std::move(resolved));
                            }
                        });
            };
    searchPanel->dismissed = [this] { closeSearch(); };
    searchPanel->returnToStart = [this] {
        // Returning ends the search trip; the next search starts from here.
        const auto start = std::exchange(searchOriginal, QString());
        closeSearch();
        if (this->session->state().value("position").toString() != start)
            this->session->goTo(start);
    };
    searchPanel->selected = [this](kobalt::SearchHit hit) {
        closeSearch();
        pendingSearchHit = hit;
        this->session->goTo(hit.start, true);
    };
    syncLocationUnits();
    return searchPanel.built();
}

QWidget *Reader::buildImageViewer()
{
    imageViewer.adopt(takeControl(services.preparedControls->image, this));
    imageViewer->rememberView = [this](QString id, QJsonObject view) {
        if (book->rememberImageView(id, view)) {
            QJsonObject snapshot;
            book->checkpoint(&snapshot, true);
        }
    };
    imageViewer->dismissed = [this](bool cleanPage) {
        ++imageRequest;
        if (choices.shown())
            choices->setFocus();
        else
            page->setFocus();
        observeReading();
        platform::requestRefresh(page,
                                 cleanPage ? platform::RefreshIntent::CleanPage
                                           : platform::RefreshIntent::ReadingPage);
        updateOrientationBlock();
        progressTick();
    };
    return imageViewer.built();
}

void Reader::openImagePreview(QPoint point, const QString &resource)
{
    if (session->busy())
        return;
    const auto safe = safeArea();
    imageViewer->setGeometry(rect().adjusted(0, safe.top, 0, -safe.bottom));
    imageViewer->open();
    observeReading();
    updateOrientationBlock();
    const auto request = ++imageRequest;
    QPointer<Reader> guard(this);
    session->imageAt(
            point,
            [guard, request](QImage image) {
                if (guard && guard->imageRequest == request && guard->imageViewer.shown()
                    && !guard->lifecycleHidden && !guard->closing) {
                    const auto id = imageContentId(image);
                    guard->imageViewer->setImage(std::move(image), guard->book->imageView(id));
                }
            },
            resource);
}

void Reader::startClockTimer()
{
    book->onEstimatesChanged([this] {
        // A pending page already picks up the new pace in its normal paint.
        if (closing || lifecycleHidden || session->busy() || turnPainted || !isVisible()
            || services.suspended()) {
            return;
        }
        if (chapterGraph.shown()) {
            updateReadingStats();
        }
        if (!chromeTicks() || topControls->isVisible() || settingsVisible()
            || dictionaryPanel.shown() || searchPanel.shown() || linksActive()) {
            return;
        }
        const auto before = page->slotContents;
        showChapterText();
        if (page->slotContents != before) {
            page->refreshContent();
        }
    });
    // The clock and menu status change once a minute. Wake just after each
    // change instead of every second.
    clockTimer = new QTimer(this);
    clockTimer->setObjectName("clockTimer");
    clockTimer->setSingleShot(true);
    // Qt rounds a long coarse timer to whole seconds and can fire it up to half
    // a second early, before the minute changes; that costs a second wakeup.
    clockTimer->setTimerType(Qt::PreciseTimer);
    connect(clockTimer, &QTimer::timeout, this, [this] {
        if (!isVisible() || services.suspended())
            return;
        // A timer that fires before the minute changes only re-arms, so the
        // minute work runs once a minute.
        const auto now = localDateTime();
        const bool due = clockMinute(now) != timerMinute;
        // The tick itself always re-arms from this minute.
        clockTimer->stop();
        startClock(now);
        if (!due)
            return;
        // The host's minute work runs whether or not a clock is shown. The
        // reading pace query runs only while something shows its result.
        if (paceNeeded())
            book->minuteTick();
        if (minuteTicked)
            minuteTicked();
        if (topControls->isVisible()) {
            updateMenuStatus(true);
            return;
        }
        if (!chromeTicks() || settingsVisible() || dictionaryPanel.shown() || searchPanel.shown()
            || linksActive())
            return;
        const auto before = page->slotContents;
        showChapterText();
        if (page->slotContents == before)
            return;
        // A clock tick changes the strips, not the book page. Keep its damage
        // out of the page-turn image and colour refresh policy.
        page->refreshContent();
    });
}

void MenuSessionLabel::setCountingPages(bool counting, bool useScreens)
{
    const auto name = counting
            ? strings::get(useScreens ? "reader.counting_screens" : "reader.counting_pages")
            : QString();
    if (accessibleName() != name)
        setAccessibleName(name);
    if (countingPages != counting) {
        countingPages = counting;
        update();
    }
}

void MenuSessionLabel::paintEvent(QPaintEvent *event)
{
    if (!countingPages) {
        InterfaceLabel::paintEvent(event);
        return;
    }
    QPainter painter(this);
    const QRect bounds = contentsRect();
    const int side = metrics::panel::bluetoothIconSize;
    // Align the hourglass ink with the clock digits beside it.
    const qreal top = bounds.top() + (bounds.height() - side) / 2. + ui::px(1);
    ui::paintOpeningIcon(painter, ControlIcon::Hourglass, QRectF(bounds.left(), top, side, side),
                         palette().color(QPalette::WindowText));
}

static void prepareToolbar(PreparedControls &controls)
{
    auto &toolbarComposition = controls.toolbar;
    auto *topControls = new kobalt::ui::Panel(controls.holder.get(), Qt::BottomEdge);
    topControls->setObjectName("readingMenuControlsTop");
    auto *toolbar = new QVBoxLayout(topControls);
    toolbarComposition.panel = topControls;
    toolbarComposition.rows = toolbar;
    toolbar->setContentsMargins(metrics::panel::toolbarMargins);
    toolbar->setSpacing(metrics::panel::statusGap);
    auto *status = new QGridLayout;
    status->setContentsMargins(metrics::panel::statusMargins);
    toolbar->addLayout(status);
    auto *clockLabel = new ui::InterfaceLabel(topControls);
    clockLabel->setOpticalCentering(true);
    auto *menuClock = clockLabel;
    menuClock->setObjectName("menuClock");
    menuClock->setFixedHeight(metrics::panel::statusHeight);
    menuClock->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    kobalt::ui::setTreeLook(menuClock, kobalt::ui::looks::font(metrics::panel::statusText));
    status->addWidget(menuClock, 0, 0);
    auto *menuSession = new MenuSessionLabel(topControls);
    menuSession->setObjectName("menuSession");
    menuSession->setFixedHeight(metrics::panel::statusHeight);
    menuSession->setAlignment(Qt::AlignCenter);
    kobalt::ui::setTreeLook(menuSession, kobalt::ui::looks::brand(metrics::panel::sessionText));
    status->addWidget(menuSession, 0, 1);
    status->setColumnStretch(0, 1);
    status->setColumnStretch(2, 1);
    auto *menuBattery = new kobalt::ui::BatteryIndicator(topControls);
    menuBattery->setObjectName("menuBattery");
    kobalt::ui::setTreeLook(menuBattery, kobalt::ui::looks::font(metrics::panel::batteryText));
    status->addWidget(menuBattery, 0, 2, Qt::AlignRight);
    auto *menuBluetooth = new kobalt::ui::BluetoothIndicator(topControls);
    menuBluetooth->setObjectName("menuBluetooth");
    toolbarComposition.bluetooth = menuBluetooth;
    auto *menuWifi = new kobalt::ui::WifiIndicator(topControls);
    menuWifi->setObjectName("menuWifi");
    toolbarComposition.wifi = menuWifi;
    auto *top = new QHBoxLayout;
    toolbar->addLayout(top);
    top->setSpacing(metrics::panel::toolbarGap);
    const auto &returnLabel = controls.returnLabel;
    auto *back = new ReturnButton(returnLabel, topControls);
    back->setObjectName("readingMenuReturn");
    back->setAccessibleName(returnLabel);
    back->setFocusPolicy(Qt::NoFocus);
    ui::setLook(back, ui::Look().bare().minimumWidth(0).strong());
    auto *returnRow = new QHBoxLayout(back);
    returnRow->setContentsMargins(0, 0, 0, 0);
    returnRow->setSpacing(0);

    auto *returnTitle = new ReturnTitle(returnLabel, back);
    returnTitle->setObjectName("readingMenuReturnTitle");
    returnTitle->setAttribute(Qt::WA_TransparentForMouseEvents);
    returnTitle->setAlignment(Qt::AlignCenter);
    returnTitle->setContentsMargins(0, 0, metrics::chrome::inset, 0);
    kobalt::ui::setTreeLook(returnTitle,
                            kobalt::ui::looks::brand(metrics::chrome::titleText).transparent());
    returnTitle->ensurePolished();
    returnRow->addSpacing(back->labelStart(returnTitle->font()));
    returnRow->addWidget(returnTitle, 1);
    toolbarComposition.exitAction = back;
    top->addWidget(back);
    const auto repaintTitle = [returnTitle] { returnTitle->update(); };
    QObject::connect(back, &QPushButton::pressed, returnTitle, repaintTitle);
    QObject::connect(back, &QPushButton::released, returnTitle, repaintTitle);
    back->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    top->addStretch(1);
    controls.lightButton =
            iconButton(topControls, top, "readingMenuLight",
                       strings::get("reader.brightness_and_warmth"), ControlIcon::Light);
    controls.typeButton = iconButton(topControls, top, "readingMenuTypography",
                                     strings::get("reader.typography"), ControlIcon::Typography);
    controls.layoutButton = iconButton(topControls, top, "readingMenuLayout",
                                       strings::get("reader.page_layout"), ControlIcon::Layout);
    controls.graphButton = iconButton(topControls, top, "readingMenuGraph",
                                      strings::get("reader.chapter_lengths"), ControlIcon::Graph);
    toolbarComposition.search = iconButton(topControls, top, "readingMenuSearchOpen",
                                           strings::get("reader.search_book"), ControlIcon::Search);
    toolbarComposition.sync = iconButton(topControls, top, "readingMenuKosyncManual",
                                         strings::get("kosync.sync_now"), ControlIcon::Sync);
    toolbarComposition.bookmarks =
            iconButton(topControls, top, "readingMenuBookmarks", strings::get("reader.bookmarks"),
                       ControlIcon::Bookmark);
    toolbarComposition.annotate =
            iconButton(topControls, top, "readingMenuAnnotate", strings::get("annotations.title"),
                       ControlIcon::Annotate);
    toolbarComposition.formattingWarning =
            iconButton(topControls, top, "formattingWarning",
                       strings::get("reader.formatting_warning"), ControlIcon::FileWarning);
    toolbarComposition.memoryLimitWarning =
            iconButton(topControls, top, "memoryLimitWarning",
                       strings::get("reader.memory_limit_warning"), ControlIcon::Warning);
    toolbarComposition.settings =
            iconButton(topControls, top, "readingMenuSettings",
                       strings::get("reader.reader_settings"), ControlIcon::Settings);
    controls.lightButton->setCheckable(true);
    controls.typeButton->setCheckable(true);
    controls.layoutButton->setCheckable(true);
    controls.graphButton->setCheckable(true);
    toolbarComposition.annotate->setCheckable(true);
    toolbarComposition.settings->setCheckable(true);
    controls.typeButton->setFixedWidth(metrics::control::typographyButtonWidth);
    toolbarComposition.sync->hide();
    toolbarComposition.clock = menuClock;
    toolbarComposition.session = menuSession;
    toolbarComposition.battery = menuBattery;
    for (auto *button :
         topControls->findChildren<QPushButton *>(QString(), Qt::FindDirectChildrenOnly)) {
        if (button == back)
            continue;
        if (button->objectName() != "readingMenuSettings"
            && button->objectName() != "readingMenuBookmarks"
            && button->objectName() != "readingMenuAnnotate"
            && button->objectName() != "formattingWarning"
            && button->objectName() != "memoryLimitWarning"
            && button->objectName() != "readingMenuSearchOpen"
            && button->objectName() != "readingMenuKosyncManual")
            controls.topActions.append(button);
        if (auto *action = dynamic_cast<kobalt::ui::Button *>(button))
            action->setPaintMode(kobalt::ui::ButtonPaintMode::ToolbarSquare);
        button->setFixedSize(metrics::control::toolbarButtonSize,
                             metrics::control::toolbarButtonSize);
        // Toolbar squares paint their icons; their label size never shows.
        ui::setLook(button, ui::Look().bare());
    }
}

// A hidden widget belongs to the host until a book needs it. Once bound, its
// callbacks and any book content die with the reader.
template <class T, class... Args>
static T *takeControl(T *&prepared, QWidget *reader, Args &&...args)
{
    if (!prepared)
        return new T(reader, std::forward<Args>(args)...);
    auto *widget = std::exchange(prepared, nullptr);
    widget->setParent(reader);
    widget->hide();
    return widget;
}

static std::unique_ptr<AppearancePanel> makeAppearance(AppearanceSheet *menu,
                                                       const AppearanceLayout &layout,
                                                       const AppearancePanelInputs &inputs)
{
    auto panel = std::make_unique<AppearancePanel>(layout, inputs);
    panel->presets = new TextPresetSection(menu);
    menu->setTopSection(panel->presets);
    return panel;
}

static void prepareBookmarkWords(PreparedControls &c, BookmarkList *marks)
{
    if (!c.includeWords)
        return;
    c.words = new WordList(marks, WordList::Scope::Book);
    marks->setWordsView(c.words);
    c.allWords = new WordList(marks, WordList::Scope::Library);
    marks->addCoveringPanel(c.allWords);
    c.wordPage = new WordPage(marks);
    marks->addCoveringPanel(c.wordPage);
}

bool prepareControlsUpfront()
{
    // Keep the mode fixed while a host owns prepared widgets or a book is open.
    static const bool upfront = qgetenv("KOBALT_READER_PANELS") != "idle"
#ifdef KOBALT_CONFIG_DIR
            && !QFile::exists(QStringLiteral(KOBALT_CONFIG_DIR "/idle-reader-panels"))
#endif
            ;
    return upfront;
}

void prepareControls(std::shared_ptr<PreparedControls> &controls, const ReaderHostServices &host,
                     bool automaticRotation, const QJsonObject *themePreferences)
{
    const auto returnLabel =
            host.backButtonLabel.isEmpty() ? strings::get("reader.exit") : host.backButtonLabel;
    const AppearancePanelInputs appearance{ host.phoneLayout, host.pageButtons(),
                                            host.reverseLandscapeButtons(), automaticRotation,
                                            host.systemRotation };
    const auto animations = host.animationSupport();
    const bool refresh = bool(host.screenRefreshSupported);
    if (controls) {
        const auto &old = controls->appearanceInputs;
        if (controls->density != ui::density() || controls->scale != ui::textScale()
            || controls->iconScale != ui::detail::iconScale || controls->font != ui::interfaceFont()
            || controls->includeWords != annotationDatabaseEnabled()
            || controls->returnLabel != returnLabel || controls->animations != animations
            || controls->refreshSupported != refresh || old.phone != appearance.phone
            || old.sideButtons != appearance.sideButtons
            || old.systemRotation != appearance.systemRotation
            || old.reverseLandscapeButtons != appearance.reverseLandscapeButtons
            || old.automaticRotationAvailable != automaticRotation)
            *controls = PreparedControls{};
    }
    if (!controls)
        controls = std::make_shared<PreparedControls>();
    if (!controls->holder) {
        controls->holder = std::make_unique<QWidget>();
        controls->returnLabel = returnLabel;
        controls->appearanceInputs = appearance;
        controls->animations = animations;
        controls->refreshSupported = refresh;
        controls->holder->setObjectName("preparedReaderControls");
        controls->holder->setAttribute(Qt::WA_DontShowOnScreen);
        platform::markReaderRoot(controls->holder.get());
        ui::styleRoot(controls->holder.get());
    }
    auto &c = *controls;
    if (c.toolbar.panel && c.menu && c.scrubber && c.dictionary && c.link && c.search && c.image
        && c.stats && c.choices && c.marks && c.selection && c.settings)
        return;
    DiagnosticOperation timing("reader-controls-prepare");
    auto *parent = c.holder.get();
    parent->setFont(ui::interfaceFont());
    if (!c.toolbar.panel)
        prepareToolbar(c);
    if (!c.scrubber)
        c.scrubber = new ui::PageScrubber(parent);
    if (!c.menu) {
        c.menu = new AppearanceSheet(parent);
        c.headerFooter = new HeaderFooterView(parent);
        if (prepareControlsUpfront()) {
            auto layout = c.menu->controls();
            layout.headerFooter = c.headerFooter->body();
            layout.headerFooterRows = c.headerFooter->rows();
            c.appearance = makeAppearance(c.menu, layout, appearance);
        }
    }
    if (!prepareControlsUpfront())
        return;
    if (!c.dictionary)
        c.dictionary = new DictionaryPanel(parent, host.keyboard);
    if (!c.link)
        c.link = new LinkPanel(parent);
    if (!c.search)
        c.search = new SearchPanel(parent, host.keyboard);
    if (!c.image)
        c.image = new ImageViewer(parent);
    if (!c.stats)
        c.stats = new ChapterGraph(parent, host.phoneLayout);
    if (!c.choices)
        c.choices = new ChoiceScreen(parent);
    if (!c.marks) {
        c.marks = new BookmarkList(parent, host.keyboard);
        prepareBookmarkWords(c, c.marks);
    }
    if (!c.selection)
        c.selection = new ui::ModalOverlay(parent);
    if (!c.settings) {
        SettingsPanelInputs inputs;
        inputs.downloadableDictionaries = host.downloadableDictionaries;
        inputs.animationSupport = animations;
        inputs.screenRefreshSupported = refresh;
        c.settings = new SettingsPanel(parent, inputs);
        c.settings->ensurePage(SettingsPage::Display);
        c.settings->ensurePage(SettingsPage::Zen);
    }
    for (auto *child : parent->findChildren<QWidget *>())
        child->ensurePolished();
    if (themePreferences)
        c.theme(host, *themePreferences);
}

void Reader::buildToolbar()
{
    auto &prepared = *services.preparedControls;
    toolbarComposition = std::exchange(prepared.toolbar, ToolbarComposition{});
    topControls = toolbarComposition.panel;
    topControls->setParent(this);
    menuClock = toolbarComposition.clock;
    menuSession = static_cast<MenuSessionLabel *>(toolbarComposition.session);
    menuBattery = toolbarComposition.battery;
    menuBluetooth = toolbarComposition.bluetooth;
    menuWifi = toolbarComposition.wifi;
    topActions = std::move(prepared.topActions);
    auto *back = static_cast<QPushButton *>(toolbarComposition.exitAction);
    auto *lightButton = prepared.lightButton;
    toolbarButtons = { lightButton, prepared.typeButton, prepared.layoutButton,
                       toolbarComposition.settings, prepared.graphButton };
    updateMenuStatus();
    connect(back, &QPushButton::clicked, this, [this] { close(); });
    connect(lightButton, &QPushButton::clicked, this, [this] { toggleLight(); });
    lightButton->setEnabled(services.lightAvailable());
    lightPopup = new kobalt::LightPanel(*light, this);
    applyEdgeLight();
    lightPopup->darkModeChanged = [this](bool enabled) { applyDarkMode(enabled); };
    lightPopup->changed = [lightButton, this] {
        lightButton->setChecked(lightPopup->isVisible());
        if (navigation && lightPopup->isVisible())
            navigation->stackPanel(lightPopup);
        syncNavigation();
    };
    lightPopup->placement = [this](int h) { return panelBounds(h); };
    lightPopup->availableHeight = [this] {
        return navigation ? navigation->contentBottom(size()) - navigation->toolbarHeight()
                          : height() - 2 * int(metrics::panel::toolbarHeight);
    };
    connect(prepared.typeButton, &QPushButton::clicked, this, [this] { selectPanel(0); });
    connect(prepared.layoutButton, &QPushButton::clicked, this, [this] { selectPanel(1); });
    connect(prepared.graphButton, &QPushButton::clicked, this, [this] { toggleGraph(); });
    connect(toolbarComposition.search, &QPushButton::clicked, this,
            [this] { activateNavigation(kobalt::NavigationDestination::Search); });
    connect(toolbarComposition.sync, &QPushButton::clicked, this,
            [this] { requestManualKosync(); });
    connect(toolbarComposition.bookmarks, &QPushButton::clicked, this, [this] { openBookmarks(); });
    connect(toolbarComposition.annotate, &QPushButton::clicked, this, [this] {
        if (annotationMode)
            leaveAnnotations();
        else
            enterAnnotations();
    });
    connect(toolbarComposition.formattingWarning, &QPushButton::clicked, this,
            [this] { showFormattingWarning(); });
    connect(toolbarComposition.memoryLimitWarning, &QPushButton::clicked, this,
            [this] { showMemoryLimitWarning(); });
    connect(toolbarComposition.settings, &QPushButton::clicked, this, [this] {
        // A panel's close cell sits where this button is. A
        // second tap that lands after the panel closed must
        // not open Settings.
        if (closeGuarded && !closeGuardElapsed())
            return;
        // The button stays enabled while a panel's changes apply, so the
        // visible top bar does not repaint twice. Ignore taps then.
        if (appearanceEdit.applying())
            return;
        if (settingsVisible())
            applySettings();
        else
            openSettings();
    });
    toolbarComposition.bookmarks->setEnabled(bookmarks->available());
    toolbarComposition.annotate->setEnabled(highlights->writable());
    toolbarComposition.formattingWarning->setVisible(session->formattingWarning());
    toolbarComposition.memoryLimitWarning->setVisible(
            session->wholeBookMemoryLimited() && (!book || !book->memoryLimitWarningDismissed())
            && renderingMode::effective(renderingMode::fromPreferences(preferences))
                    != renderingMode::Mode::Fast);
}

void Reader::buildBottomControls()
{
    bottomControls = new kobalt::ui::Panel(this, Qt::TopEdge);
    bottomControls->setObjectName("readingMenuControlsBottom");
    auto *bottom = new QVBoxLayout(bottomControls);
    bottom->setContentsMargins(metrics::panel::footerMargins);
    bottom->setSpacing(metrics::panel::footerGap);
    bottom->addWidget(linkReturn, 0, Qt::AlignLeft);
    pageScrubber = takeControl(services.preparedControls->scrubber, this);
    pageScrubber->setPreviewDismissible(false);
    bookSlider = pageScrubber->slider();
    pageScrubber->linksRequested = [this] { showRevealedLinks(); };
    pageScrubber->returnRequested = [this] { linkReturn->click(); };
    pageScrubber->stayRequested = [this] {
        if (navigation && navigation->stayRequested) {
            navigation->stayRequested();
        }
    };
    pageScrubber->imageRequested = [this] {
        const auto target = pageSingleImage(page->image);
        if (!target.isEmpty() && page->imageHeld)
            page->imageHeld(target.center());
    };
    pageScrubber->imageDismissed = [this] {
        imageSuggestionDismissed = true;
        syncNavigation();
    };
    pageScrubber->previewRequested = [this](int target, QSize bounds) {
        if (closing || lifecycleHidden || services.suspended())
            return;
        if (session->state().contains("book_fraction")) {
            const int current =
                    int(session->page() > 0 || session->state().value("continues_before").toBool());
            pageScrubber->setCurrentPageBookmarked(page->bookmarked);
            QPointer<kobalt::ui::PageScrubber> scrubber(pageScrubber);
            const auto finished = [scrubber, target](QImage image) {
                if (scrubber)
                    scrubber->setPreview(target, std::move(image));
            };
            if (target == current)
                session->previewPage(session->page(), bounds, finished);
            else {
                QStringList marked;
                if (features::enabled(preferences, features::Bookmarks))
                    for (const auto &bookmark : bookmarks->bookmarks())
                        marked.append(bookmark.position);
                session->previewAdjacentPage(target - current, bounds, marked,
                                             [scrubber, target](QImage image, bool bookmarked) {
                                                 if (scrubber)
                                                     scrubber->setPreview(target, std::move(image),
                                                                          bookmarked);
                                             });
            }
            return;
        }
        QPointer<kobalt::ui::PageScrubber> scrubber(pageScrubber);
        session->previewPage(target, bounds, [scrubber, target](QImage image) {
            if (scrubber)
                scrubber->setPreview(target, std::move(image));
        });
    };
    pageScrubber->printedLabel = [this](int page) {
        return publisherPagesEnabled() ? session->navigationPrintedPage(page, false) : QString();
    };
    pageScrubber->cancelled = [this] {
        session->cancelPagePreview();
        seekOpen = false;
    };
    pageScrubber->chapterRequested = [this](int chapter) {
        if (session->busy() || closing || lifecycleHidden || services.suspended())
            return;
        const auto chapters = session->chapters();
        if (chapter < 0 || chapter >= chapters.size())
            return;
        const auto origin = currentVisit();
        session->cancelPagePreview();
        pageScrubber->beginNavigation();
        if (session->goToChapter(chapter))
            pendingPassage = origin;
        else
            pageScrubber->showCurrentPage();
    };
    pageScrubber->pageRequested = [this](int direction) {
        if (session->busy() || closing || lifecycleHidden || services.suspended())
            return;
        session->cancelPagePreview();
        pageScrubber->beginNavigation();
        if (!session->turn(direction))
            pageScrubber->showCurrentPage();
    };
    pageScrubber->accepted = [this](int target) {
        if (session->busy() || closing || lifecycleHidden || services.suspended())
            return;
        if (session->state().contains("book_fraction") || target == session->page()) {
            dismissControls();
            return;
        }
        const auto origin = currentVisit();
        if (!session->go(target))
            return;
        pendingPassage = origin;
        flashAfterPagePreview = true;
        dismissControls();
    };
    auto *footer = new QHBoxLayout;
    bottom->addLayout(footer);
    auto *chapters = new kobalt::ui::ElidingButton(strings::get("reader.contents"), bottomControls);
    chapters->setObjectName("readingMenuChapters");
    footer->addWidget(chapters, 1);
    connect(chapters, &QPushButton::clicked, this, [this] { showChapters(); });
    chapterButton = chapters;
    chapterButton->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ui::setLook(chapters, ui::Look().leftAligned().strong());
    buttonIcon(chapters, ControlIcon::Chapters);
    chapters->setIconSize(
            QSize(metrics::control::chapterIconSize, metrics::control::chapterIconSize));
}

kobalt::reader::AppearanceLayout Reader::buildMenu()
{
    menu = takeControl(services.preparedControls->menu, this);
    panels = menu->pages;
    previewLabel = menu->message;
    headerFooterView = takeControl(services.preparedControls->headerFooter, this);
    auto layout = menu->controls();
    layout.headerFooter = headerFooterView->body();
    layout.headerFooterRows = headerFooterView->rows();
    return layout;
}

QWidget *Reader::buildChapterGraph()
{
    chapterGraph.adopt(takeControl(services.preparedControls->stats, this, services.phoneLayout));
    chapterGraph->changed = [this] { saveSoon(); };
    chapterGraph->wordScopeRequested = [this] { openStatsWordScope(); };
    chapterGraph->denseChanged = [this](bool dense) { setDenseGraph(dense); };
    chapterGraph->setDense(preferences.value("dense_stats_chart").toBool(false));
    chapterGraph->setActivity(activityCaption);
    if (navigation) {
        chapterGraph->setTopPadding(navigation->statsTopPadding());
        chapterGraph->setEdges(navigation->panelEdge());
    }
    return chapterGraph.built();
}

QWidget *Reader::buildChoices()
{
    choices.adopt(takeControl(services.preparedControls->choices, this));
    choices->setFontAppearance(choicesFontAppearance);
    choices->changed = [this] {
        if (choosingTypography && choices.shown())
            syncNavigation();
        saveSoon();
    };
    choices->back = [this] {
        choices.hideIfBuilt();
        if (choosingTypography) {
            menu->show();
            if (navigation)
                navigation->stackPanel(menu);
            else
                menu->raise();
        } else {
            guardCloseTap();
            showControls();
        }
        refresh();
    };
    return choices.built();
}

void Reader::buildPinnedBookmarks()
{
    pinnedBookmarks = new BookmarkTray(this);
    pinnedBookmarks->setObjectName("pinnedBookmarks");
    ui::setLook(pinnedBookmarks, ui::Look().transparent());
    pinnedBookmarks->hide();
    for (int i = 0; i < BookmarkStore::maxPins; ++i) {
        auto *button = new ui::CellButton(ui::ControlIcon::Star, pinnedBookmarks,
                                          qRound(1.2 * int(metrics::chrome::cellIcon)));
        button->setCircular(true);
        button->setObjectName(QString("pinnedBookmark%1").arg(i));
        pinnedButtons.append(button);
        connect(button, &QPushButton::clicked, this, [this, button] {
            if (button->isEnabled())
                goToPassage(button->property("bookmark_position").toString(), true);
        });
    }
    // The saved words notice stacks above Bookmarks, as it did when Bookmarks
    // was built with the window.
    if (savedWords) {
        wordNotice = new ui::ButtonFeedback(this);
        wordNotice->setObjectName("wordNotice");
    }
}

QWidget *Reader::buildBookmarkList()
{
    auto &marks = services.preparedControls->marks;
    if (marks)
        marks->parentWidget()->removeEventFilter(marks);
    bookmarkList.adopt(takeControl(marks, this, services.keyboard));
    installEventFilter(bookmarkList.built());
    if (!prepareControlsUpfront())
        prepareBookmarkWords(*services.preparedControls, bookmarkList.built());
    bookmarkList->setCustomPins(session->customPins());
    bookmarkList->setCustomPinDirectory(book->paths().customPins());
    bookmarkList->pinRequested = [this](const QString &position, const QString &name,
                                        const QString &icon) {
        return bookmarks->setPin(position, name, icon);
    };
    bookmarkList->actionsRequested = [this] { openMarksActions(); };
    bookmarkList->annotationDetails = [this](const QStringList &ids, QVector<BookmarkRow> *rows) {
        QVector<HighlightExcerpt> excerpts;
        if (!highlights->excerpts(ids, &excerpts))
            return false;
        rows->clear();
        rows->reserve(excerpts.size());
        const auto locations = annotationRows();
        for (const auto &excerpt : excerpts) {
            auto chapter = excerpt.chapter;
            if (chapter.isEmpty()) {
                for (const auto &row : locations) {
                    if (row.position != excerpt.id)
                        continue;
                    for (const auto &link : session->chapters())
                        if (link.page >= 0 && row.page >= link.page)
                            chapter = link.title;
                    break;
                }
            }
            rows->append({ excerpt.id, chapter, excerpt.text, {}, -1, false });
            rows->last().note = excerpt.note;
        }
        return true;
    };
    bookmarkList->loadingCancelled = [session = QPointer<HighlightSession>(highlights.get())] {
        if (session)
            session->cancelLookup();
    };
    bookmarkList->setSortOrder(preferences.value("marks_sort").toString("position"));
    bookmarkList->sortRequested = [this](const QString &order) { saveMarksSort(order); };
    bookmarkList->selected = [this](const QString &position) {
        if (bookmarkList->annotationsShown()) {
            for (const auto &item : highlights->highlights()) {
                if (item.id == position) {
                    goToPassage(item.start);
                    break;
                }
            }
        } else {
            goToPassage(position);
        }
    };
    bookmarkList->tabRequested = [this](bool annotations) {
        if (!features::enabled(preferences,
                               annotations ? features::Annotations : features::Bookmarks))
            return;
        annotationPopover.hideIfBuilt();
        if (annotations) {
            const bool ready = highlights->resolved() || highlights->sync();
            bookmarkList->showAnnotations(ready ? annotationRows() : QVector<BookmarkRow>(),
                                          !ready);
        } else {
            bookmarkList->showBookmarks(bookmarkRows());
        }
    };
    bookmarkList->back = [this] {
        annotationPopover.hideIfBuilt();
        bookmarkList.hideIfBuilt();
        guardCloseTap();
        showControls();
        refresh();
    };
    bookmarkList->removeRequested = [this](const QString &position) {
        if (bookmarkList->annotationsShown()) {
            removeAnnotation(position);
        } else {
            askRemoveBookmark(position);
        }
    };
    buildWords();
    syncLocationUnits();
    return bookmarkList.built();
}

void Reader::buildAppearance(const kobalt::reader::AppearanceLayout &layout)
{
    auto *typeRows = layout.typeRows, *pageRows = layout.pageRows;
    auto controls = std::move(services.preparedControls->appearance);
    if (!controls)
        controls = makeAppearance(menu, layout, services.preparedControls->appearanceInputs);
    const auto &appearance = *controls;
    fontButton = appearance.fontButton;
    sizeSlider = appearance.sizeSlider;
    opticalSizeSlider = appearance.opticalSizeSlider;
    weightSlider = appearance.weightSlider;
    variableWeightSlider = appearance.variableWeightSlider;
    // Bionic reading sets its own weight and disables these.
    for (auto *slider : { weightSlider, variableWeightSlider }) {
        weightControls.append(slider);
        weightControls += slider->stepButtons();
    }
    spacingSlider = appearance.spacingSlider;
    marginSlider = appearance.marginSlider;
    verticalMarginSlider = appearance.verticalMarginSlider;
    textPresetSection = appearance.presets;
    buildTextPresets();
    appearancePreview = new kobalt::reader::AppearancePreview(this);
    appearancePreview->followPanel(menu, [this] { syncAppearancePreview(); });
    connect(panels, &QStackedWidget::currentChanged, this, [this] { syncAppearancePreview(); });
    const auto previewMargins = [this](kobalt::ui::SettingSlider *slider,
                                       kobalt::reader::AppearancePreview::Axis axis) {
        // The guides appear with the next page. A drag or a press draws once, when it is ready.
        slider->adjusting = [this, axis] { appearancePreviewAxis = axis; };
        connect(slider, &QSlider::valueChanged, this, [this] { syncAppearancePreview(); });
    };
    previewMargins(marginSlider, kobalt::reader::AppearancePreview::Axis::Horizontal);
    previewMargins(verticalMarginSlider, kobalt::reader::AppearancePreview::Axis::Vertical);
    alignmentButtons = appearance.alignmentButtons;
    hyphenButtons = appearance.hyphenButtons;
    rotationButtons = appearance.rotationButtons;
    autoRotateOption = appearance.autoRotateOption;
    lockRotationOption = appearance.lockRotationOption;
    connect(fontButton, &QPushButton::clicked, this, [this] {
        if (choices.shown() && choosingTypography) {
            choices.hideIfBuilt();
            refresh();
            return;
        }
        showFontPicker();
    });
    sizeSlider->committed = [this](int value) {
        const int pixels = kobalt::halfPointPixels(value);
        const auto *settings = appearanceEdit.edited() && appearanceEdit.ready()
                ? appearanceEdit.preview()
                : session;
        if (appearanceEdit.queued() || pixels != settings->fontSize())
            mutateAppearance(
                    [pixels](ReaderSession &preview) { preview.style(pixels, preview.spacing()); });
    };
    connect(sizeSlider, &QSlider::valueChanged, this, [this](int value) {
        sizeSlider->valueLabel()->setText(
                strings::get("reader.text_size_value")
                        .arg(QString::number(value / 2.0, 'f', value % 2)));
    });
    opticalSizeSlider->committed = [this](int value) {
        const auto *settings = appearanceEdit.edited() && appearanceEdit.ready()
                ? appearanceEdit.preview()
                : session;
        if (appearanceEdit.queued() || value != settings->opticalSize())
            mutateAppearance([value](ReaderSession &preview) { preview.setOpticalSize(value); });
    };
    connect(opticalSizeSlider, &QSlider::valueChanged, this, [this](int value) {
        opticalSizeSlider->valueLabel()->setText(
                strings::get("reader.text_size_value").arg(QString::number(value)));
    });
    weightSlider->committed = [this](int value) {
        const auto *settings = appearanceEdit.edited() && appearanceEdit.ready()
                ? appearanceEdit.preview()
                : session;
        if (appearanceEdit.queued() || value != settings->thickness())
            mutateAppearance([value](ReaderSession &preview) { preview.setThickness(value); });
    };
    variableWeightSlider->committed = [this](int value) {
        const auto *settings = appearanceEdit.edited() && appearanceEdit.ready()
                ? appearanceEdit.preview()
                : session;
        if (appearanceEdit.queued() || value != settings->weight())
            mutateAppearance([value](ReaderSession &preview) { preview.setWeight(value); });
    };
    connect(variableWeightSlider, &QSlider::valueChanged, this, [this](int value) {
        variableWeightSlider->valueLabel()->setText(QString::number(value));
    });
    spacingSlider->committed = [this](int value) {
        const auto *settings = appearanceEdit.edited() && appearanceEdit.ready()
                ? appearanceEdit.preview()
                : session;
        if (appearanceEdit.queued() || value != settings->spacing())
            mutateAppearance(
                    [value](ReaderSession &preview) { preview.style(preview.fontSize(), value); });
    };
    marginSlider->committed = [this](int value) {
        const int pixels = kobalt::readingPixels(value);
        const auto *settings = appearanceEdit.edited() && appearanceEdit.ready()
                ? appearanceEdit.preview()
                : session;
        if (appearanceEdit.queued() || pixels != settings->margin())
            mutateAppearance([pixels](ReaderSession &preview) {
                preview.style(preview.fontSize(), preview.spacing(), preview.fontFace(), pixels);
            });
    };
    verticalMarginSlider->committed = [this](int value) {
        const int pixels = kobalt::readingPixels(value);
        const auto *settings = appearanceEdit.edited() && appearanceEdit.ready()
                ? appearanceEdit.preview()
                : session;
        if (appearanceEdit.queued() || pixels != settings->topMargin()
            || pixels != settings->bottomMargin())
            mutateAppearance(
                    [pixels](ReaderSession &preview) { preview.setVerticalMargins(pixels); });
    };
    for (auto *button : alignmentButtons) {
        const QString value = button->property("alignment").toString();
        connect(button, &QPushButton::clicked, this, [this, value] {
            const auto *settings = appearanceEdit.edited() && appearanceEdit.ready()
                    ? appearanceEdit.preview()
                    : session;
            if (appearanceEdit.queued() || value != settings->alignment())
                mutateAppearance([value](ReaderSession &preview) {
                    preview.style(preview.fontSize(), preview.spacing(), preview.fontFace(),
                                  preview.margin(), value);
                });
        });
    }
    for (auto *button : hyphenButtons) {
        const QString value = button->property("hyphenation").toString();
        connect(button, &QPushButton::clicked, this, [this, value] {
            const auto *settings = appearanceEdit.edited() && appearanceEdit.ready()
                    ? appearanceEdit.preview()
                    : session;
            if (appearanceEdit.queued() || value != settings->hyphenation())
                mutateAppearance(
                        [value](ReaderSession &preview) { preview.setHyphenation(value); });
        });
    }
    for (auto *button : rotationButtons) {
        const int value = button->property("orientation").toInt();
        connect(button, &QPushButton::clicked, this, [this, value] {
            if (rotationControlsBlocked()) {
                syncReadingControls();
                return;
            }
            kobalt::diagnostic("reader-orientation-request",
                               { { "target_orientation", value },
                                 { "current_orientation", int(orientation->manual()) },
                                 { "width", width() },
                                 { "height", height() },
                                 { "main_busy", session->busy() },
                                 { "preview_busy",
                                   appearanceEdit.preview() && appearanceEdit.preview()->busy() },
                                 { "updates_enabled", updatesEnabled() },
                                 { "resize_pending", resizePending } },
                               false);
            auto settings = orientation->settings();
            settings["orientation"] = value;
            settings["auto_rotate"] = false;
            orientation->configure(settings);
            kobalt::diagnostic("reader-orientation-dispatched",
                               { { "target_orientation", value },
                                 { "width", width() },
                                 { "height", height() },
                                 { "main_busy", session->busy() },
                                 { "preview_busy",
                                   appearanceEdit.preview() && appearanceEdit.preview()->busy() },
                                 { "updates_enabled", updatesEnabled() },
                                 { "resize_pending", resizePending } },
                               false);
            refresh();
        });
    }
    if (autoRotateOption)
        connect(autoRotateOption, &QPushButton::clicked, this, [this] {
            if (rotationControlsBlocked()) {
                syncReadingControls();
                return;
            }
            appearanceEdit.setError(
                    this->orientation->setAutomatic(true)
                            ? QString()
                            : strings::get("reader.the_orientation_sensor_is_unavailable"));
            refresh();
        });
    if (lockRotationOption)
        connect(lockRotationOption, &QPushButton::clicked, this, [this] {
            if (!rotationControlsBlocked()) {
                orientation->toggleLock();
                appearanceEdit.clearError();
            }
            refresh();
        });
    headerFooterRow = appearance.headerFooterRow;
    slotMap = appearance.slotMap;
    slotHint = appearance.slotHint;
    presetCards = appearance.presetCards;
    headerSizeControl = appearance.headerSizeControl;
    footerSizeControl = appearance.footerSizeControl;
    paddingControl = appearance.paddingControl;
    progressBarButtons = appearance.progressBarButtons;
    progressTicksButton = appearance.progressTicksButton;
    connect(headerFooterRow, &QPushButton::clicked, this, [this] { openHeaderFooterView(); });
    // Close returns to the Layout panel, which stayed open beneath the view.
    connect(headerFooterView->fontButton, &QPushButton::clicked, this,
            [this] { openSettingsFont("header_footer_font_face"); });
    headerFooterView->closed = [this] { closeChromeViews(); };
    for (auto *card : presetCards) {
        const auto preset = card->preset();
        connect(card, &QPushButton::clicked, this, [this, preset] {
            if (session->temporaryTypography()) {
                syncChromeControls();
                return;
            }
            if (preset != chromePreset) {
                // Custom starts from the preset in force until it has a layout of its own.
                const auto custom = customChrome();
                saveChrome(preset,
                           preset == kobalt::headerfooter::Preset::Custom ? &custom : nullptr);
            }
        });
    }
    // A slot starts an edit, so a preset in force may replace Custom first.
    slotMap->chosen = [this](int slot) {
        confirmCustomReplace(
                [this, slot] {
                    if (chromePreset != kobalt::headerfooter::Preset::Custom) {
                        const auto start = page->chrome;
                        if (!session->temporaryTypography())
                            saveChrome(kobalt::headerfooter::Preset::Custom, &start,
                                       [this, slot] { openFieldChooser(slot); });
                    } else {
                        openFieldChooser(slot);
                    }
                },
                [] {});
    };
    // An edit starts from the layout in force, so a preset can be adjusted.
    // The result is the shared Custom layout, and the book switches to Custom.
    const auto editCustom =
            [this](const std::function<void(kobalt::headerfooter::Layout &)> &edit) {
                // The pressed segment already looks chosen; Cancel puts it back.
                confirmCustomReplace(
                        [this, edit] {
                            auto custom = page->chrome;
                            edit(custom);
                            if (session->temporaryTypography())
                                syncChromeControls();
                            else
                                saveChrome(kobalt::headerfooter::Preset::Custom, &custom);
                        },
                        [this] { syncChromeControls(); });
            };
    paddingControl->slider->committed = [this](int padding) {
        auto text = page->chrome;
        text.stripPadding = padding;
        applyStripText(text);
    };
    for (auto *control : { headerSizeControl, footerSizeControl }) {
        const bool footer = control == footerSizeControl;
        control->slider->committed = [this, footer](int value) {
            auto text = page->chrome;
            (footer ? text.footerEnabled : text.headerEnabled) =
                    value != kobalt::headerfooter::offSize;
            if (value != kobalt::headerfooter::offSize)
                (footer ? text.footerSize : text.headerSize) = value;
            applyStripText(text);
        };
    }

    for (auto *button : progressBarButtons) {
        using kobalt::headerfooter::BarEdge;
        const auto edge = BarEdge(button->property("bar_edge").toInt());
        connect(button, &QPushButton::clicked, this, [editCustom, edge] {
            editCustom([edge](kobalt::headerfooter::Layout &custom) {
                custom.progressBar = edge != BarEdge::None;
                // Off keeps the edge, so turning the bar on again restores it.
                if (edge != BarEdge::None)
                    custom.progressBarTop = edge == BarEdge::Top;
            });
        });
    }
    if (progressTicksButton)
        connect(progressTicksButton, &QPushButton::clicked, this, [editCustom](bool checked) {
            editCustom([checked](kobalt::headerfooter::Layout &custom) {
                custom.progressTicks = checked;
            });
        });
    fieldChooserEdit = editCustom;
    // The views belong to the Layout panel and leave with it. The Text tab
    // replaces it with the Text page, which also closes them.
    menu->installEventFilter(this);
    connect(panels, &QStackedWidget::currentChanged, this, [this](int index) {
        if (index == int(kobalt::reader::AppearancePage::Typography))
            closeChromeViews();
    });
    syncChromeControls();
    // Every appearance page uses the same row gap.
    for (auto *rows : { typeRows, pageRows, layout.headerFooterRows }) {
        rows->setSpacing(metrics::control::rowGap);
        rows->addStretch();
    }
}

kobalt::reader::FieldChooser *Reader::ensureFieldChooser()
{
    if (fieldChooser)
        return fieldChooser;
    fieldChooser = new kobalt::reader::FieldChooser(this);
    fieldChooser->hide();
    const auto editCustom = fieldChooserEdit;
    fieldChooser->selected = [this, editCustom](kobalt::headerfooter::Field field) {
        const int slot = fieldChooser->slot();
        editCustom([slot, field](kobalt::headerfooter::Layout &custom) {
            custom.slotFields[slot] = field;
        });
        // A choice ends the list, as choosing a chapter does.
        closeFieldChooser();
    };
    fieldChooser->optionsChanged = [this, editCustom](kobalt::headerfooter::SlotOptions options) {
        const int slot = fieldChooser->slot();
        editCustom([slot, options](kobalt::headerfooter::Layout &custom) {
            custom.setSlotOptions(slot, options);
        });
    };
    fieldChooser->done = [this] { closeFieldChooser(); };
    // The reader's text, as the widgets built with the window have it.
    textRefresh(fieldChooser);
    for (auto *child : fieldChooser->findChildren<QWidget *>())
        textRefresh(child);
    return fieldChooser;
}

void Reader::preparePanels()
{
    // Long enough that a reader who just turned a page is reading it.
    static constexpr qint64 quietMilliseconds = 2000;
    if (panelsPrepared || panelsWaiting || closing || exitPending || lifecycleHidden
        || services.suspended())
        return;
    // The quiet time starts when the first page paints; see showEvent().
    // Until then the reader waits.
    const qint64 quiet = pagePainted && inputQuiet.isValid() ? inputQuiet.elapsed() : 0;
    // One panel per turn of the event loop. A tap that arrives meanwhile
    // waits for the build of that turn at most, and starts the quiet time
    // again before the next build.
    if (quiet < quietMilliseconds || session->busy() || builtPanelNow) {
        // One timer at a time, and only while a book is being read: a hidden
        // reader builds the panels when they first open.
        panelsWaiting = true;
        const qint64 wait = quiet < quietMilliseconds ? quietMilliseconds - quiet
                : builtPanelNow && !session->busy()   ? 0
                                                      : quietMilliseconds;
        builtPanelNow = false;
        qt::later(int(wait), this, [this] {
            panelsWaiting = false;
            preparePanels();
        });
        return;
    }
    {
        DiagnosticOperation prepare("reader-panels-prepare");
        panelsPrepared = !prepareNextPiece();
    }
    builtPanelNow = true;
    preparePanels();
}

bool Reader::prepareNextPiece()
{
    // The panels a reader is likely to need first come first: a held word
    // opens the dictionary or the selection menu, then the menu's Contents
    // and Bookmarks, Text and Layout, Search, Stats, a link, an image and
    // Settings. The small panels come before Text and Layout, which take
    // longer to build.
    if (!dictionaryPanel.built())
        dictionaryPanel.get();
    else if (!annotationPopover.built())
        annotationPopover.get();
    else if (!choices.built())
        choices.get();
    else if (!bookmarkList.built())
        bookmarkList.get();
    else if (!appearanceBuilt)
        ensureAppearance();
    else if (!searchPanel.built())
        searchPanel.get();
    else if (!chapterGraph.built())
        chapterGraph.get();
    else if (!linkPanel.built())
        linkPanel.get();
    else if (!imageViewer.built())
        imageViewer.get();
    else if (!general)
        ensureSettings();
    // Both layouts that Zen Mode switches between, so a switch only shows
    // the other one.
    else if (!general->pageIsBuilt(SettingsPage::Display))
        general->ensurePage(SettingsPage::Display);
    else if (!general->pageIsBuilt(SettingsPage::Zen))
        general->ensurePage(SettingsPage::Zen);
    else
        return false;
    return true;
}

int Reader::builtPieces() const
{
    int built = 0;
    for (const QWidget *piece : std::initializer_list<const QWidget *>{
                 dictionaryPanel.built(), linkPanel.built(), searchPanel.built(),
                 imageViewer.built(), chapterGraph.built(), choices.built(), bookmarkList.built(),
                 annotationPopover.built() })
        built += piece != nullptr;
    return built;
}

void Reader::preparePanelsNow()
{
    dictionaryPanel.get();
    linkPanel.get();
    searchPanel.get();
    imageViewer.get();
    chapterGraph.get();
    choices.get();
    bookmarkList.get();
    annotationPopover.get();
}

void Reader::buildPiece(const char *operation, const std::function<QWidget *()> &build)
{
    DiagnosticOperation timing(operation);
    // As ensureAppearance() does: dark controls take their colors as they are
    // built, light ones need the full palette pass.
    const auto dark = property("reader_dark");
    const bool builtInDarkTheme = themeReady && dark.toBool();
    if (!builtInDarkTheme)
        setProperty("reader_dark", QVariant());
    // The reading card's pointer is a sibling. Only new direct children
    // and their descendants need the reader's palette.
    const auto previous = findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
    auto *piece = build();
    if (!builtInDarkTheme)
        setProperty("reader_dark", dark);
    piece->hide();
    for (auto *root : findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if (!previous.contains(root))
            prepareNewWidgets(root);
    stackPiece(piece);
    placePieces(piece);
}

void Reader::stackPiece(QWidget *piece)
{
    // The order in which the window once built these widgets. A panel goes
    // under the first widget after it that exists now. Widgets built later,
    // such as Settings and the dialogs, stay above it.
    const QWidget *const order[] = { dictionaryPanel.built(),
                                     linkPanel.built(),
                                     searchPanel.built(),
                                     imageViewer.built(),
                                     topControls,
                                     chapterGraph.built(),
                                     navigation ? navigation->bottomBar() : nullptr,
                                     choices.built(),
                                     pinnedBookmarks,
                                     bookmarkList.built(),
                                     wordNotice,
                                     busyNotice,
                                     annotationPopover.built() };
    bool after = false;
    for (const auto *widget : order) {
        if (widget == piece) {
            after = true;
        } else if (after && widget && widget->parentWidget() == this) {
            // Restacking repaints the window where the panel lies, even
            // while the panel is hidden. With no size it lies nowhere.
            const auto geometry = piece->geometry();
            piece->setGeometry(QRect());
            piece->stackUnder(const_cast<QWidget *>(widget));
            piece->setGeometry(geometry);
            return;
        }
    }
}

void Reader::ensureAppearance()
{
    if (appearanceBuilt)
        return;
    appearanceBuilt = true;
    QSet<QWidget *> before;
    for (auto *widget : findChildren<QWidget *>())
        before.insert(widget);
    const auto dark = property("reader_dark");
    // In dark mode the controls can take their final colors as they are built.
    // Light mode needs the full palette pass for selection and disabled text.
    const bool builtInDarkTheme = themeReady && dark.toBool();
    if (!builtInDarkTheme)
        setProperty("reader_dark", QVariant());
    buildAppearance(appearanceLayout);
    if (!builtInDarkTheme)
        setProperty("reader_dark", dark);
    // As for Settings: polishing applies the style sheets, which replace the
    // gray roles, and the theme restores them, as for the window's widgets.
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
}

void Reader::ensureSettings()
{
    if (general)
        return;
    buildSettings(this);
    general->hide();
    prepareNewWidgets(general);
}

void Reader::prepareNewWidgets(QWidget *root)
{
    const auto prepare = [this](QWidget *widget) {
        widget->ensurePolished();
        if (themeReady)
            themeWidget(widget, themePalette);
        else
            textRefresh(widget);
    };
    prepare(root);
    for (auto *widget : root->findChildren<QWidget *>())
        prepare(widget);
}

UpdateChannel Reader::savedUpdateChannel() const
{
    return updateChannelFromPreferences(preferences);
}

void Reader::checkForAutomaticUpdate()
{
    if (!services.checkForUpdate || !preferences.value("automatic_update_checks").toBool()
        || !(services.updateWifiConnected ? services.updateWifiConnected() : wifiConnected))
        return;
    const auto today = localDateTime().date().toString(Qt::ISODate);
    const QString key = QStringLiteral("last_automatic_update_check");
    if (preferences.value(key).toString() == today)
        return;
    persistAppliedSetting(qt::object({ { key, preferences.value(key) } }),
                          qt::object({ { key, today } }));
    const auto channel = savedUpdateChannel();
    services.checkForUpdate(channel, UpdateCheckMode::Automatic,
                            [guard = QPointer<Reader>(this),
                             channel](QString version, std::function<void()> install) {
                                if (guard && install && guard->savedUpdateChannel() == channel
                                    && guard->preferences.value("automatic_update_checks").toBool())
                                    guard->showUpdateOffer(version, std::move(install));
                            });
}

void Reader::buildSettings(QWidget *parent)
{
    kobalt::reader::SettingsPanelInputs settingsInputs;
    settingsInputs.window = this;
    settingsInputs.checkForUpdate = services.checkForUpdate;
    settingsInputs.updateChannel = updatePreferencesFor(
            [this] { return preferences; },
            [this](QString key, QJsonValue value) {
                persistAppliedSetting(qt::object({ { key, preferences.value(key) } }),
                                      qt::object({ { key, value } }));
            });
    settingsInputs.keyboard = services.keyboard;
    settingsInputs.downloadableDictionaries = services.downloadableDictionaries;
    settingsInputs.animationSupport = services.animationSupport();
    settingsInputs.screenRefreshSupported = bool(services.screenRefreshSupported);
    settingsInputs.strongPageTurnRefreshSupported = bool(services.strongPageTurnRefreshSupported);
    settingsInputs.lightSupported = services.lightAvailable();
    settingsInputs.screenBrightness = light->hasSystemBrightness();
    settingsInputs.showNativeReaderOptions = services.showNativeReaderOptions;
    settingsInputs.warmthSupported = warmthSupported;
    settingsInputs.sleepScreenSupported = presentation->supportsSleepScreen();
    settingsInputs.automaticBookOpeningSupported =
            services.automaticBookOpening && services.setAutomaticBookOpening;
    settingsInputs.standaloneModeSupported = services.standaloneMode && services.setStandaloneMode;
    settingsInputs.standaloneModeActive = services.standaloneModeActive;
    settingsInputs.wifiPowerSaverSupported = bool(services.turnOffWifi);
    settingsInputs.colorDisplay = hasColorDisplay();
    settingsInputs.colorSchemes = hasColorSchemes();
    settingsInputs.brand = services.brand;
    settingsInputs.readerStandbySupported = services.readerStandbySupported;
    settingsInputs.debugProgressAvailable = bool(services.development.simulateProgress);
    settingsInputs.radioSimulation = services.development.simulatedRadios
            && services.development.simulateRadios && services.development.slowRadioChanges
            && services.development.setSlowRadioChanges;
    auto *settings = takeControl(services.preparedControls->settings, parent, settingsInputs);
    general = settings;
    connectKosyncSchedule(*settings);
    settingsPages = settings->settingsPages;
    settingsError = settings->settingsError;
    settings->refitRequested = [this] {
        fitSettings();
        refresh();
    };
    connect(settings->closeButton, &QPushButton::clicked, this, [this] {
        if (appearanceEdit.applying())
            return;
        guardCloseTap();
        appearanceEdit.request(AppearanceDestination::Reading);
        applySettings();
    });
    settings->showDictionaries(services.downloadableDictionaries
                               && !(services.devicePreview && services.devicePreview()));
    settings->showPowerManagement(wifiPowerSaverVisible());
    settings->stylingRequested = [this](SettingsPanel::AdvancedText feature) {
        renderStylingSamples(int(feature));
    };
    settings->stylingHidden = [this] { cancelStylingSamples(); };
    // Every Settings sheet gets the reader's text refresh and stays above
    // the panels; see popups(). The application event filter already sees
    // its input.
    settings->sheetShown = [this](ui::ModalOverlay *sheet) {
        settingsSheet = sheet;
        for (auto *widget : sheet->findChildren<QWidget *>())
            textRefresh(widget);
        textRefresh(sheet);
        raisePopups();
    };
    auto &radios = radioConnections();
    radios.attach(settings->connectionsButton);
    radios.sheetShown = settings->sheetShown;
    connect(settings->connectionsButton, &QPushButton::clicked, this,
            [this] { radioConnections().open(this); });
    settings->hidden = [this] { radioConnections().dismiss(); };
    // A dialog that the panel makes later gets the reader's text, as the
    // widgets built with the window did.
    settings->widgetCreated = [this](QWidget *widget) { prepareNewWidgets(widget); };
    connect(settingsPages, &QStackedWidget::currentChanged, this, [this](int) {
        if (openingSettings)
            return;
        fitSettings();
        refresh();
    });
    settings->tabOpened = [this](SettingsPage section) {
        if (section != SettingsPage::Kosync || !kosyncPage || book->nativeSyncPolicy().enabled
            || !syncCoordinator->connected())
            return;
        kosyncClient->detectSavedServer([this, page = QPointer<KosyncPage>(kosyncPage),
                                         server = kosyncClient->server()](const QString &system) {
            if (!page || page->server() != server)
                return;
            page->setServerSystem(system);
            if (settingsVisible() && settingsPages->currentIndex() == int(SettingsPage::Kosync)
                && !lifecycleHidden && !closing && !exportRunning) {
                fitSettings();
                refresh();
            }
        });
    };
    settings->bindReader(settingsInputs, [this](SettingsPage section) {
        connectSettingsPage(section);
        showSettingsPage(section);
    });
}

void Reader::connectSettingsPage(SettingsPage section)
{
    auto *settings = general;
    for (std::size_t index = 0; index < preferenceCheckCount; ++index)
        if (auto *widget = settings->preferenceChecks[index];
            widget && !preferenceCheckBindings[index].check.widget)
            preferenceCheckBindings[index].check.bind(widget);
    switch (section) {
    case SettingsPage::Display: {
        connect(settings->textSizeButton, &QPushButton::clicked, this,
                [this] { openTextSizeDialog(false); });
        darkOption.bind(settings->darkOption);
        animationOption.bind(settings->animationOption);
        zenModeOption.bind(settings->zenModeOption);
        bionicOption.bind(settings->bionicOption);
        refreshButton = settings->refreshButton;
        // A mode shows its new state in a frame of its own, then the mode
        // applies: Dark Mode inverts the screen, Bold Mode lays out the book
        // behind Settings. Only the shown shape of a mode can be tapped.
        for (auto *shape : settings->modes->shapes(settings->darkOption))
            connect(shape, &QCheckBox::clicked, this, [this](bool enabled) {
                ui::repaintThen(this, { darkOption.widget },
                                [this, enabled] { applyDarkMode(enabled); });
            });
        for (auto *shape : settings->modes->shapes(settings->bionicOption))
            connect(shape, &QCheckBox::clicked, this, [this](bool enabled) {
                ui::repaintThen(this, { bionicOption.widget },
                                [this, enabled] { applyBoldReading(enabled); });
            });
        // A change of page width shows the other shape, which keeps the state.
        settings->modesSwitched = [this, settings] {
            for (auto [check, widget] : { std::pair{ &zenModeOption, settings->zenModeOption },
                                          std::pair{ &darkOption, settings->darkOption },
                                          std::pair{ &bionicOption, settings->bionicOption } }) {
                check->unbind();
                check->bind(widget);
            }
        };
        if (refreshButton)
            connect(refreshButton, &QPushButton::clicked, this, [this] { openScreenRefresh(); });
        connect(settings->columnsButton, &QPushButton::clicked, this, [this, settings] {
            settings->showColumns(settingsLandscapeColumns, settingsChapterSpread,
                                  settingsColumnSpacing,
                                  [this](bool landscape, bool chapters, int spacing) {
                                      settingsLandscapeColumns = landscape;
                                      settingsChapterSpread = chapters;
                                      settingsColumnSpacing = spacing;
                                      showSettingsPage(SettingsPage::Display);
                                  });
        });
        break;
    }
    case SettingsPage::Controls: {
        edgeLightOption.bind(settings->edgeLightOption);
        lightGestureFeedbackOption.bind(settings->lightGestureFeedbackOption);
        pageNavigationButton = settings->pageNavigationButton;
        tapZonesButton = settings->tapZonesButton;
        connect(settings->longPressButton, &QPushButton::clicked, this,
                &Reader::openLongPressDuration);
        tappableLinksButton = settings->tappableLinksButton;
        annotationInteractionButton = settings->annotationInteractionButton;
        navigationBarButton = settings->navigationBarButton;
        chapterGroupsButton = settings->chapterGroupsButton;
        menuViewButton = settings->menuViewButton;
        connect(menuViewButton, &QPushButton::clicked, this, [this] { openMenuView(); });
        minimalAnnotationOption.bind(settings->minimalAnnotationOption);
        connect(tappableLinksButton, &QPushButton::clicked, this, [this] { openTappableLinks(); });
        connect(annotationInteractionButton, &QPushButton::clicked, this,
                [this] { openAnnotationInteraction(); });
        connect(tapZonesButton, &QPushButton::clicked, this, [this] { openTapZones(); });
        connect(chapterGroupsButton, &QPushButton::clicked, this, [this] { openChapterGroups(); });
        connect(navigationBarButton, &QPushButton::clicked, this,
                [this] { openNavigationBarButtons(); });
        connect(pageNavigationButton, &QPushButton::clicked, this,
                [this] { openPageNavigation(); });
        settings->updateButtonControls(buttonControls(), preferences);
        connect(settings->buttonControlsButton, &QPushButton::clicked, this, [this, settings] {
            const auto buttons = buttonControls();
            if (buttons.isEmpty())
                return;
            settings->showButtonControls(buttons, preferences, [this](const QJsonObject &actions) {
                saveButtonControls(actions);
            });
        });
        break;
    }
    case SettingsPage::Defaults: {
        resetDefaults = settings->resetDefaults;
        connect(settings->textForNewBooksButton, &QPushButton::clicked, this,
                [this] { openNewBookText(); });
        connect(settings->defaultFontButton, &QPushButton::clicked, this,
                [this] { openSettingsFont("default_font_face"); });
        int familyIndex = 0;
        for (auto *button :
             { settings->serifFontButton, settings->sansFontButton, settings->monoFontButton }) {
            const int index = familyIndex++;
            connect(button, &QPushButton::clicked, this,
                    [this, index] { openSettingsFont(appearance::fallbackFontKeys[index]); });
        }
        settings->restoreDefaultsConfirmed = [this] {
            restoringDefaults = true;
            inpageFootnotesOption.set(false);
            customTheme = {};
            themeDraft = {};
            settingsMonoFace.clear();
            settingsStripFace.clear();
            settingsUiWeight = 0;
            settingsStripWeight = 2;
            general->selectTheme(QStringLiteral("classic"), themeDraft);
            settingsDictionaryFontFace.clear();
            settingsDictionaryFontSize = 100;
            settingsDictionaryAlignment = QStringLiteral("default");
            for (auto &binding : preferenceCheckBindings)
                binding.restoreDefault();
            settingsSwipeLimits = {};
            showMenuGesture();
            settingsTimeRemainingFormat = "detailed";
            settingsPercentageFormat = "whole";
            settingsRenderingMode = renderingMode::value(renderingMode::Mode::Hybrid);
            publisherPageOption.set(false);
            sideloadedFontsFirstOption.set(false);
            hideTabLabelsOption.set(false);
            settingsInterfaceTextSize = 0;
            softerDividersOption.set(false);
            zenModeOption.set(false);
            if (services.turnOffWifi)
                wifiPowerSaverOption.set(false);
            saveWordsOption.set(true);
            for (const auto *key : appearance::fallbackFontKeys)
                settingsFontFaces[key] = QString();
            showSettingsFonts();
            darkOption.set(false);
            animationOption.set(false);
            bionicOption.set(false);
            settingsVerticalSpacing = "off";
            settingsVerticalSpacingScope = "all";
            settingsParagraphSpacing = -1;
            settingsParagraphIndent = -1;
            settingsSkipOpeningIndent = true;
            settingsBeautifier = appearance::normalizationPresetSettings("recommended");
            showAdvancedText();
            screenRefreshMode = kobalt::ScreenRefresh::Smart;
            refreshStrength = kobalt::PageTurnRefreshStrength::Standard;
            showScreenRefresh();
            resetDefaults->setText(strings::get("reader.defaults_selected"));
            resetDefaults->setEnabled(false);
            settingsPages->setCurrentIndex(int(SettingsPage::Defaults));
        };
        settings->restoreBookConfirmed = [this, settings] {
            restoringBook = true;
            settings->resetBook->setText(strings::get("reader.book_defaults_selected"));
            settings->resetBook->setEnabled(false);
            settingsPages->setCurrentIndex(int(SettingsPage::Defaults));
        };
        settings->restorePresetsConfirmed = [this, settings] {
            restoringPresets = true;
            settings->resetPresets->setText(strings::get("text_presets.restore_selected"));
            settings->resetPresets->setEnabled(false);
            settingsPages->setCurrentIndex(int(SettingsPage::Defaults));
        };
        break;
    }
    case SettingsPage::Styling: {
        hideNonlinearOption.bind(settings->hideNonlinearOption);
        inpageFootnotesOption.bind(settings->inpageFootnotesOption);
        connect(settings->wordSpacingButton, &QPushButton::clicked, this, [this, settings] {
            settings->showAdvancedTextChoices(SettingsPanel::AdvancedText::WordSpacing,
                                              settingsWordSpacing, [this](int percent) {
                                                  if (settingsWordSpacing == percent)
                                                      return;
                                                  settingsWordSpacing = percent;
                                                  showAdvancedText();
                                              });
        });
        connect(settings->paragraphSpacingButton, &QPushButton::clicked, this, [this, settings] {
            settings->showParagraphAdjustments(settingsParagraphSpacing, settingsParagraphIndent,
                                               settingsSkipOpeningIndent,
                                               [this](int percent, int indent, bool skipOpening) {
                                                   settingsParagraphSpacing = percent;
                                                   settingsParagraphIndent = indent;
                                                   settingsSkipOpeningIndent = skipOpening;
                                                   showAdvancedText();
                                               });
        });
        connect(settings->trackingButton, &QPushButton::clicked, this, [this, settings] {
            settings->showAdvancedTextChoices(
                    SettingsPanel::AdvancedText::Tracking,
                    stylingChoice(int(SettingsPanel::AdvancedText::Tracking)),
                    [this](int index) {
                        settingsTracking = index == 2 ? 15 : index == 1 ? 5 : 0;
                        showAdvancedText(int(SettingsPanel::AdvancedText::Tracking));
                    },
                    session->alignment());
        });
        connect(settings->hangingPunctuationButton, &QPushButton::clicked, this, [this, settings] {
            settings->showAdvancedTextChoices(
                    SettingsPanel::AdvancedText::HangingPunctuation,
                    settingsHangingPunctuation ? 1 : 0, [this](int index) {
                        settingsHangingPunctuation = index != 0;
                        showAdvancedText(int(SettingsPanel::AdvancedText::HangingPunctuation));
                    });
        });
        connect(settings->widowsOrphansButton, &QPushButton::clicked, this, [this, settings] {
            settings->showAdvancedTextChoices(
                    SettingsPanel::AdvancedText::Pagination,
                    stylingChoice(int(SettingsPanel::AdvancedText::Pagination)), [this](int index) {
                        settingsWidowsOrphans = index == 2 ? "allow"
                                : index == 1               ? "avoid"
                                                           : "publisher";
                        showAdvancedText(int(SettingsPanel::AdvancedText::Pagination));
                    });
        });
        connect(settings->verticalSpacingButton, &QPushButton::clicked, this, [this, settings] {
            settings->showPageSpacingChoices(
                    stylingChoice(int(SettingsPanel::AdvancedText::VerticalSpacing)),
                    settingsVerticalSpacingScope == "protection" ? 1 : 0,
                    [this](int mode, int scope) {
                        const QString nextScope = scope ? "protection" : "all";
                        const bool scopeChanged = settingsVerticalSpacingScope != nextScope;
                        settingsVerticalSpacing = QStringList{ "off", "center", "expand" }.at(mode);
                        settingsVerticalSpacingScope = nextScope;
                        showAdvancedText(
                                scopeChanged ? -1
                                             : int(SettingsPanel::AdvancedText::VerticalSpacing));
                    });
        });
        break;
    }
    case SettingsPage::Theming: {
        hideTabLabelsOption.bind(settings->hideTabLabelsOption);
        hideTabLabelsOption.widget->setVisible(!services.phoneLayout);
        connect(settings->themingTextSizeButton, &QPushButton::clicked, this,
                [this] { openTextSizeDialog(true); });
        softerDividersOption.bind(settings->softerDividersOption);
        connect(settings->dictionaryFontButton, &QPushButton::clicked, this,
                [this] { openSettingsFont("dictionary_font_face"); });
        connect(settings->dictionaryFontSizeButton, &QPushButton::clicked, this, [this, settings] {
            const auto family =
                    settingsDictionaryFontFace.isEmpty() ? bookFace() : settingsDictionaryFontFace;
            registerPickerFonts(family);
            settings->showDictionaryFontSizes(settingsDictionaryFontSize, family,
                                              !settingsDictionaryFontFace.isEmpty(),
                                              [this](int percent) {
                                                  settingsDictionaryFontSize = percent;
                                                  showSettingsFonts();
                                              });
        });
        connect(settings->dictionaryAlignmentButton, &QPushButton::clicked, this, [this, settings] {
            settings->showDictionaryAlignments(settingsDictionaryAlignment,
                                               [this](const QString &alignment) {
                                                   settingsDictionaryAlignment = alignment;
                                                   showSettingsFonts();
                                               });
        });
        if (settings->paletteButton)
            connect(settings->paletteButton, &QPushButton::clicked, this, [this, settings] {
                settings->showThemeChoices(
                        SettingsPanel::ThemeChoice::Palette, themeDraft, [this](const QString &id) {
                            if (themeDraft.palette != id) {
                                themeDraft.palette = id;
                                if (id != "grayscale")
                                    themeDraft.iconColor = ui::IconColor::Default;
                                markThemeCustom();
                            }
                        });
            });
        connect(settings->iconThemeButton, &QPushButton::clicked, this, [this, settings] {
            settings->showThemeChoices(SettingsPanel::ThemeChoice::Icons, themeDraft,
                                       [this](const QString &id) {
                                           const auto icons = ui::iconStyleFromId(id);
                                           if (themeDraft.icons != icons) {
                                               themeDraft.icons = icons;
                                               markThemeCustom();
                                           }
                                       });
        });
        connect(settings->iconColorButton, &QPushButton::clicked, this, [this, settings] {
            settings->showThemeChoices(SettingsPanel::ThemeChoice::IconColor, themeDraft,
                                       [this](const QString &id) {
                                           const auto color = ui::iconColorFromId(id);
                                           if (themeDraft.iconColor != color) {
                                               themeDraft.iconColor = color;
                                               markThemeCustom();
                                           }
                                       });
        });
        connect(settings->uiFontButton, &QPushButton::clicked, this,
                [this] { openSettingsFont("ui_font_face"); });
        connect(settings->uiMonoFontButton, &QPushButton::clicked, this,
                [this] { openSettingsFont("ui_mono_font_face"); });
        connect(settings->uiWeightButton, &QPushButton::clicked, this, [this, settings] {
            settings->showTextWeights(false, settingsUiWeight, ui::interfaceFont(),
                                      [this](int steps) {
                                          if (settingsUiWeight != steps) {
                                              settingsUiWeight = steps;
                                              applyInterfaceFonts();
                                          }
                                          showSettingsFonts();
                                          refresh();
                                      });
        });
        connect(settings->headerFooterFontButton, &QPushButton::clicked, this,
                [this] { openSettingsFont("header_footer_font_face"); });
        connect(settings->headerFooterWeightButton, &QPushButton::clicked, this, [this, settings] {
            auto sampleFont = ui::headerFooterFont(page->headerTextPixels());
            if (!settingsStripFace.isEmpty())
                sampleFont.setFamily(settingsStripFace);
            settings->showTextWeights(true, settingsStripWeight, sampleFont, [this](int steps) {
                if (settingsStripWeight != steps) {
                    settingsStripWeight = steps;
                    applyInterfaceFonts();
                }
                showSettingsFonts();
                refresh();
            });
        });
        break;
    }
    case SettingsPage::System: {
        hideBookOnSleepOption.bind(settings->hideBookOnSleepOption);
        debugModeOption.bind(settings->debugModeOption);
        connect(settings->debugModeOption, &QCheckBox::toggled, this, [this](bool on) {
            if (!on && settingsRenderingMode == QLatin1String("fast")) {
                settingsRenderingMode = renderingMode::value(renderingMode::Mode::Hybrid);
                showSettingsFonts();
            }
        });
        sleepScreenButton = settings->sleepScreenButton;
        sessionTimeoutButton = settings->sessionTimeoutButton;
        automaticOpeningOption.bind(settings->automaticOpeningOption);
        if (settings->standaloneModeOption)
            standaloneModeOption.bind(settings->standaloneModeOption);
        wifiPowerSaverOption.bind(settings->wifiPowerSaverOption);
        disableStandbyOption.bind(settings->disableStandbyOption);
        settings->showPowerManagement(wifiPowerSaverVisible());
        saveWordsOption.bind(settings->saveWordsOption);
        // Words are kept in the profile database; the JSON diagnostic backend has none.
        saveWordsOption.widget->setVisible(bool(savedWords));
        if (!services.browserAvailable()) {
            settings->webSearchProviderButton->setEnabled(false);
            settings->webSearchProviderButton->setDescription(
                    strings::get("link_panel.browser_unavailable"));
        }
        connect(settings->webSearchProviderButton, &QPushButton::clicked, this, [this, settings] {
            settings->showWebSearchProviders(settingsWebSearchProvider, [this](const QString &id) {
                settingsWebSearchProvider = id;
                showSettingsFonts();
            });
        });
        connect(settings->renderingButton, &QPushButton::clicked, this, [this, settings] {
            settings->showRenderingModes(settingsRenderingMode, [this](const QString &mode) {
                settingsRenderingMode = mode;
                showSettingsFonts();
            });
        });
        connect(sleepScreenButton, &QPushButton::clicked, this, [this] { openSleepScreen(); });
        connect(sessionTimeoutButton, &QPushButton::clicked, this,
                [this] { openSessionTimeout(); });
        settings->automaticOpeningChosen = [this](bool enabled) { applyAutomaticOpening(enabled); };
        settings->standaloneModeChosen = [this](bool enabled) { applyStandaloneMode(enabled); };
        break;
    }
    case SettingsPage::Normalization:
        settings->normalizationChosen = [this](QJsonObject value) {
            settingsBeautifier = std::move(value);
            showAdvancedText();
        };
        break;
    case SettingsPage::Nitpicks: {
        refreshStrengthButton = settings->refreshStrengthButton;
        if (refreshStrengthButton)
            connect(refreshStrengthButton, &QPushButton::clicked, this,
                    [this] { openPageTurnRefreshStrength(); });
        openingCoverOption.bind(settings->openingCoverOption);
        connect(settings->menuGestureButton, &QPushButton::clicked, this,
                [this] { openMenuGesture(); });
        if (settings->swipeLimitsButton)
            connect(settings->swipeLimitsButton, &QPushButton::clicked, this,
                    [this] { openSwipeLimits(); });
        publisherPageOption.bind(settings->publisherPageOption);
        sideloadedFontsFirstOption.bind(settings->sideloadedFontsFirstOption);
        connect(settings->secondaryNumbersButton, &QPushButton::clicked, this, [this, settings] {
            settings->showSecondaryNumbers(settingsSecondaryNumbers, [this](const QString &style) {
                settingsSecondaryNumbers = style;
                showSettingsFonts();
            });
        });
        connect(settings->percentageFormatButton, &QPushButton::clicked, this, [this, settings] {
            settings->showPercentageFormats(settingsPercentageFormat,
                                            [this](const QString &format) {
                                                settingsPercentageFormat = format;
                                                showSettingsFonts();
                                            });
        });
        connect(settings->timeRemainingFormatButton, &QPushButton::clicked, this, [this, settings] {
            settings->showTimeRemainingFormats(settingsTimeRemainingFormat,
                                               [this](const QString &format) {
                                                   settingsTimeRemainingFormat = format;
                                                   showSettingsFonts();
                                               });
        });
        break;
    }
    case SettingsPage::Dictionaries: {
        if (services.downloadableDictionaries) {
            auto *manager = static_cast<kobalt::DictionaryManager *>(dictionary.get());
            auto *dictionarySettings = settings->dictionaries;
            dictionarySettings->setLanguage(session->state().value("language").toString());
            const auto catalog = kobalt::DictionaryManager::catalog();
            dictionarySettings->setCatalog(catalog);
            auto updateDictionaries = [this, manager, dictionarySettings, catalog,
                                       previous = QSet<QString>{},
                                       sizes = QHash<QString, qint64>{}]() mutable {
                QSet<QString> installed;
                for (const auto &entry : catalog)
                    if (manager->installed(entry.id))
                        installed.insert(entry.id);
                if (installed != previous) {
                    sizes = manager->installedSizes();
                    previous = installed;
                }
                dictionarySettings->setStorage(sizes, manager->availableBytes());
                const auto transfer = manager->transfer();
                dictionarySettings->setTransfer(transfer.id, transfer.received, transfer.total,
                                                transfer.installing);
                dictionarySettings->setState(installed, manager->busy(), transfer.result,
                                             manager->removingIds());
                if (dictionaryPanel.built())
                    dictionaryPanel->setChoices(manager->choices());
            };
            dictionarySettings->installRequested = [this, manager](const QString &id) {
                if (services.dictionaryWifiFallback || !services.syncNetwork) {
                    manager->download(id);
                    return;
                }
                if (!dictionaryNetwork)
                    dictionaryNetwork = services.syncNetwork();
                if (!dictionaryNetwork) {
                    manager->download(id);
                    return;
                }
                dictionaryNetwork->prepare(
                        true, [guard = QPointer<DictionaryManager>(manager), id](bool ready) {
                            if (guard && ready)
                                guard->download(id);
                        });
            };
            if (services.dictionaryWifiFallback) {
                connect(manager, &DictionaryManager::downloadConnectionFailed, dictionarySettings,
                        [this, dictionarySettings](const QString &id) {
                            dictionarySettings->offerWifiDownload(
                                    id, services.dictionaryWifiFallback());
                        });
            }
            dictionarySettings->removeRequested = [manager, dictionarySettings,
                                                   catalog](const QString &id) {
                QString error;
                if (!manager->remove(id, &error)) {
                    QSet<QString> installed;
                    for (const auto &entry : catalog)
                        if (manager->installed(entry.id))
                            installed.insert(entry.id);
                    dictionarySettings->setState(installed, manager->busy(),
                                                 DictionaryDownloadResult::None,
                                                 manager->removingIds());
                }
            };
            dictionarySettings->cancelRequested = [this, manager] {
                if (dictionaryNetwork)
                    dictionaryNetwork->cancel();
                manager->cancel();
            };
            // The page's controls go with Settings, and the connection with them.
            connect(manager, &kobalt::DictionaryManager::changed, dictionarySettings,
                    updateDictionaries);
            updateDictionaries();
        }
        break;
    }
    case SettingsPage::Kosync: {
        kosyncPage = settings->kosync;
        buildKosyncPage();
        break;
    }
    case SettingsPage::Debug: {
        buildDebugSettings();
        break;
    }
    case SettingsPage::About: {
        connect(settings->openAcknowledgments, &QPushButton::clicked, this, [this] {
            kobalt::ui::PanelTiming timing("acknowledgments");
            if (!acknowledgments) {
                acknowledgments = new kobalt::Acknowledgments(this);
                acknowledgments->finished = [this] {
                    acknowledgments->hide();
                    general->raise();
                    syncNavigation();
                };
            }
            // Keep the status strip visible, as the open search panel does.
            acknowledgments->setGeometry(
                    rect().adjusted(0, navigation->statusHeight(), 0, -safeArea().bottom));
            acknowledgments->open();
            timing.finish(acknowledgments);
            for (auto *widget : acknowledgments->findChildren<QWidget *>())
                textRefresh(widget);
        });
        if (settings->debugProgress)
            connect(settings->debugProgress, &QPushButton::clicked, this,
                    [this] { showProgressDebug(); });
        break;
    }
    case SettingsPage::Zen: {
        connect(settings->zenDarkOption, &QCheckBox::clicked, this, [this](bool on) {
            darkOption.set(on);
            applyDarkMode(on);
        });
        settings->zenSyncRequested = [this] { synchronizeKosync(true); };
        // Zen mode's settings page opens the Light panel as the Light tab would.
        settings->zenLightRequested = [this] { toggleLight(); };
        // Leaving Zen mode replaces the whole Settings layout.
        settings->zenLeft = [this] {
            zenModeOption.set(false);
            requestFlash("zen-leave");
        };
        break;
    }
    }
}

void Reader::buildNoticeTimers()
{
    resizeTimer.setObjectName("viewportResizeTimer");
    resizeTimer.setSingleShot(true);
    resizeTimer.setInterval(100);
    connect(&resizeTimer, &QTimer::timeout, this, [this] {
        if (!lifecycleHidden && !services.suspended() && !exitPending)
            resizeText();
    });
    cachedCountShown.setSingleShot(true);
    connect(&cachedCountShown, &QTimer::timeout, this, [this] {
        if (menuSession && topControls->isVisible())
            updateMenuSession();
    });
    renderNoticeTimer.setSingleShot(true);
    renderNoticeTimer.setTimerType(Qt::PreciseTimer);
    connect(&renderNoticeTimer, &QTimer::timeout, this, [this] { refreshRenderNotice(); });
    brightnessHide.setObjectName("brightnessHideTimer");
    brightnessHide.setSingleShot(true);
    brightnessHide.setTimerType(Qt::PreciseTimer);
    brightnessHide.setInterval(metrics::lightSwipe::finalPercentageMilliseconds);
    annotationReopen.setSingleShot(true);
    annotationReopen.setInterval(metrics::selection::reopenMilliseconds);
    connect(&annotationReopen, &QTimer::timeout, this, [this] { reopenAnnotationActions(); });
    annotationModeHide.setSingleShot(true);
    annotationModeHide.setInterval(metrics::lightSwipe::hideMilliseconds);
}

void Reader::buildNotices()
{
    busyNotice = new kobalt::ui::ModalOverlay(this);
    busyNotice->setDimmed(true);
    busyNotice->card()->message(strings::get("reader.applying_appearance_changes"), "updatingText");
    // Create the bar before the initial refresh attributes are assigned.
    busyNotice->setDelayedProgress(false, 0, 0);
    busyNotice->card()->fitToWidth(metrics::notice::cardWidth);
    busyNotice->centerCard();
    brightnessNotice = new kobalt::ui::LightSwipeNotice(this);
    brightnessNotice->setObjectName("brightnessNotice");
    brightnessNotice->setAttribute(Qt::WA_TransparentForMouseEvents);
    brightnessNotice->hide();
    // The notices take their timers' connections with them.
    connect(&brightnessHide, &QTimer::timeout, brightnessNotice, &QWidget::hide);
    annotationModeNotice = new ui::AnnotationModeNotice(this);
    annotationModeNotice->setObjectName("annotationModeNotice");
    annotationModeNotice->hide();
    connect(&annotationModeHide, &QTimer::timeout, annotationModeNotice, &QWidget::hide);
}

void Reader::connectLightGestures()
{
    lightFeedback.setObjectName("lightFeedbackTimer");
    lightFeedback.setSingleShot(true);
    lightFeedback.setInterval(metrics::lightSwipe::feedbackMilliseconds);
    connect(&lightFeedback, &QTimer::timeout, this, [this] {
        if (lightFeedbackLevel < 0 || !takesInput() || book->deviceTransition() || annotationMode
            || session->busy() || sheetOpen() || topControls->isVisible() || dictionaryPanel.shown()
            || searchPanel.shown() || linksActive() || lookupPending || positionPromptOpen()
            || lightPopup->isVisible())
            return;
        brightnessNotice->setLevel(gestureWarmth, lightFeedbackLevel);
        brightnessNotice->show();
        brightnessNotice->raise();
        if (!lightGestureActive)
            brightnessHide.start();
    });
    page->lightStarted = [this](bool warmth) {
        if (annotationMode || !isVisible() || services.suspended() || book->deviceTransition()
            || this->session->busy() || appearanceEdit.preview() || settingsVisible()
            || topControls->isVisible() || choices.shown() || dictionaryPanel.shown()
            || searchPanel.shown() || linksActive() || lookupPending || syncDialog || kosyncDialog
            || finishDialog || applyingText || lightPopup->isVisible() || exitPending)
            return false;
        if (warmth) {
            if (!light->initialize() || !light->hasWarmth())
                return false;
            warmthInitial = light->warmth();
            warmthAutomatic = light->automaticWarmth();
        } else {
            if (!light->beginGesture())
                return false;
            brightnessInitial = light->brightness();
        }
        const auto limits = swipeLimits::read(preferences);
        gestureLimits = warmth ? limits.warmth : limits.brightness;
        gestureStart = warmth ? warmthPercent(warmthInitial) : brightnessInitial;
        const auto &stop = warmth ? warmthStop : brightnessStop;
        // A limit changed since then no longer counts.
        if (stop.level >= 0 && stop.level == gestureStart
            && (stop.limit == gestureLimits.lowest || stop.limit == gestureLimits.highest))
            gestureStart = stop.limit;
        gestureStop = {};
        gestureWarmth = warmth;
        lightGestureActive = true;
        lightFeedback.stop();
        lightFeedbackLevel = -1;
        brightnessHide.stop();
        return true;
    };
    page->lightChanged = [this](double moved) {
        lightMovement = moved;
        lightFeedback.stop();
        // Keep only the latest position. Deliver it before queued paints, on
        // the GUI thread required by the native light controller. Feedback
        // waits for a pause instead of requesting an e-ink flush per move.
        if (!lightCommandPending) {
            lightCommandPending = true;
            QCoreApplication::postEvent(this, new QEvent(lightCommandEventType()),
                                        Qt::HighEventPriority);
        }
    };
    page->lightFinished = [this](bool save) {
        // Release can arrive before the queued command. Save the final level;
        // cancellation drops it before restoring the original host state.
        if (save) {
            dispatchLightGesture();
            (gestureWarmth ? warmthStop : brightnessStop) = gestureStop;
        }
        lightCommandPending = false;
        QCoreApplication::removePostedEvents(this, lightCommandEventType());
        lightGestureActive = false;
        if (!save) {
            lightFeedback.stop();
            lightFeedbackLevel = -1;
        }
        if (!gestureWarmth)
            light->finishGesture(save);
        else if (save)
            light->saveWarmth();
        else {
            // A cancelled drag restores the warmth and the automatic setting.
            light->setWarmth(warmthInitial);
            if (warmthAutomatic)
                light->setAutomaticWarmth(true);
        }
        if (save && brightnessNotice->isVisible())
            brightnessHide.start();
        else {
            brightnessHide.stop();
            brightnessNotice->hide();
        }
        // A text size change that waited for the swipe can apply now.
        if (textSizeRebuildPending)
            refresh();
    };
}

int Reader::warmthPercent(int level) const
{
    const int minimum = light->warmthMinimum(), range = light->warmthMaximum() - minimum;
    return range > 0 ? qRound(100.0 * (level - minimum) / range) : 0;
}

QEvent::Type Reader::lightCommandEventType()
{
    static const auto type = static_cast<QEvent::Type>(QEvent::registerEventType());
    return type;
}

void Reader::dispatchLightGesture()
{
    if (!lightCommandPending)
        return;
    lightCommandPending = false;
    const double moved = lightMovement;
    int feedback = -1;
    if (gestureWarmth) {
        // Like Nickel's slider, a manual change turns automatic warmth off.
        const int minimum = light->warmthMinimum(), range = light->warmthMaximum() - minimum;
        if (range <= 0)
            return;
        const double percent = 100.0 * (warmthInitial - minimum) / range
                + kobalt::ui::BrightnessGesture::change(moved);
        const int percentStep = light->hasFineWarmthAdjustment() ? 1 : 10;
        // The limit applies after the steps, so a swipe stops on it even
        // when the light only has steps of 10%.
        const int free = qRound(percent / percentStep) * percentStep;
        const int limited = swipeLimits::limit(gestureStart, free, gestureLimits);
        const int snapped = qBound(0, limited, 100);
        const int step = qMax(1, light->warmthStep());
        const int level = qBound(minimum, minimum + qRound(snapped * range / (100.0 * step)) * step,
                                 minimum + range);
        const int value = light->setWarmth(snapped == 100 ? minimum + range : level);
        if (value < 0)
            return;
        feedback = warmthPercent(value);
        gestureStop = (snapped == gestureLimits.lowest || snapped == gestureLimits.highest)
                ? LimitStop{ feedback, snapped }
                : LimitStop{};
    } else {
        const int free = brightnessInitial + kobalt::ui::BrightnessGesture::change(moved);
        const int limited = swipeLimits::limit(gestureStart, free, gestureLimits);
        const int target = qBound(0, limited, 100);
        const int value = light->setGestureLevel(target);
        if (value < 0)
            return;
        feedback = value;
        gestureStop = (target == gestureLimits.lowest || target == gestureLimits.highest)
                ? LimitStop{ value, target }
                : LimitStop{};
    }
    if (preferences.value("show_light_gesture_feedback").toBool(true)) {
        lightFeedbackLevel = feedback;
        lightFeedback.start();
    }
}

void Reader::connectPageInput()
{
    page->annotationDragStarted = [this](QPoint point, int boundary) {
        return beginAnnotationDrag(point, boundary);
    };
    page->annotationDragMoved = [this](QPoint point) { moveAnnotationDrag(point); };
    page->annotationDragFinished = [this](bool cancelled) { finishAnnotationDrag(cancelled); };
    page->annotationEndHandleTapped = [this] { return toggleAnnotationPageActions(); };
    page->annotationRequested = [this] {
        if (!usesAnnotationToggle() || annotationSaving || !isEnabled() || !isVisible()
            || lifecycleHidden || closing || exitPending || exportRunning || services.suspended()
            || book->deviceTransition() || session->busy() || appearanceEdit.panelOpen()
            || appearanceEdit.applying() || settingsVisible() || choices.shown()
            || topControls->isVisible() || revealingLinks || dictionaryPanel.shown()
            || searchPanel.shown() || linksActive() || lookupPending || acknowledgmentsVisible()
            || bookmarkList.shown() || lightPopup->isVisible() || chapterGraph.shown()
            || !highlights->writable()) {
            return;
        }
        const auto *modal = QApplication::activeModalWidget();
        if (modal && modal != this) {
            return;
        }
        for (auto *widget : popups()) {
            auto *overlay = dynamic_cast<ui::ModalOverlay *>(widget);
            if (overlay && overlay->isVisible() && overlay->inputBarrier()) {
                return;
            }
        }
        toolbarComposition.annotate->click();
    };
    page->swiped = [this](int direction) {
        if (!annotationMode
            && !pageNavigation::swipes(pageNavigation::mode(preferences, services.pageButtons()))) {
            return;
        }
        if (dictionaryPanel.shown()) {
            dismissLookup();
            clearAnnotationDraft();
        }
        if (revealingLinks || searchPanel.shown() || linksActive() || lookupPending
            || appearanceEdit.preview() || settingsVisible() || choices.shown()
            || topControls->isVisible())
            return;
        const bool reverse = session->state().value("page_progression_rtl").toBool()
                != preferences.value(pageNavigation::reverseSwipesKey).toBool();
        turnPage(reverse ? -direction : direction, page->gestureTimestamp());
    };
    page->swipedForMenu = [this](bool upward) {
        using pageNavigation::MenuGesture;
        const auto swipe = upward ? MenuGesture::SwipeUp : MenuGesture::SwipeDown;
        const auto gesture = pageNavigation::menuGesture(preferences);
        if ((gesture == swipe || gesture == MenuGesture::TapOrSwipe) && takesInput()
            && !book->deviceTransition() && !topControls->isVisible() && !sheetOpen()
            && !readingToolOpen() && !positionPromptOpen() && !appearanceEdit.applying()
            && !revealingLinks && !bookmarkList.shown()) {
            showControls();
        }
    };
    page->tapped = [this](QPoint point) { tapPage(point, page->gestureTimestamp()); };
}

void Reader::tapPage(QPoint point, quint32 sourceTime, bool checkLinks)
{
    if (services.einkRefreshPreview && services.einkRefreshPreview()
        && page->deferSweepInput(
                [this, point, sourceTime, checkLinks] { tapPage(point, sourceTime, checkLinks); }))
        return;
    const QPoint bodyPoint = point - QPoint(0, page->topHeight());
    if (!topControls->isVisible() && !annotationDraft->range().start.isEmpty()
        && page->annotationContains(bodyPoint)) {
        annotationTap(bodyPoint);
        return;
    }
    if (dictionaryPanel.shown()) {
        dismissDictionary();
        return;
    }
    if (!annotationDraft->range().start.isEmpty() && !topControls->isVisible())
        dismissLookup(true);
    const qreal x = qreal(point.x()) / qMax(1, page->width());
    if (searchPanel.shown() || linksActive() || lookupPending) {
        dismissLookup();
        updateLinkReturn();
        return;
    }
    if (appearanceEdit.applying())
        return;
    if (revealingLinks) {
        if (!openLink(point - QPoint(0, page->topHeight())))
            leaveRevealedLinks();
        return;
    }
    if (choosingTypography && choices.shown()) {
        choices.hideIfBuilt();
        refresh();
        return;
    }
    const bool devicePreview = services.devicePreview && services.devicePreview();
    const qreal y = qreal(point.y()) / qMax(1, page->height());
    const auto layout = pageNavigation::tapLayout(preferences);
    if (topControls->isVisible() || choices.shown()) {
        // Some open panels use the layout's menu region as a dismiss target in either mode.
        const bool menuTap = tapZones::action(layout, x, y, tapZones::MenuTap::Enabled)
                == tapZones::Action::Menu;
        const bool basicMenu =
                !seekOpen && !sheetOpen() && !readingToolOpen() && !bookmarkList.shown();
        // Page-turn tap zones only matter here for the panels that use them.
        if (basicMenu || !devicePreview || menuTap || appearanceEdit.panelOpen()
            || chapterGraph.shown() || lightPopup->isVisible()) {
            flashAfterMenu = true;
            dismissControls();
        }
        return;
    }
    // Enabled links win when their text overlaps the bookmark shortcut.
    if (!annotationMode && point.y() >= page->topHeight()
        && point.y() < page->height() - page->bottomHeight() && checkLinks
        && openLink(bodyPoint, true, sourceTime))
        return;
    if (features::enabled(preferences, features::Bookmarks) && bookmarks->available()
        && page->bookmarkCorner().contains(point)) {
        toggleBookmark();
        return;
    }
    const auto menuTap = pageNavigation::menuTap(pageNavigation::menuGesture(preferences));
    // Device previews keep the centered title available alongside the menu swipe.
    if ((!devicePreview || (menuTap == tapZones::MenuTap::Disabled && tapZones::inMenuSwipeZone(x)))
        && point.y() < page->topHeight()) {
        showControls();
        return;
    }
    const auto action = tapZones::action(layout, x, y, menuTap);
    if (action == tapZones::Action::Menu) {
        showControls();
        return;
    }
    if (!pageNavigation::taps(pageNavigation::mode(preferences, services.pageButtons()))) {
        return;
    }
    const int direction = action == tapZones::Action::Previous ? -1 : 1;
    const bool reverse = layout == tapZones::Layout::LeftRight
            && session->state().value("page_progression_rtl").toBool();
    turnPage(reverse ? -direction : direction, sourceTime);
}

void Reader::showFontPicker()
{
    if (!appearanceEdit.panelOpen() || panels->currentIndex() != 0)
        return;
    const auto *settings =
            appearanceEdit.edited() && appearanceEdit.ready() ? appearanceEdit.preview() : session;
    diagnostic("font-picker-open", {}, false);
    QVector<Choice> items{ { strings::get("reader.publisher_fonts"), QString(), "fontChoice0",
                             strings::get("reader.recommended_fonts") } };
    pickerNativeFamilies = services.fontFamilies();
    const auto state = settings->state();
    auto defaultFace = preferences.value("default_font_face").toString(kobalt::defaultFontFace);
    auto fonts = settings->fontCatalog();
    // The publisher row's sample uses Libron.
    for (const auto &font : fonts)
        if (font.family == QLatin1String("Libron"))
            items[0].fontFiles = font.files;
    for (int row = fonts.size() - 1; row >= 0; --row) {
        const auto &font = fonts[row];
        if ((font.origin == FontOrigin::BuiltIn
             && !pickerNativeFamilies.contains(font.family, Qt::CaseInsensitive))
            || (font.origin == FontOrigin::Interface && internationalSupplementalFont(font.family)
                && font.family != settings->fontFace() && font.family != defaultFace))
            fonts.removeAt(row);
    }
    fonts = orderedReadingFonts(std::move(fonts), { settings->fontFace(), defaultFace });
    const bool sideloadedFirst = preferences.value("sideloaded_fonts_first").toBool();
    sortFontSections(fonts, sideloadedFirst);
    for (const auto &font : fonts) {
        const QString section = fontSectionLabel(fontSection(font));
        items.append({ fontDisplayName(font.family), font.family,
                       QString("fontChoice%1").arg(items.size()), section });
        items.last().fontFiles = font.files;
    }
    const int personalCount = sideloadedFirst
            ? std::count_if(
                      fonts.cbegin(), fonts.cend(),
                      [](const ReadingFont &font) { return font.origin == FontOrigin::Sideloaded; })
            : 0;
    std::rotate(items.begin(), items.begin() + 1, items.begin() + personalCount + 1);
    int defaultIndex = -1;
    for (int i = 0; i < items.size(); ++i)
        if (items[i].value == defaultFace)
            defaultIndex = i;
    if (defaultIndex < 0 && !settings->fontFaces().contains(defaultFace)) {
        defaultFace = kobalt::defaultFontFace;
        defaultIndex = personalCount + 1;
    }
    const int embedded = state.value("embedded_font_count").toInt();
    auto serifFallback = state.value("serif_font_face").toString();
    if (serifFallback.isEmpty())
        serifFallback = kobalt::defaultFontFace;
    items[personalCount].detail = embedded > 0
            ? (embedded == 1 ? strings::get("reader.one_embedded_font")
                             : strings::get("reader.embedded_fonts").arg(embedded))
            : strings::get("reader.no_embedded_fonts") + '\n'
                    + strings::get("reader.uses_default_font").arg(fontDisplayName(serifFallback));
    if (defaultIndex >= 0 && defaultIndex < items.size()) {
        auto &detail = items[defaultIndex].detail;
        if (!detail.isEmpty())
            detail += '\n';
        detail += strings::get("reader.default_font");
    }
    Choice slot{ QStringLiteral("Aa"), defaultFace, "fontDefaultSlot",
                 strings::get("reader.recommended_fonts") };
    slot.detail = strings::get("reader.set_default_font");
    slot.placeholder = true;
    // The Publisher fonts row samples Libron to fit its two-line caption.
    // Without this registration the sample can measure a fallback face.
    registerPickerFonts(QString::fromLatin1(kobalt::defaultFontFace));
    if (!services.phoneLayout) {
        // Registration reads only metadata. The slot's Aa loads its face when drawn.
        registerPickerFonts(defaultFace);
        items.append(slot);
    }
    choices->defaultRequested = [this](const QString &face, bool instructions) {
        showFontDefaultDialog(face, instructions);
    };
    choices->selected = [this](const QString &face) {
        const auto *current = appearanceEdit.edited() && appearanceEdit.ready()
                ? appearanceEdit.preview()
                : session;
        if (!appearanceEdit.queued() && face == current->fontFace())
            return;
        diagnostic("font-preview-request", {}, false);
        mutateAppearance([this, face](ReaderSession &preview) {
            if (preview.style(preview.fontSize(), preview.spacing(), face, preview.margin()))
                choices->selectValue(face);
        });
    };
    choosingTypography = true;
    const int bottom = navigation ? navigation->contentBottom(size()) : height();
    const int pickerHeight = qMin(choices->fontPanelHeight(),
                                  bottom - (navigation ? navigation->toolbarHeight() : 0));
    choices->setDropdownGeometry(QRect(0, bottom - pickerHeight, width(), pickerHeight));
    choices->showChoices(strings::get("reader.font"), std::move(items), settings->fontFace(),
                         ChoiceScreen::Mode::Fonts);
    refresh();
}

} // namespace kobalt::reader
