#pragma once
#include "ui/controls/icons.h"
#include "ui/controls/text.h"
#include "ui/controls/widget_traits.h"
#include "ui/style/theme.h"
#include "ui/style/metrics.h"
#include <QBoxLayout>
#include <QEvent>

#include "ui/controls/buttons/dropdown_button.h"

namespace kobalt::ui {
class FontButton : public DropdownButton
{
public:
    explicit FontButton(QWidget *parent);
    void setFace(const QString &face);
    QString resolvedFace() const;

    void setAppearance(const SampleAppearance &value)
    {
        if (appearance == value)
            return;
        appearance = value;
        update();
    }

protected:
    QFont labelFont() const override { return sample; }

    bool opticalLabel() const override { return true; }

    SampleAppearance sampleAppearance() const override { return appearance; }

private:
    QFont sample;
    SampleAppearance appearance;
};
} // namespace kobalt::ui
