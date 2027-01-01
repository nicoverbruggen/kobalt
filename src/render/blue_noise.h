#pragma once
#include <atomic>
#include <cstdint>
#if defined(__ARMEL__) && defined(__ARM_NEON)
#  include <arm_neon.h>
#endif

namespace kobalt {
enum class ImageDithering { Off, Monochrome, Color };

// Set once by the Kobo host before starting any rendering workers.
inline std::atomic<ImageDithering> imageDithering{ ImageDithering::Off };

// A periodic void-and-cluster mask (sigma 1.5, radius 7, initial density 10%,
// mt19937 seed 21981). Store the rounding bias instead of the full rank:
// 16 - floor(17 * (rank + 0.5) / 16384). Never generate noise on the reader.
inline constexpr std::uint8_t blueNoiseBias[128 * 128] = {
#include "blue_noise.inc"
};

// Apply after scaling and compositing. One threshold for all three channels
// keeps greys neutral. Absolute output coordinates keep partial redraws stable.
inline std::uint32_t blueNoisePixel(std::uint32_t pixel, int x, int y, bool color)
{
    const unsigned bias = blueNoiseBias[(y & 127) * 128 + (x & 127)];
    const auto shade = [bias](unsigned value) { return ((value + bias) / 17) * 17; };
    const unsigned r = (pixel >> 16) & 255, g = (pixel >> 8) & 255, b = pixel & 255;
    const unsigned alpha = pixel & 0xff000000U;
    if (!color)
        return alpha | (shade((r * 11 + g * 16 + b * 5) >> 5) * 0x010101U);
    return alpha | (shade(r) << 16) | (shade(g) << 8) | shade(b);
}

// Pixels in this span have already been composited. The caller excludes
// fully transparent source pixels so the background keeps its original shade.
inline void blueNoiseRow(std::uint32_t *pixels, int count, int x, int y, bool color)
{
    int i = 0;
#if defined(__ARMEL__) && defined(__ARM_NEON)
    // Align the threshold reads to groups of eight within the repeating tile.
    for (; i < count && ((x + i) & 7); ++i)
        pixels[i] = blueNoisePixel(pixels[i], x + i, y, color);
    const auto *biasRow = blueNoiseBias + (y & 127) * 128;
    for (; i <= count - 8; i += 8) {
        const auto bias = vld1_u8(biasRow + ((x + i) & 127));
        const auto shade = [bias](uint8x8_t value) {
            // For n in [0,271], (241*n) >> 12 is exactly floor(n/17).
            const auto product = vmulq_n_u16(vaddl_u8(value, bias), 241);
            return vmul_u8(vmovn_u16(vshrq_n_u16(product, 12)), vdup_n_u8(17));
        };
        auto *bytes = reinterpret_cast<std::uint8_t *>(pixels + i);
        auto channels = vld4_u8(bytes);
        if (color) {
            for (int c = 0; c < 3; ++c)
                channels.val[c] = shade(channels.val[c]);
        } else {
            auto sum = vmull_u8(channels.val[2], vdup_n_u8(11));
            sum = vmlal_u8(sum, channels.val[1], vdup_n_u8(16));
            sum = vmlal_u8(sum, channels.val[0], vdup_n_u8(5));
            const auto gray = shade(vshrn_n_u16(sum, 5));
            channels.val[0] = channels.val[1] = channels.val[2] = gray;
        }
        vst4_u8(bytes, channels);
    }
#endif
    for (; i < count; ++i)
        pixels[i] = blueNoisePixel(pixels[i], x + i, y, color);
}
} // namespace kobalt
