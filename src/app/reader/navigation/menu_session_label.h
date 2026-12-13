#pragma once
#include "ui/controls/labels/interface_label.h"

namespace kobalt::reader {
class MenuSessionLabel final : public ui::InterfaceLabel
{
public:
    using ui::InterfaceLabel::InterfaceLabel;
    void setCountingPages(bool counting, bool useScreens);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    bool countingPages = false;
};
} // namespace kobalt::reader
