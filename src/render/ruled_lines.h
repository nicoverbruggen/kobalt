#pragma once
#include <QImage>
#include <QRect>
#include <QString>

namespace kobalt::render {
// Lines below the text, like those of a notebook.
struct RuledLines
{
    enum class Style { Off, Solid, Dotted };
    enum class Shade { Light, Medium, Dark };
    // From the first to the last word, between the margins, or up to the page edges.
    enum class Width { Text, Column, Page };

    Style style = Style::Off;
    Shade shade = Shade::Medium;
    Width width = Width::Column;
    int thickness = 1;

    // The values of the ruled_lines, ruled_lines_shade and ruled_lines_width
    // settings, for a screen of `ppi`.
    static RuledLines parse(const QString &style, const QString &shade, const QString &width,
                            int ppi)
    {
        RuledLines result;
        result.thickness = qMax(1, qRound(2.0 * ppi / 300));
        result.style = style == QLatin1String("solid") ? Style::Solid
                : style == QLatin1String("dotted")     ? Style::Dotted
                                                       : Style::Off;
        result.shade = shade == QLatin1String("light") ? Shade::Light
                : shade == QLatin1String("dark")       ? Shade::Dark
                                                       : Shade::Medium;
        result.width = width == QLatin1String("text") ? Width::Text
                : width == QLatin1String("page")      ? Width::Page
                                                      : Width::Column;
        return result;
    }

    bool visible() const { return style != Style::Off; }

    // Gray on white paper, in the steps of a 16-level panel. Dots cover a
    // quarter of the rule, so they need a darker gray to be as visible.
    QRgb ink() const
    {
        if (style == Style::Dotted)
            return shade == Shade::Light ? 0x777777U : shade == Shade::Dark ? 0x000000U : 0x444444U;
        return shade == Shade::Light ? 0xbbbbbbU : shade == Shade::Dark ? 0x555555U : 0x999999U;
    }

    // The distance from the start of one dot to the next.
    int dotPeriod() const { return 4 * thickness; }
};

// Paints one rule into 32-bit pixels. `rule` lies inside them. Dots are
// counted from the edge of the page, so the dots of all lines are aligned.
inline void paintRule(uchar *bits, qsizetype stride, const QRect &rule, bool vertical,
                      const RuledLines &lines, QRgb ink)
{
    const bool dotted = lines.style == RuledLines::Style::Dotted;
    const int period = dotted ? lines.dotPeriod() : 1;
    const int dot = dotted ? lines.thickness : 1;
    for (int y = rule.top(); y <= rule.bottom(); ++y) {
        if (vertical && y % period >= dot)
            continue;
        auto *row = reinterpret_cast<QRgb *>(bits + y * stride);
        for (int x = rule.left(); x <= rule.right(); ++x)
            if (vertical || x % period < dot)
                row[x] = ink;
    }
}
} // namespace kobalt::render
