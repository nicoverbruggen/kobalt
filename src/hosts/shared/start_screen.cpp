#include "start_screen.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "app/about/update_settings_modal.h"
#include "app/reader/settings/interface_style.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "app/library/library_view.h"
#include "app/library/library_settings.h"
#include "library/library_store.h"
#include "model/appearance.h"
#include "reading/appearance_settings.h"
#include "settings/preferences.h"
#include "settings/features.h"
#include "canvas.h"
#include "app/reader/window/opening.h"
#include "engine/types.h"
#include "engine/interface_fonts.h"
#include "reading/opening_timing.h"
#include "reading/rendering_mode.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"
#include "support/strings.h"
#include "app/messages/recovery_message.h"
#include "storage/reader_storage.h"
#include "storage/saved_words.h"
#include "storage/record_writer.h"
#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QImage>
#include <QResizeEvent>
#include <QTimer>
#include <QVBoxLayout>

namespace kobalt::shell {
StartScreen::StartScreen(PresentationFactory presentation, library::Store &store,
                         std::function<qreal()> textScale, QWidget *parent, QString fixedBookFolder,
                         QGraphicsItem::CacheMode proxyCache, QStringList providerIds,
                         InitialPage initial)
    : QStackedWidget(parent),
      presentation(std::move(presentation)),
      store(store),
      textScale(std::move(textScale)),
      fixedBookFolder(std::move(fixedBookFolder)),
      proxyCache(proxyCache),
      providerIds(std::move(providerIds))
{
    setObjectName("androidStart");
    qApp->installEventFilter(this);
    // Keep an empty page behind the loader so a held frame can delay its
    // reveal. A direct book launch does not need the shelf or its covers.
    canvas = new WidgetCanvas(this, proxyCache);
    canvas->setObjectName("androidLibraryCanvas");
    canvas->viewportResized = [this] { fitLibrary(); };
    addWidget(canvas);
    if (initial == InitialPage::Library)
        showLibrary();
    store.changed = [this](library::Store::Change change) {
        if (view)
            view->refresh(this->store.scanning(), this->store.found(),
                          change != library::Store::Change::Scan);
        if (change == library::Store::Change::Books)
            emit booksChanged();
    };
}

bool StartScreen::dismissModal()
{
    return libraryShown() && view->dismiss();
}

void StartScreen::buildLibrary()
{
    if (view)
        return;
    // The library uses the reader's controls, which are sized in device
    // pixels. Its canvas maps them onto this logical-pixel window.
    // Views read sizes while they are built; see applyTextSize.
    builtTextScale = ui::textScale();
    view = new library::LibraryView(
            store.index(), [this](const QString &name) { return store.coverPath(name); }, nullptr,
            fixedBookFolder);
    // Complete the subtree before embedding it; proxy resize can disable new children.
    canvas->setContent(view);
    view->openBook = [this](const QString &key) { emit bookRequested(key); };
    view->openPassage = [this](const QString &key, const SavedWord &word) {
        emit passageRequested(key, word.position, word.fingerprint);
    };
    view->setWordsDirectory(store.profileDirectory());
    view->addFolder = [this] { emit addFolderRequested(); };
    view->openFile = [this] { emit libraryOpenRequested(); };
    view->rescan = [this] {
        if (libraryRescanAction)
            libraryRescanAction();
        else
            store.scan();
    };
    view->removeFolder = [this](const QString &key) { emit removeFolderRequested(key); };
    view->removeBook = [this](const QString &key) { emit removeBookRequested(key); };
    view->markBook = [this](const QString &key, library::Book::Mark mark) {
        if (mark == library::Book::Mark::Unread)
            emit markUnreadRequested(key);
        else
            store.setMark(key, mark);
    };
    view->createSettings = [this] {
        auto host = controller ? controller->libraryServices(view->size()) : ReaderHostServices{};
        if (keyboard)
            host.integrations.keyboard = keyboard;
        const auto inputs = controller ? controller->fontInputs() : EngineFontInputs{};
        auto dictionary = host.integrations.dictionary;
        auto *settings = new library::LibrarySettings(
                *view, std::move(host), inputs,
                storage::Paths{ store.profileDirectory() }.syncAccount());
        settings->dictionaryManager = [this, dictionary] {
            if (!dictionaryDownloads)
                dictionaryDownloads = std::make_unique<DictionaryManager>(
                        store.profileDirectory() + "/dictionaries", dictionary());
            return dictionaryDownloads.get();
        };
        settings->save = [this, inputs](const QJsonObject &before, const QJsonObject &after,
                                        std::function<void(bool)> done) {
            if (!preferenceWrites)
                preferenceWrites = std::make_unique<storage::RecordWriter>(
                        storage::RecordWriter::Delivery::All);
            const auto path = preferencesPath();
            auto saved = std::make_shared<QJsonObject>();
            preferenceWrites->post(
                    [path, before, after, saved] {
                        if (!storage::updatePreferences(path, before, after))
                            return false;
                        const auto updated = storage::readPreferencesOnly(path);
                        if (updated.status != storage::ReadStatus::Ok)
                            return false;
                        *saved = appearance::readerPreferences(updated.object, {});
                        return true;
                    },
                    [this, saved, done, inputs](bool ok) {
                        qt::invoke(
                                this,
                                [this, saved, done, inputs, ok] {
                                    done(ok);
                                    if (ok)
                                        applyLibraryTheme(*saved, inputs, libraryColorSchemes);
                                },
                                Qt::QueuedConnection);
                    });
        };
        return settings;
    };
    view->settingsChanged = [this](const library::Settings &settings) {
        store.setSettings(settings);
    };
    store.coverAdded = [this](const library::Book &book, const QImage &image) {
        view->cacheCover(book, image);
    };
    view->singleBooksAreCopies = singleBooksAreCopies;
    view->resourceFolderLabels = resourceFolderLabels;
    view->chooseResourceFolder = chooseResourceFolder;
    view->exitApp = libraryExitAction;
    view->exitToHome = exitDestination == Destination::Home;
    view->openPocketBookIntegration = openPocketBookIntegration;
    view->transfer = transfer;
    view->providerIds = providerIds;
    view->checkForUpdate = updateCheck;
    view->updatePreference = updatePreference;
    view->setKeyboardFactory(keyboard);
    view->setProperty("kobalt_icon_style", property("kobalt_icon_style"));
    view->setProperty("kobalt_palette", property("kobalt_palette"));
    view->setProperty(ui::softerDividersProperty, ui::softerDividers(this));
    if (hasReaderPreferences) {
        view->setReaderPreferences(readerPreferences);
        view->setFont(ui::interfaceFont());
    }
    view->setDark(dark);
    if (hasReaderPreferences) {
        ui::WidgetTheme::setDark(canvas, dark);
        ui::applyReaderPalette(canvas, view->palette());
    }
    view->show();
    if (hostScaled)
        setLibraryScale(scale.pixels, scale.scale, scale.nativePixels, scale.rasterScale,
                        scale.topInset);
    else
        fitLibrary();
}

void StartScreen::applyTextSize()
{
    ui::setLargeText(textScale ? textScale() : 1);
    // The reader saves the migration when it opens.
    auto sizePreferences = readerPreferences;
    appearance::migrateSlightlyLargerText(sizePreferences, ui::platformTextScale());
    ui::setInterfaceTextSize(appearance::interfaceTextSize(sizePreferences));
    if (!view || ui::textScale() == builtTextScale)
        return;
    // The old view can be running one of its own callbacks, such as a menu
    // action that reports an error, so it is deleted later. Hiding it first
    // also hides its keyboard.
    const auto preferences = view->readerPreferences();
    view->hide();
    if (auto *proxy = view->graphicsProxyWidget()) {
        canvas->scene()->removeItem(proxy);
        proxy->deleteLater();
    } else {
        view->deleteLater();
    }
    view = nullptr;
    buildLibrary();
    view->setReaderPreferences(preferences);
    if (store.scanning())
        view->setScanning(true, store.found());
    // The old view took the notice with it.
    showRecoveryNotice();
}

void StartScreen::setResourceFolders(std::function<QStringList()> labels,
                                     std::function<void(int, bool)> choose)
{
    resourceFolderLabels = std::move(labels);
    chooseResourceFolder = std::move(choose);
    if (view) {
        view->resourceFolderLabels = resourceFolderLabels;
        view->chooseResourceFolder = chooseResourceFolder;
    }
}

void StartScreen::setKeyboardFactory(KeyboardFactory factory)
{
    keyboard = std::move(factory);
    if (view)
        view->setKeyboardFactory(keyboard);
}

void StartScreen::setUpdates(CheckForUpdate check, UpdateChannelPreference preference)
{
    updateCheck = std::move(check);
    updatePreference = std::move(preference);
    if (view) {
        view->checkForUpdate = updateCheck;
        view->updatePreference = updatePreference;
    }
}

void StartScreen::setUpdates(CheckForUpdate check)
{
    if (!preferenceWrites)
        preferenceWrites =
                std::make_unique<storage::RecordWriter>(storage::RecordWriter::Delivery::All);
    setUpdates(std::move(check),
               updatePreferencesFor([this] { return library()->readerPreferences(); },
                                    [this](const QString &key, const QJsonValue &value) {
                                        saveUpdatePreference(key, value);
                                    }));
}

QString StartScreen::preferencesPath() const
{
    // Packaged readers can use a different file name in the same profile.
    return controller ? controller->preferencesPath()
                      : storage::Paths{ store.profileDirectory() }.preferences();
}

void StartScreen::saveUpdatePreference(const QString &key, const QJsonValue &value)
{
    auto preferences = library()->readerPreferences();
    auto &edit = updateEdits[key];
    if (edit.pending++ == 0)
        edit.confirmed = preferences.value(key);
    preferences.insert(key, value);
    library()->setReaderPreferences(preferences);
    const auto path = preferencesPath();
    preferenceWrites->post(
            [path, key, value] {
                return storage::updatePreferences(path, {}, qt::object({ { key, value } }));
            },
            [this, key, value](bool ok) {
                qt::invoke(
                        this,
                        [this, key, value, ok] {
                            // Delivery::All completes in order. Only the last edit can roll back the UI.
                            auto &completed = updateEdits[key];
                            if (ok)
                                completed.confirmed = value;
                            if (--completed.pending)
                                return;
                            const auto confirmed = updateEdits.take(key).confirmed;
                            if (ok)
                                return;
                            auto cached = library()->readerPreferences();
                            if (cached.value(key) == value) {
                                cached.insert(key, confirmed);
                                library()->setReaderPreferences(cached);
                            }
                            library()->showNotice(strings::get("about.manage_updates"),
                                                  strings::get("about.update_save_failed"));
                        },
                        Qt::QueuedConnection);
            });
}

void StartScreen::setLibraryRescanAction(std::function<void()> action)
{
    libraryRescanAction = std::move(action);
}

void StartScreen::setTransferAction(library::TransferAction action)
{
    transfer = std::move(action);
    if (view)
        view->transfer = transfer;
}

void StartScreen::setLibraryExitAction(std::function<void()> action,
                                       std::function<void()> openIntegration,
                                       Destination destination)
{
    libraryExitAction = std::move(action);
    openPocketBookIntegration = std::move(openIntegration);
    exitDestination = destination;
    if (view) {
        view->exitApp = libraryExitAction;
        view->exitToHome = exitDestination == Destination::Home;
        view->openPocketBookIntegration = openPocketBookIntegration;
    }
}

library::LibraryView *StartScreen::library()
{
    buildLibrary();
    return view;
}

WidgetCanvas *StartScreen::libraryCanvas()
{
    buildLibrary();
    return canvas;
}

void StartScreen::setLibrarySystemBarBorders(bool visible)
{
    buildLibrary();
    const int width = visible
            ? qMax(1, qRound(int(ui::metrics::control::border) / qt::pixelRatio(canvas)))
            : 0;
    canvas->setEdgeRules(width);
    ui::applyReaderPalette(canvas, view->palette());
}

void StartScreen::showLibrary()
{
    // The setting can change while a book is open or the app is in the
    // background. The first library is built at the current setting too.
    applyTextSize();
    buildLibrary();
    setCurrentWidget(canvas);
    releaseOpening();
    fitLibrary();
    view->refresh(store.scanning(), store.found(), false);
    if (showProfileProblem())
        return;
    if (store.available())
        showRecoveryNotice();
    else
        view->showNotice(strings::get("opening.failed"),
                         strings::get("error.saved_data_unavailable"));
}

void StartScreen::showRecoveryNotice()
{
    if (!controller || controller->problem() != storage::ProfileRecovery::Problem::None
        || !libraryShown() || controller->recoveryNotice().message.isEmpty())
        return;
    const auto notice = controller->recoveryNotice();
    view->showNotice(notice.title, notice.message, [this] {
        if (controller)
            controller->setRecoveryNotice({});
    });
}

bool StartScreen::showProfileProblem()
{
    using Problem = storage::ProfileRecovery::Problem;
    if (!controller || controller->problem() == Problem::None)
        return false;
    const auto title = profileProblemTitle(controller->problem());
    const auto message = profileProblemMessage(controller->problem());
    view->showNotice(title, message);
    return true;
}

void StartScreen::showLibraryError(const QString &error)
{
    showLibrary();
    if (!controller || controller->problem() == storage::ProfileRecovery::Problem::None)
        // The error can cover the recovery notice. Show that one next.
        view->showNotice(strings::get("opening.failed"), error, [this] { showRecoveryNotice(); });
}

void StartScreen::setSingleBooksAreCopies(bool value)
{
    singleBooksAreCopies = value;
    if (view)
        view->singleBooksAreCopies = value;
}

bool StartScreen::libraryShown() const
{
    return view && !openingSurface && currentWidget() == canvas;
}

// External launches bypass the Library menu, even while Settings is saving.
void StartScreen::finishSettingsForOpen(std::function<void(bool)> ready)
{
    if (libraryShown())
        view->finishSettingsForOpen(this, std::move(ready));
    else
        ready(true);
}

void StartScreen::setReaderPreferences(const QJsonObject &preferences)
{
    readerPreferences = preferences;
    hasReaderPreferences = true;
    if (view)
        view->setReaderPreferences(preferences);
}

void StartScreen::applyLibraryTheme(const QJsonObject &preferences, const EngineFontInputs &inputs,
                                    bool colorSchemes)
{
    libraryColorSchemes = colorSchemes;
    setReaderPreferences(preferences);
    setProperty(ui::softerDividersProperty,
                preferences.value(appearance::softerDividersKey).toBool());
    applyTextSize();
    const auto style = reader::savedInterfaceStyle(preferences);
    QString mainFace, monoFace;
    const auto mono = preferences.value("ui_mono_font_face").toString();
    QStringList wordsFamilies;
    if (features::enabled(preferences, features::Words)) {
        wordsFamilies = { preferences.value("default_font_face").toString(),
                          preferences.value("dictionary_font_face").toString() };
        wordsFamilies.removeAll(QString());
        wordsFamilies.removeAll(QString::fromLatin1(defaultFontFace));
    }
    if (!style.mainFace.isEmpty() || !mono.isEmpty() || !wordsFamilies.isEmpty()) {
        for (const auto &font : discoverInterfaceFonts(inputs)) {
            // Only interface families are kept in memory. My Words uses the
            // reading and dictionary faces, including their emphasis styles.
            const bool interface = (font.family == style.mainFace || font.family == mono)
                    && fitsInterfaceFont(font);
            if (!interface && !wordsFamilies.contains(font.family))
                continue;
            for (const auto &file : font.files)
                ui::registerPrivateInterfaceFont(file, font.family);
            if (interface && font.family == style.mainFace)
                mainFace = font.family;
            if (interface && font.family == mono)
                monoFace = font.family;
        }
    }
    ui::keepPrivateInterfaceFamilies({ mainFace, monoFace });
    ui::setInterfaceFontFamily(mainFace);
    ui::setInterfaceMonoFontFamily(monoFace);
    ui::setInterfaceAddedWeight(preferences.value("ui_added_weight").toInt());
    setProperty("kobalt_icon_style", int(style.icons));
    if (view) {
        view->setProperty("kobalt_icon_style", int(style.icons));
        view->setFont(ui::interfaceFont());
    }
    setDark(preferences.value("dark_mode").toBool(), colorSchemes ? style.palette : QString());
    emit libraryThemeApplied(dark);
}

void StartScreen::setDark(bool value, const QString &paletteId)
{
    dark = value;
    setProperty("kobalt_palette", paletteId);
    ui::WidgetTheme::setDark(this, dark);
    const bool softer = ui::softerDividers(this);
    ui::applyReaderPalette(this, ui::readerPalette(palette(), dark, paletteId, softer));
    if (view) {
        view->setProperty("kobalt_palette", paletteId);
        view->setProperty(ui::softerDividersProperty, softer);
        view->setDark(dark);
        ui::WidgetTheme::setDark(canvas, dark);
        ui::applyReaderPalette(canvas, view->palette());
    }
}

void StartScreen::fitLibrary()
{
    if (canvas && !hostScaled)
        canvas->fitContent();
}

void StartScreen::setLibraryScale(QSize pixels, qreal factor, bool nativePixels, qreal rasterScale,
                                  int topInset)
{
    hostScaled = true;
    scale = { pixels, factor, rasterScale, nativePixels, topInset };
    fitOpening();
    if (!view)
        return;
    view->setGeometry(0, topInset, pixels.width(), pixels.height() - topInset);
    canvas->setNativePixels(nativePixels);
    canvas->setRasterScale(rasterScale);
    canvas->setTransform(QTransform::fromScale(factor, factor));
    canvas->setSceneRect(QRectF(QPointF(), pixels));
}

// The opening screen uses the same device pixels and scale as the Library.
// Without a host scale it fills the screen's own pixels, as on Android.
void StartScreen::fitOpening()
{
    if (!openingSurface)
        return;
    if (!hostScaled) {
        openingSurface->fitContent();
        return;
    }
    if (openingSurface->content)
        openingSurface->content->resize(scale.pixels);
    openingSurface->setNativePixels(scale.nativePixels);
    openingSurface->setRasterScale(scale.rasterScale);
    openingSurface->setTransform(QTransform::fromScale(scale.scale, scale.scale));
    openingSurface->setSceneRect(QRectF(QPointF(), scale.pixels));
}

void StartScreen::resizeEvent(QResizeEvent *event)
{
    QStackedWidget::resizeEvent(event);
    fitLibrary();
    fitOpening();
}

bool StartScreen::eventFilter(QObject *object, QEvent *event)
{
    if (view && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
        auto *widget = qobject_cast<QWidget *>(object);
        if (widget && (widget == view || view->isAncestorOf(widget)))
            deferChildUpdateRepair(this, libraryRepairPending, [this] { return view; });
    }
    return QStackedWidget::eventFilter(object, event);
}

StartScreen::~StartScreen()
{
    qApp->removeEventFilter(this);
    store.coverAdded = {};
    store.changed = {};
}

namespace {
QWidget *openingContent(bool dark, const QVariant &palette)
{
    // A parentless QDialog can become a native Android window before proxy
    // embedding, applying Android's pixel ratio to the scene dimensions again.
    auto *content = new QWidget;
    ui::WidgetTheme::setDark(content, dark);
    content->setProperty("kobalt_palette", palette);
    auto *body = new QVBoxLayout(content);
    body->setContentsMargins(0, 0, 0, 0);
    return content;
}
} // namespace

void StartScreen::bindOpening(ReaderLifecycleController &controller, std::function<void()> cancel)
{
    this->controller = &controller;
    // The Library can be on screen before the host has a controller for it.
    if (libraryShown() && !showProfileProblem())
        showRecoveryNotice();
    connect(&controller, &ReaderLifecycleController::databaseReplaced, &store,
            &library::Store::profileReset, Qt::UniqueConnection);
    connect(&controller, &ReaderLifecycleController::openingProgress, this,
            &StartScreen::setProgress);
    connect(&controller, &ReaderLifecycleController::openingCover, this, &StartScreen::setCover);
    connect(&controller, &ReaderLifecycleController::reopeningBook, this,
            &StartScreen::setReopening);
    if (cancel)
        connect(this, &StartScreen::openingCancelled, &controller, std::move(cancel));
    else
        connect(this, &StartScreen::openingCancelled, &controller,
                &ReaderLifecycleController::close);
}

void StartScreen::showOpening(const QString &bookKey, Origin origin)
{
    QElapsedTimer elapsed;
    elapsed.start();
    const auto state = QGuiApplication::applicationState();
    const bool delay = origin == Origin::HeldFrame
            || (origin == Origin::Library && isVisible() && libraryShown()
                && state != Qt::ApplicationHidden && state != Qt::ApplicationSuspended);
    releaseOpening();
    // A book can open over the Library before the user has read the notice.
    // The reader shows it then.
    if (view)
        view->withdrawNotice();
    delayedOpening = delay;
    layingOut = false;
    openingPercent = 0;
    // A book launch can refresh preferences while the Library is hidden.
    auto preferences = view ? view->readerPreferences() : readerPreferences;
    const bool openingDark = preferences.value("dark_mode").toBool(dark);
    auto *content = openingContent(openingDark, property("kobalt_palette"));
    const bool logoOnly = origin == Origin::Splash;
    opening = createEmbeddedOpening(content, presentation, delay || logoOnly, !logoOnly);
    const bool splash = logoOnly
            || (delay
                && renderingMode::effective(renderingMode::fromPreferences(preferences))
                        != renderingMode::Mode::Accurate);
    showOpeningCover = !splash && preferences.value("show_opening_cover").toBool(true);
    if (view)
        thumbnail = view->cachedCover(bookKey, showOpeningCover);
    if (!thumbnail.isNull() && showOpeningCover)
        opening->setCover(thumbnail);
    openingSurface = new WidgetCanvas(this, proxyCache);
    // The host can destroy the loader in its cancellation handler. Leave the
    // button event first. Replacing the surface drops this queued request.
    connect(
            opening->window(), &QDialog::rejected, openingSurface,
            [this] { emit openingCancelled(); }, Qt::QueuedConnection);
    openingSurface->setObjectName("androidOpeningCanvas");
    content->layout()->addWidget(opening->window());
    openingSurface->setContent(content);
    openingSurface->viewportResized = [this] { fitOpening(); };
    addWidget(openingSurface);
    if (!delay) {
        presentOpening();
        return;
    }

    // Replacing or closing this request also destroys its timer.
    canvas->setInteractive(false);
    auto *timer = new QTimer(openingSurface);
    timer->setSingleShot(true);
    timer->setTimerType(Qt::PreciseTimer);
    if (!preferences.value("dark_mode").isBool())
        preferences["dark_mode"] = openingDark;
    connect(timer, &QTimer::timeout, openingSurface, [this, timer, elapsed, splash, preferences] {
        const auto now = elapsed.elapsed();
        const int remaining = openingScreenDelay(splash, layingOut, now, now);
        if (remaining > 0) {
            timer->start(remaining);
            return;
        }
        const int progress = openingProgressDelay(now);
        if (progress)
            timer->start(progress);
        if (!splash || !progress) {
            opening->prepareControls(preferences,
                                     progress ? OpeningControls::Waiting : OpeningControls::Slow);
            opening->setProgress(openingPercent);
        }
        if (currentWidget() != openingSurface) {
            presentOpening();
            emit openingPresented();
        }
    });
    const auto now = elapsed.elapsed();
    timer->start(openingScreenDelay(splash, false, now, now));
}

void StartScreen::presentOpening()
{
    setCurrentWidget(openingSurface);
    fitOpening();
}

void StartScreen::whenOpeningReady(std::function<void()> callback)
{
    if (delayedOpening)
        callback();
    else if (opening)
        opening->afterFirstPaint(std::move(callback));
}

void StartScreen::releaseOpening()
{
    if (!openingSurface)
        return;
    if (delayedOpening) {
        canvas->setInteractive(true);
        delayedOpening = false;
    }
    removeWidget(openingSurface);
    opening.reset();
    thumbnail = {};
    delete openingSurface;
    openingSurface = nullptr;
}

void StartScreen::setCover(QImage image)
{
    if (opening && showOpeningCover && thumbnail.isNull())
        opening->setCover(image);
}

void StartScreen::setReopening()
{
    if (opening)
        opening->setReopening();
}

void StartScreen::setProgress(int percent, OpeningStage stage)
{
    layingOut = stage >= OpeningStage::Pages;
    // Opening progress arrives in steps. Each one paints at once, so the
    // full bar is on screen before the reader replaces it.
    openingPercent = qMax(openingPercent, percent);
    if (opening && currentWidget() == openingSurface)
        opening->showProgress(percent);
}
} // namespace kobalt::shell
