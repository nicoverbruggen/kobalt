#pragma once
#include "ui/style/private_text.h"

namespace kobalt::ui {
class PrivateTextLabel : public QLabel
{
public:
    using QLabel::QLabel;

    void setMaximumLines(int value)
    {
        maximumLines = value;
        update();
    }

    void setHighlight(const QString &style, QColor color, int spacing)
    {
        highlightStyle = style;
        highlightColor = color;
        lineSpacing = spacing;
        update();
    }

    int textWidth(const QString &value) const;
    QString elidedText(const QString &value, int width) const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    int maximumLines = 0;
    QString highlightStyle;
    QColor highlightColor;
    int lineSpacing = 0;
};
} // namespace kobalt::ui
