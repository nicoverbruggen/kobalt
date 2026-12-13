#include "support/reading_density.h"
#include "ui/controls/panel.h"
#include "ui/style/theme.h"
#include <QApplication>
#include <QVariant>
#include <QtMath>
#include "check.h"

void checkPanel()
{
    kobalt::ui::Panel paper;
    paper.resize(200, 160);
    for (const auto color : { Qt::white, Qt::black }) {
        QPalette palette = paper.palette();
        palette.setColor(QPalette::Window, color);
        paper.setPalette(palette);
        QImage pixels(paper.size(), QImage::Format_RGB32);
        pixels.fill(Qt::red);
        // Opaque panels must fill their own pixels even when Qt does not
        // prepare a background. Include a partial repaint over old content.
        const QRect damage(20, 30, 100, 90);
        paper.render(&pixels, damage.topLeft(), QRegion(damage), QWidget::DrawChildren);
        require(QColor::fromRgb(pixels.pixel(damage.center())) == QColor(color),
                "Opaque panel left stale book pixels in its background");
        require(QColor::fromRgb(pixels.pixel(0, 0)) == QColor(Qt::red),
                "Panel painted outside its dirty region");
    }
}
