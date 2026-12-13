#include "plain_label.h"
#include "ui/style/rich_text.h"
#include "ui/style/qt_font.h"
#include "ui/style/fonts.h"
#include "ui/style/font_data.h"
#include "ui/style/look.h"
#include "ui/style/theme.h"
#include "model/header_footer_content.h"
#include "support/strings.h"
#include <QPainter>
#include <QtMath>
#include <limits>
#include "ui/controls/text.h"

namespace kobalt::ui {
void PlainLabel::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    paintLabelText(painter, this);
}
} // namespace kobalt::ui
