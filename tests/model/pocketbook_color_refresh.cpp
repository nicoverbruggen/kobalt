#include "platforms/pocketbook/qpa/color_refresh.h"
#include <QColor>

int main()
{
    // Five RGB pixels use 15 bytes. Padding must not count as a colored pixel.
    QImage panel(5, 3, QImage::Format_RGB888);
    panel.fill(Qt::white);
    panel.scanLine(0)[15] = 123;
    const QRect corner(4, 2, 1, 1);
    auto repaint = [&](const QRect &area, QColor ink) {
        return pocketbook::paintForRefresh(panel, area, false,
                                           [&] { panel.setPixelColor(area.topLeft(), ink); });
    };
    if (repaint(panel.rect(), QColor(128, 128, 128)))
        qFatal("Grayscale repaint selected HQ");
    if (!repaint(corner, Qt::red))
        qFatal("Drawing a single colored pixel must select HQ");
    if (repaint(QRect(0, 0, 4, 3), Qt::black))
        qFatal("Color outside the submitted rectangle affected typing");
    if (!repaint(corner, Qt::white) || repaint(corner, Qt::black))
        qFatal("Clearing color needs HQ only on the first update");
    if (!pocketbook::paintForRefresh(panel, panel.rect(), true, [] {}))
        qFatal("An unknown previous screen needs a color cleanup");
    QImage mono(5, 3, QImage::Format_Grayscale8);
    bool painted = false;
    if (pocketbook::paintForRefresh(mono, mono.rect(), true, [&] { painted = true; }) || !painted)
        qFatal("Monochrome framebuffer must paint without HQ");
}
