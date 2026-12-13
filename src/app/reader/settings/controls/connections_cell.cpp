#include "ui/controls/buttons/button.h"
#include "connections_cell.h"
#include "ui/controls/buttons/cell_button.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "ui/controls/icons.h"
#include "ui/controls/options/described_option.h"
#include "ui/controls/panel.h"
#include "ui/controls/labels/interface_label.h"
#include "ui/dialogs/modal_overlay.h"
#include "ui/panel_timing.h"
#include "ui/style/metrics.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include <QHBoxLayout>
#include <QPainter>
#include <QVBoxLayout>
#include <utility>

namespace kobalt::reader {
namespace metrics = ui::metrics;
namespace chrome = metrics::chrome;
using ui::px;

namespace {
// The Wi-Fi glyphs are wider than tall, as in the status bar.
int wifiWidth()
{
    return int(chrome::cellIcon) * int(metrics::panel::wifiIconWidth)
            / int(metrics::panel::bluetoothIconSize);
}

int iconGap()
{
    return px(16);
}

// A Settings row with Kobalt's toggle in place of the checkbox.

} // namespace

ConnectionsCell::ConnectionsCell(QWidget *parent) : ui::Button(parent)
{
    setObjectName("settingsConnections");
    setAccessibleName(strings::get("connections.open"));
    setFocusPolicy(Qt::NoFocus);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    hide();
}

void ConnectionsCell::setState(RadioIcon wifiIcon, bool bluetoothVisible, RadioIcon bluetoothIcon)
{
    wifiIcon.connected = wifiIcon.on && wifiIcon.connected;
    bluetoothIcon.connected = bluetoothIcon.on && bluetoothIcon.connected;
    if (wifi == wifiIcon && bluetoothShown == bluetoothVisible && bluetooth == bluetoothIcon)
        return;
    const bool widthChanged = bluetoothShown != bluetoothVisible;
    wifi = wifiIcon;
    bluetoothShown = bluetoothVisible;
    bluetooth = bluetoothIcon;
    if (widthChanged)
        updateGeometry();
    update();
}

QSize ConnectionsCell::sizeHint() const
{
    const int content = wifiWidth() + (bluetoothShown ? iconGap() + int(chrome::cellIcon) : 0);
    // The same side space as the close cell has around its icon.
    const int sides = int(chrome::cellWidth) - int(chrome::cellIcon);
    return { content + sides, int(chrome::actionHeight) - int(chrome::heavyRule) };
}

void ConnectionsCell::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const bool pressed = isEnabled() && isDown();
    const auto paper = palette().color(QPalette::Window);
    const auto ink = palette().color(QPalette::WindowText);
    painter.fillRect(rect(), pressed ? ink : paper);
    ui::paintEdges(painter, rect(), Qt::LeftEdge, palette().color(QPalette::Mid));
    const auto color = pressed ? paper : ink;
    const int icon = chrome::cellIcon;
    const int content = wifiWidth() + (bluetoothShown ? iconGap() + icon : 0);
    const qreal left = (width() - content) / 2.0, top = (height() - icon) / 2.0;
    // The same dimming as the reading menu's status icons.
    const auto opacity = [](RadioIcon radio) { return radio.on && !radio.connected ? .45 : 1.; };
    painter.setOpacity(opacity(wifi));
    ui::paintWifiStatusIcon(painter,
                            wifi.on ? ui::ControlIcon::WifiHigh : ui::ControlIcon::WifiDisconnected,
                            QRectF(left, top, wifiWidth(), icon), color);
    if (!bluetoothShown)
        return;
    painter.setOpacity(opacity(bluetooth));
    ui::paintOpeningIcon(painter,
                         bluetooth.on ? ui::ControlIcon::Bluetooth : ui::ControlIcon::BluetoothOff,
                         QRectF(left + wifiWidth() + iconGap(), top, icon, icon), color);
}
} // namespace kobalt::reader
