#pragma once
#include "ui/style/theme.h"
#include "ui/style/font_preview.h"
#include "ui/style/private_text.h"

namespace kobalt::ui {
// The Settings check box: an outlined square, filled with a tick when checked.
void paintCheckBox(QPainter &painter, const QRect &box, bool checked, const QColor &ink,
                   const QColor &paper);
} // namespace kobalt::ui
