#pragma once
#include <QImage>

namespace kobalt::render {
// Convert final window pixels only. Qt's weighted sum works on premultiplied
// channels too, since the weights add up to one. Keep alpha and row padding.
inline void grayscale(QImage &image, const QRect &damage)
{
    const QRect area = image.rect().intersected(damage);
    if (area.isEmpty() || image.paintingActive() || !image.isDetached())
        return;

    bool rgba = false;
    switch (image.format()) {
    case QImage::Format_RGB32:
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
        break;
    case QImage::Format_RGBX8888:
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBA8888_Premultiplied:
        rgba = true;
        break;
    default:
        return;
    }
    auto *pixels = image.bits();
    if (!pixels)
        return;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        auto *row = pixels + y * image.bytesPerLine();
        if (rgba) {
            for (int x = area.left(); x <= area.right(); ++x) {
                auto *p = row + 4 * x;
                if (p[0] != p[1] || p[1] != p[2])
                    p[0] = p[1] = p[2] = qGray(p[0], p[1], p[2]);
            }
        } else {
            auto *line = reinterpret_cast<QRgb *>(row);
            for (int x = area.left(); x <= area.right(); ++x) {
                const auto pixel = line[x];
                if (!qIsGray(pixel)) {
                    const int gray = qGray(pixel);
                    line[x] = qRgba(gray, gray, gray, qAlpha(pixel));
                }
            }
        }
    }
}
} // namespace kobalt::render
