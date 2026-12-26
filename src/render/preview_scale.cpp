#include "preview_paint.h"
#include <QImage>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#  include <arm_neon.h>
#endif

namespace kobalt::render {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
namespace {
// When the page shrinks by at most 2:1, an output pixel covers parts of
// two or three pixels on each axis. Weight them by the covered length.
// Work in units of 1/destination so the last pixel ends at the page edge.
struct Span
{
    int start;
    int first, middle, last;
};

Span span(int index, int source, int destination)
{
    const qint64 left = qint64(index) * source;
    const int offset = left % destination;
    const auto weight = [source](int length) {
        return int((qint64(length) * 256 + source / 2) / source);
    };
    // All three weights must fit in bytes and add up to 256.
    const int first = qBound(1, weight(destination - offset), 255);
    const int last = weight(qMax(0, source - destination + offset - destination));
    return { int(left / destination), first, 256 - first - last, last };
}

uint8x16_t blend(uint8x16_t a, uint8x16_t b, uint8x16_t c, uint8x16_t first, uint8x16_t middle,
                 uint8x16_t last)
{
    auto low = vmull_u8(vget_low_u8(a), vget_low_u8(first));
    auto high = vmull_u8(vget_high_u8(a), vget_high_u8(first));
    low = vmlal_u8(low, vget_low_u8(b), vget_low_u8(middle));
    high = vmlal_u8(high, vget_high_u8(b), vget_high_u8(middle));
    low = vmlal_u8(low, vget_low_u8(c), vget_low_u8(last));
    high = vmlal_u8(high, vget_high_u8(c), vget_high_u8(last));
    return vcombine_u8(vrshrn_n_u16(low, 8), vrshrn_n_u16(high, 8));
}

void reduceRows(const QImage &page, Span rows, uchar *line)
{
    const auto *a = page.constScanLine(rows.start);
    const auto *b = page.constScanLine(rows.start + 1);
    const auto *c = rows.last ? page.constScanLine(rows.start + 2) : b;
    const auto first = vdupq_n_u8(rows.first);
    const auto middle = vdupq_n_u8(rows.middle);
    const auto last = vdupq_n_u8(rows.last);
    const int bytes = page.width() * 4;
    int i = 0;
    for (; i <= bytes - 16; i += 16) {
        vst1q_u8(line + i,
                 blend(vld1q_u8(a + i), vld1q_u8(b + i), vld1q_u8(c + i), first, middle, last));
    }
    for (; i < bytes; ++i)
        line[i] = (a[i] * rows.first + b[i] * rows.middle + c[i] * rows.last + 128) >> 8;
}

// Each group produces four pixels. Repeat each weight across all four channels.
struct Columns
{
    int start[4];
    quint32 first[4], middle[4], last[4];
};

QImage reducePage(const QImage &page, QSize size)
{
    QImage result(size, page.format());
    if (result.isNull())
        return {};
    QVector<Columns> columns(size.width() / 4);
    for (int x = 0; x < columns.size() * 4; ++x) {
        const auto weights = span(x, page.width(), size.width());
        auto &group = columns[x / 4];
        group.start[x % 4] = weights.start;
        group.first[x % 4] = weights.first * 0x01010101u;
        group.middle[x % 4] = weights.middle * 0x01010101u;
        group.last[x % 4] = weights.last * 0x01010101u;
    }

    // The last vector can start at the penultimate pixel. Pad the temporary
    // line so a four-pixel load never reads past it, even on the last row.
    QVector<quint32> storage(page.width() + 2, 0);
    auto *line = storage.data();
    const auto &groups = columns;
    for (int y = 0; y < size.height(); ++y) {
        reduceRows(page, span(y, page.height(), size.height()), reinterpret_cast<uchar *>(line));
        auto *out = result.scanLine(y);
        int x = 0;
        for (const auto &group : groups) {
            // Transpose the four source windows so each vector contains
            // the same contributor for four neighboring output pixels.
            const auto left =
                    vtrnq_u32(vld1q_u32(line + group.start[0]), vld1q_u32(line + group.start[1]));
            const auto right =
                    vtrnq_u32(vld1q_u32(line + group.start[2]), vld1q_u32(line + group.start[3]));
            const auto a = vcombine_u32(vget_low_u32(left.val[0]), vget_low_u32(right.val[0]));
            const auto b = vcombine_u32(vget_low_u32(left.val[1]), vget_low_u32(right.val[1]));
            const auto c = vcombine_u32(vget_high_u32(left.val[0]), vget_high_u32(right.val[0]));
            const auto weights = [](const quint32 *v) {
                return vreinterpretq_u8_u32(vld1q_u32(v));
            };
            vst1q_u8(out + 4 * x,
                     blend(vreinterpretq_u8_u32(a), vreinterpretq_u8_u32(b),
                           vreinterpretq_u8_u32(c), weights(group.first), weights(group.middle),
                           weights(group.last)));
            x += 4;
        }
        for (; x < size.width(); ++x) {
            const auto s = span(x, page.width(), size.width());
            const auto *p = reinterpret_cast<const uchar *>(line + s.start);
            for (int i = 0; i < 4; ++i)
                out[4 * x + i] =
                        (p[i] * s.first + p[i + 4] * s.middle + p[i + 8] * s.last + 128) >> 8;
        }
    }
    return result;
}
} // namespace
#endif

QImage scalePagePreview(const QImage &page, QSize bounds)
{
    if (page.isNull() || bounds.isEmpty())
        return {};
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const auto size = page.size().scaled(bounds, Qt::KeepAspectRatio);
    const auto fits = [](int source, int target) {
        return target < source && source - target <= target;
    };
    if ((page.format() == QImage::Format_RGB32 || page.format() == QImage::Format_RGBX8888)
        && fits(page.width(), size.width()) && fits(page.height(), size.height()))
        return reducePage(page, size);
#endif
    return page.scaled(bounds, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}
} // namespace kobalt::render
