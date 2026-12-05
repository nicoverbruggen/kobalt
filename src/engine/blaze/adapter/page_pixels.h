#pragma once
#include "render/page_refresh_regions.h"
#include <QImage>
#include <QVector>
#if defined(__arm__) && defined(__ARM_NEON)
#  include <arm_neon.h>
#endif

namespace kobalt {
namespace pagePixels {
// Converts every pixel and returns the bits in which any pixel differs
// between its blue and green or its green and red: zero for a gray page.
// There is one loop for each pair of flags. With both flags known when the
// loop is compiled, no pixel pays for a choice between them.
template <bool Dark, bool RgbaBytes>
inline quint32 convert(QImage &image)
{
    const int width = image.width(), height = image.height();
    auto *bits = image.bits();
    const auto stride = image.bytesPerLine();
    quint32 colorBits = 0;
    // Keep the compiler-generated loop on ARM64.
#if defined(__arm__) && defined(__ARM_NEON)
    uint32x4_t vectorColorBits = vdupq_n_u32(0);
    const uint32x4_t opaque = vdupq_n_u32(0xff000000U);
    const uint32x4_t inversion = vdupq_n_u32(0x00ffffffU);
    const uint32x4_t greenMask = vdupq_n_u32(0x0000ff00U), byteMask = vdupq_n_u32(0x000000ffU);
#endif
    for (int y = 0; y < height; ++y) {
        auto *pixels = reinterpret_cast<QRgb *>(bits + y * stride);
        int x = 0;
#if defined(__arm__) && defined(__ARM_NEON)
        for (; x + 4 <= width; x += 4) {
            const uint32x4_t pixel = vld1q_u32(pixels + x);
            vectorColorBits = vorrq_u32(vectorColorBits, veorq_u32(pixel, vshrq_n_u32(pixel, 8)));
            uint32x4_t shown = pixel;
            if (Dark)
                shown = veorq_u32(shown, inversion);
            if (RgbaBytes)
                shown = vorrq_u32(vorrq_u32(vandq_u32(shown, greenMask),
                                            vandq_u32(vshrq_n_u32(shown, 16), byteMask)),
                                  vshlq_n_u32(vandq_u32(shown, byteMask), 16));
            vst1q_u32(pixels + x, vorrq_u32(shown, opaque));
        }
#endif
        for (; x < width; ++x) {
            const quint32 pixel = pixels[x];
            colorBits |= pixel ^ (pixel >> 8);
            quint32 shown = pixel;
            if (Dark)
                shown ^= 0x00ffffffU;
            if (RgbaBytes)
                shown = (shown & 0x0000ff00U) | ((shown >> 16) & 0xffU) | ((shown & 0xffU) << 16);
            pixels[x] = shown | 0xff000000U;
        }
    }
#if defined(__arm__) && defined(__ARM_NEON)
    colorBits |= vgetq_lane_u32(vectorColorBits, 0) | vgetq_lane_u32(vectorColorBits, 1)
            | vgetq_lane_u32(vectorColorBits, 2) | vgetq_lane_u32(vectorColorBits, 3);
#endif
    // Blue against green is in the low byte, green against red in the next.
    return (colorBits | (colorBits >> 8)) & 0xffU;
}
} // namespace pagePixels

// CREngine supplies 0x00RRGGBB pixels. Convert them to opaque Qt pixels and
// record every coloured tile, including faint antialiased edges. With
// `rgbaBytes`, the pixels are stored in RGBX8888 byte order instead of RGB32,
// so a screen that stores RGBA bytes can copy the page without converting it.
// The image keeps its RGB32 format; the caller reinterprets it.
inline bool normalizePagePixels(QImage &image, bool dark, QVector<uchar> *colorTiles,
                                int tileColumns, bool rgbaBytes = false)
{
    const int width = image.width(), height = image.height();
    const quint32 colorBits = dark ? (rgbaBytes ? pagePixels::convert<true, true>(image)
                                                : pagePixels::convert<true, false>(image))
                                   : (rgbaBytes ? pagePixels::convert<false, true>(image)
                                                : pagePixels::convert<false, false>(image));
    // Grayscale pages need no colour regions. Keep their pixel conversion
    // free of tile writes and per-pixel colour thresholds. The checks below
    // treat red and blue alike, so they also hold for RGBA bytes.
    if (!(colorBits & 0xffU))
        return false;
    bool hasColor = false;
    auto *tiles = colorTiles ? colorTiles->data() : nullptr;
    for (int y = 0; y < height; ++y) {
        const auto *pixels = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int first = 0; first < width; first += 32) {
            auto *tile = tiles ? &tiles[(y / 32) * tileColumns + first / 32] : nullptr;
            // Faint colour marks a tile. Keep looking in marked tiles until
            // a pixel passes the stronger threshold for the page itself.
            if (hasColor && tile && *tile)
                continue;
            const int end = qMin(width, first + 32);
            for (int x = first; x < end; ++x) {
                const QRgb pixel = pixels[x];
                if (qRed(pixel) == qGreen(pixel) && qGreen(pixel) == qBlue(pixel))
                    continue;
                if (tile)
                    *tile = 1;
                if (hasColor || hasVisibleColor(pixel)) {
                    hasColor = true;
                    if (!tile)
                        return true;
                    break;
                }
            }
        }
    }
    return hasColor;
}
} // namespace kobalt
