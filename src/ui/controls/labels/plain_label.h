#pragma once
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/font_preview.h"
#include <QLabel>

class QPainter;

namespace kobalt::ui {
// A label with Qt's text layout and font rendering, painted in its palette.
class PlainLabel : public QLabel
{
public:
    using QLabel::QLabel;

protected:
    void paintEvent(QPaintEvent *) override;
};
} // namespace kobalt::ui
