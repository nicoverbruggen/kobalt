#include "reader_font_scale.h"
#include "reader_links.h"
#include "stop_point.h"
#include <lvtinydom.h>
#include <QHash>
#include <QtGlobal>
#include <cmath>
#include <vector>

namespace kobalt {
namespace {
// Below this much body text, a chapter title page or a short preface would
// decide the size of the whole book.
constexpr qint64 minimumCharacters = 1000;
// The body size must cover most body text. A book that mixes sizes evenly
// has no body size to scale to.
constexpr double minimumShare = .5;
// From half to twice the default font.
constexpr int minimumSize = 128, maximumSize = 512;

// The font size of a computed style in 256ths of the default font. With
// relative font sizes, Blaze has turned every size into urem, except sizes
// that come from line heights.
int rootUnits(const css_length_t &size, int rootPixels)
{
    switch (size.type) {
    case css_val_rem:
    case css_val_urem:
        return size.value;
    case css_val_px:
        // 16 px is 1 urem.
        return size.value / 16;
    case css_val_screen_px:
        return rootPixels > 0 ? int(std::lround(size.value * 256.0 / rootPixels)) : 0;
    default:
        return 0;
    }
}

qint64 letters(ldomNode *text)
{
    const auto value = text->getText();
    qint64 count = 0;
    for (int i = 0; i < value.length(); ++i) {
        const auto c = value[i];
        if (c > ' ' && c != 0xA0)
            ++count;
    }
    return count;
}

int bodyFontSize(ldomDocument *document, bool skipMajority)
{
    if (!document || !document->getRootNode())
        return 0;
    // Ordinary paragraphs, and text-only body blocks for books that use
    // div elements as paragraphs.
    const auto paragraph = document->getAttrNameIndex("data-kobalt-paragraph");
    const auto prose = document->getAttrNameIndex("data-kobalt-prose");
    const int rootPixels =
            document->getDefaultFont().isNull() ? 0 : document->getDefaultFont()->getSize();
    QHash<int, qint64> sizes;
    qint64 total = 0;
    int skippedSize = 0;

    struct Frame
    {
        ldomNode *node;
        bool inBody;
    };

    std::vector<Frame> stack{ { document->getRootNode(), false } };
    while (!stack.empty()) {
        stopPoint();
        const auto frame = stack.back();
        stack.pop_back();
        auto *node = frame.node;
        if (node->isText()) {
            if (!frame.inBody)
                continue;
            auto *parent = node->getParentNode();
            const auto style = parent ? parent->getStyle() : css_style_ref_t();
            if (style.isNull() || style->display == css_d_none)
                continue;
            const auto size = rootUnits(style->font_size, rootPixels);
            if (size <= 0)
                continue;
            auto &atSize = sizes[size];
            // Keep a lower bound for just one size. Resume counting when
            // the others get close, so a short heading rarely forces a recount.
            if (skipMajority && (!skippedSize || skippedSize == size)
                && atSize * 2 > total + minimumCharacters) {
                skippedSize = size;
                continue;
            }
            const auto count = letters(node);
            atSize += count;
            total += count;
            continue;
        }
        const auto style = node->getStyle();
        // Notes are not body text. With page notes, Kobalt also gives them
        // a size of their own, which would make the result depend on that
        // setting.
        if ((!style.isNull() && style->display == css_d_none) || noteContent(node))
            continue;
        const bool inBody = frame.inBody || node->getAttributeValue(paragraph) == U"1"
                || node->getAttributeValue(prose) == U"1";
        for (int i = node->getChildCount() - 1; i >= 0; --i)
            stack.push_back({ node->getChildNode(i), inBody });
    }
    // A strict majority cannot lose when we add the skipped characters.
    // Otherwise count everything, including for the smaller-size tie break.
    if (skippedSize && sizes.value(skippedSize) * 2 <= total)
        return bodyFontSize(document, false);
    if (total < minimumCharacters)
        return 0;
    int body = 0;
    qint64 bodyCount = 0;
    for (auto it = sizes.cbegin(); it != sizes.cend(); ++it) {
        if (it.value() > bodyCount || (it.value() == bodyCount && it.key() < body)) {
            body = it.key();
            bodyCount = it.value();
        }
    }
    if (bodyCount < total * minimumShare || body < minimumSize || body > maximumSize)
        return 0;
    return body;
}

} // namespace

int bodyFontSize(ldomDocument *document)
{
    return bodyFontSize(document, true);
}

int rootFontPixels(int pixels, int bodyFontSize)
{
    if (bodyFontSize <= 0)
        return pixels;
    // Blaze draws urem text at (root * size) >> 8 pixels, rounded down. Pick
    // the smallest root that reaches the reading size, or the nearest size
    // when no root reaches it exactly.
    const auto drawn = [bodyFontSize](int root) { return (root * bodyFontSize) >> 8; };
    int best = qMax(1, pixels * 256 / bodyFontSize);
    for (int root = best + 1; root <= best + 2; ++root) {
        if (drawn(best) == pixels)
            break;
        if (qAbs(drawn(root) - pixels) < qAbs(drawn(best) - pixels))
            best = root;
    }
    return best;
}
} // namespace kobalt
