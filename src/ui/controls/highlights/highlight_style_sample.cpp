#include "ui/style/private_text.h"
#include "highlight_style_sample.h"

namespace kobalt::ui {
HighlightStyleSample::HighlightStyleSample(const QString &style, const QString &label, bool last,
                                           QWidget *parent)
    : Button(parent), style(style), last(last)

{
    setObjectName("annotationStyle_" + style);
    setAccessibleName(label);
    setCheckable(true);
    setPaintMode(ButtonPaintMode::ToolbarCell);
    setFixedHeight(height());
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    setFont(interfaceFont(px(21)));
    setTreeLook(this, looks::font(px(21)));
}

int HighlightStyleSample::height()
{
    return px(80);
}

void HighlightStyleSample::setColor(const QString &key)
{
    color = render::highlightTint(key);
    update();
}

void HighlightStyleSample::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), isDown() ? sectionColor(this) : palette().color(QPalette::Window));
    const auto ink = palette().color(QPalette::WindowText);
    // The sample is its own label; its name is the accessible name. The
    // check sits beside the sample, centered on it.
    const int sampleWidth = px(76), gap = px(10), side = px(20);
    const QRect sample((width() - sampleWidth) / 2, (QWidget::height() - px(44)) / 2, sampleWidth,
                       px(44));
    p.setFont(interfaceFont(px(30)));
    p.setPen(ink);
    drawInterfaceText(p, sample, QStringLiteral("Abc"), Qt::AlignCenter);
    render::paintHighlightMark(p, { sample }, QRegion(sample), color, style, darkTheme(this));
    if (isChecked()) {
        const QRect check(sample.right() + 1 + gap, sample.center().y() - side / 2, side, side);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(ink, px(3), Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        QPolygonF mark;
        mark << check.topLeft() + QPointF(check.width() * .18, check.height() * .5)
             << check.topLeft() + QPointF(check.width() * .42, check.height() * .75)
             << check.topLeft() + QPointF(check.width() * .82, check.height() * .22);
        p.drawPolyline(mark);
    }
    paintEdges(p, rect(), last ? Edges{} : Edges(Qt::RightEdge), dividerColor(this));
}
} // namespace kobalt::ui
