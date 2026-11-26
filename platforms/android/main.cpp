#include "platform/posix/diagnostics.h"
#include "annotation_export.h"
#include "app/reader/views/annotation_exporter.h"
#include "platforms/standalone/reader.h"
#include "platforms/standalone/start_screen.h"
#include "ui/style/scale.h"
#include "services.h"
#include "runtime.h"
#include "platforms/standalone/canvas.h"
#include "platforms/standalone/window_geometry.h"
#include "refresh.h"
#include "canvas_refresh.h"
#include "assets.h"
#include "library_source.h"
#include "library_open.h"
#include "app/library/library_view.h"
#include "library/library_store.h"
#include "assets/assets.h"
#include "assets/bundled_fonts.h"
#include "app/reader/views/reading_page.h"
#include "ui/style/fonts.h"
#include "support/diagnostics.h"
#include "support/strings.h"
#include "reading/reading_density.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QCloseEvent>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFontDatabase>
#include <QPushButton>
#include <QSettings>
#include "app/about/about_page.h"
#include "app/library/library_view.h"
#include "storage/record_writer.h"
#include <QJniObject>
#include <QScopedValueRollback>
#include <QStackedLayout>
#include <QStandardPaths>
#include <QTimer>
#include <utility>

using namespace kobalt;

namespace {
// Some devices keep a system bar visible in immersive mode. Once the first page
// is ready, wait this long for both bars to hide, then open with the geometry
// the reader has.
constexpr qint64 openingGeometryLimitMs = 1500;

class Window : public QWidget
{
public:
    Window(EngineFontInputs fonts, QString placeholder)
        : controller(
                  storage::Paths{ QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                  + "/config" },
                  std::move(fonts), std::move(placeholder),
                  [this] {
                      auto services = android::readerHostServices();
                      services.annotationExporter = [this](QWidget *reader) {
                          return reader::pickerAnnotationExporter(reader, this,
                                                                  android::writeAnnotationExport);
                      };
                      // The cutout and system-bar bands above and below the
                      // reader, while it shows. The sides stay window margins.
                      services.safeArea = [this](QSize) {
                          if (!readingInsets)
                              return SafeArea{};
                          return SafeArea{ surfaceInsets.top(), surfaceInsets.bottom(),
                                           surfaceCorner };
                      };
                      return services;
                  },
                  [](Qt::ScreenOrientation) { /* Android owns display rotation. */ }),
          store(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/config",
                std::make_shared<android::LibrarySource>())
    {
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
        start = new standalone::StartScreen(services.presentation, store, services.textScale);
        start->setUpdates(
                services.checkForUpdate,
                updatePreferencesFor(
                        [this] { return start->library()->readerPreferences(); },
                        [this](QString key, QJsonValue value) {
                            auto preferences = start->library()->readerPreferences();
                            preferences.insert(key, value);
                            start->library()->setReaderPreferences(preferences);
                            const QString path =
                                    storage::Paths{ store.profileDirectory() }.preferences();
                            libraryUpdates.post(
                                    [path, key, value] {
                                        return storage::updatePreferences(
                                                path, {}, QJsonObject{ { key, value } });
                                    },
                                    [this](bool ok) {
                                        if (!ok)
                                            QMetaObject::invokeMethod(
                                                    this,
                                                    [this] {
                                                        start->showLibraryError(QStringLiteral(
                                                                "Could not save update settings."));
                                                    },
                                                    Qt::QueuedConnection);
                                    });
                        }));
        start->setLibrarySystemBarBorders(true);
        // A book picked while the library is shown joins it; see openBook.
        connect(start, &standalone::StartScreen::libraryOpenRequested, this,
                [] { android::activity("chooseBook"); });
        connect(start, &standalone::StartScreen::addFolderRequested, this,
                [] { android::activity("chooseFolder"); });
        connect(start, &standalone::StartScreen::exitRequested, this, &QWidget::close);
        connect(start, &standalone::StartScreen::bookRequested, this,
                [this](const QString &key) { openLibraryBook(key); });
        connect(start, &standalone::StartScreen::passageRequested, this,
                [this](const QString &key, const QString &position) {
                    openLibraryBook(key, position);
                });
        connect(start, &standalone::StartScreen::markUnreadRequested, this,
                [this](const QString &key) {
                    const auto book = store.index().books.value(key);
                    const auto path = book.folder.isEmpty() ? key : cachePath(key);
                    if (controller.resetBook(path))
                        store.setMark(key, library::Book::Mark::Unread);
                    else
                        start->showLibraryError(
                                tr("The book's reading settings and position could not be reset."));
                });
        connect(start, &standalone::StartScreen::removeFolderRequested, this,
                [this](const QString &key) {
                    store.removeFolder(key);
                    android::releaseFolder(key);
                });
        connect(start, &standalone::StartScreen::removeBookRequested, this,
                [this](const QString &key) {
                    const auto book = store.index().books.value(key);
                    // A book opened on its own is Kobalt's copy; delete it with the entry.
                    if (book.folder.isEmpty()
                        && QFileInfo(QFileInfo(key).absolutePath()).canonicalFilePath()
                                == importedBooks())
                        QFile::remove(key);
                    store.removeBook(key);
                });
        start->setSingleBooksAreCopies(true);
        start->setResourceFolders(android::resourceFolderLabels, android::chooseResourceFolder);
        applyLibraryTheme();
        layout->addWidget(start);
        canvas = new standalone::WidgetCanvas(this);
        layout->addWidget(canvas);
        new android::CanvasRefresh(canvas, android::refreshAvailable, submitRefresh);
        libraryRefresh = new android::CanvasRefresh(start->libraryCanvas(),
                                                    android::refreshAvailable, submitRefresh);
        canvas->viewportResized = [this] { sizeCanvas(); };
        libraryHandoff.setInterval(16);
        connect(&libraryHandoff, &QTimer::timeout, this, [this] {
            const bool geometryReady = android::libraryGeometryReady()
                    && standalone::contentFitsSurface(*this, android::libraryContentSize());
            const auto size = contentsRect().size();
            const auto step = standalone::libraryHandoffStep(geometryReady, libraryWait.elapsed(),
                                                             size, libraryPreparedSize);
            if (step == standalone::LibraryHandoffStep::Wait)
                return;
            if (libraryPreparedSize != size) {
                start->setGeometry(contentsRect());
                start->libraryCanvas()->fitContent();
                libraryPreparedSize = size;
            }
            // Allow a pass for queued layout and proxy updates when the insets
            // are ready. At the deadline, reveal using the current geometry.
            if (step == standalone::LibraryHandoffStep::Prepare)
                return;
            if (!geometryReady)
                qWarning()
                        << "Kobalt library insets did not settle; returning with current geometry";
            layout->setCurrentWidget(start);
            layout->activate();
            libraryRefresh->requestClean();
            surfaceHandoff.present(true);
            libraryHandoff.stop();
            syncPageButtons();
        });
        connect(&controller, &standalone::ReaderController::retiring, this, [this] {
            if (layout->currentWidget() == canvas) {
                surfaceHandoff.hold([](standalone::WidgetCanvas *surface) {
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
            canvas->viewport()->repaint();
            start->releaseOpening();
            openingHandoff.stop();
            syncPageButtons();
            reader->checkpoint();
            qInfo() << "Kobalt frame ready";
        });
        qApp->installEventFilter(this);
        android::setCallbacks(
                this,
                [this](const QString &path, qint64 request) {
                    if (!request) {
                        libraryOpen.cancel();
                        openBook(path);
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
                if (auto *page =
                            static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage")))
                    page->cancelHold();
        };
        connect(qApp, &QCoreApplication::aboutToQuit, this,
                [] { android::setPageButtonsAvailable(false); });
        connect(qApp, &QGuiApplication::applicationStateChanged, this,
                [this, textScale = services.textScale](Qt::ApplicationState state) {
                    // The system font size can change in Settings while Kobalt is in the background.
                    if (state == Qt::ApplicationActive && layout->currentWidget() == start
                        && start->libraryShown())
                        start->applyTextSize();
                    // An open book gets a new reader window with the new size.
                    if (state == Qt::ApplicationActive && layout->currentWidget() == canvas
                        && controller.window() && textScale
                        && ui::largeTextScale(textScale()) != ui::textScale())
                        controller.reload(pixels());
                    syncPageButtons();
                    if (state != Qt::ApplicationActive && controller.window())
                        controller.window()->checkpoint();
                });
        connect(&controller, &standalone::ReaderController::openingProgress, start,
                &standalone::StartScreen::setProgress);
        connect(&controller, &standalone::ReaderController::reopeningBook, start,
                &standalone::StartScreen::setReopening);
        connect(&controller, &standalone::ReaderController::openingCover, start,
                &standalone::StartScreen::setCover);
        connect(&controller, &standalone::ReaderController::opened, this, [this] {
            if (!openedKey.isEmpty())
                store.setOpened(openedKey);
            auto *reader = controller.window();
            canvas->setContent(reader);
            setPalette(reader->palette());
            sizeCanvas();
            reader->show();
            surfaceHandoff.present(true);
            setUpdatesEnabled(true);
            openingWait.invalidate();
            openingHandoff.start();
            QSettings settings;
            settings.remove("lastBook");
            settings.sync();
        });
        connect(&controller, &standalone::ReaderController::failed, this,
                [this](const QString &error) {
                    failedOpening = true;
                    android::setPageButtonsAvailable(false);
                    openingHandoff.stop();
                    layout->setStackingMode(QStackedLayout::StackOne);
                    applyLibraryTheme();
                    setReadingMode(false);
                    start->showLibraryError(error);
                    layout->setCurrentWidget(start);
                    syncPageButtons();
                    qWarning() << "Kobalt reader error:" << error;
                });
        connect(&controller, &standalone::ReaderController::closed, this, [this] {
            android::setPageButtonsAvailable(false);
            if (closing) {
                android::activity("exitReader");
                QCoreApplication::quit();
                return;
            }
            openingHandoff.stop();
            layout->setStackingMode(QStackedLayout::StackOne);
            recordProgress();
            applyLibraryTheme();
            setReadingMode(false);
            if (!failedOpening)
                start->showLibrary();
            libraryPreparedSize = {};
            libraryWait.start();
            libraryHandoff.start();
        });
        QTimer::singleShot(0, this, [this] {
            android::activity("readerReady");
            if (store.index().settings.checkAtStart)
                store.scan();
            syncPageButtons();
        });
    }

    ~Window() override
    {
        android::setCallbacks(nullptr, {}, {});
        qApp->removeEventFilter(this);
        // The Library disconnects its store callback while the store is still alive.
        delete start;
    }

private:
    storage::RecordWriter libraryUpdates{ storage::RecordWriter::Delivery::All };
    standalone::ReaderController controller;
    library::Store store;
    QStackedLayout *layout;
    standalone::StartScreen *start;
    // The library entry of the book being read, and the local file it opened.
    QString openedKey, openedPath;
    standalone::WidgetCanvas *canvas;
    standalone::SurfaceHandoff surfaceHandoff{ *this };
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
        const bool dark = controller.preferences().value("dark_mode").toBool(false);
        start->applyLibraryTheme(controller.preferences(), controller.fontSources());
        setPalette(start->palette());
        android::setLibraryDark(dark);
    }

    void fitInsets()
    {
        const int side = qMax(surfaceInsets.left(), surfaceInsets.right());
        standalone::fitWindowToSurface(*this, surfacePixels,
                                       readingInsets ? QMargins(side, 0, side, 0) : surfaceInsets);
    }

    static bool submitRefresh(const android::RefreshFrame &frame)
    {
        return android::prepareRefreshRegions(frame.screenPixels - frame.textPixels
                                                      - frame.strongPixels,
                                              frame.textPixels, frame.strongPixels, frame.clean);
    }

    QTimer openingHandoff;
    QElapsedTimer openingWait;
    bool closing = false, layoutRepairPending = false, failedOpening = false;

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

    // The activity copies picked and shared files to getFilesDir()/books,
    // which is Qt's application data folder on Android.
    static QString importedBooks() { return QFileInfo(appData() + "/books").canonicalFilePath(); }

    QString cachePath(const QString &uri) const
    {
        return appData() + "/library-cache/"
                + QString::fromLatin1(
                        QCryptographicHash::hash(uri.toUtf8(), QCryptographicHash::Sha1).toHex())
                + ".epub";
    }

    void openLibraryBook(const QString &key, const QString &position = {})
    {
        const auto book = store.index().books.value(key);
        if (book.key.isEmpty() || closing)
            return;
        if (book.folder.isEmpty()) {
            android::supersedeBookRequest();
            libraryOpen.cancel();
            openBook(key, { {}, position });
            return;
        }
        // Library books are read in place; the reader opens a cached copy.
        const auto request = libraryOpen.begin(key, position);
        showOpening(key);
        android::openLibraryBook(key, cachePath(key), book.size, book.modified, request);
    }

    void recordProgress()
    {
        if (openedKey.isEmpty())
            return;
        const auto progress = library::savedProgress(controller.savedState(openedPath));
        store.setProgress(std::exchange(openedKey, {}), progress.percent, progress.finished);
    }

    android::LibraryOpen libraryOpen;

    void showOpening(const QString &key = {})
    {
        start->showOpening(key, controller.preferences().value("show_opening_cover").toBool(true));
        new android::CanvasRefresh(start->openingCanvas(), android::refreshAvailable,
                                   submitRefresh);
    }

    void openBook(const QString &path, const android::LibraryOpen::Selection &selection = {})
    {
        if (closing)
            return;
        recordProgress();
        if (path.isEmpty()) {
            // The activity could not copy a library book; it said why.
            start->showLibrary();
            return;
        }
        const bool openingPrepared = !selection.key.isEmpty();
        if (openingPrepared) {
            openedKey = selection.key;
        } else {
            // Document picking and Android Open With use the same library path.
            const auto key = QFileInfo(path).absoluteFilePath();
            if (!store.index().books.contains(key))
                store.addBook(path);
            openedKey = store.index().books.contains(key) ? key : QString();
        }
        openedPath = path;
        const bool restart =
                store.index().books.value(openedKey).status() == library::Status::Finished;
        if (controller.window() && controller.path() == path)
            return;
        failedOpening = false;
        android::setPageButtonsAvailable(false);
        openingHandoff.stop();
        libraryHandoff.stop();
        // Keep the cached cover already shown while the Library copy was prepared.
        if (!openingPrepared)
            showOpening(openedKey);
        layout->setCurrentWidget(start);
        // Keep the canvas laid out behind the opaque loader as insets change.
        layout->setStackingMode(QStackedLayout::StackAll);
        setReadingMode(true);
        layout->activate();
        controller.open(path, pixels(), openedKey, restart, selection.position);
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
            if (widget && (widget == reader || reader->isAncestorOf(widget))
                && !layoutRepairPending) {
                layoutRepairPending = true;
                QTimer::singleShot(0, this, [this] {
                    layoutRepairPending = false;
                    auto *reader = controller.window();
                    if (!reader)
                        return;
                    // Qt can deliver a logical screen resize to the embedded
                    // reader after the canvas has fitted its physical pixels.
                    // Reapply the canvas bounds after that queued resize.
                    if (canvas->isVisible() && canvas->content == reader
                        && reader->size() != canvas->pixelSize())
                        sizeCanvas();
                    // Proxy resize can leave newly created children with an
                    // inherited disabled-update flag. Preserve explicit disables.
                    for (auto *child : reader->findChildren<QWidget *>())
                        if (!child->updatesEnabled()
                            && !child->testAttribute(Qt::WA_ForceUpdatesDisabled)
                            && child->parentWidget() && child->parentWidget()->updatesEnabled())
                            child->setUpdatesEnabled(true);
                });
            }
        }
        return QWidget::eventFilter(object, event);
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
        if (start->dismissModal())
            return;
        if (auto *reader = controller.window()) {
            android::setPageButtonsAvailable(false);
            reader->close();
            return;
        }
        if (!controller.idle()) {
            controller.close();
            return;
        }
        closing = true;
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
    qputenv("QT_ANDROID_SURFACE_CONTAINER_TYPE", onyx("MANUFACTURER") || onyx("BRAND") ? "0" : "1");
    QApplication app(argc, argv);
    app.setApplicationName("Kobalt");
    app.setOrganizationName("Kobalt");
    app.setQuitOnLastWindowClosed(false);
    const auto assets = android::installAssets(
            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    if (!assets || !ui::initializeInterfaceFonts(*assets)) {
        qCritical() << "Kobalt bundled assets are unavailable";
        return 2;
    }
    for (const auto &file : bundledFontFiles(*assets))
        if (QFontDatabase::addApplicationFont(file) < 0) {
            qCritical() << "Cannot register font" << file;
            return 2;
        }
    const auto physicalPpi = android::screenDensity();
    readingPpi.store(physicalPpi);
    ui::setDensity(physicalPpi);
    QApplication::setFont(ui::interfaceFont());
    setDiagnosticSystem(platform::processDiagnosticSystem());
    initializeDiagnostics(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                          + "/diagnostics");
    Window window(engineFontInputs(*assets, "/system/fonts",
                                   QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                           + "/user-folders/fonts"),
                  placeholderFontFamily(*assets, copies));
    window.show();
    qInfo() << "Kobalt Android ready; density" << physicalPpi;
    return app.exec();
}
