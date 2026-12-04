// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>

namespace blaze {
// Bytes of the file start that svgHeaderSize() reads for the root element.
constexpr size_t svgHeaderBytes = 1024;
// Bytes of the file end that svgHeaderSize() reads for the closing tag.
constexpr size_t svgTrailerBytes = 16;

namespace detail {
inline const char *svgSkipSpace(const char *p, const char *end)
{
    while (p < end && isspace((unsigned char)*p))
        ++p;
    return p;
}

inline const char *svgFind(const char *p, const char *end, const char *text)
{
    const size_t length = strlen(text);
    for (; p + length <= end; ++p)
        if (memcmp(p, text, length) == 0)
            return p + length;
    return nullptr;
}

// A plain length: a positive number, or one followed by "px". Any other unit,
// a percentage, an exponent, zero or a number ending in "." is refused: LunaSVG
// refuses a zero size and reads "10." differently.
inline bool svgPlainLength(const char *start, const char *end, double &value)
{
    start = svgSkipSpace(start, end);
    while (end > start && isspace((unsigned char)end[-1]))
        --end;
    if (end - start > 2 && end[-2] == 'p' && end[-1] == 'x')
        end -= 2;
    if (start == end || end - start > 32)
        return false;
    bool digit = false;
    for (const char *c = start; c < end; ++c) {
        if (isdigit((unsigned char)*c))
            digit = true;
        else if (*c != '.')
            return false;
    }
    if (!digit || end[-1] == '.')
        return false;
    const std::string text(start, end);
    char *parsed = nullptr;
    value = strtod(text.c_str(), &parsed);
    return parsed && *parsed == 0 && value > 0;
}
} // namespace detail

// The intrinsic size of an SVG file whose root element has plain width and
// height attributes, read without parsing the document. `head` is the start
// of the file, up to svgHeaderBytes, and `tail` its last bytes, up to
// svgTrailerBytes. Returns false, and the caller parses the file, when the
// root element is not a plain <svg> inside `head`, either attribute is missing
// or has another unit, the root sets its display, or the file does not end
// with </svg>. A file that is damaged in between still gets this size.
inline bool svgHeaderSize(const char *head, size_t headSize, const char *tail, size_t tailSize,
                          double &width, double &height)
{
    using namespace detail;
    const char *tailEnd = tail + tailSize;
    while (tailEnd > tail && isspace((unsigned char)tailEnd[-1]))
        --tailEnd;
    if (tailEnd - tail < 6 || memcmp(tailEnd - 6, "</svg>", 6) != 0)
        return false;
    const char *end = head + headSize;
    const char *p = head;
    if (end - p >= 3 && memcmp(p, "\xEF\xBB\xBF", 3) == 0)
        p += 3;
    // Skip the XML declaration, processing instructions, comments and a
    // document type without an internal subset.
    for (;;) {
        p = svgSkipSpace(p, end);
        if (end - p < 5 || *p != '<')
            return false;
        if (p[1] == '?')
            p = svgFind(p + 2, end, "?>");
        else if (memcmp(p, "<!--", 4) == 0)
            p = svgFind(p + 4, end, "-->");
        else if (p[1] == '!') {
            const char *close = (const char *)memchr(p, '>', end - p);
            if (!close || memchr(p, '[', close - p))
                return false;
            p = close + 1;
        } else
            break;
        if (!p)
            return false;
    }
    if (memcmp(p + 1, "svg", 3) != 0 || !isspace((unsigned char)p[4]))
        return false;
    p += 4;
    bool hasWidth = false, hasHeight = false;
    for (;;) {
        p = svgSkipSpace(p, end);
        if (p >= end)
            return false;
        if (*p == '>' || *p == '/')
            break;
        const char *name = p;
        while (p < end && !isspace((unsigned char)*p) && *p != '=' && *p != '>' && *p != '/')
            ++p;
        const char *nameEnd = p;
        p = svgSkipSpace(p, end);
        if (p >= end || *p != '=')
            return false;
        p = svgSkipSpace(p + 1, end);
        if (p >= end || (*p != '"' && *p != '\''))
            return false;
        const char quote = *p++;
        const char *valueEnd = (const char *)memchr(p, quote, end - p);
        if (!valueEnd)
            return false;
        const size_t nameLength = nameEnd - name;
        // LunaSVG refuses a root that is not displayed.
        if ((nameLength == 7 && memcmp(name, "display", 7) == 0)
            || (nameLength == 5 && memcmp(name, "style", 5) == 0
                && svgFind(p, valueEnd, "display")))
            return false;
        if (nameLength == 5 && memcmp(name, "width", 5) == 0) {
            if (hasWidth || !svgPlainLength(p, valueEnd, width))
                return false;
            hasWidth = true;
        } else if (nameLength == 6 && memcmp(name, "height", 6) == 0) {
            if (hasHeight || !svgPlainLength(p, valueEnd, height))
                return false;
            hasHeight = true;
        }
        p = valueEnd + 1;
    }
    return hasWidth && hasHeight;
}
} // namespace blaze
