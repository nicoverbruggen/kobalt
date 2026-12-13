#pragma once
#include "ui/controls/labels/interface_label.h"

namespace kobalt::ui {
// Use the baseline of the Settings title even when the heading has different descenders.
class PageHeading final : public InterfaceLabel
{
public:
    using InterfaceLabel::InterfaceLabel;

protected:
    void paintEvent(QPaintEvent *event) override;
};
} // namespace kobalt::ui
