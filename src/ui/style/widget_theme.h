#pragma once
#include <QVariant>
#include <QWidget>

namespace kobalt::ui {
// Qt style sheets match the dark property by name. Nickel constructs the
// keyboard frame itself, so it cannot inherit a Kobalt widget base. Keep both
// roles on their widgets so Qt also delivers the usual change notifications.
class WidgetTheme final
{
public:
    enum class Mode { Inherit, Light, Dark };

    // Refresh and control construction need the local value. For the effective
    // theme of a child, use darkTheme() instead.
    static Mode local(const QWidget *widget)
    {
        const auto value = widget->property(darkProperty);
        if (!value.isValid())
            return Mode::Inherit;
        return value.toBool() ? Mode::Dark : Mode::Light;
    }

    static bool locallyDark(const QWidget *widget) { return local(widget) == Mode::Dark; }

    static void set(QWidget *widget, Mode mode)
    {
        widget->setProperty(darkProperty,
                            mode == Mode::Inherit ? QVariant() : QVariant(mode == Mode::Dark));
    }

    static void setDark(QWidget *widget, bool dark)
    {
        set(widget, dark ? Mode::Dark : Mode::Light);
    }

    static bool usesNativeColors(const QWidget *widget)
    {
        return widget->property(nativeColorsProperty).toBool();
    }

    static void useNativeColors(QWidget *widget)
    {
        widget->setProperty(nativeColorsProperty, true);
    }

private:
    static constexpr auto darkProperty = "reader_dark";
    static constexpr auto nativeColorsProperty = "reader_native_colors";
};
} // namespace kobalt::ui
