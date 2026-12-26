#pragma once
#include "ui/controls/icons.h"
#include <QBoxLayout>
#include <QEvent>

#include "button.h"

namespace kobalt::ui {
class StepButton : public Button
{
public:
    enum Frame { Standalone, Joined };

    StepButton(ControlIcon icon, QWidget *parent, Frame frame = Standalone);

protected:
    bool hitButton(const QPoint &point) const override;
    void paintEvent(QPaintEvent *) override;

private:
    const Frame frame;
    QIcon normal, pressed;
};
} // namespace kobalt::ui
