#pragma once
#include "ui/controls/icons.h"
#include "ui/controls/widget_traits.h"
#include "ui/style/theme.h"
#include "ui/style/metrics.h"
#include <QBoxLayout>
#include <QEvent>

#include "render/tap_zones.h"
#include "ui/controls/buttons/button.h"

namespace kobalt::ui {
// A selectable diagram of the actual page hit regions, with a label below it.

class TapZoneButton : public Button
{
public:
    TapZoneButton(tapZones::Layout layout, tapZones::MenuTap menuTap, bool rightToLeft,
                  QWidget *parent);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    tapZones::Layout layout;
    tapZones::MenuTap menuTap;
    bool rightToLeft;
};
} // namespace kobalt::ui
