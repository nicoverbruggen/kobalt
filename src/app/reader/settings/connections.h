#pragma once
#include "platform/api/radio_controls.h"
#include "ui/controls/buttons/button.h"
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <functional>

namespace kobalt::ui {
class DescribedOption;
class ModalOverlay;
} // namespace kobalt::ui

#include "app/reader/settings/controls/connections_cell.h"

namespace kobalt::reader {
// Switches Wi-Fi and Bluetooth through the host and shows them in the
// header cell and the Connections sheet. A switch stays busy from the tap
// until the host reports the new state, or until a deadline passes and the
// rows show whatever the host reports. Only one change per radio runs at a
// time.
class Connections final : public QObject
{
public:
    Connections(QObject *parent, RadioControls controls);
    ~Connections() override;
    // Asks the host again which radios it can switch, for example when
    // Settings opens or the desktop simulator changes host.
    void refresh();

    bool available() const { return capabilities.wifi; }

    void wifiChanged(const WifiStatus &status);
    void bluetoothChanged(const BluetoothStatus &status);
    void attach(ConnectionsCell *cell);
    void open(QWidget *window);
    void dismiss();
    // The reader gives the sheet its text refresh and keeps it above panels.
    std::function<void(ui::ModalOverlay *)> sheetShown;
    // How long a switch may stay busy. Tests shorten it.
    int deadlineMs = 30000;

private:
    struct Radio
    {
        bool on = false, busy = false, target = false;
        QTimer deadline;
    };

    void switchWifi(bool on);
    void switchBluetooth(bool on);
    void afterBusyShown(std::function<void()> call);
    void start(Radio &radio, bool target);
    void finish(Radio &radio);
    void present();
    QString wifiCaption() const;
    QString bluetoothCaption() const;
    RadioControls controls;
    RadioCapabilities capabilities;
    WifiStatus wifiStatus;
    BluetoothStatus bluetoothStatus;
    Radio wifi, bluetooth;
    QPointer<ConnectionsCell> cell;
    QPointer<ui::ModalOverlay> sheet;
    QPointer<ui::DescribedOption> wifiRow, bluetoothRow;
};
} // namespace kobalt::reader
