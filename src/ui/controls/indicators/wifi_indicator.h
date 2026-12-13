#pragma once
#include "ui/style/theme.h"
#include <QLabel>

namespace kobalt::ui {
class WifiIndicator final : public QWidget
{
public:
    explicit WifiIndicator(QWidget *parent);

    // The radio is on, whether or not it has a network.
    bool active() const { return enabled; }

    bool setStatus(bool enabled, bool connected, int strength);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    bool enabled = false, connected = false;
    int strength = -1;
};
} // namespace kobalt::ui
