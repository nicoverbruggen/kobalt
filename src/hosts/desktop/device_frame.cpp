#include "device_frame.h"
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QtMath>
#include "ui/controls/brand_wordmark.h"

namespace kobalt::desktop {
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
constexpr int phoneCameraSize = 34;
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
        const qreal radius = DeviceFrame::phoneCornerRadius * scale;
        screen.addRoundedRect(QRectF(rect()), radius, radius);
        painter.fillPath(corners.subtracted(screen), phoneGlass);
        const qreal camera = phoneCameraSize * scale, band = DeviceFrame::phoneCameraBand * scale;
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

DeviceFrame::DeviceFrame(QWidget *parent) : QWidget(parent)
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

QSize DeviceFrame::bodySize(int preset, bool landscape)
{
    const QSize body = preset == 2 ? QSize(1708, 1902)
            : preset == 3          ? QSize(800, 1680)
                                   : QSize(1323, 1890);
    return landscape ? body.transposed() : body;
}

static QRect portraitViewport(int preset)
{
    return preset == 2    ? QRect(90, 111, 1264, 1680)
            : preset == 3 ? QRect(40, 40, 720, 1600)
                          : QRect(126, 150, 1072, 1448);
}

QSize DeviceFrame::screenSize(int preset, bool landscape)
{
    QSize size = portraitViewport(preset).size();
    if (landscape) {
        size.transpose();
        if (preset == 3)
            size.rwidth() -= 2 * phoneCameraBand;
    }
    return size;
}

QRect DeviceFrame::layoutScreen(int preset, bool landscape, QRect bounds)
{
    libra = preset == 2;
    phone = preset == 3;
    QSize body = bodySize(preset, false);
    QRect screen = portraitViewport(preset);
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
    setGeometry(QRect(bounds.center() - QPoint(fitted.width() / 2, fitted.height() / 2), fitted));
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

void DeviceFrame::hideScreen()
{
    hide();
    mask->hide();
}

void DeviceFrame::raiseMask()
{
    if (mask->isVisible())
        mask->raise();
}

void DeviceFrame::renderMask(QPainter &painter)
{
    if (mask->isVisible())
        mask->render(&painter, mask->pos());
}

// The body is drawn in portrait device pixels and turned with the device,
// so the wordmark and the asymmetric corners turn with it.
void DeviceFrame::paintEvent(QPaintEvent *)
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

// The Clara follows Kobo's front photo, as on the website: tight top
// corners (about 5 mm) and round bottom corners (about 14 mm). The radii
// are those of a circle that looks about the same size.
QPainterPath DeviceFrame::bodyShape(const QRectF &body) const
{
    const qreal top = continuousCorner * (phone ? 88 : libra ? 70 : 60);
    const qreal bottom = continuousCorner * (phone ? 88 : libra ? 70 : 165);
    QPainterPath path;
    path.moveTo(body.left() + top, body.top());
    addCorner(path, QPointF(body.right() - top, body.top() + top), top, 1, -1, true);
    addCorner(path, QPointF(body.right() - bottom, body.bottom() - bottom), bottom, 1, 1, false);
    addCorner(path, QPointF(body.left() + bottom, body.bottom() - bottom), bottom, -1, 1, true);
    addCorner(path, QPointF(body.left() + top, body.top() + top), top, -1, -1, false);
    path.closeSubpath();
    return path;
}

// The wordmark sits centred below the screen: on the Clara's chin at the
// website's 91.5% of the height, and in the Libra's narrow bottom bezel.
void DeviceFrame::paintWordmark(QPainter &painter) const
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
} // namespace kobalt::desktop
