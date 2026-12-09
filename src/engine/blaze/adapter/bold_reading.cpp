#include "engine/bold_reading.h"
#include <lvtypes.h>
#include "engine/blaze/extensions/lvbionic.h"
#include <vector>

namespace kobalt {
QVector<QPair<int, int>> boldReadingRanges(const QString &text)
{
    // The rule counts code points. Each one's UTF-16 offset maps it back.
    std::vector<lChar32> points;
    std::vector<int> offsets;
    for (int i = 0; i < text.size(); ++i) {
        offsets.push_back(i);
        if (text.at(i).isHighSurrogate() && i + 1 < text.size()
            && text.at(i + 1).isLowSurrogate()) {
            points.push_back(QChar::surrogateToUcs4(text.at(i), text.at(i + 1)));
            ++i;
        } else {
            points.push_back(text.at(i).unicode());
        }
    }
    offsets.push_back(text.size());
    QVector<QPair<int, int>> ranges;
    for (const auto &run : lvBionicRuns(points.data(), int(points.size())))
        if (run.emphasized)
            ranges.append({ offsets[run.start], offsets[run.end] - offsets[run.start] });
    return ranges;
}
} // namespace kobalt
