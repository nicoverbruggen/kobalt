#pragma once
#include <QWidget>

class QPushButton;
class QPainterPath;

namespace kobalt::desktop {
class PhoneScreenMask;

// Dimensions are in device pixels at 300 PPI. The asymmetric grip belongs
// outside the Libra screen, so its buttons never reduce the reading viewport.
class DeviceFrame final : public QWidget
{
public:
    explicit DeviceFrame(QWidget *parent);

    static constexpr int phoneCameraBand = 60, phoneCornerRadius = 80;
    static QSize bodySize(int preset, bool landscape);
    static QSize screenSize(int preset, bool landscape);

    // Returns the reader's part of the screen. Only the phone in landscape
    // keeps part of its screen outside the reader.
    QRect layoutScreen(int preset, bool landscape, QRect bounds);
    void hideScreen();
    // Keeps the corners and the camera above the reader after it moves.
    void raiseMask();
    void renderMask(QPainter &painter);

    QPushButton *previous, *next;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QPainterPath bodyShape(const QRectF &body) const;
    void paintWordmark(QPainter &painter) const;
    PhoneScreenMask *mask;
    bool libra = false, phone = false, landscape = false;
    QSize portraitBody;
    QRect portraitScreen, screenBounds;
    qreal screenCornerRadius = 0;
};
} // namespace kobalt::desktop
