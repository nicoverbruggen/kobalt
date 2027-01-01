#include "window.h"
#include "services.h"
#include "device.h"
#include "network.h"
#include "pointer_cancellation.h"
#include "qpa/sleep_frame.h"
#include "hosts/shared/canvas.h"
#include "hosts/shared/library_sleep_frame.h"
#include "hosts/shared/library_progress.h"
#include "hosts/shared/start_screen.h"
#include "hosts/shared/updates/success.h"
#include "app/library/library_view.h"
#include "app/reader/annotations/annotation_exporter.h"
#include "platform/api/reader_refresh.h"
#include "support/main_thread.h"
#include "support/strings.h"
#include "ui/controls/brand_icon.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#ifdef KOBALT_DEVICE_EVAL
#  include "tools/scenario/sync_server.h"
#endif
#include <QPainter>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QKeyEvent>
#include <QTime>
#include <QApplication>
#include <QWindow>
#include <QPushButton>
#include <QStackedWidget>
#include <QScreen>
#include <QVBoxLayout>
#include <utility>

namespace kobalt::kindle {
namespace {
QStringList scanLibrary(library::Store &store, const QString &libraryOverride,
                        const QString &storageRoot, bool startup)
{
    QStringList roots;
    if (libraryOverride.isEmpty()) {
        const QDir storage(storageRoot);
        roots.append(storage.filePath("documents"));
        const auto names =
                storage.entryList({ "books", "Books" }, QDir::Dirs | QDir::CaseSensitive);
        for (const auto &name : names) {
            // Keep the existing key after a case-only rename on a case-insensitive mount.
            const auto alias = storage.filePath(name == "books" ? "Books" : "books");
            const bool knownAlias =
                    names.size() == 1 && store.index().hasFolder(alias) && QFileInfo(alias).isDir();
            roots.append(knownAlias ? alias : storage.filePath(name));
        }
        roots.append(storage.filePath("kobalt/books"));
    } else {
        roots.append(QFileInfo(libraryOverride).absoluteFilePath());
    }
    QVector<library::Folder> missing;
    QStringList available;
    for (const auto &path : roots) {
        const QFileInfo folder(path);
        if (!folder.isDir())
            continue;
        available.append(path);
        if (!store.index().hasFolder(path))
            missing.append({ path, folder.fileName() });
    }
    if (!missing.isEmpty())
        store.addFolders(missing);
    else if (!startup || (!available.isEmpty() && store.index().settings.checkAtStart))
        store.scan();
    return available;
}

class SleepView final : public QLabel
{
public:
    explicit SleepView(QWidget *parent) : QLabel(parent) { }

    void paintEvent(QPaintEvent *event) override
    {
        auto *surface = parentWidget()->windowHandle();
        const auto generation =
                surface ? surface->property("kobalt.sleepRequested").toULongLong() : 0;
        QLabel::paintEvent(event);
        if (surface)
            ::kindle::sleepFramePainted(*surface, generation);
    }
};
} // namespace

void Splash::paintEvent(QPaintEvent *)
{
    namespace opening = ui::metrics::opening;
    const auto scale = qMin(width() / opening::referenceWidth, height() / opening::referenceHeight);
    QPainter painter(this);
    painter.fillRect(rect(), Qt::white);
    ui::paintBrandSplash(painter, QRectF(rect()).center(), scale, Qt::black);

    // Keep the footer independent of the centered logo, even when Home needs a restart.
    const int line = qRound(opening::hint.height() * scale);
    const QRect caption(0, height() - 2 * line - line / 2, width(), line);
    const int pixels = qMax(1, qRound(opening::hintText * scale));
    painter.setPen(Qt::black);
    painter.setFont(ui::captionFont(pixels));
    ui::drawInterfaceText(painter, caption,
                          mode == Mode::Starting ? strings::get("kindle.starting_kobalt")
                                                 : strings::get("kindle.returning_to_home"),
                          Qt::AlignCenter);
    if (mode == Mode::Restarting) {
        painter.setFont(ui::interfaceFont(pixels));
        ui::drawInterfaceText(painter, caption.translated(0, line),
                              strings::get("kindle.restarting_home"), Qt::AlignCenter);
    }
}

Window::Window(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
               QString libraryOverride, const readerota::Installation &running, const QUrl &feed,
               const QString &storageRoot)
    : device(makeDevice()),
      host(readerServices(device, paths.directory)),
      check(readerota::updater(
              this, running, feed, host.integrations.syncNetwork,
              [this] {
                  if (auto *reader = controller.window())
                      return reader->palette();
                  return start->palette();
              },
              qgetenv("KOBALT_KINDLE_RESTART") == "available"
                      ? readerota::Restart([this](int, std::function<void()> cancel) {
                            restartAfterUpdate(std::move(cancel));
                        })
                      : readerota::Restart{})),
      controller(
              paths, std::move(fonts), std::move(placeholder),
              [this, exports = paths.directory + QStringLiteral("/exports")] {
                  auto services = host;
                  services.integrations.checkForUpdate = check;
                  services.integrations.updateWifiConnected = wifiConnected;
#ifdef KOBALT_DEVICE_EVAL
                  scenario::useSyncServer(services);
#endif
                  services.integrations.annotationExporter = [exports](QWidget *widget) {
                      return reader::directoryAnnotationExporter(widget, exports);
                  };
                  return services;
              },
              [this](Qt::ScreenOrientation orientation) {
                  if (!stack)
                      return;
                  const int angle = screen()->angleBetween(Qt::PortraitOrientation, orientation);
                  if (readerAngle == angle)
                      return;
                  readerAngle = angle;
                  sizeCanvas();
                  platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
              }),
      store(paths.directory, std::make_shared<library::LocalSource>()),
      libraryRoot(libraryOverride.isEmpty() ? QDir(storageRoot).filePath("documents")
                                            : QFileInfo(libraryOverride).absoluteFilePath())
{
    setWindowTitle(QStringLiteral("Kobalt"));
    controller.setDocumentCacheDirectory(paths.documentCache());
    controller.setUserDictionaryDirectory(userDictionaries(paths.directory));
    new PointerCancellation(this);
    setObjectName("kindleWindow");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    stack = new QStackedWidget(this);
    layout->addWidget(stack, 1);
    sleepView = new SleepView(this);
    sleepView->setObjectName("kindleSleepView");
    sleepView->setAutoFillBackground(true);
    auto sleepFont = ui::interfaceFont();
    sleepFont.setPixelSize(64);
    sleepView->setFont(sleepFont);
    sleepView->setAlignment(Qt::AlignCenter);
    sleepView->hide();
    retirementView = new QLabel(this);
    retirementView->setObjectName("kindleRetirementView");
    retirementView->setScaledContents(true);
    retirementView->hide();
    connect(device.get(), &Device::sleepingChanged, this, &Window::sleepingChanged);
    connect(device.get(), &Device::sleepFrameChanged, this, &Window::updateSleepView);
    connect(device.get(), &Device::usbRequested, this, [this] {
        exitReason = ReaderLifecycleController::CloseReason::Usb;
        interruptClose();
    });
    connect(device.get(), &Device::lifecycleFailed, this, [this](const QString &error) {
        deviceFailure = true;
        qCritical().noquote() << error;
        interruptClose();
    });
    standby.setInterval(100);
    connect(&standby, &QTimer::timeout, this, [this] {
        auto *reader = controller.window();
        if (!reader || reader->flushBeforeStandby())
            standby.stop();
    });
    qApp->installEventFilter(this);
    // Begin discovery before painting the empty shelf.
    const auto folders = scanLibrary(store, libraryOverride, storageRoot, true);
    const bool available = !folders.isEmpty();
    if (available)
        libraryRoot = folders.first();
    start = new shell::StartScreen(host.display.presentation, store, {}, stack,
                                   available ? folders.join(", ") : libraryRoot,
                                   QGraphicsItem::NoCache);
    if (libraryOverride.isEmpty()) {
        start->setLibraryRescanAction(
                [this, storageRoot] { scanLibrary(store, {}, storageRoot, false); });
    }
    if (check)
        start->setUpdates(check);
    start->setLibraryExitAction([this] { close(); });
    start->setKeyboardFactory(host.integrations.keyboard);
    start->applyLibraryTheme(controller.preferences(), controller.fontInputs());
    canvas = new shell::WidgetCanvas(stack, QGraphicsItem::NoCache);
    canvas->setObjectName("kindleReaderCanvas");
    stack->addWidget(start);
    stack->addWidget(canvas);
    connect(stack, &QStackedWidget::currentChanged, this, [this] {
        if (auto *surface = windowHandle())
            surface->setProperty("kobalt.manualReaderRotation", stack->currentWidget() == canvas);
    });
    platform::setReaderRefreshWindow(this);
    canvas->viewportResized = [this] { sizeCanvas(); };
    canvas->framePainted = [this](const QRegion &) {
        auto *reader = controller.window();
        int direction = 0;
        if (windowHandle()) {
            // Keep a full refresh pending until the QPA flush accepts it.
            if (reader) {
                const auto refresh = platform::takeReaderRefresh(reader);
                if (refresh.pageTurn)
                    direction = refresh.animationDirection;
                if (refresh.clean)
                    windowHandle()->setProperty("kobalt.fullRefresh", true);
            }
            if (closing || device->state().sleeping || stack->currentWidget() != canvas
                || QApplication::activeModalWidget() || retirementView->isVisible())
                direction = 0;
            windowHandle()->setProperty("kobalt.pageTurnDirection", direction);
            if (direction)
                windowHandle()->setProperty("kobalt.pageTurnAngle", readerAngle);
        }
    };
    connect(start, &shell::StartScreen::bookRequested, this,
            [this](const QString &key) { openBook(key); });
    connect(start, &shell::StartScreen::passageRequested, this, &Window::openBook);
    start->bindOpening(controller, [this] { closeBook(); });
    connect(start, &shell::StartScreen::removeBookRequested, &store, &library::Store::removeBook);
    connect(start, &shell::StartScreen::markUnreadRequested, this, [this](const QString &key) {
        if (controller.resetBook(key))
            store.setMark(key, library::Book::Mark::Unread);
        else
            start->showLibraryError(
                    tr("The book's reading settings and position could not be reset."));
    });
    connect(&controller, &ReaderLifecycleController::exitRequested, this, &Window::closeBook);
    connect(start, &shell::StartScreen::openingPresented, this, [this] {
        retirementView->hide();
        retirementView->clear();
    });
    connect(&controller, &ReaderLifecycleController::opened, this, [this] {
        const auto &path = controller.path();
        if (store.index().books.contains(path)) {
            openedKey = path;
            store.setOpened(openedKey);
        }
        controller.enableRecentBooks(store);
        auto *reader = controller.window();
        canvas->setContent(reader);
        stack->setCurrentWidget(canvas);
        start->releaseOpening();
        sizeCanvas();
        reader->show();
        retirementView->hide();
        retirementView->clear();
        if (device->state().sleeping) {
            reader->sleepReader();
            reader->sleepViewReady();
            updateSleepView();
        }
        platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
        emit bookOpened();
    });
    connect(&controller, &ReaderLifecycleController::failed, this, [this](const QString &error) {
        failed = true;
        retirementView->hide();
        retirementView->clear();
        start->showLibraryError(error);
        stack->setCurrentWidget(start);
        emit bookFailed(error);
    });
    connect(&controller, &ReaderLifecycleController::retiring, this, [this] {
        // Keep the interactive save retry visible until the update close succeeds.
        if ((closing && exitReason == ReaderLifecycleController::CloseReason::Interactive)
            || stack->currentWidget() != canvas || !controller.window())
            return;
        // Reader destruction precedes asynchronous engine/resource cleanup.
        // Retain its visible frame until the Library can replace it.
        retirementView->setPixmap(grab());
        retirementView->setGeometry(rect());
        retirementView->show();
        retirementView->raise();
        if (device->state().sleeping)
            sleepView->raise();
    });
    connect(&controller, &ReaderLifecycleController::closed, this, [this] {
        shell::recordLibraryProgress(controller, store, openedKey);
        start->applyLibraryTheme(controller.preferences(), controller.fontInputs());
        const auto recent = controller.takeRecentBook(store);
        if (!closing && !device->state().sleeping && !recent.isEmpty()) {
            openBook(recent);
            return;
        }
        if (!closing)
            controller.prepareReaderControls(readerPixels());
        if (!failed)
            start->showLibrary();
        stack->setCurrentWidget(start);
        this->layout()->activate();
        sizeCanvas();
        retirementView->hide();
        retirementView->setPixmap({});
        if (device->state().sleeping)
            updateSleepView();
        platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
        repaint();
        emit bookClosed();
        if (closing)
            close();
    });
    connect(device.get(), &Device::initializedChanged, this, [this] {
        if (device->initialized() && !pendingOpen.isEmpty()) {
            const auto path = pendingOpen;
            openBook(path, std::exchange(pendingPosition, {}),
                     std::exchange(pendingFingerprint, {}));
        }
        if (device->powerReady() && std::exchange(announceLibraryWhenReady, false))
            announceUpdate({});
        if (device->initialized()) {
            platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
            update();
        }
    });
    QTimer::singleShot(0, this, [this, available] {
        controller.prepareReaderControls(readerPixels());
        if (!available)
            start->showLibraryError(tr("Library folder %1 does not exist.").arg(libraryRoot));
    });
}

void Window::startDeviceLifecycle()
{
    device->startLifecycle(qEnvironmentVariable("KOBALT_KINDLE_POWER_BRIDGE",
                                                QCoreApplication::applicationDirPath()
                                                        + QStringLiteral("/kobalt-power-bridge")));
}
#ifdef KOBALT_KINDLE_NATIVE_TESTING
bool Window::deviceInitialized() const
{
    return device->initialized();
}

void Window::simulatePowerEvent(const QByteArray &event)
{
    device->simulatePowerEvent(event);
}

void Window::simulateBattery(int percent, bool charging)
{
    device->simulateBattery(percent, charging);
}
#endif
QImage Window::librarySleepFrame() const
{
    return shell::librarySleepFrame(controller, store, size(), device->state().battery,
                                    QTime::currentTime().toString("HH:mm"), false);
}

void Window::updateSleepView()
{
    if (!device->state().sleeping)
        return;
    if (windowHandle())
        ::kindle::requestSleepFrame(*windowHandle());
    sleepView->setGeometry(rect());
    const auto frame = stack->currentWidget() == start ? librarySleepFrame() : device->sleepFrame();
    if (frame.isNull()) {
        sleepView->setPixmap({});
        sleepView->setText(tr("Kobalt\nSleeping"));
    } else {
        sleepView->setPixmap(QPixmap::fromImage(frame).scaled(size(), Qt::KeepAspectRatio,
                                                              Qt::SmoothTransformation));
    }
    sleepView->show();
    sleepView->raise();
    platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
}

void Window::sleepingChanged(bool sleeping)
{
    if (windowHandle()) {
        windowHandle()->setProperty("kobalt.inputBlocked", sleeping);
        QEvent cancel(QEvent::UngrabMouse);
        QCoreApplication::sendEvent(windowHandle(), &cancel);
    }
    // A book that is still opening goes to sleep when it is presented.
    auto *reader = controller.reading() ? controller.window() : nullptr;
    if (sleeping) {
        if (reader) {
            reader->sleepReader();
            reader->sleepViewReady();
            standby.start();
        } else if (start->libraryShown()) {
            start->library()->prepareForSleep();
        }
        updateSleepView();
    } else {
        standby.stop();
        if (windowHandle())
            ::kindle::wakeDisplay(*windowHandle());
        sleepView->hide();
        if (std::exchange(announceLibraryWhenReady, false))
            announceUpdate({});
        if (restartRequested && !closing)
            QTimer::singleShot(0, this, [this] {
                if (restartRequested)
                    restartAfterUpdate();
            });
        if (reader) {
            reader->prepareWake();
            reader->wakeReader();
        }
        sizeCanvas();
        platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
        update();
    }
}

Window::~Window()
{
    qApp->removeEventFilter(this);
    standby.stop();
    device->stop();
    platform::setReaderRefreshWindow(nullptr);
    // The start screen's destructor disconnects Store callbacks.
    delete stack;
}

bool Window::libraryContains(const QString &path) const
{
    return store.index().books.contains(QFileInfo(path).absoluteFilePath());
}

void Window::sizeCanvas()
{
    const QSize panel = readerPixels();
    if (panel.isEmpty())
        return;
    const qreal scale = preview
            ? qMin(qreal(width()) / panel.width(), qreal(height()) / panel.height())
            : 1.0 / canvas->devicePixelRatioF();
    if (preview)
        start->setLibraryScale(panel, scale, true, 1);
    const QSize pixels = readerAngle % 180 ? panel.transposed() : panel;
    if (canvas->content)
        canvas->content->resize(pixels);
    canvas->setSceneRect(QRectF(QPointF(), pixels));
    canvas->setTransform(QTransform::fromScale(scale, scale).rotate(readerAngle));
}

void Window::setPreview(bool enabled)
{
    preview = enabled;
    sizeCanvas();
}

QSize Window::readerPixels() const
{
    if (preview)
        return { 1236, 1648 };
    // The hidden canvas has not received its first resize yet. Open at the
    // space allocated to it, rather than paginating at its default size.
    const auto size = stack->contentsRect().size();
    const auto dpr = canvas->devicePixelRatioF();
    return { qRound(size.width() * dpr), qRound(size.height() * dpr) };
}

void Window::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    retirementView->setGeometry(rect());
    sizeCanvas();
    updateSleepView();
}

#ifdef KOBALT_DEVICE_EVAL
void Window::startBenchmark(scenario::DeviceRun &run, const QString &config)
{
    run.header["target"] = "kindle";
    run.header["display_profile"] = qEnvironmentVariable("KOBALT_KINDLE_DISPLAY_PROFILE");
    run.start(*this, controller, *canvas, readerServices(device, config),
              [this](const QString &path) { openBook(path); });
}
#endif

void Window::announceUpdate(const QString &book)
{
    if (closing || deviceFailure || !controller.idle() || !pendingOpen.isEmpty())
        return;
    if (book.isEmpty() && (!device->powerReady() || device->state().sleeping)) {
        announceLibraryWhenReady = true;
        return;
    }
    if (store.available() && (!book.isEmpty() || QFileInfo(libraryRoot).isDir()))
        readerota::announceUpdate(this, controller, start, book);
}

void Window::resumeAfterUpdate(const QString &resumeFile, bool updated)
{
    // Only an empty handoff means Library. A failed read or a missing book
    // cannot confirm that we returned to the previous screen.
    mainthread::blocking("Read Kindle update handoff");
    QFile file(resumeFile);
    if (!QFileInfo(file).isFile() || !file.open(QFile::ReadOnly) || file.size() > 4096)
        return;
    const auto bytes = file.read(4097);
    if (file.error() != QFile::NoError || bytes.size() != file.size() || bytes.contains('\0'))
        return;
    const auto path = QFile::decodeName(bytes);
    if (!bytes.isEmpty()) {
        if (!QDir::isAbsolutePath(path) || !QFileInfo(path).isFile())
            return;
        QTimer::singleShot(0, this, [this, path] {
            resumePath = path;
            openBook(path);
        });
    }
    if (updated)
        announceUpdate(path);
}

void Window::openBook(const QString &path, const QString &position, const QString &fingerprint)
{
    if (closing || finishingSettings || !controller.idle())
        return;
    announceLibraryWhenReady = false;
    if (!device->initialized()) {
        pendingOpen = path;
        pendingPosition = position;
        pendingFingerprint = fingerprint;
        start->showOpening(QFileInfo(path).absoluteFilePath());
        return;
    }
    const bool resuming = std::exchange(pendingOpen, {}) == path;
    const auto absolute = QFileInfo(path).absoluteFilePath();
    // Relaunching on the last page must not start a new reading.
    const bool restart = std::exchange(resumePath, {}) != absolute
            && store.index().books.value(absolute).status() == library::Status::Finished;
    if (!store.index().books.contains(absolute))
        store.addBook(absolute);
    failed = false;
    if (!resuming) {
        using Origin = shell::StartScreen::Origin;
        start->showOpening(absolute,
                           retirementView->isVisible() ? Origin::HeldFrame : Origin::Library);
    }
    stack->setCurrentWidget(start);
    // Use the allocated reading area before the hidden canvas is first shown.
    layout()->activate();
    auto thumbnail = start->openingThumbnail();
    if (resuming && thumbnail.isNull()) {
        // Startup can finish indexing the book after the first paint.
        const bool showCover =
                start->library()->readerPreferences().value("show_opening_cover").toBool(true);
        thumbnail = start->library()->cachedCover(absolute, showCover);
        if (showCover && !thumbnail.isNull())
            start->setCover(thumbnail);
    }
    controller.open(absolute, readerPixels(), {}, restart, position, thumbnail, fingerprint);
}

void Window::closeBook()
{
    if (!pendingOpen.isEmpty()) {
        pendingOpen.clear();
        pendingPosition.clear();
        pendingFingerprint.clear();
        start->showLibrary();
    }
    controller.close();
}

void Window::restartAfterUpdate(std::function<void()> cancel)
{
    if (closing || deviceFailure || exitReason == ReaderLifecycleController::CloseReason::Usb)
        return;
    if (cancel)
        cancelUpdate = std::move(cancel);
    restartRequested = true;
    if (device->state().sleeping)
        return;
    if (controller.reading())
        resumePath = controller.path();
    close();
}

void Window::interruptClose()
{
    // USB, TERM and device failure must still be able to supersede an
    // interactive save retry while the firmware is withdrawing input.
    restartRequested = false;
    if (exitReason != ReaderLifecycleController::CloseReason::Usb)
        exitReason = ReaderLifecycleController::CloseReason::Shutdown;
    if (closing && !controller.idle())
        controller.requestClose(exitReason);
    close();
}

void Window::closeEvent(QCloseEvent *event)
{
    readerota::cancelTransfers();
    if (controller.idle()) {
        // Update Now and Exit Kobalt can both arrive from Library Settings.
        // Firmware shutdown must still be able to interrupt the write.
        if (exitReason == ReaderLifecycleController::CloseReason::Interactive && !closing
            && (finishingSettings || (start->libraryShown() && start->library()->settingsOpen()))) {
            event->ignore();
            if (std::exchange(finishingSettings, true))
                return;
            start->finishSettingsForOpen([this](bool saved) {
                finishingSettings = false;
                if (closing)
                    return;
                if (!saved) {
                    restartRequested = false;
                    if (auto cancel = std::exchange(cancelUpdate, {}))
                        cancel();
                    return;
                }
                if (!device->state().sleeping)
                    close();
            });
            return;
        }
        if (!restartRequested && QGuiApplication::platformName() == QStringLiteral("kindle")
            && !deviceFailure && !device->state().sleeping && !exitFrameReady) {
            event->ignore();
            if (!std::exchange(exitFramePending, true)) {
                closing = true;
                pendingOpen.clear();
                const auto mode = qgetenv("KOBALT_KINDLE_STOCK_UI_RUNNING") == "0"
                        ? Splash::Mode::Restarting
                        : Splash::Mode::Returning;
                auto *splash = new Splash(mode, this);
                splash->setGeometry(rect());
                splash->show();
                windowHandle()->setProperty("kobalt.inputBlocked", true);
                windowHandle()->setProperty("kobalt.exitRequested", true);
                platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
                repaint();
                // A failed driver must not prevent saved-state shutdown and
                // launcher recovery. The kernel's refresh wait is five seconds.
                QTimer::singleShot(6500, this, [this] {
                    if (!exitFrameReady) {
                        qWarning("kindle: exit feedback was not acknowledged before recovery");
                        exitFrameReady = true;
                        close();
                    }
                });
            }
            return;
        }
        closing = true;
        pendingOpen.clear();
        store.save();
        event->accept();
        return;
    }
    event->ignore();
    // Exit Kobalt is voluntary even when the supervisor cannot restart
    // again. Firmware exits and a sleeping device cannot wait for Retry.
    if (!std::exchange(closing, true)) {
        if (device->state().sleeping
            && exitReason == ReaderLifecycleController::CloseReason::Interactive)
            exitReason = ReaderLifecycleController::CloseReason::Shutdown;
        controller.requestClose(exitReason);
    }
}

bool Window::eventFilter(QObject *object, QEvent *event)
{
    // A download can finish while the reader sleeps. Keep the dialog for
    // wake without letting its show or raise replace the sleep frame.
    if ((event->type() == QEvent::Show || event->type() == QEvent::ZOrderChange)
        && object->parent() == this && sleepView->isVisible()
        && dynamic_cast<ui::ModalOverlay *>(object))
        sleepView->raise();
    if (object == windowHandle() && event->type() == QEvent::DynamicPropertyChange
        && static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName()
                == "kobalt.exitPresented"
        && object->property("kobalt.exitPresented").toBool() && exitFramePending) {
        exitFrameReady = true;
        QTimer::singleShot(0, this, &QWidget::close);
    }
    if (object == qApp && event->type() == QEvent::DynamicPropertyChange
        && static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName()
                == "kobalt.displayFailure") {
        deviceFailure = true;
        interruptClose();
    }
    if (object == windowHandle()
        && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        auto *key = static_cast<QKeyEvent *>(event);
        const int direction = pageButtonDirection(key->key());
        if (direction && stack->currentWidget() == canvas) {
            // The application reader is embedded in a graphics view. Route
            // device keys from the host window without depending on focus
            // inside the embedded widget.
            if (event->type() == QEvent::KeyPress && !key->isAutoRepeat() && !closing
                && !device->state().sleeping) {
                if (auto *reader = controller.window()) {
                    device->activity();
                    for (auto *child : children()) {
                        auto *modal = dynamic_cast<ui::ModalOverlay *>(child);
                        if (modal && modal->isVisible() && modal->inputBarrier()) {
                            event->accept();
                            return true;
                        }
                    }
                    reader->physicalPageButton(key->key(), direction);
                }
            }
            event->accept();
            return true;
        }
    }
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick
        || event->type() == QEvent::MouseMove || event->type() == QEvent::TouchBegin
        || event->type() == QEvent::TouchUpdate || event->type() == QEvent::TouchEnd) {
        if (device->state().sleeping)
            return true;
        if (event->type() == QEvent::MouseButtonPress
            || event->type() == QEvent::MouseButtonDblClick || event->type() == QEvent::TouchBegin)
            device->activity();
    }
    return QWidget::eventFilter(object, event);
}
} // namespace kobalt::kindle
