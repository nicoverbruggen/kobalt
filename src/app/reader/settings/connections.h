#pragma once
#include "platform/api/reader_host_services.h"
#include "ui/controls/buttons.h"
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <functional>

namespace kobalt::ui {
class DescribedOption;
class ModalOverlay;
} // namespace kobalt::ui

namespace kobalt::reader {
// The Settings header cell left of the close cell. It shows whether Wi-Fi
// and, on hosts that have it, Bluetooth are on. Each icon has a slash while
// its radio is off, and is dimmed while the radio is on without a network or
// a device. A tap opens the Connections sheet; it never switches a radio by
// itself.
class ConnectionsCell final : public ui::Button
{
public:
    explicit ConnectionsCell(QWidget *parent);

    struct RadioIcon
    {
        bool on = false, connected = false;

        bool operator==(const RadioIcon &other) const
        {
            return on == other.on && connected == other.connected;
        }
    };

    void setState(RadioIcon wifi, bool bluetoothShown, RadioIcon bluetooth);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    RadioIcon wifi, bluetooth;
    bool bluetoothShown = false;
};

// Switches Wi-Fi and Bluetooth through the host and shows them in the
// header cell and the Connections sheet. A switch stays busy from the tap
// until the host reports the new state, or until a deadline passes and the
// rows show whatever the host reports. Only one change per radio runs at a
// time.
class Connections final : public QObject
{
public:
    Connections(QObject *parent, const ReaderHostServices &services);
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
    std::function<RadioCapabilities()> radios;
    std::function<bool(bool)> setWifi, setBluetooth;
    RadioCapabilities capabilities;
    WifiStatus wifiStatus;
    BluetoothStatus bluetoothStatus;
    Radio wifi, bluetooth;
    QPointer<ConnectionsCell> cell;
    QPointer<ui::ModalOverlay> sheet;
    QPointer<ui::DescribedOption> wifiRow, bluetoothRow;
};
} // namespace kobalt::reader
