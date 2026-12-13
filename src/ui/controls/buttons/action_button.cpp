#include "action_button.h"
#include "ui/style/private_text.h"
#include "support/strings.h"
#include "assets/font_catalog.h"
#include "ui/style/fonts.h"
#include "ui/style/look.h"
#include "ui/style/qt_font.h"
#include <QtMath>

namespace kobalt::ui {
ActionButton::ActionButton(QWidget *parent) : Button(parent), WidgetTraits(this) { }

ActionButton::ActionButton(const QString &text, QWidget *parent)
    : Button(text, parent), WidgetTraits(this)
{
}
} // namespace kobalt::ui
