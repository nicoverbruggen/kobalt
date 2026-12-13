#include "whole_line_label.h"
#include "ui/style/rich_text.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/font_data.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "model/header_footer_content.h"
#include "support/strings.h"
#include <QtMath>
#include <limits>
#include "ui/controls/text.h"

namespace kobalt::ui {
void WholeLineLabel::paintEvent(QPaintEvent *)
{
    paintWholeLines(this);
}
} // namespace kobalt::ui
