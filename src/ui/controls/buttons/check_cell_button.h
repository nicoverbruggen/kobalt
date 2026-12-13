#pragma once
#include "ui/controls/icons.h"
#include <QBoxLayout>
#include <QEvent>

#include "cell_button.h"

namespace kobalt::ui {
// A header icon with a separate checkbox at the lower right.
class CheckCellButton final : public CellButton
{
public:
    CheckCellButton(ControlIcon icon, QWidget *parent);

protected:
    void paintEvent(QPaintEvent *) override;
};
} // namespace kobalt::ui
