#pragma once
#include "ui/controls/icons.h"
#include <QBoxLayout>
#include <QEvent>

#include "button.h"

namespace kobalt::ui {
class StepButton : public Button
{
public:
    StepButton(ControlIcon icon, QWidget *parent);

protected:
    bool hitButton(const QPoint &point) const override;
    void paintEvent(QPaintEvent *) override;

private:
    QIcon normal, pressed;
};
} // namespace kobalt::ui
