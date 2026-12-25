#include "shade_swatch.h"
#include "ui/style/metrics.h"
#include "ui/style/theme.h"
#include <QPainter>
#include <QVector>

namespace kobalt::reader {
namespace control = ui::metrics::control;
using render::RuledLines;

ShadeSwatch::ShadeSwatch(RuledLines::Shade shade, const QString &name, QWidget *parent)
    : QAbstractButton(parent), shade(shade)
{
    setCheckable(true);
    setAutoExclusive(true);
    setFocusPolicy(Qt::NoFocus);
    setAccessibleName(name);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

QSize ShadeSwatch::sizeHint() const
{
    return { ui::px(76),
             int(control::segmentHeight) + 2 * int(control::segmentVerticalPadding)
                     + 2 * int(control::border) };
}

void ShadeSwatch::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto colors = ui::themeColors(this);
    const auto paper = colors.paper, ink = isEnabled() ? colors.ink : colors.disabledInk;
    // Neighbors share one line.
    const int border = control::border;
    painter.fillRect(rect(), ink);
    QRect area = rect().adjusted(shade == RuledLines::Shade::Lightest ? border : 0, border, -border,
                                 -border);
    // Like other segments, a disabled strip shows no choice.
    if (isEnabled() && (isChecked() || isDown())) {
        // A ring of paper keeps the frame visible around the dark grays.
        const int gap = ui::px(4), frame = ui::px(4);
        painter.fillRect(area, paper);
        painter.fillRect(area.adjusted(gap, gap, -gap, -gap), ink);
        area.adjust(gap + frame, gap + frame, -gap - frame, -gap - frame);
    }
    RuledLines lines;
    lines.style = RuledLines::Style::Solid;
    lines.shade = shade;
    // Dark mode inverts the page, and the lines with it.
    int gray = ui::darkTheme(this) ? 255 - qGray(lines.ink()) : qGray(lines.ink());
    if (!isEnabled())
        gray += (qGray(paper.rgb()) - gray) * 2 / 3;
    painter.fillRect(area, QColor(gray, gray, gray));
    if (!isEnabled() || !isChecked())
        return;
    // Black or white, whichever stands out more on this gray.
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(gray < 128 ? Qt::white : Qt::black, ui::px(4), Qt::SolidLine, Qt::SquareCap,
                        Qt::MiterJoin));
    const auto center = QRectF(area).center();
    painter.drawPolyline(QVector<QPointF>{ center + QPointF(-ui::px(11), ui::px(1)),
                                           center + QPointF(-ui::px(3), ui::px(9)),
                                           center + QPointF(ui::px(12), -ui::px(9)) });
}
} // namespace kobalt::reader
