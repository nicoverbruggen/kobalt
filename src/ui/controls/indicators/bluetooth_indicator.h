#pragma once
#include "ui/style/theme.h"
#include <QLabel>

namespace kobalt::ui {
class BluetoothIndicator final : public QWidget
{
public:
    explicit BluetoothIndicator(QWidget *parent);

    // The radio is on, whether or not a device is connected.
    bool active() const { return enabled; }

    // Returns whether anything changed.
    bool setStatus(bool enabled, bool connected);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    bool enabled = false, connected = false;
};
} // namespace kobalt::ui
