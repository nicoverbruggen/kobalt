#include "highlight_swatch.h"

namespace kobalt::ui {
HighlightSwatch::HighlightSwatch(QString key, QString label, QWidget *parent)
    : QAbstractButton(parent), key(std::move(key))

{
    setObjectName("annotationColor_" + this->key);
    setText(label);
    setAccessibleName(label);
    setCheckable(true);
    setFixedHeight(px(76));
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

void HighlightSwatch::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(),
               isEnabled() && isDown() ? themeColors(this).pressedPaper
                                       : palette().color(QPalette::Window));
    p.setRenderHint(QPainter::Antialiasing);
    const auto ink = palette().color(QPalette::WindowText);
    const int pen = px(2), ring = px(5);
    const int inset = ring + (pen + 1) / 2 + px(2);
    const bool names = parentWidget()->property("grayscaleNames").toBool();
    const int diameter =
            names ? px(34) : qMax(px(24), qMin(px(48), qMin(width(), height()) - 2 * inset));
    const QRect chip((width() - diameter) / 2, (height() - diameter) / 2 - (names ? px(12) : 0),
                     diameter, diameter);
    p.setPen(QPen(ink, pen));
    if (names) {
        const int gray = qGray(render::highlightTint(key).rgb());
        p.setBrush(QColor(gray, gray, gray));
        p.setFont(chromeFont(px(20)));
        p.drawText(rect(), Qt::AlignBottom | Qt::AlignHCenter, text());
    } else
        p.setBrush(render::highlightTint(key));
    p.drawEllipse(chip);
    if (isChecked()) {
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(chip.adjusted(-ring, -ring, ring, ring));
        p.setPen(QPen(Qt::black, px(3)));
        p.drawLine(chip.center() + QPoint(-px(12), 0), chip.center() + QPoint(-px(3), px(10)));
        p.drawLine(chip.center() + QPoint(-px(3), px(10)), chip.center() + QPoint(px(14), -px(13)));
    }
}
} // namespace kobalt::ui
