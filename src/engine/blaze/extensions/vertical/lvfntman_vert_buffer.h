#ifndef LVFNTMAN_VERT_BUFFER_H_INCLUDED
#define LVFNTMAN_VERT_BUFFER_H_INCLUDED

#include <algorithm>
#include <cstddef>
#include <vector>

// Composite the run in screen coordinates. The font height locates the
// rotation axis. Neither it nor the word advance bounds the glyph ink.
class VerticalRotationBuffer
{
    std::vector<unsigned char> pixels;

public:
    int left = 0, top = 0, width = 0, height = 0;

    const unsigned char *data() const { return pixels.data(); }

    void include(int x, int y, int right, int bottom)
    {
        if (x >= right || y >= bottom)
            return;
        if (!pixels.empty()) {
            x = std::min(x, left);
            y = std::min(y, top);
            right = std::max(right, left + width);
            bottom = std::max(bottom, top + height);
            if (x == left && y == top && right == left + width && bottom == top + height)
                return;
        }
        const int stride = right - x;
        std::vector<unsigned char> expanded(std::size_t(stride) * (bottom - y));
        for (int row = 0; row < height; ++row)
            std::copy_n(pixels.data() + std::size_t(row) * width, width,
                        expanded.data() + std::size_t(top - y + row) * stride + (left - x));
        pixels.swap(expanded);
        left = x;
        top = y;
        width = stride;
        height = bottom - y;
    }

    void add(const unsigned char *bitmap, int pitch, int w, int h, int x, int y,
             int clipLeft, int clipTop, int clipRight, int clipBottom)
    {
        const int x1 = std::max(x, clipLeft), x2 = std::min(x + h, clipRight);
        const int y1 = std::max(y, clipTop), y2 = std::min(y + w, clipBottom);
        if (x1 >= x2 || y1 >= y2)
            return;
        include(x1, y1, x2, y2);
        for (int row = y1; row < y2; ++row) {
            auto *dst = pixels.data() + std::size_t(row - top) * width;
            for (int col = x1; col < x2; ++col) {
                unsigned char alpha = bitmap[std::size_t(h - 1 - (col - x)) * pitch + (row - y)];
                dst[col - left] = std::max(dst[col - left], alpha);
            }
        }
    }
};

#endif // LVFNTMAN_VERT_BUFFER_H_INCLUDED
