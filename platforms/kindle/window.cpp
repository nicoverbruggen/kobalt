#include "window.h"
#include "services.h"
#include "device.h"
#include "pointer_cancellation.h"
#include "qpa/sleep_frame.h"
#include "platforms/standalone/canvas.h"
#include "platforms/standalone/start_screen.h"
#include "app/library/library_view.h"
#include "app/reader/views/annotation_exporter.h"
#include "app/reader/views/sleep_screen.h"
#include "support/strings.h"
#include "platform/api/reader_refresh.h"
#include "ui/style/fonts.h"
#include <QCloseEvent>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QImageReader>
#include <QTime>
#include <QApplication>
#include <QWindow>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <utility>

namespace kobalt::kindle {
namespace {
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

Window::Window(storage::Paths paths, EngineFontInputs fonts, QString placeholder, QString root)
    : device(makeDevice()),
      controller(
              paths, std::move(fonts), std::move(placeholder),
              [device = device, exports = paths.directory + QStringLiteral("/exports")] {
                  auto services = readerServices(device);
                  services.annotationExporter = [exports](QWidget *widget) {
                      return reader::directoryAnnotationExporter(widget, exports);
                  };
                  return services;
              },
              [](Qt::ScreenOrientation) {}),
      store(paths.directory, std::make_shared<library::LocalSource>()),
      libraryRoot(QFileInfo(root).absoluteFilePath())
{
    setWindowTitle(QStringLiteral("Kobalt"));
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
    connect(device.get(), &Device::usbRequested, this, &QWidget::close);
    connect(device.get(), &Device::lifecycleFailed, this, [this](const QString &error) {
        deviceFailure = true;
        qCritical().noquote() << error;
        close();
    });
    standby.setInterval(100);
    connect(&standby, &QTimer::timeout, this, [this] {
        auto *reader = controller.window();
        if (!reader || reader->flushBeforeStandby())
            standby.stop();
    });
    qApp->installEventFilter(this);
    start = new standalone::StartScreen(readerServices(device).presentation, store, {}, stack);
    start->setLibraryExitAction([this] { close(); });
    start->setKeyboardFactory(readerServices(device).keyboard);
    start->applyLibraryTheme(controller.preferences(), controller.fontSources());
    canvas = new standalone::WidgetCanvas(stack);
    canvas->setObjectName("kindleReaderCanvas");
    stack->addWidget(start);
    stack->addWidget(canvas);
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
        }
    };
    connect(start, &standalone::StartScreen::bookRequested, this,
            [this](const QString &key) { openBook(key); });
    connect(start, &standalone::StartScreen::passageRequested, this, &Window::openBook);
    connect(start, &standalone::StartScreen::exitRequested, this, &Window::closeBook);
    const auto fixedFolderNotice = [this] {
        start->showLibraryError(
                tr("Copy EPUB books to %1, then choose Rescan all folders in Library folders. "
                   "Another folder can be selected with the --library launch option.")
                        .arg(libraryRoot));
    };
    connect(start, &standalone::StartScreen::libraryOpenRequested, this, fixedFolderNotice);
    connect(start, &standalone::StartScreen::addFolderRequested, this, fixedFolderNotice);
    connect(start, &standalone::StartScreen::removeFolderRequested, &store,
            &library::Store::removeFolder);
    connect(start, &standalone::StartScreen::removeBookRequested, &store,
            &library::Store::removeBook);
    connect(start, &standalone::StartScreen::markUnreadRequested, this, [this](const QString &key) {
        if (controller.resetBook(key))
            store.setMark(key, library::Book::Mark::Unread);
        else
            start->showLibraryError(
                    tr("The book's reading settings and position could not be reset."));
    });
    connect(&controller, &standalone::ReaderController::openingProgress, start,
            &standalone::StartScreen::setProgress);
    connect(&controller, &standalone::ReaderController::reopeningBook, start,
            &standalone::StartScreen::setReopening);
    connect(&controller, &standalone::ReaderController::openingCover, start,
            &standalone::StartScreen::setCover);
    connect(&controller, &standalone::ReaderController::exitRequested, this, &Window::closeBook);
    connect(&controller, &standalone::ReaderController::opened, this, [this] {
        auto *reader = controller.window();
        canvas->setContent(reader);
        stack->setCurrentWidget(canvas);
        start->releaseOpening();
        sizeCanvas();
        reader->show();
        reader->checkpoint();
        if (device->state().sleeping) {
            reader->sleepReader();
            reader->sleepViewReady();
            updateSleepView();
        }
        platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
        emit bookOpened();
    });
    connect(&controller, &standalone::ReaderController::failed, this, [this](const QString &error) {
        failed = true;
        start->showLibraryError(error);
        stack->setCurrentWidget(start);
        emit bookFailed(error);
    });
    connect(&controller, &standalone::ReaderController::retiring, this, [this] {
        if (stack->currentWidget() != canvas || !controller.window())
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
    connect(&controller, &standalone::ReaderController::closed, this, [this] {
        recordProgress();
        start->applyLibraryTheme(controller.preferences(), controller.fontSources());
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
        if (!pendingOpen.isEmpty())
            openBook(std::exchange(pendingOpen, {}), std::exchange(pendingPosition, {}));
        if (device->initialized()) {
            platform::requestRefresh(this, platform::RefreshIntent::CleanPage);
            update();
        }
    });
    QTimer::singleShot(0, this, [this] {
        if (!QFileInfo(libraryRoot).isDir()) {
            start->showLibraryError(tr("Library folder %1 does not exist.").arg(libraryRoot));
            return;
        }
        bool known = false;
        for (const auto &folder : store.index().folders)
            known = known || folder.key == libraryRoot;
        if (!known)
            store.addFolder({ libraryRoot, QFileInfo(libraryRoot).fileName() });
        else if (store.index().settings.checkAtStart)
            store.scan();
    });
}

void Window::startDeviceLifecycle()
{
    device->startLifecycle(qEnvironmentVariable("KOBALT_KINDLE_POWER_BRIDGE",
                                                QCoreApplication::applicationDirPath()
                                                        + QStringLiteral("/kobalt-power-bridge")));
}
#ifdef KOBALT_KINDLE_NATIVE_TESTING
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
    const auto preferences = controller.preferences();
    const auto picked = sleep::randomStatus(preferences) ? sleep::pickStatus(sleep::Design::Random)
                                                         : sleep::Design::Bookmark;
    const auto look = sleep::look(preferences, false, picked);
    if (look.mode == sleep::Mode::Stock)
        return {};

    const library::Book *last = nullptr;
    for (const auto &book : store.index().books)
        if (!book.hidden && book.mark != library::Book::Mark::Unread && book.opened > 0
            && (!last || book.opened > last->opened))
            last = &book;

    sleep::Snapshot shot;
    shot.design = look.design;
    shot.tile = look.tile;
    shot.mode = look.mode;
    shot.dimPage = false;
    shot.dark = preferences.value("dark_mode").toBool();
    shot.details.clock = QTime::currentTime().toString("HH:mm");
    shot.details.greeting = preferences.value(sleep::greetingKey).toString();
    const auto saved = last ? controller.savedState(last->key) : QJsonObject{};
    shot.place = sleep::place(preferences, saved.value("sleep_positions").toObject(), look);
    if (last && !saved.isEmpty()) {
        shot.percent = last->status() == library::Status::Finished ? 100 : last->percent;
        shot.progress =
                strings::get("sleep.percent_read").arg(reader::sleepPercentText(shot, true));
        if (saved.value("hide_book_on_sleep_screen").toBool()) {
            shot = sleep::privateSnapshot(size(), preferences, shot, true, false, picked);
        } else {
            shot.details.title = last->displayTitle();
            shot.details.author = last->author;
            // With no open page, use the cached cover as the book backdrop.
            if (look.mode != sleep::Mode::Plain && !last->cover.isEmpty()) {
                QImageReader coverReader(store.coverPath(last->cover));
                const auto dimensions = coverReader.size();
                if (dimensions.isValid() && dimensions.width() <= 1024
                    && dimensions.height() <= 1024) {
                    const auto cover = coverReader.read();
                    if (!cover.isNull()) {
                        shot.image = reader::sleepCoverBackground(cover, size());
                        shot.coverArea = sleep::coverArea(cover.size(), size());
                    }
                }
            }
        }
    }
    if (shot.image.isNull()) {
        if (look.design == sleep::Design::Cover
            || (look.tile == sleep::Tile::None && sleep::tiled(look.design)))
            return {};
        shot.image = QImage(size(), QImage::Format_RGB32);
        shot.image.fill(shot.dark ? Qt::black : Qt::white);
    }
    const auto battery = device->state().battery;
    const auto status = battery.fullyCharged ? reader::SleepStatus::Charged
            : battery.charging               ? reader::SleepStatus::Charging
                                             : reader::SleepStatus::Sleeping;
    auto backdrop = std::exchange(shot.image, {});
    return reader::sleepDesignImage(std::move(backdrop), shot, battery.percent, status);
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
    if (sleeping) {
        if (auto *reader = controller.window()) {
            reader->sleepReader();
            reader->sleepViewReady();
            standby.start();
        }
        updateSleepView();
    } else {
        standby.stop();
        if (windowHandle())
            ::kindle::wakeDisplay(*windowHandle());
        sleepView->hide();
        if (auto *reader = controller.window()) {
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
    if (preview) {
        const QSize pixels(1236, 1648);
        const qreal scale =
                qMin(qreal(width()) / pixels.width(), qreal(height()) / pixels.height());
        if (auto *reader = controller.window())
            reader->resize(pixels);
        canvas->setTransform(QTransform::fromScale(scale, scale));
        canvas->setSceneRect(QRectF(QPointF(), pixels));
        start->setLibraryScale(pixels, scale, true, 1);
    } else {
        canvas->fitContent();
    }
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

void Window::recordProgress()
{
    if (openedKey.isEmpty())
        return;
    const auto progress = library::savedProgress(controller.savedState(openedKey));
    store.setProgress(std::exchange(openedKey, {}), progress.percent, progress.finished);
}

void Window::openBook(const QString &path, const QString &position)
{
    if (closing || !controller.idle())
        return;
    if (!device->initialized()) {
        pendingOpen = path;
        pendingPosition = position;
        start->showOpening();
        return;
    }
    const auto absolute = QFileInfo(path).absoluteFilePath();
    if (store.index().books.contains(absolute) || store.addBook(absolute)) {
        openedKey = absolute;
        store.setOpened(absolute);
    }
    failed = false;
    start->showOpening(absolute, controller.preferences().value("show_opening_cover").toBool(true));
    stack->setCurrentWidget(start);
    // Use the allocated reading area before the hidden canvas is first shown.
    layout()->activate();
    controller.open(absolute, readerPixels(), {}, false, position);
}

void Window::closeBook()
{
    if (!pendingOpen.isEmpty()) {
        pendingOpen.clear();
        pendingPosition.clear();
        start->showLibrary();
    }
    controller.close();
}

void Window::closeEvent(QCloseEvent *event)
{
    if (controller.idle()) {
        if (QGuiApplication::platformName() == QStringLiteral("kindle") && !deviceFailure
            && !device->state().sleeping && !exitFrameReady) {
            event->ignore();
            if (!std::exchange(exitFramePending, true)) {
                closing = true;
                pendingOpen.clear();
                sleepView->setText(
                        QStringLiteral(
                                "<div>%1</div><div style='font-size:32px; margin-top:24px'>%2</div>")
                                .arg(tr("Returning to Kindle…").toHtmlEscaped(),
                                     tr("This may take a few minutes.").toHtmlEscaped()));
                sleepView->setGeometry(rect());
                sleepView->show();
                sleepView->raise();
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
    if (!std::exchange(closing, true))
        controller.close();
}

bool Window::eventFilter(QObject *object, QEvent *event)
{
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
        close();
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
