#include "bluetooth_indicator.h"
#include "ui/controls/icons.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/fonts.h"
#include "ui/style/private_text.h"
#include "support/percentage_text.h"
#include <QPainter>
#include <cmath>
#include <QtMath>

namespace kobalt::ui {
BluetoothIndicator::BluetoothIndicator(QWidget *parent) : QWidget(parent)
{
    setFixedSize(metrics::panel::bluetoothIconSize, metrics::panel::statusHeight);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAccessibleName(strings::get("components.bluetooth_enabled"));
    hide();
}

bool BluetoothIndicator::setStatus(bool radio, bool device)
{
    device = radio && device;
    if (enabled == radio && connected == device)
        return false;
    enabled = radio;
    connected = device;
    setAccessibleName(strings::get(device ? "components.bluetooth_connected"
                                          : "components.bluetooth_enabled"));
    update();
    return true;
}

void BluetoothIndicator::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const int side = metrics::panel::bluetoothIconSize;
    // Dimmed without a device, as the Wi-Fi icon is without a network.
    if (!connected)
        painter.setOpacity(.45);
    paintOpeningIcon(painter, ControlIcon::Bluetooth, QRectF(0, (height() - side) / 2., side, side),
                     palette().color(QPalette::WindowText));
}
} // namespace kobalt::ui
