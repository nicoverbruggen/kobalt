#pragma once
#include <QBoxLayout>
#include <QEvent>

#include "button.h"

namespace kobalt::ui {
class ElidingButton : public Button
{
public:
    using Button::Button;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;
};
} // namespace kobalt::ui
