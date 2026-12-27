#pragma once
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "ui/style/widget_theme.h"

namespace kobalt::readerota {
inline void applyDialogTheme(QWidget *dialog, const QPalette &palette)
{
    // The host owns the overlay, outside the reader or library theme tree.
    const bool dark = palette.color(QPalette::Window).lightness()
            < palette.color(QPalette::WindowText).lightness();
    ui::WidgetTheme::setDark(dialog, dark);
    ui::applyReaderPalette(dialog, palette);
    ui::restyleTree(dialog);
}
} // namespace kobalt::readerota
