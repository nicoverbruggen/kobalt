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
#include "ui/style/widget_theme.h"
#include "storage/annotation_database.h"
#include "reading/rendering_mode.h"
#include "assets/bundled_fonts.h"
#include "reader_p.h"
#include "app/about/about_page.h"
#include "dictionaries/manager.h"
#include "settings/web_search.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "platform/api/display_refresh.h"
#include "support/diagnostics.h"
#include "ui/style/metrics.h"
#include "ui/panel_timing.h"
#include "app/reader/settings/settings_panel.h"
#include "app/reader/settings/sleep_editor.h"
#include "app/reader/settings/sleep_gallery.h"
#include "render/page_refresh_regions.h"
#include "reading/appearance_settings.h"
#include "settings/page_navigation.h"
#include "render/tap_zones.h"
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

ReturnButton::ReturnButton(const QString &caption, QWidget *parent) : ui::Button(caption, parent)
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

    setObjectName("readingMenuReturn");
    setAccessibleName(caption);
    setFocusPolicy(Qt::NoFocus);
    ui::setLook(this, ui::Look().bare().minimumWidth(0).strong());
    auto *returnRow = new QHBoxLayout(this);
    returnRow->setContentsMargins(0, 0, 0, 0);
    returnRow->setSpacing(0);

    title = new ReturnTitle(caption, this);
    title->setObjectName("readingMenuReturnTitle");
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    title->setAlignment(Qt::AlignCenter);
    title->setContentsMargins(0, 0, metrics::chrome::inset, 0);
    ui::setTreeLook(title, ui::looks::brand(metrics::chrome::titleText).transparent());
    title->ensurePolished();
    returnRow->addSpacing(labelStart(title->font()));
    returnRow->addWidget(title, 1);
    const auto repaintTitle = [title = title] { title->update(); };
    QObject::connect(this, &QPushButton::pressed, title, repaintTitle);
    QObject::connect(this, &QPushButton::released, title, repaintTitle);
}

int ReturnButton::labelStart(const QFont &captionFont) const
{
    const int arrowLeft = (int(metrics::chrome::cellWidth) - glyph) / 2;
    return arrowLeft + arrowInk.right() + 1 + int(metrics::chrome::returnLabelGap)
            - ui::interfaceInkBounds(text(), captionFont).left();
}

QSize ReturnButton::sizeHint() const
{
    ensurePolished();
    const auto content = layout() ? layout()->sizeHint() : QSize();
    return { content.width(), qMax(content.height(), int(metrics::chrome::actionHeight)) };
}

void ReturnButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const bool pressed = isEnabled() && isDown();
    const auto paper = palette().color(QPalette::Window);
    const auto ink = ui::labelInk(this);
    painter.fillRect(rect(), pressed ? ink : paper);
    // Zen mode shows the arrow alone, centered in its cell.
    const QRect iconCell = arrowOnly ? rect() : QRect(0, 0, metrics::chrome::cellWidth, height());
    if (divider)
        ui::paintEdges(painter, rect(), Qt::RightEdge, palette().color(QPalette::Mid));
    qreal letterOffset = 0;
    if (!arrowOnly && !title->text().isEmpty()) {
        const auto word = ui::interfaceInkBounds(title->text(), title->font());
        const auto first = ui::interfaceInkBounds(title->text().left(1), title->font());
        letterOffset = (first.top() + first.bottom() - word.top() - word.bottom()) / 2.0;
    }
    const int top =
            qRound((height() - 1) / 2.0 + letterOffset - (arrowInk.top() + arrowInk.bottom()) / 2.0)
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

void ReturnButton::setArrowOnly(bool enabled)
{
    if (enabled) {
        title->hide();
        arrowOnly = true;
    } else if (arrowOnly) {
        arrowOnly = false;
        title->show();
        update();
    }
}

void ReturnButton::setDivider(bool visible)
{
    if (divider == visible)
        return;
    divider = visible;
    update();
}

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
    : ReaderWindow(hostServices.display.parent,
                   hostServices.display.parent ? Qt::WindowFlags(Qt::Widget)
                                               : hostServices.display.windowFlags),
      services(std::move(hostServices)),
      book(std::move(openedBook)),
      session(book->session()),
      orientation(orientation),
      appearanceEdit(
              *book, orientation, preferences,
              { [this] { return bodySize(rotationTarget); },
                [this] { return menu->isVisible() && !settingsVisible() && !lifecycleHidden; },
                [this] { return exitPending; }, [this] { refresh(); },
                [this] { syncAppearancePreview(); }, [this] { resumeAppearanceApply(); },
                [this] { updateAppearanceHeader(); },
                [this](AppearanceController::Dismissal reason, bool returnToReading) {
                    dismissAppearance(reason, returnToReading);
                },
                [this](const QJsonObject &next, PreferencesWritten done) {
                    writePreferences(next, std::move(done));
                } }),
      textPresets(*this, *book, appearanceEdit, preferences, services.integrations.keyboard,
                  { [this](const QJsonObject &next, PreferencesWritten done) {
                       writePreferences(next, std::move(done));
                   },
                    [this] { refresh(); },
                    [this] {
                        if (menu && menu->isVisible())
                            fitAppearance();
                    },
                    [this] { fitSettings(); }, [this] { return readingPanelBounds(); },
                    [this] { return darkTheme; } })
{
    Q_ASSERT(services.complete());
    ui::retryFailedPrivateInterfaceFonts();
    if (services.integrations.annotationExporter)
        annotationExporter = services.integrations.annotationExporter(this);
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
    for (auto *timer : { &renderNoticeTimer, &resizeTimer, &rotationTimer, &annotationModeHide,
                         &brightnessHide, &lightFeedback, &cachedCountShown })
        timer->setParent(this);
    presentation = services.display.presentation(this);
    Q_ASSERT(presentation);
    presentation->inputResumed = [this] { progressSync.resume(); };
    dictionaryWords.initialize(services.integrations.dictionary(),
                               services.integrations.downloadableDictionaries);
    setWindowModality(Qt::ApplicationModal);
    const auto savedSettings = preferenceStore.load(book->layoutPreferences());
    // Saved with the remembered layout below.
    appearance::migrateSlightlyLargerText(preferences, ui::platformTextScale());
    ui::setInterfaceTextSize(appearance::interfaceTextSize(preferences));
    if (kobalt::annotationDatabaseEnabled())
        dictionaryWords.enableWords();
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
    annotation = std::make_unique<AnnotationController>(
            *session, *highlights,
            AnnotationController::Callbacks{
                    [this] { return !lifecycleHidden && !services.lifecycle.suspended(); },
                    [this] { return hasColorDisplay(); }, [this] { syncMarkupRequest(); },
                    [this] { selectionResolved(); }, [this] { return annotationViewportKey(); },
                    [this] {
                        page->setAnnotationHandles(annotation->draft.geometry(),
                                                   annotationPageEndArrow());
                        syncPopoverExclusions();
                    },
                    [this] { reopenAnnotationActions(); }, annotationDragActions() });
    // Keep the delayed menu timer visible to window timer checks.
    annotation->menus.setParent(this);
    buildHostLifecycleController();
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
        if (!annotation->saving()) {
            refresh();
        }
    };
    highlights->saved = [this] { annotation->finishNote(true); };
    // A highlight save on the writer thread failed and the saved list is back.
    highlights->saveFailed = [this] {
        if (annotation->finishNote(false) && !exitPending)
            return;
        kobalt::qt::later(0, this, [this] {
            if (exitPending) {
                hostLifecycle->annotationFailed(strings::get("annotations.change_not_saved"));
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
                hostLifecycle->annotationFailed(bookmarks->error());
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
    buildSleepController();
    built("reading_page");
    startClockTimer();
    // The light belongs to the window. The overlay rebuilds only its panel.
    light = services.hardware.light(this);
    Q_ASSERT(light);
    warmthSupported =
            services.hardware.lightAvailable() && light->initialize() && light->hasWarmth();
    buildNoticeTimers();
    // Set up KOSync and the book's dictionary language before binding Settings.
    buildKosync();
    dictionaryWords.setLanguage(session->state().value("language").toString());
    built("kosync");
    connectLightGestures();
    // Kobo installs its display hook here. Settings needs the result on the first opening.
    kobalt::platform::setReaderRefreshWindow(this);
    buildOverlay(built);
    dictionaryWords.watchWords();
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
    // Kobo's Qt 5 does not resize a full-screen window when the screen
    // turns. A reader inside another window follows that window's layout.
    connect(QGuiApplication::primaryScreen(), &QScreen::geometryChanged, this,
            [this](const QRect &geometry) {
                if (isWindow() && isVisible() && !closing)
                    setGeometry(geometry);
            });
    resize(QGuiApplication::primaryScreen()->size());
    sleepController->prepareImages();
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
    book->onCheckpointFailed([guard = QPointer<HostLifecycleController>(hostLifecycle.get())] {
        if (guard)
            guard->checkpointFailed();
    });
    connectPageInput();
    openingStages["build_ms"] = building.nsecsElapsed() / 1e6;
    // A host can quit with the reader still visible. End input without
    // starting another close or save after the profile has shut down.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { applicationQuitting = true; });
    qApp->installEventFilter(this);
    if (!session->temporaryTypography())
        preferenceStore.rememberLayoutBeforeInput(savedSettings, session->state());
    startDeviceObservers();
}

void Reader::buildHostLifecycleController()
{
    HostLifecycleController::Callbacks callbacks;
    callbacks.closeImage = [this] {
        if (imageViewer.shown())
            imageViewer->closeImage();
    };
    callbacks.cancelPreviews = [this] {
        if (pageScrubber)
            pageScrubber->cancel();
        sleepController->clearImage();
    };
    callbacks.stopTimers = [this] {
        clockTimer->stop();
        if (statusTimer)
            statusTimer->stop();
    };
    callbacks.clearExitSyncWait = [this] { clearExitSyncWait(); };
    callbacks.showExitSyncWait = [this] { showExitSyncWait(); };
    callbacks.showProgressChoice = [this] { showProgressChoice(); };
    callbacks.retryExit = [this] { finishExit(); };
    callbacks.cancelExit = [this] { cancelExit(); };
    callbacks.showReloadStep = [this] { showReloadStep(); };
    callbacks.statsUseWholeVolume = [this] { return statsUseWholeVolume(); };
    callbacks.saveExitSnapshot = [this] { save(true, true, false); };
    callbacks.checkpointSnapshot = [this] { return save(true); };

    HostLifecycleController::WindowState state{ lifecycleHidden, closing,        exitPending,
                                                exportRunning,   exitProgress,   lowBattery,
                                                preferences,     closeSaveError, closingTimes };
    HostLifecycleController::Writes writes{ *bookmarks,           *highlights,
                                            preferenceStore,      dictionaryWords,
                                            annotation->saving(), annotationExporter,
                                            reportWriter };
    HostLifecycleController::Host host{ services.lifecycle, services.hardware.brand,
                                        services.integrations.nickelSyncing,
                                        services.integrations.deferKosync };
    hostLifecycle = std::make_unique<HostLifecycleController>(
            *this, *presentation, *book, progressSync, state, writes, host, std::move(callbacks));
}

void Reader::buildSleepController()
{
    SleepController::Sources sources;
    sources.coverPath = services.lifecycle.coverImagePath;
    sources.preferEmbedded = services.lifecycle.preferEmbeddedSleepCover;
    sources.overlays = services.lifecycle.sleepOverlayDirectories;
    sources.wallpapers = services.lifecycle.sleepWallpaperDirectories;
    sources.allowPrivate = services.hardware.brand != ReaderBrand::PocketBook;
    SleepController::Callbacks callbacks;
    callbacks.clockText = [this] { return clockText(); };
    callbacks.registerFont = [this](const QString &face) { registerPickerFonts(face); };
    callbacks.orientation = [this] { return readingOrientation(); };
    callbacks.readyForCapture = [this] {
        const auto *modal = QApplication::activeModalWidget();
        const bool foreground = !modal || modal == this || isAncestorOf(modal);
        return isVisible() && foreground && readyForPresentation() && !appearanceEdit.panelOpen();
    };
    callbacks.wallpaperReady = [this](bool ready) { setProperty("sleepWallpaperReady", ready); };
#ifdef KOBALT_SCENARIO_PLAYER
    callbacks.overrideMode = [this] { return services.diagnostics.sleepMode(); };
    callbacks.coverPending = [this](bool pending) {
        setProperty("eval_sleep_cover_pending", pending);
    };
    callbacks.coverReady = [this](bool ready) { setProperty("eval_sleep_cover_ready", ready); };
#endif
    sleepController = std::make_unique<SleepController>(*book, *page, *presentation, preferences,
                                                        sleepGallery, sleepEditor,
                                                        std::move(sources), std::move(callbacks));
}

kobalt::reader::Connections &Reader::radioConnections()
{
    if (!connections)
        connections = new kobalt::reader::Connections(this, services.hardware.radioControls());
    return *connections;
}

void Reader::startDeviceObservers()
{
    startClock();
    if (services.hardware.observeBluetooth)
        services.hardware.observeBluetooth(this, [this](BluetoothStatus state) {
            radioConnections().bluetoothChanged(state);
            lastBluetooth = state;
            bluetoothReported = true;
            if (menuBluetooth->setStatus(state.enabled, state.connected) && topControls->isVisible()
                && !lifecycleHidden)
                syncNavigation();
        });
    // With the Wi-Fi power saver, the host's own background requests must not
    // turn Wi-Fi back on while this book is open, for example after a wake.
    if (services.hardware.holdWifiOff)
        services.hardware.holdWifiOff(this, [this] { return !closing && wifiPowerSaverApplies(); });
    if (services.hardware.observeWifi)
        services.hardware.observeWifi(this, [this](WifiStatus state) {
            radioConnections().wifiChanged(state);
            wifiConnected = state.connected;
            lastWifi = state;
            wifiReported = true;
            if (menuWifi->setStatus(state.enabled, state.connected, state.strength)
                && topControls->isVisible() && !lifecycleHidden)
                syncNavigation();
        });
    const auto battery = services.hardware.battery();
    lowBattery = !battery.charging && !battery.fullyCharged && battery.percent >= 0
            && battery.percent <= 5;
    if (services.hardware.observeBattery) {
        services.hardware.observeBattery(this, [this] {
            const auto battery = services.hardware.battery();
            lowBattery = !battery.charging && !battery.fullyCharged && battery.percent >= 0
                    && battery.percent <= 5;
            if (lifecycleHidden)
                sleepController->updateBattery(battery, *this);
            updateBatteryIndicators(battery);
        });
    }
    // Android can suspend the app without hiding the embedded reader widget.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this] {
        observeReading();
        if (services.lifecycle.suspended())
            book->checkpointReadingHistory();
    });
}

void Reader::buildOverlay(const std::function<void(const char *)> &built)
{
    const auto step = [&built](const char *name) {
        if (built)
            built(name);
    };
    prepareControls(services.display.preparedControls, services.display, services.hardware,
                    services.integrations, orientation->automaticAvailable());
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
    overlays.attachPanels();
    ensureAppearance();
    ensureSettings();
    step("panels");
    menu->hide();
    topControls->hide();
    bottomControls->hide();
}

void Reader::tearDownOverlay()
{
    // Snapshot the widgets before any controller releases its references.
    auto overlay = overlays.teardown();
    // Stop the work whose results land in overlay widgets.
    navigationController.stopSearch();
    if (searchPanel.built()) {
        searchPanel->detach();
        searchPanel->stop();
    }
    // The results go with the search panel. rebuildOverlay() updates the
    // Return button, which keeps the passage history.
    navigationController.clearSearchReturn();
    annotation->menus.detach();
    cancelStylingSamples();
    session->cancelPagePreview();
    pageScrubber->cancel();
    seekOpen = false;
    ++imageRequest;
    restoringBrowserLookup = false;
    dictionaryWords.detach();
    ++chapterActionRequest;
    progressSync.dismissEditors();
    if (connections)
        connections->dismiss();
    // Callbacks that overlay widgets run as they hide or go.
    if (appearancePreview)
        appearancePreview->followPanel(nullptr, {});
    if (general) {
        general->stylingHidden = {};
        general->hidden = {};
        systemBeforeRebuild = general->systemPage.draft();
        general->detachSystemPage();
        controlsBeforeRebuild = general->controlsPage.draft();
        general->detachThemingPage();
        general->detachControlsPage();
        general->detachDisplay();
        stylingBeforeRebuild = general->stylingPage.draft();
        general->detachStylingPage();
        nitpicksBeforeRebuild = general->nitpicksPage.draft();
        general->detachNitpicks();
        general->detachDebug();
    }
    lightPopup->changed = {};
    pageScrubber->printedLabel = {};
    pageScrubber->cancelled = {};
    navigationController.detachControls(*pageScrubber);
    // The checkboxes go, their values stay for the next Settings.
    for (auto *check : { &hideTabLabelsOption, &softerDividersOption, &hideNonlinearOption,
                         &inpageFootnotesOption })
        check->unbind();
    // ~Navigation restores the toolbar buttons that it restyled, so it goes
    // while they are still there.
    navigation.reset();
    greetingKeyboard.reset();
    textPresets.detachPanels();

    overlay.hideAndDisconnect(this);

    // Settings and its controls.
    general = nullptr;
    settingsHideForTextSize = false;
    progressSync.detachSettings();
    settingsPages = nullptr;
    settingsError = nullptr;
    settingsPagesShown.clear();
    // Text and Layout, which ensureAppearance() builds again when they open.
    appearanceBuilt = false;
    appearanceLayout = {};
    appearancePreview = nullptr;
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
    activityController.detach();
    chapterGraph.reset();
    choices.reset();
    pinnedBookmarks = nullptr;
    pinnedButtons.clear();
    acknowledgments = nullptr;
    linkDiscovery = nullptr;
    linkDiscoveryHint = linkDiscoveryExit = nullptr;
    // The views over the page and the notices.
    bookmarkList.reset();
    wordNotice = nullptr;
    dictionaryPanel.reset();
    linkPanel.reset();
    searchPanel.reset();
    imageViewer.reset();
    busyNotice = nullptr;
    brightnessNotice = nullptr;
    annotationModeNotice = nullptr;
    annotationPopover.reset();

    overlay.destroy();
}

void Reader::buildReadingPage()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    page = new kobalt::ReadingPage(this, services.display.cancelAnimation);
    page->setLongPressDuration(pageNavigation::longPressDuration(preferences));
    page->rightClickAnnotations = services.hardware.rightClickAnnotations;
    auto &links = navigationController.links;
    links.dismissLookup = [this] { dismissLookup(); };
    links.hideReveal = [this] {
        // Reveal opens a link over the page alone. Restoring the toolbars
        // would cover the link's sheet.
        hideRevealedLinks(false);
        syncNavigation();
    };
    links.blockRotation = [this] {
        if (orientation)
            orientation->setBlocked(true);
    };
    links.hidden = [this] { return lifecycleHidden || services.lifecycle.suspended(); };
    links.replayTap = [this](QPoint point, quint32 time) { tapPage(point, time, false); };
    links.present = [this](const LinkDetails &details, QRect bounds, ui::PanelTiming &timing) {
        presentLink(details, bounds, timing);
    };
    links.updateReturn = [this] { updateLinkReturn(); };
    links.settled = [this] {
        updateOrientationBlock();
        updateLinkReturn();
    };
    layout->addWidget(page, 1);
    page->setFont(kobalt::ui::headerFooterFont());
    ui::setTreeLook(page, ui::Look().typeface(ui::Face::HeaderFooter));
    page->held = [this](QPoint point) {
        if (beginAnnotationDrag(point, -1))
            finishAnnotationDrag(false);
    };
    page->imageHeld = [this](QPoint point) {
        if (session->busy() || lifecycleHidden || closing || exitPending || exportRunning
            || annotation->saving() || services.lifecycle.suspended() || book->deviceTransition()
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
    const auto chrome = kobalt::headerfooter::select(preferences, services.display.phoneLayout);
    chromePreset = chrome.preset;
    page->chrome = chrome.layout;
}

QWidget *Reader::buildDictionaryPanel()
{
    dictionaryPanel.adopt(takeControl(services.display.preparedControls->dictionary, this,
                                      services.integrations.keyboard));
    dictionaryPanel->setSafeTop(layout()->contentsMargins().top());
    dictionaryPanel->cardSizeChanged = [this](bool expanded) { rememberReadingCardSize(expanded); };
    dictionaryPanel->setDefinitionFont(settingsDictionaryFontFace, settingsDictionaryFontSize);
    dictionaryPanel->setDefinitionAlignment(
            appearance::dictionaryTextAlignment(settingsDictionaryAlignment));
    dictionaryPanel->setWebSearchProvider(preferences.value(websearch::preference).toString());
    dictionaryPanel->setLanguage(session->state().value("language").toString());
    dictionaryPanel->dismissed = [this] { dismissDictionary(); };
    dictionaryWords.attachDictionary(
            *dictionaryPanel.built(),
            [this] { return !lifecycleHidden && !services.lifecycle.suspended() && !closing; },
            [this](bool record) { showDictionaryVisit(record); },
            [this] { showSettingsWriteError(); },
            [this](const QString &text) { showWordNotice(text); });
    dictionaryPanel->searchRequested = [this](const QString &query) { openSearch(query); };
    dictionaryPanel->webSearchAvailable = [this] {
        return services.integrations.browserAvailable();
    };
    dictionaryPanel->webSearchRequested = [this](const QUrl &url) {
        if (closing || lifecycleHidden || services.lifecycle.suspended())
            return;
        if (!services.integrations.browserAvailable()
            || !services.integrations.openBrowser(url, this, BrowserMode::Modal))
            showAnnotationError(strings::get("link_panel.browser_unavailable"),
                                strings::get("dictionary_panel.search_web"),
                                "dictionaryBrowserError");
    };
    return dictionaryPanel.built();
}

QWidget *Reader::buildLinkPanel()
{
    linkPanel.adopt(takeControl(services.display.preparedControls->link, this));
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
    navigationController.attachReturn(
            *linkReturn, [this] { openSearch({}, true); },
            [this] {
                dismissLookup();
                dismissControls();
            },
            [this] { refresh(); });
}

QWidget *Reader::buildSearchPanel()
{
    searchPanel.adopt(takeControl(services.display.preparedControls->search, this,
                                  services.integrations.keyboard));
    searchPanel.built()->pageLabel = [this](int page) {
        return session->displayPageLabel(page, secondaryNumberStyle());
    };
    navigationController.attachSearch(
            *searchPanel.built(), [this] { closeSearch(); }, [this] { return lifecycleHidden; });
    syncLocationUnits();
    return searchPanel.built();
}

QWidget *Reader::buildImageViewer()
{
    imageViewer.adopt(takeControl(services.display.preparedControls->image, this));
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
            || services.lifecycle.suspended()) {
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
        if (!isVisible() || services.lifecycle.suspended())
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
    auto *back = new ReturnButton(controls.returnLabel, topControls);
    toolbarComposition.exitAction = back;
    top->addWidget(back);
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
    controls.topActions = { controls.lightButton, controls.typeButton, controls.layoutButton,
                            controls.graphButton };
    for (auto *button :
         { controls.lightButton, controls.typeButton, controls.layoutButton, controls.graphButton,
           toolbarComposition.search, toolbarComposition.sync, toolbarComposition.bookmarks,
           toolbarComposition.annotate, toolbarComposition.formattingWarning,
           toolbarComposition.memoryLimitWarning, toolbarComposition.settings }) {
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

static void preparePanels(PreparedControls &c, const KeyboardFactory &keyboard,
                          const ReaderPanelEvents &panelEvents, bool downloadableDictionaries)
{
    auto *parent = c.holder.get();
    parent->setFont(ui::interfaceFont());
    if (!c.toolbar.panel)
        prepareToolbar(c);
    if (!c.scrubber)
        c.scrubber = new ui::PageScrubber(parent);
    if (!c.menu) {
        c.menu = new AppearanceSheet(parent);
        c.headerFooter = new HeaderFooterView(parent);
        auto layout = c.menu->controls();
        layout.headerFooter = c.headerFooter->body();
        layout.headerFooterRows = c.headerFooter->rows();
        c.appearance = makeAppearance(c.menu, layout, c.appearanceInputs);
    }
    if (!c.dictionary)
        c.dictionary = new DictionaryPanel(parent, keyboard);
    if (!c.link)
        c.link = new LinkPanel(parent);
    if (!c.search)
        c.search = new SearchPanel(parent, keyboard);
    if (!c.image)
        c.image = new ImageViewer(parent);
    if (!c.stats)
        c.stats = new ChapterGraph(parent, c.appearanceInputs.phone);
    if (!c.choices)
        c.choices = new ChoiceScreen(parent, panelEvents);
    if (!c.marks) {
        c.marks = new BookmarkList(parent, keyboard);
        prepareBookmarkWords(c, c.marks);
    }
    if (!c.selection)
        c.selection = new ui::ModalOverlay(parent);
    if (!c.settings) {
        SettingsPanelInputs inputs;
        inputs.downloadableDictionaries = downloadableDictionaries;
        inputs.animationSupport = c.animations;
        inputs.screenRefreshSupported = c.refreshSupported;
        c.settings = new SettingsPanel(parent, inputs);
        c.settings->ensurePage(SettingsPage::Display);
        c.settings->ensurePage(SettingsPage::Zen);
    }
    for (auto *child : parent->findChildren<QWidget *>())
        child->ensurePolished();
}

void prepareControls(std::shared_ptr<PreparedControls> &controls, const ReaderDisplay &display,
                     const ReaderHardware &hardware, const ReaderIntegrations &integrations,
                     bool automaticRotation, const QJsonObject *themePreferences)
{
    const auto returnLabel = display.backButtonLabel.isEmpty() ? strings::get("reader.exit")
                                                               : display.backButtonLabel;
    const AppearancePanelInputs appearance{ display.phoneLayout, hardware.pageButtons(),
                                            hardware.reverseLandscapeButtons(), automaticRotation,
                                            display.systemRotation };
    const auto animations = display.animationSupport();
    const bool refresh = bool(display.screenRefreshSupported);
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
    preparePanels(c, integrations.keyboard, display.panelEvents,
                  integrations.downloadableDictionaries);
    if (themePreferences)
        c.theme(display, hardware.brand, *themePreferences);
}

void Reader::buildToolbar()
{
    auto &prepared = *services.display.preparedControls;
    toolbarComposition = std::exchange(prepared.toolbar, ToolbarComposition{});
    topControls = toolbarComposition.panel;
    topControls->setParent(this);
    page->setRefreshControls(topControls);
    menuClock = toolbarComposition.clock;
    menuSession = static_cast<MenuSessionLabel *>(toolbarComposition.session);
    menuBattery = toolbarComposition.battery;
    menuBluetooth = toolbarComposition.bluetooth;
    menuWifi = toolbarComposition.wifi;
    topActions = std::move(prepared.topActions);
    auto *back = toolbarComposition.exitAction;
    auto *lightButton = prepared.lightButton;
    toolbarButtons = { lightButton, prepared.typeButton, prepared.layoutButton,
                       toolbarComposition.settings, prepared.graphButton };
    updateMenuStatus();
    connect(back, &QPushButton::clicked, this, [this] { close(); });
    connect(lightButton, &QPushButton::clicked, this, [this] { toggleLight(); });
    lightButton->setEnabled(services.hardware.lightAvailable());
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
            [this] { progressSync.requestManual(); });
    connect(toolbarComposition.bookmarks, &QPushButton::clicked, this, [this] { openBookmarks(); });
    connect(toolbarComposition.annotate, &QPushButton::clicked, this, [this] {
        if (annotation->mode())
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
    pageScrubber = takeControl(services.display.preparedControls->scrubber, this);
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
    navigationController.attachScrubber(
            *pageScrubber, *page,
            [this] {
                QStringList marked;
                if (features::enabled(preferences, features::Bookmarks))
                    for (const auto &bookmark : bookmarks->bookmarks())
                        marked.append(bookmark.position);
                return marked;
            },
            [this](bool jumped) {
                if (jumped)
                    flashAfterPagePreview = true;
                dismissControls();
            });
    pageScrubber->printedLabel = [this](int page) {
        return publisherPagesEnabled() ? session->navigationPrintedPage(page, false) : QString();
    };
    pageScrubber->cancelled = [this] {
        session->cancelPagePreview();
        seekOpen = false;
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
    menu = takeControl(services.display.preparedControls->menu, this);
    panels = menu->pages;
    previewLabel = menu->message;
    headerFooterView = takeControl(services.display.preparedControls->headerFooter, this);
    auto layout = menu->controls();
    layout.headerFooter = headerFooterView->body();
    layout.headerFooterRows = headerFooterView->rows();
    return layout;
}

QWidget *Reader::buildChapterGraph()
{
    chapterGraph.adopt(takeControl(services.display.preparedControls->stats, this,
                                   services.display.phoneLayout));
    chapterGraph->changed = [this] { saveSoon(); };
    chapterGraph->wordScopeRequested = [this] { openStatsWordScope(); };
    chapterGraph->denseChanged = [this](bool dense) { setDenseGraph(dense); };
    chapterGraph->setDense(preferences.value("dense_stats_chart").toBool(false));
    activityController.attach(*chapterGraph.built());
    if (navigation) {
        chapterGraph->setTopPadding(navigation->statsTopPadding());
        chapterGraph->setEdges(navigation->panelEdge());
    }
    return chapterGraph.built();
}

QWidget *Reader::buildChoices()
{
    choices.adopt(takeControl(services.display.preparedControls->choices, this));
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
    if (dictionaryWords.hasStore()) {
        wordNotice = new ui::ButtonFeedback(this);
        wordNotice->setObjectName("wordNotice");
    }
}

QWidget *Reader::buildBookmarkList()
{
    auto &marks = services.display.preparedControls->marks;
    if (marks)
        marks->parentWidget()->removeEventFilter(marks);
    bookmarkList.adopt(takeControl(marks, this, services.integrations.keyboard));
    installEventFilter(bookmarkList.built());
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
    if (dictionaryWords.hasStore()) {
        auto &prepared = *services.display.preparedControls;
        dictionaryWords.attachWords(
                *bookmarkList.built(), *std::exchange(prepared.words, nullptr),
                *std::exchange(prepared.allWords, nullptr),
                *std::exchange(prepared.wordPage, nullptr),
                [this] {
                    return DictionaryWordController::WordStyle{
                        bookFace(), settingsDictionaryFontFace, settingsDictionaryFontSize,
                        appearance::dictionaryTextAlignment(settingsDictionaryAlignment)
                    };
                },
                [this] { annotationPopover.hideIfBuilt(); },
                [this](const QString &position) { goToPassage(position); });
    }
    syncLocationUnits();
    return bookmarkList.built();
}

void Reader::buildAppearance(const kobalt::reader::AppearanceLayout &layout)
{
    auto *typeRows = layout.typeRows, *pageRows = layout.pageRows;
    auto controls = std::move(services.display.preparedControls->appearance);
    if (!controls)
        controls =
                makeAppearance(menu, layout, services.display.preparedControls->appearanceInputs);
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
    textPresets.attachSection(*appearance.presets);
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
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || pixels != settings->fontSize())
            appearanceEdit.mutate(
                    [pixels](ReaderSession &preview) { preview.style(pixels, preview.spacing()); });
    };
    connect(sizeSlider, &QSlider::valueChanged, this, [this](int value) {
        sizeSlider->valueLabel()->setText(
                strings::get("reader.text_size_value")
                        .arg(QString::number(value / 2.0, 'f', value % 2)));
    });
    opticalSizeSlider->committed = [this](int value) {
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || value != settings->opticalSize())
            appearanceEdit.mutate(
                    [value](ReaderSession &preview) { preview.setOpticalSize(value); });
    };
    connect(opticalSizeSlider, &QSlider::valueChanged, this, [this](int value) {
        opticalSizeSlider->valueLabel()->setText(
                strings::get("reader.text_size_value").arg(QString::number(value)));
    });
    weightSlider->committed = [this](int value) {
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || value != settings->thickness())
            appearanceEdit.mutate([value](ReaderSession &preview) { preview.setThickness(value); });
    };
    variableWeightSlider->committed = [this](int value) {
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || value != settings->weight())
            appearanceEdit.mutate([value](ReaderSession &preview) { preview.setWeight(value); });
    };
    connect(variableWeightSlider, &QSlider::valueChanged, this, [this](int value) {
        variableWeightSlider->valueLabel()->setText(QString::number(value));
    });
    spacingSlider->committed = [this](int value) {
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || value != settings->spacing())
            appearanceEdit.mutate(
                    [value](ReaderSession &preview) { preview.style(preview.fontSize(), value); });
    };
    marginSlider->committed = [this](int value) {
        const int pixels = kobalt::readingPixels(value);
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || pixels != settings->margin())
            appearanceEdit.mutate([pixels](ReaderSession &preview) {
                preview.style(preview.fontSize(), preview.spacing(), preview.fontFace(), pixels);
            });
    };
    verticalMarginSlider->committed = [this](int value) {
        const int pixels = kobalt::readingPixels(value);
        const auto *settings = appearanceEdit.current();
        if (appearanceEdit.queued() || pixels != settings->topMargin()
            || pixels != settings->bottomMargin())
            appearanceEdit.mutate(
                    [pixels](ReaderSession &preview) { preview.setVerticalMargins(pixels); });
    };
    for (auto *button : alignmentButtons) {
        const QString value = button->property("alignment").toString();
        connect(button, &QPushButton::clicked, this, [this, value] {
            const auto *settings = appearanceEdit.current();
            if (appearanceEdit.queued() || value != settings->alignment())
                appearanceEdit.mutate([value](ReaderSession &preview) {
                    preview.style(preview.fontSize(), preview.spacing(), preview.fontFace(),
                                  preview.margin(), value);
                });
        });
    }
    for (auto *button : hyphenButtons) {
        const QString value = button->property("hyphenation").toString();
        connect(button, &QPushButton::clicked, this, [this, value] {
            const auto *settings = appearanceEdit.current();
            if (appearanceEdit.queued() || value != settings->hyphenation())
                appearanceEdit.mutate(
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

void Reader::buildPiece(const char *operation, const std::function<QWidget *()> &build)
{
    DiagnosticOperation timing(operation);
    // As ensureAppearance() does: dark controls take their colors as they are
    // built, light ones need the full palette pass.
    const auto dark = ui::WidgetTheme::local(this);
    const bool builtInDarkTheme = themeReady && dark == ui::WidgetTheme::Mode::Dark;
    if (!builtInDarkTheme)
        ui::WidgetTheme::set(this, ui::WidgetTheme::Mode::Inherit);
    // The reading card's pointer is a sibling. Only new direct children
    // and their descendants need the reader's palette.
    const auto previous = findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly);
    auto *piece = build();
    if (!builtInDarkTheme)
        ui::WidgetTheme::set(this, dark);
    piece->hide();
    for (auto *root : findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if (!previous.contains(root))
            prepareNewWidgets(root);
    overlays.stackPiece(*this, *piece);
    placePieces(piece);
}

void Reader::ensureAppearance()
{
    if (appearanceBuilt)
        return;
    appearanceBuilt = true;
    QSet<QWidget *> before;
    for (auto *widget : findChildren<QWidget *>())
        before.insert(widget);
    const auto dark = ui::WidgetTheme::local(this);
    // In dark mode the controls can take their final colors as they are built.
    // Light mode needs the full palette pass for selection and disabled text.
    const bool builtInDarkTheme = themeReady && dark == ui::WidgetTheme::Mode::Dark;
    if (!builtInDarkTheme)
        ui::WidgetTheme::set(this, ui::WidgetTheme::Mode::Inherit);
    buildAppearance(appearanceLayout);
    if (!builtInDarkTheme)
        ui::WidgetTheme::set(this, dark);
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
    if (!services.integrations.checkForUpdate
        || !preferences.value("automatic_update_checks").toBool()
        || !(services.integrations.updateWifiConnected ? services.integrations.updateWifiConnected()
                                                       : wifiConnected))
        return;
    const auto today = localDateTime().date().toString(Qt::ISODate);
    const QString key = QStringLiteral("last_automatic_update_check");
    if (preferences.value(key).toString() == today)
        return;
    persistAppliedSetting(qt::object({ { key, preferences.value(key) } }),
                          qt::object({ { key, today } }));
    const auto channel = savedUpdateChannel();
    services.integrations.checkForUpdate(
            channel, UpdateCheckMode::Automatic,
            [guard = QPointer<Reader>(this), channel](QString version,
                                                      std::function<void()> install) {
                if (guard && install && guard->savedUpdateChannel() == channel
                    && guard->preferences.value("automatic_update_checks").toBool())
                    guard->showUpdateOffer(version, std::move(install));
            });
}

void Reader::buildSettings(QWidget *parent)
{
    kobalt::reader::SettingsPanelInputs settingsInputs;
    settingsInputs.window = this;
    settingsInputs.checkForUpdate = services.integrations.checkForUpdate;
    settingsInputs.updateChannel = updatePreferencesFor(
            [this] { return preferences; },
            [this](QString key, QJsonValue value) {
                persistAppliedSetting(qt::object({ { key, preferences.value(key) } }),
                                      qt::object({ { key, value } }));
            });
    settingsInputs.keyboard = services.integrations.keyboard;
    settingsInputs.downloadableDictionaries = services.integrations.downloadableDictionaries;
    settingsInputs.animationSupport = services.display.animationSupport();
    settingsInputs.screenRefreshSupported = bool(services.display.screenRefreshSupported);
    settingsInputs.strongPageTurnRefreshSupported =
            bool(services.display.strongPageTurnRefreshSupported);
    settingsInputs.lightSupported = services.hardware.lightAvailable();
    settingsInputs.screenBrightness = light->hasSystemBrightness();
    settingsInputs.showNativeReaderOptions = services.integrations.showNativeReaderOptions;
    settingsInputs.warmthSupported = warmthSupported;
    settingsInputs.sleepScreenSupported = presentation->supportsSleepScreen();
    settingsInputs.automaticBookOpeningSupported = services.integrations.automaticBookOpening
            && services.integrations.setAutomaticBookOpening;
    settingsInputs.standaloneModeSupported =
            services.integrations.standaloneMode && services.integrations.setStandaloneMode;
    settingsInputs.standaloneModeActive = services.integrations.standaloneModeActive;
    settingsInputs.wifiPowerSaverSupported = bool(services.hardware.turnOffWifi);
    settingsInputs.colorDisplay = hasColorDisplay();
    settingsInputs.colorSchemes = hasColorSchemes();
    settingsInputs.brand = services.hardware.brand;
    settingsInputs.readerStandbySupported = services.lifecycle.readerStandbySupported;
    settingsInputs.debugProgressAvailable = bool(services.diagnostics.simulateProgress);
    settingsInputs.radioSimulation = services.diagnostics.simulatedRadios
            && services.diagnostics.simulateRadios && services.diagnostics.slowRadioChanges
            && services.diagnostics.setSlowRadioChanges;
    auto *settings =
            takeControl(services.display.preparedControls->settings, parent, settingsInputs);
    general = settings;
    settings->controlsPage.setDraft(controlsBeforeRebuild);
    settings->stylingPage.setDraft(stylingBeforeRebuild);
    settings->systemPage.setDraft(systemBeforeRebuild);
    textPresets.attachSettings(*settings);
    progressSync.attachSettings(*settings);
    settings->nitpicksPage.setDraft(nitpicksBeforeRebuild);
    settingsInputs.bindKosync = [this](KosyncPage &page) { progressSync.attachPage(page); };
    settingsInputs.acknowledgmentsRequested = [this] { openAcknowledgments(); };
    settingsInputs.debugProgressRequested = [this] { showProgressDebug(); };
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
    settings->showDictionaries(
            services.integrations.downloadableDictionaries
            && !(services.display.devicePreview && services.display.devicePreview()));
    settings->systemPage.showPowerManagement(wifiPowerSaverVisible());
    settings->stylingRequested = [this](SettingsPanel::AdvancedText feature) {
        renderStylingSamples(int(feature));
    };
    settings->stylingHidden = [this] { cancelStylingSamples(); };
    // Every Settings sheet gets the reader's text refresh and stays above
    // the panels; see overlayInventory(). The application event filter already sees
    // its input.
    settings->sheetShown = [this](ui::ModalOverlay *sheet) {
        settingsSheet = sheet;
        for (auto *widget : sheet->findChildren<QWidget *>())
            textRefresh(widget);
        textRefresh(sheet);
        overlays.raisePopups();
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
    settingsInputs.bindSystem = [this, settings](SystemPage &page) {
        page.bindChoices(*settings, [this] { showSettingsFonts(); });
        page.showPowerManagement(wifiPowerSaverVisible());
        page.showDictionaryOptions(dictionaryWords.hasStore(),
                                   services.integrations.browserAvailable());
        page.actions.sleepScreen = [this] { openSleepScreen(); };
        page.actions.sessionTimeout = [this] { openSessionTimeout(); };
        settings->automaticOpeningChosen = [this](bool enabled) { applyAutomaticOpening(enabled); };
        settings->standaloneModeChosen = [this](bool enabled) { applyStandaloneMode(enabled); };
    };
    settingsInputs.bindControls = [this](ControlsPage &controls) {
        controls.requested = [this](ControlsPage::Row row) { openControl(row); };
        controls.updateButtonControls(buttonControls(), preferences);
    };
    settingsInputs.bindStyling = [this, settings](StylingPage &page) {
        page.bindContent(hideNonlinearOption, inpageFootnotesOption);
        page.requested = [this, settings](StylingPage::Feature feature) {
            settings->stylingPage.openChoice(*settings, feature, session->alignment());
        };
        page.changed = [this](int unchanged) { showAdvancedText(unchanged); };
    };
    settingsInputs.bindDisplay = [this, settings](DisplayPage &page) {
        DisplayPage::Actions actions;
        actions.textSizeRequested = [this] { openTextSizeDialog(false); };
        actions.refreshRequested = [this] { openScreenRefresh(); };
        actions.darkChanged = [this](bool enabled) { applyDarkMode(enabled); };
        actions.boldChanged = [this](bool enabled) { applyBoldReading(enabled); };
        actions.columnsRequested = [this, settings] {
            settings->showColumns(settingsLandscapeColumns, settingsChapterSpread,
                                  settingsColumnSpacing,
                                  [this](bool landscape, bool chapters, int spacing) {
                                      settingsLandscapeColumns = landscape;
                                      settingsChapterSpread = chapters;
                                      settingsColumnSpacing = spacing;
                                      showSettingsPage(SettingsPage::Display);
                                  });
        };
        page.bind(this, { darkOption, animationOption, zenModeOption, bionicOption },
                  std::move(actions));
    };
    settingsInputs.defaults.newBookTextRequested = [this] { textPresets.openNewBookText(); };
    settingsInputs.defaults.fontRequested = [this](const QString &key) { openSettingsFont(key); };
    settingsInputs.defaults.restoreConfirmed = [this](DefaultsPage::Restore which) {
        switch (which) {
        case DefaultsPage::Restore::Book:
            restoringBook = true;
            break;
        case DefaultsPage::Restore::Appearance:
            restoreAppearanceDraft();
            break;
        case DefaultsPage::Restore::Presets:
            restoringPresets = true;
            break;
        }
    };
    settingsInputs.bindDictionaries = [this](DictionariesPage &page) {
        dictionaryWords.attachSettings(page, session->state().value("language").toString(),
                                       services.integrations.syncNetwork,
                                       services.integrations.dictionaryWifiFallback);
    };
    settingsInputs.bindDebug = [this](DebugPage &page) {
        page.bind(book->paths(), services.diagnostics, radioConnections(),
                  [this](bool allBooks) { askCacheEviction(allBooks); });
    };
    settingsInputs.bindTheming = [this](ThemingPage &theming) {
        theming.bindOptions(hideTabLabelsOption, softerDividersOption,
                            services.display.phoneLayout);
        theming.requested = [this](ThemingPage::Row row) { openThemingChoice(row); };
    };
    settingsInputs.zenDarkChanged = [this](bool on) {
        darkOption.set(on);
        applyDarkMode(on);
    };
    // Zen mode's settings page opens the Light panel as the Light tab would.
    settingsInputs.zenLightRequested = [this] { toggleLight(); };
    settingsInputs.zenLeft = [this] {
        zenModeOption.set(false);
        requestFlash("zen-leave");
    };
    auto &nitpicks = settingsInputs.nitpicks;
    nitpicks.menuGesture = [this] { openMenuGesture(); };
    nitpicks.swipeLimits = [this] { openSwipeLimits(); };
    nitpicks.refreshStrength = [this] { openPageTurnRefreshStrength(); };
    settings->bindReader(settingsInputs,
                         [this](SettingsPage section) { showSettingsPage(section); });
}

void Reader::openAcknowledgments()
{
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
}

void Reader::buildNoticeTimers()
{
    rotationTimer.setObjectName("rotationPlaceholderTimer");
    rotationTimer.setSingleShot(true);
    rotationTimer.setTimerType(Qt::PreciseTimer);
    rotationTimer.setInterval(1000);
    connect(&rotationTimer, &QTimer::timeout, this, [this] { presentRotation(); });
    resizeTimer.setObjectName("viewportResizeTimer");
    resizeTimer.setSingleShot(true);
    resizeTimer.setInterval(100);
    connect(&resizeTimer, &QTimer::timeout, this, [this] {
        if (!lifecycleHidden && !services.lifecycle.suspended() && !exitPending)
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
        if (lightFeedbackLevel < 0 || !takesInput() || book->deviceTransition()
            || annotation->mode() || session->busy() || sheetOpen() || topControls->isVisible()
            || dictionaryPanel.shown() || searchPanel.shown() || linksActive()
            || dictionaryWords.lookupPending() || positionPromptOpen() || lightPopup->isVisible())
            return;
        brightnessNotice->setLevel(gestureWarmth, lightFeedbackLevel);
        brightnessNotice->show();
        brightnessNotice->raise();
        if (!lightGestureActive)
            brightnessHide.start();
    });
    page->lightStarted = [this](bool warmth) {
        if (annotation->mode() || !isVisible() || services.lifecycle.suspended()
            || book->deviceTransition() || this->session->busy() || appearanceEdit.preview()
            || settingsVisible() || topControls->isVisible() || choices.shown()
            || dictionaryPanel.shown() || searchPanel.shown() || linksActive()
            || dictionaryWords.lookupPending() || syncDialog || progressSync.dialog()
            || finishDialog || appearanceEdit.applyingText() || lightPopup->isVisible()
            || exitPending)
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
        if (!usesAnnotationToggle() || annotation->saving() || !isEnabled() || !isVisible()
            || lifecycleHidden || closing || exitPending || exportRunning
            || services.lifecycle.suspended() || book->deviceTransition() || session->busy()
            || appearanceEdit.panelOpen() || appearanceEdit.applying() || settingsVisible()
            || choices.shown() || topControls->isVisible() || revealingLinks
            || dictionaryPanel.shown() || searchPanel.shown() || linksActive()
            || dictionaryWords.lookupPending() || acknowledgmentsVisible() || bookmarkList.shown()
            || lightPopup->isVisible() || chapterGraph.shown() || !highlights->writable()) {
            return;
        }
        const auto *modal = QApplication::activeModalWidget();
        if (modal && modal != this) {
            return;
        }
        if (overlays.inputBarrier())
            return;
        toolbarComposition.annotate->click();
    };
    page->swiped = [this](int direction) {
        if (!annotation->mode()
            && !pageNavigation::swipes(
                    pageNavigation::mode(preferences, services.hardware.pageButtons()))) {
            return;
        }
        if (dictionaryPanel.shown()) {
            dismissLookup();
            clearAnnotationDraft();
        }
        if (revealingLinks || searchPanel.shown() || linksActive()
            || dictionaryWords.lookupPending() || appearanceEdit.preview() || settingsVisible()
            || choices.shown() || topControls->isVisible())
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
    if (services.display.einkRefreshPreview && services.display.einkRefreshPreview()
        && page->deferSweepInput(
                [this, point, sourceTime, checkLinks] { tapPage(point, sourceTime, checkLinks); }))
        return;
    const QPoint bodyPoint = point - QPoint(0, page->topHeight());
    if (!topControls->isVisible() && !annotation->draft.range().start.isEmpty()
        && page->annotationContains(bodyPoint)) {
        annotationTap(bodyPoint);
        return;
    }
    if (dictionaryPanel.shown()) {
        dismissDictionary();
        return;
    }
    if (!annotation->draft.range().start.isEmpty() && !topControls->isVisible())
        dismissLookup(true);
    const qreal x = qreal(point.x()) / qMax(1, page->width());
    if (searchPanel.shown() || linksActive() || dictionaryWords.lookupPending()) {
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
    const bool devicePreview = services.display.devicePreview && services.display.devicePreview();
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
    if (!annotation->mode() && point.y() >= page->topHeight()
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
    if (!pageNavigation::taps(pageNavigation::mode(preferences, services.hardware.pageButtons()))) {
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
    const auto *settings = appearanceEdit.current();
    diagnostic("font-picker-open", {}, false);
    QVector<Choice> items{ { strings::get("reader.publisher_fonts"), QString(), "fontChoice0",
                             strings::get("reader.recommended_fonts") } };
    pickerNativeFamilies = services.display.fontFamilies();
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
    if (!services.display.phoneLayout) {
        // Registration reads only metadata. The slot's Aa loads its face when drawn.
        registerPickerFonts(defaultFace);
        items.append(slot);
    }
    choices->defaultRequested = [this](const QString &face, bool instructions) {
        showFontDefaultDialog(face, instructions);
    };
    choices->selected = [this](const QString &face) {
        const auto *current = appearanceEdit.current();
        if (!appearanceEdit.queued() && face == current->fontFace())
            return;
        diagnostic("font-preview-request", {}, false);
        appearanceEdit.mutate([this, face](ReaderSession &preview) {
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
