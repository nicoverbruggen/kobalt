#include "app/reader/annotations/annotation_exporter.h"
#include "app/reader/sleep/sleep_screen.h"
#include "window.h"
#include "device_frame.h"
#include "refresh_simulation.h"
#include "app/library/library_view.h"
#include "services.h"
#include "hosts/shared/library_sleep_frame.h"
#include "hosts/shared/canvas.h"
#include "hosts/shared/library_progress.h"
#include "hosts/shared/start_screen.h"
#include "platform/api/safe_area.h"
#include "publication/book_provider.h"
#include "support/reading_density.h"
#include "ui/style/scale.h"
#include "ui/style/metrics.h"
#include "ui/input/hold_timer.h"
#include "ui/controls/icons.h"
#include <QAbstractItemView>
#include <QActionGroup>
#include <QComboBox>
#include <QStatusBar>
#include <QSlider>
#include <QScrollArea>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QLabel>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QFile>
#include <lunasvg.h>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QToolBar>
#include <QToolTip>
#include <QPainter>
#include <QtMath>
#include <QTime>
#include <QScreen>
#include <QWindow>
#include <QShowEvent>
#include <QCursor>
#include <QMouseEvent>

static void initializeDesktopArtwork()
{
    Q_INIT_RESOURCE(desktop_artwork);
}

namespace kobalt::desktop {
// Two reader pixels per Mac point match the 300 PPI controls on a Retina
// display. Keep that scale on other displays so moving the window does not
// change the controls' apparent size.
constexpr qreal readerPixelsPerPoint = 2.0;

class ToolbarLogo final : public QWidget
{
public:
    explicit ToolbarLogo(QWidget *parent) : QWidget(parent)
    {
        setObjectName("desktopLogo");
        setAccessibleName(tr("Kobalt"));
        setFixedSize(28, 28);
        initializeDesktopArtwork();
        QFile artwork(":/desktop/kobalt-platform-android.svg");
        if (artwork.open(QIODevice::ReadOnly))
            svg = lunasvg::Document::loadFromData(artwork.readAll().toStdString());
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!svg)
            return;
        const qreal dpr = devicePixelRatioF();
        if (image.isNull() || image.devicePixelRatio() != dpr) {
            auto bitmap = svg->renderToBitmap(qRound(width() * dpr), qRound(height() * dpr));
            image = QImage(bitmap.data(), bitmap.width(), bitmap.height(), bitmap.stride(),
                           QImage::Format_ARGB32_Premultiplied)
                            .copy();
            image.setDevicePixelRatio(dpr);
        }
        QPainter painter(this);
        painter.drawImage(QPoint(), image);
    }

private:
    std::unique_ptr<lunasvg::Document> svg;
    QImage image;
};

// The toolbar controls look like Mac toolbar buttons with Kobalt's icons:
// rounded corners, a soft border, a light fill on hover and a darker fill
// while pressed or on. Their colours come from the text colour, so they
// follow the Mac's dark mode.
constexpr int toolbarControlHeight = 32;

static void paintToolbarControl(QPainter &painter, const QWidget *control, bool pressed)
{
    painter.setRenderHint(QPainter::Antialiasing);
    QColor ink = control->palette().color(QPalette::WindowText);
    QColor fill = ink;
    fill.setAlphaF(pressed ? 0.16 : control->underMouse() && control->isEnabled() ? 0.07 : 0);
    ink.setAlphaF(0.22);
    painter.setPen(QPen(ink, 1));
    painter.setBrush(fill);
    painter.drawRoundedRect(QRectF(control->rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
}

class PreviewPicker final : public QComboBox
{
public:
    explicit PreviewPicker(QWidget *parent) : QComboBox(parent)
    {
        setFocusPolicy(Qt::NoFocus);
        setFixedHeight(toolbarControlHeight);
        // The Mac style adds layout margins around its own controls.
        setAttribute(Qt::WA_LayoutUsesWidgetRect);
        setAttribute(Qt::WA_Hover);
    }

    // Wide enough for the longest choice, the caret and the margins.
    QSize sizeHint() const override
    {
        // Fractional widths, rounded up, so the longest choice is never elided.
        const QFontMetricsF metrics(font());
        qreal text = 0;
        for (int i = 0; i < count(); ++i)
            text = qMax(text, metrics.horizontalAdvance(itemText(i)));
        return { qCeil(text) + 2 + caret + 3 * margin, toolbarControlHeight };
    }

    // A picker never cuts off a choice; the window's minimum width grows instead.
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        paintToolbarControl(painter, this, view()->isVisible());
        const QColor ink = palette().color(QPalette::WindowText);
        painter.setPen(ink);
        const int textWidth = width() - caret - 3 * margin;
        painter.drawText(QRect(margin, 0, textWidth, height()), Qt::AlignVCenter | Qt::AlignLeft,
                         fontMetrics().elidedText(currentText(), Qt::ElideRight, textWidth));
        ui::controlIcon(ui::ControlIcon::Down, ink)
                .paint(&painter,
                       QRect(width() - margin - caret, (height() - caret) / 2, caret, caret));
    }

private:
    static constexpr int caret = 14, margin = 10;
};

class PreviewButton : public QPushButton
{
public:
    PreviewButton(ui::ControlIcon icon, const QString &name, QWidget *parent)
        : QPushButton(parent), icon(icon)
    {
        setAccessibleName(name);
        setFocusPolicy(Qt::NoFocus);
        setFixedSize(40, toolbarControlHeight);
        setAttribute(Qt::WA_LayoutUsesWidgetRect);
        setAttribute(Qt::WA_Hover);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        paintToolbarControl(painter, this, isDown() || isChecked());
        const int size = 22;
        ui::controlIcon(icon, palette().color(QPalette::WindowText))
                .paint(&painter, QRect((width() - size) / 2, (height() - size) / 2, size, size));
    }

private:
    ui::ControlIcon icon;
};

class PowerButton final : public PreviewButton
{
public:
    PowerButton(QWidget *parent, std::function<void()> shutDown)
        : PreviewButton(ui::ControlIcon::Power, tr("Power"), parent), shutDown(std::move(shutDown))
    {
        hold.setSingleShot(true);
        hold.setInterval(ui::metrics::input::longPressMilliseconds);
        connect(&hold, &QTimer::timeout, this, &PowerButton::finishHold);
    }

protected:
    bool event(QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::Leave:
        case QEvent::TouchCancel:
        case QEvent::WindowDeactivate:
        case QEvent::Hide:
        case QEvent::UngrabMouse:
            hold.stop();
            setDown(false);
            break;
        default:
            break;
        }
        return PreviewButton::event(event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        PreviewButton::mousePressEvent(event);
        if (event->button() == Qt::LeftButton && isDown()) {
            held = false;
            hold.start(event);
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) {
            if (hold.finish(event) && rect().contains(event->position().toPoint()))
                finishHold();
            if (held) {
                held = false;
                setDown(false);
                event->accept();
                return;
            }
        }
        PreviewButton::mouseReleaseEvent(event);
    }

private:
    void finishHold()
    {
        if (!isDown() || !isEnabled())
            return;
        held = true;
        setDown(false);
        shutDown();
    }

    ui::HoldTimer hold;
    bool held = false;
    std::function<void()> shutDown;
};

Window::Window(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
               std::function<QString()> clock,
               std::function<void(ReaderHostServices &)> configureServices)
    : clockSource(std::move(clock)),
      configureServices(std::move(configureServices)),
      controller(
              paths, std::move(fonts), std::move(placeholder), [this] { return hostServices(); },
              [](Qt::ScreenOrientation) {}),
      store(paths.directory, std::make_shared<library::LocalSource>())
{
    // Desktop offers no color schemes. A test can configure the host as
    // Android to check that path.
    hostColorSchemes = hostServices().display.colorSchemes;
    setWindowTitle(QStringLiteral(""));
    setMinimumSize(420, 500);
    resize(800, 1136);
    setAcceptDrops(true);
    // Keep book settings and UI metrics in the same 300 PPI coordinates in
    // every mode. Only the preview transform depends on the Mac display.
    readingPpi.store(300);
    ui::setDensity(300);
    stage = new QWidget;
    auto palette = stage->palette();
    palette.setColor(QPalette::Window, Qt::white);
    palette.setColor(QPalette::Base, Qt::white);
    stage->setPalette(palette);
    stage->setAutoFillBackground(true);
    scroller = new QScrollArea(this);
    scroller->setObjectName("desktopStageScroller");
    scroller->setFrameShape(QFrame::NoFrame);
    scroller->setPalette(palette);
    // sizeCanvas sets the stage's size.
    scroller->setWidgetResizable(false);
    scroller->setWidget(stage);
    setCentralWidget(scroller);
    // The status bar's zoom controls. sizeCanvas reads them from the start.
    zoomAutomatic = new QCheckBox(tr("Automatic"));
    zoomAutomatic->setObjectName("desktopZoomAutomatic");
    zoomAutomatic->setToolTip(tr("Fit the device to the window."));
    zoomAutomatic->setChecked(true);
    zoomSlider = new QSlider(Qt::Horizontal);
    zoomSlider->setObjectName("desktopZoomSlider");
    zoomSlider->setAccessibleName(tr("Device size"));
    zoomSlider->setToolTip(tr("Size the device as a percentage of its real size on this display."));
    zoomSlider->setRange(25, 200);
    zoomSlider->setValue(100);
    zoomSlider->setSingleStep(5);
    zoomSlider->setPageStep(25);
    zoomSlider->setFixedWidth(160);
    zoomLabel = new QLabel;
    zoomLabel->setObjectName("desktopZoomLabel");
    zoomLabel->setFixedWidth(zoomLabel->fontMetrics().horizontalAdvance(tr("%1%").arg(200)));
    zoomLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    zoomLabel->setText(tr("%1%").arg(zoomSlider->value()));
    zoomLabel->setEnabled(false);
    deviceFrame = new DeviceFrame(stage);
    deviceFrame->hide();
    stack = new QStackedWidget(stage);
    // Covers the screen while the emulated device sleeps or is off, and
    // takes the taps a sleeping device would ignore.
    offScreen = new QLabel(stage);
    offScreen->setObjectName("desktopOffScreen");
    offScreen->setAlignment(Qt::AlignCenter);
    offScreen->setAutoFillBackground(true);
    offScreen->setPalette(palette);
    offScreen->hide();
    reloadFrame = new QLabel(stage);
    reloadFrame->setObjectName("desktopReloadFrame");
    reloadFrame->setScaledContents(true);
    reloadFrame->hide();
    connect(deviceFrame->previous, &QPushButton::clicked, this, [this] { turnPage(-1, true); });
    connect(deviceFrame->next, &QPushButton::clicked, this, [this] { turnPage(1, true); });
    auto *toolbar = addToolBar(tr("Preview Toolbar"));
    toolbar->setObjectName("desktopPreviewToolbar");
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    screenPicker = new PreviewPicker(toolbar);
    screenPicker->setObjectName("desktopScreenPicker");
    screenPicker->setAccessibleName(tr("Reader screen"));
    screenPicker->addItems({ tr("Fill window"), tr("6-inch e-reader"),
                             tr("7-inch e-reader with buttons"), tr("5.8-inch smartphone") });
    screenPicker->setCurrentIndex(screenPreset);
    screenPicker->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    resolutionPicker = new PreviewPicker(toolbar);
    resolutionPicker->setObjectName("desktopResolutionPicker");
    resolutionPicker->setAccessibleName(tr("Rendering resolution"));
    resolutionPicker->setToolTip(tr(
            "Change preview sharpness without changing the book layout. Native uses the display resolution."));
    resolutionPicker->addItem(tr("212 DPI"), 212);
    resolutionPicker->addItem(tr("300 DPI"), 300);
    resolutionPicker->addItem(tr("Native"), 0);
    resolutionPicker->setCurrentIndex(resolutionPicker->findData(renderingDpi));
    // Kobo's Large Print and Android's font size set the same scale.
    textSizePicker = new PreviewPicker(toolbar);
    textSizePicker->setObjectName("desktopTextSizePicker");
    textSizePicker->setAccessibleName(tr("Text size"));
    textSizePicker->setToolTip(
            tr("Enlarge interface text, as the system text size does on Kobo and Android. "
               "Applies to the Library and an open book at once."));
    for (const int percent : { 100, 125 })
        textSizePicker->addItem(tr("%1%").arg(percent), percent);
    textSizePicker->setCurrentIndex(textSizePicker->findData(textSize));
    auto *contents = new QWidget(toolbar);
    contents->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *layout = new QGridLayout(contents);
    layout->setContentsMargins(12, 4, 12, 4);
    auto *logo = new ToolbarLogo(contents);
    auto *version = new QLabel(QStringLiteral(KOBALT_VERSION), contents);
    version->setObjectName("desktopVersion");
    // Equal side columns keep both pickers centered.
    const int sideWidth = qMax(logo->width(), version->sizeHint().width());
    layout->setColumnMinimumWidth(0, sideWidth);
    layout->setColumnMinimumWidth(2, sideWidth);
    layout->setColumnStretch(0, 1);
    layout->setColumnStretch(2, 1);
    layout->addWidget(logo, 0, 0, Qt::AlignLeft | Qt::AlignVCenter);
    auto *pickers = new QWidget(contents);
    pickers->setObjectName("desktopPreviewPickers");
    auto *choices = new QHBoxLayout(pickers);
    choices->setContentsMargins(0, 0, 0, 0);
    choices->setSpacing(8);
    choices->addWidget(screenPicker, 1);
    choices->addWidget(resolutionPicker);
    choices->addWidget(textSizePicker);
    rotateAction = new QAction(tr("Rotate Device"), this);
    rotateAction->setObjectName("desktopRotateDevice");
    rotateAction->setCheckable(true);
    rotateAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+R")));
    rotateAction->setToolTip(tr("Switch the e-reader preview between portrait and landscape."));
    auto *rotate = new PreviewButton(ui::ControlIcon::DeviceRotate, tr("Rotate"), pickers);
    rotate->setObjectName("desktopRotateButton");
    rotate->setCheckable(true);
    rotate->setToolTip(rotateAction->toolTip());
    choices->addWidget(rotate);
    connect(rotate, &QPushButton::clicked, rotateAction, &QAction::trigger);
    auto *screenshot = new PreviewButton(ui::ControlIcon::Camera, tr("Screenshot"), pickers);
    screenshot->setObjectName("desktopScreenshot");
    screenshot->setToolTip(tr("Save the current preview to the Desktop as a PNG."));
    choices->addWidget(screenshot);
    connect(screenshot, &QPushButton::clicked, this, [this, screenshot] {
        QString error;
        const auto path = saveScreenshot(
                QStandardPaths::writableLocation(QStandardPaths::DesktopLocation), &error);
        if (path.isEmpty()) {
            QMessageBox::warning(this, tr("Screenshot could not be saved"), error);
        } else {
            QToolTip::showText(screenshot->mapToGlobal(screenshot->rect().bottomLeft()),
                               tr("Saved to %1").arg(QDir::toNativeSeparators(path)), screenshot);
        }
    });
    refreshPreviewPicker = new PreviewPicker(pickers);
    refreshPreviewPicker->setObjectName("desktopEinkSimulation");
    refreshPreviewPicker->setAccessibleName(tr("E-ink simulation"));
    refreshPreviewPicker->addItem(tr("No Simulation"), NoSimulation);
    refreshPreviewPicker->addItem(tr("Fake Kaleido"), Kaleido);
    refreshPreviewPicker->addItem(tr("Fake Carta 1300"), Carta1300);
    choices->addWidget(refreshPreviewPicker);
    powerButton = new PowerButton(pickers, [this] {
        if (powerState != PowerState::Off)
            togglePower();
    });
    powerButton->setObjectName("desktopPowerButton");
    powerButton->setCheckable(true);
    choices->addWidget(powerButton);
    connect(powerButton, &QPushButton::clicked, this, [this] {
        if (powerState == PowerState::Off)
            togglePower();
        else
            sleepOrWake();
    });
    layout->addWidget(pickers, 0, 1);
    layout->addWidget(version, 0, 2, Qt::AlignRight | Qt::AlignVCenter);
    toolbar->addWidget(contents);
    layout->activate();
    const int toolbarInset = qMax(0, toolbar->sizeHint().width() - contents->sizeHint().width());
    setMinimumWidth(qMax(minimumWidth(), contents->minimumSizeHint().width() + toolbarInset));
    connect(screenPicker, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &Window::selectScreen);
    connect(resolutionPicker, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        renderingDpi = resolutionPicker->currentData().toInt();
        sizeCanvas();
    });
    start = new shell::StartScreen(readerHostServices().display.presentation, store,
                                   [this] { return textSize / 100.0; });
    start->setKeyboardFactory(readerHostServices().integrations.keyboard);
    start->setUpdates(readerHostServices().integrations.checkForUpdate);
    connect(textSizePicker, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        textSize = textSizePicker->currentData().toInt();
        // The Library takes the new size at once. An open book gets a new
        // reader window, and its old page stays on screen until that window
        // is ready. While the reader saves or exits, the size waits for the
        // next opening.
        if (!controller.window()) {
            start->applyTextSize();
            return;
        }
        controller.reload(pixels());
    });
    // Cover a reload or a recent-book switch while the previous reader drains.
    const auto holdReader = [this] {
        reloadFrame->setPixmap(stack->grab());
        reloadFrame->setGeometry(stack->geometry());
        reloadFrame->show();
        reloadFrame->raise();
        setPreviewControlsEnabled(false);
    };
    connect(&controller, &ReaderLifecycleController::reloadStarted, this, holdReader);
    connect(&controller, &ReaderLifecycleController::retiring, this, [this, holdReader] {
        if (controller.switchingBooks() && stack->currentWidget() == canvas)
            holdReader();
        else
            refreshSimulation->clear();
    });
    connect(start, &shell::StartScreen::openingPresented, this, [this] {
        reloadFrame->hide();
        reloadFrame->clear();
    });
    connect(&controller, &ReaderLifecycleController::reloadInterrupted, this, [this] {
        reloadFrame->hide();
        reloadFrame->clear();
        setPreviewControlsEnabled(true);
    });
    applyLibraryTheme();
    using Origin = shell::StartScreen::Origin;
    connect(start, &shell::StartScreen::bookRequested, this,
            [this](const QString &path) { openSelection(Origin::Library, path); });
    connect(start, &shell::StartScreen::passageRequested, this,
            [this](const QString &path, const QString &position, const QString &fingerprint) {
                openSelection(Origin::Library, path, position, fingerprint);
            });
    connect(start, &shell::StartScreen::libraryOpenRequested, this, &Window::chooseBook);
    connect(start, &shell::StartScreen::markUnreadRequested, this, [this](const QString &key) {
        if (controller.resetBook(key))
            store.setMark(key, library::Book::Mark::Unread);
        else
            start->showLibraryError(
                    tr("The book's reading settings and position could not be reset."));
    });
    connect(start, &shell::StartScreen::addFolderRequested, this, &Window::chooseFolder);
    connect(start, &shell::StartScreen::removeFolderRequested, this,
            [this](const QString &key) { store.removeFolder(key); });
    // The desktop never deletes a book file; it only leaves the library.
    connect(start, &shell::StartScreen::removeBookRequested, this,
            [this](const QString &key) { store.removeBook(key); });
    if (store.index().settings.checkAtStart)
        QTimer::singleShot(0, this, [this] { store.scan(); });
    canvas = new shell::WidgetCanvas(stack);
    canvas->setMouseTracking(true);
    canvas->viewport()->setMouseTracking(true);
    refreshSimulation = std::make_unique<RefreshSimulation>(
            this, controller, canvas, refreshPreviewPicker, [this] {
                return powerState == PowerState::Awake && !closing
                        && stack->currentWidget() == canvas;
            });
    connect(refreshPreviewPicker, &QComboBox::currentIndexChanged, this,
            [this] { refreshSimulation->changeProfile(stack, [this] { applyLibraryTheme(); }); });
    stack->addWidget(start);
    stack->addWidget(canvas);
    start->bindOpening(controller);
    auto *file = menuBar()->addMenu(tr("File"));
    auto *open = file->addAction(tr("Open Book…"), this, &Window::chooseBook);
    open->setShortcut(QKeySequence::Open);
    auto *folder = file->addAction(tr("Add Library Folder…"), this, &Window::chooseFolder);
    folder->setObjectName("desktopAddFolder");
    file->addSeparator();
    auto *reset = file->addAction(tr("Reset Kobalt Profile…"), this, [this] {
        QMessageBox confirmation(QMessageBox::Warning, tr("Reset Kobalt Profile"),
                                 tr("Permanently delete this Kobalt profile and start fresh?"),
                                 QMessageBox::Cancel, this);
        confirmation.setInformativeText(
                tr("This removes your library catalog, reading progress, "
                   "annotations, settings, and all files inside this profile. "
                   "Books and folders outside the profile are kept."));
        auto *confirm = confirmation.addButton(tr("Reset Profile"), QMessageBox::DestructiveRole);
        confirmation.setDefaultButton(QMessageBox::Cancel);
        confirmation.setEscapeButton(QMessageBox::Cancel);
        confirmation.exec();
        if (confirmation.clickedButton() == confirm) {
            resetOnClose = true;
            close();
        }
    });
    reset->setMenuRole(QAction::NoRole);
    reset->setObjectName("desktopResetProfile");
    auto *quit = file->addAction(tr("Quit Kobalt"), this, &QWidget::close);
    quit->setShortcut(QKeySequence::Quit);
    quit->setMenuRole(QAction::QuitRole);
    auto *view = menuBar()->addMenu(tr("&View"));
    sleepAction = view->addAction(tr("Sleep"), this, &Window::sleepOrWake);
    sleepAction->setObjectName("desktopSleep");
    shutdownAction = view->addAction(tr("Shut Down"), this, &Window::togglePower);
    shutdownAction->setObjectName("desktopShutDown");
    lockOnWake = view->addAction(tr("Lock preview on wake"));
    lockOnWake->setObjectName("desktopLockOnWake");
    lockOnWake->setCheckable(true);
    view->addSeparator();
    updateDeviceControls();
    view->setObjectName("desktopViewMenu");
    const auto choicesMenu = [view](QComboBox *picker, const QString &title, const QString &name) {
        auto *menu = view->addMenu(title);
        menu->setObjectName(name);
        auto *group = new QActionGroup(menu);
        group->setExclusive(true);
        for (int index = 0; index < picker->count(); ++index) {
            auto *action = menu->addAction(picker->itemText(index));
            action->setCheckable(true);
            action->setChecked(index == picker->currentIndex());
            action->setData(index);
            group->addAction(action);
            connect(action, &QAction::triggered, picker,
                    [picker, index] { picker->setCurrentIndex(index); });
        }
        connect(picker, qOverload<int>(&QComboBox::currentIndexChanged), group, [group](int index) {
            for (auto *action : group->actions())
                action->setChecked(action->data().toInt() == index);
        });
        return group;
    };
    screenActions = choicesMenu(screenPicker, tr("Device"), "desktopDeviceMenu");
    resolutionActions =
            choicesMenu(resolutionPicker, tr("Rendering Resolution"), "desktopResolutionMenu");
    textSizeActions = choicesMenu(textSizePicker, tr("Text Size"), "desktopTextSizeMenu");
    view->addAction(rotateAction);
    connect(rotateAction, &QAction::toggled, this, [this, rotate](bool landscape) {
        rotate->setChecked(landscape);
        if (auto *reader = controller.window())
            reader->prepareRotation(pixels(), [this] { sizeCanvas(); });
        else
            sizeCanvas();
    });
    connect(rotateAction, &QAction::changed, rotate,
            [this, rotate] { rotate->setEnabled(rotateAction->isEnabled()); });
    view->addSeparator();
    auto *showToolbar = toolbar->toggleViewAction();
    showToolbar->setObjectName("desktopShowToolbar");
    showToolbar->setText(tr("Show Toolbar"));
    showToolbar->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+T")));
    view->addAction(showToolbar);
    statusBar()->setObjectName("desktopStatusBar");
    statusBar()->setSizeGripEnabled(false);
    // The right margin keeps the label clear of the Mac's rounded window corner.
    auto *zoom = new QWidget;
    auto *zoomLayout = new QHBoxLayout(zoom);
    zoomLayout->setContentsMargins(0, 4, 14, 4);
    zoomLayout->setSpacing(8);
    // The group keeps its own size, so a wider window does not spread it out.
    zoom->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    zoomLayout->addWidget(zoomAutomatic);
    zoomLayout->addWidget(zoomSlider);
    zoomLayout->addWidget(zoomLabel);
    statusBar()->addPermanentWidget(zoom);
    connect(zoomSlider, &QSlider::valueChanged, this, [this](int percent) {
        // Moving the slider chooses a fixed size.
        zoomPercent = percent;
        const QSignalBlocker blocked(zoomAutomatic);
        zoomAutomatic->setChecked(false);
        zoomLabel->setText(tr("%1%").arg(percent));
        updateZoomControls();
        sizeCanvas();
    });
    connect(zoomAutomatic, &QCheckBox::toggled, this, [this](bool automatic) {
        zoomPercent = automatic ? 0 : zoomSlider->value();
        updateZoomControls();
        sizeCanvas();
    });
    auto *showStatusBar = new QAction(tr("Show Status Bar"), this);
    showStatusBar->setObjectName("desktopShowStatusBar");
    showStatusBar->setCheckable(true);
    showStatusBar->setChecked(true);
    showStatusBar->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+S")));
    connect(showStatusBar, &QAction::toggled, statusBar(), &QStatusBar::setVisible);
    view->addAction(showStatusBar);
    auto *monitor = view->addAction(tr("Engine Monitor"), this, &Window::engineMonitorRequested);
    monitor->setObjectName("desktopEngineMonitor");
    monitor->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+E")));
    for (const auto key : { Qt::Key_Right, Qt::Key_PageDown, Qt::Key_Left, Qt::Key_PageUp }) {
        auto *shortcut = new QShortcut(QKeySequence(key), this);
        shortcut->setAutoRepeat(false);
        connect(shortcut, &QShortcut::activated, this, [this, key] {
            turnPage(key == Qt::Key_Right || key == Qt::Key_PageDown ? 1 : -1,
                     key == Qt::Key_PageUp || key == Qt::Key_PageDown);
        });
    }
    resizeTimer.setSingleShot(true);
    resizeTimer.setInterval(100);
    connect(toolbar, &QToolBar::visibilityChanged, this, [this] { resizeTimer.start(); });
    connect(showStatusBar, &QAction::toggled, this, [this] { resizeTimer.start(); });
    canvas->viewportResized = [this] {
        sizeCanvas();
        resizeTimer.start();
    };
    connect(&resizeTimer, &QTimer::timeout, this, [this] {
        sizeCanvas();
        // Screen changes can keep the same logical bounds. Repaint the proxy
        // at the new display scale even when no QWidget resize occurred.
        canvas->scene()->invalidate();
        canvas->viewport()->update();
        update();
    });
    qApp->installEventFilter(this);
    connect(&controller, &ReaderLifecycleController::opened, this, [this] {
        // A direct switch skips closed(). The previous book has now drained.
        if (openedKey != controller.path() || !start->libraryShown())
            shell::recordLibraryProgress(controller, store, openedKey);
        if (store.index().books.contains(controller.path())) {
            openedKey = controller.path();
            store.setOpened(openedKey);
        }
        refreshSimulation->readerOpened();
        controller.enableRecentBooks(store);
        auto *reader = controller.window();
        canvas->setContent(reader, renderingDpi != 0, renderingDpi ? renderingDpi / 300.0 : 1.0);
        stack->setCurrentWidget(canvas);
        start->releaseOpening();
        reloadFrame->hide();
        reloadFrame->clear();
        sizeCanvas();
        reader->show();
        refreshSimulation->capture();
        setUpdatesEnabled(true);
        emit bookOpened();
        setPreviewControlsEnabled(true);
    });
    connect(&controller, &ReaderLifecycleController::failed, this, [this](const QString &error) {
        failed = true;
        reloadFrame->hide();
        reloadFrame->clear();
        start->showLibraryError(error);
        stack->setCurrentWidget(start);
        emit bookFailed(error);
    });
    connect(&controller, &ReaderLifecycleController::retiring, this, &Window::updateDeviceControls);
    connect(&controller, &ReaderLifecycleController::closed, this, [this] {
        shell::recordLibraryProgress(controller, store, openedKey);
        applyLibraryTheme();
        const auto recent = controller.takeRecentBook(store);
        if (!closing && powerState == PowerState::Awake && !recent.isEmpty()) {
            openSelection(reloadFrame->isVisible() ? Origin::HeldFrame : Origin::Direct, recent);
            return;
        }
        reloadFrame->hide();
        reloadFrame->clear();
        if (!failed)
            start->showLibrary();
        stack->setCurrentWidget(start);
        sizeCanvas();
        if (closing) {
            emit drained();
            close();
        } else {
            setPreviewControlsEnabled(true);
        }
    });
    connect(qApp, &QGuiApplication::applicationStateChanged, this,
            [this](Qt::ApplicationState state) {
                if (state != Qt::ApplicationActive && controller.reading())
                    controller.window()->checkpoint();
            });
}

QString Window::saveScreenshot(const QString &directory, QString *error)
{
    if (error) {
        error->clear();
    }
    const auto fail = [error](const QString &message) {
        if (error) {
            *error = message;
        }
        return QString();
    };
    if (directory.isEmpty()) {
        return fail(tr("The Desktop folder is unavailable."));
    }
    // One temporary image at the window's display resolution; no screenshot cache is retained.
    const qreal dpr = stage->devicePixelRatioF();
    QImage image(QSize(qRound(stage->width() * dpr), qRound(stage->height() * dpr)),
                 QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) {
        return fail(tr("There is not enough memory to capture the current preview."));
    }
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        if (screenPreset) {
            // Draw the frame and reader separately, omitting only the stage's white paper.
            // Keep antialiased frame corners transparent and the reader's own white pixels opaque.
            deviceFrame->render(&painter, deviceFrame->pos(), {}, QWidget::DrawChildren);
            if (offScreen->isVisible())
                offScreen->render(&painter, offScreen->pos());
            else
                stack->render(&painter, stack->pos());
            deviceFrame->renderMask(painter);
        } else {
            stage->render(&painter);
        }
    }
    const auto name = tr("Kobalt Screenshot %1 XXXXXX.png")
                              .arg(QDateTime::currentDateTime().toString(
                                      QStringLiteral("yyyy-MM-dd HH.mm.ss")));
    QTemporaryFile file(QDir(directory).filePath(name));
    if (!file.open()) {
        return fail(tr("Could not create a screenshot in %1: %2")
                            .arg(QDir::toNativeSeparators(directory), file.errorString()));
    }
    if (!image.save(&file, "PNG") || !file.flush()) {
        return fail(tr("Could not write the PNG screenshot: %1").arg(file.errorString()));
    }
    file.setAutoRemove(false);
    return file.fileName();
}

bool Window::phonePreview() const
{
    return screenPreset == 3;
}

ReaderHostServices Window::hostServices()
{
    auto services = readerHostServices();
    services.display.presentation = windowPresentation([this](const QImage &image) {
        if (powerState != PowerState::Asleep || image.isNull())
            return false;
        showPowerFrame(image, tr("Asleep"));
        return true;
    });
    services.integrations.annotationExporter = [this](QWidget *reader) {
        return reader::pickerAnnotationExporter(reader, this);
    };
    services.display.devicePreview = [this] { return screenPreset != 0; };
    services.display.einkRefreshPreview = [this] {
        return refreshPreviewPicker->currentData().toInt() != NoSimulation;
    };
    services.display.colorDisplay = [this] {
        return refreshPreviewPicker->currentData().toInt() != Carta1300;
    };
    services.lifecycle.readerStandbySupported = true;
    // An emulated sleep or power-off suspends the reader as on Kobo.
    services.lifecycle.suspended = [this, host = services.lifecycle.suspended] {
        return powerState != PowerState::Awake || (host && host());
    };
    services.hardware.pageButtons = [this] { return screenPreset == 2; };
    services.hardware.buttonControls = [this] {
        return screenPreset == 2 ? pageButtons::paging() : pageButtons::Buttons{};
    };
    services.lifecycle.clock = [this] { return previewClock(); };
    services.hardware.battery = [this] { return previewBattery(); };
    services.display.textScale = [this] { return textSize / 100.0; };
    // Only the portrait phone has a camera band inside the reader.
    services.display.safeArea = [this](QSize size) {
        if (!phonePreview() || size.width() > size.height())
            return SafeArea{};
        return SafeArea{ DeviceFrame::phoneCameraBand, 0, DeviceFrame::phoneCornerRadius };
    };
    if (configureServices)
        configureServices(services);
    return services;
}

void Window::applyLibraryTheme()
{
    // The Library follows the reader's rule: a color scheme needs a host that
    // offers them, such as Android, and a color display.
    start->applyLibraryTheme(controller.preferences(), controller.fontInputs(),
                             hostColorSchemes
                                     && refreshPreviewPicker->currentData().toInt() != Carta1300);
    if (!closing && controller.idle())
        controller.prepareReaderControls(pixels());
}

void Window::fitPowerFrame()
{
    if (!powerFrame.isNull())
        offScreen->setPixmap(QPixmap::fromImage(powerFrame.scaled(
                offScreen->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
}

void Window::showPowerFrame(const QImage &image, const QString &fallback)
{
    powerFrame = image;
    if (image.isNull())
        offScreen->setText(fallback);
    else
        fitPowerFrame();
    offScreen->show();
    offScreen->raise();
}

QString Window::previewClock() const
{
    return clockSource     ? clockSource()
            : screenPreset ? QStringLiteral("09:00")
                           : QTime::currentTime().toString("HH:mm");
}

BatteryStatus Window::previewBattery() const
{
    return screenPreset ? BatteryStatus{ 100, false } : BatteryStatus{};
}

QImage Window::libraryPowerFrame(bool poweredOff) const
{
    return shell::librarySleepFrame(controller, store, pixels(), previewBattery(), previewClock(),
                                    poweredOff);
}

void Window::sleepOrWake()
{
    auto *reader = controller.window();
    if (powerState == PowerState::Off || (!controller.reading() && !controller.idle()))
        return;
    if (powerState == PowerState::Awake) {
        powerState = PowerState::Asleep;
        stack->setEnabled(false);
        showPowerFrame({}, tr("Asleep"));
        if (reader) {
            reader->sleepReader();
            reader->sleepViewReady();
        } else {
            if (start->libraryShown())
                start->library()->prepareForSleep();
            showPowerFrame(libraryPowerFrame(false), tr("Asleep"));
        }
    } else if (lockOnWake->isChecked() && powerState == PowerState::Asleep) {
        powerState = PowerState::Locked;
        showPowerFrame({}, tr("Preview locked. Press the power button to unlock."));
    } else {
        offScreen->hide();
        offScreen->clear();
        powerFrame = {};
        if (reader)
            reader->prepareWake();
        powerState = PowerState::Awake;
        stack->setEnabled(true);
        if (reader)
            reader->wakeReader();
        sizeCanvas();
    }
    setPreviewControlsEnabled(powerState == PowerState::Awake);
}

void Window::togglePower()
{
    if (!controller.idle() && !controller.reading())
        return;
    if (powerState != PowerState::Off) {
        powerState = PowerState::Off;
        stack->setEnabled(false);
        QImage image;
        if (auto *reader = controller.window()) {
            auto snapshot = reader->powerScreenSnapshot();
            image = reader::sleepDesignImage(std::exchange(snapshot.image, {}), snapshot,
                                             previewBattery().percent,
                                             reader::SleepStatus::PoweredOff);
        } else {
            if (start->libraryShown())
                start->library()->prepareForSleep();
            image = libraryPowerFrame(true);
        }
        showPowerFrame(image, tr("Powered off"));
        if (controller.reading())
            controller.closeForShutdown();
        else
            controller.close();
    } else {
        powerState = PowerState::Awake;
        offScreen->hide();
        offScreen->clear();
        powerFrame = {};
        stack->setEnabled(true);
    }
    setPreviewControlsEnabled(powerState == PowerState::Awake);
}

void Window::updateDeviceControls()
{
    const bool deviceAsleep = powerState == PowerState::Asleep || powerState == PowerState::Locked;
    const bool poweredOff = powerState == PowerState::Off;
    const bool ready = controller.idle() || controller.reading();
    const auto tap = powerState == PowerState::Locked ? tr("Unlock")
            : deviceAsleep                            ? tr("Wake")
                                                      : tr("Sleep");
    sleepAction->setText(tap);
    sleepAction->setEnabled(!poweredOff && ready);
    shutdownAction->setText(poweredOff ? tr("Power On") : tr("Shut Down"));
    shutdownAction->setEnabled(ready);
    powerButton->setEnabled(ready);
    powerButton->setChecked(powerState != PowerState::Awake);
    powerButton->setAccessibleName(poweredOff ? tr("Power On") : tap);
    powerButton->setToolTip(poweredOff ? tr("Power on the preview")
                                       : tr("%1. Press and hold to shut down.").arg(tap));
}

QSize Window::pixels() const
{
    if (screenPreset)
        return DeviceFrame::screenSize(screenPreset, rotateAction->isChecked());
    return { qRound(stack->width() * readerPixelsPerPoint),
             qRound(stack->height() * readerPixelsPerPoint) };
}

qreal Window::realSizeScale() const
{
    const auto *screen = windowHandle() ? windowHandle()->screen() : this->screen();
    // Window pixels for each 300 PPI device pixel at the device's real size.
    return screen->physicalDotsPerInch() / 300.0;
}

// The zoom controls never move while the window resizes. In Automatic they
// keep the fixed size that turning Automatic off applies, and the
// percentage is greyed because it is not the current size.
void Window::updateZoomControls()
{
    const bool device = screenPicker->isEnabled() && screenPreset != 0;
    zoomAutomatic->setEnabled(device);
    zoomSlider->setEnabled(device);
    zoomLabel->setEnabled(device && zoomPercent != 0);
}

void Window::sizeCanvas()
{
    // The device keeps a 20-pixel margin of paper in both zoom modes.
    constexpr int margin = 20;
    const QSize viewport = scroller->viewport()->size();
    const bool landscape = rotateAction->isChecked();
    QRect bounds(QPoint(), viewport);
    if (screenPreset && zoomPercent) {
        const QSize device = (QSizeF(DeviceFrame::bodySize(screenPreset, landscape))
                              * (realSizeScale() * zoomPercent / 100.0))
                                     .toSize();
        stage->resize(viewport.expandedTo(device + QSize(2 * margin, 2 * margin)));
        bounds = QRect(QPoint((stage->width() - device.width()) / 2,
                              (stage->height() - device.height()) / 2),
                       device);
    } else {
        stage->resize(viewport);
        if (screenPreset)
            bounds.adjust(margin, margin, -margin, -margin);
    }
    if (screenPreset) {
        const auto screen = deviceFrame->layoutScreen(screenPreset, landscape, bounds);
        deviceFrame->lower();
        stack->setGeometry(screen.translated(deviceFrame->pos()));
        deviceFrame->raiseMask();
    } else {
        deviceFrame->hideScreen();
        stack->setGeometry(bounds);
    }
    const bool paging = (controller.window() && controller.window()->isEnabled())
            || (start->isVisible() && start->libraryShown());
    deviceFrame->previous->setEnabled(paging);
    deviceFrame->next->setEnabled(paging);
    if (auto *reader = controller.window())
        reader->resize(pixels());
    const qreal scale = screenPreset ? qMin(qreal(stack->width()) / pixels().width(),
                                            qreal(stack->height()) / pixels().height())
                                     : 1.0 / readerPixelsPerPoint;
    canvas->setRasterScale(renderingDpi ? renderingDpi / 300.0 : 1.0);
    canvas->setNativePixels(renderingDpi != 0);
    canvas->setTransform(QTransform::fromScale(scale, scale));
    canvas->setSceneRect(QRectF(QPointF(), pixels()));
    if (offScreen->geometry() != stack->geometry()) {
        offScreen->setGeometry(stack->geometry());
        fitPowerFrame();
    }
    reloadFrame->setGeometry(stack->geometry());
    // The library uses the reader's controls, so it gets the reader's size and scale.
    // Android shows its status bar over the Library, so the phone's camera
    // band stays outside it.
    const bool cameraBand = phonePreview() && pixels().height() > pixels().width();
    start->setLibraryScale(pixels(), scale, renderingDpi != 0,
                           renderingDpi ? renderingDpi / 300.0 : 1.0,
                           cameraBand ? DeviceFrame::phoneCameraBand : 0);
}

void Window::selectScreen(int index)
{
    if (closing || screenPreset == index)
        return;
    setTouchCursor(false);
    screenPreset = index;
    setTouchCursor(screenPreset && underMouse() && overStage(QCursor::pos()),
                   QApplication::mouseButtons() & Qt::LeftButton);
    rotateAction->setEnabled(screenPicker->isEnabled() && screenPreset != 0);
    updateZoomControls();
    sizeCanvas();
    updateDeviceControls();
    if (auto *reader = controller.window())
        reader->refreshHostPresentation();
}

void Window::setPreviewControlsEnabled(bool enabled)
{
    enabled = enabled && powerState == PowerState::Awake;
    if (!enabled)
        refreshSimulation->clear();
    updateDeviceControls();
    screenPicker->setEnabled(enabled);
    resolutionPicker->setEnabled(enabled);
    textSizePicker->setEnabled(enabled);
    refreshPreviewPicker->setEnabled(enabled);
    rotateAction->setEnabled(enabled && screenPreset != 0);
    updateZoomControls();
    screenActions->setEnabled(enabled);
    resolutionActions->setEnabled(enabled);
    textSizeActions->setEnabled(enabled);
}

void Window::chooseBook()
{
    if (powerState != PowerState::Awake)
        return;
    QStringList patterns;
    for (const auto &suffix : BookProviders::builtIn().extensions())
        patterns.append("*." + suffix);
    const auto path = QFileDialog::getOpenFileName(this, tr("Open Book"), {},
                                                   tr("Books (%1)").arg(patterns.join(' ')));
    if (!path.isEmpty())
        openBook(path);
}

void Window::chooseFolder()
{
    if (powerState != PowerState::Awake)
        return;
    const auto path = QFileDialog::getExistingDirectory(this, tr("Add Library Folder"));
    if (path.isEmpty())
        return;
    const QFileInfo folder(path);
    store.addFolder(
            { folder.absoluteFilePath(),
              folder.fileName().isEmpty() ? folder.absoluteFilePath() : folder.fileName() });
}

QWidget *Window::libraryWidget()
{
    return start->library();
}

void Window::openBook(const QString &path, const QString &position, const QString &fingerprint)
{
    start->finishSettingsForOpen([this, path, position, fingerprint](bool ok) {
        if (ok)
            openSelection(shell::StartScreen::Origin::Direct, path, position, fingerprint);
    });
}

void Window::openSelection(shell::StartScreen::Origin origin, const QString &path,
                           const QString &position, const QString &fingerprint)
{
    const auto absolute = QFileInfo(path).absoluteFilePath();
    if (closing || powerState != PowerState::Awake
        || (controller.reading() && controller.path() == absolute))
        return;
    const bool restart = store.index().books.value(absolute).status() == library::Status::Finished;
    // Every entry point, including Finder and drag-and-drop, joins the library.
    if (!store.index().books.contains(absolute))
        store.addBook(absolute);
    failed = false;
    sizeCanvas();
    setPreviewControlsEnabled(false);
    deviceFrame->previous->setEnabled(false);
    deviceFrame->next->setEnabled(false);
    // A direct switch skips the return to the Library that refreshes its settings.
    if (!controller.idle())
        start->library()->setReaderPreferences(controller.preferences());
    start->showOpening(absolute, origin);
    if (origin == shell::StartScreen::Origin::Direct) {
        reloadFrame->hide();
        reloadFrame->clear();
    }
    auto *reader = controller.window();
    if (!reader || !reader->switchSavePrompt) {
        stack->setCurrentWidget(start);
        if (reader)
            reader->switchSavePrompt = [this](bool visible) {
                if (visible)
                    stack->setCurrentWidget(canvas);
                else
                    stack->setCurrentWidget(start);
            };
    }
    controller.open(absolute, pixels(), {}, restart, position, start->openingThumbnail(),
                    fingerprint);
}

void Window::turnPage(int direction, bool hardware)
{
    auto *reader = controller.window();
    if (closing || powerState != PowerState::Awake || QApplication::activeModalWidget())
        return;
    if (!hardware
        && (screenPicker->hasFocus() || resolutionPicker->hasFocus()
            || qobject_cast<QLineEdit *>(QApplication::focusWidget())))
        return;
    if (!reader) {
        if (start->isVisible() && start->libraryShown())
            start->library()->pageButton(direction);
        return;
    }
    if (!reader->isVisible() || !reader->isEnabled())
        return;
    if (hardware) {
        reader->physicalPageButton(direction < 0 ? Qt::Key_F23 : Qt::Key_F24, direction);
        return;
    }
    reader->swipeReadingSurface(direction);
}

void Window::watchScreen(QScreen *screen)
{
    disconnect(logicalDpiChanged);
    disconnect(physicalDpiChanged);
    if (screen) {
        logicalDpiChanged = connect(screen, &QScreen::logicalDotsPerInchChanged, this,
                                    [this] { resizeTimer.start(); });
        physicalDpiChanged = connect(screen, &QScreen::physicalDotsPerInchChanged, this,
                                     [this] { resizeTimer.start(); });
    }
    resizeTimer.start();
}

void Window::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (auto *handle = windowHandle()) {
        disconnect(screenChanged);
        screenChanged = connect(handle, &QWindow::screenChanged, this, &Window::watchScreen);
        watchScreen(handle->screen());
    }
}

void Window::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (isVisible())
        sizeCanvas();
    resizeTimer.start();
}

Window::~Window()
{
    qApp->removeEventFilter(this);
    setTouchCursor(false);
    // Removing the visible start screen can resize the canvas synchronously.
    // Do not query the Library while its layout is being destroyed.
    canvas->viewportResized = {};
    // The Library disconnects its store callback while the store is still alive.
    delete start;
}

// The touch pointer belongs to the stage. The toolbar and the status bar
// are Mac controls and keep the normal pointer.
bool Window::overStage(QPoint global) const
{
    const auto *viewport = scroller->viewport();
    return viewport->rect().contains(viewport->mapFromGlobal(global));
}

void Window::setTouchCursor(bool visible, bool pressed)
{
    if (!visible) {
        if (!touchCursorVisible)
            return;
        QApplication::restoreOverrideCursor();
        touchCursorVisible = false;
        return;
    }
    if (touchCursorVisible && touchCursorPressed == pressed)
        return;
    touchCursorPressed = pressed;
    const qreal ratio = devicePixelRatioF();
    QPixmap pixels(qRound(28 * ratio), qRound(28 * ratio));
    pixels.setDevicePixelRatio(ratio);
    pixels.fill(Qt::transparent);
    {
        QPainter painter(&pixels);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, pressed ? 210 : 128));
        painter.drawEllipse(QRectF(2, 2, 24, 24));
    }
    const QCursor cursor(pixels, 14, 14);
    if (touchCursorVisible)
        QApplication::changeOverrideCursor(cursor);
    else
        QApplication::setOverrideCursor(cursor);
    touchCursorVisible = true;
}

bool Window::eventFilter(QObject *object, QEvent *event)
{
    const auto type = event->type();
    if (type == QEvent::ToolTip && screenPreset) {
        auto *widget = qobject_cast<QWidget *>(object);
        auto *reader = controller.window();
        if (widget
            && (widget->window() == this || widget == start || start->isAncestorOf(widget)
                || (reader && (widget == reader || reader->isAncestorOf(widget))))) {
            QToolTip::hideText();
            event->ignore();
            return true;
        }
    }
    if (type == QEvent::Enter || type == QEvent::Leave || type == QEvent::MouseMove
        || type == QEvent::MouseButtonPress || type == QEvent::MouseButtonRelease
        || (type == QEvent::Hide && object == this)) {
        auto *widget = qobject_cast<QWidget *>(object);
        if (widget && widget->window() == this) {
            const auto *mouse = dynamic_cast<QMouseEvent *>(event);
            const QPoint global = mouse ? mouse->globalPosition().toPoint() : QCursor::pos();
            const bool leaving = object == this && (type == QEvent::Leave || type == QEvent::Hide);
            setTouchCursor(screenPreset && isVisible() && !leaving && overStage(global),
                           mouse ? bool(mouse->buttons() & Qt::LeftButton)
                                 : bool(QApplication::mouseButtons() & Qt::LeftButton));
        }
    }
    if (object == this && event->type() == QEvent::WindowDeactivate)
        setTouchCursor(false);
    auto *reader = controller.window();
    if (reader && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
        auto *widget = qobject_cast<QWidget *>(object);
        if (widget && (widget == reader || reader->isAncestorOf(widget)))
            shell::deferChildUpdateRepair(this, repairPending,
                                          [this] { return controller.window(); });
    }
    return QMainWindow::eventFilter(object, event);
}

void Window::closeEvent(QCloseEvent *event)
{
    setTouchCursor(false);
    if (controller.idle()) {
        event->accept();
        if (resetOnClose)
            emit profileResetConfirmed();
        return;
    }
    event->ignore();
    if (closing)
        return;
    closing = true;
    controller.close();
}

static bool supportedDrop(const QList<QUrl> &urls)
{
    return urls.size() == 1 && urls.first().isLocalFile()
            && BookProviders::builtIn().resolve({ urls.first().toLocalFile() });
}

void Window::dragEnterEvent(QDragEnterEvent *event)
{
    if (supportedDrop(event->mimeData()->urls()))
        event->acceptProposedAction();
}

void Window::dropEvent(QDropEvent *event)
{
    const auto urls = event->mimeData()->urls();
    if (supportedDrop(urls)) {
        openBook(urls.first().toLocalFile());
        event->acceptProposedAction();
    }
}
} // namespace kobalt::desktop
