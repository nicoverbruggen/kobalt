#pragma once
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include <QBoxLayout>
#include <QEvent>

#include "button.h"

namespace kobalt::ui {
class DropdownButton : public Button
{
public:
    explicit DropdownButton(QWidget *parent);

    // A forward button opens another page instead of a list, so it shows a
    // right chevron or the supplied action icon in place of the arrow.
    void setForward(bool value, ControlIcon icon = ControlIcon::Next)
    {
        if (forward == value && forwardIcon == icon)
            return;
        forward = value;
        forwardIcon = icon;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override;

    virtual QFont labelFont() const { return font(); }

    virtual bool opticalLabel() const { return false; }

    virtual SampleAppearance sampleAppearance() const { return {}; }

private:
    bool forward = false;
    ControlIcon forwardIcon = ControlIcon::Next;
};
} // namespace kobalt::ui
