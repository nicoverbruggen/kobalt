#pragma once
#include <QString>

namespace kobalt {
struct ReaderMarkupRange
{
    QString start, end, color;
    QString style = QStringLiteral("shaded");

    bool operator==(const ReaderMarkupRange &other) const
    {
        return start == other.start && end == other.end && color == other.color
                && style == other.style;
    }
};
} // namespace kobalt
