#pragma once
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/font_preview.h"
#include <QLabel>

class QPainter;

namespace kobalt::ui {
// Search excerpts end between complete lines, even when their context wraps.
class WholeLineLabel : public QLabel
{
public:
    using QLabel::QLabel;

protected:
    void paintEvent(QPaintEvent *) override;
};
} // namespace kobalt::ui
