#pragma once
#include "ui/controls/icons.h"
#include <QBoxLayout>
#include <QEvent>

#include "button.h"

namespace kobalt::ui {
// The rail and the section list share a button. Changing its displayed text
// must not discard the original capitalization or the icon used for tinting.
class TabButton final : public Button
{
public:
    TabButton(const QString &label, ControlIcon glyph, QWidget *parent);

    const QString label;
    const ControlIcon glyph;
};
} // namespace kobalt::ui
