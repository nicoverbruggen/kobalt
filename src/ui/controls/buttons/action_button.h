#pragma once
#include "ui/controls/widget_traits.h"
#include <QBoxLayout>
#include <QEvent>

#include "button.h"

namespace kobalt::ui {
class ActionButton : public Button, public WidgetTraits
{
public:
    explicit ActionButton(QWidget *parent);

    ActionButton(const QString &text, QWidget *parent);
};
} // namespace kobalt::ui
