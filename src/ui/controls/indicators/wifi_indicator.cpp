#include "wifi_indicator.h"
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
WifiIndicator::WifiIndicator(QWidget *parent) : QWidget(parent)
{
    const int width = metrics::panel::wifiIconWidth;
    const int reference = metrics::panel::bluetoothIconSize;
    // Equal width parity keeps their centers on the same pixel grid.
    setFixedSize(width + (width - reference) % 2, metrics::panel::statusHeight);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
}

bool WifiIndicator::setStatus(bool radio, bool online, int bars)
{
    online = radio && online;
    bars = online && bars >= 0 ? qBound(0, bars, 4) : -1;
    if (enabled == radio && connected == online && strength == bars)
        return false;
    enabled = radio;
    connected = online;
    strength = bars;
    setAccessibleName(online && bars >= 0
                              ? strings::get("components.wifi_signal").arg(bars)
                              : strings::get(!radio            ? "components.wifi_off"
                                                     : !online ? "components.wifi_disconnected"
                                                               : "components.wifi_connected"));
    update();
    return true;
}

void WifiIndicator::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const int side = metrics::panel::bluetoothIconSize;
    const ControlIcon levels[] = { ControlIcon::WifiNone, ControlIcon::WifiLow,
                                   ControlIcon::WifiMedium, ControlIcon::WifiHigh };
    // Map Nickel's 0..4 reports to Phosphor's four signal silhouettes. Before
    // the first report, and while not connected, the icon shows full signal.
    // Without a network it is dimmed.
    const auto icon =
            !connected || strength < 0 ? ControlIcon::WifiHigh : levels[(strength * 3 + 2) / 4];
    if (!connected)
        painter.setOpacity(.45);
    paintWifiStatusIcon(painter, icon, QRectF(0, (height() - side) / 2. - px(1), width(), side),
                        palette().color(QPalette::WindowText));
}
} // namespace kobalt::ui
