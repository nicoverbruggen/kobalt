#include "tab_button.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QtMath>

namespace kobalt::ui {
TabButton::TabButton(const QString &label, ControlIcon glyph, QWidget *parent)
    : Button(label, parent), label(label), glyph(glyph)
{
}
} // namespace kobalt::ui
