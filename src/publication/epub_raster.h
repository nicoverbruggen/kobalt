#pragma once
#include <cstddef>
#include <cstdint>

// The shelf and Blaze use the same decoder, without a Qt dependency in Blaze.
namespace kobalt::raster {
constexpr size_t pixelLimit = 16 * 1024 * 1024;
constexpr size_t headerLimit = 1024 * 1024;
constexpr size_t fileLimit = 32 * 1024 * 1024;

enum class Format { Other, Avif, Jxl };
enum class Status { More, Ready, Invalid };

struct Size
{
    uint32_t width = 0;
    uint32_t height = 0;
};

Format format(const uint8_t *bytes, size_t count);
Status probe(const uint8_t *bytes, size_t count, Size &size);
// Write one frame of straight RGBA. The caller allocates four bytes per
// pixel. Check the dimensions again in case the source changed after layout.
bool decode(const uint8_t *bytes, size_t count, Size expected, uint8_t *rgba,
            void (*checkpoint)() = nullptr);
} // namespace kobalt::raster
