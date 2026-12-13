#pragma once
#include "ui/style/metrics.h"
#include "ui/style/private_text.h"
#include "ui/style/font_preview.h"
#include <QFont>
#include <QLabel>

class QPainter;

namespace kobalt::ui {
// Interface labels use the same private font metrics and painting as the reader controls.
class InterfaceLabel : public QLabel
{
public:
    using QLabel::QLabel;
    void setBalancedWrapping(bool enabled);
    // Centers the ink of a single line vertically instead of its line box.
    void setOpticalCentering(bool enabled);
    // Draws in the theme's secondary ink. A style sheet colour does not
    // reach the private text painting reliably: the widget palette it reads
    // is sometimes the theme's ink, after a theme change reaches the label.
    void setSecondaryInk(bool enabled);
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;

private:
    bool usesBalancedWrapping() const;
    QString layoutText(int width) const;
    bool balancedWrapping = false;
    bool opticalCentering = false;
    bool secondaryInk = false;
    mutable int balancedWidth = -1;
    mutable QString balancedSource, balancedText;
    mutable QFont balancedFont;
};
} // namespace kobalt::ui
