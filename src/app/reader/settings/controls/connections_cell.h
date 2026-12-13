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
} // namespace kobalt::reader
