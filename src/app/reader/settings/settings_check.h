#pragma once
#include <QCheckBox>

namespace kobalt::reader {
// Settings can be applied before a section has ever been visited.
struct SettingsCheck
{
    bool checked() const { return widget ? widget->isChecked() : initial; }

    void set(bool value)
    {
        initial = value;
        if (widget)
            widget->setChecked(value);
    }

    void bind(QCheckBox *control)
    {
        widget = control;
        set(initial);
    }

    // Keeps the shown value when the checkbox goes away.
    void unbind()
    {
        initial = checked();
        widget = nullptr;
    }

    QCheckBox *widget = nullptr;
    bool initial = false;
};
} // namespace kobalt::reader
