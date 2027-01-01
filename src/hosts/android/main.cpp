#include "platform/posix/diagnostics.h"
#ifdef KOBALT_DEVICE_EVAL
#  include "dictionaries/stardict.h"
#  include "tools/scenario/device.h"
#  include "tools/scenario/sync_server.h"
#endif
#include "annotation_export.h"
#include "app/reader/annotations/annotation_exporter.h"
#include "hosts/shared/reader_lifecycle_controller.h"
#include "hosts/shared/library_progress.h"
#include "hosts/shared/start_screen.h"
#include "ui/style/scale.h"
#include "services.h"
#include "runtime.h"
#include "hosts/shared/canvas.h"
#include "hosts/shared/window_geometry.h"
#include "refresh.h"
#include "canvas_refresh.h"
#include "assets.h"
#include "library_source.h"
#include "library_files.h"
#include "library_open.h"
#include "app/library/library_view.h"
#include "library/library_store.h"
#include "assets/assets.h"
#include "assets/bundled_fonts.h"
#include "ui/style/fonts.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/strings.h"
#include "support/reading_density.h"
#include <QApplication>
#include <QCloseEvent>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QPushButton>
#include <QSettings>
#include <QJniObject>
#include <QScopedValueRollback>
#include <QStackedLayout>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTimer>
#include <QThread>
#include <QtCore/qnativeinterface.h>
#include <utility>

using namespace kobalt;

namespace {
// Some devices keep a system bar visible in immersive mode. Once the first page
// is ready, wait this long for both bars to hide, then open with the geometry
// the reader has.
constexpr qint64 openingGeometryLimitMs = 1500;

QString profileDirectory()
{
    const auto home = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#ifdef KOBALT_DEVICE_EVAL
    return home + "/eval/profile";
#else
    return home;
#endif
}

ReaderHostServices readerServices()
{
    auto services = android::readerHostServices();
#ifdef KOBALT_DEVICE_EVAL
    services.integrations.dictionary = [] {
        return std::make_unique<FolderDictionaries>(profileDirectory() + "/dictionaries");
    };
    services.integrations.deferKosync = {};
    scenario::useSyncServer(services);
#endif
    return services;
}

class Window : public QWidget
{
public:
    Window(EngineFontInputs fonts, QString placeholder)
        : controller(
                  storage::Paths{ profileDirectory() + "/config" }, std::move(fonts),
                  std::move(placeholder),
                  [this] {
                      auto services = readerServices();
                      services.lifecycle.exitCancelled = [this] {
                          discardReplacement();
                          syncPageButtons();
                      };
                      services.integrations.annotationExporter = [this](QWidget *reader) {
                          return reader::pickerAnnotationExporter(reader, this,
                                                                  android::writeAnnotationExport);
                      };
                      // The cutout and system-bar bands above and below the
                      // reader, while it shows. The sides stay window margins.
                      services.display.safeArea = [this](QSize) {
                          if (!readingInsets)
                              return SafeArea{};
                          return SafeArea{ surfaceInsets.top(), surfaceInsets.bottom(),
                                           surfaceCorner };
                      };
                      return services;
                  },
                  [](Qt::ScreenOrientation) { /* Android owns display rotation. */ }),
          store(profileDirectory() + "/config", std::make_shared<android::LibrarySource>())
    {
#ifndef KOBALT_DEVICE_EVAL
        // The app's cache folder holds parsed books, so the system can reclaim
        // the space and backups leave it out.
        controller.setDocumentCacheDirectory(
                QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                + "/blaze-documents");
#endif
        controller.setOpeningResources(android::configureOpeningResources);
        setWindowTitle("Kobalt");
        // Match the activity's edge-to-edge layout. A normal Qt window can
        // restore decor fitting when the embedded reader closes.
        setWindowFlag(Qt::ExpandedClientAreaHint);
        QPalette colors;
        colors.setColor(QPalette::Window, Qt::white);
        colors.setColor(QPalette::WindowText, Qt::black);
        colors.setColor(QPalette::Base, Qt::white);
        colors.setColor(QPalette::Text, Qt::black);
        setPalette(colors);
        setAutoFillBackground(true);
        layout = new QStackedLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        const auto services = android::readerHostServices();
        colorSchemes = services.display.colorSchemes;
        start = new shell::StartScreen(services.display.presentation, store,
                                       services.display.textScale, nullptr, {},
                                       QGraphicsItem::NoCache);
        start->setUpdates(services.integrations.checkForUpdate);
        start->setLibrarySystemBarBorders(true);
        // A book picked while the library is shown joins it; see openBook.
        connect(start, &shell::StartScreen::libraryOpenRequested, this,
                [] { android::activity("chooseBook"); });
        connect(start, &shell::StartScreen::addFolderRequested, this,
                [] { android::activity("chooseFolder"); });
        start->bindOpening(controller, [this] { close(); });
        connect(start, &shell::StartScreen::bookRequested, this,
                [this](const QString &key) { openLibraryBook(key); });
        connect(start, &shell::StartScreen::passageRequested, this, &Window::openLibraryBook);
        connect(start, &shell::StartScreen::markUnreadRequested, this, [this](const QString &key) {
            const auto book = store.index().books.value(key);
            const auto path =
                    book.folder.isEmpty() ? key : android::libraryCachePath(appData(), book);
            if (controller.resetBook(path))
                store.setMark(key, library::Book::Mark::Unread);
            else
                start->showLibraryError(
                        tr("The book's reading settings and position could not be reset."));
        });
        connect(start, &shell::StartScreen::removeFolderRequested, this,
                [this](const QString &key) {
                    store.removeFolder(key);
                    android::releaseFolder(key);
                });
        connect(start, &shell::StartScreen::removeBookRequested, this, [this](const QString &key) {
            if (!android::removeLibraryBook(store, key, appData()))
                start->library()->showNotice(strings::get("library.remove_book"),
                                             strings::get("library.remove_copy_failed"));
        });
        connect(start, &shell::StartScreen::libraryThemeApplied, this, [this](bool dark) {
            setPalette(start->palette());
            android::setLibraryDark(dark);
        });
        start->setSingleBooksAreCopies(true);
        start->setResourceFolders(android::resourceFolderLabels, android::chooseResourceFolder);
        applyLibraryTheme();
        layout->addWidget(start);
        canvas = new shell::WidgetCanvas(this, QGraphicsItem::NoCache);
        layout->addWidget(canvas);
        auto *readerRefresh =
                new android::CanvasRefresh(canvas, android::refreshAvailable, submitRefresh);
        libraryRefresh = new android::CanvasRefresh(start->libraryCanvas(),
                                                    android::refreshAvailable, submitRefresh);
        canvas->viewportResized = [this] { sizeCanvas(); };
        libraryHandoff.setInterval(16);
        connect(&libraryHandoff, &QTimer::timeout, this, [this] {
            const bool geometryReady = android::libraryGeometryReady()
                    && shell::contentFitsSurface(*this, android::libraryContentSize());
            const auto size = contentsRect().size();
            const auto step = shell::libraryHandoffStep(geometryReady, libraryWait.elapsed(), size,
                                                        libraryPreparedSize);
            if (step == shell::LibraryHandoffStep::Wait)
                return;
            if (libraryPreparedSize != size) {
                start->setGeometry(contentsRect());
                start->libraryCanvas()->fitContent();
                libraryPreparedSize = size;
            }
            // Allow a pass for queued layout and proxy updates when the insets
            // are ready. At the deadline, reveal using the current geometry.
            if (step == shell::LibraryHandoffStep::Prepare)
                return;
            if (!geometryReady)
                qWarning()
                        << "Kobalt library insets did not settle; returning with current geometry";
            layout->setCurrentWidget(start);
            layout->activate();
            libraryRefresh->requestClean();
            surfaceHandoff.present(true);
            libraryHandoff.stop();
            libraryReady = true;
            syncPageButtons();
            offerRefreshIfReady();
        });
        connect(start, &shell::StartScreen::openingPresented, this, [this] {
            if (surfaceHandoff.active() && !libraryHandoff.isActive()) {
                layout->setCurrentWidget(start);
                surfaceHandoff.present(true);
            }
        });
        connect(&controller, &ReaderLifecycleController::retiring, this, [this] {
            android::activity("readerRetired");
            if (layout->currentWidget() == canvas) {
                surfaceHandoff.hold([](shell::WidgetCanvas *surface) {
                    new android::CanvasRefresh(surface, android::refreshAvailable, submitRefresh,
                                               false);
                });
            }
        });
        openingHandoff.setInterval(16);
        connect(&openingHandoff, &QTimer::timeout, this, [this] {
            auto *reader = controller.window();
            if (closing || !reader) {
                openingHandoff.stop();
                return;
            }
            sizeCanvas();
            if (!reader->readyForPresentation())
                return;
            if (!android::readingGeometryReady()) {
                if (!openingWait.isValid())
                    openingWait.start();
                if (!openingWait.hasExpired(openingGeometryLimitMs))
                    return;
                qWarning() << "Kobalt system bars still visible; opening with current geometry";
            }
            // Discard any proxy pixels prepared while the canvas was covered.
            QCoreApplication::sendPostedEvents(reader, QEvent::UpdateLater);
            QCoreApplication::sendPostedEvents(reader, QEvent::UpdateRequest);
            reader->graphicsProxyWidget()->update();
            layout->setCurrentWidget(canvas);
            layout->setStackingMode(QStackedLayout::StackOne);
            surfaceHandoff.present(true);
            canvas->viewport()->repaint();
            start->releaseOpening();
            openingHandoff.stop();
            android::activity("readerPresented");
            syncPageButtons();
            qInfo() << "Kobalt frame ready";
        });
        qApp->installEventFilter(this);
        android::setCallbacks(
                this,
                [this](const QString &path, qint64 request, android::PendingImport pending) {
                    if (!request) {
                        if (path.isEmpty()) {
                            cancelSupersededCopy();
                            return;
                        }
                        libraryOpen.cancel();
                        const auto open = [this, path, pending = std::move(pending)](bool ok) {
                            if (ok)
                                openBook(path, {}, shell::StartScreen::Origin::Direct, pending);
                            else if (pending.finish)
                                pending.finish(false);
                        };
                        start->finishSettingsForOpen(open);
                        return;
                    }
                    const auto selection = libraryOpen.complete(request);
                    if (!selection.key.isEmpty())
                        openBook(path, selection);
                },
                [this](int direction, int volumeKey) {
                    if (!pageButtonsReady())
                        return;
                    if (layout->currentWidget() == start)
                        start->library()->pageButton(direction);
                    else
                        controller.window()->physicalPageButton(volumeKey == 1 ? Qt::Key_VolumeUp
                                                                        : volumeKey == 2
                                                                        ? Qt::Key_VolumeDown
                                                                        : 0,
                                                                direction);
                },
                [this](const QString &uri, const QString &label) {
                    store.addFolder({ uri, label });
                },
                [this](QSize pixels, QMargins safe, int corner) {
                    const bool safeAreaChanged = surfaceInsets != safe || surfaceCorner != corner;
                    surfacePixels = pixels;
                    surfaceInsets = safe;
                    surfaceCorner = corner;
                    fitInsets();
                    if (safeAreaChanged)
                        if (auto *reader = controller.window())
                            reader->refreshHostPresentation();
                });
        canvas->cancelGesture = [this] {
            if (auto *reader = controller.window())
                reader->cancelPageGesture();
        };
        connect(qApp, &QCoreApplication::aboutToQuit, this,
                [] { android::setPageButtonsAvailable(false); });
        connect(qApp, &QGuiApplication::applicationStateChanged, this,
                [this, textScale = services.display.textScale](Qt::ApplicationState state) {
                    if ((state == Qt::ApplicationHidden || state == Qt::ApplicationSuspended)
                        && start->libraryShown())
                        start->library()->prepareForSleep();
                    // The system font size can change in Settings while Kobalt is in the background.
                    if (state == Qt::ApplicationActive && layout->currentWidget() == start
                        && start->libraryShown())
                        start->applyTextSize();
                    if (state == Qt::ApplicationActive)
                        offerRefreshIfReady();
                    // An open book gets a new reader window with the new size.
                    if (state == Qt::ApplicationActive && layout->currentWidget() == canvas
                        && controller.window() && textScale
                        && ui::largeTextScale(textScale()) != ui::platformTextScale())
                        controller.reload(pixels());
                    syncPageButtons();
                    if (state != Qt::ApplicationActive && controller.reading())
                        controller.window()->checkpoint();
                });
        connect(&controller, &ReaderLifecycleController::opened, this, [this, readerRefresh] {
            shell::recordLibraryProgress(controller, store, openedKey, openedPath);
            openedPath = controller.path();
            openedKey = controller.sourceKey();
            if (!openedKey.isEmpty())
                store.setOpened(openedKey);
            controller.enableRecentBooks(store);
            auto *reader = controller.window();
            readerRefresh->setReaderPage(reader->refreshPage());
            canvas->setContent(reader);
            setPalette(reader->palette());
            sizeCanvas();
            reader->show();
            setUpdatesEnabled(true);
            openingWait.invalidate();
            openingHandoff.start();
            QSettings settings;
            if (settings.contains("lastBook"))
                settings.remove("lastBook");
        });
        connect(&controller, &ReaderLifecycleController::failed, this,
                [this](const QString &error) {
                    failedOpening = true;
                    android::setPageButtonsAvailable(false);
                    openingHandoff.stop();
                    layout->setStackingMode(QStackedLayout::StackOne);
                    applyLibraryTheme();
                    setReadingMode(false);
                    start->showLibraryError(error);
                    layout->setCurrentWidget(start);
                    surfaceHandoff.present(true);
                    syncPageButtons();
                    qWarning() << "Kobalt reader error:" << error;
                });
        connect(&controller, &ReaderLifecycleController::closed, this, [this] {
            android::setPageButtonsAvailable(false);
            if (closing) {
                android::activity("exitReader");
                QCoreApplication::quit();
                return;
            }
            openingHandoff.stop();
            layout->setStackingMode(QStackedLayout::StackOne);
            shell::recordLibraryProgress(controller, store, openedKey, openedPath);
            applyLibraryTheme();
            // A recent-book switch can keep the reader's insets and captured
            // frame. Restore the Library only on exit, cancellation or failure.
            const auto recent = controller.takeRecentBook(store);
            if (!replacementPath.isEmpty()) {
                openBook(std::exchange(replacementPath, {}), {},
                         shell::StartScreen::Origin::HeldFrame,
                         std::exchange(replacementImport, {}));
                return;
            }
            if (!recent.isEmpty() && store.index().books.contains(recent)) {
                openLibraryBook(recent);
                return;
            }
            returnToLibrary();
        });
#ifndef KOBALT_DEVICE_EVAL
        if (services.diagnostics.applyBooxRefresh)
            checkBooxRefresh(services.diagnostics.applyBooxRefresh);
#endif
        QTimer::singleShot(0, this, [this] {
            libraryReady = !android::launchingBook();
            if (libraryReady)
                controller.prepareReaderControls(pixels());
            android::activity("readerReady");
            offerRefreshIfReady();
            if (store.index().settings.checkAtStart)
                store.scan();
            syncPageButtons();
        });
    }

#ifdef KOBALT_DEVICE_EVAL
    void startBenchmark(scenario::DeviceRun &run)
    {
        const auto services = readerServices();
        run.header["target"] = "android";
        run.header["model"] = services.hardware.deviceName;
        run.header["firmware"] = QSysInfo::productVersion();
        run.unattended = true;
        run.busy = [this] {
            return openingHandoff.isActive()
                    || (controller.window() && layout->currentWidget() != canvas);
        };
        run.start(*this, controller, *canvas, services,
                  [this](const QString &path) { openBook(path); });
    }
#endif

    ~Window() override
    {
        discardReplacement();
        android::setCallbacks(nullptr, {}, {});
        qApp->removeEventFilter(this);
        // The Library disconnects its store callback while the store is still alive.
        delete start;
    }

private:
    ReaderLifecycleController controller;
    library::Store store;
    QStackedLayout *layout;
    shell::StartScreen *start;
    // The library entry of the book being read, and the local file it opened.
    QString openedKey, openedPath;
    // The latest requested file may still be waiting for the loader to paint.
    QString openingPath;
    // Open With waits for an interactive save before replacing the reader.
    QString replacementPath;
    android::PendingImport replacementImport;
    shell::WidgetCanvas *canvas;
    shell::SurfaceHandoff surfaceHandoff{ *this };
    android::CanvasRefresh *libraryRefresh = nullptr;
    QTimer libraryHandoff;
    QElapsedTimer libraryWait;
    QSize libraryPreparedSize;
    // The activity's bounds and its system-bar, cutout and corner insets.
    // While reading, the reader draws paper under the top and bottom bands and
    // keeps its text clear of them; the window keeps only the side insets,
    // equal on both sides so the page stays centred. The Library shows the
    // system bars, so it keeps every inset.
    QSize surfacePixels;
    QMargins surfaceInsets;
    int surfaceCorner = 0;
    bool readingInsets = false;
    bool libraryReady = false;
    std::function<void()> pendingRefreshOffer;

    void checkBooxRefresh(std::function<void()> apply)
    {
        const auto activity = QNativeInterface::QAndroidApplication::context();
        auto offer = std::make_shared<bool>(false);
        auto *worker = QThread::create([activity, offer] {
            mainthread::blocking("Check BOOX refresh settings");
            *offer = activity.callMethod<jboolean>("shouldOfferBooxRefresh");
        });
        worker->setParent(this);
        connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        connect(worker, &QThread::finished, this, [this, offer, apply] {
            if (*offer) {
                pendingRefreshOffer = apply;
                offerRefreshIfReady();
            }
        });
        worker->start();
    }

    void offerRefreshIfReady()
    {
        // Defer Open With launches until the user returns to the Library.
        if (!pendingRefreshOffer || !libraryReady || !pageButtonsReady()
            || layout->currentWidget() != start || !controller.idle())
            return;
        if (start->library()->offerBooxRefresh(pendingRefreshOffer)) {
            pendingRefreshOffer = {};
            android::activity("booxRefreshOfferShown");
        }
    }

    void setReadingMode(bool reading)
    {
        // Qt reapplies the host window state when the loading surface is destroyed.
        setWindowState(windowState().setFlag(Qt::WindowFullScreen, reading));
        android::activity(reading ? "showReading" : "showStartup");
        if (readingInsets == reading)
            return;
        readingInsets = reading;
        fitInsets();
    }

    void applyLibraryTheme()
    {
        start->applyLibraryTheme(controller.preferences(), controller.fontInputs(), colorSchemes);
    }

    void returnToLibrary()
    {
        controller.prepareReaderControls(pixels());
        setReadingMode(false);
        if (!failedOpening)
            start->showLibrary();
        libraryPreparedSize = {};
        libraryWait.start();
        libraryHandoff.start();
    }

    void abandonCopy()
    {
        if (readingInsets)
            returnToLibrary();
        else
            start->showLibrary();
    }

    bool event(QEvent *event) override
    {
        const bool handled = QWidget::event(event);
        // Android can change Display size without changing the surface pixels.
        // Convert the last activity bounds again once Qt has the new scale.
        if (event->type() == QEvent::DevicePixelRatioChange)
            fitInsets();
        return handled;
    }

    void fitInsets()
    {
        const int side = qMax(surfaceInsets.left(), surfaceInsets.right());
        shell::fitWindowToSurface(*this, surfacePixels,
                                  readingInsets ? QMargins(side, 0, side, 0) : surfaceInsets);
    }

    static bool submitRefresh(const android::RefreshFrame &frame)
    {
        return android::prepareRefreshRegions(
                frame.screenPixels - frame.textPixels - frame.strongPixels, frame.textPixels,
                frame.strongPixels, frame.cleanRequest);
    }

    QTimer openingHandoff;
    QElapsedTimer openingWait;
    bool closing = false, layoutRepairPending = false, failedOpening = false;
    bool colorSchemes = false;

    QSize pixels() const
    {
        if (canvas->isVisible())
            return canvas->pixelSize();
        // The loading page occupies the same safe content area as the canvas.
        // A hidden canvas can still have its old viewport size until shown.
        const auto area = contentsRect().size();
        return { qRound(area.width() * devicePixelRatioF()),
                 qRound(area.height() * devicePixelRatioF()) };
    }

    void sizeCanvas() { canvas->fitContent(); }

    bool pageButtonsReady() const
    {
        if (closing || !isEnabled() || openingHandoff.isActive() || libraryHandoff.isActive()
            || QGuiApplication::applicationState() != Qt::ApplicationActive)
            return false;
        if (layout->currentWidget() == start)
            return start->libraryShown();
        auto *reader = controller.window();
        return layout->currentWidget() == canvas && reader && reader->isVisible()
                && reader->isEnabled();
    }

    void syncPageButtons() { android::setPageButtonsAvailable(pageButtonsReady()); }

    static QString appData()
    {
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    }

    void openLibraryBook(const QString &key, const QString &position = {},
                         const QString &fingerprint = {})
    {
        const auto book = store.index().books.value(key);
        if (book.key.isEmpty() || closing)
            return;
        using Origin = shell::StartScreen::Origin;
        const auto origin = surfaceHandoff.active() ? Origin::HeldFrame : Origin::Library;
        if (book.folder.isEmpty()) {
            android::supersedeBookRequest();
            libraryOpen.cancel();
            openBook(key, { {}, position, fingerprint }, origin);
            return;
        }
        // Library books are read in place; the reader opens a cached copy.
        const auto request = libraryOpen.begin(key, position, fingerprint);
        showOpening(key, origin);
        android::openLibraryBook(key, android::libraryCachePath(appData(), book), book.size,
                                 book.modified, request);
    }

    android::LibraryOpen libraryOpen;

    void showOpening(const QString &key, shell::StartScreen::Origin origin)
    {
        // A direct switch skips the return to the Library that refreshes its settings.
        if (!controller.idle())
            start->library()->setReaderPreferences(controller.preferences());
        start->showOpening(key, origin);
        new android::CanvasRefresh(start->openingCanvas(), android::refreshAvailable,
                                   submitRefresh);
    }

    void openBook(const QString &path, const android::LibraryOpen::Selection &selection = {},
                  shell::StartScreen::Origin origin = shell::StartScreen::Origin::Direct,
                  android::PendingImport pending = {})
    {
        const auto &finish = pending.finish;
        if (closing) {
            if (finish)
                finish(false);
            return;
        }
        if (path.isEmpty()) {
            // The activity could not copy a library book; it said why.
            abandonCopy();
            return;
        }
        if (controller.reading() && controller.path() == path) {
            if (finish)
                finish(true);
            cancelReplacement();
            return;
        }
        // Open With can arrive again after the old window retires. Let closed()
        // start only the latest request once the old engine has drained.
        if (!replacementPath.isEmpty()) {
            discardReplacement();
            replacementImport = std::move(pending);
            replacementPath = path;
            return;
        }
        if (controller.reading() && !start->openingCanvas() && selection.key.isEmpty()) {
            android::setPageButtonsAvailable(false);
            discardReplacement();
            replacementImport = std::move(pending);
            replacementPath = path;
            // A text size change can be closing the reader already.
            controller.cancelReload();
            controller.window()->close();
            return;
        }
        QString key = selection.key;
        const bool openingPrepared = !key.isEmpty();
        if (!openingPrepared) {
            // Document picking and Android Open With use the same library path.
            key = QFileInfo(path).absoluteFilePath();
            if (finish) {
                QString error;
                if (!android::acceptImport(store, key, pending, error)) {
                    if (origin == shell::StartScreen::Origin::HeldFrame)
                        returnToLibrary();
                    if (!error.isEmpty())
                        start->showLibraryError(error);
                    return;
                }
            } else if (!store.index().books.contains(key)) {
                store.addBook(path, android::syncFilename(path));
            }
            if (!store.index().books.contains(key))
                key.clear();
        }
        openingPath = path;
        const bool restart = store.index().books.value(key).status() == library::Status::Finished;
        failedOpening = false;
        android::setPageButtonsAvailable(false);
        openingHandoff.stop();
        libraryHandoff.stop();
        // Reuse the loading screen shown while the Library prepared its copy.
        if (!openingPrepared)
            showOpening(key, origin);
        auto *reader = controller.window();
        if (surfaceHandoff.active() && !openingPrepared
            && origin != shell::StartScreen::Origin::HeldFrame) {
            layout->setCurrentWidget(start);
            surfaceHandoff.present(true);
        }
        if (!surfaceHandoff.active() && (!reader || !reader->switchSavePrompt)) {
            layout->setCurrentWidget(start);
            if (reader)
                reader->switchSavePrompt = [this](bool visible) {
                    if (visible)
                        layout->setCurrentWidget(canvas);
                    else
                        layout->setCurrentWidget(start);
                };
        }
        // Keep the canvas laid out behind the opaque loader as insets change.
        layout->setStackingMode(QStackedLayout::StackAll);
        setReadingMode(true);
        layout->activate();
        auto open = [this, path, key, restart, selection] {
            if (!closing && openingPath == path)
                controller.open(path, pixels(), key, restart, selection.position,
                                start->openingThumbnail(), selection.fingerprint);
        };
        // Replace an active request before its completion can dismiss this loader.
        if (controller.idle())
            start->whenOpeningReady(std::move(open));
        else
            open();
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        // An application-wide filter: check the event type first. A new
        // branch below for another type must add it here.
        const auto type = event->type();
        if (type != QEvent::Close && type != QEvent::Show && type != QEvent::Hide
            && type != QEvent::EnabledChange && type != QEvent::PaletteChange
            && type != QEvent::Resize)
            return QWidget::eventFilter(object, event);
        auto *reader = controller.window();
        if (reader && object == reader && event->type() == QEvent::Close
            && reader->updatesEnabled())
            surfaceHandoff.capture();
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide
            || event->type() == QEvent::EnabledChange) {
            auto *widget = qobject_cast<QWidget *>(object);
            if (widget
                && (widget == this || widget == start || start->isAncestorOf(widget)
                    || (reader && (widget == reader || reader->isAncestorOf(widget)))))
                syncPageButtons();
        }
        if (reader && object == reader && event->type() == QEvent::PaletteChange
            && palette() != reader->palette())
            setPalette(reader->palette());
        if (reader && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            auto *widget = qobject_cast<QWidget *>(object);
            if (widget && (widget == reader || reader->isAncestorOf(widget))) {
                shell::deferChildUpdateRepair(this, layoutRepairPending, [this] {
                    auto *reader = controller.window();
                    // Qt can deliver a logical screen resize to the embedded
                    // reader after the canvas has fitted its physical pixels.
                    // Reapply the canvas bounds after that queued resize.
                    if (reader && canvas->isVisible() && canvas->content == reader
                        && reader->size() != canvas->pixelSize())
                        sizeCanvas();
                    return reader;
                });
            }
        }
        return QWidget::eventFilter(object, event);
    }

    void discardReplacement()
    {
        replacementPath.clear();
        if (auto pending = std::exchange(replacementImport, {}); pending.finish)
            pending.finish(false);
    }

    bool cancelReplacement()
    {
        if (replacementPath.isEmpty())
            return false;
        discardReplacement();
        if (controller.reading())
            controller.window()->cancelSwitchExit();
        return true;
    }

    void cancelSupersededCopy()
    {
        if (libraryOpen.back(controller.idle(), start->openingCanvas() != nullptr)
            == android::LibraryOpen::Back::CancelCopy)
            abandonCopy();
    }

    void closeEvent(QCloseEvent *event) override
    {
        // Qt closes top-level windows while quitting. Accept that request
        // once reader work has drained, or the event loop cannot exit.
        if (closing && controller.idle()) {
            event->accept();
            return;
        }
        event->ignore();
        if (closing)
            return;
#ifdef KOBALT_DEVICE_EVAL
        // The player closes the host window after saving its report. Back normally
        // closes only the open book and leaves the Library running.
        closing = true;
        controller.closeForShutdown();
        return;
#endif
        if (android::cancelPendingImport()) {
            cancelReplacement();
            // An Open With request may have superseded a folder copy.
            cancelSupersededCopy();
            return;
        }
        if (cancelReplacement() || start->dismissModal())
            return;
        if (controller.reading() && !start->openingCanvas()) {
            android::setPageButtonsAvailable(false);
            controller.window()->close();
            return;
        }
        const auto action = libraryOpen.back(controller.idle(), start->openingCanvas() != nullptr);
        openingPath.clear();
        if (action == android::LibraryOpen::Back::CancelCopy) {
            android::supersedeBookRequest();
            abandonCopy();
            return;
        }
        closing = action == android::LibraryOpen::Back::Exit;
        controller.close();
    }
};
} // namespace

int main(int argc, char **argv)
{
    FontCopies copies;
    // BOOX attaches refresh metadata to Surface buffers. Elsewhere, use
    // TextureViews from the first window so Android can tint the reader layers.
    const auto onyx = [](const char *field) {
        return QJniObject::getStaticObjectField("android/os/Build", field, "Ljava/lang/String;")
                       .toString()
                       .compare(QStringLiteral("ONYX"), Qt::CaseInsensitive)
                == 0;
    };
    const bool boox = onyx("MANUFACTURER") || onyx("BRAND");
    qputenv("QT_ANDROID_SURFACE_CONTAINER_TYPE", boox ? "0" : "1");
    QApplication app(argc, argv);
    app.setApplicationName("Kobalt");
    app.setOrganizationName("Kobalt");
    app.setQuitOnLastWindowClosed(false);
    // Text fields draw a steady cursor. Without this, Qt would still repaint
    // it twice a second, also on an e-ink device.
    QGuiApplication::styleHints()->setCursorFlashTime(0);
    const auto assets = android::installAssets(
            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    if (!assets || !ui::initializeInterfaceFonts(*assets)) {
        qCritical() << "Kobalt bundled assets are unavailable";
        return 2;
    }
    const auto physicalPpi = android::screenDensity();
    readingPpi.store(physicalPpi);
    ui::setDensity(physicalPpi);
    QApplication::setFont(ui::interfaceFont());
    setDiagnosticSystem(platform::processDiagnosticSystem());
#ifdef KOBALT_DEVICE_EVAL
    scenario::DeviceRun benchmark;
    if (!benchmark.prepare(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))) {
        qCritical() << "Cannot prepare the Android benchmark";
        return 2;
    }
#endif
    initializeDiagnostics(profileDirectory() + "/diagnostics");
    Window window(engineFontInputs(*assets, "/system/fonts",
                                   QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                           + "/user-folders/fonts"),
                  placeholderFontFamily(*assets, copies));
    window.show();
#ifdef KOBALT_DEVICE_EVAL
    window.startBenchmark(benchmark);
#endif
    qInfo() << "Kobalt Android ready; density" << physicalPpi;
    return app.exec();
}
