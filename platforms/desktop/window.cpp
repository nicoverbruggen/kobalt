#include "app/reader/views/annotation_exporter.h"
#include "app/reader/views/sleep_screen.h"
#include "window.h"
#include "app/library/library_view.h"
#include "services.h"
#include "platforms/standalone/library_sleep_frame.h"
#include "platforms/standalone/canvas.h"
#include "platforms/standalone/start_screen.h"
#include "platform/api/safe_area.h"
#include "platform/api/reader_refresh.h"
#include "app/reader/views/reading_page.h"
#include "reading/reading_density.h"
#include "render/image_damage.h"
#include "ui/style/scale.h"
#include "ui/style/metrics.h"
#include "ui/input/hold_timer.h"
#include "ui/controls/brand_wordmark.h"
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
#include <QGraphicsColorizeEffect>
#include <QScopedValueRollback>
#include <QPainterPath>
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
        QFile artwork(":/desktop/kobalt-android.svg");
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

// The silver of the Libra's page buttons and of the wordmark on the bezels.
const QColor deviceSilver("#8e9095");

class DeviceButton final : public QPushButton
{
public:
    explicit DeviceButton(QWidget *parent) : QPushButton(parent) { }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        // A press darkens the silver.
        painter.setPen(QPen(deviceSilver.darker(130), 1));
        painter.setBrush(isDown() ? deviceSilver.darker(120) : deviceSilver);
        const qreal radius = qMax(3.0, qMin(width(), height()) * 0.25);
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    }
};

// The phone preview has a camera in a band at the top of its portrait screen
// and rounded screen corners. In landscape the camera side stays outside the
// app, as Android letterboxes it; both sides keep that band so the page stays
// centred. Sizes are device pixels at 300 PPI.
constexpr int phoneCameraBand = 60, phoneCameraSize = 34, phoneCornerRadius = 80;
// The phone's front is black glass, so its rounded screen corners have the
// same colour as the body.
const QColor phoneGlass("#121213");

// The rounded screen corners and the camera, drawn over the screen. They do
// not take input, so taps reach the reader below them, as on a phone.
class PhoneScreenMask final : public QWidget
{
public:
    explicit PhoneScreenMask(QWidget *parent) : QWidget(parent)
    {
        setObjectName("desktopPhoneScreenMask");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        hide();
    }

    void place(QRect screen, qreal scale, bool landscape)
    {
        this->scale = scale;
        this->landscape = landscape;
        setGeometry(screen);
        show();
        raise();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath corners;
        corners.addRect(rect());
        QPainterPath screen;
        const qreal radius = phoneCornerRadius * scale;
        screen.addRoundedRect(QRectF(rect()), radius, radius);
        painter.fillPath(corners.subtracted(screen), phoneGlass);
        const qreal camera = phoneCameraSize * scale, band = phoneCameraBand * scale;
        const QPointF centre =
                landscape ? QPointF(band / 2, height() / 2.0) : QPointF(width() / 2.0, band / 2);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::black);
        painter.drawEllipse(centre, camera / 2, camera / 2);
    }

private:
    qreal scale = 1;
    bool landscape = false;
};

// Dimensions are in device pixels at 300 PPI. The asymmetric grip belongs
// outside the Libra screen, so its buttons never reduce the reading viewport.
class DeviceFrame final : public QWidget
{
public:
    explicit DeviceFrame(QWidget *parent) : QWidget(parent)
    {
        setObjectName("desktopDeviceFrame");
        mask = new PhoneScreenMask(parent);
        previous = new DeviceButton(this);
        next = new DeviceButton(this);
        previous->setObjectName("desktopDevicePrevious");
        next->setObjectName("desktopDeviceNext");
        previous->setAccessibleName(tr("Previous page"));
        next->setAccessibleName(tr("Next page"));
        previous->setToolTip(tr("Previous page"));
        next->setToolTip(tr("Next page"));
        for (auto *button : { previous, next })
            button->setFocusPolicy(Qt::NoFocus);
    }

    // Returns the reader's part of the screen. Only the phone in landscape
    // keeps part of its screen outside the reader.
    // The whole device, in device pixels at 300 PPI.
    static QSize bodySize(int preset, bool landscape)
    {
        const QSize body = preset == 2 ? QSize(1708, 1902)
                : preset == 3          ? QSize(800, 1680)
                                       : QSize(1323, 1890);
        return landscape ? body.transposed() : body;
    }

    QRect layoutScreen(int preset, bool landscape, QRect bounds)
    {
        libra = preset == 2;
        phone = preset == 3;
        QSize body = bodySize(preset, false);
        QRect screen = libra ? QRect(90, 111, 1264, 1680)
                : phone      ? QRect(40, 40, 720, 1600)
                             : QRect(126, 150, 1072, 1448);
        // Long, narrow buttons like the Libra's, centred in the grip.
        QRect previousBounds(1473, 640, 64, 300), nextBounds(1473, 980, 64, 300);
        portraitBody = body;
        portraitScreen = screen;
        this->landscape = landscape;
        if (landscape) {
            // Turn the physical body clockwise; reader content stays upright.
            const auto rotated = [body](QRect rect) {
                return QRect(body.height() - rect.y() - rect.height(), rect.x(), rect.height(),
                             rect.width());
            };
            screen = rotated(screen);
            previousBounds = rotated(previousBounds);
            nextBounds = rotated(nextBounds);
            body.transpose();
        }
        const auto fitted = body.scaled(bounds.size(), Qt::KeepAspectRatio);
        setGeometry(
                QRect(bounds.center() - QPoint(fitted.width() / 2, fitted.height() / 2), fitted));
        const qreal scale = qMin(qreal(width()) / body.width(), qreal(height()) / body.height());
        auto scaled = [scale](QRect rect) {
            return QRect(qRound(rect.x() * scale), qRound(rect.y() * scale),
                         qRound(rect.width() * scale), qRound(rect.height() * scale));
        };
        screenBounds = scaled(screen);
        screenCornerRadius = phone ? phoneCornerRadius * scale : 0;
        previous->setGeometry(scaled(previousBounds));
        next->setGeometry(scaled(nextBounds));
        for (auto *button : { previous, next })
            button->setVisible(libra);
        show();
        update();
        if (!phone) {
            mask->hide();
            return screenBounds;
        }
        mask->place(screenBounds.translated(pos()), scale, landscape);
        const int band = landscape ? qRound(phoneCameraBand * scale) : 0;
        return screenBounds.adjusted(band, 0, -band, 0);
    }

    void hideScreen()
    {
        hide();
        mask->hide();
    }

    // Keeps the corners and the camera above the reader after it moves.
    void raiseMask()
    {
        if (mask->isVisible())
            mask->raise();
    }

    QPushButton *previous, *next;
    PhoneScreenMask *mask;

protected:
    // The body is drawn in portrait device pixels and turned with the device,
    // so the wordmark and the asymmetric corners turn with it.
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.save();
        const qreal scale =
                qMin(qreal(width()) / (landscape ? portraitBody.height() : portraitBody.width()),
                     qreal(height()) / (landscape ? portraitBody.width() : portraitBody.height()));
        painter.scale(scale, scale);
        if (landscape) {
            painter.translate(portraitBody.height(), 0);
            painter.rotate(90);
        }
        const QRectF bodyRect(0, 0, portraitBody.width(), portraitBody.height());
        const QPainterPath shape = bodyShape(bodyRect);
        // The e-readers use the website's matte plastic. The phone's glass
        // catches a little light only at its top edge, above the screen, so
        // the screen's covered corners match the body.
        QLinearGradient fill(0, 0, 0, bodyRect.height());
        if (phone) {
            fill.setColorAt(0, QColor("#26272a"));
            fill.setColorAt(0.02, phoneGlass);
            fill.setColorAt(1, phoneGlass);
        } else {
            fill.setColorAt(0, QColor("#37383b"));
            fill.setColorAt(1, QColor("#2a2b2e"));
        }
        painter.fillPath(shape, fill);
        // A faint light along the top edge, then a thin edge around the body.
        painter.save();
        painter.setClipPath(shape);
        painter.setPen(QPen(QColor(255, 255, 255, 20), 0));
        painter.drawPath(shape.translated(0, 1.5 / scale));
        painter.restore();
        painter.setPen(QPen(QColor("#4a4b4f"), 0));
        painter.drawPath(shape);
        if (!phone)
            paintWordmark(painter);
        painter.restore();
        painter.setBrush(phone ? QBrush(Qt::black) : QBrush(Qt::NoBrush));
        painter.setPen(QPen(Qt::black, 2));
        const auto border = QRectF(screenBounds).adjusted(-1, -1, 1, 1);
        if (phone)
            painter.drawRoundedRect(border, screenCornerRadius + 1, screenCornerRadius + 1);
        else
            painter.drawRect(border);
    }

private:
    // The Clara follows Kobo's front photo, as on the website: tight top
    // corners (about 5 mm) and round bottom corners (about 14 mm). The radii
    // are those of a circle that looks about the same size.
    QPainterPath bodyShape(const QRectF &body) const
    {
        const qreal top = continuousCorner * (phone ? 88 : libra ? 70 : 60);
        const qreal bottom = continuousCorner * (phone ? 88 : libra ? 70 : 165);
        QPainterPath path;
        path.moveTo(body.left() + top, body.top());
        addCorner(path, QPointF(body.right() - top, body.top() + top), top, 1, -1, true);
        addCorner(path, QPointF(body.right() - bottom, body.bottom() - bottom), bottom, 1, 1,
                  false);
        addCorner(path, QPointF(body.left() + bottom, body.bottom() - bottom), bottom, -1, 1, true);
        addCorner(path, QPointF(body.left() + top, body.top() + top), top, -1, -1, false);
        path.closeSubpath();
        return path;
    }

    // A continuous corner is a quarter superellipse. Unlike a circular arc,
    // its curvature eases to zero where it meets the straight edges, so the
    // corner has no visible seam, as on the real devices. It needs a larger
    // square than a circle of similar size.
    static constexpr qreal continuousCorner = 1.5;

    // Adds the corner around `centre` in the square of half-size `size`, as a
    // line through points of |x|^5 + |y|^5 = 1. `x` and `y` give the corner's
    // quadrant; `down` walks from the horizontal edge to the vertical one.
    static void addCorner(QPainterPath &path, QPointF centre, qreal size, int x, int y, bool down)
    {
        constexpr int steps = 32;
        constexpr qreal exponent = 2.0 / 5;
        for (int step = 0; step <= steps; ++step) {
            const qreal angle = M_PI_2 * (down ? steps - step : step) / steps;
            path.lineTo(centre.x() + x * size * qPow(qCos(angle), exponent),
                        centre.y() + y * size * qPow(qSin(angle), exponent));
        }
    }

    // The wordmark sits centred below the screen: on the Clara's chin at the
    // website's 91.5% of the height, and in the Libra's narrow bottom bezel.
    void paintWordmark(QPainter &painter) const
    {
        static const QPainterPath wordmark = brandWordmark();
        const QRectF bounds = wordmark.boundingRect();
        const qreal height = libra ? 40 : 66;
        const qreal centreY = libra ? (portraitScreen.bottom() + 1 + portraitBody.height()) / 2.0
                                    : portraitBody.height() * 0.915;
        const qreal factor = height / bounds.height();
        QTransform place;
        place.translate(portraitScreen.center().x() + 0.5 - bounds.center().x() * factor,
                        centreY - bounds.center().y() * factor);
        place.scale(factor, factor);
        painter.fillPath(place.map(wordmark), deviceSilver);
    }

    bool libra = false, phone = false, landscape = false;
    QSize portraitBody;
    QRect portraitScreen, screenBounds;
    qreal screenCornerRadius = 0;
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
    hostColorSchemes = hostServices().colorSchemes;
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
    start = new standalone::StartScreen(readerHostServices().presentation, store,
                                        [this] { return textSize / 100.0; });
    start->setKeyboardFactory(readerHostServices().keyboard);
    start->setUpdates(readerHostServices().checkForUpdate);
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
    // The old page covers the reader while it closes for the reload.
    connect(&controller, &standalone::ReaderController::reloadStarted, this, [this] {
        reloadFrame->setPixmap(stack->grab());
        reloadFrame->setGeometry(stack->geometry());
        reloadFrame->show();
        reloadFrame->raise();
        setPreviewControlsEnabled(false);
    });
    connect(&controller, &standalone::ReaderController::reloadInterrupted, this, [this] {
        reloadFrame->hide();
        reloadFrame->clear();
        setPreviewControlsEnabled(true);
    });
    applyLibraryTheme();
    connect(start, &standalone::StartScreen::bookRequested, this,
            [this](const QString &path) { openBook(path); });
    connect(start, &standalone::StartScreen::passageRequested, this,
            [this](const QString &key, const QString &position) { openBook(key, position); });
    connect(start, &standalone::StartScreen::libraryOpenRequested, this, &Window::chooseBook);
    connect(start, &standalone::StartScreen::markUnreadRequested, this, [this](const QString &key) {
        if (controller.resetBook(key))
            store.setMark(key, library::Book::Mark::Unread);
        else
            start->showLibraryError(
                    tr("The book's reading settings and position could not be reset."));
    });
    connect(start, &standalone::StartScreen::addFolderRequested, this, &Window::chooseFolder);
    connect(start, &standalone::StartScreen::removeFolderRequested, this,
            [this](const QString &key) { store.removeFolder(key); });
    // The desktop never deletes a book file; it only leaves the library.
    connect(start, &standalone::StartScreen::removeBookRequested, this,
            [this](const QString &key) { store.removeBook(key); });
    if (store.index().settings.checkAtStart)
        QTimer::singleShot(0, this, [this] { store.scan(); });
    canvas = new standalone::WidgetCanvas(stack);
    canvas->setMouseTracking(true);
    canvas->viewport()->setMouseTracking(true);
    refreshFlash = new QLabel(canvas->viewport());
    refreshFlash->setObjectName("desktopRefreshFlash");
    refreshFlash->setAttribute(Qt::WA_TransparentForMouseEvents);
    refreshFlash->setScaledContents(true);
    refreshFlash->hide();
    captureRefreshTimer.setSingleShot(true);
    connect(&captureRefreshTimer, &QTimer::timeout, this, &Window::captureRefreshFrame);
    refreshTransition.setObjectName("desktopEinkTransition");
    refreshTransition.setParent(this);
    refreshTransition.setStartValue(0.0);
    refreshTransition.setEndValue(1.0);
    connect(&refreshTransition, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &progress) { showRefreshStep(progress.toReal()); });
    connect(&refreshTransition, &QVariantAnimation::finished, this, [this] {
        activeRefresh = {};
        refreshSource = refreshTarget = {};
        startRefresh();
    });
    connect(refreshPreviewPicker, &QComboBox::currentIndexChanged, this, [this] {
        clearRefreshPreview();
        const int profile = refreshPreviewPicker->currentData().toInt();
        auto *grayscale = qobject_cast<QGraphicsColorizeEffect *>(stack->graphicsEffect());
        if (profile == Carta1300 && !grayscale) {
            grayscale = new QGraphicsColorizeEffect(stack);
            grayscale->setColor(Qt::black);
            stack->setGraphicsEffect(grayscale);
        }
        if (grayscale)
            grayscale->setEnabled(profile == Carta1300);
        if (auto *reader = controller.window()) {
            platform::takeReaderRefresh(reader);
            reader->refreshHostPresentation();
        } else {
            applyLibraryTheme();
        }
        if (profile == NoSimulation)
            canvas->framePainted = {};
        else
            canvas->framePainted = [this](const QRegion &damage) { previewRefresh(damage); };
        if (refreshPreviewActive())
            captureRefreshFrame();
    });
    stack->addWidget(start);
    stack->addWidget(canvas);
    connect(start, &standalone::StartScreen::exitRequested, this, &QWidget::close);
    auto *file = menuBar()->addMenu(tr("File"));
    auto *open = file->addAction(tr("Open EPUB…"), this, &Window::chooseBook);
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
    connect(&controller, &standalone::ReaderController::openingProgress, start,
            &standalone::StartScreen::setProgress);
    connect(&controller, &standalone::ReaderController::reopeningBook, start,
            &standalone::StartScreen::setReopening);
    connect(&controller, &standalone::ReaderController::openingCover, start,
            &standalone::StartScreen::setCover);
    connect(&controller, &standalone::ReaderController::opened, this, [this] {
        if (!openedKey.isEmpty())
            store.setOpened(openedKey);
        clearRefreshPreview();
        auto *reader = controller.window();
        auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
        if (page) {
            page->previewDirectDamage = [this](QRegion damage) {
                if (refreshPreviewPicker->currentData().toInt() != NoSimulation)
                    pendingDirectRefresh += damage;
            };
        }
        canvas->setContent(reader, renderingDpi != 0, renderingDpi ? renderingDpi / 300.0 : 1.0);
        stack->setCurrentWidget(canvas);
        start->releaseOpening();
        reloadFrame->hide();
        reloadFrame->clear();
        sizeCanvas();
        reader->show();
        if (refreshPreviewActive())
            captureRefreshFrame();
        setUpdatesEnabled(true);
        reader->checkpoint();
        emit bookOpened();
        setPreviewControlsEnabled(true);
    });
    connect(&controller, &standalone::ReaderController::failed, this, [this](const QString &error) {
        failed = true;
        reloadFrame->hide();
        reloadFrame->clear();
        start->showLibraryError(error);
        stack->setCurrentWidget(start);
        emit bookFailed(error);
    });
    connect(&controller, &standalone::ReaderController::retiring, this,
            &Window::updateDeviceControls);
    connect(&controller, &standalone::ReaderController::closed, this, [this] {
        recordProgress();
        applyLibraryTheme();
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
                if (state != Qt::ApplicationActive && controller.window())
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
            if (deviceFrame->mask->isVisible())
                deviceFrame->mask->render(&painter, deviceFrame->mask->pos());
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
    services.presentation = windowPresentation([this](const QImage &image) {
        if (powerState != PowerState::Asleep || image.isNull())
            return false;
        showPowerFrame(image, tr("Asleep"));
        return true;
    });
    services.annotationExporter = [this](QWidget *reader) {
        return reader::pickerAnnotationExporter(reader, this);
    };
    services.devicePreview = [this] { return screenPreset != 0; };
    services.einkRefreshPreview = [this] {
        return refreshPreviewPicker->currentData().toInt() != NoSimulation;
    };
    services.colorDisplay = [this] {
        return refreshPreviewPicker->currentData().toInt() != Carta1300;
    };
    services.readerStandbySupported = true;
    // An emulated sleep or power-off suspends the reader as on Kobo.
    services.suspended = [this, host = services.suspended] {
        return powerState != PowerState::Awake || (host && host());
    };
    services.pageButtons = [this] { return screenPreset == 2; };
    services.buttonControls = [this] {
        return screenPreset == 2 ? pageButtons::paging() : pageButtons::Buttons{};
    };
    services.clock = [this] { return previewClock(); };
    services.battery = [this] { return previewBattery(); };
    services.textScale = [this] { return textSize / 100.0; };
    // Only the portrait phone has a camera band inside the reader.
    services.safeArea = [this](QSize size) {
        if (!phonePreview() || size.width() > size.height())
            return SafeArea{};
        return SafeArea{ phoneCameraBand, 0, phoneCornerRadius };
    };
    if (configureServices)
        configureServices(services);
    return services;
}

void Window::applyLibraryTheme()
{
    // The Library follows the reader's rule: a color scheme needs a host that
    // offers them, such as Android, and a color display.
    start->applyLibraryTheme(controller.preferences(), controller.fontSources(),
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

bool Window::refreshPreviewActive() const
{
    return refreshPreviewPicker->currentData().toInt() != NoSimulation && controller.window()
            && powerState == PowerState::Awake && !closing && stack->currentWidget() == canvas;
}

void Window::clearRefreshPreview()
{
    captureRefreshTimer.stop();
    refreshTransition.stop();
    refreshFlash->hide();
    refreshFlash->clear();
    displayedFrame = renderedFrame = refreshSource = refreshTarget = {};
    submittedRefresh = waitingRefresh = activeRefresh = {};
    pendingDirectRefresh = dragRefreshArea = {};
    if (auto *reader = controller.window()) {
        if (auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage")))
            page->cancelSweepInput();
    }
}

void Window::previewRefresh(const QRegion &damage)
{
    if (!refreshPreviewActive() || capturingRefresh || damage.isEmpty())
        return;
    auto *reader = controller.window();
    auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    if (!page)
        return;
    const auto refresh = platform::takeReaderRefresh(reader);
    const auto mapRegion = [this](const QRegion &rects) {
        QRegion mapped;
        for (const auto &rect : rects)
            mapped += canvas->viewportTransform().mapRect(QRectF(rect)).toAlignedRect();
        return mapped;
    };
    const auto direct = mapRegion(std::exchange(pendingDirectRefresh, {}));
    const bool dragging = reader->property("reader_annotation_drag").toBool();
    Waveform waveform = page->takePreviewSweepFrame() ? Waveform::Immediate : Waveform::Ui;
    QRegion region;
    if (refresh.clean) {
        waveform = Waveform::Cleanup;
        region = canvas->viewport()->rect();
        if (!dragging)
            dragRefreshArea = {};
    } else if (refresh.pageTurn && !page->sweeping()) {
        const bool dark = reader->property("reader_dark").toBool();
        const bool color = refreshPreviewPicker->currentData().toInt() != Carta1300;
        const bool full =
                platform::pageRefreshContent(reader).needsFullUpdate(reader->rect(), color);
        waveform = Waveform::Text;
        if (refresh.strongPageTurn && !dark && !full) {
            waveform = Waveform::Strong;
            const auto changed = page->pendingStrongPageTurnDamage();
            page->consumeStrongPageTurnDamage(changed);
            region = mapRegion(changed.translated(page->mapTo(reader, QPoint())));
        }
    } else if (dragging && !direct.isEmpty()) {
        waveform = Waveform::Direct;
        region = direct;
        dragRefreshArea += direct;
    } else if (!dragging && !dragRefreshArea.isEmpty()) {
        waveform = Waveform::Text;
        region = std::exchange(dragRefreshArea, {});
    }
    if (waveform > submittedRefresh.waveform)
        submittedRefresh = { waveform, region, {} };
    else if (waveform == submittedRefresh.waveform)
        submittedRefresh.region += region;
    if (!captureRefreshTimer.isActive())
        captureRefreshTimer.start(0);
}

void Window::captureRefreshFrame()
{
    if (!refreshPreviewActive())
        return;
    auto *viewport = canvas->viewport();
    const qreal dpr = viewport->devicePixelRatioF();
    QImage frame((QSizeF(viewport->size()) * dpr).toSize(), QImage::Format_RGB32);
    if (frame.isNull())
        return;
    frame.setDevicePixelRatio(dpr);
    frame.fill(Qt::white);
    {
        QScopedValueRollback<bool> capturing(capturingRefresh, true);
        // The retained screen is a viewport child. Leave it out of the capture.
        viewport->render(&frame, QPoint(), {}, QWidget::DrawWindowBackground);
    }
    auto update = std::exchange(submittedRefresh, {});
    if (frame.size() != renderedFrame.size() || dpr != renderedFrame.devicePixelRatio()) {
        clearRefreshPreview();
        renderedFrame = displayedFrame = frame;
        refreshFlash->setGeometry(viewport->rect());
        refreshFlash->setPixmap(QPixmap::fromImage(displayedFrame));
        refreshFlash->raise();
        refreshFlash->show();
        return;
    }
    const auto changed = render::imageDamage(renderedFrame, frame);
    if (!changed.isEmpty()) {
        update.damage = QRectF(changed.x() / dpr, changed.y() / dpr, changed.width() / dpr,
                               changed.height() / dpr)
                                .toAlignedRect();
        renderedFrame = std::move(frame);
    }
    update.region &= viewport->rect();
    if (update.waveform == Waveform::Immediate || update.waveform == Waveform::Ui)
        update.damage -= dragRefreshArea;
    update.damage += update.region;
    if (update.damage.isEmpty())
        return;
    if (update.waveform == Waveform::Ui && activeRefresh.waveform == Waveform::Ui
        && waitingRefresh.damage.isEmpty()) {
        // Sample the latest state of a control that changes again before it is displayed.
        refreshTarget = renderedFrame;
        activeRefresh.damage += update.damage;
        return;
    }
    if (update.waveform > waitingRefresh.waveform) {
        waitingRefresh.waveform = update.waveform;
        waitingRefresh.region = update.region;
    } else if (update.waveform == waitingRefresh.waveform) {
        waitingRefresh.region += update.region;
    }
    waitingRefresh.damage += update.damage;
    if (refreshTransition.state() == QAbstractAnimation::Stopped)
        startRefresh();
}

void Window::startRefresh()
{
    if (waitingRefresh.damage.isEmpty())
        return;
    activeRefresh = std::exchange(waitingRefresh, {});
    if (activeRefresh.waveform == Waveform::Immediate) {
        presentRefresh(renderedFrame, activeRefresh.damage);
        activeRefresh = {};
        return;
    }
    refreshSource = displayedFrame;
    refreshTarget = renderedFrame;
    refreshStep = 0;
    const bool carta = refreshPreviewPicker->currentData().toInt() == Carta1300;
    int duration = carta ? 260 : 350;
    switch (activeRefresh.waveform) {
    case Waveform::Ui:
        duration = carta ? 180 : 240;
        break;
    case Waveform::Direct:
        duration = carta ? 140 : 200;
        break;
    case Waveform::Strong:
        duration = carta ? 240 : 300;
        break;
    case Waveform::Cleanup:
        duration = carta ? 600 : 750;
        break;
    case Waveform::Immediate:
    case Waveform::Text:
        break;
    }
    refreshTransition.setCurrentTime(0);
    refreshTransition.setDuration(duration);
    refreshTransition.start();
}

void Window::showRefreshStep(qreal progress)
{
    const auto waveform = activeRefresh.waveform;
    if (waveform == Waveform::Immediate)
        return;
    const bool cleanup = waveform == Waveform::Cleanup;
    const bool inverting = cleanup || waveform == Waveform::Strong;
    // Let the new frame settle after a brief paper flash.
    constexpr qreal paperStart = 0.55;
    constexpr int paperFlashMilliseconds = 40;
    const qreal paperEnd =
            paperStart + qreal(paperFlashMilliseconds) / refreshTransition.duration();
    const int step = progress >= 1.0 || (cleanup && progress >= paperEnd) ? 3
            : cleanup && progress >= paperStart                           ? 2
            : inverting && progress >= 0.20                               ? 1
                                                                          : 0;
    if (step == refreshStep)
        return;
    refreshStep = step;
    if (step == 0)
        return;
    if (step == 1) {
        auto inverted = refreshSource;
        inverted.invertPixels();
        presentRefresh(inverted, activeRefresh.region);
    } else if (step == 2) {
        auto paper = refreshSource;
        paper.fill(controller.window()->property("reader_dark").toBool() ? Qt::black : Qt::white);
        presentRefresh(paper, activeRefresh.region);
    } else if (waveform == Waveform::Direct) {
        auto threshold = refreshTarget;
        const qreal dpr = threshold.devicePixelRatio();
        for (const auto &rect : activeRefresh.region) {
            const auto pixels =
                    QRectF(rect.x() * dpr, rect.y() * dpr, rect.width() * dpr, rect.height() * dpr)
                            .toAlignedRect()
                    & threshold.rect();
            for (int y = pixels.top(); y <= pixels.bottom(); ++y) {
                auto *row = reinterpret_cast<QRgb *>(threshold.scanLine(y));
                for (int x = pixels.left(); x <= pixels.right(); ++x)
                    row[x] = qGray(row[x]) < 128 ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
            }
        }
        presentRefresh(threshold, activeRefresh.damage);
    } else {
        presentRefresh(refreshTarget, activeRefresh.damage);
    }
}

void Window::presentRefresh(const QImage &image, const QRegion &region)
{
    {
        QPainter painter(&displayedFrame);
        painter.setClipRegion(region);
        painter.drawImage(QPoint(), image);
    }
    refreshFlash->setPixmap(QPixmap::fromImage(displayedFrame));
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
    return standalone::librarySleepFrame(controller, store, pixels(), previewBattery(),
                                         previewClock(), poweredOff);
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
            image = libraryPowerFrame(true);
        }
        showPowerFrame(image, tr("Powered off"));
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
    if (screenPreset) {
        QSize size = screenPreset == 2 ? QSize(1264, 1680)
                : phonePreview()       ? QSize(720, 1600)
                                       : QSize(1072, 1448);
        if (rotateAction->isChecked()) {
            size.transpose();
            if (phonePreview())
                size.rwidth() -= 2 * phoneCameraBand;
        }
        return size;
    }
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
                           cameraBand ? phoneCameraBand : 0);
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
        clearRefreshPreview();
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
    const auto path =
            QFileDialog::getOpenFileName(this, tr("Open EPUB"), {}, tr("EPUB books (*.epub)"));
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

void Window::recordProgress()
{
    if (openedKey.isEmpty())
        return;
    const auto progress = library::savedProgress(controller.savedState(openedKey));
    store.setProgress(std::exchange(openedKey, {}), progress.percent, progress.finished);
}

QWidget *Window::libraryWidget()
{
    return start->library();
}

void Window::openBook(const QString &path, const QString &position)
{
    const auto absolute = QFileInfo(path).absoluteFilePath();
    if (closing || powerState != PowerState::Awake
        || (controller.window() && controller.path() == absolute))
        return;
    recordProgress();
    const bool restart = store.index().books.value(absolute).status() == library::Status::Finished;
    // Every entry point, including Finder and drag-and-drop, joins the library.
    if (store.index().books.contains(absolute) || store.addBook(absolute)) {
        openedKey = absolute;
    }
    failed = false;
    sizeCanvas();
    setPreviewControlsEnabled(false);
    deviceFrame->previous->setEnabled(false);
    deviceFrame->next->setEnabled(false);
    // A direct switch skips the return to the Library that refreshes its settings.
    if (!controller.idle())
        start->library()->setReaderPreferences(controller.preferences());
    start->showOpening(absolute);
    stack->setCurrentWidget(start);
    controller.open(absolute, pixels(), {}, restart, position, start->openingThumbnail());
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
    // Only turn from the reading surface. The same keys must remain available
    // to search fields, sliders, lists and dialogs while controls are open.
    for (auto *child : reader->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if (child->isVisible() && child->objectName() != "readingPage"
            && child->objectName() != "header")
            return;
    auto *page = static_cast<ReadingPage *>(reader->findChild<QWidget *>("readingPage"));
    if (page && page->swiped)
        page->swiped(direction);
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
        if (widget && (widget == reader || reader->isAncestorOf(widget)) && !repairPending) {
            repairPending = true;
            QTimer::singleShot(0, this, [this] {
                repairPending = false;
                auto *reader = controller.window();
                if (!reader)
                    return;
                // Qt's proxy can leave newly created children disabled after
                // a resize. Keep explicit disables made by the reader.
                for (auto *child : reader->findChildren<QWidget *>())
                    if (!child->updatesEnabled()
                        && !child->testAttribute(Qt::WA_ForceUpdatesDisabled)
                        && child->parentWidget() && child->parentWidget()->updatesEnabled())
                        child->setUpdatesEnabled(true);
            });
        }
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

void Window::dragEnterEvent(QDragEnterEvent *event)
{
    const auto urls = event->mimeData()->urls();
    if (urls.size() == 1 && urls.first().isLocalFile()
        && QFileInfo(urls.first().toLocalFile()).suffix().compare("epub", Qt::CaseInsensitive) == 0)
        event->acceptProposedAction();
}

void Window::dropEvent(QDropEvent *event)
{
    const auto urls = event->mimeData()->urls();
    if (urls.size() == 1 && urls.first().isLocalFile()) {
        openBook(urls.first().toLocalFile());
        event->acceptProposedAction();
    }
}
} // namespace kobalt::desktop
