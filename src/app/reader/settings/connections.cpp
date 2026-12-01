#include "connections.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include "ui/controls/icons.h"
#include "ui/controls/options.h"
#include "ui/controls/panels.h"
#include "ui/controls/text.h"
#include "ui/dialogs/modals.h"
#include "ui/style/metrics.h"
#include "ui/style/styles.h"
#include "ui/style/theme.h"
#include <QHBoxLayout>
#include <QPainter>
#include <QVBoxLayout>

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
ui::DescribedOption *radioRow(QWidget *parent, const char *name, const QString &label,
                              ui::ControlIcon icon, ui::DescribedOption::IconBranch branch,
                              ui::Edges dividers)
{
    auto *row = new ui::DescribedOption(label, {}, parent);
    row->setObjectName(name);
    auto presentation = row->presentation();
    presentation.indicator = ui::DescribedOption::Indicator::Toggle;
    presentation.pressedFill = true;
    presentation.dividers = dividers;
    presentation.horizontalInset = chrome::inset;
    presentation.labelPixels = chrome::labelText;
    presentation.descriptionPixels = chrome::descriptionText;
    presentation.minimumRowHeight = chrome::optionHeight;
    row->setPresentation(presentation);
    row->setLeadingIcon(icon, branch);
    return row;
}

int sheetWidth(const QWidget *parent)
{
    return qMax(1, qMin(int(px(1264)), parent->width() - 2 * int(metrics::notice::sideClearance)));
}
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

Connections::Connections(QObject *parent, const ReaderHostServices &services)
    : QObject(parent),
      radios(services.radios),
      setWifi(services.setWifi),
      setBluetooth(services.setBluetooth)
{
    for (auto *radio : { &wifi, &bluetooth }) {
        radio->deadline.setSingleShot(true);
        connect(&radio->deadline, &QTimer::timeout, this, [this, radio] {
            finish(*radio);
            present();
        });
    }
    refresh();
}

Connections::~Connections()
{
    dismiss();
}

void Connections::refresh()
{
    RadioCapabilities next;
    if (radios && setWifi)
        next = radios();
    next.bluetooth = next.bluetooth && next.wifi && bool(setBluetooth);
    const bool changed = next.wifi != capabilities.wifi || next.bluetooth != capabilities.bluetooth
            || next.bluetoothTurnsOnWifi != capabilities.bluetoothTurnsOnWifi;
    capabilities = next;
    if (!changed)
        return;
    // The rows were built for the old host.
    dismiss();
    finish(wifi);
    finish(bluetooth);
    present();
}

void Connections::wifiChanged(const WifiStatus &status)
{
    wifiStatus = status;
    wifi.on = status.enabled;
    if (wifi.busy && wifi.on == wifi.target)
        finish(wifi);
    present();
}

void Connections::bluetoothChanged(const BluetoothStatus &status)
{
    bluetoothStatus = status;
    bluetooth.on = status.enabled;
    if (bluetooth.busy && bluetooth.on == bluetooth.target)
        finish(bluetooth);
    present();
}

void Connections::attach(ConnectionsCell *target)
{
    cell = target;
    present();
}

void Connections::open(QWidget *window)
{
    if (sheet || !available() || !window)
        return;
    auto *overlay = new ui::ModalOverlay(window);
    sheet = overlay;
    overlay->setObjectName("connectionsSheet");
    overlay->setDimmed(true);
    overlay->setGeometry(window->rect());
    overlay->dismissed = [this] { dismiss(); };
    auto *card = overlay->card();
    auto *rows = card->rows();
    rows->setContentsMargins(metrics::control::border, metrics::control::border,
                             metrics::control::border, metrics::control::border);
    rows->setSpacing(0);

    // The same header as the Automatic sync sheet: a bold title and a close cell.
    auto *header = new ui::Panel(card, Qt::BottomEdge);
    header->setFixedHeight(chrome::actionHeight);
    auto *headerRow = new QHBoxLayout(header);
    headerRow->setContentsMargins(0, 0, 0, metrics::control::border);
    headerRow->setSpacing(0);
    auto *title = new ui::InterfaceLabel(strings::get("connections.title"), header);
    title->setObjectName("connectionsTitle");
    title->setContentsMargins(chrome::inset, 0, chrome::inset, 0);
    ui::readerStyle(title, ui::styles::font(chrome::labelText, true));
    headerRow->addWidget(title, 1);
    auto *close = new ui::CellButton(ui::ControlIcon::Close, header);
    close->setObjectName("connectionsClose");
    close->setAccessibleName(strings::get("settings.close"));
    close->setRule(Qt::LeftEdge);
    close->setFixedSize(chrome::cellWidth, chrome::actionHeight - metrics::control::border);
    headerRow->addWidget(close);
    connect(close, &QPushButton::clicked, this, [this] { dismiss(); });
    rows->addWidget(header);

    // On firmware 4, Bluetooth hangs off Wi-Fi: a line joins their icons and
    // no rule separates the rows.
    using Branch = ui::DescribedOption::IconBranch;
    const bool linked = capabilities.bluetooth && capabilities.bluetoothTurnsOnWifi;
    wifiRow = radioRow(card, "connectionsWifi", strings::get("connections.wifi"),
                       ui::ControlIcon::WifiHigh, linked ? Branch::Parent : Branch::None,
                       capabilities.bluetooth && !linked ? ui::Edges(Qt::BottomEdge) : ui::Edges());
    rows->addWidget(wifiRow);
    connect(wifiRow, &QAbstractButton::clicked, this, [this](bool on) { switchWifi(on); });
    if (capabilities.bluetooth) {
        bluetoothRow =
                radioRow(card, "connectionsBluetooth", strings::get("connections.bluetooth"),
                         ui::ControlIcon::Bluetooth, linked ? Branch::Child : Branch::None, {});
        rows->addWidget(bluetoothRow);
        connect(bluetoothRow, &QAbstractButton::clicked, this,
                [this](bool on) { switchBluetooth(on); });
    }
    present();
    overlay->show();
    overlay->raise();
    if (sheetShown)
        sheetShown(overlay);
    present();
}

void Connections::dismiss()
{
    if (!sheet)
        return;
    auto *overlay = sheet.data();
    sheet = nullptr;
    wifiRow = nullptr;
    bluetoothRow = nullptr;
    overlay->hide();
    overlay->deleteLater();
    present();
}

void Connections::switchWifi(bool on)
{
    if (wifi.busy || !setWifi) {
        present();
        return;
    }
    start(wifi, on);
    present();
    afterBusyShown([this, on] {
        if (!setWifi(on)) {
            finish(wifi);
            present();
        }
    });
}

void Connections::switchBluetooth(bool on)
{
    if (bluetooth.busy || !setBluetooth) {
        present();
        return;
    }
    start(bluetooth, on);
    // Nickel 4 turns Wi-Fi on first, so that row is busy too.
    const bool withWifi = on && capabilities.bluetoothTurnsOnWifi && !wifi.on && !wifi.busy;
    if (withWifi)
        start(wifi, true);
    present();
    afterBusyShown([this, on, withWifi] {
        if (!setBluetooth(on)) {
            finish(bluetooth);
            if (withWifi)
                finish(wifi);
            present();
        }
    });
}

void Connections::afterBusyShown(std::function<void()> call)
{
    // Let the click handler return before painting the busy rows. Queue the
    // switch separately so any work Qt posted while painting can run before
    // the host waits on the GUI thread.
    qt::invoke(
            this,
            [this, call = std::move(call)] {
                for (auto *row : { wifiRow.data(), bluetoothRow.data() }) {
                    if (row && row->isVisible())
                        row->repaint();
                }
                qt::invoke(this, std::move(call), Qt::QueuedConnection);
            },
            Qt::QueuedConnection);
}

void Connections::start(Radio &radio, bool target)
{
    radio.busy = true;
    radio.target = target;
    radio.deadline.start(deadlineMs);
}

void Connections::finish(Radio &radio)
{
    radio.busy = false;
    radio.deadline.stop();
}

QString Connections::wifiCaption() const
{
    if (wifi.busy)
        return strings::get(wifi.target ? "connections.turning_on" : "connections.turning_off");
    if (!wifi.on)
        return strings::get("common.off");
    if (!wifiStatus.connected)
        return strings::get("connections.wifi_not_connected");
    return strings::get("connections.wifi_connected");
}

QString Connections::bluetoothCaption() const
{
    if (bluetooth.busy)
        return strings::get(bluetooth.target ? "connections.turning_on"
                                             : "connections.turning_off");
    if (bluetooth.on)
        return strings::get(bluetoothStatus.connected ? "connections.bluetooth_connected"
                                                      : "connections.bluetooth_not_connected");
    if (capabilities.bluetoothTurnsOnWifi && !wifi.on)
        return strings::get("connections.bluetooth_turns_on_wifi");
    return strings::get("common.off");
}

void Connections::present()
{
    const bool wifiShown = wifi.busy ? wifi.target : wifi.on;
    const bool bluetoothShown = bluetooth.busy ? bluetooth.target : bluetooth.on;
    // The dimmed header stays still until the Connections sheet closes.
    if (cell && !sheet)
        cell->setState({ wifiShown, !wifi.busy && wifiStatus.connected }, capabilities.bluetooth,
                       { bluetoothShown, !bluetooth.busy && bluetoothStatus.connected });
    if (!sheet)
        return;
    if (wifiRow) {
        wifiRow->setChecked(wifiShown);
        wifiRow->setBusy(wifi.busy);
        wifiRow->setDescription(wifiCaption());
    }
    if (bluetoothRow) {
        bluetoothRow->setChecked(bluetoothShown);
        bluetoothRow->setBusy(bluetooth.busy);
        bluetoothRow->setDescription(bluetoothCaption());
    }
    // A caption can wrap to another line, so the card fits again.
    auto *card = sheet->card();
    card->fitToWidth(sheetWidth(sheet->parentWidget()));
    card->fitToHeight(sheet->parentWidget()->height() - 2 * int(metrics::notice::sideClearance));
    sheet->centerCard();
}
} // namespace kobalt::reader
